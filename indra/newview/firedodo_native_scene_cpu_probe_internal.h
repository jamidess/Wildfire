// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_native_scene_cpu_probe_internal.h
 * @brief CPU timing probe shared by the cutover renderer and native probe helpers.
 */

#ifndef FIREDODO_NATIVE_SCENE_CPU_PROBE_INTERNAL_H
#define FIREDODO_NATIVE_SCENE_CPU_PROBE_INTERNAL_H

#include <cstddef>
#include <cstdint>
#include <utility>

namespace firedodo_d3d12_cutover
{
    enum class NativeSceneCpuPhase : std::uint8_t
    {
        Stage1,
        InitialSetup,
        TextureUpload,
        FrameSetup,
        VertexUpload,
        DynamicBufferMaintenance,
        DynamicVertexEnsure,
        DynamicIndexEnsure,
        UploadResourceCreate,
        UploadResourceMap,
        DynamicVertexCopy,
        DynamicIndexCopy,
        StaticArenaPrepare,
        StaticArenaRecord,
        GpuSkinPrepare,
        GpuSkinRecord,
        DrawPreparation,
        PacketPreparation,
        PreDrawSetup,
        SceneRecord,
        ParallelSceneRecord,
        SerialSceneRecord,
        SceneEpilogue,
        PoolAcquire,
        PoolCallerWork,
        PoolExit,
        GpuSkinDefaultCreate,
        GpuSkinResidencyPriority,
        SetupDebugAtlas,
        SetupTextureTracing,
        SetupLocalProbe,
        SetupMultiProbes,
        SetupFrameQueries,
        SetupUploadBookkeeping,
        SetupProbePump,
        SetupProbeAuthoredWait,
        SetupProbeCreate,
        SetupProbeTextureResolve,
        SetupProbeBegin,
        DxrCpu,
        DxrStage1Close,
        DxrAuxSubmit,
        DxrStage1Execute,
        DxrSceneCommit,
        DxrCallback,
        DxrEpilogueReset,
        DxrDispatch,
        DxrInputSetup,
        DxrSkinnedBlasPrepare,
        DxrStaticBlasPrepare,
        DxrSceneResources,
        DxrCommandListSetup,
        DxrAccelerationRecord,
        DxrBindlessPrepare,
        DxrRayRecord,
        DxrClose,
        DxrSubmit,
        DxrSignal,
        DxrLog,
        DxrAllocatorAcquire,
        DxrAllocatorFallback,
        DxrInstanceUpload,
        DxrWaitQueue,
        DxrWaitBootstrapBvh,
        DxrCommit,
        SetupProbeTickFaces,
        SetupProbeTickFilter,
        SetupProbeTickFencePoll,
        SetupProbeTickIdle,
        SetupProbeIrradianceQueued,
        SetupProbeRadianceQueued,
        ProbeFilterShaderLookup,
        ProbeFilterPipelineCreate,
        ProbeFilterPipelineReuse,
        ProbeFilterAllocation,
        ProbeSourceRootSignature,
        ProbeSourceShaderCompile,
        ProbeSourcePipeline,
        ProbeSourceResources,
        ProbeSourceBufferAllocate,
        ProbeSourceBufferUpload,
        ProbeSourceDescriptors,
        ProbeSourceDepthAllocate,
        ProbeGenerationBegin,
        ProbeProducerBootstrap,
        ProbeProducerRetire,
        ProbeProducerFencePoll,
        ProbeTargetAllocate,
        ProbeCommandSetup,
        ProbeCommandSubmit,
        ProbeProducerSignal,
        ProbeFilterJob,
        ProbeFilterRecord,
        ProbeFaceResources,
        ProbeFaceRecord,
        SetupProbePublished,
        ProbeFilterWorkingAllocate,
        ProbeFilterWorkingReuse,
        ProbeFilterRadianceAllocate,
        ProbeFilterIrradianceAllocate,
        ProbeSourceFaceTargetAllocate,
        ProbeSourceArrayAllocate,
        ProbeCommandContextCreate,
        ProbeCommandContextReuse,
        ProbeCommandContextRetire,
        ProbePublishPolicy,
        ProbePublishSourceTargetsRelease,
        ProbePublishSourceDrawRelease,
        // Round 39: the static arena's delta upload buffer, inside StaticArenaPrepare.
        StaticDeltaUploadCreate,
        Count
    };

