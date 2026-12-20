// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow_filter_parameters.h"
#include "firedodo_native_opaque_geometry_frame.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
inline const char* nativeDirectionalShadowFilterShader()
{
    return R"(
cbuffer FilterParameters:register(b0) {
    row_major float4x4 inverseProjection;
    float4 screenConfig; // width,height,lightMapHdr,finalPass
    float4 blurConfig; // delta.xy,dist_factor,kern_scale
    float4 kernel[4];
    float4 textureWraps; // depth U/V, light U/V
    float4 textureFilters; // depth Linear=1, Point=0
};
Texture2D<float> depthMap:register(t0);
Texture2D<float4> normalMap:register(t1);
Texture2D<float> lightMap:register(t2);
SamplerState depthSampler:register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 p=float2((id<<1)&2,id&2); return float4(p*float2(2,-2)+float2(-1,1),0,1);
}
int addressPixel(float pixel,float extent,float wrap) {
    if(wrap<.5) return int(clamp(pixel,0,extent-1));
    float period=wrap<1.5?extent:2*extent;
    pixel-=floor(pixel/period)*period;
    if(wrap>1.5 && pixel>=extent) pixel=period-1-pixel;
    return int(clamp(pixel,0,extent-1));
}
int2 screenPixel(float2 glUv,float2 wraps) {
    // GL point selection/addressing happens before reversing native rows.
    float2 pixel=floor(glUv*screenConfig.xy);
    int x=addressPixel(pixel.x,screenConfig.x,wraps.x);
    int y=addressPixel(pixel.y,screenConfig.y,wraps.y);
    return int2(x,int(screenConfig.y)-1-y);
}
float getDepth(float2 glUv) {
    if(textureFilters.x<.5)
        return depthMap.Load(int3(screenPixel(glUv,textureWraps.xy),0));
    // Preserve source hardware bilinear weights at discontinuities, rather
    // than replacing texture sampling with unquantized manual interpolation.
    return depthMap.SampleLevel(depthSampler,float2(glUv.x,1-glUv.y),0);
}
float3 getPosition(float2 glUv) {
    float depth=getDepth(glUv);
    float4 eye=mul(float4(glUv*2-1,depth,1),inverseProjection);
    return eye.xyz/eye.w;
}
float3 getNormal(float2 glUv) {
    float2 encoded=normalMap.Load(int3(screenPixel(glUv,float2(0,0)),0)).xy*4-2;
    float f=dot(encoded,encoded),g=sqrt(1-f/4);
    return float3(encoded*g,1-f/2);
}
float getLight(float2 glUv) {
    return lightMap.Load(int3(screenPixel(glUv,textureWraps.zw),0));
}
float copyPs(float4 position:SV_Position):SV_Target {
    return lightMap.Load(int3(int2(position.xy),0));
}
float blurPs(float4 position:SV_Position):SV_Target {
    float2 uv=float2(position.x/screenConfig.x,1-position.y/screenConfig.y);
    float3 normal=getNormal(uv),eye=getPosition(uv);
    float centre=getLight(uv);
    float2 delta=blurConfig.w*blurConfig.xy/(1+normal.xy*normal.xy);
    delta/=max(-eye.z*blurConfig.z,1);
    float weight=kernel[0].x,color=weight*centre;
    float tolerance=eye.z*eye.z*.00005;
    float2 pixel=uv*screenConfig.xy;
    float jitter=.5*(pixel.x+pixel.y); jitter-=floor(jitter); jitter*=2;
    pixel+=(jitter-.5)*kernel[1].z*delta*.5;
    float3 taps[7]; taps[0]=kernel[0].xyz; taps[2]=kernel[1].xyz;
    taps[4]=kernel[2].xyz; taps[6]=kernel[3].xyz;
    taps[1]=(taps[0]+taps[2])*.5; taps[3]=(taps[2]+taps[4])*.5; taps[5]=(taps[4]+taps[6])*.5;
    [unroll] for(int side=0;side<2;++side) {
        [unroll] for(int index=1;index<7;++index) {
            float2 sampleUv=(pixel+taps[index].z*delta*2*(side==0?1:-1))/screenConfig.xy;
            float distance=dot(normal,getPosition(sampleUv)-eye);
            if(distance*distance<=tolerance) {
                color+=getLight(sampleUv)*taps[index].x; weight+=taps[index].x;
            }
        }
    }
    float result=max(color/weight,0);
    // Horizontal is physically stored in half. The final R32 plane retains
    // the actual final light-map half or deterministic nearest UNORM value.
    // Driver-specific GL dithering patterns are outside this store contract.
    if(screenConfig.w>.5) result=screenConfig.z>.5?f16tof32(f32tof16(result)):
        floor(saturate(result)*255+.5)/255;
    return result;
}
)";
}

