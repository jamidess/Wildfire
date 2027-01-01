// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_generated_lod_internal.h
 * @brief Round 28: generated avatar LODs: slice level cache, per-avatar levels and telemetry.
 */

#pragma once

#include "firedodo_d3d12_avatar_generated_lod_policy_internal.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

class LLUUID;

namespace firedodo_d3d12_avatar_generated_lod
{
// Setting FiredodoAvatarGeneratedLods, or FIREDODO_AVATAR_GENERATED_LODS=1 in the environment.
bool generatedLodsRequested() noexcept;

// Latched once per frame by beginFrame; every caller of a frame sees the same answer.
bool activeThisFrame() noexcept;

// Round 61 (Gap G3): Sloppy simplification fallback status and cumulative telemetry.
bool sloppyFallbackEnabled() noexcept;
void querySloppyFallbackTelemetry(std::uint64_t& outBuilds, std::uint64_t& outTrisSaved) noexcept;
// Round 65 (ARCH C4 / Gap G11-G12): GPU-pressure-coupled global step feedback signal & telemetry.
bool gpuFeedbackEnabled() noexcept;
void setFrameGpuPressureSignal(bool gpuUnderPressure, bool gpuRecovered) noexcept;
void queryGpuFeedbackTelemetry(std::uint64_t& outGpuSteps) noexcept;

// Called once per frame before the crowd prepass (render thread). Takes finished worker results,
// trims the cache to its byte budget and logs the [D3D12GeneratedLod] line.
void beginFrame(std::uint32_t frameNum) noexcept;

// Vertex buffer range of one rigged slice. Index values are vertex buffer values, so the slice
// vertex of an index is (value - vStart).
struct SliceSource
{
    struct HiddenRange
    {
        std::uint32_t vStart = 0u; // inclusive vertex buffer range
        std::uint32_t vEnd = 0u;
    };
    const float* pos4 = nullptr;  // slice vertex 0, 16-byte stride
    const float* norm4 = nullptr; // optional, 16-byte stride
    const std::uint16_t* indices16 = nullptr;
    const std::uint32_t* indices32 = nullptr;
    std::uint32_t vStart = 0u;
    std::uint32_t vCount = 0u;
    std::uint32_t iCount = 0u;
    const HiddenRange* hidden = nullptr;
    std::size_t hiddenCount = 0u;
};

// Content key of a slice: the mesh asset, the counts, sampled positions and indices and the hidden
// ranges. Instances of one mesh face share it, so they share the generated levels.
std::uint64_t sliceContentKey(const LLUUID& meshId, const SliceSource& src) noexcept;

enum class EntryState : std::uint8_t
{
    Missing,
    Pending,
    Ready,
    Failed
};

// One resolved level of a ready entry. Level 0 means the source.
struct LevelView
{
    std::uint8_t level = 0u;
    std::uint32_t keptCount = 0u;
    std::uint32_t indexCount = 0u;
    const std::uint16_t* kept16 = nullptr; // slice-local source vertex per compact vertex
    const std::uint32_t* kept32 = nullptr;
    const std::uint16_t* indices16 = nullptr; // compact triangle list
    const std::uint32_t* indices32 = nullptr;
};

struct SliceLookup
{
    EntryState state = EntryState::Missing;
    LevelTriangles levelTriangles{}; // generated counts when ready, otherwise an estimate
    LevelView view{};                // the desired level when ready
};

// Render thread. Marks the entry used this frame.
SliceLookup lookupSlice(std::uint64_t key, std::uint8_t desiredLevel, std::uint32_t sourceTriangles,
                        std::uint32_t frameNum) noexcept;

// Copies the slice into a job for the worker threads when this frame's snapshot allowance and the
// queue have room. Returns false when the request has to wait for a later frame.
bool requestSlice(std::uint64_t key, const SliceSource& src, std::uint32_t frameNum) noexcept;

// Round 28b: a slice is reducible when the generator simplifies it: it has a content key, at
// least kMinGeneratedSliceTriangles and a build that did not fail. Only reducible triangles count
// toward the global limit.
inline bool isReducibleSlice(std::uint64_t key, std::uint32_t sourceTriangles, EntryState state) noexcept
{
    return key != 0u && sourceTriangles >= kMinGeneratedSliceTriangles && state != EntryState::Failed;
}

// Harvest bookkeeping, once per slice and frame (repeat calls for a slice key are ignored).
// waitingOnGenerator: the slice can be simplified but its levels are not built yet.
void noteAvatarSlice(std::uint32_t avatarId, std::uint64_t sliceKey, const LevelTriangles& tris, bool reducible,
                     bool waitingOnGenerator, std::uint32_t frameNum) noexcept;

// Round 32: the per-frame slice sets of noteAvatarSlice and noteDrawnSlice. A flat table with a
// generation stamp per slot: an insert allocates nothing once the table has grown, and clear() only
// starts a new generation. Two std::unordered_set allocated a node per replayed slice and frame.
// Round 35: one occupancy bit per slot, like the flat stamp tables of Round 34. An insert reads the
// bit, which stays in the cache, and reads a slot only when it holds a key; an insert into a free slot
// writes the slot without reading it first.
class FrameKeySet
{
public:
    // True when the key was not inserted since the last clear(), like unordered_set::insert().second.
    bool insert(std::uint64_t key)
    {
        if ((mCount + 1u) * 2u > mSlots.size())
        {
            grow();
        }
        return place(key);
    }

