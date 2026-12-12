/**
 * @file   llfetchedgltfmaterial.cpp
 *
 * $LicenseInfo:firstyear=2022&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2022, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "llfetchedgltfmaterial.h"

#include "llviewertexturelist.h"
#include "llavatarappearancedefines.h"
#include "llviewerobject.h"
#include "llselectmgr.h"
#include "llshadermgr.h"
#include "pipeline.h"
#if LL_WINDOWS
#include "firedodo_d3d12_step2a_cache_internal.h"
#endif

#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>

namespace
{
    struct FailedFetchedGltfEntry
    {
        std::chrono::steady_clock::time_point time;
        bool httpForbidden = false;
    };

    struct FailedFetchedGltfRegistry
    {
        std::mutex mutex;
        std::unordered_map<const LLGLTFMaterial*, FailedFetchedGltfEntry> entries;
    };

    FailedFetchedGltfRegistry& getFailedFetchedGltfRegistry() noexcept
    {
        static FailedFetchedGltfRegistry* const sRegistry = new FailedFetchedGltfRegistry();
        return *sRegistry;
    }

    std::atomic<std::size_t> gFailedFetchedGltfCount{0u};
    std::atomic<std::uint64_t> gFailedFetchedGltfEpoch{1u};

    void recordFailedFetchedGltfMaterial(const LLGLTFMaterial* mat) noexcept
    {
        if (!mat)
        {
            return;
        }
        auto& reg = getFailedFetchedGltfRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        reg.entries[mat] = {std::chrono::steady_clock::now()};
        gFailedFetchedGltfCount.store(reg.entries.size(), std::memory_order_release);
        gFailedFetchedGltfEpoch.fetch_add(1u, std::memory_order_release);
    }

    void eraseFailedFetchedGltfMaterial(const LLGLTFMaterial* mat) noexcept
    {
        if (!mat || gFailedFetchedGltfCount.load(std::memory_order_acquire) == 0u)
        {
            return;
        }
        auto& reg = getFailedFetchedGltfRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        if (reg.entries.erase(mat) > 0u)
        {
            gFailedFetchedGltfCount.store(reg.entries.size(), std::memory_order_release);
            gFailedFetchedGltfEpoch.fetch_add(1u, std::memory_order_release);
        }
    }
}

bool firedodoIsFailedFetchedGltfMaterial(const LLGLTFMaterial* mat) noexcept
{
    if (!mat || gFailedFetchedGltfCount.load(std::memory_order_acquire) == 0u)
    {
        return false;
    }
    const std::uint64_t curEpoch = gFailedFetchedGltfEpoch.load(std::memory_order_acquire);
    struct FailedGltfMemoSlot
    {
        const LLGLTFMaterial* mat = nullptr;
        std::uint64_t epoch = 0u;
        bool failed = false;
    };
    static thread_local std::array<FailedGltfMemoSlot, 512u> sMemo{};
    const std::size_t slotIdx =
        static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(mat) >> 4u) * 2654435761u) & 511u;
    FailedGltfMemoSlot& slot = sMemo[slotIdx];
    if (slot.epoch == curEpoch && slot.mat == mat)
    {
        return slot.failed;
    }
    bool failed = false;
    {
        auto& reg = getFailedFetchedGltfRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        failed = (reg.entries.find(mat) != reg.entries.end());
    }
    slot.mat = mat;
    slot.epoch = curEpoch;
    slot.failed = failed;
    return failed;
}

void firedodoNoteFetchedGltfMaterialHttpForbidden(const LLGLTFMaterial* mat) noexcept
{
    auto& reg = getFailedFetchedGltfRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    const auto it = reg.entries.find(mat);
    if (it != reg.entries.end())
    {
        it->second.httpForbidden = true;
    }
}

bool firedodoGltfMaterialHttpForbidden(const LLGLTFMaterial* mat) noexcept
{
    if (!mat || gFailedFetchedGltfCount.load(std::memory_order_acquire) == 0u)
    {
        return false;
    }
    auto& reg = getFailedFetchedGltfRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    const auto it = reg.entries.find(mat);
    return it != reg.entries.end() && it->second.httpForbidden;
}

bool firedodoGetFailedFetchedGltfMaterialElapsedMs(const LLGLTFMaterial* mat, U64& outElapsedMs) noexcept
{
    outElapsedMs = 0u;
    if (!mat || gFailedFetchedGltfCount.load(std::memory_order_acquire) == 0u)
    {
        return false;
    }
    auto& reg = getFailedFetchedGltfRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    const auto it = reg.entries.find(mat);
    if (it == reg.entries.end())
    {
        return false;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = (now >= it->second.time)
        ? std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second.time).count()
        : 0LL;
    outElapsedMs = static_cast<U64>(elapsed > 0 ? elapsed : 0);
    return true;
}

//static
LLFetchedGLTFMaterial LLFetchedGLTFMaterial::sDefault;

LLFetchedGLTFMaterial::LLFetchedGLTFMaterial()
    : LLGLTFMaterial()
    , mExpectedFlusTime(0.f)
{

}

LLFetchedGLTFMaterial::~LLFetchedGLTFMaterial()
{
    eraseFailedFetchedGltfMaterial(this);
}

LLFetchedGLTFMaterial& LLFetchedGLTFMaterial::operator=(const LLFetchedGLTFMaterial& rhs)
{
    LLGLTFMaterial::operator =(rhs);

    mBaseColorTexture = rhs.mBaseColorTexture;
    mNormalTexture = rhs.mNormalTexture;
    mMetallicRoughnessTexture = rhs.mMetallicRoughnessTexture;
    mEmissiveTexture = rhs.mEmissiveTexture;

    eraseFailedFetchedGltfMaterial(this);
#if LL_WINDOWS
    firedodo_step2a_cache::noteGltfMaterialMutation();
#endif

    return *this;
}

#include "firedodo_gltf_material_bind.h"

LLViewerFetchedTexture* fetch_texture(const LLUUID& id)
{
    LLViewerFetchedTexture* img = nullptr;
    if (id.notNull())
    {
        img = LLViewerTextureManager::getFetchedTexture(id, FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
        img->addTextureStats(2048.f * 2048.f, true);
    }
    return img;
};

bool LLFetchedGLTFMaterial::replaceLocalTexture(const LLUUID& tracking_id, const LLUUID& old_id, const LLUUID& new_id)
{
    bool res = false;
    if (mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR] == old_id)
    {
        mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR] = new_id;
        mBaseColorTexture = fetch_texture(new_id);
        res = true;
    }
    if (mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL] == old_id)
    {
        mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL] = new_id;
        mNormalTexture = fetch_texture(new_id);
        res = true;
    }
    if (mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS] == old_id)
    {
        mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS] = new_id;
        mMetallicRoughnessTexture = fetch_texture(new_id);
        res = true;
    }
    if (mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE] == old_id)
    {
        mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE] = new_id;
        mEmissiveTexture = fetch_texture(new_id);
        res = true;
    }

    for (int i = 0; i < GLTF_TEXTURE_INFO_COUNT; ++i)
    {
        if (mTextureId[i] == new_id)
        {
            res = true;
        }
    }

    if (res)
    {
        mTrackingIdToLocalTexture[tracking_id] = new_id;
#if LL_WINDOWS
        firedodo_step2a_cache::noteGltfMaterialMutation();
#endif
    }
    else
    {
        mTrackingIdToLocalTexture.erase(tracking_id);
    }
    updateLocalTexDataDigest();

    return res;
}

void LLFetchedGLTFMaterial::addTextureEntry(LLTextureEntry* te)
{
    mTextureEntires.insert(te);
}

void LLFetchedGLTFMaterial::removeTextureEntry(LLTextureEntry* te)
{
    mTextureEntires.erase(te);
}

void LLFetchedGLTFMaterial::updateTextureTracking()
{
    for (local_tex_map_t::value_type &val : mTrackingIdToLocalTexture)
    {
        LLLocalBitmapMgr::getInstance()->associateGLTFMaterial(val.first, this);
    }
}

void LLFetchedGLTFMaterial::clearFetchedTextures()
{
    mBaseColorTexture = nullptr;
    mNormalTexture = nullptr;
    mMetallicRoughnessTexture = nullptr;
    mEmissiveTexture = nullptr;
#if LL_WINDOWS
    firedodo_step2a_cache::noteGltfMaterialMutation();
#endif
}

void LLFetchedGLTFMaterial::materialBegin()
{
    llassert(!mFetching);
    mFetching = true;
    eraseFailedFetchedGltfMaterial(this);
#if LL_WINDOWS
    firedodo_step2a_cache::noteGltfMaterialMutation();
#endif
}

void LLFetchedGLTFMaterial::onMaterialComplete(std::function<void()> material_complete)
{
    if (!material_complete) { return; }

    if (!mFetching)
    {
        material_complete();
        return;
    }

    materialCompleteCallbacks.push_back(material_complete);
}

void LLFetchedGLTFMaterial::materialComplete(bool success)
{
    llassert(mFetching);
    mFetching = false;
    mFetchSuccess = success;
    if (success)
    {
        eraseFailedFetchedGltfMaterial(this);
    }
    else
    {
        recordFailedFetchedGltfMaterial(this);
    }
#if LL_WINDOWS
    firedodo_step2a_cache::noteGltfMaterialMutation();
#endif

    for (std::function<void()> material_complete : materialCompleteCallbacks)
    {
        material_complete();
    }
    materialCompleteCallbacks.clear();
    materialCompleteCallbacks.shrink_to_fit();
}
