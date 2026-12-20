// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Original, CPU-owned sky and world families for a bounded local source eye.
#pragma once
#include "firedodo_native_probe_source_limits.h"

#include "firedodo_native_reflection_probe_source_capture.h"
#include "firedodo_native_grass.h"
#include "firedodo_native_tree.h"
#include <string>

namespace firedodo_native
{
enum class ProbeEnvironmentFamily : unsigned { SkyDome,Sun,Moon,Clouds,Terrain,Grass,Tree,Count };
struct ProbeEnvironmentGrassBatch { GrassSnapshot geometry;GrassFrameView view; };
struct ProbeEnvironmentTreeBatch { TreeSnapshot geometry;TreeFrameView view; };
struct ProbeEnvironmentBatch
{
    bool observed=false;
    std::array<ReflectionProbeSourcePassCensus,static_cast<unsigned>(ProbeEnvironmentFamily::Count)> census{};
    std::vector<ReflectionProbeSourceSkyDomeDraw> skyDomes;
    std::vector<SkyBodySample> skyBodies;
    std::vector<ReflectionProbeSourceTerrainBatch> terrain;
    std::vector<ProbeEnvironmentGrassBatch> grass;
    std::vector<ProbeEnvironmentTreeBatch> trees;
    DeferredSkyColorPolicy skyPolicy;
    ReflectionProbeSourcePassCensus& pass(ProbeEnvironmentFamily family)
    {return census[static_cast<unsigned>(family)];}
    const ReflectionProbeSourcePassCensus& pass(ProbeEnvironmentFamily family) const
    {return census[static_cast<unsigned>(family)];}
};
inline std::size_t probeEnvironmentWorldDrawCount(const ProbeEnvironmentBatch& batch)
{
    std::size_t result=0;
    for(const auto& value:batch.terrain)result+=value.snapshot.draws().size();
    for(const auto& value:batch.grass)result+=value.geometry.draws().size();
    for(const auto& value:batch.trees)result+=value.geometry.draws().size();
    return result;
}
inline std::size_t probeEnvironmentSkyDrawCount(const ProbeEnvironmentBatch& batch)
{
    std::size_t result=batch.skyBodies.size();
    for(const auto& value:batch.skyDomes)result+=value.geometry.size();
    return result;
}
inline std::size_t probeEnvironmentDrawCount(const ProbeEnvironmentBatch& batch)
{return probeEnvironmentWorldDrawCount(batch)+probeEnvironmentSkyDrawCount(batch);}
inline bool probeEnvironmentInputEmpty(const ProbeEnvironmentBatch& batch)
{
    if(batch.observed || !batch.skyDomes.empty() || !batch.skyBodies.empty() || !batch.terrain.empty() ||
        !batch.grass.empty() || !batch.trees.empty() || batch.skyPolicy.frameId || batch.skyPolicy.extent.width ||
        batch.skyPolicy.extent.height || batch.skyPolicy.skyHdrScale!=1.f || batch.skyPolicy.classicMode!=0)return false;
    for(const auto& pass:batch.census)
        if(pass.observed || pass.complete || pass.explicitlySkipped || pass.drawn || pass.captured)return false;
    return true;
}

// renderSkyHazeDeferred/renderSkyCloudsDeferred enter the stock sky-box
// scope, whose layer-zero projection replaces GL row2 with .99999*row3.
// The explicit environment profile also accepts an unchanged source stack;
// an unrelated invertible camera cannot impersonate either captured state.
// Keep the original default-environment validator's broader policy unchanged.
inline bool probeEnvironmentSkyProjectionValid(const std::array<float,16>& matrix,
    const std::array<float,16>& camera)
{
    if(!reflectionProbeSourceMatrixValid(camera))return false;
    if(matrix==camera)return true;
    constexpr float depth=.99999f;
    for(unsigned column=0;column<4;++column)
    {
        for(unsigned row:{0u,1u,3u})if(matrix[column*4+row]!=camera[column*4+row])return false;
        if(matrix[column*4+2]!=depth*camera[column*4+3])return false;
    }
    return true;
}

// Charges retained original payload, including sky assets, all terrain material
// pools and per-draw transforms. No rendered scene/probe pixels belong here.
inline bool probeEnvironmentPayload(const ProbeEnvironmentBatch& batch,std::size_t& bytes,
    std::size_t limit=ProbeSourcePayloadLimits::maxFaceBytes,SharedMipChargeTracker* tracker=nullptr)
{
    bytes=0;if(probeEnvironmentInputEmpty(batch))return true;
    SharedMipChargeTracker localTracker;
    auto& activeTracker=tracker?*tracker:localTracker;
    const auto add=[&](std::size_t count,std::size_t stride=1) {
        if(!stride || bytes>limit || count>(limit-bytes)/stride)return false;bytes+=count*stride;return true;
    };
    const auto texture=[&](const auto& value) {
        if(!add(value.mips.size(),sizeof(value.mips[0])))return false;
        for(const auto& mip:value.mips)if(!activeTracker.charge(mip.bytes,add))return false;
        return true;
    };
    if(!add(1,sizeof(batch)))return false;
    for(const auto& dome:batch.skyDomes)
    {
        if(!add(1,sizeof(dome)))return false;
        for(const auto& image:dome.sample.textures)if(image && !texture(*image))return false;
        for(const auto& geometry:dome.geometry)
            if(!add(1,sizeof(geometry)) || !add(geometry.vertices.size(),sizeof(SkyVertex)) ||
                !add(geometry.indices.size(),sizeof(std::uint32_t)))return false;
    }
    for(const auto& body:batch.skyBodies)
        if(!add(1,sizeof(body)) || (body.current && !texture(*body.current)) || (body.next && !texture(*body.next)))return false;
    for(const auto& terrain:batch.terrain)
    {
        const auto& geometry=terrain.snapshot;
        if(!add(1,sizeof(terrain)) || !add(geometry.vertices().size(),sizeof(TerrainVertex)) ||
            !add(geometry.indices().size(),sizeof(std::uint32_t)) || !add(geometry.draws().size(),sizeof(TerrainDraw)) ||
            !add(terrain.view.matrices.size(),sizeof(TerrainDrawMatrices)))return false;
        for(std::size_t material=0;material<geometry.materialBatchCount();++material)
        {
            if(!add(1,sizeof(TerrainMaterialState)))return false;
            for(const auto& image:geometry.texturesAt(material))if(!add(1,sizeof(image)) || !texture(image))return false;
        }
    }
    for(const auto& grass:batch.grass)
    {
        const auto& geometry=grass.geometry;
        if(!add(1,sizeof(grass)) || !add(geometry.vertices().size(),sizeof(GrassVertex)) ||
            !add(geometry.indices().size(),sizeof(std::uint32_t)) || !add(geometry.draws().size(),sizeof(GrassDraw)))return false;
        for(const auto& image:geometry.textures())if(!add(1,sizeof(image)) || !texture(image))return false;
        for(const auto& pose:grass.view.matrices)
            if(!add(1,sizeof(pose)) || !add(pose.skin.joints.size(),sizeof(std::array<float,12>)))return false;
    }
    for(const auto& tree:batch.trees)
    {
        const auto& geometry=tree.geometry;
        if(!add(1,sizeof(tree)) || !add(geometry.vertices().size(),sizeof(TreeVertex)) ||
            !add(geometry.indices().size(),sizeof(std::uint32_t)) || !add(geometry.draws().size(),sizeof(TreeDraw)) ||
            !add(tree.view.matrices.size(),sizeof(TreeDrawMatrices)) || !texture(geometry.texture()))return false;
    }
    return true;
}

// The geometry recorder consumes only these world families. Sky phase and its
// exact squashed projection are separately checked against the source camera.
inline bool probeEnvironmentWorldGeometryValid(const ProbeEnvironmentBatch& batch,Id frame,Extent extent,
    std::string* diagnostics=nullptr)
{
    const auto fail=[&](const char* reason){if(diagnostics)*diagnostics=reason;return false;};
    if(!batch.observed || !frame || frame==invalidCompletion || !extent.valid() ||
        batch.terrain.size()>64 || batch.grass.size()>64 || batch.trees.size()>2048)
        return fail("probe-environment-world-frame-or-count");
    const auto rangeValid=[](const auto& geometry,const auto& draw) {
        if(!draw.vertexCount || !draw.indexCount || draw.indexCount%3 ||
            draw.firstVertex>geometry.vertices().size() || draw.vertexCount>geometry.vertices().size()-draw.firstVertex ||
            draw.firstIndex>geometry.indices().size() || draw.indexCount>geometry.indices().size()-draw.firstIndex)return false;
        for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
            if(geometry.indices()[at]<draw.firstVertex || geometry.indices()[at]-draw.firstVertex>=draw.vertexCount)return false;
        return true;
    };
    std::array<std::size_t,3> counts{};
    for(const auto& item:batch.terrain)
    {
        const auto& geometry=item.snapshot;const auto& view=item.view;
        if(!geometry.ready() || geometry.identity().frame!=frame || !view.valid(geometry.draws().size()) ||
            view.width!=extent.width || view.height!=extent.height || view.clear!=std::array<float,4>{} ||
            !item.lighting.valid() || item.lighting.preExposure!=1.f)return fail("probe-environment-terrain-frame-view");
        for(const auto& draw:geometry.draws())
        {
            if(!draw.indexCount || draw.indexCount%3 || draw.firstIndex>geometry.indices().size() ||
                draw.indexCount>geometry.indices().size()-draw.firstIndex ||
                draw.materialBatch>=geometry.materialBatchCount())return fail("probe-environment-terrain-range");
            for(std::size_t at=draw.firstIndex;at<static_cast<std::size_t>(draw.firstIndex)+draw.indexCount;++at)
                if(geometry.indices()[at]>=geometry.vertices().size())return fail("probe-environment-terrain-index");
        }
        for(std::size_t material=0;material<geometry.materialBatchCount();++material)
        {
            if(geometry.materialAt(material).validate()!=TerrainCheck::Ready)return fail("probe-environment-terrain-material");
            for(const auto& image:geometry.texturesAt(material))
                if(image.validate()!=TerrainCheck::Ready)return fail("probe-environment-terrain-original-texture");
        }
        counts[0]+=geometry.draws().size();
    }
    for(const auto& item:batch.grass)
    {
        const auto& geometry=item.geometry;const auto& view=item.view;
        if(!geometry.ready() || geometry.identity().frame!=frame || !view.valid(geometry.draws().size()) ||
            view.width!=extent.width || view.height!=extent.height || view.clear!=std::array<float,4>{})
            return fail("probe-environment-grass-frame-view");
        for(const auto& pose:view.matrices)if(!pose.skin.joints.empty())return fail("probe-environment-grass-unexpected-skin");
        for(const auto& draw:geometry.draws())if(!rangeValid(geometry,draw) || draw.skinned ||
            draw.textureIndex>=geometry.textures().size())return fail("probe-environment-grass-range");
        for(const auto& image:geometry.textures())if(image.role!=SkyTextureRole::Environment ||
            image.validate()!=SkyTextureCheck::Ready)return fail("probe-environment-grass-original-texture");
        counts[1]+=geometry.draws().size();
    }
    for(const auto& item:batch.trees)
    {
        const auto& geometry=item.geometry;const auto& view=item.view;
        if(!geometry.ready() || geometry.identity().frame!=frame || !view.valid(geometry.draws().size()) ||
            view.width!=extent.width || view.height!=extent.height || view.clear!=std::array<float,4>{})
            return fail("probe-environment-tree-frame-view");
        for(const auto& draw:geometry.draws())if(!rangeValid(geometry,draw))return fail("probe-environment-tree-range");
        counts[2]+=geometry.draws().size();
    }
    for(unsigned at=0;at<counts.size();++at)
    {
        const auto& pass=batch.pass(static_cast<ProbeEnvironmentFamily>(static_cast<unsigned>(ProbeEnvironmentFamily::Terrain)+at));
        if(!pass.valid() || !pass.observed || pass.explicitlySkipped || pass.captured!=counts[at])
            return fail("probe-environment-world-census");
    }
    std::size_t bytes=0;if(!probeEnvironmentPayload(batch,bytes))return fail("probe-environment-payload-limit");
    return true;
}

inline bool probeEnvironmentBatchValid(const ProbeEnvironmentBatch& batch,
    const ReflectionProbeFaceObservation& observation,std::string* diagnostics=nullptr)
{
    if(diagnostics)diagnostics->clear();
    const auto fail=[&](const char* reason){if(diagnostics)*diagnostics=reason;return false;};
    if(!probeEnvironmentWorldGeometryValid(batch,observation.frame,observation.extent,diagnostics))return false;
    if((observation.phase!=ReflectionProbeSourcePhase::Direct && observation.phase!=ReflectionProbeSourcePhase::Bounce) ||
        !reflectionProbeSourceMatrixValid(observation.projection) || batch.skyDomes.size()>2 || batch.skyBodies.size()>2 ||
        !batch.skyPolicy.valid() || batch.skyPolicy.frameId!=observation.frame ||
        !reflectionProbeSourceSameExtent(batch.skyPolicy.extent,observation.extent) ||
        (batch.skyPolicy.classicMode!=0 && batch.skyPolicy.classicMode!=1))return fail("probe-environment-sky-policy-camera");
    std::array<std::size_t,4> counts{};bool haze=false,cloud=false;int lastBody=-1;
    for(const auto& dome:batch.skyDomes)
    {
        const auto& sample=dome.sample;const bool clouds=sample.parameters.pass==SkyDomePass::Clouds;
        if(sample.frame!=observation.frame || !sample.geometryRevision || !sample.finite() ||
            !sample.effectiveUniforms || !sample.effectiveUniforms->validEncoding() || dome.geometry.empty() ||
            !reflectionProbeSourceMatrixValid(sample.modelView) ||
            !probeEnvironmentSkyProjectionValid(sample.projection,observation.projection))return fail("probe-environment-sky-original-draw");
        if(clouds)
        {
            CloudConstants constants;
            if(cloud || observation.phase!=ReflectionProbeSourcePhase::Bounce || !packCloudConstants(*sample.effectiveUniforms,constants))
                return fail("probe-environment-cloud-phase-or-uniforms");
            cloud=true;
        }
        else
        {
            SkyHazeConstants constants;
            if(haze || cloud || sample.parameters.pass!=SkyDomePass::Haze || !packSkyHazeConstants(*sample.effectiveUniforms,constants))
                return fail("probe-environment-haze-order-or-uniforms");
            haze=true;
        }
        const unsigned first=clouds?3:1,second=clouds?4:2;
        if(!sample.textures[first] || !sample.textures[second] ||
            sample.textures[first]->role!=(clouds?SkyTextureRole::CloudCurrent:SkyTextureRole::Rainbow) ||
            sample.textures[second]->role!=(clouds?SkyTextureRole::CloudNext:SkyTextureRole::Halo))
            return fail("probe-environment-sky-texture-role");
        for(const auto& image:sample.textures)if(image && image->validate()!=SkyTextureCheck::Ready)
            return fail("probe-environment-sky-original-texture");
        for(const auto& geometry:dome.geometry)if(geometry.kind!=SkyGeometryKind::DomeStrip ||
            geometry.validate()!=SkyGeometryResult::Ready)return fail("probe-environment-sky-geometry");
        counts[clouds?3:0]+=dome.geometry.size();
    }
    for(const auto& body:batch.skyBodies)
    {
        const int kind=static_cast<int>(body.geometry.kind);
        if(kind<=lastBody || !validReflectionProbeSourceBody(body,observation.frame))return fail("probe-environment-body-order-or-draw");
        lastBody=kind;++counts[kind+1];
    }
    for(unsigned at=0;at<counts.size();++at)
    {
        const auto& pass=batch.census[at];const bool skipped=at==3 && observation.phase==ReflectionProbeSourcePhase::Direct;
        if(!pass.valid() || pass.captured!=counts[at] || pass.explicitlySkipped!=skipped || pass.observed==skipped)
            return fail("probe-environment-sky-census");
    }
    return true;
}
}
