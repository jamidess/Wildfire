// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_impostor_tracker.cpp
 * @brief Impostor tracker globals, BC5 recovery table, and avatar 3D suppression query (M4a).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_impostor_tracker_internal.h"
#include "llframetimer.h"

namespace firedodo_d3d12_scene
{
    void rememberWorldTexture(firedodo_d3d12_cutover::D3D12CachedWorldTexture& cached, LLViewerTexture* tex)
    {
        const U64 key = tex ? tex->getNativeCopyTextureResource() : 0u;
        if (cached.key == key && cached.handle.get() == tex) return;
        cached.key = key;
        if (tex)
            cached.handle = tex->getD3D12SceneHandle();
        else
            cached.handle.markDead();
    }

    std::array<firedodo_d3d12_cutover::D3D12CachedWorldTexture, kSceneBc5RecoveryTableSize>& sceneBc5RecoveryTextures() noexcept
    {
        static auto* const sTextures =
            new std::array<firedodo_d3d12_cutover::D3D12CachedWorldTexture, kSceneBc5RecoveryTableSize>();
        return *sTextures;
    }

    RoWorldTexKeySlotTable sRoWorldTexKeyToSlot;
    D3D12SuppressedAvatarSnapshot sSuppressedAvatarSnapshot;
    D3D12SuppressedAvatarSnapshot sSettledAnimatedProxySnapshot;
    std::vector<FrameAvatarDecisionEntry> sRoFrameAvatarDecisions;
    std::vector<std::vector<BakedStep2aReplayDraw>> sRoFrameAvatarBakeReplays;
    RoFrameAttachmentOwnerTable sRoFrameAttachmentOwners;
    CrowdAvatarImpostorTracker sCrowdImpostorTracker;
} // namespace firedodo_d3d12_scene

using namespace firedodo_d3d12_scene;

void firedodoRememberWorldBc5TrialTexture(U32 trial, LLViewerTexture* tex)
{
    auto& textures = sceneBc5RecoveryTextures();
    if (trial < textures.size()) rememberWorldTexture(textures[trial], tex);
}

bool firedodoIsAvatarD3D12Suppressed3D(const LLUUID& avatarId) noexcept
{
    if (avatarId.isNull() || !firedodoIsNativeD3D12FullCutoverActive())
    {
        return false;
    }
    return sSuppressedAvatarSnapshot.contains(
        avatarId,
        static_cast<std::uint64_t>(LLFrameTimer::getFrameCount()));
}

bool firedodoIsAvatarD3D12SettledAnimatedProxy(const LLUUID& avatarId) noexcept
{
    if (avatarId.isNull() || !firedodoIsNativeD3D12FullCutoverActive())
    {
        return false;
    }
    return sSettledAnimatedProxySnapshot.contains(
        avatarId,
        static_cast<std::uint64_t>(LLFrameTimer::getFrameCount()));
}

