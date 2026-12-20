// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_wave_probe.h"
#include "firedodo_water_coordinate_probe.h"

namespace firedodo_native
{
struct WaterWavePathInputs
{
    WaterWavePacket glWaves{},nativeWaves{};
    WaterCoordinatePacket glCoordinates{},nativeCoordinates{};
    WaterExplicitSamples glAtGL{},nativeAtGL{},glAtNative{},nativeAtNative{};
    float blendFactor=0,refScale=0;
    unsigned width=0,height=0;
    bool originalRasterColorAccepted=false,freshCoordinateColorAccepted=false;
};
struct WaterWavePathTrace
{
    // Signed native-minus-GL decomposition of each decoded wave. These are
    // literal shared-LOD observations, NOT reproductions of implicit footprints.
    std::array<std::array<double,3>,3> uv{},api{},glLiteralResidual{},nativeImplicitResidual{};
    std::array<double,3> weightedUv{},weightedApi{},weightedGlResidual{},weightedNativeResidual{};
    std::array<double,3> weightedClosureResidual{},observedRawWaveDelta{},waveArithmeticResidual{};
    std::array<double,2> referenceTexels{},waveOffsetTexels{},distanceOffsetTexels{},offsetArithmeticTexels{};
    std::array<double,2> observedOffsetTexels{},additionArithmeticTexels{},observedUnclampedTexels{};
    bool apiAtGLExact=false,apiAtNativeExact=false,glLiteralMatchesImplicit=false,nativeLiteralMatchesImplicit=false;
};
// Observation-only double algebra on exported float32 packets. No shader input
// injection, threshold, hardware interpolation model or parity certificate.
// Texture-zero samples can be paired with blended waves ONLY at blendFactor=0.
inline bool makeWaterWavePathTrace(const WaterWavePathInputs& input,WaterWavePathTrace& result)
{
    result={};
    if(!input.originalRasterColorAccepted || !input.freshCoordinateColorAccepted ||
       !input.width || !input.height || input.width>4096 || input.height>4096 ||
       input.blendFactor!=0 || !std::isfinite(input.refScale) ||
       !validWaterWavePacket(input.glWaves) || !validWaterWavePacket(input.nativeWaves) ||
       !validWaterCoordinatePacket(input.glCoordinates) || !validWaterCoordinatePacket(input.nativeCoordinates) ||
       !validWaterExplicitPacket(input.glAtGL) || !validWaterExplicitPacket(input.nativeAtGL) ||
       !validWaterExplicitPacket(input.glAtNative) || !validWaterExplicitPacket(input.nativeAtNative)) return false;
    WaterWavePathTrace candidate;
    candidate.apiAtGLExact=input.glAtGL==input.nativeAtGL;
    candidate.apiAtNativeExact=input.glAtNative==input.nativeAtNative;
    candidate.glLiteralMatchesImplicit=candidate.nativeLiteralMatchesImplicit=true;
    const double weights[3]={.5,.2,.3};
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c) {
        const double gl=input.glWaves[wave+2][c],native=input.nativeWaves[wave+2][c];
        const double glAtGL=input.glAtGL[wave][c],nativeAtGL=input.nativeAtGL[wave][c];
        const double nativeAtNative=input.nativeAtNative[wave][c];
        candidate.uv[wave][c]=nativeAtNative-nativeAtGL;
        candidate.api[wave][c]=nativeAtGL-glAtGL;
        candidate.glLiteralResidual[wave][c]=glAtGL-gl;
        candidate.nativeImplicitResidual[wave][c]=native-nativeAtNative;
        candidate.glLiteralMatchesImplicit=candidate.glLiteralMatchesImplicit && glAtGL==gl;
        candidate.nativeLiteralMatchesImplicit=candidate.nativeLiteralMatchesImplicit && nativeAtNative==native;
        candidate.weightedUv[c]+=weights[wave]*candidate.uv[wave][c];
        candidate.weightedApi[c]+=weights[wave]*candidate.api[wave][c];
        candidate.weightedGlResidual[c]+=weights[wave]*candidate.glLiteralResidual[wave][c];
        candidate.weightedNativeResidual[c]+=weights[wave]*candidate.nativeImplicitResidual[wave][c];
        candidate.weightedClosureResidual[c]+=weights[wave]*(native-gl);
    }
    for(unsigned c=0;c<3;++c) {
        const double explained=candidate.weightedUv[c]+candidate.weightedApi[c]+
            candidate.weightedGlResidual[c]+candidate.weightedNativeResidual[c];
        const double weighted=candidate.weightedClosureResidual[c];
        candidate.weightedClosureResidual[c]=weighted-explained;
        candidate.observedRawWaveDelta[c]=double(input.nativeCoordinates[2][c])-input.glCoordinates[2][c];
        candidate.waveArithmeticResidual[c]=candidate.observedRawWaveDelta[c]-weighted;
    }
    const double glScale=6.*input.refScale/std::max(1.,double(input.glCoordinates[2][3]));
    const double nativeScale=6.*input.refScale/std::max(1.,double(input.nativeCoordinates[2][3]));
    for(unsigned axis=0;axis<2;++axis) {
        const double extent=axis==0?input.width:input.height;
        const double nativeRaw=input.nativeCoordinates[2][axis];
        candidate.referenceTexels[axis]=(double(input.nativeCoordinates[1][axis+2])-input.glCoordinates[1][axis+2])*extent;
        candidate.waveOffsetTexels[axis]=candidate.observedRawWaveDelta[axis]*glScale*extent;
        candidate.distanceOffsetTexels[axis]=nativeRaw*(nativeScale-glScale)*extent;
        candidate.observedOffsetTexels[axis]=(double(input.nativeCoordinates[3][axis+2])-input.glCoordinates[3][axis+2])*extent;
        candidate.offsetArithmeticTexels[axis]=candidate.observedOffsetTexels[axis]-
            candidate.waveOffsetTexels[axis]-candidate.distanceOffsetTexels[axis];
        candidate.observedUnclampedTexels[axis]=(double(input.nativeCoordinates[4][axis])-input.glCoordinates[4][axis])*extent;
        candidate.additionArithmeticTexels[axis]=candidate.observedUnclampedTexels[axis]-
            candidate.referenceTexels[axis]-candidate.observedOffsetTexels[axis];
    }
    result=candidate; return true;
}
}
