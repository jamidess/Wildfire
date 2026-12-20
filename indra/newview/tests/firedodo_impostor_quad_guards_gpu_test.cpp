// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native-only authored shader guards. No viewer, GL context or captured inputs.
#define FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN 1
#include "firedodo_impostor_material_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_MATERIAL_REPLAY_NO_MAIN
#include "firedodo_impostor_quad_rephase_math.h"

namespace quad_guards
{
namespace vertex=vertex_replay; namespace material=material_replay; namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test; namespace json=boost::json;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=32;
struct Vertex { std::array<float,4> clip; std::array<float,2> uv; };
static_assert(sizeof(Vertex)==24,"authored clip4 UV2 has exact packed float bits");
struct Constants { std::array<float,4> setup{{32,32,0,0}},injection{{32,32,15.5f,14.5f}},rPlane{{1,0,0,0}};
    std::array<std::uint32_t,4> bits{}; };
static_assert(sizeof(Constants)==64,"all four CB registers are saved verbatim");
struct Scenario { std::string name; unsigned kind=0; bool constantW=false,uniformInvalid=false,quadInvalid=false;
    Constants constants; };
struct Image { std::array<std::vector<impostor_test::Pixel>,4> planes; std::vector<float> depth; };
static void need(bool value,const std::string& text) { vertex::require(value,text); }
static void hr(HRESULT value,const char* text) { vertex::hr(value,text); }
static std::array<Vertex,3> geometry(bool constant)
{
    const std::array<std::array<float,2>,3> ndc{{{{-1,-1}},{{3,-1}},{{-1,3}}}};
    const std::array<std::array<float,2>,3> uv{{{{0,0}},{{4,0}},{{0,4}}}};
    std::array<Vertex,3> result{}; const std::array<float,3> w{{2,4,1}};
    for(unsigned at=0;at<3;++at) { const float weight=constant?1.f:w[at];
        result[at]={{{ndc[at][0]*weight,ndc[at][1]*weight,.5f*weight,weight}},uv[at]}; }
    return result;
}
static std::array<double,2> oracle(const std::array<Vertex,3>& vertices,double x,double y)
{
    // Independent double perspective interpolation from the three authored
    // GPU clip positions/UVs, not a copy of the L-corner reconstruction graph.
    std::array<std::array<double,2>,3> xy{};
    for(unsigned at=0;at<3;++at) xy[at]={{(double(vertices[at].clip[0])/vertices[at].clip[3]*.5+.5)*side,
        (.5-double(vertices[at].clip[1])/vertices[at].clip[3]*.5)*side}};
    const double d=(xy[1][1]-xy[2][1])*(xy[0][0]-xy[2][0])+(xy[2][0]-xy[1][0])*(xy[0][1]-xy[2][1]);
    const double a=((xy[1][1]-xy[2][1])*(x-xy[2][0])+(xy[2][0]-xy[1][0])*(y-xy[2][1]))/d;
    const double b=((xy[2][1]-xy[0][1])*(x-xy[2][0])+(xy[0][0]-xy[2][0])*(y-xy[2][1]))/d;
    const std::array<double,3> bary{{a,b,1-a-b}}; double r=0; std::array<double,2> n{};
    for(unsigned at=0;at<3;++at) { r+=bary[at]/vertices[at].clip[3];
        for(unsigned lane=0;lane<2;++lane) n[lane]+=bary[at]*vertices[at].uv[lane]/vertices[at].clip[3]; }
    need(r>0&&std::isfinite(r),"positive authored oracle reciprocal W"); return {{n[0]/r,n[1]/r}};
}
static std::vector<Scenario> scenarios()
{
    std::vector<Scenario> out;
    const auto append=[&](const char* name,unsigned kind,bool uniform,bool quad) -> Scenario& {
        Scenario value; value.name=name; value.kind=kind; value.uniformInvalid=uniform; value.quadInvalid=quad;
        value.constants.setup[3]=float(kind); out.push_back(value); return out.back(); };
    append("perspective",0,false,false);
    append("constant-w",0,false,false).constantW=true;
    append("odd-extent",1,true,false).constants.injection={{32,31,0,0}};
    append("zero-extent",1,true,false).constants.injection={{32,0,0,0}};
    append("oversize-extent",1,true,false).constants.injection={{513,32,0,0}};
    append("noninteger-extent",1,true,false).constants.injection={{32,32.25f,0,0}};
    append("noncenter-pixel",2,true,false).constants.injection={{32,32,15.25f,14.5f}};
    append("outside-pixel",2,true,false).constants.injection={{32,32,32.5f,14.5f}};
    append("zero-r",3,true,false).constants.bits[2]=0;
    append("negative-r",3,true,false).constants.bits[2]=vertex::bits(-1.f);
    append("nan-r",3,true,false).constants.bits[2]=0x7fc00000u;
    append("infinite-r",3,true,false).constants.bits[2]=0x7f800000u;
    auto& overflow=append("overflow-numerator",4,true,false);
    overflow.constants.bits={{0x7f7fffffu,vertex::bits(.25f),vertex::bits(2.f),0}};
    for(const auto& item:std::array<std::pair<const char*,std::array<float,2>>,6>{{
        {"zero-rx",{{-1,0}}},{"negative-rx",{{-2,0}}},{"zero-ry",{{0,-1}}},
        {"negative-ry",{{0,-2}}},{"zero-diagonal-r",{{-.5f,-.5f}}},{"negative-diagonal-r",{{-.625f,-.625f}}}}}) {
        auto& value=append(item.first,5,false,true); value.constants.rPlane={{1,item.second[0],item.second[1],0}}; }
    return out;
}
static const char* mainShader=R"HLSL(
cbuffer Controls:register(b0) { float4 setup; float4 injection; float4 rPlane; uint4 injectedBits; };
Texture2D<float4> image:register(t0); SamplerState filtering:register(s0);
struct V { float4 p:POSITION; float2 uv:TEXCOORD0; };
struct P { float4 p:SV_Position; float2 uv:TEXCOORD0; };
P vs(V input) { P result; result.p=input.p; result.uv=input.uv; return result; }
struct O { float4 sampled:SV_Target0; float4 dx:SV_Target1; float4 uvStatus:SV_Target2; float4 dyR:SV_Target3; };
O ps(P input) {
    float2 coarseDX=ddx_coarse(input.uv),coarseDY=ddy_coarse(input.uv);
    precise float originalR=1.0/input.p.w;
    float2 helperQ=input.uv,helperPixel=input.p.xy,helperExtent=setup.xy;
    float helperR=originalR;
    // Scenario selection is uniform. Inject only helper arguments; the actual
    // Sample/SampleGrad coordinates always remain the original interpolated UV.
    if(setup.w==1) helperExtent=injection.xy;
    if(setup.w==2) helperPixel=injection.zw;
    if(setup.w==3) helperR=asfloat(injectedBits.z);
    if(setup.w==4) { helperQ=asfloat(injectedBits.xy); helperR=asfloat(injectedBits.z); }
    if(setup.w==5) {
        precise float2 relative=input.p.xy-float2(14.5,14.5);
        precise float ax=rPlane.y*relative.x,ay=rPlane.z*relative.y;
        precise float first=rPlane.x+ax; helperR=first+ay;
    }
    FiredodoQuadRowResult corrected=firedodoQuadBottomRowDX(helperQ,helperR,helperPixel,helperExtent,coarseDX);
    float2 chosenDX=setup.z>.5?corrected.dx:coarseDX;
    float4 ordinary=image.Sample(filtering,input.uv);
    float4 explicitSample=image.SampleGrad(filtering,input.uv,chosenDX,coarseDY);
    float4 tap=setup.z>.5 && corrected.valid>.5?explicitSample:ordinary;
    O result; result.sampled=tap; result.dx=float4(chosenDX,coarseDX);
    result.uvStatus=float4(input.uv,1,corrected.valid); result.dyR=float4(coarseDY,originalR,1); return result;
}
)HLSL";
static std::string shader()
{ std::string value=mainShader; const auto at=value.find("O ps(P input)"); need(at!=std::string::npos,"helper insertion point");
    value.insert(at,std::string(impostor_quad_rephase::shader())+"\n"); return value; }
