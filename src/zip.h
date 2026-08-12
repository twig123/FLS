// Copyright (c) 2024 The DECENOMY Core Developers
// Distributed under the MIT/X11 software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef ZIP_H
#define ZIP_H

#include <functional>
#include <string>

class CZipWrapper
{
public:
    // Optional progress callback: percent 0-100. Invoked on the worker thread.
    using ProgressFn = std::function<void(int percent)>;

    static bool ExtractZip(
        const std::string& zipfile,
        const std::string& outputPath,
        ProgressFn progressCallback = nullptr);
};

#endif // ZIP_H
