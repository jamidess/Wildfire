// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#if !defined(_WIN32)
#error firedodo_native_continuous_world.h requires Windows D3D12 headers
#endif

#include "firedodo_native_asset_cache.h"
#include "firedodo_native_frame.h"
#include "firedodo_native_frontend_backend.h"
#include "firedodo_native_geometry_cache.h"
#include "firedodo_native_geometry_frame_budget.h"
#include "firedodo_native_pso_cache.h"
#include "firedodo_native_resource_arena.h"
#include "firedodo_native_scene_profiles.h"
#include "firedodo_native_submission.h"
#include "firedodo_native_world_object_registry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace firedodo_native
{
using NativeSkinJointMatrix = std::array<float, 12>;

// ============================================================================
// M4: Continuous Native World Pacing, Priorities, Activity States, and Checks
// ============================================================================
enum class NativeContinuousPacingMode : unsigned
{
    // Production mode: no full-frame CPU readbacks, no WaitForSingleObject(..., INFINITE),
    // no CPU readback mapping during live ticks, and GPU-only auxiliary texture publication.
    NormalProduction = 0,
    // Explicit diagnostic/test oracle mode: records CopyTextureRegion into the slot's
    // readback buffer for validation inspection.
    DiagnosticValidationReadback = 1,
};

inline const char* nativeContinuousPacingModeName(NativeContinuousPacingMode mode) noexcept
{
    switch (mode)
    {
    case NativeContinuousPacingMode::NormalProduction:
        return "NormalProduction";
    case NativeContinuousPacingMode::DiagnosticValidationReadback:
        return "DiagnosticValidationReadback";
    }
    return "InvalidNativeContinuousPacingMode";
}

enum class NativeContinuousUpdatePriority : unsigned
{
    CriticalMainScene = 0,
    AvatarAndRigging = 1,
    ShadowAndProjector = 2,
    ReflectionProbe = 3,
    ImpostorAtlas = 4,
    StreamingCosmetic = 5,
};

inline const char* nativeContinuousUpdatePriorityName(NativeContinuousUpdatePriority p) noexcept
{
    switch (p)
    {
    case NativeContinuousUpdatePriority::CriticalMainScene: return "CriticalMainScene";
    case NativeContinuousUpdatePriority::AvatarAndRigging: return "AvatarAndRigging";
    case NativeContinuousUpdatePriority::ShadowAndProjector: return "ShadowAndProjector";
    case NativeContinuousUpdatePriority::ReflectionProbe: return "ReflectionProbe";
    case NativeContinuousUpdatePriority::ImpostorAtlas: return "ImpostorAtlas";
    case NativeContinuousUpdatePriority::StreamingCosmetic: return "StreamingCosmetic";
    }
    return "InvalidNativeContinuousUpdatePriority";
}

enum class NativeContinuousActivityState : unsigned
{
    ActiveForeground = 0,
    BackgroundThrottled = 1,
    Paused = 2,
};

inline const char* nativeContinuousActivityStateName(NativeContinuousActivityState s) noexcept
{
    switch (s)
    {
    case NativeContinuousActivityState::ActiveForeground: return "ActiveForeground";
    case NativeContinuousActivityState::BackgroundThrottled: return "BackgroundThrottled";
    case NativeContinuousActivityState::Paused: return "Paused";
    }
    return "InvalidNativeContinuousActivityState";
}

enum class NativeContinuousTickCheck : unsigned
{
    Ready = 0,
    BackpressureSlotBusy,
    BackpressureResourceBusy,
    PausedOrBackgroundSkipped,
    InvalidFrameIdentity,
    IncompleteFrameRejected,
    PoisonedUncertainSubmission,
};

inline const char* nativeContinuousTickCheckName(NativeContinuousTickCheck c) noexcept
{
    switch (c)
    {
    case NativeContinuousTickCheck::Ready: return "Ready";
    case NativeContinuousTickCheck::BackpressureSlotBusy: return "BackpressureSlotBusy";
    case NativeContinuousTickCheck::BackpressureResourceBusy: return "BackpressureResourceBusy";
    case NativeContinuousTickCheck::PausedOrBackgroundSkipped: return "PausedOrBackgroundSkipped";
    case NativeContinuousTickCheck::InvalidFrameIdentity: return "InvalidFrameIdentity";
    case NativeContinuousTickCheck::IncompleteFrameRejected: return "IncompleteFrameRejected";
    case NativeContinuousTickCheck::PoisonedUncertainSubmission: return "PoisonedUncertainSubmission";
    }
    return "InvalidNativeContinuousTickCheck";
}

// ============================================================================
// F1: Optional DEFAULT/COPY geometry source for the continuous world loop
// ============================================================================
// LegacyUploadAssetCache keeps the original NativeAssetCache UPLOAD geometry and
// is the default. CopyQueueGeometryCache is an explicit opt-in: world buffers are
// staged into a renderer-owned NativeGeometryCache, COPY work is admitted under a
// per-frame quota, and draws record only exact published revisions leased on a
// dedicated consumer fence of this renderer's actual DIRECT queue. There is no
// implicit fallback between the two sources.
enum class NativeContinuousGeometrySource : unsigned
{
    LegacyUploadAssetCache = 0,
    CopyQueueGeometryCache = 1,
};

inline const char* nativeContinuousGeometrySourceName(NativeContinuousGeometrySource s) noexcept
{
    switch (s)
    {
    case NativeContinuousGeometrySource::LegacyUploadAssetCache: return "LegacyUploadAssetCache";
    case NativeContinuousGeometrySource::CopyQueueGeometryCache: return "CopyQueueGeometryCache";
    }
    return "InvalidNativeContinuousGeometrySource";
}

enum class NativeContinuousGeometryCheck : unsigned
{
    NotUsed = 0,
    Ready,
    PendingCopy,
    LeaseCapacity,
    IdentityCapacity,
    InvalidRequest,
    Closing,
    CacheFailure,
};

inline const char* nativeContinuousGeometryCheckName(NativeContinuousGeometryCheck c) noexcept
{
    switch (c)
    {
    case NativeContinuousGeometryCheck::NotUsed: return "NotUsed";
    case NativeContinuousGeometryCheck::Ready: return "Ready";
    case NativeContinuousGeometryCheck::PendingCopy: return "PendingCopy";
    case NativeContinuousGeometryCheck::LeaseCapacity: return "LeaseCapacity";
    case NativeContinuousGeometryCheck::IdentityCapacity: return "IdentityCapacity";
    case NativeContinuousGeometryCheck::InvalidRequest: return "InvalidRequest";
    case NativeContinuousGeometryCheck::Closing: return "Closing";
    case NativeContinuousGeometryCheck::CacheFailure: return "CacheFailure";
    }
    return "InvalidNativeContinuousGeometryCheck";
}

struct NativeContinuousGeometryCacheConfig
{
    // cache.copy.deviceEpoch is replaced by the renderer's device epoch.
    NativeGeometryCacheConfig cache{};
    // Real COPY admission per raw frame (GeometryFrameBudget, no refund).
    unsigned maxJobsPerFrame = 1u;
    std::uint64_t maxPayloadBytesPerFrame = 12ull * 1024ull * 1024ull;
    // Under identity-capacity pressure, a binding not referenced by the current
    // tick and unleased for at least this many frames may be evicted. 0 = never.
    std::uint64_t evictAfterIdleFrames = 8u;
};

// Counts external geometry-cache effects. Deliberately NOT part of the CPU tick
// checkpoint: staged/admitted COPY work survives a rolled-back tick.
struct NativeContinuousGeometryTelemetry
{
    std::uint64_t stagedUpdates = 0;
    std::uint64_t unchangedStages = 0;
    std::uint64_t stageBackpressure = 0;
    std::uint64_t rejectedStages = 0;
    std::uint64_t admissionFrames = 0;
    std::uint64_t pollOnlyFrames = 0;
    std::uint64_t chargedJobs = 0;
    std::uint64_t chargedPayloadBytes = 0;
    std::uint64_t leasesAcquired = 0;
    std::uint64_t leasesSealed = 0;
    std::uint64_t leasesCancelled = 0;
    std::uint64_t pendingCopyFrames = 0;
    std::uint64_t capacityFrames = 0;
    std::uint64_t invalidRequestFrames = 0;
    std::uint64_t lastSealedConsumerValue = 0;
    std::uint64_t removedBindings = 0;
    std::uint64_t evictedBindings = 0;
};

struct NativeContinuousUpdateBudget
{
    std::uint32_t maxTextureUploadsPerTick = 8u;
    std::uint32_t maxBufferUploadsPerTick = 8u;
    std::uint64_t maxUploadBytesPerTick = 2ull * 1024ull * 1024ull;
    std::uint32_t maxAuxiliaryPassesPerTick = 2u;
    std::uint32_t maxPendingUpdateQueueDepth = 64u;
    std::uint32_t backgroundThrottleModulo = 2u;
    bool allowBoundedOldestSlotWait = true;
    DWORD slotRetirementBoundedWaitMs = 100u;
};

enum class NativeStreamingUpdateKind : unsigned
{
    TextureAsset = 0,
    VertexBufferAsset = 1,
    AvatarRiggingPalette = 2,
    DynamicMaterialOrWater = 3,
};

struct NativeContinuousStreamingUpdateJob
{
    std::uint64_t jobId = 0;
    NativeStreamingUpdateKind kind = NativeStreamingUpdateKind::TextureAsset;
    NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::StreamingCosmetic;
    Id assetOrTargetId = 0;
    std::uint64_t contentRevision = 0;
    std::uint64_t estimatedUploadBytes = 0;
    std::uint64_t submittedAtFrame = 0;

    SkyTextureSnapshot textureSnapshot{};
    NativeVertexBufferContract bufferSnapshot{};
    std::vector<NativeSkinJointMatrix> skinJoints;
    NativeWaterOpticsContract waterOptics{};
    std::array<float, 4> uvRow0{1.f, 0.f, 0.f, 0.f};
    std::array<float, 4> uvRow1{0.f, 1.f, 0.f, 0.f};
    std::array<float, 4> baseColorFactor{1.f, 1.f, 1.f, 1.f};
    std::array<float, 3> emissiveFactor{0.f, 0.f, 0.f};
    // VertexBufferAsset only: the buffer leaves the world at contentRevision.
    bool removal = false;
};

struct NativeContinuousAuxiliaryPassRequest
{
    NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::ShadowAndProjector;
    NativeSceneProfilePacket packet{};
    Id publishedAssetId = 0;
    std::uint64_t contentRevision = 0;
};

struct NativeContinuousConsumerLease
{
    std::uint64_t leaseId = 0;
    std::uint32_t slotIndex = 0;
    std::uint64_t frameNumber = 0;
    std::uint64_t submissionFenceValue = 0;
    std::uint64_t globalFenceValue = 0;
    std::uint64_t holdFenceValue = 0;
    ID3D12Resource* colorTarget = nullptr;
    bool active = false;
};

struct NativeContinuousTickReceipt
{
    NativeContinuousTickCheck check = NativeContinuousTickCheck::Ready;
    NativeContinuousPacingMode pacingMode = NativeContinuousPacingMode::NormalProduction;
    NativeContinuousActivityState activityState = NativeContinuousActivityState::ActiveForeground;
    std::uint64_t frameNumber = 0;
    std::uint32_t slotIndex = 0;
    std::uint64_t slotSubmissionFenceValue = 0;
    std::uint64_t globalFenceValue = 0;
    std::uint64_t completedGlobalFenceValue = 0;
    bool slotWasReused = false;
    bool normalTickPerformedReadback = false;
    bool normalTickPerformedBlockingDrain = false;

    std::uint32_t scheduledStreamingJobs = 0;
    std::uint32_t deferredStreamingJobs = 0;
    std::uint32_t scheduledAuxiliaryPasses = 0;
    std::uint32_t deferredAuxiliaryPasses = 0;
    std::uint64_t scheduledUploadBytes = 0;

    std::vector<NativeContinuousUpdatePriority> appliedJobPriorities;
    std::vector<NativeCameraProfileKind> executedAuxiliaryProfiles;

    NativeSceneProfileReceipt mainSceneReceipt{};
    std::vector<NativeSceneProfileReceipt> auxiliaryReceipts;

    NativeContinuousGeometryCheck geometryCheck = NativeContinuousGeometryCheck::NotUsed;
    std::uint32_t geometryLeases = 0;
    std::uint64_t geometrySealedConsumerValue = 0;
};

struct NativeContinuousWorldTelemetry
{
    std::uint64_t deviceEpoch = 0;
    std::uint64_t acceptedTicks = 0;
    std::uint64_t normalProductionTicks = 0;
    std::uint64_t diagnosticReadbackTicks = 0;
    std::uint64_t normalTickFullFrameReadbacks = 0;
    std::uint64_t normalTickCpuBlockingDrains = 0;
    std::uint64_t diagnosticCheckpointReadbacks = 0;

    std::uint64_t slotReuseCount = 0;
    std::array<std::uint64_t, 3> perSlotSubmissions{0, 0, 0};
    std::uint64_t totalRenderTargetAllocations = 0;
    std::uint64_t steadyStateRenderTargetAllocations = 0;
    std::uint64_t steadyStatePsoMisses = 0;
    std::uint64_t steadyStateShaderMisses = 0;

    std::uint64_t backpressureSlotBusyCount = 0;
    std::uint64_t backpressureResourceBusyCount = 0;
    std::uint64_t pausedOrBackgroundSkippedTicks = 0;
    std::uint64_t rejectedInvalidFrameIdentityCount = 0;
    std::uint64_t rejectedIncompleteFrameCount = 0;
    std::uint64_t rejectedPoisonedTickCount = 0;
    std::uint64_t poisonedStateTransitions = 0;

    std::uint64_t consumerLeasesAcquired = 0;
    std::uint64_t consumerLeasesFinished = 0;
    std::uint64_t consumerCommandListsAppended = 0;

    std::uint64_t enqueuedStreamingJobs = 0;
    std::uint64_t appliedStreamingJobs = 0;
    std::uint64_t budgetDeferredStreamingJobs = 0;
    std::uint64_t supersededStreamingJobsCancelled = 0;
    std::uint64_t droppedOverflowStreamingJobs = 0;
    std::uint64_t executedAuxiliaryPasses = 0;
    std::uint64_t budgetDeferredAuxiliaryPasses = 0;
    std::uint64_t gpuDirectAuxiliaryPublications = 0;
    std::uint64_t profileSwitchesCount = 0;

    std::uint64_t lastAcceptedFrameNumber = 0;
    std::uint64_t lastSubmittedGlobalFence = 0;
    std::uint64_t completedGlobalFence = 0;
    std::uint64_t glUnexpectedViolations = 0;
};

// ============================================================================
// NativeContinuousWorldRenderer: Persistent 3-Slot Continuous World Loop
// ============================================================================
class NativeContinuousWorldRenderer
{
    template <typename T>
    using Com = Microsoft::WRL::ComPtr<T>;

public:
    static constexpr std::uint32_t kMaxInFlightFrames = 3u;

private:
    struct SlotTargetSurface
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        UINT readbackRowPitch = 0;
        Com<ID3D12Resource> colorTarget;
        Com<ID3D12Resource> depthTarget;
        Com<ID3D12Resource> postSourceTex;
        Com<ID3D12Resource> readbackBuffer;
        Com<ID3D12DescriptorHeap> rtvHeap;
        Com<ID3D12DescriptorHeap> dsvHeap;
    };

    // One DEFAULT/COPY geometry lease acquired BEFORE recording for this slot.
    // It is sealed after the actual Execute, cancelled only while provably
    // unsubmitted, and retained untouched after an uncertain submission.
    struct PreparedCopyGeometryLease
    {
        Id bufferId = 0;
        std::uint64_t revision = 0;
        NativeGeometryCacheLease lease{};
    };

    struct FrameSlot
    {
        std::uint32_t slotIndex = 0;
        Submission submission;
        Com<ID3D12CommandAllocator> cmdAlloc;
        Com<ID3D12GraphicsCommandList> cmdList;
        std::vector<SlotTargetSurface> surfaces;
        std::vector<PreparedCopyGeometryLease> geometryLeases;
        std::uint64_t geometrySealedValue = 0;

        bool occupied = false;
        bool consumerLeaseActive = false;
        bool hasRecordedReadbackCopy = false;
        std::uint64_t activeConsumerLeaseId = 0;
        std::uint64_t frameNumber = 0;
        std::uint64_t submissionFenceValue = 0;
        std::uint64_t globalFenceValue = 0;
        std::uint64_t holdFenceValue = 0;
        std::uint32_t mainWidth = 0;
        std::uint32_t mainHeight = 0;
        std::array<float, 4> clearColor{0.f, 0.f, 0.f, 1.f};
        std::vector<std::array<int, 4>> uiScissorRects;
        NativeFrontendBackendExecutor::RecordedSceneProfilePassHandles passHandles{};
        std::uint64_t submissionCount = 0;
    };

    struct ActiveRiggingState
    {
        Id targetDrawId = 0;
        std::uint64_t revision = 0;
        std::vector<NativeSkinJointMatrix> joints;
    };

    struct ActiveDynamicEnvState
    {
        Id targetDrawId = 0;
        std::uint64_t revision = 0;
        NativeWaterOpticsContract waterOptics{};
        std::array<float, 4> uvRow0{1.f, 0.f, 0.f, 0.f};
        std::array<float, 4> uvRow1{0.f, 1.f, 0.f, 0.f};
        std::array<float, 4> baseColorFactor{1.f, 1.f, 1.f, 1.f};
        std::array<float, 3> emissiveFactor{0.f, 0.f, 0.f};
    };

    struct PublishedAuxRevision
    {
        NativeCameraProfileKind kind = NativeCameraProfileKind::ShadowCascade;
        Id assetId = 0;
        std::uint64_t revision = 0;
    };

    struct CopyGeometryBinding
    {
        Id bufferId = 0;
        GeometryCacheHandle handle{};
        std::uint64_t stagedRevision = 0;
        std::uint64_t rejectedRevision = 0;
        std::uint64_t publishedRevision = 0;
        std::uint64_t lastUseFrame = 0;
    };

    Com<ID3D12Device> mDevice;
    std::uint64_t mDeviceEpoch = 0;
    std::unique_ptr<NativeFrontendBackendExecutor> mBackend = std::make_unique<NativeFrontendBackendExecutor>();
    std::unique_ptr<NativeAssetCache> mAssetCache = std::make_unique<NativeAssetCache>();
    std::unique_ptr<NativeResourceArena> mResourceArena = std::make_unique<NativeResourceArena>();
    NativePipelineCache mPsoCache;
    NativePipelineCache* mExternalPsoCache = nullptr;

    std::array<std::unique_ptr<FrameSlot>, kMaxInFlightFrames> mSlots{};
    std::vector<std::unique_ptr<FrameSlot>> mQuarantinedPoisonedSlots;
    std::vector<std::unique_ptr<NativeFrontendBackendExecutor>> mQuarantinedPoisonedBackends;
    std::vector<std::unique_ptr<NativeAssetCache>> mQuarantinedPoisonedAssetCaches;
    std::vector<std::unique_ptr<NativeResourceArena>> mQuarantinedPoisonedArenas;
    std::uint32_t mNextSlotCursor = 0;
    std::uint64_t mNextGlobalFenceValue = 1;
    std::uint64_t mNextJobId = 1;
    std::uint64_t mNextConsumerLeaseId = 1;

    NativeContinuousPacingMode mPacingMode = NativeContinuousPacingMode::NormalProduction;
    NativeContinuousActivityState mActivityState = NativeContinuousActivityState::ActiveForeground;
    NativeContinuousUpdateBudget mBudget{};
    NativeContinuousWorldTelemetry mTelemetry{};
    NativeCameraProfileKind mLastActiveProfileKind = NativeCameraProfileKind::MainScene;

    std::vector<SkyTextureSnapshot> mWorldTextures;
    std::vector<NativeVertexBufferContract> mWorldBuffers;
    std::vector<ActiveRiggingState> mActiveRigging;
    std::vector<ActiveDynamicEnvState> mActiveDynamicEnv;
    std::vector<PublishedAuxRevision> mPublishedAuxRevisions;
    std::vector<NativeContinuousStreamingUpdateJob> mPendingStreamingJobs;
    std::vector<NativeContinuousAuxiliaryPassRequest> mDeferredAuxiliaryPasses;

    bool mPoisoned = false;

    // Optional DEFAULT/COPY geometry profile (see NativeContinuousGeometrySource).
    NativeContinuousGeometrySource mGeometrySource = NativeContinuousGeometrySource::LegacyUploadAssetCache;
    NativeContinuousGeometryCacheConfig mGeometryConfig{};
    std::unique_ptr<NativeGeometryCache> mGeometryCache;
    std::unique_ptr<GeometryFrameBudget> mGeometryFrameBudget;
    std::vector<std::unique_ptr<NativeGeometryCache>> mQuarantinedGeometryCaches;
    Com<ID3D12Fence> mGeometryConsumerFence;
    TimelineKey mGeometryConsumerTimeline{};
    std::uint64_t mGeometryInstallationUid = 0;
    std::vector<CopyGeometryBinding> mGeometryBindings;
    std::vector<Id> mDemandedGeometryBuffers;
    NativeContinuousGeometryTelemetry mGeometryTelemetry{};
    bool mGeometryClosing = false;
    bool mGeometryIdentityBlocked = false;
#if defined(FIREDODO_CONTINUOUS_GEOMETRY_TEST_HOOKS)
    bool mSimulateUncertainSubmitForTesting = false;
#endif

    static UINT align256(UINT value) noexcept
    {
        return (value + 255u) & ~255u;
    }

    HRESULT ensureSlotSurface(
        FrameSlot& slot,
        std::uint32_t width,
        std::uint32_t height,
        SlotTargetSurface*& outSurface,
        bool isSteadyStateTick)
    {
        outSurface = nullptr;
        if (!mDevice || width == 0 || height == 0) return E_INVALIDARG;

        for (auto& s : slot.surfaces)
        {
            if (s.width == width && s.height == height &&
                s.colorTarget && s.depthTarget && s.postSourceTex && s.readbackBuffer)
            {
                outSurface = &s;
                return S_OK;
            }
        }

        SlotTargetSurface surf{};
        surf.width = width;
        surf.height = height;
        surf.readbackRowPitch = align256(width * 4u);

        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.NumDescriptors = 1;
        HRESULT hr = mDevice->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&surf.rtvHeap));
        if (FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC dsvHeapDesc{};
        dsvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        dsvHeapDesc.NumDescriptors = 1;
        hr = mDevice->CreateDescriptorHeap(&dsvHeapDesc, IID_PPV_ARGS(&surf.dsvHeap));
        if (FAILED(hr)) return hr;

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC colorDesc{};
        colorDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.DepthOrArraySize = 1;
        colorDesc.MipLevels = 1;
        colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        colorDesc.SampleDesc.Count = 1;
        colorDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

        D3D12_CLEAR_VALUE colorClear{};
        colorClear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        colorClear.Color[0] = 0.0f;
        colorClear.Color[1] = 0.0f;
        colorClear.Color[2] = 0.0f;
        colorClear.Color[3] = 1.0f;

        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &colorDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET, &colorClear,
            IID_PPV_ARGS(&surf.colorTarget));
        if (FAILED(hr)) return hr;

        mDevice->CreateRenderTargetView(
            surf.colorTarget.Get(), nullptr,
            surf.rtvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_RESOURCE_DESC depthDesc{};
        depthDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        depthDesc.Width = width;
        depthDesc.Height = height;
        depthDesc.DepthOrArraySize = 1;
        depthDesc.MipLevels = 1;
        depthDesc.Format = DXGI_FORMAT_R32_TYPELESS;
        depthDesc.SampleDesc.Count = 1;
        depthDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE depthClear{};
        depthClear.Format = DXGI_FORMAT_D32_FLOAT;
        depthClear.DepthStencil.Depth = 1.0f;
        depthClear.DepthStencil.Stencil = 0;

        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &depthDesc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear,
            IID_PPV_ARGS(&surf.depthTarget));
        if (FAILED(hr)) return hr;

        D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
        dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
        dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        mDevice->CreateDepthStencilView(
            surf.depthTarget.Get(), &dsvDesc,
            surf.dsvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_RESOURCE_DESC postDesc = colorDesc;
        postDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
        hr = mDevice->CreateCommittedResource(
            &defaultHeap, D3D12_HEAP_FLAG_NONE, &postDesc,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr,
            IID_PPV_ARGS(&surf.postSourceTex));
        if (FAILED(hr)) return hr;

        D3D12_HEAP_PROPERTIES rbHeap{};
        rbHeap.Type = D3D12_HEAP_TYPE_READBACK;

        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = static_cast<UINT64>(surf.readbackRowPitch) * height;
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc.Count = 1;
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        hr = mDevice->CreateCommittedResource(
            &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
            IID_PPV_ARGS(&surf.readbackBuffer));
        if (FAILED(hr)) return hr;

        ++mTelemetry.totalRenderTargetAllocations;
        if (isSteadyStateTick)
            ++mTelemetry.steadyStateRenderTargetAllocations;

        slot.surfaces.push_back(std::move(surf));
        outSurface = &slot.surfaces.back();
        return S_OK;
    }

    static SlotTargetSurface* findSlotSurface(
        FrameSlot& slot,
        std::uint32_t width,
        std::uint32_t height) noexcept
    {
        for (auto& s : slot.surfaces)
        {
            if (s.width == width && s.height == height)
                return &s;
        }
        return slot.surfaces.empty() ? nullptr : &slot.surfaces.front();
    }

    std::uint64_t currentLiveRevision(NativeStreamingUpdateKind kind, Id id) const noexcept
    {
        switch (kind)
        {
        case NativeStreamingUpdateKind::TextureAsset:
            for (const auto& t : mWorldTextures)
            {
                if (t.resource == id) return t.revision;
            }
            break;
        case NativeStreamingUpdateKind::VertexBufferAsset:
            for (const auto& b : mWorldBuffers)
            {
                if (b.bufferId == id) return b.revision;
            }
            break;
        case NativeStreamingUpdateKind::AvatarRiggingPalette:
            for (const auto& r : mActiveRigging)
            {
                if (r.targetDrawId == id) return r.revision;
            }
            break;
        case NativeStreamingUpdateKind::DynamicMaterialOrWater:
            for (const auto& d : mActiveDynamicEnv)
            {
                if (d.targetDrawId == id) return d.revision;
            }
            break;
        }
        return 0;
    }

    bool enqueueStreamingJobInternal(NativeContinuousStreamingUpdateJob&& job)
    {
        if (mPoisoned || job.assetOrTargetId == 0 || job.contentRevision == 0)
            return false;

        // Reject if already superseded by live world state
        const std::uint64_t liveRev = currentLiveRevision(job.kind, job.assetOrTargetId);
        if (job.contentRevision <= liveRev)
        {
            ++mTelemetry.supersededStreamingJobsCancelled;
            return false;
        }

        // Check existing pending jobs for the same (kind, assetOrTargetId)
        for (auto it = mPendingStreamingJobs.begin(); it != mPendingStreamingJobs.end();)
        {
            if (it->kind == job.kind && it->assetOrTargetId == job.assetOrTargetId)
            {
                if (job.contentRevision > it->contentRevision)
                {
                    it = mPendingStreamingJobs.erase(it);
                    ++mTelemetry.supersededStreamingJobsCancelled;
                    continue;
                }
                else
                {
                    ++mTelemetry.supersededStreamingJobsCancelled;
                    return false;
                }
            }
            ++it;
        }

        // Enforce bounded queue depth by dropping lowest-priority pending job when full
        while (mPendingStreamingJobs.size() >= mBudget.maxPendingUpdateQueueDepth &&
               !mPendingStreamingJobs.empty())
        {
            auto worstIt = mPendingStreamingJobs.begin();
            for (auto it = mPendingStreamingJobs.begin(); it != mPendingStreamingJobs.end(); ++it)
            {
                if (static_cast<unsigned>(it->priority) > static_cast<unsigned>(worstIt->priority) ||
                    (it->priority == worstIt->priority && it->jobId < worstIt->jobId))
                {
                    worstIt = it;
                }
            }
            if (static_cast<unsigned>(worstIt->priority) < static_cast<unsigned>(job.priority))
            {
                ++mTelemetry.droppedOverflowStreamingJobs;
                return false;
            }
            mPendingStreamingJobs.erase(worstIt);
            ++mTelemetry.droppedOverflowStreamingJobs;
        }

        job.jobId = mNextJobId++;
        mPendingStreamingJobs.push_back(std::move(job));
        ++mTelemetry.enqueuedStreamingJobs;
        return true;
    }

    void applyStreamingJobToWorldState(const NativeContinuousStreamingUpdateJob& job)
    {
        switch (job.kind)
        {
        case NativeStreamingUpdateKind::TextureAsset:
        {
            for (auto& existing : mWorldTextures)
            {
                if (existing.resource == job.assetOrTargetId)
                {
                    existing = job.textureSnapshot;
                    shareSkyTextureMips(existing);
                    return;
                }
            }
            mWorldTextures.push_back(job.textureSnapshot);
            shareSkyTextureMips(mWorldTextures.back());
            return;
        }
        case NativeStreamingUpdateKind::VertexBufferAsset:
        {
            if (job.removal)
            {
                mWorldBuffers.erase(
                    std::remove_if(mWorldBuffers.begin(), mWorldBuffers.end(),
                        [&](const NativeVertexBufferContract& b) { return b.bufferId == job.assetOrTargetId; }),
                    mWorldBuffers.end());
                return;
            }
            for (auto& existing : mWorldBuffers)
            {
                if (existing.bufferId == job.assetOrTargetId)
                {
                    existing = job.bufferSnapshot;
                    return;
                }
            }
            mWorldBuffers.push_back(job.bufferSnapshot);
            return;
        }
        case NativeStreamingUpdateKind::AvatarRiggingPalette:
        {
            for (auto& existing : mActiveRigging)
            {
                if (existing.targetDrawId == job.assetOrTargetId)
                {
                    existing.revision = job.contentRevision;
                    existing.joints = job.skinJoints;
                    return;
                }
            }
            mActiveRigging.push_back({job.assetOrTargetId, job.contentRevision, job.skinJoints});
            return;
        }
        case NativeStreamingUpdateKind::DynamicMaterialOrWater:
        {
            for (auto& existing : mActiveDynamicEnv)
            {
                if (existing.targetDrawId == job.assetOrTargetId)
                {
                    existing.revision = job.contentRevision;
                    existing.waterOptics = job.waterOptics;
                    existing.uvRow0 = job.uvRow0;
                    existing.uvRow1 = job.uvRow1;
                    existing.baseColorFactor = job.baseColorFactor;
                    existing.emissiveFactor = job.emissiveFactor;
                    return;
                }
            }
            mActiveDynamicEnv.push_back({
                job.assetOrTargetId,
                job.contentRevision,
                job.waterOptics,
                job.uvRow0,
                job.uvRow1,
                job.baseColorFactor,
                job.emissiveFactor});
            return;
        }
        }
    }

    void schedulePendingUpdatesForTick(NativeContinuousTickReceipt& ioReceipt)
    {
        if (mPendingStreamingJobs.empty()) return;

        std::sort(
            mPendingStreamingJobs.begin(),
            mPendingStreamingJobs.end(),
            [](const NativeContinuousStreamingUpdateJob& a,
               const NativeContinuousStreamingUpdateJob& b) noexcept
            {
                if (a.priority != b.priority)
                    return static_cast<unsigned>(a.priority) < static_cast<unsigned>(b.priority);
                return a.jobId < b.jobId;
            });

        std::uint32_t texUploads = 0;
        std::uint32_t bufUploads = 0;
        std::uint64_t uploadBytes = 0;
        std::vector<NativeContinuousStreamingUpdateJob> remaining;

        for (auto& job : mPendingStreamingJobs)
        {
            if (mActivityState == NativeContinuousActivityState::BackgroundThrottled &&
                job.priority == NativeContinuousUpdatePriority::StreamingCosmetic)
            {
                remaining.push_back(std::move(job));
                ++ioReceipt.deferredStreamingJobs;
                ++mTelemetry.budgetDeferredStreamingJobs;
                continue;
            }

            const bool isTex = (job.kind == NativeStreamingUpdateKind::TextureAsset);
            const bool isBuf = (job.kind == NativeStreamingUpdateKind::VertexBufferAsset) && !job.removal;

            const bool exceedsCount =
                (isTex && texUploads >= mBudget.maxTextureUploadsPerTick) ||
                (isBuf && bufUploads >= mBudget.maxBufferUploadsPerTick);
            const bool exceedsBytes =
                (job.estimatedUploadBytes > 0) &&
                (uploadBytes + job.estimatedUploadBytes > mBudget.maxUploadBytesPerTick) &&
                (ioReceipt.scheduledStreamingJobs > 0 ||
                 job.priority != NativeContinuousUpdatePriority::CriticalMainScene);

            if (exceedsCount || exceedsBytes)
            {
                remaining.push_back(std::move(job));
                ++ioReceipt.deferredStreamingJobs;
                ++mTelemetry.budgetDeferredStreamingJobs;
                continue;
            }

            if (isTex) ++texUploads;
            if (isBuf) ++bufUploads;
            uploadBytes += job.estimatedUploadBytes;
            ioReceipt.scheduledUploadBytes += job.estimatedUploadBytes;
            ++ioReceipt.scheduledStreamingJobs;
            ++mTelemetry.appliedStreamingJobs;
            ioReceipt.appliedJobPriorities.push_back(job.priority);
            applyStreamingJobToWorldState(job);
        }

        mPendingStreamingJobs = std::move(remaining);
    }

