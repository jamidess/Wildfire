// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_term_replay.h"

namespace firedodo_native
{
enum class WaterUvProbeAdmission { Ready, ReplayRejected, InvalidWaves, InvalidRefraction, Capacity };

// Admission is deliberately independent of direct-factor/highlight validation.
// The caller must first establish original replay color/term congruence. Later
// sampling/depth/projection controls retain their own independent packet gates.
inline WaterUvProbeAdmission waterUvProbeAdmission(bool replayMatched,
    const WaterProductionTermObservation& production,std::size_t queued)
{
    if(!replayMatched || !production.valid()) return WaterUvProbeAdmission::ReplayRejected;
    if(!validWaterWavePacket(production.waves)) return WaterUvProbeAdmission::InvalidWaves;
    if(!validWaterRefractionPacket(production.refraction)) return WaterUvProbeAdmission::InvalidRefraction;
    if(queued>=17) return WaterUvProbeAdmission::Capacity;
    return WaterUvProbeAdmission::Ready;
}

struct WaterUvTrace
{
    std::array<double,2> referenceDeltaTexels{},clampedWarpDeltaTexels{},clampedOffsetDeltaTexels{};
    std::array<double,2> fadeWarpDeltaTexels{},fadeOffsetDeltaTexels{},finalDeltaTexels{};
    std::array<double,3> blendedWaveDelta{};
    double distanceDelta=0,fadeDelta=0;
    bool guardMismatch=false;
};

// Observational decomposition only: native minus GL, computed in double from
// exported float32 packets. Clamped/fade warp delta = reference delta + offset
// delta. The offset includes all intervening arithmetic, not only wave sampling.
// Weighted wave deltas are an algebraic signal, NOT an observation of each
// shader's rounded waveRaw or proof of identical compiler instruction lowering.
inline bool makeWaterUvTrace(const WaterWavePacket& glWaves,const WaterWavePacket& nativeWaves,
    const WaterRefractionPacket& gl,const WaterRefractionPacket& native,
    unsigned width,unsigned height,WaterUvTrace& result)
{
    result={};
    if(!width || !height || !validWaterWavePacket(glWaves) || !validWaterWavePacket(nativeWaves) ||
       !validWaterRefractionPacket(gl) || !validWaterRefractionPacket(native)) return false;
    WaterUvTrace candidate;
    for(unsigned axis=0;axis<2;++axis) {
        const double extent=axis==0?width:height;
        const double referenceDelta=double(native[0][axis])-gl[0][axis];
        const double clampedDelta=double(native[0][axis+2])-gl[0][axis+2];
        const double fadeDelta=double(native[1][axis])-gl[1][axis];
        candidate.referenceDeltaTexels[axis]=referenceDelta*extent;
        candidate.clampedWarpDeltaTexels[axis]=clampedDelta*extent;
        candidate.clampedOffsetDeltaTexels[axis]=((double(native[0][axis+2])-native[0][axis])-
            (double(gl[0][axis+2])-gl[0][axis]))*extent;
        candidate.fadeWarpDeltaTexels[axis]=fadeDelta*extent;
        candidate.fadeOffsetDeltaTexels[axis]=((double(native[1][axis])-native[0][axis])-
            (double(gl[1][axis])-gl[0][axis]))*extent;
        candidate.finalDeltaTexels[axis]=(double(native[1][axis+2])-gl[1][axis+2])*extent;
    }
    for(unsigned channel=0;channel<3;++channel)
        candidate.blendedWaveDelta[channel]=((double(nativeWaves[2][channel])-glWaves[2][channel])+
            .4*(double(nativeWaves[3][channel])-glWaves[3][channel])+
            .6*(double(nativeWaves[4][channel])-glWaves[4][channel]))*.5;
    candidate.distanceDelta=double(nativeWaves[4][3])-glWaves[4][3];
    candidate.fadeDelta=double(native[3][1])-gl[3][1];
    candidate.guardMismatch=native[3][3]!=gl[3][3];
    result=candidate; return true;
}
}
