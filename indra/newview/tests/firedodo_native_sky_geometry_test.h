// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_geometry.h"
#include "../firedodo_native_sky_source.h"
#include "../firedodo_native_sky_state.h"
#include "../firedodo_native_sky_capture.h"
#include "../firedodo_native_sky_replay.h"
#include "../firedodo_native_sky_uniforms.h"
static void testNativeSkyGeometry()
{
    using namespace firedodo_native;
    unsigned uniformReads=0;
    const auto effective=captureSkyUniforms([&](const SkyUniformDefinition& definition,std::array<float,9>& values) {
        ++uniformReads;
        for(unsigned c=0;c<skyUniformComponents(definition.type);++c) values[c]=static_cast<float>(c)+.25f;
        return SkyUniformStatus::Captured;
    });
    require(uniformReads==effective.fields.size() && effective.fields.back().values[8]==8.25f,
        "effective sky uniforms include full matrix and owned values");
    const auto unavailable=captureSkyUniforms([](const SkyUniformDefinition&,std::array<float,9>& values) {
        values[0]=99; return SkyUniformStatus::Inactive;
    });
    require(unavailable.fields[0].values[0]==0 && effective.fields[0].values[0]==.25f,
        "inactive uniforms cannot reuse previous values");
    const auto invalid=captureSkyUniforms([](const SkyUniformDefinition&,std::array<float,9>& values) {
        values[0]=std::numeric_limits<float>::infinity(); return SkyUniformStatus::Captured;
    });
    require(invalid.fields[0].status==SkyUniformStatus::Invalid && invalid.fields[0].values[0]==0,
        "nonfinite effective uniform rejected");
    require(skyUniformReport(unavailable,77,0).find("camPosLocal=inactive")!=std::string::npos
        && skyUniformReport(effective,77,0).find("complete=false texturesCaptured=false")!=std::string::npos,
        "uniform diagnostic records absence and incomplete scope explicitly");
    SkyDomeSample fixtureSample; fixtureSample.frame=8; fixtureSample.geometryRevision=2;
    fixtureSample.modelView[0]=.295082927f; fixtureSample.projection[10]=-.999989986f;
    fixtureSample.cameraHeight=14400; fixtureSample.parameters.moisture=.25f;
    fixtureSample.parameters.dropletRadius=800; fixtureSample.parameters.ice=.125f;
    fixtureSample.parameters.glow=.75f; fixtureSample.parameters.blend=.375f;
    fixtureSample.parameters.variance=.0625f; fixtureSample.parameters.hdriExposureScale=2;
    fixtureSample.parameters.hdriRotationDegrees=-90; fixtureSample.parameters.hdriSplit=.5f;
    fixtureSample.parameters.sunUp=true;
    std::vector<SkyGeometrySource> fixtureSources(1);
    fixtureSources[0].vertices.resize(4); fixtureSources[0].indices={0,1,2};
    fixtureSources[0].vertices[0].position[1]=-4623.73975f;
    std::ostringstream encoded;
    require(writeSkyReplay(encoded,fixtureSample,{0,0,3840,2062},fixtureSources),"write bounded sky replay");
    SkyReplay decoded; std::istringstream validReplay(encoded.str());
    require(readSkyReplay(validReplay,decoded) && decoded.sample.frame==8 && decoded.viewport[2]==3840
        && decoded.sample.modelView==fixtureSample.modelView && decoded.sample.projection==fixtureSample.projection
        && decoded.dome[0].vertices[0].position[1]==-4623.73975f && decoded.dome[0].indices==fixtureSources[0].indices,
        "replay preserves float32 matrices, geometry and viewport exactly");
    const auto& parameters=decoded.sample.parameters;
    require(decoded.selectedParametersCaptured && decoded.sample.cameraHeight==14400
        && parameters.moisture==.25f && parameters.dropletRadius==800 && parameters.ice==.125f
        && parameters.glow==.75f && parameters.blend==.375f && parameters.variance==.0625f
        && parameters.hdriExposureScale==2 && parameters.hdriRotationDegrees==-90
        && parameters.hdriSplit==.5f && parameters.sunUp && !decoded.sample.effectiveUniforms,
        "v2 selected parameters preserved without inventing effective values");
    auto legacy=encoded.str();
    const std::string parameterLine="14400 0.25 800 0.125 0.75 0.375 0.0625 2 -90 0.5 1\n";
    const auto parameterOffset=legacy.find(parameterLine);
    require(parameterOffset!=std::string::npos,"parameter fixture layout");
    legacy.erase(parameterOffset,parameterLine.size()); legacy.replace(0,std::string("FIREDODO_SKY_REPLAY_2").size(),"FIREDODO_SKY_REPLAY_1");
    std::istringstream legacyInput(legacy);
    require(readSkyReplay(legacyInput,decoded) && !decoded.selectedParametersCaptured
        && decoded.sample.cameraHeight==0 && decoded.dome.size()==1 && !decoded.sample.effectiveUniforms,
        "v1 readable but never claims parameter capture");
    const auto rejectReplay=[&](const std::string& text) {
        std::istringstream bad(text); require(!readSkyReplay(bad,decoded) && decoded.dome.empty()
            && !decoded.selectedParametersCaptured && !decoded.sample.effectiveUniforms,
            "malformed replay rejected and stale output cleared");
    };
    rejectReplay(encoded.str()+"unexpected");
    rejectReplay(encoded.str().substr(0,encoded.str().size()-5));
    auto wrongVersion=encoded.str(); wrongVersion.replace(0,std::string("FIREDODO_SKY_REPLAY_2").size(),"FIREDODO_SKY_REPLAY_9"); rejectReplay(wrongVersion);
    auto invalidBoolean=encoded.str(); invalidBoolean[parameterOffset+parameterLine.size()-2]='2'; rejectReplay(invalidBoolean);
    auto nonfinite=encoded.str(); nonfinite.replace(parameterOffset,5,"1e999"); rejectReplay(nonfinite);
    rejectReplay(encoded.str().substr(0,parameterOffset+10));
    auto invalidSample=fixtureSample; invalidSample.parameters.glow=std::numeric_limits<float>::infinity();
    std::ostringstream invalidParameters;
    require(!writeSkyReplay(invalidParameters,invalidSample,{0,0,3840,2062},fixtureSources)
        && invalidParameters.str().empty(),"nonfinite shader parameters never serialized");
    auto oversized=encoded.str(); const auto segmentHeader=oversized.find("4 3\n");
    require(segmentHeader!=std::string::npos,"fixture segment header");
    oversized.replace(segmentHeader,4,"999999999 3\n"); rejectReplay(oversized);
    auto effectiveSample=fixtureSample; effectiveSample.effectiveUniforms=effective;
    effectiveSample.effectiveUniforms->fields[1]={SkyUniformStatus::Inactive,{}};
    effectiveSample.effectiveUniforms->fields[2]={SkyUniformStatus::Invalid,{}};
    effectiveSample.effectiveUniforms->fields[3]={SkyUniformStatus::Unavailable,{}};
    std::ostringstream encoded3;
    require(writeSkyReplay(encoded3,effectiveSample,{0,0,3840,2062},fixtureSources),"write v3 effective same-draw data");
    std::istringstream input3(encoded3.str());
    require(readSkyReplay(input3,decoded) && decoded.sample.effectiveUniforms
        && decoded.sample.frame==fixtureSample.frame && decoded.sample.parameters.pass==fixtureSample.parameters.pass,
        "v3 associates effective uniforms with frame and pass");
    for(unsigned i=0;i<effective.fields.size();++i) {
        require(decoded.sample.effectiveUniforms->fields[i].status==effectiveSample.effectiveUniforms->fields[i].status
            && decoded.sample.effectiveUniforms->fields[i].values==effectiveSample.effectiveUniforms->fields[i].values,
            "all effective components and absence states roundtrip exactly");
    }
    const auto blockOffset=encoded3.str().find("EFFECTIVE_SKY_UNIFORMS_1");
    auto textureSample=effectiveSample;
    SkyTextureSnapshot replayTexture;
    replayTexture.resource=11; replayTexture.revision=3; replayTexture.role=SkyTextureRole::Rainbow;
    replayTexture.filter=SkyTextureFilter::Trilinear; replayTexture.lastMip=0;
    replayTexture.mips={{2,1,{0,1,127,255,4,5,6,255}}};
    textureSample.textures[1]=replayTexture;
    std::ostringstream encoded4;
    require(writeSkyReplay(encoded4,textureSample,{0,0,3840,2062},fixtureSources),"write v4 pixels");
    std::istringstream input4(encoded4.str());
    require(readSkyReplay(input4,decoded) && decoded.sample.textures[1]
        && decoded.sample.textures[1]->mips[0].bytes==replayTexture.mips[0].bytes
        && decoded.sample.textures[1]->lastMip==0u && !decoded.sample.textures[0],
        "v4 preserves pixels, limited mip range and absent slots");
    std::ostringstream rewritten4;
    require(writeSkyReplay(rewritten4,decoded.sample,decoded.viewport,decoded.dome)
        && rewritten4.str()==encoded4.str(),"v4 canonical roundtrip retains all metadata");
    const auto textureOffset=encoded4.str().find("SKY_TEXTURES_1");
    require(textureOffset!=std::string::npos,"v4 texture block present");
    rejectReplay(encoded4.str().substr(0,textureOffset));
    rejectReplay(encoded4.str().substr(0,encoded4.str().size()-5));
    rejectReplay(encoded4.str()+"extra");
    auto invalidHex=encoded4.str(); const auto hexOffset=invalidHex.find("00017fff");
    require(hexOffset!=std::string::npos,"v4 expected pixel encoding");
    invalidHex[hexOffset]='z'; rejectReplay(invalidHex);
    auto oversizedTexture=encoded4.str(); const auto extentOffset=oversizedTexture.find("2 1\n",textureOffset);
    require(extentOffset!=std::string::npos,"v4 extent field");
    oversizedTexture.replace(extentOffset,4,"8193 1\n"); rejectReplay(oversizedTexture);
    textureSample.textures[1]->role=SkyTextureRole::Halo;
    std::ostringstream wrongRole;
    require(!writeSkyReplay(wrongRole,textureSample,{0,0,3840,2062},fixtureSources) && wrongRole.str().empty(),
        "texture role mismatch rejected before output");
    require(blockOffset!=std::string::npos,"v3 block exists");
    rejectReplay(encoded3.str().substr(0,blockOffset));
    rejectReplay(encoded3.str().substr(0,encoded3.str().rfind("env_mat")));
    rejectReplay(encoded3.str()+"extra");
    auto badCount=encoded3.str(); badCount.replace(blockOffset,std::string("EFFECTIVE_SKY_UNIFORMS_1 29").size(),
        "EFFECTIVE_SKY_UNIFORMS_1 99999999"); rejectReplay(badCount);
    auto badField=encoded3.str(); const auto fieldOffset=badField.find("camPosLocal 3");
    require(fieldOffset!=std::string::npos,"v3 field exists");
    badField.replace(fieldOffset,11,"unknownName"); rejectReplay(badField);
    auto badStatus=encoded3.str(); badStatus[fieldOffset+12]='9'; rejectReplay(badStatus);
    auto badFloat=encoded3.str(); badFloat.replace(fieldOffset+14,4,"1e999"); rejectReplay(badFloat);
    effectiveSample.effectiveUniforms->fields[1].values[0]=1;
    std::ostringstream noncanonical;
    require(!writeSkyReplay(noncanonical,effectiveSample,{0,0,3840,2062},fixtureSources)
        && noncanonical.str().empty(),"inactive field cannot smuggle captured values");
    effectiveSample.effectiveUniforms=effective;
    effectiveSample.effectiveUniforms->fields[0].status=static_cast<SkyUniformStatus>(99);
    require(!writeSkyReplay(noncanonical,effectiveSample,{0,0,3840,2062},fixtureSources),"unknown effective status refused");
    fixtureSources[0].indices[0]=4; std::ostringstream invalidReplay;
    require(!writeSkyReplay(invalidReplay,fixtureSample,{0,0,3840,2062},fixtureSources)
        && invalidReplay.str().empty(),"invalid geometry never serialized");
    SkyDomeCapture captureRequest;
    SkyDomeSample sample; sample.frame=9; sample.geometryRevision=3;
    sample.cameraHeight=42; sample.parameters.moisture=.25f;
    require(!captureRequest.record(sample,true),"sky draw diagnostics disabled by default");
    captureRequest.arm(9);
    require(!captureRequest.record(sample,false),"reflection and non-main sky excluded");
    require(captureRequest.record(sample,true) && !captureRequest.record(sample,true),"sky haze one-shot deduplication");
    sample.parameters.pass=SkyDomePass::Clouds;
    require(captureRequest.record(sample,true),"cloud state kept separate from haze");
    sample.cameraHeight=99;
    require(captureRequest.samples[0].cameraHeight==42 && captureRequest.samples[1].cameraHeight==42,"sky draw diagnostics own values");
    sample.frame=10;
    require(!captureRequest.record(sample,true),"expired request cannot capture later frame");
    captureRequest.arm(10);
    require(!captureRequest.present[0] && !captureRequest.present[1],"new request discards stale samples");
    captureRequest.arm(10,true);
    bool asynchronous=true;
    require(!captureRequest.consumeNativeCloud(10,asynchronous),"native cloud request waits for cloud sample");
    sample.parameters.pass=SkyDomePass::Clouds;
    require(captureRequest.record(sample,true) && captureRequest.consumeNativeCloud(10,asynchronous) &&
        !asynchronous && !captureRequest.consumeNativeCloud(10,asynchronous),
        "native cloud request consumed exactly once");
    captureRequest.arm(11,true,true); sample.frame=11;
    require(captureRequest.record(sample,true) && captureRequest.consumeNativeCloud(11,asynchronous) &&
        asynchronous,"native cloud async request preserved");
    bool deferred=false;
    captureRequest.arm(12,true,false,true); sample.frame=12;
    require(captureRequest.record(sample,true) &&
        captureRequest.consumeNativeCloud(12,asynchronous,deferred) && !asynchronous && deferred,
        "native cloud deferred request preserved");
    captureRequest.arm(13,true,true,true); sample.frame=13; deferred=false;
    require(captureRequest.record(sample,true) &&
        captureRequest.consumeNativeCloud(13,asynchronous,deferred) && asynchronous && deferred,
        "native cloud asynchronous deferred scene request preserved");
    captureRequest.arm(14,false,false,false,true); sample.frame=14;
    sample.parameters.pass=SkyDomePass::Hdri;
    require(captureRequest.record(sample,true) && !captureRequest.consumeNativeHaze(14),
        "native haze request rejects the HDRI alternative");
    captureRequest.arm(15,false,false,false,true); sample.frame=15;
    sample.parameters.pass=SkyDomePass::Haze;
    require(captureRequest.record(sample,true) && captureRequest.consumeNativeHaze(15) &&
        !captureRequest.consumeNativeHaze(15),"native haze request consumed exactly once");
    captureRequest.arm(16,true,false,true,true,true); sample.frame=16;
    sample.parameters.pass=SkyDomePass::Haze;
    require(captureRequest.record(sample,true),"native paired haze sample recorded");
    bool paired=false;
    require(captureRequest.consumeNativeHaze(16,paired) && paired,
        "native paired haze request preserves pair ownership");
    sample.parameters.pass=SkyDomePass::Clouds;
    require(captureRequest.record(sample,true) &&
        captureRequest.consumeNativeCloud(16,asynchronous,deferred,paired) &&
        !asynchronous && deferred && paired,
        "native paired cloud request preserves deferred pair ownership");
    SkyStarSample star; star.frame=17; star.geometryRevision=19;
    star.geometry.kind=SkyGeometryKind::Stars; star.geometry.vertices.resize(3);
    star.bloom=SkyTextureSnapshot{}; star.bloom->resource=23; star.bloom->revision=29;
    star.bloom->role=SkyTextureRole::StarBloom; star.bloom->mips.resize(1);
    star.bloom->mips[0].width=star.bloom->mips[0].height=1;
    star.bloom->mips[0].bytes={255,255,255,255}; star.textureCheck=SkyTextureCheck::Ready;
    star.sourceAlpha=star.customAlpha=.5f; star.mainView=star.shaderReady=true;
    captureRequest.arm(17,false,false,false,false,false,true);
    require(captureRequest.recordStar(std::move(star),true) && captureRequest.consumeNativeStar(17) &&
        !captureRequest.consumeNativeStar(17),"native star request consumed exactly once");
    SkyStarSample deferredStar=captureRequest.star; deferredStar.frame=18;
    captureRequest.arm(18,false,false,false,false,false,true,true);
    bool starDeferred=false;
    require(captureRequest.recordStar(std::move(deferredStar),true) &&
        captureRequest.consumeNativeStar(18,starDeferred) && starDeferred &&
        !captureRequest.consumeNativeStar(18,starDeferred),
        "native deferred star request preserves production-scene ownership exactly once");
    SkyStarSample fullStar=captureRequest.star; fullStar.frame=19;
    SkyDomeSample fullHaze=sample; fullHaze.frame=19; fullHaze.parameters.pass=SkyDomePass::Haze;
    SkyDomeSample fullCloud=fullHaze; fullCloud.parameters.pass=SkyDomePass::Clouds;
    captureRequest.arm(19,true,false,true,true,true,true,true,true);
    paired=false; starDeferred=false; bool starPaired=false,fullSky=false;
    require(captureRequest.record(fullHaze,true) && captureRequest.consumeNativeHaze(19,paired) && paired,
        "native full-sky request retains same-frame haze ownership");
    require(captureRequest.recordStar(std::move(fullStar),true) &&
        captureRequest.consumeNativeStar(19,starDeferred,starPaired) && starDeferred && starPaired,
        "native full-sky request retains same-frame deferred star ownership");
    require(captureRequest.record(fullCloud,true) &&
        captureRequest.consumeNativeCloud(19,asynchronous,deferred,paired,fullSky) &&
        !asynchronous && deferred && paired && fullSky &&
        !captureRequest.consumeNativeCloud(19,asynchronous,deferred,paired,fullSky),
        "native full-sky request consumes ordered haze-star-cloud ownership exactly once");
    fullCloud.frame=22;
    bool nativeDlss=false,nativeDlssBurst=false;
    captureRequest.arm(22,true,false,true,true,true,true,true,true,false,false,true,true);
    require(captureRequest.record(fullCloud,true) &&
        captureRequest.consumeNativeCloud(22,asynchronous,deferred,paired,fullSky,
            nativeDlss,nativeDlssBurst) &&
        !asynchronous && deferred && paired && fullSky && nativeDlss && nativeDlssBurst,
        "native full-sky DLSS burst request preserves its temporal-history mode exactly once");
    fullCloud.frame=23;
    bool nativeDlssPresent=false;
    captureRequest.arm(23,true,false,true,true,true,true,true,true,false,false,true,false,true);
    require(captureRequest.record(fullCloud,true) &&
        captureRequest.consumeNativeCloud(23,asynchronous,deferred,paired,fullSky,
            nativeDlss,nativeDlssBurst,nativeDlssPresent) &&
        !asynchronous && deferred && paired && fullSky && nativeDlss && !nativeDlssBurst &&
        nativeDlssPresent,
        "native full-sky DLSS visible presentation request is carried exactly once");
    fullCloud.frame=24;
    captureRequest.arm(24,true,false,true,true,true,true,true,true,false,false,true,true,true);
    require(captureRequest.record(fullCloud,true) &&
        captureRequest.consumeNativeCloud(24,asynchronous,deferred,paired,fullSky,
            nativeDlss,nativeDlssBurst,nativeDlssPresent) &&
        !asynchronous && deferred && paired && fullSky && nativeDlss && nativeDlssBurst &&
        nativeDlssPresent &&
        !captureRequest.consumeNativeCloud(24,asynchronous,deferred,paired,fullSky,
            nativeDlss,nativeDlssBurst,nativeDlssPresent),
        "native full-sky DLSS visible presentation burst is carried exactly once");
    fullCloud.frame=25;
    bool nativeDlssSequence=false;
    captureRequest.arm(25,true,false,true,true,true,true,true,true,false,false,true,true,true,true);
    require(captureRequest.record(fullCloud,true) &&
        captureRequest.consumeNativeCloud(25,asynchronous,deferred,paired,fullSky,
            nativeDlss,nativeDlssBurst,nativeDlssPresent,nativeDlssSequence) &&
        !asynchronous && deferred && paired && fullSky && nativeDlss && nativeDlssBurst &&
        nativeDlssPresent && nativeDlssSequence &&
        !captureRequest.consumeNativeCloud(25,asynchronous,deferred,paired,fullSky,
            nativeDlss,nativeDlssBurst,nativeDlssPresent,nativeDlssSequence),
        "native full-sky DLSS visible update sequence is carried exactly once");
    SkyBodySample body; body.frame=20; body.geometryRevision=23; body.geometry.kind=SkyBodyKind::Sun;
    body.geometry.indices={0,2,1,1,2,3}; body.mainView=body.shaderReady=body.draw=true;
    body.current=SkyTextureSnapshot{}; body.current->resource=31; body.current->revision=37;
    body.current->role=SkyTextureRole::SunCurrent; body.current->mips={{1,1,{1,2,3,4}}};
    body.currentCheck=SkyTextureCheck::Ready;
    captureRequest.arm(20,false,false,false,false,false,false,false,false,true);
    require(captureRequest.recordBody(std::move(body),true) && captureRequest.bodyPresent[0] &&
        captureRequest.bodies[0].complete(),"native body request captures complete sun draw");
    SkyBodySample duplicateBody=captureRequest.bodies[0];
    require(!captureRequest.recordBody(std::move(duplicateBody),true),"native body request deduplicates body kind");
    captureRequest.arm(21);
    require(!captureRequest.bodyPresent[0] && !captureRequest.bodyPresent[1],
        "new request clears stale heavenly-body captures");
    require(skyDomeReport(sample).find("complete=false textureCount=0 texturesSerialized=false rasterStateCaptured=false")!=std::string::npos,
        "partial uniforms never claim complete sky state");
    sample.modelView[0]=std::numeric_limits<float>::quiet_NaN();
    require(!sample.finite(),"invalid captured matrices detectable");
    SkyGeometry packet;
    SkyGeometrySource source;
    unsigned reads=0;
    const auto vertexReader=[&](unsigned i) {
        ++reads; SkyVertex vertex; vertex.position[0]=static_cast<float>(i);
        vertex.uv[1]=0.5f; vertex.color[3]=128.f/255.f; return vertex;
    };
    require(copySkyStars(source,6000,4000,vertexReader)==SkyGeometryResult::Ready
        && reads==3999 && source.vertices.size()==3999,"star producer copies only complete primitives in actual draw range");
    require(source.vertices.back().position[0]==3998 && source.vertices[0].uv[1]==0.5f
        && source.vertices[0].color[3]==128.f/255.f,"CPU mirror preserves vertex attributes");
    require(source.snapshot({7,0,3,4},packet)==SkyGeometryResult::InvalidIdentity,"CPU mirror does not invent native session");
    require(source.snapshot({7,2,3,4},packet)==SkyGeometryResult::Ready,"validated mirror creates owned native packet");
    reads=0;
    require(copySkyStars(source,3,4,vertexReader)==SkyGeometryResult::InvalidData
        && reads==0 && source.vertices.empty(),"invalid source range never reads and clears stale source");
    const std::uint16_t sourceIndices[]={0,1,2,2,3};
    require(copySkyDome(source,4,5,vertexReader,[&](unsigned i) { return sourceIndices[i]; })==SkyGeometryResult::Ready
        && source.indices[4]==3 && source.indices[2]==source.indices[3],"dome CPU indices widen without changing connectors");
    reads=0;
    require(copySkyDome(source,65537,5,vertexReader,[](unsigned) { return 0u; })==SkyGeometryResult::Limit
        && reads==0 && source.vertices.empty(),"oversize dome not read");
    const SkyGeometryIdentity id{7,2,3,4};
    std::vector<SkyVertex> vertices(4);
    std::vector<std::uint32_t> strip{0,1,2,2,3};
    const auto capture=[&]() { return packet.capture(id,SkyGeometryKind::DomeStrip,vertices,strip); };
    require(capture()==SkyGeometryResult::Ready && packet.readyFor(7,2,3,4),"sky strip identity");
    SkyDrawState state; state.identity=id; state.viewport={128,64};
    require(state.validFor(packet) && state.diagnosticRasterSupported(),"sky draw state matches geometry");
    ++state.identity.revision;
    require(!state.validFor(packet),"sky state cannot bind another geometry revision");
    state.identity=id; state.viewport={0,64};
    require(!state.validFor(packet),"sky invalid viewport refused");
    state.viewport={128,64}; state.clip.values[3]=std::numeric_limits<float>::infinity();
    require(!state.validFor(packet),"sky nonfinite transform refused");
    state.clip={}; state.blend=SkyBlend::SourceOver;
    require(state.validFor(packet) && !state.diagnosticRasterSupported(),"unsupported diagnostic blend cannot silently fall back");
    state.blend=static_cast<SkyBlend>(99);
    require(!state.validFor(packet),"unknown blend refused");
    const auto converted=SkyClipTransform::fromOpenGL({1,0,0,0, 0,2,0,0, 0,0,3,0, 4,5,6,1});
    require(converted.values[3]==4 && converted.values[7]==5 && converted.values[10]==1.5f
        && converted.values[11]==3.5f && converted.values[15]==1,"GL column-major and clip-depth conversion explicit");
    require(packet.indices()==strip && packet.kind()==SkyGeometryKind::DomeStrip,"strip winding and degenerate connectors retained");
    require(!packet.readyFor(8,2,3,4) && !packet.readyFor(7,3,3,4)
        && !packet.readyFor(7,2,4,4) && !packet.readyFor(7,2,3,5),"sky rejects stale identities");
    vertices[0].position[0]=9; strip[0]=3;
    require(packet.vertices()[0].position[0]==0 && packet.indices()[0]==0,"sky owns independent snapshot");
    strip[0]=4;
    require(capture()==SkyGeometryResult::InvalidData && !packet.readyFor(7,2,3,4)
        && packet.vertices().empty(),"invalid index clears previous snapshot");
    strip[0]=0;
    vertices[0].uv[1]=std::numeric_limits<float>::quiet_NaN();
    require(capture()==SkyGeometryResult::InvalidData,"nonfinite sky attribute rejected");
    vertices[0].uv[1]=0;
    require(packet.capture(id,SkyGeometryKind::DomeStrip,vertices,strip,true)==SkyGeometryResult::Unsupported,"restart requires explicit support");
    require(packet.capture({},SkyGeometryKind::Stars,{}, {})==SkyGeometryResult::InvalidIdentity,"unbound geometry refused");
    require(packet.capture(id,SkyGeometryKind::Stars,{}, {})==SkyGeometryResult::Unavailable,"missing geometry explicit");
    require(packet.capture(id,SkyGeometryKind::Stars,vertices,{})==SkyGeometryResult::InvalidData,"partial triangle rejected");
    vertices.resize(6);
    require(packet.capture(id,SkyGeometryKind::Stars,vertices,{})==SkyGeometryResult::Ready
        && packet.indices().empty() && packet.kind()==SkyGeometryKind::Stars,"nonindexed star triangles");
    require(packet.capture(id,SkyGeometryKind::Stars,vertices,strip)==SkyGeometryResult::InvalidData,"indexed stars not silently reinterpreted");
    vertices.resize(SkyGeometry::maxVertices);
    require(capture()==SkyGeometryResult::Ready,"vertex boundary accepted");
    vertices.emplace_back();
    require(capture()==SkyGeometryResult::Limit,"vertex budget enforced");
    vertices.resize(4); strip.assign(SkyGeometry::maxIndices,0);
    require(capture()==SkyGeometryResult::Ready,"index boundary accepted");
    strip.push_back(0);
    require(capture()==SkyGeometryResult::Limit,"index budget enforced");
    strip={0,1,2};
    require(capture()==SkyGeometryResult::Ready,"prepare move ownership test");
    SkyGeometry moved(std::move(packet));
    require(moved.readyFor(7,2,3,4) && !packet.readyFor(7,2,3,4),"moved-from snapshot cannot be submitted");
    require(moved.capture(id,SkyGeometryKind::DomeStrip,moved.vertices(),moved.indices())==SkyGeometryResult::Unsupported
        && !moved.readyFor(7,2,3,4),"self-alias capture rejected without stale readiness");
    std::cout<<"[PASS] Native sky geometry: owned snapshots, identity, topology, finite attributes, limits and stale rejection"<<std::endl;
}
