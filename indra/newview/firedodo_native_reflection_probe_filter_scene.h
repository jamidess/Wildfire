// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_reflection_probe_filter.h"
#include "firedodo_native_reflection_probe_filter_shader.h"
#include "firedodo_native_scene_cpu_probe_internal.h"
#include "firedodo_native_shader_cache.h"

#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct ReflectionProbeFaceInput
{
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    UINT mip=0,slice=0;
    D3D12_RESOURCE_STATES state=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
};

class ReflectionProbeGpuProducer;

// A command-list recorder, not an independently submitting queue. The owner
// retains this complete object (including the original native input faces)
// until the caller's retirement fence. Recording never implies GPU readiness.
class NativeReflectionProbeFilter
{
    friend class ReflectionProbeGpuProducer;
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    static bool sameD3D12Device(ID3D12Device* a, ID3D12Device* b)
    {
        if (!a || !b) return false;
        if (a == b) return true;
        Com<IUnknown> unkA, unkB;
        if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) &&
            SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) &&
            unkA.Get() == unkB.Get())
        {
            return true;
        }
        if (FAILED(a->GetDeviceRemovedReason()) || FAILED(b->GetDeviceRemovedReason()))
        {
            return false;
        }
        const LUID luidA = a->GetAdapterLuid();
        const LUID luidB = b->GetAdapterLuid();
        return (luidA.LowPart == luidB.LowPart) && (luidA.HighPart == luidB.HighPart);
    }
    enum class Output { Both, Irradiance, Radiance };
    // The producer reuses this storage only after the last authoritative fence.
    // Source recording restores each working texture to PIXEL_SHADER_RESOURCE.
    struct WorkingSet
    {
        Com<ID3D12Device> device;
        ReflectionProbeFilterConfig config;
        Com<ID3D12Resource> horizontal,vertical,scratch,constants;

        bool matches(ID3D12Device* requestedDevice,const ReflectionProbeFilterConfig& requested) const
        {
            return sameD3D12Device(device.Get(),requestedDevice) && config.resolution==requested.resolution &&
                config.hdr==requested.hdr && horizontal && vertical && scratch && constants;
        }
    };
    struct Constants
    {
        std::array<float,12> rotation{};
        float sourceWidth=0,maxLOD=0,mip=0,resScale=0;
        std::array<float,2> direction{};
        UINT mode=0;
        float reserved=0;
    };
    static_assert(sizeof(Constants)==80,"reflection filter constant layout");
    static constexpr UINT constantStride=256;
    ReflectionProbeFilterConfig mConfig;
    std::array<ReflectionProbeFaceInput,6> mInputs;
    Com<ID3D12Device> mDevice;
    Com<ID3D12Resource> mHorizontal,mVertical,mScratch,mRadiance,mIrradiance,mConstants;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPackedPipeline,mHalfPipeline;
    Com<ID3D12DescriptorHeap> mViews,mRtv;
    UINT mViewStride=0,mRtvStride=0,mLevels=0,mRecordedFaces=0;
    UINT mHorizontalView=0,mVerticalView=0,mCubeView=0,mNullCubeView=0;
    UINT mScratchView=0,mRadianceRtv=0,mIrradianceRtv=0;
    bool mAttempted=false,mIrradianceRecorded=false,mRadianceRecorded=false;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        UINT subresource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        if(before==after)return;
        D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,subresource,before,after};list->ResourceBarrier(1,&barrier);
    }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuView(UINT index) const
    { auto value=mViews->GetCPUDescriptorHandleForHeapStart();value.ptr+=SIZE_T(index)*mViewStride;return value; }
    D3D12_GPU_DESCRIPTOR_HANDLE gpuView(UINT index) const
    { auto value=mViews->GetGPUDescriptorHandleForHeapStart();value.ptr+=UINT64(index)*mViewStride;return value; }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(UINT index) const
    { auto value=mRtv->GetCPUDescriptorHandleForHeapStart();value.ptr+=SIZE_T(index)*mRtvStride;return value; }
    UINT sourceSubresource(UINT face) const
    { return mInputs[face].mip+mInputs[face].slice*mInputs[face].resource->GetDesc().MipLevels; }
    bool commandListValid(ID3D12GraphicsCommandList* list) const
    {
        if(!created()||!list||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT)return false;
        Com<ID3D12Device> device;
        return SUCCEEDED(list->GetDevice(IID_PPV_ARGS(&device))) &&
            sameD3D12Device(device.Get(),mDevice.Get());
    }
    void draw(ID3D12GraphicsCommandList* list,UINT constant,UINT input,UINT target,
        UINT resolution,bool half=false) const
    {
        ID3D12DescriptorHeap* heaps[]={mViews.Get()};list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootSignature(mRoot.Get());
        list->SetPipelineState(half?mHalfPipeline.Get():mPackedPipeline.Get());
        list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+UINT64(constant)*constantStride);
        list->SetGraphicsRootDescriptorTable(1,gpuView(input));
        // The 2D passes write scratch subresources. Their dynamic shader branch
        // must not expose an overlapping all-mips scratch SRV to validation.
        const bool convolution=constant>=6*(2+mLevels);
        list->SetGraphicsRootDescriptorTable(2,gpuView(convolution?mCubeView:mNullCubeView));
        D3D12_VIEWPORT viewport{0,0,static_cast<float>(resolution),static_cast<float>(resolution),0,1};
        D3D12_RECT scissor{0,0,static_cast<LONG>(resolution),static_cast<LONG>(resolution)};
        list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);
        const auto output=rtv(target);list->OMSetRenderTargets(1,&output,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4,1,0,0);
    }
    HRESULT createConstants(ID3D12Device* device)
    {
        // Keep all modes in the immutable buffer so either output can reuse it.
        const UINT constants=6*(2+mLevels)+6*mLevels+6;
        D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=UINT64(constants)*constantStride;
        buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&mConstants));if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE noRead{0,0};hr=mConstants->Map(0,&noRead,&mapped);if(FAILED(hr))return hr;
        std::memset(mapped,0,static_cast<SIZE_T>(buffer.Width));
        const auto constant=[&](UINT index,UINT face,UINT mode,UINT mip){Constants data;data.rotation=reflectionProbeFilterFaceRotation(face);
            data.sourceWidth=static_cast<float>(mConfig.resolution);data.maxLOD=mConfig.maxLOD();data.mip=static_cast<float>(mip);
            data.resScale=mConfig.gaussianResScale();data.mode=mode;data.direction=mode==0?std::array<float,2>{{1,0}}:std::array<float,2>{{0,1}};
            std::memcpy(static_cast<std::uint8_t*>(mapped)+SIZE_T(index)*constantStride,&data,sizeof(data));};
        for(UINT face=0;face<6;++face){const UINT start=face*(2+mLevels);constant(start,face,0,0);constant(start+1,face,1,0);
            for(UINT mip=0;mip<mLevels;++mip){constant(start+2+mip,face,2,mip);
                constant(6*(2+mLevels)+face*mLevels+mip,face,3,mip);}
            constant(6*(2+mLevels)+6*mLevels+face,face,4,0);}
        mConstants->Unmap(0,nullptr);
        return S_OK;
    }
