// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_vertex_test.h"
#include "../firedodo_native_cloud_shaders.h"
#include "../firedodo_native_sky_upload.h"
#include <fstream>
#include <iterator>
#include "firedodo_cloud_replay_shader.h"
#include "../firedodo_native_cloud_buffer.h"
#include "../firedodo_native_cloud_pipeline.h"
#include "../firedodo_native_cloud_geometry.h"
#include "../firedodo_native_cloud_textures.h"
#include "../firedodo_native_cloud_targets.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_renderer.h"
#include "../firedodo_native_cloud_ring.h"
#include "../firedodo_native_cloud_frame.h"
#include "../firedodo_native_cloud_scheduler.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_cloud_snapshot.h"
#include "../firedodo_native_cloud_compose.h"
#include "../firedodo_native_targets.h"
#include "../firedodo_native_cloud_scene.h"
#include "../firedodo_native_cloud_scene_queue.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_present_consumer.h"
namespace firedodo_native_test
{
inline float cloudHalf(std::uint16_t value)
{
    const unsigned exponent=(value>>10)&31, fraction=value&1023;
    const float magnitude=exponent==0?std::ldexp(static_cast<float>(fraction),-24):
        exponent==31?std::numeric_limits<float>::infinity():std::ldexp(1.f+fraction/1024.f,static_cast<int>(exponent)-15);
    return value&32768?-magnitude:magnitude;
}
inline unsigned cloudPixelBytes(DXGI_FORMAT format)
{
    return format==DXGI_FORMAT_R32G32B32A32_FLOAT?16:
        format==DXGI_FORMAT_R16G16B16A16_FLOAT || format==DXGI_FORMAT_R16G16B16A16_UNORM?8:4;
}
inline float cloudColorChannel(const unsigned char* pixel,DXGI_FORMAT format,unsigned c)
{
    if(format==DXGI_FORMAT_R32G32B32A32_FLOAT) { float value; std::memcpy(&value,pixel+c*4,4); return value; }
    if(format==DXGI_FORMAT_R8G8B8A8_UNORM) return pixel[c]/255.f;
    if(format==DXGI_FORMAT_R10G10B10A2_UNORM) { std::uint32_t value; std::memcpy(&value,pixel,4); return c==3?((value>>30)&3)/3.f:((value>>(c*10))&1023)/1023.f; }
    std::uint16_t value; std::memcpy(&value,pixel+c*2,2);
    require(format==DXGI_FORMAT_R16G16B16A16_FLOAT || format==DXGI_FORMAT_R16G16B16A16_UNORM,"known cloud readback format");
    return format==DXGI_FORMAT_R16G16B16A16_FLOAT?cloudHalf(value):value/65535.f;
}
// Float diagnostics or the deferred attachment formats selected by pipeline.cpp.
struct CloudRasterState {
    bool emissive=false,blend=false;
    bool viewerFormats=false,hdr=true,wrongStoredAlpha=false;
    bool patterned=false,reverseLayers=false;
    unsigned layers=1; // Synthetic composition fixture, not additional viewer cloud layers.
    unsigned depth=0; // 0: off, 1: nearer obstacle on left half, 2: equal-depth surface
    bool writeDepth=true,wrongLess=false,wrongAlphaOne=false,wrongRouting=false;
    unsigned targets() const { return emissive?4:3; }
    DXGI_FORMAT format(unsigned target) const {
        if(!viewerFormats) return DXGI_FORMAT_R32G32B32A32_FLOAT;
        if(target==2) return hdr?DXGI_FORMAT_R16G16B16A16_UNORM:DXGI_FORMAT_R10G10B10A2_UNORM;
        if(target==3 && hdr) return DXGI_FORMAT_R16G16B16A16_FLOAT;
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    GLint glFormat(unsigned target) const {
        if(!viewerFormats) return GL_RGBA32F;
        if(target==2) return hdr?GL_RGBA16:GL_RGB10_A2;
        if(target==3) return hdr?GL_RGB16F:GL_RGB;
        return GL_RGBA;
    }
};
// Explicit one-configuration owner for the synchronous replay fixture.
// Content comparisons are deliberately exact, not a viewer hot-path cache.
struct CloudRasterPipeline {
    CloudGraphicsPipeline nativePipeline;
    std::string key;
    Com<IUnknown> deviceIdentity;
    Com<ID3DBlob> vs,ps;
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pso;
    CloudParameterBuffer constants;
    bool constantsCreated=false;
    unsigned builds=0,updates=0;
    CloudTexturePair textures;
    CloudGeometryBuffer geometry;
    CloudCommandContext execution;
    CloudTargetSet targets;
    Readback reads[5];
    unsigned readbackBuilds=0;
};
inline std::string cloudPipelineStateKey(const CloudRasterState* state,bool geometry)
{
    std::ostringstream key; key<<geometry<<':'<<(state?state->targets():1)<<':';
    for(unsigned n=0;n<(state?state->targets():1);++n) key<<static_cast<unsigned>(state?state->format(n):DXGI_FORMAT_R32G32B32A32_FLOAT)<<',';
    if(state) key<<':'<<state->blend<<':'<<(state->depth!=0)<<':'<<state->writeDepth<<':'<<state->wrongLess
        <<':'<<state->wrongAlphaOne<<':'<<state->viewerFormats<<':'<<state->emissive<<':'<<state->wrongStoredAlpha;
    return key.str();
}
inline std::vector<float> cloudD3DImage(ID3D12Device* device,ID3D12CommandQueue* queue,
    const SkyTextureSnapshot& a,const SkyTextureSnapshot& b,unsigned width,unsigned height,float scale,float blend,const SkyReplay* replay=nullptr,bool fixedLod=false,const CloudRasterState* state=nullptr,bool buffered=true,CloudRasterPipeline* persistent=nullptr)
{
    // Pad above odd-height viewports so the top-down D3D derivative quads
    // match the bottom-up GL quads after the readback row flip.
    const unsigned rowOffset=height&1u;
    require(width && height && width<=4096 && height<=4096,"cloud raster fixture dimensions");
    require(!state || (state->layers>=1 && state->layers<=2 && (!replay || state->layers==1)),"bounded synthetic cloud layers");
    const std::string shared=std::string("#define CLOUD_IMPLICIT_LOD\n")+cloudVertexHlsl+cloudArithmeticHlsl+cloudSampledHlsl+R"(
struct V { float4 p:SV_Position; float4 uv01:TEXCOORD0; float4 uv23:TEXCOORD1; float4 sunDensity:TEXCOORD2; float4 ambientAltitude:TEXCOORD3; };
V vs(uint id:SV_VertexID) {
    float2 xy=float2((id==1 || id==3)?1:-1,(id>=2)?1:-1);
    CloudVertexInput i=(CloudVertexInput)0;
    i.position=float4(xy.x*100+200,xy.y*500+100,250,0); i.uv=float4(xy*.5+.5,0,0);
    i.light=float4(.3,.8,.4,0); i.sunlight=float4(1.2,.9,.6,0); i.ambient=float4(.2,.25,.3,0);
    i.blueHorizon=float4(.3,.4,.6,0); i.blueDensity=float4(.1,.2,.4,0);
    i.haze=float4(.2,.1,.0001,1600); i.glow=float4(2,0,-.5,1); i.cloud=float4(.9,.8,.7,.4);
    i.scale.x=)"+std::to_string(scale)+R"(;
    CloudVertexOutput c=cloudVertex(i);
    V o; o.p=float4(xy,.5,1); o.uv01=c.uv01; o.uv23=c.uv23; o.sunDensity=c.sunDensity; o.ambientAltitude=c.ambientAltitude; return o;
}
float4 ps(V i):SV_Target0 {
    float scale=)"+std::to_string(scale)+R"(;
    if(cloudFragmentDiscard(scale)) discard;
    return cloudSampledFragment(i.uv01.xy,i.uv01.zw,i.uv23.xy,i.uv23.zw,
        float3(.125,-.25,.6),float3(-.375,.5,.3),scale,.1,)"+std::to_string(blend)+R"(,
        i.sunDensity.w,i.ambientAltitude.w,i.sunDensity.xyz,i.ambientAltitude.xyz,0);
})";
    // The vertex entry point does not reach the implicit-derivative functions.
    auto shader=replay?cloudReplayShader(*replay,buffered):shared;
    if(replay && buffered && state) shader=cloudRasterShader(state->emissive!=state->wrongRouting);
    if(fixedLod) shader.erase(0,std::strlen("#define CLOUD_IMPLICIT_LOD\n"));
    const unsigned targetCount=state?state->targets():1;
    const bool depth=state && state->depth;
    const bool nativePipeline=replay && buffered && (!state || !(state->wrongLess || state->wrongAlphaOne || state->wrongStoredAlpha || state->wrongRouting));
    if(state && !(replay && buffered)) {
        const std::string entry="float4 ps(V i):SV_Target0"; const auto at=shader.find(entry);
        require(at!=std::string::npos,"cloud MRT shader entry"); shader.replace(at,entry.size(),"float4 cloudColor(V i)");
        shader+=cloudTargetsHlsl;
        if(state->layers>1) shader+="cbuffer Fixture : register(b1) { float fixtureTint; };\n";
        shader+="CloudTargets ps(V i) { float4 color=cloudColor(i); ";
        if(state->layers>1) shader+="color.rgb*=fixtureTint; ";
        shader+="return cloudTargets(color,";
        shader+=(state->emissive!=state->wrongRouting)?"true":"false";
        shader+=");}";
    }
    CloudRasterPipeline temporary; auto& pipeline=persistent?*persistent:temporary;
    auto& execution=pipeline.execution;
    if(!execution.created()) require(SUCCEEDED(execution.create(device,queue)),"native cloud command owner");
    require(SUCCEEDED(execution.ready()),"cloud commands must retire before reuse/replacement");
    if(pipeline.deviceIdentity) {
        Com<IUnknown> identity; require(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==pipeline.deviceIdentity.Get(),"cached cloud resource device identity");
    }
    auto& textures=pipeline.textures;
    require(SUCCEEDED(textures.prepare(device,a,b)),"native cloud texture preparation");
    D3D12_STATIC_SAMPLER_DESC samplers[2]={};
    for(unsigned n=0;n<2;++n) {
        const auto& s=*textures.sampler(n); auto& d=samplers[n]; d.Filter=s.Filter; d.AddressU=s.AddressU; d.AddressV=s.AddressV; d.AddressW=s.AddressW;
        d.MaxAnisotropy=1; d.ComparisonFunc=s.ComparisonFunc; d.MinLOD=s.MinLOD; d.MaxLOD=s.MaxLOD; d.ShaderRegister=n;
    }
    D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
    D3D12_ROOT_PARAMETER params[4]={}; params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[0].DescriptorTable={1,&range};
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[1].Constants.Num32BitValues=16; params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[2].Constants={1,0,1}; params[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    params[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; params[3].Descriptor.ShaderRegister=2;
    D3D12_ROOT_SIGNATURE_DESC rd={replay && buffered?4u:state && state->layers>1?3u:replay?2u:1u,params,2,samplers,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    Com<ID3DBlob> blob,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"cloud raster root serialize");
    const auto key=shader+cloudPipelineStateKey(state,replay!=nullptr)+std::string(static_cast<const char*>(blob->GetBufferPointer()),blob->GetBufferSize());
    Com<IUnknown> identity; require(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))),"cloud pipeline device identity");
    if(pipeline.builds) require(pipeline.key==key && pipeline.deviceIdentity.Get()==identity.Get(),"cloud pipeline immutable configuration/device");
    else {
        if(nativePipeline) {
            CloudPipelineConfig config;
            config.layout=state && state->viewerFormats?(state->hdr?CloudTargetLayout::ViewerHDR:CloudTargetLayout::ViewerLDR):CloudTargetLayout::FloatDiagnostic;
            config.emissive=state && state->emissive; config.blend=state && state->blend;
            config.depth=depth; config.writeDepth=state && state->writeDepth;
            config.colorOnly=!state; config.fixedLod=fixedLod;
            std::string diagnostics;
            const auto hr=pipeline.nativePipeline.create(device,config,samplers,&diagnostics);
            if(FAILED(hr)) std::cerr<<diagnostics<<std::endl;
            require(SUCCEEDED(hr),"shared native cloud pipeline creation");
            pipeline.root=pipeline.nativePipeline.root(); pipeline.pso=pipeline.nativePipeline.pipeline();
        } else {
            pipeline.vs=compile(shader.c_str(),"vs","vs_5_0"); pipeline.ps=compile(shader.c_str(),"ps","ps_5_0");
            require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&pipeline.root))),"cloud raster root");
        }
        pipeline.key=key; pipeline.deviceIdentity=identity;
    }
    root=pipeline.root; auto vs=pipeline.vs,ps=pipeline.ps;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
    if(!nativePipeline) { pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()}; }
    pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1; pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; pd.RasterizerState.DepthClipEnable=TRUE;
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets=targetCount;
    for(unsigned n=0;n<targetCount;++n) pd.RTVFormats[n]=state?state->format(n):DXGI_FORMAT_R32G32B32A32_FLOAT;
    if(state && state->blend) {
        auto& bs=pd.BlendState.RenderTarget[0]; bs.BlendEnable=TRUE;
        bs.SrcBlend=D3D12_BLEND_SRC_ALPHA; bs.DestBlend=D3D12_BLEND_INV_SRC_ALPHA; bs.BlendOp=D3D12_BLEND_OP_ADD;
        bs.SrcBlendAlpha=state->wrongAlphaOne?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA;
        bs.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA; bs.BlendOpAlpha=D3D12_BLEND_OP_ADD;
    }
    if(depth) {
        pd.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; pd.DepthStencilState.DepthEnable=TRUE;
        pd.DepthStencilState.DepthWriteMask=state->writeDepth?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
        pd.DepthStencilState.DepthFunc=state->wrongLess?D3D12_COMPARISON_FUNC_LESS:D3D12_COMPARISON_FUNC_LESS_EQUAL;
    }
    if(state && state->viewerFormats) {
        pd.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned n=1;n<targetCount;++n) pd.BlendState.RenderTarget[n]=pd.BlendState.RenderTarget[0];
        // DXGI has no RGB16F RTV. Preserve alpha=1 in an RGBA backing resource
        // to model GL's missing destination alpha without changing source alpha.
        if(state->emissive && !state->wrongStoredAlpha) pd.BlendState.RenderTarget[3].RenderTargetWriteMask=7;
    }
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    if(replay) pd.InputLayout={layout,2};
    if(!pipeline.builds) {
        if(!nativePipeline) require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline.pso))),"cloud raster PSO");
        ++pipeline.builds;
    }
    auto pso=pipeline.pso;
    if(nativePipeline) {
        require(targetCount==pipeline.nativePipeline.config().targets(),"native cloud target count matches fixture");
        for(unsigned n=0;n<targetCount;++n) require(pd.RTVFormats[n]==pipeline.nativePipeline.config().format(n),"native cloud target format matches fixture");
    }
    CloudPipelineConfig targetConfig;
    targetConfig.layout=state && state->viewerFormats?(state->hdr?CloudTargetLayout::ViewerHDR:CloudTargetLayout::ViewerLDR):CloudTargetLayout::FloatDiagnostic;
    targetConfig.emissive=state && state->emissive; targetConfig.colorOnly=!state; targetConfig.depth=depth;
    auto& targets=pipeline.targets; const auto oldGeneration=targets.generations();
    require(SUCCEEDED(targets.prepare(device,targetConfig,width,height+rowOffset)),"native cloud target preparation");
    const bool resize=oldGeneration!=targets.generations();
    if(resize) for(auto& read:pipeline.reads) read={};
    require(SUCCEEDED(execution.begin(pso.Get())),"begin native cloud recording");
    const auto ticketValue=execution.recordingValue(); auto* fence=execution.fence();
    require(SUCCEEDED(targets.reserve(fence,ticketValue)),"reserve cloud targets before recording");
    require(targets.prepare(device,targetConfig,width,height+rowOffset)==E_PENDING,"pending cloud target mutation rejected");
    D3D12_CPU_DESCRIPTOR_HANDLE rh[4]={};
    for(unsigned n=0;n<targetCount;++n) {
        rh[n]=targets.rtv(n);
        require(targets.resource(n)->GetDesc().Format==pd.RTVFormats[n],"target owner matches graphics pipeline format");
    }
    const auto dh=targets.dsv();
    Com<ID3D12GraphicsCommandList> list=execution.list();
    if(!resize) for(unsigned n=0;n<targetCount+(depth?1u:0u);++n)
        transition(list.Get(),targets.resource(n),D3D12_RESOURCE_STATE_COPY_SOURCE,n==targetCount?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
    const float clear[4]={state?.1f:0,state?.2f:0,state?.3f:0,state?.4f:0};
    for(unsigned n=0;n<targetCount;++n) {
        float value[4]={clear[0],clear[1],clear[2],clear[3]};
        if(state && state->viewerFormats && n==3 && !state->wrongStoredAlpha) value[3]=1;
        list->ClearRenderTargetView(rh[n],value,0,nullptr);
        if(state && state->patterned) for(unsigned tile=0;tile<4;++tile) {
            const unsigned x=tile&1,y=tile>>1;
            const D3D12_RECT rect={static_cast<LONG>(x?width/2:0),static_cast<LONG>(rowOffset+(y?height/2:0)),
                static_cast<LONG>(x?width:width/2),static_cast<LONG>(rowOffset+(y?height:height/2))};
            float pattern[4]={.15f+.2f*x,.1f+.3f*y,.7f-.1f*tile,.2f+.15f*tile};
            if(state->viewerFormats && n==3) pattern[3]=1;
            list->ClearRenderTargetView(rh[n],pattern,1,&rect);
        }
    }
    if(depth) {
        list->ClearDepthStencilView(dh,D3D12_CLEAR_FLAG_DEPTH,state->depth==2?.5f:1.f,0,0,nullptr);
        if(state->depth==1) { const D3D12_RECT obstacle={0,static_cast<LONG>(rowOffset),static_cast<LONG>(width/2),static_cast<LONG>(height+rowOffset)};
            list->ClearDepthStencilView(dh,D3D12_CLEAR_FLAG_DEPTH,.25f,0,1,&obstacle); }
    }
    list->OMSetRenderTargets(targetCount,rh,FALSE,depth?&dh:nullptr);
    list->SetGraphicsRootSignature(root.Get());
    require(textures.record(list.Get())==E_UNEXPECTED,"unreserved texture record rejected");
    require(SUCCEEDED(textures.reserve(fence,ticketValue)),"cloud texture reservation");
    require(SUCCEEDED(textures.record(list.Get())),"cloud texture upload and bind");
    require(textures.record(list.Get())==E_UNEXPECTED && textures.retire()==E_PENDING && textures.prepare(device,a,b)==E_PENDING,"texture duplicate and pending guards");
    auto& cloudParameters=pipeline.constants;
    if(replay && buffered) {
        if(!pipeline.constantsCreated) {
            require(SUCCEEDED(cloudParameters.create(device)),"cloud parameter owner"); pipeline.constantsCreated=true;
        }
        require(SUCCEEDED(cloudParameters.update(*replay->sample.effectiveUniforms)),"cloud parameter update"); ++pipeline.updates;
        list->SetGraphicsRootConstantBufferView(nativePipeline?CloudGraphicsPipeline::parameterRoot:3,cloudParameters.address());
    }
    if(replay) {
        const auto matrix=cloudReplayMatrix(*replay); std::array<float,16> rows={};
        for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) rows[r*4+c]=matrix[c*4+r];
        list->SetGraphicsRoot32BitConstants(1,16,rows.data(),0);
    }
    D3D12_VIEWPORT vp={0,static_cast<float>(rowOffset),static_cast<float>(width),static_cast<float>(height),0,1}; D3D12_RECT sc={0,static_cast<LONG>(rowOffset),static_cast<LONG>(width),static_cast<LONG>(height+rowOffset)};
    list->RSSetViewports(1,&vp); list->RSSetScissorRects(1,&sc); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    if(replay) {
        require(SUCCEEDED(pipeline.geometry.prepare(device,replay->dome)),"native cloud geometry prepare");
        require(pipeline.geometry.record(list.Get())==E_UNEXPECTED,"unreserved geometry cannot record");
        require(SUCCEEDED(pipeline.geometry.reserve(fence,ticketValue)),"native cloud geometry reserve before recording");
        require(SUCCEEDED(pipeline.geometry.record(list.Get())),"native cloud geometry draw recording");
        require(pipeline.geometry.prepare(device,replay->dome)==E_PENDING,"recorded geometry protected before submission");
        require(pipeline.geometry.record(list.Get())==E_UNEXPECTED,"duplicate geometry recording rejected");
    } else for(unsigned pass=0;pass<(state?state->layers:1);++pass) {
        if(state && state->layers>1) {
            const float tint=(state->reverseLayers?state->layers-1-pass:pass)==0?1.f:.25f;
            list->SetGraphicsRoot32BitConstants(2,1,&tint,0);
        }
        list->DrawInstanced(4,1,0,0);
    }
    const unsigned planes=targetCount+(depth?1:0); auto& reads=pipeline.reads;
    for(unsigned n=0;n<planes;++n) {
        transition(list.Get(),targets.resource(n),n==targetCount?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(resize) reads[n].create(device,targets.resource(n));
        reads[n].copy(list.Get(),targets.resource(n));
    }
    if(resize) ++pipeline.readbackBuilds;
    if(replay && buffered) require(SUCCEEDED(cloudParameters.reserve(fence,ticketValue)),"cloud raster packet retirement");
    require(SUCCEEDED(execution.submit()),"native cloud submission");
    require(SUCCEEDED(execution.wait(30000)),"native cloud retirement");
    require(SUCCEEDED(textures.retire()) && !textures.stagingHeld(),"texture staging released only after retirement");
    const std::size_t plane=std::size_t(width)*height*4; std::vector<float> result(plane*planes);
    for(unsigned n=0;n<planes;++n) {
        auto& read=reads[n]; void* mapped=nullptr; D3D12_RANGE rr={0,static_cast<SIZE_T>(read.bytes)};
        require(SUCCEEDED(read.buffer->Map(0,&rr,&mapped)),"cloud raster map");
        for(unsigned y=0;y<height;++y) {
            const auto* row=reinterpret_cast<const float*>(static_cast<const char*>(mapped)+read.footprint.Offset+std::size_t(y+rowOffset)*read.footprint.Footprint.RowPitch);
            auto* out=result.data()+n*plane+std::size_t(y)*width*4;
            if(n<targetCount) {
                const auto format=pd.RTVFormats[n]; const auto bytes=cloudPixelBytes(format);
                for(unsigned x=0;x<width;++x) for(unsigned c=0;c<4;++c)
                    out[x*4+c]=cloudColorChannel(reinterpret_cast<const unsigned char*>(row)+std::size_t(x)*bytes,format,c);
            }
            else for(unsigned x=0;x<width;++x) {
                std::uint32_t packed=0; std::memcpy(&packed,row+x,4);
                const float z=static_cast<float>((packed&0x00ffffffu)/16777215.0);
                for(unsigned c=0;c<4;++c) out[x*4+c]=z;
            }
        }
        D3D12_RANGE empty={0,0}; read.buffer->Unmap(0,&empty);
    }
    return result;
}

