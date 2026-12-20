// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_SOURCE_TRANSPORT_FIXTURE
#error Script supplies the entrypoint-renamed native PBR transport fixture.
#endif
#include FIREDODO_NATIVE_SOURCE_TRANSPORT_FIXTURE
#include "firedodo_native_probe_opaque_source_composition.h"
#include "firedodo_native_probe_opaque_source_chain.h"

namespace opaque_source_test
{
static void cpu()
{
    transport_entry_test::cpu();
    Frame frame;frame.number=71000;frame.reset=Reset::FirstFrame;
    std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;
    emptyFamilies(pbr,simple);
    const auto validate=[&](const std::vector<ProbePbrGeometryBatch>& p,const std::vector<ProbeSimpleGeometryBatch>& s) {
        return ProbePbrGeometryFrame::validateMixed(p,s,frame,{64,64});
    };
    need(FAILED(validate(pbr,simple)),"four observed empty invocations cannot certify a source");
    simple[0]=simpleQuad(TexturedMeshMode::OpaqueSimple,.8f,frame.number);
    need(SUCCEEDED(validate(pbr,simple)),"real Simple-only source accepts both observed empty PBR families");
    pbr[0]=pbrQuad(PbrMeshMode::Opaque,.6f,frame.number,true);
    pbr[1]=pbrQuad(PbrMeshMode::AlphaMask,.4f,frame.number,false);
    simple[1]=simpleQuad(TexturedMeshMode::AlphaMask,.2f,frame.number);
    need(SUCCEEDED(validate(pbr,simple)),"all four real native families admit without a GPU");
    auto bad=simple;std::swap(bad[0],bad[1]);need(FAILED(validate(pbr,bad)),"Simple physical order cannot reverse");
    bad=simple;bad[1].observed=false;need(FAILED(validate(pbr,bad)),"missing Simple mask invocation is not empty");
    bad=simple;bad[1].mode=TexturedMeshMode::GrassMask;need(FAILED(validate(pbr,bad)),"grass mode cannot impersonate Simple mask");
    bad=simple;bad[1].view.width=32;need(FAILED(validate(pbr,bad)),"Simple source-eye extent must match PBR");
    bad=simple;bad[1].view.clear[0]=.5f;need(FAILED(validate(pbr,bad)),"Simple cannot request a different MRT clear");
    bad=simple;bad.pop_back();need(FAILED(validate(pbr,bad)),"one Simple family cannot hide missing second invocation");
    auto wrongPbr=pbr;wrongPbr[1].observed=false;need(FAILED(validate(wrongPbr,simple)),"mixed source still requires PBR mask census");
    auto wrongFrame=frame;++wrongFrame.number;
    need(FAILED(ProbePbrGeometryFrame::validateMixed(pbr,simple,wrongFrame,{64,64})),"mixed source cannot consume another frame");
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedOpaqueGeometry;
    need(config.valid()&&reflectionProbeSourceProfile(config,ReflectionProbeSourcePhase::Direct).hdrBeforeFinalize,
        "explicit native bounded opaque domain has valid source policy");
    auto observation=pf::producerObservation(config,1,0,0);observation.origin={{0,0,0}};
    const auto capture=opaque_chain_test::chainCapture(observation,opaque_chain_test::chainStamp(2000,17),false);
    need(capture&&capture->simpleBatches[0].drawn==3&&capture->simpleBatches[1].drawn==3&&
        capture->batches[0].drawn==3&&capture->batches[1].drawn==3&&capture->pbr.hasLegacyLightFunc(),
        "real CPU collector seals all four source families and original legacy lookup");
    ProbePbrViewerCapture duplicate;
    need(duplicate.begin(capture->source,3,ReflectionProbeSourceDomain::BoundedOpaqueGeometry)&&
        duplicate.camera(capture->source,capture->camera),"mixed collector begins with actual source context");
    need(duplicate.emptySimple(TexturedMeshMode::OpaqueSimple,0)&&
        !duplicate.emptySimple(TexturedMeshMode::OpaqueSimple,0)&&duplicate.failed(),
        "duplicate Simple invocation invalidates bounded capture");
    ProbePbrViewerCapture narrow;
    auto narrowObservation=capture->camera;
    auto narrowConfig=config;narrowConfig.sourceDomain=ReflectionProbeSourceDomain::BoundedPbrGeometry;
    narrowObservation.profile=reflectionProbeSourceProfile(narrowConfig,ReflectionProbeSourcePhase::Direct);
    need(narrow.begin(capture->source,3)&&narrow.camera(capture->source,narrowObservation),
        "legacy PBR-only capture remains distinct from mixed source");
    need(!narrow.captureSimple(TexturedMeshMode::OpaqueSimple,capture->simpleBatches[0].geometry,
        capture->simpleBatches[0].view,3,3,0,0),"PBR-only domain rejects a Simple contribution");
    const auto start=[&](ProbePbrViewerCapture& sink) {
        return sink.begin(capture->source,3,ReflectionProbeSourceDomain::BoundedOpaqueGeometry)&&
            sink.camera(capture->source,capture->camera);
    };
    ProbePbrViewerCapture missingLookup;
    auto missingPbr=capture->pbr;missingPbr.legacyLightFunc={};
    need(start(missingLookup)&&!missingLookup.lighting(capture->selection,capture->lighting,missingPbr)&&missingLookup.failed(),
        "mixed lighting rejects a missing legacy lookup before native device creation");
    ProbePbrViewerCapture incomplete;
    need(start(incomplete)&&incomplete.empty(PbrMeshMode::Opaque,0)&&incomplete.empty(PbrMeshMode::AlphaMask,0)&&
        incomplete.emptySimple(TexturedMeshMode::OpaqueSimple,0)&&
        incomplete.lighting(capture->selection,capture->lighting,capture->pbr)&&
        !incomplete.finish(capture->source,capture->selection)&&!incomplete.sealed(),
        "mixed collector cannot seal an omitted Simple mask invocation");
    ProbePbrViewerCapture wrongSkin;
    need(start(wrongSkin)&&!wrongSkin.captureSimple(TexturedMeshMode::OpaqueSimple,capture->simpleBatches[0].geometry,
        capture->simpleBatches[0].view,3,1,2,0)&&wrongSkin.failed(),
        "Simple CPU collector rejects rigged census unsupported by original geometry");
    ProbePbrViewerCapture wrongExtent;
    auto changedView=capture->simpleBatches[0].view;changedView.width=128;
    need(start(wrongExtent)&&!wrongExtent.captureSimple(TexturedMeshMode::OpaqueSimple,capture->simpleBatches[0].geometry,
        changedView,3,3,0,0)&&wrongExtent.failed(),"Simple CPU collector rejects a different source-eye extent");
    ProbePbrViewerCapture changedCamera;
    auto movedCamera=capture->camera;movedCamera.origin[0]+=1;
    need(changedCamera.begin(capture->source,3,ReflectionProbeSourceDomain::BoundedOpaqueGeometry)&&
        !changedCamera.camera(capture->source,movedCamera)&&changedCamera.failed(),
        "mixed collector rejects a camera observation from another source origin");
    need(!ProbePbrCapturedFace::fullSceneComplete&&!ProbePbrCapturedFace::nativeReplayReady,
        "bounded CPU data does not claim a live full scene or replay readiness");
    std::cout<<"PASS bounded mixed opaque CPU controls="<<checks<<" devices=0 GPUExecuted=0"<<std::endl;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"mixed evidence directory is create-only");
    pf::GPU hardware;composition(hardware,output);
    const auto rejected=opaque_chain_test::chain(hardware,output/"chain");
    need(rejected>=5,"mixed native-publication rejection controls are positive");
    transport_entry_test::requireCleanDebugQueue(hardware);
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-opaque-source-v1\",\"status\":\"pass\","
        "\"hardwareGPUExecuted\":true,\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,"
        "\"GLImageUploadsToNative\":0,\"compositionSize\":64,\"compositionCases\":6,\"compositionRoles\":5,"
        "\"collectorToNativeSource\":true,\"chainSubdirectory\":\"chain\",\"fullSceneComplete\":false,"
        "\"independentShaderArithmeticOracle\":false,\"crossAPIPixelParityClaimed\":false,"
        "\"staticGeometryOnly\":true,\"registryRejectedControls\":"<<rejected<<"}\n";
    report.close();need(bool(report),"mixed opaque report committed after native execution and debug validation");
    std::cout<<"PASS mixed Simple/PBR collector -> shared G-buffer -> native source/filter checks="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try
    {
        const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only");
        const bool gpu=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||gpu,"usage: --cpu-only | --output <new-directory>");
        opaque_source_test::cpu();
        if(gpu)opaque_source_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));
        return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL mixed opaque source: "<<error.what()<<std::endl;return 1;}
}