public:
    void bindLatestWorldStateToScenePacket(NativeSceneProfilePacket& ioPacket) const
    {
        if (ioPacket.profileKind == NativeCameraProfileKind::MainScene ||
            ioPacket.profileKind == NativeCameraProfileKind::ReflectionProbeDefaultFace)
        {
            for (const auto& d : mActiveDynamicEnv)
            {
                if (d.waterOptics.enabled)
                    ioPacket.waterOptics = d.waterOptics;
            }
        }

        for (auto& draw : ioPacket.basePacket.sceneDraws)
        {
            for (const auto& b : mWorldBuffers)
            {
                if (b.bufferId == draw.vertexBufferId && b.revision > draw.vertexBufferRevision)
                {
                    draw.vertexBufferRevision = b.revision;
                    // The packet owns its draw slice, including across content/LOD revisions.
                    // A producer changing topology must supply a matching firstIndex/indexCount.
                }
            }
            for (unsigned s = 0; s < draw.material.slotCount; ++s)
            {
                auto& slot = draw.material.slots[s];
                for (const auto& t : mWorldTextures)
                {
                    if (t.resource == slot.assetId && t.revision > slot.contentRevision)
                    {
                        slot.contentRevision = t.revision;
                    }
                }
                for (const auto& pub : mPublishedAuxRevisions)
                {
                    if (pub.assetId == slot.assetId && pub.revision > slot.contentRevision)
                    {
                        slot.contentRevision = pub.revision;
                    }
                }
            }
            for (const auto& rig : mActiveRigging)
            {
                if (rig.targetDrawId == draw.drawId)
                {
                    draw.skinJoints = rig.joints;
                }
            }
            for (const auto& dyn : mActiveDynamicEnv)
            {
                if (dyn.targetDrawId == draw.drawId &&
                    dyn.revision >= draw.material.revision)
                {
                    draw.material.slots[0].uvRow0 = dyn.uvRow0;
                    draw.material.slots[0].uvRow1 = dyn.uvRow1;
                    draw.material.baseColorFactor = dyn.baseColorFactor;
                    draw.material.emissiveFactor = dyn.emissiveFactor;
                    draw.material.revision = dyn.revision;
                }
            }
        }

        for (const auto& pub : mPublishedAuxRevisions)
        {
            switch (pub.kind)
            {
            case NativeCameraProfileKind::ShadowCascade:
                if (ioPacket.directionalShadowAssetId == 0 ||
                    ioPacket.directionalShadowAssetId == pub.assetId)
                {
                    ioPacket.directionalShadowAssetId = pub.assetId;
                    ioPacket.directionalShadowRevision = pub.revision;
                }
                break;
            case NativeCameraProfileKind::ProjectorShadow:
                if (ioPacket.projectorShadowAssetId == 0 ||
                    ioPacket.projectorShadowAssetId == pub.assetId)
                {
                    ioPacket.projectorShadowAssetId = pub.assetId;
                    ioPacket.projectorShadowRevision = pub.revision;
                }
                break;
            case NativeCameraProfileKind::ReflectionProbeDefaultFace:
                if (ioPacket.defaultProbeAssetId == 0 ||
                    ioPacket.defaultProbeAssetId == pub.assetId)
                {
                    ioPacket.defaultProbeAssetId = pub.assetId;
                    ioPacket.defaultProbeRevision = pub.revision;
                }
                break;
            case NativeCameraProfileKind::ReflectionProbeLocalFace:
                if (ioPacket.localProbeAssetId == 0 ||
                    ioPacket.localProbeAssetId == pub.assetId)
                {
                    ioPacket.localProbeAssetId = pub.assetId;
                    ioPacket.localProbeRevision = pub.revision;
                }
                break;
            case NativeCameraProfileKind::ImpostorAtlas:
                if (ioPacket.impostorAtlasAssetId == 0 ||
                    ioPacket.impostorAtlasAssetId == pub.assetId)
                {
                    ioPacket.impostorAtlasAssetId = pub.assetId;
                    ioPacket.impostorAtlasRevision = pub.revision;
                }
                break;
            case NativeCameraProfileKind::PlanarHeroMirror:
                if (ioPacket.planarMirror.enabled &&
                    (ioPacket.planarMirror.mirrorTextureAssetId == 0 ||
                     ioPacket.planarMirror.mirrorTextureAssetId == pub.assetId))
                {
                    ioPacket.planarMirror.mirrorTextureAssetId = pub.assetId;
                    ioPacket.planarMirror.mirrorTextureRevision = pub.revision;
                }
                break;
            default:
                break;
            }
        }
    }

