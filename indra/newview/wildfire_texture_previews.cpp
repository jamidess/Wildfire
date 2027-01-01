// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_texture_previews.cpp
 * @brief See the header.
 */

#include "llviewerprecompiledheaders.h"
#include "wildfire_texture_previews.h"

#include <algorithm>
#include <utility>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace
{
    constexpr char kMark[64] = "WILDFIRE PREVIEWS 1";
    constexpr std::size_t kRowBytes = 20u;

    struct Place
    {
        WildfireTexturePreviews::Id id{};
        WildfireTexturePreviews::Preview preview{};
        std::uint64_t sum = 0u;

        // Of the two before it. One that is just being written, or was only half written when the computer went down,
        // could otherwise pass for whole.
        std::uint64_t sumNow() const
        {
            std::uint64_t now = 14695981039346656037ull;
            for (const std::uint8_t byte : id) now = (now ^ byte) * 1099511628211ull;
            for (const std::uint8_t byte : preview) now = (now ^ byte) * 1099511628211ull;
            return now;
        }
    };

    constexpr std::uint64_t rowAt(std::uint32_t place)
    {
        return sizeof(kMark) + std::uint64_t{place} * kRowBytes;
    }

    constexpr std::uint64_t placeAt(std::uint32_t place)
    {
        return rowAt(WildfireTexturePreviews::kPlaces) + std::uint64_t{place} * sizeof(Place);
    }

    OVERLAPPED at(std::uint64_t offset)
    {
        OVERLAPPED where{};
        where.Offset = static_cast<DWORD>(offset);
        where.OffsetHigh = static_cast<DWORD>(offset >> 32u);
        return where;
    }

    bool readAt(HANDLE file, std::uint64_t offset, void* data, std::size_t bytes)
    {
        OVERLAPPED where = at(offset);
        DWORD got = 0u;
        return file && ::ReadFile(file, data, static_cast<DWORD>(bytes), &got, &where) && got == bytes;
    }

    bool writeAt(HANDLE file, std::uint64_t offset, const void* data, std::size_t bytes)
    {
        OVERLAPPED where = at(offset);
        DWORD written = 0u;
        return file && ::WriteFile(file, data, static_cast<DWORD>(bytes), &written, &where) && written == bytes;
    }

    HANDLE openFile(const std::wstring& path, DWORD access, DWORD ifNotThere)
    {
        // Another viewer may have it open too, and the folder may be cleared.
        const HANDLE file = ::CreateFileW(
            path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, ifNotThere,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        return file != INVALID_HANDLE_VALUE ? file : nullptr;
    }
}

WildfireTexturePreviews::Day WildfireTexturePreviews::today()
{
    return static_cast<Day>(
        std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()).time_since_epoch().count());
}

void WildfireTexturePreviews::open(const std::wstring& path, bool readOnly)
{
    static_assert(sizeof(Row) == kRowBytes && sizeof(Place) == 1064u);
    close();
    const std::unique_lock<std::shared_mutex> files(mFileMutex);
    const std::lock_guard<std::mutex> lock(mMutex);
    if (!readOnly) mWriteFile = openFile(path, GENERIC_WRITE, OPEN_ALWAYS);
    mReadFile = openFile(path, GENERIC_READ, OPEN_EXISTING);

    mRows.assign(kPlaces, Row{});
    char mark[sizeof(kMark)] = {};
    if (!readAt(mReadFile, 0u, mark, sizeof(mark)) || std::memcmp(mark, kMark, sizeof(mark)) != 0 ||
        !readAt(mReadFile, rowAt(0u), mRows.data(), kPlaces * kRowBytes))
    {
        mRows.assign(kPlaces, Row{});
        writeAt(mWriteFile, rowAt(0u), mRows.data(), kPlaces * kRowBytes);
        writeAt(mWriteFile, 0u, kMark, sizeof(kMark));
    }
    mPlaceOf.reserve(kPlaces);
    // From the back, so that the file is filled from the front.
    for (std::uint32_t place = kPlaces; place-- != 0u;)
    {
        if (mRows[place].id == Id{} || !mPlaceOf.try_emplace(mRows[place].id, place).second) mFree.push_back(place);
    }
    mSavedAt = std::chrono::steady_clock::now();
    if (mReadFile)
    {
        mReaderStop = false;
        mReaderThread = std::thread([this] { readerLoop(); });
    }
}

