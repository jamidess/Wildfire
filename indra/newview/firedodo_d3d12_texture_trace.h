// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/** One opt-in D3D12 world texture timeline. Stage names must have static storage. */
#pragma once

#include <cstdint>

class LLUUID;

#if LL_WINDOWS
bool firedodoShouldTraceWorldTextureSelection() noexcept;
bool firedodoHasWorldTextureTrace() noexcept;
void firedodoTraceWorldTextureSelection(const LLUUID& id, std::uint64_t key,
    std::uint32_t localId, std::int32_t faceIndex) noexcept;
void firedodoTraceWorldTextureDemand(const LLUUID& id, std::uint64_t key, std::uint32_t slot) noexcept;
void firedodoTraceWorldTextureFetch(const LLUUID& id, const char* stage,
    std::int32_t discard, std::int32_t detail = 0, std::uint64_t key = 0) noexcept;
#else
inline void firedodoTraceWorldTextureFetch(const LLUUID&, const char*, std::int32_t, std::int32_t = 0,
    std::uint64_t = 0) noexcept {}
#endif
