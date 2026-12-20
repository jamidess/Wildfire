// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_refraction_probe.h"
#include "firedodo_water_projection_probe.h"
#include <cstring>

namespace firedodo_native
{
enum class WaterRefractionProjectionStage
{
    NotStarted,InputRejected,OriginalReplayRejected,OriginalReplayChanged,
    MatrixUnavailable,MatrixInvalid,GLExecutionError,SamplesInvalid,
    ReferenceZMismatch,WarpedZMismatch,FinalPacketRejected,Accepted,
    ProviderException,BridgePacketRejected,ProviderUnavailable,
    BodyObserverUnavailable,BodyReplayRejected,BodyReplayChanged,BodyNdcMismatch,BodyAuditAccepted
};
inline const char* waterRefractionProjectionStageName(WaterRefractionProjectionStage stage)
{
    switch(stage){
    case WaterRefractionProjectionStage::NotStarted:return "not-started";
    case WaterRefractionProjectionStage::InputRejected:return "input-rejected";
    case WaterRefractionProjectionStage::OriginalReplayRejected:return "original-replay-rejected";
    case WaterRefractionProjectionStage::OriginalReplayChanged:return "original-replay-changed";
    case WaterRefractionProjectionStage::MatrixUnavailable:return "matrix-unavailable";
    case WaterRefractionProjectionStage::MatrixInvalid:return "matrix-invalid";
    case WaterRefractionProjectionStage::GLExecutionError:return "gl-execution-error";
    case WaterRefractionProjectionStage::SamplesInvalid:return "samples-invalid";
    case WaterRefractionProjectionStage::ReferenceZMismatch:return "reference-z-mismatch";
    case WaterRefractionProjectionStage::WarpedZMismatch:return "warped-z-mismatch";
    case WaterRefractionProjectionStage::FinalPacketRejected:return "final-packet-rejected";
    case WaterRefractionProjectionStage::Accepted:return "accepted";
    case WaterRefractionProjectionStage::ProviderException:return "provider-exception";
    case WaterRefractionProjectionStage::BridgePacketRejected:return "bridge-packet-rejected";
    case WaterRefractionProjectionStage::ProviderUnavailable:return "provider-unavailable";
    case WaterRefractionProjectionStage::BodyObserverUnavailable:return "body-observer-unavailable";
    case WaterRefractionProjectionStage::BodyReplayRejected:return "body-replay-rejected";
    case WaterRefractionProjectionStage::BodyReplayChanged:return "body-replay-changed";
    case WaterRefractionProjectionStage::BodyNdcMismatch:return "body-ndc-mismatch";
    case WaterRefractionProjectionStage::BodyAuditAccepted:return "body-audit-accepted";
    default:return "invalid-stage";
    }
}
// Bounded shared-input experiment, not an instrumented production Z/W oracle.
// GL reference, GL fade-warp, native fade-warp. No texture fetch in this control.
// Equal fetched warped depth is mandatory; different original guard OR warped
// reconstructed-Z bits suffice. Neither reference-Z nor model recovery selects.
inline bool makeWaterRefractionProjectionInputs(const WaterRefractionPacket& gl,
    const WaterRefractionPacket& native,WaterProjectionInputs& output)
{
    output={};
    if(!validWaterRefractionPacket(gl) || !validWaterRefractionPacket(native) ||
        (gl[3][3]==native[3][3] &&
         std::memcmp(&gl[2][3],&native[2][3],sizeof(float))==0) ||
        std::memcmp(&gl[2][2],&native[2][2],sizeof(float))!=0)return false;
    WaterProjectionInputs candidate={{{gl[0][0],gl[0][1],gl[2][0],1},
        {gl[1][0],gl[1][1],gl[2][2],1},{native[1][0],native[1][1],native[2][2],1}}};
    if(!validWaterProjectionInputs(candidate))return false;
    output=candidate;return true;
}
// Status-only isolation ladder after a body clone stored-color failure. All
// controls execute mode0 ONLY, never a packet/projection export or native work.
// Base-before, forwarded-calls, unconditional-copy-no-exports, unconditional-observed-no-exports,
// base-after. Same point/capture, mode0 stored color only, never an oracle.
struct WaterBodyInstrumentationAudit
{
    std::array<WaterRefractionReplayAudit,5> controls{};
    std::array<bool,3> cloneReady{};
    bool started=false,complete=false;
    bool valid()const{
        if(!started){
            if(complete || cloneReady!=std::array<bool,3>{})return false;
            for(const auto& c:controls)if(c.stage!=WaterRefractionReplayStage::NotStarted || c.draws)return false;
            return true;
        }
        for(const auto& c:controls){
            switch(c.stage){
            case WaterRefractionReplayStage::NotStarted:case WaterRefractionReplayStage::StateRejected:
            case WaterRefractionReplayStage::ScissorRejected:case WaterRefractionReplayStage::BufferRejected:
                if(c.draws)return false;break;
            case WaterRefractionReplayStage::ColorGLError:case WaterRefractionReplayStage::OriginalColorNonfinite:
            case WaterRefractionReplayStage::CloneColorNonfinite:case WaterRefractionReplayStage::StoredColorMismatch:
            case WaterRefractionReplayStage::Accepted:if(c.draws!=1)return false;break;
            default:return false;
            }
        }
        if(!controls[0].colorAccepted()){
            if(complete || cloneReady!=std::array<bool,3>{})return false;
            for(unsigned i=1;i<5;++i)if(controls[i].stage!=WaterRefractionReplayStage::NotStarted || controls[i].draws)return false;
            return controls[0].stage!=WaterRefractionReplayStage::NotStarted;
        }
        if(!complete || controls[4].stage==WaterRefractionReplayStage::NotStarted)return false;
        for(unsigned i=0;i<3;++i)
            if(cloneReady[i]==(controls[i+1].stage==WaterRefractionReplayStage::NotStarted))return false;
        return true;
    }
    bool interpretable()const{
        if(!valid() || !complete || !controls[0].colorAccepted() || !controls[4].colorAccepted())return false;
        for(unsigned i=0;i<3;++i)if(!cloneReady[i] ||
            (controls[i+1].stage!=WaterRefractionReplayStage::Accepted &&
             controls[i+1].stage!=WaterRefractionReplayStage::StoredColorMismatch))return false;
        return true;
    }
};
// V16 status only: bits identify exact packet lanes, never their numeric values.
// Plane i is exact iff all four component bits [4*i,4*i+3] are set.
struct WaterBodyReplayComparison
{
    bool evaluated=false,storageExact=false,originalColorExact=false;
    unsigned packetPlaneExactBits=0,packetComponentExactBits=0;
    bool valid()const{
        if(!evaluated)return !storageExact && !originalColorExact && !packetPlaneExactBits && !packetComponentExactBits;
        if(packetPlaneExactBits>31 || packetComponentExactBits>1048575)return false;
        unsigned expected=0;
        for(unsigned plane=0;plane<5;++plane)
            if(((packetComponentExactBits>>(4*plane))&15)==15)expected|=1u<<plane;
        return packetPlaneExactBits==expected;
    }
    bool exact()const{return evaluated && valid() && storageExact && originalColorExact && packetPlaneExactBits==31;}
};
inline WaterBodyReplayComparison compareWaterBodyReplay(const WaterRefractionObservation& base,const WaterRefractionObservation& body)
{
    WaterBodyReplayComparison result;
    if(!base.complete || !body.complete || !base.colorExact || !body.colorExact ||
       !validWaterRefractionPacket(base.packet) || !validWaterRefractionPacket(body.packet))return result;
    result.evaluated=true;result.storageExact=base.storageFormat==body.storageFormat;
    result.originalColorExact=std::memcmp(base.originalColor.data(),body.originalColor.data(),sizeof(base.originalColor))==0;
    for(unsigned plane=0;plane<5;++plane){
        for(unsigned lane=0;lane<4;++lane)
            if(std::memcmp(&base.packet[plane][lane],&body.packet[plane][lane],sizeof(float))==0)
                result.packetComponentExactBits|=1u<<(4*plane+lane);
        if(((result.packetComponentExactBits>>(4*plane))&15)==15)result.packetPlaneExactBits|=1u<<plane;
    }
    return result;
}
struct WaterRefractionProjectionObservation
{
    WaterRefractionObservation originalGL;
    WaterRefractionPacket originalNative{};
    WaterProjectionInputs inputs{};
    WaterProjectionSamples samples{};
    std::array<float,16> matrix{}; // active original GL inverse projection, row-major
    WaterRefractionProjectionStage stage=WaterRefractionProjectionStage::NotStarted;
    WaterRefractionReplayAudit baseReplay,bodyReplay;
    bool replayOnly=false; // Request/result of color+packet audit, NEVER projection admission.
    bool isolateBodyColor=false; // Bounded status-only ladder, not a relaxed gate.
    WaterBodyInstrumentationAudit instrumentation;
    WaterBodyReplayComparison bodyComparison;
    bool originalBodyExact=false;
    bool complete=false;
    bool bodyReplayExact()const{
        if(!baseReplay.accepted() || !bodyReplay.accepted() || !originalBodyExact || !bodyComparison.exact())return false;
        switch(stage){
        case WaterRefractionProjectionStage::BodyAuditAccepted:return replayOnly;
        case WaterRefractionProjectionStage::MatrixUnavailable:case WaterRefractionProjectionStage::MatrixInvalid:
        case WaterRefractionProjectionStage::GLExecutionError:case WaterRefractionProjectionStage::SamplesInvalid:
        case WaterRefractionProjectionStage::ReferenceZMismatch:case WaterRefractionProjectionStage::WarpedZMismatch:
        case WaterRefractionProjectionStage::BodyNdcMismatch:case WaterRefractionProjectionStage::FinalPacketRejected:
        case WaterRefractionProjectionStage::Accepted:return !replayOnly;
        default:return false;
        }
    }
    bool validBodyAudit()const{
        return replayOnly && stage==WaterRefractionProjectionStage::BodyAuditAccepted && bodyReplayExact() && !complete &&
            originalGL.complete && originalGL.colorExact && validWaterRefractionPacket(originalGL.packet) &&
            validWaterRefractionPacket(originalNative) && inputs==WaterProjectionInputs{} &&
            samples==WaterProjectionSamples{} && matrix==std::array<float,16>{};
    }
    bool valid()const{
        WaterProjectionInputs expected;
        if(replayOnly || !bodyReplayExact() || stage!=WaterRefractionProjectionStage::Accepted || !complete || !originalGL.complete || !originalGL.colorExact ||
            !makeWaterRefractionProjectionInputs(originalGL.packet,originalNative,expected) ||
            std::memcmp(inputs.data(),expected.data(),sizeof(inputs))!=0 ||
            !validWaterProjectionSamples(samples) ||
            std::memcmp(&samples[0][3],&originalGL.packet[2][1],sizeof(float))!=0 ||
            std::memcmp(&samples[1][3],&originalGL.packet[2][3],sizeof(float))!=0)return false;
        for(float v:matrix)if(!std::isfinite(v))return false;
        return true;
    }
};
inline bool waterRefractionProjectionNativeExact(const WaterRefractionProjectionObservation& gl,
    const std::array<float,16>& matrix,const WaterProjectionSamples& native)
{
    return gl.valid() && std::memcmp(gl.matrix.data(),matrix.data(),sizeof(matrix))==0 &&
        validWaterProjectionSamples(native) &&
        std::memcmp(&native[2][3],&gl.originalNative[2][3],sizeof(float))==0;
}
}
