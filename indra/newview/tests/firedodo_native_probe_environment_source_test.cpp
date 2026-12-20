// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_BUMP_SOURCE_FIXTURE
#error Script supplies entrypoint-renamed native BUMP source fixture.
#endif
#include FIREDODO_NATIVE_BUMP_SOURCE_FIXTURE
#include "firedodo_native_probe_environment_source_composition.h"
#include "firedodo_native_probe_environment_source_chain.h"
namespace environment_source_test
{
static void cpu()
{
    bump_source_test::cpu();Frame frame;frame.number=110600;frame.reset=Reset::FirstFrame;
    const auto observation=componentObservation(frame.number);auto environment=emptyEnvironment(observation);addSky(environment,observation,false);
    const auto view=opaque::quadView(64);const std::vector<std::array<std::array<float,3>,4>> positions{quadPositions(.5f)};
    const std::vector<std::array<float,3>> normals{{{0,0,1}}};
    environment.terrain.push_back(terrainBatch(frame.number,false,positions,normals,view));setCensus(environment,ProbeEnvironmentFamily::Terrain,1);
    environment.grass.push_back(grassBatch(frame.number,positions,normals,view));setCensus(environment,ProbeEnvironmentFamily::Grass,1);
    environment.trees.push_back(treeBatch(frame.number,positions,normals,view));setCensus(environment,ProbeEnvironmentFamily::Tree,1);
    need(probeEnvironmentBatchValid(environment,observation)&&probeEnvironmentDrawCount(environment)==4,"coherent original sky and three world pools validate device-free");
    std::size_t bytes=0;need(probeEnvironmentPayload(environment,bytes)&&bytes>0,"environment ownership charges original sky and world payloads");
    const auto exact=bytes;need(probeEnvironmentPayload(environment,bytes,exact)&&!probeEnvironmentPayload(environment,bytes,exact-1),"original environment payload exact budget and one-byte overflow are distinct");
    for(unsigned family=0;family<7;++family)
    {
        auto bad=environment;bad.census[family].complete=false;need(!probeEnvironmentBatchValid(bad,observation),"missing completed sky/world invocation cannot be inferred empty");
        bad=environment;++bad.census[family].captured;need(!probeEnvironmentBatchValid(bad,observation),"all seven exact physical/owned census totals must agree");
    }
    auto bad=environment;bad.observed=false;need(!probeEnvironmentBatchValid(bad,observation),"an unobserved environment cannot acquire valid source ownership");
    bad=environment;bad.skyPolicy.frameId++;need(!probeEnvironmentBatchValid(bad,observation),"sky decoder policy cannot outlive its source frame");
    bad=environment;bad.skyPolicy.classicMode=2;need(!probeEnvironmentBatchValid(bad,observation),"unsupported decoder mode cannot be silently reduced to classic");
    bad=environment;bad.skyDomes[0].sample.projection={};need(!probeEnvironmentBatchValid(bad,observation),"sky projection cannot retain a singular malformed source transform");
    bad=environment;bad.skyDomes[0].sample.textures[1]->role=SkyTextureRole::Halo;need(!probeEnvironmentBatchValid(bad,observation),"sky original sampled texture role cannot drift");
    bad=environment;bad.terrain[0].view.width=32;need(!probeEnvironmentBatchValid(bad,observation),"terrain shares original world source eye extent");
    bad=environment;bad.grass[0].view.clear[0]=.5f;need(!probeEnvironmentBatchValid(bad,observation),"grass cannot issue a second distinct world clear");
    bad=environment;bad.grass[0].view.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
    need(!probeEnvironmentBatchValid(bad,observation),"world grass cannot invent a weighted source branch");
    bad=environment;bad.trees[0].view.matrices.clear();need(!probeEnvironmentBatchValid(bad,observation),"tree source matrices must cover every actual draw");
    bad=environment;bad.terrain[0].snapshot.clear();need(!probeEnvironmentBatchValid(bad,observation),"terrain census cannot retain missing original geometry or assets");
    auto bounce=observation;bounce.phase=ReflectionProbeSourcePhase::Bounce;auto bounceEmpty=emptyEnvironment(bounce);
    need(probeEnvironmentBatchValid(bounceEmpty,bounce),"bounce explicitly observes a real empty cloud invocation");
    auto directEmpty=emptyEnvironment(observation);need(probeEnvironmentBatchValid(directEmpty,observation),"direct explicitly records stock skipped cloud invocation");
    directEmpty.pass(ProbeEnvironmentFamily::Clouds)={true,true,false,0,0};need(!probeEnvironmentBatchValid(directEmpty,observation),"direct cannot replace skipped cloud semantics with observed empty");
    std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbr,simple);
    ProbeLegacyGeometryBatch legacy;legacy.observed=true;ProbeBumpGeometryBatch bump;bump.observed=true;
    need(SUCCEEDED(ProbePbrGeometryFrame::validateEnvironmentScene(pbr,simple,legacy,bump,environment,frame,{64,64})),"native shared world geometry accepts original terrain grass and tree families");
    auto stale=frame;stale.number++;need(FAILED(ProbePbrGeometryFrame::validateEnvironmentScene(pbr,simple,legacy,bump,environment,stale,{64,64})),"shared world generation cannot consume another source frame");
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
    auto previous=config;previous.sourceDomain=ReflectionProbeSourceDomain::BoundedBumpGeometry;
    const auto added=ProbeSky|ProbeWindlightSky|ProbeTerrain|ProbeGrass|ProbeTree;
    for(const auto phase:{ReflectionProbeSourcePhase::Direct,ReflectionProbeSourcePhase::Bounce})
    {const auto profile=reflectionProbeSourceProfile(config,phase),old=reflectionProbeSourceProfile(previous,phase);
        need(config.valid()&&profile.renderMask==(old.renderMask|added|(phase==ReflectionProbeSourcePhase::Bounce?ProbeClouds:0u))&&
            profile.hdrBeforeFinalize&&profile.atmosphericsSkipped&&profile.waterHazeSkipped&&
            profile.cloudsAllowed==(phase==ReflectionProbeSourcePhase::Bounce)&&!profile.starsAllowed&&!profile.ssao&&!profile.localLightsAllowed&&!profile.sunShadowCascades&&
            !(profile.renderMask&(ProbeWater|ProbeVoidWater)),"environment source profile adds exact original world/sky families while excluding water and unrelated effects");}
    auto sourceObservation=pf::producerObservation(config,1,0,0);sourceObservation.origin={{0,0,0}};
    const auto capture=environment_chain_test::chainCapture(sourceObservation,environment_chain_test::chainStamp(2000,17),0);
    need(capture&&capture->environment.observed&&probeEnvironmentDrawCount(capture->environment)==19,"actual collector seals sky plus18 original world face patches");
    const auto begin=[&](ProbePbrViewerCapture& sink){return sink.begin(capture->source,3,config.sourceDomain)&&sink.camera(capture->source,capture->camera);};
    ProbePbrViewerCapture duplicate;need(begin(duplicate)&&duplicate.captureEnvironment(capture->environment)&&!duplicate.captureEnvironment(capture->environment)&&duplicate.failed(),"collector rejects duplicate coherent environment capture");
    ProbePbrViewerCapture owned;auto caller=capture->environment;
    need(begin(owned)&&owned.captureEnvironment(caller),"collector accepts deeply owned original environment packet");
    const auto originalPixel=caller.skyDomes[0].sample.textures[1]->mips[0].bytes[0];caller.skyDomes[0].sample.textures[1]->mips[0].bytes[0]^=255;caller.terrain.clear();caller.grass.clear();caller.trees.clear();
    need(owned.current()->environment.skyDomes[0].sample.textures[1]->mips[0].bytes[0]==originalPixel&&owned.current()->environment.terrain.size()==1&&
        owned.current()->environment.grass.size()==1&&owned.current()->environment.trees.size()==1,"all original environment geometry and assets survive caller mutation/destruction");
    auto narrowCamera=capture->camera;narrowCamera.profile=reflectionProbeSourceProfile(previous,narrowCamera.phase);ProbePbrViewerCapture narrow;
    need(narrow.begin(capture->source,3,previous.sourceDomain)&&narrow.camera(capture->source,narrowCamera)&&!narrow.captureEnvironment(capture->environment),"preceding source domain cannot acquire environment payload");
    ProbePbrViewerCapture budget;need(begin(budget)&&!budget.reserveEnvironment(ProbePbrViewerCapture::maxPayloadBytes+1)&&budget.failed(),"collector shared reservation rejects oversized environment ownership before copying");
    const std::vector<std::uint8_t> pixels{0,0,0,0,255,255,255,255,0,8,64,0,1,16,128,0};
    const auto encoded=environment_chain_test::radianceImageJson(pixels,4,35);need(encoded.find("\"case\":4")!=std::string::npos&&encoded.find("[2047,2047,1023]")!=std::string::npos,"all five filtered source cases retain exact numeric channel bits in JSON");
    need(!ProbePbrCapturedFace::fullSceneComplete&&!ProbePbrCapturedFace::nativeReplayReady,"bounded environment ownership does not claim a complete live scene");
    std::cout<<"PASS coherent native environment CPU="<<checks<<" devices=0 GPUExecuted=0"<<std::endl;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only coherent environment evidence");pf::GPU hardware;composition(hardware,output);
    const auto rejected=environment_chain_test::chain(hardware,output/"chain");need(rejected>=100,"actual environment registry rejection controls execute in all five source variants");
    transport_entry_test::requireCleanDebugQueue(hardware);
    std::ofstream report(output/"report.json");report<<"{\"schema\":\"firedodo-native-probe-environment-source-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,"
        "\"radianceEncoding\":\"firedodo-r11g11b10-image-v1\",\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,"
        "\"compositionSize\":64,\"compositionCases\":16,\"compositionRoles\":6,\"collectorToNativeSource\":true,\"chainSubdirectory\":\"chain\",\"fullSceneComplete\":false,"
        "\"independentShaderArithmeticOracle\":false,\"crossAPIPixelParityClaimed\":false,\"staticGeometryOnly\":true,\"singleWorldLightingPass\":true,"
        "\"separateSkyD24AndWorldD32\":true,\"registryRejectedControls\":"<<rejected<<"}\n";
    report.close();need(bool(report),"environment report commits after native source/filter and strict D3D12 debug proof");
    std::cout<<"PASS coherent environment source GPU="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try{const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");environment_source_test::cpu();
        if(hardware)environment_source_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL coherent environment source: "<<error.what()<<std::endl;return 1;}
}
