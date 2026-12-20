// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 M7 Verification Suite:
// Main Window HWND Exclusive Ownership, Frame/Epoch Inventory Completeness & Admission,
// Real DXGI Flip-Model SwapChain Presentation, Fenced Legacy<->Native Handoff,
// Resize/Minimize/Maximize/Fullscreen/DPI Lifecycle, SDR/HDR10 Output Policy,
// Consumer Retirement After Present & Missing-Pass Recovery Without Half-GL.

#include "../firedodo_native_main_window_presenter.h"

#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

static void require(bool condition, const char* message)
{
    if (!condition)
    {
        std::fprintf(stderr, "[M7 REQUIRE FAILED] %s\n", message ? message : "unknown");
        std::exit(1);
    }
}

#include "firedodo_native_admission_test.h"
#include "firedodo_native_inventory_test.h"

namespace
{
using namespace firedodo_native;
using Microsoft::WRL::ComPtr;

struct TestPools
{
    enum
    {
        POOL_SIMPLE,
        POOL_FULLBRIGHT,
        POOL_BUMP,
        POOL_MATERIALS,
        POOL_ALPHA_MASK,
        POOL_FULLBRIGHT_ALPHA_MASK,
        POOL_GRASS,
        POOL_TREE,
        POOL_GLTF_PBR,
        POOL_GLTF_PBR_ALPHA_MASK,
        POOL_ALPHA,
        POOL_ALPHA_PRE_WATER,
        POOL_ALPHA_POST_WATER,
        POOL_TERRAIN,
        POOL_AVATAR,
        POOL_CONTROL_AV,
        POOL_SKY,
        POOL_WL_SKY,
        POOL_WATER,
        POOL_VOIDWATER,
        POOL_WATEREXCLUSION,
        POOL_GLOW
    };
};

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

PoolInventory makeCompleteFrameInventory(
    Id frame,
    Id epoch,
    std::uint32_t certifiedMask = knownCoverage) noexcept
{
    PoolInventory inv{};
    inv.frame = frame;
    inv.epoch = epoch;
    observePool<TestPools>(inv, TestPools::POOL_SIMPLE);
    observePool<TestPools>(inv, TestPools::POOL_ALPHA);
    observePool<TestPools>(inv, TestPools::POOL_TERRAIN);
    observePool<TestPools>(inv, TestPools::POOL_AVATAR);
    observePool<TestPools>(inv, TestPools::POOL_SKY);
    observePool<TestPools>(inv, TestPools::POOL_WATER);
    observePool<TestPools>(inv, TestPools::POOL_GLOW);

    DrawFacts validDraw{};
    validDraw.indices = 36u;
    validDraw.vertexBuffer = true;
    validDraw.pbr = true;
    (void)inv.draws.observe(&validDraw);
    (void)inv.alpha.observeGroup(true, true, false, false);
    (void)inv.alpha.draws.observe(&validDraw);
    (void)inv.faces.observe(true, 36u, 24u, true);

    (void)inv.certifyFramePassesComplete(frame, epoch, certifiedMask);
    return inv;
}

AdmissionInput makeReadyAdmissionInput(
    Id frame,
    Id epoch,
    Config cfg = {{64, 36}, {128, 72}},
    Presenter presenter = Presenter::Legacy) noexcept
{
    AdmissionInput in{};
    in.requested = true;
    in.requireDlss = false;
    in.presenter = presenter;
    in.frame = frame;
    in.epoch = epoch;
    in.inventoryFrame = frame;
    in.inventoryEpoch = epoch;
    in.config = cfg;
    in.inventoryComplete = true;
    in.sessionReady = true;
    in.resourcesReady = true;
    in.dlssReady = true;
    in.nativeResolveReady = true;
    in.deviceFailed = false;
    in.required = Opaque | Alpha | Terrain | Avatar | Sky | Water | PostEffects | Hud | Ui;
    in.supported = knownCoverage;
    return in;
}

NativeM6FramePacket makeInteractiveMainWindowM6Frame(
    Id frame,
    Id epoch,
    Extent outputExtent,
    float dpiScale,
    float cameraOffsetX,
    const std::array<float, 4>& worldQuadHdrColor = {0.75f, 0.22f, 0.12f, 1.0f})
{
    NativeM6FramePacket pkt{};
    pkt.frameNumber = frame;
    pkt.deviceEpoch = epoch;
    pkt.dpiScale = dpiScale;

    const float aspect = (outputExtent.height > 0u)
        ? (static_cast<float>(outputExtent.width) / static_cast<float>(outputExtent.height))
        : (16.0f / 9.0f);
    pkt.worldView = makeTestLookAtRowMajor(
        {cameraOffsetX, 0.0f, 0.0f},
        {cameraOffsetX * 0.25f, 0.0f, 5.0f},
        {0.0f, 1.0f, 0.0f});
    pkt.worldProj = makeTestPerspectiveRowMajor(1.04719755f, aspect, 0.1f, 100.0f);
    pkt.worldDraws.push_back(makeWorldQuadDraw(301u, 0.0f, 0.0f, 4.5f, 2.2f, 1.4f, worldQuadHdrColor));

    // 3D Selection outline / gizmo overlay
    NativeWorldOverlayDrawContract gizmo{};
    gizmo.objectId = 301u;
    gizmo.gizmoAxisOrSubPartId = 1u;
    gizmo.kind = NativeWorldOverlayPrimitiveKind::TranslateGizmoAxisX;
    gizmo.color = {1.0f, 0.85f, 0.15f, 1.0f};
    gizmo.depthTestAgainstWorld = false;
    gizmo.pickable = true;
    NativeTemporalMotionVertex gv0{}, gv1{}, gv2{};
    gv0.position[0] = -0.6f; gv0.position[1] = -0.4f; gv0.position[2] = 4.2f;
    gv0.color[0] = 1.0f; gv0.color[1] = 1.0f; gv0.color[2] = 1.0f; gv0.color[3] = 1.0f;
    gv1.position[0] =  0.6f; gv1.position[1] = -0.4f; gv1.position[2] = 4.2f;
    gv1.color[0] = 1.0f; gv1.color[1] = 1.0f; gv1.color[2] = 1.0f; gv1.color[3] = 1.0f;
    gv2.position[0] =  0.0f; gv2.position[1] =  0.5f; gv2.position[2] = 4.2f;
    gv2.color[0] = 1.0f; gv2.color[1] = 1.0f; gv2.color[2] = 1.0f; gv2.color[3] = 1.0f;
    gizmo.vertices = {gv0, gv1, gv2};
    gizmo.indices = {0, 1, 2};
    pkt.worldOverlays.push_back(gizmo);

    // Depth-tested world name tag
    NativeWorldNameTagContract tag{};
    tag.entityId = 301u;
    tag.widgetId = 302u;
    tag.worldAnchorPos = {0.0f, 0.9f, 4.4f};
    tag.logicalWidth = 28.0f;
    tag.logicalHeight = 10.0f;
    tag.nameText = "Avatar";
    tag.badgeColor = {0.08f, 0.20f, 0.70f, 0.90f};
    tag.textColor = {0.95f, 0.98f, 1.00f, 1.00f};
    tag.occludedAlphaMultiplier = 0.2f;
    pkt.worldNameTags.push_back(tag);

    // HUD attachment quad
    NativeHudAttachmentDraw hud{};
    hud.attachmentId = 601u;
    hud.logicalX = 6.0f;
    hud.logicalY = 6.0f;
    hud.logicalWidth = 22.0f;
    hud.logicalHeight = 14.0f;
    hud.color = {0.12f, 0.86f, 0.35f, 1.0f};
    hud.labelText = "HUD";
    hud.pickable = true;
    pkt.hudAttachments.push_back(hud);

    // Post-upscale 2D UI panel at bottom-right (bright blue so presentedUiActivePixels detects it)
    const float uiRight = static_cast<float>(outputExtent.width) / std::max(dpiScale, 0.25f) - 6.0f;
    const float uiLeft = std::max(32.0f, uiRight - 36.0f);
    const float uiBottom = static_cast<float>(outputExtent.height) / std::max(dpiScale, 0.25f) - 6.0f;
    const float uiTop = std::max(24.0f, uiBottom - 18.0f);
    NativeUiDrawCommand ui{};
    ui.textureAssetId = 880000u;
    ui.textureRevision = 1u;
    ui.renderState.blendMode = NativeBlendMode::AlphaBlend;
    ui.renderState.scissorEnable = true;
    ui.renderState.scissorRect = {
        0, 0,
        static_cast<std::int32_t>(outputExtent.width),
        static_cast<std::int32_t>(outputExtent.height)};
    ui.vertices = {
        {{uiLeft,  uiTop,    0.0f}, {0.0f, 0.0f}, {40, 140, 250, 255}},
        {{uiRight, uiTop,    0.0f}, {1.0f, 0.0f}, {40, 140, 250, 255}},
        {{uiRight, uiBottom, 0.0f}, {1.0f, 1.0f}, {40, 140, 250, 255}},
        {{uiLeft,  uiBottom, 0.0f}, {0.0f, 1.0f}, {40, 140, 250, 255}}};
    ui.indices = {0, 1, 2, 0, 2, 3};
    pkt.frontendUiDraws.push_back(ui);

    return pkt;
}

std::array<std::uint8_t, 4> sampleBackbufferRgba8(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t rowPitch,
    std::uint32_t x,
    std::uint32_t y) noexcept
{
    const std::size_t offset =
        static_cast<std::size_t>(y) * rowPitch + static_cast<std::size_t>(x) * 4u;
    if (offset + 4u > bytes.size())
        return {0, 0, 0, 0};
    return {bytes[offset + 0], bytes[offset + 1], bytes[offset + 2], bytes[offset + 3]};
}

std::array<std::uint32_t, 4> sampleBackbufferRgb10A2(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t rowPitch,
    std::uint32_t x,
    std::uint32_t y) noexcept
{
    const std::size_t offset =
        static_cast<std::size_t>(y) * rowPitch + static_cast<std::size_t>(x) * 4u;
    if (offset + 4u > bytes.size())
        return {0u, 0u, 0u, 0u};
    std::uint32_t packed = 0u;
    std::memcpy(&packed, bytes.data() + offset, 4u);
    return {
        packed & 0x3FFu,
        (packed >> 10u) & 0x3FFu,
        (packed >> 20u) & 0x3FFu,
        (packed >> 30u) & 0x3u};
}

struct ScopedTestWindow
{
    HWND hwnd = nullptr;
    HINSTANCE hInstance = nullptr;
    std::wstring className = L"FiredodoNativeM7TestWindowClass";

