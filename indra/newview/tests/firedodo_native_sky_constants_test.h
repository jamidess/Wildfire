// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_constants.h"
#include <limits>

inline void testNativeSkyHazeConstants()
{
    using namespace firedodo_native;
    SkyUniformSnapshot snapshot;
    for(unsigned n=0;n<snapshot.fields.size();++n) {
        auto& field=snapshot.fields[n];
        field.status=SkyUniformStatus::Inactive;
        const unsigned count=skyUniformComponents(skyUniformDefinitions[n].type);
        for(unsigned c=0;c<count;++c) field.values[c]=0;
    }
    for(unsigned slot=0;slot<sizeof(skyHazeConstantNames)/sizeof(skyHazeConstantNames[0]);++slot) {
        bool found=false;
        for(unsigned n=0;n<snapshot.fields.size();++n) {
            if(std::strcmp(skyHazeConstantNames[slot],skyUniformDefinitions[n].name)!=0) continue;
            auto& field=snapshot.fields[n]; field.status=SkyUniformStatus::Captured;
            const unsigned count=skyUniformComponents(skyUniformDefinitions[n].type);
            for(unsigned c=0;c<count;++c) field.values[c]=static_cast<float>(100*slot+c+1);
            found=true; break;
        }
        require(found,"sky haze constant definition exists in captured-uniform schema");
    }
    SkyHazeConstants packet;
    require(packSkyHazeConstants(snapshot,packet),"sky haze constant packet accepts complete capture");
    for(unsigned slot=0;slot<packet.fields.size();++slot) {
        unsigned source=0;
        while(source<snapshot.fields.size() && std::strcmp(skyHazeConstantNames[slot],skyUniformDefinitions[source].name)!=0) ++source;
        const unsigned count=skyUniformComponents(skyUniformDefinitions[source].type);
        for(unsigned c=0;c<count;++c)
            require(packet.fields[slot][c]==snapshot.fields[source].values[c],"sky haze captured value mapped to named slot");
        for(unsigned c=count;c<4;++c) require(packet.fields[slot][c]==0,"sky haze packet padding is zero");

        auto missing=snapshot; missing.fields[source].status=SkyUniformStatus::Inactive;
        missing.fields[source].values={}; SkyHazeConstants rejected=packet;
        require(!packSkyHazeConstants(missing,rejected),"sky haze required field rejection");
        for(const auto& field:rejected.fields) for(float value:field)
            require(value==0,"sky haze rejection clears stale packet");
    }
    auto invalid=snapshot;
    invalid.fields[0].values[0]=std::numeric_limits<float>::quiet_NaN();
    packet.fields[0][0]=17;
    require(!packSkyHazeConstants(invalid,packet) && packet.fields[0][0]==0,
        "sky haze nonfinite capture rejected without stale output");

    // Unused and HDRI-only fields do not make the bounded haze packet depend on
    // state that its shader permutation cannot consume.
    for(unsigned n=0;n<snapshot.fields.size();++n) {
        bool required=false;
        for(const char* name:skyHazeConstantNames) required|=std::strcmp(name,skyUniformDefinitions[n].name)==0;
        if(!required) { snapshot.fields[n].status=SkyUniformStatus::Unavailable; snapshot.fields[n].values={}; }
    }
    require(packSkyHazeConstants(snapshot,packet),"sky haze packet ignores unused and HDRI-only uniforms");
    std::cout<<"[PASS] Native sky haze constants: 18 named fields, exact padding, required-status/nonfinite/stale rejection"<<std::endl;
}
