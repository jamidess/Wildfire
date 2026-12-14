// <FS:Firedodo>
// firedodo_render_bridge_internal.h
// Shared internal declarations, owner structures, and inline helpers across FiredodoRenderBridge translation units.
#pragma once

#include "llgl.h"
#include "llglviewport.h"
#include "llglcontextrevision.h"
#include "firedodo_render_bridge.h"
#include "llstartup.h"
#include "llagentcamera.h"
#include "firedodo_native_reflection_probe_viewer_capture.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_native_probe_source_budget_query.h"
#include "firedodo_native_probe_local_update.h"
#include "firedodo_native_probe_default_update.h"
#include "firedodo_native_probe_local_schedule.h"
#include "firedodo_native_probe_refresh.h"
#include "firedodo_native_probe_bootstrap.h"
#include "firedodo_native_probe_ordinary_resources.h"
#include "firedodo_native_frontend_backend.h"
#include "firedodo_gl_probe_uniform_buffer.h"
#include "firedodo_native_reflection_probe_source_water.h"
#include "firedodo_native_reflection_probe_viewer_scope.h"
#include "lldrawpool.h"
#include "firedodo_gbuffer_reference.h"
#include "firedodo_gbuffer_shaders.h"
#include "firedodo_gbuffer_pipeline.h"
#include "firedodo_bridge_testable.h"
#include "firedodo_dlss_motion.h"
#include "firedodo_dlss_viewer_config.h"
#include "firedodo_dlss_history_probe.h"
#include "firedodo_dlss_pixel_probe.h"
#include "firedodo_dlss_patch_match.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_native_targets.h"
#include "firedodo_native_grass_renderer.h"
#include "firedodo_native_retained_once_renderer.h"
#include "firedodo_native_copy_texture_cache.h"
#include "firedodo_native_world_object_registry.h"
#include "firedodo_native_continuous_world_bridge.h"
#include "firedodo_gl_world_cpu_sky_binding.h"
#include "llcubemap.h"
#include "llsky.h"
#include "llvosky.h"
#include "llviewershadermgr.h"
#include "firedodo_directional_shadow_capture.h"
#include "firedodo_native_display_policy.h"
#include "firedodo_native_exposure_capture.h"
#include <new>
#include <fstream>
#include "firedodo_adapter_identity.h"
#include "firedodo_ngx_retirement.h"
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
#include "firedodo_native_session.h"
#include "firedodo_ngx_dynamic_dispatch.h"
#include "firedodo_native_dlss_scene_resolve.h"
#include "firedodo_native_resolved_scene_queue.h"
#include "firedodo_native_present_consumer.h"
#endif
#include "firedodo_scene_performance.h"
#include "llfocusmgr.h"
#include "llnotificationsutil.h"

#include "llerror.h"
#include "llgl.h"
#include "llglheaders.h"
#include "firedodo_gl_viewport.h"
#include "firedodo_composite_bounds.h"
#include "firedodo_gl_composite_scissor.h"
#include "firedodo_alpha_sampler_cache.h"
#include "firedodo_gl_proc_cache.h"
#include "llrendertarget.h"
#include "llviewercontrol.h"
#include "firedodo_alpha_capture.h"
#include "llfontgl.h"
#include "llrender2dutils.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "llviewerstats.h"
#include "pipeline.h"
#include "llfloaterreg.h"
#include "llfloatertools.h"
#include "llcheckboxctrl.h"
#include "llsliderctrl.h"
#include "llcombobox.h"
#include "llglslshader.h"
#include "llshadermgr.h"
#include "llselectmgr.h"
#include "llvovolume.h"
#include "llvolume.h"
#include "lltextureentry.h"
#include "llmaterial.h"
#include "llviewertexture.h"
#include "llimage.h"
#include "llimagegl.h"
#include "llagent.h"
#include "llviewercamera.h"
#include "llvoavatarself.h"
#include "llagentwearables.h"
#include "llwearabledata.h"
#include "llsdutil.h"
#include "llviewerregion.h"
#include "llsurface.h"
#include "llviewerobjectlist.h"
#include "llenvironment.h"
#include "llsettingssky.h"
#include "llsettingswater.h"
#include "llworld.h"
#include "lldrawable.h"
#include "llface.h"
#include "llskinningutil.h"
#include "llviewerjointmesh.h"
#include "llpolymesh.h"
#include "llviewertexlayer.h"
#include "llfetchedgltfmaterial.h"
#include "llgltfmateriallist.h"
#include "llviewertexturelist.h"
#include "llvlcomposition.h"
#include "llsdserialize.h"
#include "firedodo_gl_shader_depth_readback.h"
#include <unordered_set>

