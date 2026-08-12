// Copyright (c) 2024 The DECENOMY Core Developers
// Distributed under the MIT/X11 software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "curl.h"

#include "init.h"
#include "logging.h"
#include "util.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

// Parallel range workers for bootstrap (and other large downloads).
// Server must advertise Accept-Ranges; otherwise we fall back to one stream.
static const int kDefaultParallelParts = 8;
// Retry each failed range part this many times before giving up (total attempts = 1 + retries).
static const int kMaxPartRetries = 2;
// Below this size, parallel overhead is not worth it (~8 MiB).
static const curl_off_t kMinParallelSize = 8LL * 1024 * 1024;
static const long kConnectTimeoutSec = 30;
static const long kLowSpeedLimit = 1024;      // bytes/s
static const long kLowSpeedTime = 60;         // seconds

struct ProgressState {
    std::mutex mu;
    curl_off_t total = 0;
    curl_off_t done = 0;
    int lastPct = -1;
    curl_xferinfo_callback userCb = nullptr;
    void* userData = nullptr;
};

struct RangePart {
    curl_off_t start = 0;
    curl_off_t end = 0; // inclusive
    std::string path;
    CURLcode result = CURLE_OK;
    long httpCode = 0;
    std::atomic<curl_off_t> received{0};
    std::string contentRange; // captured from response headers
    std::atomic<bool> abortWrite{false}; // set when server ignores Range (HTTP 200)
};

// Header capture for Content-Range validation + early HTTP status detect
struct HeaderCapture {
    std::string buffer;
    RangePart* part = nullptr;
};

static size_t HeaderCallback(void* contents, size_t size, size_t nmemb, void* userp)
{
    size_t realsize = size * nmemb;
    auto* cap = static_cast<HeaderCapture*>(userp);
    if (!cap) {
        return realsize;
    }
    const char* p = static_cast<const char*>(contents);
    cap->buffer.append(p, realsize);

    // Detect status line early so we can abort full-file HTTP 200 bodies.
    // Status lines look like: "HTTP/1.1 200 OK\r\n"
    if (cap->part && realsize >= 12 && (p[0] == 'H' || p[0] == 'h')) {
        std::string line(p, p + realsize);
        // Normalize to lower for scheme match only
        if (line.size() >= 5) {
            std::string prefix = line.substr(0, 5);
            for (char& c : prefix) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (prefix == "http/") {
                // Find status code
                size_t sp = line.find(' ');
                if (sp != std::string::npos && sp + 3 < line.size()) {
                    long code = 0;
                    if (sscanf(line.c_str() + sp + 1, "%ld", &code) == 1) {
                        cap->part->httpCode = code;
                        // Non-zero start part getting 200 = full body; abort immediately
                        if (code == 200 && cap->part->start != 0) {
                            cap->part->abortWrite.store(true, std::memory_order_relaxed);
                            LogPrintf("CCurlWrapper: part %lld-%lld status HTTP 200 (Range ignored); aborting body\n",
                                      static_cast<long long>(cap->part->start),
                                      static_cast<long long>(cap->part->end));
                        }
                    }
                }
            }
        }
    }
    return realsize;
}

// Per-easy write: append to part file + update progress.
struct WriteCtx {
    FILE* fp = nullptr;
    RangePart* part = nullptr;
    ProgressState* progress = nullptr;
    curl_off_t expected_bytes = 0; // part.end - part.start + 1
};

