// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Render-thread CPU collector shared by the actual cube source hooks. The
// manager/display/bridge own request and publication lifecycle explicitly.
#pragma once
#include "firedodo_native_probe_source_limits.h"
#include "firedodo_native_reflection_probe_source_capture.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_native_probe_default_capture.h"
#include <string>

class LLGLSLShader;
class LLRenderTarget;

namespace firedodo_native
{
// Called by the actual water checkpoint draw while gCopyDepthProgram and its
// two source bindings are still current. It observes state/format only.
void captureReflectionProbeSourceWaterCopy(LLGLSLShader& shader,LLRenderTarget& color,
    LLRenderTarget& depth,LLRenderTarget& checkpoint) noexcept;

struct ReflectionProbeViewerCapture
{
    ReflectionProbeSourceCaptureQueue queue;
    ReflectionProbeSourceTicket ticket;
    bool failed=false;
    std::string diagnostic;
    // One actual terrain pool at a time, wholly separate from main-view
    // capture statics. Completed batches move into the immutable face packet.
    Id terrainPool=0;
    TerrainGeometrySnapshot terrainGeometry;
    TerrainSnapshot terrainSnapshot;
    TerrainFrameView terrainView;
    bool terrainMaterialReady=false;
    // A separate instance may stage only the bounded local environment. It
    // never activates the default-source queue or its soften/water hooks.
    std::unique_ptr<ReflectionProbeSourceScene> localScene;
    ProbeEnvironmentBatch localEnvironment;
    bool localMode=false;
    // Separate actual level-one-to-three default actor. It never arms or
    // changes the old level-zero diagnostic queue or the local PBR collector.
    std::unique_ptr<ProbeDefaultCapturedFace> sameLevelDefault;
    bool sameLevelMode=false;
    std::size_t sameLevelReserved=0;
    std::size_t sameLevelByteLimit=ProbeSourcePayloadLimits::maxFaceBytes;
    SharedMipChargeTracker sameLevelChargedMips;
    static constexpr std::size_t maxSourceBytes=ProbeSourcePayloadLimits::maxFaceBytes;
    bool boundedSource() const noexcept {return localMode || sameLevelMode;}
    GlSkyTextureFaceCache* activeTextureCache() noexcept
    {
        if(failed)return nullptr;
        if(sameLevelMode)return &probePbrViewerCapture().rawTextureCache();
        if(localMode)return probePbrViewerCapture().textureCache();
        return nullptr;
    }
    bool reserveTextureMips(std::uint32_t glName,const SkyTextureSnapshot& texture) noexcept
    {
        if(sameLevelMode)
        {
            for(const auto& mip:texture.mips)
            {
                const auto* id=mip.bytes.sharedIdentity();
                if(id && sameLevelChargedMips.contains(mip.bytes))continue;
                if(!reserveSource(mip.bytes.size()))return false;
                if(id)
                {
                    try{sameLevelChargedMips.mark(mip.bytes);}
                    catch(...){fail("same-level-default-source-ownership");return false;}
                }
            }
            if(glName)probePbrViewerCapture().rawTextureCache().markCharged(glName);
            return true;
        }
        if(!localMode)return true;
        for(const auto& mip:texture.mips)
        {
            if(!probePbrViewerCapture().reserveEnvironmentMip(mip.bytes))
            {
                failed=true;
                return false;
            }
        }
        if(auto* cache=probePbrViewerCapture().textureCache(); cache && glName)
            cache->markCharged(glName);
        return true;
    }
    bool reserveSource(std::size_t count,std::size_t stride=1) noexcept
    {
        if(sameLevelMode)
        {
            if(!stride || !ProbeSourcePayloadLimits::validFaceBytes(sameLevelByteLimit) ||
                sameLevelReserved>sameLevelByteLimit || count>(sameLevelByteLimit-sameLevelReserved)/stride)
            {fail("same-level-default-source-payload-limit");return false;}
            sameLevelReserved+=count*stride;return true;
        }
        if(!localMode)return true;
        if(probePbrViewerCapture().reserveEnvironment(count,stride))return true;
        failed=true;return false;
    }
    std::size_t byteLimit() const noexcept
    {return sameLevelMode?sameLevelByteLimit:localMode?probePbrViewerCapture().byteLimit():SkyTextureSnapshot::maxBytes;}
    std::size_t remainingPayloadBytes() const noexcept
    {
        if(sameLevelMode)return ProbeSourcePayloadLimits::validFaceBytes(sameLevelByteLimit) &&
            sameLevelReserved<=sameLevelByteLimit?sameLevelByteLimit-sameLevelReserved:0;
        return localMode?probePbrViewerCapture().environmentRemaining():SkyTextureSnapshot::maxBytes;
    }
    std::size_t remainingSource() const noexcept {return remainingPayloadBytes();}
    bool beginSameLevelDefault(const ProbeSourceContext& context,const ReflectionProbeUpdateConfig& config,
        const ReflectionProbeUpdateIdentity& producer,Id generation,
        std::size_t byteLimit=ProbeSourcePayloadLimits::maxFaceBytes) noexcept
    {
        if(!ProbeSourcePayloadLimits::validFaceBytes(byteLimit))return false;
        cancelSameLevelDefault();sameLevelMode=true;sameLevelByteLimit=byteLimit;failed=false;diagnostic.clear();
        try
        {
            if(!context.valid() || !context.defaultEnvironment || context.identity.cubeIndex!=0 ||
                config.sourceDomain!=ReflectionProbeSourceDomain::DefaultEnvironment ||
                config.probeLevel<1 || config.probeLevel>3 || !config.valid() ||
                !producer.valid() || producer.defaultProbe!=context.identity.sourceSerial ||
                !generation || generation==invalidCompletion || !reserveSource(2,sizeof(ProbeDefaultCapturedFace)))
            {fail("same-level-default-source-scope");return false;}
            sameLevelDefault=std::make_unique<ProbeDefaultCapturedFace>();
            auto& face=*sameLevelDefault;face.ticket=nextProbeSourceVersion();face.source=context;face.config=config;
            face.payloadByteLimit=byteLimit;
            face.scene.identity=producer;face.scene.generation=generation;
            face.scene.baseDefaultAmbiance=context.baseAmbiance;face.scene.resetFade=context.resetFade;
            ticket={producer,generation,face.ticket,context.face+(context.phase==ReflectionProbeSourcePhase::Bounce?6u:0u)};
            return true;
        }
        catch(...){fail("same-level-default-source-ownership");return false;}
    }
    void cancelSameLevelDefault() noexcept
    {
        sameLevelDefault.reset();sameLevelMode=false;sameLevelReserved=0;
        sameLevelByteLimit=ProbeSourcePayloadLimits::maxFaceBytes;
        probePbrViewerCapture().rawTextureCache().clearFaceCharges();sameLevelChargedMips.clear();
        terrainPool=0;terrainGeometry.clear();terrainSnapshot.clear();terrainView={};terrainMaterialReady=false;
    }
    bool cameraSameLevelDefault(const ReflectionProbeFaceObservation& observation) noexcept
    {
        if(!sameLevelMode || !sameLevelDefault || failed)return false;
        const auto& context=sameLevelDefault->source;
        if(context.frame!=observation.frame || context.face!=observation.face || context.phase!=observation.phase ||
            context.origin!=observation.origin || context.nearClip!=observation.nearClip ||
            !reflectionProbeSourceSameExtent(context.sourceExtent,observation.extent) ||
            !(observation.profile==reflectionProbeSourceProfile(sameLevelDefault->config,context.phase)))
        {fail("same-level-default-source-camera");return false;}
        sameLevelDefault->scene.observation=observation;return true;
    }
    bool beginLocalEnvironment(const ReflectionProbeFaceObservation& observation) noexcept
    {
        cancelLocalEnvironment();localMode=true;failed=false;diagnostic.clear();
        try
        {
            if(!reserveSource(1,sizeof(ReflectionProbeSourceScene)+sizeof(ProbeEnvironmentBatch)))return false;
            localScene=std::make_unique<ReflectionProbeSourceScene>();localScene->observation=observation;
            ticket={};ticket.generation=probePbrViewerCapture().current()->ticket;return true;
        }
        catch(...){fail("local-environment-staging-ownership");return false;}
    }
    void cancelLocalEnvironment() noexcept
    {
        localScene.reset();localEnvironment={};localMode=false;
        terrainPool=0;terrainGeometry.clear();terrainSnapshot.clear();terrainView={};terrainMaterialReady=false;
    }
    bool finishLocalEnvironment() noexcept
    {
        if(!localMode || !active() || terrainPool)return false;
        try
        {
            auto& batch=localEnvironment;batch.observed=true;
            for(unsigned index=0;index<5;++index)batch.census[index]=localScene->census.passes[index];
            batch.skyDomes=std::move(localScene->skyDomes);batch.skyBodies=std::move(localScene->skyBodies);
            batch.terrain=std::move(localScene->terrain);batch.skyPolicy=localScene->skyPolicy;
            return probePbrViewerCapture().captureEnvironment(std::move(batch));
        }
        catch(...){fail("local-environment-seal-ownership");return false;}
    }

