/**
 * @file lldiskcache.cpp
 * @brief The disk cache implementation.
 *
 * Note: Rather than keep the top level function comments up
 * to date in both the source and header files, I elected to
 * only have explicit comments about each function and variable
 * in the header - look there for details. The same is true for
 * description of how this code is supposed to work.
 *
 * $LicenseInfo:firstyear=2009&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2020, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "linden_common.h"
#include "llapp.h"
#include "llassettype.h"
#include "lldir.h"
#include <algorithm>
#include <boost/filesystem.hpp>
#include <chrono>
#include <cwchar>
#include <iomanip>
#include <map>
#include <sstream>

#if LL_WINDOWS
#include "llwin32headers.h"
#endif

#include "lldiskcache.h"

 /**
  * The prefix inserted at the start of a cache file filename to
  * help identify it as a cache file. It's probably not required
  * (just the presence in the cache folder is enough) but I am
  * paranoid about the cache folder being set to something bad
  * like the users' OS system dir by mistake or maliciously and
  * this will help to offset any damage if that happens.
  */
static const std::string CACHE_FILENAME_PREFIX("sl_cache");
#if LL_WINDOWS
static const wchar_t* const CACHE_FILENAME_PREFIX_W = L"sl_cache";
#endif

std::string LLDiskCache::sCacheDir;

// <FS:Ansariel> Optimize asset simple disk cache
static const char* subdirs = "0123456789abcdef";

namespace
{
#if LL_WINDOWS
    struct DiskCacheScanEntry
    {
        U64 mtime64 = 0u;
        uintmax_t diskBytes = 0u;
        std::wstring path;
    };