static size_t WritePartCallback(void* data, size_t size, size_t nmemb, void* clientp)
{
    if (ShutdownRequested()) {
        return 0;
    }
    auto* ctx = static_cast<WriteCtx*>(clientp);
    const size_t n = size * nmemb;
    if (!ctx || !ctx->fp) {
        return 0;
    }

    // Server ignored Range (HTTP 200) — abort body immediately.
    if (ctx->part && ctx->part->abortWrite.load(std::memory_order_relaxed)) {
        return 0;
    }

    size_t write_len = n;
    // Write guard: never write more than expected for this part.
    if (ctx->expected_bytes > 0 && ctx->part) {
        const curl_off_t already = ctx->part->received.load(std::memory_order_relaxed);
        if (already >= ctx->expected_bytes) {
            // Slice complete. Returning 0 aborts further body (needed for HTTP 200
            // full-file responses). For normal 206 this rarely fires.
            return 0;
        }
        if (already + static_cast<curl_off_t>(n) > ctx->expected_bytes) {
            write_len = static_cast<size_t>(ctx->expected_bytes - already);
        }
    }

    if (write_len == 0) {
        return 0;
    }

    const size_t fwritten = fwrite(data, 1, write_len, ctx->fp);
    if (fwritten != write_len) {
        return 0;
    }
    if (ctx->part) {
        ctx->part->received.fetch_add(static_cast<curl_off_t>(fwritten), std::memory_order_relaxed);
    }
    if (ctx->progress && fwritten > 0) {
        curl_xferinfo_callback callback = nullptr;
        void* callbackData = nullptr;
        curl_off_t total = 0;
        curl_off_t done = 0;
        bool shouldCall = false;

        {
            std::lock_guard<std::mutex> lock(ctx->progress->mu);
            ctx->progress->done += static_cast<curl_off_t>(fwritten);
            if (ctx->progress->userCb && ctx->progress->total > 0) {
                const int pct = static_cast<int>((ctx->progress->done * 100) / ctx->progress->total);
                const int clamped = pct > 100 ? 100 : pct;
                if (clamped > ctx->progress->lastPct) {
                    ctx->progress->lastPct = clamped;
                    callback = ctx->progress->userCb;
                    callbackData = ctx->progress->userData;
                    total = ctx->progress->total;
                    done = ctx->progress->done;
                    shouldCall = true;
                }
            }
        }
        if (shouldCall && callback) {
            callback(callbackData, total, done, 0, 0);
        }
    }

    // Always return n after a successful write so libcurl does not treat a
    // clamped final chunk as CURLE_WRITE_ERROR (which was mis-logged as
    // "HTTP response code said error (HTTP 206)").
    // Excess body on the next callback hits already >= expected and aborts.
    return n;
}

static int XferGuard(void* /*clientp*/, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return ShutdownRequested() ? 1 : 0;
}

static void ApplyCommonEasyOpts(CURL* curl, const std::string& url)
{
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, kConnectTimeoutSec);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, kLowSpeedLimit);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, kLowSpeedTime);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Flits-Bootstrap/3.1");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    // Do NOT set CURLOPT_FAILONERROR — 206 Partial Content must not be treated as error.
#ifdef CURLSSLOPT_NATIVE_CA
    // Use the OS certificate store on Windows (OpenSSL backend).
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
#ifndef WIN32
    // Linux/macOS: try common CA bundles if present (set once).
    static std::string caPath;
    static std::once_flag caOnce;
    std::call_once(caOnce, []() {
        const char* candidates[] = {
            "/etc/ssl/certs/ca-certificates.crt",
            "/etc/pki/tls/certs/ca-bundle.crt",
            "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
            "/etc/ssl/cert.pem",
            "/usr/local/etc/openssl/cert.pem",
        };
        for (const char* p : candidates) {
            std::ifstream f(p);
            if (f.good()) {
                caPath = p;
                LogPrintf("CCurlWrapper: CA certificate found: %s\n", caPath);
                break;
            }
        }
        if (caPath.empty()) {
            LogPrintf("CCurlWrapper: No CA certificate found on disk (may still use SSL defaults)\n");
        }
    });
    if (!caPath.empty()) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, caPath.c_str());
    }
#endif
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, XferGuard);
}

