// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_impostor_material_legacy_source_stream.h"
#include "firedodo_impostor_material_source_stream.h"

namespace firedodo_native {
// Lit transparency consumes the same physical legacy/PBR vertex words as the
// deferred families. Keep their exact face intervals and stock invalid-frame
// recovery; the source's mixed alpha tape supplies the execution order.
inline bool captureImpostorMaterialLitLegacyAlphaStream(const ImpostorMaterialLegacyStreamInput& input,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,std::vector<ImpostorMaterialLegacyStreamRun>& output) {
    return captureImpostorMaterialLegacyStream(input,ranges,output);
}
inline bool captureImpostorMaterialLitPbrAlphaStream(const ImpostorMaterialPbrStreamInput& input,
    const std::vector<ImpostorMeshSourceFaceRange>& ranges,std::vector<ImpostorMaterialPbrStreamRun>& output) {
    return captureImpostorMaterialPbrStream(input,ranges,output);
}
}
