// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Observations only. No variant enters the viewer or changes a source fixture,
// alpha cutoff, sample location, interpolation qualifier, or parity tolerance.
namespace alpha_precision_probe
{
namespace base=impostor_test;namespace mask=mask_attachment_test;namespace json=boost::json;
namespace inputs=orientation_test;namespace material=material_replay;namespace vertex=vertex_replay;namespace raster=raster_replay;
using Pixels=impostor_mixed_main_alpha_tap::Pixels;
using Microsoft::WRL::ComPtr;
constexpr UINT flags=D3DCOMPILE_ENABLE_STRICTNESS;
constexpr std::array<const char*,10> names{{"original","precise-position","ordered-precise-mvp","stock-varyings",
    "stock-varyings-precise-position","stock-varyings-ordered-mvp","original-explicit-center-color","original-vs-ieee-strict","original-static-no-skinning-vs","original-reflected-clip-y"}};
static const char* tapText=R"(
float4 alphaTap(VSOut input):SV_Target0 {float sampled=diffuseMap.Sample(diffuseSampler,input.uv).a;
float product=sampled*input.color.a;float4 result=float4(sampled,input.color.a,product,product-alphaData.x);
if(alphaData.w!=0)result+=float4(input.normal,input.position.z);return result;}
)";
static void replace(std::string& text,const std::string& before,const std::string& after)
{
    const auto at=text.find(before);require(at!=std::string::npos&&text.find(before,at+before.size())==std::string::npos,"one exact diagnostic shader replacement");
    text.replace(at,before.size(),after);
}
struct Variant {std::string vs,ps,entry="alphaTap";bool layout=false;};
static Variant variant(unsigned index)
{
    require(index<names.size(),"ten explicitly bounded diagnostic variants");Variant result;result.vs=legacyGrassShader(true);
    const unsigned precision=index<6?index%3:0;result.layout=index>=3&&index<6;
    if(result.layout) {
        const auto begin=result.vs.find("struct VSOut"),end=result.vs.find("};",begin);require(begin!=std::string::npos&&end!=std::string::npos,"original native output declaration exists");
        result.vs.replace(begin,end+2-begin,"struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float4 color:COLOR0; float2 uv:TEXCOORD0; float3 viewPosition:TEXCOORD1; };");
        replace(result.vs,"VSOut output; float4 p=float4(input.position,1);","VSOut output; float4 p=float4(input.position,1); output.viewPosition=mul(modelView,p).xyz;");
    }
    if(precision==1)replace(result.vs,"float4 position:SV_Position;","precise float4 position:SV_Position;");
    if(precision==2) {
        std::string ordered="precise float4 ordered;";const std::string lanes="xyzw";
        for(unsigned row=0;row<4;++row)for(unsigned lane=0;lane<4;++lane) {
            const auto left="ordered."+lanes.substr(row,1);ordered+=left+"="+(lane?left+"+":"")+
                "modelViewProjection["+std::to_string(row)+"]["+std::to_string(lane)+"]*p."+lanes.substr(lane,1)+";";
        }
        ordered+="output.position=ordered;";replace(result.vs,"output.position=mul(modelViewProjection,p);",ordered);
    }
    // PS arithmetic is fixed for the first six variants. Layout-only liveness
    // uses the original diagnostic alphaData.w==0 runtime branch, never a
    // normal/position value in the sampled alpha or cutoff computation.
    result.ps=result.vs+tapText;
    if(result.layout) {
        result.ps+=R"(
float4 alphaTapMatched(VSOut input):SV_Target0 {float4 result=alphaTap(input);
if(alphaData.w!=0)result.xyz+=input.viewPosition;return result;}
)";result.entry="alphaTapMatched";
    }
    if(index==6) {
        const std::string before="input.color.a",after="EvaluateAttributeSnapped(input.color,int2(0,0)).a";
        std::string tap=tapText;
        std::size_t at=0;unsigned changed=0;while((at=tap.find(before,at))!=std::string::npos) {tap.replace(at,before.size(),after);at+=after.size();++changed;}
        result.ps=result.vs+tap;
        require(changed==2,"explicit-center candidate changes only the two alpha color reads in the tap");
    }
    if(index==9)replace(result.vs,"output.color=input.color; return output; }","output.color=input.color; output.position.y=-output.position.y; return output; }");
    return result;
}
static Com<ID3DBlob> compile(const std::string& text,const char* entry,const char* profile,UINT compileFlags=flags,bool skinning=true)
{
    const D3D_SHADER_MACRO defines[]={{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};Com<ID3DBlob> output,error;
    const auto hr=D3DCompile(text.data(),text.size(),"diagnostic-original-main-alpha-tap",skinning?defines:nullptr,nullptr,entry,profile,compileFlags,0,&output,&error);
    if(FAILED(hr)&&error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));
    require(SUCCEEDED(hr),"bounded diagnostic shader compilation");return output;
}
static std::vector<std::uint8_t> bytes(ID3DBlob* blob)
{const auto* first=static_cast<const std::uint8_t*>(blob->GetBufferPointer());return {first,first+blob->GetBufferSize()};}
static void cpu()
{
    const std::string original=legacyGrassShader(true);const auto baseline=bytes(compile(original,"vs","vs_5_0").Get());
    const auto baselinePS=bytes(compile(variant(0).ps,"alphaTap","ps_5_0").Get());unsigned checks=0;
    for(unsigned at=0;at<names.size();++at) {
        const auto source=variant(at);require(!source.vs.empty()&&!source.ps.empty()&&source.vs.find("noperspective")==std::string::npos,"no interpolation-mode substitution");++checks;
        const auto vs=compile(source.vs,"vs","vs_5_0",flags|(at==7?D3DCOMPILE_IEEE_STRICTNESS:0),at!=8);
        const auto ps=compile(source.ps,source.entry.c_str(),"ps_5_0");++checks;
        if(at==0||at==6||at==7||at==8) {require(source.vs==original,"original, snapped, IEEE and static candidates preserve byte-identical original VS text");++checks;}
        if(at==8) {require(source.ps==variant(0).ps&&bytes(ps.Get())==baselinePS,"static specialization changes only VS macro definitions and preserves exact baseline PS text and bytecode");++checks;}
        if(at==9) {require(source.ps==variant(0).ps&&bytes(ps.Get())==baselinePS,"reflected clip Y changes only VS and front-face orientation, with exact baseline PS text and bytecode");++checks;}
        if(at==0||at==6) {require(bytes(vs.Get())==baseline,"original and snapped candidates preserve byte-identical original VS bytecode");++checks;}
        if(at<6) {require(source.ps.find(tapText)!=std::string::npos,"six VS candidates preserve exact original diagnostic alpha arithmetic");++checks;}
    }
    std::array<bool,base::side*base::side> visited{};
    for(unsigned at=0;at<visited.size();++at) {const auto mirrored=(base::side-1-at/base::side)*base::side+at%base::side;
        require(mirrored<visited.size()&&!visited[mirrored]&&(base::side-1-mirrored/base::side)*base::side+mirrored%base::side==at,"vertical coordinate conversion is an all-pixel bijective involution");visited[mirrored]=true;}
    ++checks;std::cout<<"PASS: alpha precision probe CPU="<<checks<<" variants=10 devices=0 GLContexts=0\n";
}