// HEAD / NOBODY to get size + Accept-Ranges.
static bool ProbeRemote(const std::string& url, curl_off_t& outSize, bool& outAcceptRanges)
{
    outSize = -1;
    outAcceptRanges = false;

    CURL* curl = curl_easy_init();
    if (!curl) {
        return false;
    }
    ApplyCommonEasyOpts(curl, url);
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(curl, CURLOPT_HEADER, 0L);

    // Capture Accept-Ranges header
    struct Hdr {
        bool acceptRanges = false;
    } hdr;
    auto headerCb = [](char* buffer, size_t size, size_t nitems, void* userdata) -> size_t {
        const size_t total = size * nitems;
        auto* h = static_cast<Hdr*>(userdata);
        std::string line(buffer, buffer + total);
        // case-insensitive startswith Accept-Ranges:
        if (line.size() >= 14) {
            std::string key = line.substr(0, 14);
            for (char& c : key) {
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            }
            if (key == "accept-ranges:") {
                if (line.find("bytes") != std::string::npos || line.find("BYTES") != std::string::npos) {
                    h->acceptRanges = true;
                }
            }
        }
        return total;
    };
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, +headerCb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hdr);

    const CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_off_t cl = -1;
    curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        LogPrintf("CCurlWrapper::ProbeRemote: %s\n", curl_easy_strerror(res));
        return false;
    }
    if (code < 200 || code >= 400) {
        LogPrintf("CCurlWrapper::ProbeRemote: HTTP %ld\n", code);
        return false;
    }
    outSize = cl;
    outAcceptRanges = hdr.acceptRanges && cl > 0;
    LogPrintf("CCurlWrapper::ProbeRemote: size=%lld accept-ranges=%s http=%ld\n",
              static_cast<long long>(outSize),
              outAcceptRanges ? "yes" : "no",
              code);
    return true;
}