    bool scanCacheDirectoryWin32(
        const std::wstring& rootDir,
        bool collectEntries,
        bool stopWhenExiting,
        std::vector<DiskCacheScanEntry>& outEntries,
        uintmax_t& outTotalBytes,
        U64& outSparseCount)
    {
        outTotalBytes = 0u;
        outSparseCount = 0u;
        outEntries.clear();

        const DWORD rootAttrs = ::GetFileAttributesW(rootDir.c_str());
        if (rootAttrs == INVALID_FILE_ATTRIBUTES || (rootAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0u)
        {
            return true;
        }

        std::vector<std::wstring> dirStack;
        dirStack.reserve(24u);
        dirStack.push_back(rootDir);

        U64 visited = 0u;
        WIN32_FIND_DATAW fd{};
        while (!dirStack.empty())
        {
            if (stopWhenExiting && !LLApp::isRunning())
            {
                return false;
            }
            std::wstring currentDir = std::move(dirStack.back());
            dirStack.pop_back();

            std::wstring pattern = currentDir;
            if (!pattern.empty() && pattern.back() != L'\\' && pattern.back() != L'/')
            {
                pattern.push_back(L'\\');
            }
            const std::wstring dirPrefix = pattern;
            pattern.push_back(L'*');

            HANDLE hFind = ::FindFirstFileExW(
                pattern.c_str(),
                FindExInfoBasic,
                &fd,
                FindExSearchNameMatch,
                nullptr,
                FIND_FIRST_EX_LARGE_FETCH);
            if (hFind == INVALID_HANDLE_VALUE)
            {
                hFind = ::FindFirstFileExW(
                    pattern.c_str(),
                    FindExInfoBasic,
                    &fd,
                    FindExSearchNameMatch,
                    nullptr,
                    0u);
            }
            if (hFind == INVALID_HANDLE_VALUE)
            {
                continue;
            }

            do
            {
                if (stopWhenExiting && (++visited & 255u) == 0u && !LLApp::isRunning())
                {
                    ::FindClose(hFind);
                    return false;
                }
                const wchar_t* name = fd.cFileName;
                if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0')))
                {
                    continue;
                }
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
                {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0u)
                    {
                        dirStack.push_back(dirPrefix + name);
                    }
                    continue;
                }
                if (std::wcsstr(name, CACHE_FILENAME_PREFIX_W) == nullptr)
                {
                    continue;
                }

                uintmax_t fileSize = (static_cast<uintmax_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
                std::wstring fullPath;
                if (collectEntries || (fd.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE) != 0u)
                {
                    fullPath = dirPrefix + name;
                }
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE) != 0u)
                {
                    ++outSparseCount;
                    DWORD hi = 0u;
                    const DWORD lo = ::GetCompressedFileSizeW(fullPath.c_str(), &hi);
                    if (lo != INVALID_FILE_SIZE || ::GetLastError() == NO_ERROR)
                    {
                        fileSize = (static_cast<uintmax_t>(hi) << 32) | lo;
                    }
                }
                outTotalBytes += fileSize;
                if (collectEntries)
                {
                    const U64 mtime64 =
                        (static_cast<U64>(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
                    outEntries.push_back(DiskCacheScanEntry{ mtime64, fileSize, std::move(fullPath) });
                }
            } while (::FindNextFileW(hFind, &fd) != 0);

            ::FindClose(hFind);
        }
        return true;
    }

    void touchFileNowWin32(const std::wstring& path) noexcept
    {
        HANDLE h = ::CreateFileW(
            path.c_str(),
            FILE_WRITE_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            FILETIME nowFt{};
            ::GetSystemTimeAsFileTime(&nowFt);
            (void)::SetFileTime(h, nullptr, nullptr, &nowFt);
            ::CloseHandle(h);
        }
    }

    std::string extractUuidFromCachePathW(const std::wstring& fullPath)
    {
        const std::size_t slashPos = fullPath.find_last_of(L"\\/");
        const std::size_t baseStart = (slashPos == std::wstring::npos) ? 0u : (slashPos + 1u);
        const std::size_t prefixLen = CACHE_FILENAME_PREFIX.size() + 1u; // "sl_cache_"
        if (fullPath.size() < baseStart + prefixLen + 36u)
        {
            return {};
        }
        if (fullPath.compare(baseStart, CACHE_FILENAME_PREFIX.size(), CACHE_FILENAME_PREFIX_W) != 0 ||
            fullPath[baseStart + CACHE_FILENAME_PREFIX.size()] != L'_')
        {
            return {};
        }
        std::string uuid;
        uuid.reserve(36u);
        for (std::size_t i = 0u; i < 36u; ++i)
        {
            const wchar_t ch = fullPath[baseStart + prefixLen + i];
            if (ch > 0x7F)
            {
                return {};
            }
            uuid.push_back(static_cast<char>(ch));
        }
        return uuid;
    }
#endif
}

LLDiskCache::LLDiskCache(const std::string& cache_dir,
                         const uintmax_t max_size_bytes,
                         const bool enable_cache_debug_info
// <FS:Beq> Add High/Low water mark support
                         ,const F32 highwater_mark_percent
                         ,const F32 lowwater_mark_percent
// </FS:Beq>
                         ) :
    mMaxSizeBytes(max_size_bytes),
    mEnableCacheDebugInfo(enable_cache_debug_info)
{
    const F32 clampedLow = llclamp(lowwater_mark_percent, 0.0f, 100.0f);
    const F32 clampedHigh = llclamp(highwater_mark_percent, clampedLow, 100.0f);
    mLowPercent.store(clampedLow, std::memory_order_relaxed);
    mHighPercent.store(clampedHigh, std::memory_order_relaxed);

    sCacheDir = cache_dir;
    LLFile::mkdir(cache_dir);

    // <FS:Ansariel> Optimize asset simple disk cache
    for (S32 i = 0; i < 16; i++)
    {
        std::string dirname = cache_dir + gDirUtilp->getDirDelimiter() + subdirs[i];
        LLFile::mkdir(dirname);
    }
    // </FS:Ansariel>
    // <FS:Beq> add static assets into the new cache after clear.
    // Only missing entries are copied on init, skiplist is setup
    // For everything we populate FS specific assets to allow future updates
    prepopulateCacheWithStatic();
    // </FS:Beq>
}

void LLDiskCache::noteBytesDelta(S64 delta_bytes) noexcept
{
    if (delta_bytes == 0)
    {
        return;
    }
    S64 prev = mEstimatedBytes.load(std::memory_order_relaxed);
    for (;;)
    {
        S64 next = prev + delta_bytes;
        if (next < 0)
        {
            next = 0;
        }
        if (mEstimatedBytes.compare_exchange_weak(prev, next, std::memory_order_relaxed))
        {
            break;
        }
    }
}

void LLDiskCache::setMaxSizeBytes(uintmax_t size)
{
    mMaxSizeBytes.store(size, std::memory_order_relaxed);
    const F32 highPct = mHighPercent.load(std::memory_order_relaxed);
    const uintmax_t highWater = static_cast<uintmax_t>(static_cast<F64>(size) * (static_cast<F64>(highPct) / 100.0));
    if (getEstimatedBytes() >= highWater)
    {
        mForceScan.store(true, std::memory_order_relaxed);
    }
}

void LLDiskCache::setHighWaterPercentage(F32 HiPct)
{
    std::lock_guard<std::mutex> lock(mConfigMutex);
    const F32 lowPct = mLowPercent.load(std::memory_order_relaxed);
    const F32 clamped = llclamp(HiPct, lowPct, 100.0f);
    mHighPercent.store(clamped, std::memory_order_relaxed);
    const uintmax_t maxBytes = mMaxSizeBytes.load(std::memory_order_relaxed);
    const uintmax_t highWater = static_cast<uintmax_t>(static_cast<F64>(maxBytes) * (static_cast<F64>(clamped) / 100.0));
    if (getEstimatedBytes() >= highWater)
    {
        mForceScan.store(true, std::memory_order_relaxed);
    }
}

void LLDiskCache::setLowWaterPercentage(F32 LowPct)
{
    std::lock_guard<std::mutex> lock(mConfigMutex);
    const F32 highPct = mHighPercent.load(std::memory_order_relaxed);
    mLowPercent.store(llclamp(LowPct, 0.0f, highPct), std::memory_order_relaxed);
}

void LLDiskCache::purgeIfNeeded()
{
    constexpr auto kPeriodicResyncInterval = std::chrono::minutes(30);
    const uintmax_t maxBytes = mMaxSizeBytes.load(std::memory_order_relaxed);
    const F32 highPct = mHighPercent.load(std::memory_order_relaxed);
    const uintmax_t highWater = static_cast<uintmax_t>(static_cast<F64>(maxBytes) * (static_cast<F64>(highPct) / 100.0));

    if (mHasScanned.load(std::memory_order_acquire) &&
        !mForceScan.load(std::memory_order_relaxed) &&
        getEstimatedBytes() < highWater)
    {
        bool recentScan = false;
        {
            std::lock_guard<std::mutex> lock(mConfigMutex);
            recentScan = (steady_clock::now() - mLastFullScanSteady) < kPeriodicResyncInterval;
        }
        if (recentScan)
        {
            return;
        }
    }
    purge();
}

void LLDiskCache::purge()
{
    LL_PROFILE_ZONE_SCOPED;
    std::lock_guard<std::mutex> purgeLock(mPurgeMutex);

    if (!LLApp::isRunning())
    {
        return;
    }

    const uintmax_t maxBytes = mMaxSizeBytes.load(std::memory_order_relaxed);
    const F32 highPct = mHighPercent.load(std::memory_order_relaxed);
    const F32 lowPct = mLowPercent.load(std::memory_order_relaxed);
    const uintmax_t highWater = static_cast<uintmax_t>(static_cast<F64>(maxBytes) * (static_cast<F64>(highPct) / 100.0));
    const uintmax_t targetSize = static_cast<uintmax_t>(static_cast<F64>(maxBytes) * (static_cast<F64>(lowPct) / 100.0));

    std::unordered_set<std::string> skipSnapshot;
    {
        std::lock_guard<std::mutex> lock(mConfigMutex);
        skipSnapshot = mSkipSet;
    }

    auto start_time = std::chrono::high_resolution_clock::now();

    uintmax_t file_size_total = 0u;
    U64 sparse_files = 0u;
    std::size_t scanned_count = 0u;
    uintmax_t deleted_size_total = 0u;
    std::size_t del = 0u;
    std::size_t skip = 0u;
    std::size_t keep = 0u;

#if LL_WINDOWS
    const std::wstring cache_path(ll_convert<std::wstring>(sCacheDir));
    std::vector<DiskCacheScanEntry> file_info;
    file_info.reserve(16384u);
    if (!scanCacheDirectoryWin32(cache_path, true, true, file_info, file_size_total, sparse_files))
    {
        return;
    }
    scanned_count = file_info.size();
    mScanCount.fetch_add(1u, std::memory_order_relaxed);
    updateCacheSize(file_size_total);
    mForceScan.store(false, std::memory_order_relaxed);

    LL_DEBUGS("LLDiskCache") << "Cache is "
                             << (maxBytes > 0 ? static_cast<int>((static_cast<F64>(file_size_total) / static_cast<F64>(maxBytes)) * 100.0) : 0)
                             << "% full (" << file_size_total << "/" << maxBytes << " bytes, "
                             << scanned_count << " files, " << sparse_files << " sparse)" << LL_ENDL;
    if (file_size_total < highWater)
    {
        LL_DEBUGS("LLDiskCache") << "Not exceeded high water - do nothing" << LL_ENDL;
        return;
    }

    std::sort(file_info.begin(), file_info.end(), [](const DiskCacheScanEntry& x, const DiskCacheScanEntry& y)
    {
        return x.mtime64 < y.mtime64;
    });

    LL_INFOS("LLDiskCache") << "Purging cache from " << file_size_total
                            << " bytes to a maximum of " << targetSize << " bytes ("
                            << scanned_count << " files, " << sparse_files << " sparse)" << LL_ENDL;

    enum class purge_action { delete_file = 0, keep_file, skip_file };
    std::vector<purge_action> actions;
    if (mEnableCacheDebugInfo)
    {
        actions.assign(file_info.size(), purge_action::keep_file);
    }

    keep = file_info.size();
    for (std::size_t i = 0u; i < file_info.size(); ++i)
    {
        if (!LLApp::isRunning())
        {
            updateCacheSize(file_size_total - deleted_size_total);
            return;
        }
        if ((file_size_total - deleted_size_total) <= targetSize)
        {
            break;
        }
        const DiskCacheScanEntry& entry = file_info[i];
        const std::string uuidStr = extractUuidFromCachePathW(entry.path);
        if (!uuidStr.empty() && skipSnapshot.find(uuidStr) != skipSnapshot.end())
        {
            touchFileNowWin32(entry.path);
            ++skip;
            if (mEnableCacheDebugInfo)
            {
                actions[i] = purge_action::skip_file;
            }
            continue;
        }

        if (::DeleteFileW(entry.path.c_str()) != 0)
        {
            deleted_size_total += entry.diskBytes;
            ++del;
            --keep;
            if (mEnableCacheDebugInfo)
            {
                actions[i] = purge_action::delete_file;
            }
        }
        else
        {
            const DWORD err = ::GetLastError();
            if (err == ERROR_FILE_NOT_FOUND)
            {
                deleted_size_total += entry.diskBytes;
                --keep;
            }
            else
            {
                LL_WARNS("LLDiskCache") << "Failed to delete cache file "
                                        << ll_convert<std::string>(entry.path) << " (winerr " << err << ")" << LL_ENDL;
            }
        }
    }

    auto end_time = std::chrono::high_resolution_clock::now();
    auto execute_time = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();

    if (mEnableCacheDebugInfo)
    {
        uintmax_t deleted_so_far = 0u;
        for (std::size_t i = 0u; i < file_info.size(); ++i)
        {
            if (!LLApp::isRunning())
            {
                break;
            }
            const char* actionStr = "KEEP";
            if (actions[i] == purge_action::delete_file)
            {
                actionStr = "DELETE";
                deleted_so_far += file_info[i].diskBytes;
            }
            else if (actions[i] == purge_action::skip_file)
            {
                actionStr = "STATIC";
            }
            LL_INFOS("LLDiskCache") << actionStr << "  " << file_info[i].mtime64 << "  "
                                    << file_info[i].diskBytes << "  " << ll_convert<std::string>(file_info[i].path)
                                    << " (" << (file_size_total - deleted_so_far) << "/" << maxBytes << ")" << LL_ENDL;
        }
    }
#else
    boost::system::error_code ec;
    typedef std::pair<std::time_t, std::pair<uintmax_t, std::string>> file_info_t;
    std::vector<file_info_t> file_info;
    std::string cache_path(sCacheDir);

    if (boost::filesystem::is_directory(cache_path, ec) && !ec.failed())
    {
        boost::filesystem::recursive_directory_iterator iter(cache_path, ec);
        while (iter != boost::filesystem::recursive_directory_iterator() && !ec.failed())
        {
            if (!LLApp::isRunning())
            {
                return;
            }
            if (boost::filesystem::is_regular_file(*iter, ec) && !ec.failed())
            {
                const std::string file_path = (*iter).path().string();
                if (file_path.find(CACHE_FILENAME_PREFIX) != std::string::npos)
                {
                    const uintmax_t file_size = boost::filesystem::file_size(*iter, ec);
                    if (ec.failed())
                    {
                        iter.increment(ec);
                        continue;
                    }
                    const std::time_t file_time = boost::filesystem::last_write_time(*iter, ec);
                    if (ec.failed())
                    {
                        iter.increment(ec);
                        continue;
                    }
                    file_size_total += file_size;
                    file_info.push_back(file_info_t(file_time, { file_size, file_path }));
                }
            }
            iter.increment(ec);
        }
    }

    scanned_count = file_info.size();
    mScanCount.fetch_add(1u, std::memory_order_relaxed);
    updateCacheSize(file_size_total);
    mForceScan.store(false, std::memory_order_relaxed);

    if (file_size_total < highWater)
    {
        return;
    }

    std::sort(file_info.begin(), file_info.end(), [](const file_info_t& x, const file_info_t& y)
    {
        return x.first < y.first;
    });

    LL_INFOS("LLDiskCache") << "Purging cache to a maximum of " << targetSize << " bytes" << LL_ENDL;
    keep = file_info.size();
    const std::time_t nowTime = std::time(nullptr);
    for (const file_info_t& entry : file_info)
    {
        if (!LLApp::isRunning())
        {
            updateCacheSize(file_size_total - deleted_size_total);
            return;
        }
        if ((file_size_total - deleted_size_total) <= targetSize)
        {
            break;
        }
        std::string base = gDirUtilp->getBaseFileName(entry.second.second, true);
        std::string uuid_as_string;
        if (base.size() >= CACHE_FILENAME_PREFIX.size() + 1u + 36u)
        {
            uuid_as_string = base.substr(CACHE_FILENAME_PREFIX.size() + 1u, 36u);
        }
        if (!uuid_as_string.empty() && skipSnapshot.find(uuid_as_string) != skipSnapshot.end())
        {
            boost::filesystem::last_write_time(entry.second.second, nowTime, ec);
            ++skip;
            continue;
        }
        boost::filesystem::remove(entry.second.second, ec);
        if (!ec.failed())
        {
            deleted_size_total += entry.second.first;
            ++del;
            --keep;
        }
        else
        {
            LL_WARNS("LLDiskCache") << "Failed to delete cache file " << entry.second.second << ": " << ec.message() << LL_ENDL;
        }
    }
    auto end_time = std::chrono::high_resolution_clock::now();
    auto execute_time = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();
#endif

    const uintmax_t newCacheSize = updateCacheSize(file_size_total - deleted_size_total);
    LL_INFOS("LLDiskCache") << "Total dir size after purge is " << newCacheSize << LL_ENDL;
    LL_INFOS("LLDiskCache") << "Cache purge took " << execute_time << " ms to execute for " << scanned_count
                            << " files (sparse=" << sparse_files << ")" << LL_ENDL;
    LL_INFOS("LLDiskCache") << "Deleted: " << del << " Skipped: " << skip << " Kept: " << keep << LL_ENDL;
    LL_INFOS("LLDiskCache") << "Total of " << deleted_size_total << " bytes removed." << LL_ENDL;
}

const std::string LLDiskCache::metaDataToFilepath(const LLUUID& id, LLAssetType::EType at)
{
    // <FS:Ansariel> Store assets in subfolders
    char id_string[UUID_STR_LENGTH]{};
    id.toStringFast(id_string);
    return llformat("%s%s%c%s%s_%s_0.asset",
                    sCacheDir.c_str(),
                    gDirUtilp->getDirDelimiter().c_str(),
                    id_string[0],
                    gDirUtilp->getDirDelimiter().c_str(),
                    CACHE_FILENAME_PREFIX.c_str(),
                    id_string);
    // </FS:Ansariel>
}

const std::string LLDiskCache::getCacheInfo()
{
    LL_PROFILE_ZONE_SCOPED; // <FS:Beq/> add some instrumentation
    std::ostringstream cache_info;

    const uintmax_t maxBytes = mMaxSizeBytes.load(std::memory_order_relaxed);
    const F32 max_in_mb = static_cast<F32>(maxBytes) / (1024.0f * 1024.0f);
    // <FS:Beq> stall prevention. Use tracked estimate when scanned; otherwise fast scan.
    const uintmax_t usedBytes = mHasScanned.load(std::memory_order_acquire)
        ? getEstimatedBytes()
        : dirFileSize(sCacheDir);
    const F32 percent_used = (maxBytes > 0)
        ? (static_cast<F32>(usedBytes) / static_cast<F32>(maxBytes)) * 100.0f
        : 0.0f;
    // </FS:Beq>
    cache_info << std::fixed;
    cache_info << std::setprecision(1);
    cache_info << "Max size " << max_in_mb << " MB ";
    cache_info << "(" << percent_used << "% used)";

    return cache_info.str();
}

// <FS:Beq> Copy static items into cache and add to the skip list that prevents their purging
void LLDiskCache::prepopulateCacheWithStatic()
{
    std::unordered_set<std::string> newSkipSet;

    std::vector<std::string> from_folders;
    from_folders.emplace_back(gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "fs_static_assets"));
#ifdef OPENSIM
    from_folders.emplace_back(gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "static_assets"));
