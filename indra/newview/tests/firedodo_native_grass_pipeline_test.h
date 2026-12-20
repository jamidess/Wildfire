// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_terrain_deferred_scene.h"
#include "../firedodo_native_terrain_lighting.h"

#include <array>
#include <iostream>

namespace firedodo_native_test
{
inline firedodo_native::GrassSnapshot grassRasterFixture()
{
    using namespace firedodo_native;
    std::array<GrassVertex,4> vertices{};
    vertices[0].position={-1.f,-1.f,.5f}; vertices[0].normal={0,0,1}; vertices[0].uv={0,1};
    vertices[1].position={-1.f, 1.f,.5f}; vertices[1].normal={0,0,1}; vertices[1].uv={0,0};
    vertices[2].position={ 1.f,-1.f,.5f}; vertices[2].normal={0,0,1}; vertices[2].uv={1,1};
    vertices[3].position={ 1.f, 1.f,.5f}; vertices[3].normal={0,0,1}; vertices[3].uv={1,0};
    for(auto& vertex:vertices) vertex.color={128,255,64,255};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot texture; texture.resource=701; texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::SRGBA8; texture.u=texture.v=SkyTextureWrap::Clamp;
    texture.filter=SkyTextureFilter::Point; texture.mips={{1,1,{128,64,255,255}}};
    texture.revision=skyTextureContentRevision(texture);
    GrassDrawSource draw; draw.resource=711; draw.revision=719;
    draw.vertices=vertices.data(); draw.vertexCount=vertices.size();
    draw.indices=indices.data(); draw.indexCount=indices.size(); draw.texture=&texture;
    for(unsigned diagonal=0;diagonal<4;++diagonal)
        draw.model[diagonal*5]=draw.textureMatrix[diagonal*5]=1.f;
    GrassSnapshot snapshot;
    require(snapshot.capture({727,733,739,743},&draw,1)==GrassCheck::Ready,
        "grass raster complete fixture");
    return snapshot;
}

inline void runGrassRenderer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    const auto source=grassRasterFixture();
    GrassFrameView view; view.width=view.height=16;
    GrassDrawMatrices matrices;
    for(unsigned diagonal=0;diagonal<4;++diagonal)
    {
        matrices.modelViewProjection[diagonal*5]=1.f;
        matrices.modelView[diagonal*5]=1.f;
    }
    matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1.f;
    view.matrices.push_back(matrices);
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    GrassRenderer renderer; std::string diagnostics;
    require(SUCCEEDED(renderer.create(device,queue,config,source,&diagnostics)),
        "persistent grass renderer creation");
    std::array<CloudReadback,3> readbacks{}; CloudReadback depth;
    require(SUCCEEDED(renderer.record(source,view)),"persistent grass renderer record");
    TerrainOutputSnapshot output;
    require(SUCCEEDED(renderer.snapshot(output)),"persistent grass renderer deep output snapshot");
    for(unsigned index=0;index<readbacks.size();++index)
        require(SUCCEEDED(readbacks[index].create(device,renderer.output(index),view.width,view.height)) &&
            SUCCEEDED(readbacks[index].record(renderer.readbackCommands(),renderer.output(index))),
            "persistent grass renderer MRT readback");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),view.width,view.height)) &&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),
        "persistent grass renderer depth readback");
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),
        "persistent grass renderer submit and retirement");
    std::array<CloudReadbackStats,3> stats{}; CloudReadbackStats depthStats;
    for(unsigned index=0;index<stats.size();++index)
        require(SUCCEEDED(readbacks[index].inspect(stats[index])) && stats[index].finite,
            "persistent grass renderer finite MRT output");
    require(SUCCEEDED(depth.inspect(depthStats)) && depthStats.finite &&
        stats[0].nonzeroPixels>0 && stats[1].nonzeroPixels==0 &&
        stats[2].nonzeroPixels>0 && depthStats.nonzeroPixels>0,
        "grass raster owns colored diffuse, zero specular, encoded normal and depth");
    require(!renderer.poisoned() && renderer.resourceBuilds()==1 &&
        renderer.targetGenerations()==1,
        "grass renderer retires private resources without rebuild");
    Frame frame; frame.number=source.identity().frame; frame.reset=Reset::FirstFrame;
    frame.preExposure=1.f; const Extent extent={view.width,view.height};
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,extent,input,Opaque|Alpha),
        "grass output adopts into Opaque|Alpha scene-owned G-buffer generation");
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),
        "grass lighting command context");
    TerrainDeferredSceneFrame scene;
    require(SUCCEEDED(scene.record(device,commands.list(),input)),
        "grass scene-owned shader-readable G-buffer");
    TerrainLightingParameters parameters; parameters.lightDirection={{0.f,0.f,1.f}};
    parameters.sunlight={{1.f,.8f,.6f}}; parameters.ambient={{.1f,.1f,.1f}};
    TerrainSunShadowSnapshot sunShadow; sunShadow.extent=extent;
    sunShadow.texels.assign(std::size_t(extent.width)*extent.height,.75f);
    TerrainAmbientOcclusionSnapshot ambientOcclusion; ambientOcclusion.extent=extent;
    ambientOcclusion.texels.assign(std::size_t(extent.width)*extent.height,.8f);
    TerrainPointLightSnapshot pointLights; TerrainPointLight pointLight;
    pointLight.positionEye={{0.f,0.f,1.f}}; pointLight.radius=10.f;
    pointLight.colorLinear={{.25f,.125f,.0625f}}; pointLight.falloff=.5f;
    pointLights.lights.push_back(pointLight);
    TerrainSpotLightSnapshot spotLights; TerrainSpotLight spotLight;
    spotLight.positionEye={{0.f,0.f,1.f}}; spotLight.radius=10.f;
    spotLight.colorLinear={{.125f,.25f,.0625f}}; spotLight.falloff=.5f;
    spotLight.ambiance=.1f; spotLight.projectorParameters={{1.f,9.f,0.f,-1.f}};
    spotLights.lights.push_back(spotLight);
    spotLights.projector.resource=751; spotLights.projector.role=SkyTextureRole::Environment;
    spotLights.projector.format=SkyTextureFormat::SRGBA8;
    spotLights.projector.u=spotLights.projector.v=SkyTextureWrap::Clamp;
    spotLights.projector.filter=SkyTextureFilter::Point;
    spotLights.projector.mips={{1,1,{255,255,255,255}}};
    spotLights.projector.revision=skyTextureContentRevision(spotLights.projector);
    TerrainLightingDiagnosticFrame lighting;
    require(SUCCEEDED(lighting.record(device,commands.list(),scene,parameters,&diagnostics,
        &sunShadow,&ambientOcclusion,&pointLights,&spotLights)) &&
        lighting.coverage()==(Opaque|Alpha),"grass atmospheric lighting record");
    TerrainLitSceneInput grassInput;
    require(grassInput.bind(lighting,scene) && grassInput.valid() &&
        grassInput.coverage()==(Opaque|Alpha),
        "fully relit grass binds one exact Opaque|Alpha scene generation");
    TerrainLitSceneInput terrainInput,treeInput,secondTreeInput;
    require(terrainInput.bind(lighting,scene) && treeInput.bind(lighting,scene) &&
        secondTreeInput.bind(lighting,scene),"grass fixture creates independent ordered views");
    LitSceneLayerSet vegetationScene;
    require(vegetationScene.add(terrainInput) && vegetationScene.add(treeInput) &&
        vegetationScene.add(secondTreeInput) && vegetationScene.add(grassInput) &&
        vegetationScene.valid() && vegetationScene.count()==4 &&
        vegetationScene.coverage()==(Opaque|Alpha),
        "terrain-tree-tree-grass ordering reserves one geometry layer for static simple objects");
    CloudReadback lit;
    require(SUCCEEDED(lit.create(device,lighting.color(),view.width,view.height)) &&
        SUCCEEDED(lit.record(commands.list(),lighting.color())) &&
        SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),
        "grass lighting submission and retirement");
    CloudReadbackStats litStats;
    require(SUCCEEDED(lit.inspect(litStats)) && litStats.finite && litStats.nonzeroPixels>0,
        "grass shadow, SSAO, point and projector lighting produces finite nonempty HDR output");
    std::cout<<"[PASS] Native grass raster: vertex tint, alpha mask, owned texture, full deferred relighting and bounded scene layering"
        <<std::endl;
}
}