private:
    void recordPublishedAuxRevision(NativeCameraProfileKind kind, Id assetId, std::uint64_t revision)
    {
        if (assetId == 0 || revision == 0) return;
        for (auto& existing : mPublishedAuxRevisions)
        {
            if (existing.assetId == assetId)
            {
                existing.kind = kind;
                existing.revision = revision;
                return;
            }
        }
        mPublishedAuxRevisions.push_back({kind, assetId, revision});
    }

    // ------------------------------------------------------------------------
    // DEFAULT/COPY geometry profile helpers
    // ------------------------------------------------------------------------
    HRESULT geometryFailure() const noexcept
    {
        if (!mGeometryCache) return E_UNEXPECTED;
        const HRESULT reason = mGeometryCache->failureReason();
        if (FAILED(reason)) return reason;
        const HRESULT last = mGeometryCache->lastError();
        return FAILED(last) ? last : E_FAIL;
    }

    CopyGeometryBinding* findGeometryBinding(Id bufferId) noexcept
    {
        for (auto& binding : mGeometryBindings)
        {
            if (binding.bufferId == bufferId) return &binding;
        }
        return nullptr;
    }

    const CopyGeometryBinding* findGeometryBinding(Id bufferId) const noexcept
    {
        for (const auto& binding : mGeometryBindings)
        {
            if (binding.bufferId == bufferId) return &binding;
        }
        return nullptr;
    }

    const NativeVertexBufferContract* findWorldBuffer(Id bufferId) const noexcept
    {
        for (const auto& buffer : mWorldBuffers)
        {
            if (buffer.bufferId == bufferId) return &buffer;
        }
        return nullptr;
    }

    bool hasPendingBufferUpdate(Id bufferId) const noexcept
    {
        for (const auto& job : mPendingStreamingJobs)
        {
            if (job.kind == NativeStreamingUpdateKind::VertexBufferAsset &&
                job.assetOrTargetId == bufferId &&
                !job.removal)
            {
                return true;
            }
        }
        return false;
    }

    // Poll/reclaim/publish completed COPY versions and admit at most the given
    // bounded work, then refresh each binding's published revision. A failure is
    // returned only for a terminal (poisoned) geometry owner.
    HRESULT pumpAndRefreshCopyGeometry(unsigned maximumJobs, std::uint64_t maximumPayloadBytes)
    {
        NativeGeometryCachePumpReceipt receipt{};
        const auto pumped = mGeometryCache->pumpBounded(maximumJobs, maximumPayloadBytes, receipt);
        mGeometryTelemetry.chargedJobs += receipt.chargedJobs();
        mGeometryTelemetry.chargedPayloadBytes += receipt.chargedPayloadBytes();
        if (pumped == GeometryCacheCheck::Poison || mGeometryCache->telemetry().poisoned)
            return geometryFailure();
        for (auto& binding : mGeometryBindings)
        {
            NativeGeometryCacheView view{};
            const auto latest = mGeometryCache->latest(binding.handle, view);
            if (latest == GeometryCacheCheck::Poison) return geometryFailure();
            binding.publishedRevision = latest == GeometryCacheCheck::Ready ? view.logicalRevision : 0;
        }
        return S_OK;
    }

    // Remove a binding through the cache's own retirement protocol: versions with
    // outstanding COPY/consumer requirements stay owned until observed complete.
    HRESULT removeCopyGeometryBinding(std::size_t index) noexcept
    {
        const auto removed = mGeometryCache->remove(mGeometryBindings[index].handle);
        if (removed == GeometryCacheCheck::Poison) return geometryFailure();
        if (removed != GeometryCacheCheck::Removed) return E_UNEXPECTED;
        mGeometryBindings.erase(mGeometryBindings.begin() + static_cast<std::ptrdiff_t>(index));
        return S_OK;
    }

    // Called outside the CPU tick transaction: mWorldBuffers is committed state
    // here, so a removal can never be resurrected by a later rollback. A brand-new
    // buffer whose creation tick returned PendingCopy still has its pending update
    // in mPendingStreamingJobs and is preserved across retries.
    HRESULT retireRemovedCopyGeometry() noexcept
    {
        for (std::size_t i = mGeometryBindings.size(); i-- > 0;)
        {
            const Id bufferId = mGeometryBindings[i].bufferId;
            if (findWorldBuffer(bufferId) || hasPendingBufferUpdate(bufferId)) continue;
            const HRESULT hr = removeCopyGeometryBinding(i);
            if (FAILED(hr)) return hr;
            ++mGeometryTelemetry.removedBindings;
        }
        return S_OK;
    }

    // Evict the least recently leased binding that this tick does not reference
    // and that has been idle for the configured number of frames. S_FALSE: none.
    HRESULT evictIdleCopyGeometry(std::uint64_t frameNumber, const std::vector<Id>& referencedSorted) noexcept
    {
        const std::uint64_t idle = mGeometryConfig.evictAfterIdleFrames;
        if (!idle) return S_FALSE;
        std::size_t selected = mGeometryBindings.size();
        for (std::size_t i = 0; i < mGeometryBindings.size(); ++i)
        {
            const auto& binding = mGeometryBindings[i];
            if (std::binary_search(referencedSorted.begin(), referencedSorted.end(), binding.bufferId)) continue;
            if (frameNumber < binding.lastUseFrame || frameNumber - binding.lastUseFrame < idle) continue;
            if (selected == mGeometryBindings.size() ||
                binding.lastUseFrame < mGeometryBindings[selected].lastUseFrame)
                selected = i;
        }
        if (selected == mGeometryBindings.size()) return S_FALSE;
        const HRESULT hr = removeCopyGeometryBinding(selected);
        if (FAILED(hr)) return hr;
        ++mGeometryTelemetry.evictedBindings;
        return S_OK;
    }

    // Demand-driven residency: register/stage only buffers referenced by this
    // tick's packets, and keep already bound ones current. Observe completions
    // first (poll-only), then charge this raw frame's COPY quota exactly once and
    // pump. Cache effects are external: a rolled-back tick may leave an owned
    // staged or in-flight COPY, which the re-applied job later reuses without
    // restaging. Nothing here is refunded.
    HRESULT syncCopyGeometry(
        std::uint32_t rawFrame,
        std::uint64_t frameNumber,
        const std::vector<Id>& referencedSorted,
        const std::vector<Id>& demandedSorted = {})
    {
        HRESULT hr = pumpAndRefreshCopyGeometry(0u, 0ull);
        if (FAILED(hr)) return hr;

        mGeometryIdentityBlocked = false;
        for (const auto& buffer : mWorldBuffers)
        {
            CopyGeometryBinding* binding = findGeometryBinding(buffer.bufferId);
            if (!binding)
            {
                if (!std::binary_search(referencedSorted.begin(), referencedSorted.end(), buffer.bufferId))
                    continue;
                // Reserve first: a registered handle must never lose its binding.
                mGeometryBindings.reserve(mGeometryBindings.size() + 1u);
                GeometryCacheHandle handle{};
                auto registered = mGeometryCache->registerResource(buffer.bufferId, handle);
                if (registered == GeometryCacheCheck::IdentityCapacity)
                {
                    hr = evictIdleCopyGeometry(frameNumber, referencedSorted);
                    if (FAILED(hr)) return hr;
                    if (hr == S_OK)
                        registered = mGeometryCache->registerResource(buffer.bufferId, handle);
                }
                if (registered == GeometryCacheCheck::Poison) return geometryFailure();
                if (registered != GeometryCacheCheck::Ready)
                {
                    if (registered == GeometryCacheCheck::IdentityCapacity) mGeometryIdentityBlocked = true;
                    ++mGeometryTelemetry.stageBackpressure;
                    continue;
                }
                CopyGeometryBinding created{};
                created.bufferId = buffer.bufferId;
                created.handle = handle;
                created.lastUseFrame = frameNumber;
                mGeometryBindings.push_back(created);
                binding = &mGeometryBindings.back();
            }
            else if (std::binary_search(demandedSorted.begin(), demandedSorted.end(), buffer.bufferId))
            {
                binding->lastUseFrame = frameNumber;
            }
            if (buffer.revision <= binding->stagedRevision || buffer.revision == binding->rejectedRevision)
                continue;
            if (!buffer.valid())
            {
                binding->rejectedRevision = buffer.revision;
                ++mGeometryTelemetry.rejectedStages;
                continue;
            }

            GeometrySnapshotSource source{};
            source.resource = buffer.bufferId;
            source.revision = buffer.revision;
            source.vertices = reinterpret_cast<const std::uint8_t*>(buffer.vertices.data());
            source.vertexBytes = static_cast<std::uint64_t>(buffer.vertices.size()) * sizeof(GrassVertex);
            source.vertexStride = static_cast<std::uint32_t>(sizeof(GrassVertex));
            source.indices = buffer.indices.data();
            source.indexCount = static_cast<std::uint64_t>(buffer.indices.size());
            switch (mGeometryCache->update(binding->handle, source))
            {
            case GeometryCacheCheck::Accepted:
                binding->stagedRevision = buffer.revision;
                ++mGeometryTelemetry.stagedUpdates;
                break;
            case GeometryCacheCheck::Unchanged:
                binding->stagedRevision = buffer.revision;
                ++mGeometryTelemetry.unchangedStages;
                break;
            case GeometryCacheCheck::JobsFull:
            case GeometryCacheCheck::CpuBudget:
            case GeometryCacheCheck::VersionsFull:
            case GeometryCacheCheck::AllocationFailure:
                ++mGeometryTelemetry.stageBackpressure;
                break;
            case GeometryCacheCheck::Poison:
                return geometryFailure();
            default:
                binding->rejectedRevision = buffer.revision;
                ++mGeometryTelemetry.rejectedStages;
                break;
            }
        }

        GeometryFrameBudgetPermit permit{};
        const auto budget = mGeometryFrameBudget->consume(
            mDeviceEpoch, mGeometryInstallationUid, rawFrame,
            mGeometryConfig.maxJobsPerFrame, mGeometryConfig.maxPayloadBytesPerFrame, permit);
        if (budget == GeometryFrameBudgetCheck::InvalidIdentity ||
            budget == GeometryFrameBudgetCheck::NotConfigured)
            return E_UNEXPECTED;
        if (permit.admissionAllowed)
            ++mGeometryTelemetry.admissionFrames;
        else
            ++mGeometryTelemetry.pollOnlyFrames;
        return pumpAndRefreshCopyGeometry(
            permit.admissionAllowed ? permit.maximumJobs : 0u,
            permit.admissionAllowed ? permit.maximumPayloadBytes : 0ull);
    }

    // The binder's world-buffer revision bump is replaced, in this profile, by the
    // latest PUBLISHED revision: N keeps rendering while N+1 is still uploading.
    // An explicit producer request newer than the published one is kept as-is and
    // resolves to pending; it is never silently replaced by older geometry.
    bool applyPublishedGeometryRevisions(
        const NativeSceneProfilePacket& requested,
        NativeSceneProfilePacket& ioWired) const noexcept
    {
        auto& draws = ioWired.basePacket.sceneDraws;
        const auto& original = requested.basePacket.sceneDraws;
        if (draws.size() != original.size()) return false;
        for (std::size_t i = 0; i < draws.size(); ++i)
        {
            if (draws[i].vertexBufferId != original[i].vertexBufferId) return false;
            std::uint64_t revision = original[i].vertexBufferRevision;
            if (const CopyGeometryBinding* binding = findGeometryBinding(draws[i].vertexBufferId))
                revision = std::max(revision, binding->publishedRevision);
            draws[i].vertexBufferRevision = revision;
        }
        return true;
    }

    // Acquire exact typed leases (deduplicated per buffer revision) BEFORE any
    // recording of this packet. Leases go into the slot; on a non-Ready result
    // the caller rolls back, which cancels every still-unsubmitted lease.
    NativeContinuousGeometryCheck prepareCopyGeometryForPacket(
        FrameSlot& slot,
        const NativeSceneProfilePacket& requested,
        NativeSceneProfilePacket& ioWired,
        NativeFrontendBackendExecutor::PreparedSceneGeometrySet& ioSet,
        std::uint64_t frameNumber)
    {
        if (!applyPublishedGeometryRevisions(requested, ioWired))
            return NativeContinuousGeometryCheck::InvalidRequest;

        for (const auto& draw : ioWired.basePacket.sceneDraws)
        {
            if (ioSet.find(draw.vertexBufferId, draw.vertexBufferRevision)) continue;

            const NativeVertexBufferContract* world = findWorldBuffer(draw.vertexBufferId);
            // A buffer that has left the world is never drawable, even while its
            // retiring cache versions still exist.
            if (!world) return NativeContinuousGeometryCheck::InvalidRequest;
            const bool worldHasRevision = world->revision >= draw.vertexBufferRevision;
            CopyGeometryBinding* binding = findGeometryBinding(draw.vertexBufferId);
            if (!binding)
            {
                if (!worldHasRevision) return NativeContinuousGeometryCheck::InvalidRequest;
                return mGeometryIdentityBlocked
                    ? NativeContinuousGeometryCheck::IdentityCapacity
                    : NativeContinuousGeometryCheck::PendingCopy;
            }
            if (draw.vertexBufferRevision == binding->rejectedRevision)
                return NativeContinuousGeometryCheck::InvalidRequest;

            NativeGeometryCacheView view{};
            const auto exact = mGeometryCache->exact(binding->handle, draw.vertexBufferRevision, view);
            if (exact == GeometryCacheCheck::PendingCopy) return NativeContinuousGeometryCheck::PendingCopy;
            if (exact == GeometryCacheCheck::Missing)
                return worldHasRevision
                    ? NativeContinuousGeometryCheck::PendingCopy
                    : NativeContinuousGeometryCheck::InvalidRequest;
            if (exact == GeometryCacheCheck::Poison) return NativeContinuousGeometryCheck::CacheFailure;
            if (exact == GeometryCacheCheck::Closing) return NativeContinuousGeometryCheck::Closing;
            if (exact != GeometryCacheCheck::Ready) return NativeContinuousGeometryCheck::InvalidRequest;

            // Reserve first so that no acquired lease can be lost to an allocation failure.
            slot.geometryLeases.reserve(slot.geometryLeases.size() + 1u);
            ioSet.entries.reserve(ioSet.entries.size() + 1u);

            PreparedCopyGeometryLease prepared{};
            prepared.bufferId = draw.vertexBufferId;
            prepared.revision = draw.vertexBufferRevision;
            NativeGeometryCopyView copyView{};
            const HRESULT acquired = mGeometryCache->acquire(
                view, mGeometryConsumerTimeline, prepared.lease, copyView);
            if (acquired == S_FALSE) return NativeContinuousGeometryCheck::LeaseCapacity;
            if (acquired == E_PENDING) return NativeContinuousGeometryCheck::PendingCopy;
            if (acquired != S_OK)
                return mGeometryCache->telemetry().poisoned
                    ? NativeContinuousGeometryCheck::CacheFailure
                    : NativeContinuousGeometryCheck::InvalidRequest;

            slot.geometryLeases.push_back(prepared);
            ++mGeometryTelemetry.leasesAcquired;
            binding->lastUseFrame = frameNumber;

            NativeFrontendBackendExecutor::PreparedSceneGeometry entry{};
            entry.bufferId = draw.vertexBufferId;
            entry.revision = draw.vertexBufferRevision;
            entry.vertexView = copyView.vertexView;
            entry.indexView = copyView.indexView;
            entry.vertexCount = copyView.vertexCount;
            entry.indexCount = copyView.indexCount;
            ioSet.entries.push_back(entry);
        }
        return NativeContinuousGeometryCheck::Ready;
    }

    // Only for leases whose command list has provably never been executed.
    bool cancelUnsubmittedGeometryLeases(FrameSlot& slot) noexcept
    {
        bool cancelledAll = true;
        for (auto& prepared : slot.geometryLeases)
        {
            if (!prepared.lease.geometry.valid()) continue;
            if (!mGeometryCache || mGeometryCache->cancel(prepared.lease) != S_OK)
            {
                cancelledAll = false;
                continue;
            }
            prepared.lease = {};
            ++mGeometryTelemetry.leasesCancelled;
        }
        if (cancelledAll) slot.geometryLeases.clear();
        return cancelledAll;
    }

    // Must follow the slot's actual ExecuteCommandLists on the same DIRECT queue:
    // each seal signals the dedicated consumer fence after that queue use.
    HRESULT sealSubmittedGeometryLeases(FrameSlot& slot) noexcept
    {
        for (auto& prepared : slot.geometryLeases)
        {
            if (!prepared.lease.geometry.valid()) continue;
            CompletionPoint point{};
            const HRESULT sealed = mGeometryCache->seal(prepared.lease, point);
            if (sealed != S_OK) return FAILED(sealed) ? sealed : E_UNEXPECTED;
            prepared.lease = {};
            ++mGeometryTelemetry.leasesSealed;
            slot.geometrySealedValue = std::max(slot.geometrySealedValue, point.value);
            mGeometryTelemetry.lastSealedConsumerValue =
                std::max(mGeometryTelemetry.lastSealedConsumerValue, point.value);
        }
        slot.geometryLeases.clear();
        return S_OK;
    }

    void resetGeometryProfileState() noexcept
    {
        mGeometrySource = NativeContinuousGeometrySource::LegacyUploadAssetCache;
        mGeometryConfig = {};
        mGeometryFrameBudget.reset();
        mGeometryConsumerFence.Reset();
        mGeometryConsumerTimeline = {};
        mGeometryInstallationUid = 0;
        mGeometryBindings.clear();
        mDemandedGeometryBuffers.clear();
        mGeometryTelemetry = {};
        mGeometryClosing = false;
        mGeometryIdentityBlocked = false;
    }

