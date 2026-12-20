// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_probe_shader.h"

namespace firedodo_native
{
// Ordinary legacy environment provider from class3/reflectionProbeF.glsl,
// Copyright Linden Research, 2022, LGPL 2.1 only. Selection, parallax taps and
// automatic/manual mixing are the existing verified shared expressions.
// Select once for independent ambient, glossy and perfect radiance channels;
// SSR and the final glossy cap remain in the caller after this raw provider.
inline const char* nativeLegacySpatialProbeFunctions()
{
    return R"(
void nativeLegacySpatialProbes(float3 position,float3 normal,float3 reflectionDirection,
    float3 ambientLight,float gloss,float env,float maxLod,bool sampleAmbient,
    out float3 irradiance,out float3 glossenv,out float3 legacyenv) {
    int selected[33]; bool sampleAutomatic;
    int influences=alphaProbeSelection(position,selected,sampleAutomatic);
    float ambientWeights[2]={0,0},ambientDistanceWeights[2]={0,0};
    float glossyWeights[2]={0,0},glossyDistanceWeights[2]={0,0};
    float legacyWeights[2]={0,0},legacyDistanceWeights[2]={0,0};
    float3 ambientColors[2]={float3(0,0,0),float3(0,0,0)};
    float3 glossyColors[2]={float3(0,0,0),float3(0,0,0)};
    float3 legacyColors[2]={float3(0,0,0),float3(0,0,0)};
    [loop] for(int entry=0;entry<influences;++entry) {
        int index=selected[entry]; int priority=alphaProbeI4(24576,index).w;
        int group=min(abs(priority),1);
        if(group==0 && !sampleAutomatic) continue;
        float weight,distanceWeight; float3 color;
        if(sampleAmbient) {
            color=alphaProbeTap(position,normal,ambientLight,index,weight,distanceWeight);
            ambientColors[group]+=color*weight; ambientWeights[group]+=weight;
            ambientDistanceWeights[group]+=distanceWeight;
        }
        if(gloss>0) {
            color=pbrProbeTapRadiance(position,reflectionDirection,(1-gloss)*maxLod,index,weight,distanceWeight);
            glossyColors[group]+=color*weight; glossyWeights[group]+=weight;
            glossyDistanceWeights[group]+=distanceWeight;
        }
        if(env>0) {
            color=pbrProbeTapRadiance(position,reflectionDirection,0,index,weight,distanceWeight);
            legacyColors[group]+=color*weight; legacyWeights[group]+=weight;
            legacyDistanceWeights[group]+=distanceWeight;
        }
    }
    irradiance=sampleAmbient?pbrProbeMix(ambientColors[0],ambientColors[1],ambientWeights[0],
        ambientWeights[1],ambientDistanceWeights[1],sampleAutomatic):ambientLight;
    glossenv=gloss>0?pbrProbeMix(glossyColors[0],glossyColors[1],glossyWeights[0],
        glossyWeights[1],glossyDistanceWeights[1],sampleAutomatic):float3(0,0,0);
    legacyenv=env>0?pbrProbeMix(legacyColors[0],legacyColors[1],legacyWeights[0],
        legacyWeights[1],legacyDistanceWeights[1],sampleAutomatic):float3(0,0,0);
}
)";
}
}