    bool create(std::uint32_t width, std::uint32_t height)
    {
        hInstance = ::GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        wc.lpfnWndProc = ::DefWindowProcW;
        wc.hInstance = hInstance;
        wc.lpszClassName = className.c_str();
        ::RegisterClassExW(&wc);

        RECT rc{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        ::AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);
        hwnd = ::CreateWindowExW(
            0,
            className.c_str(),
            L"Firedodo M7 Native Main Window Presenter Test",
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            rc.right - rc.left,
            rc.bottom - rc.top,
            nullptr,
            nullptr,
            hInstance,
            nullptr);
        return hwnd != nullptr;
    }

    ~ScopedTestWindow()
    {
        if (hwnd != nullptr)
        {
            ::DestroyWindow(hwnd);
            hwnd = nullptr;
        }
    }
};

struct M7VerificationMetrics
{
    bool cpuContractsPassed = false;
    bool legacyAdmissionTestsPassed = false;
    bool legacyInventoryTestsPassed = false;
    bool gpuExecuted = false;
    bool gpuPassed = false;
    std::string adapterName = "None";

    // Suite 1: Frame/Epoch Completeness Inventory & Strict Admission
    bool suite1Passed = false;
    std::uint32_t admissionRejectedCasesVerified = 0;
    std::uint32_t admissionAcceptedCasesVerified = 0;
    bool inventoryReportCompleteFlagVerified = false;

    // Suite 2: Exclusive HWND Ownership & Fenced Backend Handoff
    bool suite2Passed = false;
    bool legacyToNativeHandoffVerified = false;
    bool delayedFenceBlockedPrematureDrain = false;
    bool nativeToLegacyDrainCompletedAfterFence = false;
    bool unsafeOwnershipQuarantineVerified = false;
    bool unsafeOwnershipEpochRecoveryVerified = false;
    std::uint64_t glAndDxgiSimultaneousPresentCount = 999u;

    // Suite 3: Continuous Interactive Main-HWND DXGI SwapChain Loop
    bool suite3Passed = false;
    std::uint32_t interactivePresentedFrames = 0;
    bool backBufferRotationVerified = false;
    bool tearingPresentVerified = false;
    bool consumerRetiredStrictlyAfterPresent = false;
    std::uint32_t presentedWorldActivePixels = 0;
    std::uint32_t presentedHudActivePixels = 0;
    std::uint32_t presentedUiActivePixels = 0;
    double meanInputToPresentUs = 0.0;
    double maxInputToPresentUs = 0.0;

    // Suite 4: Window Lifecycle (Resize, Minimize 0x0, Maximize, Restore, Fullscreen)
    bool suite4Passed = false;
    std::uint32_t resizeTransitionsSucceeded = 0;
    bool inFlightResizeBlockedWithoutWait = false;
    std::uint32_t minimizedSkippedPresents = 0;
    bool fullscreenRoundTripVerified = false;

    // Suite 5: Monitor/DPI Switch & Live SDR <-> HDR10 SwapChain Output Policy
    bool suite5Passed = false;
    std::uint32_t dpiMonitorTransitionsVerified = 0;
    bool sdrR8G8B8A8PresentVerified = false;
    bool hdr10R10G10B10A2PresentVerified = false;
    std::uint32_t hdr10PaperWhiteR10Code = 0;
    std::uint32_t hdr10ExpectedPqCode = 0;

    // Suite 6: Missing Pass / Lost Readiness Recovery Without Half-GL Corruption
    bool suite6Passed = false;
    std::uint32_t recoveryBannerPresentedPixels = 0;
    bool missingPassCleanFallbackToLegacyVerified = false;
    std::uint64_t totalDxgiSwapChainPresents = 0;
    std::uint64_t finalArenaInFlightAllocations = 999u;
    std::uint64_t finalAssetCachePendingUploads = 999u;
    std::uint64_t glUnexpectedViolations = 999u;
};

bool runCpuContractTests(M7VerificationMetrics& metrics)
{
    // 1. Run existing admission and inventory unit tests to prove 0 regressions
    testNativeAdmission();
    metrics.legacyAdmissionTestsPassed = true;

    testNativeInventory();
    metrics.legacyInventoryTestsPassed = true;

    // 2. Verify PoolInventory::complete() and inventoryReport() on certified vs incomplete frames
    {
        PoolInventory inv = makeCompleteFrameInventory(42u, 3u);
        if (!inv.complete())
        {
            std::fprintf(stderr, "[M7 CPU] Certified complete PoolInventory failed complete()\n");
            return false;
        }
        const std::string repOk = inventoryReport(inv);
        if (repOk.find("complete=true takeover=eligible") == std::string::npos)
        {
            std::fprintf(stderr, "[M7 CPU] inventoryReport did not mark certified inventory as eligible\n");
            return false;
        }

        // Unknown pool must invalidate completeness
        PoolInventory invUnknown = inv;
        observePool<TestPools>(invUnknown, 999u);
        if (invUnknown.complete())
        {
            std::fprintf(stderr, "[M7 CPU] Inventory with unknownPools > 0 was marked complete\n");
            return false;
        }

        // Missing UI pass certification must invalidate completeness
        PoolInventory invNoUi = makeCompleteFrameInventory(42u, 3u, knownCoverage & ~Ui);
        if (invNoUi.complete())
        {
            std::fprintf(stderr, "[M7 CPU] Inventory missing Ui pass was marked complete\n");
            return false;
        }

        // Truncated draw list must invalidate completeness
        PoolInventory invTrunc = inv;
        invTrunc.draws.truncated = true;
        if (invTrunc.complete())
        {
            std::fprintf(stderr, "[M7 CPU] Inventory with truncated draws was marked complete\n");
            return false;
        }

        // Null or missing-geometry draw entries must invalidate completeness
        PoolInventory invMissingGeom = inv;
        invMissingGeom.draws.missingGeometry = 1u;
        if (invMissingGeom.complete())
        {
            std::fprintf(stderr, "[M7 CPU] Inventory with missingGeometry > 0 was marked complete\n");
            return false;
        }
    }

    // 3. Verify evaluateWholeFrameAdmission across all admission states
    {
        const PoolInventory completeInv = makeCompleteFrameInventory(50u, 2u);
        const AdmissionInput baseIn = makeReadyAdmissionInput(50u, 2u);

        // PrepareNativeHandoff when transitioning from Legacy
        const Admission dHandoff = evaluateWholeFrameAdmission(completeInv, baseIn);
        if (dHandoff.action != AdmissionAction::PrepareNativeHandoff ||
            dHandoff.reason != AdmissionReason::Ready)
        {
            std::fprintf(stderr, "[M7 CPU] Expected PrepareNativeHandoff from Legacy presenter\n");
            return false;
        }

        // NativeFrame when already on Native
        AdmissionInput nativeIn = baseIn;
        nativeIn.presenter = Presenter::Native;
        const Admission dNative = evaluateWholeFrameAdmission(completeInv, nativeIn);
        if (dNative.action != AdmissionAction::NativeFrame ||
            dNative.reason != AdmissionReason::Ready)
        {
            std::fprintf(stderr, "[M7 CPU] Expected NativeFrame when presenter is already Native\n");
            return false;
        }

        // Reject stale inventory frame
        AdmissionInput staleIn = nativeIn;
        staleIn.frame = 51u;
        const Admission dStale = evaluateWholeFrameAdmission(completeInv, staleIn);
        if (dStale.action != AdmissionAction::DrainToLegacy ||
            dStale.reason != AdmissionReason::StaleInventory)
        {
            std::fprintf(stderr, "[M7 CPU] Expected StaleInventory on stale inventory frame\n");
            return false;
        }

        // Reject unsafe ownership / device failure
        AdmissionInput unsafeIn = nativeIn;
        unsafeIn.deviceFailed = true;
        const Admission dUnsafe = evaluateWholeFrameAdmission(completeInv, unsafeIn);
        if (dUnsafe.action != AdmissionAction::Stop ||
            dUnsafe.reason != AdmissionReason::UnsafeOwnership)
        {
            std::fprintf(stderr, "[M7 CPU] Expected Stop + UnsafeOwnership when deviceFailed is true\n");
            return false;
        }
    }

    // 4. Verify ST.2084 PQ encoding curve and latency telemetry contracts
    {
        const float pqZero = encodeLinearToSt2084Pq(0.0f);
        const float pqPaperWhite80 = encodeLinearToSt2084Pq(80.0f / 10000.0f);     // 80 nits -> ~0.485857
        const float pqPaperWhite203 = encodeLinearToSt2084Pq(203.0f / 10000.0f);   // 203 nits -> ~0.580689
        const float pqPeak = encodeLinearToSt2084Pq(1.0f);                         // 10000 nits -> 1.0
        if (pqZero != 0.0f ||
            std::fabs(pqPaperWhite80 - 0.485857f) > 0.002f ||
            std::fabs(pqPaperWhite203 - 0.580689f) > 0.002f ||
            std::fabs(pqPeak - 1.0f) > 0.001f)
        {
            std::fprintf(stderr, "[M7 CPU] ST.2084 PQ encoding check failed (pw80=%f, pw203=%f, peak=%f)\n",
                pqPaperWhite80, pqPaperWhite203, pqPeak);
            return false;
        }

        NativeInputToPresentLatencyReceipt lat{};
        lat.frameNumber = 1u;
        lat.inputTimestampUs = 1000ull;
        lat.frameAdmitUs = 1200ull;
        lat.gpuSubmitUs = 1600ull;
        lat.presentStartUs = 1900ull;
        lat.presentCompleteUs = 2400ull;
        lat.totalInputToPresentLatencyUs = 1400ull;
        lat.cpuAdmitToSubmitUs = 400ull;
        lat.presentCallDurationUs = 500ull;
        if (!lat.valid())
        {
            std::fprintf(stderr, "[M7 CPU] Valid NativeInputToPresentLatencyReceipt rejected\n");
            return false;
        }
        lat.presentCompleteUs = 1800ull; // non-monotonic
        if (lat.valid())
        {
            std::fprintf(stderr, "[M7 CPU] Non-monotonic NativeInputToPresentLatencyReceipt accepted\n");
            return false;
        }

        // Verify NativeDisplayPolicy -> SdrToneMapConfig bridge (PbrNeutralSrgb, AcesHillSrgb, ViewerLegacyNoPost, LinearSrgb)
        NativeDisplayPolicyInput dpIn{};
        dpIn.hdr = true;
        dpIn.tonemapType = 1u;
        dpIn.gamma = 1.15f;
        dpIn.manualExposure = 1.25f;
        dpIn.tonemapMix = 0.85f;
        NativeDisplayPolicy dpOut{};
        if (!selectNativeDisplayPolicy(dpIn, dpOut))
            return false;
        const SdrToneMapConfig sdrCfg = toSdrToneMapConfig(dpOut);
        if (!sdrCfg.valid() ||
            sdrCfg.transfer != SdrTransfer::AcesHillSrgb ||
            std::fabs(sdrCfg.legacyGamma - 1.15f) > 1e-5f ||
            std::fabs(sdrCfg.manualExposure - 1.25f) > 1e-5f ||
            std::fabs(sdrCfg.tonemapMix - 0.85f) > 1e-5f)
        {
            std::fprintf(stderr, "[M7 CPU] toSdrToneMapConfig failed validation\n");
            return false;
        }
    }

    metrics.cpuContractsPassed = true;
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

bool runGpuTests(M7VerificationMetrics& metrics)
{
    metrics.gpuExecuted = true;

    ComPtr<ID3D12Device> device;
    if (!createHardwareDevice(device, metrics.adapterName))
    {
        std::fprintf(stderr, "[M7 GPU] Failed to create hardware D3D12 device\n");
        return false;
    }

    D3D12_COMMAND_QUEUE_DESC qDesc{};
    qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    if (FAILED(device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue))))
        return false;

