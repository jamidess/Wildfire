// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cstdint>

// Reusable across alpha passes/frames on one render thread. Two independent
// entries cover the stable global simple and normal/specular resolve shaders.
// Cache only validated reads, never failures. Context revision prevents reuse
// after a context switch/recreation even when the native handle is recycled.
class FiredodoAlphaSamplerCache
{
public:
    using Units = std::array<int, 6>;
    struct Key
    {
        const void* shader = nullptr;
        const void* context = nullptr;
        unsigned program = 0;
        std::uint64_t revision = 0;
        unsigned count = 0;
        std::uint64_t contextRevision = 0;
        bool operator==(const Key& other) const
        {
            return shader == other.shader && context == other.context &&
                program == other.program && revision == other.revision && count == other.count &&
                contextRevision == other.contextRevision;
        }
        bool valid() const { return shader && context && program && (count == 5 || count == 6); }
    };
    enum class Result { Cached, Loaded, Invalid };
    // Bit positions are shared with the opt-in telemetry. Differences overlap:
    // one miss may change both the program and its uniform revision.
    enum Miss : unsigned { Slot, InvalidKey, Empty, Shader, Context, Program,
                           UniformRevision, SamplerCount, ContextRevision, MissCount };
    struct Diagnostic
    {
        unsigned reasons = 0;
        bool comparable = false;
        Units previousUnits{};
    };
    FiredodoAlphaSamplerCache() = default;
    FiredodoAlphaSamplerCache(const FiredodoAlphaSamplerCache&) = delete;
    FiredodoAlphaSamplerCache& operator=(const FiredodoAlphaSamplerCache&) = delete;
    bool matches(unsigned slot, const Key& key) const
    { return slot < mEntries.size() && key.valid() && mEntries[slot].valid && mEntries[slot].key == key; }

    // Pure observation before get(): never queries GL or changes cache state.
    Diagnostic diagnose(unsigned slot, const Key& key) const
    {
        Diagnostic result;
        if (slot >= mEntries.size()) { result.reasons = 1u << Slot; return result; }
        if (!key.valid()) { result.reasons = 1u << InvalidKey; return result; }
        const auto& entry = mEntries[slot];
        if (!entry.valid) { result.reasons = 1u << Empty; return result; }
        const auto& old = entry.key;
        if (old.shader != key.shader) result.reasons |= 1u << Shader;
        if (old.context != key.context) result.reasons |= 1u << Context;
        if (old.program != key.program) result.reasons |= 1u << Program;
        if (old.revision != key.revision) result.reasons |= 1u << UniformRevision;
        if (old.count != key.count) result.reasons |= 1u << SamplerCount;
        if (old.contextRevision != key.contextRevision) result.reasons |= 1u << ContextRevision;
        result.comparable = (result.reasons & ~(1u << UniformRevision)) == 0;
        if (result.comparable) result.previousUnits = entry.units;
        return result;
    }

    template<typename Read>
    Result get(unsigned slot, const Key& key, Read read, Units& units)
    {
        if (slot >= mEntries.size()) return Result::Invalid;
        auto& entry = mEntries[slot];
        if (!key.valid()) { entry.valid = false; return Result::Invalid; }
        if (matches(slot, key)) { units = entry.units; return Result::Cached; }
        entry.valid = false;
        Units candidate; candidate.fill(-1);
        if (!read(candidate)) return Result::Invalid;
        entry.key = key; entry.units = candidate; entry.valid = true;
        units = candidate;
        return Result::Loaded;
    }
private:
    struct Entry { bool valid = false; Key key; Units units{}; };
    std::array<Entry, 2> mEntries{};
};
