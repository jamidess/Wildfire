// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Replay actual production source PSOs; never substitute a diagnostic pixel shader.
#define FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN 1
#include "firedodo_impostor_material_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN
#include "../firedodo_native_impostor_geometry_metadata.h"

namespace source_sampling_replay
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using material::demand;
using material::status;
using Image=material::Image;
static unsigned checks=0;
static void check(bool value,const char* text) { ++checks; demand(value,text); }
static const char* policyName(ImpostorSourceSamplingPolicy policy)
{
    return policy==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1?"QuadBottomRowNativeV1":
        policy==ImpostorSourceSamplingPolicy::CanonicalReference?"CanonicalReference":"Auto";
}
static bool within(const json::object& comparison)
{
    const auto& colors=comparison.at("colorMismatchPixels").as_array();
    return raster::integer(colors[0])==0&&raster::integer(colors[1])==0&&raster::integer(colors[2])==0&&
        raster::integer(comparison.at("coverageMismatches"))==0&&raster::integer(comparison.at("depthMismatchPixels"))==0;
}
struct NativeResult
{
    Image image;
    std::vector<helpers::base::Pixel> metadata;
    std::string source;
    std::vector<std::uint8_t> bytecode;
    ImpostorSourceSamplingPolicy selected=ImpostorSourceSamplingPolicy::CanonicalReference;
    bool sourceGS=false;
};
template<class Pipeline> static NativeResult draw(raster::NativeRaster& native,const ImpostorVertexWitness& witness,
    const AvatarSnapshot& source,Pipeline& pipeline,bool metadata)
{
    NativeResult result; result.source=pipeline.pixelShaderSource(); result.selected=pipeline.samplingPolicy();
    result.sourceGS=pipeline.sourceRasterGeometry(); auto* code=pipeline.pixelShaderBytecode();
    demand(code&&code->GetBufferSize()&&!result.source.empty(),"actual selected production PS source and bytecode are retained by their creating pipeline");
    const auto* begin=static_cast<const std::uint8_t*>(code->GetBufferPointer()); result.bytecode.assign(begin,begin+code->GetBufferSize());
    demand(result.sourceGS,"actual separately compiled unchanged production triangle GS is attached");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false; config.colorFormat=DXGI_FORMAT_R32G32B32A32_FLOAT;
    AvatarResourceSet resources; status(resources.create(native.device.Get(),source),"actual original CPU geometry and all material mips");
    const auto w=witness.extent.width,h=witness.extent.height; TerrainTargetSet targets; const std::array<float,4> clear{};
    status(targets.prepare(native.device.Get(),config,w,h,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),"actual source original specular/normal/D24 formats and floating diffuse");
    ImpostorGeometryMetadataTarget geometry; if(metadata) status(geometry.create(native.device.Get(),{w,h}),"actual production geometry metadata attachment");
    const auto data=vertex::constants(witness); auto cb=vertex::buffer(native.device.Get(),data.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    vertex::upload(cb.Get(),data.data(),data.size()); CloudCommandContext commands;
    status(commands.create(native.device.Get(),native.queue.Get()),"actual production source PSO replay command owner");
    status(commands.begin(pipeline.pipeline(source.states()[0])),"begin with actual created production PSO"); auto* list=commands.list();
    status(targets.reserve(commands.fence(),commands.recordingValue()),"actual original MRT owner fence");
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,4> rtvs{};
    for(unsigned plane=0;plane<3;++plane) { rtvs[plane]=targets.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr); }
    if(metadata) { rtvs[3]=geometry.rtv(); list->ClearRenderTargetView(rtvs[3],clear.data(),0,nullptr); }
    const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    list->OMSetRenderTargets(metadata?4:3,rtvs.data(),FALSE,&dsv); list->SetGraphicsRootSignature(pipeline.root());
    demand(resources.recordUploads(list),"all original vertices indices and texture subresources uploaded");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    const D3D12_VIEWPORT viewport{0,0,float(w),float(h),0,1}; const D3D12_RECT scissor{0,0,LONG(w),LONG(h)};
    list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    for(std::size_t at=0;at<source.draws().size();++at) { const auto& original=source.draws()[at]; const auto& state=source.states()[at];
        auto* actual=pipeline.pipeline(state); demand(actual!=nullptr,"every captured state selects an actual production-owned PSO"); list->SetPipelineState(actual);
        const auto blend=avatarNativeBlendConstant(state); list->OMSetBlendFactor(blend.data());
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,cb->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(original.textureIndex));
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(original.samplerIndex));
        list->DrawIndexedInstanced(original.indexCount,1,original.firstIndex,0,0); }
    helpers::Reads read; read.record(native.device.Get(),list,{{targets.resource(0),targets.resource(1),targets.resource(2)}},targets.depth(),w,h,
        D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    CloudReadback metadataRead;
    if(metadata) { helpers::base::transition(list,geometry.resource(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        status(metadataRead.create(native.device.Get(),geometry.resource(),w,h),"actual metadata full-frame readback");
        status(metadataRead.record(list,geometry.resource()),"copy every production metadata word"); }
    const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) {
        std::cerr<<"FAIL: production source replay retirement uncertain; submitted owners retained by process termination\n"<<std::flush; ExitProcess(2); }
    result.image=read.read(); material::finite(result.image);
    if(metadata) { std::vector<float> values; status(metadataRead.copyRgba32f(values),"read every actual production geometry metadata sample");
        demand(values.size()==std::size_t(w)*h*4,"complete actual metadata output"); result.metadata.resize(std::size_t(w)*h);
        std::memcpy(result.metadata.data(),values.data(),values.size()*sizeof(float));
        for(const auto& pixel:result.metadata) for(auto value:pixel) demand(std::isfinite(value),"finite actual production metadata including background"); }
    return result;
}
static NativeResult ordinary(raster::NativeRaster& native,const ImpostorVertexWitness& witness,const AvatarSnapshot& source,ImpostorSourceSamplingPolicy requested)
{
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false; config.colorFormat=DXGI_FORMAT_R32G32B32A32_FLOAT;
    AvatarGraphicsPipeline pipeline; std::string diagnostic;
    status(pipeline.create(native.device.Get(),config,source,&diagnostic,DXGI_FORMAT_D24_UNORM_S8_UINT,requested,float(witness.nativeRasterViewport)),
        diagnostic.empty()?"actual AvatarGraphicsPipeline source PSO creation":diagnostic.c_str());
    return draw(native,witness,source,pipeline,false);
}
static NativeResult withMetadata(raster::NativeRaster& native,const ImpostorVertexWitness& witness,const AvatarSnapshot& source)
{
    ImpostorGeometryAvatarPipeline pipeline; std::string diagnostic;
    status(pipeline.create(native.device.Get(),source,&diagnostic,ImpostorSourceSamplingPolicy::Auto,float(witness.nativeRasterViewport),DXGI_FORMAT_R32G32B32A32_FLOAT),
        diagnostic.empty()?"actual ImpostorGeometryAvatarPipeline source PSO creation":diagnostic.c_str());
    return draw(native,witness,source,pipeline,true);
}
static json::object selected(raster::Files& files,const char* stem,const char* pipeline,const NativeResult& value,const char* requested)
{
    const std::string sourceName=std::string(stem)+"-ps.hlsl",codeName=std::string(stem)+"-ps.dxbc";
    const std::vector<std::uint8_t> bytes(value.source.begin(),value.source.end());
    files.write(sourceName,bytes.data(),bytes.size()); files.write(codeName,value.bytecode.data(),value.bytecode.size());
    return {{"pipeline",pipeline},{"actualCreatedProductionPSO",true},{"pixelShaderFromCreatingPipelineGetter",true},
        {"sourceRasterGeometry",value.sourceGS},{"requestedSamplingPolicy",requested},{"selectedSamplingPolicy",policyName(value.selected)},
        {"entry","ps"},{"target","ps_5_0"},{"compileFlags",D3DCOMPILE_ENABLE_STRICTNESS},
        {"source",material::proof(sourceName,bytes)},{"bytecode",material::proof(codeName,value.bytecode)}};
}
static json::object saveMetadata(raster::Files& files,const NativeResult& value)
{
    auto record=material::save(files,"metadata",value.image); auto& planes=record.at("planes").as_array();
    const auto* begin=reinterpret_cast<const std::uint8_t*>(value.metadata.data()); const std::vector<std::uint8_t> bytes(begin,begin+value.metadata.size()*sizeof(helpers::base::Pixel));
    files.write("metadata-geometry.f32",bytes.data(),bytes.size()); auto plane=material::proof("metadata-geometry.f32",bytes);
    plane["components"]=4; plane["meaning"]="geometry"; plane["channels"]="production avatar provenance invalidation: zero in all four lanes";
    // Original material plane order stays unchanged; the extra actual MRT follows depth.
    planes.push_back(std::move(plane)); return record;
}
static std::uint64_t metadataNonzero(const NativeResult& value)
{
    std::uint64_t count=0; for(const auto& pixel:value.metadata) { bool nonzero=false; for(auto lane:pixel) nonzero|=vertex::bits(lane)!=0; count+=nonzero; } return count;
}
static void cpu()
{
    const auto fixture=material::fixture(); AvatarSnapshot source; std::string diagnostic;
    check(rehydrateImpostorMaterialAvatar(fixture.material,fixture.vertex,source,&diagnostic),"bound material fixture rehydrates without a device");
    check(fixture.vertex.nativeRasterPolicy==1&&fixture.vertex.nativeRasterViewport==524800,"owned source metadata supplies exact packed512 viewport");
    check(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::Auto,true,524800.f)==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1,"eligible production Auto selects native quad policy");
    check(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::CanonicalReference,true,524800.f)==ImpostorSourceSamplingPolicy::CanonicalReference,"explicit reference remains ordinary implicit sampling");
    check(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::Auto,false,524800.f)==ImpostorSourceSamplingPolicy::CanonicalReference,"Main scope never admits source quad policy");
    check(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::Auto,true,0)==ImpostorSourceSamplingPolicy::CanonicalReference,"absent owned raster viewport stays canonical");
    for(const auto packed:{-1.f,1.5f,524801.f,packImpostorAvatarRasterViewport(512,511),1024.f,1023.f})
        check(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::Auto,true,packed)==ImpostorSourceSamplingPolicy::CanonicalReference,"unsupported packed extents and odd source height preserve canonical sampling");
    check(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1,false,524800.f)==ImpostorSourceSamplingPolicy::CanonicalReference,"explicit quad cannot bypass Main scope");
    check(selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1,true,0)==ImpostorSourceSamplingPolicy::CanonicalReference,"explicit quad cannot bypass absent owned viewport");
    auto mixed=source.states(); mixed[0].scope=AvatarDrawScope::MainOpaque;
    const bool allSource=std::all_of(mixed.begin(),mixed.end(),[](const AvatarDrawState& state){return state.scope==AvatarDrawScope::ImpostorGeneration;});
    check(!allSource&&selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::Auto,allSource,524800.f)==ImpostorSourceSamplingPolicy::CanonicalReference,"mixed Main and ImpostorGeneration scope never admits source sampling");
    const std::string canonical=nativeAvatarShader();
    check(impostorSourceSamplingShader(canonical,ImpostorSourceSamplingPolicy::CanonicalReference)==canonical,"reference PS source remains byte-exact canonical");
    const auto selected=impostorSourceSamplingShader(canonical,ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1);
    const auto vertexEnd=canonical.find("float swizzleValue");
    check(vertexEnd!=std::string::npos&&selected.substr(0,vertexEnd)==canonical.substr(0,vertexEnd),"actual source policy changes no canonical VS expression");
    check(selected.find("precise float reciprocalW=1.0/input.position.w;")!=std::string::npos&&selected.find("float4 tap=corrected.valid>.5?rephaseTap:implicitTap;")!=std::string::npos,"native source sampling retains exact reciprocal-W and original implicit fallback");
    auto data=vertex::constants(fixture.vertex); check(data.size()==fixture.vertex.draws.size()*AvatarGraphicsPipeline::constantStride,"all original236words and padded payload retained");
    Image image; image.width=image.height=1; for(auto& plane:image.colors) plane.resize(1); image.depth={1};
    check(within(material::compare(image,image)),"original all-plane thresholds accept an exact control"); auto changed=image; changed.colors[1][0][0]=.005f;
    check(!within(material::compare(image,changed)),"specular failures cannot be omitted from production source bound"); changed=image; changed.colors[2][0][0]=.00007f;
    check(!within(material::compare(image,changed)),"original normal bound cannot be widened"); changed=image; changed.colors[2][0][3]=.000001f;
    check(!within(material::compare(image,changed)),"exact normal-alpha coverage cannot be replaced by color tolerance");
    NativeResult empty; empty.metadata.resize(2); check(metadataNonzero(empty)==0,"production body metadata invalidation is positive-zero in every lane"); empty.metadata[1][2]=-0.f;
    check(metadataNonzero(empty)==1,"signed-zero metadata corruption remains visible");
    std::cout<<"PASS: actual production source sampling replay CPU="<<checks<<" devices=0 GLContexts=0\n";
}
}

