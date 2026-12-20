// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private, hidden-window-free shader ABI/raster control. Synthetic geometry and
// normal maps, NOT the live frame-17224 water color/optics admission test.
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_native_water_resources.h"
#include "../firedodo_native_water_term_targets.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_water_reference_buffer.h"
#include "../firedodo_native_water_vertex_output.h"
#include <iostream>
#include <cstdlib>
#include <algorithm>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")

namespace {
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned width=321,height=197,triangles=6;
using Image=std::array<std::vector<float>,9>; // Eight actual MRTs and depth.
void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
Com<ID3DBlob> compile(const std::string& source,const char* entry,const char* profile) {
    const D3D_SHADER_MACRO defines[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
        {"WATER_WAVE_INTERPOLATION","1"},{nullptr,nullptr}};
    Com<ID3DBlob> shader,error;
    const HRESULT hr=D3DCompile(source.data(),source.size(),"private-water-raster-stage",
        defines,nullptr,entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&shader,&error);
    if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"compile unmodified water VS/PS or independent GS"); return shader;
}
struct Pipelines {
    Com<ID3DBlob> vertex,pixel;
    std::array<Com<ID3DBlob>,4> geometry;
    Com<ID3D12RootSignature> root;
    std::array<Com<ID3D12PipelineState>,5> state;
    Com<ID3D12PipelineState> gateFeedback;
    WaterPrimitiveStages retainedStages;
    Pipelines(ID3D12Device* device) {
        const std::string source=nativeWaterShader();
        vertex=compile(source,"vs","vs_5_0"); pixel=compile(source,"ps","ps_5_0");
        const auto start=source.find("struct VSOut {"); const auto end=source.find("VSOut vs(",start);
        require(start!=std::string::npos && end!=std::string::npos,"actual water VSOut declaration found");
        const auto input=source.substr(start,end-start);
        std::string output=input; output.replace(output.find("VSOut"),5,"GSOut");
        const auto close=output.rfind('}'); require(close!=std::string::npos,"actual water output declaration complete");
        output.insert(close,"uint primitive:SV_PrimitiveID; nointerpolation float gate:TEXCOORD9; nointerpolation float owner:TEXCOORD10;\n");
        // Separate source; the actual VS and PS blobs above are shared by ALL
        // PSOs. Only SV_Position can change. Explicit system primitive ID must
        // reach the actual PS after clipping, including in multi-primitive draws.
        const std::string gs=input+output+R"(
GSOut exportVertex(VSOut value,uint primitive,bool admitted) {
    GSOut result; result.position=value.position; result.normal=value.normal;
    result.bigWave=value.bigWave; result.littleWave=value.littleWave;
    result.viewPosition=value.viewPosition; result.worldView=value.worldView;
    result.tangent=value.tangent; result.reference=value.reference;
    result.varyingLight=value.varyingLight;
    result.waveLinear0=value.waveLinear0; result.waveLinear1=value.waveLinear1;
    result.primitive=primitive; result.gate=admitted?1:0; result.owner=float(primitive+1); return result;
}
bool inside(float4 p) {
    return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;
}
float4 compensate(float4 p) {
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*float2(160.5,98.5);
    precise float2 window=product+float2(160.5,98.5);
    precise float2 snapped=round(window*256)/256;
    precise float2 recovered=snapped/float2(160.5,98.5)-1;
    p.xy=recovered*p.w; return p;
}
[maxvertexcount(3)] void passThrough(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    for(uint v=0;v<3;++v) stream.Append(exportVertex(values[v],primitive,false)); stream.RestartStrip();
}
[maxvertexcount(3)] void gated(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=compensate(value.position);
        stream.Append(exportVertex(value,primitive,admitted)); } stream.RestartStrip();
}
[maxvertexcount(3)] void forced(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    for(uint v=0;v<3;++v) { VSOut value=values[v]; value.position=compensate(value.position);
        stream.Append(exportVertex(value,primitive,true)); } stream.RestartStrip();
}
[maxvertexcount(3)] void wrongOwner(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    for(uint v=0;v<3;++v) stream.Append(exportVertex(values[v],0,false)); stream.RestartStrip();
}
)";
        const char* entries[]={"passThrough","gated","forced","wrongOwner"};
        for(unsigned s=0;s<4;++s) geometry[s]=compile(gs,entries[s],"gs_5_0");
        D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,13,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,7,0,0,0}};
        D3D12_ROOT_PARAMETER roots[5]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[0].Descriptor={0,0};
        for(unsigned r=1;r<=2;++r) { roots[r].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[r].DescriptorTable={1,&ranges[r-1]}; roots[r].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL; }
        roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[3].Descriptor={1,0};
        roots[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; roots[4].Constants={2,0,2};
        roots[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC desc={5,roots,0,nullptr,static_cast<D3D12_ROOT_SIGNATURE_FLAGS>(
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT)};
        Com<ID3DBlob> serialized,error;
        require(SUCCEEDED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&root))),"private actual-water root signature");
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(unsigned s=0;s<5;++s) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
            pd.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
            pd.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            if(s) pd.GS={geometry[s-1]->GetBufferPointer(),geometry[s-1]->GetBufferSize()};
            pd.InputLayout={layout,3}; pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
            pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=8;
            for(unsigned p=0;p<8;++p) { pd.RTVFormats[p]=DXGI_FORMAT_R32G32B32A32_FLOAT;
                pd.BlendState.RenderTarget[p].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; }
            pd.DSVFormat=DXGI_FORMAT_D32_FLOAT; pd.DepthStencilState.DepthEnable=TRUE;
            pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
            pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&state[s]))),
                "private raster PSOs retain identical actual VS/PS bytecode");
            if(s==0) {
                std::string diagnostics;
                require(SUCCEEDED(retainedStages.create(device,serialized.Get(),pd,source,&diagnostics)),
                    "renderer companion clones retained VS/PS and actual raster state");
                auto* retainedRoot=retainedStages.root();
                require(SUCCEEDED(retainedStages.create(device,serialized.Get(),pd,source)) &&
                    retainedStages.root()==retainedRoot && !retainedStages.pipeline(WaterPrimitiveStage::None) &&
                    !retainedStages.pipeline(static_cast<WaterPrimitiveStage>(99)),"companion cache and invalid selectors");
            }
            if(s==2) {
                // Private telemetry only; NativeWaterVertexOutput is reused as
                // bounded storage/count validation, not as its usual UV schema.
                const D3D12_SO_DECLARATION_ENTRY feedbackEntries[]={
                    {0,"SV_Position",0,0,4,0},{0,"TEXCOORD",5,0,3,0},{0,"TEXCOORD",0,0,2,0},
                    {0,"TEXCOORD",1,0,2,0},{0,"TEXCOORD",9,0,1,0},{0,"TEXCOORD",10,0,1,0}};
                const UINT stride=13*sizeof(float);
                pd.PS={}; pd.StreamOutput={feedbackEntries,6,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};
                pd.NumRenderTargets=0; for(auto& format:pd.RTVFormats) format=DXGI_FORMAT_UNKNOWN;
                pd.DSVFormat=DXGI_FORMAT_UNKNOWN; pd.DepthStencilState={};
                require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&gateFeedback))),
                    "actual VS plus retained gate GS telemetry companion");
            }
        }
    }
};
constexpr std::array<std::array<std::array<float,3>,3>,triangles> positions{{
    {{{-.8f,-.7f,.4f},{-.15f,-.7f,.4f},{-.4f,-.1f,.4f}}},
    {{{-1.5f,.1f,.4f},{-.4f,.1f,.4f},{-.65f,.8f,.4f}}},
    {{{.1f,-.7f,.3f},{.9f,-.7f,.3f},{.55f,-.1f,.3f}}},
    {{{.7f,.1f,.5f},{1.5f,.1f,.5f},{.9f,.8f,.5f}}},
    {{{-.2f,-.2f,-.4f},{.4f,-.2f,.4f},{.1f,.45f,.4f}}},
    {{{-.35f,.35f,1.6f},{.45f,.35f,.65f},{.1f,.95f,.65f}}}
}};
constexpr std::array<bool,triangles> admitted{{true,false,true,false,false,false}};
WaterDrawMatrices syntheticMatrices() {
    WaterDrawMatrices matrices;
    for(unsigned d=0;d<4;++d) matrices.modelViewProjection[d*5]=matrices.modelView[d*5]=1;
    for(unsigned d=0;d<3;++d) matrices.normalTransform[d*5]=1;
    matrices.modelViewProjection[12]=.125f; matrices.modelViewProjection[13]=.0625f;
    return matrices;
}
WaterReferenceDrawConstants syntheticConstants(const WaterSnapshot& source) {
    const auto baseline=waterDrawConstants(syntheticMatrices(),source.parameters(),width,height,0);
    WaterReferenceDrawConstants packet{}; std::copy(baseline.begin(),baseline.end(),packet.begin()); return packet;
}
struct Fixture {
    WaterSnapshot snapshot;
    std::array<unsigned,triangles> order{};
    Fixture(unsigned permutation) {
        std::array<WaterVertex,triangles*3> vertices{};
        std::array<std::uint32_t,triangles*3> indices{};
        for(unsigned t=0;t<triangles;++t) {
            order[t]=permutation?triangles-1-t:t;
            for(unsigned v=0;v<3;++v) {
                vertices[t*3+v].position=positions[t][v]; vertices[t*3+v].normal={0,0,1};
                vertices[t*3+v].uv={float(v)*.5f,float(t)*.125f};
                indices[t*3+v]=order[t]*3+(v+permutation)%3;
            }
        }
        std::array<SkyTextureSnapshot,2> textures{};
        for(unsigned t=0;t<2;++t) {
            auto& texture=textures[t]; texture.resource=801+t; texture.role=SkyTextureRole::Environment;
            texture.format=SkyTextureFormat::LinearRGBA8; texture.u=texture.v=SkyTextureWrap::Repeat;
            texture.filter=SkyTextureFilter::Linear;
            texture.mips={{2,2,{255,128,255,255,64,192,255,255,192,64,255,255,128,255,255,255}}};
            if(t) std::reverse(texture.mips[0].bytes.begin(),texture.mips[0].bytes.end());
            texture.revision=skyTextureContentRevision(texture);
        }
        WaterDrawSource draw; draw.resource=811; draw.revision=821; draw.vertices=vertices.data();
        draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
        WaterParameters params; params.blendFactor=.35f; params.phaseTime=17;
        params.waveDirection1={.7f,.3f}; params.waveDirection2={.2f,.8f}; params.normalScale={2,2,2};
        require(snapshot.capture({823,827,829,839},&draw,1,textures.data(),2,params)==WaterCheck::Ready,
            "synthetic actual-water indexed and normal-map fixture");
    }
};
Image render(ID3D12Device* device,ID3D12CommandQueue* queue,const Pipelines& pipelines,
    const Fixture& fixture,unsigned stage,bool splitControl,const WaterReferenceDrawConstants* privateConstants=nullptr,
    ID3D12PipelineState* overridePipeline=nullptr,ID3D12RootSignature* overrideRoot=nullptr,
    const float* overrideExtent=nullptr) {
    WaterResourceSet resources; require(SUCCEEDED(resources.create(device,fixture.snapshot)),"actual water resources");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    TerrainTargetSet main; WaterTermTargets terms; bool fresh=false;
    require(SUCCEEDED(main.prepare(device,config,width,height)) &&
        SUCCEEDED(terms.prepare(device,main,width,height,fresh)) && fresh,"private nine-plane targets");
    // Synthetic inputMode=0 is deliberately not a production optics packet.
    WaterReferenceBuffer constants;
    require(SUCCEEDED(constants.update(device,{privateConstants?*privateConstants:syntheticConstants(fixture.snapshot)})),"synthetic water constants");
    const auto retainedStage=stage==5?WaterPrimitiveStage::PassThrough:WaterPrimitiveStage::ViewportGate;
    auto* pipeline=stage<5?pipelines.state[stage].Get():pipelines.retainedStages.pipeline(retainedStage);
    if(overridePipeline) pipeline=overridePipeline;
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue)) &&
        SUCCEEDED(commands.begin(pipeline)),"private recording");
    auto* list=commands.list(); list->SetGraphicsRootSignature(stage<5?pipelines.root.Get():pipelines.retainedStages.root());
    if(overrideRoot) list->SetGraphicsRootSignature(overrideRoot);
    if(overrideExtent) list->SetGraphicsRoot32BitConstants(5,2,overrideExtent,0);
    if(stage>=5) {
        const float extent[]={float(width),float(height)};
        list->SetGraphicsRoot32BitConstants(WaterPrimitiveStages::viewportRoot,2,extent,0);
    }
    require(resources.recordUploads(list),"actual normal uploads and indexed bindings");
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
    list->SetGraphicsRootConstantBufferView(0,constants.address(0));
    list->SetGraphicsRootDescriptorTable(1,resources.srv()); list->SetGraphicsRootDescriptorTable(2,resources.sampler());
    list->SetGraphicsRootConstantBufferView(3,resources.lightingAddress());
    const D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1};
    const D3D12_RECT scissor={0,0,LONG(width),LONG(height)};
    list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    const auto rtv=terms.rtv(0),dsv=main.dsv(); list->OMSetRenderTargets(8,&rtv,TRUE,&dsv);
    const float clear[4]={}; for(unsigned p=0;p<8;++p) list->ClearRenderTargetView(terms.rtv(p),clear,0,nullptr);
    list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    if(!splitControl) {
        // Two draw calls, each mixing accepted and hardware-clipped primitives.
        // Gate decisions are wholly GPU-side, with no per-primitive CPU flag.
        for(unsigned draw=0;draw<2;++draw) {
            const unsigned identity[2]={91+draw*3,7+draw};
            list->SetGraphicsRoot32BitConstants(4,2,identity,0);
            list->DrawIndexedInstanced(9,1,draw*9,0,0);
        }
    } else {
        // Independent CPU-selected reference ONLY. The tested GPU path above
        // never changes its batch boundaries or splits its draw calls.
        for(unsigned p=0;p<triangles;++p) {
            list->SetPipelineState(pipelines.state[admitted[fixture.order[p]]?3:1].Get());
            const unsigned identity[2]={91+p,7+p/3};
            list->SetGraphicsRoot32BitConstants(4,2,identity,0);
            list->DrawIndexedInstanced(3,1,p*3,0,0);
        }
    }
    std::array<CloudReadback,9> readbacks;
    for(unsigned p=0;p<9;++p) {
        auto* resource=p<3?main.resource(p):p<8?terms.resource(p-3):main.depth();
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            p==8?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&barrier);
        require(SUCCEEDED(readbacks[p].create(device,resource,width,height)) &&
            SUCCEEDED(readbacks[p].record(list,resource)),"all actual raster planes copied");
    }
    require(SUCCEEDED(constants.reserve(commands.fence(),commands.recordingValue())) &&
        SUCCEEDED(main.reserve(commands.fence(),commands.recordingValue())) &&
        SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"retire all GPU resources before CPU mapping");
    resources.retireUploads(); Image image;
    for(unsigned p=0;p<9;++p) {
        require(SUCCEEDED(readbacks[p].copyRgba32f(image[p])) && image[p].size()==width*height*4,
            "complete retired raster plane");
        for(float value:image[p]) require(std::isfinite(value),"finite actual-water raster exports");
    }
    return image;
}
void inspectGateVertices(ID3D12Device* device,ID3D12CommandQueue* queue,const Pipelines& pipelines,const Fixture& fixture) {
    WaterResourceSet resources; WaterReferenceBuffer constants;
    NativeWaterVertexOutputBuffer feedback; CloudCommandContext commands;
    require(SUCCEEDED(resources.create(device,fixture.snapshot)) &&
        SUCCEEDED(constants.update(device,{syntheticConstants(fixture.snapshot)})) &&
        SUCCEEDED(feedback.create(device,triangles*3)) && SUCCEEDED(commands.create(device,queue)) &&
        SUCCEEDED(commands.begin(pipelines.gateFeedback.Get())),"actual-water gate telemetry owners");
    auto* list=commands.list(); list->SetGraphicsRootSignature(pipelines.root.Get());
    list->SetGraphicsRootConstantBufferView(0,constants.address(0));
    list->SetGraphicsRootConstantBufferView(3,resources.lightingAddress());
    require(resources.recordUploads(list),"actual VS telemetry input bindings");
    feedback.begin(list); list->DrawIndexedInstanced(triangles*3,1,0,0,0); feedback.end(list);
    require(SUCCEEDED(constants.reserve(commands.fence(),commands.recordingValue())) &&
        SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"actual VS telemetry retirement");
    std::vector<NativeWaterVertexOutput> vertices;
    require(SUCCEEDED(feedback.copy(vertices)) && vertices.size()==triangles*3,
        "actual VS gate telemetry complete counters, corners and strip termination");
    for(unsigned p=0;p<triangles;++p) for(unsigned v=0;v<3;++v) {
        const auto& output=vertices[p*3+v];
        require(output.littleWave[2]==float(admitted[fixture.order[p]]) && output.littleWave[3]==float(p+1),
            "actual post-VS whole-primitive GPU classification and index identity observed at every corner");
    }
    std::cout<<"WaterRasterGpuGateTelemetry primitives="<<triangles<<" observedCorners="<<vertices.size()
        <<" admitted=2 fallback=4 exactClassification=1 privatePayloadOffsets=11,12 hiddenClipVerticesUnobserved=1"<<std::endl;
}
void inspect(const Image& image,const Fixture& fixture,const char* label) {
    std::array<unsigned,triangles> covered{}; unsigned clear=0;
    for(unsigned pixel=0;pixel<width*height;++pixel) {
        const float owner=image[4][pixel*4+2],draw=image[4][pixel*4+3];
        if(owner==0) {
            ++clear; require(draw==0 && image[8][pixel*4]==1,"uncovered ownership stays clear with untouched depth");
            for(unsigned p=0;p<8;++p) for(unsigned c=0;c<4;++c)
                require(image[p][pixel*4+c]==0,"clear pixels never accepted as water agreement");
        } else {
            require(owner>=92 && owner<=97 && owner==std::floor(owner),"bounded integer primitive ownership");
            const auto primitive=static_cast<unsigned>(owner)-92;
            ++covered[primitive]; require(draw==float(8+primitive/3),"actual PS receives matching per-draw identity");
            require(image[8][pixel*4]>=0 && image[8][pixel*4]<1 && image[7][pixel*4+3]>0,
                "covered positive-W water depth is in range");
        }
    }
    require(clear>0,"uncovered negative-control population");
    for(unsigned p=0;p<triangles;++p) {
        require(covered[p]>0,"each interior or hardware-clipped primitive has actual covered pixels");
        std::cout<<"WaterRasterOwnership label="<<label<<" primitive="<<p<<" source="<<fixture.order[p]
            <<" clipped="<<!admitted[fixture.order[p]]<<" pixels="<<covered[p]<<std::endl;
    }
    std::cout<<"WaterRasterCoverage label="<<label<<" covered="<<width*height-clear<<" uncovered="<<clear<<std::endl;
}
} // namespace

