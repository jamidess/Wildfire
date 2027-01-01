// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_seen_textures_internal.h
 * @brief Remembers which textures were shown before, and on how many visits.
 *
 * The disk cache used to keep what was read last. One club is 10 GB of textures in five minutes, most of them worn by
 * people who are never met again, so an evening out pushed everything from home out of the cache, and back home every
 * texture was decoded from the start again. A texture that comes back visit after visit is worth more than one that
 * was seen last.
 *
 * It also remembers textures whose files are gone. Otherwise a place that is pushed out every evening would look new
 * every morning and never be kept.
 *
 * test_wildfire_disk_cache_keeps_home.py plays evenings like that against the cache.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace firedodo_d3d12_cutover
{
    // All times are whole minutes since some fixed day.
    template <class Id, class Hash>
    class SeenTextures
    {
        static_assert(std::is_trivially_copyable_v<Id>);

    public:
        static constexpr std::size_t kRemembered = 500000u;
        static constexpr std::uint32_t kNewVisitAfter = 60u;             // this long without it, and it has come back
        static constexpr double kHalfLifeMinutes = 7.0 * 24.0 * 60.0;    // a visit weighs half as much after one week
        static constexpr std::uint32_t kLegacyVisitsCap = 8u;            // cap when upgrading WFSEEN01 rows

        // before: when the file it was read from was written. The same as now for a picture that is new.
        void see(const Id& id, std::uint32_t before, std::uint32_t now)
        {
            Seen& seen = mSeen.try_emplace(id, Seen{before, 1u, 1.0f}).first->second;
            if (now >= seen.last + kNewVisitAfter)
            {
                const double dt = static_cast<double>(now - seen.last);
                const double decayed = static_cast<double>(seen.score) * std::exp2(-dt / kHalfLifeMinutes);
                seen.score = static_cast<float>(decayed + 1.0);
                ++seen.visits;
            }
            seen.last = std::max(seen.last, now);
            if (mSeen.size() > kRemembered + kRemembered / 4u) forgetTheLeastWorth();
        }

        // 0 for what was seen on a single visit. Among the others, the highest is to be kept longest.
        // Uses the exact log-space equivalent of score * 2^(-(T - last) / H):
        //   last + H * log2(score)
        // which preserves exact exponential-decay ordering at any evaluation time T >= last.
        std::uint32_t worth(const Id& id) const
        {
            const auto it = mSeen.find(id);
            return it != mSeen.end() && it->second.visits > 1u ? keptUntil(it->second) : 0u;
        }

        // Last seen minute, or 0 if not remembered.
        std::uint32_t lastSeen(const Id& id) const
        {
            const auto it = mSeen.find(id);
            return it != mSeen.end() ? it->second.last : 0u;
        }

        std::size_t size() const noexcept { return mSeen.size(); }
        void clear() noexcept { mSeen.clear(); }

        std::vector<std::uint8_t> save() const
        {
            std::vector<std::uint8_t> file(sizeof(kMagicV2) + mSeen.size() * sizeof(RowV2));
            std::memcpy(file.data(), kMagicV2, sizeof(kMagicV2));
            std::size_t at = sizeof(kMagicV2);
            for (const auto& [id, seen] : mSeen)
            {
                const RowV2 row{id, seen};
                std::memcpy(file.data() + at, &row, sizeof(row));
                at += sizeof(row);
            }
            return file;
        }

        // Loads both current WFSEEN02 (decayed score) and legacy WFSEEN01 files seamlessly.
        // A file that is not ours, or cut short, counts as nothing seen.
        void load(const std::vector<std::uint8_t>& file, std::uint32_t now)
        {
            mSeen.clear();
            if (file.size() < sizeof(kMagicV2)) return;
            if (std::memcmp(file.data(), kMagicV2, sizeof(kMagicV2)) == 0)
            {
                if ((file.size() - sizeof(kMagicV2)) % sizeof(RowV2) != 0u) return;
                mSeen.reserve((file.size() - sizeof(kMagicV2)) / sizeof(RowV2));
                for (std::size_t at = sizeof(kMagicV2); at < file.size(); at += sizeof(RowV2))
                {
                    RowV2 row{};
                    std::memcpy(&row, file.data() + at, sizeof(row));
                    if (row.seen.visits != 0u && row.seen.last <= now &&
                        std::isfinite(row.seen.score) && row.seen.score >= 1.0f && row.seen.score <= 1e6f)
                    {
                        mSeen.emplace(row.id, row.seen);
                    }
                }
                return;
            }
            if (std::memcmp(file.data(), kMagicV1, sizeof(kMagicV1)) == 0)
            {
                if ((file.size() - sizeof(kMagicV1)) % sizeof(RowV1) != 0u) return;
                mSeen.reserve((file.size() - sizeof(kMagicV1)) / sizeof(RowV1));
                for (std::size_t at = sizeof(kMagicV1); at < file.size(); at += sizeof(RowV1))
                {
                    RowV1 row{};
                    std::memcpy(&row, file.data() + at, sizeof(row));
                    if (row.visits != 0u && row.last <= now)
                    {
                        const float initScore = static_cast<float>(std::min(row.visits, kLegacyVisitsCap));
                        mSeen.emplace(row.id, Seen{row.last, row.visits, initScore});
                    }
                }
            }
        }

    private:
        struct Seen
        {
            std::uint32_t last = 0u;
            std::uint32_t visits = 0u;
            float score = 1.0f;
        };
        struct RowV1
        {
            Id id{};
            std::uint32_t last = 0u;
            std::uint32_t visits = 0u;
        };
        struct RowV2
        {
            Id id{};
            Seen seen{};
        };
        static constexpr char kMagicV1[8] = {'W', 'F', 'S', 'E', 'E', 'N', '0', '1'};
        static constexpr char kMagicV2[8] = {'W', 'F', 'S', 'E', 'E', 'N', '0', '2'};

        static std::uint32_t keptUntil(const Seen& seen) noexcept
        {
            const double s = static_cast<double>(seen.score);
            if (!(s > 1.0)) return seen.last;
            const double bonus = kHalfLifeMinutes * std::log2(s);
            const std::uint64_t total =
                static_cast<std::uint64_t>(seen.last) + static_cast<std::uint64_t>(bonus + 0.5);
            return static_cast<std::uint32_t>(std::min<std::uint64_t>(total, 0xFFFFFFFFull));
        }

        void forgetTheLeastWorth()
        {
            std::vector<std::uint32_t> until;
            until.reserve(mSeen.size());
            for (const auto& [id, seen] : mSeen) until.push_back(keptUntil(seen));
            const auto first = until.begin() + static_cast<std::ptrdiff_t>(until.size() - kRemembered);
            std::nth_element(until.begin(), first, until.end());
            const std::uint32_t kept = *first;
            // Several can share the last minute that is kept: of those, as many go as have to.
            std::size_t tooMany = mSeen.size() - kRemembered;
            for (const bool alsoTheLastMinute : {false, true})
            {
                for (auto it = mSeen.begin(); it != mSeen.end() && tooMany != 0u;)
                {
                    const std::uint32_t mine = keptUntil(it->second);
                    if (mine < kept || (alsoTheLastMinute && mine == kept))
                    {
                        it = mSeen.erase(it);
                        --tooMany;
                    }
                    else ++it;
                }
            }
        }

        std::unordered_map<Id, Seen, Hash> mSeen;
    };
}