int wmain(int argc,wchar_t** argv)
{
    namespace test=source_sampling_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::demand(argc==7&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--output",
            "usage: --cpu-only | --vertex <bin> --material <bin> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),output=std::filesystem::absolute(argv[6]);
        const auto vertexBytes=test::vertex::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes);
        const auto materialBytes=test::vertex::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness material; firedodo_native::AvatarSnapshot source; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&test::vertex::validInput(witness,diagnostic),"exact original source vertex witness: "+diagnostic);
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,material,&diagnostic)&&
            firedodo_native::rehydrateImpostorMaterialAvatar(material,witness,source,&diagnostic),"exact original material and geometry binding: "+diagnostic);
        test::demand(witness.extent.width==512&&witness.extent.height==512&&witness.nativeRasterPolicy==1&&witness.nativeRasterViewport==524800,"owned original512 source raster policy required");
        test::raster::Files files(output); test::vertex::GLContext context; test::vertex::GLReplay identity;
        auto callback=test::vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(test::helpers::observeGL,nullptr);
        glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS); impostor_test::Oracle stock; test::material::GLMaterial gl(stock);
        test::raster::NativeRaster native(identity.luid); test::status(native.info->SetMessageCountLimit(100000),"retain all unfiltered production replay native messages");
        test::helpers::retainedDebug=native.info;
        const auto glImage=gl.run(witness,material,true);
        const auto reference=test::ordinary(native,witness,source,firedodo_native::ImpostorSourceSamplingPolicy::CanonicalReference);
        const auto ordinary=test::ordinary(native,witness,source,firedodo_native::ImpostorSourceSamplingPolicy::Auto);
        const auto metadata=test::withMetadata(native,witness,source);
        test::demand(reference.selected==firedodo_native::ImpostorSourceSamplingPolicy::CanonicalReference&&
            ordinary.selected==firedodo_native::ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1&&metadata.selected==ordinary.selected,
            "actual created PSO getters prove exact explicit reference and shared eligible production policy");
        const auto referenceComparison=test::material::compare(glImage,reference.image),ordinaryComparison=test::material::compare(glImage,ordinary.image),
            metadataComparison=test::material::compare(glImage,metadata.image),pathComparison=test::material::compare(ordinary.image,metadata.image);
        const auto nonzero=test::metadataNonzero(metadata); const bool bounded=test::within(ordinaryComparison)&&test::within(metadataComparison)&&test::within(pathComparison)&&nonzero==0;
        const auto messages=test::helpers::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63)test::helpers::glRetentionFailure=true; }
        const bool technical=messages.empty()&&test::helpers::glCorrectnessIssues==0&&!test::helpers::glRetentionFailure&&glErrors.empty();
        json::array observations; bool known=true;
        for(const auto& observation:material.observations) { observations.push_back(json::object{{"dither",observation.dither},{"framebufferSrgb",observation.framebufferSrgb}}); known&=observation.dither!=0&&observation.framebufferSrgb!=0; }
        json::object shaderFiles; for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl",
            "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/avatarF.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
            const auto bytes=test::vertex::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u); shaderFiles[name]=test::material::proof(name,bytes); }
        const std::string canonical=firedodo_native::nativeAvatarShader(),geometry=firedodo_native::nativeImpostorAvatarRasterGeometryShader();
        const std::vector<std::uint8_t> canonicalBytes(canonical.begin(),canonical.end()),geometryBytes(geometry.begin(),geometry.end());
        files.write("canonical-avatar.hlsl",canonical.data(),canonical.size()); files.write("production-source-gs.hlsl",geometry.data(),geometry.size());
        const auto cb=test::vertex::constants(witness); files.write("source-constants.bin",cb.data(),cb.size());
        json::object report{{"schema","firedodo-impostor-source-sampling-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"technicalStatus",technical?"complete":"failed"},
            {"fullSourceParityStatus","not-accepted-attachment-geometry-and-post-passes-omitted"},{"fullSceneParityStatus","not-measured"},{"originalViewerCompilerContext",false},
            {"identity",json::object{{"avatar",witness.identity.avatar},{"resource",witness.identity.resource},{"generation",witness.identity.generation},{"backend",witness.identity.backend}}},
            {"snapshotIdentity",json::object{{"frame",witness.snapshotIdentity.frame},{"epoch",witness.snapshotIdentity.epoch},{"resource",witness.snapshotIdentity.resource},{"revision",witness.snapshotIdentity.revision}}},
            {"sourceFrame",witness.snapshotIdentity.frame},{"width",witness.extent.width},{"height",witness.extent.height},{"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
            {"textureCount",material.textures.size()},{"samplerCount",material.samplerTextureIndices.size()},{"materialProvenance",test::material::textureProofs(material)},
            {"inputVertex",test::material::proof(vertexPath,vertexBytes)},{"inputMaterial",test::material::proof(materialPath,materialBytes)},
            {"nativeCanonicalShader",test::material::proof("canonical-avatar.hlsl",canonicalBytes)},{"nativeGeometryShader",test::material::proof("production-source-gs.hlsl",geometryBytes)},
            {"stockGLShaderFiles",std::move(shaderFiles)},{"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"nativeVertexInput","original CPU geometry and exact original index/draw order"},{"GLImageImports",0},{"renderedImageInputs",0},{"attachmentGeometry",false},{"postLighting",false},{"terminalAlphaMask",false},
            {"nativeRasterPolicy",witness.nativeRasterPolicy},{"nativeRasterViewport",witness.nativeRasterViewport},{"nativeCanonicalVSUnchanged",true},{"nativeSourceGSUnchanged",true},
            {"actualProductionAvatarGraphicsPipeline",true},{"actualProductionImpostorGeometryAvatarPipeline",true},{"observerPixelShaderSubstitution",false},{"productionRendererChanged",true},
            {"constantInputs",test::material::proof("source-constants.bin",cb)},{"constantStride",firedodo_native::AvatarGraphicsPipeline::constantStride},{"originalConstantWordsPreserved",236},{"constantInputsGPUReadback",false},
            {"observedDrawStates",std::move(observations)},{"observedGLDitherSrgbKnownForEveryDraw",known},{"stateDependentParityClaim",false},{"unknownObservationPolicy","offline-disabled baseline; state-dependent claim skipped"},
            {"selectedShaders",json::object{{"canonicalReference",test::selected(files,"canonical-reference","AvatarGraphicsPipeline",reference,"CanonicalReference")},
                {"ordinary",test::selected(files,"ordinary","AvatarGraphicsPipeline",ordinary,"Auto")},{"metadata",test::selected(files,"metadata","ImpostorGeometryAvatarPipeline",metadata,"Auto")}}},
            {"comparisons",json::object{{"glVsCanonicalReference",referenceComparison},{"glVsOrdinary",ordinaryComparison},{"glVsMetadata",metadataComparison},{"ordinaryVsMetadata",pathComparison}}},
            {"productionSourceSamplingWithinOriginalBounds",bounded},{"metadataNonzeroPixels",nonzero},{"metadataExpected","body and rigid avatar source fragments invalidate attachment geometry provenance with four positive-zero lanes"},
            {"images",json::object{{"gl",test::material::save(files,"gl",glImage)},{"canonicalReference",test::material::save(files,"canonical-reference",reference.image)},
                {"ordinary",test::material::save(files,"ordinary",ordinary.image)},{"metadata",test::saveMetadata(files,metadata)}}},
            {"colorStorage","diffuse RGBA32F; specular RGBA8; normal RGBA16UNORM; metadata RGBA32F"},{"depthStorage","actual D24 readback without requantization"},
            {"rawPlaneBytes",std::uint64_t(witness.extent.width)*witness.extent.height*56*4},{"rawOutputBudgetBytes",64u*1024u*1024u},
            {"limitations","actual source PSO sampling is measured before lighting, terminal mask, attachments and final viewer composition; canonical reference residuals remain recorded; no full source or full scene acceptance"},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",test::helpers::glMessages()},{"GLGetErrors",glErrors},{"GLCorrectnessIssues",test::helpers::glCorrectnessIssues},
            {"GLDriverPerformanceObservations",test::helpers::glDriverPerformance},{"GLNotifications",test::helpers::glOtherNotifications},{"GLRetentionFailure",test::helpers::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE sourceSampling="<<json::serialize(report.at("comparisons"))<<'\n';
        test::demand(technical,"all retained native warnings and GL correctness diagnostics must be empty");
        test::demand(bounded,"actual ordinary and metadata production source pixels must satisfy every original bound");
        std::cout<<"PASS: actual production source sampling both paths within original bounds; full-scene parity not measured; report="<<output.u8string()<<"/report.json\n";
        test::helpers::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(test::helpers::retainedDebug)(void)test::helpers::debugMessages(); } catch(...) {}
        test::helpers::retainedDebug.Reset(); return 1; }
}
