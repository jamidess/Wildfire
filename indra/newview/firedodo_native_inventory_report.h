// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_inventory.h"
#include <sstream>
#include <string>

namespace firedodo_native
{
inline std::string inventoryReport(const PoolInventory& inventory)
{
    const bool isComplete=inventory.complete();
    std::ostringstream out;
    out << "NativeInventory v1 frame=" << inventory.frame << " epoch=" << inventory.epoch
        << " complete=" << (isComplete?"true":"false")
        << " takeover=" << (isComplete?"eligible":"blocked") << " pools=" << inventory.enabledPools
        << " unknownPools=" << inventory.unknownPools << " requiredPoolClasses=";
    const char* names[]={"opaque","alpha","terrain","avatar","water","particles","sky",
        "shadows","probes","post","hud","ui","pbr"};
    bool first=true;
    for(unsigned bit=0;bit<13;++bit) if(inventory.required&(1u<<bit)) {
        if(!first) out << ',';
        out << names[bit]; first=false;
    }
    if(first) out << "none";
    const auto draws=[&](const char* label,const DrawInventory& d) {
        out << " | " << label << " available=" << d.mapAvailable << " candidates=" << d.candidates
            << " indices=" << d.indices << " truncated=" << d.truncated
            << " null=" << d.nullEntries << " empty=" << d.empty << " missingGeometry=" << d.missingGeometry
            << " pbr=" << d.pbr << " legacyMaterialPointer=" << d.legacyMaterial
            << " normal=" << d.normal << " specular=" << d.specular << " riggedPointer=" << d.rigged
            << " multiTexture=" << d.multiTexture << " transformed=" << d.transformed
            << " nonzeroAlphaMode=" << d.nonzeroAlphaMode << " shaderMaskUnion=" << d.shaderMaskUnion;
    };
    draws("renderMap",inventory.draws);
    out << " | alphaGroups available=" << inventory.alpha.available << " enabled=" << inventory.alpha.enabled
        << " count=" << inventory.alpha.groups << " truncated=" << inventory.alpha.groupsTruncated
        << " invalid=" << inventory.alpha.invalidGroups << " skipped=" << inventory.alpha.skippedGroups
        << " particle=" << inventory.alpha.particleGroups << " riggedList=" << inventory.alpha.riggedGroups;
    draws("alphaCandidates",inventory.alpha.draws);
    const auto& f=inventory.faces;
    out << " | faceLists pools=" << f.pools << " emptyPools=" << f.emptyPools
        << " listed=" << f.listed << " candidates=" << f.candidates << " truncated=" << f.truncated
        << " null=" << f.nullEntries << " empty=" << f.empty << " missingGeometry=" << f.missingGeometry
        << " metadataIndices=" << f.indices << " metadataVertices=" << f.vertices;
    const char* specialNames[]={"terrain","avatar","controlAvatar","legacySky","wlSky","tree","other"};
    for(unsigned i=0;i<7;++i) {
        const auto& s=inventory.special[i];
        out << " | poolSource=" << specialNames[i] << " pools=" << s.pools
            << " facePools=" << s.facePools << " nonemptyLists=" << s.nonempty << " listed=" << s.listed;
    }
    out << " | specialCoverage=uncertified scope=candidate-occurrences-not-unique-or-executed-draws"
        << " blockers=incomplete-inventory,no-viewer-native-session,no-certified-native-coverage"
        << " remaining=special-face-pool-coverage,post,hud,ui,shadow/probe-completeness,later-draw-filtering";
    return out.str();
}
}