public:
    HRESULT initialize(
        ID3D12Device* device,
        std::uint64_t deviceEpoch = 1,
        const NativeAssetCacheBudget& assetBudget = {16ull * 1024ull * 1024ull, 8ull * 1024ull * 1024ull, 128u},
        const NativeResourceArenaBudget& arenaBudget = {8ull * 1024ull * 1024ull, 2ull * 1024ull * 1024ull, 2048u, 512u},
        const NativeContinuousUpdateBudget& updateBudget = {},
        bool preservePipelineCacheIfSameEpoch = false)
    {
        if (!device || deviceEpoch == 0) return E_INVALIDARG;

        if (mPoisoned)
        {
            if (mBackend) mQuarantinedPoisonedBackends.push_back(std::move(mBackend));
            if (mAssetCache) mQuarantinedPoisonedAssetCaches.push_back(std::move(mAssetCache));
            if (mResourceArena) mQuarantinedPoisonedArenas.push_back(std::move(mResourceArena));
            for (auto& sp : mSlots)
            {
                if (sp)
                    mQuarantinedPoisonedSlots.push_back(std::move(sp));
            }
        }

        // A geometry cache is released only after its own non-blocking close proves
        // final COPY/consumer retirement; otherwise the whole owner is quarantined.
        if (mGeometryCache)
        {
            if (mPoisoned || mGeometryCache->closeNonBlocking() != S_OK)
                mQuarantinedGeometryCaches.push_back(std::move(mGeometryCache));
            else
                mGeometryCache.reset();
        }
        resetGeometryProfileState();

        mBackend = std::make_unique<NativeFrontendBackendExecutor>();
        mAssetCache = std::make_unique<NativeAssetCache>();
        mResourceArena = std::make_unique<NativeResourceArena>();

        HRESULT hr = mBackend->initialize(device, deviceEpoch);
        if (FAILED(hr)) return hr;

        hr = mAssetCache->create(device, assetBudget, deviceEpoch);
        if (FAILED(hr)) return hr;

        hr = mResourceArena->initialize(device, deviceEpoch, arenaBudget);
        if (FAILED(hr)) return hr;

        NativePipelineCache& activePsoCache = mExternalPsoCache ? *mExternalPsoCache : mPsoCache;
        if (!preservePipelineCacheIfSameEpoch || activePsoCache.deviceEpoch() != deviceEpoch)
        {
            activePsoCache.clear();
            activePsoCache.setDeviceEpoch(deviceEpoch);
        }
        processNativePipelineCache().setDeviceEpoch(deviceEpoch);

        for (std::uint32_t i = 0; i < kMaxInFlightFrames; ++i)
        {
            mSlots[i] = std::make_unique<FrameSlot>();
            auto& slot = *mSlots[i];
            slot.slotIndex = i;
            hr = slot.submission.create(device, mBackend->commandQueue());
            if (FAILED(hr)) return hr;

            hr = device->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&slot.cmdAlloc));
            if (FAILED(hr)) return hr;

            hr = device->CreateCommandList(
                0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.cmdAlloc.Get(), nullptr,
                IID_PPV_ARGS(&slot.cmdList));
            if (FAILED(hr)) return hr;
            slot.cmdList->Close();
        }

        mDevice = device;
        mDeviceEpoch = deviceEpoch;
        mNextSlotCursor = 0;
        mNextGlobalFenceValue = 1;
        mNextJobId = 1;
        mNextConsumerLeaseId = 1;
        mPacingMode = NativeContinuousPacingMode::NormalProduction;
        mActivityState = NativeContinuousActivityState::ActiveForeground;
        mBudget = updateBudget;
        mTelemetry = {};
        mTelemetry.deviceEpoch = deviceEpoch;
        mLastActiveProfileKind = NativeCameraProfileKind::MainScene;
        mWorldTextures.clear();
        mWorldBuffers.clear();
        mActiveRigging.clear();
        mActiveDynamicEnv.clear();
        mPublishedAuxRevisions.clear();
        mPendingStreamingJobs.clear();
        mDeferredAuxiliaryPasses.clear();
        mPoisoned = false;
        return S_OK;
    }

    bool valid() const noexcept { return mDevice != nullptr && !mPoisoned; }
    bool poisoned() const noexcept { return mPoisoned; }
    std::uint64_t deviceEpoch() const noexcept { return mDeviceEpoch; }
    ID3D12CommandQueue* commandQueue() const noexcept { return mBackend ? mBackend->commandQueue() : nullptr; }
    NativeContinuousPacingMode pacingMode() const noexcept { return mPacingMode; }
    void setPacingMode(NativeContinuousPacingMode mode) noexcept { mPacingMode = mode; }
    NativeContinuousActivityState activityState() const noexcept { return mActivityState; }
    const NativeContinuousUpdateBudget& updateBudget() const noexcept { return mBudget; }
    void setUpdateBudget(const NativeContinuousUpdateBudget& budget) noexcept { mBudget = budget; }
    const NativeContinuousWorldTelemetry& telemetry() const noexcept { return mTelemetry; }
    NativeAssetCache& assetCache() noexcept { return *mAssetCache; }
    const NativeAssetCache& assetCache() const noexcept { return *mAssetCache; }
    NativeResourceArena& resourceArena() noexcept { return *mResourceArena; }
    const NativeResourceArena& resourceArena() const noexcept { return *mResourceArena; }
    void setPipelineCache(NativePipelineCache* cache) noexcept { mExternalPsoCache = cache; }
    NativePipelineCache& psoCache() noexcept { return mExternalPsoCache ? *mExternalPsoCache : mPsoCache; }
    const NativePipelineCache& psoCache() const noexcept { return mExternalPsoCache ? *mExternalPsoCache : mPsoCache; }
    NativeMainCameraTemporalHistory& temporalHistory() noexcept { return mBackend->temporalHistory(); }
    const NativeMainCameraTemporalHistory& temporalHistory() const noexcept { return mBackend->temporalHistory(); }
    void setHardwareVrsState(
        ID3D12Resource* shadingRateImage,
        std::uint32_t imageWidth,
        std::uint32_t imageHeight,
        std::uint32_t tileSize,
        bool enabled) noexcept
    {
        if (mBackend)
        {
            mBackend->setHardwareVrsState(
                shadingRateImage, imageWidth, imageHeight, tileSize, enabled);
        }
    }
    std::uint64_t hardwareVrsApplications() const noexcept
    {
        return mBackend ? mBackend->hardwareVrsApplications() : 0u;
    }
    std::size_t pendingStreamingJobCount() const noexcept { return mPendingStreamingJobs.size(); }
    std::size_t deferredAuxiliaryPassCount() const noexcept { return mDeferredAuxiliaryPasses.size(); }
    const std::vector<NativeVertexBufferContract>& worldBuffers() const noexcept { return mWorldBuffers; }
    const std::vector<SkyTextureSnapshot>& worldTextures() const noexcept { return mWorldTextures; }

    std::uint64_t publishedAuxRevision(NativeCameraProfileKind kind, Id assetId) const noexcept
    {
        if (assetId == 0) return 0;
        for (const auto& pub : mPublishedAuxRevisions)
        {
            if (pub.kind == kind && pub.assetId == assetId)
                return pub.revision;
        }
        return 0;
    }

    std::uint64_t liveOrPendingStreamingRevision(NativeStreamingUpdateKind kind, Id id) const noexcept
    {
        if (!id || id == invalidCompletion) return 0;
        std::uint64_t rev = currentLiveRevision(kind, id);
        for (const auto& job : mPendingStreamingJobs)
        {
            if (job.kind == kind && job.assetOrTargetId == id)
            {
                rev = std::max(rev, job.contentRevision);
            }
        }
        return rev;
    }

    // ------------------------------------------------------------------------
    // Optional DEFAULT/COPY geometry profile
    // ------------------------------------------------------------------------
    NativeContinuousGeometrySource geometrySource() const noexcept { return mGeometrySource; }
    const NativeContinuousGeometryTelemetry& geometryTelemetry() const noexcept { return mGeometryTelemetry; }
    NativeGeometryCacheTelemetry geometryCacheTelemetry() const noexcept
    {
        return mGeometryCache ? mGeometryCache->telemetry() : NativeGeometryCacheTelemetry{};
    }
    TimelineKey geometryConsumerTimeline() const noexcept { return mGeometryConsumerTimeline; }
    std::uint64_t publishedGeometryRevision(Id bufferId) const noexcept
    {
        const CopyGeometryBinding* binding = findGeometryBinding(bufferId);
        return binding ? binding->publishedRevision : 0;
    }
    std::size_t heldGeometryLeaseCount() const noexcept
    {
        std::size_t count = 0;
        for (const auto& s : mSlots)
        {
            if (!s) continue;
            for (const auto& prepared : s->geometryLeases)
            {
                if (prepared.lease.geometry.valid()) ++count;
            }
        }
        return count;
    }

    // Explicit opt-in before the first accepted tick. Creates a renderer-owned
    // geometry cache (own COPY queue/staging) and a fresh dedicated fence on this
    // renderer's actual DIRECT queue, signalled exclusively by the cache's seal.
    // Afterwards every draw uses exact published DEFAULT geometry; there is no
    // implicit fallback to the UPLOAD asset-cache geometry.
    HRESULT enableCopyQueueGeometry(const NativeContinuousGeometryCacheConfig& config)
    {
        if (!mDevice || mPoisoned || !mBackend || !mBackend->commandQueue()) return DXGI_ERROR_DEVICE_REMOVED;
        if (mGeometryCache || mGeometrySource != NativeContinuousGeometrySource::LegacyUploadAssetCache ||
            mTelemetry.acceptedTicks != 0 || occupiedSlotCount() != 0)
            return E_UNEXPECTED;
        if (!config.maxJobsPerFrame || !config.maxPayloadBytesPerFrame) return E_INVALIDARG;

        NativeGeometryCacheConfig cacheConfig = config.cache;
        cacheConfig.copy.deviceEpoch = mDeviceEpoch;
        auto cache = std::make_unique<NativeGeometryCache>();
        HRESULT hr = cache->create(mDevice.Get(), cacheConfig);
        if (hr != S_OK) return FAILED(hr) ? hr : E_UNEXPECTED;

        // Nothing has been submitted yet, so a non-blocking close is final here.
        const auto abandon = [&](HRESULT reason) -> HRESULT {
            if (cache->closeNonBlocking() != S_OK)
                mQuarantinedGeometryCaches.push_back(std::move(cache));
            return reason;
        };

        Com<ID3D12Fence> consumerFence;
        hr = mDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&consumerFence));
        if (FAILED(hr)) return abandon(hr);
        TimelineKey consumerTimeline{};
        hr = cache->registerConsumerTimeline(
            QueueKind::Direct, mBackend->commandQueue(), consumerFence.Get(), consumerTimeline);
        if (hr != S_OK) return abandon(FAILED(hr) ? hr : E_UNEXPECTED);

        auto frameBudget = std::make_unique<GeometryFrameBudget>();
        const std::uint64_t installationUid = geometry_copy_detail::reserveIdentity();
        if (!installationUid ||
            frameBudget->configure(mDeviceEpoch, installationUid) != GeometryFrameBudgetCheck::Ready)
            return abandon(E_UNEXPECTED);

        resetGeometryProfileState();
        mGeometryConfig = config;
        mGeometryConfig.cache.copy.deviceEpoch = mDeviceEpoch;
        mGeometryCache = std::move(cache);
        mGeometryFrameBudget = std::move(frameBudget);
        mGeometryConsumerFence = std::move(consumerFence);
        mGeometryConsumerTimeline = consumerTimeline;
        mGeometryInstallationUid = installationUid;
        mGeometrySource = NativeContinuousGeometrySource::CopyQueueGeometryCache;
        return S_OK;
    }

    // Poll-only progress outside a tick: observes the COPY and consumer fences,
    // reclaims and publishes completed versions. Never admits COPY work and
    // never consumes a frame quota.
    HRESULT pollCopyGeometryNonBlocking()
    {
        if (!mDevice || mPoisoned) return DXGI_ERROR_DEVICE_REMOVED;
        if (!mGeometryCache || mGeometryClosing) return E_UNEXPECTED;
        const HRESULT hr = pumpAndRefreshCopyGeometry(0u, 0ull);
        if (FAILED(hr)) poisonUncertainSubmission();
        return hr;
    }

    // Explicit non-blocking close. S_FALSE means real COPY/consumer work is still
    // outstanding: retry after the actual fences progress. The profile stays
    // selected afterwards (later ticks reject as Closing; no UPLOAD fallback).
    // A poisoned owner is retained in full and reported, never released.
    HRESULT closeCopyGeometryNonBlocking()
    {
        if (!mGeometryCache) return S_OK;
        if (mPoisoned || mGeometryCache->telemetry().poisoned) return DXGI_ERROR_DEVICE_REMOVED;
        if (heldGeometryLeaseCount() != 0) return E_UNEXPECTED;
        mGeometryClosing = true;
        const HRESULT hr = mGeometryCache->closeNonBlocking();
        if (hr == S_OK)
        {
            mGeometryCache.reset();
            mGeometryFrameBudget.reset();
            mGeometryConsumerFence.Reset();
            mGeometryConsumerTimeline = {};
            mGeometryBindings.clear();
            mDemandedGeometryBuffers.clear();
        }
        else if (FAILED(hr))
        {
            poisonUncertainSubmission();
        }
        return hr;
    }

