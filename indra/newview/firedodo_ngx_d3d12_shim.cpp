// CRT-isolated public NGX D3D12 ABI.
//
// NVIDIA's pinned nvsdk_ngx_s.lib is built with /MT while Firestorm is /MD.
// Keep the archive and every SDK wrapper call inside this /MT DLL, exposing
// only C functions and opaque/COM pointers across the module boundary.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <nvsdk_ngx.h>

#define FIREDODO_NGX_EXPORT extern "C" __declspec(dllexport) NVSDK_NGX_Result NVSDK_CONV

FIREDODO_NGX_EXPORT Firedodo_NGX_D3D12_Init_ProjectID(
    const char* projectId,NVSDK_NGX_EngineType engineType,const char* engineVersion,
    const wchar_t* dataPath,ID3D12Device* device,
    const NVSDK_NGX_FeatureCommonInfo* featureInfo,NVSDK_NGX_Version sdkVersion)
{
    return NVSDK_NGX_D3D12_Init_with_ProjectID(projectId,engineType,engineVersion,
        dataPath,device,featureInfo,sdkVersion);
}

FIREDODO_NGX_EXPORT Firedodo_NGX_D3D12_GetCapabilityParameters(
    NVSDK_NGX_Parameter** parameters)
{
    return NVSDK_NGX_D3D12_GetCapabilityParameters(parameters);
}

FIREDODO_NGX_EXPORT Firedodo_NGX_D3D12_CreateFeature(
    ID3D12GraphicsCommandList* list,NVSDK_NGX_Feature feature,
    NVSDK_NGX_Parameter* parameters,NVSDK_NGX_Handle** handle)
{
    return NVSDK_NGX_D3D12_CreateFeature(list,feature,parameters,handle);
}

FIREDODO_NGX_EXPORT Firedodo_NGX_D3D12_EvaluateFeature(
    ID3D12GraphicsCommandList* list,const NVSDK_NGX_Handle* handle,
    const NVSDK_NGX_Parameter* parameters,PFN_NVSDK_NGX_ProgressCallback callback)
{
    return NVSDK_NGX_D3D12_EvaluateFeature(list,handle,parameters,callback);
}

FIREDODO_NGX_EXPORT Firedodo_NGX_D3D12_ReleaseFeature(NVSDK_NGX_Handle* handle)
{
    return NVSDK_NGX_D3D12_ReleaseFeature(handle);
}

FIREDODO_NGX_EXPORT Firedodo_NGX_D3D12_DestroyParameters(NVSDK_NGX_Parameter* parameters)
{
    return NVSDK_NGX_D3D12_DestroyParameters(parameters);
}

FIREDODO_NGX_EXPORT Firedodo_NGX_D3D12_Shutdown1(ID3D12Device* device)
{
    return NVSDK_NGX_D3D12_Shutdown1(device);
}
