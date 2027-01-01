// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_volume_memory.cpp
 * @brief The meshes of the world: how they are unpacked from what the server sends, and when their arrays are in the memory.
 *
 * What is kept of a face is a PackedFace. Its arrays are opened when somebody asks for the face, and they are closed again when
 * nobody has asked for a while. A face in the hands of a thread that decodes meshes is not in the world yet and is left alone.
 */

#include "linden_common.h"

#include "llvolume.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <tuple>
#include <utility>
#include <vector>

#include "llerror.h"
#include "llmath.h"
#include "llsd.h"
#include "llsdserialize.h"
#include "llvolumeoctree.h"
#include "wildfire_packed_face.h"

namespace
{
    // An avatar with everything it wears is half a million vertices, 30 MB. There is room for the last ones to be looked at.
    constexpr S64 kMostOpenBytes = 512ll << 20;
    constexpr S64 kOpenBytesAfterwards = 384ll << 20;
    constexpr S64 kBytesInAFrame = 8ll << 20; // giving it back to the computer takes 0.2 ms a MB
    constexpr F64 kUnusedForSeconds = 20.0;
    // What the mouse has been on has a tree to find the triangle under it, and a large one takes 70 ms to make again.
    constexpr F64 kUnusedWithTreeForSeconds = 600.0;
    constexpr F64 kSurelyDoneWithAfterSeconds = 2.0;

    struct World
    {
        std::mutex mutex;
        std::vector<LLVolumeFace*> open;
    };
    World& world()
    {
        static World* sWorld = new World; // the last faces may go after everything else that is static
        return *sWorld;
    }

    std::mutex& mutexOf(const LLVolumeFace* face)
    {
        static std::array<std::mutex, 16>* sMutexes = new std::array<std::mutex, 16>;
        return (*sMutexes)[(reinterpret_cast<std::uintptr_t>(face) / sizeof(LLVolumeFace)) % sMutexes->size()];
    }

    std::atomic<U32> sFrame{ 1 };
    std::atomic<S64> sPackedBytes{ 0 };
    std::atomic<S64> sOpenBytes{ 0 };
    std::atomic<S32> sOpened{ 0 };

    void outOfMemory(S32 vertices)
    {
        LLError::LLUserWarningMsg::showOutOfMemory();
        LL_ERRS("LLVolume") << "No memory to open a face of " << vertices << " vertices" << LL_ENDL;
    }
}

//-----------------------------------------------------------------------------
// LLVolumeFace
//-----------------------------------------------------------------------------
void LLVolumeFace::setPacked(std::shared_ptr<const wildfire::PackedFace> packed)
{
    llassert(packed);
    freeData();
    mJointRiggingInfoTab.clear();
    mJointRiggingInfoTab.setNeedsUpdate(true);
    mPacked = std::move(packed);
    mNumVertices = mNumAllocatedVertices = static_cast<S32>(mPacked->vertexCount());
    mNumIndices = static_cast<S32>(mPacked->indexCount());
    mWeightsScrubbed = false;
    mOptimized = true;
    sPackedBytes.fetch_add(static_cast<S64>(mPacked->bytes()), std::memory_order_relaxed);
}

bool LLVolumeFace::hasWeights() const
{
    return mPacked ? mPacked->hasWeights() : mWeights != nullptr;
}

S64 LLVolumeFace::openBytes() const
{
    const S64 vertices = mPacked->vertexCount();
    return vertices * (2 * sizeof(LLVector4a) + sizeof(LLVector2)) + (mPacked->hasWeights() ? vertices * sizeof(LLVector4a) : 0) +
        static_cast<S64>(mPacked->indexCount()) * sizeof(U16);
}

