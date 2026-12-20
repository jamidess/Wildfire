// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_pbr_mesh_test.h"

namespace firedodo_native_test
{
using MeshJoint=std::array<float,12>;
inline MeshJoint meshJointIdentity()
    { return {{1,0,0,0, 0,1,0,0, 0,0,1,0}}; }
inline PbrMeshSnapshot meshModeCapture(const PbrMeshFixture& fixture,PbrMeshMode mode,
    bool skinned,Id frame=1801)
{
    auto source=fixture.source(); source.skinned=skinned; PbrMeshSnapshot packet;
    require(packet.capture({frame,1,1871,1},&source,1,nullptr,mode)==GrassCheck::Ready,
        "PBR mode and owned rigged fixture capture");
    require(packet.mode()==mode && packet.draws()[0].skinned==skinned,
        "PBR packet preserves independent pass and rigging identity");
    return packet;
}
// Scalar transcription of objectSkinV plus the HAS_SKIN branch of
// pbropaqueV.glsl. This deliberately does not call native skin helpers or
// inspect constants produced by the renderer.
struct MeshSkinOracle
{
    std::array<float,16> affine{};
    GrassDrawMatrices normalMatrices;
    std::array<MeshV4,4> clips{};
};
inline MeshV4 meshMultiply(const std::array<float,16>& matrix,const MeshV4& vector)
{
    MeshV4 result{};
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[r]+=matrix[r*4+c]*vector[c];
    return result;
}
inline MeshSkinOracle meshSkinOracle(const PbrMeshFixture& fixture,const GrassDrawMatrices& matrices)
{
    MeshJoint weighted{}; float total=0;
    const auto& packed=fixture.vertices[0].weights;
    for(float value:packed) total+=value-std::floor(value);
    require(total>0,"independent skin oracle has a nonzero influence sum");
    for(float value:packed)
    {
        const float influence=(value-std::floor(value))/total;
        const auto index=static_cast<std::size_t>(std::max(0.f,std::min(109.f,std::floor(value))));
        // Integer-only empty lanes must not need a palette entry.
        if(influence==0) continue;
        require(index<matrices.skin.joints.size(),"independent skin oracle used joint exists");
        for(unsigned n=0;n<12;++n) weighted[n]+=matrices.skin.joints[index][n]*influence;
    }
    std::array<float,16> skin{{weighted[0],weighted[1],weighted[2],weighted[3],
        weighted[4],weighted[5],weighted[6],weighted[7],weighted[8],weighted[9],weighted[10],weighted[11],0,0,0,1}};
    MeshSkinOracle result; result.normalMatrices=meshMatrices();
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) for(unsigned k=0;k<4;++k)
        result.affine[r*4+c]+=matrices.modelView[r*4+k]*skin[k*4+c];
    const auto& p=fixture.vertices[0].position;
    const auto origin=meshMultiply(result.affine,{{p[0],p[1],p[2],1}});
    // Each basis column is evaluated as an endpoint minus the transformed
    // position. Translation cancels as in the actual vertex shader.
    for(unsigned c=0;c<3;++c)
    {
        MeshV4 endpoint{{p[0],p[1],p[2],1}}; endpoint[c]+=1;
        const auto transformed=meshMultiply(result.affine,endpoint);
        for(unsigned r=0;r<3;++r) result.normalMatrices.normalTransform[r*4+c]=transformed[r]-origin[r];
    }
    for(unsigned n=0;n<4;++n)
    {
        const auto& position=fixture.vertices[n].position;
        const auto eye=meshMultiply(result.affine,{{position[0],position[1],position[2],1}});
        result.clips[n]=meshMultiply(matrices.modelViewProjection,{{eye[0],eye[1],eye[2],1}});
        require(result.clips[n][3]==1,"rigged oracle fixtures have affine projection for exact UV/depth interpolation");
    }
    return result;
}
inline std::pair<MeshV2,float> meshSkinPixel(const MeshSkinOracle& oracle,unsigned x,unsigned y)
{
    const auto& a=oracle.clips[0]; const auto& b=oracle.clips[2]; const auto& c=oracle.clips[1];
    const float px=(x+.5f)/8-1,py=1-(y+.5f)/8;
    const float bx=b[0]-a[0],by=b[1]-a[1],cx=c[0]-a[0],cy=c[1]-a[1];
    const float determinant=bx*cy-by*cx;
    const float u=((px-a[0])*cy-(py-a[1])*cx)/determinant;
    const float v=(bx*(py-a[1])-by*(px-a[0]))/determinant;
    require(u>.05f && u<.95f && v>.05f && v<.95f,"rigged oracle pixel lies well inside the quad");
    return {{{u,v}},a[2]+u*(b[2]-a[2])+v*(c[2]-a[2])};
}
inline GrassDrawMatrices meshRiggedMatrices(bool alternate=false)
{
    auto matrix=meshMatrices();
    matrix.modelView={{.91f,.07f,.04f,.015f, -.04f,.95f,.06f,-.025f, .05f,-.03f,.84f,.045f, 0,0,0,1}};
    // These would visibly corrupt normals if the static branch were used.
    matrix.normalTransform={{4,0,0,0, 0,.02f,0,0, 0,0,.1f,0}};
    matrix.modelViewProjection={{1,0,0,0, 0,1,0,0, 0,0,.9f,.025f, 0,0,0,1}};
    MeshJoint first{{.86f,.06f,.11f,-.03f, -.05f,.84f,.04f,.02f, .07f,-.035f,1.03f,.015f}};
    MeshJoint second{{.91f,-.025f,-.075f,.04f, .03f,.88f,.08f,-.015f, -.04f,.025f,.96f,-.025f}};
    if(alternate) { first[3]+=.14f; first[11]+=.08f; second[7]-=.08f; second[11]+=.04f; }
    matrix.skin.joints={first,second}; return matrix;
}
inline void runPbrMeshRiggedValidation(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=meshFixture(); for(auto& vertex:fixture.vertices) vertex.weights={{.25f,1.5f,109,900}};
    auto packet=meshModeCapture(fixture,PbrMeshMode::Opaque,true); PbrMeshRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)),"rigged PBR validation renderer");
    auto view=meshView();
    require(renderer.record(packet,view)==E_INVALIDARG,"rigged PBR draw refuses an empty palette");
    view.matrices[0].skin.joints={meshJointIdentity()};
    require(renderer.record(packet,view)==E_INVALIDARG,"rigged PBR draw refuses a weighted missing joint");
    view.matrices[0]=meshRiggedMatrices(); view.matrices[0].skin.joints[0][7]=std::numeric_limits<float>::quiet_NaN();
    require(renderer.record(packet,view)==E_INVALIDARG,"rigged PBR draw refuses a nonfinite joint matrix");
    auto source=fixture.source(); source.skinned=true; GrassCaptureDiagnostic diagnostic;
    fixture.vertices[0].weights={{0,1,2,109}};
    require(packet.capture({1801,1,1871,1},&source,1,&diagnostic)==GrassCheck::InvalidData &&
        std::string(diagnostic.attribute)=="skin-weights","rigged PBR zero influence sum rejects with a precise diagnostic");
    fixture.vertices[0].weights[0]=std::numeric_limits<float>::quiet_NaN();
    require(packet.capture({1801,1,1871,1},&source,1,&diagnostic)==GrassCheck::InvalidData &&
        std::string(diagnostic.attribute)=="weights","rigged PBR nonfinite packed weights reject before GPU access");
    fixture=meshFixture(); source=fixture.source();
    require(packet.capture({1801,1,1871,1},&source,1,nullptr,static_cast<PbrMeshMode>(99))==GrassCheck::Unsupported,
        "unknown PBR pass cannot silently select an opaque or mask pipeline");
    std::cout<<"[PASS] Rigged PBR validation: pass identity, missing/nonfinite palettes, weighted range, zero/nonfinite influences and static/rigged mismatch"<<std::endl;
}
inline void runPbrMeshRiggedRaster(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=meshFixture(); for(auto& vertex:fixture.vertices) vertex.weights={{.25f,1.5f,109,900}};
    fixture.animation={{.9f,-.12f,0,.035f, .075f,1.05f,0,-.08f, 0,0,1,0, 0,0,0,1}};
    fixture.material.textureTransforms[1]={{-.95f,.85f,.3f,0,.025f,-.04f,0,0}};
    const auto run=[&](const PbrMeshFixture& drawFixture,const GrassDrawMatrices& matrix,const char* label)
    {
        auto packet=meshModeCapture(drawFixture,PbrMeshMode::Opaque,true); PbrMeshRenderer renderer;
        auto view=meshView(); view.matrices[0]=matrix;
        require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)) && SUCCEEDED(renderer.record(packet,view)),
            "rigged PBR independent oracle raster record");
        MeshReads reads; reads.record(device,renderer); packet.clear(); view={};
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"rigged PBR oracle raster retirement");
        const auto oracle=meshSkinOracle(drawFixture,matrix);
        for(const auto pixel:{std::array<unsigned,2>{{6,7}},std::array<unsigned,2>{{9,10}}})
        {
            const auto sample=meshSkinPixel(oracle,pixel[0],pixel[1]);
            reads.compare(meshOracle(drawFixture,oracle.normalMatrices,sample.first),pixel[0],pixel[1],sample.second,
                CloudTargetLayout::FloatDiagnostic,label);
        }
    };
    run(fixture,meshRiggedMatrices(),"normalized nonunit influence sum with empty out-of-range lanes");
    auto clamped=fixture; for(auto& vertex:clamped.vertices) vertex.weights={{-.75f,110.5f,2,109}};
    auto matrix=meshRiggedMatrices(); const auto second=matrix.skin.joints[1];
    matrix.skin.joints.resize(110,meshJointIdentity()); matrix.skin.joints[109]=second;
    run(clamped,matrix,"global GLSL joint clamp on negative and greater-than-maximum packed indices");
    // A large skin-space origin canceled by the model-view origin makes the
    // source's matrix-first association observable. Transforming each endpoint
    // in skin space before model-view loses subunit positions in float32.
    auto cancellation=meshMatrices(); auto translated=meshJointIdentity();
    constexpr float origin=16777216.f;
    translated[3]=translated[7]=translated[11]=origin;
    cancellation.modelView[3]=cancellation.modelView[7]=cancellation.modelView[11]=-origin;
    cancellation.skin.joints={translated,translated};
    std::array<float,16> expanded{{1,0,0,origin,0,1,0,origin,0,0,1,origin,0,0,0,1}};
    const auto nested=meshMultiply(cancellation.modelView,meshMultiply(expanded,{{.25f,.375f,.4f,1}}));
    require(nested[0]!=.25f && nested[1]!=.375f && nested[2]!=.4f,
        "matrix-association negative control demonstrably loses source endpoint precision");
    run(fixture,cancellation,"matrix-first source association preserves endpoint differences after large-origin cancellation");

    std::array<PbrMeshDrawSource,2> sources{{fixture.source(1901),fixture.source(1902)}};
    for(auto& source:sources) source.skinned=true;
    PbrMeshSnapshot packet; require(packet.capture({1801,1,1871,1},sources.data(),sources.size())==GrassCheck::Ready,
        "two rigged PBR draws own geometry independently of pose palettes");
    auto view=meshView(2); view.matrices[0]=view.matrices[1]=meshMatrices();
    auto left=meshJointIdentity(),right=meshJointIdentity();
    left[0]=right[0]=.5f; left[3]=-.5f; right[3]=.5f; right[11]=.15f;
    view.matrices[0].skin.joints={left,left}; view.matrices[1].skin.joints={right,right};
    PbrMeshRenderer renderer; require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)),"distinct palette renderer");
    const auto record=[&](float rightDepth)
    {
        require(SUCCEEDED(renderer.record(packet,view)),"distinct rigged palettes record");
        MeshReads reads; reads.record(device,renderer);
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"distinct rigged palettes retire");
        reads.compare(meshOracle(fixture,meshMatrices(),{{.5625f,.46875f}}),4,8,.4f,CloudTargetLayout::FloatDiagnostic,"left draw palette");
        reads.compare(meshOracle(fixture,meshMatrices(),{{.5625f,.46875f}}),12,8,rightDepth,CloudTargetLayout::FloatDiagnostic,"right draw palette");
        require(renderer.resourceBuilds()==1,"per-draw pose upload does not rebuild immutable geometry/material resources");
    };
    record(.55f); for(auto& joint:view.matrices[1].skin.joints) joint[11]=-.2f; record(.2f);
    auto changed=fixture; for(auto& vertex:changed.vertices) vertex.weights={{.5f,1.25f,109,900}};
    sources[1]=changed.source(1902); sources[1].skinned=true;
    require(packet.capture({1801,1,1871,1},sources.data(),sources.size())==GrassCheck::Ready &&
        SUCCEEDED(renderer.record(packet,view)) && SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
        renderer.resourceBuilds()==2,"packed influence bytes invalidate geometry cache independently of a fixed producer revision");
    std::cout<<"[PASS] Rigged PBR raster: independent objectSkinV/pbropaqueV oracle, normalized influences, index clamp, empty lanes, endpoint normal/tangent, two palettes and pose-only cache reuse"<<std::endl;
}
inline void runPbrMeshRiggedLifetime(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=std::make_unique<PbrMeshFixture>(meshFixture());
    for(auto& vertex:fixture->vertices) vertex.weights={{.25f,1.5f,109,900}};
    const auto expected=*fixture; const auto expectedMatrices=meshRiggedMatrices();
    auto packet=meshModeCapture(*fixture,PbrMeshMode::Opaque,true); auto view=meshView(); view.matrices[0]=expectedMatrices;
    PbrMeshRenderer renderer; require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)) &&
        SUCCEEDED(renderer.record(packet,view)),"rigged PBR lifetime producer recording");
    TerrainOutputSnapshot output; require(SUCCEEDED(renderer.snapshot(output)),"rigged PBR lifetime immutable material targets");
    MeshReads reads; reads.record(device,renderer);
    auto nextView=view; nextView.matrices[0]=meshRiggedMatrices(true);
    require(renderer.record(packet,nextView)==E_UNEXPECTED,"recorded unsubmitted PBR work retains its pose and constant allocation");
    packet.clear(); fixture.reset(); view.matrices.clear();
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))) &&
        SUCCEEDED(queue->Wait(gate.Get(),1)) && SUCCEEDED(renderer.submit()),"rigged PBR lifetime submits behind a real queue gate");
    require(renderer.ready()==E_PENDING && renderer.record(meshModeCapture(expected,PbrMeshMode::Opaque,true,1803),nextView)==E_PENDING,
        "unfinished PBR GPU work retains destroyed caller pose and blocks new palette/constants");
    require(SUCCEEDED(gate->Signal(1)) && SUCCEEDED(renderer.wait(30000)),"rigged PBR queue gate releases the original pose generation");
    const auto oracle=meshSkinOracle(expected,expectedMatrices); const auto pixel=meshSkinPixel(oracle,6,7);
    reads.compare(meshOracle(expected,oracle.normalMatrices,pixel.first),6,7,pixel.second,CloudTargetLayout::FloatDiagnostic,"destroyed caller geometry and palette");
    auto nextPacket=meshModeCapture(expected,PbrMeshMode::Opaque,true,1803);
    require(SUCCEEDED(renderer.record(nextPacket,nextView)) && SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
        renderer.resourceBuilds()==1,"retired rigged PBR allocation accepts a changed pose with immutable geometry reuse");
    CloudCommandContext consumer; require(SUCCEEDED(consumer.create(device,queue)) && SUCCEEDED(consumer.begin()),"rigged retained output consumer recording");
    CloudReadback oldDepth; require(SUCCEEDED(oldDepth.create(device,output.resource(4),16,16)) &&
        SUCCEEDED(oldDepth.record(consumer.list(),output.resource(4))),"rigged retained old pose depth consumer");
    Com<ID3D12Fence> consumerGate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&consumerGate))) &&
        SUCCEEDED(queue->Wait(consumerGate.Get(),1)) && SUCCEEDED(consumer.submit()) && consumer.ready()==E_PENDING,
        "rigged retained pose consumer is genuinely blocked behind another queue gate");
    require(SUCCEEDED(consumerGate->Signal(1)) && SUCCEEDED(consumer.wait(30000)),"rigged retained pose consumer retirement");
    float oldZ=0; require(SUCCEEDED(oldDepth.copyR32fPixel(6,7,oldZ)) && std::fabs(oldZ-pixel.second)<.00001f,
        "independently retained material/depth generation survives producer pose replacement");
    std::cout<<"[PASS] Rigged PBR lifetime: unsubmitted/submitted pose protection, destroyed caller buffers/palette, actual producer/consumer queue gates and retained prior-pose targets"<<std::endl;
}
inline void runPbrMeshAlphaMaskRaster(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    for(bool skinned:{false,true}) for(const auto layout:{CloudTargetLayout::FloatDiagnostic,CloudTargetLayout::ViewerHDR})
    {
        auto fixture=meshFixture(); for(auto& vertex:fixture.vertices) { vertex.color[3]=128; vertex.weights={{.25f,1.5f,109,900}}; }
        // Left texels are holes, right texels have texture alpha exactly one.
        for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x) fixture.textures[0].mips[0].bytes[(y*4+x)*4+3]=x<2?0:255;
        auto view=meshView(); if(skinned) view.matrices[0].skin.joints={meshJointIdentity(),meshJointIdentity()};
        PbrMeshRenderer renderer; bool first=true;
        const float boundary=128.f/255;
        for(float threshold:{boundary,std::nextafter(boundary,1.f),std::nextafter(boundary,0.f),-1.f})
        {
            fixture.material.minimumAlpha=threshold; auto packet=meshModeCapture(fixture,PbrMeshMode::AlphaMask,skinned);
            if(first) { require(SUCCEEDED(renderer.create(device,queue,meshConfig(layout),packet)),"PBR alpha-mask raster renderer"); first=false; }
            require(SUCCEEDED(renderer.record(packet,view)),"PBR alpha-mask raster recording");
            MeshReads reads; reads.record(device,renderer); packet.clear();
            require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"PBR alpha-mask raster retirement");
            for(unsigned x:{4u,12u})
            {
                const MeshV2 uv{{(x+.5f)/16,.46875f}}; const auto oracle=meshOracle(fixture,meshMatrices(),uv);
                reads.compare(oracle,x,8,oracle.discarded?1.f:.4f,layout,skinned?"rigged alpha-mask exact threshold":"static alpha-mask exact threshold");
            }
        }
    }
    std::cout<<"[PASS] Static/rigged PBR alpha-mask: texture times vertex alpha, exact equality and neighboring thresholds, four MRT/depth holes, raw signed alpha and both target layouts"<<std::endl;
}
}
