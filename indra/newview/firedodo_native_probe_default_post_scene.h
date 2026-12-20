// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Same-list native default-source haze. All checkpoints originate on this list.
#pragma once
#include "firedodo_native_probe_default_post.h"
#include "firedodo_native_probe_source_water_haze_scene.h"
#include "firedodo_native_reflection_probe_water_checkpoint.h"
#include "firedodo_native_water_exclusion_scene.h"

namespace firedodo_native
{
// Derived from LGPL2.1 viewer class3/deferred/hazeF.glsl and
// class1/windlight/atmosphericsFuncs.glsl. The terminal consumes only additive
// and atten; normal affects only the unused amblit output, never this pass.
class ProbeDefaultAtmosphereRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> mDevice;
    Com<IUnknown> mIdentity;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mSrv,mRtv;
    Com<ID3D12Resource> mConstants,mColor,mDepth;
    ProbeDefaultAtmosphereSnapshot mSnapshot;
    ReflectionProbeWaterCheckpoint mCheckpoint;
    std::string mDiagnostics;
    bool mCreated=false,mAttempted=false,mRecorded=false;
    static const char* shader()
    {
        return R"hlsl(
cbuffer Haze:register(b0) {
 row_major float4x4 inverseProjection; float4 waterPlane;float4 sunlight;float4 ambient;
 float4 lightNorm;float4 blueDensity;float4 controls;float4 blueHorizon;float4 glow;
 float4 direction;float4 extent;
};
Texture2D<float> checkpoint:register(t0);SamplerState depthSampler:register(s0);
struct V{float4 p:SV_Position;float2 uv:TEXCOORD0;};
V vs(uint id:SV_VertexID){const float2 points[3]={float2(-1,1),float2(-1,-3),float2(3,1)};
 V v;v.p=float4(points[id],0,1);v.uv=points[id]*.5+.5;return v;}
float address(float value,uint mode){if(mode==1)return frac(value);
 if(mode==2){float v=frac(value*.5)*2;return min(v,2-v);}return saturate(value);}
float depthAt(float2 uv){
#ifdef SOURCE_DEPTH_POINT
 int2 maximum=int2(extent.zw)-1;
 int2 pixel=clamp(int2(floor(float2(address(uv.x,SOURCE_DEPTH_U),address(uv.y,SOURCE_DEPTH_V))*extent.zw)),int2(0,0),maximum);
 pixel.y=maximum.y-pixel.y;return checkpoint.Load(int3(pixel,0));
#else
 return checkpoint.SampleLevel(depthSampler,float2(uv.x,1-uv.y),0);
#endif
}
float3 sourceSrgbToLinear(float3 value){return float3(value.x<=.04045?value.x/12.92:pow((value.x+.055)/1.055,2.4),
 value.y<=.04045?value.y/12.92:pow((value.y+.055)/1.055,2.4),
 value.z<=.04045?value.z/12.92:pow((value.z+.055)/1.055,2.4));}
float4 ps(V v):SV_Target{
 float depth=depthAt(v.uv);if(depth>=1)discard;
 float4 p=mul(inverseProjection,float4(v.uv*2-1,depth*2-1,1));float3 eye=p.xyz/p.w;
 if(!(waterPlane.w>0 || dot(eye,waterPlane.xyz)+waterPlane.w>0))return float4(0,0,0,1);
 float3 rel=eye;if(abs(rel.y)>controls.z)rel*=controls.z/rel.y;
 float distance=length(rel);float3 normal=normalize(rel);
 float3 lightAtten=(blueDensity.xyz+controls.x*.25)*(controls.y*controls.z);
 float3 sunlit=sunlight.xyz*exp(-lightAtten/max(1e-6,lightNorm.y));
 float3 combined=max(blueDensity.xyz+controls.x,1e-6);
 float3 blueWeight=blueDensity.xyz/combined,hazeWeight=controls.x/combined;
 float3 atten=exp(-combined*(distance*controls.y)*controls.w);
 float hazeGlow=dot(normal,lightNorm.xyz)*max(0,dot(direction.xyz,normal));
 hazeGlow=max(1-hazeGlow,.001)*glow.x;
 hazeGlow=clamp(pow(hazeGlow,glow.z),-100000,100000);
 hazeGlow=(hazeGlow+.25)*glow.w;
 float3 cloudAmbient=ambient.xyz+(1-ambient.xyz)*blueDensity.w*.5;
 float3 clearSun=sunlit*(1-blueDensity.w);
 float3 additive=blueHorizon.xyz*blueWeight*(clearSun+cloudAmbient)+blueHorizon.w*hazeWeight*(clearSun*hazeGlow+cloudAmbient);
 additive=min(additive*(1-atten),10);
 return max(float4(sourceSrgbToLinear(additive*2)*direction.w,atten.r),0);
}
)hlsl";
    }