class DirectionalShadowVisibilityFrame;
class DirectionalShadowFilterFrame
{
    friend class DirectionalShadowVisibilityFrame;
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,3> mPipelines;
    Com<ID3D12DescriptorHeap> mSrv,mSamplers,mOutputSrv,mRtv;
    std::array<Com<ID3D12Resource>,3> mTargets;
    std::array<Com<IUnknown>,28> mGeometryDependencies{};
    std::vector<Com<IUnknown>> mRawDependencies;
    Com<ID3D12Resource> mRaw,mNormal,mDepth,mConstants;
    Com<ID3D12GraphicsCommandList> mList;
    DirectionalShadowFilterParameters mParameters;
    bool mAttempted=false,mValid=false;
    static HRESULT compile(const char* entry,const char* target,Com<ID3DBlob>& shader,std::string* diagnostic)
    {
        const auto* source=nativeDirectionalShadowFilterShader(); Com<ID3DBlob> error;
        const HRESULT hr=D3DCompile(source,std::strlen(source),"native-directional-shadow-filter",nullptr,nullptr,
            entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&shader,&error);
        if(FAILED(hr) && diagnostic && error)
            diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
        return hr;
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const OpaqueGeometryFrame& geometry,ID3D12Resource* raw,
        const DirectionalShadowFilterParameters& parameters,std::vector<Com<IUnknown>> rawDependencies,
        std::string* diagnostic)
    {
        using namespace opaque_geometry_detail;
        if(diagnostic) diagnostic->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !geometry.valid() ||
           !geometry.matchesDevice(device) || !parameters.validFor(geometry.frame(),geometry.extent()) || !raw)
            return E_INVALIDARG;
        Com<IUnknown> identity; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(!sameDevice(list,identity.Get()) || !sameDevice(raw,identity.Get())) return E_INVALIDARG;
        const auto extent=parameters.extent;
        const auto validateTexture=[&](ID3D12Resource* resource,DXGI_FORMAT format) {
            if(!resource || !sameDevice(resource,identity.Get())) return false;
            const auto desc=resource->GetDesc();
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==extent.width &&
                desc.Height==extent.height && desc.DepthOrArraySize==1 && desc.MipLevels==1 &&
                desc.SampleDesc.Count==1 && desc.SampleDesc.Quality==0 && desc.Format==format &&
                !(desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
        };
        if(!validateTexture(raw,DXGI_FORMAT_R32_FLOAT) ||
           !validateTexture(geometry.depth(),DXGI_FORMAT_R32_TYPELESS) ||
           !validateTexture(geometry.normal(),DXGI_FORMAT_R32G32B32A32_FLOAT) ||
           raw==geometry.depth() || raw==geometry.normal()) return E_INVALIDARG;
        mAttempted=true; DirectionalShadowFilterFrame candidate;
        candidate.mDevice=identity; candidate.mParameters=parameters; candidate.mRaw=raw;
        candidate.mDepth=geometry.depth(); candidate.mNormal=geometry.normal();
        candidate.mGeometryDependencies=geometry.retainDependencies(); candidate.mRawDependencies=std::move(rawDependencies);
        const DXGI_FORMAT formats[3]={parameters.lightMapHdr?DXGI_FORMAT_R16_FLOAT:DXGI_FORMAT_R8_UNORM,
            DXGI_FORMAT_R16_FLOAT,DXGI_FORMAT_R32_FLOAT};
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC texture={}; texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texture.Width=extent.width; texture.Height=extent.height; texture.DepthOrArraySize=texture.MipLevels=1;
        texture.SampleDesc.Count=1; texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        for(unsigned phase=0;phase<3;++phase) {
            if(phase==1 && !parameters.blurEnabled) continue;
            texture.Format=formats[phase]; D3D12_CLEAR_VALUE clear={}; clear.Format=texture.Format; clear.Color[0]=1;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&texture,D3D12_RESOURCE_STATE_RENDER_TARGET,
                &clear,IID_PPV_ARGS(&candidate.mTargets[phase])); if(FAILED(hr)) return hr;
        }
        const auto makeHeap=[&](D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool visible,Com<ID3D12DescriptorHeap>& result) {
            D3D12_DESCRIPTOR_HEAP_DESC desc={}; desc.Type=type; desc.NumDescriptors=count;
            desc.Flags=visible?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            return device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&result));
        };
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,3,false,candidate.mRtv); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,9,true,candidate.mSrv); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,3,true,candidate.mSamplers); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,false,candidate.mOutputSrv); if(FAILED(hr)) return hr;
        Com<ID3DBlob> vertex,copyPixel,blurPixel,serialized,error;
        hr=compile("vs","vs_5_0",vertex,diagnostic); if(FAILED(hr)) return hr;
        hr=compile("copyPs","ps_5_0",copyPixel,diagnostic); if(FAILED(hr)) return hr;
        if(parameters.blurEnabled) { hr=compile("blurPs","ps_5_0",blurPixel,diagnostic); if(FAILED(hr)) return hr; }
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0};
        D3D12_DESCRIPTOR_RANGE samplerRange={D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0};
        D3D12_ROOT_PARAMETER roots[3]={}; roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        roots[0].Descriptor={0,0}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[1].DescriptorTable={1,&range};
        roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[2].DescriptorTable={1,&samplerRange};
        roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC root={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) { if(diagnostic && error) diagnostic->assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; }
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&candidate.mRoot));
        if(FAILED(hr)) return hr;
        for(unsigned phase=0;phase<3;++phase) {
            if(phase==1 && !parameters.blurEnabled) continue;
            const auto& pixel=phase && parameters.blurEnabled?blurPixel:copyPixel;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso={}; pso.pRootSignature=candidate.mRoot.Get();
            pso.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; pso.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED;
            pso.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pso.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable=TRUE; pso.SampleMask=UINT_MAX; pso.SampleDesc.Count=1;
            pso.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            pso.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.NumRenderTargets=1; pso.RTVFormats[0]=formats[phase];
            hr=device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&candidate.mPipelines[phase])); if(FAILED(hr)) return hr;
        }
        const UINT rtvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        const UINT srvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT samplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart();
        auto srv=candidate.mSrv->GetCPUDescriptorHandleForHeapStart();
        auto samplerHandle=candidate.mSamplers->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels=1; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        const auto address=[](SkyTextureWrap wrap) {
            return wrap==SkyTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                wrap==SkyTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        };
        for(unsigned phase=0;phase<3;++phase) {
            if(phase!=1 || parameters.blurEnabled) device->CreateRenderTargetView(candidate.mTargets[phase].Get(),nullptr,rtv);
            ID3D12Resource* light=phase==0?raw:(phase==2 && !parameters.blurEnabled?
                candidate.mTargets[0].Get():candidate.mTargets[phase-1].Get());
            ID3D12Resource* sources[3]={candidate.mDepth.Get(),candidate.mNormal.Get(),light};
            for(unsigned binding=0;binding<3;++binding) {
                view.Format=binding==0?DXGI_FORMAT_R32_FLOAT:binding==1?DXGI_FORMAT_R32G32B32A32_FLOAT:
                    (phase==0?DXGI_FORMAT_R32_FLOAT:(phase==2 && !parameters.blurEnabled?formats[0]:formats[phase-1]));
                device->CreateShaderResourceView(sources[binding],&view,srv); srv.ptr+=srvStep;
            }
            D3D12_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            sampler.MaxAnisotropy=1; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; sampler.MaxLOD=D3D12_FLOAT32_MAX;
            if(phase && parameters.blurEnabled) {
                sampler.AddressU=address(parameters.blur[phase-1].depthWrapU);
                sampler.AddressV=address(parameters.blur[phase-1].depthWrapV);
            }
            device->CreateSampler(&sampler,samplerHandle); samplerHandle.ptr+=samplerStep; rtv.ptr+=rtvStep;
        }
        view.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(candidate.mTargets[2].Get(),&view,candidate.mOutputSrv->GetCPUDescriptorHandleForHeapStart());
        D3D12_HEAP_PROPERTIES upload={}; upload.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=3*256; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr=device->CreateCommittedResource(&upload,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,
            IID_PPV_ARGS(&candidate.mConstants)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0}; hr=candidate.mConstants->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memset(mapped,0,3*256);
        for(unsigned phase=0;phase<3;++phase) {
            std::array<float,48> values{};
            values[16]=float(extent.width); values[17]=float(extent.height);
            values[18]=parameters.lightMapHdr?1.f:0.f; values[19]=phase==2?1.f:0.f;
            if(phase && parameters.blurEnabled) {
                const auto& blur=parameters.blur[phase-1];
                std::copy(blur.inverseProjection.begin(),blur.inverseProjection.end(),values.begin());
                values[20]=blur.delta[0]; values[21]=blur.delta[1]; values[22]=blur.distFactor; values[23]=blur.kernScale;
                for(unsigned tap=0;tap<4;++tap) std::copy(blur.kernel[tap].begin(),blur.kernel[tap].end(),values.begin()+24+4*tap);
                values[40]=float(blur.depthWrapU); values[41]=float(blur.depthWrapV);
                values[42]=float(blur.lightWrapU); values[43]=float(blur.lightWrapV); values[44]=blur.depthLinear?1.f:0.f;
            }
            std::memcpy(static_cast<std::uint8_t*>(mapped)+phase*256,values.data(),sizeof(values));
        }
        candidate.mConstants->Unmap(0,nullptr);
        // Every admission/allocation/shader completes before the first command.
        ID3D12DescriptorHeap* heaps[]={candidate.mSrv.Get(),candidate.mSamplers.Get()}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootSignature(candidate.mRoot.Get());
        const D3D12_VIEWPORT viewport={0,0,float(extent.width),float(extent.height),0,1};
        const D3D12_RECT scissor={0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart();
        auto gpu=candidate.mSrv->GetGPUDescriptorHandleForHeapStart();
        auto samplerGpu=candidate.mSamplers->GetGPUDescriptorHandleForHeapStart();
        for(unsigned phase=0;phase<3;++phase) {
            if(phase!=1 || parameters.blurEnabled) {
                list->OMSetRenderTargets(1,&rtv,FALSE,nullptr); list->SetPipelineState(candidate.mPipelines[phase].Get());
                list->SetGraphicsRootConstantBufferView(0,candidate.mConstants->GetGPUVirtualAddress()+phase*256);
                list->SetGraphicsRootDescriptorTable(1,gpu); list->SetGraphicsRootDescriptorTable(2,samplerGpu);
                list->DrawInstanced(3,1,0,0);
                transition(list,candidate.mTargets[phase].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead);
            }
            rtv.ptr+=rtvStep; gpu.ptr+=3*UINT64(srvStep); samplerGpu.ptr+=samplerStep;
        }
        candidate.mList=list; candidate.mAttempted=true; candidate.mValid=true; *this=std::move(candidate); return S_OK;
    }
