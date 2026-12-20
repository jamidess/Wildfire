// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "llpluginmessage.h"
#include "llpluginmessageclasses.h"

#include <charconv>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <thread>

namespace firedodo_cef_frame_publication
{
    inline bool enabled()
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_WORLD_MEDIA_CEF");
            return value && std::strcmp(value, "1") == 0;
        }();
        return enabled;
    }

    constexpr std::uint32_t kMaxDimension = 1024;

    struct Ticket
    {
        std::uint32_t epoch = 0;
        std::uint32_t revision = 0;
        std::uint32_t plane = 0;
        bool operator==(const Ticket&) const = default;
        bool valid() const { return epoch != 0 && revision != 0 && plane < 2; }
    };

    struct Mapping
    {
        std::span<std::uint8_t> bytes;
        std::uint32_t epoch = 0;
        std::size_t frameBytes = 0;

        static std::optional<Mapping> attach(std::span<std::uint8_t> storage,
            std::uint32_t width, std::uint32_t height, std::uint32_t epoch)
        {
            if (epoch == 0 || width == 0 || height == 0 || width > kMaxDimension || height > kMaxDimension)
                return {};
            const std::size_t frameBytes = std::size_t(width) * height * 4;
            if (storage.size() != frameBytes * 2) return {};
            return Mapping{storage, epoch, frameBytes};
        }

        std::span<std::uint8_t> plane(std::uint32_t index) const
        {
            return bytes.subspan(index * frameBytes, frameBytes);
        }
    };

    // Accessed only by the plugin's serialized paint/message owner. The viewer can read the
    // published plane at any time until it returns that exact ticket. It cannot see pending.
    class Producer
    {
    public:
        bool bind(Mapping mapping)
        {
            if (mBinding || mapping.epoch <= mLastEpoch) return false;
            mLastEpoch = mapping.epoch;
            mBinding = mapping;
            mRevision = 0;
            mLatestPlane = 0;
            return true;
        }

        void unbind()
        {
            mBinding.reset();
            mFlight.reset();
            mPending.reset();
        }

        std::optional<Ticket> paint(std::span<const std::uint8_t> pixels)
        {
            if (!mBinding || pixels.size() != mBinding->frameBytes ||
                mRevision == (std::numeric_limits<std::uint32_t>::max)()) return {};

            const Ticket frame{mBinding->epoch, ++mRevision, mFlight ? 1u - mFlight->plane : 0u};
            std::memcpy(mBinding->plane(frame.plane).data(), pixels.data(), pixels.size());
            mLatestPlane = frame.plane;
            if (mFlight)
            {
                mPending = frame;
                return {};
            }
            mFlight = frame;
            return mFlight;
        }

        std::optional<Ticket> acknowledge(Ticket ticket)
        {
            if (!mFlight || ticket != *mFlight) return {};
            mFlight = mPending;
            mPending.reset();
            return mFlight;
        }

        std::span<const std::uint8_t> latest() const
        {
            return mBinding && mRevision ? mBinding->plane(mLatestPlane) : std::span<const std::uint8_t>{};
        }

    private:
        std::optional<Mapping> mBinding;
        std::uint32_t mLastEpoch = 0;
        std::uint32_t mRevision = 0;
        std::uint32_t mLatestPlane = 0;
        std::optional<Ticket> mFlight;
        std::optional<Ticket> mPending;
    };

    inline std::optional<U32> strictU32(const LLPluginMessage& message, const char* key)
    {
        if (!message.hasValue(key) || !message.getValueLLSD(key).isString()) return {};
        const std::string text = message.getValue(key);
        if (!text.starts_with("0x") || text.size() < 3 || text.size() > 10) return {};
        U32 value = 0;
        const char* end = text.data() + text.size();
        const auto result = std::from_chars(text.data() + 2, end, value, 16);
        if (result.ec != std::errc{} || result.ptr != end) return {};
        return value;
    }

    inline std::optional<Ticket> decode(const LLPluginMessage& message, std::string_view name)
    {
        if (message.getClass() != LLPLUGIN_MESSAGE_CLASS_MEDIA || message.getName() != name) return {};
        const auto epoch = strictU32(message, "epoch");
        const auto revision = strictU32(message, "revision");
        const auto plane = strictU32(message, "plane");
        if (!epoch || !revision || !plane) return {};
        Ticket ticket{*epoch, *revision, *plane};
        return ticket.valid() ? std::optional<Ticket>(ticket) : std::nullopt;
    }

    inline LLPluginMessage encode(const char* name, Ticket ticket)
    {
        LLPluginMessage message(LLPLUGIN_MESSAGE_CLASS_MEDIA, name);
        message.setValueU32("epoch", ticket.epoch);
        message.setValueU32("revision", ticket.revision);
        message.setValueU32("plane", ticket.plane);
        return message;
    }

}
