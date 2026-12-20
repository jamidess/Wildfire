// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Included after the existing independent GL/native post-source fixture.
namespace impostor_post_test
{
static void redundantRigidPostGhost(base::Oracle& deferred,PostOracle& post,
    ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // Correct rigid eyes belong at the head under their rigid shader. The
    // stale alpha-program palette deliberately maps the same local eye-sized
    // geometry to a separate lower patch, like the live clear-normal island.
    std::vector<base::Fixture> material;
    for(float x:{-.09f,.09f}) {
        base::Fixture rigid(false,false); rigid.state.minimumAlpha=.2f;
        rigid.pose.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,0,.3f,0,0,0,1}};
        for(auto& vertex:rigid.vertices) {
            vertex.position[0]=vertex.position[0]*.07f+x;
            vertex.position[1]=vertex.position[1]*.09f+.72f;
        }
        rigid.image=frozen_pbr::texture(39101+material.size(),{{.9f,.12f,.08f,1}});
        material.push_back(rigid);
    }
    auto torso=base::flatBody(.8f);
    for(auto& vertex:torso.vertices) {
        vertex.position[0]*=.19f; vertex.position[1]*=.58f;
    }
    material.push_back(torso);

    Eye left(0.f),right(0.f);
    for(auto* eye:{&left,&right}) {
        for(unsigned joint=0;joint<15;++joint) {
            eye->state.avatarSkin.palette[joint]={{1,0,0,.65f}};
            eye->state.avatarSkin.palette[joint+15]={{0,1,0,-.65f}};
            eye->state.avatarSkin.palette[joint+30]={{0,0,1,-1.4f}};
        }
        eye->pose.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,0,.4f,0,0,0,1}};
        eye->state.colorWriteMask=7; eye->state.depthWrite=true;
        eye->state.blendEnabled=false;
        eye->image=frozen_pbr::texture(39111,{{.8f,.6f,.4f,1}});
        for(auto& vertex:eye->vertices) {
            vertex.position[0]*=.07f; vertex.position[1]*=.14f;
            vertex.weights[0]=0.f;
        }
    }
    for(auto& vertex:left.vertices) vertex.position[0]-=.08f;
    for(auto& vertex:right.vertices) vertex.position[0]+=.08f;
    Eyes invocations; invocations[0]={left,right}; invocations[1]=invocations[0];
    base::GlTargets oldTarget(deferred,true);
    const auto wrong=sourceGenerate(deferred,post,oldTarget,material,invocations,true);
    const auto wrongNative=base::produce(device,queue,generation(material,invocations,true));
    base::compareAtlas(wrongNative.pixels,wrong,"wrong redundant rigid post preserves the independent ghost control");

    // Correct route: complete deferred geometry and the unchanged final mask;
    // no alpha-program eye draw, pixel filtering or post-readback image edits.
    base::GlTargets correctedTarget(deferred,true); correctedTarget.bind();
    for(const auto& draw:material) deferred.draw(draw);
    mask(deferred); const auto corrected=correctedTarget.read();
    const auto correctedSource=base::source(material);
    require(correctedSource.valid()&&!correctedSource.hasAvatarPost&&
        correctedSource.census.rigidEyeDraws==2&&correctedSource.census.opaqueBodyDraws==1,
        "corrected source keeps both real rigid eyes and the complete body without redundant post geometry");
    const auto correctedNative=base::produce(device,queue,correctedSource);
    base::compareAtlas(correctedNative.pixels,corrected,"corrected deferred-only source retains original all-plane and D24 bounds");
    unsigned ghost=0,head=0,body=0,remainingGhost=0;
    for(unsigned at=0;at<base::side*base::side;++at) {
        const bool oldGhost=wrong.planes[0][at][3]==1&&wrong.planes[2][at]==Pixel{}&&wrong.depth[at]<impostorMaskWindowZ;
        if(oldGhost) {
            ++ghost;
            require(wrongNative.pixels.planes[2][at]==Pixel{}&&wrongNative.pixels.planes[0][at][3]==1,
                "wrong alpha-program rigid eyes create real depth-derived coverage without canonical normal data in both APIs");
            require(corrected.planes[0][at]==Pixel{}&&corrected.depth[at]==1&&
                correctedNative.pixels.planes[0][at]==Pixel{}&&correctedNative.pixels.depth[at]==1,
                "correct source route removes only the invalid post writer before rasterization, leaving its lower patch clear");
        }
        if(corrected.planes[0][at][3]==1) {
            require(corrected.planes[2][at][3]>.33f,"all retained valid source coverage has authored deferred material normals");
            head+=at/base::side<base::side/4; body+=at/base::side>=base::side/4;
        }
        remainingGhost+=correctedNative.pixels.planes[0][at][3]==1&&correctedNative.pixels.planes[2][at]==Pixel{};
    }
    require(ghost>0&&head>0&&body>0&&!remainingGhost,
        "before control exposes ghost island; corrected source preserves head eyes/body and has no clear-normal coverage island");
    std::cout<<"[PASS] Redundant source rigid-post ghost beforePixels="<<ghost<<" correctedPixels="<<remainingGhost
        <<" retainedHeadPixels="<<head<<" retainedBodyPixels="<<body
        <<" independentGLNativePairs=2 originalMaterialBounds=.0041/.00006 originalD24Steps=2 imageFiltering=0\n";
}
}