    // Round 27: phase names for the slow-frame log ([D3D12RecordSlowPhases]), in enum order.
    inline constexpr const char* kNativeSceneCpuPhaseNames[] = {
        "Stage1", "InitialSetup", "TextureUpload", "FrameSetup", "VertexUpload", "DynamicBufferMaintenance",
        "DynamicVertexEnsure", "DynamicIndexEnsure", "UploadResourceCreate", "UploadResourceMap",
        "DynamicVertexCopy", "DynamicIndexCopy", "StaticArenaPrepare", "StaticArenaRecord", "GpuSkinPrepare",
        "GpuSkinRecord", "DrawPreparation", "PacketPreparation", "PreDrawSetup", "SceneRecord",
        "ParallelSceneRecord", "SerialSceneRecord", "SceneEpilogue", "PoolAcquire", "PoolCallerWork", "PoolExit",
        "GpuSkinDefaultCreate", "GpuSkinResidencyPriority", "SetupDebugAtlas", "SetupTextureTracing",
        "SetupLocalProbe", "SetupMultiProbes", "SetupFrameQueries", "SetupUploadBookkeeping", "SetupProbePump",
        "SetupProbeAuthoredWait", "SetupProbeCreate", "SetupProbeTextureResolve", "SetupProbeBegin", "DxrCpu",
        "DxrStage1Close", "DxrAuxSubmit", "DxrStage1Execute", "DxrSceneCommit", "DxrCallback", "DxrEpilogueReset",
        "DxrDispatch", "DxrInputSetup", "DxrSkinnedBlasPrepare", "DxrStaticBlasPrepare", "DxrSceneResources",
        "DxrCommandListSetup", "DxrAccelerationRecord", "DxrBindlessPrepare", "DxrRayRecord", "DxrClose",
        "DxrSubmit", "DxrSignal", "DxrLog", "DxrAllocatorAcquire", "DxrAllocatorFallback", "DxrInstanceUpload",
        "DxrWaitQueue", "DxrWaitBootstrapBvh", "DxrCommit", "SetupProbeTickFaces", "SetupProbeTickFilter",
        "SetupProbeTickFencePoll", "SetupProbeTickIdle", "SetupProbeIrradianceQueued", "SetupProbeRadianceQueued",
        "ProbeFilterShaderLookup", "ProbeFilterPipelineCreate", "ProbeFilterPipelineReuse", "ProbeFilterAllocation",
        "ProbeSourceRootSignature", "ProbeSourceShaderCompile", "ProbeSourcePipeline", "ProbeSourceResources",
        "ProbeSourceBufferAllocate", "ProbeSourceBufferUpload", "ProbeSourceDescriptors", "ProbeSourceDepthAllocate",
        "ProbeGenerationBegin", "ProbeProducerBootstrap", "ProbeProducerRetire", "ProbeProducerFencePoll",
        "ProbeTargetAllocate", "ProbeCommandSetup", "ProbeCommandSubmit", "ProbeProducerSignal", "ProbeFilterJob",
        "ProbeFilterRecord", "ProbeFaceResources", "ProbeFaceRecord", "SetupProbePublished",
        "ProbeFilterWorkingAllocate", "ProbeFilterWorkingReuse", "ProbeFilterRadianceAllocate",
        "ProbeFilterIrradianceAllocate", "ProbeSourceFaceTargetAllocate", "ProbeSourceArrayAllocate",
        "ProbeCommandContextCreate", "ProbeCommandContextReuse", "ProbeCommandContextRetire", "ProbePublishPolicy",
        "ProbePublishSourceTargetsRelease", "ProbePublishSourceDrawRelease", "StaticDeltaUploadCreate",
    };
    static_assert(sizeof(kNativeSceneCpuPhaseNames) / sizeof(kNativeSceneCpuPhaseNames[0]) ==
                      static_cast<std::size_t>(NativeSceneCpuPhase::Count),
                  "one name per NativeSceneCpuPhase");

    inline const char* nativeSceneCpuPhaseName(NativeSceneCpuPhase phase) noexcept
    {
        const auto idx = static_cast<std::size_t>(phase);
        return idx < static_cast<std::size_t>(NativeSceneCpuPhase::Count) ? kNativeSceneCpuPhaseNames[idx] : "?";
    }

    // Isolated fixtures install this on the scene recording thread. Callbacks
    // observe nested spans on that thread, including its waits on worker batches.
    struct NativeSceneCpuProbe
    {
        void (*phase)(void*, NativeSceneCpuPhase, bool begin) noexcept = nullptr;
        void* context = nullptr;
        bool suppressActiveRiggedArenaShrink = false;
        bool captureDxrCpu = false;
        bool bypassProbeFilterPipelineCache = false;
        bool bypassProbeFilterStorageReuse = false;
        bool bypassProbeSourceArray = false;
        bool bypassProbeCommandReuse = false;
    };

    inline thread_local const NativeSceneCpuProbe* tActiveNativeSceneCpuProbeForTest = nullptr;

    inline const NativeSceneCpuProbe* activeNativeSceneCpuProbeForTest() noexcept
    {
        return tActiveNativeSceneCpuProbeForTest;
    }

    // Share the current probe during synchronous DXR and reflection probe calls.
    class ActiveNativeSceneCpuProbeScope
    {
    public:
        explicit ActiveNativeSceneCpuProbeScope(const NativeSceneCpuProbe* probe) noexcept
            : mPrevious(probe ? std::exchange(tActiveNativeSceneCpuProbeForTest, probe) : nullptr),
              mInstalled(probe != nullptr)
        {
        }

        ActiveNativeSceneCpuProbeScope(const ActiveNativeSceneCpuProbeScope&) = delete;
        ActiveNativeSceneCpuProbeScope& operator=(const ActiveNativeSceneCpuProbeScope&) = delete;
        ~ActiveNativeSceneCpuProbeScope() noexcept
        {
            if (mInstalled) tActiveNativeSceneCpuProbeForTest = mPrevious;
        }

    private:
        const NativeSceneCpuProbe* mPrevious;
        bool mInstalled;
    };

    class NativeSceneCpuPhaseScope
    {
    public:
        NativeSceneCpuPhaseScope(const NativeSceneCpuProbe* probe, NativeSceneCpuPhase phase) noexcept
            : mProbe(probe && probe->phase ? probe : nullptr), mPhase(phase)
        {
            if (mProbe) mProbe->phase(mProbe->context, mPhase, true);
        }

        NativeSceneCpuPhaseScope(const NativeSceneCpuPhaseScope&) = delete;
        NativeSceneCpuPhaseScope& operator=(const NativeSceneCpuPhaseScope&) = delete;
        ~NativeSceneCpuPhaseScope() noexcept { finish(); }

        void finish() noexcept
        {
            if (mProbe)
            {
                mProbe->phase(mProbe->context, mPhase, false);
                mProbe = nullptr;
            }
        }

    private:
        const NativeSceneCpuProbe* mProbe;
        NativeSceneCpuPhase mPhase;
    };
}

#endif // FIREDODO_NATIVE_SCENE_CPU_PROBE_INTERNAL_H