public:
    DirectionalShadowFilterFrame()=default;
    DirectionalShadowFilterFrame(const DirectionalShadowFilterFrame&)=delete;
    DirectionalShadowFilterFrame& operator=(const DirectionalShadowFilterFrame&)=delete;
    DirectionalShadowFilterFrame(DirectionalShadowFilterFrame&&)=default;
    DirectionalShadowFilterFrame& operator=(DirectionalShadowFilterFrame&&)=default;
    bool valid() const { return mValid; }
    bool validFor(Id frame,Extent extent) const { return mValid && mParameters.validFor(frame,extent); }
    const DirectionalShadowFilterParameters& parameters() const { return mParameters; }
    ID3D12Resource* raw() const { return mValid?mTargets[0].Get():nullptr; }
    ID3D12Resource* firstBlur() const { return mValid?mTargets[1].Get():nullptr; }
    ID3D12Resource* resource() const { return mValid?mTargets[2].Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv() const
    { return mValid?mOutputSrv->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{}; }
    std::vector<Com<IUnknown>> retainDependencies() const
    {
        std::vector<Com<IUnknown>> result; if(!mValid) return result;
        result.reserve(47+mRawDependencies.size());
        const auto retain=[&](IUnknown* value) { if(value) result.emplace_back(value); };
        retain(mDevice.Get()); retain(mRoot.Get());
        for(const auto& pipeline:mPipelines) retain(pipeline.Get());
        retain(mSrv.Get()); retain(mSamplers.Get()); retain(mOutputSrv.Get()); retain(mRtv.Get());
        for(const auto& target:mTargets) retain(target.Get());
        retain(mRaw.Get()); retain(mNormal.Get()); retain(mDepth.Get()); retain(mConstants.Get()); retain(mList.Get());
        for(const auto& value:mGeometryDependencies) retain(value.Get());
        for(const auto& value:mRawDependencies) retain(value.Get());
        return result;
    }
};
}
