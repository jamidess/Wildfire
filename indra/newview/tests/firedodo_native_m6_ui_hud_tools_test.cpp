// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 M6 Verification Suite:
// UI, HUD, World Overlays, Depth-Tested Name Tags, CEF/Media, GPU Picking,
// Zero-GL Render-to-Texture Previews & 3-Mode Native Snapshots.

#include "../firedodo_native_ui_hud_tools.h"

#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace
{
using namespace firedodo_native;
using Microsoft::WRL::ComPtr;

float halfToFloat(std::uint16_t h) noexcept
{
    const std::uint32_t sign = static_cast<std::uint32_t>(h & 0x8000u) << 16;
    std::uint32_t exp = (h >> 10) & 0x1Fu;
    std::uint32_t mant = h & 0x03FFu;
    std::uint32_t bits = 0;

    if (exp == 0)
    {
        if (mant == 0)
        {
            bits = sign;
        }
        else
        {
            exp = 1;
            while ((mant & 0x0400u) == 0)
            {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
        }
    }
    else if (exp == 31)
    {
        bits = sign | 0x7F800000u | (mant << 13);
    }
    else
    {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }

    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(float));
    return out;
}

std::array<float, 4> sampleHalfFloatRgba(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t rowPitch,
    std::uint32_t x,
    std::uint32_t y) noexcept
{
    const std::size_t offset =
        static_cast<std::size_t>(y) * rowPitch + static_cast<std::size_t>(x) * 8u;
    if (offset + 8u > bytes.size())
        return {0.0f, 0.0f, 0.0f, 0.0f};
    std::uint16_t raw[4]{};
    std::memcpy(raw, bytes.data() + offset, 8u);
    return {
        halfToFloat(raw[0]),
        halfToFloat(raw[1]),
        halfToFloat(raw[2]),
        halfToFloat(raw[3])};
}

std::array<float, 16> makeTestLookAtRowMajor(
    const std::array<float, 3>& eye,
    const std::array<float, 3>& at,
    const std::array<float, 3>& up) noexcept
{
    float zaxis[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    const float zlen = std::sqrt(zaxis[0] * zaxis[0] + zaxis[1] * zaxis[1] + zaxis[2] * zaxis[2]);
    if (zlen > 1e-6f)
    {
        zaxis[0] /= zlen;
        zaxis[1] /= zlen;
        zaxis[2] /= zlen;
    }

    float xaxis[3] = {
        up[1] * zaxis[2] - up[2] * zaxis[1],
        up[2] * zaxis[0] - up[0] * zaxis[2],
        up[0] * zaxis[1] - up[1] * zaxis[0]};
    const float xlen = std::sqrt(xaxis[0] * xaxis[0] + xaxis[1] * xaxis[1] + xaxis[2] * xaxis[2]);
    if (xlen > 1e-6f)
    {
        xaxis[0] /= xlen;
        xaxis[1] /= xlen;
        xaxis[2] /= xlen;
    }

    const float yaxis[3] = {
        zaxis[1] * xaxis[2] - zaxis[2] * xaxis[1],
        zaxis[2] * xaxis[0] - zaxis[0] * xaxis[2],
        zaxis[0] * xaxis[1] - zaxis[1] * xaxis[0]};

    const float tx = -(xaxis[0] * eye[0] + xaxis[1] * eye[1] + xaxis[2] * eye[2]);
    const float ty = -(yaxis[0] * eye[0] + yaxis[1] * eye[1] + yaxis[2] * eye[2]);
    const float tz = -(zaxis[0] * eye[0] + zaxis[1] * eye[1] + zaxis[2] * eye[2]);

    return {
        xaxis[0], yaxis[0], zaxis[0], 0.0f,
        xaxis[1], yaxis[1], zaxis[1], 0.0f,
        xaxis[2], yaxis[2], zaxis[2], 0.0f,
        tx,       ty,       tz,       1.0f};
}

std::array<float, 16> makeTestPerspectiveRowMajor(
    float fovYRad,
    float aspect,
    float zNear,
    float zFar) noexcept
{
    const float yScale = 1.0f / std::tan(fovYRad * 0.5f);
    const float xScale = yScale / aspect;
    const float q = zFar / (zFar - zNear);
    return {
        xScale, 0.0f,   0.0f, 0.0f,
        0.0f,   yScale, 0.0f, 0.0f,
        0.0f,   0.0f,   q,    1.0f,
        0.0f,   0.0f,   -q * zNear, 0.0f};
}

NativeTemporalMotionDrawCommand makeWorldQuadDraw(
    Id entityId,
    float centerX,
    float centerY,
    float centerZ,
    float halfW,
    float halfH,
    const std::array<float, 4>& hdrColor)
{
    NativeTemporalMotionDrawCommand cmd{};
    cmd.entityId = entityId;
    cmd.worldMatrix = makeIdentityMatrix4();
    cmd.velocityPolicy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming;
    cmd.baseHdrColor = hdrColor;

    NativeTemporalMotionVertex v0{};
    v0.position[0] = centerX - halfW; v0.position[1] = centerY - halfH; v0.position[2] = centerZ;
    v0.normal[2] = -1.0f; v0.uv[0] = 0.0f; v0.uv[1] = 1.0f;
    v0.color[0] = 1.0f; v0.color[1] = 1.0f; v0.color[2] = 1.0f; v0.color[3] = 1.0f;

    NativeTemporalMotionVertex v1{};
    v1.position[0] = centerX + halfW; v1.position[1] = centerY - halfH; v1.position[2] = centerZ;
    v1.normal[2] = -1.0f; v1.uv[0] = 1.0f; v1.uv[1] = 1.0f;
    v1.color[0] = 1.0f; v1.color[1] = 1.0f; v1.color[2] = 1.0f; v1.color[3] = 1.0f;

    NativeTemporalMotionVertex v2{};
    v2.position[0] = centerX + halfW; v2.position[1] = centerY + halfH; v2.position[2] = centerZ;
    v2.normal[2] = -1.0f; v2.uv[0] = 1.0f; v2.uv[1] = 0.0f;
    v2.color[0] = 1.0f; v2.color[1] = 1.0f; v2.color[2] = 1.0f; v2.color[3] = 1.0f;

    NativeTemporalMotionVertex v3{};
    v3.position[0] = centerX - halfW; v3.position[1] = centerY + halfH; v3.position[2] = centerZ;
    v3.normal[2] = -1.0f; v3.uv[0] = 0.0f; v3.uv[1] = 0.0f;
    v3.color[0] = 1.0f; v3.color[1] = 1.0f; v3.color[2] = 1.0f; v3.color[3] = 1.0f;

    cmd.vertices = {v0, v1, v2, v3};
    cmd.indices = {0, 1, 2, 0, 2, 3};
    return cmd;
}

struct M6VerificationMetrics
{
    bool cpuContractsPassed = false;
    bool gpuExecuted = false;
    bool gpuPassed = false;
    std::string adapterName = "None";

    // Suite 1: Login, Error/Recovery Banner & Complete UI Widget Composition
    bool suite1Passed = false;
    std::uint32_t loginStandaloneActivePixels = 0;
    std::uint32_t errorBannerActivePixels = 0;
    std::uint32_t inWorldUiDrawsRecorded = 0;
    float caretVisiblePeakLuma = 0.0f;
    float caretHiddenPeakLuma = 0.0f;
    float selectionHighlightBlueDelta = 0.0f;

    // Suite 2: Post-Upscale Native Output Resolution Sharpness & Tonemap Isolation
    bool suite2Passed = false;
    float worldExposureLumaDelta = 0.0f;
    float uiExposureMaxChannelDiff = 1.0f;
    float sharpSinglePixelBorderContrast = 0.0f;

    // Suite 3: Hierarchical Clip/Scissor Stack & DPI Scaling
    bool suite3Passed = false;
    std::uint32_t leakedPixelsOutsideNestedClip = 999u;
    std::uint32_t insideNestedClipPixels = 0;
    std::uint32_t zeroAreaClipRejections = 0;
    std::uint32_t dpi100RenderedWidthPx = 0;
    std::uint32_t dpi150RenderedWidthPx = 0;
    std::uint32_t dpi200RenderedWidthPx = 0;

    // Suite 4: Dynamic Web/Media/CEF Texture Updates
    bool suite4Passed = false;
    std::uint64_t mediaUploadedFrames = 0;
    std::uint64_t mediaRejectedNonMonotonic = 0;
    bool bgraSwizzleVerified = false;
    bool verticalFlipVerified = false;
    std::uint64_t retiredMediaTextures = 0;

    // Suite 5: World-Bound Overlays, Depth-Occluded Name Tags, HUD & GPU ID Picking Pass
    bool suite5Passed = false;
    float unoccludedNameTagEffectiveAlpha = 0.0f;
    float occludedNameTagEffectiveAlpha = 1.0f;
    float unoccludedNameTagScreenBlue = 0.0f;
    float occludedNameTagScreenBlue = 0.0f;
    std::uint32_t pickedWorldObjectId = 0;
    std::uint32_t pickedGizmoObjectId = 0;
    std::uint32_t pickedGizmoAxisId = 0;
    std::uint32_t pickedHudAttachmentId = 0;
    std::uint32_t pickedUiWidgetId = 0;
    std::uint32_t pickedUiSubWidgetId = 0;

    // Suite 6: Zero-GL RTT Previews & 3-Mode Native Snapshots
    bool suite6Passed = false;
    std::uint32_t rttPreviewsRendered = 0;
    std::uint32_t rttGpuDirectPublications = 0;
    bool passOrderingExact = false;
    std::uint32_t snapWorldOnlyWorldPixels = 0;
    std::uint32_t snapWorldOnlyHudPixels = 999u;
    std::uint32_t snapWorldOnlyUiPixels = 999u;
    std::uint32_t snapPlusHudWorldPixels = 0;
    std::uint32_t snapPlusHudHudPixels = 0;
    std::uint32_t snapPlusHudUiPixels = 999u;
    std::uint32_t snapFullWorldPixels = 0;
    std::uint32_t snapFullHudPixels = 0;
    std::uint32_t snapFullUiPixels = 0;
    std::uint32_t snapFullRttPixels = 0;

    // Suite 7: Resize, Close & Multi-Frame Resource Lifetime
    bool suite7Passed = false;
    std::uint32_t multiFrameResizeIterations = 0;
    std::size_t finalArenaInFlightAllocations = 999u;
    std::size_t finalAssetCachePendingUploads = 999u;
    std::uint64_t glTotalDependencies = 999u;
    std::uint64_t glUnexpectedViolations = 999u;
};

bool runCpuContractTests()
{
    // 1. Validate complete 11-category M6 UI/HUD/Tools zero-GL feature inventory
    if (validateM6UiFeatureInventory() != NativeGlIsolationCheck::Ready)
    {
        std::fprintf(stderr, "[M6 CPU] validateM6UiFeatureInventory failed\n");
        return false;
    }
    const auto& inv = m6UiFeatureInventory();
    if (inv.size() != 11u || kAllNativeUiFeaturesMask != 0x7FFu)
    {
        std::fprintf(stderr, "[M6 CPU] Unexpected M6 feature inventory size/mask\n");
        return false;
    }

    // 2. Validate NativeUiClipScissorStack nested clipping, DPI scaling, and zero-area culling
    NativeUiClipScissorStack clipStack;
    if (clipStack.beginFrame({0, 72}, 1.0f) ||
        clipStack.beginFrame({128, 72}, 0.5f) ||
        clipStack.beginFrame({128, 72}, 2.5f))
    {
        std::fprintf(stderr, "[M6 CPU] Clip stack accepted invalid extent or DPI scale\n");
        return false;
    }
    if (!clipStack.beginFrame({200, 100}, 1.5f))
    {
        std::fprintf(stderr, "[M6 CPU] Clip stack failed valid 1.5x DPI beginFrame\n");
        return false;
    }
    if (!clipStack.pushClipRectLogical(10.0f, 10.0f, 60.0f, 40.0f)) // [15, 15, 105, 75]
    {
        std::fprintf(stderr, "[M6 CPU] Clip stack parent push failed\n");
        return false;
    }
    const auto parentClip = clipStack.currentClipRect();
    if (parentClip.left != 15 || parentClip.top != 15 || parentClip.right != 105 || parentClip.bottom != 75)
    {
        std::fprintf(stderr, "[M6 CPU] Unexpected 1.5x DPI scaled parent clip rect\n");
        return false;
    }
    if (!clipStack.pushClipRectLogical(20.0f, 20.0f, 100.0f, 100.0f)) // [30, 30, 180, 180] -> intersected [30, 30, 105, 75]
    {
        std::fprintf(stderr, "[M6 CPU] Clip stack child push failed\n");
        return false;
    }
    const auto childClip = clipStack.currentClipRect();
    if (childClip.left != 30 || childClip.top != 30 || childClip.right != 105 || childClip.bottom != 75)
    {
        std::fprintf(stderr, "[M6 CPU] Unexpected nested child clip intersection\n");
        return false;
    }
    // Disjoint grandchild rect -> zero-area rejection
    if (clipStack.pushClipRectLogical(120.0f, 10.0f, 20.0f, 20.0f) ||
        !clipStack.shouldCullDraws() ||
        clipStack.zeroAreaRejections() != 1u)
    {
        std::fprintf(stderr, "[M6 CPU] Disjoint clip rect did not trigger zero-area culling\n");
        return false;
    }
    if (!clipStack.popClipRect() || clipStack.shouldCullDraws())
    {
        std::fprintf(stderr, "[M6 CPU] Pop after disjoint clip rect failed\n");
        return false;
    }

    // 3. Validate NativeGlyphAtlasManager & dynamic glyph revision updates
    NativeGlyphAtlasManager glyphMgr;
    const std::uint64_t rev0 = glyphMgr.revision();
    const auto snap0 = glyphMgr.makeTextureSnapshot();
    if (snap0.mips.empty() || snap0.mips[0].width != NativeGlyphAtlasManager::kAtlasWidth ||
        snap0.mips[0].height != NativeGlyphAtlasManager::kAtlasHeight)
    {
        std::fprintf(stderr, "[M6 CPU] Invalid glyph atlas snapshot dimensions\n");
        return false;
    }
    glyphMgr.updateCustomGlyphBlock('@', 0xFFu);
    if (glyphMgr.revision() != rev0 + 1u)
    {
        std::fprintf(stderr, "[M6 CPU] Glyph atlas revision did not increment\n");
        return false;
    }
    std::vector<NativeM6UiVertex> textVerts;
    std::vector<std::uint16_t> textInds;
    NativeGlyphAtlasManager::appendTextQuadsOutputPx(
        "D3D12 UI", 12.0f, 8.0f, 1.0f, {1.0f, 1.0f, 1.0f, 1.0f}, textVerts, textInds);
    if (textVerts.size() != 7u * 4u || textInds.size() != 7u * 6u) // 7 non-space chars
    {
        std::fprintf(stderr, "[M6 CPU] Unexpected text quad vertex/index count\n");
        return false;
    }

    // 4. Validate NativeTextInputControlContract caret blink & selection
    NativeTextInputControlContract inputCtrl{};
    inputCtrl.focused = true;
    inputCtrl.caretBlinkPeriodSeconds = 1.0f;
    inputCtrl.elapsedSeconds = 0.20f;
    inputCtrl.selectionStartChar = 2u;
    inputCtrl.selectionEndChar = 5u;
    if (!inputCtrl.isCaretVisibleThisFrame() || !inputCtrl.hasActiveSelection())
    {
        std::fprintf(stderr, "[M6 CPU] Input control caret/selection check failed at t=0.20s\n");
        return false;
    }
    inputCtrl.elapsedSeconds = 0.75f;
    if (inputCtrl.isCaretVisibleThisFrame())
    {
        std::fprintf(stderr, "[M6 CPU] Input control caret should be hidden at t=0.75s\n");
        return false;
    }

    // 5. Validate NativeNineSliceBorderContract geometry generation
    std::vector<NativeM6UiVertex> nsVerts;
    std::vector<std::uint16_t> nsInds;
    NativeNineSliceBorderContract::appendNineSliceQuadsOutputPx(
        10.0f, 20.0f, 50.0f, 30.0f, 2.0f,
        {1.0f, 1.0f, 1.0f, 1.0f}, {0.2f, 0.2f, 0.2f, 1.0f}, nsVerts, nsInds);
    if (nsVerts.size() != 9u * 4u || nsInds.size() != 9u * 6u)
    {
        std::fprintf(stderr, "[M6 CPU] 9-slice generator did not emit 9 quads\n");
        return false;
    }

    // 6. Validate NativeWebMediaFramePacket validation rules
    NativeWebMediaFramePacket mediaPkt{};
    mediaPkt.mediaAssetId = 7701u;
    mediaPkt.frameRevision = 1u;
    mediaPkt.width = 16u;
    mediaPkt.height = 8u;
    mediaPkt.sourceRowPitchBytes = 80u; // 64B row + 16B pitch padding
    mediaPkt.pixelBytes.resize(static_cast<std::size_t>(7u * 80u + 64u), 128u);
    if (!mediaPkt.valid())
    {
        std::fprintf(stderr, "[M6 CPU] Valid pitch-padded CEF media packet rejected\n");
        return false;
    }
    mediaPkt.sourceRowPitchBytes = 32u; // < width * 4
    if (mediaPkt.valid())
    {
        std::fprintf(stderr, "[M6 CPU] Invalid row-pitch CEF media packet accepted\n");
        return false;
    }

    // 7. Validate 3D-to-2D World Label projection (including off-frustum X/Y rejection)
    const auto view = makeTestLookAtRowMajor({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 5.0f}, {0.0f, 1.0f, 0.0f});
    const auto proj = makeTestPerspectiveRowMajor(1.04719755f, 16.0f / 9.0f, 0.1f, 100.0f);
    const auto vp = multiplyRowMajor4x4(view, proj);
    float sx = 0.0f, sy = 0.0f, uvx = 0.0f, uvy = 0.0f, ndcz = 0.0f;
    if (!projectWorldAnchorToOutputScreen({0.0f, 0.0f, 5.0f}, vp, {128, 72}, sx, sy, uvx, uvy, ndcz) ||
        std::fabs(sx - 64.0f) > 0.5f || std::fabs(sy - 36.0f) > 0.5f || ndcz <= 0.0f || ndcz >= 1.0f)
    {
        std::fprintf(stderr, "[M6 CPU] Center world label projection failed\n");
        return false;
    }
    // Behind-camera point must be rejected
    if (projectWorldAnchorToOutputScreen({0.0f, 0.0f, -5.0f}, vp, {128, 72}, sx, sy, uvx, uvy, ndcz))
    {
        std::fprintf(stderr, "[M6 CPU] Behind-camera world label was not culled\n");
        return false;
    }
    // Off-frustum X/Y points in front of camera must also be rejected (not pinned to screen edges)
    if (projectWorldAnchorToOutputScreen({25.0f, 0.0f, 5.0f}, vp, {128, 72}, sx, sy, uvx, uvy, ndcz) ||
        projectWorldAnchorToOutputScreen({0.0f, 25.0f, 5.0f}, vp, {128, 72}, sx, sy, uvx, uvy, ndcz))
    {
        std::fprintf(stderr, "[M6 CPU] Off-frustum X/Y world label was not culled\n");
        return false;
    }

    // 8. Validate pushClipRect overloads, type aliases, RTT extent bounds, and M2/M3 bridge
    {
        NativeUiGlyphAtlas aliasAtlas;
        NativeNineSlicePanelContract aliasNineSlice{};
        NativeCefMediaSurfaceProducer aliasMediaProducer;
        (void)aliasAtlas;
        (void)aliasNineSlice;
        (void)aliasMediaProducer;

        NativeUiClipScissorStack stack2;
        if (!stack2.beginFrame({128, 72}, 1.0f) ||
            !stack2.pushClipRect(8.0f, 6.0f, 40.0f, 30.0f) ||
            !stack2.pushClipRect(NativeUiClipRect{12, 10, 36, 28}))
        {
            std::fprintf(stderr, "[M6 CPU] pushClipRect overloads failed\n");
            return false;
        }

        NativeRttPreviewPassContract rttValid{};
        rttValid.publishedAssetId = 9101u;
        rttValid.publishedRevision = 1u;
        rttValid.extent = {64, 64};
        NativeRttPreviewPassContract rttZero = rttValid;
        rttZero.extent = {0, 64};
        NativeRttPreviewPassContract rttHuge = rttValid;
        rttHuge.extent = {8192, 64};
        if (!rttValid.valid() || rttZero.valid() || rttHuge.valid())
        {
            std::fprintf(stderr, "[M6 CPU] NativeRttPreviewPassContract::valid bounds check failed\n");
            return false;
        }

        NativeSceneProfilePacket profilePkt{};
        profilePkt.profileKind = NativeCameraProfileKind::MainScene;
        profilePkt.activeFeatureMask = nativeM3FeatureBit(NativeM3Feature::SimpleOpaqueAndMask);
        profilePkt.basePacket.frame = {10u, 9u, Reset::FirstFrame, 0.0f, 0.0f, 1.0f};
        profilePkt.basePacket.epoch = 1u;
        profilePkt.basePacket.camera.frame = 10u;
        profilePkt.basePacket.camera.epoch = 1u;
        profilePkt.basePacket.camera.viewport = {64, 36};
        profilePkt.basePacket.camera.view = view;
        profilePkt.basePacket.camera.projection = proj;
        profilePkt.basePacket.sceneTarget.targetId = 1u;
        profilePkt.basePacket.sceneTarget.epoch = 1u;
        profilePkt.basePacket.sceneTarget.extent = {64, 36};
        profilePkt.basePacket.uiTarget.targetId = 2u;
        profilePkt.basePacket.uiTarget.epoch = 1u;
        profilePkt.basePacket.uiTarget.extent = {128, 72};

        NativeSceneDrawCommand sdraw{};
        sdraw.drawId = 1u;
        sdraw.vertexBufferId = 10u;
        sdraw.vertexBufferRevision = 1u;
        sdraw.indexCount = 3u;
        sdraw.material.materialId = 100u;
        sdraw.material.revision = 1u;
        sdraw.material.slotCount = 1u;
        sdraw.material.slots[0].assetId = 200u;
        sdraw.material.slots[0].contentRevision = 1u;
        sdraw.renderState.scissorRect = {0, 0, 64, 36};
        profilePkt.basePacket.sceneDraws.push_back(sdraw);

        NativeUiDrawCommand udraw{};
        udraw.textureAssetId = 880000u;
        udraw.textureRevision = 1u;
        udraw.renderState.blendMode = NativeBlendMode::AlphaBlend;
        udraw.renderState.scissorEnable = true;
        udraw.renderState.scissorRect = {0, 0, 128, 72};
        udraw.vertices = {
            {{10.f, 10.f, 0.f}, {0.f, 0.f}, {255, 255, 255, 255}},
            {{30.f, 10.f, 0.f}, {1.f, 0.f}, {255, 255, 255, 255}},
            {{30.f, 22.f, 0.f}, {1.f, 1.f}, {255, 255, 255, 255}}};
        udraw.indices = {0u, 1u, 2u};
        profilePkt.basePacket.uiDraws.push_back(udraw);

        NativeM6FramePacket bridgedM6{};
        NativeSceneProfileAdmissionResult adm{};
        if (!translateSceneProfilePacketToM6FramePacket(profilePkt, 1.5f, bridgedM6, &adm) ||
            !adm.admitted() ||
            bridgedM6.frontendUiDraws.size() != 1u ||
            std::fabs(bridgedM6.dpiScale - 1.5f) > 1e-4f)
        {
            std::fprintf(stderr, "[M6 CPU] translateSceneProfilePacketToM6FramePacket failed\n");
            return false;
        }
    }

    return true;
}

bool createHardwareDevice(
    ComPtr<ID3D12Device>& outDevice,
    std::string& outAdapterName)
{
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return false;

    for (UINT idx = 0;; ++idx)
    {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapterByGpuPreference(
                idx, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)))
            continue;
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            continue;
        if (SUCCEEDED(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&outDevice))))
        {
            char nameBuf[256]{};
            std::size_t converted = 0;
            ::wcstombs_s(&converted, nameBuf, sizeof(nameBuf), desc.Description, _TRUNCATE);
            outAdapterName = nameBuf;
            return true;
        }
    }
    return false;
}