#ifndef FIREDODO_WATER_RASTER_FIXTURE_ONLY
int main() {
    Com<ID3D12Debug> debug; const bool debugEnabled=SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
    if(debugEnabled) debug->EnableDebugLayer();
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware native device");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"private direct queue");
    Com<ID3D12InfoQueue> info; device.As(&info); Pipelines pipelines(device.Get());
    for(unsigned permutation=0;permutation<2;++permutation) {
        Fixture fixture(permutation);
        inspectGateVertices(device.Get(),queue.Get(),pipelines,fixture);
        const auto baseline=render(device.Get(),queue.Get(),pipelines,fixture,0,false);
        const auto pass=render(device.Get(),queue.Get(),pipelines,fixture,1,false);
        const auto gate=render(device.Get(),queue.Get(),pipelines,fixture,2,false);
        const auto control=render(device.Get(),queue.Get(),pipelines,fixture,1,true);
        const auto ungated=render(device.Get(),queue.Get(),pipelines,fixture,3,false);
        const auto wrong=render(device.Get(),queue.Get(),pipelines,fixture,4,false);
        const auto retainedPass=render(device.Get(),queue.Get(),pipelines,fixture,5,false);
        const auto retainedGate=render(device.Get(),queue.Get(),pipelines,fixture,6,false);
        inspect(baseline,fixture,"baseline"); inspect(gate,fixture,"GPU-gate");
        require(pass==baseline,"actual water pass-through preserves all eight MRTs and depth exactly");
        require(gate==control,"batched GPU gate equals independently selected controls in all raster planes");
        require(retainedPass==baseline && retainedGate==control,
            "actual renderer companion matches independent pass/selected-GS control in all nine planes");
        unsigned wrongOwners=0,insideChanged=0,clippedPreserved=0,clippedUngatedChanged=0;
        for(unsigned p=0;p<width*height;++p) {
            const unsigned offset=p*4; const float owner=baseline[4][offset+2];
            wrongOwners+=wrong[4][offset+2]!=owner;
            if(owner==0) continue;
            const auto primitive=static_cast<unsigned>(owner)-92;
            bool gateChanged=false,ungatedChanged=false;
            for(unsigned plane=0;plane<9;++plane) for(unsigned c=0;c<4;++c) {
                gateChanged=gateChanged || gate[plane][offset+c]!=baseline[plane][offset+c];
                ungatedChanged=ungatedChanged || ungated[plane][offset+c]!=baseline[plane][offset+c];
            }
            if(admitted[fixture.order[primitive]]) insideChanged+=gateChanged;
            else {
                require(!gateChanged,"GPU fallback preserves every originally clipped pixel in all nine planes");
                ++clippedPreserved; clippedUngatedChanged+=ungatedChanged;
            }
        }
        require(clippedPreserved>0 && clippedUngatedChanged>0,
            "non-vacuous clipped fallback rejection control");
        require(wrongOwners>0,"incorrect primitive ID negative control is detected after clipping");
        for(unsigned p=0;p<9;++p) if(p!=4) require(wrong[p]==baseline[p],
            "incorrect-owner control changes metadata only, not water colors/UV/depth");
        for(unsigned p=0;p<width*height;++p) for(unsigned c=0;c<4;++c) if(c!=2)
            require(wrong[4][p*4+c]==baseline[4][p*4+c],
                "incorrect-owner control preserves remaining UV channels and draw identity");
        std::cout<<"WaterRasterStageAdmission permutation="<<permutation
            <<" passAllNinePlanesExact=1 gateSelectedControlExact=1 wrongOwnerPixels="<<wrongOwners
            <<" interiorChangedPixels="<<insideChanged<<" clippedPreservedPixels="<<clippedPreserved
            <<" clippedUngatedChangedPixels="<<clippedUngatedChanged
            <<" interiorCorrectionSensitivityObserved="<<(insideChanged>0)
            <<" clippedRejectionSensitivityObserved="<<(clippedUngatedChanged>0)
            <<" actualVSPSBlobsShared=1 retainedCompanionIndependentControlExact=1 syntheticInputMode=0 liveColorAdmission=0 productionAccepted=0"<<std::endl;
    }
    unsigned errors=0;
    if(info) for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"read debug layer message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            ++errors; std::cerr<<message->pDescription<<std::endl;
        }
    }
    require(errors==0,"no native debug layer errors");
    std::cout<<"WaterRasterDebug enabled="<<debugEnabled<<" errors="<<errors<<std::endl;
    std::cout<<"[PASS] Actual water VS/PS private raster ABI: mixed indexed draws, clipped pixel ownership, nine-plane controls and deliberate wrong-ID rejection; live optics and production NOT certified"<<std::endl;
}
#endif
