// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_MATERIAL_SOURCE_FIXTURE
#error Script supplies entrypoint-renamed bounded material fixture.
#endif
#include FIREDODO_NATIVE_MATERIAL_SOURCE_FIXTURE
#include "firedodo_native_probe_fullbright_source_composition.h"
#include "firedodo_native_probe_fullbright_source_chain.h"

namespace fullbright_source_test
{
static void cpu()
{
    material::cpu();
    Frame frame;frame.number=94000;frame.reset=Reset::FirstFrame;
    auto original=batch(false,.5f,frame.number);auto mask=batch(true,.4f,frame.number);
    auto fullbright=emptyBatches();
    const auto validate=[&](const std::vector<ProbeFullbrightSceneBatch>& value) {
        return validateProbeFullbrightSceneBatches(value,frame,{64,64});};
    need(SUCCEEDED(validate(fullbright)),"both source fullbright families may be explicitly empty");
    fullbright[0]=original;fullbright[1]=mask;
    need(SUCCEEDED(validate(fullbright)),"ordinary/mask fullbright retain exact frame, RGB/depth/blend source state");
    auto bad=fullbright;std::swap(bad[0],bad[1]);need(FAILED(validate(bad)),"fullbright mask cannot precede ordinary source");
    bad=fullbright;bad[0].observed=false;need(FAILED(validate(bad)),"unobserved fullbright base is not empty");
    bad=fullbright;bad[1].alphaMask=false;need(FAILED(validate(bad)),"mask packet mode cannot impersonate base source");
    bad=fullbright;bad[0].view.width=32;need(FAILED(validate(bad)),"fullbright source-eye extent cannot change");
    bad=fullbright;bad[0].view.matrices.clear();need(FAILED(validate(bad)),"fullbright source cannot lose actual matrices");
    bad=fullbright;bad[1].view.matrices[0].skin.joints.resize(1);need(FAILED(validate(bad)),"fullbright static draw cannot invent weighted palette");
    auto next=frame;++next.number;need(FAILED(validateProbeFullbrightSceneBatches(fullbright,next,{64,64})),"fullbright frame identity cannot change");
    auto authored=input(false,.5f);auto source=authored.source(94100);FullbrightSnapshot owned;
    need(owned.capture({frame.number,1,94101,1},&source,1)==GrassCheck::Ready,"fullbright source deep capture");
    const auto bytes=owned.textures()[0].mips[0].bytes;authored.texture.mips[0].bytes.clear();authored.vertices[0].uv[0]=100;
    need(owned.textures()[0].mips[0].bytes==bytes&&owned.vertices()[0].uv[0]!=100,
        "original fullbright images and transformed source UVs survive authoring destruction");
    for(unsigned state=0;state<5;++state)
    {
        auto inputValue=input(false,.5f);if(state==0)inputValue.state.colorWriteMask=15;
        if(state==1)inputValue.state.depthWrite=false;if(state==2)inputValue.state.depthTest=false;
        if(state==3)inputValue.state.blendEnabled=true;if(state==4)inputValue.state.depthFunction=0x0207;
        auto changed=inputValue.source(94200+state);ProbeFullbrightSceneBatch wrong;wrong.alphaMask=false;wrong.observed=true;wrong.view=original.view;
        need(wrong.geometry.capture({frame.number,1,94300+state,1},&changed,1)==GrassCheck::Ready,"generic fullbright snapshot preserves actual non-source-safe state");
        bad=fullbright;bad[0]=wrong;need(FAILED(validate(bad)),"bounded source refuses altered actual fullbright write/depth/blend state");
    }
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedFullbrightGeometry;
    need(config.valid(),"bounded source fullbright uses distinct native generation policy");
    auto observation=pf::producerObservation(config,1,0,0);observation.origin={{0,0,0}};
    const auto capture=fullbright_chain_test::chainCapture(observation,fullbright_chain_test::chainStamp(2000,17),false);
    need(capture&&capture->fullbrightBatches[0].drawn==6&&capture->fullbrightBatches[0].physicalDraws==6&&
        capture->fullbrightBatches[0].seenPhases==3&&capture->fullbrightBatches[1].observed,
        "actual collector seals physical/native fullbright census and explicit empty mask phases");
    const auto begin=[&](ProbePbrViewerCapture& sink) {
        return sink.begin(capture->source,3,ReflectionProbeSourceDomain::BoundedFullbrightGeometry)&&sink.camera(capture->source,capture->camera);};
    const auto& captured=capture->fullbrightBatches[0];
    ProbePbrViewerCapture split;
    need(begin(split)&&split.captureFullbright(false,captured.geometry,captured.view,5,5,0,3)&&
        split.current()->fullbrightBatches[0].drawn==6&&split.current()->fullbrightBatches[0].physicalDraws==5&&
        split.current()->fullbrightBatches[0].staticDraws==6&&split.current()->fullbrightBatches[0].staticPhysical==5,
        "collector preserves six split native draws from five observed static physical submissions");
    for(unsigned invalid=0;invalid<4;++invalid)
    {
        ProbePbrViewerCapture sink;auto view=captured.view;if(invalid==3)view.width=128;
        need(begin(sink)&&!sink.captureFullbright(false,captured.geometry,view,invalid==1?5u:6u,invalid==2?5u:6u,
            invalid==2?1u:0u,invalid==0?1u:3u)&&sink.failed(),"collector refuses incomplete physical phases/counts/source camera");
    }
    ProbePbrViewerCapture duplicate;need(begin(duplicate)&&duplicate.emptyFullbright(false,3)&&
        !duplicate.emptyFullbright(false,3)&&duplicate.failed(),"duplicate fullbright physical capture cannot overwrite source");
    std::cout<<"PASS bounded fullbright source CPU="<<checks<<" devices=0 GPUExecuted=0"<<std::endl;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only fullbright source evidence");
    pf::GPU hardware;composition(hardware,output);
    const auto rejected=fullbright_chain_test::chain(hardware,output/"chain");need(rejected>=13,"fullbright actual-publication guards executed");
    transport_entry_test::requireCleanDebugQueue(hardware);
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-fullbright-source-v1\",\"status\":\"pass\","
        "\"hardwareGPUExecuted\":true,\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,"
        "\"GLImageUploadsToNative\":0,\"compositionSize\":64,\"compositionCases\":12,\"compositionRoles\":6,"
        "\"collectorToNativeSource\":true,\"chainSubdirectory\":\"chain\",\"fullSceneComplete\":false,"
        "\"independentShaderArithmeticOracle\":false,\"crossAPIPixelParityClaimed\":false,"
        "\"staticGeometryOnly\":true,\"registryRejectedControls\":"<<rejected<<"}\n";
    report.close();need(bool(report),"fullbright report committed after native source/filter and complete debug checks");
    std::cout<<"PASS native fullbright source after actual material lighting controls="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try
    {
        const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),gpu=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||gpu,"usage: --cpu-only | --output <new-directory>");fullbright_source_test::cpu();
        if(gpu)fullbright_source_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL fullbright source: "<<error.what()<<std::endl;return 1;}
}
