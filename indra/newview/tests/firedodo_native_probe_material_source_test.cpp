// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_OPAQUE_SOURCE_FIXTURE
#error Script supplies entrypoint-renamed bounded opaque fixture.
#endif
#include FIREDODO_NATIVE_OPAQUE_SOURCE_FIXTURE
#include "firedodo_native_probe_material_source_composition.h"
#include "firedodo_native_probe_material_source_chain.h"

namespace material_source_test
{
static void cpu()
{
    opaque::cpu();
    Frame frame;frame.number=84000;frame.reset=Reset::FirstFrame;
    std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbr,simple);
    const auto validate=[&](const ProbeLegacyGeometryBatch& material) {
        return ProbePbrGeometryFrame::validateMaterialScene(pbr,simple,material,frame,{64,64});};
    ProbeLegacyGeometryBatch material;material.observed=true;
    need(FAILED(validate(material)),"all five observed empty pools cannot certify a source");
    material=legacyBatch(LegacyMaterialAlphaMode::Opaque,.8f,frame.number);
    need(SUCCEEDED(validate(material)),"original static legacy-only source is admitted with empty other pools");
    auto bad=material;bad.observed=false;need(FAILED(validate(bad)),"legacy pool invocation must be observed");
    bad=material;bad.view.width=32;need(FAILED(validate(bad)),"legacy source-eye extent must match target");
    bad=material;bad.view.matrices.clear();need(FAILED(validate(bad)),"legacy source cannot omit camera matrices");
    bad=material;bad.view.matrices[0].skin.joints.resize(1);need(FAILED(validate(bad)),"static source cannot masquerade as rigged palette");
    auto moved=frame;++moved.number;need(FAILED(ProbePbrGeometryFrame::validateMaterialScene(pbr,simple,material,moved,{64,64})),
        "legacy source frame cannot drift from exact source observation");
    pbr[0]=opaque::pbrQuad(PbrMeshMode::Opaque,.6f,frame.number,false);
    need(SUCCEEDED(validate(material)),"PBR and legacy may share exact source camera");
    bad=material;bad.view.clear[0]=.1f;need(FAILED(validate(bad)),"legacy cannot independently clear shared MRTs");
    auto mask=legacyBatch(LegacyMaterialAlphaMode::AlphaMask,.6f,frame.number);
    auto emissive=legacyBatch(LegacyMaterialAlphaMode::Emissive,.5f,frame.number);
    appendLegacy(bad,{material,mask,emissive},frame.number);
    need(SUCCEEDED(validate(bad))&&bad.geometry.hasAlphaMask(),"all ordered legacy alpha variants share one material pool");
    appendLegacy(bad,{mask,material},frame.number);
    need(FAILED(validate(bad)),"legacy static material pass order cannot reverse");
    auto input=legacyInput(LegacyMaterialAlphaMode::Opaque,.5f);auto source=input.source(84001);
    LegacyMaterialSnapshot owned;need(owned.capture({frame.number,1,84002,1},&source,1)==GrassCheck::Ready,"original material source captured");
    const auto original=owned.textures()[1].mips[0].bytes;
    input.textures[1].mips[0].bytes.clear();input.vertices[0].uv[1][0]=100;
    need(owned.textures()[1].mips[0].bytes==original&&owned.vertices()[0].uv[1][0]!=100,
        "source snapshot deep owns original normal maps and independent baked UVs");
    input=legacyInput(LegacyMaterialAlphaMode::Opaque,.5f);source=input.source(84001);source.textures[2]=nullptr;
    need(owned.capture({frame.number,1,84002,1},&source,1)==GrassCheck::Missing&&!owned.ready(),"missing original material asset cannot be fabricated");
    input=legacyInput(LegacyMaterialAlphaMode::Opaque,.5f);source=input.source(84001);
    source.material.alphaMode=static_cast<LegacyMaterialAlphaMode>(1);
    need(owned.capture({frame.number,1,84002,1},&source,1)==GrassCheck::Unsupported,"blended material is outside bounded nonblended source");
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedMaterialGeometry;
    need(config.valid(),"bounded material source is a separate native policy domain");
    auto observation=pf::producerObservation(config,1,0,0);observation.origin={{0,0,0}};
    const auto capture=material_chain_test::chainCapture(observation,material_chain_test::chainStamp(2000,17),false);
    need(capture&&capture->legacyBatch.observed&&capture->legacyBatch.seenPasses==0xffffff&&capture->legacyBatch.drawn==6,
        "actual collector freezes complete 24-pass source census and six original material walls");
    const auto begin=[&](ProbePbrViewerCapture& sink) {
        return sink.begin(capture->source,3,ReflectionProbeSourceDomain::BoundedMaterialGeometry)&&sink.camera(capture->source,capture->camera);};
    const auto reject=[&](const ProbeLegacyCapturedBatch& batch,std::size_t eligible,std::size_t statics,std::size_t rigged,unsigned seen) {
        ProbePbrViewerCapture sink;need(begin(sink)&&!sink.captureLegacy(batch.geometry,batch.view,eligible,statics,rigged,0,seen)&&sink.failed(),
            "actual collector refuses incomplete or inconsistent material source census");};
    const auto& batch=capture->legacyBatch;
    reject(batch,6,6,0,0xfffffe);reject(batch,5,5,0,0xffffff);reject(batch,6,5,1,0xffffff);
    auto wrong=batch;wrong.view.width=128;reject(wrong,6,6,0,0xffffff);
    wrong=batch;wrong.view.matrices.clear();reject(wrong,6,6,0,0xffffff);
    ProbePbrViewerCapture duplicate;need(begin(duplicate)&&duplicate.emptyLegacy(0)&&!duplicate.emptyLegacy(0)&&duplicate.failed(),
        "duplicate complete material pool cannot silently overwrite a captured source");
    ProbePbrViewerCapture incomplete;need(begin(incomplete),"material collector opens for missing pool check");
    need(incomplete.empty(PbrMeshMode::Opaque,0)&&incomplete.empty(PbrMeshMode::AlphaMask,0)&&
        incomplete.emptySimple(TexturedMeshMode::OpaqueSimple,0)&&incomplete.emptySimple(TexturedMeshMode::AlphaMask,0)&&
        incomplete.lighting(capture->selection,capture->lighting,capture->pbr)&&!incomplete.finish(capture->source,capture->selection)&&
        !incomplete.sealed(),"all 24 legacy passes must be explicitly observed before source seal");
    std::cout<<"PASS bounded material source CPU controls="<<checks<<" devices=0 GPUExecuted=0"<<std::endl;
}
static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output)&&std::filesystem::create_directories(output),"create-only native material evidence");
    pf::GPU hardware;composition(hardware,output);
    const auto rejected=material_chain_test::chain(hardware,output/"chain");
    need(rejected>=9,"actual native-publication material reject controls executed");
    transport_entry_test::requireCleanDebugQueue(hardware);
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-material-source-v1\",\"status\":\"pass\","
        "\"hardwareGPUExecuted\":true,\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,"
        "\"GLImageUploadsToNative\":0,\"compositionSize\":64,\"compositionCases\":12,\"compositionRoles\":5,"
        "\"collectorToNativeSource\":true,\"chainSubdirectory\":\"chain\",\"fullSceneComplete\":false,"
        "\"independentShaderArithmeticOracle\":false,\"crossAPIPixelParityClaimed\":false,"
        "\"staticGeometryOnly\":true,\"registryRejectedControls\":"<<rejected<<"}\n";
    report.close();need(bool(report),"material report committed after all native source/filter controls and debug checks");
    std::cout<<"PASS native material collector -> shared MRT -> source/filter controls="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    try
    {
        const bool cpuOnly=argc==2&&!std::strcmp(argv[1],"--cpu-only");
        const bool hardware=argc==3&&!std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");material_source_test::cpu();
        if(hardware)material_source_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL material source: "<<error.what()<<std::endl;return 1;}
}
