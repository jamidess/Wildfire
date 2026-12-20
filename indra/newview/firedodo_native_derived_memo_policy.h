// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable exact scalar key. Physical identity is supplied only by the cache's
// authenticated current publication; this metadata grants no GPU permission.
#pragma once
#include "firedodo_native_sky_texture.h"
#include "firedodo_native_texture_mip_policy.h"
#include <cstdint>
#include <cstring>
#include <limits>
#include <tuple>

namespace firedodo_native
{
inline bool nativeDerivedMemoCanRelease(std::size_t liveOutputs, std::uint64_t liveBytes,
    std::size_t retainedOutputs, std::uint64_t retainedBytes, bool hasJobs) noexcept
{
    return !hasJobs && retainedOutputs <= 16 && liveOutputs == retainedOutputs && liveBytes == retainedBytes;
}
inline bool sameNativeDerivedMemoBaseBytes(const SkyTextureSnapshot& source, const SkyTextureSnapshot& publication) noexcept
{
    return source.validate() == SkyTextureCheck::Ready && publication.validate() == SkyTextureCheck::Ready &&
        source.resource == publication.resource && source.revision == publication.revision &&
        source.format == SkyTextureFormat::LinearRGBA8 && publication.format == source.format &&
        source.mips.size() == 1 && publication.mips.size() == 1 &&
        source.mips[0].width == publication.mips[0].width && source.mips[0].height == publication.mips[0].height &&
        source.mips[0].bytes.size() == publication.mips[0].bytes.size() &&
        !std::memcmp(source.mips[0].bytes.data(), publication.mips[0].bytes.data(), source.mips[0].bytes.size());
}
struct NativeDerivedMipMemoPhysical
{
    std::uint64_t owner = 0, epoch = 0, serial = 0, resource = 0, revision = 0;
};
struct NativeDerivedMipMemoKey
{
    NativeDerivedMipMemoPhysical physical{};
    std::uint64_t epoch = 0, generation = 0, resource = 0, revision = 0;
    SkyTextureRole role = SkyTextureRole::Environment;
    SkyTextureFormat format = SkyTextureFormat::LinearRGBA8;
    SkyTextureWrap u = SkyTextureWrap::Clamp, v = SkyTextureWrap::Clamp;
    SkyTextureFilter filter = SkyTextureFilter::Linear;
    bool hasLastMip = false;
    std::uint32_t lastMip = 0, width = 0, height = 0, sourceLevels = 0;
    unsigned conversion = 0;
    NativeTextureMipMode mipMode = NativeTextureMipMode::SingleLevel;
    friend bool operator==(const NativeDerivedMipMemoKey& a, const NativeDerivedMipMemoKey& b) noexcept
    {
        return std::tie(a.physical.owner,a.physical.epoch,a.physical.serial,a.physical.resource,a.physical.revision,
            a.epoch,a.generation,a.resource,a.revision,a.role,a.format,a.u,a.v,a.filter,a.hasLastMip,a.lastMip,
            a.width,a.height,a.sourceLevels,a.conversion,a.mipMode) ==
            std::tie(b.physical.owner,b.physical.epoch,b.physical.serial,b.physical.resource,b.physical.revision,
            b.epoch,b.generation,b.resource,b.revision,b.role,b.format,b.u,b.v,b.filter,b.hasLastMip,b.lastMip,
            b.width,b.height,b.sourceLevels,b.conversion,b.mipMode);
    }
};
inline bool makeNativeDerivedMipMemoKey(const SkyTextureSnapshot& source, NativeDerivedMipMemoPhysical physical,
    std::uint64_t epoch, std::uint64_t generation, unsigned conversion, NativeTextureMipMode mode,
    NativeDerivedMipMemoKey& output) noexcept
{
    const auto valid = [](std::uint64_t value) { return value && value != (std::numeric_limits<std::uint64_t>::max)(); };
    if (!valid(epoch) || !valid(generation) || !valid(physical.owner) || !valid(physical.epoch) ||
        !valid(physical.serial) || !valid(physical.resource) || !valid(physical.revision) || physical.epoch != epoch ||
        !valid(source.resource) || !valid(source.revision) || source.validate() != SkyTextureCheck::Ready ||
        source.format != SkyTextureFormat::LinearRGBA8 || source.mips.size() != 1 || conversion != 1 ||
        mode != NativeTextureMipMode::FullChainAreaBox) return false;
    NativeDerivedMipMemoKey key;
    key.physical = physical; key.epoch = epoch; key.generation = generation;
    key.resource = source.resource; key.revision = source.revision;
    key.role = source.role; key.format = source.format; key.u = source.u; key.v = source.v; key.filter = source.filter;
    key.hasLastMip = source.lastMip.has_value(); key.lastMip = source.lastMip ? *source.lastMip : 0;
    key.width = source.mips[0].width; key.height = source.mips[0].height;
    key.sourceLevels = static_cast<std::uint32_t>(source.mips.size()); key.conversion = conversion; key.mipMode = mode;
    output = key; return true;
}
}