static void DownloadOnePart(const std::string& url, RangePart& part, ProgressState& progress)
{
    LogPrintf("CCurlWrapper: part %lld-%lld THREAD START\n",
              static_cast<long long>(part.start),
              static_cast<long long>(part.end));

    CURL* curl = curl_easy_init();
    if (!curl) {
        part.result = CURLE_FAILED_INIT;
        return;
    }
    FILE* fp = fopen(part.path.c_str(), "wb");
    if (!fp) {
        part.result = CURLE_WRITE_ERROR;
        curl_easy_cleanup(curl);
        return;
    }
    WriteCtx wctx;
    wctx.fp = fp;
    wctx.part = &part;
    wctx.progress = &progress;
    wctx.expected_bytes = part.end - part.start + 1;

    ApplyCommonEasyOpts(curl, url);
    char rangeBuf[64];
    snprintf(rangeBuf, sizeof(rangeBuf), "%lld-%lld",
             static_cast<long long>(part.start),
             static_cast<long long>(part.end));
    curl_easy_setopt(curl, CURLOPT_RANGE, rangeBuf);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WritePartCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wctx);

    // Capture response headers for Content-Range validation + early HTTP 200 abort
    HeaderCapture hdrCap;
    hdrCap.part = &part;
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, HeaderCallback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hdrCap);

    part.result = curl_easy_perform(curl);
    long httpFromCurl = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpFromCurl);
    if (httpFromCurl != 0) {
        part.httpCode = httpFromCurl;
    }
    part.contentRange = hdrCap.buffer;
    curl_easy_cleanup(curl);
    fclose(fp);

    const curl_off_t expected_bytes = wctx.expected_bytes;
    const curl_off_t received_bytes = part.received.load(std::memory_order_relaxed);

    // If we aborted because HTTP 200 ignored Range, mark as HTTP error
    if (part.abortWrite.load(std::memory_order_relaxed)) {
        LogPrintf("CCurlWrapper: part %lld-%lld got HTTP %ld (expected 206)\n",
                  static_cast<long long>(part.start),
                  static_cast<long long>(part.end),
                  part.httpCode);
        part.result = CURLE_HTTP_RETURNED_ERROR;
        return;
    }

    // libcurl returns CURLE_WRITE_ERROR when write callback returns 0 to stop
    // after receiving the expected slice (clamped HTTP 200 or end of 206).
    // If we received exactly the expected bytes and status is 206, treat as OK.
    if (part.result == CURLE_WRITE_ERROR && received_bytes == expected_bytes && part.httpCode == 206) {
        LogPrintf("CCurlWrapper: part %lld-%lld write-abort after exact slice (HTTP 206) — accepting\n",
                  static_cast<long long>(part.start),
                  static_cast<long long>(part.end));
        part.result = CURLE_OK;
    }

    if (part.result != CURLE_OK) {
        LogPrintf("CCurlWrapper: part %lld-%lld curl error: %s (HTTP %ld, recv %lld/%lld)\n",
                  static_cast<long long>(part.start),
                  static_cast<long long>(part.end),
                  curl_easy_strerror(part.result),
                  part.httpCode,
                  static_cast<long long>(received_bytes),
                  static_cast<long long>(expected_bytes));
        return;
    }

    // Byte count must match expected
    if (received_bytes != expected_bytes) {
        LogPrintf("CCurlWrapper: part %lld-%lld received %lld, expected %lld\n",
                  static_cast<long long>(part.start),
                  static_cast<long long>(part.end),
                  static_cast<long long>(received_bytes),
                  static_cast<long long>(expected_bytes));
        part.result = CURLE_PARTIAL_FILE;
        return;
    }

    if (part.httpCode == 206) {
        // HTTP 206 is good. Validate Content-Range only if present (case-insensitive).
        // Some CDNs omit Content-Range even on 206; accept when byte count matches.
        if (!part.contentRange.empty()) {
            std::string cr = part.contentRange;
            std::string lower_cr = cr;
            std::transform(lower_cr.begin(), lower_cr.end(), lower_cr.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            size_t pos = lower_cr.find("content-range:");
            if (pos != std::string::npos) {
                size_t endPos = cr.find("\r\n", pos);
                if (endPos == std::string::npos) endPos = cr.find('\n', pos);
                if (endPos == std::string::npos) endPos = cr.size();
                std::string rangeLine = cr.substr(pos, endPos - pos);
                // Strip leading label for sscanf — handle any casing
                size_t bytesPos = lower_cr.find("bytes ", pos);
                long long crStart = -1, crEnd = -1, crTotal = -1;
                bool parsed = false;
                if (bytesPos != std::string::npos && bytesPos < endPos) {
                    // Parse from original string at same offset
                    parsed = (sscanf(cr.c_str() + bytesPos, "bytes %lld-%lld/%lld",
                                     &crStart, &crEnd, &crTotal) == 3);
                    if (!parsed) {
                        // Some servers use bytes= or uppercase
                        parsed = (sscanf(rangeLine.c_str(), "Content-Range: bytes %lld-%lld/%lld",
                                         &crStart, &crEnd, &crTotal) == 3);
                    }
                }
                if (parsed) {
                    long long reqStart = static_cast<long long>(part.start);
                    long long reqEnd = static_cast<long long>(part.end);
                    if (crStart != reqStart || crEnd != reqEnd) {
                        LogPrintf("CCurlWrapper: Content-Range mismatch: requested %lld-%lld, got %lld-%lld (total %lld)\n",
                                  reqStart, reqEnd, crStart, crEnd, crTotal);
                        part.result = CURLE_HTTP_RETURNED_ERROR;
                    }
                } else {
                    // Header present but unparsable — log and still accept if bytes match
                    LogPrintf("CCurlWrapper: Content-Range present but unparsed for part %lld-%lld (accepting by size)\n",
                              static_cast<long long>(part.start),
                              static_cast<long long>(part.end));
                }
            } else {
                LogPrintf("CCurlWrapper: no Content-Range header for part %lld-%lld (HTTP 206, size ok — accepting)\n",
                          static_cast<long long>(part.start),
                          static_cast<long long>(part.end));
            }
        }
        return;
    }

    // Reject ALL HTTP 200 and any other status for parallel parts.
    // (HTTP 200 means server ignored Range; body would be full file.)
    LogPrintf("CCurlWrapper: part %lld-%lld got HTTP %ld (expected 206)\n",
              static_cast<long long>(part.start),
              static_cast<long long>(part.end),
              part.httpCode);
    part.result = CURLE_HTTP_RETURNED_ERROR;
}


