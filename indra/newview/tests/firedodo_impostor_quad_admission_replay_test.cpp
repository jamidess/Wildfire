// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Three modes share one compiled diagnostic PS; production rendering unchanged.
#define FIREDODO_IMPOSTOR_QUAD_REPHASE_REPLAY_NO_MAIN 1
#include "firedodo_impostor_quad_rephase_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_QUAD_REPHASE_REPLAY_NO_MAIN

namespace quad_admission_replay
{
namespace quad=quad_rephase_replay;
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using Image=quad::Image;
using Reads=quad::Reads;
using quad::demand;
using quad::status;
using quad::finite;
using quad::geometry;
static unsigned checks=0;
static void check(bool value,const char* text) { ++checks; demand(value,text); }
static const char* admissionPS=R"(
cbuffer AdmissionConstants:register(b0) {
    float4 drawData:packoffset(c9); uint4 textureSwizzle:packoffset(c13); float4 diagnostic:packoffset(c59);
};
Texture2D<float4> diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct POut { float4 diffuse:SV_Target0; float4 uvDx:SV_Target1; float4 originalCoarse:SV_Target2; float4 ownerValid:SV_Target3; };
float component(float4 value,uint lane) { if(lane==4)return 0; if(lane==5)return 1; return value[lane]; }
POut ps(VOut input) {
    float2 dx=ddx_coarse(input.uv),dy=ddy_coarse(input.uv);
    float4 implicitTap=diffuseMap.Sample(diffuseSampler,input.uv);
    // PS SV_Position.w is interpolated W; recover the primitive's own 1/W.
    precise float reciprocalW=1.0/input.position.w;
    FiredodoQuadRowResult corrected=firedodoQuadBottomRowDX(input.uv,reciprocalW,input.position.xy,diagnostic.yz,dx);
    float4 coarseTap=diffuseMap.SampleGrad(diffuseSampler,input.uv,dx,dy);
    float4 rephaseTap=diffuseMap.SampleGrad(diffuseSampler,input.uv,corrected.dx,dy);
    // Every derivative and tap precedes all mode/tap selection and discard.
    float2 selectedDX=diagnostic.w>1.5?corrected.dx:dx;
    float valid=diagnostic.w>1.5?corrected.valid:1;
    float4 tap=diagnostic.w<.5?implicitTap:diagnostic.w<1.5?coarseTap:corrected.valid>.5?rephaseTap:implicitTap;
    float4 color=float4(component(tap,textureSwizzle.x),component(tap,textureSwizzle.y),component(tap,textureSwizzle.z),component(tap,textureSwizzle.w));
    clip(color.a-drawData.z);
    POut output; output.diffuse=float4(color.rgb,0); output.uvDx=float4(input.uv,selectedDX);
    output.originalCoarse=float4(dx,dy); output.ownerValid=float4(diagnostic.x,1,input.normal.z,valid); return output;
}
)";
static std::string shader()
{
    std::string result=admissionPS; const auto at=result.find("POut ps(VOut input)"); demand(at!=std::string::npos,"exact admission helper insertion point");
    result.insert(at,std::string(impostor_quad_rephase::shader())+"\n"); return result;
}
static std::vector<std::uint8_t> constants(const ImpostorVertexWitness& source,unsigned mode)
{
    demand(mode<=2,"only implicit0/coarse1/rephase2 diagnostic modes supported"); auto bytes=vertex::constants(source);
    for(std::size_t at=0;at<source.draws.size();++at) { const std::array<float,4> extra{{float(at+1),float(source.extent.width),float(source.extent.height),float(mode)}};
        std::memcpy(bytes.data()+at*AvatarGraphicsPipeline::constantStride+236*sizeof(float),extra.data(),sizeof(extra)); }
    return bytes;
}
static Image runNative(raster::NativeRaster& native,const ImpostorVertexWitness& witness,const AvatarSnapshot& source,unsigned mode)
{
    const auto data=constants(witness,mode);
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
    AvatarGraphicsPipeline signature; status(signature.create(native.device.Get(),config,source,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT),"diagnostic reuses actual production source root signature");
    static const auto vs=vertex::compile(nativeAvatarShader(),"vs","vs_5_0"),gs=vertex::compile(geometry(true),"gs","gs_5_0"),ps=vertex::compile(shader(),"ps","ps_5_0");
    const D3D12_INPUT_ELEMENT_DESC input[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(AvatarVertex,position),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(AvatarVertex,normal),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,offsetof(AvatarVertex,uv),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"BLENDWEIGHT",0,DXGI_FORMAT_R32_FLOAT,0,offsetof(AvatarVertex,weight),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,offsetof(AvatarVertex,clothing),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    std::vector<Microsoft::WRL::ComPtr<ID3D12PipelineState>> pipelines;
    for(const auto& original:source.states()) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state{}; state.pRootSignature=signature.root();
        state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.GS={gs->GetBufferPointer(),gs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        state.InputLayout={input,5}; state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.DepthClipEnable=TRUE;
        state.RasterizerState.CullMode=!original.cullEnabled?D3D12_CULL_MODE_NONE:original.cullFace==GL_BACK?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
        state.RasterizerState.FrontCounterClockwise=original.frontFace==GL_CCW?TRUE:FALSE;
        state.NumRenderTargets=4; state.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned plane=0;plane<4;++plane) { auto& blend=state.BlendState.RenderTarget[plane]; blend.BlendEnable=FALSE;
            blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; state.RTVFormats[plane]=DXGI_FORMAT_R32G32B32A32_FLOAT; }
        const auto& indexed=original.blends[0]; auto& rgb=state.BlendState.RenderTarget[0]; rgb.BlendEnable=indexed.enabled;
        rgb.SrcBlend=AvatarGraphicsPipeline::blendFactor(indexed.sourceRgb,false); rgb.DestBlend=AvatarGraphicsPipeline::blendFactor(indexed.destinationRgb,false);
        rgb.SrcBlendAlpha=AvatarGraphicsPipeline::blendFactor(indexed.sourceAlpha,true); rgb.DestBlendAlpha=AvatarGraphicsPipeline::blendFactor(indexed.destinationAlpha,true);
        rgb.BlendOp=AvatarGraphicsPipeline::blendEquation(indexed.equationRgb); rgb.BlendOpAlpha=AvatarGraphicsPipeline::blendEquation(indexed.equationAlpha);
        if(rgb.BlendOp==D3D12_BLEND_OP_MIN||rgb.BlendOp==D3D12_BLEND_OP_MAX) rgb.SrcBlend=rgb.DestBlend=D3D12_BLEND_ONE;
        if(rgb.BlendOpAlpha==D3D12_BLEND_OP_MIN||rgb.BlendOpAlpha==D3D12_BLEND_OP_MAX) rgb.SrcBlendAlpha=rgb.DestBlendAlpha=D3D12_BLEND_ONE;
        rgb.RenderTargetWriteMask=original.colorWriteMasks[0];
        state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; state.DepthStencilState.DepthEnable=original.depthTest;
        state.DepthStencilState.DepthWriteMask=original.depthTest&&original.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
        state.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(original.depthFunction-GL_NEVER+1);
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline; status(native.device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)),"separate diagnostic float MRT pipeline"); pipelines.push_back(std::move(pipeline));
    }
    AvatarResourceSet resources; status(resources.create(native.device.Get(),source),"original source geometry/material inputs");
    auto cb=vertex::buffer(native.device.Get(),data.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ); vertex::upload(cb.Get(),data.data(),data.size());
    const auto w=witness.extent.width,h=witness.extent.height; TerrainTargetSet targets; const std::array<float,4> clear{};
    status(targets.prepare(native.device.Get(),config,w,h,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),"independent all-float diagnostic targets and actual source D24");
    CloudCommandContext commands; status(commands.create(native.device.Get(),native.queue.Get()),"UV diagnostic command owner"); status(commands.begin(pipelines[0].Get()),"UV diagnostic begin"); auto* list=commands.list();
    status(targets.reserve(commands.fence(),commands.recordingValue()),"UV targets retain actual fence"); std::array<D3D12_CPU_DESCRIPTOR_HANDLE,4> rtvs{};
    for(unsigned plane=0;plane<4;++plane) { rtvs[plane]=targets.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr); }
    const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->OMSetRenderTargets(4,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(signature.root()); demand(resources.recordUploads(list),"all original CPU indices, vertices and material mip uploads");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    const D3D12_VIEWPORT viewport{0,0,float(w),float(h),0,1}; const D3D12_RECT scissor{0,0,LONG(w),LONG(h)}; list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    for(std::size_t at=0;at<source.draws().size();++at) { const auto& draw=source.draws()[at]; list->SetPipelineState(pipelines[at].Get());
        const auto blend=avatarNativeBlendConstant(source.states()[at]); list->OMSetBlendFactor(blend.data());
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,cb->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(draw.textureIndex)); list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(draw.samplerIndex));
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0); }
    Reads read; read.record(native.device.Get(),list,{{targets.resource(0),targets.resource(1),targets.resource(2),targets.resource(3)}},targets.depth(),w,h);
    const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL: UV diagnostic native retirement uncertain; owners retained by process termination\n"<<std::flush; ExitProcess(2); }
    auto result=read.read(); finite(result); return result;
}