// GL is supplied by the mixed harness, with its hidden compatibility context.
// Only input plumbing and clip position are overridden; the production cloud
// atmosphere, varyings and fragment arithmetic are compiled from disk unchanged.
template<class GL> inline std::vector<float> cloudGLImage(GL& gl,
    const SkyTextureSnapshot& a,const SkyTextureSnapshot& b,unsigned width,unsigned height,float scale,float blend,const SkyReplay* replay=nullptr,bool fixedLod=false,const CloudRasterState* state=nullptr)
{
    require(a.validate()==SkyTextureCheck::Ready && b.validate()==SkyTextureCheck::Ready,
        "cloud GL fixture valid textures");
    require(width && height && width<=4096 && height<=4096,"cloud GL fixture dimensions");
    require(!state || (state->layers>=1 && state->layers<=2 && (!replay || state->layers==1)),"bounded GL synthetic cloud layers");
    require(a.format==SkyTextureFormat::LinearRGBA8 && b.format==SkyTextureFormat::LinearRGBA8 &&
        a.filter!=SkyTextureFilter::Point && b.filter!=SkyTextureFilter::Point,"cloud GL fixture supported formats/filters");
    auto source=[](const char* path) {
        std::ifstream file(path); require(file.good(),"read production cloud shader");
        return std::string(std::istreambuf_iterator<char>(file),{});
    };
    auto vertex=source("indra/newview/app_settings/shaders/class1/deferred/cloudsV.glsl");
    auto replace=[&](const char* from,const char* to) {
        const auto at=vertex.find(from); require(at!=std::string::npos,"cloud shader fixture anchor");
        vertex.replace(at,std::strlen(from),to);
    };
    replace("in vec3 position;","vec3 position;"); replace("in vec2 texcoord0;","vec2 texcoord0;");
    replace("void main()","void cloudOriginalMain()");
    if(replay) vertex+=R"(
void main() { position=gl_Vertex.xyz; texcoord0=gl_MultiTexCoord0.xy; cloudOriginalMain(); }
)";
    else vertex+=R"(
void main() {
 position=vec3(gl_Vertex.x*100+200,gl_Vertex.y*500+100,250);
 texcoord0=gl_MultiTexCoord0.xy; cloudOriginalMain(); gl_Position=vec4(gl_Vertex.xy,0,1);
})";
    auto fragment=source("indra/newview/app_settings/shaders/class1/deferred/cloudsF.glsl");
    if(fixedLod) for(const char* sampler:{"cloud_noise_texture","cloud_noise_texture_next"}) {
        const auto from="texture("+std::string(sampler)+", uv)";
        const auto at=fragment.find(from); require(at!=std::string::npos,"fixed LOD diagnostic anchor");
        fragment.replace(at,from.size(),"textureLod("+std::string(sampler)+", uv, 0.0)");
    }
    const unsigned targetCount=state?state->targets():1;
    const bool depth=state && state->depth;
    if(state && state->layers>1) {
        const auto at=fragment.find("void main()"); require(at!=std::string::npos,"cloud layered GLSL entry");
        fragment.replace(at,std::strlen("void main()"),"void fixtureCloudMain()");
        fragment+="\nuniform float fixtureTint; void main() { fixtureCloudMain(); frag_data[";
        fragment+=state->emissive?"3":"0";
        fragment+="].rgb*=fixtureTint; }";
    }
    const auto program=gl.program(std::string(state && state->emissive?"#define HAS_EMISSIVE 1\n":"")+"#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n"+fragment,vertex);
    gl.glUseProgram(program);
    auto scalar=[&](const char* name,float value) { gl.glUniform1f(gl.glGetUniformLocation(program,name),value); };
    auto triple=[&](const char* name,float x,float y,float z) { const float v[]={x,y,z}; gl.glUniform3fv(gl.glGetUniformLocation(program,name),1,v); };
    triple("camPosLocal",0,0,0); triple("lightnorm",.3f,.8f,.4f); triple("sunlight_color",1.2f,.9f,.6f);
    triple("ambient_color",.2f,.25f,.3f); triple("blue_horizon",.3f,.4f,.6f); triple("blue_density",.1f,.2f,.4f);
    triple("glow",2,0,-.5f); triple("cloud_color",.9f,.8f,.7f);
    triple("cloud_pos_density1",.125f,-.25f,.6f); triple("cloud_pos_density2",-.375f,.5f,.3f);
    scalar("haze_horizon",.2f); scalar("haze_density",.1f); scalar("density_multiplier",.0001f);
    scalar("max_y",1600); scalar("sun_moon_glow_factor",1); scalar("cloud_shadow",.4f);
    scalar("cloud_scale",scale); scalar("cloud_variance",.1f); scalar("blend_factor",blend);
    if(replay) {
        require(replay->sample.effectiveUniforms.has_value(),"cloud GL captured uniforms");
        const auto& uniforms=*replay->sample.effectiveUniforms;
        for(unsigned n=0;n<uniforms.fields.size();++n) {
            const auto& def=skyUniformDefinitions[n]; const auto& value=uniforms.fields[n];
            const GLint location=gl.glGetUniformLocation(program,def.name);
            if(location<0) continue;
            require(value.status==SkyUniformStatus::Captured,"active GL cloud uniform must be captured");
            if(def.type==SkyUniformType::Scalar) gl.glUniform1f(location,value.values[0]);
            else if(def.type==SkyUniformType::Vector3) gl.glUniform3fv(location,1,value.values.data());
            else if(def.type==SkyUniformType::Integer) gl.glUniform1i(location,static_cast<int>(value.values[0]));
            else require(false,"unsupported active cloud matrix3");
        }
        const auto matrix=cloudReplayMatrix(*replay);
        gl.glUniformMatrix4fv(gl.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_FALSE,matrix.data());
    }
    gl.glUniform1i(gl.glGetUniformLocation(program,"cloud_noise_texture"),0);
    gl.glUniform1i(gl.glGetUniformLocation(program,"cloud_noise_texture_next"),1);
    GLuint textures[7]={},fbo=0; glGenTextures(7,textures);
    gl.glActiveTexture(GL_TEXTURE0);
    gl.glGenFramebuffers(1,&fbo); gl.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    GLenum attachments[4]={};
    for(unsigned n=0;n<targetCount;++n) {
        glBindTexture(GL_TEXTURE_2D,textures[2+n]);
        const GLint format=state?state->glFormat(n):GL_RGBA32F;
        const GLenum layout=state && state->viewerFormats && n==3?GL_RGB:GL_RGBA;
        const GLenum type=format==GL_RGBA || format==GL_RGB?GL_UNSIGNED_BYTE:GL_FLOAT;
        glTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,layout,type,nullptr);
        if(state && state->viewerFormats) {
            GLint red=0,alpha=0; glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_RED_SIZE,&red);
            glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_ALPHA_SIZE,&alpha);
            const int redExpected=n==2?(state->hdr?16:10):n==3 && state->hdr?16:8;
            const int alphaExpected=n==3?0:n==2?(state->hdr?16:2):8;
            require(red==redExpected && alpha==alphaExpected,"viewer GL attachment storage precision");
        }
        attachments[n]=GL_COLOR_ATTACHMENT0+n;
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER,attachments[n],GL_TEXTURE_2D,textures[2+n],0);
    }
    gl.glDrawBuffers(targetCount,attachments); glReadBuffer(GL_COLOR_ATTACHMENT0);
    if(depth) {
        glBindTexture(GL_TEXTURE_2D,textures[6]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,width,height,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,nullptr);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,textures[6],0);
    }
    require(gl.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"cloud GL framebuffer");
    const SkyTextureSnapshot* inputs[]={&a,&b};
    for(unsigned n=0;n<2;++n) {
        gl.glActiveTexture(GL_TEXTURE0+n); glBindTexture(GL_TEXTURE_2D,textures[n]); const auto& t=*inputs[n];
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,t.u==SkyTextureWrap::Repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,t.v==SkyTextureWrap::Repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,t.filter==SkyTextureFilter::Trilinear?GL_LINEAR_MIPMAP_LINEAR:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(t.mips.size()-1));
        for(unsigned m=0;m<t.mips.size();++m) { const auto& mip=t.mips[m];
            glTexImage2D(GL_TEXTURE_2D,m,GL_RGBA8,mip.width,mip.height,0,GL_RGBA,GL_UNSIGNED_BYTE,mip.bytes.data()); }
    }
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER); glDisable(GL_FRAMEBUFFER_SRGB); glViewport(0,0,width,height);
    glClearColor(state?.1f:0,state?.2f:0,state?.3f:0,state?.4f:0); glClear(GL_COLOR_BUFFER_BIT);
    if(state && state->patterned) {
        glEnable(GL_SCISSOR_TEST);
        for(unsigned tile=0;tile<4;++tile) {
            const unsigned x=tile&1,y=tile>>1;
            const unsigned left=x?width/2:0,top=y?height/2:0,right=x?width:width/2,bottom=y?height:height/2;
            glScissor(left,height-bottom,right-left,bottom-top);
            glClearColor(.15f+.2f*x,.1f+.3f*y,.7f-.1f*tile,.2f+.15f*tile); glClear(GL_COLOR_BUFFER_BIT);
        }
        glDisable(GL_SCISSOR_TEST);
    }
    if(state && state->blend) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA); }
    if(depth) {
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
        glClearDepth(state->depth==2?.5:1); glClear(GL_DEPTH_BUFFER_BIT);
        if(state->depth==1) {
            glEnable(GL_SCISSOR_TEST); glScissor(0,0,width/2,height); glClearDepth(.25); glClear(GL_DEPTH_BUFFER_BIT); glDisable(GL_SCISSOR_TEST);
        }
        glDepthMask(state->writeDepth?GL_TRUE:GL_FALSE);
    }
    if(replay) {
        for(const auto& segment:replay->dome) {
            glBegin(GL_TRIANGLE_STRIP);
            for(auto index:segment.indices) { const auto& v=segment.vertices[index]; glTexCoord2fv(&v.uv[0]); glVertex3fv(&v.position[0]); }
            glEnd();
        }
    } else {
    for(unsigned pass=0;pass<(state?state->layers:1);++pass) {
    if(state && state->layers>1) scalar("fixtureTint",(state->reverseLayers?state->layers-1-pass:pass)==0?1.f:.25f);
    glBegin(GL_TRIANGLE_STRIP);
    for(unsigned n=0;n<4;++n) { const float x=(n&1)?1.f:0.f,y=(n&2)?1.f:0.f;
        glTexCoord2f(x,y); glVertex2f(x*2-1,y*2-1); }
    glEnd();
    }
    }
    const std::size_t plane=std::size_t(width)*height*4;
    const unsigned planes=targetCount+(depth?1:0);
    std::vector<float> raw(plane),result(plane*planes);
    for(unsigned n=0;n<planes;++n) {
        if(n<targetCount) { glReadBuffer(GL_COLOR_ATTACHMENT0+n); glReadPixels(0,0,width,height,GL_RGBA,GL_FLOAT,raw.data()); }
        else glReadPixels(0,0,width,height,GL_DEPTH_COMPONENT,GL_FLOAT,raw.data());
        for(unsigned y=0;y<height;++y) {
            auto* out=result.data()+n*plane+std::size_t(y)*width*4;
            if(n<targetCount) std::memcpy(out,raw.data()+std::size_t(height-1-y)*width*4,std::size_t(width)*16);
            else for(unsigned x=0;x<width;++x) for(unsigned c=0;c<4;++c) out[x*4+c]=raw[std::size_t(height-1-y)*width+x];
        }
    }
    require(glGetError()==GL_NO_ERROR,"cloud GL image errors");
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDepthMask(GL_TRUE);
    gl.glUseProgram(0); gl.glDeleteProgram(program); gl.glBindFramebuffer(GL_FRAMEBUFFER,0);
    gl.glDeleteFramebuffers(1,&fbo); glDeleteTextures(7,textures); gl.glActiveTexture(GL_TEXTURE0);
    return result;
}