#endif

    for (const auto& from_folder : from_folders)
    {
        if (gDirUtilp->fileExists(from_folder))
        {
            auto assets_to_copy = gDirUtilp->getFilesInDir(from_folder);
            for (auto from_asset_file : assets_to_copy)
            {
                from_asset_file = from_folder + gDirUtilp->getDirDelimiter() + from_asset_file;
                // we store static assets as UUID.asset_type the asset_type is not used in the current simple cache format
                auto uuid_as_string{ gDirUtilp->getBaseFileName(from_asset_file, true) };
                LLUUID uuid{ uuid_as_string };
                auto to_asset_file = metaDataToFilepath(uuid, LLAssetType::AT_UNKNOWN);
                if (!gDirUtilp->fileExists(to_asset_file))
                {
                    if (mEnableCacheDebugInfo)
                    {
                        LL_INFOS("LLDiskCache") << "Copying static asset " << from_asset_file << " to cache from " << from_folder << LL_ENDL;
                    }
                    if (!LLFile::copy(from_asset_file, to_asset_file))
                    {
                        LL_WARNS("LLDiskCache") << "Failed to copy " << from_asset_file << " to " << to_asset_file << LL_ENDL;
                    }
                }
                if (newSkipSet.insert(uuid_as_string).second && mEnableCacheDebugInfo)
                {
                    LL_INFOS("LLDiskCache") << "Adding " << uuid_as_string << " to skip list" << LL_ENDL;
                }
            }
        }
    }

    std::lock_guard<std::mutex> lock(mConfigMutex);
    mSkipSet = std::move(newSkipSet);
}
// </FS:Beq>