static json::object saveGL(raster::Files& files,const material::Image& image)
{
    material::finite(image); json::array planes; const std::array<const char*,3> names{{"diffuse","normal","depth"}};
    for(unsigned at=0;at<3;++at) { const auto* first=at<2?reinterpret_cast<const std::uint8_t*>(image.colors[at==0?0:2].data()):reinterpret_cast<const std::uint8_t*>(image.depth.data());
        const auto count=image.depth.size()*sizeof(float)*(at<2?4:1); const std::vector<std::uint8_t> bytes(first,first+count); const auto name=std::string("gl-baseline-")+names[at]+".f32";
        files.write(name,bytes.data(),bytes.size()); auto proof=material::proof(name,bytes); proof["components"]=at<2?4:1; proof["meaning"]=names[at]; planes.push_back(std::move(proof)); }
    return {{"width",image.width},{"height",image.height},{"rows","top-first"},{"scalar","IEEE754-binary32-little-endian"},{"allPixelsSaved",true},{"specularSaved",false},{"specularCompared",false},{"planes",std::move(planes)}};
}
static json::object glPixel(const material::Image& image,unsigned x,unsigned y)
{
    auto result=quad::pixel(image,x,y); auto& planes=result.at("planes").as_array(); planes.erase(planes.begin()+1); auto& bits=result.at("bits").as_array(); bits.erase(bits.begin()+1); return result;
}
static json::object modeValidation(const Image& image,unsigned mode)
{
    demand(mode<=2,"bounded admission mode"); finite(image); std::uint64_t covered=0,valid=0,invalid=0,mismatch=0;
    for(std::size_t at=0;at<image.depth.size();++at) { if(image.colors[3][at][1]==0) continue; ++covered;
        demand(image.colors[3][at][1]==1&&(image.colors[3][at][3]==0||image.colors[3][at][3]==1),"admission covered/valid flags are boolean floats");
        const bool accepted=image.colors[3][at][3]!=0; valid+=accepted; invalid+=!accepted;
        if(mode<2||!accepted) mismatch+=std::memcmp(image.colors[1][at].data()+2,image.colors[2][at].data(),2*sizeof(float))!=0; }
    return {{"coveredPixels",covered},{"validPixels",valid},{"invalidPixels",invalid},{"selectedDXFallbackMismatches",mismatch}};
}
static void cpu()
{
    const auto helperChecks=impostor_quad_rephase::CPUchecks(); check(helperChecks>0,"unchanged geometry helper CPU controls execute");
    const auto fixture=material::fixture(); const auto before=vertex::constants(fixture.vertex);
    for(unsigned mode=0;mode<3;++mode) { const auto data=constants(fixture.vertex,mode); check(data.size()==before.size(),"all modes preserve original constant allocation");
        for(std::size_t at=0;at<fixture.vertex.draws.size();++at) { const auto offset=at*AvatarGraphicsPipeline::constantStride;
            check(std::memcmp(before.data()+offset,data.data()+offset,236*sizeof(float))==0,"all236original words preserved in each mode");
            std::array<float,4> extra{}; std::memcpy(extra.data(),data.data()+offset+236*sizeof(float),sizeof(extra));
            check(extra[0]==float(at+1)&&extra[1]==512&&extra[2]==512&&extra[3]==float(mode),"exact owner/viewport/mode metadata only in unused padding"); }
    }
    bool rejected=false; try { (void)constants(fixture.vertex,3); } catch(const std::exception&) { rejected=true; } check(rejected,"mode3 rejected before GPU allocation");
    Image a; a.width=a.height=2; a.depth.resize(4,1); for(auto& plane:a.colors) plane.resize(4); a.colors[3][0]={{1,1,.25f,1}};
    a.colors[1][0]={{.25f,.5f,.0125f,-.03125f}}; a.colors[2][0]={{.0125f,-.03125f,.01f,-.02f}};
    for(unsigned mode=0;mode<2;++mode) { const auto valid=quad_admission_replay::modeValidation(a,mode); check(raster::integer(valid.at("validPixels"))==1&&raster::integer(valid.at("selectedDXFallbackMismatches"))==0,"implicit and coarse controls retain original coarse DX metadata"); }
    auto b=a; b.colors[3][0][3]=0; check(raster::integer(quad_admission_replay::modeValidation(b,2).at("invalidPixels"))==1,"rephase invalid fallback remains explicit");
    b.colors[1][0][2]=std::nextafter(b.colors[1][0][2],1.f); check(raster::integer(quad_admission_replay::modeValidation(b,2).at("selectedDXFallbackMismatches"))==1,"one-bit invalid fallback derivative mutation detected");
    b=a; b.colors[0][0][0]=.0041f; b.depth[0]=1-3.f/16777215.f; const auto metric=quad::compare(a,b);
    check(raster::integer(metric.at("rgbMismatchPixels"))==1&&raster::integer(metric.at("depthMismatchPixels"))==1,"same-PS comparisons retain original RGB>= and D24> bounds");
    material::Image baseline; baseline.width=baseline.height=2; baseline.depth=a.depth; for(auto& plane:baseline.colors) plane.resize(4); baseline.colors[2][0][3]=.34f;
    check(raster::integer(quad::baselineCompare(baseline,a).at("coverageMismatches"))==0,"GL coverage comes from original normal alpha");
    const auto pixel=glPixel(baseline,0,0); check(pixel.at("planes").as_array().size()==2&&raster::integer(pixel.at("bits").as_array()[1].as_array()[3])==vertex::bits(.34f),"retained GL probe excludes unmeasured specular and keeps normal coverage");
    const auto ps=shader(); check(ps.find("precise float reciprocalW=1.0/input.position.w;")!=std::string::npos&&ps.find(std::string(impostor_quad_rephase::shader()))!=std::string::npos,"same-PS controls use unchanged helper and correct interpolated-W conversion");
    std::cout<<"PASS: quad admission CPU="<<checks<<" helper="<<helperChecks<<" devices=0 GLContexts=0\n";
}
}