inline void runCloudFrameAdapter(const SkyReplay& replay)
{
    CloudFrameOptions options; options.clear={.1f,.2f,.3f,.4f};
    CloudFrameSnapshot frame;
    require(SUCCEEDED(makeCloudFrame(replay.sample,replay.viewport,replay.dome,options,frame)),"captured cloud frame adapter");
    require(frame.frame==replay.sample.frame && frame.geometryRevision==replay.sample.geometryRevision &&
        frame.view.width==static_cast<unsigned>(replay.viewport[2]) && frame.view.height==static_cast<unsigned>(replay.viewport[3]) &&
        frame.view.topPadding==0 && sameCloudTexture(frame.current,*replay.sample.textures[3]) &&
        sameCloudTexture(frame.next,*replay.sample.textures[4]) && sameCloudGeometry(frame.dome,replay.dome),"cloud frame owns complete input");
    const auto matrix=cloudReplayMatrix(replay);
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
        require(frame.view.transform[r*4+c]==matrix[c*4+r],"cloud frame matrix composition");
    options.alignOpenGLDerivativeQuads=true;
    require(SUCCEEDED(makeCloudFrame(replay.sample,replay.viewport,replay.dome,options,frame)) &&
        frame.view.topPadding==(frame.view.height&1u),"explicit GL derivative alignment option");
    auto changed=replay;
    require(SUCCEEDED(makeCloudFrame(changed.sample,changed.viewport,changed.dome,options,frame)),"cloud frame deep copy baseline");
    const auto firstByte=frame.current.mips[0].bytes[0];
    const auto firstPosition=frame.dome[0].vertices[0].position[0];
    changed.sample.textures[3]->mips[0].bytes[0]^=255; changed.dome[0].vertices[0].position[0]+=1;
    require(frame.current.mips[0].bytes[0]==firstByte && frame.dome[0].vertices[0].position[0]==firstPosition,"cloud frame snapshot deep ownership");
    for(unsigned fault=0;fault<16;++fault) {
        auto bad=replay; auto viewport=bad.viewport; auto badOptions=options;
        if(fault==0) bad.sample.parameters.pass=SkyDomePass::Haze;
        if(fault==1) bad.sample.frame=0;
        if(fault==2) bad.sample.geometryRevision=0;
        if(fault==3) bad.sample.modelView[0]=std::numeric_limits<float>::infinity();
        if(fault==4) bad.sample.effectiveUniforms.reset();
        if(fault==5) bad.sample.effectiveUniforms->fields[0].status=SkyUniformStatus::Unavailable;
        if(fault==6) bad.sample.textures[3].reset();
        if(fault==7) bad.sample.textures[4].reset();
        if(fault==8) bad.sample.textures[3]->role=SkyTextureRole::CloudNext;
        if(fault==9) bad.sample.textures[3]->mips[0].bytes.pop_back();
        if(fault==10) bad.dome.clear();
        if(fault==11) bad.dome.resize(CloudGeometryBuffer::maxSegments+1,bad.dome[0]);
        if(fault==12) bad.dome[0].indices[0]=static_cast<std::uint32_t>(bad.dome[0].vertices.size());
        if(fault==13) viewport[2]=0;
        if(fault==14) viewport[3]=4097;
        if(fault==15) badOptions.clear[0]=std::numeric_limits<float>::quiet_NaN();
        require(makeCloudFrame(bad.sample,viewport,bad.dome,badOptions,frame)==E_INVALIDARG &&
            !frame.frame && frame.dome.empty() && !frame.view.width,"invalid cloud capture transactionally clears output");
    }
    std::cout<<"[PASS] Native cloud frame adapter: owned live snapshot, exact matrix, explicit GL alignment and sixteen invalid controls"<<std::endl;
}
inline void runCloudRendererRingImages(ID3D12Device* device,ID3D12CommandQueue* referenceQueue,const SkyReplay& replay)
{
    CloudPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    config.colorOnly=true; config.depth=false; config.blend=false;
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    Com<ID3D12CommandQueue> queue; Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))) &&
        SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"cloud ring isolated queue/fence");
    CloudRendererRing ring,foreign;
    const auto& initialA=*replay.sample.textures[3]; const auto& initialB=*replay.sample.textures[4];
    CloudRenderTicket ticket;
    CloudFrameView invalidView;
    require(ring.begin(0,invalidView,initialA,initialB,replay.dome,*replay.sample.effectiveUniforms,ticket)==E_INVALIDARG && !ticket.owner,"uncreated cloud ring");
    require(ring.create(device,queue.Get(),0,config,initialA,initialB)==E_INVALIDARG &&
        SUCCEEDED(ring.create(device,queue.Get(),3,config,initialA,initialB)) &&
        ring.create(device,queue.Get(),3,config,initialA,initialB)==E_UNEXPECTED,"cloud ring bounded transactional creation");
    require(SUCCEEDED(queue->Wait(gate.Get(),1)),"gate all cloud ring submissions");
    std::array<SkyReplay,3> frames={replay,replay,replay};
    std::array<CloudFrameView,3> views;
    std::array<CloudRenderTicket,3> tickets;
    std::array<Readback,3> reads;
    for(unsigned frame=0;frame<3;++frame) {
        if(frame==1) for(unsigned n=0;n<frames[frame].sample.effectiveUniforms->fields.size();++n)
            if(std::strcmp(skyUniformDefinitions[n].name,"cloud_color")==0)
                for(unsigned c=0;c<3;++c) frames[frame].sample.effectiveUniforms->fields[n].values[c]*=.35f;
        if(frame==2) {
            frames[frame].sample.projection[8]+=.04f;
            for(auto& segment:frames[frame].dome) for(auto& vertex:segment.vertices) vertex.uv[0]+=.13f;
            for(auto& mip:frames[frame].sample.textures[3]->mips)
                for(std::size_t n=0;n<mip.bytes.size();n+=4) mip.bytes[n]=255-mip.bytes[n];
        }
        auto& view=views[frame]; view.width=96+frame*5; view.height=53+frame*2; view.topPadding=view.height&1; view.clear={.1f,.2f,.3f,.4f};
        const auto matrix=cloudReplayMatrix(frames[frame]);
        for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) view.transform[r*4+c]=matrix[c*4+r];
        const auto& a=*frames[frame].sample.textures[3]; const auto& b=*frames[frame].sample.textures[4];
        require(SUCCEEDED(ring.begin(frame,view,a,b,frames[frame].dome,*frames[frame].sample.effectiveUniforms,tickets[frame])) && tickets[frame].slot==frame,"record independent cloud ring slot");
        require(ring.output(tickets[frame],0) && ring.consumerCommands(tickets[frame]),"recording cloud ring access");
        reads[frame].create(device,ring.output(tickets[frame],0));
        reads[frame].copy(ring.consumerCommands(tickets[frame]),ring.output(tickets[frame],0));
        require(SUCCEEDED(ring.submit(tickets[frame])) && !ring.consumerCommands(tickets[frame]),"submit independent cloud ring slot");
    }
    CloudRenderTicket busy;
    require(ring.begin(0,views[0],initialA,initialB,replay.dome,*replay.sample.effectiveUniforms,busy)==E_PENDING && !busy.owner,"busy cloud slot rejected");
    CloudRenderTicket stale={&foreign,tickets[0].generation,0};
    require(ring.ready(stale)==E_INVALIDARG && ring.release(stale)==E_INVALIDARG && !ring.output(stale,0),"foreign cloud ticket rejected");
    for(const auto& submitted:tickets)
        require(ring.ready(submitted)==E_PENDING && ring.release(submitted)==E_PENDING && ring.output(submitted,0),"pending cloud slot retained");
    require(SUCCEEDED(gate->Signal(1)),"release cloud ring gate");
    for(unsigned frame=0;frame<3;++frame) {
        require(SUCCEEDED(ring.wait(tickets[frame],30000)) && SUCCEEDED(ring.ready(tickets[frame])),"retire cloud ring slot");
        const auto& a=*frames[frame].sample.textures[3]; const auto& b=*frames[frame].sample.textures[4];
        const auto expected=cloudD3DImage(device,referenceQueue,a,b,views[frame].width,views[frame].height,1,0,&frames[frame]);
        void* mapped=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(reads[frame].bytes)};
        require(SUCCEEDED(reads[frame].buffer->Map(0,&range,&mapped)),"map cloud ring readback");
        for(unsigned y=0;y<views[frame].height;++y) for(unsigned x=0;x<views[frame].width;++x) for(unsigned c=0;c<4;++c) {
            const auto* pixel=static_cast<const unsigned char*>(mapped)+reads[frame].footprint.Offset+
                std::size_t(y+views[frame].topPadding)*reads[frame].footprint.Footprint.RowPitch+x*16;
            const auto index=(std::size_t(y)*views[frame].width+x)*4+c;
            require(cloudColorChannel(pixel,DXGI_FORMAT_R32G32B32A32_FLOAT,c)==expected[index],"cloud ring exact image equality");
        }
        D3D12_RANGE empty={0,0}; reads[frame].buffer->Unmap(0,&empty);
        require(SUCCEEDED(ring.release(tickets[frame])) && !ring.output(tickets[frame],0) && ring.ready(tickets[frame])==E_INVALIDARG,"released cloud ticket becomes stale");
    }
    CloudRenderTicket reused;
    require(SUCCEEDED(ring.begin(0,views[0],initialA,initialB,replay.dome,*replay.sample.effectiveUniforms,reused)) &&
        reused.generation!=tickets[0].generation && !ring.output(tickets[0],0),"cloud slot generation advances on reuse");
    require(SUCCEEDED(ring.submit(reused)) && SUCCEEDED(ring.wait(reused,30000)) && SUCCEEDED(ring.release(reused)),"reused cloud slot completes");
    std::cout<<"[PASS] Native cloud renderer ring: three concurrent exact frames, gated completion, stale/foreign tickets and slot reuse"<<std::endl;
}
inline void runCloudFrameScheduler(ID3D12Device* device,const SkyReplay& replay)
{
    CloudPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    config.colorOnly=true; config.depth=false; config.blend=false;
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    Com<ID3D12CommandQueue> queue; Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))) &&
        SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"cloud scheduler isolated queue/fence");
    const auto& initialA=*replay.sample.textures[3]; const auto& initialB=*replay.sample.textures[4];
    CloudFrameScheduler scheduler,foreign;
    require(SUCCEEDED(scheduler.create(device,queue.Get(),3,config,initialA,initialB)),"cloud scheduler creation");
    require(SUCCEEDED(queue->Wait(gate.Get(),1)),"gate cloud scheduler submissions");
    std::array<CloudFrameSnapshot,4> frames;
    std::array<CloudFrameTicket,3> tickets;
    std::array<CloudReadback,3> diagnosticReads;
    std::array<CloudOutputSnapshot,3> snapshots;
    std::array<CloudReadback,3> snapshotReads;
    std::array<CloudReadbackStats,3> expectedSnapshotStats;
    for(unsigned n=0;n<4;++n) {
        auto captured=replay; captured.sample.frame=100+n; captured.sample.geometryRevision=200+n;
        captured.sample.projection[8]+=.01f*n;
        CloudFrameOptions options; options.clear={.1f,.2f,.3f,.4f};
        require(SUCCEEDED(makeCloudFrame(captured.sample,captured.viewport,captured.dome,options,frames[n])),"scheduler frame adapter");
    }
    CloudFrameSnapshot invalid=frames[0]; invalid.frame=0;
    CloudFrameTicket invalidTicket;
    require(scheduler.begin(invalid,invalidTicket)==E_INVALIDARG && !invalidTicket.owner &&
        !scheduler.inFlight() && !scheduler.lastAcceptedFrame(),"invalid scheduler admission is transactional");
    for(unsigned n=0;n<3;++n) {
        require(SUCCEEDED(scheduler.begin(frames[n],tickets[n])) && tickets[n].slot==n &&
            tickets[n].frame==100+n && scheduler.output(tickets[n],0) && scheduler.consumerCommands(tickets[n]),
            "scheduler chooses independent slots");
        if(!n) require(diagnosticReads[n].create(device,scheduler.output(tickets[n],0),
            frames[n].view.width+1,frames[n].view.height)==E_INVALIDARG,"cloud readback rejects wrong extent");
        require(SUCCEEDED(diagnosticReads[n].create(device,scheduler.output(tickets[n],0),
            frames[n].view.width,frames[n].view.height)) &&
            SUCCEEDED(diagnosticReads[n].record(scheduler.consumerCommands(tickets[n]),scheduler.output(tickets[n],0))) &&
            diagnosticReads[n].record(scheduler.consumerCommands(tickets[n]),scheduler.output(tickets[n],0))==E_INVALIDARG,
            "cloud readback records one bounded copy");
        ID3D12Resource* sources[]={scheduler.output(tickets[n],0)};
        if(!n) {
            CloudOutputSnapshot duplicate; ID3D12Resource* duplicates[]={sources[0],sources[0]};
            require(snapshots[n].create(device,nullptr,1)==E_INVALIDARG &&
                snapshots[n].create(device,sources,0)==E_INVALIDARG &&
                duplicate.create(device,duplicates,2)==E_INVALIDARG,"cloud snapshot rejects invalid source lists");
        }
        require(SUCCEEDED(snapshots[n].create(device,sources,1)) && !snapshots[n].resource(0),
            "cloud snapshot allocates without publishing incomplete output");
        if(n==1) {
            ID3D12Resource* swapped[]={scheduler.output(tickets[0],0)};
            require(snapshots[n].record(scheduler.consumerCommands(tickets[n]),swapped,1)==E_INVALIDARG,
                "cloud snapshot rejects a swapped same-description source");
        }
        require(SUCCEEDED(snapshots[n].record(scheduler.consumerCommands(tickets[n]),sources,1)) &&
            snapshots[n].resource(0) && snapshots[n].count()==1 &&
            snapshots[n].record(scheduler.consumerCommands(tickets[n]),sources,1)==E_INVALIDARG,
            "cloud snapshot records one owned downstream copy");
        require(SUCCEEDED(snapshotReads[n].create(device,snapshots[n].resource(0),
            frames[n].view.width,frames[n].view.height)) &&
            SUCCEEDED(snapshotReads[n].record(scheduler.consumerCommands(tickets[n]),snapshots[n].resource(0))),
            "cloud snapshot readback follows the recorded copy");
    }
    CloudFrameTicket full;
    require(scheduler.begin(frames[3],full)==E_PENDING && !full.owner && scheduler.inFlight()==3 &&
        scheduler.lastAcceptedFrame()==102,"full scheduler retains retryable frame");
    require(scheduler.submit(tickets[1])==E_PENDING && scheduler.lastSubmittedFrame()==0,
        "scheduler rejects out-of-order submission");
    CloudFrameTicket foreignTicket={reinterpret_cast<const CloudFrameScheduler*>(&foreign),tickets[0].generation,
        tickets[0].slot,tickets[0].frame};
    require(scheduler.submit(foreignTicket)==E_INVALIDARG && !scheduler.output(foreignTicket,0),
        "scheduler rejects foreign ticket");
    for(unsigned n=0;n<3;++n)
        require(SUCCEEDED(scheduler.submit(tickets[n])) && !scheduler.consumerCommands(tickets[n]) &&
            scheduler.lastSubmittedFrame()==100+n,"scheduler submits in admission order");
    for(const auto& ticket:tickets)
        require(scheduler.ready(ticket)==E_PENDING && scheduler.release(ticket)==E_PENDING &&
            scheduler.output(ticket,0),"pending scheduled output retained");
    require(SUCCEEDED(gate->Signal(1)),"release cloud scheduler gate");
    for(unsigned n=0;n<3;++n) {
        require(SUCCEEDED(scheduler.wait(tickets[n],30000)) && SUCCEEDED(scheduler.ready(tickets[n])),
            "scheduled cloud frame completes");
        CloudReadbackStats stats;
        CloudReadbackStats snapshotStats;
        require(SUCCEEDED(diagnosticReads[n].inspect(stats)) && stats.valid() &&
            stats.pixels==std::uint64_t(frames[n].view.width)*frames[n].view.height &&
            stats.minimum<=stats.maximum,"scheduled cloud readback is finite and nonempty");
        require(SUCCEEDED(snapshotReads[n].inspect(snapshotStats)) && snapshotStats.valid() &&
            snapshotStats.hash==stats.hash && snapshotStats.pixels==stats.pixels &&
            snapshotStats.nonzeroPixels==stats.nonzeroPixels && snapshotStats.minimum==stats.minimum &&
            snapshotStats.maximum==stats.maximum,"owned cloud snapshot exactly matches scheduled output");
        expectedSnapshotStats[n]=snapshotStats;
    }
    for(const auto& ticket:tickets)
        require(SUCCEEDED(scheduler.release(ticket)) && !scheduler.output(ticket,0) &&
            scheduler.ready(ticket)==E_INVALIDARG,"released scheduled ticket becomes stale");
    for(const auto& snapshot:snapshots) require(snapshot.resource(0),"owned cloud snapshot survives scheduler release");
    require(!scheduler.inFlight() && !scheduler.poisoned(),"scheduler drained without poison");
    CloudFrameTicket retry;
    require(SUCCEEDED(scheduler.begin(frames[3],retry)) && retry.frame==103 &&
        retry.generation!=tickets[0].generation,"retry admitted after slot release");
    require(SUCCEEDED(scheduler.submit(retry)) && SUCCEEDED(scheduler.wait(retry,30000)) &&
        SUCCEEDED(scheduler.release(retry)),"reused scheduled slot completes");
    CloudCommandContext downstream;
    require(SUCCEEDED(downstream.create(device,queue.Get())),"create later snapshot consumer context");
    for(unsigned n=0;n<snapshots.size();++n) {
        CloudReadback laterRead;
        require(SUCCEEDED(downstream.begin()) &&
            SUCCEEDED(laterRead.create(device,snapshots[n].resource(0),frames[n].view.width,frames[n].view.height)) &&
            SUCCEEDED(laterRead.record(downstream.list(),snapshots[n].resource(0))) &&
            SUCCEEDED(downstream.submit()) && SUCCEEDED(downstream.wait(30000)),
            "consume owned cloud snapshot in a later command list");
        CloudReadbackStats laterStats;
        const auto& expected=expectedSnapshotStats[n];
        require(SUCCEEDED(laterRead.inspect(laterStats)) && laterStats.valid() &&
            laterStats.hash==expected.hash && laterStats.pixels==expected.pixels &&
            laterStats.nonzeroPixels==expected.nonzeroPixels && laterStats.minimum==expected.minimum &&
            laterStats.maximum==expected.maximum,
            "later D3D12 consumer retains exact snapshot after source slot release and reuse");
    }
    CloudPipelineConfig deferredConfig; deferredConfig.layout=CloudTargetLayout::ViewerHDR;
    deferredConfig.emissive=true; deferredConfig.blend=false;
    CloudFrameScheduler deferred;
    require(SUCCEEDED(deferred.create(device,queue.Get(),1,deferredConfig,initialA,initialB)),
        "create deferred-format cloud scheduler");
    CloudFrameTicket deferredTicket;
    require(SUCCEEDED(deferred.begin(frames[0],deferredTicket)),"record deferred-format cloud frame");
    ID3D12Resource* deferredSources[4]={};
    const DXGI_FORMAT deferredFormats[]={DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_R16G16B16A16_UNORM,DXGI_FORMAT_R16G16B16A16_FLOAT};
    for(unsigned n=0;n<4;++n) {
        deferredSources[n]=deferred.output(deferredTicket,n);
        require(deferredSources[n] && deferredSources[n]->GetDesc().Format==deferredFormats[n],
            "deferred cloud plane has the viewer format contract");
    }
    CloudOutputSnapshot rejectedDepth;
    ID3D12Resource* depthSource[]={deferred.output(deferredTicket,4)};
    require(depthSource[0] && rejectedDepth.create(device,depthSource,1)==E_INVALIDARG,
        "deferred cloud snapshot excludes depth ownership");
    CloudOutputSnapshot deferredSnapshot;
    require(SUCCEEDED(deferredSnapshot.create(device,deferredSources,4)) &&
        SUCCEEDED(deferredSnapshot.record(deferred.consumerCommands(deferredTicket),deferredSources,4)) &&
        deferredSnapshot.count()==4,"snapshot all four deferred cloud color planes");
    require(SUCCEEDED(deferred.submit(deferredTicket)) && SUCCEEDED(deferred.wait(deferredTicket,30000)) &&
        SUCCEEDED(deferred.release(deferredTicket)),"retire deferred cloud producer before later consumption");
    CloudCommandContext deferredConsumer;
    std::array<CloudReadback,4> deferredReads;
    require(SUCCEEDED(deferredConsumer.create(device,queue.Get())) && SUCCEEDED(deferredConsumer.begin()),
        "create deferred cloud later consumer");
    Config nativeSceneConfig{{frames[0].view.width,frames[0].view.height},
        {frames[0].view.width,frames[0].view.height}};
    const Id nativeSceneFence=reinterpret_cast<Id>(deferredConsumer.fence());
    Frame nativeSceneFrame{1,0,Reset::FirstFrame};
    CloudSceneFrame uninitializedScene,rejectedScene,nativeScene;
    const Config rejectedConfig{{1,1},{1,1}};
    require(uninitializedScene.record(deferredConsumer.list(),deferredSnapshot,nativeSceneFrame)==E_UNEXPECTED &&
        rejectedScene.create(nullptr,rejectedConfig,703,nativeSceneFence)==E_INVALIDARG &&
        SUCCEEDED(rejectedScene.create(device,rejectedConfig,703,nativeSceneFence)) &&
        rejectedScene.record(deferredConsumer.list(),deferredSnapshot,nativeSceneFrame)==E_INVALIDARG &&
        rejectedScene.poisoned() &&
        SUCCEEDED(nativeScene.create(device,nativeSceneConfig,701,nativeSceneFence)) &&
        nativeScene.create(device,nativeSceneConfig,701,nativeSceneFence)==E_UNEXPECTED &&
        SUCCEEDED(nativeScene.record(deferredConsumer.list(),deferredSnapshot,nativeSceneFrame)) &&
        nativeScene.finalColor() &&
        nativeScene.record(deferredConsumer.list(),deferredSnapshot,nativeSceneFrame)==E_UNEXPECTED,
        "production cloud scene owner validates, records once and fails closed");
    CloudReadback composedRead;
    require(SUCCEEDED(composedRead.create(device,nativeScene.finalColor(),frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(composedRead.record(deferredConsumer.list(),nativeScene.finalColor())),
        "record composed native HDR scene readback");
    for(unsigned n=0;n<deferredReads.size();++n)
        require(deferredSnapshot.resource(n) && deferredSnapshot.resource(n)->GetDesc().Format==deferredFormats[n] &&
            SUCCEEDED(deferredReads[n].create(device,deferredSnapshot.resource(n),frames[0].view.width,frames[0].view.height)) &&
            SUCCEEDED(deferredReads[n].record(deferredConsumer.list(),deferredSnapshot.resource(n))),
            "record format-neutral deferred cloud readback");
    require(nativeScene.seal(0)==E_INVALIDARG &&
        SUCCEEDED(nativeScene.seal(deferredConsumer.recordingValue())) &&
        SUCCEEDED(deferredConsumer.submit()) && SUCCEEDED(deferredConsumer.wait(30000)) &&
        nativeScene.retire(nativeSceneFence+1,deferredConsumer.submitted())==E_INVALIDARG &&
        SUCCEEDED(nativeScene.retire(nativeSceneFence,deferredConsumer.submitted())),
        "submit and retire the cloud composition through the native frame ordering contract");
    CloudReadbackStats emissiveStats;
    for(unsigned n=0;n<deferredReads.size();++n) {
        CloudReadbackStats stats;
        require(SUCCEEDED(deferredReads[n].inspect(stats)) && stats.pixels && stats.finite &&
            stats.pixels==std::uint64_t(frames[0].view.width)*frames[0].view.height &&
            stats.minimum>=0 && stats.maximum<=2 && (n!=3 || stats.nonzeroPixels),
            "deferred cloud color planes are finite and routed emissive output is nonempty");
        if(n==3) emissiveStats=stats;
    }
    CloudReadbackStats composedStats;
    require(SUCCEEDED(composedRead.inspect(composedStats)) && composedStats.valid() &&
        composedStats.hash==emissiveStats.hash && composedStats.pixels==emissiveStats.pixels &&
        composedStats.minimum==emissiveStats.minimum && composedStats.maximum==emissiveStats.maximum,
        "later D3D12 cloud emissive composition exactly populates native final HDR color");

    // Exercise the production whole-scene owner with all three slots resident
    // on one queue/fence. The queue gate proves that seal alone never permits
    // target/descriptor reuse; only fence retirement does.
    Com<ID3D12Fence> sceneFence,sceneGate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&sceneFence))) &&
        SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&sceneGate))),
        "create three-slot native scene fences");
    const Id sceneFenceIdentity=reinterpret_cast<Id>(sceneFence.Get());
    CloudSceneRing sceneRing;
    require(sceneRing.create(nullptr,nativeSceneConfig,3,801,sceneFenceIdentity)==E_INVALIDARG &&
        SUCCEEDED(sceneRing.create(device,nativeSceneConfig,3,801,sceneFenceIdentity)) &&
        sceneRing.create(device,nativeSceneConfig,3,801,sceneFenceIdentity)==E_UNEXPECTED,
        "create immutable three-slot native scene owner");
    std::array<Com<ID3D12CommandAllocator>,3> sceneAllocators;
    std::array<Com<ID3D12GraphicsCommandList>,3> sceneLists;
    std::array<Ticket,3> sceneTickets;
    std::array<CloudReadback,3> sceneReads,sceneDepthReads,sceneMotionReads;
    const auto sceneTransition=[](ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    };
    const Frame sceneFrames[]={
        {10,0,Reset::FirstFrame},{11,10,Reset::None},{12,11,Reset::None}};
    for(unsigned n=0;n<3;++n) {
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&sceneAllocators[n]))) &&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
                sceneAllocators[n].Get(),nullptr,IID_PPV_ARGS(&sceneLists[n]))) &&
            SUCCEEDED(sceneRing.record(n,sceneLists[n].Get(),deferredSnapshot,sceneFrames[n],sceneTickets[n])) &&
            sceneRing.finalColor(sceneTickets[n]) &&
            SUCCEEDED(sceneReads[n].create(device,sceneRing.finalColor(sceneTickets[n]),
                frames[0].view.width,frames[0].view.height)) &&
            SUCCEEDED(sceneReads[n].record(sceneLists[n].Get(),sceneRing.finalColor(sceneTickets[n]))),
            "record and seal one three-slot native scene frame");
        auto* sceneDepth=sceneRing.depth(sceneTickets[n]);
        auto* sceneMotion=sceneRing.motion(sceneTickets[n]);
        require(sceneDepth && sceneDepth->GetDesc().Format==DXGI_FORMAT_R32_TYPELESS &&
            sceneMotion && sceneMotion->GetDesc().Format==DXGI_FORMAT_R32G32_FLOAT,
            "native scene exposes deterministic depth and motion resources");
        sceneTransition(sceneLists[n].Get(),sceneDepth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        sceneTransition(sceneLists[n].Get(),sceneMotion,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(sceneDepthReads[n].create(device,sceneDepth,frames[0].view.width,frames[0].view.height)) &&
            SUCCEEDED(sceneDepthReads[n].record(sceneLists[n].Get(),sceneDepth)) &&
            SUCCEEDED(sceneMotionReads[n].create(device,sceneMotion,frames[0].view.width,frames[0].view.height)) &&
            SUCCEEDED(sceneMotionReads[n].record(sceneLists[n].Get(),sceneMotion)),
            "record native scene depth and motion initialization readbacks");
        sceneTransition(sceneLists[n].Get(),sceneDepth,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        sceneTransition(sceneLists[n].Get(),sceneMotion,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        require(SUCCEEDED(sceneRing.seal(sceneTickets[n],n+1)) && SUCCEEDED(sceneLists[n]->Close()),
            "seal one three-slot native scene frame after all consumers");
    }
    Ticket blockedSceneTicket;
    require(sceneRing.record(3,sceneLists[0].Get(),deferredSnapshot,sceneFrames[0],blockedSceneTicket)==E_INVALIDARG &&
        sceneRing.record(0,sceneLists[0].Get(),deferredSnapshot,sceneFrames[0],blockedSceneTicket)==E_PENDING &&
        sceneRing.retire(sceneFenceIdentity+1,0)==E_INVALIDARG &&
        SUCCEEDED(sceneRing.retire(sceneFenceIdentity,0)),
        "three-slot scene owner rejects bounds, busy reuse and foreign retirement");
    require(SUCCEEDED(queue->Wait(sceneGate.Get(),1)),"gate three-slot native scene queue");
    for(unsigned n=0;n<3;++n) {
        ID3D12CommandList* submitted[]={sceneLists[n].Get()};
        queue->ExecuteCommandLists(1,submitted);
        require(SUCCEEDED(queue->Signal(sceneFence.Get(),n+1)),"signal ordered native scene slot");
    }
    require(sceneRing.record(0,sceneLists[0].Get(),deferredSnapshot,sceneFrames[0],blockedSceneTicket)==E_PENDING &&
        SUCCEEDED(sceneGate->Signal(1)),"sealed scene slot stays unavailable while GPU is gated");
    const auto sceneWaitStart=GetTickCount64();
    while(sceneFence->GetCompletedValue()<3 && GetTickCount64()-sceneWaitStart<30000) Sleep(1);
    require(sceneFence->GetCompletedValue()>=3,"three-slot native scene GPU completion");
    for(unsigned n=0;n<3;++n) {
        CloudReadbackStats stats,depthStats,motionStats;
        require(SUCCEEDED(sceneReads[n].inspect(stats)) && stats.valid() &&
            stats.hash==emissiveStats.hash && stats.pixels==emissiveStats.pixels &&
            stats.minimum==emissiveStats.minimum && stats.maximum==emissiveStats.maximum,
            "three-slot native scene output exactly matches retained emissive input");
        require(SUCCEEDED(sceneDepthReads[n].inspect(depthStats)) && depthStats.finite &&
            depthStats.pixels==emissiveStats.pixels && depthStats.nonzeroPixels==depthStats.pixels &&
            depthStats.minimum==1.f && depthStats.maximum==1.f,
            "three-slot native scene depth initializes exactly to far plane");
        require(SUCCEEDED(sceneMotionReads[n].inspect(motionStats)) && motionStats.finite &&
            motionStats.pixels==emissiveStats.pixels && !motionStats.nonzeroPixels &&
            motionStats.minimum==0.f && motionStats.maximum==0.f,
            "three-slot native scene motion initializes exactly to zero");
    }
    require(SUCCEEDED(sceneRing.retire(sceneFenceIdentity,3)) &&
        !sceneRing.finalColor(sceneTickets[0]) && !sceneRing.finalColor(sceneTickets[1]) &&
        !sceneRing.finalColor(sceneTickets[2]),"retire all three native scene slots and stale tickets");

    Com<ID3D12CommandAllocator> reuseAllocator;
    Com<ID3D12GraphicsCommandList> reuseList;
    Ticket reusedSceneTicket;
    CloudReadback reusedSceneRead,reusedDepthRead,reusedMotionRead;
    const Frame reusedSceneFrame{13,12,Reset::None};
    SpecialSceneInput reusedSceneInput(reusedSceneFrame,
        {frames[0].view.width,frames[0].view.height});
    require(reusedSceneInput.add(SpecialSourceKind::SkyCloud,deferredSnapshot,13,
            {frames[0].view.width,frames[0].view.height}) &&
        reusedSceneInput.valid() && reusedSceneInput.coverage()==Sky,
        "bind one typed special source to its exact native scene frame and extent");
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&reuseAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            reuseAllocator.Get(),nullptr,IID_PPV_ARGS(&reuseList))) &&
        SUCCEEDED(sceneRing.record(0,reuseList.Get(),reusedSceneInput,reusedSceneTicket)) &&
        SUCCEEDED(reusedSceneRead.create(device,sceneRing.finalColor(reusedSceneTicket),
            frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(reusedSceneRead.record(reuseList.Get(),sceneRing.finalColor(reusedSceneTicket))),
        "re-record retired native scene slot with continuous frame history");
    auto* reusedDepth=sceneRing.depth(reusedSceneTicket);
    auto* reusedMotion=sceneRing.motion(reusedSceneTicket);
    sceneTransition(reuseList.Get(),reusedDepth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    sceneTransition(reuseList.Get(),reusedMotion,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(reusedDepthRead.create(device,reusedDepth,frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(reusedDepthRead.record(reuseList.Get(),reusedDepth)) &&
        SUCCEEDED(reusedMotionRead.create(device,reusedMotion,frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(reusedMotionRead.record(reuseList.Get(),reusedMotion)),
        "record reused native scene depth and motion readbacks");
    sceneTransition(reuseList.Get(),reusedDepth,D3D12_RESOURCE_STATE_COPY_SOURCE,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    sceneTransition(reuseList.Get(),reusedMotion,D3D12_RESOURCE_STATE_COPY_SOURCE,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(sceneRing.seal(reusedSceneTicket,4)) && SUCCEEDED(reuseList->Close()),
        "seal reused native scene slot after auxiliary consumers");
    ID3D12CommandList* reuseSubmitted[]={reuseList.Get()};
    queue->ExecuteCommandLists(1,reuseSubmitted);
    require(SUCCEEDED(queue->Signal(sceneFence.Get(),4)),"signal reused native scene slot");
    const auto reuseWaitStart=GetTickCount64();
    while(sceneFence->GetCompletedValue()<4 && GetTickCount64()-reuseWaitStart<30000) Sleep(1);
    CloudReadbackStats reusedSceneStats,reusedDepthStats,reusedMotionStats;
    require(sceneFence->GetCompletedValue()>=4 && SUCCEEDED(reusedSceneRead.inspect(reusedSceneStats)) &&
        reusedSceneStats.valid() && reusedSceneStats.hash==emissiveStats.hash &&
        SUCCEEDED(reusedDepthRead.inspect(reusedDepthStats)) && reusedDepthStats.finite &&
        reusedDepthStats.nonzeroPixels==reusedDepthStats.pixels &&
        reusedDepthStats.minimum==1.f && reusedDepthStats.maximum==1.f &&
        SUCCEEDED(reusedMotionRead.inspect(reusedMotionStats)) && reusedMotionStats.finite &&
        !reusedMotionStats.nonzeroPixels && reusedMotionStats.minimum==0.f && reusedMotionStats.maximum==0.f &&
        SUCCEEDED(sceneRing.retire(sceneFenceIdentity,4)) && !sceneRing.poisoned(),
        "reused native scene slot clears color/depth/motion exactly and retires cleanly");

    // The production scene owner now exposes one explicit temporal-resolve
    // boundary. The probe delegates to the exact copy reference while proving
    // that frame metadata and the caller's future submission reservation cross
    // that boundary unchanged.
    struct ProbeSceneResolver final : SceneResolver
    {
        CopySceneResolver reference;
        unsigned calls=0;
        Id reservation=0;
        Frame frame{};
        Config config{};
        HRESULT record(ID3D12GraphicsCommandList* list,Targets& targets,
            Config requested,Frame current,Id reserved) override
        {
            ++calls; reservation=reserved; frame=current; config=requested;
            return reference.record(list,targets,requested,current,reserved);
        }
    } probeResolver;
    Com<ID3D12CommandAllocator> resolvedAllocator;
    Com<ID3D12GraphicsCommandList> resolvedList;
    Ticket resolvedTicket;
    CloudReadback resolvedRead;
    const Frame resolvedFrame{14,13,Reset::None};
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&resolvedAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            resolvedAllocator.Get(),nullptr,IID_PPV_ARGS(&resolvedList))) &&
        sceneRing.recordResolved(0,resolvedList.Get(),deferredSnapshot,resolvedFrame,
            probeResolver,5,resolvedTicket)==S_OK && probeResolver.calls==1 &&
        probeResolver.reservation==5 && probeResolver.frame.number==14 &&
        probeResolver.config.render.width==nativeSceneConfig.render.width &&
        SUCCEEDED(resolvedRead.create(device,sceneRing.finalColor(resolvedTicket),
            frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(resolvedRead.record(resolvedList.Get(),sceneRing.finalColor(resolvedTicket))) &&
        SUCCEEDED(sceneRing.seal(resolvedTicket,5)) && SUCCEEDED(resolvedList->Close()),
        "route native scene metadata and reservation through an explicit resolver boundary");
    ID3D12CommandList* resolvedSubmitted[]={resolvedList.Get()};
    queue->ExecuteCommandLists(1,resolvedSubmitted);
    require(SUCCEEDED(queue->Signal(sceneFence.Get(),5)),"signal explicitly resolved native scene");
    const auto resolvedWaitStart=GetTickCount64();
    while(sceneFence->GetCompletedValue()<5 && GetTickCount64()-resolvedWaitStart<30000) Sleep(1);
    CloudReadbackStats resolvedStats;
    require(sceneFence->GetCompletedValue()>=5 && SUCCEEDED(resolvedRead.inspect(resolvedStats)) &&
        resolvedStats.valid() && resolvedStats.hash==emissiveStats.hash &&
        SUCCEEDED(sceneRing.retire(sceneFenceIdentity,5)) && !sceneRing.poisoned(),
        "explicit reference resolver preserves exact native HDR output and retires normally");

    // Scaling is allocation-valid but must never fall back to the 1:1 copy
    // resolver. A temporal implementation is mandatory and any failure after
    // scene recording poisons this epoch because command contents are uncertain.
    const Config scaledSceneConfig{nativeSceneConfig.render,
        {nativeSceneConfig.output.width*2,nativeSceneConfig.output.height*2}};
    CloudSceneRing scaledSceneRing;
    Com<ID3D12CommandAllocator> scaledAllocator;
    Com<ID3D12GraphicsCommandList> scaledList;
    Ticket scaledTicket;
    require(SUCCEEDED(scaledSceneRing.create(device,scaledSceneConfig,1,901,sceneFenceIdentity+1)) &&
        SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&scaledAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            scaledAllocator.Get(),nullptr,IID_PPV_ARGS(&scaledList))) &&
        scaledSceneRing.recordResolved(0,scaledList.Get(),deferredSnapshot,
            {1,0,Reset::FirstFrame},probeResolver,0,scaledTicket)==E_INVALIDARG &&
        !scaledSceneRing.poisoned() &&
        scaledSceneRing.record(0,scaledList.Get(),deferredSnapshot,
            {1,0,Reset::FirstFrame},scaledTicket)==E_INVALIDARG &&
        scaledSceneRing.poisoned(),
        "scaled native scene requires an explicit resolver and copy fallback fails closed");

    // The production resolver path must use the same future value for scene
    // admission, resolver recording, queue execution and final retirement.
    // This queue has no private fence and therefore cannot accidentally claim
    // a DLSS history frame complete at producer-ready time.
    struct QueueProbeSceneResolver final : SceneResolver
    {
        CopySceneResolver reference;
        std::array<Id,4> reservations{};
        std::array<Frame,4> frames{};
        unsigned calls=0;
        HRESULT record(ID3D12GraphicsCommandList* list,Targets& targets,
            Config config,Frame frame,Id reservation) override
        {
            if(calls<reservations.size()) {
                reservations[calls]=reservation;
                frames[calls]=frame;
            }
            ++calls;
            return reference.record(list,targets,config,frame,reservation);
        }
    } queueResolver;
    Submission unresolvedTimeline,resolvedTimeline;
    ResolvedSceneQueue resolvedQueue;
    require(resolvedQueue.create(device,unresolvedTimeline,queueResolver,nativeSceneConfig,3)==E_INVALIDARG &&
        SUCCEEDED(resolvedTimeline.create(device,queue.Get())) &&
        SUCCEEDED(resolvedQueue.create(device,resolvedTimeline,queueResolver,nativeSceneConfig,3)) &&
        resolvedQueue.create(device,resolvedTimeline,queueResolver,nativeSceneConfig,3)==E_UNEXPECTED,
        "create one immutable resolver queue on an initialized unused Submission epoch");
    std::array<ResolvedSceneSubmission,3> resolvedScenes;
    std::array<CloudReadback,3> resolvedQueueReads;
    Com<ID3D12Fence> resolvedQueueGate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,
            IID_PPV_ARGS(&resolvedQueueGate))) &&
        SUCCEEDED(queue->Wait(resolvedQueueGate.Get(),1)),
        "gate Submission-backed resolved scene execution");
    const Frame resolvedQueueFrames[]={
        {30,0,Reset::FirstFrame},{31,30,Reset::None},{32,31,Reset::None}};
    for(unsigned n=0;n<3;++n) {
        require(SUCCEEDED(resolvedQueue.begin(deferredSnapshot,resolvedQueueFrames[n],resolvedScenes[n])) &&
            resolvedScenes[n].reservation==n+1 && queueResolver.reservations[n]==n+1 &&
            queueResolver.frames[n].number==resolvedQueueFrames[n].number &&
            resolvedScenes[n].renderExtent.width==nativeSceneConfig.render.width &&
            resolvedScenes[n].outputExtent.width==nativeSceneConfig.output.width &&
            SUCCEEDED(resolvedQueueReads[n].create(device,resolvedQueue.finalColor(resolvedScenes[n]),
                frames[0].view.width,frames[0].view.height)) &&
            SUCCEEDED(resolvedQueueReads[n].record(resolvedQueue.commands(resolvedScenes[n]),
                resolvedQueue.finalColor(resolvedScenes[n]))),
            "reserve and record one Submission-backed resolved scene frame");
        if(!n) {
            ResolvedSceneSubmission premature;
            require(resolvedQueue.begin(deferredSnapshot,resolvedQueueFrames[1],premature)==E_PENDING,
                "temporal queue requires prior recording submission before next admission");
        }
        require(SUCCEEDED(resolvedQueue.submit(resolvedScenes[n])),
            "submit one ordered resolved scene reservation");
    }
    ResolvedSceneSubmission resolvedQueueBlocked;
    require(resolvedQueue.begin(deferredSnapshot,{33,32,Reset::None},resolvedQueueBlocked)==E_PENDING &&
        resolvedTimeline.lastSubmitted()==3 && resolvedTimeline.lastRetirementSignal()==3,
        "resolved scene queue permits three submitted frames and enforces bounded backpressure");
    require(SUCCEEDED(resolvedQueueGate->Signal(1)),
        "release Submission-backed resolved scene execution");
    for(unsigned n=0;n<3;++n) {
        require(SUCCEEDED(resolvedQueue.wait(resolvedScenes[n],30000)),
            "wait for final resolved scene retirement");
        CloudReadbackStats stats;
        require(SUCCEEDED(resolvedQueueReads[n].inspect(stats)) && stats.valid() &&
            stats.hash==emissiveStats.hash && SUCCEEDED(resolvedQueue.release(resolvedScenes[n])),
            "Submission-backed reference resolve is exact and releases only after retirement");
    }
    const Frame resolvedQueueReuseFrame{33,32,Reset::None};
    SpecialSceneInput resolvedQueueInput(resolvedQueueReuseFrame,
        {nativeSceneConfig.render.width,nativeSceneConfig.render.height});
    ResolvedSceneSubmission resolvedQueueReuse;
    ResolvedSceneRecording resolvedQueueRecording;
    CloudReadback resolvedQueueReuseRead;
    require(resolvedQueueInput.add(SpecialSourceKind::SkyCloud,deferredSnapshot,33,
            {nativeSceneConfig.render.width,nativeSceneConfig.render.height}) &&
        SUCCEEDED(resolvedQueue.begin(resolvedQueueInput,resolvedQueueReuse)) &&
        resolvedQueueReuse.reservation==4 && resolvedQueueReuse.typed &&
        resolvedQueueReuse.coverage==Sky && queueResolver.calls==4 &&
        queueResolver.reservations[3]==4 &&
        SUCCEEDED(resolvedQueue.recording(resolvedQueueReuse,resolvedQueueRecording)) &&
        resolvedQueueRecording.valid() &&
        SUCCEEDED(resolvedQueueReuseRead.create(device,resolvedQueueRecording.finalColor,
            frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(resolvedQueueReuseRead.record(resolvedQueueRecording.commands,
            resolvedQueueRecording.finalColor)) &&
        SUCCEEDED(resolvedQueue.submit(resolvedQueueReuse)) &&
        SUCCEEDED(resolvedQueue.wait(resolvedQueueReuse,30000)),
        "reuse a retired resolved slot with typed source metadata and reservation four");
    CloudReadbackStats resolvedQueueReuseStats;
    require(SUCCEEDED(resolvedQueueReuseRead.inspect(resolvedQueueReuseStats)) &&
        resolvedQueueReuseStats.valid() && resolvedQueueReuseStats.hash==emissiveStats.hash &&
        SUCCEEDED(resolvedQueue.release(resolvedQueueReuse)) && !resolvedQueue.inFlight() &&
        !resolvedQueue.poisoned(),
        "resolved scene queue retires and reuses one Submission epoch");

    // A presentation consumer is a later command list, not producer-ready
    // work. Hold one exact lease open, tonemap the resolved RGBA16F scene into
    // private RGBA8, append readback on the same direct queue, and publish
    // final retirement only afterwards.
    const Frame presentationFrame{34,33,Reset::None};
    ResolvedSceneSubmission presentationScene;
    ResolvedSceneRecording presentationRecording;
    require(SUCCEEDED(resolvedQueue.begin(deferredSnapshot,presentationFrame,presentationScene)) &&
        presentationScene.reservation==5 &&
        SUCCEEDED(resolvedQueue.recording(presentationScene,presentationRecording)),
        "record resolved scene for later presentation consumer");
    SdrPresentConsumer presentationOwner;
    Com<ID3D12CommandAllocator> presentationAllocator;
    Com<ID3D12GraphicsCommandList> presentationList;
    CloudReadback presentationSourceRead,presentationRead;
    require(SUCCEEDED(presentationSourceRead.create(device,presentationRecording.finalColor,
            frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(presentationSourceRead.record(presentationRecording.commands,
            presentationRecording.finalColor)) &&
        SUCCEEDED(presentationOwner.create(device,
            {frames[0].view.width,frames[0].view.height})) &&
        SUCCEEDED(presentationOwner.record(presentationRecording.finalColor)) &&
        SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&presentationAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            presentationAllocator.Get(),nullptr,IID_PPV_ARGS(&presentationList))) &&
        SUCCEEDED(presentationRead.create(device,presentationOwner.target(),
            frames[0].view.width,frames[0].view.height)),
        "create private later SDR presentation and readback owners");
    require(SUCCEEDED(presentationRead.record(presentationList.Get(),presentationOwner.target())) &&
        SUCCEEDED(presentationList->Close()),
        "record private SDR presentation readback in a third command list");
    Com<ID3D12Fence> presentationGate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,
            IID_PPV_ARGS(&presentationGate))) &&
        SUCCEEDED(queue->Wait(presentationGate.Get(),1)),
        "block resolved scene producer before presentation handoff");
    ResolvedSceneConsumer presentationConsumer;
    require(SUCCEEDED(resolvedQueue.submitForConsumers(presentationScene,presentationConsumer)) &&
        presentationConsumer.valid() && presentationConsumer.reservation==5 &&
        resolvedQueue.openConsumers()==1 && resolvedQueue.ready(presentationScene)==E_PENDING &&
        resolvedQueue.release(presentationScene)==E_PENDING,
        "producer remains owned while exact presentation lease is open");
    ResolvedSceneSubmission presentationBlocked;
    require(resolvedQueue.begin(deferredSnapshot,{35,34,Reset::None},presentationBlocked)==E_PENDING &&
        !presentationBlocked.owner,
        "open presentation lease blocks later temporal admission");
    ResolvedSceneConsumer stalePresentation=presentationConsumer;
    ++stalePresentation.token;
    require(resolvedQueue.appendConsumer(stalePresentation,presentationList.Get())==E_INVALIDARG &&
        resolvedQueue.finishConsumers(stalePresentation)==E_INVALIDARG &&
        resolvedQueue.appendConsumer(presentationConsumer,nullptr)==E_INVALIDARG &&
        !resolvedQueue.poisoned(),
        "stale lease and missing consumer list fail without poisoning submitted work");
    require(SUCCEEDED(resolvedQueue.appendConsumer(presentationConsumer,
            presentationOwner.commands())) &&
        SUCCEEDED(resolvedQueue.appendConsumer(presentationConsumer,presentationList.Get())),
        "append exact SDR presentation and readback consumers on producer queue");
    Id presentationRetired=99;
    require(SUCCEEDED(resolvedTimeline.retired(presentationRetired)) &&
        presentationRetired==4 && resolvedQueue.ready(presentationScene)==E_PENDING,
        "producer-ready and queued presentation are not final retirement");
    require(SUCCEEDED(resolvedQueue.finishConsumers(presentationConsumer)) &&
        resolvedQueue.openConsumers()==0 &&
        resolvedQueue.appendConsumer(presentationConsumer,presentationList.Get())==E_INVALIDARG &&
        resolvedQueue.finishConsumers(presentationConsumer)==E_INVALIDARG,
        "presentation publishes final retirement exactly once after queueing");
    require(SUCCEEDED(presentationGate->Signal(1)) &&
        SUCCEEDED(resolvedQueue.wait(presentationScene,30000)),
        "presentation retirement follows blocked producer and later consumer");
    CloudReadbackStats presentationStats;
    CloudSdrReadbackStats presentationParity;
    require(SUCCEEDED(presentationRead.inspect(presentationStats)) &&
        presentationStats.valid() && presentationStats.minimum>=0.f &&
        presentationStats.maximum<=1.f &&
        SUCCEEDED(CloudReadback::inspectSdrToneMap(presentationSourceRead,
            presentationRead,presentationParity)) && presentationParity.valid() &&
        SUCCEEDED(resolvedQueue.release(presentationScene)) && !resolvedQueue.inFlight() &&
        !resolvedQueue.poisoned() && SUCCEEDED(resolvedTimeline.stopAndDrain()) &&
        SUCCEEDED(resolvedTimeline.stoppedAndDrained()),
        "later SDR presentation matches CPU oracle and terminal epoch drain is clean");
    std::cout<<"[PASS] Resolved-scene presentation handoff: RGBA16F to RGBA8 SDR consumer, independent CPU oracle max="
        <<presentationParity.maximumError<<", same-queue exact lease, restored source state, delayed retirement, blocked queue, stale/duplicate guards and no GL/D3D11/NGX"<<std::endl;

    CloudSceneQueue sceneQueue;
    require(sceneQueue.create(nullptr,queue.Get(),nativeSceneConfig,3)==E_INVALIDARG &&
        SUCCEEDED(sceneQueue.create(device,queue.Get(),nativeSceneConfig,3)) &&
        sceneQueue.create(device,queue.Get(),nativeSceneConfig,3)==E_UNEXPECTED,
        "create immutable three-slot native scene submission queue");
    std::array<CloudSceneSubmission,3> queuedScenes;
    std::array<CloudReadback,3> queuedSceneReads;
    const Frame queuedFrames[]={
        {20,0,Reset::FirstFrame},{21,20,Reset::None},{22,21,Reset::None}};
    for(unsigned n=0;n<3;++n) {
        const HRESULT begun=sceneQueue.begin(deferredSnapshot,queuedFrames[n],queuedScenes[n]);
        if(FAILED(begun)) std::cerr<<"Native scene queue begin failed slot="<<n<<" hr=0x"<<
            std::hex<<begun<<std::dec<<std::endl;
        require(SUCCEEDED(begun),"begin one native scene queue slot");
        auto* commands=sceneQueue.commands(queuedScenes[n]);
        auto* color=sceneQueue.finalColor(queuedScenes[n]);
        require(commands && color,"access recording native scene queue resources");
        const HRESULT created=queuedSceneReads[n].create(device,color,
            frames[0].view.width,frames[0].view.height);
        require(SUCCEEDED(created),"create native scene queue readback");
        const HRESULT recorded=queuedSceneReads[n].record(commands,color);
        require(SUCCEEDED(recorded),"append native scene queue readback");
        if(!n) require(SUCCEEDED(sceneQueue.submit(queuedScenes[n])),
            "submit native scene queue reset frame before continuous admission");
    }
    CloudSceneSubmission fullQueueTicket;
    const Frame queuedFourth{23,22,Reset::None};
    require(sceneQueue.submit(queuedScenes[2])==E_PENDING &&
        SUCCEEDED(sceneQueue.submit(queuedScenes[1])) &&
        SUCCEEDED(sceneQueue.submit(queuedScenes[2])) &&
        sceneQueue.begin(deferredSnapshot,queuedFourth,fullQueueTicket)==E_PENDING,
        "native scene queue enforces ordered submit and three-slot backpressure");
    for(unsigned n=0;n<3;++n) {
        require(SUCCEEDED(sceneQueue.wait(queuedScenes[n],30000)),"wait native scene queue slot");
        CloudReadbackStats stats;
        require(SUCCEEDED(queuedSceneReads[n].inspect(stats)) && stats.valid() &&
            stats.hash==emissiveStats.hash && SUCCEEDED(sceneQueue.release(queuedScenes[n])),
            "native scene queue output is exact and releases after completion");
    }
    CloudReadback queuedReuseRead;
    require(!sceneQueue.inFlight() && SUCCEEDED(sceneQueue.begin(deferredSnapshot,queuedFourth,fullQueueTicket)) &&
        SUCCEEDED(queuedReuseRead.create(device,sceneQueue.finalColor(fullQueueTicket),
            frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(queuedReuseRead.record(sceneQueue.commands(fullQueueTicket),
            sceneQueue.finalColor(fullQueueTicket))) &&
        SUCCEEDED(sceneQueue.submit(fullQueueTicket)) && SUCCEEDED(sceneQueue.wait(fullQueueTicket,30000)),
        "native scene queue reuses a retired command/target slot");
    CloudReadbackStats queuedReuseStats;
    require(SUCCEEDED(queuedReuseRead.inspect(queuedReuseStats)) && queuedReuseStats.valid() &&
        queuedReuseStats.hash==emissiveStats.hash && SUCCEEDED(sceneQueue.release(fullQueueTicket)) &&
        !sceneQueue.inFlight() && !sceneQueue.poisoned(),
        "reused native scene queue slot is exact and drains cleanly");
    CloudSceneSubmission layeredQueueTicket;
    CloudReadback layeredQueueRead;
    const Frame layeredQueueFrame{24,23,Reset::None};
    const Extent layeredExtent{frames[0].view.width,frames[0].view.height};
    SpecialSceneInput emptyInput;
    SpecialSceneInput staleInput(layeredQueueFrame,layeredExtent);
    SpecialSceneInput wrongExtentInput(layeredQueueFrame,{layeredExtent.width+1,layeredExtent.height});
    SpecialSceneInput reversedInput(layeredQueueFrame,layeredExtent);
    SpecialSceneInput duplicateInput(layeredQueueFrame,layeredExtent);
    SpecialSceneInput completeSkyInput(layeredQueueFrame,layeredExtent);
    SpecialSceneInput lateStarInput(layeredQueueFrame,layeredExtent);
    SpecialSceneInput duplicateStarInput(layeredQueueFrame,layeredExtent);
    require(sceneQueue.begin(emptyInput,layeredQueueTicket)==E_INVALIDARG &&
        !staleInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,23,layeredExtent) &&
        !wrongExtentInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,24,
            {layeredExtent.width+1,layeredExtent.height}) &&
        reversedInput.add(SpecialSourceKind::SkyCloud,deferredSnapshot,24,layeredExtent) &&
        !reversedInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,24,layeredExtent) &&
        duplicateInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,24,layeredExtent) &&
        !duplicateInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,24,layeredExtent) &&
        completeSkyInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,24,layeredExtent) &&
        completeSkyInput.add(SpecialSourceKind::SkyStar,deferredSnapshot,24,layeredExtent) &&
        completeSkyInput.add(SpecialSourceKind::SkyCloud,deferredSnapshot,24,layeredExtent) &&
        completeSkyInput.completeSky() &&
        lateStarInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,24,layeredExtent) &&
        lateStarInput.add(SpecialSourceKind::SkyCloud,deferredSnapshot,24,layeredExtent) &&
        !lateStarInput.add(SpecialSourceKind::SkyStar,deferredSnapshot,24,layeredExtent) &&
        duplicateStarInput.add(SpecialSourceKind::SkyStar,deferredSnapshot,24,layeredExtent) &&
        !duplicateStarInput.add(SpecialSourceKind::SkyStar,deferredSnapshot,24,layeredExtent),
        "reject empty, stale, wrong-extent, reversed and duplicate special-source inputs");
    SpecialSceneInput layeredInput(layeredQueueFrame,layeredExtent);
    AdmissionInput specialAdmission;
    specialAdmission.frame=24; specialAdmission.config=nativeSceneConfig;
    specialAdmission.supported=Opaque;
    AdmissionInput staleAdmission=specialAdmission; staleAdmission.frame=23;
    require(layeredInput.add(SpecialSourceKind::SkyHaze,deferredSnapshot,24,layeredExtent) &&
        layeredInput.add(SpecialSourceKind::SkyCloud,deferredSnapshot,24,layeredExtent) &&
        layeredInput.completeSkyPair() && layeredInput.coverage()==Sky &&
        !layeredInput.apply(staleAdmission) && staleAdmission.supported==Opaque &&
        layeredInput.apply(specialAdmission) && specialAdmission.supported==(Opaque|Sky) &&
        !specialAdmission.inventoryComplete && !specialAdmission.resourcesReady &&
        SUCCEEDED(sceneQueue.begin(layeredInput,layeredQueueTicket)) &&
        layeredQueueTicket.typed && layeredQueueTicket.frame.number==24 &&
        layeredQueueTicket.extent.width==layeredExtent.width &&
        layeredQueueTicket.extent.height==layeredExtent.height && layeredQueueTicket.coverage==Sky,
        "typed special scene input publishes conservative ticket metadata");
    SpecialSceneRecording layeredRecording;
    CloudSceneSubmission foreignLayeredTicket=layeredQueueTicket;
    ++foreignLayeredTicket.generation;
    require(sceneQueue.recording(foreignLayeredTicket,layeredRecording)==E_INVALIDARG &&
        !layeredRecording.valid() &&
        SUCCEEDED(sceneQueue.recording(layeredQueueTicket,layeredRecording)) &&
        layeredRecording.valid() && layeredRecording.submission.typed &&
        layeredRecording.submission.coverage==Sky &&
        layeredRecording.submission.frame.number==24 &&
        SUCCEEDED(layeredQueueRead.create(device,layeredRecording.finalColor,
            frames[0].view.width,frames[0].view.height)) &&
        SUCCEEDED(layeredQueueRead.record(layeredRecording.commands,layeredRecording.finalColor)),
        "publish one coherent recording-only view for the special scene consumer");
    require(SUCCEEDED(sceneQueue.submit(layeredQueueTicket)) &&
        sceneQueue.recording(layeredQueueTicket,layeredRecording)==E_PENDING &&
        !layeredRecording.valid() &&
        SUCCEEDED(sceneQueue.wait(layeredQueueTicket,30000)),
        "special scene recording view closes at submission and the queue completes");
    CloudReadbackStats layeredQueueStats;
    CloudAdditiveReadbackStats layeredAdditiveStats;
    require(SUCCEEDED(layeredQueueRead.inspect(layeredQueueStats)) && layeredQueueStats.valid() &&
        SUCCEEDED(CloudReadback::inspectAdditiveRgb(deferredReads[3],deferredReads[3],
            layeredQueueRead,layeredAdditiveStats)) && layeredAdditiveStats.valid() &&
        layeredQueueStats.pixels==emissiveStats.pixels &&
        layeredQueueStats.nonzeroPixels==emissiveStats.nonzeroPixels &&
        std::abs(layeredQueueStats.minimum-emissiveStats.minimum*2.f)<.001f &&
        std::abs(layeredQueueStats.maximum-emissiveStats.maximum*2.f)<.001f &&
        layeredQueueStats.hash!=emissiveStats.hash &&
        SUCCEEDED(sceneQueue.release(layeredQueueTicket)) && !sceneQueue.inFlight() &&
        !sceneQueue.poisoned(),
        "native scene queue preserves exact multi-layer descriptors and HDR accumulation");

    // Transfer a retired producer generation into a move-only frame package.
    // The package, rather than the original renderer owners, must keep every
    // source alive through the later scene consumer.
    CloudCommandContext transfer;
    CloudOutputSnapshot transferredHaze,transferredCloud;
    ID3D12Resource* transferSources[4]={};
    for(unsigned n=0;n<4;++n) transferSources[n]=deferredSnapshot.resource(n);
    require(SUCCEEDED(transfer.create(device,queue.Get())) && SUCCEEDED(transfer.begin()) &&
        SUCCEEDED(transferredHaze.create(device,transferSources,4)) &&
        SUCCEEDED(transferredHaze.record(transfer.list(),transferSources,4)) &&
        SUCCEEDED(transferredCloud.create(device,transferSources,4)) &&
        SUCCEEDED(transferredCloud.record(transfer.list(),transferSources,4)) &&
        SUCCEEDED(transfer.submit()) && SUCCEEDED(transfer.wait(30000)),
        "retire two private special-scene transfer snapshots");
    const Frame ownedFrame{25,24,Reset::None};
    SpecialSceneFrameOwner ownedSources(ownedFrame,layeredExtent);
    require(!ownedSources.adopt(SpecialSourceKind::SkyHaze,std::move(transferredHaze),24,
                layeredExtent) && transferredHaze.resource(0) &&
        ownedSources.adopt(SpecialSourceKind::SkyHaze,std::move(transferredHaze),25,
                layeredExtent) && !transferredHaze.resource(0) && !transferredHaze.count() &&
        !ownedSources.adopt(SpecialSourceKind::SkyHaze,std::move(transferredCloud),25,
                layeredExtent) && transferredCloud.resource(0) &&
        ownedSources.adopt(SpecialSourceKind::SkyCloud,std::move(transferredCloud),25,
                layeredExtent) && !transferredCloud.resource(0) && !transferredCloud.count() &&
        ownedSources.count()==2 && ownedSources.valid() &&
        ownedSources.snapshot(SpecialSourceKind::SkyHaze) &&
        ownedSources.snapshot(SpecialSourceKind::SkyCloud),
        "special-scene ownership transfer is ordered, transactional and empties producers");
    auto ownedInput=ownedSources.input();
    auto retimedOwnedInput=ownedSources.input({25,0,Reset::CameraCut});
    auto wrongFrameOwnedInput=ownedSources.input({26,25,Reset::None});
    deferredSnapshot={};
    CloudSceneSubmission ownedTicket;
    CloudReadback ownedRead;
    require(ownedInput.completeSkyPair() && retimedOwnedInput.completeSkyPair() &&
        retimedOwnedInput.frame().previous==0 &&
        retimedOwnedInput.frame().reset==Reset::CameraCut && !wrongFrameOwnedInput.valid() &&
        SUCCEEDED(sceneQueue.begin(ownedInput,ownedTicket)) &&
        SUCCEEDED(ownedRead.create(device,sceneQueue.finalColor(ownedTicket),
            layeredExtent.width,layeredExtent.height)) &&
        SUCCEEDED(ownedRead.record(sceneQueue.commands(ownedTicket),
            sceneQueue.finalColor(ownedTicket))) &&
        SUCCEEDED(sceneQueue.submit(ownedTicket)) && SUCCEEDED(sceneQueue.wait(ownedTicket,30000)),
        "moved special-scene package survives original producer release");
    CloudReadbackStats ownedStats;
    CloudAdditiveReadbackStats ownedAdditive;
    require(SUCCEEDED(ownedRead.inspect(ownedStats)) && ownedStats.valid() &&
        SUCCEEDED(CloudReadback::inspectAdditiveRgb(deferredReads[3],deferredReads[3],
            ownedRead,ownedAdditive)) && ownedAdditive.valid() &&
        ownedStats.hash==layeredQueueStats.hash &&
        SUCCEEDED(sceneQueue.release(ownedTicket)) && !sceneQueue.inFlight() &&
        !sceneQueue.poisoned(),
        "later scene consumer retires before moved special-scene package release");
    std::cout<<"[PASS] Native cloud scheduler: ordered admission, three cloud frames, exact owned snapshots, move-only special-scene frame transfer, later D3D12 consumption, four deferred viewer planes, native HDR composition through one-frame and reusable three-slot Scene/Resolve/Compose owners, explicit temporal resolver and Submission-backed retirement boundaries, retry, completion and stale/foreign guards"<<std::endl;
}
inline void runCloudRendererImages(ID3D12Device* device,ID3D12CommandQueue* queue,const SkyReplay& replay)
{
    runCloudFrameAdapter(replay);
    unsigned cases=0;
    for(auto format:{CloudTargetLayout::FloatDiagnostic,CloudTargetLayout::ViewerHDR,CloudTargetLayout::ViewerLDR})
    for(bool emissive:{false,true}) {
        CloudPipelineConfig config; config.layout=format; config.emissive=emissive; config.depth=emissive;
        CloudRenderer renderer;
        D3D12_COMMAND_QUEUE_DESC queueDesc={}; queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
        Com<ID3D12CommandQueue> renderQueue;
        require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&renderQueue))),"isolated composed renderer queue");
        const auto& initialA=*replay.sample.textures[3]; const auto& initialB=*replay.sample.textures[4];
        require(renderer.submit()==E_UNEXPECTED && renderer.ready()==E_UNEXPECTED && renderer.wait(0)==E_UNEXPECTED && !renderer.output(0),"uninitialized renderer rejected");
        require(SUCCEEDED(renderer.create(device,renderQueue.Get(),config,initialA,initialB)),"composed cloud renderer creation");
        require(renderer.create(device,queue,config,initialA,initialB)==E_UNEXPECTED,"renderer immutable creation");
        CloudFrameView view; view.clear={.1f,.2f,.3f,.4f};
        const auto matrix=cloudReplayMatrix(replay);
        for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) view.transform[r*4+c]=matrix[c*4+r];
        require(renderer.record(view,initialA,initialB,replay.dome,*replay.sample.effectiveUniforms)==E_INVALIDARG && !renderer.output(0),"invalid renderer extent rejected");
        std::vector<float> previousImage;
        for(unsigned frame=0;frame<4;++frame) {
            auto current=replay;
            if(frame==1 || frame==2) for(auto& mip:current.sample.textures[3]->mips)
                for(std::size_t n=0;n<mip.bytes.size();n+=4) mip.bytes[n]=255-mip.bytes[n];
            if(frame==1 || frame==2) for(unsigned n=0;n<current.sample.effectiveUniforms->fields.size();++n)
                if(std::strcmp(skyUniformDefinitions[n].name,"cloud_color")==0)
                    for(unsigned c=0;c<3;++c) current.sample.effectiveUniforms->fields[n].values[c]*=.4f;
            if(frame==2) {
                current.sample.projection[8]+=.03f;
                for(auto& segment:current.dome) for(auto& vertex:segment.vertices) vertex.uv[0]+=.17f;
            }
            const auto frameMatrix=cloudReplayMatrix(current);
            for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) view.transform[r*4+c]=frameMatrix[c*4+r];
            const auto& a=*current.sample.textures[3]; const auto& b=*current.sample.textures[4];
            view.width=frame==2?131:128; view.height=frame==2?69:67; view.topPadding=view.height&1;
            if(frame==0) {
                auto wrongSampler=b; wrongSampler.filter=b.filter==SkyTextureFilter::Point?SkyTextureFilter::Linear:SkyTextureFilter::Point;
                require(renderer.record(view,a,wrongSampler,current.dome,*current.sample.effectiveUniforms)==E_INVALIDARG && renderer.submit()==E_UNEXPECTED,"renderer rejects changed immutable sampler");
            }
            if(frame==1) {
                SkyUniformSnapshot missingUniforms;
                require(renderer.record(view,a,b,current.dome,missingUniforms)==E_INVALIDARG && !renderer.output(0) && renderer.ready()==E_UNEXPECTED && renderer.submit()==E_UNEXPECTED,"missing uniforms reject stale completed output");
            }
            require(SUCCEEDED(renderer.record(view,a,b,current.dome,*current.sample.effectiveUniforms)),"composed cloud frame recording");
            require(renderer.record(view,a,b,current.dome,*current.sample.effectiveUniforms)==E_UNEXPECTED,"composed renderer duplicate recording guard");
            const auto planes=config.targets()+(config.depth?1u:0u);
            require(!renderer.output(planes),"composed renderer output bounds");
            Readback read[5];
            for(unsigned n=0;n<planes;++n) { read[n].create(device,renderer.output(n)); read[n].copy(renderer.readbackCommands(),renderer.output(n)); }
            require(renderer.ready()==E_UNEXPECTED && renderer.wait(0)==E_UNEXPECTED,"recording is not completed output");
            if(frame==0) {
                Com<ID3D12Fence> gate;
                require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"composed queue gate");
                require(SUCCEEDED(renderQueue->Wait(gate.Get(),1)),"delay composed renderer GPU");
                const auto submitted=renderer.submit();
                auto changedView=view; ++changedView.width;
                const auto output=renderer.output(0); const auto generations=renderer.targetGenerations(),uploads=renderer.textureUploads();
                const auto pending=renderer.ready(),timedOut=renderer.wait(0);
                const auto resizePending=renderer.record(changedView,a,b,current.dome,*current.sample.effectiveUniforms);
                const bool retained=renderer.output(0)==output && renderer.targetGenerations()==generations && renderer.textureUploads()==uploads;
                // Release even if one of the observed results was unexpected.
                require(SUCCEEDED(gate->Signal(1)),"release composed GPU gate");
                require(SUCCEEDED(submitted) && pending==E_PENDING && timedOut==HRESULT_FROM_WIN32(WAIT_TIMEOUT) && resizePending==E_PENDING && retained,"composed renderer protects pending output/resources");
            } else require(SUCCEEDED(renderer.submit()),"composed renderer submission");
            require(renderer.submit()==E_UNEXPECTED && !renderer.readbackCommands(),"composed renderer submits once");
            require(SUCCEEDED(renderer.wait(30000)) && SUCCEEDED(renderer.ready()) && SUCCEEDED(renderer.ready()),"composed renderer completion and repeated polling");
            CloudRasterState state; state.viewerFormats=format!=CloudTargetLayout::FloatDiagnostic;
            state.hdr=format==CloudTargetLayout::ViewerHDR; state.emissive=emissive; state.blend=true;
            state.depth=config.depth?3:0; // Clear-only depth fixture: no obstacle or equal-depth prefill.
            const auto expected=cloudD3DImage(device,queue,a,b,view.width,view.height,1,0,&current,false,&state);
            if(frame==1) {
                unsigned different=0;
                for(std::size_t n=0;n<expected.size();++n) different+=std::abs(expected[n]-previousImage[n])>.001f;
                require(different>100,"composed renderer comparison detects stale parameters/content");
            }
            previousImage=expected;
            for(unsigned n=0;n<planes;++n) {
                void* mapped=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(read[n].bytes)};
                require(SUCCEEDED(read[n].buffer->Map(0,&range,&mapped)),"composed renderer readback");
                const auto bytes=n<config.targets()?cloudPixelBytes(config.format(n)):4;
                for(unsigned y=0;y<view.height;++y) for(unsigned x=0;x<view.width;++x) {
                    const auto* pixel=static_cast<const unsigned char*>(mapped)+read[n].footprint.Offset+
                        std::size_t(y+view.topPadding)*read[n].footprint.Footprint.RowPitch+x*bytes;
                    for(unsigned c=0;c<4;++c) {
                        float actual=0;
                        if(n<config.targets()) actual=cloudColorChannel(pixel,config.format(n),c);
                        else { std::uint32_t packed=0; std::memcpy(&packed,pixel,4); actual=static_cast<float>((packed&0xffffffu)/16777215.0); }
                        const auto index=(std::size_t(n)*view.width*view.height+std::size_t(y)*view.width+x)*4+c;
                        require(std::isfinite(actual) && actual==expected[index],"composed renderer exact fixture image equality");
                    }
                }
                D3D12_RANGE empty={0,0}; read[n].buffer->Unmap(0,&empty);
            }
            require(renderer.targetGenerations()==(frame<2?1:frame) ,"composed renderer target reuse/resize/restore");
            ++cases;
        }
        view.transform[0]=std::numeric_limits<float>::infinity();
        require(renderer.record(view,initialA,initialB,replay.dome,*replay.sample.effectiveUniforms)==E_INVALIDARG && !renderer.output(0),"invalid new frame hides previous output");
    }
    std::cout<<"[PASS] Composed native cloud renderer: "<<cases<<" exact images, six layouts, content refresh, resize/restore and recording guards"<<std::endl;
    runCloudRendererRingImages(device,queue,replay);
    runCloudFrameScheduler(device,replay);
}
template<class GL> inline void runCapturedCloudImages(ID3D12Device* device,ID3D12CommandQueue* queue,GL& gl,const char* path)
{
    std::ifstream file(path); SkyReplay replay;
    require(file && readSkyReplay(file,replay),"cloud image replay file");
    if(replay.sample.parameters.pass!=SkyDomePass::Clouds) return;
    require(replay.sample.textures[3] && replay.sample.textures[4],"cloud image replay requires both textures");
    // Force uniform validation before either renderer can produce an image.
    cloudReplayShader(replay);
    runCloudRendererImages(device,queue,replay);
    bool allPassed=true;
    // Captured textures have sharper gradients than the synthetic fixtures.
    // RGB remains bounded by one 8-bit code.  OpenGL and D3D12 can choose
    // opposite sides of a raster/sample precision boundary at a very small
    // number of cloud-alpha edge samples, so admit at most four such alpha
    // channels below three codes.  Keep reporting every admitted outlier and
    // retain the whole-image MAE bound so this cannot hide a broad mismatch.
    constexpr float tolerance=1.f/255.f;
    constexpr float sparseAlphaTolerance=3.f/255.f;
    constexpr unsigned sparseAlphaBudget=4;
    const auto sparseAlphaParity=[&](float rgbMaximum,float alphaMaximum,unsigned rgbOver,unsigned alphaOver,double mean) {
        return rgbMaximum<tolerance && alphaMaximum<sparseAlphaTolerance &&
            rgbOver==0 && alphaOver<=sparseAlphaBudget && mean<.00001;
    };
    const auto sparseBlendedParity=[&](float rgbMaximum,float alphaMaximum,unsigned rgbOver,unsigned alphaOver,double mean) {
        // An admitted source-alpha edge discrepancy can propagate into RGB
        // after source-over blending.  Keep one shared absolute channel budget.
        return rgbMaximum<sparseAlphaTolerance && alphaMaximum<sparseAlphaTolerance &&
            rgbOver+alphaOver<=sparseAlphaBudget && mean<.00001;
    };
    for(bool fixedLod:{false,true}) for(unsigned test=0;test<4;++test) {
        const unsigned width=test==0?256:test==1?513:1024;
        unsigned height=std::max(1u,static_cast<unsigned>(double(width)*replay.viewport[3]/replay.viewport[2]+.5));
        if(test==3) height+=(height&1); // isolate odd-height derivative-quad alignment
        const auto& a=*replay.sample.textures[3]; const auto& b=*replay.sample.textures[4];
        const auto expected=cloudGLImage(gl,a,b,width,height,1,0,&replay,fixedLod);
        const auto actual=cloudD3DImage(device,queue,a,b,width,height,1,0,&replay,fixedLod);
        const auto literal=cloudD3DImage(device,queue,a,b,width,height,1,0,&replay,fixedLod,nullptr,false);
        float constantError=0;
        for(std::size_t i=0;i<actual.size();++i) {
            require(std::isfinite(actual[i]) && std::isfinite(literal[i]),"cloud constant comparison finite");
            constantError=std::max(constantError,std::abs(actual[i]-literal[i]));
        }
        require(constantError<tolerance,"buffered cloud parameters vs literal shader");
        std::cout<<"Cloud parameter buffer vs literals max="<<constantError<<std::endl;
        float maximum=0,maximumRgb=0,maximumAlpha=0,worstExpected=0,worstActual=0; std::size_t worstIndex=0;
        double sum=0; unsigned covered=0,over=0,rgbOver=0,alphaOver=0;
        for(std::size_t i=0;i<actual.size();++i) {
            require(std::isfinite(actual[i]) && std::isfinite(expected[i]),"captured cloud raster finite");
            const float error=std::abs(actual[i]-expected[i]);
            if(error>maximum) { maximum=error; worstIndex=i; worstExpected=expected[i]; worstActual=actual[i]; }
            if(i%4==3) maximumAlpha=std::max(maximumAlpha,error); else maximumRgb=std::max(maximumRgb,error);
            sum+=error;
            if(error>tolerance) {
                if(over<8) std::cout<<"  overTolerance at "<<(i/4)%width<<','<<(i/4)/width<<','<<(i%4)
                    <<" gl="<<expected[i]<<" d3d="<<actual[i]<<" error="<<error<<std::endl;
                if(i%4==3) ++alphaOver; else ++rgbOver;
                ++over;
            }
            if(i%4==3 && expected[i]>.001f) ++covered;
        }
        std::cout<<"Captured cloud image "<<width<<'x'<<height<<" fixedLod="<<fixedLod<<" frame="<<replay.sample.frame
            <<" max="<<maximum<<" rgbMax="<<maximumRgb<<" alphaMax="<<maximumAlpha
            <<" mean="<<sum/actual.size()<<" overTolerance="<<over<<" rgbOver="<<rgbOver<<" alphaOver="<<alphaOver
            <<" alphaPixels="<<covered
            <<" worst="<<(worstIndex/4)%width<<','<<(worstIndex/4)/width<<','<<(worstIndex%4)
            <<" gl="<<worstExpected<<" d3d="<<worstActual<<std::endl;
        require(covered>width*height/100,"captured cloud raster nonempty coverage");
        allPassed&=sparseAlphaParity(maximumRgb,maximumAlpha,rgbOver,alphaOver,sum/actual.size());
    }
    require(allPassed,"captured cloud image vs production GLSL");
    const unsigned width=256,height=std::max(1u,static_cast<unsigned>(double(width)*replay.viewport[3]/replay.viewport[2]+.5));
    const auto reference=cloudGLImage(gl,*replay.sample.textures[3],*replay.sample.textures[4],width,height,1,0,&replay);
    for(unsigned fault=0;fault<2;++fault) {
        auto changed=replay;
        if(fault==0) changed.sample.projection[8]+=.25f;
        if(fault==1) for(unsigned n=0;n<changed.sample.effectiveUniforms->fields.size();++n)
            if(std::strcmp(skyUniformDefinitions[n].name,"cloud_color")==0)
                changed.sample.effectiveUniforms->fields[n].values={};
        require(cloudReplayShader(changed,true)==cloudReplayShader(replay,true),"parameter changes must not change buffered shader source");
        const auto wrong=cloudD3DImage(device,queue,*changed.sample.textures[3],*changed.sample.textures[4],width,height,1,0,&changed);
        float maximum=0; unsigned differing=0;
        for(std::size_t i=0;i<wrong.size();++i) {
            require(std::isfinite(wrong[i]),"cloud negative control finite");
            const float error=std::abs(wrong[i]-reference[i]); maximum=std::max(maximum,error); differing+=error>tolerance;
        }
        require(maximum>.05f && differing>width*height/100,"captured cloud matrix/color negative control");
        std::cout<<"Captured cloud negative "<<fault<<" max="<<maximum<<" differingChannels="<<differing<<std::endl;
    }
    std::cout<<"[PASS] Captured cloud images: dome strips, matrices, effective uniforms, textures and implicit LOD; color/opacity only"<<std::endl;
    unsigned stateCases=0,rawDiagnostics=0; bool statePassed=true;
    for(unsigned testWidth:{256u,513u}) for(bool emissive:{false,true}) for(bool blend:{false,true}) for(unsigned depth:{0u,1u,3u}) {
        const unsigned testHeight=std::max(1u,static_cast<unsigned>(double(testWidth)*replay.viewport[3]/replay.viewport[2]+.5));
        CloudRasterState state; state.emissive=emissive; state.blend=blend; state.depth=depth?1:0; state.writeDepth=depth!=3;
        const auto& a=*replay.sample.textures[3]; const auto& b=*replay.sample.textures[4];
        const auto expected=cloudGLImage(gl,a,b,testWidth,testHeight,1,0,&replay,false,&state);
        const auto actual=cloudD3DImage(device,queue,a,b,testWidth,testHeight,1,0,&replay,false,&state);
        const std::size_t colorValues=std::size_t(testWidth)*testHeight*4*state.targets();
        float maxColor=0,maxDepth=0,nontransparentError=0,visibleRgbMax=0,visibleAlphaMax=0;
        double sum=0,nontransparentSum=0; unsigned changed=0,transparentDifferences=0,visibleRgbOver=0,visibleAlphaOver=0;
        const float backdrop[]={.1f,.2f,.3f,.4f};
        for(std::size_t i=0;i<actual.size();++i) {
            require(std::isfinite(actual[i]) && std::isfinite(expected[i]),"captured cloud state finite");
            const float error=std::abs(actual[i]-expected[i]);
            if(i<colorValues) {
                maxColor=std::max(maxColor,error); sum+=error; changed+=std::abs(expected[i]-backdrop[i%4])>.01f;
                const auto alpha=(i/4)*4+3;
                const auto plane=std::size_t(testWidth)*testHeight*4;
                const bool transparent=i/plane==(emissive?3u:0u) && i%4!=3 && actual[alpha]==0 && expected[alpha]==0;
                if(transparent && error>=tolerance) ++transparentDifferences;
                if(!transparent) {
                    nontransparentError=std::max(nontransparentError,error); nontransparentSum+=error;
                    if(i%4==3) { visibleAlphaMax=std::max(visibleAlphaMax,error); visibleAlphaOver+=error>tolerance; }
                    else { visibleRgbMax=std::max(visibleRgbMax,error); visibleRgbOver+=error>tolerance; }
                }
            }
            else maxDepth=std::max(maxDepth,error);
        }
        std::cout<<"Captured cloud state "<<testWidth<<" emissive="<<emissive<<" blend="<<blend<<" depth="<<depth
            <<" colorMax="<<maxColor<<" depthMax="<<maxDepth<<" nontransparentMax="<<nontransparentError
            <<" rgbMax="<<visibleRgbMax<<" alphaMax="<<visibleAlphaMax<<" rgbOver="<<visibleRgbOver
            <<" alphaOver="<<visibleAlphaOver<<" transparentDiffs="<<transparentDifferences<<std::endl;
        if(!blend && depth==1) {
            // Counterfactual: production enables blending. Far-clip self-depth
            // rounding changes unused raw RGB at exactly zero alpha. Keep the
            // measured discrepancy visible; do not claim raw-image equivalence.
            statePassed&=sparseAlphaParity(visibleRgbMax,visibleAlphaMax,visibleRgbOver,visibleAlphaOver,
                nontransparentSum/colorValues) && maxDepth<.000001f;
            std::cout<<"[DIAGNOSTIC] Unblended depth-write image: zero-alpha cloud RGB excluded from visible-state assertion; rawMax="<<maxColor<<std::endl;
            ++rawDiagnostics;
        } else {
            statePassed&=(blend ?
                sparseBlendedParity(visibleRgbMax,visibleAlphaMax,visibleRgbOver,visibleAlphaOver,sum/colorValues) :
                sparseAlphaParity(visibleRgbMax,visibleAlphaMax,visibleRgbOver,visibleAlphaOver,sum/colorValues)) &&
                maxDepth<.000001f;
            ++stateCases;
        }
        require(changed>testWidth*testHeight/100,"captured cloud state nonempty output");
    }
    require(statePassed,"captured cloud MRT/blend/depth parity");
    std::cout<<"[PASS] Captured cloud MRT/depth/blend: "<<stateCases<<" full float-target comparisons; "<<rawDiagnostics<<" separate zero-alpha raw diagnostics (not full raw parity)"<<std::endl;
    unsigned formatCases=0; float formatMaximum=0; double formatMean=0; bool formatsPassed=true;
    for(unsigned testWidth:{256u,513u}) for(bool hdr:{false,true}) for(bool emissive:{false,true}) for(unsigned depth:{0u,1u}) {
        const unsigned testHeight=std::max(1u,static_cast<unsigned>(double(testWidth)*replay.viewport[3]/replay.viewport[2]+.5));
        CloudRasterState state; state.viewerFormats=true; state.hdr=hdr; state.emissive=emissive; state.blend=true; state.depth=depth;
        const auto& a=*replay.sample.textures[3]; const auto& b=*replay.sample.textures[4];
        const auto expected=cloudGLImage(gl,a,b,testWidth,testHeight,1,0,&replay,false,&state);
        const auto actual=cloudD3DImage(device,queue,a,b,testWidth,testHeight,1,0,&replay,false,&state);
        const std::size_t plane=std::size_t(testWidth)*testHeight*4;
        float maxError=0,storageOverMax=0; double total=0; unsigned changed=0,storageOver=0;
        for(std::size_t i=0;i<actual.size();++i) {
            require(std::isfinite(actual[i]) && std::isfinite(expected[i]),"captured cloud formats finite");
            const unsigned target=static_cast<unsigned>(i/plane),channel=static_cast<unsigned>(i%4);
            const float limit=target==state.targets()?1e-6f:target==2?(hdr?1.f/65535.f:channel==3?0:1.f/1023.f)+1e-6f:
                target==3 && hdr?1.f/255.f+1.f/1024.f:2.f/255.f+1e-6f;
            const float error=std::abs(actual[i]-expected[i]); maxError=std::max(maxError,error); total+=error;
            if(error>limit) {
                storageOverMax=std::max(storageOverMax,error);
                if(storageOver<8) std::cout<<"  storageOver at "<<(i/4)%testWidth<<','<<((i/4)/testWidth)%testHeight
                    <<" target="<<target<<" channel="<<channel<<" gl="<<expected[i]<<" d3d="<<actual[i]
                    <<" error="<<error<<" limit="<<limit<<std::endl;
                ++storageOver;
            }
            if(emissive && target==3 && channel==3) require(actual[i]==1 && expected[i]==1,"captured RGB alpha one");
            if(target==(emissive?3u:0u) && channel<3 && expected[i]>.5f) ++changed;
        }
        const double mean=total/actual.size();
        // The same admitted alpha-edge precision difference can reach a
        // quantized HDR color target through blending.  Preserve each normal
        // format limit, then apply the shared sparse absolute edge budget.
        formatsPassed&=storageOver<=sparseAlphaBudget && storageOverMax<sparseAlphaTolerance;
        require(mean<.0001 && changed>10,"captured format image mean error and visible output");
        formatMaximum=std::max(formatMaximum,maxError); formatMean=std::max(formatMean,mean); ++formatCases;
        std::cout<<"Captured cloud formats width="<<testWidth<<" hdr="<<hdr<<" emissive="<<emissive<<" depth="<<depth
            <<" max="<<maxError<<" mean="<<mean<<" over="<<storageOver<<std::endl;
    }
    require(formatsPassed,"captured cloud storage formats comparison");
    std::cout<<"[PASS] Captured cloud viewer formats: "<<formatCases<<" blended images, max="<<formatMaximum<<" mean="<<formatMean<<std::endl;
    unsigned reuseCases=0,changedFrames=0; float reuseMaximum=0;
    for(bool emissive:{false,true}) {
        CloudRasterPipeline pipeline; std::vector<float> previous;
        D3D12_GPU_VIRTUAL_ADDRESS parameterAddress=0;
        CloudRasterState state; state.viewerFormats=true; state.hdr=true; state.emissive=emissive; state.blend=true; state.depth=1;
        for(unsigned frame=0;frame<9;++frame) {
            auto current=replay;
            for(unsigned n=0;n<current.sample.effectiveUniforms->fields.size();++n)
                if(std::strcmp(skyUniformDefinitions[n].name,"cloud_color")==0)
                    for(unsigned c=0;c<3;++c) current.sample.effectiveUniforms->fields[n].values[c]*=.2f+.4f*(frame%3);
            const unsigned w=frame/3==1?257:256;
            const unsigned h=std::max(1u,static_cast<unsigned>(double(w)*replay.viewport[3]/replay.viewport[2]+.5));
            const auto& a=*current.sample.textures[3]; const auto& b=*current.sample.textures[4];
            const auto actual=cloudD3DImage(device,queue,a,b,w,h,1,0,&current,false,&state,true,&pipeline);
            const auto fresh=cloudD3DImage(device,queue,a,b,w,h,1,0,&current,false,&state);
            require(actual==fresh,"reused cloud pipeline matches freshly built pipeline exactly");
            const auto expected=cloudGLImage(gl,a,b,w,h,1,0,&current,false,&state);
            const auto plane=std::size_t(w)*h*4; double sum=0; unsigned storageOver=0; float storageOverMax=0;
            for(std::size_t i=0;i<actual.size();++i) {
                require(std::isfinite(actual[i]) && std::isfinite(expected[i]),"reused cloud image finite");
                const unsigned target=static_cast<unsigned>(i/plane);
                const float limit=target==state.targets()?1e-6f:target==2?1.f/65535.f+1e-6f:
                    target==3?1.f/255.f+1.f/1024.f:2.f/255.f+1e-6f;
                const float error=std::abs(actual[i]-expected[i]); reuseMaximum=std::max(reuseMaximum,error); sum+=error;
                if(error>limit) { ++storageOver; storageOverMax=std::max(storageOverMax,error); }
            }
            require(storageOver<=sparseAlphaBudget && storageOverMax<sparseAlphaTolerance,
                "reused cloud image vs production GLSL");
            require(sum/actual.size()<.0001,"reused cloud image mean error");
            if(previous.size()==actual.size()) {
                unsigned changed=0;
                for(std::size_t i=0;i<actual.size();++i) changed+=std::abs(actual[i]-previous[i])>.01f;
                require(changed>100,"changing cloud color must not reuse stale frame parameters"); ++changedFrames;
            }
            previous=actual;
            if(frame==0) parameterAddress=pipeline.constants.address();
            require(parameterAddress && parameterAddress==pipeline.constants.address(),"persistent cloud parameter allocation");
            require(pipeline.builds==1 && pipeline.updates==frame+1,"one cloud graphics pipeline across parameter/size changes");
            require(pipeline.textures.uploads()==2 && pipeline.geometry.uploads()==1 && pipeline.textures.heapBuilds()==1,"unchanged cloud textures/geometry/descriptors reused");
            require(pipeline.targets.generations()==frame/3+1 && pipeline.readbackBuilds==frame/3+1,"cloud target/readback resize generations");
            require(pipeline.execution.created() && pipeline.execution.submitted()==frame+1,"persistent commands and monotonic fence across resize");
            require(!pipeline.textures.stagingHeld(),"retired texture staging released");
            ++reuseCases;
        }
    }
    require(changedFrames==12,"cloud replay changed-frame coverage");
    std::cout<<"[PASS] Captured cloud pipeline reuse: "<<reuseCases<<" images, resize/restore targets, persistent commands/fence, fresh-pipeline equality, twelve stale-frame controls; max="<<reuseMaximum<<std::endl;
    CloudRasterPipeline resources; std::vector<float> prior;
    const unsigned expectedTextures[]={2,3,3,3,4},expectedGeometry[]={1,1,1,2,3};
    for(unsigned frame=0;frame<5;++frame) {
        auto current=replay;
        if(frame>=1 && frame<=3) for(auto& mip:current.sample.textures[3]->mips)
            for(std::size_t i=0;i<mip.bytes.size();i+=4) mip.bytes[i]=255-mip.bytes[i];
        if(frame==3) for(auto& segment:current.dome) for(auto& vertex:segment.vertices) vertex.uv[0]+=.17f;
        CloudRasterState state; state.blend=true; state.depth=1;
        const unsigned w=256,h=std::max(1u,static_cast<unsigned>(double(w)*replay.viewport[3]/replay.viewport[2]+.5));
        const auto& a=*current.sample.textures[3]; const auto& b=*current.sample.textures[4];
        const auto actual=cloudD3DImage(device,queue,a,b,w,h,1,0,&current,false,&state,true,&resources);
        const auto fresh=cloudD3DImage(device,queue,a,b,w,h,1,0,&current,false,&state);
        require(actual==fresh,"refreshed cloud texture/geometry matches uncached draw exactly");
        require(resources.textures.uploads()==expectedTextures[frame] && resources.geometry.uploads()==expectedGeometry[frame] && resources.textures.heapBuilds()==1 && resources.builds==1,"selective cloud resource refresh counters");
        require(resources.targets.generations()==1 && resources.readbackBuilds==1 && resources.execution.created() && resources.execution.submitted()==frame+1,"resource edits preserve targets/commands/fence");
        if(frame) {
            unsigned different=0; for(std::size_t i=0;i<actual.size();++i) {
                require(std::isfinite(actual[i]),"refreshed cloud image finite");
                different+=std::abs(actual[i]-prior[i])>.001f;
            }
            require(frame==2?actual==prior:different>100,"resource edits observable; unchanged replay stable");
        }
        prior=actual;
    }
    std::cout<<"[PASS] Captured cloud resource reuse: unchanged frames avoid uploads; pixel/UV edits and restore refresh selectively, five fresh-pipeline comparisons, same-ID pixel edit detected"<<std::endl;
}