extern bool gSnapshot;
extern bool gSnapshotNoPost;
extern LLGLSLShader gCopyProgram;
extern LLGLSLShader gFiredodoGBufferPreviewProgram;
extern LLGLSLShader gFiredodoLitAlphaProgram;
extern LLGLSLShader gFiredodoNormalAlphaProgram;

#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <dxgi1_6.h>
#include "firedodo_gl_normal_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_lighting_projection.h"

#ifndef FIREDODO_HAS_NVIDIA_NGX_SDK
#  if defined(__has_include) && __has_include(<nvsdk_ngx.h>) && __has_include(<nvsdk_ngx_defs.h>) && __has_include(<nvsdk_ngx_params.h>)
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 1
#  else
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 0
#  endif
#endif

#if FIREDODO_HAS_NVIDIA_NGX_SDK
#  include <nvsdk_ngx.h>
#  include <nvsdk_ngx_defs.h>
#  include <nvsdk_ngx_params.h>
#endif
#include "firedodo_ngx_d3d12_exceptions.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

extern bool gCubeSnapshot;
extern bool gUseWireframe;
using PFN_NvQueryInterface = void *(__cdecl *)(unsigned);

// --- Shared block from firedodo_render_bridge.cpp (lines 267-555) ---
typedef HRESULT (WINAPI * PFN_D3D12CreateDevice)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
typedef HRESULT (WINAPI * PFN_CreateDXGIFactory1)(REFIID, void**);
typedef HRESULT (WINAPI * PFN_D3D12SerializeRootSignature)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
typedef HRESULT (WINAPI * PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

inline firedodo_native::AdapterIdentity firedodoAdapterIdentity(LUID luid)
{
    return {luid.LowPart,luid.HighPart};
}

inline void destroySharedD3D12GLTexture(void*& res12, void*& glTex, void*& glMemObj)
{
    glTex = nullptr;
    glMemObj = nullptr;
    if (res12)
    {
        reinterpret_cast<ID3D12Resource*>(res12)->Release();
        res12 = nullptr;
    }
}

#include <fstream>
#include <optional>
#include <chrono>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <limits>
#include <sstream>
#include <vector>

extern bool gCubeSnapshot;

inline void logFiredodo(const std::string& msg)
{
    static std::ofstream sLogFile("firedodo.log", std::ios::app);
    if (sLogFile.is_open())
    {
        auto now = std::chrono::system_clock::now();
        std::time_t tt = std::chrono::system_clock::to_time_t(now);
        char timeBuf[32];
        std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M:%S", std::localtime(&tt));
        sLogFile << "[" << timeBuf << "] " << msg << std::endl;
        sLogFile.flush();
    }
}

inline constexpr bool kPrivateNGXFeature18Quarantined = true;

inline PFN_D3D12CreateDevice           pfn_D3D12CreateDevice = nullptr;
inline PFN_CreateDXGIFactory1          pfn_CreateDXGIFactory1 = nullptr;

#if FIREDODO_HAS_NVIDIA_NGX_SDK
// Returned by the SEH wrappers when an external NGX/forwarder call faults.
inline const NVSDK_NGX_Result kNGXExternalCallException = static_cast<NVSDK_NGX_Result>(0xBAD00001);

inline bool isNGXSuccess(int result)
{
    return NVSDK_NGX_SUCCEED(static_cast<NVSDK_NGX_Result>(result));
}

inline NVSDK_NGX_PerfQuality_Value getNGXDLSSPerfQuality(EFiredodoDLSSMode mode)
{
    return static_cast<NVSDK_NGX_PerfQuality_Value>(
        firedodo_bridge::ngxPerfQualityValue(static_cast<firedodo_bridge::DLSSMode>(mode)));
}

inline NVSDK_NGX_Result safe_ngx_dlss_get_optimal_settings(
    NVSDK_NGX_Parameter* parameters,
    U32 outputWidth,
    U32 outputHeight,
    NVSDK_NGX_PerfQuality_Value quality,
    U32* optimalWidth,
    U32* optimalHeight,
    U32* maxWidth,
    U32* maxHeight,
    U32* minWidth,
    U32* minHeight,
    F32* sharpness)
{
    __try
    {
        // This is the public helper's logic expressed through the parameter
        // object's virtual API.  Keeping it here avoids a static import of
        // NVSDK helper symbols: Firedodo resolves NGX dynamically at runtime.
        void* callback = nullptr;
        if (NVSDK_NGX_FAILED(parameters->Get(NVSDK_NGX_Parameter_DLSSOptimalSettingsCallback, &callback)) ||
            !callback)
        {
            return NVSDK_NGX_Result_FAIL_OutOfDate;
        }

        parameters->Set(NVSDK_NGX_Parameter_Width, outputWidth);
        parameters->Set(NVSDK_NGX_Parameter_Height, outputHeight);
        parameters->Set(NVSDK_NGX_Parameter_PerfQualityValue, static_cast<int>(quality));
        parameters->Set(NVSDK_NGX_Parameter_RTXValue, 0);

        PFN_NVSDK_NGX_DLSS_GetOptimalSettingsCallback getOptimalSettings =
            reinterpret_cast<PFN_NVSDK_NGX_DLSS_GetOptimalSettingsCallback>(callback);
        const NVSDK_NGX_Result result = getOptimalSettings(parameters);
        if (NVSDK_NGX_FAILED(result))
        {
            return result;
        }

        if (NVSDK_NGX_FAILED(parameters->Get(NVSDK_NGX_Parameter_OutWidth, optimalWidth)) ||
            NVSDK_NGX_FAILED(parameters->Get(NVSDK_NGX_Parameter_OutHeight, optimalHeight)))
        {
            return NVSDK_NGX_Result_FAIL_OutOfDate;
        }

        *maxWidth = *optimalWidth;
        *maxHeight = *optimalHeight;
        *minWidth = *optimalWidth;
        *minHeight = *optimalHeight;
        parameters->Get(NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Width, maxWidth);
        parameters->Get(NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Max_Render_Height, maxHeight);
        parameters->Get(NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Width, minWidth);
        parameters->Get(NVSDK_NGX_Parameter_DLSS_Get_Dynamic_Min_Render_Height, minHeight);
        parameters->Get(NVSDK_NGX_Parameter_Sharpness, sharpness);
        return result;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return kNGXExternalCallException;
    }
}

inline NVSDK_NGX_Result safe_ngx_dlss_get_stats(
    NVSDK_NGX_Parameter* parameters,
    U64* outVramAllocatedBytes)
{
    if (!parameters || !outVramAllocatedBytes)
    {
        return NVSDK_NGX_Result_FAIL_InvalidParameter;
    }
    *outVramAllocatedBytes = 0u;
    __try
    {
        // Mirrors NGX_DLSS_GET_STATS through NVSDK_NGX_Parameter's virtual API
        // so Firedodo needs no static import of NVSDK helper symbols.
        void* callback = nullptr;
        if (NVSDK_NGX_FAILED(parameters->Get(NVSDK_NGX_Parameter_DLSSGetStatsCallback, &callback)) ||
            !callback)
        {
            return NVSDK_NGX_Result_FAIL_OutOfDate;
        }
        PFN_NVSDK_NGX_DLSS_GetStatsCallback getStats =
            reinterpret_cast<PFN_NVSDK_NGX_DLSS_GetStatsCallback>(callback);
        const NVSDK_NGX_Result result = getStats(parameters);
        if (NVSDK_NGX_FAILED(result))
        {
            return result;
        }
        unsigned long long vramBytes = 0ull;
        if (NVSDK_NGX_FAILED(parameters->Get(NVSDK_NGX_Parameter_SizeInBytes, &vramBytes)))
        {
            return NVSDK_NGX_Result_FAIL_OutOfDate;
        }
        *outVramAllocatedBytes = static_cast<U64>(vramBytes);
        return result;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        *outVramAllocatedBytes = 0u;
        return kNGXExternalCallException;
    }
}

// NVIDIA NGX D3D12 Core function pointer definitions
typedef int (*PFN_NVSDK_NGX_D3D12_Init)(
    unsigned long long InAppId,
    const wchar_t* InApplicationDataPath,
    ID3D12Device* InDevice,
    const void* InFeatureInfo,
    NVSDK_NGX_Version InSDKVersion
);
typedef int (*PFN_NVSDK_NGX_D3D12_Init_ProjectID)(
    const char* InProjectId,
    int InEngineType,
    const char* InEngineVersion,
    const wchar_t* InApplicationDataPath,
    ID3D12Device* InDevice,
    const void* InFeatureInfo,
    NVSDK_NGX_Version InSDKVersion
);
typedef int (*PFN_NVSDK_NGX_D3D12_GetCapabilityParameters)(void** OutParameters);
typedef int (*PFN_NVSDK_NGX_D3D12_AllocateParameters)(void** OutParameters);
typedef int (*PFN_NVSDK_NGX_D3D12_DestroyParameters)(void* InParameters);
typedef int (*PFN_NVSDK_NGX_D3D12_CreateFeature)(ID3D12GraphicsCommandList* InCmdList, int InFeatureId, void* InParameters, void** OutHandle);
typedef int (*PFN_NVSDK_NGX_D3D12_ReleaseFeature)(void* InFeatureHandle);
typedef int (*PFN_NVSDK_NGX_D3D12_EvaluateFeature)(ID3D12GraphicsCommandList* InCmdList, void* InFeatureHandle, void* InParameters, void* InCallback);
typedef int (*PFN_NVSDK_NGX_D3D12_Shutdown1)(ID3D12Device* InDevice);

inline PFN_NVSDK_NGX_D3D12_Init                    nvsdk_ngx_d3d12_init = nullptr;
inline PFN_NVSDK_NGX_D3D12_Init_ProjectID          nvsdk_ngx_d3d12_init_projectid = nullptr;
inline PFN_NVSDK_NGX_D3D12_GetCapabilityParameters nvsdk_ngx_d3d12_getcapabilityparameters = nullptr;
inline PFN_NVSDK_NGX_D3D12_AllocateParameters      nvsdk_ngx_d3d12_allocateparameters = nullptr;
inline PFN_NVSDK_NGX_D3D12_DestroyParameters       nvsdk_ngx_d3d12_destroyparameters = nullptr;
inline PFN_NVSDK_NGX_D3D12_CreateFeature           nvsdk_ngx_d3d12_createfeature = nullptr;
inline PFN_NVSDK_NGX_D3D12_ReleaseFeature          nvsdk_ngx_d3d12_releasefeature = nullptr;
inline PFN_NVSDK_NGX_D3D12_EvaluateFeature         nvsdk_ngx_d3d12_evaluatefeature = nullptr;
inline PFN_NVSDK_NGX_D3D12_Shutdown1               nvsdk_ngx_d3d12_shutdown1 = nullptr;

inline int safe_ngx_d3d12_create_feature(PFN_NVSDK_NGX_D3D12_CreateFeature create_fn,
                                         ID3D12GraphicsCommandList* list, int featureId, void* params, void** outHandle)
{
    return firedodo_ngx::guardD3D12Call(create_fn, list, featureId, params, outHandle);
}

inline int safe_ngx_d3d12_evaluate_feature(PFN_NVSDK_NGX_D3D12_EvaluateFeature eval_fn,
                                           ID3D12GraphicsCommandList* list, void* featureHandle, void* params, void* cb,
                                           bool* exceptionRaised = nullptr)
{
    return firedodo_ngx::guardD3D12CallObserved(exceptionRaised, eval_fn, list, featureHandle, params, cb);
}

inline int safe_ngx_d3d12_release_feature(PFN_NVSDK_NGX_D3D12_ReleaseFeature rel_fn, void* featureHandle)
{
    return firedodo_ngx::guardD3D12Call(rel_fn, featureHandle);
}

// Safe SEH callers to guard against any external driver anomalies
inline NVSDK_NGX_Result safe_ngx_d3d12_init(PFN_NVSDK_NGX_D3D12_Init init_fn,
                                            unsigned long long appId,
                                            const wchar_t* path,
                                            ID3D12Device* device,
                                            const void* featureInfo,
                                            NVSDK_NGX_Version sdkVersion)
{
    __try
    {
        return static_cast<NVSDK_NGX_Result>(init_fn(appId, path, device, featureInfo, sdkVersion));
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return kNGXExternalCallException;
    }
}

inline NVSDK_NGX_Result safe_ngx_d3d12_init_projectid(PFN_NVSDK_NGX_D3D12_Init_ProjectID init_fn,
                                                      const char* projectId,
                                                      int engineType,
                                                      const char* engineVersion,
                                                      const wchar_t* path,
                                                      ID3D12Device* device,
                                                      const void* featureInfo,
                                                      NVSDK_NGX_Version sdkVersion)
{
    __try
    {
        return static_cast<NVSDK_NGX_Result>(
            init_fn(projectId, engineType, engineVersion, path, device, featureInfo, sdkVersion));
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return kNGXExternalCallException;
    }
}

inline NVSDK_NGX_Result safe_ngx_d3d12_get_capability_parameters(
    PFN_NVSDK_NGX_D3D12_GetCapabilityParameters get_fn,
    NVSDK_NGX_Parameter** outParams)
{
    __try
    {
        return static_cast<NVSDK_NGX_Result>(get_fn(reinterpret_cast<void**>(outParams)));
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return kNGXExternalCallException;
    }
}

inline int safe_ngx_d3d12_destroy_parameters(PFN_NVSDK_NGX_D3D12_DestroyParameters destroy_fn, void* params)
{
    return firedodo_ngx::guardD3D12Call(destroy_fn, params);
}

inline int safe_ngx_d3d12_shutdown1(PFN_NVSDK_NGX_D3D12_Shutdown1 shutdown_fn, ID3D12Device* device)
{
    return firedodo_ngx::guardD3D12Call(shutdown_fn, device);
}
#else
// SDK-absent stubs so the viewer builds cleanly without proprietary NVIDIA NGX headers.
typedef int (*PFN_NVSDK_NGX_D3D12_ReleaseFeature)(void* InFeatureHandle);
inline PFN_NVSDK_NGX_D3D12_ReleaseFeature nvsdk_ngx_d3d12_releasefeature = nullptr;

inline bool isNGXSuccess(int)
{
    return false;
}

inline int safe_ngx_d3d12_release_feature(PFN_NVSDK_NGX_D3D12_ReleaseFeature, void*)
{
    return -1;
}
#endif

// Helper function: Compute Halton sequence value for a given index and base
inline F32 halton(U32 index, U32 base)
{
    return firedodo_bridge::halton(index, base);
}

struct NativeBridgeWorldObjectRegistryOwner
{
    U64 backendEpoch = 0;
    bool epochInitialized = false;
    firedodo_native::NativeWorldObjectRegistry registry{4096u, 8192u, 1u};
};

// One explicit standalone packet globally; no scene/presentation admission.
struct NativeRetainedGrassOnceOwner
{
    firedodo_native::RetainedGrassOnceJob job;
    firedodo_native::RetainedOnceKey key{};
    void* device = nullptr;
    void* queue = nullptr;
    U64 cacheInstallSerial = 0, lastFrame = ~U64(0), sourceFrame = 0;
    S32 windowWidth = 0, windowHeight = 0;
    firedodo_native::NativeOnceResult logged = firedodo_native::NativeOnceResult::Inactive;
    bool retiring = false;
    bool textureMipGeneration = false;
    bool textureMipSampling = false;
    bool reuseCopySource = false;
    bool reuseMipOutput = false;
};

// Paket E (ARCH C7): domain-scoped internal header split out of firedodo_render_bridge_internal.h
#include "firedodo_render_bridge_interop_scopes_internal.h"

#include "firedodo_d3d12_cutover_internal.h"
// </FS:Firedodo>