void LLVolumeFace::openPacked() const
{
    mLastUse.store(sFrame.load(std::memory_order_relaxed), std::memory_order_relaxed);
    if (mIsOpen.load(std::memory_order_acquire)) return;

    LL_PROFILE_ZONE_SCOPED_CATEGORY_VOLUME;
    std::lock_guard<std::mutex> lock(mutexOf(this)); // two may want the same face at once
    if (mIsOpen.load(std::memory_order_relaxed)) return;

    // The same layout as in resizeVertices() and resizeIndices()
    const S32 vertices = static_cast<S32>(mPacked->vertexCount());
    const S32 indices = static_cast<S32>(mPacked->indexCount());
    const size_t tc_size = (vertices * sizeof(LLVector2) + 0xF) & ~size_t{ 0xF };
    const size_t vertex_size = 2 * sizeof(LLVector4a) * vertices + tc_size;
    const size_t weight_size = mPacked->hasWeights() ? sizeof(LLVector4a) * vertices : 0;
    const size_t index_size = (indices * sizeof(U16) + 0xF) & ~size_t{ 0xF };
    LLVector4a* positions = static_cast<LLVector4a*>(ll_aligned_malloc<64>(vertex_size));
    LLVector4a* weights = weight_size ? static_cast<LLVector4a*>(ll_aligned_malloc_16(weight_size)) : nullptr;
    U16* triangles = static_cast<U16*>(ll_aligned_malloc_16(index_size));
    if (!positions || !triangles || (weight_size && !weights)) outOfMemory(vertices);
    LLVector4a* normals = positions + vertices;
    LLVector2* tex_coords = reinterpret_cast<LLVector2*>(normals + vertices);
    if (!mPacked->open(positions, normals, tex_coords, weights, triangles))
    {
        // It was all right when it was packed.
        LL_WARNS_ONCE("LLVolume") << "A packed face of " << vertices << " vertices could not be opened" << LL_ENDL;
        std::memset(static_cast<void*>(positions), 0, vertex_size);
        if (weights) std::memset(static_cast<void*>(weights), 0, weight_size);
        std::memset(triangles, 0, index_size);
    }

    LLVolumeFace& self = const_cast<LLVolumeFace&>(*this);
    self.mPositions = positions;
    self.mNormals = normals;
    self.mTexCoords = tex_coords;
    self.mWeights = weights;
    self.mIndices = triangles;
    mIsOpen.store(true, std::memory_order_release);
    sOpenBytes.fetch_add(openBytes(), std::memory_order_relaxed);
    sOpened.fetch_add(1, std::memory_order_relaxed);
    if (mInWorld)
    {
        std::lock_guard<std::mutex> list(world().mutex);
        self.mPlace = static_cast<S32>(world().open.size());
        world().open.push_back(&self);
    }
}

void LLVolumeFace::closePacked()
{
    std::lock_guard<std::mutex> lock(mutexOf(this));
    if (!mPacked || !mIsOpen.load(std::memory_order_relaxed)) return;
    mIsOpen.store(false, std::memory_order_relaxed);
    sOpenBytes.fetch_sub(openBytes(), std::memory_order_relaxed);
    destroyOctree(); // it points into the arrays
    ll_aligned_free<64>(mPositions);
    mPositions = mNormals = nullptr;
    mTexCoords = nullptr;
    ll_aligned_free_16(mIndices);
    mIndices = nullptr;
    ll_aligned_free_16(mTangents);
    mTangents = nullptr;
    ll_aligned_free_16(mWeights);
    mWeights = nullptr;
}

// The arrays are left as they are.
void LLVolumeFace::forgetPacked()
{
    if (!mPacked) return;
    leaveList();
    mInWorld = false;
    if (mIsOpen.exchange(false)) sOpenBytes.fetch_sub(openBytes(), std::memory_order_relaxed);
    sPackedBytes.fetch_sub(static_cast<S64>(mPacked->bytes()), std::memory_order_relaxed);
    mPacked.reset();
}

void LLVolumeFace::own()
{
    if (!mPacked) return;
    openPacked();
    forgetPacked();
}