#if defined(FIREDODO_CONTINUOUS_GEOMETRY_TEST_HOOKS)
    // Test-only: the next otherwise-ready tick treats its submission outcome as
    // uncertain WITHOUT executing the list, so ownership retention is observable
    // without any unsafe GPU work.
    void simulateUncertainSubmitForTesting() noexcept { mSimulateUncertainSubmitForTesting = true; }
#endif

    std::size_t quarantinedSlotCount() const noexcept
    {
        std::size_t count = mQuarantinedPoisonedSlots.size();
        if (mPoisoned)
        {
            for (const auto& s : mSlots)
            {
                if (s && s->occupied) ++count;
            }
        }
        return count;
    }

    std::size_t quarantinedAssetCount() const noexcept
    {
        std::size_t count = 0;
        for (const auto& c : mQuarantinedPoisonedAssetCaches)
        {
            if (!c) continue;
            const auto rep = c->queryResidency();
            count += rep.liveTextureEntries + rep.liveBufferEntries + rep.pendingRetirementCount;
        }
        if (mPoisoned && mAssetCache)
        {
            const auto rep = mAssetCache->queryResidency();
            count += rep.liveTextureEntries + rep.liveBufferEntries + rep.pendingRetirementCount;
        }
        return count;
    }

    std::size_t quarantinedArenaSliceCount() const noexcept
    {
        std::size_t count = 0;
        for (const auto& a : mQuarantinedPoisonedArenas)
        {
            if (a) count += a->activeSliceCount();
        }
        if (mPoisoned && mResourceArena)
        {
            count += mResourceArena->activeSliceCount();
        }
        return count;
    }

    std::uint32_t occupiedSlotCount() const noexcept
    {
        std::uint32_t count = 0;
        for (const auto& s : mSlots)
        {
            if (s && s->occupied) ++count;
        }
        return count;
    }

    std::uint32_t activeConsumerLeaseCount() const noexcept
    {
        std::uint32_t count = 0;
        for (const auto& s : mSlots)
        {
            if (s && s->occupied && s->consumerLeaseActive) ++count;
        }
        return count;
    }

    // Seed initial resident world textures and vertex buffers
    void seedWorldAssets(
        const std::vector<SkyTextureSnapshot>& initialTextures,
        const std::vector<NativeVertexBufferContract>& initialBuffers)
    {
        if (mPoisoned) return;
        mWorldTextures = initialTextures;
        for (auto& tex : mWorldTextures) shareSkyTextureMips(tex);
        mWorldBuffers = initialBuffers;
    }

    bool enqueueStreamingTextureUpdate(
        const SkyTextureSnapshot& snap,
        NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::StreamingCosmetic,
        std::uint64_t submittedAtFrame = 0)
    {
        NativeContinuousStreamingUpdateJob job{};
        job.kind = NativeStreamingUpdateKind::TextureAsset;
        job.priority = priority;
        job.assetOrTargetId = snap.resource;
        job.contentRevision = snap.revision;
        job.estimatedUploadBytes = skyTextureMipBytes(snap);
        job.submittedAtFrame = submittedAtFrame;
        job.textureSnapshot = snap;
        shareSkyTextureMips(job.textureSnapshot);
        return enqueueStreamingJobInternal(std::move(job));
    }

    bool enqueueStreamingBufferUpdate(
        const NativeVertexBufferContract& buf,
        NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::CriticalMainScene,
        std::uint64_t submittedAtFrame = 0)
    {
        NativeContinuousStreamingUpdateJob job{};
        job.kind = NativeStreamingUpdateKind::VertexBufferAsset;
        job.priority = priority;
        job.assetOrTargetId = buf.bufferId;
        job.contentRevision = buf.revision;
        job.estimatedUploadBytes = buf.byteSize();
        job.submittedAtFrame = submittedAtFrame;
        job.bufferSnapshot = buf;
        return enqueueStreamingJobInternal(std::move(job));
    }

    // The buffer leaves the world at removalRevision (> its live revision). It
    // supersedes older pending updates for the same buffer. Producer contract:
    // revisions per buffer ID are monotonic; a removed ID is not re-added with
    // an older revision. In the DEFAULT/COPY profile the cache binding is
    // retired once the removal is committed; its draws are rejected from then.
    bool enqueueStreamingBufferRemoval(
        Id bufferId,
        std::uint64_t removalRevision,
        NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::CriticalMainScene,
        std::uint64_t submittedAtFrame = 0)
    {
        NativeContinuousStreamingUpdateJob job{};
        job.kind = NativeStreamingUpdateKind::VertexBufferAsset;
        job.priority = priority;
        job.assetOrTargetId = bufferId;
        job.contentRevision = removalRevision;
        job.estimatedUploadBytes = 0;
        job.submittedAtFrame = submittedAtFrame;
        job.removal = true;
        return enqueueStreamingJobInternal(std::move(job));
    }

    bool enqueueRiggingPaletteUpdate(
        Id targetDrawId,
        std::uint64_t revision,
        const std::vector<NativeSkinJointMatrix>& joints,
        NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::AvatarAndRigging,
        std::uint64_t submittedAtFrame = 0)
    {
        if (joints.empty() || joints.size() > kMaxNativeSkinJoints)
            return false;
        NativeContinuousStreamingUpdateJob job{};
        job.kind = NativeStreamingUpdateKind::AvatarRiggingPalette;
        job.priority = priority;
        job.assetOrTargetId = targetDrawId;
        job.contentRevision = revision;
        job.estimatedUploadBytes = joints.size() * sizeof(NativeSkinJointMatrix);
        job.submittedAtFrame = submittedAtFrame;
        job.skinJoints = joints;
        return enqueueStreamingJobInternal(std::move(job));
    }

    bool enqueueDynamicEnvironmentUpdate(
        Id targetDrawId,
        std::uint64_t revision,
        const NativeWaterOpticsContract& waterOptics,
        const std::array<float, 4>& uvRow0,
        const std::array<float, 4>& uvRow1,
        const std::array<float, 4>& baseColorFactor = {1.f, 1.f, 1.f, 1.f},
        const std::array<float, 3>& emissiveFactor = {0.f, 0.f, 0.f},
        NativeContinuousUpdatePriority priority = NativeContinuousUpdatePriority::CriticalMainScene,
        std::uint64_t submittedAtFrame = 0)
    {
        NativeContinuousStreamingUpdateJob job{};
        job.kind = NativeStreamingUpdateKind::DynamicMaterialOrWater;
        job.priority = priority;
        job.assetOrTargetId = targetDrawId;
        job.contentRevision = revision;
        job.estimatedUploadBytes = 256ull;
        job.submittedAtFrame = submittedAtFrame;
        job.waterOptics = waterOptics;
        job.uvRow0 = uvRow0;
        job.uvRow1 = uvRow1;
        job.baseColorFactor = baseColorFactor;
        job.emissiveFactor = emissiveFactor;
        return enqueueStreamingJobInternal(std::move(job));
    }

    // Request demand-driven COPY residency for a buffer that an object is transitioning
    // toward (e.g. a new LOD buffer while its previous published LOD buffer still draws).
    bool requestCopyGeometryResidency(Id bufferId)
    {
        if (mPoisoned || bufferId == 0 || bufferId == invalidCompletion)
            return false;
        if (std::find(mDemandedGeometryBuffers.begin(), mDemandedGeometryBuffers.end(), bufferId) ==
            mDemandedGeometryBuffers.end())
        {
            mDemandedGeometryBuffers.push_back(bufferId);
        }
        return true;
    }

    // Enqueue streaming updates and removals produced by a NativeWorldObjectRegistry mutation.
    bool enqueueWorldObjectRegistryMutation(
        const NativeWorldObjectRegistry& registry,
        const WorldObjectRegistryMutationReceipt& mutation,
        NativeContinuousUpdatePriority geometryPriority = NativeContinuousUpdatePriority::CriticalMainScene,
        NativeContinuousUpdatePriority riggingPriority = NativeContinuousUpdatePriority::AvatarAndRigging,
        NativeContinuousUpdatePriority materialPriority = NativeContinuousUpdatePriority::CriticalMainScene,
        std::uint64_t submittedAtFrame = 0)
    {
        if (mPoisoned || !mutation.accepted())
            return false;

        for (const auto& retired : mutation.retiredBuffers)
        {
            if (!enqueueStreamingBufferRemoval(
                    retired.bufferId, retired.removalRevision, geometryPriority, submittedAtFrame))
                return false;
        }

        if (mutation.geometryBufferUpdated)
        {
            const auto snap = registry.findGeometryAsset(mutation.bufferId);
            if (!snap.valid()) return false;
            NativeVertexBufferContract contract{};
            contract.bufferId = snap.bufferId;
            contract.revision = snap.contentRevision;
            contract.vertices = *snap.vertices;
            contract.indices = *snap.indices;
            if (!enqueueStreamingBufferUpdate(contract, geometryPriority, submittedAtFrame))
                return false;
        }

        if (mutation.riggingPaletteUpdated || mutation.dynamicMaterialUpdated)
        {
            const auto drawState = registry.findDrawState(mutation.drawId);
            if (!drawState.valid()) return false;
            if (mutation.riggingPaletteUpdated && !drawState.skinJoints->empty())
            {
                if (!enqueueRiggingPaletteUpdate(
                        mutation.drawId,
                        mutation.riggingRevision,
                        *drawState.skinJoints,
                        riggingPriority,
                        submittedAtFrame))
                    return false;
            }
            if (mutation.dynamicMaterialUpdated &&
                (drawState.dynamicMaterial->enabled || drawState.dynamicMaterial->waterOpticsEnabled))
            {
                NativeWaterOpticsContract water{};
                water.enabled = drawState.dynamicMaterial->waterOpticsEnabled;
                if (water.enabled)
                    water.waveFoamIntensity = drawState.dynamicMaterial->waterWaveAmplitude;
                if (!enqueueDynamicEnvironmentUpdate(
                        mutation.drawId,
                        mutation.materialRevision,
                        water,
                        drawState.dynamicMaterial->uvRow0,
                        drawState.dynamicMaterial->uvRow1,
                        drawState.dynamicMaterial->baseColorFactor,
                        drawState.dynamicMaterial->emissiveFactor,
                        materialPriority,
                        submittedAtFrame))
                    return false;
            }
        }
        return true;
    }

    // Resolve and populate a NativeSceneDrawCommand from a registered world object draw slot.
    // In CopyQueueGeometryCache mode, demands residency for unpublished target LODs/revisions
    // and honors WorldDrawResidencyPolicy (KeepPublishedUntilReady vs RequireTargetRevision).
    bool bindRegisteredObjectDraw(
        NativeWorldObjectRegistry& registry,
        const WorldObjectRegistryUuid& objectUuid,
        std::uintptr_t objectLifetimeCookie,
        std::uint32_t drawSlot,
        WorldDrawResidencyPolicy policy,
        NativeSceneDrawCommand& ioDraw,
        WorldResolvedDrawBinding* outResolved = nullptr)
    {
        if (mPoisoned) return false;
        const bool copyMode =
            (mGeometrySource == NativeContinuousGeometrySource::CopyQueueGeometryCache);

        WorldResolvedDrawBinding resolved{};
        const bool ok = registry.resolveDrawBinding(
            objectUuid,
            objectLifetimeCookie,
            drawSlot,
            policy,
            [&](Id bufId) noexcept -> std::uint64_t {
                return copyMode ? publishedGeometryRevision(bufId) : ~std::uint64_t{0};
            },
            [&](Id bufId) {
                if (copyMode) (void)requestCopyGeometryResidency(bufId);
            },
            resolved);
        if (!ok || !resolved.valid())
            return false;

        ioDraw.drawId = resolved.drawId;
        ioDraw.vertexBufferId = resolved.vertexBufferId;
        ioDraw.vertexBufferRevision = resolved.vertexBufferRevision;
        ioDraw.firstIndex = resolved.firstIndex;
        ioDraw.indexCount = resolved.indexCount;
        ioDraw.modelMatrix = resolved.modelMatrix;
        ioDraw.skinJoints = resolved.skinJoints;
        ioDraw.material.rigged = !resolved.skinJoints.empty();
        ioDraw.shader.skinned = !resolved.skinJoints.empty();
        if (resolved.dynamicMaterial.enabled)
        {
            ioDraw.material.slots[0].uvRow0 = resolved.dynamicMaterial.uvRow0;
            ioDraw.material.slots[0].uvRow1 = resolved.dynamicMaterial.uvRow1;
            ioDraw.material.baseColorFactor = resolved.dynamicMaterial.baseColorFactor;
            ioDraw.material.emissiveFactor = resolved.dynamicMaterial.emissiveFactor;
            ioDraw.material.revision = std::max(ioDraw.material.revision, resolved.materialRevision);
        }
        if (outResolved)
            *outResolved = resolved;
        return true;
    }

    // Non-blocking poll of D3D12 slot fences; never calls WaitForSingleObject and never frees
    // resources if poisoned.
    void retireCompletedSlotsNonBlocking() noexcept
    {
        if (!mDevice || mPoisoned) return;

        std::uint64_t highestNewlyRetiredGlobalFence = mTelemetry.completedGlobalFence;
        std::uint64_t minStillBusyNonLeasedGlobalFence = ~std::uint64_t{0};
        for (auto& slotPtr : mSlots)
        {
            if (!slotPtr) continue;
            auto& slot = *slotPtr;
            if (!slot.occupied || slot.consumerLeaseActive)
                continue;

            Id retiredVal = 0;
            const HRESULT retHr = slot.submission.retired(retiredVal);
            if (FAILED(retHr) || retiredVal == invalidCompletion || slot.submission.poisoned())
            {
                poisonUncertainSubmission();
                return;
            }
            if (retiredVal >= slot.submissionFenceValue)
            {
                highestNewlyRetiredGlobalFence = std::max(
                    highestNewlyRetiredGlobalFence, slot.globalFenceValue);
                slot.occupied = false;
                slot.passHandles = {};
            }
            else
            {
                minStillBusyNonLeasedGlobalFence = std::min(
                    minStillBusyNonLeasedGlobalFence, slot.globalFenceValue);
            }
        }

        if (minStillBusyNonLeasedGlobalFence != ~std::uint64_t{0} &&
            minStillBusyNonLeasedGlobalFence > 0)
        {
            highestNewlyRetiredGlobalFence = std::min(
                highestNewlyRetiredGlobalFence, minStillBusyNonLeasedGlobalFence - 1ull);
        }

        if (highestNewlyRetiredGlobalFence > mTelemetry.completedGlobalFence)
        {
            mTelemetry.completedGlobalFence = highestNewlyRetiredGlobalFence;
            (void)mAssetCache->retire(highestNewlyRetiredGlobalFence);
            (void)mResourceArena->retire(highestNewlyRetiredGlobalFence);
        }
    }

    void setActivityState(NativeContinuousActivityState newState) noexcept
    {
        if (mActivityState == newState) return;
        mActivityState = newState;
        if (!mPoisoned)
        {
            retireCompletedSlotsNonBlocking();
            if (newState == NativeContinuousActivityState::Paused)
            {
                // Drop purely cosmetic queued streaming jobs and deferred cosmetic/impostor passes while paused
                for (auto it = mPendingStreamingJobs.begin(); it != mPendingStreamingJobs.end();)
                {
                    if (it->priority == NativeContinuousUpdatePriority::StreamingCosmetic)
                    {
                        it = mPendingStreamingJobs.erase(it);
                        ++mTelemetry.supersededStreamingJobsCancelled;
                    }
                    else
                    {
                        ++it;
                    }
                }
                for (auto it = mDeferredAuxiliaryPasses.begin(); it != mDeferredAuxiliaryPasses.end();)
                {
                    if (it->priority == NativeContinuousUpdatePriority::StreamingCosmetic ||
                        it->priority == NativeContinuousUpdatePriority::ImpostorAtlas)
                    {
                        it = mDeferredAuxiliaryPasses.erase(it);
                    }
                    else
                    {
                        ++it;
                    }
                }
            }
        }
    }

    void switchActiveCameraProfile(NativeCameraProfileKind newProfileKind) noexcept
    {
        if (mLastActiveProfileKind != newProfileKind)
        {
            mLastActiveProfileKind = newProfileKind;
            ++mTelemetry.profileSwitchesCount;
            if (!mPoisoned)
                retireCompletedSlotsNonBlocking();
        }
    }

    // Explicitly transition into poisoned state on uncertain GPU submission or device removal.
    // While poisoned, in-flight slots, allocators, arenas, and cached assets are strictly retained.
    void poisonUncertainSubmission() noexcept
    {
        if (!mPoisoned)
        {
            mPoisoned = true;
            ++mTelemetry.poisonedStateTransitions;
            mAssetCache->poison();
            mResourceArena->poison();
            if (mGeometryCache)
                mGeometryCache->poisonUncertainSubmission(E_FAIL);
        }
    }

    HRESULT appendConsumerCommandList(
        const NativeContinuousConsumerLease& lease,
        ID3D12GraphicsCommandList* consumerCmdList) noexcept
    {
        if (!mDevice || mPoisoned) return DXGI_ERROR_DEVICE_REMOVED;
        if (!lease.active || lease.slotIndex >= kMaxInFlightFrames || !consumerCmdList ||
            !mSlots[lease.slotIndex])
            return E_INVALIDARG;

        auto& slot = *mSlots[lease.slotIndex];
        if (!slot.occupied || !slot.consumerLeaseActive ||
            slot.activeConsumerLeaseId != lease.leaseId ||
            slot.submissionFenceValue != lease.submissionFenceValue)
        {
            return E_INVALIDARG;
        }

        HRESULT hr = slot.submission.appendConsumer(consumerCmdList, slot.submissionFenceValue);
        if (FAILED(hr) || slot.submission.poisoned())
        {
            poisonUncertainSubmission();
            return FAILED(hr) ? hr : DXGI_ERROR_DEVICE_REMOVED;
        }
        ++mTelemetry.consumerCommandListsAppended;
        return S_OK;
    }

    HRESULT finishConsumerLease(NativeContinuousConsumerLease& ioLease) noexcept
    {
        if (!mDevice || mPoisoned) return DXGI_ERROR_DEVICE_REMOVED;
        if (!ioLease.active || ioLease.slotIndex >= kMaxInFlightFrames ||
            !mSlots[ioLease.slotIndex])
            return E_INVALIDARG;

        auto& slot = *mSlots[ioLease.slotIndex];
        if (!slot.occupied || !slot.consumerLeaseActive ||
            slot.activeConsumerLeaseId != ioLease.leaseId)
        {
            return E_INVALIDARG;
        }

        HRESULT hr = slot.submission.finishConsumers(slot.submissionFenceValue);
        if (FAILED(hr) || slot.submission.poisoned())
        {
            poisonUncertainSubmission();
            return FAILED(hr) ? hr : DXGI_ERROR_DEVICE_REMOVED;
        }

        const std::uint64_t releaseFence = mNextGlobalFenceValue++;
        slot.globalFenceValue = releaseFence;
        mTelemetry.lastSubmittedGlobalFence = std::max(
            mTelemetry.lastSubmittedGlobalFence, releaseFence);

        for (Id texId : slot.passHandles.referencedTextureIds)
        {
            (void)mAssetCache->releaseConsumerHoldFence(texId, slot.holdFenceValue, releaseFence);
        }
        for (Id bufId : slot.passHandles.referencedBufferIds)
        {
            (void)mAssetCache->releaseConsumerHoldFence(bufId, slot.holdFenceValue, releaseFence);
        }
        for (std::uint64_t arenaLease : slot.passHandles.arenaLeaseIds)
        {
            (void)mResourceArena->releaseConsumerHoldFence(
                arenaLease, slot.holdFenceValue, releaseFence);
        }

        slot.consumerLeaseActive = false;
        slot.activeConsumerLeaseId = 0;
        slot.holdFenceValue = 0;
        ioLease.active = false;
        ++mTelemetry.consumerLeasesFinished;

        retireCompletedSlotsNonBlocking();
        return S_OK;
    }

    // Bounded wait for a specific slot's consumer-retired fence (for test/shutdown synchronization,
    // never INFINITE).
    HRESULT waitForSlotRetiredBounded(
        std::uint32_t slotIndex,
        DWORD boundedTimeoutMs = 2000u) noexcept
    {
        if (!mDevice || mPoisoned) return DXGI_ERROR_DEVICE_REMOVED;
        if (slotIndex >= kMaxInFlightFrames || boundedTimeoutMs == 0 ||
            boundedTimeoutMs == INFINITE || !mSlots[slotIndex])
            return E_INVALIDARG;

        auto& slot = *mSlots[slotIndex];
        if (slot.submissionFenceValue == 0) return S_OK;
        HRESULT hr = slot.submission.waitRetired(slot.submissionFenceValue, boundedTimeoutMs);
        if (slot.submission.poisoned())
            poisonUncertainSubmission();
        if (FAILED(hr)) return hr;
        retireCompletedSlotsNonBlocking();
        return S_OK;
    }

    // Core M4 entry point: record and submit one continuous world tick across persistent 3-slot
    // resources without CPU-blocking drains or full-frame readbacks in NormalProduction mode.
    HRESULT submitWorldTick(
        const NativeSceneProfilePacket& mainScenePass,
        const std::vector<NativeContinuousAuxiliaryPassRequest>& auxiliaryPassRequests,
        NativeGlAuditTracker& glTracker,
        NativeContinuousTickReceipt& outReceipt,
        NativeContinuousConsumerLease* outConsumerLease = nullptr,
        NativeContinuousTickCheck* outCheck = nullptr)
    {
        outReceipt = {};
        outReceipt.pacingMode = mPacingMode;
        outReceipt.activityState = mActivityState;
        if (outConsumerLease) *outConsumerLease = {};

        const auto finish = [&](NativeContinuousTickCheck c, HRESULT hr) {
            outReceipt.check = c;
            if (outCheck) *outCheck = c;
            return hr;
        };

        // 1. Poisoned / uncertain-submission check
        if (!mDevice || mPoisoned || mAssetCache->poisoned() || mResourceArena->poisoned() ||
            (mGeometryCache && mGeometryCache->telemetry().poisoned))
        {
            ++mTelemetry.rejectedPoisonedTickCount;
            return finish(
                NativeContinuousTickCheck::PoisonedUncertainSubmission,
                DXGI_ERROR_DEVICE_REMOVED);
        }

        // Non-blocking retirement of completed slots before checking activity or slot availability
        retireCompletedSlotsNonBlocking();
        if (mPoisoned)
        {
            ++mTelemetry.rejectedPoisonedTickCount;
            return finish(
                NativeContinuousTickCheck::PoisonedUncertainSubmission,
                DXGI_ERROR_DEVICE_REMOVED);
        }

        // 2. Validate frame identity before doing any state mutation or GPU recording
        const auto& frameId = mainScenePass.basePacket.frame;
        if (frameId.number == 0)
        {
            ++mTelemetry.rejectedInvalidFrameIdentityCount;
            return finish(NativeContinuousTickCheck::InvalidFrameIdentity, E_INVALIDARG);
        }
        if (mTelemetry.lastAcceptedFrameNumber != 0)
        {
            if (frameId.number <= mTelemetry.lastAcceptedFrameNumber)
            {
                ++mTelemetry.rejectedInvalidFrameIdentityCount;
                return finish(NativeContinuousTickCheck::InvalidFrameIdentity, E_INVALIDARG);
            }
            if (frameId.reset == Reset::None &&
                frameId.previous != mTelemetry.lastAcceptedFrameNumber)
            {
                ++mTelemetry.rejectedInvalidFrameIdentityCount;
                return finish(NativeContinuousTickCheck::InvalidFrameIdentity, E_INVALIDARG);
            }
        }

        // 3. Pause / Background throttling check
        if (mActivityState == NativeContinuousActivityState::Paused)
        {
            ++mTelemetry.pausedOrBackgroundSkippedTicks;
            return finish(NativeContinuousTickCheck::PausedOrBackgroundSkipped, S_FALSE);
        }
        if (mActivityState == NativeContinuousActivityState::BackgroundThrottled &&
            mBudget.backgroundThrottleModulo > 1u &&
            (frameId.number % mBudget.backgroundThrottleModulo) != 0u)
        {
            ++mTelemetry.pausedOrBackgroundSkippedTicks;
            return finish(NativeContinuousTickCheck::PausedOrBackgroundSkipped, S_FALSE);
        }

        // 4. Validate completeness of MainScene and auxiliary pass contracts before touching GPU
        if (mainScenePass.profileKind != NativeCameraProfileKind::MainScene ||
            !mainScenePass.basePacket.valid() ||
            mainScenePass.basePacket.sceneDraws.empty() ||
            !evaluateSceneProfileAdmission(mainScenePass).admitted())
        {
            ++mTelemetry.rejectedIncompleteFrameCount;
            return finish(NativeContinuousTickCheck::IncompleteFrameRejected, E_INVALIDARG);
        }
        if (mainScenePass.basePacket.epoch != mDeviceEpoch)
        {
            poisonUncertainSubmission();
            ++mTelemetry.rejectedPoisonedTickCount;
            return finish(
                NativeContinuousTickCheck::PoisonedUncertainSubmission,
                DXGI_ERROR_DEVICE_REMOVED);
        }

        for (const auto& req : auxiliaryPassRequests)
        {
            if (req.packet.profileKind == NativeCameraProfileKind::MainScene ||
                !req.packet.basePacket.valid() ||
                req.packet.basePacket.sceneDraws.empty() ||
                !evaluateSceneProfileAdmission(req.packet).admitted())
            {
                ++mTelemetry.rejectedIncompleteFrameCount;
                return finish(NativeContinuousTickCheck::IncompleteFrameRejected, E_INVALIDARG);
            }
            if (req.packet.basePacket.epoch != mDeviceEpoch)
            {
                poisonUncertainSubmission();
                ++mTelemetry.rejectedPoisonedTickCount;
                return finish(
                    NativeContinuousTickCheck::PoisonedUncertainSubmission,
                    DXGI_ERROR_DEVICE_REMOVED);
            }
        }

        // 4b. The selected DEFAULT/COPY geometry profile never falls back to UPLOAD geometry.
        const bool copyGeometry =
            mGeometrySource == NativeContinuousGeometrySource::CopyQueueGeometryCache;
        if (copyGeometry && (mGeometryClosing || !mGeometryCache))
        {
            outReceipt.geometryCheck = NativeContinuousGeometryCheck::Closing;
            ++mTelemetry.rejectedIncompleteFrameCount;
            return finish(NativeContinuousTickCheck::IncompleteFrameRejected, E_ABORT);
        }
        if (copyGeometry)
        {
            // Committed removals only (outside the tick transaction).
            const HRESULT removedHr = retireRemovedCopyGeometry();
            if (FAILED(removedHr))
            {
                poisonUncertainSubmission();
                ++mTelemetry.rejectedPoisonedTickCount;
                outReceipt.geometryCheck = NativeContinuousGeometryCheck::CacheFailure;
                return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, removedHr);
            }
        }
        const auto rejectCopyGeometry = [&](NativeContinuousGeometryCheck g) {
            outReceipt.geometryCheck = g;
            switch (g)
            {
            case NativeContinuousGeometryCheck::PendingCopy:
                ++mGeometryTelemetry.pendingCopyFrames;
                ++mTelemetry.backpressureResourceBusyCount;
                return finish(NativeContinuousTickCheck::BackpressureResourceBusy, DXGI_ERROR_WAS_STILL_DRAWING);
            case NativeContinuousGeometryCheck::LeaseCapacity:
            case NativeContinuousGeometryCheck::IdentityCapacity:
                ++mGeometryTelemetry.capacityFrames;
                ++mTelemetry.backpressureResourceBusyCount;
                return finish(NativeContinuousTickCheck::BackpressureResourceBusy, DXGI_ERROR_WAS_STILL_DRAWING);
            case NativeContinuousGeometryCheck::CacheFailure:
            {
                const HRESULT reason = geometryFailure();
                poisonUncertainSubmission();
                ++mTelemetry.rejectedPoisonedTickCount;
                return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, reason);
            }
            case NativeContinuousGeometryCheck::Closing:
                ++mTelemetry.rejectedIncompleteFrameCount;
                return finish(NativeContinuousTickCheck::IncompleteFrameRejected, E_ABORT);
            default:
                ++mGeometryTelemetry.invalidRequestFrames;
                ++mTelemetry.rejectedIncompleteFrameCount;
                return finish(NativeContinuousTickCheck::IncompleteFrameRejected, E_INVALIDARG);
            }
        };

        // 5. Select an available FrameSlot (non-blocking poll first, then optional bounded
        // wait on the oldest non-leased slot N-3 while N-2 and N-1 remain in flight)
        std::uint32_t chosenSlotIdx = kMaxInFlightFrames;
        for (std::uint32_t attempt = 0; attempt < kMaxInFlightFrames; ++attempt)
        {
            const std::uint32_t candidate = (mNextSlotCursor + attempt) % kMaxInFlightFrames;
            if (mSlots[candidate] && !mSlots[candidate]->occupied)
            {
                chosenSlotIdx = candidate;
                break;
            }
        }
        if (chosenSlotIdx >= kMaxInFlightFrames &&
            mBudget.allowBoundedOldestSlotWait &&
            mBudget.slotRetirementBoundedWaitMs > 0u &&
            mBudget.slotRetirementBoundedWaitMs != INFINITE)
        {
            std::uint32_t oldestNonLeasedIdx = kMaxInFlightFrames;
            std::uint64_t oldestGlobalFence = ~std::uint64_t{0};
            for (std::uint32_t i = 0; i < kMaxInFlightFrames; ++i)
            {
                if (mSlots[i] && mSlots[i]->occupied && !mSlots[i]->consumerLeaseActive &&
                    mSlots[i]->globalFenceValue < oldestGlobalFence)
                {
                    oldestGlobalFence = mSlots[i]->globalFenceValue;
                    oldestNonLeasedIdx = i;
                }
            }
            if (oldestNonLeasedIdx < kMaxInFlightFrames)
            {
                (void)mSlots[oldestNonLeasedIdx]->submission.waitRetired(
                    mSlots[oldestNonLeasedIdx]->submissionFenceValue,
                    mBudget.slotRetirementBoundedWaitMs);
                retireCompletedSlotsNonBlocking();
                for (std::uint32_t attempt = 0; attempt < kMaxInFlightFrames; ++attempt)
                {
                    const std::uint32_t candidate = (mNextSlotCursor + attempt) % kMaxInFlightFrames;
                    if (mSlots[candidate] && !mSlots[candidate]->occupied)
                    {
                        chosenSlotIdx = candidate;
                        break;
                    }
                }
            }
        }
        if (chosenSlotIdx >= kMaxInFlightFrames)
        {
            ++mTelemetry.backpressureSlotBusyCount;
            return finish(NativeContinuousTickCheck::BackpressureSlotBusy, DXGI_ERROR_WAS_STILL_DRAWING);
        }

        auto& slot = *mSlots[chosenSlotIdx];
        const bool isSteadyStateTick = (mTelemetry.acceptedTicks >= kMaxInFlightFrames);
        if (!slot.geometryLeases.empty())
        {
            // A free slot never carries leases; leftovers mean an earlier uncertain outcome.
            poisonUncertainSubmission();
            ++mTelemetry.rejectedPoisonedTickCount;
            return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, E_UNEXPECTED);
        }

        // Save pre-tick world & cache state so any failure before slot.submission.submit(...)
        // rolls back 100% atomically without losing queued jobs or leaking arena/cache state.
        bool hasPendingTexJob = false;
        bool hasPendingBufJob = false;
        bool hasPendingRigJob = false;
        bool hasPendingDynJob = false;
        for (const auto& j : mPendingStreamingJobs)
        {
            switch (j.kind)
            {
            case NativeStreamingUpdateKind::TextureAsset: hasPendingTexJob = true; break;
            case NativeStreamingUpdateKind::VertexBufferAsset: hasPendingBufJob = true; break;
            case NativeStreamingUpdateKind::AvatarRiggingPalette: hasPendingRigJob = true; break;
            case NativeStreamingUpdateKind::DynamicMaterialOrWater: hasPendingDynJob = true; break;
            }
        }
        const auto savedPendingJobs = mPendingStreamingJobs;
        const auto savedDeferredAux = mDeferredAuxiliaryPasses;
        std::vector<SkyTextureSnapshot> savedWorldTextures;
        if (hasPendingTexJob) savedWorldTextures = mWorldTextures;
        std::vector<NativeVertexBufferContract> savedWorldBuffers;
        if (hasPendingBufJob) savedWorldBuffers = mWorldBuffers;
        const auto savedDemandedGeometry = mDemandedGeometryBuffers;
        std::vector<ActiveRiggingState> savedActiveRigging;
        if (hasPendingRigJob) savedActiveRigging = mActiveRigging;
        std::vector<ActiveDynamicEnvState> savedActiveDynamicEnv;
        if (hasPendingDynJob) savedActiveDynamicEnv = mActiveDynamicEnv;
        const auto savedPublishedAux = mPublishedAuxRevisions;
        const auto savedTelemetry = mTelemetry;
        const auto savedTemporalHistory = mBackend->temporalHistory();
        const std::uint64_t savedNextGlobalFence = mNextGlobalFenceValue;
        auto assetCheckpoint = mAssetCache->saveCheckpoint();

        const auto rollbackUnsubmittedTick = [&](std::uint64_t unsubmittedGlobalFence) {
            // Every caller is before ExecuteCommandLists: geometry leases are provably unused.
            // External COPY work is NOT rolled back; only the CPU tick state below is.
            const bool geometryCancelled =
                slot.geometryLeases.empty() || cancelUnsubmittedGeometryLeases(slot);
            if (unsubmittedGlobalFence != 0)
                (void)mResourceArena->discardUnsubmittedFence(unsubmittedGlobalFence);
            mAssetCache->restoreCheckpoint(std::move(assetCheckpoint));
            mBackend->temporalHistory() = savedTemporalHistory;
            mPendingStreamingJobs = savedPendingJobs;
            mDeferredAuxiliaryPasses = savedDeferredAux;
            if (hasPendingTexJob) mWorldTextures = savedWorldTextures;
            if (hasPendingBufJob) mWorldBuffers = savedWorldBuffers;
            mDemandedGeometryBuffers = savedDemandedGeometry;
            if (hasPendingRigJob) mActiveRigging = savedActiveRigging;
            if (hasPendingDynJob) mActiveDynamicEnv = savedActiveDynamicEnv;
            mPublishedAuxRevisions = savedPublishedAux;
            mTelemetry = savedTelemetry;
            mNextGlobalFenceValue = savedNextGlobalFence;
            slot.passHandles = {};
            outReceipt.scheduledStreamingJobs = 0;
            outReceipt.deferredStreamingJobs = 0;
            outReceipt.scheduledUploadBytes = 0;
            outReceipt.scheduledAuxiliaryPasses = 0;
            outReceipt.deferredAuxiliaryPasses = 0;
            outReceipt.appliedJobPriorities.clear();
            outReceipt.executedAuxiliaryProfiles.clear();
            outReceipt.auxiliaryReceipts.clear();
            outReceipt.mainSceneReceipt = {};
            if (!geometryCancelled)
                poisonUncertainSubmission();
        };

        // 6. Schedule prioritized streaming updates within per-tick upload budgets
        schedulePendingUpdatesForTick(outReceipt);

        // 6b. DEFAULT/COPY geometry: stage world buffers, charge this frame's COPY
        // quota once, pump and refresh published revisions.
        if (copyGeometry)
        {
            // Buffers this tick may draw: main, incoming and previously deferred aux packets,
            // plus any buffers explicitly demanded for background LOD/revision staging.
            std::vector<Id> demandedSorted = mDemandedGeometryBuffers;
            std::sort(demandedSorted.begin(), demandedSorted.end());
            demandedSorted.erase(std::unique(demandedSorted.begin(), demandedSorted.end()), demandedSorted.end());

            std::vector<Id> referenced = demandedSorted;
            const auto collect = [&](const NativeSceneProfilePacket& p) {
                for (const auto& draw : p.basePacket.sceneDraws) referenced.push_back(draw.vertexBufferId);
            };
            collect(mainScenePass);
            for (const auto& req : auxiliaryPassRequests) collect(req.packet);
            for (const auto& req : mDeferredAuxiliaryPasses) collect(req.packet);
            std::sort(referenced.begin(), referenced.end());
            referenced.erase(std::unique(referenced.begin(), referenced.end()), referenced.end());

            const HRESULT syncHr = syncCopyGeometry(
                static_cast<std::uint32_t>(frameId.number), frameId.number, referenced, demandedSorted);
            if (FAILED(syncHr))
            {
                rollbackUnsubmittedTick(0);
                poisonUncertainSubmission();
                ++mTelemetry.rejectedPoisonedTickCount;
                outReceipt.geometryCheck = NativeContinuousGeometryCheck::CacheFailure;
                return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, syncHr);
            }
            mDemandedGeometryBuffers.clear();
        }
        NativeFrontendBackendExecutor::PreparedSceneGeometrySet preparedGeometry;
        const NativeFrontendBackendExecutor::PreparedSceneGeometrySet* preparedGeometryForRecord =
            copyGeometry ? &preparedGeometry : nullptr;

        // 7. Merge & prioritize auxiliary pass requests against maxAuxiliaryPassesPerTick
        for (const auto& req : auxiliaryPassRequests)
        {
            bool replaced = false;
            for (auto& existing : mDeferredAuxiliaryPasses)
            {
                if (existing.publishedAssetId != 0 &&
                    existing.publishedAssetId == req.publishedAssetId)
                {
                    if (req.contentRevision == 0 || req.contentRevision >= existing.contentRevision)
                        existing = req;
                    replaced = true;
                    break;
                }
            }
            if (!replaced)
                mDeferredAuxiliaryPasses.push_back(req);
        }

        std::sort(
            mDeferredAuxiliaryPasses.begin(),
            mDeferredAuxiliaryPasses.end(),
            [](const NativeContinuousAuxiliaryPassRequest& a,
               const NativeContinuousAuxiliaryPassRequest& b) noexcept
            {
                return static_cast<unsigned>(a.priority) < static_cast<unsigned>(b.priority);
            });

        std::vector<NativeContinuousAuxiliaryPassRequest> scheduledAux;
        std::vector<NativeContinuousAuxiliaryPassRequest> nextDeferredAux;
        for (auto& auxReq : mDeferredAuxiliaryPasses)
        {
            if (mActivityState == NativeContinuousActivityState::BackgroundThrottled &&
                (auxReq.priority == NativeContinuousUpdatePriority::ImpostorAtlas ||
                 auxReq.priority == NativeContinuousUpdatePriority::StreamingCosmetic))
            {
                if (nextDeferredAux.size() < mBudget.maxPendingUpdateQueueDepth)
                    nextDeferredAux.push_back(std::move(auxReq));
                ++outReceipt.deferredAuxiliaryPasses;
                ++mTelemetry.budgetDeferredAuxiliaryPasses;
                continue;
            }
            if (scheduledAux.size() < mBudget.maxAuxiliaryPassesPerTick)
            {
                scheduledAux.push_back(std::move(auxReq));
            }
            else
            {
                if (nextDeferredAux.size() < mBudget.maxPendingUpdateQueueDepth)
                    nextDeferredAux.push_back(std::move(auxReq));
                ++outReceipt.deferredAuxiliaryPasses;
                ++mTelemetry.budgetDeferredAuxiliaryPasses;
            }
        }
        mDeferredAuxiliaryPasses = std::move(nextDeferredAux);

        // 8. Ensure persistent per-slot render target surfaces for scheduled aux passes & MainScene
        for (const auto& auxReq : scheduledAux)
        {
            SlotTargetSurface* auxSurf = nullptr;
            HRESULT hr = ensureSlotSurface(
                slot,
                auxReq.packet.basePacket.sceneTarget.extent.width,
                auxReq.packet.basePacket.sceneTarget.extent.height,
                auxSurf,
                isSteadyStateTick);
            if (FAILED(hr) || !auxSurf)
            {
                rollbackUnsubmittedTick(0);
                ++mTelemetry.backpressureResourceBusyCount;
                return finish(NativeContinuousTickCheck::BackpressureResourceBusy, hr);
            }
        }

        SlotTargetSurface* mainSurf = nullptr;
        HRESULT hr = ensureSlotSurface(
            slot,
            mainScenePass.basePacket.sceneTarget.extent.width,
            mainScenePass.basePacket.sceneTarget.extent.height,
            mainSurf,
            isSteadyStateTick);
        if (FAILED(hr) || !mainSurf)
        {
            rollbackUnsubmittedTick(0);
            ++mTelemetry.backpressureResourceBusyCount;
            return finish(NativeContinuousTickCheck::BackpressureResourceBusy, hr);
        }

        // 9. Reset slot command allocator and command list (safe because slot.occupied == false
        // and its previous Submission::retired() fence has completed).
        hr = slot.cmdAlloc->Reset();
        if (FAILED(hr))
        {
            rollbackUnsubmittedTick(0);
            poisonUncertainSubmission();
            return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, hr);
        }
        hr = slot.cmdList->Reset(slot.cmdAlloc.Get(), nullptr);
        if (FAILED(hr))
        {
            rollbackUnsubmittedTick(0);
            poisonUncertainSubmission();
            return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, hr);
        }

        const std::uint64_t globalFence = mNextGlobalFenceValue++;
        const std::uint64_t slotSubFence = slot.submission.lastSubmitted() + 1ull;
        slot.passHandles = {};
        slot.geometrySealedValue = 0;

        // 10. Record scheduled auxiliary camera passes onto slot.cmdList with GPU-direct publication
        outReceipt.auxiliaryReceipts.reserve(scheduledAux.size());
        for (auto& auxReq : scheduledAux)
        {
            NativeSceneProfilePacket wiredAux = auxReq.packet;
            wiredAux.basePacket.frame = frameId;
            wiredAux.basePacket.camera.frame = frameId.number;
            if (auxReq.publishedAssetId != 0)
                wiredAux.publishedOutputAssetId = auxReq.publishedAssetId;
            wiredAux.publishedOutputRevision =
                auxReq.contentRevision != 0 ? auxReq.contentRevision : frameId.number;
            bindLatestWorldStateToScenePacket(wiredAux);
            if (copyGeometry)
            {
                const auto geometryCheck =
                    prepareCopyGeometryForPacket(slot, auxReq.packet, wiredAux, preparedGeometry, frameId.number);
                if (geometryCheck != NativeContinuousGeometryCheck::Ready)
                {
                    slot.cmdList->Close();
                    rollbackUnsubmittedTick(globalFence);
                    return rejectCopyGeometry(geometryCheck);
                }
            }

            SlotTargetSurface* auxSurf = findSlotSurface(
                slot,
                wiredAux.basePacket.sceneTarget.extent.width,
                wiredAux.basePacket.sceneTarget.extent.height);

            NativeFrontendBackendExecutor::ExternalSceneProfileTargetView auxView{};
            auxView.colorTarget = auxSurf->colorTarget.Get();
            auxView.depthTarget = auxSurf->depthTarget.Get();
            auxView.postSourceTex = auxSurf->postSourceTex.Get();
            auxView.rtvHandle = auxSurf->rtvHeap->GetCPUDescriptorHandleForHeapStart();
            auxView.dsvHandle = auxSurf->dsvHeap->GetCPUDescriptorHandleForHeapStart();
            auxView.width = auxSurf->width;
            auxView.height = auxSurf->height;

            NativeSceneProfileReceipt auxReceipt{};
            NativeFrontendBackendCheck backendCheck = NativeFrontendBackendCheck::Ready;
            hr = mBackend->recordSceneProfileToCommandList(
                slot.cmdList.Get(),
                auxView,
                globalFence,
                wiredAux,
                mWorldTextures,
                mWorldBuffers,
                *mAssetCache,
                *mResourceArena,
                psoCache(),
                glTracker,
                auxReceipt,
                &slot.passHandles,
                &backendCheck,
                preparedGeometryForRecord);
            if (FAILED(hr))
            {
                slot.cmdList->Close();
                rollbackUnsubmittedTick(globalFence);
                if (backendCheck == NativeFrontendBackendCheck::ArenaExhausted ||
                    backendCheck == NativeFrontendBackendCheck::AssetCacheFailure)
                {
                    ++mTelemetry.backpressureResourceBusyCount;
                    return finish(
                        NativeContinuousTickCheck::BackpressureResourceBusy,
                        DXGI_ERROR_WAS_STILL_DRAWING);
                }
                ++mTelemetry.rejectedIncompleteFrameCount;
                return finish(NativeContinuousTickCheck::IncompleteFrameRejected, hr);
            }

            if (wiredAux.publishedOutputAssetId != 0 && auxReceipt.gpuDirectPublished)
            {
                recordPublishedAuxRevision(
                    wiredAux.profileKind,
                    wiredAux.publishedOutputAssetId,
                    wiredAux.publishedOutputRevision);
                ++mTelemetry.gpuDirectAuxiliaryPublications;
            }

            if (isSteadyStateTick)
            {
                mTelemetry.steadyStatePsoMisses += auxReceipt.frameReceipt.psoCacheMissesDelta;
                mTelemetry.steadyStateShaderMisses += auxReceipt.frameReceipt.shaderMissesDelta;
            }
            mTelemetry.glUnexpectedViolations += auxReceipt.frameReceipt.glUnexpectedViolations;

            ++outReceipt.scheduledAuxiliaryPasses;
            ++mTelemetry.executedAuxiliaryPasses;
            outReceipt.executedAuxiliaryProfiles.push_back(wiredAux.profileKind);
            outReceipt.auxiliaryReceipts.push_back(std::move(auxReceipt));
        }

        // 11. Record MainScene onto slot.cmdList consuming latest world state & GPU-published aux assets
        NativeSceneProfilePacket wiredMain = mainScenePass;
        bindLatestWorldStateToScenePacket(wiredMain);
        if (copyGeometry)
        {
            const auto geometryCheck =
                prepareCopyGeometryForPacket(slot, mainScenePass, wiredMain, preparedGeometry, frameId.number);
            if (geometryCheck != NativeContinuousGeometryCheck::Ready)
            {
                slot.cmdList->Close();
                rollbackUnsubmittedTick(globalFence);
                return rejectCopyGeometry(geometryCheck);
            }
        }

        NativeFrontendBackendExecutor::ExternalSceneProfileTargetView mainView{};
        mainView.colorTarget = mainSurf->colorTarget.Get();
        mainView.depthTarget = mainSurf->depthTarget.Get();
        mainView.postSourceTex = mainSurf->postSourceTex.Get();
        mainView.rtvHandle = mainSurf->rtvHeap->GetCPUDescriptorHandleForHeapStart();
        mainView.dsvHandle = mainSurf->dsvHeap->GetCPUDescriptorHandleForHeapStart();
        mainView.width = mainSurf->width;
        mainView.height = mainSurf->height;

        NativeFrontendBackendCheck mainCheck = NativeFrontendBackendCheck::Ready;
        hr = mBackend->recordSceneProfileToCommandList(
            slot.cmdList.Get(),
            mainView,
            globalFence,
            wiredMain,
            mWorldTextures,
            mWorldBuffers,
            *mAssetCache,
            *mResourceArena,
            psoCache(),
            glTracker,
            outReceipt.mainSceneReceipt,
            &slot.passHandles,
            &mainCheck,
            preparedGeometryForRecord);
        if (FAILED(hr))
        {
            slot.cmdList->Close();
            rollbackUnsubmittedTick(globalFence);
            if (mainCheck == NativeFrontendBackendCheck::ArenaExhausted ||
                mainCheck == NativeFrontendBackendCheck::AssetCacheFailure)
            {
                ++mTelemetry.backpressureResourceBusyCount;
                return finish(
                    NativeContinuousTickCheck::BackpressureResourceBusy,
                    DXGI_ERROR_WAS_STILL_DRAWING);
            }
            ++mTelemetry.rejectedIncompleteFrameCount;
            return finish(NativeContinuousTickCheck::IncompleteFrameRejected, hr);
        }

        // 12. Only in DiagnosticValidationReadback mode, record CopyTextureRegion into slot.readbackBuffer.
        // In NormalProduction mode, NEVER copy to readbackBuffer and NEVER block CPU.
        slot.hasRecordedReadbackCopy = false;
        if (mPacingMode == NativeContinuousPacingMode::DiagnosticValidationReadback)
        {
            D3D12_RESOURCE_BARRIER toCopy{};
            toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopy.Transition.pResource = mainSurf->colorTarget.Get();
            toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            slot.cmdList->ResourceBarrier(1, &toCopy);

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = mainSurf->colorTarget.Get();
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            srcLoc.SubresourceIndex = 0;

            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = mainSurf->readbackBuffer.Get();
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dstLoc.PlacedFootprint.Offset = 0;
            dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            dstLoc.PlacedFootprint.Footprint.Width = mainSurf->width;
            dstLoc.PlacedFootprint.Footprint.Height = mainSurf->height;
            dstLoc.PlacedFootprint.Footprint.Depth = 1;
            dstLoc.PlacedFootprint.Footprint.RowPitch = mainSurf->readbackRowPitch;
            slot.cmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

            D3D12_RESOURCE_BARRIER toRt = toCopy;
            toRt.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            toRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            slot.cmdList->ResourceBarrier(1, &toRt);

            slot.hasRecordedReadbackCopy = true;
        }

        hr = slot.cmdList->Close();
        if (FAILED(hr))
        {
            rollbackUnsubmittedTick(globalFence);
            poisonUncertainSubmission();
            return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, hr);
        }

        // 13. Submit slot.cmdList via Submission (signals mReady; if no external consumer lease,
        // immediately signals mRetired via finishConsumers without blocking CPU).
        // On any failure the outcome is uncertain: geometry leases are neither
        // cancelled nor sealed, and the whole owner chain is retained (poisoned).
