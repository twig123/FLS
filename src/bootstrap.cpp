// Copyright (c) 2024 The DECENOMY Core Developers
// Distributed under the MIT/X11 software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "bootstrap.h"

#ifdef HAVE_CONFIG_H
#include "config/pivx-config.h"
#endif

#include "amount.h"
#include "chainparams.h"
#include "curl.h"
#include "guiinterface.h"
#include "util.h"
#include "zip.h"

#include <iostream>

namespace fs = boost::filesystem;

namespace {

int downloadProgressPct = 0;

int progressCallback(
    void* /*clientp*/,
    curl_off_t dltotal,
    curl_off_t dlnow,
    curl_off_t /*ultotal*/,
    curl_off_t /*ulnow*/)
{
    // dltotal < 0 is an internal sentinel from CCurlWrapper: force UI back to 0%
    // before single-stream fallback. A plain (total, 0) callback is ignored by the
    // monotonic guard below when downloadProgressPct is already e.g. 87.
    if (dltotal < 0) {
        downloadProgressPct = 0;
        LogPrintf("CBootstrap::progressCallback: Download: 0%% (reset)\n");
        uiInterface.ShowProgress(_("Download: "), 0);
        return 0;
    }

    const int currentProgress = dltotal > 0 ? static_cast<int>((dlnow * 100) / dltotal) : 0;

    if (currentProgress > downloadProgressPct) {
        downloadProgressPct = currentProgress;
        LogPrintf("CBootstrap::progressCallback: Download: %d%%\n", downloadProgressPct);
        uiInterface.ShowProgress(_("Download: "), downloadProgressPct);
    }

    return 0;
}

void extractProgressCallback(int percent)
{
    LogPrintf("CBootstrap::extractProgressCallback: Extracting: %d%%\n", percent);
    uiInterface.ShowProgress(_("Extracting: "), percent);
}

} // namespace

bool CBootstrap::DownloadAndApply()
{
    const auto url =
        std::string(BOOTSTRAP_URL) +
        (Params().IsTestNet() ? "T" : "") + std::string(CURRENCY_UNIT) +
        "/bootstrap.zip";
    const auto datadir = GetDataDir();
    const auto fileName = datadir / "bootstrap.zip";
    const auto blocks = datadir / "blocks";
    const auto chainstate = datadir / "chainstate";
    const auto sporks = datadir / "sporks";
    const auto banlist = datadir / "banlist.dat";

    try {
        // Step 1: Download
        downloadProgressPct = 0;
        uiInterface.ShowProgress(_("Download: "), 0);
        uiInterface.InitMessage(_("Downloading bootstrap..."));

        if (!CCurlWrapper::DownloadFile(url, fileName.string(), progressCallback)) {
            LogPrintf(
                "CBootstrap::%s: Failed to download the bootstrap file: %s\n",
                __func__,
                fileName.string());
            return false;
        }

        // Switch UI to extract phase immediately so the bar does not sit on
        // "Download: 100%" during unzip.
        uiInterface.ShowProgress(_("Download: "), 100);
        uiInterface.InitMessage(_("Extracting bootstrap..."));
        uiInterface.ShowProgress(_("Extracting: "), 0);

        // Step 2: Cleanup existing chain data
        try {
            fs::remove_all(blocks);
            fs::remove_all(chainstate);
            fs::remove_all(sporks);
            fs::remove_all(banlist);
        } catch (const boost::filesystem::filesystem_error& e) {
            LogPrintf("CBootstrap::%s: Error removing: %s\n", __func__, e.what());
            return false;
        }

        // Step 3: Unzip with progress
        if (!CZipWrapper::ExtractZip(fileName.string(), datadir.string(), extractProgressCallback)) {
            LogPrintf(
                "CBootstrap::%s: Failed to unzip the bootstrap file: %s into: %s\n",
                __func__, fileName.string(), datadir.string());
            fs::remove_all(fileName);
            fs::remove_all(blocks);
            fs::remove_all(chainstate);
            fs::remove_all(sporks);
            fs::remove_all(banlist);
            return false;
        }

        uiInterface.ShowProgress(_("Extracting: "), 100);
        uiInterface.InitMessage(_("Bootstrap applied"));

        // Step 4: Remove bootstrap zip
        fs::remove_all(fileName);

    } catch (const std::exception& e) {
        LogPrintf(
            "CBootstrap::%s: Error downloading bootstrap file: %s\n",
            __func__, e.what());

        fs::remove_all(fileName);
        fs::remove_all(blocks);
        fs::remove_all(chainstate);
        fs::remove_all(sporks);
        fs::remove_all(banlist);

        return false;
    }

    return true;
}