template<class GL> inline void runCloudStateImages(ID3D12Device* device,ID3D12CommandQueue* queue,GL& gl,
    const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    unsigned cases=0; float maximum=0;
    for(unsigned width:{64u,93u}) for(bool emissive:{false,true}) for(bool blend:{false,true})
    for(unsigned depth:{0u,1u,2u}) for(bool discard:{false,true}) {
        const unsigned height=width==64?48:69; const float scale=discard?.0009f:.5f;
        CloudRasterState state; state.emissive=emissive; state.blend=blend; state.depth=depth;
        const auto actual=cloudD3DImage(device,queue,a,b,width,height,scale,.35f,nullptr,false,&state);
        const auto expected=cloudGLImage(gl,a,b,width,height,scale,.35f,nullptr,false,&state);
        const auto raw=cloudD3DImage(device,queue,a,b,width,height,scale,.35f);
        require(actual.size()==expected.size(),"cloud MRT plane count");
        const std::size_t plane=std::size_t(width)*height*4;
        const float backdrop[]={.1f,.2f,.3f,.4f};
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            const std::size_t pixel=(std::size_t(y)*width+x)*4;
            const bool blocked=depth==1 && x<width/2;
            for(unsigned n=0;n<state.targets();++n) for(unsigned c=0;c<4;++c) {
                const bool colorTarget=n==(emissive?3u:0u);
                const float src=colorTarget?raw[pixel+c]:0;
                const float alpha=colorTarget?raw[pixel+3]:0;
                const float oracle=discard || blocked ? backdrop[c] : blend ? src*alpha+backdrop[c]*(1-alpha) : src;
                const auto at=n*plane+pixel+c;
                require(std::isfinite(actual[at]) && std::isfinite(expected[at]),"cloud MRT finite");
                maximum=std::max(maximum,std::abs(actual[at]-expected[at]));
                require(std::abs(actual[at]-expected[at])<.003f && std::abs(actual[at]-oracle)<.00001f,"cloud MRT routing/blend/occlusion oracle");
            }
            if(depth) {
                const float initial=blocked?.25f:depth==2?.5f:1.f;
                const float oracle=discard || blocked?initial:.5f;
                for(unsigned c=0;c<4;++c) { const auto at=state.targets()*plane+pixel+c;
                    require(std::abs(actual[at]-oracle)<.0000001f && std::abs(expected[at]-oracle)<.0000001f,"cloud depth writes, equality and discard oracle"); }
            }
        }
        ++cases;
    }
    for(unsigned fault=0;fault<4;++fault) {
        CloudRasterState state; state.emissive=true; state.blend=true; state.depth=fault==1?2:1;
        const auto reference=cloudGLImage(gl,a,b,64,48,.5f,.35f,nullptr,false,&state);
        if(fault==0) state.wrongRouting=true;
        if(fault==1) state.wrongLess=true;
        if(fault==2) state.wrongAlphaOne=true;
        if(fault==3) state.writeDepth=false;
        const auto wrong=cloudD3DImage(device,queue,a,b,64,48,.5f,.35f,nullptr,false,&state);
        unsigned different=0;
        for(std::size_t i=0;i<wrong.size();++i) {
            require(std::isfinite(wrong[i]),"cloud state negative finite");
            different+=std::abs(wrong[i]-reference[i])>.01f;
        }
        require(different>100,"cloud state negative control must distinguish fault");
        std::cout<<"Cloud state negative "<<fault<<" differingChannels="<<different<<std::endl;
    }
    std::cout<<"[PASS] Cloud MRT/depth/blend: "<<cases<<" GL/D3D images, analytic routing/blend/depth oracle, four GPU negative controls; float targets, maxError="<<maximum<<std::endl;
}