    ScopedTestWindow window;
    if (!window.create(128u, 72u))
    {
        std::fprintf(stderr, "[M7 GPU] Failed to create Win32 test HWND\n");
        return false;
    }

    const Config baseCfg{{64, 36}, {128, 72}};

    NativeTemporalMotionGpuExecutor worldExecutor;
    if (FAILED(worldExecutor.initialize(
            device.Get(),
            queue.Get(),
            baseCfg,
            NativeUpscaleMode::NativeTemporalUpscale,
            DlssQuality::Quality,
            false)))
    {
        std::fprintf(stderr, "[M7 GPU] Failed to initialize M5 worldExecutor\n");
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
        std::fprintf(stderr, "[M7 GPU] Failed to initialize M6 NativeUiHudToolsGpuExecutor\n");
        return false;
    }

    NativeMainWindowPresenter presenter;
    if (FAILED(presenter.initialize(
            device.Get(),
            queue.Get(),
            &m6Executor,
            &assetCache,
            &resourceArena,
            baseCfg,
            NativeUpscaleMode::NativeTemporalUpscale,
            DlssQuality::Quality)))
    {
        std::fprintf(stderr, "[M7 GPU] Failed to initialize M7 NativeMainWindowPresenter\n");
        return false;
    }

    NativeGlAuditTracker glTracker;

    // ========================================================================
    // Suite 1: Frame/Epoch Completeness Inventory & Strict Admission
    // ========================================================================
    {
        std::uint32_t rejectedCount = 0;
        std::uint32_t acceptedCount = 0;

        const PoolInventory validInv = makeCompleteFrameInventory(1u, 1u);
        const AdmissionInput validIn = makeReadyAdmissionInput(1u, 1u, baseCfg, Presenter::Legacy);

        // Case 1: Stale frame mismatch -> reject StaleInventory
        AdmissionInput staleFrameIn = validIn;
        staleFrameIn.frame = 2u;
        const Admission r1 = evaluateWholeFrameAdmission(validInv, staleFrameIn);
        if (r1.action == AdmissionAction::LegacyFrame && r1.reason == AdmissionReason::StaleInventory)
            ++rejectedCount;

        // Case 2: Stale epoch mismatch -> reject StaleInventory
        AdmissionInput staleEpochIn = validIn;
        staleEpochIn.epoch = 2u;
        const Admission r2 = evaluateWholeFrameAdmission(validInv, staleEpochIn);
        if (r2.action == AdmissionAction::LegacyFrame && r2.reason == AdmissionReason::StaleInventory)
            ++rejectedCount;

        // Case 3: Uncertified inventory -> reject IncompleteInventory
        PoolInventory uncertInv = validInv;
        uncertInv.invalidatePassCertification();
        const Admission r3 = evaluateWholeFrameAdmission(uncertInv, validIn);
        if (r3.action == AdmissionAction::LegacyFrame && r3.reason == AdmissionReason::IncompleteInventory)
            ++rejectedCount;

        // Case 4: Missing PostEffects coverage -> reject UnsupportedCoverage
        AdmissionInput incompleteCovIn = validIn;
        incompleteCovIn.supported &= ~PostEffects;
        const Admission r4 = evaluateWholeFrameAdmission(validInv, incompleteCovIn);
        if (r4.action == AdmissionAction::LegacyFrame && r4.reason == AdmissionReason::UnsupportedCoverage)
            ++rejectedCount;

        // Case 5: Missing resolve -> reject MissingResolve
        AdmissionInput noResolveIn = validIn;
        noResolveIn.nativeResolveReady = false;
        noResolveIn.requireDlss = false;
        const Admission r5 = evaluateWholeFrameAdmission(validInv, noResolveIn);
        if (r5.action == AdmissionAction::LegacyFrame && r5.reason == AdmissionReason::MissingResolve)
            ++rejectedCount;

        // Case 6: Certified complete -> accept PrepareNativeHandoff from Legacy
        const Admission a1 = evaluateWholeFrameAdmission(validInv, validIn);
        if (a1.action == AdmissionAction::PrepareNativeHandoff && a1.reason == AdmissionReason::Ready)
            ++acceptedCount;

        // Case 7: Certified complete -> accept NativeFrame from Native
        AdmissionInput nativeIn = validIn;
        nativeIn.presenter = Presenter::Native;
        const Admission a2 = evaluateWholeFrameAdmission(validInv, nativeIn);
        if (a2.action == AdmissionAction::NativeFrame && a2.reason == AdmissionReason::Ready)
            ++acceptedCount;

        const std::string rep = inventoryReport(validInv);
        metrics.inventoryReportCompleteFlagVerified =
            (rep.find("complete=true takeover=eligible") != std::string::npos);
        metrics.admissionRejectedCasesVerified = rejectedCount;
        metrics.admissionAcceptedCasesVerified = acceptedCount;
        metrics.suite1Passed =
            (rejectedCount == 5u) &&
            (acceptedCount == 2u) &&
            metrics.inventoryReportCompleteFlagVerified;
        if (!metrics.suite1Passed)
        {
            std::fprintf(stderr, "[M7 GPU] Suite 1 failed (rejected=%u, accepted=%u, report=%d)\n",
                rejectedCount, acceptedCount, metrics.inventoryReportCompleteFlagVerified ? 1 : 0);
            return false;
        }
    }

