// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_ambient_occlusion_parameters.h"
#include "firedodo_native_opaque_geometry_frame.h"
#include "firedodo_native_sky_upload.h"
#include <array>
#include <cstring>
#include <string>

namespace firedodo_native
{
inline const char* nativeAmbientOcclusionShader()
{
    return R"(
cbuffer Parameters:register(b0) {
    row_major float4x4 inverseProjection;
    float4 screenConfig; // width,height,enabled,use_gtao
    float4 aoConfig; // ssao_radius,max_radius,factor,factor_inv
    float4 algorithm; // gtao_radius,projection_matrix[0][0],lightMapHdr,finalPass
    float4 blurConfig; // delta.xy,dist_factor,kern_scale
    float4 kernel[4];
    float4 textureWraps; // depth U/V, light U/V: Clamp=0, Repeat=1, Mirror=2
    float4 textureFilters; // depth Linear=1, Point=0; remaining lanes reserved
};
Texture2D<float> depthMap:register(t0);
Texture2D<float4> normalMap:register(t1);
Texture2D<float4> noiseMap:register(t2);
Texture2D<float> lightMap:register(t3);
SamplerState depthSampler:register(s0);
SamplerState normalSampler:register(s1);
SamplerState lightSampler:register(s2);
SamplerState noiseSampler:register(s3);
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
int2 addressedScreenPixel(float2 pixel,float2 wraps) {
    int x=addressPixel(pixel.x,screenConfig.x,wraps.x);
    int y=addressPixel(pixel.y,screenConfig.y,wraps.y);
    return int2(x,int(screenConfig.y)-1-y);
}
int2 screenPixel(float2 glUv,float2 wraps) {
    // Point sampling chooses floor(GLuv*extent) before addressing. Flipping
    // normalized V first would choose the wrong row on exact texel boundaries
    // and at the Repeat seam. Keep the GL integer choice, then flip storage Y.
    return addressedScreenPixel(floor(glUv*screenConfig.xy),wraps);
}
float getDepth(float2 glUv) {
    if(textureFilters.x<.5)
        return depthMap.Load(int3(screenPixel(glUv,textureWraps.xy),0));
    // GL Linear uses the four neighbours around uv*extent-.5. Address each
    // integer texel before flipping its storage row, including Repeat seams
    // and Mirror endpoints; never address/flip the normalized UV first.
    float2 texel=glUv*screenConfig.xy-.5;
    float2 base=floor(texel),weight=texel-base;
    float a=depthMap.Load(int3(addressedScreenPixel(base,textureWraps.xy),0));
    float b=depthMap.Load(int3(addressedScreenPixel(base+float2(1,0),textureWraps.xy),0));
    float c=depthMap.Load(int3(addressedScreenPixel(base+float2(0,1),textureWraps.xy),0));
    float d=depthMap.Load(int3(addressedScreenPixel(base+float2(1,1),textureWraps.xy),0));
    return lerp(lerp(a,b,weight.x),lerp(c,d,weight.x),weight.y);
}
float3 getPosition(float2 glUv) {
    float depth=getDepth(glUv);
    float4 eye=mul(float4(glUv*2-1,depth,1),inverseProjection);
    return eye.xyz/eye.w;
}
float3 getNormal(float2 glUv) {
    float2 enc=normalMap.Load(int3(screenPixel(glUv,float2(0,0)),0)).xy*4-2;
    float f=dot(enc,enc); float g=sqrt(1-f/4);
    return float3(enc*g,1-f/2);
}
float getLight(float2 glUv) { return lightMap.Load(int3(screenPixel(glUv,textureWraps.zw),0)); }
float gtao(float3 P,float3 norm,float2 uv) {
    if(dot(norm,norm)<.1 || -P.z>60) return 1;
    float3 N=normalize(norm);
    float fade=saturate((60-(-P.z))/25);
    float radius=max(algorithm.x,.1);
    float screenRadius=clamp((radius*algorithm.y*.5)/(-P.z),3/screenConfig.x,.22);
    int2 pixel=int2(uv*screenConfig.xy);
    int bayer=((pixel.x&3)^((pixel.y&3)*2));
    float phi=float(bayer)*(1.0/8.0)*3.14159265;
    float2 aspect=float2(1,screenConfig.x/max(screenConfig.y,1));
    float total=0,thickness=.25*radius;
    [loop] for(int slice=0;slice<3;++slice) {
        float angle=phi+float(slice)*(3.14159265/3);
        float2 direction=float2(cos(angle),sin(angle))*aspect;
        float horizons[2]={0,0};
        [unroll] for(int side=0;side<2;++side) {
            [loop] for(int stepIndex=1;stepIndex<=3;++stepIndex) {
                float t=pow(float(stepIndex)/3,1.35)*screenRadius;
                float2 sampleUv=uv+direction*t*(side==0?1:-1);
                if(sampleUv.x<.001 || sampleUv.x>.999 || sampleUv.y<.001 || sampleUv.y>.999) break;
                float3 D=getPosition(sampleUv)-P;
                float distanceSquared=dot(D,D),distance=sqrt(distanceSquared);
                if(distance>.001 && distance<radius) {
                    float falloff=saturate(1-distanceSquared/(radius*radius));
                    float nd=dot(D,N);
                    float weight=saturate(1-max(0,nd-thickness)/(radius*.35));
                    float elevation=max(0,nd/distance)*weight;
                    horizons[side]=max(horizons[side],elevation*falloff);
                }
            }
        }
        total+=(horizons[0]+horizons[1])*.5;
    }
    float raw=saturate(1-(total/3)*aoConfig.z);
    float multibounce=raw*((1+.35*raw)/1.35);
    return lerp(1,saturate(multibounce),fade);
}
float ssao(float3 P,float3 N,float2 uv) {
    float2 reflection=noiseMap.SampleLevel(noiseSampler,uv*(screenConfig.xy/128),0).xy;
    static const float2 offsets[8]={
        float2(-1,0)*(.125*.125),float2(1,0)*(.250*.250),
        float2(0,1)*(.375*.375),float2(0,-1)*(.500*.500),
        float2(.7071,.7071)*(.625*.625),float2(-.7071,-.7071)*(.750*.750),
        float2(-.7071,.7071)*(.875*.875),float2(.7071,-.7071)};
    float hidden=0,points=0;
    float scale=min(aoConfig.x/-P.z,aoConfig.y);
    [unroll] for(int index=0;index<8;++index) {
        float2 sampleUv=uv+scale*reflect(offsets[index]/screenConfig.xy,reflection);
        float3 S=getPosition(sampleUv);
        float3 D=P-S; float distanceSquared=dot(D,D);
        float funky=dot(S-.05*N-P,N)>0?1:0;
        hidden+=funky*min(1/distanceSquared,aoConfig.w);
        points+=D.z>-1?1:0;
    }
    hidden=min(aoConfig.z*hidden/points,1);
    float result=1-((points>0?1:0)*hidden);
    return min(max(result,0),1);
}
float aoPs(float4 position:SV_Position):SV_Target {
    if(screenConfig.z<.5) return 1;
    float2 uv=float2(position.x/screenConfig.x,1-position.y/screenConfig.y);
    // The cleared native opaque bank represents the GL far/sky case. Its
    // visibility is neutral; avoid decoding an uninitialized clear normal.
    if(depthMap.Load(int3(int2(position.xy),0))>=1) return 1;
    float3 P=getPosition(uv),N=getNormal(uv);
    return saturate(screenConfig.w>.5?gtao(P,N,uv):ssao(P,N,uv));
}
float blurPs(float4 position:SV_Position):SV_Target {
    float2 uv=float2(position.x/screenConfig.x,1-position.y/screenConfig.y);
    float3 N=getNormal(uv),P=getPosition(uv);
    float centre=getLight(uv);
    float2 delta=blurConfig.w*blurConfig.xy/(1+N.xy*N.xy);
    delta/=max(-P.z*blurConfig.z,1);
    float weight=kernel[0].y,col=weight*centre;
    float tolerance=P.z*P.z*.00005;
    float2 pixels=uv*screenConfig.xy;
    float mod=.5*(pixels.x+pixels.y); mod-=floor(mod); mod*=2;
    pixels+=(mod-.5)*kernel[1].z*delta*.5;
    float3 taps[7]; taps[0]=kernel[0].xyz; taps[2]=kernel[1].xyz;
    taps[4]=kernel[2].xyz; taps[6]=kernel[3].xyz;
    taps[1]=(taps[0]+taps[2])*.5; taps[3]=(taps[2]+taps[4])*.5; taps[5]=(taps[4]+taps[6])*.5;
    [unroll] for(int side=0;side<2;++side) {
        [unroll] for(int index=1;index<7;++index) {
            float2 sampleUv=(pixels+taps[index].z*delta*2*(side==0?1:-1))/screenConfig.xy;
            float d=dot(N,getPosition(sampleUv)-P);
            if(d*d<=tolerance) { col+=getLight(sampleUv)*taps[index].y; weight+=taps[index].y; }
        }
    }
    float result=max(col/weight,0);
    // Horizontal stores half. Final R32 preserves that target precision or
    // deterministic nearest UNORM. GL driver-specific dithering is a separate
    // quantization boundary; its pattern is not part of the native AO contract.
    if(algorithm.w>.5) result=algorithm.z>.5?f16tof32(f32tof16(result)):
        floor(saturate(result)*255+.5)/255;
    return result;
})";
}

class AmbientOcclusionFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,3> mPipelines;
    Com<ID3D12DescriptorHeap> mSrv,mOutputSrv,mRtv,mSamplers;
    std::array<Com<ID3D12Resource>,3> mTargets;
    std::array<Com<IUnknown>,28> mGeometryOwners{};
    Com<ID3D12Resource> mNormal,mDepth,mConstants;
    Com<ID3D12GraphicsCommandList> mList;
    SkyTextureUpload mNoise;
    AmbientOcclusionParameters mParameters;
    bool mAttempted=false,mValid=false;
public:
    AmbientOcclusionFrame()=default;
    AmbientOcclusionFrame(const AmbientOcclusionFrame&)=delete;
    AmbientOcclusionFrame& operator=(const AmbientOcclusionFrame&)=delete;
    AmbientOcclusionFrame(AmbientOcclusionFrame&&)=default;
    AmbientOcclusionFrame& operator=(AmbientOcclusionFrame&&)=default;
    bool valid() const { return mValid; }
    bool validFor(Id frame,Extent extent) const { return mValid && frame==mParameters.frame &&
        extent.width==mParameters.extent.width && extent.height==mParameters.extent.height; }
    Id frame() const { return mParameters.frame; }
    Extent extent() const { return mParameters.extent; }
    const AmbientOcclusionParameters& parameters() const { return mParameters; }
    ID3D12Resource* raw() const { return mValid?mTargets[0].Get():nullptr; }
    ID3D12Resource* firstBlur() const { return mValid?mTargets[1].Get():nullptr; }
    ID3D12Resource* resource() const { return mValid?mTargets[2].Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv() const
        { return mValid?mOutputSrv->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{}; }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity; return mValid && device &&
            SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDevice.Get();
    }
    std::array<Com<IUnknown>,46> retainDependencies() const
    {
        std::array<Com<IUnknown>,46> result{};
        if(!mValid) return result;
        result[0]=mDevice; result[1]=mRoot;
        for(unsigned index=0;index<3;++index) result[2+index]=mPipelines[index];
        result[5]=mSrv; result[6]=mOutputSrv; result[7]=mRtv;
        for(unsigned index=0;index<3;++index) result[8+index]=mTargets[index];
        result[11]=mNormal; result[12]=mDepth; result[13]=mConstants; result[14]=mList;
        result[15]=mNoise.texture; result[16]=mNoise.staging;
        for(unsigned index=0;index<28;++index) result[17+index]=mGeometryOwners[index];
        result[45]=mSamplers;
        return result;
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const OpaqueGeometryFrame& geometry,const AmbientOcclusionParameters& parameters,
        const SkyTextureSnapshot* noise=nullptr,std::string* diagnostic=nullptr)
    {
        using namespace opaque_geometry_detail;
        if(diagnostic) diagnostic->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !geometry.valid() ||
            !geometry.matchesDevice(device) || !parameters.valid() || geometry.frame()!=parameters.frame ||
            geometry.extent().width!=parameters.extent.width || geometry.extent().height!=parameters.extent.height)
            return E_INVALIDARG;
        const bool needNoise=parameters.enabled && !parameters.useGtao;
        if(needNoise && (!noise || noise->validate()!=SkyTextureCheck::Ready || noise->mips.size()!=1 ||
            noise->mips[0].width!=128 || noise->mips[0].height!=128 ||
            noise->format!=SkyTextureFormat::LinearRGBA32F || noise->filter!=SkyTextureFilter::Point ||
            noise->u!=SkyTextureWrap::Repeat || noise->v!=SkyTextureWrap::Repeat)) return E_INVALIDARG;
        Com<IUnknown> identity; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(!sameDevice(list,identity.Get())) return E_INVALIDARG;
        mAttempted=true; AmbientOcclusionFrame candidate;
        candidate.mDevice=identity; candidate.mParameters=parameters;
        candidate.mNormal=geometry.normal(); candidate.mDepth=geometry.depth();
        candidate.mGeometryOwners=geometry.retainDependencies();
        const auto extent=parameters.extent;
        const DXGI_FORMAT formats[3]={parameters.lightMapHdr?DXGI_FORMAT_R16_FLOAT:DXGI_FORMAT_R8_UNORM,
            DXGI_FORMAT_R16_FLOAT,DXGI_FORMAT_R32_FLOAT};
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=extent.width; desc.Height=extent.height; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        for(unsigned phase=0;phase<3;++phase) {
            desc.Format=formats[phase]; D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format;
            clear.Color[0]=1.f;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&candidate.mTargets[phase])); if(FAILED(hr)) return hr;
        }
        const auto makeHeap=[&](D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool visible,Com<ID3D12DescriptorHeap>& output) {
            D3D12_DESCRIPTOR_HEAP_DESC config={}; config.Type=type; config.NumDescriptors=count;
            config.Flags=visible?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            return device->CreateDescriptorHeap(&config,IID_PPV_ARGS(&output));
        };
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,3,false,candidate.mRtv); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,false,candidate.mOutputSrv); if(FAILED(hr)) return hr;
        const UINT rtvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        auto rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart();
        for(unsigned phase=0;phase<3;++phase) {
            device->CreateRenderTargetView(candidate.mTargets[phase].Get(),nullptr,rtv); rtv.ptr+=rtvStep;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels=1; view.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(candidate.mTargets[2].Get(),&view,candidate.mOutputSrv->GetCPUDescriptorHandleForHeapStart());
        if(parameters.enabled) {
            if(needNoise) {
                hr=candidate.mNoise.create(device,*noise); if(FAILED(hr)) return hr;
                // Non-comparison sampler; NEVER avoids the ignored-comparison
                // diagnostic on supported newer D3D12 debug layers.
                candidate.mNoise.sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            }
            Com<ID3DBlob> vertex,aoPixel,blurPixel,serialized,error;
            hr=compile(nativeAmbientOcclusionShader(),"vs","vs_5_0",vertex,diagnostic); if(FAILED(hr)) return hr;
            hr=compile(nativeAmbientOcclusionShader(),"aoPs","ps_5_0",aoPixel,diagnostic); if(FAILED(hr)) return hr;
            hr=compile(nativeAmbientOcclusionShader(),"blurPs","ps_5_0",blurPixel,diagnostic); if(FAILED(hr)) return hr;
            D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0};
            D3D12_DESCRIPTOR_RANGE samplerRange={D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,4,0,0,0};
            D3D12_ROOT_PARAMETER roots[3]={}; roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
            roots[0].Descriptor={0,0}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[1].DescriptorTable={1,&range}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[2].DescriptorTable={1,&samplerRange}; roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            D3D12_ROOT_SIGNATURE_DESC root={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
            hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
            if(FAILED(hr)) { if(diagnostic && error) diagnostic->assign(
                static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; }
            hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&candidate.mRoot));
            if(FAILED(hr)) return hr;
            for(unsigned phase=0;phase<3;++phase) {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC pso={}; pso.pRootSignature=candidate.mRoot.Get();
                pso.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
                const auto& pixel=phase==0?aoPixel:blurPixel;
                pso.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                pso.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED;
                pso.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pso.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
                pso.RasterizerState.DepthClipEnable=TRUE; pso.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
                pso.SampleMask=UINT_MAX; pso.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                pso.NumRenderTargets=1; pso.RTVFormats[0]=formats[phase]; pso.SampleDesc.Count=1;
                hr=device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&candidate.mPipelines[phase])); if(FAILED(hr)) return hr;
            }
            hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,12,true,candidate.mSrv); if(FAILED(hr)) return hr;
            hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER,12,true,candidate.mSamplers); if(FAILED(hr)) return hr;
            const UINT srvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            const UINT samplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
            auto handle=candidate.mSrv->GetCPUDescriptorHandleForHeapStart();
            auto samplerHandle=candidate.mSamplers->GetCPUDescriptorHandleForHeapStart();
            const auto address=[](SkyTextureWrap wrap) {
                return wrap==SkyTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                    wrap==SkyTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            };
            for(unsigned phase=0;phase<3;++phase) {
                ID3D12Resource* sources[4]={candidate.mDepth.Get(),candidate.mNormal.Get(),candidate.mNoise.texture.Get(),
                    phase?candidate.mTargets[phase-1].Get():nullptr};
                for(unsigned binding=0;binding<4;++binding) {
                    view.Format=binding==0?DXGI_FORMAT_R32_FLOAT:binding==1?DXGI_FORMAT_R32G32B32A32_FLOAT:
                        binding==2?DXGI_FORMAT_R32G32B32A32_FLOAT:(phase?formats[phase-1]:DXGI_FORMAT_R32_FLOAT);
                    device->CreateShaderResourceView(sources[binding],&view,handle); handle.ptr+=srvStep;
                }
                D3D12_SAMPLER_DESC samplers[4]={};
                for(auto& sampler:samplers) {
                    sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
                    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                    sampler.MaxAnisotropy=1; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
                }
                samplers[0].AddressU=address(phase?parameters.blur[phase-1].depthWrapU:parameters.depthWrapU);
                samplers[0].AddressV=address(phase?parameters.blur[phase-1].depthWrapV:parameters.depthWrapV);
                if(phase?parameters.blur[phase-1].depthLinear:parameters.depthLinear)
                    samplers[0].Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
                if(phase) {
                    samplers[2].AddressU=address(parameters.blur[phase-1].lightWrapU);
                    samplers[2].AddressV=address(parameters.blur[phase-1].lightWrapV);
                }
                samplers[3].AddressU=samplers[3].AddressV=D3D12_TEXTURE_ADDRESS_MODE_WRAP;
                for(const auto& sampler:samplers) {
                    device->CreateSampler(&sampler,samplerHandle); samplerHandle.ptr+=samplerStep;
                }
            }
            D3D12_HEAP_PROPERTIES upload={}; upload.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width=3*256; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
            buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr=device->CreateCommittedResource(&upload,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,
                IID_PPV_ARGS(&candidate.mConstants)); if(FAILED(hr)) return hr;
            void* mapped=nullptr; const D3D12_RANGE noRead={0,0}; hr=candidate.mConstants->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
            std::memset(mapped,0,3*256);
            for(unsigned phase=0;phase<3;++phase) {
                std::array<float,56> constants{};
                static_assert(sizeof(constants)<=256,"AO phase constants must fit the aligned CBV stride");
                const auto& inverse=phase?parameters.blur[phase-1].inverseProjection:parameters.inverseProjection;
                std::copy(inverse.begin(),inverse.end(),constants.begin());
                constants[16]=float(extent.width); constants[17]=float(extent.height);
                constants[18]=1; constants[19]=parameters.useGtao?1.f:0.f;
                constants[20]=parameters.ssaoRadius; constants[21]=parameters.ssaoMaxRadius;
                constants[22]=parameters.ssaoFactor; constants[23]=parameters.ssaoFactorInverse;
                constants[24]=parameters.gtaoRadius; constants[25]=parameters.projectionScaleX;
                constants[26]=parameters.lightMapHdr?1.f:0.f; constants[27]=phase==2?1.f:0.f;
                if(phase) {
                    const auto& blur=parameters.blur[phase-1]; constants[28]=blur.delta[0]; constants[29]=blur.delta[1];
                    constants[30]=blur.distFactor; constants[31]=blur.kernScale;
                    for(unsigned tap=0;tap<4;++tap) std::copy(blur.kernel[tap].begin(),blur.kernel[tap].end(),constants.begin()+32+4*tap);
                    constants[48]=float(blur.depthWrapU); constants[49]=float(blur.depthWrapV);
                    constants[50]=float(blur.lightWrapU); constants[51]=float(blur.lightWrapV);
                } else {
                    constants[48]=float(parameters.depthWrapU); constants[49]=float(parameters.depthWrapV);
                }
                constants[52]=(phase?parameters.blur[phase-1].depthLinear:parameters.depthLinear)?1.f:0.f;
                std::memcpy(static_cast<std::uint8_t*>(mapped)+phase*256,constants.data(),sizeof(constants));
            }
            candidate.mConstants->Unmap(0,nullptr);
        }
        // No commands occur until all metadata, allocations and shaders pass.
        if(needNoise && !candidate.mNoise.record(list)) return E_UNEXPECTED;
        if(parameters.enabled) {
            ID3D12DescriptorHeap* heaps[]={candidate.mSrv.Get(),candidate.mSamplers.Get()}; list->SetDescriptorHeaps(2,heaps);
            list->SetGraphicsRootSignature(candidate.mRoot.Get());
            const D3D12_VIEWPORT viewport={0,0,float(extent.width),float(extent.height),0,1};
            const D3D12_RECT scissor={0,0,LONG(extent.width),LONG(extent.height)};
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        }
        rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart();
        auto gpu=parameters.enabled?candidate.mSrv->GetGPUDescriptorHandleForHeapStart():D3D12_GPU_DESCRIPTOR_HANDLE{};
        auto samplerGpu=parameters.enabled?candidate.mSamplers->GetGPUDescriptorHandleForHeapStart():D3D12_GPU_DESCRIPTOR_HANDLE{};
        const UINT srvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT samplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        for(unsigned phase=0;phase<3;++phase) {
            if(parameters.enabled) {
                list->OMSetRenderTargets(1,&rtv,FALSE,nullptr); list->SetPipelineState(candidate.mPipelines[phase].Get());
                list->SetGraphicsRootConstantBufferView(0,candidate.mConstants->GetGPUVirtualAddress()+phase*256);
                list->SetGraphicsRootDescriptorTable(1,gpu); list->SetGraphicsRootDescriptorTable(2,samplerGpu);
                list->DrawInstanced(3,1,0,0);
            } else {
                const float one[4]={1,0,0,0}; list->ClearRenderTargetView(rtv,one,0,nullptr);
            }
            transition(list,candidate.mTargets[phase].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead);
            rtv.ptr+=rtvStep; gpu.ptr+=4*UINT64(srvStep);
            samplerGpu.ptr+=4*UINT64(samplerStep);
        }
        candidate.mList=list; candidate.mAttempted=true; candidate.mValid=true; *this=std::move(candidate); return S_OK;
    }
};
}
