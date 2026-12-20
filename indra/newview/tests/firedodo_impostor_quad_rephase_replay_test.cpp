// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Geometry-derived quad row diagnostic. Production rendering unchanged.
#define FIREDODO_IMPOSTOR_COARSE_SAMPLING_REPLAY_NO_MAIN 1
#include "firedodo_impostor_coarse_sampling_replay_test.cpp"
#undef FIREDODO_IMPOSTOR_COARSE_SAMPLING_REPLAY_NO_MAIN
#include "firedodo_impostor_quad_rephase_math.h"

namespace quad_rephase_replay
{
namespace material=material_replay;
namespace vertex=vertex_replay;
namespace raster=raster_replay;
namespace helpers=impostor_raster_gpu_test;
namespace source_inputs=coarse_sampling_replay;
namespace json=boost::json;
using namespace firedodo_native;
struct Image { unsigned width=0,height=0; std::array<std::vector<impostor_test::Pixel>,4> colors; std::vector<float> depth; };
static unsigned checks=0;
static void demand(bool value,const std::string& text) { vertex::require(value,text); }
static void status(HRESULT value,const char* text) { vertex::hr(value,text); }
static void check(bool value,const char* text) { ++checks; demand(value,text); }
static void finite(const Image& image)
{
    demand(image.width&&image.height&&image.width<=512&&image.height<=512,"bounded original implicit observer extent");
    const auto pixels=std::size_t(image.width)*image.height;
    for(const auto& plane:image.colors) { demand(plane.size()==pixels,"all original diagnostic pixels retained");
        for(const auto& pixel:plane) for(auto value:pixel) demand(std::isfinite(value),"every diagnostic float finite"); }
    demand(image.depth.size()==pixels,"all actual source depth pixels retained");
    for(auto value:image.depth) demand(std::isfinite(value)&&value>=0&&value<=1,"actual D24 finite range");
}
struct Reads {
    unsigned width=0,height=0; std::array<CloudReadback,4> colors; helpers::DepthRead depth;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const std::array<ID3D12Resource*,4>& resources,ID3D12Resource* sourceDepth,unsigned w,unsigned h)
    {
        width=w; height=h;
        for(unsigned at=0;at<4;++at) { helpers::base::transition(list,resources[at],D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            status(colors[at].create(device,resources[at],w,h),"four-RT diagnostic color readback allocation"); status(colors[at].record(list,resources[at]),"four-RT diagnostic color readback copy"); }
        helpers::base::transition(list,sourceDepth,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE); depth.record(device,list,sourceDepth,w,h);
    }
    Image read() const {
        Image out; out.width=width; out.height=height;
        for(unsigned at=0;at<4;++at) { std::vector<float> words; status(colors[at].copyRgba32f(words),"four-RT retired exact float readback");
            demand(words.size()==std::size_t(width)*height*4,"complete four-RT readback count"); out.colors[at].resize(std::size_t(width)*height); std::memcpy(out.colors[at].data(),words.data(),words.size()*sizeof(float)); }
        out.depth=depth.read(); finite(out); return out;
    }
};

static const char* quadPS=R"(
cbuffer QuadConstants:register(b0) {
    float4 drawData:packoffset(c9); uint4 textureSwizzle:packoffset(c13); float4 diagnostic:packoffset(c59);
};
Texture2D<float4> diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct POut { float4 diffuse:SV_Target0; float4 uvDx:SV_Target1; float4 originalCoarse:SV_Target2; float4 ownerValid:SV_Target3; };
float component(float4 value,uint lane) { if(lane==4)return 0; if(lane==5)return 1; return value[lane]; }
POut ps(VOut input) {
    float2 dx=ddx_coarse(input.uv),dy=ddy_coarse(input.uv);
    float4 implicitTap=diffuseMap.Sample(diffuseSampler,input.uv);
    // D3D PS SV_Position.w is interpolated W, unlike GL FragCoord.w.
    // Recover the candidate primitive's reciprocal W with a precise division.
    precise float reciprocalW=1.0/input.position.w;
    FiredodoQuadRowResult corrected=firedodoQuadBottomRowDX(input.uv,reciprocalW,input.position.xy,diagnostic.yz,dx);
    // Both paths evaluate derivatives before the uniform mode branch and alpha discard.
    float2 selectedDX=diagnostic.w>.5?corrected.dx:dx;
    float valid=diagnostic.w>.5?corrected.valid:1;
    float4 explicitTap=diffuseMap.SampleGrad(diffuseSampler,input.uv,selectedDX,dy);
    float4 tap=diagnostic.w>.5 && corrected.valid<.5?implicitTap:explicitTap;
    float4 color=float4(component(tap,textureSwizzle.x),component(tap,textureSwizzle.y),component(tap,textureSwizzle.z),component(tap,textureSwizzle.w));
    clip(color.a-drawData.z);
    POut output; output.diffuse=float4(color.rgb,0); output.uvDx=float4(input.uv,selectedDX);
    output.originalCoarse=float4(dx,dy); output.ownerValid=float4(diagnostic.x,1,input.normal.z,valid); return output;
}
)";
static std::string shader()
{
    std::string result=quadPS; const auto at=result.find("POut ps(VOut input)"); demand(at!=std::string::npos,"exact diagnostic helper insertion point");
    result.insert(at,std::string(impostor_quad_rephase::shader())+"\n"); return result;
}
static std::string geometry(bool snap)
{
    auto source=nativeImpostorAvatarRasterGeometryShader(); if(snap) return source;
    const std::string call="output.position=firedodoImpostorRasterPosition(output.position,packedViewport);";
    const auto at=source.find(call); demand(at!=std::string::npos&&source.find(call,at+call.size())==std::string::npos,"diagnostic no-snap variant changes one copied GS call only");
    source.replace(at,call.size(),"// Diagnostic only: original native XY retained; late depth conversion remains."); return source;
}
static std::vector<std::uint8_t> constants(const ImpostorVertexWitness& source,unsigned mode)
{
    demand(mode<=1,"only identity0 and geometry-rephase1 diagnostic modes supported");
    auto bytes=vertex::constants(source);
    for(std::size_t at=0;at<source.draws.size();++at) {
        const std::array<float,4> extra{{float(at+1),float(source.extent.width),float(source.extent.height),float(mode)}};
        static_assert((236+4)*sizeof(float)<=AvatarGraphicsPipeline::constantStride,"diagnostic tail stays in original unused CB allocation padding");
        std::memcpy(bytes.data()+at*AvatarGraphicsPipeline::constantStride+236*sizeof(float),extra.data(),sizeof(extra));
    }
    return bytes;
}
static Image runNative(raster::NativeRaster& native,const ImpostorVertexWitness& witness,const AvatarSnapshot& source,unsigned mode)
{
    const auto data=constants(witness,mode);
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
    AvatarGraphicsPipeline signature; status(signature.create(native.device.Get(),config,source,nullptr,DXGI_FORMAT_D24_UNORM_S8_UINT),"diagnostic reuses actual production source root signature");
    const auto vs=vertex::compile(nativeAvatarShader(),"vs","vs_5_0"),gs=vertex::compile(geometry(true),"gs","gs_5_0"),ps=vertex::compile(shader(),"ps","ps_5_0");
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

static json::object save(raster::Files& files,const std::string& stem,const Image& image)
{
    finite(image); json::array planes;
    const std::array<const char*,5> names{{"diffuse","uv-dx","original-coarse","owner-valid","depth"}};
    const std::array<const char*,5> channels{{"selected sample RGB,alpha0; original RT0 blend and masks","u,v,selectedDXu,selectedDXv",
        "originalCoarseDXu,originalCoarseDXv,originalCoarseDYTopu,originalCoarseDYTopv","drawIndexPlusOne,covered,normalZ,valid0or1","actualD24Readback"}};
    for(unsigned at=0;at<5;++at) { const auto* first=at<4?reinterpret_cast<const std::uint8_t*>(image.colors[at].data()):reinterpret_cast<const std::uint8_t*>(image.depth.data());
        const auto count=image.depth.size()*sizeof(float)*(at<4?4:1); const std::vector<std::uint8_t> bytes(first,first+count); const auto name=stem+"-"+names[at]+".f32";
        files.write(name,bytes.data(),bytes.size()); auto proof=material::proof(name,bytes); proof["components"]=at<4?4:1; proof["meaning"]=names[at]; proof["channels"]=channels[at]; planes.push_back(std::move(proof)); }
    return {{"width",image.width},{"height",image.height},{"rows","top-first"},{"scalar","IEEE754-binary32-little-endian"},{"allPixelsSaved",true},
        {"colorStorage","four RGBA32F diagnostic MRTs"},{"depthStorage","actual D24 readback without requantization"},{"planes",std::move(planes)}};
}
static json::object compare(const Image& a,const Image& b)
{
    finite(a); finite(b); demand(a.width==b.width&&a.height==b.height,"all original implicit observer dimensions retained");
    std::array<std::uint64_t,16> different{}; std::array<double,16> maximum{}; std::uint64_t rgb=0,rgbBits=0,coverage=0,owners=0,depth=0; double depthMaximum=0,rgbMaximum=0;
    for(std::size_t at=0;at<a.depth.size();++at) { float rgbError=0; bool rgbDifferent=false;
        for(unsigned plane=0;plane<4;++plane) for(unsigned lane=0;lane<4;++lane) { const auto x=a.colors[plane][at][lane],y=b.colors[plane][at][lane]; const auto error=std::abs(x-y); const auto channel=plane*4+lane;
            different[channel]+=vertex::bits(x)!=vertex::bits(y); maximum[channel]=std::max(maximum[channel],double(error));
            if(plane==0&&lane<3) { rgbError=std::max(rgbError,error); rgbDifferent|=vertex::bits(x)!=vertex::bits(y); } }
        rgb+=rgbError>=.0041f; rgbBits+=rgbDifferent; rgbMaximum=std::max(rgbMaximum,double(rgbError)); coverage+=(a.colors[3][at][1]!=0)!=(b.colors[3][at][1]!=0);
        owners+=vertex::bits(a.colors[3][at][0])!=vertex::bits(b.colors[3][at][0]); const auto error=std::abs(a.depth[at]-b.depth[at]); depth+=error>2.f/16777215.f; depthMaximum=std::max(depthMaximum,double(error)); }
    json::array bitCounts,errors; for(unsigned at=0;at<16;++at) { bitCounts.push_back(different[at]); errors.push_back(maximum[at]); }
    return {{"pixels",a.depth.size()},{"allPixelsCompared",true},{"observationOnly",true},{"floatAcceptanceThreshold",nullptr},{"bitDifferentPixels",std::move(bitCounts)},{"maxAbs",std::move(errors)},
        {"rgbMismatchPixels",rgb},{"rgbBitDifferentPixels",rgbBits},{"rgbMaxAbs",rgbMaximum},{"rgbOriginalBound",.0041f},{"rgbMismatchOperator",">="},
        {"coverageMismatches",coverage},{"coverageFrom","owner-valid.y!=0"},{"drawOwnerMismatches",owners},{"depthMismatchPixels",depth},{"depthMaxSteps",depthMaximum*16777215.},{"depthBound",2.f/16777215.f},{"depthMismatchOperator",">"}};
}
static json::object baselineCompare(const material::Image& baseline,const Image& observed)
{
    material::finite(baseline); finite(observed); demand(baseline.width==observed.width&&baseline.height==observed.height,"fresh baseline and observer retain original extent");
    std::uint64_t mismatch=0,different=0,depth=0,coverage=0; double maximum=0,depthMaximum=0;
    for(std::size_t at=0;at<baseline.depth.size();++at) { float error=0; bool bits=false;
        for(unsigned lane=0;lane<3;++lane) { error=std::max(error,std::abs(baseline.colors[0][at][lane]-observed.colors[0][at][lane])); bits|=vertex::bits(baseline.colors[0][at][lane])!=vertex::bits(observed.colors[0][at][lane]); }
        mismatch+=error>=.0041f; different+=bits; maximum=std::max(maximum,double(error)); coverage+=(baseline.colors[2][at][3]!=0)!=(observed.colors[3][at][1]!=0);
        const auto delta=std::abs(baseline.depth[at]-observed.depth[at]); depth+=delta>2.f/16777215.f; depthMaximum=std::max(depthMaximum,double(delta)); }
    return {{"pixels",baseline.depth.size()},{"allPixelsCompared",true},{"observationOnly",true},{"rgbMismatchPixels",mismatch},{"rgbBitDifferentPixels",different},{"rgbMaxAbs",maximum},
        {"rgbOriginalBound",.0041f},{"rgbMismatchOperator",">="},{"coverageMismatches",coverage},{"coverageFrom","baseline normal.a!=0 versus observer owner-valid.y!=0"},
        {"depthMismatchPixels",depth},{"depthMaxSteps",depthMaximum*16777215.},{"depthBound",2.f/16777215.f},{"depthMismatchOperator",">"},{"compilerContextEquivalent",false}};
}
template<class T> static json::object pixel(const T& image,unsigned x,unsigned y)
{
    demand(x<image.width&&y<image.height,"original probe pixel in bounds"); const auto at=std::size_t(y)*image.width+x; json::array planes,words;
    for(const auto& plane:image.colors) { json::array values,bits; for(auto value:plane[at]) { values.push_back(value); bits.push_back(vertex::bits(value)); } planes.push_back(std::move(values)); words.push_back(std::move(bits)); }
    return {{"planes",std::move(planes)},{"bits",std::move(words)},{"depth",image.depth[at]},{"depthBits",vertex::bits(image.depth[at])}};
}
static json::array states(const ImpostorVertexWitness& witness)
{
    json::array out;
    for(std::size_t at=0;at<witness.states.size();++at) { const auto& state=witness.states[at]; const auto& blend=state.blends[0]; json::array constant,swizzle;
        for(auto value:state.blendConstant) constant.push_back(value); for(auto value:state.textureSwizzle) swizzle.push_back(value);
        out.push_back(json::object{{"drawIndex",at},{"depthTest",state.depthTest},{"depthWrite",state.depthWrite},{"depthFunction",state.depthFunction},{"rt0WriteMask",state.colorWriteMasks[0]},
            {"rt0Blend",json::object{{"enabled",blend.enabled},{"srcRGB",blend.sourceRgb},{"dstRGB",blend.destinationRgb},{"srcAlpha",blend.sourceAlpha},{"dstAlpha",blend.destinationAlpha},{"equationRGB",blend.equationRgb},{"equationAlpha",blend.equationAlpha}}},
            {"blendConstant",std::move(constant)},{"alphaCutoff",state.minimumAlpha},{"textureSwizzle",std::move(swizzle)}}); }
    return out;
}

static json::object modeValidation(const Image& image,unsigned mode)
{
    demand(mode<=1,"bounded mode validation"); finite(image);
    std::uint64_t covered=0,valid=0,invalid=0,fallbackMismatch=0;
    for(std::size_t at=0;at<image.depth.size();++at) {
        if(image.colors[3][at][1]==0) continue; ++covered;
        demand(image.colors[3][at][1]==1&&(image.colors[3][at][3]==0||image.colors[3][at][3]==1),"covered and valid flags are exact boolean float values");
        const bool accepted=image.colors[3][at][3]!=0; valid+=accepted; invalid+=!accepted;
        if(mode==0||!accepted) fallbackMismatch+=std::memcmp(image.colors[1][at].data()+2,image.colors[2][at].data(),2*sizeof(float))!=0;
    }
    return {{"coveredPixels",covered},{"validPixels",valid},{"invalidPixels",invalid},{"selectedDXFallbackMismatches",fallbackMismatch}};
}
static void cpu()
{
    const auto helperChecks=impostor_quad_rephase::CPUchecks(); check(helperChecks>0,"geometry-derived helper executes private CPU reference controls");
    const auto fixture=material::fixture(); const auto original=vertex::constants(fixture.vertex),identity=constants(fixture.vertex,0),rephase=constants(fixture.vertex,1);
    check(original.size()==identity.size()&&identity.size()==rephase.size(),"both modes retain original constant buffer allocation");
    check(geometry(true)==nativeImpostorAvatarRasterGeometryShader(),"actual separate source GS remains byte-identical");
    for(std::size_t at=0;at<fixture.vertex.draws.size();++at) {
        const auto offset=at*AvatarGraphicsPipeline::constantStride;
        check(std::memcmp(original.data()+offset,identity.data()+offset,236*sizeof(float))==0&&std::memcmp(original.data()+offset,rephase.data()+offset,236*sizeof(float))==0,"all236original shader words preserved in both diagnostic modes");
        std::array<float,4> a{},b{}; std::memcpy(a.data(),identity.data()+offset+236*sizeof(float),sizeof(a)); std::memcpy(b.data(),rephase.data()+offset+236*sizeof(float),sizeof(b));
        check(a[0]==float(at+1)&&a[1]==512&&a[2]==512&&a[3]==0&&b[3]==1&&std::memcmp(a.data(),b.data(),3*sizeof(float))==0,"CB padding names original viewport, draw owner and exact mode0/1 only");
        check(std::memcmp(identity.data()+offset+240*sizeof(float),rephase.data()+offset+240*sizeof(float),AvatarGraphicsPipeline::constantStride-240*sizeof(float))==0,"remaining unused constant tail stays identical");
    }
    bool rejected=false; try { (void)constants(fixture.vertex,2); } catch(const std::exception&) { rejected=true; } check(rejected,"unknown diagnostic mode rejected before GPU allocation");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
    check(config.valid()&&config.targets()==4,"four independent float observer targets without production changes");
    Image a; a.width=a.height=2; a.depth.resize(4,1); for(auto& plane:a.colors) plane.resize(4); a.colors[3][0]={{1,1,.25f,1}};
    a.colors[1][0]={{.25f,.5f,.0125f,-.03125f}}; a.colors[2][0]={{.0125f,-.03125f,.01f,-.02f}};
    const auto good=modeValidation(a,0); check(raster::integer(good.at("coveredPixels"))==1&&raster::integer(good.at("validPixels"))==1&&raster::integer(good.at("selectedDXFallbackMismatches"))==0,"identity control preserves exact original coarse X");
    auto b=a; b.colors[3][0][3]=0; check(raster::integer(modeValidation(b,1).at("invalidPixels"))==1,"invalid rephase status explicitly retained");
    b.colors[1][0][2]=std::nextafter(b.colors[1][0][2],1.f); check(raster::integer(modeValidation(b,1).at("selectedDXFallbackMismatches"))==1,"one-bit invalid fallback X mutation detected");
    b=a; b.colors[0][0][0]=.0041f; b.depth[0]=1-3.f/16777215.f; const auto measured=compare(a,b);
    check(raster::integer(measured.at("rgbMismatchPixels"))==1&&raster::integer(measured.at("depthMismatchPixels"))==1,"original>=RGBand>D24bounds unchanged");
    material::Image baseline; baseline.width=baseline.height=2; baseline.depth=a.depth; for(auto& plane:baseline.colors) plane.resize(4); baseline.colors[2][0][3]=.34f;
    check(raster::integer(baselineCompare(baseline,a).at("coverageMismatches"))==0,"baseline coverage from original normal alpha matches observer owner flag");
    const auto ps=shader(); check(ps.find(std::string(impostor_quad_rephase::shader()))!=std::string::npos&&ps.find("input.position.w")!=std::string::npos,"PS embeds owned reciprocal-W helper without saved GL geometry inputs");
    std::cout<<"PASS: quad rephase CPU="<<checks<<" helper="<<helperChecks<<" devices=0 GLContexts=0\n";
}
}

