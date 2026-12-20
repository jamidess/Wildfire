// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-owned genuine same-level default-environment source. No GL scene images.
#pragma once
#include "firedodo_native_probe_source_limits.h"
#include "firedodo_native_probe_source_identity.h"
#include "firedodo_native_reflection_probe_source_capture.h"
#include "firedodo_native_probe_default_post.h"
#include "firedodo_native_spatial_probe.h"
#include "firedodo_native_lighting_projection.h"
#include <algorithm>
#include <string>

namespace firedodo_native
{
struct ProbeDefaultCapturedFace
{
    Id ticket=0;
    ProbeSourceContext source;
    ReflectionProbeUpdateConfig config;
    ReflectionProbeSourceScene scene;
    ProbeSourceSelectionObservation selection;
    SpatialProbeVolumeSnapshot spatial;
    ProbeDefaultPostSnapshot post;
    std::size_t payloadBytes=0;
    std::size_t payloadByteLimit=ProbeSourcePayloadLimits::maxFaceBytes;
};

inline bool probeDefaultSameVolume(const WaterProbeVolumeSnapshot& a,const WaterProbeVolumeSnapshot& b)
{
    if(!a.ready() || !b.ready() || a.frame()!=b.frame() || a.revision()!=b.revision() ||
        a.resource()!=b.resource() || a.arrayCubes()!=b.arrayCubes() || a.buckets()!=b.buckets() ||
        a.influences().size()!=b.influences().size())return false;
    for(std::size_t at=0;at<a.influences().size();++at)
    {
        const auto& x=a.influences()[at];const auto& y=b.influences()[at];
        if(x.box!=y.box || x.sphere!=y.sphere || x.parameters!=y.parameters ||
            x.index!=y.index || x.neighbors!=y.neighbors)return false;
    }
    return true;
}

// Logical retained CPU payload, not an aggregate physical process-memory cap.
// Repeated owned assets and metadata copies are charged independently.
inline bool probeDefaultCapturedFacePayload(const ProbeDefaultCapturedFace& face,std::size_t& bytes,
    std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes,SharedMipChargeTracker* tracker=nullptr)
{
    bytes=0;
    SharedMipChargeTracker localTracker;
    auto& activeTracker=tracker?*tracker:localTracker;
    const auto add=[&](std::size_t count,std::size_t stride=1) {
        if(!stride || bytes>limit || count>(limit-bytes)/stride)return false;
        bytes+=count*stride;return true;
    };
    const auto texture=[&](const auto& value) {
        if(!add(value.mips.size(),sizeof(value.mips[0])))return false;
        for(const auto& mip:value.mips)if(!activeTracker.charge(mip.bytes,add))return false;
        return true;
    };
    const auto volume=[&](const WaterProbeVolumeSnapshot& value) {
        if(!add(value.influences().size(),sizeof(WaterProbeInfluence)))return false;
        for(const auto& row:value.influences())if(!add(row.neighbors.size(),sizeof(std::int32_t)))return false;
        return true;
    };
    if(!add(1,sizeof(face)) || !add(face.selection.rows.size(),sizeof(ProbeSourceIdentity)) ||
        !volume(face.selection.volume) || !volume(face.spatial.volume()) ||
        !add(face.spatial.volumeBytes().size()) ||
        !add(face.spatial.cubeIndices().size(),sizeof(std::uint32_t)))return false;
    const auto& scene=face.scene;
    if(!add(scene.defaultProbeInfluence.neighbors.size(),sizeof(std::int32_t)))return false;
    for(const auto& dome:scene.skyDomes)
    {
        if(!add(1,sizeof(dome)))return false;
        for(const auto& image:dome.sample.textures)if(image && !texture(*image))return false;
        for(const auto& geometry:dome.geometry)
            if(!add(1,sizeof(geometry)) || !add(geometry.vertices.size(),sizeof(SkyVertex)) ||
                !add(geometry.indices.size(),sizeof(std::uint32_t)))return false;
    }
    for(const auto& body:scene.skyBodies)
        if(!add(1,sizeof(body)) || (body.current && !texture(*body.current)) ||
            (body.next && !texture(*body.next)))return false;
    for(const auto& batch:scene.terrain)
    {
        const auto& geometry=batch.snapshot;
        if(!add(1,sizeof(batch)) || !add(geometry.vertices().size(),sizeof(TerrainVertex)) ||
            !add(geometry.indices().size(),sizeof(std::uint32_t)) ||
            !add(geometry.draws().size(),sizeof(TerrainDraw)) ||
            !add(batch.view.matrices.size(),sizeof(TerrainDrawMatrices)))return false;
        for(std::size_t at=0;at<geometry.materialBatchCount();++at)
        {
            if(!add(1,sizeof(TerrainMaterialState)))return false;
            for(const auto& image:geometry.texturesAt(at))if(!add(1,sizeof(image)) || !texture(image))return false;
        }
    }
    for(const auto& batch:scene.water)
    {
        const auto& geometry=batch.snapshot;
        if(!add(1,sizeof(batch)) || !add(geometry.vertices().size(),sizeof(WaterVertex)) ||
            !add(geometry.indices().size(),sizeof(std::uint32_t)) ||
            !add(geometry.draws().size(),sizeof(WaterDraw)) ||
            !add(batch.view.matrices.size(),sizeof(WaterDrawMatrices)))return false;
        for(const auto& image:geometry.normalTextures())if(!add(1,sizeof(image)) || !texture(image))return false;
    }
    if(!add(face.post.clippedLocalLights.size(),sizeof(ProbeLightClipProof)) ||
        !add(face.post.pointLights.lights.size(),sizeof(TerrainPointLight)) ||
        !add(face.post.spotLights.lights.size(),sizeof(TerrainSpotLight)) ||
        !add(face.post.spotLights.bindings.size(),sizeof(TerrainSpotLightBinding)))return false;
    for(const auto& projector:face.post.spotLights.projectors)
        if(!add(1,sizeof(projector)) || !texture(projector))return false;
    const auto& haze=face.post.waterHaze.snapshot;
    if(!add(haze.vertices().size(),sizeof(WaterHazeVertex)) ||
        !add(haze.indices().size(),sizeof(std::uint32_t)) || !add(haze.draws().size(),sizeof(WaterHazeDraw)))return false;
    if(!add(scene.exclusion.vertices().size(),sizeof(WaterExclusionVertex)) ||
        !add(scene.exclusion.indices().size(),sizeof(std::uint32_t)) ||
        !add(scene.exclusion.draws().size(),sizeof(WaterExclusionDraw)) ||
        !texture(scene.pbrLighting.brdf) || !texture(scene.pbrLighting.legacyLightFunc))return false;
    return true;
}

// Haze consumes the original GL inverse with COLUMN-vector multiplication;
// it is not the depth-remapped row-vector inverse used by terrain soften.
inline bool probeDefaultInverseProjectionMatches(const std::array<float,16>& inverse,
    const std::array<float,16>& observedGlProjection)
{
    const auto original=glm::transpose(glm::inverse(glm::make_mat4(observedGlProjection.data())));
    std::array<float,16> rowMajor{};
    std::memcpy(rowMajor.data(),glm::value_ptr(original),sizeof(rowMajor));
    return waterAbsorptionProjectionMatches(inverse,rowMajor);
}

inline bool validateProbeDefaultCapturedFace(const ProbeDefaultCapturedFace& face,std::string* diagnostic=nullptr)
{
    const auto fail=[&](const char* why){if(diagnostic)*diagnostic=why;return false;};
    const auto& source=face.source;const auto& config=face.config;
    const auto& scene=face.scene;const auto& camera=scene.observation;
    if(!face.ticket || face.ticket==invalidCompletion || !source.valid() || !source.defaultEnvironment ||
        source.identity.cubeIndex!=0 || !config.valid() || config.probeLevel<1 || config.probeLevel>3 ||
        config.sourceDomain!=ReflectionProbeSourceDomain::DefaultEnvironment || config.shadows || config.resolution!=source.resolution ||
        validateReflectionProbeSpatialDefaultScene(scene,config)!=ReflectionProbeSourceCheck::Ready)
        return fail("default-capture-source-config-scene");
    if(camera.frame!=source.frame || camera.phase!=source.phase || camera.face!=source.face ||
        camera.origin!=source.origin || camera.nearClip!=source.nearClip ||
        !reflectionProbeSourceSameExtent(camera.extent,source.sourceExtent) ||
        scene.identity.defaultProbe!=source.identity.sourceSerial || scene.baseDefaultAmbiance!=source.baseAmbiance ||
        scene.resetFade!=source.resetFade || !face.selection.valid() || !(face.selection.source==source) ||
        face.selection.view!=camera.view || !face.spatial.validFor(source.frame) ||
        face.spatial.revision()!=face.selection.revision || face.spatial.probeLevel()!=config.probeLevel ||
        !probeDefaultSameVolume(face.selection.volume,face.spatial.volume()))return fail("default-capture-camera-selection");
    const auto& pbr=scene.pbrLighting;const auto& global=face.selection.volume.influences()[0];
    if(pbr.inverseProjection!=terrainLightingInverseProjection(camera.projection) ||
        pbr.environmentTransform!=face.spatial.environmentTransform() ||
        pbr.radianceScale!=global.parameters[1] || pbr.irradianceScale!=global.parameters[0] ||
        pbr.defaultProbeRadius!=global.sphere[3] ||
        !std::equal(pbr.defaultProbeCenterEye.begin(),pbr.defaultProbeCenterEye.end(),global.sphere.begin()) ||
        scene.defaultProbeInfluence.box!=global.box || scene.defaultProbeInfluence.sphere!=global.sphere ||
        scene.defaultProbeInfluence.parameters!=global.parameters || scene.defaultProbeInfluence.index!=global.index ||
        scene.defaultProbeInfluence.neighbors!=global.neighbors)
        return fail("default-capture-lighting-selector");
    if(!face.post.validFor(source.frame,camera.extent) ||
        (!face.post.pointLights.lights.empty() &&
            face.post.pointLights.inverseProjection!=pbr.inverseProjection) ||
        (!face.post.spotLights.lights.empty() &&
            face.post.spotLights.inverseProjection!=pbr.inverseProjection) ||
        (face.post.atmosphere.enabled && face.post.waterHaze.snapshot.parameters().enabled &&
            face.post.atmosphere.waterPlane!=face.post.waterHaze.snapshot.parameters().waterPlane) ||
        (face.post.atmosphere.enabled &&
            !probeDefaultInverseProjectionMatches(face.post.atmosphere.inverseProjection,camera.projection)) ||
        (face.post.waterHaze.snapshot.parameters().enabled &&
            !probeDefaultInverseProjectionMatches(face.post.waterHaze.snapshot.parameters().inverseProjection,camera.projection)) ||
        (face.post.waterHaze.snapshot.parameters().enabled &&
            !reflectionProbeSourceSameExtent(face.post.waterHaze.exclusionExtent,scene.exclusionExtent)))
        return fail("default-capture-post-profile");
    if(!scene.water.empty() && !reflectionProbeSourceSameExtent(scene.waterCheckpointExtent,scene.exclusionExtent))
        return fail("default-capture-optical-checkpoint-mask-extent");
    for(const auto& batch:scene.water)
    {
        const auto& parameters=batch.snapshot.parameters();
        if(batch.view.clear[3]!=0.f)return fail("default-capture-water-clear");
        if(!parameters.underwater && (!parameters.productionLighting || !parameters.productionProbeSelection ||
            parameters.productionProbeLevel!=config.probeLevel ||
            batch.lighting.environmentTransform()!=face.spatial.environmentTransform() ||
            batch.lighting.policy().level!=config.probeLevel ||
            batch.lighting.policy().maxProbeLod!=pbr.maxProbeLod))return fail("default-capture-water-profile");
    }
    std::size_t bytes=0;
    if(!ProbeSourcePayloadLimits::validFaceBytes(face.payloadByteLimit) ||
        !probeDefaultCapturedFacePayload(face,bytes,face.payloadByteLimit) || !face.payloadBytes ||
        face.payloadBytes>face.payloadByteLimit || bytes!=face.payloadBytes)
        return fail("default-capture-payload");
    if(diagnostic)*diagnostic="ready";return true;
}
}