// Retry a failed range part up to kMaxPartRetries times (total 1 + kMaxPartRetries attempts).
// On failed attempts, subtract any bytes that were counted into aggregate progress so the
// bar does not inflate across retries.
static void DownloadOnePartWithRetry(const std::string& url, RangePart& part, ProgressState& progress)
{
    const int maxAttempts = kMaxPartRetries + 1;
    for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
        if (ShutdownRequested()) {
            part.result = CURLE_ABORTED_BY_CALLBACK;
            return;
        }

        // Snapshot aggregate progress so a failed attempt can be rolled back.
        curl_off_t doneBefore = 0;
        {
            std::lock_guard<std::mutex> lock(progress.mu);
            doneBefore = progress.done;
        }

        // Fresh part state for this attempt
        part.result = CURLE_OK;
        part.httpCode = 0;
        part.contentRange.clear();
        part.abortWrite.store(false, std::memory_order_relaxed);
        part.received.store(0, std::memory_order_relaxed);
        fs::remove(part.path);

        LogPrintf("CCurlWrapper: part %lld-%lld attempt %d/%d\n",
                  static_cast<long long>(part.start),
                  static_cast<long long>(part.end),
                  attempt, maxAttempts);

        DownloadOnePart(url, part, progress);

        if (part.result == CURLE_OK && !part.abortWrite.load(std::memory_order_relaxed)) {
            if (attempt > 1) {
                LogPrintf("CCurlWrapper: part %lld-%lld succeeded on attempt %d/%d\n",
                          static_cast<long long>(part.start),
                          static_cast<long long>(part.end),
                          attempt, maxAttempts);
            }
            return;
        }

        // Roll back any progress bytes counted by this failed attempt
        {
            std::lock_guard<std::mutex> lock(progress.mu);
            if (progress.done > doneBefore) {
                progress.done = doneBefore;
            }
            // Allow the UI to drop back if needed after rollback
            if (progress.total > 0) {
                const int pct = static_cast<int>((progress.done * 100) / progress.total);
                progress.lastPct = pct > 100 ? 100 : (pct < 0 ? 0 : pct);
            }
        }
        fs::remove(part.path);

        LogPrintf("CCurlWrapper: part %lld-%lld attempt %d/%d failed: %s (HTTP %ld)\n",
                  static_cast<long long>(part.start),
                  static_cast<long long>(part.end),
                  attempt, maxAttempts,
                  curl_easy_strerror(part.result),
                  part.httpCode);

        if (attempt < maxAttempts) {
            // Brief backoff before retry (transient CDN Range-ignore / network blips)
            std::this_thread::sleep_for(std::chrono::milliseconds(400 * attempt));
        }
    }

    LogPrintf("CCurlWrapper: part %lld-%lld failed after %d attempts\n",
              static_cast<long long>(part.start),
              static_cast<long long>(part.end),
              maxAttempts);
}

static bool AssembleParts(const std::vector<RangePart>& parts, const std::string& filename)
{
    FILE* out = fopen(filename.c_str(), "wb");
    if (!out) {
        LogPrintf("CCurlWrapper: cannot open %s for assembly\n", filename);
        return false;
    }
    std::vector<char> buf(1 << 20);
    for (const auto& p : parts) {
        FILE* in = fopen(p.path.c_str(), "rb");
        if (!in) {
            fclose(out);
            return false;
        }
        size_t n;
        while ((n = fread(buf.data(), 1, buf.size(), in)) > 0) {
            if (fwrite(buf.data(), 1, n, out) != n) {
                fclose(in);
                fclose(out);
                return false;
            }
        }
        fclose(in);
    }
    fclose(out);
    return true;
}