static SkyTextureSnapshot texture()
{
    SkyTextureSnapshot result; result.resource=78001; result.revision=1; result.format=SkyTextureFormat::LinearRGBA8;
    result.filter=SkyTextureFilter::Trilinear; result.u=result.v=SkyTextureWrap::Repeat; result.lastMip=5;
    for(unsigned level=0;level<6;++level) { SkyTextureMip mip; mip.width=mip.height=side>>level;
        for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x) {
            mip.bytes.push_back(static_cast<std::uint8_t>((31*x+17*y+19*level)%256));
            mip.bytes.push_back(static_cast<std::uint8_t>((11*x+43*y+37*level)%256));
            mip.bytes.push_back(static_cast<std::uint8_t>((67*x+7*y+23*level)%256)); mip.bytes.push_back(255); }
        result.mips.push_back(std::move(mip)); }
    need(result.validate()==SkyTextureCheck::Ready,"authored complete nonconstant mip chain"); return result;
}
struct Native
{
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue; Com<ID3D12InfoQueue> info;
    Com<ID3D12RootSignature> root; Com<ID3D12PipelineState> pipeline; LUID luid{};
    Native() {
        Com<ID3D12Debug> debug; hr(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"guard debug layer"); debug->EnableDebugLayer();
        Com<IDXGIFactory6> factory; hr(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"guard factory"); Com<IDXGIAdapter1> adapter;
        for(UINT at=0;;++at) { Com<IDXGIAdapter1> candidate; const auto found=factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&candidate));
            if(found==DXGI_ERROR_NOT_FOUND) break; hr(found,"guard adapter enumeration"); DXGI_ADAPTER_DESC1 desc{}; hr(candidate->GetDesc1(&desc),"guard adapter description");
            if((desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)==0 && SUCCEEDED(D3D12CreateDevice(candidate.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { adapter=candidate; luid=desc.AdapterLuid; break; } }
        need(adapter&&device,"hardware D3D12 guard adapter"); hr(device.As(&info),"guard info queue"); hr(info->SetMessageCountLimit(100000),"complete guard message retention");
        D3D12_COMMAND_QUEUE_DESC q{}; q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT; hr(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)),"guard direct queue");
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER parameters[3]{}; parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; parameters[0].Descriptor={0,0}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at) { parameters[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; parameters[at+1].DescriptorTable={1,&ranges[at]}; parameters[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL; }
        D3D12_ROOT_SIGNATURE_DESC rootDesc{3,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT}; Com<ID3DBlob> serialized,error;
        hr(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error),"guard root serialize"); hr(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)),"guard root");
        const auto source=shader(); const auto vs=vertex::compile(source,"vs","vs_5_0"),ps=vertex::compile(source,"ps","ps_5_0");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{}; desc.pRootSignature=root.Get(); desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; desc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        const D3D12_INPUT_ELEMENT_DESC layout[]={{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        desc.InputLayout={layout,2}; desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
        desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; desc.RasterizerState.DepthClipEnable=TRUE;
        desc.NumRenderTargets=4; desc.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned at=0;at<4;++at) { auto& blend=desc.BlendState.RenderTarget[at]; blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; desc.RTVFormats[at]=DXGI_FORMAT_R32G32B32A32_FLOAT; }
        desc.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; desc.DepthStencilState.DepthEnable=TRUE; desc.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL; desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        hr(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline)),"guard same-PS two-mode pipeline");
    }
    Image render(const Scenario& scenario,unsigned mode) {
        need(mode<=1,"bounded baseline/candidate mode"); Constants constants=scenario.constants; constants.setup[2]=float(mode);
        auto cb=vertex::buffer(device.Get(),256,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ); std::array<std::uint8_t,256> cbBytes{}; std::memcpy(cbBytes.data(),&constants,sizeof(constants)); vertex::upload(cb.Get(),cbBytes.data(),cbBytes.size());
        const auto points=geometry(scenario.constantW); auto vb=vertex::buffer(device.Get(),sizeof(points),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ); vertex::upload(vb.Get(),points.data(),sizeof(points));
        SkyTextureUpload image; hr(image.create(device.Get(),texture()),"authored guard texture upload"); Com<ID3D12DescriptorHeap> srv,sampler;
        D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.NumDescriptors=1; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hr(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srv)),"guard SRV heap");
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; hr(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&sampler)),"guard sampler heap"); device->CreateShaderResourceView(image.texture.Get(),&image.srv,srv->GetCPUDescriptorHandleForHeapStart()); image.sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; device->CreateSampler(&image.sampler,sampler->GetCPUDescriptorHandleForHeapStart());
        TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true; TerrainTargetSet targets; const std::array<float,4> clear{};
        hr(targets.prepare(device.Get(),config,side,side,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear),"guard independent four-float targets"); CloudCommandContext commands; hr(commands.create(device.Get(),queue.Get()),"guard command owner"); hr(commands.begin(pipeline.Get()),"guard begin"); auto* list=commands.list(); hr(targets.reserve(commands.fence(),commands.recordingValue()),"guard target fence owner");
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE,4> rtvs{}; for(unsigned at=0;at<4;++at) { rtvs[at]=targets.rtv(at); list->ClearRenderTargetView(rtvs[at],clear.data(),0,nullptr); }
        const auto dsv=targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr); list->OMSetRenderTargets(4,rtvs.data(),FALSE,&dsv); list->SetGraphicsRootSignature(root.Get());
        need(image.record(list),"record original authored mip bytes"); ID3D12DescriptorHeap* heaps[]={srv.Get(),sampler.Get()}; list->SetDescriptorHeaps(2,heaps); list->SetGraphicsRootConstantBufferView(0,cb->GetGPUVirtualAddress()); list->SetGraphicsRootDescriptorTable(1,srv->GetGPUDescriptorHandleForHeapStart()); list->SetGraphicsRootDescriptorTable(2,sampler->GetGPUDescriptorHandleForHeapStart());
        const D3D12_VERTEX_BUFFER_VIEW view{vb->GetGPUVirtualAddress(),sizeof(points),sizeof(Vertex)}; list->IASetVertexBuffers(0,1,&view); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const D3D12_VIEWPORT viewport{0,0,float(side),float(side),0,1}; const D3D12_RECT scissor{0,0,side,side}; list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor); list->DrawInstanced(3,1,0,0);
        std::array<CloudReadback,4> reads; helpers::DepthRead depth;
        for(unsigned at=0;at<4;++at) { helpers::base::transition(list,targets.resource(at),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE); hr(reads[at].create(device.Get(),targets.resource(at),side,side),"guard color readback create"); hr(reads[at].record(list,targets.resource(at)),"guard color readback record"); }
        helpers::base::transition(list,targets.depth(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE); depth.record(device.Get(),list,targets.depth(),side,side);
        const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL guard retirement uncertain; retaining owners by process termination\n"<<std::flush; ExitProcess(2); }
        Image result; for(unsigned at=0;at<4;++at) { std::vector<float> words; hr(reads[at].copyRgba32f(words),"guard exact RGBA32F copy"); need(words.size()==side*side*4,"guard exact full plane size"); result.planes[at].resize(side*side); std::memcpy(result.planes[at].data(),words.data(),words.size()*4); }
        result.depth=depth.read(); return result;
    }
};
static json::object save(raster::Files& files,const std::string& stem,const Image& image)
{
    json::array planes; const std::array<const char*,5> names{{"sampled","dx","uv-status","dy-r","depth"}};
    for(unsigned at=0;at<5;++at) { const auto* data=at<4?reinterpret_cast<const std::uint8_t*>(image.planes[at].data()):reinterpret_cast<const std::uint8_t*>(image.depth.data());
        const auto count=std::size_t(side)*side*4*(at<4?4:1); const std::vector<std::uint8_t> raw(data,data+count); const auto name=stem+"-"+names[at]+".f32"; files.write(name,raw.data(),raw.size()); auto p=material::proof(name,raw); p["components"]=at<4?4:1; p["meaning"]=names[at]; planes.push_back(std::move(p)); }
    return {{"width",side},{"height",side},{"rows","top-first"},{"scalar","IEEE754-binary32-little-endian"},{"allPixelsSaved",true},{"planes",std::move(planes)}};
}
static json::object assess(const Scenario& scenario,const Image& baseline,const Image& candidate,bool& passed)
{
    std::uint64_t valid=0,invalid=0,colorDifferent=0,invalidColor=0,invalidDX=0,depthDifferent=0,coverageDifferent=0,constantDX=0; bool finite=true,booleanFlags=true;
    for(unsigned at=0;at<side*side;++at) {
        for(unsigned plane=0;plane<4;++plane) for(float value:candidate.planes[plane][at]) finite&=std::isfinite(value);
        for(unsigned plane=0;plane<4;++plane) for(float value:baseline.planes[plane][at]) finite&=std::isfinite(value);
        finite&=std::isfinite(candidate.depth[at])&&std::isfinite(baseline.depth[at]);
        booleanFlags&=(candidate.planes[2][at][3]==0||candidate.planes[2][at][3]==1)&&
            (baseline.planes[2][at][3]==0||baseline.planes[2][at][3]==1);
        const bool accepted=candidate.planes[2][at][3]==1; valid+=accepted; invalid+=!accepted;
        const bool color=std::memcmp(baseline.planes[0][at].data(),candidate.planes[0][at].data(),16)!=0; colorDifferent+=color; invalidColor+=!accepted&&color;
        invalidDX+=!accepted&&std::memcmp(candidate.planes[1][at].data(),candidate.planes[1][at].data()+2,8)!=0;
        constantDX+=scenario.constantW&&std::memcmp(candidate.planes[1][at].data(),candidate.planes[1][at].data()+2,8)!=0;
        depthDifferent+=vertex::bits(baseline.depth[at])!=vertex::bits(candidate.depth[at]);
        coverageDifferent+=baseline.planes[2][at][2]!=1||candidate.planes[2][at][2]!=1;
    }
    json::array probes; double maxGradient=0; unsigned quadInvalid=0;
    const auto points=geometry(scenario.constantW); const auto left=oracle(points,14.5,15.5),right=oracle(points,15.5,15.5);
    const std::array<double,2> expected{{right[0]-left[0],right[1]-left[1]}};
    for(unsigned y=14;y<16;++y) for(unsigned x=14;x<16;++x) { const auto at=y*side+x; const auto& value=candidate.planes[1][at];
        const bool accepted=candidate.planes[2][at][3]==1; quadInvalid+=!accepted;
        const double error=std::max(std::abs(value[0]-expected[0]),std::abs(value[1]-expected[1])); maxGradient=std::max(maxGradient,error);
        probes.push_back(json::object{{"x",x},{"y",y},{"valid",accepted},{"selectedDX",json::array{value[0],value[1]}},{"originalCoarseDX",json::array{value[2],value[3]}},
            {"doubleBottomRowDX",json::array{expected[0],expected[1]}},{"mathError",error},{"baselineRGBA",json::array{baseline.planes[0][at][0],baseline.planes[0][at][1],baseline.planes[0][at][2],baseline.planes[0][at][3]}},
            {"candidateRGBA",json::array{candidate.planes[0][at][0],candidate.planes[0][at][1],candidate.planes[0][at][2],candidate.planes[0][at][3]}}}); }
    const bool success=finite&&booleanFlags&&invalidColor==0&&invalidDX==0&&depthDifferent==0&&coverageDifferent==0&&constantDX==0&&
        (!scenario.uniformInvalid||invalid==side*side)&&(!scenario.quadInvalid||quadInvalid==4)&&
        (scenario.kind!=0||(valid==side*side&&maxGradient<=2e-6))&&(!scenario.constantW||colorDifferent==0);
    passed&=success;
    return {{"passed",success},{"allPixelsCompared",true},{"pixels",side*side},{"finiteOutputs",finite},{"booleanFlags",booleanFlags},{"validPixels",valid},{"invalidPixels",invalid},
        {"RGBAChangedPixels",colorDifferent},{"invalidRGBABitMismatches",invalidColor},{"invalidSelectedDXBitMismatches",invalidDX},{"constantWSelectedDXBitMismatches",constantDX},
        {"depthBitMismatches",depthDifferent},{"coverageMismatches",coverageDifferent},{"probeQuadInvalid",quadInvalid},{"mathGradientTolerance",2e-6},{"mathToleranceIsColorAcceptance",false},
        {"fourParityMaxGradientError",maxGradient},{"probes",std::move(probes)}};
}
static void cpu()
{ const auto helper=impostor_quad_rephase::CPUchecks(); const auto cases=scenarios(); need(helper>0&&cases.size()==19,"guard CPU catalog covers nineteen authored scenarios");
    const auto p=geometry(false),c=geometry(true); const auto a=oracle(p,14.5,14.5),b=oracle(p,15.5,14.5),d=oracle(p,14.5,15.5),e=oracle(p,15.5,15.5);
    need(std::abs((b[0]-a[0])-(e[0]-d[0]))>1e-5,"perspective authored gradient differs between rows"); need(c[0].clip[3]==c[1].clip[3]&&c[1].clip[3]==c[2].clip[3],"constant W authored geometry exact");
    need(texture().validate()==SkyTextureCheck::Ready,"all original synthetic mip bytes valid"); std::cout<<"PASS: quad guards CPU catalog=19 helper="<<helper<<" devices=0 GLContexts=0\n"; }
}