#if defined(FIREDODO_CONTINUOUS_GEOMETRY_TEST_HOOKS)
        if (mSimulateUncertainSubmitForTesting)
        {
            mSimulateUncertainSubmitForTesting = false;
            hr = E_FAIL;
        }
        else
#endif
        hr = slot.submission.submit(slot.cmdList.Get(), slotSubFence);
        if (FAILED(hr) || slot.submission.poisoned())
        {
            poisonUncertainSubmission();
            ++mTelemetry.rejectedPoisonedTickCount;
            return finish(
                NativeContinuousTickCheck::PoisonedUncertainSubmission,
                FAILED(hr) ? hr : DXGI_ERROR_DEVICE_REMOVED);
        }

        // 13b. Seal DEFAULT/COPY geometry leases strictly after the actual Execute
        // on this DIRECT queue (each seal signals the dedicated consumer fence).
        if (!slot.geometryLeases.empty())
        {
            const auto leaseCount = static_cast<std::uint32_t>(slot.geometryLeases.size());
            hr = sealSubmittedGeometryLeases(slot);
            if (FAILED(hr))
            {
                poisonUncertainSubmission();
                ++mTelemetry.rejectedPoisonedTickCount;
                outReceipt.geometryCheck = NativeContinuousGeometryCheck::CacheFailure;
                return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, hr);
            }
            outReceipt.geometryLeases = leaseCount;
            outReceipt.geometrySealedConsumerValue = slot.geometrySealedValue;
        }
        if (copyGeometry)
            outReceipt.geometryCheck = NativeContinuousGeometryCheck::Ready;

        const bool wasSlotReused = (slot.submissionCount > 0);
        ++slot.submissionCount;
        if (wasSlotReused)
            ++mTelemetry.slotReuseCount;
        ++mTelemetry.perSlotSubmissions[chosenSlotIdx];

        slot.occupied = true;
        slot.frameNumber = frameId.number;
        slot.submissionFenceValue = slotSubFence;
        slot.globalFenceValue = globalFence;
        slot.mainWidth = mainSurf->width;
        slot.mainHeight = mainSurf->height;
        slot.clearColor = wiredMain.basePacket.sceneClearColor;
        slot.uiScissorRects.clear();
        for (const auto& ui : wiredMain.basePacket.uiDraws)
        {
            if (ui.renderState.scissorEnable)
                slot.uiScissorRects.push_back(ui.renderState.scissorRect);
        }

        if (outConsumerLease)
        {
            const std::uint64_t leaseId = mNextConsumerLeaseId++;
            const std::uint64_t holdFence = (1ull << 60) + leaseId;
            slot.consumerLeaseActive = true;
            slot.activeConsumerLeaseId = leaseId;
            slot.holdFenceValue = holdFence;

            for (Id texId : slot.passHandles.referencedTextureIds)
            {
                (void)mAssetCache->extendConsumerFence(texId, holdFence);
            }
            for (Id bufId : slot.passHandles.referencedBufferIds)
            {
                (void)mAssetCache->extendConsumerFence(bufId, holdFence);
            }
            for (std::uint64_t arenaLease : slot.passHandles.arenaLeaseIds)
            {
                (void)mResourceArena->extendConsumerFence(arenaLease, holdFence);
            }

            outConsumerLease->leaseId = leaseId;
            outConsumerLease->slotIndex = chosenSlotIdx;
            outConsumerLease->frameNumber = frameId.number;
            outConsumerLease->submissionFenceValue = slotSubFence;
            outConsumerLease->globalFenceValue = globalFence;
            outConsumerLease->holdFenceValue = holdFence;
            outConsumerLease->colorTarget = mainSurf->colorTarget.Get();
            outConsumerLease->active = true;
            ++mTelemetry.consumerLeasesAcquired;
        }
        else
        {
            slot.consumerLeaseActive = false;
            slot.activeConsumerLeaseId = 0;
            slot.holdFenceValue = 0;
            hr = slot.submission.finishConsumers(slotSubFence);
            if (FAILED(hr) || slot.submission.poisoned())
            {
                poisonUncertainSubmission();
                ++mTelemetry.rejectedPoisonedTickCount;
                return finish(
                    NativeContinuousTickCheck::PoisonedUncertainSubmission,
                    FAILED(hr) ? hr : DXGI_ERROR_DEVICE_REMOVED);
            }
        }

        mNextSlotCursor = (chosenSlotIdx + 1u) % kMaxInFlightFrames;
        ++mTelemetry.acceptedTicks;
        mTelemetry.lastAcceptedFrameNumber = frameId.number;
        mTelemetry.lastSubmittedGlobalFence = std::max(
            mTelemetry.lastSubmittedGlobalFence, globalFence);
        mTelemetry.glUnexpectedViolations += outReceipt.mainSceneReceipt.frameReceipt.glUnexpectedViolations;

        if (isSteadyStateTick)
        {
            mTelemetry.steadyStatePsoMisses += outReceipt.mainSceneReceipt.frameReceipt.psoCacheMissesDelta;
            mTelemetry.steadyStateShaderMisses += outReceipt.mainSceneReceipt.frameReceipt.shaderMissesDelta;
        }

        outReceipt.frameNumber = frameId.number;
        outReceipt.slotIndex = chosenSlotIdx;
        outReceipt.slotSubmissionFenceValue = slotSubFence;
        outReceipt.globalFenceValue = globalFence;
        outReceipt.slotWasReused = wasSlotReused;

        if (mPacingMode == NativeContinuousPacingMode::DiagnosticValidationReadback)
        {
            ++mTelemetry.diagnosticReadbackTicks;
            hr = diagnosticCaptureSlotColorTarget(
                chosenSlotIdx,
                outReceipt.mainSceneReceipt.frameReceipt.rgba8Readback,
                &outReceipt.mainSceneReceipt.meanLuma,
                &outReceipt.mainSceneReceipt.edgeVariance,
                &outReceipt.mainSceneReceipt.centerPixelRgba,
                &outReceipt.mainSceneReceipt.frameReceipt.nonBackgroundScenePixelCount,
                &outReceipt.mainSceneReceipt.frameReceipt.uiOverlayPixelCount);
            if (FAILED(hr))
            {
                return finish(NativeContinuousTickCheck::PoisonedUncertainSubmission, hr);
            }
            outReceipt.normalTickPerformedReadback = true;
            outReceipt.normalTickPerformedBlockingDrain = true;
        }
        else
        {
            ++mTelemetry.normalProductionTicks;
            outReceipt.normalTickPerformedReadback = false;
            outReceipt.normalTickPerformedBlockingDrain = false;
            // Poll non-blocking retirement in case earlier slots finished during submission
            retireCompletedSlotsNonBlocking();
        }

        outReceipt.completedGlobalFenceValue = mTelemetry.completedGlobalFence;
        return finish(NativeContinuousTickCheck::Ready, S_OK);
    }

    // Explicit diagnostic checkpoint readback of a slot's colorTarget outside normal tick pacing.
    // Used by verification tests to inspect rendered pixels after a burst of NormalProduction ticks.
    HRESULT diagnosticCaptureSlotColorTarget(
        std::uint32_t slotIndex,
        std::vector<std::uint8_t>& outRgba8,
        double* outMeanLuma = nullptr,
        double* outEdgeVariance = nullptr,
        std::array<std::uint8_t, 4>* outCenterRgba = nullptr,
        std::uint32_t* outNonBgScenePixels = nullptr,
        std::uint32_t* outUiPixels = nullptr,
        DWORD boundedTimeoutMs = 4000u)
    {
        outRgba8.clear();
        if (!mDevice || mPoisoned || slotIndex >= kMaxInFlightFrames ||
            boundedTimeoutMs == 0 || boundedTimeoutMs == INFINITE || !mSlots[slotIndex])
        {
            return E_INVALIDARG;
        }

        auto& slot = *mSlots[slotIndex];
        if (slot.submissionCount == 0 || slot.mainWidth == 0 || slot.mainHeight == 0)
            return E_UNEXPECTED;

        SlotTargetSurface* surf = findSlotSurface(slot, slot.mainWidth, slot.mainHeight);
        if (!surf || !surf->colorTarget || !surf->readbackBuffer)
            return E_UNEXPECTED;

        HRESULT hr = S_OK;
        if (slot.hasRecordedReadbackCopy && slot.consumerLeaseActive)
        {
            hr = slot.submission.waitReady(slot.submissionFenceValue, boundedTimeoutMs);
            if (slot.submission.poisoned())
                poisonUncertainSubmission();
            if (FAILED(hr)) return hr;
        }
        else
        {
            if (slot.consumerLeaseActive)
                return DXGI_ERROR_WAS_STILL_DRAWING;

            hr = slot.submission.waitRetired(slot.submissionFenceValue, boundedTimeoutMs);
            if (slot.submission.poisoned())
                poisonUncertainSubmission();
            if (FAILED(hr)) return hr;
            retireCompletedSlotsNonBlocking();
        }

        if (!slot.hasRecordedReadbackCopy)
        {
            hr = slot.cmdAlloc->Reset();
            if (FAILED(hr)) return hr;
            hr = slot.cmdList->Reset(slot.cmdAlloc.Get(), nullptr);
            if (FAILED(hr)) return hr;

            D3D12_RESOURCE_BARRIER toCopy{};
            toCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopy.Transition.pResource = surf->colorTarget.Get();
            toCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            slot.cmdList->ResourceBarrier(1, &toCopy);

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = surf->colorTarget.Get();
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            srcLoc.SubresourceIndex = 0;

            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = surf->readbackBuffer.Get();
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dstLoc.PlacedFootprint.Offset = 0;
            dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            dstLoc.PlacedFootprint.Footprint.Width = surf->width;
            dstLoc.PlacedFootprint.Footprint.Height = surf->height;
            dstLoc.PlacedFootprint.Footprint.Depth = 1;
            dstLoc.PlacedFootprint.Footprint.RowPitch = surf->readbackRowPitch;
            slot.cmdList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

            D3D12_RESOURCE_BARRIER toRt = toCopy;
            toRt.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            toRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            slot.cmdList->ResourceBarrier(1, &toRt);

            hr = slot.cmdList->Close();
            if (FAILED(hr)) return hr;

            const std::uint64_t diagFence = slot.submission.lastSubmitted() + 1ull;
            hr = slot.submission.submit(slot.cmdList.Get(), diagFence);
            if (FAILED(hr) || slot.submission.poisoned())
            {
                poisonUncertainSubmission();
                return FAILED(hr) ? hr : DXGI_ERROR_DEVICE_REMOVED;
            }
            hr = slot.submission.finishConsumers(diagFence);
            if (FAILED(hr) || slot.submission.poisoned())
            {
                poisonUncertainSubmission();
                return FAILED(hr) ? hr : DXGI_ERROR_DEVICE_REMOVED;
            }
            slot.submissionFenceValue = diagFence;

            hr = slot.submission.waitRetired(diagFence, boundedTimeoutMs);
            if (slot.submission.poisoned())
                poisonUncertainSubmission();
            if (FAILED(hr)) return hr;
            slot.hasRecordedReadbackCopy = true;
        }

        const std::uint32_t width = surf->width;
        const std::uint32_t height = surf->height;
        const UINT64 rbTotalBytes = static_cast<UINT64>(surf->readbackRowPitch) * height;
        void* mapped = nullptr;
        const D3D12_RANGE readRange{0, static_cast<SIZE_T>(rbTotalBytes)};
        hr = surf->readbackBuffer->Map(0, &readRange, &mapped);
        if (FAILED(hr) || !mapped)
            return FAILED(hr) ? hr : E_FAIL;

        outRgba8.resize(static_cast<std::size_t>(width) * height * 4u);
        const auto* srcBytes = static_cast<const std::uint8_t*>(mapped);
        for (std::uint32_t y = 0; y < height; ++y)
        {
            std::memcpy(
                outRgba8.data() + static_cast<std::size_t>(y) * width * 4u,
                srcBytes + static_cast<std::size_t>(y) * surf->readbackRowPitch,
                static_cast<std::size_t>(width) * 4u);
        }
        const D3D12_RANGE emptyRange{0, 0};
        surf->readbackBuffer->Unmap(0, &emptyRange);

        ++mTelemetry.diagnosticCheckpointReadbacks;

        const std::uint8_t bgR = static_cast<std::uint8_t>(
            std::clamp(slot.clearColor[0] * 255.0f + 0.5f, 0.0f, 255.0f));
        const std::uint8_t bgG = static_cast<std::uint8_t>(
            std::clamp(slot.clearColor[1] * 255.0f + 0.5f, 0.0f, 255.0f));
        const std::uint8_t bgB = static_cast<std::uint8_t>(
            std::clamp(slot.clearColor[2] * 255.0f + 0.5f, 0.0f, 255.0f));

        double totalLuma = 0.0;
        double totalEdgeDiff = 0.0;
        std::uint64_t edgePairs = 0;
        std::uint32_t nonBgScenePixels = 0;
        std::uint32_t uiPixels = 0;

        for (std::uint32_t y = 0; y < height; ++y)
        {
            for (std::uint32_t x = 0; x < width; ++x)
            {
                const std::size_t idx = (static_cast<std::size_t>(y) * width + x) * 4u;
                const std::uint8_t r = outRgba8[idx + 0];
                const std::uint8_t g = outRgba8[idx + 1];
                const std::uint8_t b = outRgba8[idx + 2];

                const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
                totalLuma += luma;

                if (x + 1 < width)
                {
                    const std::size_t rightIdx = idx + 4u;
                    const double rLuma =
                        0.2126 * outRgba8[rightIdx + 0] +
                        0.7152 * outRgba8[rightIdx + 1] +
                        0.0722 * outRgba8[rightIdx + 2];
                    totalEdgeDiff += std::fabs(luma - rLuma);
                    ++edgePairs;
                }
                if (y + 1 < height)
                {
                    const std::size_t downIdx = idx + static_cast<std::size_t>(width) * 4u;
                    const double dLuma =
                        0.2126 * outRgba8[downIdx + 0] +
                        0.7152 * outRgba8[downIdx + 1] +
                        0.0722 * outRgba8[downIdx + 2];
                    totalEdgeDiff += std::fabs(luma - dLuma);
                    ++edgePairs;
                }

                const bool differsFromBg =
                    (std::abs(static_cast<int>(r) - static_cast<int>(bgR)) > 3) ||
                    (std::abs(static_cast<int>(g) - static_cast<int>(bgG)) > 3) ||
                    (std::abs(static_cast<int>(b) - static_cast<int>(bgB)) > 3);
                if (!differsFromBg) continue;

                bool insideUiScissor = false;
                for (const auto& sc : slot.uiScissorRects)
                {
                    if (static_cast<int>(x) >= sc[0] && static_cast<int>(x) < sc[2] &&
                        static_cast<int>(y) >= sc[1] && static_cast<int>(y) < sc[3])
                    {
                        insideUiScissor = true;
                        break;
                    }
                }
                if (insideUiScissor)
                    ++uiPixels;
                else
                    ++nonBgScenePixels;
            }
        }

        if (outMeanLuma)
            *outMeanLuma = totalLuma / static_cast<double>(width * height);
        if (outEdgeVariance)
            *outEdgeVariance = edgePairs > 0 ? (totalEdgeDiff / static_cast<double>(edgePairs)) : 0.0;
        if (outCenterRgba)
        {
            const std::size_t cIdx = (static_cast<std::size_t>(height / 2u) * width + (width / 2u)) * 4u;
            *outCenterRgba = {
                outRgba8[cIdx + 0],
                outRgba8[cIdx + 1],
                outRgba8[cIdx + 2],
                outRgba8[cIdx + 3]};
        }
        if (outNonBgScenePixels)
            *outNonBgScenePixels = nonBgScenePixels;
        if (outUiPixels)
            *outUiPixels = uiPixels;

        return S_OK;
    }
};
}

#if !defined(FIREDODO_SKIP_CONTINUOUS_WORLD_STRESS_HEADERS)
#include "firedodo_native_temporal_motion.h"
#include "firedodo_native_stability_recovery_stress.h"
#endif
