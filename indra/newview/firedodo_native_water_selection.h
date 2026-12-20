// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_native
{
// Water specialization of class3/deferred/reflectionProbeF.glsl.
// Accessors are supplied by the renderer (or the arithmetic test fixture).
inline const char* nativeWaterSelectionShader()
{
    return R"(
void productionWaterPreProbe(float3 position,int count,int start,int level,
    inout bool sampleAutomatic,inout int selected[34],inout int influenceCount) {
    if(level>0) {
        for(int i=start;i<count && influenceCount<32;++i) {
            if(probeContains(i,position,sampleAutomatic)) {
                selected[influenceCount++]=i;
                int4 identity=probeI4(24576,i);
                if(identity.y!=-1) {
                    for(int n=0;n<identity.z && influenceCount<32;++n) {
                        int neighbor=waterProbeNeighbor(identity.y,n);
                        if(probeContains(neighbor,position,sampleAutomatic))
                            selected[influenceCount++]=neighbor; }
                    break; }
            }
        }
        if(sampleAutomatic) selected[influenceCount++]=0;
    } else selected[influenceCount++]=0;
}
int productionWaterSelectProbes(float3 position,int count,int start,int level,
    out int selected[34]) {
    for(int index=0;index<34;++index) selected[index]=0;
    int influenceCount=0; bool sampleAutomatic=false;
    productionWaterPreProbe(position,count,start,level,sampleAutomatic,selected,influenceCount);
    if(influenceCount==0) {
        sampleAutomatic=true;
        productionWaterPreProbe(position,count,start,level,sampleAutomatic,selected,influenceCount); }
    // Production resets sample_automatic before weighting, even for box probes.
    // Preserve duplicate zero from the fallback; it affects manual/void mixing.
    selected[influenceCount++]=0;
    return influenceCount;
}
)";
}
}