void LLDiskCache::clearCache()
{
    std::lock_guard<std::mutex> purgeLock(mPurgeMutex);
    LL_INFOS("LLDiskCache") << "clearing cache " << sCacheDir << LL_ENDL;

#if LL_WINDOWS
    const std::wstring cache_path(ll_convert<std::wstring>(sCacheDir));
    std::vector<DiskCacheScanEntry> entries;
    uintmax_t ignoredBytes = 0u;
    U64 ignoredSparse = 0u;
    (void)scanCacheDirectoryWin32(cache_path, true, false, entries, ignoredBytes, ignoredSparse);
    for (const DiskCacheScanEntry& entry : entries)
    {
        if (::DeleteFileW(entry.path.c_str()) == 0)
        {
            const DWORD err = ::GetLastError();
            if (err != ERROR_FILE_NOT_FOUND)
            {
                LL_WARNS("LLDiskCache") << "Failed to delete cache file "
                                        << ll_convert<std::string>(entry.path) << " (winerr " << err << ")" << LL_ENDL;
            }
        }
    }
#else
    boost::system::error_code ec;
    std::string cache_path(sCacheDir);
    if (boost::filesystem::is_directory(cache_path, ec) && !ec.failed())
    {
        boost::filesystem::recursive_directory_iterator iter(cache_path, ec);
        while (iter != boost::filesystem::recursive_directory_iterator() && !ec.failed())
        {
            if (boost::filesystem::is_regular_file(*iter, ec) && !ec.failed())
            {
                if ((*iter).path().string().find(CACHE_FILENAME_PREFIX) != std::string::npos)
                {
                    boost::filesystem::remove(*iter, ec);
                    if (ec.failed())
                    {
                        LL_WARNS("LLDiskCache") << "Failed to delete cache file " << *iter << ": " << ec.message() << LL_ENDL;
                    }
                }
            }
            iter.increment(ec);
        }
    }
#endif

    mStoredCacheSize.store(0u, std::memory_order_relaxed);
    mEstimatedBytes.store(0, std::memory_order_relaxed);
    mHasScanned.store(false, std::memory_order_release);
    mForceScan.store(false, std::memory_order_relaxed);

    LL_INFOS("LLDiskCache") << "prepopulating new cache " << LL_ENDL;
    prepopulateCacheWithStatic();
    LL_INFOS("LLDiskCache") << "Cleared cache " << sCacheDir << LL_ENDL;
}