public:
    NativeReflectionProbeFilter()=default;
    NativeReflectionProbeFilter(const NativeReflectionProbeFilter&)=delete;
    NativeReflectionProbeFilter& operator=(const NativeReflectionProbeFilter&)=delete;
    bool created() const { return mDevice&&mRoot&&mViews&&mRtv&&mConstants&&mPackedPipeline&&mHalfPipeline; }
    bool sourcesRecorded() const { return created()&&mRecordedFaces==6; }
    bool irradianceRecorded() const { return sourcesRecorded()&&mIrradianceRecorded; }
    bool radianceRecorded() const { return sourcesRecorded()&&mRadianceRecorded; }
    const ReflectionProbeFilterConfig& config() const { return mConfig; }
    ID3D12Resource* gaussianHorizontal() const { return mHorizontal.Get(); }
    ID3D12Resource* gaussianVertical() const { return mVertical.Get(); }
    ID3D12Resource* scratch() const { return mScratch.Get(); }
    ID3D12Resource* radiance() const { return mRadiance.Get(); }
    ID3D12Resource* irradiance() const { return mIrradiance.Get(); }
    DXGI_FORMAT storageFormat() const { return mConfig.hdr?DXGI_FORMAT_R11G11B10_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM; }
    D3D12_SHADER_RESOURCE_VIEW_DESC cubeSrv() const
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC out{};out.Format=storageFormat();
        out.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
        out.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        out.TextureCube.MipLevels=mLevels;return out;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC irradianceSrv() const
    { auto out=cubeSrv();out.TextureCube.MipLevels=1;return out; }
    HRESULT create(ID3D12Device* device,const ReflectionProbeFilterConfig& config,
        const std::array<ReflectionProbeFaceInput,6>& inputs,std::string* diagnostics=nullptr)
    {
        return createForProducer(device,config,inputs,diagnostics,Output::Both,nullptr);
    }