void WildfireTexturePreviews::close()
{
    std::thread readerToJoin;
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        mReaderStop = true;
        mPrefetchQueue.clear();
        mPendingSet.clear();
        mReadyCache.clear();
        mReadyOrder.clear();
        if (mReaderThread.joinable())
        {
            readerToJoin = std::move(mReaderThread);
        }
    }
    mReaderCv.notify_all();
    if (readerToJoin.joinable())
    {
        readerToJoin.join();
    }

    save(true);
    const std::unique_lock<std::shared_mutex> files(mFileMutex);
    const std::lock_guard<std::mutex> lock(mMutex);
    for (void** file : {&mReadFile, &mWriteFile})
    {
        if (*file) ::CloseHandle(std::exchange(*file, nullptr));
    }
    mRows.clear();
    mPlaceOf.clear();
    mFree.clear();
    mRowsChanged = false;
}

bool WildfireTexturePreviews::isOpen() const
{
    const std::lock_guard<std::mutex> lock(mMutex);
    return !mRows.empty();
}

std::size_t WildfireTexturePreviews::size() const
{
    const std::lock_guard<std::mutex> lock(mMutex);
    return mPlaceOf.size();
}

bool WildfireTexturePreviews::has(const Id& id) const
{
    const std::lock_guard<std::mutex> lock(mMutex);
    return mPlaceOf.contains(id);
}

bool WildfireTexturePreviews::read(const Id& id, Preview& preview)
{
    std::uint32_t place = 0u;
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        const auto it = mPlaceOf.find(id);
        if (it == mPlaceOf.end()) return false;
        place = it->second;
        if (const Day day = today(); mRows[place].usedOn != day)
        {
            mRows[place].usedOn = day;
            mRowsChanged = true;
        }
    }
    Place there;
    {
        const std::shared_lock<std::shared_mutex> files(mFileMutex);
        if (!readAt(mReadFile, placeAt(place), &there, sizeof(there))) there.id = {};
    }
    if (there.id != id || there.sum != there.sumNow())
    {
        forget(id); // so that it is written again
        return false;
    }
    preview = there.preview;
    return true;
}

void WildfireTexturePreviews::prefetch(const Id& id)
{
    bool notify = false;
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        if (mReaderStop || mRows.empty() || mPlaceOf.find(id) == mPlaceOf.end() ||
            mReadyCache.find(id) != mReadyCache.end() || mPendingSet.find(id) != mPendingSet.end() ||
            mPrefetchQueue.size() >= kPrefetchQueueMax)
        {
            return;
        }
        mPendingSet.insert(id);
        mPrefetchQueue.push_back(id);
        notify = true;
    }
    if (notify) mReaderCv.notify_one();
}

WildfireTexturePreviews::ReadStatus WildfireTexturePreviews::tryRead(const Id& id, Preview& preview)
{
    bool notify = false;
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        if (const auto readyIt = mReadyCache.find(id); readyIt != mReadyCache.end())
        {
            preview = readyIt->second;
            mReadyCache.erase(readyIt);
            if (const auto placeIt = mPlaceOf.find(id); placeIt != mPlaceOf.end())
            {
                if (const Day day = today(); mRows[placeIt->second].usedOn != day)
                {
                    mRows[placeIt->second].usedOn = day;
                    mRowsChanged = true;
                }
            }
            return ReadStatus::Ready;
        }
        if (mReaderStop || mRows.empty() || mPlaceOf.find(id) == mPlaceOf.end())
        {
            return ReadStatus::Missing;
        }
        if (mPendingSet.find(id) == mPendingSet.end())
        {
            if (mPrefetchQueue.size() >= kPrefetchQueueMax)
            {
                return ReadStatus::Missing;
            }
            mPendingSet.insert(id);
            mPrefetchQueue.push_back(id);
            notify = true;
        }
    }
    if (notify) mReaderCv.notify_one();
    return ReadStatus::Pending;
}