template<class GL> inline void runCloudFormatImages(ID3D12Device* device,ID3D12CommandQueue* queue,GL& gl,
    const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    require(cloudHalf(0)==0 && cloudHalf(0x3c00)==1 && cloudHalf(0x4000)==2 && cloudHalf(0xbc00)==-1 && cloudHalf(1)==std::ldexp(1.f,-24),"cloud half decode controls");
    unsigned cases=0; float maximum=0,hdrMaximum=0;
    for(bool hdr:{false,true}) for(bool emissive:{false,true}) for(bool blend:{false,true})
    for(unsigned width:{64u,93u}) for(bool discard:{false,true}) {
        const unsigned height=width==64?48:69; const float scale=discard?.0009f:.5f;
        CloudRasterState state; state.viewerFormats=true; state.hdr=hdr; state.emissive=emissive; state.blend=blend; state.depth=1;
        const auto actual=cloudD3DImage(device,queue,a,b,width,height,scale,.35f,nullptr,false,&state);
        const auto expected=cloudGLImage(gl,a,b,width,height,scale,.35f,nullptr,false,&state);
        const auto plane=std::size_t(width)*height*4; float caseMax=0;
        for(std::size_t i=0;i<actual.size();++i) {
            require(std::isfinite(actual[i]) && std::isfinite(expected[i]),"cloud format finite");
            const unsigned target=static_cast<unsigned>(i/plane),channel=static_cast<unsigned>(i%4);
            const float tolerance=target==state.targets()?1e-7f:target==2?(hdr?1.f/65535.f:channel==3?0:1.f/1023.f)+1e-6f:
                target==3 && hdr?.003f:1.f/255.f+1e-6f;
            const float error=std::abs(actual[i]-expected[i]); caseMax=std::max(caseMax,error);
            require(error<=tolerance,"cloud viewer format GL/D3D comparison");
            if(emissive && target==3 && channel==3 && (actual[i]!=1 || expected[i]!=1)) {
                std::cerr<<"RGB alpha hdr="<<hdr<<" emissive="<<emissive<<" actual="<<actual[i]<<" GL="<<expected[i]<<std::endl;
                require(false,"RGB emissive has implicit alpha one");
            }
            if(emissive && target==3 && hdr && channel<3) hdrMaximum=std::max(hdrMaximum,expected[i]);
        }
        maximum=std::max(maximum,caseMax); ++cases;
    }
    require(hdrMaximum>1.f,"cloud HDR fixture distinguishes unclamped emissive");
    for(unsigned fault=0;fault<2;++fault) {
        CloudRasterState state; state.viewerFormats=true; state.emissive=true; state.blend=true; state.depth=1;
        const auto expected=cloudGLImage(gl,a,b,64,48,.5f,.35f,nullptr,false,&state);
        if(fault==0) state.wrongStoredAlpha=true; else state.hdr=false;
        const auto wrong=cloudD3DImage(device,queue,a,b,64,48,.5f,.35f,nullptr,false,&state);
        unsigned different=0;
        for(std::size_t i=0;i<wrong.size();++i) different+=std::abs(wrong[i]-expected[i])>.01f;
        require(different>100,"cloud storage-format negative control");
        std::cout<<"Cloud format negative "<<fault<<" differingChannels="<<different<<std::endl;
    }
    std::cout<<"[PASS] Cloud viewer formats: "<<cases<<" images, queried GL precision, RGB-only emissive, HDR peak="<<hdrMaximum<<", maxError="<<maximum<<", two negative controls"<<std::endl;
}

