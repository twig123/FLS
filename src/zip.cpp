// Copyright (c) 2024 The DECENOMY Core Developers
// Distributed under the MIT/X11 software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "zip.h"

#include "init.h"
#include "logging.h"
#include "minizip/unzip.h"
#include "util.h"

#include <boost/filesystem.hpp>
#include <fstream>
#include <stdint.h>

namespace fs = boost::filesystem;

namespace {

bool IsDirectoryPath(const std::string& path)
{
    return !path.empty() && (path.back() == '/' || path.back() == '\\');
}

// Sum uncompressed sizes so progress is byte-weighted (blk*.dat dominate time).
bool ComputeTotalUncompressed(unzFile unzip, uint64_t& totalBytes, uLong& entryCount)
{
    totalBytes = 0;
    entryCount = 0;
    unz_global_info globalInfo;
    if (unzGetGlobalInfo(unzip, &globalInfo) != UNZ_OK) {
        return false;
    }
    entryCount = globalInfo.number_entry;
    if (entryCount == 0) {
        return true;
    }
    if (unzGoToFirstFile(unzip) != UNZ_OK) {
        return false;
    }
    for (uLong i = 0; i < entryCount; ++i) {
        unz_file_info fileInfo;
        char filename[512];
        if (unzGetCurrentFileInfo(unzip, &fileInfo, filename, sizeof(filename),
                                  nullptr, 0, nullptr, 0) != UNZ_OK) {
            return false;
        }
        totalBytes += static_cast<uint64_t>(fileInfo.uncompressed_size);
        if (i + 1 < entryCount) {
            if (unzGoToNextFile(unzip) != UNZ_OK) {
                break;
            }
        }
    }
    if (unzGoToFirstFile(unzip) != UNZ_OK) {
        return false;
    }
    return true;
}

void ReportProgress(const CZipWrapper::ProgressFn& cb, int& lastPct, int pct)
{
    if (!cb) {
        return;
    }
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (pct > lastPct) {
        lastPct = pct;
        cb(pct);
    }
}

} // namespace