    // ========================================================================
    // Suite 2: Exclusive HWND Ownership & Fenced Backend Handoff
    // ========================================================================
    {
        if (presenter.handoffState() != PresenterHandoffState::LegacyActive ||
            presenter.activePresenter() != Presenter::Legacy ||
            presenter.shouldSuppressLegacyGlSwapBuffers())
        {
            std::fprintf(stderr, "[M7 GPU] Initial presenter state was not LegacyActive\n");
            return false;
        }

        // Frame 1: Certified complete frame triggers Legacy -> PreparingNativeHandoff -> NativeActive
        NativeMainWindowPresentPacket pkt1{};
        pkt1.frameInventory = makeCompleteFrameInventory(1u, 1u);
        pkt1.admissionInput = makeReadyAdmissionInput(1u, 1u, baseCfg, Presenter::Legacy);
        pkt1.m6FramePacket = makeInteractiveMainWindowM6Frame(1u, 1u, {128u, 72u}, 1.0f, 0.0f);
        pkt1.outputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
        pkt1.syncInterval = 0u;

        NativeMainWindowPresentReceipt rec1{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, pkt1, glTracker, rec1)))
        {
            std::fprintf(stderr, "[M7 GPU] Suite 2 Frame 1 handoff present failed\n");
            return false;
        }

        metrics.legacyToNativeHandoffVerified =
            rec1.dxgiPresentExecuted &&
            rec1.legacyGlSwapBuffersSuppressed &&
            rec1.activePresenterBefore == Presenter::Legacy &&
            rec1.activePresenterAfter == Presenter::Native &&
            rec1.handoffStateAfter == PresenterHandoffState::NativeActive &&
            presenter.activePresenter() == Presenter::Native &&
            presenter.shouldSuppressLegacyGlSwapBuffers();

        // Simulate an in-flight present fence hold and verify tryCompleteNativeToLegacyDrain()
        // refuses premature handoff with DXGI_ERROR_WAS_STILL_DRAWING while keeping GL suppressed
        const std::uint64_t holdFence = presenter.lastSubmittedPresentFence() + 5ull;
        presenter.simulateInFlightPresentFenceHold(holdFence);
        if (FAILED(presenter.beginNativeToLegacyDrain()))
            return false;

        const HRESULT prematureHr = presenter.tryCompleteNativeToLegacyDrain();
        metrics.delayedFenceBlockedPrematureDrain =
            (prematureHr == DXGI_ERROR_WAS_STILL_DRAWING) &&
            (presenter.handoffState() == PresenterHandoffState::DrainingNativeToLegacy) &&
            presenter.shouldSuppressLegacyGlSwapBuffers();

        // Release the simulated fence hold and complete the drain to LegacyActive
        presenter.releaseSimulatedInFlightPresentFenceHold();
        const HRESULT completeHr = presenter.tryCompleteNativeToLegacyDrain();
        metrics.nativeToLegacyDrainCompletedAfterFence =
            SUCCEEDED(completeHr) &&
            (presenter.handoffState() == PresenterHandoffState::LegacyActive) &&
            (presenter.activePresenter() == Presenter::Legacy) &&
            !presenter.shouldSuppressLegacyGlSwapBuffers();

        // Test UnsafeOwnership quarantine (1: admission-level deviceFailed == true)
        NativeMainWindowPresentPacket unsafePkt = pkt1;
        unsafePkt.frameInventory = makeCompleteFrameInventory(2u, 1u);
        unsafePkt.admissionInput = makeReadyAdmissionInput(2u, 1u, baseCfg, Presenter::Legacy);
        unsafePkt.admissionInput.deviceFailed = true;
        unsafePkt.m6FramePacket = makeInteractiveMainWindowM6Frame(2u, 1u, {128u, 72u}, 1.0f, 0.0f);

        NativeMainWindowPresentReceipt unsafeRec{};
        const HRESULT unsafeHr = presenter.presentMainWindowFrame(window.hwnd, unsafePkt, glTracker, unsafeRec);
        const bool admissionQuarantineOk =
            (unsafeHr == DXGI_ERROR_DEVICE_REMOVED) &&
            !unsafeRec.dxgiPresentExecuted &&
            unsafeRec.admission.action == AdmissionAction::Stop &&
            unsafeRec.admission.reason == AdmissionReason::UnsafeOwnership &&
            presenter.handoffState() == PresenterHandoffState::StoppedUnsafeOwnership &&
            presenter.shouldSuppressLegacyGlSwapBuffers();

        // Recover on epoch = 2, then test mid-Present DXGI_ERROR_DEVICE_REMOVED fault injection
        if (FAILED(presenter.recoverFromUnsafeOwnershipOnNewEpoch(
                2u, window.hwnd, baseCfg, NativeSwapChainOutputMode::SdrRgba8UnormG22P709)))
        {
            std::fprintf(stderr, "[M7 GPU] recoverFromUnsafeOwnershipOnNewEpoch failed\n");
            return false;
        }

        presenter.simulatePresentFailureNextFrame(DXGI_ERROR_DEVICE_REMOVED);
        NativeMainWindowPresentPacket midPresentFailPkt = pkt1;
        midPresentFailPkt.frameInventory = makeCompleteFrameInventory(3u, 2u);
        midPresentFailPkt.admissionInput = makeReadyAdmissionInput(3u, 2u, baseCfg, Presenter::Native);
        midPresentFailPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(3u, 2u, {128u, 72u}, 1.0f, 0.0f);

        NativeMainWindowPresentReceipt midFailRec{};
        const HRESULT midFailHr = presenter.presentMainWindowFrame(window.hwnd, midPresentFailPkt, glTracker, midFailRec);
        Id retiredWhileQuarantined = 0;
        (void)worldExecutor.timeline()->retired(retiredWhileQuarantined);
        const bool midPresentQuarantineOk =
            (midFailHr == DXGI_ERROR_DEVICE_REMOVED) &&
            !midFailRec.dxgiPresentExecuted &&
            (midFailRec.m6Receipt.m6ConsumerReservationId > 0) &&
            (retiredWhileQuarantined < midFailRec.m6Receipt.m6ConsumerReservationId) &&
            (presenter.handoffState() == PresenterHandoffState::StoppedUnsafeOwnership) &&
            (presenter.tryCompleteNativeToLegacyDrain() == DXGI_ERROR_DEVICE_REMOVED) &&
            presenter.shouldSuppressLegacyGlSwapBuffers();

        metrics.unsafeOwnershipQuarantineVerified = admissionQuarantineOk && midPresentQuarantineOk;

        // Recover from mid-Present StoppedUnsafeOwnership on new device epoch (epoch = 2)
        if (FAILED(presenter.recoverFromUnsafeOwnershipOnNewEpoch(
                2u, window.hwnd, baseCfg, NativeSwapChainOutputMode::SdrRgba8UnormG22P709)))
        {
            std::fprintf(stderr, "[M7 GPU] recoverFromUnsafeOwnershipOnNewEpoch after mid-Present failure failed\n");
            return false;
        }
        Id retiredAfterEpochRecovery = 0;
        (void)worldExecutor.timeline()->retired(retiredAfterEpochRecovery);
        metrics.unsafeOwnershipEpochRecoveryVerified =
            (presenter.handoffState() == PresenterHandoffState::NativeActive) &&
            (presenter.activePresenter() == Presenter::Native) &&
            (retiredAfterEpochRecovery >= midFailRec.m6Receipt.m6ConsumerReservationId);

        const auto ownTel = presenter.ownershipTelemetry();
        metrics.suite2Passed =
            metrics.legacyToNativeHandoffVerified &&
            metrics.delayedFenceBlockedPrematureDrain &&
            metrics.nativeToLegacyDrainCompletedAfterFence &&
            metrics.unsafeOwnershipQuarantineVerified &&
            metrics.unsafeOwnershipEpochRecoveryVerified &&
            (ownTel.glAndDxgiSimultaneousPresentCount == 0u);
        if (!metrics.suite2Passed)
        {
            std::fprintf(stderr, "[M7 GPU] Suite 2 failed\n");
            return false;
        }
    }

    // ========================================================================
    // Suite 3: Continuous Interactive Main-HWND DXGI SwapChain Loop
    // ========================================================================
    {
        std::vector<std::uint32_t> observedBackBufferIndices;
        double sumLatencyUs = 0.0;
        double maxLatencyUs = 0.0;
        bool allPresentsSucceeded = true;
        bool allConsumerRetiredAfterPresent = true;
        bool tearingVerified = false;

        for (std::uint32_t i = 0; i < 6u; ++i)
        {
            const Id frameNo = 10u + i;
            const Id epochNo = 2u;
            const float camOffset = static_cast<float>(i) * 0.08f;

            NativeMainWindowPresentPacket pkt{};
            pkt.frameInventory = makeCompleteFrameInventory(frameNo, epochNo);
            pkt.admissionInput = makeReadyAdmissionInput(frameNo, epochNo, baseCfg, Presenter::Native);
            pkt.m6FramePacket = makeInteractiveMainWindowM6Frame(frameNo, epochNo, {128u, 72u}, 1.0f, camOffset);
            pkt.outputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
            // Alternate syncInterval = 0 (tearing) and syncInterval = 1 (vsync)
            pkt.syncInterval = (i % 2u == 0u) ? 0u : 1u;
            pkt.enablePresentedBackbufferReadback = (i == 5u);

            NativeMainWindowPresentReceipt rec{};
            if (FAILED(presenter.presentMainWindowFrame(window.hwnd, pkt, glTracker, rec)) ||
                !rec.dxgiPresentExecuted ||
                !rec.evaluatedSdrToneMap.valid() ||
                !rec.latency.valid())
            {
                allPresentsSucceeded = false;
                break;
            }

            observedBackBufferIndices.push_back(rec.backBufferIndex);
            if (!rec.consumerRetiredStrictlyAfterPresent ||
                rec.presentFenceValueSignaledAfterPresent == 0u ||
                rec.retiredReservationBeforePresent >= rec.m6ConsumerReservationRetiredAfterPresent ||
                rec.retiredReservationAfterPresent < rec.m6ConsumerReservationRetiredAfterPresent)
            {
                allConsumerRetiredAfterPresent = false;
            }
            if (pkt.syncInterval == 0u &&
                (!presenter.allowTearingSupported() || (rec.presentFlagsUsed & DXGI_PRESENT_ALLOW_TEARING) != 0u))
            {
                tearingVerified = true;
            }

            const double latUs = static_cast<double>(rec.latency.totalInputToPresentLatencyUs);
            sumLatencyUs += latUs;
            maxLatencyUs = std::max(maxLatencyUs, latUs);

            if (i == 5u)
            {
                // Inspect presented R8G8B8A8_UNORM swapchain backbuffer pixels:
                // 1. World region around center (44..84, 26..48)
                // 2. HUD attachment region around (7..27, 7..19)
                // 3. Post-upscale 2D UI panel region around bottom-right (88..120, 50..65)
                std::uint32_t worldCount = 0;
                for (std::uint32_t y = 26u; y < 48u; ++y)
                {
                    for (std::uint32_t x = 44u; x < 84u; ++x)
                    {
                        const auto px = sampleBackbufferRgba8(
                            rec.presentedBackbufferBytes, rec.presentedBackbufferRowPitch, x, y);
                        if (px[0] > 40u || px[1] > 20u || px[2] > 20u)
                            ++worldCount;
                    }
                }
                std::uint32_t hudCount = 0;
                for (std::uint32_t y = 7u; y < 19u; ++y)
                {
                    for (std::uint32_t x = 7u; x < 27u; ++x)
                    {
                        const auto px = sampleBackbufferRgba8(
                            rec.presentedBackbufferBytes, rec.presentedBackbufferRowPitch, x, y);
                        if (px[1] > 140u && px[1] > px[0])
                            ++hudCount;
                    }
                }
                std::uint32_t uiCount = 0;
                for (std::uint32_t y = 50u; y < 65u; ++y)
                {
                    for (std::uint32_t x = 88u; x < 120u; ++x)
                    {
                        const auto px = sampleBackbufferRgba8(
                            rec.presentedBackbufferBytes, rec.presentedBackbufferRowPitch, x, y);
                        if (px[2] > 160u && px[2] > px[0])
                            ++uiCount;
                    }
                }
                metrics.presentedWorldActivePixels = worldCount;
                metrics.presentedHudActivePixels = hudCount;
                metrics.presentedUiActivePixels = uiCount;
            }
        }

        // Verify flip-model triple-buffer index rotation (all 3 buffer indices 0, 1, 2 used across 6 frames)
        bool saw0 = false, saw1 = false, saw2 = false;
        for (std::uint32_t idx : observedBackBufferIndices)
        {
            if (idx == 0u) saw0 = true;
            if (idx == 1u) saw1 = true;
            if (idx == 2u) saw2 = true;
        }

        metrics.interactivePresentedFrames = static_cast<std::uint32_t>(observedBackBufferIndices.size());
        metrics.backBufferRotationVerified = saw0 && saw1 && saw2;
        metrics.tearingPresentVerified = tearingVerified;
        metrics.consumerRetiredStrictlyAfterPresent = allConsumerRetiredAfterPresent;
        metrics.meanInputToPresentUs = (observedBackBufferIndices.empty())
            ? 0.0
            : (sumLatencyUs / static_cast<double>(observedBackBufferIndices.size()));
        metrics.maxInputToPresentUs = maxLatencyUs;

        metrics.suite3Passed =
            allPresentsSucceeded &&
            (metrics.interactivePresentedFrames == 6u) &&
            metrics.backBufferRotationVerified &&
            metrics.tearingPresentVerified &&
            metrics.consumerRetiredStrictlyAfterPresent &&
            (metrics.presentedWorldActivePixels > 200u) &&
            (metrics.presentedHudActivePixels > 80u) &&
            (metrics.presentedUiActivePixels > 150u) &&
            (metrics.meanInputToPresentUs > 0.0);
        if (!metrics.suite3Passed)
        {
            std::fprintf(stderr,
                "[M7 GPU] Suite 3 failed (frames=%u, rot=%d, tear=%d, retire=%d, world=%u, hud=%u, ui=%u)\n",
                metrics.interactivePresentedFrames,
                metrics.backBufferRotationVerified ? 1 : 0,
                metrics.tearingPresentVerified ? 1 : 0,
                metrics.consumerRetiredStrictlyAfterPresent ? 1 : 0,
                metrics.presentedWorldActivePixels,
                metrics.presentedHudActivePixels,
                metrics.presentedUiActivePixels);
            return false;
        }
    }

    // ========================================================================
    // Suite 4: Window Lifecycle: ResizeBuffers, Minimize (0x0), Maximize, Restore & Fullscreen
    // ========================================================================
    {
        // 1. Verify that tryResizeSwapChain returns DXGI_ERROR_WAS_STILL_DRAWING when an in-flight fence is held
        const std::uint64_t holdFence = presenter.lastSubmittedPresentFence() + 5ull;
        presenter.simulateInFlightPresentFenceHold(holdFence);
        const HRESULT busyResizeHr = presenter.tryResizeSwapChain({96u, 54u}, {192u, 108u}, false);
        metrics.inFlightResizeBlockedWithoutWait = (busyResizeHr == DXGI_ERROR_WAS_STILL_DRAWING);
        presenter.releaseSimulatedInFlightPresentFenceHold();

        // 2. Test Minimized (0x0 iconic window state): skips DXGI Present cleanly without resizing to 0x0 or crashing
        if (FAILED(presenter.tryResizeSwapChain({0u, 0u}, {0u, 0u}, true)) ||
            presenter.windowState() != NativeWindowPresentationState::Minimized)
        {
            std::fprintf(stderr, "[M7 GPU] Failed to enter Minimized state via 0x0 resize\n");
            return false;
        }

        NativeMainWindowPresentPacket minPkt{};
        minPkt.frameInventory = makeCompleteFrameInventory(20u, 2u);
        minPkt.admissionInput = makeReadyAdmissionInput(20u, 2u, baseCfg, Presenter::Native);
        minPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(20u, 2u, {128u, 72u}, 1.0f, 0.0f);

        NativeMainWindowPresentReceipt minRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, minPkt, glTracker, minRec)) ||
            !minRec.minimizedSkippedPresent ||
            minRec.dxgiPresentExecuted)
        {
            std::fprintf(stderr, "[M7 GPU] Minimized frame did not skip DXGI Present cleanly\n");
            return false;
        }
        metrics.minimizedSkippedPresents = static_cast<std::uint32_t>(presenter.minimizedSkippedPresentCount());

        // 3. Maximize to 192x108 (render 96x54), present frame 21
        const Config maxCfg{{96u, 54u}, {192u, 108u}};
        if (FAILED(presenter.transitionWindowState(
                NativeWindowPresentationState::Maximized, maxCfg.render, maxCfg.output)))
        {
            std::fprintf(stderr, "[M7 GPU] Failed to transition to Maximized 192x108\n");
            return false;
        }
        NativeMainWindowPresentPacket maxPkt{};
        maxPkt.frameInventory = makeCompleteFrameInventory(21u, 2u);
        maxPkt.admissionInput = makeReadyAdmissionInput(21u, 2u, maxCfg, Presenter::Native);
        maxPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(21u, 2u, maxCfg.output, 1.0f, 0.1f);
        NativeMainWindowPresentReceipt maxRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, maxPkt, glTracker, maxRec)) ||
            !maxRec.dxgiPresentExecuted ||
            presenter.currentConfig().output.width != 192u ||
            presenter.currentConfig().output.height != 108u)
        {
            std::fprintf(stderr, "[M7 GPU] Maximized 192x108 present failed\n");
            return false;
        }

        // 4. Transition to BorderlessFullscreen at 160x90 (render 80x45), present frame 22, then Restore to Windowed 128x72
        const Config fsCfg{{80u, 45u}, {160u, 90u}};
        if (FAILED(presenter.transitionWindowState(
                NativeWindowPresentationState::BorderlessFullscreen, fsCfg.render, fsCfg.output)))
        {
            std::fprintf(stderr, "[M7 GPU] Failed to transition to BorderlessFullscreen 160x90\n");
            return false;
        }
        NativeMainWindowPresentPacket fsPkt{};
        fsPkt.frameInventory = makeCompleteFrameInventory(22u, 2u);
        fsPkt.admissionInput = makeReadyAdmissionInput(22u, 2u, fsCfg, Presenter::Native);
        fsPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(22u, 2u, fsCfg.output, 1.0f, 0.2f);
        NativeMainWindowPresentReceipt fsRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, fsPkt, glTracker, fsRec)) ||
            !fsRec.dxgiPresentExecuted ||
            fsRec.windowState != NativeWindowPresentationState::BorderlessFullscreen)
        {
            std::fprintf(stderr, "[M7 GPU] BorderlessFullscreen 160x90 present failed\n");
            return false;
        }

        if (FAILED(presenter.transitionWindowState(
                NativeWindowPresentationState::Windowed, baseCfg.render, baseCfg.output)))
        {
            std::fprintf(stderr, "[M7 GPU] Failed to restore to Windowed 128x72\n");
            return false;
        }
        NativeMainWindowPresentPacket winPkt{};
        winPkt.frameInventory = makeCompleteFrameInventory(23u, 2u);
        winPkt.admissionInput = makeReadyAdmissionInput(23u, 2u, baseCfg, Presenter::Native);
        winPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(23u, 2u, baseCfg.output, 1.0f, 0.0f);
        NativeMainWindowPresentReceipt winRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, winPkt, glTracker, winRec)) ||
            !winRec.dxgiPresentExecuted ||
            winRec.windowState != NativeWindowPresentationState::Windowed)
        {
            std::fprintf(stderr, "[M7 GPU] Restored Windowed 128x72 present failed\n");
            return false;
        }

        metrics.resizeTransitionsSucceeded = static_cast<std::uint32_t>(presenter.resizeBuffersCount());
        metrics.fullscreenRoundTripVerified =
            (presenter.windowStateTransitionCount() >= 3u) &&
            (presenter.windowState() == NativeWindowPresentationState::Windowed);
        metrics.suite4Passed =
            metrics.inFlightResizeBlockedWithoutWait &&
            (metrics.minimizedSkippedPresents >= 1u) &&
            (metrics.resizeTransitionsSucceeded >= 3u) &&
            metrics.fullscreenRoundTripVerified;
        if (!metrics.suite4Passed)
        {
            std::fprintf(stderr, "[M7 GPU] Suite 4 failed\n");
            return false;
        }
    }

    // ========================================================================
    // Suite 5: Monitor/DPI Switch (1.0x -> 1.5x -> 2.0x) & Live SDR <-> HDR10 SwapChain Output Policy
    // ========================================================================
    {
        // 1. Live Monitor + DPI transitions (1.0x -> 1.5x -> 2.0x -> 1.0x)
        const std::array<float, 3> dpiScales = {1.5f, 2.0f, 1.0f};
        Id nextFrame = 30u;
        const Id epochNo = 2u;
        for (std::size_t idx = 0; idx < dpiScales.size(); ++idx)
        {
            const float dpi = dpiScales[idx];
            const HMONITOR fakeMon = reinterpret_cast<HMONITOR>(static_cast< std::uintptr_t >(0x1000u + idx));
            if (FAILED(presenter.handleDpiAndMonitorChange(
                    dpi, fakeMon, baseCfg.render, baseCfg.output)))
            {
                std::fprintf(stderr, "[M7 GPU] handleDpiAndMonitorChange(%f) failed\n", dpi);
                return false;
            }
            NativeMainWindowPresentPacket dpiPkt{};
            dpiPkt.frameInventory = makeCompleteFrameInventory(nextFrame, epochNo);
            dpiPkt.admissionInput = makeReadyAdmissionInput(nextFrame, epochNo, baseCfg, Presenter::Native);
            dpiPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(nextFrame, epochNo, baseCfg.output, dpi, 0.0f);
            NativeMainWindowPresentReceipt dpiRec{};
            if (FAILED(presenter.presentMainWindowFrame(window.hwnd, dpiPkt, glTracker, dpiRec)) ||
                !dpiRec.dxgiPresentExecuted ||
                std::fabs(presenter.dpiScale() - dpi) > 1e-4f)
            {
                std::fprintf(stderr, "[M7 GPU] DPI=%f present failed\n", dpi);
                return false;
            }
            ++nextFrame;
        }
        metrics.dpiMonitorTransitionsVerified =
            static_cast<std::uint32_t>(presenter.dpiSwitchCount());

        // 2. Switch SwapChain output mode live to HDR10 (DXGI_FORMAT_R10G10B10A2_UNORM + ST.2084 PQ)
        // Render a frame with a uniform 1.0 linear paper-white UI quad covering (32..96, 18..54)
        // with hdrPaperWhiteNits = 203.0f so we can verify exact 10-bit ST.2084 PQ encoding.
        NativeMainWindowPresentPacket hdrPkt{};
        hdrPkt.frameInventory = makeCompleteFrameInventory(nextFrame, epochNo);
        hdrPkt.admissionInput = makeReadyAdmissionInput(nextFrame, epochNo, baseCfg, Presenter::Native);
        hdrPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(nextFrame, epochNo, baseCfg.output, 1.0f, 0.0f);
        hdrPkt.outputMode = NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020;
        hdrPkt.hdrPaperWhiteNits = 203.0f;
        hdrPkt.hdrPeakLuminanceNits = 1000.0f;
        hdrPkt.enablePresentedBackbufferReadback = true;

        NativeUiDrawCommand whiteCalibrationQuad{};
        whiteCalibrationQuad.textureAssetId = 880000u;
        whiteCalibrationQuad.textureRevision = 1u;
        whiteCalibrationQuad.renderState.blendMode = NativeBlendMode::Opaque;
        whiteCalibrationQuad.renderState.scissorEnable = true;
        whiteCalibrationQuad.renderState.scissorRect = {0, 0, 128, 72};
        whiteCalibrationQuad.vertices = {
            {{32.0f, 18.0f, 0.0f}, {0.0f, 0.0f}, {255, 255, 255, 255}},
            {{96.0f, 18.0f, 0.0f}, {1.0f, 0.0f}, {255, 255, 255, 255}},
            {{96.0f, 54.0f, 0.0f}, {1.0f, 1.0f}, {255, 255, 255, 255}},
            {{32.0f, 54.0f, 0.0f}, {0.0f, 1.0f}, {255, 255, 255, 255}}};
        whiteCalibrationQuad.indices = {0, 1, 2, 0, 2, 3};
        hdrPkt.m6FramePacket.frontendUiDraws.push_back(whiteCalibrationQuad);

        NativeMainWindowPresentReceipt hdrRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, hdrPkt, glTracker, hdrRec)) ||
            !hdrRec.dxgiPresentExecuted ||
            hdrRec.backBufferFormat != DXGI_FORMAT_R10G10B10A2_UNORM ||
            presenter.outputMode() != NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020)
        {
            std::fprintf(stderr, "[M7 GPU] HDR10 R10G10B10A2_UNORM present failed\n");
            return false;
        }

        const auto hdrSample = sampleBackbufferRgb10A2(
            hdrRec.presentedBackbufferBytes, hdrRec.presentedBackbufferRowPitch, 64u, 36u);
        const std::uint32_t expectedPq10 = static_cast<std::uint32_t>(
            std::lround(encodeLinearToSt2084Pq(203.0f / 10000.0f) * 1023.0f));
        metrics.hdr10PaperWhiteR10Code = hdrSample[0];
        metrics.hdr10ExpectedPqCode = expectedPq10;
        metrics.hdr10R10G10B10A2PresentVerified =
            (hdrSample[0] >= expectedPq10 - 6u && hdrSample[0] <= expectedPq10 + 6u) &&
            (hdrSample[1] >= expectedPq10 - 6u && hdrSample[1] <= expectedPq10 + 6u) &&
            (hdrSample[2] >= expectedPq10 - 6u && hdrSample[2] <= expectedPq10 + 6u) &&
            (hdrSample[3] == 3u);

        // 3. Switch back to SDR R8G8B8A8_UNORM
        ++nextFrame;
        NativeMainWindowPresentPacket sdrPkt = hdrPkt;
        sdrPkt.frameInventory = makeCompleteFrameInventory(nextFrame, epochNo);
        sdrPkt.admissionInput = makeReadyAdmissionInput(nextFrame, epochNo, baseCfg, Presenter::Native);
        sdrPkt.m6FramePacket.frameNumber = nextFrame;
        sdrPkt.outputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;

        NativeMainWindowPresentReceipt sdrRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, sdrPkt, glTracker, sdrRec)) ||
            !sdrRec.dxgiPresentExecuted ||
            sdrRec.backBufferFormat != DXGI_FORMAT_R8G8B8A8_UNORM ||
            presenter.outputMode() != NativeSwapChainOutputMode::SdrRgba8UnormG22P709)
        {
            std::fprintf(stderr, "[M7 GPU] Return to SDR R8G8B8A8_UNORM present failed\n");
            return false;
        }
        const auto sdrSample = sampleBackbufferRgba8(
            sdrRec.presentedBackbufferBytes, sdrRec.presentedBackbufferRowPitch, 64u, 36u);
        metrics.sdrR8G8B8A8PresentVerified =
            (sdrSample[0] >= 250u && sdrSample[1] >= 250u && sdrSample[2] >= 250u && sdrSample[3] == 255u);

        metrics.suite5Passed =
            (metrics.dpiMonitorTransitionsVerified >= 3u) &&
            metrics.hdr10R10G10B10A2PresentVerified &&
            metrics.sdrR8G8B8A8PresentVerified;
        if (!metrics.suite5Passed)
        {
            std::fprintf(stderr,
                "[M7 GPU] Suite 5 failed (dpiChanges=%u, hdr10=%d [got=%u exp=%u], sdr=%d)\n",
                metrics.dpiMonitorTransitionsVerified,
                metrics.hdr10R10G10B10A2PresentVerified ? 1 : 0,
                metrics.hdr10PaperWhiteR10Code,
                metrics.hdr10ExpectedPqCode,
                metrics.sdrR8G8B8A8PresentVerified ? 1 : 0);
            return false;
        }
    }

    // ========================================================================
    // Suite 6: Missing Pass / Lost Readiness Recovery Without Half-GL Corruption
    // ========================================================================
    {
        const Id bannerFrame = 40u;
        const Id epochNo = 2u;

        // Path A: RenderNativeRecoveryBannerKeepNativeOwner when a required pass (PostEffects) is missing mid-session.
        PoolInventory missingPostInv = makeCompleteFrameInventory(
            bannerFrame, epochNo, knownCoverage & ~PostEffects); // PostEffects missing!

        NativeMainWindowPresentPacket recBannerPkt{};
        recBannerPkt.frameInventory = missingPostInv;
        recBannerPkt.admissionInput = makeReadyAdmissionInput(bannerFrame, epochNo, baseCfg, Presenter::Native);
        recBannerPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(bannerFrame, epochNo, baseCfg.output, 1.0f, 0.0f);
        recBannerPkt.missingPassRecoveryPolicy =
            NativeMissingPassRecoveryPolicy::RenderNativeRecoveryBannerKeepNativeOwner;
        recBannerPkt.enablePresentedBackbufferReadback = true;

        NativeMainWindowPresentReceipt recBannerReceipt{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, recBannerPkt, glTracker, recBannerReceipt)) ||
            !recBannerReceipt.recoveryBannerRenderedOnNativeSwapChain ||
            !recBannerReceipt.dxgiPresentExecuted ||
            !recBannerReceipt.legacyGlSwapBuffersSuppressed ||
            recBannerReceipt.admission.reason != AdmissionReason::IncompleteInventory)
        {
            std::fprintf(stderr, "[M7 GPU] RenderNativeRecoveryBannerKeepNativeOwner path failed\n");
            return false;
        }

        // Count active recovery banner pixels in the presented backbuffer
        std::uint32_t bannerPixels = 0;
        for (std::uint32_t y = 8u; y < 64u; ++y)
        {
            for (std::uint32_t x = 12u; x < 116u; ++x)
            {
                const auto px = sampleBackbufferRgba8(
                    recBannerReceipt.presentedBackbufferBytes,
                    recBannerReceipt.presentedBackbufferRowPitch,
                    x,
                    y);
                if (px[0] > 80u || px[1] > 40u || px[2] > 40u)
                    ++bannerPixels;
            }
        }
        metrics.recoveryBannerPresentedPixels = bannerPixels;

        // Path B: DrainAndHandoffToLegacyOwner when nativeResolveReady is lost mid-session.
        const Id drainFrame = 41u;
        NativeMainWindowPresentPacket drainPkt{};
        drainPkt.frameInventory = makeCompleteFrameInventory(drainFrame, epochNo);
        drainPkt.admissionInput = makeReadyAdmissionInput(drainFrame, epochNo, baseCfg, Presenter::Native);
        drainPkt.admissionInput.nativeResolveReady = false; // MissingResolve!
        drainPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(drainFrame, epochNo, baseCfg.output, 1.0f, 0.0f);
        drainPkt.missingPassRecoveryPolicy =
            NativeMissingPassRecoveryPolicy::DrainAndHandoffToLegacyOwner;

        NativeMainWindowPresentReceipt drainReceipt{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, drainPkt, glTracker, drainReceipt)))
        {
            std::fprintf(stderr, "[M7 GPU] DrainAndHandoffToLegacyOwner path failed\n");
            return false;
        }

        metrics.missingPassCleanFallbackToLegacyVerified =
            !drainReceipt.dxgiPresentExecuted &&
            !drainReceipt.legacyGlSwapBuffersSuppressed &&
            (drainReceipt.admission.reason == AdmissionReason::MissingResolve) &&
            (presenter.handoffState() == PresenterHandoffState::LegacyActive) &&
            (presenter.activePresenter() == Presenter::Legacy);

        // Re-admit native frame (frame 42) to prove seamless re-takeover after fallback
        const Id resumeFrame = 42u;
        NativeMainWindowPresentPacket resumePkt{};
        resumePkt.frameInventory = makeCompleteFrameInventory(resumeFrame, epochNo);
        resumePkt.admissionInput = makeReadyAdmissionInput(resumeFrame, epochNo, baseCfg, Presenter::Legacy);
        resumePkt.m6FramePacket = makeInteractiveMainWindowM6Frame(resumeFrame, epochNo, baseCfg.output, 1.0f, 0.0f);

        NativeMainWindowPresentReceipt resumeReceipt{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, resumePkt, glTracker, resumeReceipt)) ||
            !resumeReceipt.dxgiPresentExecuted ||
            presenter.activePresenter() != Presenter::Native)
        {
            std::fprintf(stderr, "[M7 GPU] Seamless native re-takeover after legacy fallback failed\n");
            return false;
        }

        // Rapid alternating sequence: Minimize (0x0) -> Restore HDR10 -> DrainToLegacy -> Re-admit SDR Native
        if (FAILED(presenter.tryResizeSwapChain({0u, 0u}, {0u, 0u}, true)))
            return false;
        if (FAILED(presenter.tryResizeSwapChain(baseCfg.render, baseCfg.output, true)))
            return false;

        NativeMainWindowPresentPacket rapidHdrPkt = resumePkt;
        rapidHdrPkt.frameInventory = makeCompleteFrameInventory(43u, epochNo);
        rapidHdrPkt.admissionInput = makeReadyAdmissionInput(43u, epochNo, baseCfg, Presenter::Native);
        rapidHdrPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(43u, epochNo, baseCfg.output, 1.5f, 0.05f);
        rapidHdrPkt.outputMode = NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020;
        NativeMainWindowPresentReceipt rapidHdrRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, rapidHdrPkt, glTracker, rapidHdrRec)) ||
            !rapidHdrRec.dxgiPresentExecuted ||
            !rapidHdrRec.consumerRetiredStrictlyAfterPresent)
        {
            std::fprintf(stderr, "[M7 GPU] Rapid alternating HDR10 frame failed\n");
            return false;
        }

        if (FAILED(presenter.beginNativeToLegacyDrain()) ||
            FAILED(presenter.tryCompleteNativeToLegacyDrain()) ||
            presenter.activePresenter() != Presenter::Legacy)
        {
            std::fprintf(stderr, "[M7 GPU] Rapid alternating drain to Legacy failed\n");
            return false;
        }

        NativeMainWindowPresentPacket rapidSdrPkt = resumePkt;
        rapidSdrPkt.frameInventory = makeCompleteFrameInventory(44u, epochNo);
        rapidSdrPkt.admissionInput = makeReadyAdmissionInput(44u, epochNo, baseCfg, Presenter::Legacy);
        rapidSdrPkt.m6FramePacket = makeInteractiveMainWindowM6Frame(44u, epochNo, baseCfg.output, 1.0f, 0.0f);
        rapidSdrPkt.outputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
        NativeMainWindowPresentReceipt rapidSdrRec{};
        if (FAILED(presenter.presentMainWindowFrame(window.hwnd, rapidSdrPkt, glTracker, rapidSdrRec)) ||
            !rapidSdrRec.dxgiPresentExecuted ||
            !rapidSdrRec.consumerRetiredStrictlyAfterPresent ||
            presenter.activePresenter() != Presenter::Native)
        {
            std::fprintf(stderr, "[M7 GPU] Rapid alternating SDR re-takeover failed\n");
            return false;
        }

        const auto ownTel = presenter.ownershipTelemetry();
        const auto arenaStats = resourceArena.stats();
        const auto cacheReport = assetCache.queryResidency();
        metrics.glAndDxgiSimultaneousPresentCount = ownTel.glAndDxgiSimultaneousPresentCount;
        metrics.totalDxgiSwapChainPresents = presenter.presentedFrameCount();
        metrics.finalArenaInFlightAllocations = static_cast<std::uint64_t>(
            arenaStats.uploadInFlightBytes + arenaStats.cbvInFlightBytes +
            arenaStats.srvInFlight + arenaStats.samplerInFlight);
        metrics.finalAssetCachePendingUploads = static_cast<std::uint64_t>(
            cacheReport.pendingUploadStagingBytes + cacheReport.pendingRetirementCount);
        metrics.glUnexpectedViolations = static_cast<std::uint64_t>(
            glTracker.unexpectedViolations() +
            threadNativeGlAuditTracker().unexpectedViolations());

        metrics.suite6Passed =
            (metrics.recoveryBannerPresentedPixels > 400u) &&
            metrics.missingPassCleanFallbackToLegacyVerified &&
            (metrics.glAndDxgiSimultaneousPresentCount == 0u) &&
            (metrics.totalDxgiSwapChainPresents >= 16u) &&
            (metrics.finalArenaInFlightAllocations == 0u) &&
            (metrics.finalAssetCachePendingUploads == 0u) &&
            (metrics.glUnexpectedViolations == 0u);
        if (!metrics.suite6Passed)
        {
            std::fprintf(stderr,
                "[M7 GPU] Suite 6 failed (bannerPx=%u, fallback=%d, dualPresent=%llu, presents=%llu, arena=%llu, uploads=%llu, glViol=%llu)\n",
                metrics.recoveryBannerPresentedPixels,
                metrics.missingPassCleanFallbackToLegacyVerified ? 1 : 0,
                static_cast<unsigned long long>(metrics.glAndDxgiSimultaneousPresentCount),
                static_cast<unsigned long long>(metrics.totalDxgiSwapChainPresents),
                static_cast<unsigned long long>(metrics.finalArenaInFlightAllocations),
                static_cast<unsigned long long>(metrics.finalAssetCachePendingUploads),
                static_cast<unsigned long long>(metrics.glUnexpectedViolations));
            return false;
        }
    }

    presenter.shutdown();

    metrics.gpuPassed =
        metrics.suite1Passed &&
        metrics.suite2Passed &&
        metrics.suite3Passed &&
        metrics.suite4Passed &&
        metrics.suite5Passed &&
        metrics.suite6Passed;
    return metrics.gpuPassed;
}