    void clear() noexcept
    {
        mCount = 0u;
        if (++mGeneration == 0u)
        {
            for (Slot& slot : mSlots)
            {
                slot.generation = 0u;
            }
            for (OccupancyWord& word : mOccupancy)
            {
                word.generation = 0u;
            }
            mGeneration = 1u;
        }
    }

    std::size_t size() const noexcept { return mCount; }

private:
    struct Slot
    {
        std::uint64_t key = 0u;
        std::uint32_t generation = 0u; // the slot holds a key when this is mGeneration
    };

    // Round 35: the bits of 64 slots. They count only while the word's generation is mGeneration, so
    // clear() stays O(1). A bit is set exactly when its slot's generation is mGeneration.
    struct OccupancyWord
    {
        std::uint64_t bits = 0u;
        std::uint32_t generation = 0u;
    };

    static std::size_t home(std::uint64_t key) noexcept
    {
        key ^= key >> 30u;
        key *= 0xBF58476D1CE4E5B9ULL;
        key ^= key >> 27u;
        key *= 0x94D049BB133111EBULL;
        key ^= key >> 31u;
        return static_cast<std::size_t>(key);
    }

    bool occupied(std::size_t i) const noexcept
    {
        const OccupancyWord& word = mOccupancy[i >> 6u];
        return word.generation == mGeneration && ((word.bits >> (i & 63u)) & 1u) != 0u;
    }

    void markOccupied(std::size_t i) noexcept
    {
        OccupancyWord& word = mOccupancy[i >> 6u];
        if (word.generation != mGeneration)
        {
            word.bits = 0u;
            word.generation = mGeneration;
        }
        word.bits |= std::uint64_t{1u} << (i & 63u);
    }

    // At most half the slots are used, so the probe always ends.
    bool place(std::uint64_t key) noexcept
    {
        const std::size_t mask = mSlots.size() - 1u;
        for (std::size_t i = home(key) & mask;; i = (i + 1u) & mask)
        {
            if (!occupied(i))
            {
                Slot& slot = mSlots[i];
                slot.key = key;
                slot.generation = mGeneration;
                markOccupied(i);
                ++mCount;
                return true;
            }
            if (mSlots[i].key == key)
            {
                return false;
            }
        }
    }

    // Doubles the table (a power of two, at least 256 slots) and keeps this generation's keys.
    void grow()
    {
        std::vector<Slot> previous(std::max<std::size_t>(256u, mSlots.size() * 2u));
        previous.swap(mSlots);
        const std::uint32_t previousGeneration = mGeneration;
        mOccupancy.assign(mSlots.size() / 64u, OccupancyWord{});
        mGeneration = 1u;
        mCount = 0u;
        for (const Slot& slot : previous)
        {
            if (slot.generation == previousGeneration)
            {
                place(slot.key);
            }
        }
    }