int wmain(int argc,wchar_t** argv)
{
    namespace test=quad_guards; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::need(argc==3&&std::wstring(argv[1])==L"--output","usage: --cpu-only | --output <newdir>");
        raster_replay::Files files(std::filesystem::absolute(argv[2])); test::Native native; impostor_raster_gpu_test::retainedDebug=native.info;
        json::object artifacts; const std::array<std::pair<const char*,std::string>,2> shaders{{{"guards.hlsl",test::shader()},{"quad-helper.hlsl",impostor_quad_rephase::shader()}}};
        for(const auto& item:shaders) { const std::vector<std::uint8_t> raw(item.second.begin(),item.second.end()); files.write(item.first,raw.data(),raw.size()); artifacts[item.first]=material_replay::proof(item.first,raw); }
        for(bool constant:{false,true}) { const auto value=test::geometry(constant); const auto* first=reinterpret_cast<const std::uint8_t*>(value.data()); const std::vector<std::uint8_t> raw(first,first+sizeof(value));
            const std::string name=constant?"constant-vertices.bin":"perspective-vertices.bin"; files.write(name,raw.data(),raw.size()); artifacts[name]=material_replay::proof(name,raw); }
        const auto image=test::texture(); for(unsigned at=0;at<image.mips.size();++at) { const auto name="texture-mip"+std::to_string(at)+".rgba8"; const auto& raw=image.mips[at].bytes; files.write(name,raw.data(),raw.size()); auto p=material_replay::proof(name,raw); p["width"]=image.mips[at].width; p["height"]=image.mips[at].height; artifacts[name]=std::move(p); }
        json::array cases; bool passed=true;
        for(const auto& scenario:test::scenarios()) { const auto baseline=native.render(scenario,0),candidate=native.render(scenario,1); json::object constants;
            for(unsigned mode=0;mode<2;++mode) { auto value=scenario.constants; value.setup[2]=float(mode); const auto* first=reinterpret_cast<const std::uint8_t*>(&value); const std::vector<std::uint8_t> raw(first,first+sizeof(value)); const auto name=scenario.name+(mode?"-candidate.cb":"-baseline.cb"); files.write(name,raw.data(),raw.size()); constants[mode?"candidate":"baseline"]=material_replay::proof(name,raw); }
            cases.push_back(json::object{{"name",scenario.name},{"kind",scenario.kind},{"constantW",scenario.constantW},{"uniformInvalidRequired",scenario.uniformInvalid},{"probeQuadInvalidRequired",scenario.quadInvalid},
                {"constants",std::move(constants)},{"baseline",test::save(files,scenario.name+"-baseline",baseline)},{"candidate",test::save(files,scenario.name+"-candidate",candidate)},
                {"assessment",test::assess(scenario,baseline,candidate,passed)}}); }
        const auto messages=impostor_raster_gpu_test::debugMessages(); const bool technical=passed&&messages.empty();
        json::object report{{"schema","firedodo-impostor-quad-guards-gpu-v1"},{"technicalStatus",technical?"complete":"failed"},{"diagnosticOnly",true},{"parityAccepted",false},{"productionRendererChanged",false},
            {"nativeOnly",true},{"GLContexts",0},{"GLInputs",0},{"viewerActions",0},{"actualPixelShaderDerivatives",true},{"samePSBothModes",true},{"originalSampleUVUnchanged",true},{"invalidFallback","ordinary implicit Sample"},
            {"baselineBehavior","ordinary implicit Sample"},{"candidateBehavior","valid SampleGrad corrected X/original coarse Y; invalid ordinary implicit Sample"},{"width",32},{"height",32},{"cases",std::move(cases)},
            {"artifacts",std::move(artifacts)},{"adapterLuidLow",native.luid.LowPart},{"adapterLuidHigh",native.luid.HighPart},{"unfilteredD3D12Messages",messages},
            {"CBLayout","setup float4(actualExtent.xy,mode,kind); injection float4(helperExtent.xy,helperPixel.xy); rPlane float4(anchorR,dRdx,dRdy,0); uint4(injectedQbits.xy,injectedRbits,0)"},
            {"planeChannels",json::array{"sampled RGBA","selectedDX.xy,originalCoarseDX.zw","originalUV.xy,covered,helperValid","originalCoarseDY.xy,originalAffineR,1"}},
            {"limitations","authored shader guard controls only; independent double rational gradient tolerance is not a color tolerance or actual viewer parity; invalid-pixel fallback RGBA/depth/coverage comparisons are bit exact"}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        test::need(technical,"authored GPU guard expectation or unfiltered API diagnostic failed; report retained");
        impostor_raster_gpu_test::retainedDebug.Reset(); std::cout<<"PASS: native quad guard GPU cases=19 noGLcontexts report="<<files.directory.u8string()<<"/report.json\n"; return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {} impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}
