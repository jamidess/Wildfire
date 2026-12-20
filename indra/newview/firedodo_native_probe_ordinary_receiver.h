// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Shared admission for completed ordinary probes; no source-feedback inputs.
#pragma once
#include "firedodo_native_probe_ordinary_resources.h"
#include "firedodo_native_pbr_lighting.h"

namespace firedodo_native
{
inline bool nativeOrdinaryProbeLightingValid(const std::shared_ptr<NativeOrdinaryProbeResources>& probes,
    ID3D12Device* device,Id frame,const TerrainPbrLightingSnapshot* lighting)
{
    if(!probes || !probes->ordinary() || !probes->validFor(device,frame) ||
        !lighting || !lighting->probesEnabled || lighting->class2CpuSky)return false;
    const auto metadata=probes->defaultInputs().metadata();
    if(!lighting->validFor(frame,&metadata))return false;
    const auto& snapshot=probes->snapshot();
    const auto& global=snapshot.volume().influences()[0];
    return lighting->environmentTransform==snapshot.environmentTransform() &&
        lighting->maxProbeLod==probes->maxProbeLod() && lighting->radianceScale==global.parameters[1] &&
        lighting->irradianceScale==global.parameters[0] && lighting->defaultProbeRadius==global.sphere[3] &&
        std::equal(lighting->defaultProbeCenterEye.begin(),lighting->defaultProbeCenterEye.end(),global.sphere.begin());
}
}