static Pixels render(ID3D12Device* device,ID3D12CommandQueue* queue,const mask::Draw& draw,ID3DBlob* vs,ID3DBlob* ps,bool reflectedY=false)
{
    using Microsoft::WRL::ComPtr;TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;config.colorFormat=DXGI_FORMAT_R32G32B32A32_FLOAT;
    GrassGraphicsPipeline original;std::string diagnostic;require(SUCCEEDED(original.create(device,config,&diagnostic,TexturedMeshMode::AlphaMask)),"original native main root signature for tap");
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{};state.pRootSignature=original.root();state.VS={vs->GetBufferPointer(),vs->GetBufferSize()};state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    state.InputLayout={layout,5};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;state.RasterizerState.FrontCounterClockwise=reflectedY?FALSE:TRUE;state.RasterizerState.DepthClipEnable=TRUE;
    state.NumRenderTargets=1;state.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;state.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    state.DSVFormat=DXGI_FORMAT_D32_FLOAT;state.DepthStencilState.DepthEnable=TRUE;state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
    Com<ID3D12PipelineState> pso;require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pso))),"diagnostic PSO retains original main cull/depth/vertex layout");
    const auto sourceDraw=draw.source();GrassSnapshot snapshot;require(snapshot.capture({901,1,88001,1},&sourceDraw,1)==GrassCheck::Ready,"tap owns original unchanged MASK mesh and texture");
    GrassResourceSet resources;require(SUCCEEDED(resources.create(device,snapshot)),"tap uses exact production upload and sampler owner");TerrainTargetSet targets;
    require(SUCCEEDED(targets.prepare(device,config,base::side,base::side)),"tap has independent float target and ordinary main D32");CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin(pso.Get()))&&SUCCEEDED(targets.reserve(commands.fence(),commands.recordingValue())),"tap bounded commands own targets until authoritative retirement");
    const auto clearBegin=base::accepted::info->GetNumStoredMessages();
    auto* list=commands.list();const auto rtv=targets.rtv(0),dsv=targets.dsv();const float clear[4]={};list->ClearRenderTargetView(rtv,clear,0,nullptr);list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);list->SetGraphicsRootSignature(original.root());require(resources.recordUploads(list),"tap uploads all original bytes and binds original indexed streams");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);
    D3D12_VIEWPORT viewport{0,0,float(base::side),float(base::side),0,1};D3D12_RECT scissor{0,0,base::side,base::side};list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);
    std::array<float,GrassGraphicsPipeline::constantWords> constants{};std::copy(draw.mesh.pose.modelViewProjection.begin(),draw.mesh.pose.modelViewProjection.end(),constants.begin());
    std::copy(draw.mesh.pose.modelView.begin(),draw.mesh.pose.modelView.end(),constants.begin()+16);std::copy(draw.mesh.pose.normalTransform.begin(),draw.mesh.pose.normalTransform.end(),constants.begin()+32);
    std::copy_n(draw.mesh.animation.begin(),4,constants.begin()+44);std::copy_n(draw.mesh.animation.begin()+4,4,constants.begin()+48);constants[52]=draw.cutoff;
    const std::array<float,12> identity{{1,0,0,0,0,1,0,0,0,0,1,0}};auto skin=vertex::buffer(device,sizeof(identity),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);vertex::upload(skin.Get(),identity.data(),sizeof(identity));
    list->SetGraphicsRoot32BitConstants(0,GrassGraphicsPipeline::constantWords,constants.data(),0);list->SetGraphicsRootDescriptorTable(1,resources.srv(0));list->SetGraphicsRootDescriptorTable(2,resources.sampler(0));list->SetGraphicsRootShaderResourceView(3,skin->GetGPUVirtualAddress());
    const auto& gpu=resources.draws()[0];list->DrawIndexedInstanced(gpu.indexCount,1,gpu.firstIndex,0,0);base::transition(list,targets.resource(0),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback read;require(SUCCEEDED(read.create(device,targets.resource(0),base::side,base::side))&&SUCCEEDED(read.record(list,targets.resource(0)))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"diagnostic native float tap retires with no GL input");
    base::clearSpans.emplace_back(clearBegin,base::accepted::info->GetNumStoredMessages());
    Pixels result{};for(unsigned y=0;y<base::side;++y)for(unsigned x=0;x<base::side;++x)require(SUCCEEDED(read.copyRgbaPixel(x,y,result[y*base::side+x])),"all native float alpha tap pixels retained");return result;
}
static json::object compare(const Pixels& gl,const Pixels& native,float cutoff)
{
    std::array<std::uint64_t,4> bits{},numeric{};std::array<float,4> maximum{};
    std::uint64_t changed=0,covered=0,coverage=0,cutoffSides=0,deltaSides=0;
    for(unsigned at=0;at<gl.size();++at) {
        bool any=false;const bool a=gl[at][1]!=0,b=native[at][1]!=0;covered+=a||b;coverage+=a!=b;
        cutoffSides+=(a&&gl[at][2]<cutoff)!=(b&&native[at][2]<cutoff);
        deltaSides+=(a&&gl[at][3]<0)!=(b&&native[at][3]<0);
        for(unsigned lane=0;lane<4;++lane) {
            require(std::isfinite(gl[at][lane])&&std::isfinite(native[at][lane]),"all original tap components including blank regions remain finite");
            const bool different=std::memcmp(&gl[at][lane],&native[at][lane],sizeof(float))!=0;
            bits[lane]+=different;numeric[lane]+=gl[at][lane]!=native[at][lane];any|=different;
            maximum[lane]=std::max(maximum[lane],std::abs(gl[at][lane]-native[at][lane]));
        }
        changed+=any;
    }
    require(covered>0,"fixed GL/native tap union is non-vacuous");
    const auto array=[](const auto& p){return json::array{p[0],p[1],p[2],p[3]};};
    return {{"allPixelsCompared",gl.size()},{"floatBitDifferentPixels",changed},{"componentFloatBitDifferences",array(bits)},
        {"componentNumericDifferences",array(numeric)},{"componentMaxAbsError",array(maximum)},
        {"unionCoveredPixels",covered},{"coverageMismatches",coverage},{"productCutoffSideMismatches",cutoffSides},
        {"deltaSignMismatches",deltaSides},{"croppedPixels",0},{"excludedPixels",0},{"toleranceApplied",false}};
}
static json::object decisionCrosscheck(const Pixels& tap,const base::Image& original,float cutoff)
{
    std::uint64_t mismatches=0,covered=0;json::array pixels;
    for(unsigned at=0;at<tap.size();++at) {
        const bool physical=original.depth[at]<1,expected=tap[at][1]!=0&&tap[at][2]>=cutoff;covered+=physical;mismatches+=physical!=expected;
        if(physical!=expected)pixels.push_back(at);
    }
    return {{"allPixelsCompared",tap.size()},{"originalMaskedCoverage",covered},{"cutoffDecisionMismatches",mismatches},{"mismatchPixelIds",pixels},
        {"tapClipDisabled",true},{"originalShaderUntouched",true},{"croppedPixels",0},{"excludedPixels",0}};
}
static json::object raw(raster::Files& files,const std::string& name,ID3DBlob* blob)
{return inputs::raw(files,name,blob->GetBufferPointer(),blob->GetBufferSize());}
static json::object retainSources(raster::Files& files)
{
    json::object artifacts;std::set<std::filesystem::path> seen;std::function<void(std::filesystem::path)> retain;
    retain=[&](std::filesystem::path path) {
        path=std::filesystem::absolute(path).lexically_normal();if(!seen.insert(path).second)return;
        const auto relative=std::filesystem::relative(path,std::filesystem::current_path());require(relative.native().find(L"..")!=0,"retained diagnostic source stays repository-local");
        const auto data=vertex::read(path,4u*1024u*1024u);artifacts[relative.generic_u8string()]=inputs::raw(files,"source-"+std::to_string(seen.size())+"-"+path.filename().u8string(),data.data(),data.size());
        std::istringstream stream(std::string(data.begin(),data.end()));std::string line;
        while(std::getline(stream,line)) {const auto at=line.find("#include");if(at==std::string::npos)continue;const auto first=line.find('"',at+8);if(first==std::string::npos)continue;
            const auto last=line.find('"',first+1);if(last==std::string::npos)continue;const auto local=path.parent_path()/std::filesystem::u8path(line.substr(first+1,last-first-1));if(std::filesystem::is_regular_file(local))retain(local);}
    };
    retain("indra/newview/tests/firedodo_impostor_alpha_precision_probe.cpp");retain("scripts/test_impostor_alpha_precision_probe.ps1");
    for(const char* path:{"class1/objects/indexedTextureV.glsl","class1/deferred/diffuseV.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/globalF.glsl","class1/deferred/diffuseAlphaMaskIndexedF.glsl"})
        retain(std::filesystem::path("indra/newview/app_settings/shaders")/path);
    return artifacts;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;const auto sources=retainSources(files);
    Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"diagnostic actual debug layer");debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"diagnostic actual hardware factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
        DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"diagnostic actual adapter metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;}adapter.Reset();
    }
    require(device!=nullptr,"precision probe requires actual hardware");Com<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"retain all diagnostic messages");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{};Com<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"one diagnostic native queue");
    mesh_spatial_test::diagnosticDevice=device.Get();mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context;base::Oracle stock;mask::StockPrograms programs(stock);
    const auto fixture=mask::authored(4,1);const auto draw=impostor_mixed_main_test::positioned(fixture.draws[1],-.8f,-.6f,-1.1f);
    const auto originalInput=impostor_mixed_main_test::drawInputs(files,{draw},"world-");
    base::GlTargets physical(stock,false);physical.bind();programs.draw(draw,true);const auto physicalGL=physical.read();
    const auto physicalNative=impostor_mixed_main_test::ordinary(device.Get(),queue.Get(),{draw},true).pixels;
    const auto gl=impostor_mixed_main_alpha_tap::gl(programs,draw);
    const auto glSaved=inputs::raw(files,"original-stock-gl-alpha-tap.f32",gl.data(),sizeof(gl));
    const auto originalVs=compile(legacyGrassShader(true),"vs","vs_5_0");const auto originalVsBytes=bytes(originalVs.Get());
    const std::string originalVsText=legacyGrassShader(true);
    const auto originalTextSaved=inputs::raw(files,"original-vs.hlsl",originalVsText.data(),originalVsText.size());
    const auto originalBytesSaved=raw(files,"original-vs.dxbc",originalVs.Get());
    const auto originalPSBytes=bytes(compile(variant(0).ps,"alphaTap","ps_5_0").Get());json::array variants;
    for(unsigned at=0;at<names.size();++at) {
        const auto current=variant(at);const UINT vsFlags=flags|(at==7?D3DCOMPILE_IEEE_STRICTNESS:0);
        const auto vs=compile(current.vs,"vs","vs_5_0",vsFlags,at!=8),ps=compile(current.ps,current.entry.c_str(),"ps_5_0");
        const bool sameText=current.vs==originalVsText,sameBytecode=bytes(vs.Get())==originalVsBytes;
        if(at==0||at==6)require(sameText&&sameBytecode,"original source and bytecode baseline parity is explicit, including PS-only center candidate");
        if(at==8)require(sameText&&current.ps==variant(0).ps&&bytes(ps.Get())==originalPSBytes,"static candidate changes VS macros only, with byte-identical original tap PS");
        if(at==9)require(current.ps==variant(0).ps&&bytes(ps.Get())==originalPSBytes,"reflected Y candidate retains byte-identical baseline PS");
        const auto physicalTap=render(device.Get(),queue.Get(),draw,vs.Get(),ps.Get(),at==9);auto native=physicalTap;
        if(at==9)for(unsigned y=0;y<base::side;++y)for(unsigned x=0;x<base::side;++x)native[y*base::side+x]=physicalTap[(base::side-1-y)*base::side+x];
        const auto metrics=compare(gl,native,draw.cutoff);const auto stem="variant"+std::to_string(at);
        const auto nativeSaved=inputs::raw(files,stem+"-tap.f32",native.data(),sizeof(native));
        const auto physicalSaved=at==9?inputs::raw(files,stem+"-physical-tap.f32",physicalTap.data(),sizeof(physicalTap)):nativeSaved;
        json::array pixels;for(unsigned pixel:{160u,176u,194u}) {const auto value=[](const base::Pixel& p){return json::array{p[0],p[1],p[2],p[3]};};pixels.push_back(json::object{{"pixel",pixel},{"GL",value(gl[pixel])},{"native",value(native[pixel])}});}
        variants.push_back(json::object{{"name",names[at]},{"index",at},{"VSCompileFlags",vsFlags},{"PSCompileFlags",flags},{"PSEntry",current.entry},
            {"VSDefines",at==8?"none":"FIREDODO_MESH_SKINNING=1"},{"PSDefines","FIREDODO_MESH_SKINNING=1"},
            {"nativeTap",nativeSaved},{"nativePhysicalTap",physicalSaved},{"comparison",metrics},{"diagnosticPixels",pixels},
            {"clipYReflected",at==9},{"FrontCounterClockwise",at!=9},{"verticalUnmirrorApplied",at==9},{"verticalUnmirrorPixelCount",at==9?gl.size():0},
            {"coordinateConversion","physical[y,x] -> compared[height-1-y,x] only for reflected clip Y; complete pixel bijection, no exclusions"},
            {"VSText",inputs::raw(files,stem+"-vs.hlsl",current.vs.data(),current.vs.size())},{"PSText",inputs::raw(files,stem+"-ps.hlsl",current.ps.data(),current.ps.size())},
            {"VSBytecode",raw(files,stem+"-vs.dxbc",vs.Get())},{"PSBytecode",raw(files,stem+"-ps.dxbc",ps.Get())},
            {"originalVSTextIdentical",sameText},{"originalVSBytecodeIdentical",sameBytecode},{"stockOrderedLiveVaryings",current.layout},
            {"sampleCount",1},{"snappedPixelOffset",json::array{0,0}},{"acceptanceClaim",false}});
        if(at==0)variants.back().as_object()["originalMaskedNativeCutoffCrosscheck"]=decisionCrosscheck(native,physicalNative,draw.cutoff);
        std::cout<<"OBSERVE alpha precision "<<names[at]<<" "<<json::serialize(metrics)<<'\n';
    }
    const auto clipWords=impostor_clip_words_probe::observe(files,programs,device.Get(),queue.Get(),draw);
    base::validateDebug();json::array messages;
    for(UINT64 at=0;at<info->GetNumStoredMessages();++at) {SIZE_T count=0;require(SUCCEEDED(info->GetMessage(at,nullptr,&count)),"complete diagnostic message extent");std::vector<std::uint8_t> data(count);auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        require(SUCCEEDED(info->GetMessage(at,message,&count)),"complete unfiltered diagnostic message read");messages.push_back(json::object{{"index",at},{"ID",static_cast<unsigned>(message->ID)},{"severity",static_cast<unsigned>(message->Severity)},{"text",message->pDescription}});}
    const json::object report{{"schema","firedodo-alpha-interpolation-precision-probe-v1"},{"diagnosticComplete",true},{"variantCount",names.size()},
        {"variants",variants},{"fixedOriginalGLTap",glSaved},{"originalVSText",originalTextSaved},{"originalVSBytecode",originalBytesSaved},
        {"originalInput",originalInput},{"originalMaskedGL",impostor_mixed_main_test::save(files,"original-masked-gl",physicalGL)},
        {"originalMaskedNative",impostor_mixed_main_test::save(files,"original-masked-native",physicalNative)},
        {"originalMaskedGLCutoffCrosscheck",decisionCrosscheck(gl,physicalGL,draw.cutoff)},
        {"sourceArtifacts",sources},{"unfilteredD3D12Messages",messages},{"graphicsDiagnosticsAccepted",true},{"postVSClipWords",clipWords},
        {"channels","sampledAlpha,interpolatedColorAlpha,product,product-cutoff"},{"cutoff",draw.cutoff},
        {"allPixelsComparedPerVariant",gl.size()},{"clipDisabledOnlyInTap",true},{"renderedImageInputs",0},{"productionChanged",false},
        {"croppedPixels",0},{"excludedPixels",0},{"toleranceApplied",false},{"parityAccepted",false},{"fullSceneParityStatus","not-measured"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());
    std::cout<<"OBSERVE alpha precision probe complete variants=10 allPixelsPerVariant=256 parityAccepted=0\n";
}
}
