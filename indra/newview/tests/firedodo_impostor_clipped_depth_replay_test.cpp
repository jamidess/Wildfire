// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Diagnostic experiments only. Never used by the viewer or an acceptance gate.
#define FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN 1
#pragma warning(push)
#pragma warning(disable:4505)
#include "firedodo_impostor_material_replay_test.cpp"
#pragma warning(pop)
#undef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN

namespace clipped_depth_replay
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using Image=material::Image;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
enum class Mode { LateDepthOnly, ForcedSnapUnsafeClippingControl };
static unsigned cpuChecks=0;
static void check(bool value,const char* label) { ++cpuChecks; material::demand(value,label); }
static std::string lateDepthShader()
{
    return R"(
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
[maxvertexcount(3)]
void gs(triangle VOut input[3],inout TriangleStream<VOut> output) {
    [unroll] for(uint at=0;at<3;++at) {
        VOut value=input[at];
        precise float sum=value.position.z+value.position.w;
        precise float z=sum*.5;
        value.position.z=z;
        output.Append(value);
    }
    output.RestartStrip();
}
)";
}
static std::vector<std::uint8_t> candidateConstants(const ImpostorVertexWitness& witness,Mode mode)
{
    // Restore the owned original GL Z row, without changing the immutable witness
    // or invoking/relaxing the production viewport eligibility predicate.
    auto result=vertex::constants(witness,true,false);
    if(mode==Mode::ForcedSnapUnsafeClippingControl) {
        const float packed=packImpostorAvatarRasterViewport(witness.extent.width,witness.extent.height);
        material::demand(packed>0,"bounded captured extent for unsafe diagnostic snap control");
        for(std::size_t at=0;at<witness.draws.size();++at)
            std::memcpy(result.data()+at*AvatarGraphicsPipeline::constantStride+39*sizeof(float),&packed,sizeof(packed));
    }
    return result;
}
static std::vector<std::uint8_t> blobBytes(ID3DBlob* blob)
{
    material::demand(blob!=nullptr,"owned compiled diagnostic shader");
    const auto* first=static_cast<const std::uint8_t*>(blob->GetBufferPointer());
    return {first,first+blob->GetBufferSize()};
}
static Com<ID3DBlob> compile(const std::string& source,const char* name,const char* entry,const char* target)
{
    Com<ID3DBlob> result,error;
    const auto hr=D3DCompile(source.data(),source.size(),name,nullptr,nullptr,entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
    if(FAILED(hr)&&error) std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));
    material::status(hr,"independently compile canonical VS or explicit diagnostic GS"); return result;
}
struct CandidatePipeline
{
    AvatarGraphicsPipeline canonical;
    Com<ID3DBlob> vertexShader,geometryShader;
    std::string geometrySource;
    struct Entry { AvatarDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Entry> entries;
    ID3D12PipelineState* pipeline(const AvatarDrawState& state) const {
        for(const auto& entry:entries) if(sameAvatarPipelineState(state,entry.state)) return entry.value.Get();
        return nullptr;
    }
    CandidatePipeline(ID3D12Device* device,const TerrainPipelineConfig& config,const AvatarSnapshot& source,Mode mode)
    {
        std::string diagnostic;
        material::status(canonical.create(device,config,source,&diagnostic,DXGI_FORMAT_D24_UNORM_S8_UINT,
            ImpostorSourceSamplingPolicy::CanonicalReference,0.f),diagnostic.empty()?"unchanged canonical root and PS":diagnostic.c_str());
        material::demand(canonical.sourceRasterGeometry(),"canonical D24 source pipeline");
        vertexShader=compile(nativeAvatarShader(),"native-system-avatar","vs","vs_5_0");
        geometrySource=mode==Mode::LateDepthOnly?lateDepthShader():nativeImpostorAvatarRasterGeometryShader();
        geometryShader=compile(geometrySource,"diagnostic-clipped-impostor-depth","gs","gs_5_0");
        auto* pixel=canonical.pixelShaderBytecode();
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,weight)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,clothing)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        // Exact production AvatarGraphicsPipeline::create state configuration.
        // Only the explicitly diagnostic GS and its Z/flag constants differ.
        for(const auto& state:source.states()) {
            if(pipeline(state)) continue;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=canonical.root();
            desc.VS={vertexShader->GetBufferPointer(),vertexShader->GetBufferSize()};
            desc.GS={geometryShader->GetBufferPointer(),geometryShader->GetBufferSize()};
            desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()}; desc.InputLayout={input,5};
            desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
            desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.DepthClipEnable=TRUE;
            desc.RasterizerState.CullMode=!state.cullEnabled?D3D12_CULL_MODE_NONE:
                state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            desc.RasterizerState.FrontCounterClockwise=state.frontFace==0x0901?TRUE:FALSE;
            desc.BlendState.IndependentBlendEnable=TRUE;
            for(unsigned at=0;at<config.targets();++at) {
                const auto& indexed=state.blends[at]; auto& blend=desc.BlendState.RenderTarget[at];
                blend.BlendEnable=indexed.enabled;
                blend.SrcBlend=AvatarGraphicsPipeline::blendFactor(indexed.sourceRgb,false);
                blend.DestBlend=AvatarGraphicsPipeline::blendFactor(indexed.destinationRgb,false);
                blend.SrcBlendAlpha=AvatarGraphicsPipeline::blendFactor(indexed.sourceAlpha,true);
                blend.DestBlendAlpha=AvatarGraphicsPipeline::blendFactor(indexed.destinationAlpha,true);
                blend.BlendOp=AvatarGraphicsPipeline::blendEquation(indexed.equationRgb);
                blend.BlendOpAlpha=AvatarGraphicsPipeline::blendEquation(indexed.equationAlpha);
                if(blend.BlendOp==D3D12_BLEND_OP_MIN || blend.BlendOp==D3D12_BLEND_OP_MAX)
                    blend.SrcBlend=blend.DestBlend=D3D12_BLEND_ONE;
                if(blend.BlendOpAlpha==D3D12_BLEND_OP_MIN || blend.BlendOpAlpha==D3D12_BLEND_OP_MAX)
                    blend.SrcBlendAlpha=blend.DestBlendAlpha=D3D12_BLEND_ONE;
                blend.RenderTargetWriteMask=state.colorWriteMasks[at]; desc.RTVFormats[at]=config.format(at);
            }
            desc.DepthStencilState.DepthEnable=state.depthTest;
            desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?
                D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
            desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
            desc.NumRenderTargets=config.targets(); desc.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
            Entry candidate; candidate.state=state;
            material::status(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&candidate.value)),"diagnostic GS PSO with exact production states");
            entries.push_back(std::move(candidate));
        }
    }
};
static Image runCandidate(raster::NativeRaster& native,const ImpostorVertexWitness& witness,
    const AvatarSnapshot& source,Mode mode,raster::Files& files,const std::string& stem,json::object& proof)
{
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
    config.colorFormat=DXGI_FORMAT_R8G8B8A8_UNORM;
    CandidatePipeline pipeline(native.device.Get(),config,source,mode);
    const auto shaderFile=[&](const std::string& name,const std::vector<std::uint8_t>& bytes) {
        files.write(name,bytes.data(),bytes.size()); return material::proof(name,bytes);
    };
    const std::vector<std::uint8_t> gsSource(pipeline.geometrySource.begin(),pipeline.geometrySource.end());
    proof={{"VSBytecode",shaderFile(stem+"-vs.dxbc",blobBytes(pipeline.vertexShader.Get()))},
        {"PSBytecode",shaderFile(stem+"-ps.dxbc",blobBytes(pipeline.canonical.pixelShaderBytecode()))},
        {"GSBytecode",shaderFile(stem+"-gs.dxbc",blobBytes(pipeline.geometryShader.Get()))},
        {"GSSource",shaderFile(stem+"-gs.hlsl",gsSource)},{"depthClippingEnabled",true},
        {"canonicalVSAndPS",true},{"sameProductionRootSignature",true},
        {"productionGuardBypassed",mode==Mode::ForcedSnapUnsafeClippingControl},
        {"safeForProduction",false},{"acceptanceClaim",false}};
    AvatarResourceSet resources; material::status(resources.create(native.device.Get(),source),"all original owned geometry and material mips");
    TerrainTargetSet targets; const std::array<float,4> clear{}; const auto capturedWidth=witness.extent.width,capturedHeight=witness.extent.height;
    material::status(targets.prepare(native.device.Get(),config,capturedWidth,capturedHeight,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),"unaltered captured extent and target formats");
    const auto bytes=candidateConstants(witness,mode);
    proof["constants"]=shaderFile(stem+"-constants.bin",bytes);
    auto constants=vertex::buffer(native.device.Get(),bytes.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    vertex::upload(constants.Get(),bytes.data(),bytes.size()); CloudCommandContext commands;
    material::status(commands.create(native.device.Get(),native.queue.Get()),"candidate replay commands");
    material::status(commands.begin(pipeline.pipeline(source.states()[0])),"candidate original draw order begin");
    auto* list=commands.list(); material::status(targets.reserve(commands.fence(),commands.recordingValue()),"retain candidate target producer fence");
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> rtvs{};
    for(unsigned plane=0;plane<3;++plane) { rtvs[plane]=targets.rtv(plane); list->ClearRenderTargetView(rtvs[plane],clear.data(),0,nullptr); }
    const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->OMSetRenderTargets(3,rtvs.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(pipeline.canonical.root()); material::demand(resources.recordUploads(list),"unchanged original streams and material uploads");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    const D3D12_VIEWPORT viewport{0,0,float(capturedWidth),float(capturedHeight),0,1};
    const D3D12_RECT scissor{0,0,LONG(capturedWidth),LONG(capturedHeight)}; list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    for(std::size_t at=0;at<source.draws().size();++at) { const auto& draw=source.draws()[at]; const auto& state=source.states()[at];
        list->SetPipelineState(pipeline.pipeline(state)); const auto blend=avatarNativeBlendConstant(state); list->OMSetBlendFactor(blend.data());
        list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,constants->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,resources.srv(draw.textureIndex));
        list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,resources.sampler(draw.samplerIndex));
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
    }
    for(unsigned plane=0;plane<4;++plane) helpers::base::transition(list,targets.resource(plane),plane==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    helpers::Reads reads; reads.record(native.device.Get(),list,{{targets.resource(0),targets.resource(1),targets.resource(2)}},targets.depth(),capturedWidth,capturedHeight,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    const auto submitted=commands.submit();
    if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL: candidate GPU retirement uncertain; preserving submitted owners\n"<<std::flush; ExitProcess(2); }
    auto result=reads.read(); material::finite(result); return result;
}
static void cpu()
{
    for(const auto size:std::array<std::array<unsigned,2>,2>{{{{256,256}},{{256,512}}}}) {
        auto authored=material::fixture(size[0],size[1]); const auto original=authored.vertex;
        for(unsigned policy=0;policy<2;++policy) {
            authored.vertex.nativeRasterPolicy=policy; authored.vertex.nativeRasterViewport=policy?static_cast<std::uint32_t>(packImpostorAvatarRasterViewport(size[0],size[1])):0;
            const auto before=authored.vertex;
            const auto baseline=vertex::constants(before,false,false);
            for(const auto mode:{Mode::LateDepthOnly,Mode::ForcedSnapUnsafeClippingControl}) {
                const auto candidate=candidateConstants(authored.vertex,mode);
                check(candidate.size()==baseline.size(),"candidate constant extent unchanged");
                for(std::size_t draw=0;draw<before.draws.size();++draw) {
                    const auto offset=draw*AvatarGraphicsPipeline::constantStride;
                    for(std::size_t word=0;word<AvatarGraphicsPipeline::constantStride/sizeof(float);++word) {
                        if((word>=8&&word<12)||word==39) continue;
                        check(std::memcmp(candidate.data()+offset+word*4,baseline.data()+offset+word*4,4)==0,"every other original constant and padding word unchanged");
                    }
                    for(unsigned lane=0;lane<4;++lane) {
                        const auto expected=before.rawGLProjection[draw][lane*4+2];
                        check(std::memcmp(candidate.data()+offset+(8+lane)*4,&expected,4)==0,"owned original GL Z projection row restored exactly");
                    }
                    const float flag=mode==Mode::LateDepthOnly?0.f:packImpostorAvatarRasterViewport(size[0],size[1]);
                    check(std::memcmp(candidate.data()+offset+39*4,&flag,4)==0,"late-only flag zero; forced snap explicitly captures extent");
                }
                check(authored.vertex.indices==before.indices&&authored.vertex.nativeRasterPolicy==before.nativeRasterPolicy&&
                    authored.vertex.nativeRasterViewport==before.nativeRasterViewport,"diagnostic never repairs original policy or indices");
                check(authored.vertex.vertices.size()==before.vertices.size()&&std::memcmp(authored.vertex.vertices.data(),before.vertices.data(),before.vertices.size()*sizeof(AvatarVertex))==0,"every original vertex byte unchanged");
                check(authored.vertex.draws.size()==before.draws.size()&&authored.vertex.rawGLProjection==before.rawGLProjection,
                    "original draw count and all raw projection words unchanged");
            }
        }
        check(authored.vertex.vertices.size()==original.vertices.size()&&authored.vertex.indices==original.indices,"both original captured extents preserve full geometry");
    }
    check(lateDepthShader().find("firedodoImpostorRasterPosition")==std::string::npos,"late-depth diagnostic has no XY snap helper");
    check(lateDepthShader().find("value.position.z=z;")!=std::string::npos,"late-depth diagnostic converts Z only after canonical VS");
    std::cout<<"PASS: clipped depth diagnostic CPU="<<cpuChecks<<" devices=0 GLContexts=0 productionChanges=0\n";
}
}

int wmain(int argc,wchar_t** argv)
{
    namespace test=clipped_depth_replay; namespace material=material_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        material::demand(argc==7&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--output",
            "usage: --cpu-only | --vertex <bin> --material <bin> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),output=std::filesystem::absolute(argv[6]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes);
        const auto materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness materials; std::string diagnostic;
        material::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"unchanged original vertex witness: "+diagnostic);
        material::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,materials,&diagnostic),"exact immutable material binding: "+diagnostic);
        firedodo_native::AvatarSnapshot source; material::demand(firedodo_native::rehydrateImpostorMaterialAvatar(materials,witness,source,&diagnostic),"complete original geometry/material replay: "+diagnostic);
        material::demand(witness.extent.width&&witness.extent.width<=512&&witness.extent.height&&witness.extent.height<=512,"bounded original captured extent; no resizing/padding");
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr);
        glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; material::GLMaterial gl(stock); raster_replay::NativeRaster native(identity.luid);
        material::status(native.info->SetMessageCountLimit(100000),"retain all original GPU diagnostics"); impostor_raster_gpu_test::retainedDebug=native.info;
        std::vector<float> shaderDepth;
        const auto legacyGL=gl.run(witness,materials,false,&shaderDepth); auto actualGL=legacyGL; actualGL.depth=shaderDepth;
        const auto baseline=material::runNative(native,witness,source,false);
        json::object lateProof,snapProof;
        const auto late=test::runCandidate(native,witness,source,test::Mode::LateDepthOnly,files,"late-depth-only",lateProof);
        const auto snap=test::runCandidate(native,witness,source,test::Mode::ForcedSnapUnsafeClippingControl,files,"forced-snap-unsafe-clipping-control",snapProof);
        const auto afterVertex=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes);
        const auto afterMaterial=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        material::demand(vertexBytes==afterVertex&&materialBytes==afterMaterial&&material::sha256(vertexBytes)==material::sha256(afterVertex)&&material::sha256(materialBytes)==material::sha256(afterMaterial),"byte/hash identical immutable inputs before and after all GPU observations");
        const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        const std::string canonical=firedodo_native::nativeAvatarShader(); const std::vector<std::uint8_t> canonicalBytes(canonical.begin(),canonical.end());
        const auto helperBytes=vertex_replay::read("indra/newview/firedodo_gl_shader_depth_readback.h",1024u*1024u);
        const auto saveInput=[&](const std::string& name,const std::vector<std::uint8_t>& bytes) { files.write(name,bytes.data(),bytes.size()); return material::proof(name,bytes); };
        const auto* legacyFirst=reinterpret_cast<const std::uint8_t*>(legacyGL.depth.data());
        const std::vector<std::uint8_t> legacyDepthBytes(legacyFirst,legacyFirst+legacyGL.depth.size()*sizeof(float));
        const auto legacyDepthProof=saveInput("legacy-gl-export-depth.f32",legacyDepthBytes);
        json::object comparisons{{"canonicalBaseline",material::compare(actualGL,baseline)},{"lateDepthOnly",material::compare(actualGL,late)},
            {"forcedSnapUnsafeClippingControl",material::compare(actualGL,snap)},{"actualShaderVersusLegacyGLExport",material::compare(actualGL,legacyGL)}};
        json::array observations; bool known=true;
        for(const auto& observation:materials.observations) { known&=observation.dither!=0&&observation.framebufferSrgb!=0;
            observations.push_back(json::object{{"dither",observation.dither},{"framebufferSrgb",observation.framebufferSrgb}}); }
        json::object report{{"schema","firedodo-impostor-clipped-depth-diagnostic-v1"},{"diagnosticOnly",true},{"parityAccepted",false},
            {"technicalStatus",technical?"complete":"failed"},{"productionChanges",false},{"productionPredicateChanges",false},
            {"forcedSnapIsUnsafeClippingControl",true},{"fullSourceParityStatus","not-accepted-attachment-geometry-and-post-passes-omitted"},
            {"fullSceneParityStatus","not-measured"},{"attachmentGeometry",false},{"postLighting",false},{"terminalAlphaMask",false},
            {"renderedImageInputs",0},{"GLImageImports",0},{"originalViewerCompilerContext",false},{"inputHashesUnchanged",true},
            {"identity",json::object{{"avatar",witness.identity.avatar},{"resource",witness.identity.resource},{"generation",witness.identity.generation},{"backend",witness.identity.backend}}},
            {"sourceFrame",witness.snapshotIdentity.frame},{"width",witness.extent.width},{"height",witness.extent.height},
            {"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
            {"nativeRasterPolicy",witness.nativeRasterPolicy},{"nativeRasterViewport",witness.nativeRasterViewport},
            {"inputVertex",material::proof(vertexPath,vertexBytes)},{"inputMaterial",material::proof(materialPath,materialBytes)},
            {"copiedInputVertex",saveInput("source-vertex-inputs.bin",vertexBytes)},{"copiedInputMaterial",saveInput("source-material-inputs.bin",materialBytes)},
            {"canonicalShader",saveInput("canonical-avatar.hlsl",canonicalBytes)},
            {"GLDepthReference",json::object{{"method","actual-GL-texelFetch-D24-to-private-R32F"},{"helper",material::proof("firedodo_gl_shader_depth_readback.h",helperBytes)}}},
            {"candidateShaders",json::object{{"lateDepthOnly",lateProof},{"forcedSnapUnsafeClippingControl",snapProof}}},
            {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"observedDrawStates",observations},{"observedGLDitherSrgbKnownForEveryDraw",known},{"stateDependentParityClaim",false},
            {"materialProvenance",material::textureProofs(materials)},{"comparisons",comparisons},
            {"legacyGLExportDepth",legacyDepthProof},
            {"images",json::object{{"actualGLShaderReference",material::save(files,"actual-gl-shader-reference",actualGL)},
                {"canonicalBaseline",material::save(files,"canonical-baseline",baseline)},
                {"lateDepthOnly",material::save(files,"late-depth-only",late)},{"forcedSnapUnsafeClippingControl",material::save(files,"forced-snap-unsafe-clipping-control",snap)}}},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",glErrors},
            {"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},{"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},
            {"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE clippedDepthDiagnostics="<<json::serialize(comparisons)<<'\n';
        material::demand(technical,"zero D3D warnings/errors and GL correctness diagnostics required; numerical differences remain observations");
        std::cout<<"PASS: clipped depth diagnostic completed; parityAccepted=false; productionChanges=0; report="<<output.u8string()<<"/report.json\n";
        impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n';
        try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1;
    }
}