private:
    HRESULT createForProducer(ID3D12Device* device,const ReflectionProbeFilterConfig& config,
        const std::array<ReflectionProbeFaceInput,6>& inputs,std::string* diagnostics,
        Output output,WorkingSet* working)
    {
        if(diagnostics)diagnostics->clear();if(mAttempted)return E_UNEXPECTED;
        if(!device||!config.valid())return E_INVALIDARG;
        HRESULT hr=S_OK;
        for(UINT face=0;face<6;++face)
        {
            const auto& input=inputs[face];if(!input.resource)return E_INVALIDARG;
            const auto desc=input.resource->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||
                desc.SampleDesc.Count!=1||input.mip>=desc.MipLevels||input.slice>=desc.DepthOrArraySize||
                (desc.Width>>input.mip)!=config.sourceResolution()||
                (desc.Height>>input.mip)!=config.sourceResolution()||
                (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))return E_INVALIDARG;
            Com<ID3D12Device> owner;
            if(FAILED(input.resource->GetDevice(IID_PPV_ARGS(&owner)))||
                !sameD3D12Device(owner.Get(),device))return E_INVALIDARG;
            for(UINT prior=0;prior<face;++prior)
                if(inputs[prior].resource.Get()==input.resource.Get()&&inputs[prior].mip==input.mip&&
                    inputs[prior].slice==input.slice)return E_INVALIDARG;
        }
        mAttempted=true;mConfig=config;mInputs=inputs;mLevels=config.mipLevels();
        using firedodo_d3d12_cutover::NativeSceneCpuPhase;
        using firedodo_d3d12_cutover::NativeSceneCpuPhaseScope;
        const auto* cpuProbe=firedodo_d3d12_cutover::activeNativeSceneCpuProbeForTest();
        NativeSceneCpuPhaseScope shaderCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterShaderLookup);
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto code=nativeReflectionProbeFilterShader();
        const auto failed=[&](HRESULT result){if(FAILED(result)&&diagnostics&&error)
            diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return result;};
        hr=compileCachedD3DShader(code,std::strlen(code),"native-reflection-probe-filter",nullptr,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);if(FAILED(hr))return failed(hr);
        error.Reset();hr=compileCachedD3DShader(code,std::strlen(code),"native-reflection-probe-filter",nullptr,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);if(FAILED(hr))return failed(hr);
        shaderCpu.finish();

        const bool cachePipeline=!cpuProbe||!cpuProbe->bypassProbeFilterPipelineCache;
        const bool observeReuse=cpuProbe&&cachePipeline;
        const auto pipelineBefore=observeReuse?processNativePipelineCache().stats():NativePipelineCacheStats{};
        NativeSceneCpuPhaseScope pipelineCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterPipelineCreate);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1,0,0}};
        D3D12_ROOT_PARAMETER parameters[3]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[0].Descriptor={0,0};parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(UINT at=0;at<2;++at){parameters[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[at+1].DescriptorTable={1,&ranges[at]};parameters[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        for(UINT at=0;at<2;++at){auto& sampler=samplers[at];sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU=sampler.AddressV=sampler.AddressW=at?D3D12_TEXTURE_ADDRESS_MODE_CLAMP:D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
            sampler.MaxAnisotropy=1;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            sampler.MaxLOD=D3D12_FLOAT32_MAX;sampler.ShaderRegister=at;sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
        D3D12_ROOT_SIGNATURE_DESC root{3,parameters,2,samplers,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr))return failed(hr);
        hr=cachePipeline
            ? createCachedRootSignature(device,0,serialized->GetBufferPointer(),serialized->GetBufferSize(),&mRoot)
            : device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr))return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=mRoot.Get();
        pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX;pipeline.SampleDesc.Count=1;pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipeline.RasterizerState.DepthClipEnable=TRUE;pipeline.NumRenderTargets=1;
        pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        auto& blend=pipeline.BlendState.RenderTarget[0];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.LogicOp=D3D12_LOGIC_OP_NOOP;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.RTVFormats[0]=storageFormat();
        auto createProbeGraphicsPso=[&](const D3D12_GRAPHICS_PIPELINE_STATE_DESC& psoDesc,Com<ID3D12PipelineState>& outPso)->HRESULT {
            if(!cachePipeline)
                return device->CreateGraphicsPipelineState(&psoDesc,IID_PPV_ARGS(&outPso));
            HRESULT psoHr=createCachedGraphicsPipelineState(device,psoDesc,&outPso);
            if(psoHr==E_INVALIDARG && psoDesc.pRootSignature)
            {
                // Under Streamline sl.interposer.dll, CreateRootSignature returns an unwrapped
                // root signature whose GetDevice() differs from the proxy IUnknown* checked by
                // NativePipelineCache; fall back directly on the verified matching device.
                Com<ID3D12Device> rootDev;
                if(SUCCEEDED(psoDesc.pRootSignature->GetDevice(IID_PPV_ARGS(&rootDev))) &&
                    sameD3D12Device(device,rootDev.Get()))
                {
                    psoHr=device->CreateGraphicsPipelineState(&psoDesc,IID_PPV_ARGS(&outPso));
                }
            }
            return psoHr;
        };
        hr=createProbeGraphicsPso(pipeline,mPackedPipeline);
        if(FAILED(hr))return hr;
        pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        hr=createProbeGraphicsPso(pipeline,mHalfPipeline);
        if(FAILED(hr))return hr;
        pipelineCpu.finish();
        if(observeReuse)
        {
            const auto pipelineAfter=processNativePipelineCache().stats();
            // A missing or concurrent pipeline operation must not count as full reuse.
            if(pipelineAfter.rootSigHits==pipelineBefore.rootSigHits+1u &&
                pipelineAfter.graphicsPsoHits==pipelineBefore.graphicsPsoHits+2u &&
                pipelineAfter.rootSigMisses==pipelineBefore.rootSigMisses &&
                pipelineAfter.graphicsPsoMisses==pipelineBefore.graphicsPsoMisses &&
                pipelineAfter.deviceInvalidations==pipelineBefore.deviceInvalidations &&
                pipelineAfter.epochInvalidations==pipelineBefore.epochInvalidations &&
                pipelineAfter.optionInvalidations==pipelineBefore.optionInvalidations)
            {
                NativeSceneCpuPhaseScope reuseCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterPipelineReuse);
            }
        }

        NativeSceneCpuPhaseScope allocationCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterAllocation);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        const auto texture=[&](UINT size,UINT faces,UINT levels,DXGI_FORMAT format,Com<ID3D12Resource>& out){
            D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=size;
            desc.DepthOrArraySize=static_cast<UINT16>(faces);desc.MipLevels=static_cast<UINT16>(levels);
            desc.Format=format;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            return device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                nullptr,IID_PPV_ARGS(&out));};
        const bool reuseWorking=working&&working->matches(device,config);
        if(reuseWorking)
        {
            NativeSceneCpuPhaseScope workingCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterWorkingReuse);
            mHorizontal=working->horizontal;
            mVertical=working->vertical;
            mScratch=working->scratch;
            mConstants=working->constants;
        }
        else
        {
            NativeSceneCpuPhaseScope workingCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterWorkingAllocate);
            hr=texture(config.sourceResolution(),1,1,storageFormat(),mHorizontal);if(FAILED(hr))return hr;
            hr=texture(config.sourceResolution(),1,1,DXGI_FORMAT_R16G16B16A16_FLOAT,mVertical);if(FAILED(hr))return hr;
            hr=texture(config.resolution,6,mLevels,storageFormat(),mScratch);if(FAILED(hr))return hr;
            hr=createConstants(device);if(FAILED(hr))return hr;
        }
        if(output!=Output::Irradiance)
        {
            NativeSceneCpuPhaseScope outputCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterRadianceAllocate);
            hr=texture(config.resolution,6,mLevels,storageFormat(),mRadiance);if(FAILED(hr))return hr;
        }
        if(output!=Output::Radiance)
        {
            NativeSceneCpuPhaseScope outputCpu(cpuProbe,NativeSceneCpuPhase::ProbeFilterIrradianceAllocate);
            hr=texture(config.irradianceResolution,6,1,storageFormat(),mIrradiance);if(FAILED(hr))return hr;
        }
        D3D12_DESCRIPTOR_HEAP_DESC descriptor{};descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptor.NumDescriptors=6+2+2+6*mLevels;descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mViews));if(FAILED(hr))return hr;
        mViewStride=device->GetDescriptorHandleIncrementSize(descriptor.Type);
        mRadianceRtv=2+6*mLevels;
        mIrradianceRtv=mRadianceRtv+(mRadiance?6*mLevels:0);
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        descriptor.NumDescriptors=mIrradianceRtv+(mIrradiance?6:0);
        descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mRtv));if(FAILED(hr))return hr;
        mRtvStride=device->GetDescriptorHandleIncrementSize(descriptor.Type);
        const auto view=[&](UINT index,ID3D12Resource* resource,UINT mip,UINT slice){
            D3D12_SHADER_RESOURCE_VIEW_DESC desc{};desc.Format=resource->GetDesc().Format;
            desc.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2DARRAY;desc.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Texture2DArray.MostDetailedMip=mip;desc.Texture2DArray.MipLevels=1;
            desc.Texture2DArray.FirstArraySlice=slice;desc.Texture2DArray.ArraySize=1;
            device->CreateShaderResourceView(resource,&desc,cpuView(index));};
        for(UINT face=0;face<6;++face)view(face,mInputs[face].resource.Get(),mInputs[face].mip,mInputs[face].slice);
        mHorizontalView=6;mVerticalView=7;mCubeView=8;mNullCubeView=9;mScratchView=10;
        view(mHorizontalView,mHorizontal.Get(),0,0);view(mVerticalView,mVertical.Get(),0,0);
        const auto cube=cubeSrv();device->CreateShaderResourceView(mScratch.Get(),&cube,cpuView(mCubeView));
        device->CreateShaderResourceView(nullptr,&cube,cpuView(mNullCubeView));
        const auto target=[&](UINT index,ID3D12Resource* resource,UINT mip,UINT slice){
            D3D12_RENDER_TARGET_VIEW_DESC desc{};desc.Format=resource->GetDesc().Format;
            desc.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;desc.Texture2DArray.MipSlice=mip;
            desc.Texture2DArray.FirstArraySlice=slice;desc.Texture2DArray.ArraySize=1;
            device->CreateRenderTargetView(resource,&desc,rtv(index));};
        target(0,mHorizontal.Get(),0,0);target(1,mVertical.Get(),0,0);
        for(UINT face=0;face<6;++face){for(UINT mip=0;mip<mLevels;++mip){
            const UINT index=face*mLevels+mip;
            view(mScratchView+index,mScratch.Get(),mip,face);target(2+index,mScratch.Get(),mip,face);
            if(mRadiance)target(mRadianceRtv+index,mRadiance.Get(),mip,face);}
            if(mIrradiance)target(mIrradianceRtv+face,mIrradiance.Get(),0,face);}
        if(working&&!reuseWorking)
            *working={device,config,mHorizontal,mVertical,mScratch,mConstants};
        mDevice=device;return S_OK;
    }