    std::vector<Slot> mSlots;
    std::vector<OccupancyWord> mOccupancy;
    std::uint32_t mGeneration = 1u;
    std::size_t mCount = 0u;
};

// Round 28b: why a drawn slice of another avatar is at its packed level (telemetry; the
// [D3D12GeneratedLod] line breaks level-0 triangles down by it).
enum class DrawnReason : std::uint8_t
{
    Generated,   // packed below the source
    Chosen0,     // the avatar's level is 0 (near)
    Small,       // below kMinGeneratedSliceTriangles
    NoKey,       // source range not readable yet
    Waiting,     // levels requested or being built
    Failed,      // the builder could not simplify it
    NoReduction, // the error limits kept the desired level at the source
    Deferred,    // the switch to a built level waits (budget, arena, async load, retry frame)
    Classic      // system body or no skin: never simplified
};
inline constexpr std::size_t kDrawnReasonCount = 9u;

// readyLevel: the resolved desired level of a ready entry (0 = the source).
inline DrawnReason classifyDrawnSlice(std::uint8_t packedLevel, bool simplifiable, std::uint32_t sourceTriangles,
                                      std::uint64_t key, std::uint8_t desiredLevel, EntryState state,
                                      std::uint8_t readyLevel) noexcept
{
    if (!simplifiable)
    {
        return DrawnReason::Classic;
    }
    if (packedLevel != 0u)
    {
        return DrawnReason::Generated;
    }
    if (sourceTriangles < kMinGeneratedSliceTriangles)
    {
        return DrawnReason::Small;
    }
    if (key == 0u)
    {
        return DrawnReason::NoKey;
    }
    if (desiredLevel == 0u)
    {
        return DrawnReason::Chosen0;
    }
    switch (state)
    {
    case EntryState::Failed:
        return DrawnReason::Failed;
    case EntryState::Ready:
        return readyLevel == 0u ? DrawnReason::NoReduction : DrawnReason::Deferred;
    case EntryState::Missing:
    case EntryState::Pending:
    default:
        return DrawnReason::Waiting;
    }
}

// First appearance of an avatar (no packed slices yet): true while it should stay unpacked so its
// slices can pack their generated levels directly, at most kMaxArrivalWaitFrames per arrival.
bool shouldWaitForGeneratedLevels(std::uint32_t avatarId, std::uint32_t frameNum) noexcept;
// Round 28b: true when shouldWaitForGeneratedLevels held a slice of the avatar back this frame, so
// part of its outfit is missing from the frame (the outfit hold in cutover_scene.cpp).
bool isAwaitingGeneratedLevels(std::uint32_t avatarId, std::uint32_t frameNum) noexcept;

// A slice handed to a whole-avatar async load keeps the level it joined with until the load
// commits; a changed slice would restart the load. Pins expire a few frames after the last call.
void pinSliceLevel(std::uint64_t sliceKey, std::uint8_t level, std::uint32_t frameNum) noexcept;
bool pinnedSliceLevel(std::uint64_t sliceKey, std::uint32_t frameNum, std::uint8_t& level) noexcept;
void noteDrawnSlice(std::uint64_t sliceKey, std::uint8_t level, std::uint32_t verts, std::uint32_t tris,
                    DrawnReason reason, std::uint32_t frameNum) noexcept;
void noteLevelSwitch(bool deferred) noexcept;
// Round 28b: the per-frame switch allowance (kMaxLevelSwitchesPerFrame). Call last, once every
// other condition of a switch holds; true takes a share of this frame's allowance.
bool admitLevelSwitch(std::uint32_t switchVerts, std::uint32_t frameNum) noexcept;

// Crowd prepass: the level of another avatar for this frame from its screen pixels per meter
// (0 when unknown: drawn as near), the view height and last frame's slice totals. An avatar that
// is not drawn in the main view (culled or suppressed) keeps its level.
std::uint8_t selectAvatarLevel(std::uint32_t avatarId, float pxPerMeter, float viewHeightPx, std::uint32_t frameNum,
                               bool drawnInMainView, float avatarDistMeters = -1.0f) noexcept;
// Drawn-to-source triangle ratio for this avatar's last chosen generated LOD level in [0.05, 1.0].
// Returns 1.0 when unknown, level 0, or Generated LODs are inactive.
float queryAvatarDrawnRatio(std::uint32_t avatarId) noexcept;
// After all avatars of the frame: updates the global step.
void endAvatarSelection(std::uint32_t frameNum) noexcept;

// calcLOD: creator LOD to load for a rigged attachment of another avatar. Round 29: from the viewer
// frames since the avatar was last near 3D (LLVOAvatar::framesSinceD3D12Near3D), so the near LOD
// stays for kSourceLodNearDwellFrames after it.
std::int32_t sourceLodForRiggedAttachment(const LLUUID& meshId, std::uint32_t framesSinceNear3D) noexcept;
// Round 29: calcLOD changed the creator LOD of such an attachment ([D3D12GeneratedLod] sourceLodSwitches).
// Round 37: only a change that drops loaded mesh data; the first LOD is noteSourceLodFirst.
void noteSourceLodSwitch() noexcept;
void noteSourceLodFirst() noexcept;

void shutdownGeneratedLods() noexcept;
} // namespace firedodo_d3d12_avatar_generated_lod