template<class GL> inline void runCloudCompositionImages(ID3D12Device* device,ID3D12CommandQueue* queue,GL& gl,
    const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    unsigned cases=0; float maximum=0;
    for(unsigned format:{0u,1u,2u}) for(unsigned width:{64u,93u}) for(bool emissive:{false,true})
    for(bool reverse:{false,true}) for(unsigned depth:{1u,2u}) {
        const unsigned height=width==64?48:69;
        CloudRasterState state; state.viewerFormats=format!=0; state.hdr=format==2; state.emissive=emissive;
        state.blend=true; state.patterned=true; state.layers=2; state.reverseLayers=reverse; state.depth=depth;
        const auto actual=cloudD3DImage(device,queue,a,b,width,height,.5f,.35f,nullptr,false,&state);
        const auto expected=cloudGLImage(gl,a,b,width,height,.5f,.35f,nullptr,false,&state);
        const auto raw=cloudD3DImage(device,queue,a,b,width,height,.5f,.35f);
        const auto plane=std::size_t(width)*height*4;
        require(actual.size()==expected.size(),"layered cloud plane count");
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            const unsigned tx=x>=width/2,ty=y>=height/2,tile=tx+2*ty;
            const float backdrop[]={.15f+.2f*tx,.1f+.3f*ty,.7f-.1f*tile,.2f+.15f*tile};
            const auto pixel=(std::size_t(y)*width+x)*4;
            const bool blocked=depth==1 && x<width/2;
            for(unsigned target=0;target<=state.targets();++target) for(unsigned c=0;c<4;++c) {
                const auto at=target*plane+pixel+c;
                require(std::isfinite(actual[at]) && std::isfinite(expected[at]),"layered cloud finite");
                const bool isDepth=target==state.targets();
                const float limit=isDepth?1e-7f:!format?.003f:target==2?(state.hdr?1.f/65535.f:c==3?0:1.f/1023.f)+1e-6f:
                    target==3 && state.hdr?.003f:2.f/255.f+1e-6f;
                const float error=std::abs(actual[at]-expected[at]); maximum=std::max(maximum,error);
                require(error<=limit,"layered cloud GL/D3D composition");
                if(isDepth) require(std::abs(actual[at]-(blocked?.25f:.5f))<1e-7f,"layered cloud depth oracle");
                else if(!format) {
                    float oracle=backdrop[c];
                    if(!blocked && target==(emissive?3u:0u)) for(unsigned pass=0;pass<2;++pass) {
                        const float tint=(reverse?1-pass:pass)==0?1.f:.25f;
                        const float alpha=raw[pixel+3],src=raw[pixel+c]*(c==3?1.f:tint);
                        oracle=src*alpha+oracle*(1-alpha);
                    }
                    require(std::abs(actual[at]-oracle)<1e-5f,"two-layer independent source-over oracle");
                }
                if(format && emissive && target==3 && c==3) require(actual[at]==1 && expected[at]==1,"layered RGB alpha one");
            }
        }
        ++cases;
    }
    for(unsigned fault=0;fault<2;++fault) {
        CloudRasterState state; state.blend=true; state.patterned=true; state.layers=2; state.depth=1;
        const auto reference=cloudGLImage(gl,a,b,64,48,.5f,.35f,nullptr,false,&state);
        if(fault==0) state.reverseLayers=true; else state.layers=1;
        const auto wrong=cloudD3DImage(device,queue,a,b,64,48,.5f,.35f,nullptr,false,&state);
        unsigned different=0;
        for(std::size_t i=0;i<wrong.size();++i) {
            require(std::isfinite(wrong[i]),"layered negative finite");
            different+=std::abs(wrong[i]-reference[i])>.01f;
        }
        require(different>100,"reversed or omitted cloud layer must be detected");
        std::cout<<"Cloud composition negative "<<fault<<" differingChannels="<<different<<std::endl;
    }
    std::cout<<"[PASS] Cloud composition: "<<cases<<" two-pass patterned images, float oracle, HDR/LDR, equality/obstacle depth, reverse/omitted controls; max="<<maximum<<std::endl;
}