static bool DownloadParallel(const std::string& url,
                             const std::string& filename,
                             curl_off_t totalSize,
                             curl_xferinfo_callback xferinfoCallback)
{
    int partsN = kDefaultParallelParts;
    if (totalSize < kMinParallelSize) {
        return false; // caller falls back
    }
    // Cap parts so each is at least ~1 MiB
    const curl_off_t minPart = 1LL * 1024 * 1024;
    while (partsN > 1 && (totalSize / partsN) < minPart) {
        partsN--;
    }
    if (partsN < 2) {
        return false;
    }

    LogPrintf("CCurlWrapper: parallel download %d parts, total %lld bytes\n",
              partsN, static_cast<long long>(totalSize));

    ProgressState progress;
    progress.total = totalSize;
    progress.userCb = xferinfoCallback;

    std::vector<RangePart> parts(partsN);
    const curl_off_t chunk = totalSize / partsN;
    for (int i = 0; i < partsN; ++i) {
        parts[i].start = static_cast<curl_off_t>(i) * chunk;
        parts[i].end = (i == partsN - 1) ? (totalSize - 1)
                                         : (static_cast<curl_off_t>(i + 1) * chunk - 1);
        parts[i].path = filename + ".part" + std::to_string(i);
        // remove stale
        fs::remove(parts[i].path);
    }

    LogPrintf("CCurlWrapper: spawning %d parallel threads\n", partsN);

    std::vector<std::thread> threads;
    threads.reserve(partsN);
    for (int i = 0; i < partsN; ++i) {
        threads.emplace_back([&, i]() { DownloadOnePartWithRetry(url, parts[i], progress); });
    }
    for (auto& t : threads) {
        t.join();
    }
    LogPrintf("CCurlWrapper: all %d threads joined\n", partsN);

    bool ok = true;
    if (ShutdownRequested()) {
        ok = false;
    }
    for (const auto& p : parts) {
        if (p.result != CURLE_OK) {
            LogPrintf("CCurlWrapper: part failed: %s (HTTP %ld)\n",
                      curl_easy_strerror(p.result), p.httpCode);
            ok = false;
        }
    }

    if (!ok) {
        // Reset progress to 0% so single-stream fallback does not appear stuck.
        // Use dltotal = -1 as a sentinel: bootstrap's progressCallback treats this as
        // an explicit reset (monotonic guard would otherwise ignore 0 after e.g. 87%).
        {
            std::lock_guard<std::mutex> lock(progress.mu);
            progress.done = 0;
            progress.lastPct = -1;
        }
        if (progress.userCb) {
            progress.userCb(progress.userData, -1, 0, 0, 0);
        }
        LogPrintf("CCurlWrapper: parallel download failed; resetting progress to 0%%\n");
        for (const auto& p : parts) {
            fs::remove(p.path);
        }
        fs::remove(filename);
        return false; // caller falls back to single stream
    }

    ok = AssembleParts(parts, filename);
    if (ok) {
        // final size check
        try {
            const auto sz = static_cast<curl_off_t>(fs::file_size(filename));
            if (sz != totalSize) {
                LogPrintf("CCurlWrapper: assembled size %lld != %lld\n",
                          static_cast<long long>(sz),
                          static_cast<long long>(totalSize));
                ok = false;
            }
        } catch (...) {
            ok = false;
        }
    }

    for (const auto& p : parts) {
        fs::remove(p.path);
    }
    if (!ok) {
        // Also reset progress if assembly failed
        {
            std::lock_guard<std::mutex> lock(progress.mu);
            progress.done = 0;
            progress.lastPct = -1;
        }
        if (progress.userCb) {
            progress.userCb(progress.userData, -1, 0, 0, 0);
        }
        fs::remove(filename);
    }
    return ok;
}

static size_t WriteSingleCallback(void* data, size_t size, size_t nmemb, void* clientp)
{
    if (ShutdownRequested()) {
        LogPrintf("CCurlWrapper::%s: Shutdown requested while downloading a file\n", __func__);
        return 0;
    }
    size_t total_size = size * nmemb;
    std::ofstream* file = static_cast<std::ofstream*>(clientp);
    file->write(static_cast<const char*>(data), total_size);
    return total_size;
}

struct SingleProgressBridge {
    curl_xferinfo_callback userCb;
};

