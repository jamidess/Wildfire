// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_FULLBRIGHT_SOURCE_FIXTURE
#error Script supplies entrypoint-renamed original bounded fullbright fixture.
#endif
#include FIREDODO_NATIVE_FULLBRIGHT_SOURCE_FIXTURE
#include "firedodo_native_probe_shiny_source_composition.h"
#include "firedodo_native_probe_shiny_source_chain.h"
namespace shiny_source_test
{
static void cpu()
{
    bright::cpu();Frame frame;frame.number=99000;frame.reset=Reset::FirstFrame;
    auto original=batch(.5f,frame.number);const auto validate=[&](const ProbeFullbrightShinySceneBatch& value) {
        return validateProbeFullbrightShinySceneBatch(value,frame,{64,64});};
    ProbeFullbrightShinySceneBatch empty;empty.observed=true;
    need(SUCCEEDED(validate(empty))&&SUCCEEDED(validate(original)),"observed empty and original static shiny sources validate without devices");
    auto bad=original;bad.observed=false;need(FAILED(validate(bad)),"unobserved shiny pool cannot be inferred empty");
    bad=original;bad.view.width=128;need(FAILED(validate(bad)),"shiny source-eye extent cannot drift");
    bad=original;bad.view.matrices.clear();need(FAILED(validate(bad)),"shiny source must preserve original camera matrices");
    bad=original;bad.view.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
    need(FAILED(validate(bad)),"static shiny draw cannot impersonate weighted source");
    auto next=frame;++next.number;need(FAILED(validateProbeFullbrightShinySceneBatch(original,next,{64,64})),"shiny frame mismatch rejects atomically");
    bad=empty;bad.environmentTransform=original.environmentTransform;need(FAILED(validate(bad)),"empty shiny pool cannot retain invented environment metadata");
    auto authored=input(.5f);auto draw=authored.source(99100);FullbrightShinySnapshot snapshot;
    need(snapshot.capture({frame.number,1,99101,1},&draw,1)==GrassCheck::Ready,"source shiny snapshot captures original indexed geometry");
    const auto pixels=snapshot.geometry().textures()[0].mips[0].bytes;
    authored.texture.mips[0].bytes.clear();authored.vertices[0].normal[0]=100;authored.vertices[0].color[3]=0;
    need(snapshot.geometry().textures()[0].mips[0].bytes==pixels&&snapshot.geometry().vertices()[0].normal[0]!=100&&
        snapshot.geometry().vertices()[0].color[3]==128,"source shiny deep owns reflection strength, surface normal and original diffuse texture");
    for(unsigned invalid=0;invalid<5;++invalid)
    {
        auto changed=input(.5f);if(invalid==0)changed.state.colorWriteMask=15;if(invalid==1)changed.state.depthWrite=false;
        if(invalid==2)changed.state.blendEnabled=false;if(invalid==3)changed.state.cullEnabled=false;if(invalid==4)changed.state.depthFunction=0x0207;
        const auto source=changed.source(99200+invalid);bad=original;
        need(bad.geometry.capture({frame.number,1,99210+invalid,1},&source,1)==GrassCheck::Ready&&FAILED(validate(bad)),
            "bounded shiny source rejects changed actual RGB/depth/blend/cull state rather than normalizing it");
    }
    auto rigged=batch(.5f,frame.number,128,4);need(SUCCEEDED(validate(rigged)),"identity weighted shiny source retains actual palette and packed weights");
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;config.sourceDomain=ReflectionProbeSourceDomain::BoundedShinyGeometry;
    need(config.valid(),"bounded shiny source has a separate native update domain");
    auto observation=pf::producerObservation(config,1,0,0);observation.origin={{0,0,0}};
    const auto captured=shiny_chain_test::chainCapture(observation,shiny_chain_test::chainStamp(2000,17),false);
    need(captured&&captured->shinyBatch.observed&&captured->shinyBatch.drawn==6&&captured->shinyBatch.physicalDraws==6&&
        captured->shinyBatch.seenPhases==3&&captured->shinyBatch.environmentTransform==captured->pbr.environmentTransform,
        "actual collector seals six native shiny walls with exact environment and completed physical phases");
    const auto begin=[&](ProbePbrViewerCapture& sink) {return sink.begin(captured->source,3,ReflectionProbeSourceDomain::BoundedShinyGeometry)&&sink.camera(captured->source,captured->camera);};
    const auto& source=captured->shinyBatch;ProbePbrViewerCapture split;
    need(begin(split)&&split.captureShiny(source.geometry,source.view,source.environmentTransform,5,5,0,3)&&
        split.current()->shinyBatch.drawn==6&&split.current()->shinyBatch.physicalDraws==5,
        "shiny indexed runs preserve distinct native and physical submission census");
    for(unsigned invalid=0;invalid<4;++invalid)
    {
        ProbePbrViewerCapture sink;auto camera=source.view;if(invalid==3)camera.width=32;
        need(begin(sink)&&!sink.captureShiny(source.geometry,camera,source.environmentTransform,invalid==1?5u:6u,
            invalid==2?5u:6u,invalid==2?1u:0u,invalid==0?1u:3u)&&sink.failed(),
            "shiny collector rejects missing phases, physical census drift, unsupported rigged census and source camera");
    }
    ProbePbrViewerCapture duplicate;need(begin(duplicate)&&duplicate.emptyShiny(3)&&!duplicate.emptyShiny(3)&&duplicate.failed(),
        "duplicate shiny pool cannot silently overwrite original source data");
    const auto prepare=[&](ProbePbrViewerCapture& sink) {
        return begin(sink)&&sink.empty(PbrMeshMode::Opaque,0)&&sink.empty(PbrMeshMode::AlphaMask,0)&&
            sink.emptySimple(TexturedMeshMode::OpaqueSimple,0)&&sink.emptySimple(TexturedMeshMode::AlphaMask,0)&&
            sink.emptyLegacy(0)&&sink.emptyFullbright(false,3)&&sink.emptyFullbright(true,3);};
    auto different=source.environmentTransform;different[0]=.7f;
    ProbePbrViewerCapture before;
    need(prepare(before)&&before.captureShiny(source.geometry,source.view,different,6,6,0,3)&&
        before.lighting(captured->selection,captured->lighting,captured->pbr)&&!before.finish(captured->source,captured->selection)&&
        !before.sealed(),"shiny observed before lighting cannot seal with a different final source environment");
    ProbePbrViewerCapture matching;
    need(prepare(matching)&&matching.captureShiny(source.geometry,source.view,source.environmentTransform,6,6,0,3)&&
        matching.lighting(captured->selection,captured->lighting,captured->pbr)&&matching.finish(captured->source,captured->selection)&&
        matching.sealed(),"matching shiny environment observed before lighting seals original source ownership");
    ProbePbrViewerCapture after;
    need(prepare(after)&&after.lighting(captured->selection,captured->lighting,captured->pbr)&&
        !after.captureShiny(source.geometry,source.view,different,6,6,0,3)&&after.failed(),
        "shiny observed after lighting rejects finite environment mismatch immediately");
    ProbePbrViewerCapture nonfinite;different[0]=(std::numeric_limits<float>::quiet_NaN)();
    need(prepare(nonfinite)&&!nonfinite.captureShiny(source.geometry,source.view,different,6,6,0,3)&&nonfinite.failed(),
        "nonfinite original shiny environment rejects before native ownership");
    ProbePbrViewerCapture allEmpty;
    need(prepare(allEmpty)&&allEmpty.emptyShiny(3)&&allEmpty.lighting(captured->selection,captured->lighting,captured->pbr)&&
        allEmpty.finish(captured->source,captured->selection)&&allEmpty.sealed(),
        "complete empty CPU contribution is observed without claiming native clear-only scene readiness");
    for(const auto domain:{ReflectionProbeSourceDomain::BoundedMaterialGeometry,ReflectionProbeSourceDomain::BoundedFullbrightGeometry})
    {
        auto oldConfig=config;oldConfig.sourceDomain=domain;auto oldObservation=captured->camera;
        oldObservation.profile=reflectionProbeSourceProfile(oldConfig,oldObservation.phase);ProbePbrViewerCapture old;
        need(old.begin(captured->source,3,domain)&&old.camera(captured->source,oldObservation)&&
            !old.emptyShiny(3)&&!old.captureShiny(source.geometry,source.view,source.environmentTransform,6,6,0,3),
            "old material/fullbright source domains cannot collect or infer shiny pool contributions");
    }
    std::cout<<"PASS bounded native shiny CPU="<<checks<<" devices=0 GPUExecuted=0"<<std::endl;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only source shiny evidence");
    pf::GPU hardware;composition(hardware,output);
    const auto rejected=shiny_chain_test::chain(hardware,output/"chain");need(rejected>=19,"all actual shiny registry rejection controls execute");
    transport_entry_test::requireCleanDebugQueue(hardware);std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-shiny-source-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,"
        "\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,"
        "\"compositionSize\":64,\"compositionCases\":12,\"compositionRoles\":6,\"collectorToNativeSource\":true,"
        "\"chainSubdirectory\":\"chain\",\"fullSceneComplete\":false,\"independentShaderArithmeticOracle\":false,"
        "\"crossAPIPixelParityClaimed\":false,\"staticGeometryOnly\":false,\"identityRiggedParityOnly\":true,"
        "\"registryRejectedControls\":"<<rejected<<"}\n";
    report.close();need(bool(report),"shiny source report commits after strict native debug and loss controls");
    std::cout<<"PASS source shiny between fullbright base/mask with native spatial feedback controls="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try
    {
        const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only"),hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");shiny_source_test::cpu();
        if(hardware)shiny_source_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL source shiny: "<<error.what()<<std::endl;return 1;}
}