inline void runCloudCommandOwner(ID3D12Device* device)
{
    CloudCommandContext owner;
    require(owner.begin()==E_UNEXPECTED && owner.submit()==E_UNEXPECTED && !owner.list() && !owner.recordingValue(),"empty cloud commands");
    require(owner.create(device,nullptr)==E_INVALIDARG,"cloud null queue");
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_COMPUTE;
    Com<ID3D12CommandQueue> compute,direct;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&compute))),"cloud compute negative queue");
    require(owner.create(device,compute.Get())==E_INVALIDARG && !owner.created(),"cloud rejects non-direct queue");
    desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&direct))),"cloud isolated test queue");
    require(SUCCEEDED(owner.create(device,direct.Get())) && owner.create(device,direct.Get())==E_UNEXPECTED,"cloud command create once");
    auto* originalFence=owner.fence();
    require(SUCCEEDED(owner.begin()) && owner.recordingValue()==1,"cloud first recording ticket");
    auto* originalList=owner.list();
    require(originalList && owner.begin()==E_UNEXPECTED && owner.wait(0)==E_UNEXPECTED,"cloud recording cannot reset or wait");
    Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"cloud artificial queue gate");
    require(SUCCEEDED(direct->Wait(gate.Get(),1)),"cloud block test queue");
    const auto submitted=owner.submit();
    const auto prematureReset=owner.begin();
    const auto timeout=owner.wait(0);
    const auto duplicate=owner.submit();
    // Always release the artificial gate before asserting the captured results.
    require(SUCCEEDED(gate->Signal(1)),"cloud release queue gate");
    require(SUCCEEDED(submitted) && prematureReset==E_PENDING && timeout==HRESULT_FROM_WIN32(WAIT_TIMEOUT) && duplicate==E_UNEXPECTED,"cloud delayed retirement protects allocator and rejects resubmit");
    require(!owner.poisoned() && !owner.list() && !owner.recordingValue() && owner.wait(INFINITE)==E_INVALIDARG,"timeout is recoverable and waits bounded");
    require(SUCCEEDED(owner.wait(30000)),"cloud delayed submission retires");
    for(unsigned frame=2;frame<=4;++frame) {
        require(SUCCEEDED(owner.begin()) && owner.list()==originalList && owner.fence()==originalFence && owner.recordingValue()==frame,"cloud command/fence reuse and monotonic ticket");
        require(SUCCEEDED(owner.submit()) && SUCCEEDED(owner.wait(30000)) && owner.submitted()==frame,"cloud repeated retirement");
    }
    std::cout<<"[PASS] Native cloud commands: blocked queue, reset/resubmit guards, recoverable timeout and four reused submissions"<<std::endl;
}
template<class GL> inline void runCloudImages(ID3D12Device* device,ID3D12CommandQueue* queue,GL& gl)
{
    SkyUniformSnapshot uniformFixture;
    for(unsigned n=0;n<uniformFixture.fields.size();++n) {
        auto& f=uniformFixture.fields[n]; f.status=SkyUniformStatus::Captured;
        for(unsigned c=0;c<skyUniformComponents(skyUniformDefinitions[n].type);++c) f.values[c]=static_cast<float>(n*10+c);
    }
    CloudConstants packet; require(packCloudConstants(uniformFixture,packet),"cloud constant packet accepts captured fields");
    for(unsigned slot=0;slot<packet.fields.size();++slot) {
        for(unsigned n=0;n<uniformFixture.fields.size();++n) if(std::strcmp(cloudConstantNames[slot],skyUniformDefinitions[n].name)==0) {
            for(unsigned c=0;c<4;++c) require(packet.fields[slot][c]==uniformFixture.fields[n].values[c],"cloud packet slot/channel/padding mapping");
            for(auto status:{SkyUniformStatus::Inactive,SkyUniformStatus::Unavailable,SkyUniformStatus::Invalid}) {
                auto bad=uniformFixture; bad.fields[n]={}; bad.fields[n].status=status;
                CloudConstants rejected=packet; require(!packCloudConstants(bad,rejected),"cloud required field rejection");
                for(const auto& field:rejected.fields) for(float v:field) require(v==0,"failed packet must clear stale values");
            }
        }
    }
    auto invalid=uniformFixture; invalid.fields[0].values[0]=std::numeric_limits<float>::quiet_NaN();
    require(!packCloudConstants(invalid,packet),"nonfinite cloud parameter rejected");
    std::cout<<"[PASS] Cloud constant packet: 19 slots, padding, 57 missing/status controls, nonfinite rejection and transactional clearing"<<std::endl;
    runCloudCommandOwner(device);
    SkyTextureSnapshot textures[2];
    for(unsigned n=0;n<2;++n) {
        auto& t=textures[n]; t.resource=n+1; t.revision=1; t.role=n?SkyTextureRole::CloudNext:SkyTextureRole::CloudCurrent;
        t.u=t.v=SkyTextureWrap::Repeat; t.filter=SkyTextureFilter::Trilinear; t.lastMip=3;
        for(unsigned m=0;m<4;++m) {
            SkyTextureMip mip; mip.width=64>>m; mip.height=32>>m; mip.bytes.resize(std::size_t(mip.width)*mip.height*4);
            for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x) {
                const auto at=(std::size_t(y)*mip.width+x)*4;
                const auto value=static_cast<unsigned char>(80+n*40+m*9+30*std::sin(x*6.2831853/mip.width)*std::cos(y*6.2831853/mip.height));
                for(unsigned c=0;c<3;++c) mip.bytes[at+c]=value; mip.bytes[at+3]=255;
            }
            t.mips.push_back(std::move(mip));
        }
    }
    float maximum=0; unsigned cases=0;
    for(auto nextFilter:{SkyTextureFilter::Trilinear,SkyTextureFilter::Linear}) {
    textures[1].filter=nextFilter;
    for(unsigned width:{64u,93u}) for(float scale:{.5f,2.f,.0009f}) for(float blend:{0.f,.35f,1.f}) {
        const unsigned height=width==64?48:69;
        const auto actual=cloudD3DImage(device,queue,textures[0],textures[1],width,height,scale,blend);
        const auto expected=cloudGLImage(gl,textures[0],textures[1],width,height,scale,blend);
        float error=0,alphaMax=0;
        for(std::size_t i=0;i<actual.size();++i) {
            require(std::isfinite(actual[i]) && std::isfinite(expected[i]),"cloud raster finite");
            error=std::max(error,std::abs(actual[i]-expected[i]));
            if(i%4==3) alphaMax=std::max(alphaMax,expected[i]);
        }
        std::cout<<"  Cloud raster "<<width<<'x'<<height<<" scale="<<scale<<" blend="<<blend<<" nextFilter="<<static_cast<unsigned>(nextFilter)<<" maxError="<<error<<'\n';
        // Absolute float-channel tolerance below one 8-bit code value allows
        // cross-API implicit derivative/filter precision, not missing mipmaps.
        require(error<.003f,"native cloud raster vs production GLSL");
        require(scale<.001f?alphaMax==0:alphaMax>.01f,"cloud raster coverage/discard");
        maximum=std::max(maximum,error); ++cases;
    }
    }
    textures[1].filter=SkyTextureFilter::Trilinear;
    CloudTexturePair textureOwner;
    Com<ID3D12Fence> textureFence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&textureFence))),"texture guard fence");
    require(!textureOwner.sampler(0) && textureOwner.reserve(textureFence.Get(),1)==E_INVALIDARG,"unprepared texture rejection");
    require(textureOwner.prepare(nullptr,textures[0],textures[1])==E_INVALIDARG,"null texture device");
    require(SUCCEEDED(textureOwner.prepare(device,textures[0],textures[1])) && textureOwner.uploads()==2 && textureOwner.heapBuilds()==1,"initial texture pair");
    require(!textureOwner.sampler(2) && textureOwner.stagingHeld(),"bounded sampler and pending staging");
    require(textureOwner.reserve(nullptr,1)==E_INVALIDARG && textureOwner.reserve(textureFence.Get(),0)==E_INVALIDARG && textureOwner.reserve(textureFence.Get(),UINT64_MAX)==E_INVALIDARG,"invalid texture fence values");
    require(SUCCEEDED(textureOwner.reserve(textureFence.Get(),1)),"texture guard reservation");
    require(textureOwner.prepare(device,textures[0],textures[1])==E_PENDING && textureOwner.retire()==E_PENDING && textureOwner.stagingHeld(),"pending texture protection");
    // No commands recorded here: retire an unused reservation without discarding upload data.
    require(SUCCEEDED(textureFence->Signal(1)) && SUCCEEDED(textureOwner.retire()) && textureOwner.stagingHeld(),"unused reservation retains staging");
    require(SUCCEEDED(textureOwner.prepare(device,textures[0],textures[1])) && textureOwner.uploads()==2,"unsubmitted uploads survive identical prepare");
    require(textureOwner.reserve(textureFence.Get(),1)==E_INVALIDARG,"completed texture fence rejected");
    auto badTexture=textures[1]; badTexture.mips.clear();
    require(textureOwner.prepare(device,textures[0],badTexture)==E_INVALIDARG && !textureOwner.sampler(0) && textureOwner.reserve(textureFence.Get(),2)==E_INVALIDARG,"invalid pair disables stale binding");
    require(textureOwner.prepare(device,textures[1],textures[0])==E_INVALIDARG,"swapped texture roles rejected");
    require(SUCCEEDED(textureOwner.prepare(device,textures[0],textures[1])) && textureOwner.uploads()==2,"valid texture retry reuses cache");
    require(sameCloudTexture(textures[0],textures[0]),"cloud texture equality baseline");
    for(unsigned fault=0;fault<7;++fault) {
        auto changed=textures[0];
        if(fault==0) ++changed.resource;
        if(fault==1) ++changed.revision;
        if(fault==2) changed.mips.back().bytes[0]^=1;
        if(fault==3) changed.filter=SkyTextureFilter::Linear;
        if(fault==4) changed.u=SkyTextureWrap::Clamp;
        if(fault==5) changed.format=SkyTextureFormat::SRGBA8;
        if(fault==6) { changed.mips.pop_back(); changed.lastMip=2; }
        require(changed.validate()==SkyTextureCheck::Ready && !sameCloudTexture(textures[0],changed),"texture content/sampler/identity changes invalidate reuse");
        require(SUCCEEDED(textureOwner.prepare(device,changed,textures[1])) && textureOwner.uploads()==fault+3 && textureOwner.heapBuilds()==1,"texture mutations selectively refresh owner");
    }
    std::cout<<"[PASS] Native cloud texture owner: seven mutations, role validation, pending/stale guards and unused-reservation staging"<<std::endl;
    CloudTargetSet targetOwner; CloudPipelineConfig targetFixture;
    require(!targetOwner.resource(0) && !targetOwner.rtv(0).ptr && !targetOwner.dsv().ptr,"empty target handles");
    require(targetOwner.prepare(nullptr,targetFixture,16,16)==E_INVALIDARG,"null target device");
    require(SUCCEEDED(targetOwner.prepare(device,targetFixture,16,16)) && targetOwner.generations()==1 && targetOwner.planes()==4,"initial target generation");
    const auto originalTarget=targetOwner.resource(0);
    require(!targetOwner.resource(4) && !targetOwner.rtv(3).ptr && targetOwner.dsv().ptr,"bounded target handles");
    require(SUCCEEDED(targetOwner.prepare(device,targetFixture,16,16)) && targetOwner.resource(0)==originalTarget && targetOwner.generations()==1,"same-size target reuse");
    require(targetOwner.reserve(nullptr,2)==E_INVALIDARG && targetOwner.reserve(textureFence.Get(),1)==E_INVALIDARG && targetOwner.reserve(textureFence.Get(),UINT64_MAX)==E_INVALIDARG,"invalid target fence values");
    require(SUCCEEDED(targetOwner.reserve(textureFence.Get(),2)),"target reservation");
    require(targetOwner.prepare(device,targetFixture,32,16)==E_PENDING && targetOwner.resource(0)==originalTarget && targetOwner.generations()==1,"pending resize preserves targets");
    // No work was recorded: CPU-signaling this unused reservation is safe.
    require(SUCCEEDED(textureFence->Signal(2)),"retire unused target reservation");
    for(unsigned fault=0;fault<5;++fault) {
        auto badConfig=targetFixture;
        if(fault==3) badConfig.layout=static_cast<CloudTargetLayout>(99);
        if(fault==4) badConfig.colorOnly=true;
        require(targetOwner.prepare(device,badConfig,fault==0?0: fault==1?4097:16,fault==2?4097:16)==E_INVALIDARG,"invalid target extent/config rejected");
        require(!targetOwner.resource(0) && !targetOwner.rtv(0).ptr && targetOwner.reserve(textureFence.Get(),3)==E_INVALIDARG,"invalid target prepare blocks stale access");
        require(SUCCEEDED(targetOwner.prepare(device,targetFixture,16,16)) && targetOwner.generations()==1,"valid target retry reuses generation");
    }
    require(SUCCEEDED(targetOwner.prepare(device,targetFixture,32,17)) && targetOwner.generations()==2,"retired target resize");
    require(targetOwner.resource(0)->GetDesc().Width==32 && targetOwner.resource(0)->GetDesc().Height==17,"target physical extent");
    targetFixture.depth=false; targetFixture.emissive=true;
    require(SUCCEEDED(targetOwner.prepare(device,targetFixture,32,17)) && targetOwner.generations()==3 && targetOwner.planes()==4 && !targetOwner.dsv().ptr,"target topology change");
    targetFixture.layout=CloudTargetLayout::ViewerLDR;
    require(SUCCEEDED(targetOwner.prepare(device,targetFixture,32,17)) && targetOwner.generations()==4 && targetOwner.resource(2)->GetDesc().Format==DXGI_FORMAT_R10G10B10A2_UNORM,"target storage-format change");
    std::cout<<"[PASS] Native cloud target owner: generation reuse, resize/format/topology changes, pending and stale-access guards"<<std::endl;
    std::vector<SkyGeometrySource> geometryFixture(1); geometryFixture[0].vertices.resize(3); geometryFixture[0].indices={0,1,2};
    CloudGeometryBuffer geometryOwner;
    Com<ID3D12Fence> geometryFence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&geometryFence))),"geometry guard fence");
    require(geometryOwner.reserve(geometryFence.Get(),1)==E_INVALIDARG,"unprepared geometry cannot reserve");
    require(geometryOwner.prepare(nullptr,geometryFixture)==E_INVALIDARG,"null geometry device");
    require(SUCCEEDED(geometryOwner.prepare(device,geometryFixture)) && geometryOwner.uploads()==1,"geometry initial upload");
    require(SUCCEEDED(geometryOwner.prepare(device,geometryFixture)) && geometryOwner.uploads()==1,"geometry exact cache reuse");
    require(geometryOwner.reserve(nullptr,1)==E_INVALIDARG && geometryOwner.reserve(geometryFence.Get(),0)==E_INVALIDARG &&
        geometryOwner.reserve(geometryFence.Get(),UINT64_MAX)==E_INVALIDARG,"invalid geometry retirement values");
    require(SUCCEEDED(geometryOwner.reserve(geometryFence.Get(),1)),"geometry reservation");
    require(geometryOwner.prepare(device,{})==E_PENDING && geometryOwner.reserve(geometryFence.Get(),2)==E_PENDING,"geometry reservation guards updates and new reservation");
    require(geometryOwner.record(nullptr)==E_INVALIDARG,"null geometry command list");
    // No commands were recorded/submitted in this guard test: CPU signal is safe.
    require(SUCCEEDED(geometryFence->Signal(1)),"retire unused geometry reservation");
    require(SUCCEEDED(geometryOwner.prepare(device,geometryFixture)) && geometryOwner.uploads()==1,"retired geometry reusable");
    require(geometryOwner.reserve(geometryFence.Get(),1)==E_INVALIDARG,"completed fence value rejected");
    for(unsigned fault=0;fault<7;++fault) {
        auto badGeometry=geometryFixture;
        if(fault==0) badGeometry.clear();
        if(fault==1) badGeometry.resize(CloudGeometryBuffer::maxSegments+1,geometryFixture[0]);
        if(fault==2) badGeometry[0].indices[0]=3;
        if(fault==3) badGeometry[0].vertices[0].uv[0]=std::numeric_limits<float>::infinity();
        if(fault==4) badGeometry[0].kind=SkyGeometryKind::Stars;
        if(fault==5) { badGeometry[0].vertices.resize(65536); badGeometry.resize(5,badGeometry[0]); }
        if(fault==6) { badGeometry[0].indices.resize(262144,0); badGeometry.resize(5,badGeometry[0]); }
        require(geometryOwner.prepare(device,badGeometry)==E_INVALIDARG,"invalid or over-budget geometry rejected");
        require(geometryOwner.reserve(geometryFence.Get(),2)==E_INVALIDARG,"invalid prepare prevents stale drawing");
        require(SUCCEEDED(geometryOwner.prepare(device,geometryFixture)) && geometryOwner.uploads()==1,"valid retry restores unchanged geometry");
    }
    for(unsigned fault=0;fault<4;++fault) {
        auto changed=geometryFixture;
        if(fault==0) changed[0].vertices[0].position[0]=1;
        if(fault==1) changed[0].vertices[0].uv[0]=.5f;
        if(fault==2) changed[0].vertices[0].color[0]=.5f;
        if(fault==3) std::swap(changed[0].indices[0],changed[0].indices[1]);
        require(changed[0].validate()==SkyGeometryResult::Ready && !sameCloudGeometry(geometryFixture,changed),"geometry content changes invalidate reuse");
        require(SUCCEEDED(geometryOwner.prepare(device,changed)) && geometryOwner.uploads()==fault+2,"geometry mutations refresh native buffer owner");
    }
    std::cout<<"[PASS] Native cloud geometry owner: cache refresh, bounded validation, stale-data and retirement guards"<<std::endl;
    std::cout<<"[PASS] Cloud resource identity: seven valid texture mutations and four geometry mutations detected"<<std::endl;
    CloudRasterPipeline persistent;
    unsigned reuseFrame=0;
    for(unsigned w:{64u,64u,93u,93u,64u,64u}) {
        const unsigned h=w==64?48:69;
        const auto actual=cloudD3DImage(device,queue,textures[0],textures[1],w,h,.5f,.35f,nullptr,false,nullptr,true,&persistent);
        const auto expected=cloudGLImage(gl,textures[0],textures[1],w,h,.5f,.35f);
        for(std::size_t i=0;i<actual.size();++i) require(std::isfinite(actual[i]) && std::abs(actual[i]-expected[i])<.003f,"persistent synthetic cloud pipeline parity");
        require(persistent.builds==1,"resize must not rebuild cloud graphics pipeline");
        require(persistent.textures.uploads()==2 && persistent.textures.heapBuilds()==1,"resize must not reupload cloud textures");
        require(persistent.targets.generations()==reuseFrame/2+1 && persistent.readbackBuilds==reuseFrame/2+1 && persistent.execution.created() && persistent.execution.submitted()==reuseFrame+1,"synthetic cloud allocation and fence reuse counters");
        ++reuseFrame;
    }
    CloudRasterState keyState; keyState.blend=true; keyState.depth=1; keyState.viewerFormats=true;
    const auto originalKey=cloudPipelineStateKey(&keyState,true);
    for(unsigned fault=0;fault<6;++fault) {
        auto changed=keyState;
        if(fault==0) changed.blend=false;
        if(fault==1) changed.depth=0;
        if(fault==2) changed.writeDepth=false;
        if(fault==3) changed.hdr=false;
        if(fault==4) changed.emissive=true;
        if(fault==5) changed.wrongLess=true;
        require(cloudPipelineStateKey(&changed,true)!=originalKey,"incompatible cloud pipeline key must differ");
    }
    require(cloudPipelineStateKey(&keyState,false)!=originalKey,"cloud input layout key differs");
    std::cout<<"[PASS] Cloud graphics pipeline reuse: six resized/repeated images, one shader pair/root/PSO/command pair/fence, seven incompatible-state key controls"<<std::endl;
    const auto reference=cloudGLImage(gl,textures[0],textures[1],64,48,.5f,0);
    const auto wrong=cloudD3DImage(device,queue,textures[0],textures[1],64,48,.5f,1);
    float mismatch=0; for(std::size_t i=0;i<wrong.size();++i) mismatch=std::max(mismatch,std::abs(wrong[i]-reference[i]));
    require(mismatch>.03f,"cloud raster blend negative control");
    auto noMips=textures[0]; noMips.mips.resize(1); noMips.lastMip=0;
    const auto wrongMip=cloudD3DImage(device,queue,noMips,textures[1],64,48,.5f,0);
    float mipMismatch=0; for(std::size_t i=0;i<wrongMip.size();++i) mipMismatch=std::max(mipMismatch,std::abs(wrongMip[i]-reference[i]));
    require(mipMismatch>.01f,"cloud raster missing mip negative control");
    std::cout<<"  Native clouds: "<<cases<<" implicit-LOD images vs production GLSL, maxError="<<maximum<<", blend negative="<<mismatch<<", mip negative="<<mipMismatch<<" PASS\n";
    runCloudStateImages(device,queue,gl,textures[0],textures[1]);
    runCloudFormatImages(device,queue,gl,textures[0],textures[1]);
    runCloudCompositionImages(device,queue,gl,textures[0],textures[1]);
}
}
