// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Typed resolution of the public NGX D3D12 driver exports.
// The resolver owns the module and must keep it loaded for the whole Session.
#pragma once

#include "firedodo_native_dlss.h"
namespace firedodo_native
{
// Resolve the CRT-isolated wrapper built against NVIDIA's pinned /MT archive.
// Unlike the driver-owned legacy ProjectID export, these signatures are the
// exact public SDK 3.10 ABI used to compile Dlss.
template<typename Resolve>
DlssDispatch resolveDlssShimDispatch(Resolve&& resolve)
{
    DlssDispatch dispatch;
    dispatch.initProject=reinterpret_cast<decltype(dispatch.initProject)>(
        resolve("Firedodo_NGX_D3D12_Init_ProjectID"));
    dispatch.getCapabilities=reinterpret_cast<decltype(dispatch.getCapabilities)>(
        resolve("Firedodo_NGX_D3D12_GetCapabilityParameters"));
    dispatch.createFeature=reinterpret_cast<decltype(dispatch.createFeature)>(
        resolve("Firedodo_NGX_D3D12_CreateFeature"));
    dispatch.evaluateFeature=reinterpret_cast<decltype(dispatch.evaluateFeature)>(
        resolve("Firedodo_NGX_D3D12_EvaluateFeature"));
    dispatch.releaseFeature=reinterpret_cast<decltype(dispatch.releaseFeature)>(
        resolve("Firedodo_NGX_D3D12_ReleaseFeature"));
    dispatch.destroyParameters=reinterpret_cast<decltype(dispatch.destroyParameters)>(
        resolve("Firedodo_NGX_D3D12_DestroyParameters"));
    dispatch.shutdown=reinterpret_cast<decltype(dispatch.shutdown)>(
        resolve("Firedodo_NGX_D3D12_Shutdown1"));
    return dispatch;
}
}