public:
    bool recordSourceFace(ID3D12GraphicsCommandList* list,UINT face)
    {
        if(!commandListValid(list)||face!=mRecordedFaces||face>=6)return false;
        auto& source=mInputs[face];const UINT sourceIndex=sourceSubresource(face);
        transition(list,source.resource.Get(),sourceIndex,source.state,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,mHorizontal.Get(),0,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        const UINT constant=face*(2+mLevels);draw(list,constant,face,0,mConfig.sourceResolution());
        transition(list,mHorizontal.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,mVertical.Get(),0,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        draw(list,constant+1,mHorizontalView,1,mConfig.sourceResolution(),true);
        transition(list,mVertical.Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        for(UINT mip=0;mip<mLevels;++mip){const UINT index=face*mLevels+mip;
            transition(list,mScratch.Get(),index,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            const UINT input=mip?mScratchView+index-1:mVerticalView;
            draw(list,constant+2+mip,input,2+index,mConfig.mipResolution(mip));
            transition(list,mScratch.Get(),index,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);}
        transition(list,source.resource.Get(),sourceIndex,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,source.state);
        ++mRecordedFaces;return true;
    }
    bool recordSources(ID3D12GraphicsCommandList* list)
    {
        if(!commandListValid(list)||mRecordedFaces)return false;
        for(UINT face=0;face<6;++face)if(!recordSourceFace(list,face))return false;
        return true;
    }
    bool recordRadiance(ID3D12GraphicsCommandList* list)
    {
        if(!mRadiance||!commandListValid(list)||!sourcesRecorded()||mRadianceRecorded)return false;
        for(UINT mip=0;mip<mLevels;++mip)for(UINT face=0;face<6;++face){const UINT index=face*mLevels+mip;
            transition(list,mRadiance.Get(),index,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            draw(list,6*(2+mLevels)+index,mVerticalView,mRadianceRtv+index,mConfig.mipResolution(mip));
            transition(list,mRadiance.Get(),index,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);}
        mRadianceRecorded=true;return true;
    }
    bool recordIrradiance(ID3D12GraphicsCommandList* list)
    {
        if(!mIrradiance||!commandListValid(list)||!sourcesRecorded()||mIrradianceRecorded)return false;
        for(UINT face=0;face<6;++face){transition(list,mIrradiance.Get(),face,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            draw(list,6*(2+mLevels)+6*mLevels+face,mVerticalView,mIrradianceRtv+face,mConfig.irradianceResolution);
            transition(list,mIrradiance.Get(),face,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);}
        mIrradianceRecorded=true;return true;
    }
};
}
