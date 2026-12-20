// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_body.h"
#include <limits>

inline void testNativeSkyBodyState()
{
    using namespace firedodo_native;
    SkyBodyGeometry geometry;
    geometry.identity={47,3,5,7}; geometry.kind=SkyBodyKind::Sun; geometry.ready=true;
    geometry.indices={0,2,1,1,2,3};
    geometry.vertices[0].position[0]=10; geometry.vertices[0].position[2]=60;
    geometry.vertices[0].uv[0]=.25f; geometry.vertices[0].uv[1]=.5f;
    geometry.vertices[1]=geometry.vertices[2]=geometry.vertices[3]=geometry.vertices[0];
    require(geometry.valid(),"bounded indexed heavenly-body quad accepted");

    SkyTextureSnapshot current,next;
    current.resource=11; current.revision=13; current.role=SkyTextureRole::SunCurrent;
    current.mips={{1,1,{10,20,30,40}}};
    next=current; next.resource=17; next.revision=19; next.role=SkyTextureRole::SunNext;
    SkyBodyState state; state.identity=geometry.identity; state.kind=SkyBodyKind::Sun;
    state.viewport={320,180}; state.currentResource=11; state.currentRevision=13;
    state.nextResource=17; state.nextRevision=19; state.blendFactor=.25f;
    state.mainView=state.shaderReady=state.draw=state.currentReady=state.nextReady=true;
    SkyBodyDrawInput draw{state,&geometry,&current,&next};
    require(draw.valid(),"complete sun draw with normalized current/next textures accepted");

    const auto clip=skyBodyClip(state,geometry.vertices[0]);
    require(clip[0]==10 && clip[1]==0 && std::abs(clip[2]-.999999f)<1e-6f && clip[3]==1,
        "sun vertex subtracts legacy z offset and uses its exact far depth");
    state.texture.values={2,0,0,.1f, 0,3,0,.2f, 0,0,1,0, 0,0,0,1};
    const auto uv=skyBodyUv(state,geometry.vertices[0]);
    require(std::abs(uv[0]-.6f)<1e-6f && std::abs(uv[1]-1.7f)<1e-6f,
        "heavenly-body texture matrix uses homogeneous UV input");
    const auto sun=skySunFragment(state,{.2f,.4f,.6f,.8f},{1,.8f,.4f,0});
    require(std::abs(sun[0]-.4f)<1e-6f && std::abs(sun[1]-.5f)<1e-6f &&
        std::abs(sun[2]-.55f)<1e-6f && std::abs(sun[3]-.6f)<1e-6f,
        "sun fragment exactly mixes both production samplers");

    auto invalid=state; invalid.mainView=false; draw.state=invalid;
    require(!draw.valid(),"non-main body draw rejected");
    invalid=state; invalid.hdri=true; draw.state=invalid; require(!draw.valid(),"HDRI body draw rejected");
    invalid=state; invalid.reflection=true; draw.state=invalid; require(!draw.valid(),"reflection body draw rejected");
    invalid=state; invalid.blendFactor=1.01f; draw.state=invalid; require(!draw.valid(),"invalid sun blend rejected");
    invalid=state; invalid.nextReady=false; invalid.nextResource=invalid.nextRevision=0;
    invalid.blendFactor=.25f; draw.state=invalid; draw.next=nullptr;
    require(!draw.valid(),"single-texture sun requires normalized zero blend");
    invalid.blendFactor=0; draw.state=invalid; require(draw.valid(),"single-texture sun fallback accepted");
    auto wrong=current; wrong.role=SkyTextureRole::Moon; draw.current=&wrong;
    require(!draw.valid(),"wrong sun texture role rejected");

    geometry.kind=SkyBodyKind::Moon;
    current.role=SkyTextureRole::Moon;
    state.kind=SkyBodyKind::Moon; state.identity=geometry.identity; state.blendFactor=0;
    state.currentResource=current.resource; state.currentRevision=current.revision;
    state.nextReady=false; state.nextResource=state.nextRevision=0; state.moonBrightness=2;
    state.moonDirection={0,0,.25f};
    draw={state,&geometry,&current,nullptr}; require(draw.valid(),"complete moon draw accepted");
    const auto moonClip=skyBodyClip(state,geometry.vertices[0]);
    require(moonClip[2]==moonClip[3]*.999991f,"moon uses its exact cloud/star depth ordering");
    const auto moon=skyMoonFragment(state,{.25f,.5f,.75f,.8f});
    require(!moon.discarded && moon.color[0]==.5f && moon.color[1]==1 && moon.color[2]==1.5f &&
        std::abs(moon.color[3]-.2f)<1e-6f,"moon brightness and positive-horizon quadratic fade match GLSL");
    require(skyMoonFragment(state,{1,1,1,2.f/255.f}).discarded,
        "moon transparent threshold matches production discard");
    state.moonDirection[2]=-.25f;
    require(skyMoonFragment(state,{1,1,1,.5f}).color[3]==.5f,
        "moon below-horizon branch preserves alpha");
    state.moonDirection[2]=std::numeric_limits<float>::quiet_NaN(); draw.state=state;
    require(!draw.valid(),"nonfinite moon direction rejected");
    geometry.indices[5]=4; require(!geometry.valid(),"noncanonical body index range rejected");
    SkyDomeCapture capture;
    capture.arm(53,true,false,true,true,true,true,true,true,false,false);
    require(capture.nativeFullSky && capture.nativeBodyCapture && capture.nativeBodyDeferred &&
        capture.nativeBodyPaired,"full-sky request automatically arms paired optional body capture");
    capture.arm(54,false,false,false,false,false,false,false,false,false,true);
    require(capture.nativeBodyCapture && capture.nativeBodyDeferred && !capture.nativeBodyPaired,
        "standalone body request remains independent of full-sky ownership");
    std::cout<<"[PASS] Native sun/moon state: exact indexed quad, texture selection, far depth, blend, discard and horizon fade"<<std::endl;
}