    bool setTicket(const ReflectionProbeSourceTicket& value)
    {
        ticket=value; failed=false; diagnostic.clear();
        terrainPool=0; terrainGeometry.clear(); terrainSnapshot.clear();
        terrainView={}; terrainMaterialReady=false;
        return queue.scene(ticket)!=nullptr;
    }
    ReflectionProbeSourceScene* scene()
    {return failed?nullptr:sameLevelMode?(sameLevelDefault?&sameLevelDefault->scene:nullptr):
        localMode?(probePbrViewerCapture().active()?localScene.get():nullptr):queue.scene(ticket);}
    bool active() { return scene()!=nullptr; }
    bool matchesFrame(Id frame)
    { const auto* value=scene(); return value && value->observation.frame==frame; }
    void fail(const char* reason) noexcept
    {
        failed=true;
        if(localMode)probePbrViewerCapture().fail(PbrMeshMode::Opaque,reason);
        try { if(diagnostic.empty()) diagnostic=reason?reason:"default-source-capture-failed"; }
        catch(...) {}
    }
    void complete(ReflectionProbeSourcePass kind,bool skipped=false)
    {
        if(auto* value=scene())
        {
            auto& pass=value->census.pass(kind);
            pass.observed=!skipped; pass.complete=true; pass.explicitlySkipped=skipped;
        }
    }
    bool wantsDome(SkyDomePass pass,Id frame)
    {
        if(!matchesFrame(frame)) return false;
        if(pass==SkyDomePass::Hdri) { fail("default-source-hdri-unsupported"); return false; }
        const auto* value=scene();
        if(pass==SkyDomePass::Clouds && value->observation.phase!=ReflectionProbeSourcePhase::Bounce)
            { fail("default-source-cloud-in-direct-phase"); return false; }
        for(const auto& draw:value->skyDomes) if(draw.sample.parameters.pass==pass)
            { fail("default-source-duplicate-sky-dome"); return false; }
        return true;
    }
    void appendDome(const SkyDomeSample& sample,const std::vector<SkyGeometrySource>& geometry) noexcept
    {
        if(!matchesFrame(sample.frame)) return;
        try
        {
            if(!reserveSource(1,sizeof(ReflectionProbeSourceSkyDomeDraw)))return;
            for(const auto& source:geometry)
                if(!reserveSource(1,sizeof(SkyGeometrySource)) ||
                    !reserveSource(source.vertices.size(),sizeof(source.vertices[0])) ||
                    !reserveSource(source.indices.size(),sizeof(source.indices[0])))return;
            auto* value=scene();
            const auto kind=sample.parameters.pass==SkyDomePass::Clouds?
                ReflectionProbeSourcePass::Clouds:ReflectionProbeSourcePass::SkyDome;
            auto& pass=value->census.pass(kind);
            pass.observed=pass.complete=true; pass.drawn+=geometry.size();
            value->skyDomes.push_back({sample,geometry}); pass.captured+=geometry.size();
        }
        catch(...) { fail("default-source-sky-ownership-failed"); }
    }
    bool wantsBody(SkyBodyKind kind,Id frame)
    {
        if(!matchesFrame(frame)) return false;
        for(const auto& body:scene()->skyBodies) if(body.geometry.kind==kind)
            { fail("default-source-duplicate-sky-body"); return false; }
        return true;
    }
    void appendBody(const SkyBodySample& sample) noexcept
    {
        if(!matchesFrame(sample.frame)) return;
        try
        {
            if(!reserveSource(1,sizeof(SkyBodySample)))return;
            auto* value=scene(); const auto kind=sample.geometry.kind==SkyBodyKind::Sun?
                ReflectionProbeSourcePass::Sun:ReflectionProbeSourcePass::Moon;
            auto& pass=value->census.pass(kind); pass.observed=pass.complete=true; ++pass.drawn;
            if(!validReflectionProbeSourceBody(sample,value->observation.frame))
                { fail("default-source-sky-body-invalid"); return; }
            value->skyBodies.push_back(sample); ++pass.captured;
        }
        catch(...) { fail("default-source-sky-body-ownership-failed"); }
    }
    void beginTerrain(Id pool)
    {
        if(!active()) return;
        if(terrainPool) { fail("default-source-unfinished-terrain-pool"); return; }
        if(scene()->terrain.size()>=64) { fail("default-source-terrain-pool-limit"); return; }
        terrainPool=pool; terrainGeometry.clear(); terrainSnapshot.clear();
        terrainView={}; terrainMaterialReady=false;
    }
    void finishTerrain(Id pool) noexcept
    {
        if(!active()) return;
        try
        {
            auto* value=scene();
            if(pool!=terrainPool || !terrainMaterialReady || !terrainSnapshot.ready() ||
                !terrainView.valid(terrainSnapshot.draws().size()))
                { fail("default-source-terrain-pool-incomplete"); return; }
            ReflectionProbeSourceTerrainBatch batch;
            batch.snapshot=std::move(terrainSnapshot); batch.view=std::move(terrainView);
            // Effective soften lighting is observed later by the pipeline
            // hook. The scene-level witness is authoritative for rendering.
            batch.lighting=value->lighting;
            const auto count=batch.snapshot.draws().size();
            value->terrain.push_back(std::move(batch));
            auto& pass=value->census.pass(ReflectionProbeSourcePass::Terrain);
            pass.observed=pass.complete=true; pass.captured+=count;
            terrainPool=0; terrainGeometry.clear(); terrainMaterialReady=false;
        }
        catch(...) { fail("default-source-terrain-pool-ownership-failed"); }
    }
};

inline ReflectionProbeViewerCapture& reflectionProbeViewerCapture()
{
    static thread_local ReflectionProbeViewerCapture capture;
    return capture;
}
inline ReflectionProbeViewerCapture& sameLevelDefaultProbeViewerCapture()
{static thread_local ReflectionProbeViewerCapture capture;return capture;}
// Explicitly scoped source routing. Old diagnostic lifecycle code continues
// to name reflectionProbeViewerCapture() directly and sees only its old queue.
inline ReflectionProbeViewerCapture& activeDefaultProbeViewerCapture()
{
    auto& source=sameLevelDefaultProbeViewerCapture();
    return source.sameLevelMode?source:reflectionProbeViewerCapture();
}
inline ReflectionProbeViewerCapture& localProbeEnvironmentCapture()
{static thread_local ReflectionProbeViewerCapture capture;return capture;}
// Used only by sky/terrain original-asset hooks, never by default-only pipeline
// or water hooks. The local actor's failed state cannot fall back to the queue.
inline ReflectionProbeViewerCapture& environmentProbeViewerCapture()
{
    auto& local=localProbeEnvironmentCapture();
    if(local.localMode && !probePbrViewerCapture().pending())local.cancelLocalEnvironment();
    return local.localMode?local:activeDefaultProbeViewerCapture();
}
}
