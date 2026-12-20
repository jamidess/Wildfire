// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>

namespace firedodo_native
{
// Bottom-left UVs. Reference / clamped warp; fade warp / guarded final UV;
// reference depth/Z / warped depth/Z; water Z / raw fade / mask / guard marker;
// actual red UV / actual blue UV. Green uses the guarded final UV.
// Guard marker: 1 = retained warp, 2 = foreground fallback. Zero is unset.
using WaterRefractionPacket=std::array<std::array<float,4>,5>;
// Status-only evidence: never publish rejected color/depth/packet values.
enum class WaterRefractionReplayStage
{
    NotStarted,StateRejected,ScissorRejected,BufferRejected,ColorGLError,
    OriginalColorNonfinite,CloneColorNonfinite,StoredColorMismatch,
    PacketGLError,PacketInvalid,Accepted
};
inline const char* waterRefractionReplayStageName(WaterRefractionReplayStage stage)
{
    switch(stage){
    case WaterRefractionReplayStage::NotStarted:return "not-started";
    case WaterRefractionReplayStage::StateRejected:return "state-rejected";
    case WaterRefractionReplayStage::ScissorRejected:return "scissor-rejected";
    case WaterRefractionReplayStage::BufferRejected:return "buffer-rejected";
    case WaterRefractionReplayStage::ColorGLError:return "color-gl-error";
    case WaterRefractionReplayStage::OriginalColorNonfinite:return "original-color-nonfinite";
    case WaterRefractionReplayStage::CloneColorNonfinite:return "clone-color-nonfinite";
    case WaterRefractionReplayStage::StoredColorMismatch:return "stored-color-mismatch";
    case WaterRefractionReplayStage::PacketGLError:return "packet-gl-error";
    case WaterRefractionReplayStage::PacketInvalid:return "packet-invalid";
    case WaterRefractionReplayStage::Accepted:return "accepted";
    default:return "invalid-stage";
    }
}
struct WaterRefractionReplayAudit
{
    WaterRefractionReplayStage stage=WaterRefractionReplayStage::NotStarted;
    unsigned draws=0;
    bool accepted()const{return stage==WaterRefractionReplayStage::Accepted && draws==6;}
    bool colorAccepted()const{return stage==WaterRefractionReplayStage::Accepted && draws==1;}
};
// Private GL clone, converted by GPU blit into the original attachment format.
// A local exact-color gate is necessary but does not exclude all compiler
// perturbation in the instrumented refraction branches.
struct WaterRefractionObservation
{
    WaterRefractionPacket packet{};
    std::array<float,4> originalColor{},storedColor{},cloneColor{};
    unsigned storageFormat=0;
    bool complete=false,colorExact=false;
};
inline bool validWaterRefractionPacket(const WaterRefractionPacket& packet)
{
    for(const auto& plane:packet) for(float value:plane)
        if(!std::isfinite(value)) return false;
    return packet[2][0]>=0 && packet[2][0]<=1 && packet[2][2]>=0 && packet[2][2]<=1 &&
        packet[3][1]>=0 && packet[3][1]<=1 && packet[3][2]>=0 && packet[3][2]<=1 &&
        (packet[3][3]==1 || packet[3][3]==2);
}
struct WaterRefractionError
{
    WaterRefractionPacket delta{}; // native minus GL; marker is categorical
    bool guardMismatch=false;
};
inline bool compareWaterRefraction(const WaterRefractionPacket& gl,const WaterRefractionPacket& native,
    WaterRefractionError& result)
{
    result={};
    if(!validWaterRefractionPacket(gl) || !validWaterRefractionPacket(native)) return false;
    WaterRefractionError candidate;
    for(unsigned plane=0;plane<5;++plane) for(unsigned c=0;c<4;++c) {
        candidate.delta[plane][c]=native[plane][c]-gl[plane][c];
        if(!std::isfinite(candidate.delta[plane][c])) return false;
    }
    candidate.guardMismatch=native[3][3]!=gl[3][3];
    result=candidate; return true;
}
}
