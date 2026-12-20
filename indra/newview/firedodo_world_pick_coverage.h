// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * CPU coverage for ordinary fetched world textures.
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <utility>

namespace firedodo_native
{
class WorldPickCoverage
{
    enum class Coverage { Unknown, Clear, Covered, Mixed };
    static constexpr std::size_t kByteBudget = 8u * 1024u * 1024u;
    static constexpr unsigned kMaximumExtent = 2048u;
    static inline std::atomic<std::size_t> sMixedBytes{0u};

    struct ReleaseBudget
    {
        std::size_t bytes = 0;
        void operator()(std::uint8_t* data) const noexcept
        {
            delete[] data;
            sMixedBytes.fetch_sub(bytes, std::memory_order_relaxed);
        }
    };

    struct Sampled
    {
        Coverage coverage = Coverage::Unknown;
        unsigned columns = 0, rows = 0;
        std::unique_ptr<std::uint8_t[], ReleaseBudget> bits{nullptr, ReleaseBudget{}};
    };

    static Sampled build(const std::uint8_t* rgba, std::size_t bytes,
                         unsigned width, unsigned height) noexcept
    {
        Sampled result;
        if (!rgba || width < 2u || height < 2u || width > kMaximumExtent || height > kMaximumExtent ||
            (width & (width - 1u)) || (height & (height - 1u)) ||
            bytes != std::size_t{width} * height * 4u)
        {
            return result;
        }

        const auto covered = [rgba, width](unsigned x, unsigned y) {
            return rgba[(std::size_t{y} * width + x) * 4u + 3u] > 32u;
        };
        const bool first = covered(0u, 0u);
        bool mixed = false;
        for (unsigned y = 0; y < height && !mixed; y += 2u)
        {
            for (unsigned x = 0; x < width; x += 2u)
            {
                if (first != covered(x, y))
                {
                    mixed = true;
                    break;
                }
            }
        }
        if (!mixed)
        {
            result.coverage = first ? Coverage::Covered : Coverage::Clear;
            return result;
        }

        result.columns = width / 2u;
        result.rows = height / 2u;
        const std::size_t bitCount = std::size_t{result.columns} * result.rows;
        const std::size_t bitBytes = (bitCount + 7u) / 8u;
        std::size_t used = sMixedBytes.load(std::memory_order_relaxed);
        do
        {
            if (used > kByteBudget - bitBytes) return {};
        }
        while (!sMixedBytes.compare_exchange_weak(used, used + bitBytes, std::memory_order_relaxed));

        auto* bits = new (std::nothrow) std::uint8_t[bitBytes]{};
        if (!bits)
        {
            sMixedBytes.fetch_sub(bitBytes, std::memory_order_relaxed);
            return {};
        }
        result.bits = decltype(result.bits)(bits, ReleaseBudget{bitBytes});
        result.coverage = Coverage::Mixed;
        std::size_t bit = 0;
        for (unsigned y = 0; y < height; y += 2u)
        {
            for (unsigned x = 0; x < width; x += 2u, ++bit)
            {
                if (covered(x, y))
                {
                    bits[bit / 8u] |= static_cast<std::uint8_t>(1u << (bit % 8u));
                }
            }
        }
        return result;
    }

    mutable std::mutex mMutex;
    std::uint64_t mRevision = 0;
    Sampled mCurrent;

public:
    // Retire the old mask at the accepted upload boundary, before validating
    // the new source. A completion from an older attempt cannot replace it.
    std::uint64_t beginUpload()
    {
        Sampled retired;
        std::lock_guard<std::mutex> lock(mMutex);
        std::swap(retired, mCurrent);
        if (++mRevision == 0u) ++mRevision;
        return mRevision;
    }

    void publish(std::uint64_t revision, const std::uint8_t* rgba, std::size_t bytes,
                 unsigned width, unsigned height)
    {
        auto next = build(rgba, bytes, width, height);
        std::lock_guard<std::mutex> lock(mMutex);
        if (revision == mRevision)
        {
            std::swap(next, mCurrent);
        }
    }

    template<class IsCurrent>
    std::optional<bool> sample(float s, float t, IsCurrent isCurrent) const
    {
        if (!std::isfinite(s) || !std::isfinite(t)) return {};
        // A worker holds the lock only to exchange a complete published state.
        std::unique_lock<std::mutex> lock(mMutex, std::try_to_lock);
        if (!lock.owns_lock() || mCurrent.coverage == Coverage::Unknown || !isCurrent()) return {};
        if (mCurrent.coverage != Coverage::Mixed) return mCurrent.coverage == Coverage::Covered;

        const float u = s - std::floor(s);
        const float v = t - std::floor(t);
        const unsigned x = std::min(static_cast<unsigned>(u * mCurrent.columns), mCurrent.columns - 1u);
        const unsigned y = std::min(static_cast<unsigned>(v * mCurrent.rows), mCurrent.rows - 1u);
        const std::size_t bit = std::size_t{y} * mCurrent.columns + x;
        return (mCurrent.bits[bit / 8u] & (1u << (bit % 8u))) != 0u;
    }
};
}