void WildfireTexturePreviews::readerLoop()
{
    for (;;)
    {
        Id id{};
        std::uint32_t place = 0u;
        bool hasPlace = false;
        {
            std::unique_lock<std::mutex> lock(mMutex);
            mReaderCv.wait(lock, [this] { return mReaderStop || !mPrefetchQueue.empty(); });
            if (mReaderStop) return;
            id = mPrefetchQueue.front();
            mPrefetchQueue.pop_front();
            if (const auto it = mPlaceOf.find(id); it != mPlaceOf.end())
            {
                place = it->second;
                hasPlace = true;
            }
            else
            {
                mPendingSet.erase(id);
            }
        }
        if (!hasPlace) continue;

        Place there;
        {
            const std::shared_lock<std::shared_mutex> files(mFileMutex);
            if (!readAt(mReadFile, placeAt(place), &there, sizeof(there))) there.id = {};
        }

        if (there.id != id || there.sum != there.sumNow())
        {
            forget(id);
            const std::lock_guard<std::mutex> lock(mMutex);
            mPendingSet.erase(id);
            continue;
        }

        const std::lock_guard<std::mutex> lock(mMutex);
        mPendingSet.erase(id);
        if (mReaderStop || mPlaceOf.find(id) == mPlaceOf.end()) continue;
        if (mReadyCache.find(id) == mReadyCache.end())
        {
            while (mReadyCache.size() >= kReadyCacheMax && !mReadyOrder.empty())
            {
                const Id oldest = mReadyOrder.front();
                mReadyOrder.pop_front();
                mReadyCache.erase(oldest);
            }
            mReadyOrder.push_back(id);
        }
        mReadyCache[id] = there.preview;
    }
}

void WildfireTexturePreviews::write(const Id& id, const Preview& preview, Day usedOn)
{
    const std::shared_lock<std::shared_mutex> files(mFileMutex);
    if (!mWriteFile || id == Id{}) return;
    std::uint32_t place = 0u;
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        if (const auto it = mPlaceOf.find(id); it != mPlaceOf.end())
        {
            place = it->second;
            mPlaceOf.erase(it); // the place is nobody's until it has been written
        }
        else
        {
            if (mFree.empty()) freeTheOldestLocked();
            place = mFree.back();
            mFree.pop_back();
        }
        mReadyCache.erase(id);
    }
    Place there{id, preview};
    there.sum = there.sumNow();
    const Row row{id, usedOn};
    const bool written = writeAt(mWriteFile, placeAt(place), &there, sizeof(there)) &&
                         writeAt(mWriteFile, rowAt(place), &row, sizeof(row));
    const std::lock_guard<std::mutex> lock(mMutex);
    mRows[place] = written ? row : Row{};
    if (written) mPlaceOf[id] = place;
    else mFree.push_back(place);
}

void WildfireTexturePreviews::forget(const Id& id)
{
    const std::shared_lock<std::shared_mutex> files(mFileMutex);
    std::uint32_t place = 0u;
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        mReadyCache.erase(id);
        const auto it = mPlaceOf.find(id);
        if (it == mPlaceOf.end()) return;
        place = it->second;
        mPlaceOf.erase(it);
        mRows[place] = {};
        mFree.push_back(place);
    }
    const Row none;
    writeAt(mWriteFile, rowAt(place), &none, sizeof(none));
}

void WildfireTexturePreviews::freeTheOldestLocked()
{
    std::vector<std::pair<Day, std::uint32_t>> places; // when it was used, and which
    places.reserve(mPlaceOf.size());
    for (const auto& [id, place] : mPlaceOf) places.emplace_back(mRows[place].usedOn, place);
    const auto kept = places.begin() + kPlaces / 16u;
    std::nth_element(places.begin(), kept, places.end());
    for (auto it = places.begin(); it != kept; ++it)
    {
        const Id gone = mRows[it->second].id;
        mPlaceOf.erase(gone);
        mReadyCache.erase(gone);
        mRows[it->second] = {};
        mFree.push_back(it->second);
    }
    mRowsChanged = true;
}

void WildfireTexturePreviews::save(bool evenIfRecent)
{
    const std::shared_lock<std::shared_mutex> files(mFileMutex);
    if (!mWriteFile) return;
    std::vector<Row> rows;
    {
        const std::lock_guard<std::mutex> lock(mMutex);
        const auto now = std::chrono::steady_clock::now();
        if (!mRowsChanged || (!evenIfRecent && now - mSavedAt < std::chrono::minutes(5))) return;
        rows = mRows;
        mRowsChanged = false;
        mSavedAt = now;
    }
    writeAt(mWriteFile, rowAt(0u), rows.data(), rows.size() * kRowBytes);
}