void LLDiskCache::removeOldVFSFiles()
{
    //VFS files won't be created, so consider removing this code later
    static const char CACHE_FORMAT[] = "inv.llsd";
    static const char DB_FORMAT[] = "db2.x";

    boost::system::error_code ec;
#if LL_WINDOWS
    std::wstring cache_path(ll_convert<std::wstring>(gDirUtilp->getExpandedFilename(LL_PATH_CACHE, "")));
#else
    std::string cache_path(gDirUtilp->getExpandedFilename(LL_PATH_CACHE, ""));
#endif
    if (boost::filesystem::is_directory(cache_path, ec) && !ec.failed())
    {
        boost::filesystem::directory_iterator iter(cache_path, ec);
        while (iter != boost::filesystem::directory_iterator() && !ec.failed())
        {
            if (boost::filesystem::is_regular_file(*iter, ec) && !ec.failed())
            {
                if (((*iter).path().string().find(CACHE_FORMAT) != std::string::npos) ||
                    ((*iter).path().string().find(DB_FORMAT) != std::string::npos))
                {
                    boost::filesystem::remove(*iter, ec);
                    if (ec.failed())
                    {
                        LL_WARNS() << "Failed to delete cache file " << *iter << ": " << ec.message() << LL_ENDL;
                    }
                }
            }
            iter.increment(ec);
        }
    }
}

