// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_tree.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace firedodo_native_test
{
inline void runSimpleSkinning(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    using Joint=std::array<float,12>;
    require(validSkinWeights({-.5f,200.5f,109.f,0.f},SkinPalette::maxJoints),
        "packed skinning follows GLSL lower/upper index clamping after fract");
    require(validSkinWeights({.5f,200.f,-20.f,7.f},4),
        "unused skinning lanes do not require populated joints");
    require(!validSkinWeights({.5f,200.5f,0,0},4) &&
        !validSkinWeights({0,1,2,3},4) &&
        !validSkinWeights({.5f,std::numeric_limits<float>::infinity(),0,0},4),
        "active missing joints, zero sums and nonfinite weights remain invalid");
    // Original GLSL mat3x4 packing: three columns with translation in w.
    const std::vector<Joint> glPalette{
        {{1,0,0,-.375f, 0,1,0,0, 0,0,1,0}},
        {{0,1,0,-.375f, -1,0,0,.125f, 0,0,1,.125f}},
        {{2,0,0,-.5f, 0,.5f,0,0, 0,0,1,-.125f}},
        {{1,0,0,-.375f, .25f,1,0,0, 0,.25f,1,0}}};
    std::vector<Joint> glSecondPalette(SkinPalette::maxJoints,
        {{1,0,0,0, 0,1,0,0, 0,0,1,0}});
    glSecondPalette.back()={{.5f,.25f,0,.375f, -.25f,.75f,0,0, 0,0,1,.125f}};
    std::array<std::array<GrassVertex,4>,3> vertices{};
    for(unsigned draw=0;draw<vertices.size();++draw)
    {
        const float radius=draw?.375f:1.f;
        const float z=draw?.125f:.9f;
        vertices[draw][0].position={-radius,-radius,z};
        vertices[draw][1].position={-radius, radius,z};
        vertices[draw][2].position={ radius,-radius,z};
        vertices[draw][3].position={ radius, radius,z};
        for(auto& vertex:vertices[draw])
        {
            vertex.normal={.125f,.25f,1}; vertex.uv={.5f,.5f};
            vertex.color=draw==1?std::array<std::uint8_t,4>{255,128,64,192}:
                (draw==2?std::array<std::uint8_t,4>{64,255,128,128}:
                         std::array<std::uint8_t,4>{64,64,64,0});
            if(draw==1) vertex.weights={.5f,1.5f,2.5f,3.5f}; // sum=2, normalize to 1/4
            if(draw==2) vertex.weights={109.5f,109.5f,109.5f,109.5f};
        }
    }
    vertices[1][0].weights={.5f,1.5f,200.f,-20.f};
    vertices[2][0].weights={-.5f,110.5f,109.5f,109.5f};
    const std::array<std::uint32_t,6> indices{0,2,1,2,3,1};
    SkyTextureSnapshot texture; texture.resource=907; texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::SRGBA8; texture.u=texture.v=SkyTextureWrap::Clamp;
    texture.filter=SkyTextureFilter::Point; texture.mips={{1,1,{255,255,255,0}}};
    texture.revision=skyTextureContentRevision(texture);
    std::array<GrassDrawSource,3> sources;
    GrassFrameView view; view.width=view.height=32; view.matrices.resize(3);
    for(unsigned draw=0;draw<sources.size();++draw)
    {
        auto& source=sources[draw]; source.resource=911+draw; source.revision=1;
        source.vertices=vertices[draw].data(); source.vertexCount=4;
        source.indices=indices.data(); source.indexCount=6; source.texture=&texture;
        source.skinned=draw!=0;
        auto& matrices=view.matrices[draw];
        matrices.modelView={1,0,0,.0625f, 0,.75f,.125f,-.0625f, 0,0,1,0, 0,0,0,1};
        matrices.normalTransform={1,0,0,0, 0,1,0,0, 0,0,1,0};
        if(!draw) matrices.modelViewProjection={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        else
        {
            const std::array<float,16> glProjection{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
            matrices.modelViewProjection=treeClipFromOpenGL(glProjection);
            for(const auto& glJoint:draw==1?glPalette:glSecondPalette)
                matrices.skin.joints.push_back(skinJointFromOpenGL(glJoint));
        }
    }
    GrassSnapshot snapshot;
    require(snapshot.capture({919,929,937,941},sources.data(),sources.size())==GrassCheck::Ready,
        "mixed static/rigged geometry owns packed four-joint weights");
    auto diagnosticVertices=vertices;
    auto diagnosticSources=sources;
    for(unsigned draw=0;draw<sources.size();++draw)
        diagnosticSources[draw].vertices=diagnosticVertices[draw].data();
    GrassSnapshot diagnosticSnapshot;
    const auto expectDiagnostic=[&](const char* attribute,std::size_t sourceDraw,
        std::size_t element,std::size_t component,float value)
    {
        GrassCaptureDiagnostic detail;
        require(diagnosticSnapshot.capture({919,929,937,941},diagnosticSources.data(),
            diagnosticSources.size(),&detail)==GrassCheck::InvalidData && !diagnosticSnapshot.ready(),
            "invalid snapshot rejects atomically with field diagnostics");
        require(std::strcmp(detail.attribute,attribute)==0 && detail.sourceDraw==sourceDraw &&
            detail.element==element && detail.component==component &&
            ((std::isnan(value) && std::isnan(detail.value)) || detail.value==value),
            "snapshot diagnostics locate the exact source, element, component and value");
    };
    const float infinity=std::numeric_limits<float>::infinity();
    diagnosticSources[1].model[3]=infinity;
    expectDiagnostic("model",1,0,3,infinity);
    diagnosticSources[1].model=sources[1].model;
    diagnosticSources[2].textureMatrix[7]=infinity;
    expectDiagnostic("texture-matrix",2,0,7,infinity);
    diagnosticSources[2].textureMatrix=sources[2].textureMatrix;
    diagnosticSources[1].alphaCutoff=-1;
    expectDiagnostic("alpha-cutoff",1,0,0,-1);
    diagnosticSources[1].alphaCutoff=sources[1].alphaCutoff;
    diagnosticSources[2].indexCount=5;
    expectDiagnostic("triangle-index-count",2,0,0,5);
    diagnosticSources[2].indexCount=sources[2].indexCount;
    std::array<std::pair<const char*,float*>,4> invalidAttributes{{
        {"position",&diagnosticVertices[1][2].position[1]},
        {"normal",&diagnosticVertices[1][2].normal[1]},
        {"uv",&diagnosticVertices[1][2].uv[1]},
        {"weights",&diagnosticVertices[1][2].weights[1]}}};
    for(const auto& field:invalidAttributes)
    {
        const auto original=*field.second;
        *field.second=std::numeric_limits<float>::quiet_NaN();
        expectDiagnostic(field.first,1,2,1,*field.second);
        *field.second=original;
    }
    diagnosticVertices[1][2].weights={0,1,2,3};
    expectDiagnostic("skin-weights",1,2,4,0);
    diagnosticVertices[1][2].weights=vertices[1][2].weights;
    auto invalidIndices=indices; invalidIndices[4]=9;
    diagnosticSources[2].indices=invalidIndices.data();
    expectDiagnostic("index",2,4,0,9);
    diagnosticSources[2].indices=indices.data();
    GrassCaptureDiagnostic resetDetail; resetDetail.attribute="previous-error";
    require(diagnosticSnapshot.capture({919,929,937,941},diagnosticSources.data(),
        diagnosticSources.size(),&resetDetail)==GrassCheck::Ready &&
        std::strcmp(resetDetail.attribute,"none")==0,"successful capture clears previous field diagnostics");
    // Independent reference uses the GLSL columns directly. It does not call
    // the native palette converter or the HLSL-equivalent row blending helper.
    const auto glSkinPoint=[](const GrassVertex& vertex,const std::vector<Joint>& palette,
        const std::array<float,3>& point)
    {
        std::array<float,3> result{}; float sum=0;
        for(float packed:vertex.weights) sum+=packed-std::floor(packed);
        for(unsigned influence=0;influence<4;++influence)
        {
            const auto packed=vertex.weights[influence];
            const auto weight=(packed-std::floor(packed))/sum;
            if(weight==0) continue;
            // The GLSL shader clamps against MAX_JOINTS_PER_MESH_OBJECT,
            // independently of the number of matrices uploaded this draw.
            const auto index=static_cast<std::size_t>(std::max(0.f,
                std::min(std::floor(packed),static_cast<float>(SkinPalette::maxJoints-1))));
            const auto& joint=palette[index];
            for(unsigned row=0;row<3;++row)
                result[row]+=weight*(joint[row]*point[0]+joint[4+row]*point[1]+joint[8+row]*point[2]+joint[row*4+3]);
        }
        return result;
    };
    const auto eyePoint=[](const std::array<float,16>& matrix,const std::array<float,3>& point)
    {
        std::array<float,3> result{};
        for(unsigned row=0;row<3;++row)
            result[row]=matrix[row*4]*point[0]+matrix[row*4+1]*point[1]+matrix[row*4+2]*point[2]+matrix[row*4+3];
        return result;
    };
    auto referenceVertices=vertices;
    auto referenceView=view;
    for(unsigned draw=1;draw<vertices.size();++draw)
    {
        const auto& palette=draw==1?glPalette:glSecondPalette;
        for(unsigned vertex=0;vertex<4;++vertex)
        {
            const auto& input=vertices[draw][vertex];
            const auto eye=eyePoint(view.matrices[draw].modelView,glSkinPoint(input,palette,input.position));
            auto endpoint=input.position;
            for(unsigned axis=0;axis<3;++axis) endpoint[axis]+=input.normal[axis];
            endpoint=eyePoint(view.matrices[draw].modelView,glSkinPoint(input,palette,endpoint));
            referenceVertices[draw][vertex].position=eye;
            for(unsigned axis=0;axis<3;++axis) referenceVertices[draw][vertex].normal[axis]=endpoint[axis]-eye[axis];
        }
        referenceView.matrices[draw].skin.joints.clear();
    }
    auto referenceSources=sources;
    for(unsigned draw=0;draw<sources.size();++draw)
    {
        referenceSources[draw].vertices=referenceVertices[draw].data();
        referenceSources[draw].skinned=false;
    }
    GrassSnapshot reference;
    require(reference.capture({919,947,953,967},referenceSources.data(),referenceSources.size())==GrassCheck::Ready,
        "independent GLSL CPU skinning reference");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    GrassRenderer renderer,referenceRenderer; std::string diagnostics;
    require(SUCCEEDED(renderer.create(device,queue,config,snapshot,&diagnostics,TexturedMeshMode::OpaqueSimple)) &&
        SUCCEEDED(referenceRenderer.create(device,queue,config,reference,&diagnostics,TexturedMeshMode::OpaqueSimple)),
        "native skinning and CPU-reference renderers");
    require(SUCCEEDED(renderer.record(snapshot,view)),"GPU skinning records mixed static/two-palette geometry");
    std::array<CloudReadback,3> actual,expected; CloudReadback actualDepth,expectedDepth;
    const auto recordReads=[&](GrassRenderer& producer,std::array<CloudReadback,3>& reads,CloudReadback& depth)
    {
        for(unsigned plane=0;plane<reads.size();++plane)
            require(SUCCEEDED(reads[plane].create(device,producer.output(plane),32,32)) &&
                SUCCEEDED(reads[plane].record(producer.readbackCommands(),producer.output(plane))),"skinning MRT readback");
        require(SUCCEEDED(depth.create(device,producer.depthOutput(),32,32)) &&
            SUCCEEDED(depth.record(producer.readbackCommands(),producer.depthOutput())),"skinning depth readback");
    };
    TerrainOutputSnapshot output;
    require(SUCCEEDED(renderer.snapshot(output)),"rigged output retains immutable native G-buffer");
    recordReads(renderer,actual,actualDepth);
    Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))) &&
        SUCCEEDED(queue->Wait(gate.Get(),1)) && SUCCEEDED(renderer.submit()),"skinning queue held before palette consumption");
    auto changedView=view;
    for(auto& joint:changedView.matrices[1].skin.joints) joint[3]+=.25f;
    require(renderer.record(snapshot,changedView)==E_PENDING,"in-flight palette cannot be replaced");
    // Destroy caller palettes while the GPU is deliberately blocked.
    auto retainedView=view;
    view.matrices.clear();
    require(SUCCEEDED(gate->Signal(1)) && SUCCEEDED(renderer.wait(30000)),"owned palette survives caller mutation and retirement");
    require(SUCCEEDED(referenceRenderer.record(reference,referenceView)),"independent reference raster records");
    recordReads(referenceRenderer,expected,expectedDepth);
    require(SUCCEEDED(referenceRenderer.submit()) && SUCCEEDED(referenceRenderer.wait(30000)),"reference retirement");
    for(unsigned plane=0;plane<actual.size();++plane)
    {
        std::vector<float> a,b;
        require(SUCCEEDED(actual[plane].copyRgba32f(a)) && SUCCEEDED(expected[plane].copyRgba32f(b)) && a.size()==b.size(),
            "GPU and GLSL reference color/normal readback");
        for(std::size_t value=0;value<a.size();++value)
            require(std::isfinite(a[value]) && std::fabs(a[value]-b[value])<(plane==2?.000032f:.00001f),
                "GPU skinning matches independent GLSL position and normal semantics");
    }
    std::vector<float> a,b;
    require(SUCCEEDED(actualDepth.copyR32f(a)) && SUCCEEDED(expectedDepth.copyR32f(b)) && a.size()==b.size(),"GPU skinning depth reference");
    unsigned riggedPixels=0;
    for(std::size_t pixel=0;pixel<a.size();++pixel)
    {
        require(std::fabs(a[pixel]-b[pixel])<.000001f,"GPU skinning depth matches GLSL reference");
        if(a[pixel]<.8f) ++riggedPixels;
    }
    require(riggedPixels>20,"both posed meshes produce nonempty foreground geometry");
    Frame frame; frame.number=919; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner owner; TerrainSceneInput sceneInput;
    require(owner.adopt(std::move(output),frame,{32,32},sceneInput,Opaque),"skinned geometry adopts exact native opaque scene coverage");
    auto invalid=retainedView; invalid.matrices[1].skin.joints.clear();
    require(renderer.record(snapshot,invalid)==E_INVALIDARG,"skinned draw rejects missing palette");
    invalid=retainedView; invalid.matrices[1].skin.joints[0][0]=std::numeric_limits<float>::infinity();
    require(renderer.record(snapshot,invalid)==E_INVALIDARG,"skinned draw rejects nonfinite palette");
    invalid=retainedView; invalid.matrices[2].skin.joints.push_back(glPalette[0]);
    require(renderer.record(snapshot,invalid)==E_INVALIDARG,"skinned draw rejects more than 110 joints");
    auto badVertices=vertices;
    for(auto& vertex:badVertices[1]) vertex.weights={7.5f,7.5f,7.5f,7.5f};
    auto badSources=sources; badSources[1].vertices=badVertices[1].data(); GrassSnapshot bad;
    require(bad.capture({919,971,977,983},badSources.data(),badSources.size())==GrassCheck::Ready &&
        renderer.record(bad,retainedView)==E_INVALIDARG,"unpopulated joint reference rejects before GPU submission");
    for(auto& vertex:badVertices[1]) vertex.weights={0,1,2,3};
    require(bad.capture({919,971,977,983},badSources.data(),badSources.size())==GrassCheck::InvalidData && !bad.ready(),
        "zero weight sum rejects atomically");
    require(SUCCEEDED(renderer.record(snapshot,changedView)),"animated pose updates without changing geometry");
    CloudReadback animatedDepth;
    require(SUCCEEDED(animatedDepth.create(device,renderer.depthOutput(),32,32)) &&
        SUCCEEDED(animatedDepth.record(renderer.readbackCommands(),renderer.depthOutput())) &&
        SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
        renderer.resourceBuilds()==1 && renderer.targetGenerations()==1,"animation reuses native mesh and target resources");
    std::vector<float> animated;
    require(SUCCEEDED(animatedDepth.copyR32f(animated)) && animated!=a,"changed palette moves native raster geometry");
    std::cout<<"[PASS] Native GPU skinning: normalized influences, GLSL index clamp and empty lanes, matrix/normal/depth parity, two palettes, owned in-flight lifetime, pose updates and exact snapshot field diagnostics"<<std::endl;
}
}