public:
    HRESULT create(ID3D12Device* device,const ProbeDefaultAtmosphereSnapshot& snapshot)
    {
        if(mCreated || !device || !snapshot.validFor(snapshot.frame,snapshot.extent))return E_INVALIDARG;
        mDevice=device;mSnapshot=snapshot;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&mIdentity));if(FAILED(hr))return hr;
        if(!snapshot.enabled){mCreated=true;return S_OK;}
        hr=mCheckpoint.create(device,snapshot.extent,snapshot.checkpointExtent,snapshot.copySampling);if(FAILED(hr))return hr;
        const char* values[]{"0","1","2"};const auto& sampler=snapshot.depthSampler;
        D3D_SHADER_MACRO macros[]={{"SOURCE_DEPTH_POINT","1"},{"SOURCE_DEPTH_U",values[static_cast<unsigned>(sampler.u)]},
            {"SOURCE_DEPTH_V",values[static_cast<unsigned>(sampler.v)]},{nullptr,nullptr}};
        Com<ID3DBlob> vs,ps,error,serialized;
        const auto compiled=[&](HRESULT value){if(FAILED(value) && error)mDiagnostics.assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return value;};
        hr=compiled(D3DCompile(shader(),std::strlen(shader()),"native-default-atmosphere",sampler.filter==WaterSceneFilter::Point?macros:nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error));if(FAILED(hr))return hr;
        hr=compiled(D3DCompile(shader(),std::strlen(shader()),"native-default-atmosphere",sampler.filter==WaterSceneFilter::Point?macros:nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error));if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        D3D12_ROOT_PARAMETER roots[2]{};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        roots[0].Descriptor={0,0};roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[1].DescriptorTable={1,&range};roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        const auto address=[](WaterSceneAddress mode){return mode==WaterSceneAddress::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
            mode==WaterSceneAddress::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;};
        D3D12_STATIC_SAMPLER_DESC state{};state.Filter=sampler.filter==WaterSceneFilter::Point?D3D12_FILTER_MIN_MAG_MIP_POINT:D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        state.AddressU=address(sampler.u);state.AddressV=address(sampler.v);state.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        state.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;state.MaxAnisotropy=1;state.MaxLOD=D3D12_FLOAT32_MAX;state.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC root{2,roots,1,&state,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr))return hr;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr))return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=mRoot.Get();
        pipeline.VS={vs->GetBufferPointer(),vs->GetBufferSize()};pipeline.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX;pipeline.SampleDesc.Count=1;pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pipeline.RasterizerState.DepthClipEnable=TRUE;
        pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        auto& blend=pipeline.BlendState.RenderTarget[0];blend.BlendEnable=TRUE;
        blend.SrcBlend=D3D12_BLEND_ONE;blend.DestBlend=D3D12_BLEND_SRC_ALPHA;blend.BlendOp=D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha=D3D12_BLEND_ZERO;blend.DestBlendAlpha=D3D12_BLEND_SRC_ALPHA;blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.LogicOp=D3D12_LOGIC_OP_NOOP;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.NumRenderTargets=1;pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&mPipeline));if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=1;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSrv));if(FAILED(hr))return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mRtv));if(FAILED(hr))return hr;
        std::array<float,64> data{};const auto& light=snapshot.lighting;const auto& atmosphere=snapshot.atmosphere;
        std::copy(snapshot.inverseProjection.begin(),snapshot.inverseProjection.end(),data.begin());
        std::copy(snapshot.waterPlane.begin(),snapshot.waterPlane.end(),data.begin()+16);
        std::copy(light.sunlight.begin(),light.sunlight.end(),data.begin()+20);std::copy(light.ambient.begin(),light.ambient.end(),data.begin()+24);
        std::copy(light.lightNorm.begin(),light.lightNorm.end(),data.begin()+28);std::copy(light.blueDensity.begin(),light.blueDensity.end(),data.begin()+32);
        data[35]=light.cloudShadow;data[36]=light.hazeDensity;data[37]=light.densityMultiplier;data[38]=light.maxY;data[39]=atmosphere.distanceMultiplier;
        std::copy(atmosphere.blueHorizon.begin(),atmosphere.blueHorizon.end(),data.begin()+40);data[43]=atmosphere.hazeHorizon;
        std::copy(atmosphere.glow.begin(),atmosphere.glow.end(),data.begin()+44);data[47]=atmosphere.sunMoonGlowFactor;
        std::copy(light.lightDirection.begin(),light.lightDirection.end(),data.begin()+48);data[51]=atmosphere.skyHdrScale;
        data[52]=float(snapshot.extent.width);data[53]=float(snapshot.extent.height);data[54]=float(snapshot.checkpointExtent.width);data[55]=float(snapshot.checkpointExtent.height);
        hr=water_haze_detail::buffer(device,sizeof(data),data.data(),mConstants);if(FAILED(hr))return hr;
        mCreated=true;return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth)
    {
        if(!mCreated || mAttempted || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !water_haze_detail::sameDevice(list,mIdentity.Get()) || !color || !depth || color==depth)return E_INVALIDARG;
        mAttempted=true;mColor=color;mDepth=depth;
        if(!mSnapshot.enabled){mRecorded=true;return S_OK;}
        HRESULT hr=mCheckpoint.record(list,color,depth);if(FAILED(hr))return hr;
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;
        mDevice->CreateShaderResourceView(mCheckpoint.depth(),&view,mSrv->GetCPUDescriptorHandleForHeapStart());
        mDevice->CreateRenderTargetView(color,nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        water_haze_detail::transition(list,mCheckpoint.depth(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        const D3D12_VIEWPORT vp{0,0,float(mSnapshot.extent.width),float(mSnapshot.extent.height),0,1};
        const D3D12_RECT rect{0,0,LONG(mSnapshot.extent.width),LONG(mSnapshot.extent.height)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);list->SetPipelineState(mPipeline.Get());list->SetGraphicsRootSignature(mRoot.Get());
        ID3D12DescriptorHeap* heaps[]{mSrv.Get()};list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress());list->SetGraphicsRootDescriptorTable(1,mSrv->GetGPUDescriptorHandleForHeapStart());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
        water_haze_detail::transition(list,mCheckpoint.depth(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        mRecorded=true;return S_OK;
    }
    bool recorded() const{return mRecorded;}
    const std::string& diagnostics() const{return mDiagnostics;}
};

class ProbeDefaultPostRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDeviceIdentity;
    ProbeDefaultPostSnapshot mSnapshot;
    Extent mExtent;
    std::shared_ptr<WaterExclusionRenderer> mExclusion;
    ReflectionProbeWaterCheckpoint mWaterCheckpoint;
    ProbeSourceWaterHazeRenderer mWater;
    ProbeDefaultAtmosphereRecording mAtmosphere;
    Com<ID3D12Resource> mColor,mDepth;
    Com<ID3D12GraphicsCommandList> mList;
    bool mCreated=false,mBefore=false,mAfter=false;
    std::string mDiagnostics;
public:
    HRESULT create(ID3D12Device* device,const ProbeDefaultPostSnapshot& snapshot,Extent extent,
        std::shared_ptr<WaterExclusionRenderer> exclusion)
    {
        if(mCreated || !device || !snapshot.validFor(snapshot.atmosphere.frame,extent) || !exclusion ||
            !exclusion->ready() || !exclusion->matchesDevice(device) || exclusion->frame()!=snapshot.atmosphere.frame)return E_INVALIDARG;
        mSnapshot=snapshot;mExtent=extent;mExclusion=std::move(exclusion);
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&mDeviceIdentity));if(FAILED(hr))return hr;
        hr=mAtmosphere.create(device,snapshot.atmosphere);if(FAILED(hr)){
            mDiagnostics="atmosphere-create: "+mAtmosphere.diagnostics();return hr;}
        if(snapshot.waterHaze.snapshot.parameters().enabled)
        {
            const auto& water=snapshot.waterHaze;
            if(mExclusion->extent().width!=water.exclusionExtent.width || mExclusion->extent().height!=water.exclusionExtent.height)return E_INVALIDARG;
            hr=mWaterCheckpoint.create(device,extent,water.checkpointExtent,water.copySampling);if(FAILED(hr))return hr;
            hr=mWater.create(device,water.snapshot,water.checkpointExtent,water.exclusionExtent,&mDiagnostics);if(FAILED(hr))return hr;
        }
        mCreated=true;return S_OK;
    }
    HRESULT recordBeforeWater(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth)
    {
        if(!mCreated || mBefore || !list || !water_haze_detail::sameDevice(list,mDeviceIdentity.Get()))return E_INVALIDARG;
        mBefore=true;mList=list;mColor=color;mDepth=depth;
        HRESULT hr=S_OK;if(!mExclusion->recorded()){hr=mExclusion->record(list);if(FAILED(hr))return hr;}
        const auto& water=mSnapshot.waterHaze;
        if(water.snapshot.parameters().enabled)
        {
            hr=mWaterCheckpoint.record(list,color,depth);if(FAILED(hr))return hr;
            hr=mWater.record(list,color,depth,mWaterCheckpoint.depth(),mExclusion->texture(),mExtent.width,mExtent.height);if(FAILED(hr))return hr;
        }
        if(water.snapshot.parameters().aboveWater<0)return mAtmosphere.record(list,color,depth);
        return S_OK;
    }
    HRESULT recordAfterWater(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth)
    {
        if(!mBefore || mAfter || mList.Get()!=list || mColor.Get()!=color || mDepth.Get()!=depth)return E_INVALIDARG;
        mAfter=true;if(mSnapshot.waterHaze.snapshot.parameters().aboveWater>0)return mAtmosphere.record(list,color,depth);
        return S_OK;
    }
    bool recorded() const{return mBefore && mAfter && mAtmosphere.recorded();}
    const std::string& diagnostics() const{return mDiagnostics;}
};
}
