// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_state.h"
#include "firedodo_native_sky_uniforms.h"
#include "firedodo_native_sky_texture.h"
#include "firedodo_native_sky_source.h"
#include "firedodo_native_sky_body.h"
#include <optional>
#include <sstream>
#include <iomanip>
namespace firedodo_native
{
enum class SkyDomePass { Haze, Hdri, Clouds };
struct SkyDomeParameters
{
    SkyDomePass pass=SkyDomePass::Haze;
    float moisture=0,dropletRadius=0,ice=0,glow=0,blend=0,variance=0;
    float hdriExposureScale=1,hdriRotationDegrees=0,hdriSplit=0;
    bool sunUp=false;
};
struct SkyDomeSample
{
    // Exact GL column-major stacks after renderDome's model-view modifications.
    std::array<float,16> modelView={},projection={};
    SkyDomeParameters parameters;
    std::optional<SkyUniformSnapshot> effectiveUniforms;
    // Diagnostic memory only: v3 replay does not serialize texture content.
    std::array<std::optional<SkyTextureSnapshot>,5> textures;
    float cameraHeight=0;
    Id frame=0,geometryRevision=0;
    bool finite() const
    {
        for(float v:modelView) if(!std::isfinite(v)) return false;
        for(float v:projection) if(!std::isfinite(v)) return false;
        const auto& p=parameters;
        const float values[]={cameraHeight,p.moisture,p.dropletRadius,p.ice,p.glow,p.blend,p.variance,
            p.hdriExposureScale,p.hdriRotationDegrees,p.hdriSplit};
        for(float v:values) if(!std::isfinite(v)) return false;
        return true;
    }
};
// Owned diagnostic data from the exact deferred star draw. This deliberately
// has no native-session epoch and cannot be submitted as a SkyStarDrawInput.
struct SkyStarSample
{
    std::array<float,16> clipGL={},textureGL={};
    SkyGeometrySource geometry{};
    std::optional<SkyTextureSnapshot> bloom;
    Id frame=0,geometryRevision=0;
    float blendFactor=0,sourceAlpha=0,customAlpha=0,time=0;
    bool mainView=false,hdri=false,reflection=false,shaderReady=false;
    SkyTextureCheck textureCheck=SkyTextureCheck::Missing;
    bool finite() const
    {
        for(float value:clipGL) if(!std::isfinite(value)) return false;
        for(float value:textureGL) if(!std::isfinite(value)) return false;
        return std::isfinite(blendFactor) && std::isfinite(sourceAlpha) &&
            std::isfinite(customAlpha) && std::isfinite(time);
    }
    bool complete() const
    {
        const bool effective=reflection ? customAlpha==1.f : customAlpha==sourceAlpha;
        return frame && geometryRevision && finite() && geometry.validate()==SkyGeometryResult::Ready &&
            geometry.kind==SkyGeometryKind::Stars && bloom && textureCheck==SkyTextureCheck::Ready &&
            bloom->role==SkyTextureRole::StarBloom && bloom->validate()==SkyTextureCheck::Ready &&
            blendFactor>=0 && blendFactor<=1 && sourceAlpha>=.001f && sourceAlpha<=1 &&
            customAlpha>=0 && customAlpha<=1 && time>=0 && effective &&
            mainView && !hdri && shaderReady;
    }
};
struct SkyBodySample
{
    SkyBodySource geometry{};
    std::array<float,16> clipGL={},textureGL={};
    std::optional<SkyTextureSnapshot> current,next;
    Id frame=0,geometryRevision=0;
    std::array<float,3> moonDirection{};
    float blendFactor=0,moonBrightness=1;
    bool mainView=false,hdri=false,reflection=false,shaderReady=false,draw=false;
    SkyTextureCheck currentCheck=SkyTextureCheck::Missing,nextCheck=SkyTextureCheck::Missing;
    bool complete() const
    {
        for(float value:clipGL) if(!std::isfinite(value)) return false;
        for(float value:textureGL) if(!std::isfinite(value)) return false;
        for(float value:moonDirection) if(!std::isfinite(value)) return false;
        if(!frame || !geometryRevision || !geometry.valid() || !std::isfinite(blendFactor) ||
            !std::isfinite(moonBrightness) || !mainView || hdri || reflection || !shaderReady || !draw ||
            !current || currentCheck!=SkyTextureCheck::Ready || current->validate()!=SkyTextureCheck::Ready)
            return false;
        if(geometry.kind==SkyBodyKind::Sun)
        {
            if(current->role!=SkyTextureRole::SunCurrent || blendFactor<0 || blendFactor>1) return false;
            if(next) return nextCheck==SkyTextureCheck::Ready && next->role==SkyTextureRole::SunNext &&
                next->validate()==SkyTextureCheck::Ready;
            return blendFactor==0;
        }
        return current->role==SkyTextureRole::Moon && !next && blendFactor==0 && moonBrightness>=0;
    }
};
// Main/render-thread only. At most one haze/HDRI and one cloud sample from the
// explicitly requested frame; stale requests never capture a later frame.
struct SkyDomeCapture
{
    Id requestedFrame=0;
    std::array<SkyDomeSample,2> samples={};
    std::array<bool,2> present={};
    SkyStarSample star{};
    bool starPresent=false;
    std::array<SkyBodySample,2> bodies{};
    std::array<bool,2> bodyPresent{};
    std::array<bool,2> bodyConsumed{};
    bool nativeCloud=false,nativeCloudAsync=false,nativeCloudDeferred=false,nativeHaze=false,nativePair=false;
    bool nativeStar=false,nativeStarDeferred=false,nativeFullSky=false,nativeBodyCapture=false;
    bool nativeBodyDeferred=false,nativeBodyPaired=false,nativeDlss=false,nativeDlssBurst=false;
    bool nativeDlssPresent=false,nativeDlssSequence=false;
    void arm(Id frame,bool renderNativeCloud=false,bool asynchronous=false,bool deferred=false,
        bool renderNativeHaze=false,bool renderNativePair=false,bool renderNativeStar=false,
        bool renderNativeStarDeferred=false,bool renderNativeFullSky=false,bool renderNativeBodyCapture=false,
        bool renderNativeBodyDeferred=false,bool renderNativeDlss=false,
        bool renderNativeDlssBurst=false,bool renderNativeDlssPresent=false,
        bool renderNativeDlssSequence=false)
    { requestedFrame=frame; samples={}; present={}; star={}; starPresent=false; bodies={}; bodyPresent={}; bodyConsumed={};
      nativeCloud=renderNativeCloud;
      nativeCloudAsync=renderNativeCloud && asynchronous;
      nativeCloudDeferred=renderNativeCloud && deferred; nativeHaze=renderNativeHaze;
      nativePair=renderNativeCloud && renderNativeHaze && renderNativePair; nativeStar=renderNativeStar;
      nativeStarDeferred=renderNativeStar && renderNativeStarDeferred;
      nativeFullSky=nativePair && renderNativeStar && renderNativeFullSky;
      nativeBodyCapture=renderNativeBodyCapture || renderNativeBodyDeferred || renderNativeFullSky;
      nativeBodyDeferred=renderNativeBodyDeferred || renderNativeFullSky;
      nativeBodyPaired=renderNativeFullSky;
      nativeDlss=renderNativeFullSky && renderNativeDlss;
      nativeDlssBurst=nativeDlss && renderNativeDlssBurst;
      nativeDlssPresent=nativeDlss && renderNativeDlssPresent;
      nativeDlssSequence=nativeDlssPresent && renderNativeDlssSequence; }
    bool wants(Id frame,bool mainView) const { return mainView && frame && frame==requestedFrame; }
    bool record(const SkyDomeSample& sample,bool mainView)
    {
        if(!wants(sample.frame,mainView)) return false;
        const auto pass=sample.parameters.pass;
        if(pass!=SkyDomePass::Haze && pass!=SkyDomePass::Hdri && pass!=SkyDomePass::Clouds) return false;
        const unsigned slot=pass==SkyDomePass::Clouds ? 1 : 0;
        if(present[slot]) return false;
        samples[slot]=sample; present[slot]=true; return true;
    }
    bool recordStar(SkyStarSample&& sample,bool mainView)
    {
        if(!wants(sample.frame,mainView) || starPresent) return false;
        star=std::move(sample); starPresent=true; return true;
    }
    bool wantsNativeBody(Id frame,bool mainView,SkyBodyKind kind) const
    { return nativeBodyCapture && wants(frame,mainView) && !bodyPresent[static_cast<unsigned>(kind)]; }
    bool recordBody(SkyBodySample&& sample,bool mainView)
    {
        const unsigned slot=static_cast<unsigned>(sample.geometry.kind);
        if(slot>=bodies.size() || !wantsNativeBody(sample.frame,mainView,sample.geometry.kind)) return false;
        bodies[slot]=std::move(sample); bodyPresent[slot]=true; return true;
    }
    bool consumeNativeBody(Id frame,SkyBodyKind kind,bool& paired)
    {
        const unsigned slot=static_cast<unsigned>(kind);
        if(!nativeBodyDeferred || frame!=requestedFrame || slot>=bodies.size() ||
            !bodyPresent[slot] || bodyConsumed[slot] || !bodies[slot].complete()) return false;
        bodyConsumed[slot]=true;
        paired=nativeBodyPaired;
        return true;
    }
    bool consumeNativeBody(Id frame,SkyBodyKind kind)
    { bool paired=false; return consumeNativeBody(frame,kind,paired); }
    bool consumeNativeCloud(Id frame,bool& asynchronous,bool& deferred,bool& paired,bool& fullSky,
        bool& dlss,bool& dlssBurst,bool& dlssPresent,bool& dlssSequence)
    {
        if(!nativeCloud || frame!=requestedFrame || !present[1]) return false;
        nativeCloud=false; asynchronous=nativeCloudAsync; deferred=nativeCloudDeferred;
        paired=nativePair; fullSky=nativeFullSky; dlss=nativeDlss; dlssBurst=nativeDlssBurst;
        dlssPresent=nativeDlssPresent; dlssSequence=nativeDlssSequence;
        nativeCloudAsync=false; nativeCloudDeferred=false; nativeFullSky=false; nativeDlss=false;
        nativeDlssBurst=false; nativeDlssPresent=false; nativeDlssSequence=false; return true;
    }
    bool consumeNativeCloud(Id frame,bool& asynchronous,bool& deferred,bool& paired,bool& fullSky,
        bool& dlss,bool& dlssBurst,bool& dlssPresent)
    {
        bool dlssSequence=false;
        return consumeNativeCloud(frame,asynchronous,deferred,paired,fullSky,dlss,dlssBurst,
            dlssPresent,dlssSequence);
    }
    bool consumeNativeCloud(Id frame,bool& asynchronous,bool& deferred,bool& paired,bool& fullSky,
        bool& dlss,bool& dlssBurst)
    { bool dlssPresent=false; return consumeNativeCloud(frame,asynchronous,deferred,paired,fullSky,
        dlss,dlssBurst,dlssPresent); }
    bool consumeNativeCloud(Id frame,bool& asynchronous,bool& deferred,bool& paired,bool& fullSky,
        bool& dlss)
    { bool dlssBurst=false; return consumeNativeCloud(frame,asynchronous,deferred,paired,fullSky,dlss,dlssBurst); }
    bool consumeNativeCloud(Id frame,bool& asynchronous,bool& deferred,bool& paired,bool& fullSky)
    { bool dlss=false; return consumeNativeCloud(frame,asynchronous,deferred,paired,fullSky,dlss); }
    bool consumeNativeCloud(Id frame,bool& asynchronous,bool& deferred,bool& paired)
    { bool fullSky=false; return consumeNativeCloud(frame,asynchronous,deferred,paired,fullSky); }
    bool consumeNativeCloud(Id frame,bool& asynchronous,bool& deferred)
    { bool paired=false; return consumeNativeCloud(frame,asynchronous,deferred,paired); }
    bool consumeNativeCloud(Id frame,bool& asynchronous)
    { bool deferred=false; return consumeNativeCloud(frame,asynchronous,deferred); }
    bool consumeNativeHaze(Id frame,bool& paired)
    {
        if(!nativeHaze || frame!=requestedFrame || !present[0] ||
            samples[0].parameters.pass!=SkyDomePass::Haze) return false;
        nativeHaze=false; paired=nativePair; return true;
    }
    bool consumeNativeHaze(Id frame)
    { bool paired=false; return consumeNativeHaze(frame,paired); }
    bool consumeNativeStar(Id frame,bool& deferred,bool& paired)
    {
        if(!nativeStar || frame!=requestedFrame || !starPresent || !star.complete()) return false;
        nativeStar=false; deferred=nativeStarDeferred; paired=nativeFullSky;
        nativeStarDeferred=false; return true;
    }
    bool consumeNativeStar(Id frame,bool& deferred)
    { bool paired=false; return consumeNativeStar(frame,deferred,paired); }
    bool consumeNativeStar(Id frame)
    { bool deferred=false; return consumeNativeStar(frame,deferred); }
};
inline SkyDomeCapture& skyDomeCapture() { static SkyDomeCapture capture; return capture; }
inline std::string skyDomeReport(const SkyDomeSample& s)
{
    const auto& p=s.parameters;
    std::ostringstream out; out<<std::setprecision(9);
    out<<"NativeSkyDraw v1 frame="<<s.frame<<" revision="<<s.geometryRevision
        <<" pass="<<(p.pass==SkyDomePass::Clouds?"clouds":p.pass==SkyDomePass::Hdri?"hdri":"haze")
        <<" finite="<<s.finite()<<" cameraHeight="<<s.cameraHeight
        <<" moisture="<<p.moisture<<" dropletRadius="<<p.dropletRadius<<" ice="<<p.ice
        <<" glow="<<p.glow<<" blend="<<p.blend<<" variance="<<p.variance
        <<" hdriExposureScale="<<p.hdriExposureScale<<" hdriRotationDegrees="<<p.hdriRotationDegrees
        <<" hdriSplit="<<p.hdriSplit<<" sunUp="<<p.sunUp;
    out<<" modelViewGL="; for(float v:s.modelView) out<<v<<',';
    out<<" projectionGL="; for(float v:s.projection) out<<v<<',';
    unsigned textureCount=0; for(const auto& t:s.textures) if(t) ++textureCount;
    out<<" scope=selected-dome-uniforms complete=false textureCount="<<textureCount
        <<" texturesSerialized=false rasterStateCaptured=false nativeSubmission=false";
    return out.str();
}
inline std::string skyStarReport(const SkyStarSample& s)
{
    std::ostringstream out; out<<std::setprecision(9);
    out<<"NativeSkyStar v1 frame="<<s.frame<<" revision="<<s.geometryRevision
        <<" complete="<<s.complete()<<" finite="<<s.finite()
        <<" vertices="<<s.geometry.vertices.size()<<" blend="<<s.blendFactor
        <<" sourceAlpha="<<s.sourceAlpha<<" customAlpha="<<s.customAlpha<<" time="<<s.time
        <<" reflection="<<s.reflection<<" textureCheck="<<static_cast<unsigned>(s.textureCheck)
        <<" textureResource="<<(s.bloom?s.bloom->resource:0)
        <<" textureRevision="<<(s.bloom?s.bloom->revision:0)
        <<" scope=selected-star-draw ownedDiagnostic=true nativeSessionEpoch=0 nativeSubmission=false";
    return out.str();
}
inline std::string skyBodyReport(const SkyBodySample& s)
{
    std::ostringstream out; out<<std::setprecision(9);
    out<<"NativeSkyBody v1 frame="<<s.frame<<" revision="<<s.geometryRevision
        <<" kind="<<(s.geometry.kind==SkyBodyKind::Sun?"sun":"moon")
        <<" complete="<<s.complete()<<" blend="<<s.blendFactor
        <<" brightness="<<s.moonBrightness<<" moonDirection="
        <<s.moonDirection[0]<<','<<s.moonDirection[1]<<','<<s.moonDirection[2]
        <<" currentResource="<<(s.current?s.current->resource:0)
        <<" currentRevision="<<(s.current?s.current->revision:0)
        <<" nextResource="<<(s.next?s.next->resource:0)
        <<" nextRevision="<<(s.next?s.next->revision:0)
        <<" scope=selected-heavenly-body-draw ownedDiagnostic=true nativeSubmission=false";
    return out.str();
}
}
