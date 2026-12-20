// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_projector_shadow.h"
#include "firedodo_native_directional_shadow_scene.h"
#include "firedodo_native_projector_shadow_shader.h"
#include "firedodo_native_opaque_geometry_frame.h"

namespace firedodo_native
{
using ProjectorShadowRenderer=SharedShadowMapRenderer<2,ProjectorShadowParameters>;

// Selected-slot visibility from the same merged opaque depth/normal bank as
// the stock sun light pass. Preserve the light target's raw precision and,
// when enabled in GL, both depth-aware blur passes with kern[].x weights.
class ProjectorShadowVisibilityFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,3> mPipelines;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mOutputSrv;
    std::array<Com<ID3D12Resource>,3> mTargets;
    Com<ID3D12Resource> mConstants,mDepth,mNormal;
    std::array<Com<ID3D12Resource>,2> mMaps;
    std::vector<Com<IUnknown>> mProducerOwners;
    Com<ID3D12GraphicsCommandList> mList;
    ProjectorShadowParameters mParameters;
    unsigned mSlot=0;
    bool mAttempted=false,mValid=false,mBlurred=false;
public:
    static constexpr unsigned constantStride=512,descriptorStride=5;
    ProjectorShadowVisibilityFrame()=default;
    ProjectorShadowVisibilityFrame(const ProjectorShadowVisibilityFrame&)=delete;
    ProjectorShadowVisibilityFrame& operator=(const ProjectorShadowVisibilityFrame&)=delete;
    ProjectorShadowVisibilityFrame(ProjectorShadowVisibilityFrame&&)=default;
    ProjectorShadowVisibilityFrame& operator=(ProjectorShadowVisibilityFrame&&)=default;
    bool valid() const { return mValid; }
    bool validFor(Id frame,Extent extent) const
    {
        return mValid && frame==mParameters.identity.frame &&
            extent.width==mParameters.extent.width && extent.height==mParameters.extent.height;
    }
    Id frame() const { return mParameters.identity.frame; }
    Extent extent() const { return mParameters.extent; }
    unsigned slot() const { return mSlot; }
    const ProjectorShadowParameters& parameters() const { return mParameters; }
    ID3D12Resource* raw() const { return mValid?mTargets[0].Get():nullptr; }
    ID3D12Resource* firstBlur() const { return mValid && mBlurred?mTargets[1].Get():nullptr; }
    ID3D12Resource* resource() const { return mValid?mTargets[2].Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv() const
    {
        return mValid?mOutputSrv->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{};
    }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity;
        return mValid && device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDevice.Get();
    }
    std::vector<Com<IUnknown>> retainDependencies() const
    {
        // Stable front indices also permit bounded diagnostic observers to bind
        // the actual phase CBVs/SRVs, rather than reconstructing their inputs.
        std::vector<Com<IUnknown>> result;
        if(!mValid) return result;
        result.resize(17);
        result[0]=mDevice; result[1]=mRoot;
        for(unsigned phase=0;phase<3;++phase) result[2+phase]=mPipelines[phase];
        result[5]=mSrv; result[6]=mRtv; result[7]=mOutputSrv;
        for(unsigned phase=0;phase<3;++phase) result[8+phase]=mTargets[phase];
        result[11]=mConstants; result[12]=mNormal; result[13]=mDepth; result[14]=mList;
        result[15]=mMaps[0]; result[16]=mMaps[1];
        result.insert(result.end(),mProducerOwners.begin(),mProducerOwners.end());
        return result;
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const ProjectorShadowRenderer& renderer,const OpaqueGeometryFrame& geometry,
        const ProjectorShadowParameters& parameters,unsigned slot,std::string* diagnostic=nullptr)
    {
        using namespace directional_shadow_detail;
        if(diagnostic) diagnostic->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || slot>=2 ||
            !renderer.ready() || !renderer.recorded() || !renderer.matchesDevice(device) ||
            !geometry.valid() || !geometry.matchesDevice(device) || !parameters.valid() ||
            renderer.frame()!=parameters.identity.frame || geometry.frame()!=parameters.identity.frame ||
            geometry.extent().width!=parameters.extent.width ||
            geometry.extent().height!=parameters.extent.height) return E_INVALIDARG;
        Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(!sameDevice(list,identity.Get())) return E_INVALIDARG;
        const auto& captured=renderer.parameters();
        if(captured.identity.epoch!=parameters.identity.epoch ||
            captured.identity.resource!=parameters.identity.resource ||
            captured.identity.revision!=parameters.identity.revision)
            return E_INVALIDARG;
        for(unsigned index=0;index<2;++index) {
            if(captured.mapActive(index)!=parameters.mapActive(index)) return E_INVALIDARG;
            if(parameters.mapActive(index) &&
                (!waterAbsorptionProjectionMatches(captured.eyeToShadow[index],parameters.eyeToShadow[index]) ||
                 !waterAbsorptionProjectionMatches(captured.inverseProjection,parameters.inverseProjection)))
                return E_INVALIDARG;
        }
        ID3D12Resource* inputs[4]={geometry.depth(),geometry.normal(),renderer.resource(0),renderer.resource(1)};
        for(unsigned index=0;index<4;++index) {
            auto* source=inputs[index]; if(!sameDevice(source,identity.Get())) return E_INVALIDARG;
            const auto desc=source->GetDesc();
            const auto expected=index<2?parameters.extent:captured.cascadeExtent[index-2];
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=expected.width ||
                desc.Height!=expected.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
                desc.SampleDesc.Count!=1 || (index==1?desc.Format!=DXGI_FORMAT_R32G32B32A32_FLOAT:
                    desc.Format!=DXGI_FORMAT_R32_TYPELESS)) return E_INVALIDARG;
            if(index>=2 && parameters.mapActive(index-2) &&
                (parameters.cascadeExtent[index-2].width!=desc.Width ||
                 parameters.cascadeExtent[index-2].height!=desc.Height)) return E_INVALIDARG;
            for(unsigned earlier=0;earlier<index;++earlier) if(source==inputs[earlier]) return E_INVALIDARG;
        }
        ProjectorShadowVisibilityFrame candidate;
        candidate.mDevice=identity; candidate.mParameters=parameters; candidate.mSlot=slot;
        candidate.mBlurred=parameters.blurEnabled && parameters.mapActive(slot);
        candidate.mDepth=inputs[0]; candidate.mNormal=inputs[1];
        candidate.mMaps[0]=inputs[2]; candidate.mMaps[1]=inputs[3];
        candidate.mProducerOwners=renderer.retainDependencies();
        const auto opaqueOwners=geometry.retainDependencies();
        candidate.mProducerOwners.insert(candidate.mProducerOwners.end(),opaqueOwners.begin(),opaqueOwners.end());

        Com<ID3DBlob> vertex,rawPixel,blurPixel,copyPixel,serialized,error;
        const std::string shader=std::string(nativeProjectorShadowVisibilityShader())+
            "\nfloat copyPs(float4 pixel:SV_Position):SV_Target { return lightMap.Load(int3(int2(pixel.xy),0)); }\n";
        hr=compile(shader.c_str(),"vs","vs_5_0",vertex,diagnostic); if(FAILED(hr)) return hr;
        hr=compile(shader.c_str(),"rawPs","ps_5_0",rawPixel,diagnostic); if(FAILED(hr)) return hr;
        hr=compile(shader.c_str(),"blurPs","ps_5_0",blurPixel,diagnostic); if(FAILED(hr)) return hr;
        hr=compile(shader.c_str(),"copyPs","ps_5_0",copyPixel,diagnostic); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,descriptorStride,0,0,0};
        D3D12_ROOT_PARAMETER roots[2]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[0].Descriptor={0,0};
        roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[1].DescriptorTable={1,&range}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler={};
        sampler.Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        sampler.MaxLOD=D3D12_FLOAT32_MAX; sampler.MaxAnisotropy=1;
        sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC root={2,roots,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) {
            if(diagnostic && error) diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        }
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&candidate.mRoot));
        if(FAILED(hr)) return hr;

        const DXGI_FORMAT formats[3]={parameters.lightMapHdr?DXGI_FORMAT_R16_FLOAT:DXGI_FORMAT_R8_UNORM,
            DXGI_FORMAT_R16_FLOAT,DXGI_FORMAT_R32_FLOAT};
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=parameters.extent.width; desc.Height=parameters.extent.height;
        desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        for(unsigned phase=0;phase<3;++phase) {
            desc.Format=formats[phase]; D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format; clear.Color[0]=1;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
                &clear,IID_PPV_ARGS(&candidate.mTargets[phase])); if(FAILED(hr)) return hr;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pso={}; pso.pRootSignature=candidate.mRoot.Get();
            pso.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
            ID3DBlob* pixel=phase==0?rawPixel.Get():phase==2 && !candidate.mBlurred?copyPixel.Get():blurPixel.Get();
            pso.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            pso.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED;
            pso.SampleMask=UINT_MAX; pso.SampleDesc.Count=1;
            pso.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pso.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            pso.RasterizerState.DepthClipEnable=TRUE;
            pso.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            pso.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pso.NumRenderTargets=1; pso.RTVFormats[0]=formats[phase];
            hr=device->CreateGraphicsPipelineState(&pso,IID_PPV_ARGS(&candidate.mPipelines[phase])); if(FAILED(hr)) return hr;
        }
        const auto makeHeap=[&](D3D12_DESCRIPTOR_HEAP_TYPE type,UINT count,bool visible,Com<ID3D12DescriptorHeap>& output) {
            D3D12_DESCRIPTOR_HEAP_DESC config={}; config.Type=type; config.NumDescriptors=count;
            config.Flags=visible?D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE:D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            return device->CreateDescriptorHeap(&config,IID_PPV_ARGS(&output));
        };
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,3*descriptorStride,true,candidate.mSrv); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,false,candidate.mOutputSrv); if(FAILED(hr)) return hr;
        hr=makeHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,3,false,candidate.mRtv); if(FAILED(hr)) return hr;
        const UINT srvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT rtvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        auto srv=candidate.mSrv->GetCPUDescriptorHandleForHeapStart(),rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels=1; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        for(unsigned phase=0;phase<3;++phase) {
            device->CreateRenderTargetView(candidate.mTargets[phase].Get(),nullptr,rtv); rtv.ptr+=rtvStep;
            ID3D12Resource* phaseInputs[5]={inputs[0],inputs[1],inputs[2],inputs[3],
                phase==0?nullptr:candidate.mTargets[phase==2 && !candidate.mBlurred?0:phase-1].Get()};
            for(unsigned binding=0;binding<5;++binding) {
                view.Format=binding==1?DXGI_FORMAT_R32G32B32A32_FLOAT:
                    binding==4 && phase?formats[phase==2 && !candidate.mBlurred?0:phase-1]:DXGI_FORMAT_R32_FLOAT;
                device->CreateShaderResourceView(phaseInputs[binding],&view,srv); srv.ptr+=srvStep;
            }
        }
        view.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(candidate.mTargets[2].Get(),&view,candidate.mOutputSrv->GetCPUDescriptorHandleForHeapStart());
        std::array<std::uint8_t,3*constantStride> bytes{};
        for(unsigned phase=0;phase<3;++phase) {
            std::array<float,92> data{};
            static_assert(sizeof(data)<=constantStride,"Projector phase constants must fit their aligned CBV stride");
            const bool blurPhase=phase && candidate.mBlurred;
            const auto& inverse=blurPhase?parameters.blur[phase-1].inverseProjection:parameters.inverseProjection;
            std::copy(inverse.begin(),inverse.end(),data.begin());
            for(unsigned index=0;index<2;++index)
                std::copy(parameters.eyeToShadow[index].begin(),parameters.eyeToShadow[index].end(),data.begin()+16+index*16);
            std::copy(parameters.clip.begin(),parameters.clip.end(),data.begin()+48);
            data[52]=float(parameters.extent.width); data[53]=float(parameters.extent.height);
            data[54]=float(slot); data[55]=parameters.mapActive(slot)?1.f:0.f;
            data[56]=float(parameters.cascadeExtent[0].width); data[57]=float(parameters.cascadeExtent[0].height);
            data[58]=parameters.bias; data[59]=parameters.offset;
            data[60]=parameters.replaceShadows?1.f:0.f; data[61]=parameters.penumbra;
            data[62]=parameters.lightMapHdr?1.f:0.f; data[63]=phase==2?1.f:0.f;
            if(blurPhase) {
                const auto& packet=parameters.blur[phase-1];
                data[64]=packet.delta[0]; data[65]=packet.delta[1];
                data[66]=packet.distFactor; data[67]=packet.kernScale;
                for(unsigned tap=0;tap<4;++tap) std::copy(packet.kernel[tap].begin(),packet.kernel[tap].end(),data.begin()+68+tap*4);
                data[84]=float(packet.depthWrapU); data[85]=float(packet.depthWrapV);
                data[86]=float(packet.lightWrapU); data[87]=float(packet.lightWrapV);
                data[88]=packet.depthLinear?1.f:0.f;
            } else {
                data[84]=float(parameters.depthWrapU); data[85]=float(parameters.depthWrapV);
                data[88]=parameters.depthLinear?1.f:0.f;
            }
            std::memcpy(bytes.data()+phase*constantStride,data.data(),sizeof(data));
        }
        hr=uploadBuffer(device,bytes.size(),bytes.data(),candidate.mConstants); if(FAILED(hr)) return hr;
        // All metadata, foreign resources, aliases, allocations and programs
        // are checked before the first command. Inputs stay shader-readable.
        mAttempted=true;
        const D3D12_VIEWPORT viewport={0,0,float(parameters.extent.width),float(parameters.extent.height),0,1};
        const D3D12_RECT scissor={0,0,LONG(parameters.extent.width),LONG(parameters.extent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        ID3D12DescriptorHeap* heaps[]={candidate.mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootSignature(candidate.mRoot.Get()); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart();
        for(unsigned phase=0;phase<3;++phase) {
            if(phase==1 && !candidate.mBlurred) continue;
            auto target=rtv; target.ptr+=SIZE_T(phase)*rtvStep;
            list->OMSetRenderTargets(1,&target,FALSE,nullptr); list->SetPipelineState(candidate.mPipelines[phase].Get());
            list->SetGraphicsRootConstantBufferView(0,candidate.mConstants->GetGPUVirtualAddress()+phase*constantStride);
            auto table=candidate.mSrv->GetGPUDescriptorHandleForHeapStart(); table.ptr+=UINT64(phase*descriptorStride)*srvStep;
            list->SetGraphicsRootDescriptorTable(1,table); list->DrawInstanced(3,1,0,0);
            transition(list,candidate.mTargets[phase].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead);
        }
        candidate.mList=list; candidate.mAttempted=true; candidate.mValid=true;
        *this=std::move(candidate); return S_OK;
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const ProjectorShadowRenderer& renderer,const OpaqueGeometryFrame& geometry,
        unsigned slot,std::string* diagnostic=nullptr)
    {
        return record(device,list,renderer,geometry,renderer.parameters(),slot,diagnostic);
    }
};
}