bool runGpuTests(M6VerificationMetrics& metrics)
{
    metrics.gpuExecuted = true;

    ComPtr<ID3D12Device> device;
    if (!createHardwareDevice(device, metrics.adapterName))
    {
        std::fprintf(stderr, "[M6 GPU] Failed to create hardware D3D12 device\n");
        return false;
    }

    D3D12_COMMAND_QUEUE_DESC qDesc{};
    qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    if (FAILED(device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue))))
        return false;

    Config cfg{};
    cfg.render = {64, 36};
    cfg.output = {128, 72};

    NativeTemporalMotionGpuExecutor worldExecutor;
    if (FAILED(worldExecutor.initialize(
            device.Get(),
            queue.Get(),
            cfg,
            NativeUpscaleMode::NativeTemporalUpscale,
            DlssQuality::Quality,
            false)))
    {
        std::fprintf(stderr, "[M6 GPU] Failed to initialize M5 worldExecutor\n");
        return false;
    }

    NativeAssetCache assetCache;
    if (FAILED(assetCache.create(device.Get())))
        return false;

    NativeResourceArenaBudget arenaBudget{};
    arenaBudget.uploadArenaBytes = 2u * 1024u * 1024u;
    arenaBudget.cbvArenaBytes = 512u * 1024u;
    arenaBudget.srvDescriptorCapacity = 1024u;
    arenaBudget.samplerDescriptorCapacity = 256u;
    NativeResourceArena resourceArena;
    if (FAILED(resourceArena.initialize(device.Get(), 1u, arenaBudget)))
        return false;

    NativePipelineCache psoCache;

    NativeUiHudToolsGpuExecutor m6Executor;
    if (FAILED(m6Executor.initialize(worldExecutor, assetCache, resourceArena, psoCache)))
    {
        std::fprintf(stderr, "[M6 GPU] Failed to initialize M6 NativeUiHudToolsGpuExecutor\n");
        return false;
    }

    NativeGlAuditTracker glTracker;
    const auto stdView = makeTestLookAtRowMajor({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 5.0f}, {0.0f, 1.0f, 0.0f});
    const auto stdProj = makeTestPerspectiveRowMajor(1.04719755f, 16.0f / 9.0f, 0.1f, 100.0f);

    // ========================================================================
    // Suite 1: Login, Error/Recovery Banner & Complete UI Widget Composition
    // ========================================================================
    {
        // Frame 1A: Standalone Login + Error Recovery Banner without 3D world
        NativeM6FramePacket loginPkt{};
        loginPkt.frameNumber = 1u;
        loginPkt.deviceEpoch = 1u;
        loginPkt.dpiScale = 1.0f;
        loginPkt.worldView = stdView;
        loginPkt.worldProj = stdProj;
        loginPkt.loginAndRecovery.worldActive = false;
        loginPkt.loginAndRecovery.loginScreenActive = true;
        loginPkt.loginAndRecovery.errorRecoveryBannerActive = true;
        loginPkt.loginAndRecovery.progressFraction = 0.75f;
        loginPkt.loginAndRecovery.loginTitle = "FIREDODO D3D12 LOGIN";

        NativeM6FrameReceipt loginReceipt{};
        if (FAILED(m6Executor.executeM6Frame(loginPkt, glTracker, loginReceipt)))
        {
            std::fprintf(stderr, "[M6 GPU Suite 1] Standalone login frame failed\n");
            return false;
        }

        std::vector<std::uint8_t> loginBytes;
        std::uint32_t lw = 0, lh = 0, lPitch = 0;
        if (FAILED(worldExecutor.readbackSlotTextureBytes(
                loginReceipt.reservationId, 3, loginBytes, lw, lh, lPitch)))
        {
            return false;
        }

        for (std::uint32_t y = 0; y < lh; ++y)
        {
            for (std::uint32_t x = 0; x < lw; ++x)
            {
                const auto rgba = sampleHalfFloatRgba(loginBytes, lPitch, x, y);
                if (y >= 4u && y < 18u && rgba[0] > 0.65f && rgba[1] < 0.35f)
                    ++metrics.errorBannerActivePixels;
                if (y >= 18u && (rgba[0] > 0.10f || rgba[1] > 0.12f || rgba[2] > 0.20f))
                    ++metrics.loginStandaloneActivePixels;
            }
        }

        // Frame 1B & 1C: Full in-world UI with menu bar, status bar, 9-slice floater,
        // buttons, checkbox, scrollbar, glyph text, all 4 blend modes, M2/M3 frontendUiDraws,
        // and text input control with blinking caret + overflow text clipping
        auto runInWorldUiFrame = [&](Id frameNo, float elapsedSec, std::vector<std::uint8_t>& outBytes, std::uint32_t& outPitch) -> bool
        {
            NativeM6FramePacket pkt{};
            pkt.frameNumber = frameNo;
            pkt.deviceEpoch = 1u;
            pkt.dpiScale = 1.0f;
            pkt.worldView = stdView;
            pkt.worldProj = stdProj;
            pkt.explicitReset = Reset::FirstFrame;
            pkt.worldDraws.push_back(makeWorldQuadDraw(10u, 0.0f, 0.0f, 5.0f, 2.5f, 1.5f, {0.35f, 0.25f, 0.15f, 1.0f}));

            // Top menu bar
            NativeUiWidgetContract menuBar{};
            menuBar.widgetId = 1001u;
            menuBar.kind = NativeUiWidgetKind::MainMenuBar;
            menuBar.logicalX = 0.0f; menuBar.logicalY = 0.0f;
            menuBar.logicalWidth = 128.0f; menuBar.logicalHeight = 10.0f;
            menuBar.labelText = "WORLD BUILD";
            pkt.uiWidgets.push_back(menuBar);

            // Floater window
            NativeUiWidgetContract floater{};
            floater.widgetId = 1002u;
            floater.kind = NativeUiWidgetKind::FloaterWindow;
            floater.logicalX = 8.0f; floater.logicalY = 14.0f;
            floater.logicalWidth = 112.0f; floater.logicalHeight = 52.0f;
            floater.labelText = "PREFERENCES";
            pkt.uiWidgets.push_back(floater);

            // Push button + Checkbox (AlphaBlendPremultiplied) + Scrollbar (AdditiveHighlight)
            NativeUiWidgetContract btn{};
            btn.widgetId = 1003u;
            btn.kind = NativeUiWidgetKind::PushButton;
            btn.logicalX = 14.0f; btn.logicalY = 48.0f;
            btn.logicalWidth = 36.0f; btn.logicalHeight = 12.0f;
            btn.labelText = "APPLY";
            pkt.uiWidgets.push_back(btn);

            NativeUiWidgetContract chk{};
            chk.widgetId = 1004u;
            chk.kind = NativeUiWidgetKind::Checkbox;
            chk.blendMode = NativeUiBlendMode::AlphaBlendPremultiplied;
            chk.logicalX = 56.0f; chk.logicalY = 48.0f;
            chk.logicalWidth = 12.0f; chk.logicalHeight = 12.0f;
            pkt.uiWidgets.push_back(chk);

            NativeUiWidgetContract scrl{};
            scrl.widgetId = 1005u;
            scrl.kind = NativeUiWidgetKind::Scrollbar;
            scrl.blendMode = NativeUiBlendMode::AdditiveHighlight;
            scrl.logicalX = 112.0f; scrl.logicalY = 26.0f;
            scrl.logicalWidth = 6.0f; scrl.logicalHeight = 36.0f;
            pkt.uiWidgets.push_back(scrl);

            // Text input field at (16, 28, w=88, h=14) with selection [1..4] and blinking caret at char 8
            NativeTextInputControlContract ti{};
            ti.widgetId = 1006u;
            ti.logicalX = 16.0f;
            ti.logicalY = 28.0f;
            ti.logicalWidth = 88.0f;
            ti.logicalHeight = 14.0f;
            ti.text = "FIREDODO";
            ti.selectionStartChar = 1u;
            ti.selectionEndChar = 4u;
            ti.caretCharIndex = 8u;
            ti.focused = true;
            ti.caretBlinkPeriodSeconds = 1.0f;
            ti.elapsedSeconds = elapsedSec;
            pkt.textInputs.push_back(ti);

            // Narrow text input field at (72, 48, w=16, h=12) with long overflowing text to verify input clip stack
            NativeTextInputControlContract tiClip{};
            tiClip.widgetId = 1007u;
            tiClip.logicalX = 72.0f;
            tiClip.logicalY = 48.0f;
            tiClip.logicalWidth = 16.0f;
            tiClip.logicalHeight = 12.0f;
            tiClip.text = "OVERFLOW_TEXT_CLIPPED";
            tiClip.focused = false;
            pkt.textInputs.push_back(tiClip);

            // M2/M3 frontendUiDraws batch
            NativeUiDrawCommand feCmd{};
            feCmd.textureAssetId = 880000u;
            feCmd.textureRevision = 1u;
            feCmd.renderState.blendMode = NativeBlendMode::AlphaBlend;
            feCmd.renderState.scissorEnable = true;
            feCmd.renderState.scissorRect = {0, 66, 128, 72};
            feCmd.vertices = {
                {{0.f, 66.f, 0.f}, {0.f, 0.f}, {40, 180, 120, 255}},
                {{128.f, 66.f, 0.f}, {1.f, 0.f}, {40, 180, 120, 255}},
                {{128.f, 72.f, 0.f}, {1.f, 1.f}, {40, 180, 120, 255}},
                {{0.f, 72.f, 0.f}, {0.f, 1.f}, {40, 180, 120, 255}}};
            feCmd.indices = {0u, 1u, 2u, 0u, 2u, 3u};
            pkt.frontendUiDraws.push_back(feCmd);

            NativeM6FrameReceipt rec{};
            if (FAILED(m6Executor.executeM6Frame(pkt, glTracker, rec)))
                return false;
            metrics.inWorldUiDrawsRecorded = rec.uiDrawsRecorded;
            std::uint32_t w = 0, h = 0;
            return SUCCEEDED(worldExecutor.readbackSlotTextureBytes(
                rec.reservationId, 3, outBytes, w, h, outPitch));
        };

        std::vector<std::uint8_t> bytesCaretOn, bytesCaretOff;
        std::uint32_t pitchOn = 0, pitchOff = 0;
        if (!runInWorldUiFrame(2u, 0.15f, bytesCaretOn, pitchOn) ||
            !runInWorldUiFrame(3u, 0.75f, bytesCaretOff, pitchOff))
        {
            std::fprintf(stderr, "[M6 GPU Suite 1] In-world UI frames failed\n");
            return false;
        }

        // Caret at char 8 is at x = 16 + 2 + 8 * 8 = 82..83, y = 30..40
        for (std::uint32_t y = 30u; y < 40u; ++y)
        {
            for (std::uint32_t x = 82u; x <= 83u; ++x)
            {
                const auto cOn = sampleHalfFloatRgba(bytesCaretOn, pitchOn, x, y);
                const auto cOff = sampleHalfFloatRgba(bytesCaretOff, pitchOff, x, y);
                const float lOn = 0.2126f * cOn[0] + 0.7152f * cOn[1] + 0.0722f * cOn[2];
                const float lOff = 0.2126f * cOff[0] + 0.7152f * cOff[1] + 0.0722f * cOff[2];
                metrics.caretVisiblePeakLuma = std::max(metrics.caretVisiblePeakLuma, lOn);
                metrics.caretHiddenPeakLuma = std::max(metrics.caretHiddenPeakLuma, lOff);
            }
        }

        // Selection highlight is at x = 16 + 2 + [1..4]*8 = 26..50 vs unselected background at x = 76
        const auto selCol = sampleHalfFloatRgba(bytesCaretOff, pitchOff, 26u, 39u);
        const auto bgCol = sampleHalfFloatRgba(bytesCaretOff, pitchOff, 76u, 39u);
        metrics.selectionHighlightBlueDelta = selCol[2] - bgCol[2];

        // Verify tiClip overflowing text did not leak past x = 88 (72 + 16) into the floater background [90..108, 50..58]
        bool overflowTextClipped = true;
        for (std::uint32_t y = 50u; y < 58u; ++y)
        {
            for (std::uint32_t x = 90u; x < 108u; ++x)
            {
                const auto px = sampleHalfFloatRgba(bytesCaretOff, pitchOff, x, y);
                if (px[0] > 0.75f && px[1] > 0.75f && px[2] > 0.75f)
                    overflowTextClipped = false;
            }
        }

        metrics.suite1Passed =
            (metrics.loginStandaloneActivePixels > 500u) &&
            (metrics.errorBannerActivePixels > 100u) &&
            (metrics.inWorldUiDrawsRecorded >= 10u) &&
            (metrics.caretVisiblePeakLuma > metrics.caretHiddenPeakLuma + 0.35f) &&
            (metrics.selectionHighlightBlueDelta > 0.25f) &&
            overflowTextClipped;
        if (!metrics.suite1Passed)
        {
            std::fprintf(
                stderr,
                "[M6 GPU Suite 1] Verification assertions failed (loginPx=%u, errPx=%u, draws=%u, caretOn=%.3f, caretOff=%.3f, selBlueDelta=%.3f, clip=%d)\n",
                metrics.loginStandaloneActivePixels,
                metrics.errorBannerActivePixels,
                metrics.inWorldUiDrawsRecorded,
                metrics.caretVisiblePeakLuma,
                metrics.caretHiddenPeakLuma,
                metrics.selectionHighlightBlueDelta,
                overflowTextClipped ? 1 : 0);
            return false;
        }
    }

    // ========================================================================
    // Suite 2: Post-Upscale Native Output Resolution Sharpness & Tonemap Isolation
    // ========================================================================
    {
        auto runExposureUiFrame = [&](Id frameNo, float worldExposure, std::vector<std::uint8_t>& outBytes, std::uint32_t& outPitch) -> bool
        {
            NativeM6FramePacket pkt{};
            pkt.frameNumber = frameNo;
            pkt.deviceEpoch = 1u;
            pkt.dpiScale = 1.0f;
            pkt.targetExposure = worldExposure;
            pkt.targetGlowEnergy = 0.2f;
            pkt.explicitReset = Reset::FirstFrame;
            pkt.worldView = stdView;
            pkt.worldProj = stdProj;
            pkt.worldDraws.push_back(makeWorldQuadDraw(20u, 0.0f, 0.0f, 4.0f, 3.2f, 2.0f, {0.65f, 0.45f, 0.25f, 1.0f}));

            // Opaque 9-slice UI panel with 1px white border and crisp post-upscale glyph text at output coordinates (64, 16, 48x32)
            NativeUiWidgetContract panel{};
            panel.widgetId = 2001u;
            panel.kind = NativeUiWidgetKind::NineSlicePanel;
            panel.blendMode = NativeUiBlendMode::Opaque;
            panel.logicalX = 64.0f;
            panel.logicalY = 16.0f;
            panel.logicalWidth = 48.0f;
            panel.logicalHeight = 32.0f;
            panel.useNineSlice = true;
            panel.nineSlice.borderThicknessPx = 1.0f;
            panel.nineSlice.borderColor = {1.0f, 1.0f, 1.0f, 1.0f};
            panel.nineSlice.interiorFillColor = {0.10f, 0.20f, 0.40f, 1.0f};
            panel.labelText = "SHARP";
            panel.labelColor = {1.0f, 1.0f, 1.0f, 1.0f};
            pkt.uiWidgets.push_back(panel);

            NativeM6FrameReceipt rec{};
            if (FAILED(m6Executor.executeM6Frame(pkt, glTracker, rec)))
                return false;
            std::uint32_t w = 0, h = 0;
            return SUCCEEDED(worldExecutor.readbackSlotTextureBytes(
                rec.reservationId, 3, outBytes, w, h, outPitch));
        };

        std::vector<std::uint8_t> lowExpBytes, highExpBytes;
        std::uint32_t lowPitch = 0, highPitch = 0;
        if (!runExposureUiFrame(4u, 0.30f, lowExpBytes, lowPitch) ||
            !runExposureUiFrame(5u, 2.80f, highExpBytes, highPitch))
        {
            std::fprintf(stderr, "[M6 GPU Suite 2] Exposure isolation frames failed\n");
            return false;
        }

        // Measure 3D world luminance delta at (24, 36) (outside the UI panel)
        const auto wLow = sampleHalfFloatRgba(lowExpBytes, lowPitch, 24u, 36u);
        const auto wHigh = sampleHalfFloatRgba(highExpBytes, highPitch, 24u, 36u);
        const float lumaLow = 0.2126f * wLow[0] + 0.7152f * wLow[1] + 0.0722f * wLow[2];
        const float lumaHigh = 0.2126f * wHigh[0] + 0.7152f * wHigh[1] + 0.0722f * wHigh[2];
        metrics.worldExposureLumaDelta = std::fabs(lumaHigh - lumaLow);

        // Measure max channel diff across the entire UI panel + glyph text [64..111, 16..47]
        float maxUiDiff = 0.0f;
        float maxGlyphContrast = 0.0f;
        for (std::uint32_t y = 16u; y < 48u; ++y)
        {
            for (std::uint32_t x = 64u; x < 112u; ++x)
            {
                const auto uLow = sampleHalfFloatRgba(lowExpBytes, lowPitch, x, y);
                const auto uHigh = sampleHalfFloatRgba(highExpBytes, highPitch, x, y);
                for (int c = 0; c < 3; ++c)
                    maxUiDiff = std::max(maxUiDiff, std::fabs(uHigh[c] - uLow[c]));
                if (x >= 66u && x < 106u && y >= 18u && y < 30u)
                {
                    maxGlyphContrast = std::max(maxGlyphContrast, uHigh[0] - 0.10f);
                }
            }
        }
        metrics.uiExposureMaxChannelDiff = maxUiDiff;

        // Verify 1px crisp native output border at y=16 (border=1.0) vs y=40 (interior=0.10 R)
        const auto borderRowPx = sampleHalfFloatRgba(highExpBytes, highPitch, 80u, 16u);
        const auto interiorRowPx = sampleHalfFloatRgba(highExpBytes, highPitch, 80u, 40u);
        metrics.sharpSinglePixelBorderContrast = borderRowPx[0] - interiorRowPx[0];

        metrics.suite2Passed =
            (metrics.worldExposureLumaDelta > 0.08f) &&
            (metrics.uiExposureMaxChannelDiff < 1e-4f) &&
            (metrics.sharpSinglePixelBorderContrast > 0.80f) &&
            (maxGlyphContrast > 0.80f);
        if (!metrics.suite2Passed)
        {
            std::fprintf(
                stderr,
                "[M6 GPU Suite 2] Verification assertions failed (worldLumaDelta=%.4f, uiMaxDiff=%.6f, borderContrast=%.4f, glyphContrast=%.4f)\n",
                metrics.worldExposureLumaDelta,
                metrics.uiExposureMaxChannelDiff,
                metrics.sharpSinglePixelBorderContrast,
                maxGlyphContrast);
            return false;
        }
    }

    // ========================================================================
    // Suite 3: Hierarchical Clip/Scissor Stack & DPI Scaling (1.0x, 1.5x, 2.0x)
    // ========================================================================
    {
        NativeM6FramePacket clipPkt{};
        clipPkt.frameNumber = 6u;
        clipPkt.deviceEpoch = 1u;
        clipPkt.dpiScale = 1.0f;
        clipPkt.loginAndRecovery.worldActive = false;
        clipPkt.loginAndRecovery.loginScreenActive = false;
        clipPkt.loginAndRecovery.loginClearColor = {0.0f, 0.0f, 0.0f, 1.0f};
        clipPkt.worldView = stdView;
        clipPkt.worldProj = stdProj;

        // Oversized bright magenta widget clipped by Parent [20, 12, 84, 56] intersect Child [32, 18, 72, 48]
        NativeUiWidgetContract clippedWidget{};
        clippedWidget.widgetId = 3001u;
        clippedWidget.kind = NativeUiWidgetKind::NineSlicePanel;
        clippedWidget.useNineSlice = false;
        clippedWidget.blendMode = NativeUiBlendMode::Opaque;
        clippedWidget.logicalX = 4.0f;
        clippedWidget.logicalY = 4.0f;
        clippedWidget.logicalWidth = 120.0f;
        clippedWidget.logicalHeight = 64.0f;
        clippedWidget.solidOrTintColor = {1.0f, 0.0f, 1.0f, 1.0f};
        clippedWidget.hasParentClip = true;
        clippedWidget.parentLogicalClip = {20, 12, 84, 56};
        clippedWidget.hasChildClip = true;
        clippedWidget.childLogicalClip = {32, 18, 72, 48};
        clipPkt.uiWidgets.push_back(clippedWidget);

        // Disjoint zero-area clipped widget that must be culled
        NativeUiWidgetContract culledWidget = clippedWidget;
        culledWidget.widgetId = 3002u;
        culledWidget.hasParentClip = true;
        culledWidget.parentLogicalClip = {10, 10, 30, 30};
        culledWidget.hasChildClip = true;
        culledWidget.childLogicalClip = {80, 40, 110, 65};
        clipPkt.uiWidgets.push_back(culledWidget);

        NativeM6FrameReceipt clipRec{};
        if (FAILED(m6Executor.executeM6Frame(clipPkt, glTracker, clipRec)))
            return false;
        metrics.zeroAreaClipRejections = clipRec.zeroAreaClipRejections;

        std::vector<std::uint8_t> clipBytes;
        std::uint32_t cw = 0, ch = 0, cPitch = 0;
        if (FAILED(worldExecutor.readbackSlotTextureBytes(
                clipRec.reservationId, 3, clipBytes, cw, ch, cPitch)))
        {
            return false;
        }

        metrics.leakedPixelsOutsideNestedClip = 0u;
        metrics.insideNestedClipPixels = 0u;
        for (std::uint32_t y = 0; y < ch; ++y)
        {
            for (std::uint32_t x = 0; x < cw; ++x)
            {
                const auto rgba = sampleHalfFloatRgba(clipBytes, cPitch, x, y);
                const bool isMagenta = (rgba[0] > 0.5f && rgba[2] > 0.5f);
                const bool insideIntersection = (x >= 32u && x < 72u && y >= 18u && y < 48u);
                if (isMagenta)
                {
                    if (insideIntersection)
                        ++metrics.insideNestedClipPixels;
                    else
                        ++metrics.leakedPixelsOutsideNestedClip;
                }
            }
        }

        // Test DPI scaling 1.0x, 1.5x, 2.0x on a logical 24x12 widget at (10, 10)
        auto measureDpiWidgetWidth = [&](Id frameNo, float dpi) -> std::uint32_t
        {
            NativeM6FramePacket dpkt{};
            dpkt.frameNumber = frameNo;
            dpkt.deviceEpoch = 1u;
            dpkt.dpiScale = dpi;
            dpkt.loginAndRecovery.worldActive = false;
            dpkt.loginAndRecovery.loginScreenActive = false;
            dpkt.loginAndRecovery.loginClearColor = {0.0f, 0.0f, 0.0f, 1.0f};
            dpkt.worldView = stdView;
            dpkt.worldProj = stdProj;

            NativeUiWidgetContract w{};
            w.widgetId = 3010u;
            w.useNineSlice = false;
            w.blendMode = NativeUiBlendMode::Opaque;
            w.logicalX = 10.0f;
            w.logicalY = 10.0f;
            w.logicalWidth = 24.0f;
            w.logicalHeight = 12.0f;
            w.solidOrTintColor = {0.0f, 1.0f, 0.5f, 1.0f};
            dpkt.uiWidgets.push_back(w);

            NativeM6FrameReceipt drec{};
            if (FAILED(m6Executor.executeM6Frame(dpkt, glTracker, drec)))
                return 0u;
            std::vector<std::uint8_t> dbytes;
            std::uint32_t dw = 0, dh = 0, dpitch = 0;
            if (FAILED(worldExecutor.readbackSlotTextureBytes(drec.reservationId, 3, dbytes, dw, dh, dpitch)))
                return 0u;

            const std::uint32_t sampleY = static_cast<std::uint32_t>(std::round(14.0f * dpi));
            std::uint32_t countX = 0u;
            for (std::uint32_t x = 0; x < dw; ++x)
            {
                const auto c = sampleHalfFloatRgba(dbytes, dpitch, x, sampleY);
                if (c[1] > 0.5f)
                    ++countX;
            }
            return countX;
        };

        metrics.dpi100RenderedWidthPx = measureDpiWidgetWidth(7u, 1.0f);
        metrics.dpi150RenderedWidthPx = measureDpiWidgetWidth(8u, 1.5f);
        metrics.dpi200RenderedWidthPx = measureDpiWidgetWidth(9u, 2.0f);

        metrics.suite3Passed =
            (metrics.leakedPixelsOutsideNestedClip == 0u) &&
            (metrics.insideNestedClipPixels == (72u - 32u) * (48u - 18u)) &&
            (metrics.zeroAreaClipRejections == 1u) &&
            (metrics.dpi100RenderedWidthPx == 24u) &&
            (metrics.dpi150RenderedWidthPx == 36u) &&
            (metrics.dpi200RenderedWidthPx == 48u);
        if (!metrics.suite3Passed)
        {
            std::fprintf(
                stderr,
                "[M6 GPU Suite 3] Verification assertions failed (leaked=%u, inside=%u, zeroArea=%u, dpi=%u/%u/%u)\n",
                metrics.leakedPixelsOutsideNestedClip,
                metrics.insideNestedClipPixels,
                metrics.zeroAreaClipRejections,
                metrics.dpi100RenderedWidthPx,
                metrics.dpi150RenderedWidthPx,
                metrics.dpi200RenderedWidthPx);
            return false;
        }
    }

    // ========================================================================
    // Suite 4: Dynamic Web/Media/CEF Texture Updates (BGRA8 & RGBA8, Y-Flip & Retirement)
    // ========================================================================
    {
        const Id cefAssetId = 7750u;
        const std::uint32_t mw = 16u, mh = 16u;
        const std::uint32_t paddedPitch = mw * 4u + 32u; // 96 bytes per row

        // Revision 1: BGRA8_UNORM, flipVertical = false, solid pure Red (B=0, G=0, R=255, A=255)
        NativeWebMediaFramePacket cef1{};
        cef1.mediaAssetId = cefAssetId;
        cef1.frameRevision = 1u;
        cef1.width = mw;
        cef1.height = mh;
        cef1.sourceRowPitchBytes = paddedPitch;
        cef1.format = NativeCefMediaFormat::BGRA8_UNORM;
        cef1.flipVertical = false;
        cef1.pixelBytes.assign(static_cast<std::size_t>(mh) * paddedPitch, 0u);
        for (std::uint32_t y = 0; y < mh; ++y)
        {
            for (std::uint32_t x = 0; x < mw; ++x)
            {
                const std::size_t idx = static_cast<std::size_t>(y) * paddedPitch + x * 4u;
                cef1.pixelBytes[idx + 0] = 0u;   // B
                cef1.pixelBytes[idx + 1] = 0u;   // G
                cef1.pixelBytes[idx + 2] = 255u; // R
                cef1.pixelBytes[idx + 3] = 255u; // A
            }
        }

        NativeCachedTextureLease cefLease1{};
        if (FAILED(m6Executor.mediaProducer().submitMediaFrameToAssetCache(
                cef1, assetCache.completedFenceValue() + 1ull, assetCache, cefLease1)))
        {
            return false;
        }

        auto renderMediaQuadAndSample = [&](Id frameNo, std::uint64_t rev, std::array<float, 4>& outTopPx, std::array<float, 4>& outBotPx) -> bool
        {
            NativeM6FramePacket mpkt{};
            mpkt.frameNumber = frameNo;
            mpkt.deviceEpoch = 1u;
            mpkt.dpiScale = 1.0f;
            mpkt.loginAndRecovery.worldActive = false;
            mpkt.loginAndRecovery.loginScreenActive = false;
            mpkt.loginAndRecovery.loginClearColor = {0.0f, 0.0f, 0.0f, 1.0f};
            mpkt.worldView = stdView;
            mpkt.worldProj = stdProj;

            NativeUiWidgetContract mwgt{};
            mwgt.widgetId = 4001u;
            mwgt.kind = NativeUiWidgetKind::MediaSurfaceQuad;
            mwgt.blendMode = NativeUiBlendMode::Opaque;
            mwgt.useNineSlice = false;
            mwgt.logicalX = 16.0f;
            mwgt.logicalY = 16.0f;
            mwgt.logicalWidth = 32.0f;
            mwgt.logicalHeight = 32.0f;
            mwgt.textureAssetId = cefAssetId;
            mwgt.textureRevision = rev;
            mpkt.uiWidgets.push_back(mwgt);

            NativeM6FrameReceipt mrec{};
            if (FAILED(m6Executor.executeM6Frame(mpkt, glTracker, mrec)))
                return false;

            std::vector<std::uint8_t> mbytes;
            std::uint32_t w = 0, h = 0, pitch = 0;
            if (FAILED(worldExecutor.readbackSlotTextureBytes(mrec.reservationId, 3, mbytes, w, h, pitch)))
                return false;
            outTopPx = sampleHalfFloatRgba(mbytes, pitch, 32u, 20u);
            outBotPx = sampleHalfFloatRgba(mbytes, pitch, 32u, 44u);
            return true;
        };

        std::array<float, 4> top1{}, bot1{};
        if (!renderMediaQuadAndSample(10u, 1u, top1, bot1))
            return false;
        metrics.bgraSwizzleVerified = (top1[0] > 0.90f && top1[1] < 0.05f && top1[2] < 0.05f);

        // Revision 2: BGRA8_UNORM with flipVertical = true (source row 0 = Blue, source bottom row = Green)
        // Because flipVertical = true, rendered top should be Green and rendered bottom should be Blue!
        NativeWebMediaFramePacket cef2 = cef1;
        cef2.frameRevision = 2u;
        cef2.flipVertical = true;
        for (std::uint32_t y = 0; y < mh; ++y)
        {
            const bool isBottomHalfSrc = (y >= mh / 2u);
            for (std::uint32_t x = 0; x < mw; ++x)
            {
                const std::size_t idx = static_cast<std::size_t>(y) * paddedPitch + x * 4u;
                cef2.pixelBytes[idx + 0] = isBottomHalfSrc ? 0u : 255u;   // B
                cef2.pixelBytes[idx + 1] = isBottomHalfSrc ? 255u : 0u;   // G
                cef2.pixelBytes[idx + 2] = 0u;                            // R
                cef2.pixelBytes[idx + 3] = 255u;
            }
        }
        NativeCachedTextureLease cefLease2{};
        if (FAILED(m6Executor.mediaProducer().submitMediaFrameToAssetCache(
                cef2, assetCache.completedFenceValue() + 1ull, assetCache, cefLease2)))
        {
            return false;
        }

        std::array<float, 4> top2{}, bot2{};
        if (!renderMediaQuadAndSample(11u, 2u, top2, bot2))
            return false;
        metrics.verticalFlipVerified =
            (top2[1] > 0.90f && top2[2] < 0.05f) &&
            (bot2[2] > 0.90f && bot2[1] < 0.05f);

        // Hold an in-flight consumer fence on Revision 2 before upgrading to Revision 3
        // so Revision 2 enters delayed retirement queue until Frame 12 fence retires
        (void)assetCache.extendConsumerFence(cefAssetId, assetCache.completedFenceValue() + 1ull);

        // Revision 3: RGBA8_UNORM + verify non-monotonic revision 2 is rejected
        NativeWebMediaFramePacket cef3 = cef1;
        cef3.frameRevision = 3u;
        cef3.format = NativeCefMediaFormat::RGBA8_UNORM;
        cef3.flipVertical = false;
        NativeCachedTextureLease cefLease3{};
        if (FAILED(m6Executor.mediaProducer().submitMediaFrameToAssetCache(
                cef3, assetCache.completedFenceValue() + 1ull, assetCache, cefLease3)))
        {
            return false;
        }
        // Attempt stale revision 2 -> must fail
        NativeCachedTextureLease staleLease{};
        if (SUCCEEDED(m6Executor.mediaProducer().submitMediaFrameToAssetCache(
                cef2, assetCache.completedFenceValue() + 1ull, assetCache, staleLease)))
        {
            std::fprintf(stderr, "[M6 GPU Suite 4] Non-monotonic CEF revision was not rejected\n");
            return false;
        }

        std::array<float, 4> top3{}, bot3{};
        if (!renderMediaQuadAndSample(12u, 3u, top3, bot3))
            return false;

        const auto resReport = assetCache.queryResidency();
        metrics.mediaUploadedFrames = m6Executor.mediaProducer().uploadedFramesCount();
        metrics.mediaRejectedNonMonotonic = m6Executor.mediaProducer().rejectedNonMonotonicCount();
        metrics.retiredMediaTextures = static_cast<std::size_t>(
            resReport.versionUpgrades + resReport.delayedConsumerRetirements);

        metrics.suite4Passed =
            metrics.bgraSwizzleVerified &&
            metrics.verticalFlipVerified &&
            (metrics.mediaUploadedFrames == 3u) &&
            (metrics.mediaRejectedNonMonotonic == 1u) &&
            (resReport.versionUpgrades >= 2u) &&
            (resReport.delayedConsumerRetirements >= 1u) &&
            (metrics.retiredMediaTextures >= 3u);
        if (!metrics.suite4Passed)
        {
            std::fprintf(
                stderr,
                "[M6 GPU Suite 4] Verification assertions failed (bgra=%d, flip=%d, up=%u, rej=%u, verUp=%llu, delRet=%llu)\n",
                metrics.bgraSwizzleVerified ? 1 : 0,
                metrics.verticalFlipVerified ? 1 : 0,
                static_cast<unsigned int>(metrics.mediaUploadedFrames),
                static_cast<unsigned int>(metrics.mediaRejectedNonMonotonic),
                static_cast<unsigned long long>(resReport.versionUpgrades),
                static_cast<unsigned long long>(resReport.delayedConsumerRetirements));
            return false;
        }
    }

    // ========================================================================
    // Suite 5: World-Bound Overlays, Depth-Occluded Name Tags, HUD & GPU ID Picking Pass
    // ========================================================================
    {
        NativeM6FramePacket pickPkt{};
        pickPkt.frameNumber = 13u;
        pickPkt.deviceEpoch = 1u;
        pickPkt.dpiScale = 1.0f;
        pickPkt.explicitReset = Reset::FirstFrame;
        pickPkt.worldView = stdView;
        pickPkt.worldProj = stdProj;

        // Left 3D foreground occluder wall at x = -1.4, z = 2.2 (entityId = 101)
        pickPkt.worldDraws.push_back(
            makeWorldQuadDraw(101u, -1.4f, 0.0f, 2.2f, 0.9f, 0.9f, {0.65f, 0.25f, 0.15f, 1.0f}));
        // Right 3D far object at x = +1.4, z = 4.5 (entityId = 102)
        pickPkt.worldDraws.push_back(
            makeWorldQuadDraw(102u, 1.4f, 0.0f, 4.5f, 1.1f, 0.9f, {0.35f, 0.25f, 0.15f, 1.0f}));

        // Two World Name Tags at z = 4.2:
        // Tag 0 at (-1.4, 0.0, 4.2) -> occluded by foreground wall at z = 2.2!
        NativeWorldNameTagContract occludedTag{};
        occludedTag.entityId = 101u;
        occludedTag.widgetId = 5001u;
        occludedTag.worldAnchorPos = {-1.4f, 0.0f, 4.2f};
        occludedTag.logicalWidth = 28.0f;
        occludedTag.logicalHeight = 12.0f;
        occludedTag.nameText = "A";
        occludedTag.badgeColor = {0.0f, 0.65f, 1.0f, 0.95f};
        occludedTag.occludedAlphaMultiplier = 0.10f;
        pickPkt.worldNameTags.push_back(occludedTag);

        // Tag 1 at (+1.4, 0.0, 4.2) -> in front of far object at z = 4.5 (unoccluded!)
        NativeWorldNameTagContract unoccludedTag = occludedTag;
        unoccludedTag.entityId = 102u;
        unoccludedTag.widgetId = 5002u;
        unoccludedTag.worldAnchorPos = {1.4f, 0.0f, 4.2f};
        pickPkt.worldNameTags.push_back(unoccludedTag);

        // 3D World-Bound Gizmo at center (0.0, 0.0, 2.0) (objectId = 201, gizmoAxisOrSubPartId = 1, depth-tested)
        NativeWorldOverlayDrawContract gizmo{};
        gizmo.objectId = 201u;
        gizmo.gizmoAxisOrSubPartId = 1u;
        gizmo.kind = NativeWorldOverlayPrimitiveKind::TranslateGizmoAxisX;
        gizmo.color = {1.0f, 0.9f, 0.1f, 1.0f};
        gizmo.depthTestAgainstWorld = true;
        gizmo.pickable = true;
        const auto gizmoMesh = makeWorldQuadDraw(201u, 0.0f, 0.0f, 2.0f, 0.25f, 0.25f, {1.0f, 1.0f, 1.0f, 1.0f});
        gizmo.vertices = gizmoMesh.vertices;
        gizmo.indices = gizmoMesh.indices;
        pickPkt.worldOverlays.push_back(gizmo);

        // X-Ray 3D World-Bound Gizmo at (-1.4, 0.55, 3.0) BEHIND foreground wall (z=2.2) with depthTestAgainstWorld = false
        NativeWorldOverlayDrawContract xrayGizmo{};
        xrayGizmo.objectId = 202u;
        xrayGizmo.gizmoAxisOrSubPartId = 3u;
        xrayGizmo.kind = NativeWorldOverlayPrimitiveKind::TranslateGizmoAxisZ;
        xrayGizmo.color = {0.2f, 1.0f, 0.4f, 1.0f};
        xrayGizmo.depthTestAgainstWorld = false;
        xrayGizmo.pickable = true;
        const auto xrayMesh = makeWorldQuadDraw(202u, -1.4f, 0.55f, 3.0f, 0.18f, 0.18f, {1.0f, 1.0f, 1.0f, 1.0f});
        xrayGizmo.vertices = xrayMesh.vertices;
        xrayGizmo.indices = xrayMesh.indices;
        pickPkt.worldOverlays.push_back(xrayGizmo);

        // Orthographic HUD attachment at (8, 50, 24x16) (attachmentId = 301)
        NativeHudAttachmentDraw hud{};
        hud.attachmentId = 301u;
        hud.logicalX = 8.0f;
        hud.logicalY = 50.0f;
        hud.logicalWidth = 24.0f;
        hud.logicalHeight = 16.0f;
        hud.pickable = true;
        pickPkt.hudAttachments.push_back(hud);

        // Minimap overlay at top-left (widgetId = 6601)
        pickPkt.minimap.enabled = true;
        pickPkt.minimap.widgetId = 6601u;
        pickPkt.minimap.logicalX = 4.0f;
        pickPkt.minimap.logicalY = 4.0f;
        pickPkt.minimap.logicalSize = 20.0f;
        pickPkt.minimap.avatarMarkers.push_back({{8.0f, -6.0f}, {0.2f, 1.0f, 0.3f, 1.0f}});

        // 2D UI Floater button at (92, 50, 28x16) (widgetId = 401, subWidgetId = 7)
        NativeUiWidgetContract uiBtn{};
        uiBtn.widgetId = 401u;
        uiBtn.subWidgetId = 7u;
        uiBtn.kind = NativeUiWidgetKind::PushButton;
        uiBtn.logicalX = 92.0f;
        uiBtn.logicalY = 50.0f;
        uiBtn.logicalWidth = 28.0f;
        uiBtn.logicalHeight = 16.0f;
        uiBtn.pickable = true;
        pickPkt.uiWidgets.push_back(uiBtn);

        // Compute projected screen coordinates for left wall, center gizmo, X-ray gizmo, HUD, and UI widget
        const auto vp = multiplyRowMajor4x4(stdView, stdProj);
        float wallSx = 0.0f, wallSy = 0.0f, u0 = 0.0f, v0 = 0.0f, z0 = 0.0f;
        projectWorldAnchorToOutputScreen({-1.4f, 0.0f, 2.2f}, vp, cfg.output, wallSx, wallSy, u0, v0, z0);

        float xraySx = 0.0f, xraySy = 0.0f;
        projectWorldAnchorToOutputScreen({-1.4f, 0.55f, 3.0f}, vp, cfg.output, xraySx, xraySy, u0, v0, z0);

        float occTagSx = 0.0f, occTagSy = 0.0f;
        projectWorldAnchorToOutputScreen({-1.4f, 0.0f, 4.2f}, vp, cfg.output, occTagSx, occTagSy, u0, v0, z0);

        float unoccTagSx = 0.0f, unoccTagSy = 0.0f;
        projectWorldAnchorToOutputScreen({1.4f, 0.0f, 4.2f}, vp, cfg.output, unoccTagSx, unoccTagSy, u0, v0, z0);

        // 6 GPU cursor picking queries:
        // Q0: Left 3D wall
        pickPkt.pickingQueries.push_back({static_cast<std::uint32_t>(wallSx), static_cast<std::uint32_t>(wallSy)});
        // Q1: Center 3D depth-tested gizmo (64, 36)
        pickPkt.pickingQueries.push_back({64u, 36u});
        // Q2: HUD attachment (20, 58)
        pickPkt.pickingQueries.push_back({20u, 58u});
        // Q3: 2D UI button (106, 58)
        pickPkt.pickingQueries.push_back({106u, 58u});
        // Q4: X-ray 3D gizmo behind left 3D wall
        pickPkt.pickingQueries.push_back({static_cast<std::uint32_t>(std::round(xraySx)), static_cast<std::uint32_t>(std::round(xraySy))});
        // Q5: Minimap overlay (14, 14)
        pickPkt.pickingQueries.push_back({14u, 14u});

        NativeM6FrameReceipt pickRec{};
        if (FAILED(m6Executor.executeM6Frame(pickPkt, glTracker, pickRec)))
        {
            std::fprintf(stderr, "[M6 GPU Suite 5] Picking/Overlay frame failed\n");
            return false;
        }

        if (pickRec.evaluatedNameTagEffectiveAlphas.size() >= 2u)
        {
            metrics.occludedNameTagEffectiveAlpha = pickRec.evaluatedNameTagEffectiveAlphas[0];
            metrics.unoccludedNameTagEffectiveAlpha = pickRec.evaluatedNameTagEffectiveAlphas[1];
        }

        std::vector<std::uint8_t> pickFrameBytes;
        std::uint32_t pw = 0, ph = 0, pPitch = 0;
        if (FAILED(worldExecutor.readbackSlotTextureBytes(
                pickRec.reservationId, 3, pickFrameBytes, pw, ph, pPitch)))
        {
            return false;
        }
        const auto occPx = sampleHalfFloatRgba(
            pickFrameBytes, pPitch,
            static_cast<std::uint32_t>(std::round(occTagSx)),
            static_cast<std::uint32_t>(std::round(occTagSy)));
        const auto unoccPx = sampleHalfFloatRgba(
            pickFrameBytes, pPitch,
            static_cast<std::uint32_t>(std::round(unoccTagSx)),
            static_cast<std::uint32_t>(std::round(unoccTagSy)));
        metrics.occludedNameTagScreenBlue = occPx[2];
        metrics.unoccludedNameTagScreenBlue = unoccPx[2];

        bool xrayAndMinimapPicked = false;
        if (pickRec.pickingResults.size() == 6u)
        {
            metrics.pickedWorldObjectId = pickRec.pickingResults[0].primaryId;
            metrics.pickedGizmoObjectId = pickRec.pickingResults[1].primaryId;
            metrics.pickedGizmoAxisId = pickRec.pickingResults[1].subPartId;
            metrics.pickedHudAttachmentId = pickRec.pickingResults[2].primaryId;
            metrics.pickedUiWidgetId = pickRec.pickingResults[3].primaryId;
            metrics.pickedUiSubWidgetId = pickRec.pickingResults[3].subPartId;
            xrayAndMinimapPicked =
                (pickRec.pickingResults[4].domain == NativePickedDomain::WorldGizmoOrOverlay) &&
                (pickRec.pickingResults[4].primaryId == 202u) &&
                (pickRec.pickingResults[4].subPartId == 3u) &&
                (pickRec.pickingResults[5].domain == NativePickedDomain::HudAttachment) &&
                (pickRec.pickingResults[5].primaryId == 6601u);
        }

        // Dynamic readback capacity stress frame: > 128 picking queries (150) & > 64 world name tags (72)
        NativeM6FramePacket bulkPickPkt = pickPkt;
        bulkPickPkt.frameNumber = 14u;
        bulkPickPkt.pickingQueries.clear();
        for (std::uint32_t q = 0; q < 150u; ++q)
            bulkPickPkt.pickingQueries.push_back({106u, 58u});
        bulkPickPkt.worldNameTags.clear();
        for (std::uint32_t t = 0; t < 72u; ++t)
            bulkPickPkt.worldNameTags.push_back(unoccludedTag);

        NativeM6FrameReceipt bulkRec{};
        if (FAILED(m6Executor.executeM6Frame(bulkPickPkt, glTracker, bulkRec)) ||
            bulkRec.pickingResults.size() != 150u ||
            bulkRec.evaluatedNameTagEffectiveAlphas.size() != 72u ||
            bulkRec.pickingResults[149].primaryId != 401u)
        {
            std::fprintf(stderr, "[M6 GPU Suite 5] Dynamic >128 picking / >64 name tag readback failed\n");
            return false;
        }

        metrics.suite5Passed =
            (metrics.occludedNameTagEffectiveAlpha < metrics.unoccludedNameTagEffectiveAlpha * 0.25f) &&
            (metrics.unoccludedNameTagScreenBlue > metrics.occludedNameTagScreenBlue + 0.40f) &&
            (metrics.pickedWorldObjectId == 101u) &&
            (metrics.pickedGizmoObjectId == 201u) &&
            (metrics.pickedGizmoAxisId == 1u) &&
            (metrics.pickedHudAttachmentId == 301u) &&
            (metrics.pickedUiWidgetId == 401u) &&
            (metrics.pickedUiSubWidgetId == 7u) &&
            xrayAndMinimapPicked;
        if (!metrics.suite5Passed)
        {
            std::fprintf(stderr, "[M6 GPU Suite 5] Verification assertions failed\n");
            return false;
        }
    }

    // ========================================================================
    // Suite 6: Zero-GL Render-to-Texture Previews & 3-Mode Native Snapshots
    // ========================================================================
    {
        NativeM6FramePacket snapPkt{};
        snapPkt.frameNumber = 15u;
        snapPkt.deviceEpoch = 1u;
        snapPkt.dpiScale = 1.0f;
        snapPkt.explicitReset = Reset::FirstFrame;
        snapPkt.worldView = stdView;
        snapPkt.worldProj = stdProj;

        // Warm 3D world background quad covering the viewport
        snapPkt.worldDraws.push_back(
            makeWorldQuadDraw(601u, 0.0f, 0.0f, 4.5f, 3.8f, 2.4f, {0.55f, 0.35f, 0.18f, 1.0f}));

        // All 4 NativeRttPreviewKind variants in the SAME frame with heterogeneous extents (64x64, 48x48, 64x64, 32x32)
        NativeRttPreviewPassContract rttAvatar{};
        rttAvatar.kind = NativeRttPreviewKind::AvatarPreview;
        rttAvatar.publishedAssetId = 9101u;
        rttAvatar.publishedRevision = 1u;
        rttAvatar.extent = {64, 64};
        rttAvatar.clearColor = {0.10f, 0.20f, 0.85f, 1.0f};
        rttAvatar.viewMatrix = stdView;
        rttAvatar.projMatrix = stdProj;
        rttAvatar.previewDraws.push_back(
            makeWorldQuadDraw(901u, 0.0f, 0.0f, 3.0f, 1.2f, 1.2f, {0.20f, 0.85f, 0.95f, 1.0f}));
        snapPkt.rttPreviews.push_back(rttAvatar);

        NativeRttPreviewPassContract rttObj = rttAvatar;
        rttObj.kind = NativeRttPreviewKind::ObjectBuildPreview;
        rttObj.publishedAssetId = 9102u;
        rttObj.extent = {48, 48};
        snapPkt.rttPreviews.push_back(rttObj);

        NativeRttPreviewPassContract rttMat = rttAvatar;
        rttMat.kind = NativeRttPreviewKind::MaterialPreview;
        rttMat.publishedAssetId = 9103u;
        rttMat.extent = {64, 64};
        rttMat.publishWithMetadataSnapshot = true;
        snapPkt.rttPreviews.push_back(rttMat);

        NativeRttPreviewPassContract rttThumb = rttAvatar;
        rttThumb.kind = NativeRttPreviewKind::InventoryThumbnail;
        rttThumb.publishedAssetId = 9104u;
        rttThumb.extent = {32, 32};
        snapPkt.rttPreviews.push_back(rttThumb);

        // World overlay gizmo + HUD attachment (visible in Stage 1 & Stage 2, absent in Stage 0)
        NativeWorldOverlayDrawContract snapGizmo{};
        snapGizmo.objectId = 605u;
        snapGizmo.gizmoAxisOrSubPartId = 2u;
        snapGizmo.kind = NativeWorldOverlayPrimitiveKind::TranslateGizmoAxisY;
        snapGizmo.color = {0.15f, 0.90f, 0.35f, 1.0f};
        snapGizmo.depthTestAgainstWorld = true;
        snapGizmo.pickable = true;
        const auto snapGizmoMesh = makeWorldQuadDraw(605u, -1.8f, 0.7f, 3.0f, 0.20f, 0.20f, {1.0f, 1.0f, 1.0f, 1.0f});
        snapGizmo.vertices = snapGizmoMesh.vertices;
        snapGizmo.indices = snapGizmoMesh.indices;
        snapPkt.worldOverlays.push_back(snapGizmo);

        NativeHudAttachmentDraw hud{};
        hud.attachmentId = 602u;
        hud.logicalX = 8.0f;
        hud.logicalY = 8.0f;
        hud.logicalWidth = 28.0f;
        hud.logicalHeight = 18.0f;
        hud.color = {0.15f, 0.90f, 0.35f, 1.0f};
        snapPkt.hudAttachments.push_back(hud);

        // 2D UI Floater + embedded RTT Preview Quad (visible ONLY in Stage 2 FullCompositeWithUi)
        NativeUiWidgetContract floater{};
        floater.widgetId = 603u;
        floater.kind = NativeUiWidgetKind::FloaterWindow;
        floater.blendMode = NativeUiBlendMode::Opaque;
        floater.logicalX = 56.0f;
        floater.logicalY = 10.0f;
        floater.logicalWidth = 64.0f;
        floater.logicalHeight = 52.0f;
        snapPkt.uiWidgets.push_back(floater);

        NativeUiWidgetContract rttQuad{};
        rttQuad.widgetId = 604u;
        rttQuad.kind = NativeUiWidgetKind::RttPreviewQuad;
        rttQuad.blendMode = NativeUiBlendMode::Opaque;
        rttQuad.useNineSlice = false;
        rttQuad.logicalX = 64.0f;
        rttQuad.logicalY = 18.0f;
        rttQuad.logicalWidth = 48.0f;
        rttQuad.logicalHeight = 36.0f;
        rttQuad.textureAssetId = 9101u;
        rttQuad.textureRevision = 1u;
        snapPkt.uiWidgets.push_back(rttQuad);

        snapPkt.pickingQueries.push_back({80u, 36u});
        snapPkt.requestedSnapshots = {
            NativeSnapshotCaptureMode::WorldOnlyNoUi,
            NativeSnapshotCaptureMode::WorldPlusWorldOverlaysAndHud,
            NativeSnapshotCaptureMode::FullCompositeWithUi};

        NativeM6FrameReceipt snapRec{};
        if (FAILED(m6Executor.executeM6Frame(snapPkt, glTracker, snapRec)))
        {
            std::fprintf(stderr, "[M6 GPU Suite 6] RTT + 3-mode snapshot frame failed\n");
            return false;
        }

        metrics.rttPreviewsRendered = snapRec.rttPreviewsRendered;
        metrics.rttGpuDirectPublications = snapRec.rttGpuDirectPublications;

        // Verify all 10 stages execute in exact chronological order in snapRec.executedStages
        const std::vector<NativeUiPassOrderStage> expectedOrder = {
            NativeUiPassOrderStage::OffscreenRenderToTexturePreviews,
            NativeUiPassOrderStage::WorldSceneRenderAtRenderExtent,
            NativeUiPassOrderStage::WorldTemporalUpscaleAndTonemap,
            NativeUiPassOrderStage::SnapshotCaptureWorldOnly,
            NativeUiPassOrderStage::WorldBoundOverlaysAtRenderExtent,
            NativeUiPassOrderStage::WorldLabelsAndHudAtOutputExtent,
            NativeUiPassOrderStage::SnapshotCaptureWorldPlusHud,
            NativeUiPassOrderStage::ScreenSpaceUiCompositionAtOutput,
            NativeUiPassOrderStage::SnapshotCaptureFullComposite,
            NativeUiPassOrderStage::GpuPickingIdAndDepthPass};
        metrics.passOrderingExact = (snapRec.executedStages == expectedOrder);

        if (snapRec.capturedSnapshots.size() == 3u)
        {
            const auto& s0 = snapRec.capturedSnapshots[0];
            const auto& s1 = snapRec.capturedSnapshots[1];
            const auto& s2 = snapRec.capturedSnapshots[2];

            metrics.snapWorldOnlyWorldPixels = s0.worldPixelCount;
            metrics.snapWorldOnlyHudPixels = s0.worldOverlayAndHudPixelCount;
            metrics.snapWorldOnlyUiPixels = s0.uiFloaterPixelCount;

            metrics.snapPlusHudWorldPixels = s1.worldPixelCount;
            metrics.snapPlusHudHudPixels = s1.worldOverlayAndHudPixelCount;
            metrics.snapPlusHudUiPixels = s1.uiFloaterPixelCount;

            metrics.snapFullWorldPixels = s2.worldPixelCount;
            metrics.snapFullHudPixels = s2.worldOverlayAndHudPixelCount;
            metrics.snapFullUiPixels = s2.uiFloaterPixelCount;
            metrics.snapFullRttPixels = s2.rttPreviewPixelCount;
        }

        metrics.suite6Passed =
            (metrics.rttPreviewsRendered == 4u) &&
            (metrics.rttGpuDirectPublications == 4u) &&
            metrics.passOrderingExact &&
            (metrics.snapWorldOnlyWorldPixels > 2000u) &&
            (metrics.snapWorldOnlyHudPixels == 0u) &&
            (metrics.snapWorldOnlyUiPixels == 0u) &&
            (metrics.snapPlusHudWorldPixels > 1500u) &&
            (metrics.snapPlusHudHudPixels > 200u) &&
            (metrics.snapPlusHudUiPixels == 0u) &&
            (metrics.snapFullWorldPixels > 500u) &&
            (metrics.snapFullHudPixels > 200u) &&
            (metrics.snapFullUiPixels > 2000u) &&
            (metrics.snapFullRttPixels > 1000u);
        if (!metrics.suite6Passed)
        {
            std::fprintf(stderr, "[M6 GPU Suite 6] Verification assertions failed\n");
            return false;
        }
    }

    // ========================================================================
    // Suite 7: Resize, Close & Multi-Frame Resource Lifetime
    // ========================================================================
    {
        const std::array<Config, 4> resizeConfigs{{
            {{64, 36}, {128, 72}},
            {{80, 45}, {160, 90}},
            {{96, 54}, {192, 108}},
            {{64, 36}, {128, 72}}
        }};
        const std::array<float, 4> dpiCycle{1.0f, 1.5f, 2.0f, 1.0f};

        for (std::uint32_t i = 0; i < 12u; ++i)
        {
            const Config stepCfg = resizeConfigs[i % resizeConfigs.size()];
            if (FAILED(m6Executor.reconfigure(stepCfg, NativeUpscaleMode::NativeTemporalUpscale)))
            {
                std::fprintf(stderr, "[M6 GPU Suite 7] reconfigure failed at step %u\n", i);
                return false;
            }

            NativeM6FramePacket pkt{};
            pkt.frameNumber = 20u + i;
            pkt.deviceEpoch = 1u;
            pkt.dpiScale = dpiCycle[i % dpiCycle.size()];
            pkt.worldView = stdView;
            pkt.worldProj = stdProj;
            pkt.worldDraws.push_back(
                makeWorldQuadDraw(701u, 0.0f, 0.0f, 4.0f, 2.0f, 1.5f, {0.4f, 0.5f, 0.6f, 1.0f}));

            // Open/close floater on even vs odd frames
            if ((i % 2u) == 0u)
            {
                NativeUiWidgetContract w{};
                w.widgetId = 7001u + i;
                w.kind = NativeUiWidgetKind::FloaterWindow;
                w.logicalX = 12.0f;
                w.logicalY = 12.0f;
                w.logicalWidth = 40.0f;
                w.logicalHeight = 24.0f;
                w.labelText = "RESIZE TEST";
                pkt.uiWidgets.push_back(w);
            }

            NativeM6FrameReceipt rec{};
            if (FAILED(m6Executor.executeM6Frame(pkt, glTracker, rec)))
            {
                std::fprintf(stderr, "[M6 GPU Suite 7] executeM6Frame failed at step %u\n", i);
                return false;
            }
            if (rec.outputExtent.width != stepCfg.output.width ||
                rec.outputExtent.height != stepCfg.output.height)
            {
                return false;
            }
            ++metrics.multiFrameResizeIterations;
        }

        // Shutdown and re-initialize M6 executor to verify clean resource teardown & re-creation
        m6Executor.shutdown();
        if (FAILED(m6Executor.initialize(worldExecutor, assetCache, resourceArena, psoCache)))
            return false;

        const auto arenaStats = resourceArena.stats();
        const auto cacheReport = assetCache.queryResidency();
        metrics.finalArenaInFlightAllocations = static_cast<std::size_t>(
            arenaStats.uploadInFlightBytes + arenaStats.cbvInFlightBytes +
            arenaStats.srvInFlight + arenaStats.samplerInFlight);
        metrics.finalAssetCachePendingUploads = static_cast<std::size_t>(
            cacheReport.pendingUploadStagingBytes + cacheReport.pendingRetirementCount);
        metrics.glTotalDependencies = glTracker.totalDependencies() +
            threadNativeGlAuditTracker().totalDependencies();
        metrics.glUnexpectedViolations = glTracker.unexpectedViolations() +
            threadNativeGlAuditTracker().unexpectedViolations();

        metrics.suite7Passed =
            (metrics.multiFrameResizeIterations == 12u) &&
            (metrics.finalArenaInFlightAllocations == 0u) &&
            (metrics.finalAssetCachePendingUploads == 0u) &&
            (metrics.glTotalDependencies == 0u) &&
            (metrics.glUnexpectedViolations == 0u);
        if (!metrics.suite7Passed)
        {
            std::fprintf(stderr, "[M6 GPU Suite 7] Verification assertions failed\n");
            return false;
        }
    }

    m6Executor.shutdown();
    assetCache.clear();
    psoCache.clear();
    (void)worldExecutor.shutdown();

    metrics.gpuPassed =
        metrics.suite1Passed &&
        metrics.suite2Passed &&
        metrics.suite3Passed &&
        metrics.suite4Passed &&
        metrics.suite5Passed &&
        metrics.suite6Passed &&
        metrics.suite7Passed;
    return metrics.gpuPassed;
}