bool CZipWrapper::ExtractZip(
    const std::string& zipfile,
    const std::string& destinationFolder,
    ProgressFn progressCallback)
{
    unzFile unzip = nullptr;
    try {
        unzip = unzOpen(zipfile.c_str());
        if (!unzip) {
            LogPrintf("CZipWrapper::%s: Error opening zip file: %s\n", __func__, zipfile);
            return false;
        }

        if (!fs::exists(destinationFolder) && !fs::create_directories(destinationFolder)) {
            LogPrintf("CZipWrapper::%s: Error creating output folder: %s\n", __func__, destinationFolder);
            unzClose(unzip);
            return false;
        }

        uint64_t totalBytes = 0;
        uLong entryCount = 0;
        if (!ComputeTotalUncompressed(unzip, totalBytes, entryCount)) {
            LogPrintf("CZipWrapper::%s: Error reading zip global/entry info: %s\n", __func__, zipfile);
            unzClose(unzip);
            return false;
        }

        LogPrintf("CZipWrapper::%s: Extracting %lu entries (%llu uncompressed bytes) from %s\n",
                  __func__,
                  static_cast<unsigned long>(entryCount),
                  static_cast<unsigned long long>(totalBytes),
                  zipfile);

        int lastPct = -1;
        ReportProgress(progressCallback, lastPct, 0);

        uint64_t doneBytes = 0;
        const bool useBytes = totalBytes > 0;

        for (uLong i = 0; i < entryCount; ++i) {
            if (ShutdownRequested()) {
                LogPrintf("CZipWrapper::%s: Shutdown requested while extracting\n", __func__);
                unzClose(unzip);
                return false;
            }

            unz_file_info fileInfo;
            char filename[512];
            if (unzGetCurrentFileInfo(unzip, &fileInfo, filename, sizeof(filename),
                                      nullptr, 0, nullptr, 0) != UNZ_OK) {
                LogPrintf("CZipWrapper::%s: Error getting file info from zip\n", __func__);
                unzClose(unzip);
                return false;
            }

            const std::string fullpath = (fs::path(destinationFolder) / filename).string();
            LogPrintf("CZipWrapper::%s: Extracting file: %s\n", __func__, fullpath);

            try {
                const fs::path parent = fs::path(fullpath).parent_path();
                if (!parent.empty() && !fs::exists(parent)) {
                    fs::create_directories(parent);
                }
            } catch (const std::exception& e) {
                LogPrintf("CZipWrapper::%s: Error creating parent dirs for %s: %s\n",
                          __func__, fullpath, e.what());
                unzClose(unzip);
                return false;
            }

            if (IsDirectoryPath(filename) || IsDirectoryPath(fullpath)) {
                try {
                    if (!fs::exists(fullpath)) {
                        fs::create_directories(fullpath);
                    }
                } catch (const std::exception& e) {
                    LogPrintf("CZipWrapper::%s: Error creating directory %s: %s\n",
                              __func__, fullpath, e.what());
                    unzClose(unzip);
                    return false;
                }
            } else {
                if (unzOpenCurrentFile(unzip) != UNZ_OK) {
                    LogPrintf("CZipWrapper::%s: Error opening file inside zip: %s\n", __func__, filename);
                    unzClose(unzip);
                    return false;
                }

                std::ofstream output(fullpath, std::ios::binary);
                if (!output.is_open()) {
                    LogPrintf("CZipWrapper::%s: Error creating output file: %s\n", __func__, fullpath);
                    unzCloseCurrentFile(unzip);
                    unzClose(unzip);
                    return false;
                }

                char buffer[64 * 1024];
                int bytesRead = 0;
                uint64_t fileDone = 0;
                const uint64_t fileTotal = static_cast<uint64_t>(fileInfo.uncompressed_size);

                while ((bytesRead = unzReadCurrentFile(unzip, buffer, sizeof(buffer))) > 0) {
                    if (ShutdownRequested()) {
                        output.close();
                        unzCloseCurrentFile(unzip);
                        unzClose(unzip);
                        LogPrintf("CZipWrapper::%s: Shutdown requested while extracting\n", __func__);
                        return false;
                    }
                    output.write(buffer, bytesRead);
                    if (!output.good()) {
                        LogPrintf("CZipWrapper::%s: Error writing output file: %s\n", __func__, fullpath);
                        output.close();
                        unzCloseCurrentFile(unzip);
                        unzClose(unzip);
                        return false;
                    }
                    fileDone += static_cast<uint64_t>(bytesRead);

                    if (useBytes) {
                        const uint64_t overall = doneBytes + fileDone;
                        const int pct = static_cast<int>((overall * 100ull) / totalBytes);
                        ReportProgress(progressCallback, lastPct, pct);
                    }
                }
                output.close();

                if (bytesRead < 0) {
                    LogPrintf("CZipWrapper::%s: Error reading from zip entry: %s\n", __func__, filename);
                    unzCloseCurrentFile(unzip);
                    unzClose(unzip);
                    return false;
                }

                unzCloseCurrentFile(unzip);
                doneBytes += fileTotal > 0 ? fileTotal : fileDone;
            }

            if (!useBytes && entryCount > 0) {
                const int pct = static_cast<int>(((i + 1) * 100ull) / entryCount);
                ReportProgress(progressCallback, lastPct, pct);
            } else if (useBytes) {
                const int pct = static_cast<int>((doneBytes * 100ull) / totalBytes);
                ReportProgress(progressCallback, lastPct, pct);
            }

            if (i + 1 < entryCount) {
                if (unzGoToNextFile(unzip) != UNZ_OK) {
                    break;
                }
            }
        }

        ReportProgress(progressCallback, lastPct, 100);

        if (unzClose(unzip) != UNZ_OK) {
            LogPrintf("CZipWrapper::%s: Error closing zip file: %s\n", __func__, zipfile);
            return false;
        }
        unzip = nullptr;

    } catch (const std::exception& e) {
        LogPrintf("CZipWrapper::%s: Error extracting zip file: %s\n", __func__, e.what());
        if (unzip) {
            unzClose(unzip);
        }
        return false;
    }

    return true;
}