int wmain(int argc,wchar_t** argv)
{
    namespace test=quad_admission_replay; namespace quad=quad_rephase_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::demand(argc==9&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--implicit-report"&&std::wstring(argv[7])==L"--output",
            "usage: --cpu-only | --vertex <bin> --material <bin> --implicit-report <completed-report> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),implicitPath=std::filesystem::absolute(argv[6]),output=std::filesystem::absolute(argv[8]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes),materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness captured; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"owned original vertex source: "+diagnostic);
        test::demand(witness.formatVersion==2&&witness.nativeRasterPolicy==1&&witness.extent.width==512&&witness.extent.height==512,"actual source v2 policy1 original512-square extent");
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,captured,&diagnostic),"bound original material source: "+diagnostic);
        firedodo_native::AvatarSnapshot source; test::demand(firedodo_native::rehydrateImpostorMaterialAvatar(captured,witness,source,&diagnostic),"original geometry/order/material source: "+diagnostic);
        const auto input=coarse_sampling_replay::inputs(implicitPath,vertexBytes,materialBytes,witness); const auto x=input.x,y=input.y;
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        const auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr); glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; material_replay::GLMaterial canonical(stock); raster_replay::NativeRaster native(identity.luid);
        test::status(native.info->SetMessageCountLimit(100000),"retain every native diagnostic message"); impostor_raster_gpu_test::retainedDebug=native.info;
        const auto glBaseline=canonical.run(witness,captured,true);
        const auto implicitImage=test::runNative(native,witness,source,0),coarseImage=test::runNative(native,witness,source,1),rephaseImage=test::runNative(native,witness,source,2);
        json::object constantInputs; const std::array<const char*,3> modes{{"implicit","coarse","rephase"}};
        for(unsigned mode=0;mode<3;++mode) { const auto bytes=test::constants(witness,mode); const auto name=std::string(modes[mode])+"-constants.bin";
            files.write(name,bytes.data(),bytes.size()); constantInputs[modes[mode]]=material_replay::proof(name,bytes); }
        const auto implicitValidation=test::modeValidation(implicitImage,0),coarseValidation=test::modeValidation(coarseImage,1),rephaseValidation=test::modeValidation(rephaseImage,2);
        bool modeInvariant=true; for(const auto* item:{&implicitValidation,&coarseValidation}) modeInvariant&=raster_replay::integer(item->at("coveredPixels"))==raster_replay::integer(item->at("validPixels"));
        for(const auto* item:{&implicitValidation,&coarseValidation,&rephaseValidation}) modeInvariant&=raster_replay::integer(item->at("selectedDXFallbackMismatches"))==0;
        const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=modeInvariant&&messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        json::object shaders; const std::array<std::pair<const char*,std::string>,4> shaderSources{{{"canonical-avatar.hlsl",firedodo_native::nativeAvatarShader()},
            {"production-source-gs.hlsl",firedodo_native::nativeImpostorAvatarRasterGeometryShader()},{"quad-admission-ps.hlsl",test::shader()},{"quad-rephase-helper.hlsl",impostor_quad_rephase::shader()}}};
        for(const auto& item:shaderSources) { const std::vector<std::uint8_t> bytes(item.second.begin(),item.second.end()); files.write(item.first,bytes.data(),bytes.size()); shaders[item.first]=material_replay::proof(item.first,bytes); }
        json::object stockFiles; for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl",
            "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/avatarF.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
            const auto bytes=vertex_replay::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u); stockFiles[name]=material_replay::proof(name,bytes); }
        const auto implicitCoarse=quad::compare(implicitImage,coarseImage),implicitRephase=quad::compare(implicitImage,rephaseImage),coarseRephase=quad::compare(coarseImage,rephaseImage);
        const auto glImplicit=quad::baselineCompare(glBaseline,implicitImage),glCoarse=quad::baselineCompare(glBaseline,coarseImage),glRephase=quad::baselineCompare(glBaseline,rephaseImage);
        bool knownState=true; json::array observations; for(const auto& item:captured.observations) { knownState&=item.dither!=0&&item.framebufferSrgb!=0; observations.push_back(json::object{{"dither",item.dither},{"framebufferSrgb",item.framebufferSrgb}}); }
        json::object report{{"schema","firedodo-impostor-quad-admission-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"noProductionAcceptance",true},{"technicalStatus",technical?"complete":"failed"},
            {"identity",input.report.at("identity")},{"snapshotIdentity",input.report.at("snapshotIdentity")},{"sourceFrame",witness.snapshotIdentity.frame},{"width",512},{"height",512},{"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
            {"inputVertex",material_replay::proof(vertexPath,vertexBytes)},{"inputMaterial",material_replay::proof(materialPath,materialBytes)},{"inputImplicitReport",material_replay::proof(implicitPath,input.reportBytes)},{"inputUVReport",material_replay::proof(input.uvPath,input.uvBytes)},{"implicitArtifactInputs",input.artifacts},
            {"materialProvenance",material_replay::textureProofs(captured)},{"sourceDrawStates",quad::states(witness)},{"observedDrawStates",std::move(observations)},{"observedGLDitherSrgbKnownForEveryDraw",knownState},
            {"shaderArtifacts",std::move(shaders)},{"stockGLShaderFiles",std::move(stockFiles)},{"nativeCanonicalVSUnchanged",true},{"nativeSnapActualProductionGS",true},{"nativeRasterPolicy",witness.nativeRasterPolicy},{"nativeRasterViewport",witness.nativeRasterViewport},
            {"samePSControls",json::object{{"implicitVsCoarse",implicitCoarse},{"implicitVsRephase",implicitRephase},{"coarseVsRephase",coarseRephase}}},
            {"glControls",json::object{{"glVsImplicit",glImplicit},{"glVsCoarse",glCoarse},{"glVsRephase",glRephase}}},
            {"modeValidation",json::object{{"implicit",implicitValidation},{"coarse",coarseValidation},{"rephase",rephaseValidation}}},
            {"modeConstants",json::object{{"implicit",0},{"coarse",1},{"rephase",2},{"drawConstantWord",239},{"originalConstantWordsPreserved",236},{"diagnosticExtent",json::array{512,512}},{"ownerPlusOnePerDraw",true}}},
            {"constantInputs",std::move(constantInputs)},{"constantStride",firedodo_native::AvatarGraphicsPipeline::constantStride},{"constantInputsGPUReadback",false},
            {"knownPixel",json::object{{"x",x},{"y",y},{"rows","top-first"},{"implicit",quad::pixel(implicitImage,x,y)},{"coarse",quad::pixel(coarseImage,x,y)},{"rephase",quad::pixel(rephaseImage,x,y)},{"glBaseline",test::glPixel(glBaseline,x,y)}}},
            {"images",json::object{{"implicit",quad::save(files,"implicit",implicitImage)},{"coarse",quad::save(files,"coarse",coarseImage)},{"rephase",quad::save(files,"rephase",rephaseImage)}}},{"glBaseline",test::saveGL(files,glBaseline)},
            {"freshCanonicalGLBaseline",true},{"glBaselineSpecularSaved",false},{"glBaselineSpecularCompared",false},{"freshCanonicalNativeBaseline",false},
            {"rt0OriginalBlendAndMasks",true},{"rt0CanonicalAlphaZero",true},{"diagnosticRT1To3BlendDisabled",true},{"diagnosticRT1To3WriteAll",true},{"normalVaryingKeptLive",true},{"samePSThreeModes",true},{"sharedCompiledNativePS",true},
            {"originalTextureMipBytes",true},{"originalGeometryInputs",true},{"geometryDerivedReciprocalW",true},{"reciprocalWSource","precise 1.0 / native PS SV_Position.w (interpolated W)"},{"allDerivativesAndTapsBeforeModeAndDiscard",true},{"priorReportUsedOnlyForProvenanceAndProbe",true},
            {"observedUVAsDiagnosticConstants",false},{"observedCoarseAsDiagnosticConstants",false},{"GLSceneColorDepthInputs",0},{"renderedImageInputs",0},{"productionRendererChanged",false},{"originalViewerCompilerContext",false},
            {"primitiveIdentityMeasured",false},{"hardwareMipWeightMeasured",false},{"causalParityAccepted",false},{"fullSourceParityStatus","not-accepted-diagnostic-three-mode-admission-only"},{"fullSceneParityStatus","not-measured"},
            {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"implicitBehavior","ordinary implicit Sample"},{"coarseBehavior","SampleGrad original coarse DX and DY"},{"rephaseBehavior","valid1 SampleGrad geometry-derived DX with original coarse DY; valid0 original implicit Sample"},{"invalidFallback","original implicit Sample"},
            {"derivativeOrientation","native top-first raster; geometry helper transports X to lower logical quad row; original coarse Y and authored UV unchanged"},
            {"ownerLimitation","original alpha discard and geometric depth winner; diagnostic MRT ownership does not reconstruct blended contributors or prove common primitive identity"},
            {"limitations","three modes share one compiled diagnostic PS and differ only in runtime CB mode; added fragment liveness can differ from production; GL specular is neither saved nor compared; all original RGB/depth residuals remain diagnostic observations without causal or production parity acceptance"},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",glErrors},{"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},{"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},{"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE samePSimplicitVsCoarse="<<json::serialize(implicitCoarse)<<"\nMEASURE samePSimplicitVsRephase="<<json::serialize(implicitRephase)<<"\nMEASURE GLvsrephase="<<json::serialize(glRephase)<<'\n';
        test::demand(technical,"mode invariants and zero API correctness issues required; original all-pixel numerical residuals retained");
        std::cout<<"PASS: private same-PS three-mode admission complete; report="<<output.u8string()<<"/report.json\n"; impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}