bool writeJsonReport(const std::string& path, const M6VerificationMetrics& m)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;

    out << std::fixed << std::setprecision(6);
    out << "{\n";
    out << "  \"milestone\": \"M6_UI_HUD_And_Tools_D3D12\",\n";
    out << "  \"cpuContractsPassed\": " << (m.cpuContractsPassed ? "true" : "false") << ",\n";
    out << "  \"gpuExecuted\": " << (m.gpuExecuted ? "true" : "false") << ",\n";
    out << "  \"gpuPassed\": " << (m.gpuPassed ? "true" : "false") << ",\n";
    out << "  \"adapterName\": \"" << m.adapterName << "\",\n";
    out << "  \"featureInventoryCount\": 11,\n";
    out << "  \"allUiFeaturesMask\": 2047,\n";
    out << "  \"suite1_loginErrorRecoveryAndWidgets\": {\n";
    out << "    \"passed\": " << (m.suite1Passed ? "true" : "false") << ",\n";
    out << "    \"loginStandaloneActivePixels\": " << m.loginStandaloneActivePixels << ",\n";
    out << "    \"errorBannerActivePixels\": " << m.errorBannerActivePixels << ",\n";
    out << "    \"inWorldUiDrawsRecorded\": " << m.inWorldUiDrawsRecorded << ",\n";
    out << "    \"caretVisiblePeakLuma\": " << m.caretVisiblePeakLuma << ",\n";
    out << "    \"caretHiddenPeakLuma\": " << m.caretHiddenPeakLuma << ",\n";
    out << "    \"selectionHighlightBlueDelta\": " << m.selectionHighlightBlueDelta << "\n";
    out << "  },\n";
    out << "  \"suite2_postUpscaleSharpnessAndTonemapIsolation\": {\n";
    out << "    \"passed\": " << (m.suite2Passed ? "true" : "false") << ",\n";
    out << "    \"worldExposureLumaDelta\": " << m.worldExposureLumaDelta << ",\n";
    out << "    \"uiExposureMaxChannelDiff\": " << m.uiExposureMaxChannelDiff << ",\n";
    out << "    \"sharpSinglePixelBorderContrast\": " << m.sharpSinglePixelBorderContrast << "\n";
    out << "  },\n";
    out << "  \"suite3_hierarchicalClipScissorAndDpi\": {\n";
    out << "    \"passed\": " << (m.suite3Passed ? "true" : "false") << ",\n";
    out << "    \"leakedPixelsOutsideNestedClip\": " << m.leakedPixelsOutsideNestedClip << ",\n";
    out << "    \"insideNestedClipPixels\": " << m.insideNestedClipPixels << ",\n";
    out << "    \"zeroAreaClipRejections\": " << m.zeroAreaClipRejections << ",\n";
    out << "    \"dpi100RenderedWidthPx\": " << m.dpi100RenderedWidthPx << ",\n";
    out << "    \"dpi150RenderedWidthPx\": " << m.dpi150RenderedWidthPx << ",\n";
    out << "    \"dpi200RenderedWidthPx\": " << m.dpi200RenderedWidthPx << "\n";
    out << "  },\n";
    out << "  \"suite4_dynamicWebMediaCefTextures\": {\n";
    out << "    \"passed\": " << (m.suite4Passed ? "true" : "false") << ",\n";
    out << "    \"mediaUploadedFrames\": " << m.mediaUploadedFrames << ",\n";
    out << "    \"mediaRejectedNonMonotonic\": " << m.mediaRejectedNonMonotonic << ",\n";
    out << "    \"bgraSwizzleVerified\": " << (m.bgraSwizzleVerified ? "true" : "false") << ",\n";
    out << "    \"verticalFlipVerified\": " << (m.verticalFlipVerified ? "true" : "false") << ",\n";
    out << "    \"retiredMediaTextures\": " << m.retiredMediaTextures << "\n";
    out << "  },\n";
    out << "  \"suite5_worldOverlaysDepthNameTagsHudAndPicking\": {\n";
    out << "    \"passed\": " << (m.suite5Passed ? "true" : "false") << ",\n";
    out << "    \"unoccludedNameTagEffectiveAlpha\": " << m.unoccludedNameTagEffectiveAlpha << ",\n";
    out << "    \"occludedNameTagEffectiveAlpha\": " << m.occludedNameTagEffectiveAlpha << ",\n";
    out << "    \"unoccludedNameTagScreenBlue\": " << m.unoccludedNameTagScreenBlue << ",\n";
    out << "    \"occludedNameTagScreenBlue\": " << m.occludedNameTagScreenBlue << ",\n";
    out << "    \"pickedWorldObjectId\": " << m.pickedWorldObjectId << ",\n";
    out << "    \"pickedGizmoObjectId\": " << m.pickedGizmoObjectId << ",\n";
    out << "    \"pickedGizmoAxisId\": " << m.pickedGizmoAxisId << ",\n";
    out << "    \"pickedHudAttachmentId\": " << m.pickedHudAttachmentId << ",\n";
    out << "    \"pickedUiWidgetId\": " << m.pickedUiWidgetId << ",\n";
    out << "    \"pickedUiSubWidgetId\": " << m.pickedUiSubWidgetId << "\n";
    out << "  },\n";
    out << "  \"suite6_zeroGlRttPreviewsAndThreeModeSnapshots\": {\n";
    out << "    \"passed\": " << (m.suite6Passed ? "true" : "false") << ",\n";
    out << "    \"rttPreviewsRendered\": " << m.rttPreviewsRendered << ",\n";
    out << "    \"rttGpuDirectPublications\": " << m.rttGpuDirectPublications << ",\n";
    out << "    \"passOrderingExact\": " << (m.passOrderingExact ? "true" : "false") << ",\n";
    out << "    \"snapWorldOnlyWorldPixels\": " << m.snapWorldOnlyWorldPixels << ",\n";
    out << "    \"snapWorldOnlyHudPixels\": " << m.snapWorldOnlyHudPixels << ",\n";
    out << "    \"snapWorldOnlyUiPixels\": " << m.snapWorldOnlyUiPixels << ",\n";
    out << "    \"snapPlusHudWorldPixels\": " << m.snapPlusHudWorldPixels << ",\n";
    out << "    \"snapPlusHudHudPixels\": " << m.snapPlusHudHudPixels << ",\n";
    out << "    \"snapPlusHudUiPixels\": " << m.snapPlusHudUiPixels << ",\n";
    out << "    \"snapFullWorldPixels\": " << m.snapFullWorldPixels << ",\n";
    out << "    \"snapFullHudPixels\": " << m.snapFullHudPixels << ",\n";
    out << "    \"snapFullUiPixels\": " << m.snapFullUiPixels << ",\n";
    out << "    \"snapFullRttPixels\": " << m.snapFullRttPixels << "\n";
    out << "  },\n";
    out << "  \"suite7_resizeCloseAndResourceLifetime\": {\n";
    out << "    \"passed\": " << (m.suite7Passed ? "true" : "false") << ",\n";
    out << "    \"multiFrameResizeIterations\": " << m.multiFrameResizeIterations << ",\n";
    out << "    \"finalArenaInFlightAllocations\": " << m.finalArenaInFlightAllocations << ",\n";
    out << "    \"finalAssetCachePendingUploads\": " << m.finalAssetCachePendingUploads << ",\n";
    out << "    \"glTotalDependencies\": " << m.glTotalDependencies << ",\n";
    out << "    \"glUnexpectedViolations\": " << m.glUnexpectedViolations << "\n";
    out << "  }\n";
    out << "}\n";
    return out.good();
}

} // namespace

int main(int argc, char** argv)
{
    bool runGpu = false;
    std::string reportPath;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--gpu")
            runGpu = true;
        else if (arg == "--cpu-only")
            runGpu = false;
        else if (arg == "--report" && (i + 1) < argc)
            reportPath = argv[++i];
    }

    M6VerificationMetrics metrics{};
    metrics.cpuContractsPassed = runCpuContractTests();
    if (!metrics.cpuContractsPassed)
        return 1;

    if (runGpu)
    {
        if (!runGpuTests(metrics))
            return 2;
    }

    if (!reportPath.empty())
    {
        if (!writeJsonReport(reportPath, metrics))
        {
            std::fprintf(stderr, "[M6] Failed to write JSON report to %s\n", reportPath.c_str());
            return 3;
        }
    }

    std::printf(
        "[M6 UI/HUD/Tools D3D12] PASS (cpu=%s, gpu=%s, adapter=%s)\n",
        metrics.cpuContractsPassed ? "OK" : "FAIL",
        metrics.gpuExecuted ? (metrics.gpuPassed ? "OK" : "FAIL") : "SKIPPED",
        metrics.adapterName.c_str());
    return 0;
}
