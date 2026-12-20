// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_impostor_material_fullbright_post_source_stream.h"
namespace firedodo_native {
using ImpostorMaterialAlphaStreamRun=ImpostorMaterialFullbrightStreamRun;
// Both admitted source alpha programs consume precisely this raw layout.
// FOR_IMPOSTOR optimizes all normals and lighting attributes away.
inline bool captureImpostorMaterialAlphaStream(const ImpostorMeshSourceStreamInput& input,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,std::vector<ImpostorMaterialAlphaStreamRun>& output) {
    return captureImpostorMaterialFullbrightStream(input,ranges,output);
}
inline bool impostorAlphaPostGroupEligible(bool renderByGroup,bool dead,bool underwater,float minimumZ,float maximumZ,float waterHeight) {
    return renderByGroup && !dead && std::isfinite(minimumZ) && std::isfinite(maximumZ) && std::isfinite(waterHeight) && minimumZ<=maximumZ &&
        (underwater?minimumZ<=waterHeight:maximumZ>=waterHeight);
}
}
