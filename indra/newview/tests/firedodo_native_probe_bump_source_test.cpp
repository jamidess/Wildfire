// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_SHINY_SOURCE_FIXTURE
#error Script supplies entrypoint-renamed native shiny source fixture.
#endif
#include FIREDODO_NATIVE_SHINY_SOURCE_FIXTURE
#include "firedodo_native_probe_bump_source_composition.h"
#include "firedodo_native_probe_bump_source_chain.h"
namespace bump_source_test
{
static void cpu()
{
    shiny::cpu();Frame frame;frame.number=100600;frame.reset=Reset::FirstFrame;
    {
        const std::vector<std::uint8_t> pixels{0,0,0,0,255,255,255,255,0,8,64,0,1,16,128,0};
        const auto text=bump_chain_test::radianceImageJson(pixels,2,35);
        need(text.find("\"width\":2,\"height\":2")!=std::string::npos &&
            text.find("[0,0,0],\n[2047,2047,1023],\n[0,1,1],\n[1,2,2]")!=std::string::npos,
            "JSON image export preserves exact channel boundaries, zero and every packed bit without float conversion");
        bool rejected=false;try{bump_chain_test::radianceImageJson(pixels,3,35);}catch(const std::invalid_argument&){rejected=true;}
        need(rejected,"JSON export rejects wrong case metadata before output");
        rejected=false;try{bump_chain_test::radianceImageJson(pixels,2,36);}catch(const std::invalid_argument&){rejected=true;}
        need(rejected,"JSON export rejects wrong subresource metadata before output");
        rejected=false;try{bump_chain_test::radianceImageJson(std::vector<std::uint8_t>(15),2,35);}catch(const std::invalid_argument&){rejected=true;}
        need(rejected,"JSON export rejects truncated packed pixel inputs before output");
    }
    auto bump=bumpBatch(.5f,frame.number);auto post=postBatch(.5f,frame.number);
    need(SUCCEEDED(validateProbeBumpGeometryBatch(bump,frame,{64,64}))&&SUCCEEDED(validateProbePostBumpSceneBatch(post,frame,{64,64})),
        "dedicated deferred and forward bump source contributions validate without devices");
    auto wrongBump=bump;wrongBump.observed=false;need(FAILED(validateProbeBumpGeometryBatch(wrongBump,frame,{64,64})),"BUMP source invocation must be observed");
    wrongBump=bump;wrongBump.view.width=32;need(FAILED(validateProbeBumpGeometryBatch(wrongBump,frame,{64,64})),"BUMP source eye extent cannot drift");
    auto wrongPost=post;wrongPost.view.matrices.clear();need(FAILED(validateProbePostBumpSceneBatch(wrongPost,frame,{64,64})),"POST_BUMP needs its original source camera");
    auto authored=bumpInput(.5f);auto source=authored.source(100610);source.textures[2]=source.textures[0];LegacyMaterialSnapshot owned;
    need(owned.capture({frame.number,1,100611,1},&source,1)==GrassCheck::Ready,"original deferred BUMP deep ownership capture");
    const auto normalBytes=owned.textures()[1].mips[0].bytes;authored.textures[1].mips[0].bytes.clear();authored.vertices[0].tangent[0]=100;
    need(owned.textures()[1].mips[0].bytes==normalBytes&&owned.vertices()[0].tangent[0]!=100,"BUMP owns original tangent basis and normal image beyond authoring lifetime");
    auto emboss=postInput(.5f);auto draw=emboss.source(100620);PostBumpSnapshot saved;
    need(saved.capture({frame.number,1,100621,1},&draw,1)==GrassCheck::Ready,"original dual-UV emboss deep capture");
    const auto originalUv=saved.vertices()[0].uv1;emboss.vertices[0].uv1={{100,200}};emboss.textures[1].mips[0].bytes.clear();
    need(saved.vertices()[0].uv1==originalUv&&saved.textures()[1].mips[0].bytes.size()==32,"POST_BUMP owns independent second UV and texture bytes");
    std::size_t bytes=0;need(probeSourceLegacyPayload(bump.geometry,bump.view,bytes)&&bytes>0,"BUMP source bytes charge all owned input classes");
    const auto bumpBytes=bytes;need(probeSourceLegacyPayload(bump.geometry,bump.view,bytes,bumpBytes)&&!probeSourceLegacyPayload(bump.geometry,bump.view,bytes,bumpBytes-1),"BUMP aggregate payload exact bound and one-byte loss are checked before copy");
    need(probeSourcePostBumpPayload(post.geometry,post.view,bytes)&&bytes>0,"POST_BUMP source charges states, maps, matrices and geometry");
    const auto postBytes=bytes;need(probeSourcePostBumpPayload(post.geometry,post.view,bytes,postBytes)&&!probeSourcePostBumpPayload(post.geometry,post.view,bytes,postBytes-1),"POST_BUMP aggregate byte bound remains exact");
    for(unsigned invalid=0;invalid<5;++invalid)
    {
        auto input=postInput(.5f);if(invalid==0)input.state.depthWrite=true;if(invalid==1)input.state.blendSource=1;
        if(invalid==2)input.state.colorWriteMask=15;if(invalid==3)input.state.polygonOffsetFactor=0;if(invalid==4)input.state.polygonOffsetUnits=1;
        const auto changed=input.source(100630+invalid);wrongPost=post;
        need(wrongPost.geometry.capture({frame.number,1,100640+invalid,1},&changed,1)==GrassCheck::Ready&&
            FAILED(validateProbePostBumpSceneBatch(wrongPost,frame,{64,64})),"source-safe emboss rejects changed write/blend/mask/offset semantics rather than normalizing original state");
    }
    auto input=postInput(.5f);input.state.polygonOffsetDepthUnit=0;const auto invalidBias=input.source(100650);
    need(saved.capture({frame.number,1,100651,1},&invalidBias,1)!=GrassCheck::Ready&&!saved.ready(),"missing original calibrated depth-unit metadata cannot become a D32 hardware fallback");
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;config.sourceDomain=ReflectionProbeSourceDomain::BoundedBumpGeometry;
    const std::uint32_t mask=ProbePbrOpaque|ProbeSimpleOpaque|ProbeSimpleMask|ProbeLegacyMaterial|ProbeFullbright|ProbeFullbrightMask|ProbeFullbrightShiny|ProbeBump|ProbePostBump;
    for(const auto phase:{ReflectionProbeSourcePhase::Direct,ReflectionProbeSourcePhase::Bounce})
    {const auto profile=reflectionProbeSourceProfile(config,phase);need(config.valid()&&profile.renderMask==mask&&profile.hdrBeforeFinalize&&profile.atmosphericsSkipped&&profile.waterHazeSkipped&&
        !profile.cloudsAllowed&&!profile.starsAllowed&&!profile.ssao&&!profile.localLightsAllowed&&!profile.sunShadowCascades,"bounded source admits exact coherent bump families and no unrelated source layers");
        auto old=config;old.sourceDomain=ReflectionProbeSourceDomain::BoundedShinyGeometry;need(reflectionProbeSourceProfile(old,phase).renderMask==(mask&~(ProbeBump|ProbePostBump)),"existing shiny source profile remains unchanged");
        old.sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;need(reflectionProbeSourceProfile(old,phase).renderMask==reflectionProbeDefaultRenderMask,"default native environment profile retains exact previous render families");}
    auto observation=pf::producerObservation(config,1,0,0);observation.origin={{0,0,0}};
    const auto captured=bump_chain_test::chainCapture(observation,bump_chain_test::chainStamp(2000,17),0);
    need(captured&&captured->bumpBatch.drawn==6&&captured->postBumpBatch.drawn==6&&captured->bumpBatch.seenPhases==3&&captured->postBumpBatch.seenPhases==3,
        "actual collector seals six dedicated deferred and six forward emboss source draws");
    const auto begin=[&](ProbePbrViewerCapture& sink){return sink.begin(captured->source,3,ReflectionProbeSourceDomain::BoundedBumpGeometry)&&sink.camera(captured->source,captured->camera);};
    for(unsigned family=0;family<2;++family)
    {
        for(unsigned invalid=0;invalid<4;++invalid)
        {
            ProbePbrViewerCapture sink;auto camera=family?captured->postBumpBatch.view:captured->bumpBatch.view;if(invalid==3)camera.width=32;
            const auto count=invalid==1?5u:6u,statics=invalid==2?5u:count,rigged=invalid==2?1u:0u,seen=invalid==0?1u:3u;
            need(begin(sink)&&!(family?sink.capturePostBump(captured->postBumpBatch.geometry,camera,count,statics,rigged,seen):
                sink.captureBump(captured->bumpBatch.geometry,camera,count,statics,rigged,seen))&&sink.failed(),"BUMP and POST_BUMP require exact native/physical1:1 counts, actual rigged census, both phases and source camera");
        }
        ProbePbrViewerCapture duplicate;need(begin(duplicate)&&(family?duplicate.emptyPostBump(3):duplicate.emptyBump(3))&&
            !(family?duplicate.emptyPostBump(3):duplicate.emptyBump(3))&&duplicate.failed(),"duplicate empty bump source phases cannot overwrite a captured invocation");
    }
    auto oldConfig=config;oldConfig.sourceDomain=ReflectionProbeSourceDomain::BoundedShinyGeometry;auto oldCamera=captured->camera;
    oldCamera.profile=reflectionProbeSourceProfile(oldConfig,oldCamera.phase);ProbePbrViewerCapture old;
    need(old.begin(captured->source,3,oldConfig.sourceDomain)&&old.camera(captured->source,oldCamera)&&!old.emptyBump(3)&&!old.emptyPostBump(3)&&
        !old.captureBump(captured->bumpBatch.geometry,captured->bumpBatch.view,6,6,0,3)&&!old.capturePostBump(captured->postBumpBatch.geometry,captured->postBumpBatch.view,6,6,0,3),
        "old source domain cannot collect or infer either deferred or forward bump contribution");
    need(!ProbePbrCapturedFace::fullSceneComplete&&!ProbePbrCapturedFace::nativeReplayReady,"bounded contribution ownership never claims full scene completeness");
    std::cout<<"PASS coherent native bump CPU="<<checks<<" devices=0 GPUExecuted=0"<<std::endl;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only coherent bump source evidence");pf::GPU hardware;composition(hardware,output);
    const auto rejected=bump_chain_test::chain(hardware,output/"chain");need(rejected>0,"actual bump registry rejection controls executed");transport_entry_test::requireCleanDebugQueue(hardware);
    std::ofstream report(output/"report.json");report<<"{\"schema\":\"firedodo-native-probe-bump-source-v2\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,"
        "\"radianceEncoding\":\"firedodo-r11g11b10-image-v1\","
        "\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,\"compositionSize\":64,\"compositionCases\":16,\"compositionRoles\":6,"
        "\"collectorToNativeSource\":true,\"chainSubdirectory\":\"chain\",\"fullSceneComplete\":false,\"independentShaderArithmeticOracle\":false,\"crossAPIPixelParityClaimed\":false,"
        "\"staticGeometryOnly\":false,\"identityRiggedParityOnly\":true,\"syntheticDepthUnitFixture\":true,\"GLDepthUnitCalibrationClaimed\":false,\"registryRejectedControls\":"<<rejected<<"}\n";
    report.close();need(bool(report),"bump report commits after strict native source/filter and debug controls");
    std::cout<<"PASS coherent source BUMP/POST_BUMP controls="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");bump_source_test::cpu();
        if(hardware)bump_source_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL coherent bump source: "<<error.what()<<std::endl;return 1;}
}