static int SingleXfer(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t ultotal, curl_off_t ulnow)
{
    if (ShutdownRequested()) {
        return 1;
    }
    auto* b = static_cast<SingleProgressBridge*>(clientp);
    if (b && b->userCb) {
        return b->userCb(nullptr, dltotal, dlnow, ultotal, ulnow);
    }
    return 0;
}

static bool DownloadSingle(const std::string& url,
                           const std::string& filename,
                           curl_xferinfo_callback xferinfoCallback)
{
    CURL* curl = curl_easy_init();
    if (!curl) {
        LogPrintf("CCurlWrapper::DownloadFile: Error initializing libcurl.\n");
        return false;
    }

    std::ofstream outputFile(filename, std::ios::binary);
    if (!outputFile.is_open()) {
        LogPrintf("CCurlWrapper::DownloadFile: Error opening output file %s\n", filename);
        curl_easy_cleanup(curl);
        return false;
    }

    ApplyCommonEasyOpts(curl, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteSingleCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &outputFile);

    SingleProgressBridge bridge{xferinfoCallback};
    if (xferinfoCallback) {
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, SingleXfer);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &bridge);
    }

    const CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(curl);
    outputFile.close();

    if (res != CURLE_OK) {
        if (!ShutdownRequested()) {
            LogPrintf("CCurlWrapper::DownloadFile: Error downloading file: %s\n",
                      curl_easy_strerror(res));
        }
        fs::remove(filename);
        return false;
    }
    if (code < 200 || code >= 300) {
        LogPrintf("CCurlWrapper::DownloadFile: HTTP %ld\n", code);
        fs::remove(filename);
        return false;
    }
    return true;
}

} // namespace

bool CCurlWrapper::DownloadFile(
    const std::string& url,
    const std::string& filename,
    curl_xferinfo_callback xferinfoCallback)
{
    try {
        // One-time global init is safe to call repeatedly.
        curl_global_init(CURL_GLOBAL_DEFAULT);

        const auto* info = curl_version_info(CURLVERSION_NOW);
        if (info) {
            LogPrintf("CCurlWrapper::DownloadFile: libcurl version: %s\n", info->version);
            LogPrintf("CCurlWrapper::DownloadFile: libcurl SSL version: %s\n",
                      info->ssl_version ? info->ssl_version : "(none)");
            LogPrintf("CCurlWrapper::DownloadFile: libcurl zlib version: %s\n",
                      info->libz_version ? info->libz_version : "(none)");
            if (!(info->features & CURL_VERSION_SSL)) {
                LogPrintf("CCurlWrapper::DownloadFile: FATAL: bundled libcurl has no SSL/HTTPS support\n");
                return false;
            }
        } else {
            LogPrintf("CCurlWrapper::DownloadFile: Failed to retrieve libcurl version information.\n");
            return false;
        }

        LogPrintf("CCurlWrapper::DownloadFile: Downloading from %s\n", url);

        curl_off_t remoteSize = -1;
        bool acceptRanges = false;
        const bool probed = ProbeRemote(url, remoteSize, acceptRanges);

        fs::remove(filename);

        if (probed && acceptRanges && remoteSize >= kMinParallelSize) {
            if (DownloadParallel(url, filename, remoteSize, xferinfoCallback)) {
                LogPrintf("CCurlWrapper::DownloadFile: parallel download complete (%lld bytes)\n",
                          static_cast<long long>(remoteSize));
                return true;
            }
            LogPrintf("CCurlWrapper::DownloadFile: parallel download failed; falling back to single stream\n");
            fs::remove(filename);
            // Belt-and-suspenders UI reset (DownloadParallel already sent sentinel)
            if (xferinfoCallback) {
                xferinfoCallback(nullptr, -1, 0, 0, 0);
            }
        }

        return DownloadSingle(url, filename, xferinfoCallback);
    } catch (const std::exception& e) {
        LogPrintf("CCurlWrapper::DownloadFile: Error downloading file: %s\n", e.what());
        fs::remove(filename);
        return false;
    }
}