#ifndef FIREDODO_IMPOSTOR_QUAD_REPHASE_REPLAY_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    namespace test=quad_rephase_replay; namespace json=boost::json;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { test::cpu(); return 0; }
        test::demand(argc==9&&std::wstring(argv[1])==L"--vertex"&&std::wstring(argv[3])==L"--material"&&std::wstring(argv[5])==L"--implicit-report"&&std::wstring(argv[7])==L"--output",
            "usage: --cpu-only | --vertex <bin> --material <bin> --implicit-report <completed-report> --output <newdir>");
        const auto vertexPath=std::filesystem::absolute(argv[2]),materialPath=std::filesystem::absolute(argv[4]),implicitPath=std::filesystem::absolute(argv[6]),output=std::filesystem::absolute(argv[8]);
        const auto vertexBytes=vertex_replay::read(vertexPath,firedodo_native::ImpostorVertexWitness::maxFileBytes),materialBytes=vertex_replay::read(materialPath,static_cast<std::size_t>(firedodo_native::ImpostorMaterialWitness::maxFileBytes));
        firedodo_native::ImpostorVertexWitness witness; firedodo_native::ImpostorMaterialWitness captured; std::string diagnostic;
        test::demand(firedodo_native::decodeImpostorVertexWitness(vertexBytes,witness,&diagnostic)&&vertex_replay::validInput(witness,diagnostic),"original owned vertex source: "+diagnostic);
        test::demand(witness.formatVersion==2&&witness.nativeRasterPolicy==1&&witness.extent.width==512&&witness.extent.height==512,"actual owned source v2 raster policy1 original512-square viewport");
        test::demand(firedodo_native::decodeImpostorMaterialWitness(materialBytes,vertexBytes,captured,&diagnostic),"original bound material source: "+diagnostic);
        firedodo_native::AvatarSnapshot source; test::demand(firedodo_native::rehydrateImpostorMaterialAvatar(captured,witness,source,&diagnostic),"original source geometry, draw order and materials: "+diagnostic);
        const auto input=coarse_sampling_replay::inputs(implicitPath,vertexBytes,materialBytes,witness); const auto x=input.x,y=input.y;
        raster_replay::Files files(output); vertex_replay::GLContext context; vertex_replay::GLReplay identity;
        const auto callback=vertex_replay::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback"); callback(impostor_raster_gpu_test::observeGL,nullptr); glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        impostor_test::Oracle stock; material_replay::GLMaterial canonical(stock); raster_replay::NativeRaster native(identity.luid); test::status(native.info->SetMessageCountLimit(100000),"retain every native diagnostic message"); impostor_raster_gpu_test::retainedDebug=native.info;
        const auto glBaseline=canonical.run(witness,captured,true),nativeBaseline=material_replay::runNative(native,witness,source,true);
        const auto identityImage=test::runNative(native,witness,source,0),rephaseImage=test::runNative(native,witness,source,1);
        json::object constantInputs;
        for(unsigned mode=0;mode<2;++mode) { const auto bytes=test::constants(witness,mode); const auto name=mode==0?"identity-constants.bin":"rephase-constants.bin";
            files.write(name,bytes.data(),bytes.size()); constantInputs[mode==0?"identity":"rephase"]=material_replay::proof(name,bytes); }
        const auto identityValidation=test::modeValidation(identityImage,0),rephaseValidation=test::modeValidation(rephaseImage,1);
        const bool modes=raster_replay::integer(identityValidation.at("coveredPixels"))==raster_replay::integer(identityValidation.at("validPixels"))&&raster_replay::integer(identityValidation.at("selectedDXFallbackMismatches"))==0&&raster_replay::integer(rephaseValidation.at("selectedDXFallbackMismatches"))==0;
        const auto messages=impostor_raster_gpu_test::debugMessages(); json::array glErrors;
        for(unsigned at=0;at<64;++at) { const auto error=glGetError(); if(error==GL_NO_ERROR) break; glErrors.push_back(error); if(at==63) impostor_raster_gpu_test::glRetentionFailure=true; }
        const bool technical=modes&&messages.empty()&&impostor_raster_gpu_test::glCorrectnessIssues==0&&!impostor_raster_gpu_test::glRetentionFailure&&glErrors.empty();
        json::object shaders; const std::array<std::pair<const char*,std::string>,4> shaderSources{{{"canonical-avatar.hlsl",firedodo_native::nativeAvatarShader()},
            {"production-source-gs.hlsl",firedodo_native::nativeImpostorAvatarRasterGeometryShader()},{"quad-rephase-ps.hlsl",test::shader()},{"quad-rephase-helper.hlsl",impostor_quad_rephase::shader()}}};
        for(const auto& item:shaderSources) { const std::vector<std::uint8_t> bytes(item.second.begin(),item.second.end()); files.write(item.first,bytes.data(),bytes.size()); shaders[item.first]=material_replay::proof(item.first,bytes); }
        json::object stockFiles; for(const auto* name:{"class1/avatar/avatarSkinV.glsl","class1/deferred/avatarV.glsl","class1/deferred/diffuseNoColorV.glsl",
            "class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/deferred/avatarF.glsl","class1/deferred/diffuseAlphaMaskNoColorF.glsl"}) {
            const auto bytes=vertex_replay::read(std::filesystem::path("indra/newview/app_settings/shaders")/name,1024u*1024u); stockFiles[name]=material_replay::proof(name,bytes); }
        const auto identityRephase=test::compare(identityImage,rephaseImage);
        const auto glIdentity=test::baselineCompare(glBaseline,identityImage),glRephase=test::baselineCompare(glBaseline,rephaseImage),nativeIdentity=test::baselineCompare(nativeBaseline,identityImage),nativeRephase=test::baselineCompare(nativeBaseline,rephaseImage);
        bool knownState=true; json::array observations; for(const auto& item:captured.observations) { knownState&=item.dither!=0&&item.framebufferSrgb!=0; observations.push_back(json::object{{"dither",item.dither},{"framebufferSrgb",item.framebufferSrgb}}); }
        json::object report{{"schema","firedodo-impostor-quad-rephase-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"noProductionAcceptance",true},{"technicalStatus",technical?"complete":"failed"},
            {"identity",input.report.at("identity")},{"snapshotIdentity",input.report.at("snapshotIdentity")},{"sourceFrame",witness.snapshotIdentity.frame},{"width",512},{"height",512},{"draws",source.draws().size()},{"vertices",source.vertices().size()},{"indices",source.indices().size()},
            {"inputVertex",material_replay::proof(vertexPath,vertexBytes)},{"inputMaterial",material_replay::proof(materialPath,materialBytes)},{"inputImplicitReport",material_replay::proof(implicitPath,input.reportBytes)},{"inputUVReport",material_replay::proof(input.uvPath,input.uvBytes)},{"implicitArtifactInputs",input.artifacts},
            {"materialProvenance",material_replay::textureProofs(captured)},{"sourceDrawStates",test::states(witness)},{"observedDrawStates",std::move(observations)},{"observedGLDitherSrgbKnownForEveryDraw",knownState},
            {"shaderArtifacts",std::move(shaders)},{"stockGLShaderFiles",std::move(stockFiles)},{"nativeCanonicalVSUnchanged",true},{"nativeSnapActualProductionGS",true},{"nativeRasterPolicy",witness.nativeRasterPolicy},{"nativeRasterViewport",witness.nativeRasterViewport},
            {"baselineComparison",material_replay::compare(glBaseline,nativeBaseline)},{"identityVsRephase",identityRephase},
            {"baselineControls",json::object{{"glVsIdentity",glIdentity},{"glVsRephase",glRephase},{"nativeVsIdentity",nativeIdentity},{"nativeVsRephase",nativeRephase}}},
            {"modeValidation",json::object{{"identity",identityValidation},{"rephase",rephaseValidation}}},
            {"modeConstants",json::object{{"identity",0},{"rephase",1},{"drawConstantWord",239},{"originalConstantWordsPreserved",236},{"diagnosticExtent",json::array{512,512}},{"ownerPlusOnePerDraw",true}}},
            {"constantInputs",std::move(constantInputs)},{"constantStride",firedodo_native::AvatarGraphicsPipeline::constantStride},{"constantInputsGPUReadback",false},
            {"knownPixel",json::object{{"x",x},{"y",y},{"rows","top-first"},{"identity",test::pixel(identityImage,x,y)},{"rephase",test::pixel(rephaseImage,x,y)},{"glBaseline",test::pixel(glBaseline,x,y)},{"nativeBaseline",test::pixel(nativeBaseline,x,y)}}},
            {"images",json::object{{"identity",test::save(files,"identity",identityImage)},{"rephase",test::save(files,"rephase",rephaseImage)}}},
            {"baselines",json::object{{"gl",material_replay::save(files,"gl-baseline",glBaseline)},{"native",material_replay::save(files,"native-baseline",nativeBaseline)}}},
            {"freshCanonicalBaselineBothAPIs",true},{"rt0OriginalBlendAndMasks",true},{"rt0CanonicalAlphaZero",true},{"diagnosticRT1To3BlendDisabled",true},{"diagnosticRT1To3WriteAll",true},{"normalVaryingKeptLive",true},{"samePSBothModes",true},
            {"originalTextureMipBytes",true},{"originalGeometryInputs",true},{"geometryDerivedReciprocalW",true},{"reciprocalWSource","precise 1.0 / native PS SV_Position.w (interpolated W)"},{"allDerivativesBeforeModeAndDiscard",true},{"priorReportUsedOnlyForProvenanceAndProbe",true},
            {"observedUVAsDiagnosticConstants",false},{"observedCoarseAsDiagnosticConstants",false},{"GLSceneColorDepthInputs",0},{"renderedImageInputs",0},{"productionRendererChanged",false},{"originalViewerCompilerContext",false},
            {"primitiveIdentityMeasured",false},{"hardwareMipWeightMeasured",false},{"causalParityAccepted",false},{"fullSourceParityStatus","not-accepted-diagnostic-quad-row-only"},{"fullSceneParityStatus","not-measured"},
            {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",identity.luid.LowPart},{"adapterLuidHigh",identity.luid.HighPart},{"GLRenderer",identity.renderer},
            {"identityBehavior","SampleGrad original coarse DX and DY"},{"rephaseBehavior","valid1 SampleGrad geometry-derived DX with original coarse DY; valid0 original implicit Sample"},{"invalidFallback","original implicit Sample"},
            {"derivativeOrientation","native top-first raster; geometry helper transports X to lower logical quad row; original coarse Y and authored UV unchanged"},
            {"ownerLimitation","original alpha discard and geometric depth winner; diagnostic MRT ownership does not reconstruct blended contributors or prove common primitive identity"},
            {"limitations","private geometry-derived row transport is tested only by diagnostic raw pixels; added shader liveness can affect compiler decisions; all original RGB/depth residuals remain observations without production or causal parity acceptance"},
            {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",impostor_raster_gpu_test::glMessages()},{"GLGetErrors",glErrors},{"GLCorrectnessIssues",impostor_raster_gpu_test::glCorrectnessIssues},{"GLDriverPerformanceObservations",impostor_raster_gpu_test::glDriverPerformance},{"GLNotifications",impostor_raster_gpu_test::glOtherNotifications},{"GLRetentionFailure",impostor_raster_gpu_test::glRetentionFailure}};
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"MEASURE GLvsidentity="<<json::serialize(glIdentity)<<"\nMEASURE GLvsrephase="<<json::serialize(glRephase)<<"\nMEASURE identityVsRephase="<<json::serialize(identityRephase)<<'\n';
        test::demand(technical,"mode invariants and zero API correctness diagnostics required; original all-pixel numeric residuals retained");
        std::cout<<"PASS: private quad rephase complete; no production acceptance; report="<<output.u8string()<<"/report.json\n"; impostor_raster_gpu_test::retainedDebug.Reset(); return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; try { if(impostor_raster_gpu_test::retainedDebug) (void)impostor_raster_gpu_test::debugMessages(); } catch(...) {}
        impostor_raster_gpu_test::retainedDebug.Reset(); return 1; }
}
#endif // FIREDODO_IMPOSTOR_QUAD_REPHASE_REPLAY_NO_MAIN