uintmax_t LLDiskCache::updateCacheSize(const uintmax_t newsize)
{
    mStoredCacheSize.store(newsize, std::memory_order_relaxed);
    mEstimatedBytes.store(static_cast<S64>(newsize), std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(mConfigMutex);
        mLastScanTime = system_clock::now();
        mLastFullScanSteady = steady_clock::now();
    }
    mHasScanned.store(true, std::memory_order_release);
    return newsize;
}

uintmax_t LLDiskCache::dirFileSize(const std::string& dir, bool force)
{
    using namespace std::chrono;
    const seconds cache_duration{ 120 };

    if (!force && mHasScanned.load(std::memory_order_acquire))
    {
        bool recent = false;
        {
            std::lock_guard<std::mutex> lock(mConfigMutex);
            recent = duration_cast<seconds>(system_clock::now() - mLastScanTime) < cache_duration;
        }
        if (recent)
        {
            const uintmax_t cached = mStoredCacheSize.load(std::memory_order_relaxed);
            LL_DEBUGS("LLDiskCache") << "Using cached result: " << cached << LL_ENDL;
            return cached;
        }
    }

    uintmax_t total_file_size = 0u;

#if LL_WINDOWS
    std::vector<DiskCacheScanEntry> unusedEntries;
    U64 unusedSparse = 0u;
    const std::wstring dir_path(ll_convert<std::wstring>(dir));
    (void)scanCacheDirectoryWin32(dir_path, false, false, unusedEntries, total_file_size, unusedSparse);
#else
    boost::system::error_code ec;
    std::string dir_path(dir);
    if (boost::filesystem::is_directory(dir_path, ec) && !ec.failed())
    {
        boost::filesystem::recursive_directory_iterator iter(dir_path, ec);
        while (iter != boost::filesystem::recursive_directory_iterator() && !ec.failed())
        {
            if (boost::filesystem::is_regular_file(*iter, ec) && !ec.failed())
            {
                if ((*iter).path().string().find(CACHE_FILENAME_PREFIX) != std::string::npos)
                {
                    uintmax_t file_size = boost::filesystem::file_size(*iter, ec);
                    if (!ec.failed())
                    {
                        total_file_size += file_size;
                    }
                }
            }
            iter.increment(ec);
        }
    }
#endif

    return updateCacheSize(total_file_size);
}

LLPurgeDiskCacheThread::LLPurgeDiskCacheThread() :
    LLThread("PurgeDiskCacheThread", nullptr)
{
}

void LLPurgeDiskCacheThread::run()
{
#if LL_WINDOWS
    (void)::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
    constexpr std::chrono::seconds CHECK_INTERVAL{60};

    while (LLApp::instance()->sleep(CHECK_INTERVAL))
    {
        LLDiskCache::instance().purgeIfNeeded();
    }
}