bool writeJsonReport(const std::string& path, const M7VerificationMetrics& m)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;

    out << std::fixed << std::setprecision(6);
    out << "{\n";
    out << "  \"milestone\": \"M7_Main_Window_Frame_Admission_And_Presenter_Takeover\",\n";
    out << "  \"cpuContractsPassed\": " << (m.cpuContractsPassed ? "true" : "false") << ",\n";
    out << "  \"legacyAdmissionTestsPassed\": " << (m.legacyAdmissionTestsPassed ? "true" : "false") << ",\n";
    out << "  \"legacyInventoryTestsPassed\": " << (m.legacyInventoryTestsPassed ? "true" : "false") << ",\n";
    out << "  \"gpuExecuted\": " << (m.gpuExecuted ? "true" : "false") << ",\n";
    out << "  \"gpuPassed\": " << (m.gpuPassed ? "true" : "false") << ",\n";
    out << "  \"adapterName\": \"" << m.adapterName << "\",\n";
    out << "  \"suite1_frameEpochInventoryAndAdmission\": {\n";
    out << "    \"passed\": " << (m.suite1Passed ? "true" : "false") << ",\n";
    out << "    \"admissionRejectedCasesVerified\": " << m.admissionRejectedCasesVerified << ",\n";
    out << "    \"admissionAcceptedCasesVerified\": " << m.admissionAcceptedCasesVerified << ",\n";
    out << "    \"inventoryReportCompleteFlagVerified\": " << (m.inventoryReportCompleteFlagVerified ? "true" : "false") << "\n";
    out << "  },\n";
    out << "  \"suite2_exclusiveHwndOwnershipAndFencedHandoff\": {\n";
    out << "    \"passed\": " << (m.suite2Passed ? "true" : "false") << ",\n";
    out << "    \"legacyToNativeHandoffVerified\": " << (m.legacyToNativeHandoffVerified ? "true" : "false") << ",\n";
    out << "    \"delayedFenceBlockedPrematureDrain\": " << (m.delayedFenceBlockedPrematureDrain ? "true" : "false") << ",\n";
    out << "    \"nativeToLegacyDrainCompletedAfterFence\": " << (m.nativeToLegacyDrainCompletedAfterFence ? "true" : "false") << ",\n";
    out << "    \"unsafeOwnershipQuarantineVerified\": " << (m.unsafeOwnershipQuarantineVerified ? "true" : "false") << ",\n";
    out << "    \"unsafeOwnershipEpochRecoveryVerified\": " << (m.unsafeOwnershipEpochRecoveryVerified ? "true" : "false") << ",\n";
    out << "    \"glAndDxgiSimultaneousPresentCount\": " << m.glAndDxgiSimultaneousPresentCount << "\n";
    out << "  },\n";
    out << "  \"suite3_continuousInteractiveSwapChainLoop\": {\n";
    out << "    \"passed\": " << (m.suite3Passed ? "true" : "false") << ",\n";
    out << "    \"interactivePresentedFrames\": " << m.interactivePresentedFrames << ",\n";
    out << "    \"backBufferRotationVerified\": " << (m.backBufferRotationVerified ? "true" : "false") << ",\n";
    out << "    \"tearingPresentVerified\": " << (m.tearingPresentVerified ? "true" : "false") << ",\n";
    out << "    \"consumerRetiredStrictlyAfterPresent\": " << (m.consumerRetiredStrictlyAfterPresent ? "true" : "false") << ",\n";
    out << "    \"presentedWorldActivePixels\": " << m.presentedWorldActivePixels << ",\n";
    out << "    \"presentedHudActivePixels\": " << m.presentedHudActivePixels << ",\n";
    out << "    \"presentedUiActivePixels\": " << m.presentedUiActivePixels << ",\n";
    out << "    \"meanInputToPresentUs\": " << m.meanInputToPresentUs << ",\n";
    out << "    \"maxInputToPresentUs\": " << m.maxInputToPresentUs << "\n";
    out << "  },\n";
    out << "  \"suite4_windowLifecycleResizeMinimizeMaximizeFullscreen\": {\n";
    out << "    \"passed\": " << (m.suite4Passed ? "true" : "false") << ",\n";
    out << "    \"resizeTransitionsSucceeded\": " << m.resizeTransitionsSucceeded << ",\n";
    out << "    \"inFlightResizeBlockedWithoutWait\": " << (m.inFlightResizeBlockedWithoutWait ? "true" : "false") << ",\n";
    out << "    \"minimizedSkippedPresents\": " << m.minimizedSkippedPresents << ",\n";
    out << "    \"fullscreenRoundTripVerified\": " << (m.fullscreenRoundTripVerified ? "true" : "false") << "\n";
    out << "  },\n";
    out << "  \"suite5_monitorDpiAndSdrHdr10SwapChainPolicy\": {\n";
    out << "    \"passed\": " << (m.suite5Passed ? "true" : "false") << ",\n";
    out << "    \"dpiMonitorTransitionsVerified\": " << m.dpiMonitorTransitionsVerified << ",\n";
    out << "    \"sdrR8G8B8A8PresentVerified\": " << (m.sdrR8G8B8A8PresentVerified ? "true" : "false") << ",\n";
    out << "    \"hdr10R10G10B10A2PresentVerified\": " << (m.hdr10R10G10B10A2PresentVerified ? "true" : "false") << ",\n";
    out << "    \"hdr10PaperWhiteR10Code\": " << m.hdr10PaperWhiteR10Code << ",\n";
    out << "    \"hdr10ExpectedPqCode\": " << m.hdr10ExpectedPqCode << "\n";
    out << "  },\n";
    out << "  \"suite6_missingPassRecoveryAndZeroGlAudit\": {\n";
    out << "    \"passed\": " << (m.suite6Passed ? "true" : "false") << ",\n";
    out << "    \"recoveryBannerPresentedPixels\": " << m.recoveryBannerPresentedPixels << ",\n";
    out << "    \"missingPassCleanFallbackToLegacyVerified\": " << (m.missingPassCleanFallbackToLegacyVerified ? "true" : "false") << ",\n";
    out << "    \"totalDxgiSwapChainPresents\": " << m.totalDxgiSwapChainPresents << ",\n";
    out << "    \"finalArenaInFlightAllocations\": " << m.finalArenaInFlightAllocations << ",\n";
    out << "    \"finalAssetCachePendingUploads\": " << m.finalAssetCachePendingUploads << ",\n";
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

    M7VerificationMetrics metrics{};
    if (!runCpuContractTests(metrics))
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
            std::fprintf(stderr, "[M7] Failed to write JSON report to %s\n", reportPath.c_str());
            return 3;
        }
    }

    std::printf(
        "[M7 Main Window Presenter D3D12] PASS (cpu=%s, gpu=%s, adapter=%s)\n",
        metrics.cpuContractsPassed ? "OK" : "FAIL",
        metrics.gpuExecuted ? (metrics.gpuPassed ? "OK" : "FAIL") : "SKIPPED",
        metrics.adapterName.c_str());
    return 0;
}
