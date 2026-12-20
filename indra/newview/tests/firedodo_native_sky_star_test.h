// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_star.h"
#include "../firedodo_native_sky_capture.h"
#include "../firedodo_native_sky_star_replay.h"
#include <sstream>
#include <limits>

inline void testNativeSkyStarState()
{
    using namespace firedodo_native;
    std::vector<SkyVertex> vertices(3);
    vertices[0].position[0]=.25f; vertices[0].position[1]=.5f;
    vertices[0].uv[0]=.2f; vertices[0].uv[1]=.4f;
    vertices[0].color[0]=.5f; vertices[0].color[1]=.25f;
    vertices[0].color[2]=.75f; vertices[0].color[3]=1.f;
    vertices[1]=vertices[0]; vertices[1].position[0]=.5f;
    vertices[2]=vertices[0]; vertices[2].position[1]=.75f;
    const SkyGeometryIdentity identity{31,7,9,11};
    SkyGeometry stars;
    require(stars.capture(identity,SkyGeometryKind::Stars,vertices,{})==SkyGeometryResult::Ready,
        "star state fixture geometry");

    SkyStarState state;
    state.identity=identity; state.viewport={320,180}; state.blendFactor=.35f;
    state.sourceAlpha=.45f; state.customAlpha=.45f; state.time=2.75f;
    state.bloomResource=41; state.bloomRevision=43;
    state.mainView=true; state.shaderReady=true; state.bloomReady=true;
    state.texture.values={2,0,0,.1f, 0,3,0,.2f, 0,0,1,0, 0,0,0,1};
    require(state.validFor(stars),"complete bounded star draw state accepted");

    SkyTextureSnapshot bloom;
    bloom.resource=41; bloom.revision=43; bloom.role=SkyTextureRole::StarBloom;
    bloom.mips={{2,2,std::vector<std::uint8_t>(16,127)}};
    SkyStarDrawInput draw{state,&stars,&bloom};
    require(draw.valid(),"star draw binds the exact effective bloom snapshot");
    auto wrongBloom=bloom; wrongBloom.role=SkyTextureRole::CloudCurrent;
    draw.bloom=&wrongBloom; require(!draw.valid(),"non-star texture role rejected");
    wrongBloom=bloom; wrongBloom.revision++;
    draw.bloom=&wrongBloom; require(!draw.valid(),"stale star texture revision rejected");
    draw.bloom=nullptr; require(!draw.valid(),"missing effective star texture rejected");
    draw.bloom=&bloom; draw.geometry=nullptr; require(!draw.valid(),"missing star geometry rejected");
    draw.geometry=&stars; require(draw.valid(),"complete star draw remains accepted after negative controls");

    auto invalid=state; invalid.identity.revision++;
    require(!invalid.validFor(stars),"stale star geometry identity rejected");
    invalid=state; invalid.hdri=true; require(!invalid.validFor(stars),"HDRI star path rejected");
    invalid=state; invalid.mainView=false; require(!invalid.validFor(stars),"non-main star pass rejected");
    invalid=state; invalid.shaderReady=false; require(!invalid.validFor(stars),"missing star shader rejected");
    invalid=state; invalid.bloomReady=false; require(!invalid.validFor(stars),"missing star texture rejected");
    invalid=state; invalid.sourceAlpha=.0009f; invalid.customAlpha=.0009f;
    require(!invalid.validFor(stars),"legacy star brightness threshold preserved");
    invalid=state; invalid.reflection=true;
    require(!invalid.validFor(stars),"reflection requires effective unit alpha");
    invalid.customAlpha=1.f; require(invalid.validFor(stars),"reflection effective alpha accepted");
    invalid=state; invalid.time=std::numeric_limits<float>::quiet_NaN();
    require(!invalid.validFor(stars),"nonfinite star time rejected");
    invalid=state; invalid.texture.values[5]=std::numeric_limits<float>::infinity();
    require(!invalid.validFor(stars),"nonfinite star texture matrix rejected");

    SkyGeometry dome;
    std::vector<std::uint32_t> indices={0,1,2};
    require(dome.capture(identity,SkyGeometryKind::DomeStrip,vertices,indices)==SkyGeometryResult::Ready &&
        !state.validFor(dome),"dome geometry cannot masquerade as stars");

    const auto clip=skyStarClip(state,vertices[0]);
    require(clip[0]==.25f && clip[1]==.5f && clip[2]==1.f && clip[3]==1.f,
        "star vertex is forced to far clip plane");
    const auto uv=skyStarUv(state,vertices[0]);
    require(std::abs(uv[0]-.5f)<1e-6f && std::abs(uv[1]-1.4f)<1e-6f,
        "star texture matrix uses homogeneous UV input");
    const float expectedTwinkle=.1875f; // mod(2.75,1.25)=.25; (.25+.5)*.25
    require(std::abs(skyStarTwinkle(state,vertices[0])-expectedTwinkle)<1e-6f,
        "star twinkle matches GLSL mod/fract arithmetic");
    const std::array<float,4> sample={.8f,.6f,.4f,.5f};
    const auto output=skyStarFragment(state,vertices[0],sample);
    const float expectedAlpha=.5f*skyStarSmoothstep(0.f,.9f,.45f)*32.f*expectedTwinkle;
    require(std::abs(output[0]-.4f)<1e-6f && std::abs(output[1]-.15f)<1e-6f &&
        std::abs(output[2]-.3f)<1e-6f && std::abs(output[3]-expectedAlpha)<1e-6f,
        "star fragment matches vertex tint, smoothstep alpha and twinkle");
    auto alternateBlend=state; alternateBlend.blendFactor=1.f;
    require(skyStarFragment(alternateBlend,vertices[0],sample)==output,
        "current production star shader samples diffuseMap for both blend operands");

    SkyStarSample captured;
    captured.frame=31; captured.geometryRevision=11; captured.geometry.kind=SkyGeometryKind::Stars;
    captured.geometry.vertices=vertices; captured.bloom=bloom; captured.textureCheck=SkyTextureCheck::Ready;
    captured.blendFactor=.35f; captured.sourceAlpha=captured.customAlpha=.45f; captured.time=2.75f;
    captured.mainView=captured.shaderReady=true;
    captured.clipGL={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; captured.textureGL=captured.clipGL;
    require(captured.complete(),"owned diagnostic star capture complete");
    std::stringstream encoded; require(writeSkyStarReplay(encoded,captured),"write complete star replay");
    SkyStarSample decoded; require(readSkyStarReplay(encoded,decoded) && decoded.complete() &&
        decoded.frame==captured.frame && decoded.geometry.vertices.size()==captured.geometry.vertices.size() &&
        decoded.bloom->mips[0].bytes==captured.bloom->mips[0].bytes,
        "bounded star replay roundtrip");
    auto malformed=encoded.str()+"trailing"; std::stringstream badStream(malformed);
    require(!readSkyStarReplay(badStream,decoded) && !decoded.complete(),"star replay rejects trailing data and clears output");
    auto badCapture=captured; badCapture.textureCheck=SkyTextureCheck::Unsupported;
    require(!badCapture.complete(),"unsupported captured sampler rejected");
    badCapture=captured; badCapture.geometry.vertices.pop_back();
    require(!badCapture.complete(),"incomplete captured star primitive rejected");
    SkyDomeCapture capture; capture.arm(31);
    require(capture.recordStar(std::move(captured),true) && capture.starPresent && capture.star.complete(),
        "requested frame records one owned star draw");
    SkyStarSample duplicate=capture.star;
    require(!capture.recordStar(std::move(duplicate),true),"duplicate star draw ignored");
    capture.arm(32); SkyStarSample stale=capture.star; stale.frame=31;
    require(!capture.recordStar(std::move(stale),true) && !capture.starPresent,
        "stale requested frame cannot record star draw");
    std::cout<<"[PASS] Native star state: identity, gates, matrices, far depth, twinkle and exact fragment arithmetic"<<std::endl;
}
