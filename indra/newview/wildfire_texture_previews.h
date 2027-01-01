// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_texture_previews.h
 * @brief A tiny version of every picture that was seen lately, all in one file.
 *
 * It is on the screen before the picture itself has been read, and it tells how large that one is. The main thread reads
 * it, so the file stays open, and nobody waits for the disk with the table locked.
 *
 * In the file there is a mark, then a table with a row for every place, then the places. The id of the picture is in its
 * place as well: if the two do not agree, there is no preview, rather than the one of another picture.
 */

#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class WildfireTexturePreviews
{
public:
    using Id = std::array<std::uint8_t, 16>;
    using Preview = std::array<std::uint8_t, 1040>; // what is in there is up to the texture cache
    using Day = std::uint32_t;                      // since 1970
    static constexpr std::uint32_t kPlaces = 131072u; // 142 MB when all are taken

    WildfireTexturePreviews() = default;
    WildfireTexturePreviews(const WildfireTexturePreviews&) = delete;
    WildfireTexturePreviews& operator=(const WildfireTexturePreviews&) = delete;
    ~WildfireTexturePreviews() { close(); }

    // A file that is not there, or not one of ours, begins empty. Its folder has to be there.
    void open(const std::wstring& path, bool readOnly);
    void close();
    bool isOpen() const;

    enum class ReadStatus : std::uint8_t
    {
        Missing = 0u,
        Pending = 1u,
        Ready = 2u
    };

    std::size_t size() const;
    bool has(const Id& id) const;
    bool read(const Id& id, Preview& preview);
    // Non-blocking main-thread API: never performs disk I/O on the caller thread.
    void prefetch(const Id& id);
    ReadStatus tryRead(const Id& id, Preview& preview);
    // One thread at a time. When all places are taken, those that were used longest ago are free again.
    void write(const Id& id, const Preview& preview, Day usedOn = today());
    void forget(const Id& id);
    // Which were used today. It is written every few minutes at most, and by close().
    void saveNowAndThen() { save(false); }

    static Day today();

private:
    struct Row
    {
        Id id{}; // all zero: the place is free
        Day usedOn = 0u;
    };
    struct IdHash
    {
        std::size_t operator()(const Id& id) const noexcept
        {
            std::size_t half = 0u; // the ids are random already
            std::memcpy(&half, id.data(), sizeof(half));
            return half;
        }
    };

    void save(bool evenIfRecent);
    void freeTheOldestLocked();
    void readerLoop();

    static constexpr std::size_t kReadyCacheMax = 4096u;
    static constexpr std::size_t kPrefetchQueueMax = 8192u;

    // For the handles. Shared by whoever reads or writes, alone for opening and closing.
    mutable std::shared_mutex mFileMutex;
    // Two, because Windows lets only one thread at a time use a handle: the main thread must not wait for a write.
    void* mReadFile = nullptr;
    void* mWriteFile = nullptr;

    mutable std::mutex mMutex; // for the rest, and never held while the disk works
    std::vector<Row> mRows;    // empty when it is not open
    std::unordered_map<Id, std::uint32_t, IdHash> mPlaceOf;
    std::vector<std::uint32_t> mFree;
    bool mRowsChanged = false;
    std::chrono::steady_clock::time_point mSavedAt{};

    // Background preview reader state (guarded by mMutex).
    std::condition_variable mReaderCv;
    std::thread mReaderThread;
    bool mReaderStop = true;
    std::deque<Id> mPrefetchQueue;
    std::unordered_set<Id, IdHash> mPendingSet;
    std::unordered_map<Id, Preview, IdHash> mReadyCache;
    std::deque<Id> mReadyOrder;
};