void LLVolumeFace::enterWorld()
{
    if (!mPacked || mInWorld) return;
    mInWorld = true;
    mLastUse.store(sFrame.load(std::memory_order_relaxed), std::memory_order_relaxed);
    if (!mIsOpen.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> list(world().mutex);
    mPlace = static_cast<S32>(world().open.size());
    world().open.push_back(this);
}

void LLVolumeFace::leaveList()
{
    std::lock_guard<std::mutex> list(world().mutex);
    if (mPlace < 0) return;
    auto& open = world().open;
    open[mPlace] = open.back();
    open[mPlace]->mPlace = mPlace;
    open.pop_back();
    mPlace = -1;
}

// static
void LLVolumeFace::closeUnused(F64 now)
{
    // Which frame it was when. A face remembers the last frame it was read in.
    struct Then { F64 time; U32 frame; };
    static std::deque<Then> sThen;
    const U32 frame = sFrame.fetch_add(1, std::memory_order_relaxed) + 1u;
    if (sThen.empty() || now >= sThen.back().time + 0.25) sThen.push_back({ now, frame });
    while (sThen.size() > 1 && sThen[1].time <= now - kUnusedWithTreeForSeconds) sThen.pop_front();
    const auto frameBefore = [now](F64 seconds) {
        const auto after = std::upper_bound(sThen.begin(), sThen.end(), now - seconds, [](F64 time, const Then& then) { return time < then.time; });
        return after == sThen.begin() ? 0u : std::prev(after)->frame;
    };

    static bool sTooMany = false;
    static std::vector<std::tuple<bool, U32, LLVolumeFace*>> sFound; // those with a tree go last
    sFound.clear();
    {
        std::lock_guard<std::mutex> list(world().mutex);
        const auto& open = world().open;
        const S64 bytes = sOpenBytes.load(std::memory_order_relaxed);
        sTooMany = bytes > (sTooMany ? kOpenBytesAfterwards : kMostOpenBytes);
        if (sTooMany)
        {
            const U32 before = frameBefore(kSurelyDoneWithAfterSeconds);
            for (LLVolumeFace* face : open)
            {
                const U32 used = face->mLastUse.load(std::memory_order_relaxed);
                if (used < before) sFound.emplace_back(face->mOctree != nullptr, used, face);
            }
            std::sort(sFound.begin(), sFound.end());
            S64 enough = std::max(kBytesInAFrame, (bytes - kMostOpenBytes) / 8);
            std::size_t count = 0;
            for (; count < sFound.size() && enough > 0; ++count) enough -= std::get<LLVolumeFace*>(sFound[count])->openBytes();
            sFound.resize(count);
        }
        else
        {
            // A few in each frame, so that all of them are looked at every few seconds
            static std::size_t sNext = 0;
            const U32 before = frameBefore(kUnusedForSeconds);
            const U32 before_with_tree = frameBefore(kUnusedWithTreeForSeconds);
            S64 enough = kBytesInAFrame;
            for (std::size_t left = std::min<std::size_t>(open.size(), 256); left > 0 && enough > 0; --left)
            {
                if (++sNext >= open.size()) sNext = 0;
                LLVolumeFace* face = open[sNext];
                const bool has_tree = face->mOctree != nullptr;
                const U32 used = face->mLastUse.load(std::memory_order_relaxed);
                if (used >= (has_tree ? before_with_tree : before)) continue;
                sFound.emplace_back(has_tree, used, face);
                enough -= face->openBytes();
            }
        }
    }
    for (const auto& [has_tree, used, face] : sFound)
    {
        face->leaveList();
        face->closePacked();
    }
}

// static
LLVolumeFace::MemoryUse LLVolumeFace::getMemoryUse()
{
    return { sPackedBytes.load(std::memory_order_relaxed), sOpenBytes.load(std::memory_order_relaxed), sOpened.load(std::memory_order_relaxed) };
}

//-----------------------------------------------------------------------------
// LLVolume
//-----------------------------------------------------------------------------
void LLVolume::takeVolumeFaces(LLVolume& volume)
{
    mVolumeFaces.swap(volume.mVolumeFaces);
    mSculptLevel = 0;
    for (LLVolumeFace& face : mVolumeFaces) face.enterWorld();
}

bool LLVolume::unpackVolumeFacesPacked(U8* in_data, S32 size)
{
    //input data is now pointing at a zlib compressed block of LLSD
    LLSD mdl;
    const U32 result = LLUZipHelper::unzip_llsd(mdl, in_data, size);
    if (result != LLUZipHelper::ZR_OK)
    {
        LL_DEBUGS("MeshStreaming") << "Failed to unzip LLSD blob for LoD with code " << result << " , will probably fetch from sim again." << LL_ENDL;
        return false;
    }
    if (packVolumeFaces(mdl)) return true;
    mVolumeFaces.clear();
    return unpackVolumeFacesInternal(mdl);
}

// The same numbers as unpackVolumeFacesInternal() makes of them. False if there is something odd about the mesh.
bool LLVolume::packVolumeFaces(const LLSD& mdl)
{
    using wildfire::PackedFace;

    if (mdl.size() == 0) return false;
    mVolumeFaces.resize(mdl.size());

    // Both of them turn the triangles, and a mirrored mesh is its own image through the middle.
    const bool mirrored = (mParams.getSculptType() & LL_SCULPT_FLAG_MIRROR) != 0;
    const bool inverted = (mParams.getSculptType() & LL_SCULPT_FLAG_INVERT) != 0;

    for (size_t i = 0; i < mdl.size(); ++i)
    {
        LLVolumeFace& face = mVolumeFaces[i];
        const LLSD& from = mdl[i];

        const LLSD::Binary& pos = from["Position"].asBinary();
        const LLSD::Binary& norm = from["Normal"].asBinary();
        const LLSD::Binary& tc = from["TexCoord0"].asBinary();
        const LLSD::Binary& idx = from["TriangleList"].asBinary();
        const size_t vertex_count = pos.size() / (3 * sizeof(U16));
        const size_t index_count = idx.size() / (3 * sizeof(U16)) * 3;

        if (from.has("NoGeometry") || vertex_count == 0 || index_count == 0)
        {
            if (!from.has("NoGeometry"))
            {
                LL_WARNS() << "Empty face present! Face index: " << i << " Total: " << mdl.size() << LL_ENDL;
            }
            // One vertex and a triangle that has no area
            face.resizeIndices(3);
            face.resizeVertices(1);
            if (!face.mIndices || !face.mPositions) return false;
            face.mPositions->clear();
            face.mNormals->clear();
            std::memset(static_cast<void*>(face.mTexCoords), 0, 0x10);
            std::memset(face.mIndices, 0, 0x10);
            face.mOptimized = true;
            continue;
        }

        const auto number = [](const LLSD::Binary& data, size_t at) {
            U16 value = 0;
            if ((at + 1) * sizeof(U16) <= data.size()) std::memcpy(&value, &data[at * sizeof(U16)], sizeof(value));
            return value;
        };
        const bool has_normals = norm.size() >= vertex_count * 3 * sizeof(U16);

        std::vector<PackedFace::Vertex> vertices;
        std::vector<U32> triangles;
        try
        {
            vertices.resize(vertex_count);
            triangles.resize(index_count);
        }
        catch (const std::bad_alloc&)
        {
            outOfMemory(static_cast<S32>(vertex_count));
        }
        for (size_t v = 0; v < vertex_count; ++v)
        {
            PackedFace::Vertex& vertex = vertices[v];
            for (size_t c = 0; c < 3; ++c)
            {
                vertex.position[c] = number(pos, v * 3 + c);
                vertex.normal[c] = has_normals ? number(norm, v * 3 + c) : static_cast<U16>(c == 2 ? 65535 : 32768); // straight up
            }
            for (size_t c = 0; c < 2; ++c) vertex.texCoord[c] = number(tc, v * 2 + c);
        }
        for (size_t t = 0; t < index_count; ++t) triangles[t] = number(idx, t);
        if (mirrored != inverted)
        {
            for (size_t t = 0; t < index_count; t += 3) std::swap(triangles[t + 1], triangles[t + 2]);
        }

        PackedFace::Scale scale;
        LLVector3 min_pos, max_pos;
        min_pos.setValue(from["PositionDomain"]["Min"]);
        max_pos.setValue(from["PositionDomain"]["Max"]);
        for (S32 c = 0; c < 3; ++c)
        {
            scale.positionMin[c] = mirrored ? -min_pos.mV[c] : min_pos.mV[c];
            scale.positionRange[c] = mirrored ? -(max_pos.mV[c] - min_pos.mV[c]) : max_pos.mV[c] - min_pos.mV[c];
        }
        if (!tc.empty())
        {
            LLVector2 min_tc, max_tc;
            min_tc.setValue(from["TexCoord0Domain"]["Min"]);
            max_tc.setValue(from["TexCoord0Domain"]["Max"]);
            for (S32 c = 0; c < 2; ++c)
            {
                scale.texCoordMin[c] = min_tc.mV[c];
                scale.texCoordRange[c] = max_tc.mV[c] - min_tc.mV[c];
            }
        }
        scale.normalSign = mirrored != inverted ? -1.f : 1.f;

        if (from.has("Weights"))
        {
            // For each vertex up to four joints, each with its share in two bytes, and a mark after them if they are fewer
            constexpr U8 END_INFLUENCES = 0xFF;
            scale.hasWeights = true;
            const LLSD::Binary& weights = from["Weights"].asBinary();
            size_t at = 0;
            bool complete = true;
            for (PackedFace::Vertex& vertex : vertices)
            {
                S32 count = 0;
                complete = complete && at < weights.size();
                while (count < 4 && at < weights.size() && weights[at] != END_INFLUENCES)
                {
                    if (at + 2 >= weights.size())
                    {
                        at = weights.size();
                        break;
                    }
                    vertex.joint[count] = weights[at];
                    // A joint that is there has a part in it, however small.
                    vertex.weight[count] = llmax(static_cast<U16>(weights[at + 1] | (weights[at + 2] << 8)), static_cast<U16>(1));
                    at += 3;
                    ++count;
                }
                if (count < 4 && at < weights.size()) ++at; // the mark
                if (count == 0) vertex.weight[0] = 65535; // all of it to the first joint
            }
            if (!complete || at != weights.size())
            {
                LL_WARNS() << "Vertex weight count does not match vertex count!" << LL_ENDL;
            }
        }

        auto packed = PackedFace::pack(std::move(vertices), std::move(triangles), scale);
        if (!packed) return false;
        face.setPacked(std::move(packed));

        //unpack normalized scale/translation
        if (from.has("NormalizedScale")) face.mNormalizedScale.setValue(from["NormalizedScale"]);
        else face.mNormalizedScale.set(1, 1, 1);

        //calculate bounding box
        LLVector4a& min = face.mExtents[0];
        LLVector4a& max = face.mExtents[1];
        if (vertex_count < 3)
        { //empty face, use a dummy 1cm (at 1m scale) bounding box
            min.splat(-0.005f);
            max.splat(0.005f);
        }
        else
        {
            face.open();
            min = max = face.mPositions[0];
            for (S32 v = 1; v < face.mNumVertices; ++v)
            {
                min.setMin(min, face.mPositions[v]);
                max.setMax(max, face.mPositions[v]);
            }
        }
        face.mCenter->setAdd(min, max);
        face.mCenter->mul(0.5f);
    }

    mSculptLevel = 0; // success!
    return true;
}
