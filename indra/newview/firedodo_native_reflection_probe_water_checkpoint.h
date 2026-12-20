// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water_sampling.h"
#include "firedodo_native_frame.h"
#include "firedodo_native_shader_cache.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <string>

namespace firedodo_native
{
// Caller-list equivalent of stock gCopyDepthProgram into mWaterDis. The
// auxiliary cube and main-sized checkpoint have independent dimensions.
// Texture sampling state is observed from the bound source textures. Depth
// is written to the stock DEPTH_COMPONENT24 checkpoint precision by the DSV.
// Own every descriptor/output through the caller's terminal fence.
class ReflectionProbeWaterCheckpoint
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> mDevice;
    Com<ID3D12Resource> mSourceColor,mSourceDepth,mColor,mDepth,mGlRowColor,mGlRowDepth;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline,mAliasPipeline;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mDsv;
    Extent mSourceExtent{},mExtent{};
    bool mRecorded=false;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
    {
        D3D12_RESOURCE_BARRIER b={};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};list->ResourceBarrier(1,&b);
    }
    static D3D12_TEXTURE_ADDRESS_MODE address(WaterSceneAddress value)
    {
        return value==WaterSceneAddress::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
            value==WaterSceneAddress::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    }
    bool resource(ID3D12Resource* source,DXGI_FORMAT format,D3D12_RESOURCE_FLAGS flags) const
    {
        if(!source)return false;
        Com<ID3D12Device> device;Com<IUnknown> a,b;
        if(FAILED(source->GetDevice(IID_PPV_ARGS(&device))) || FAILED(device.As(&a)) ||
            FAILED(mDevice.As(&b)) || a.Get()!=b.Get())return false;
        auto d=source->GetDesc();return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
            d.Width==mSourceExtent.width && d.Height==mSourceExtent.height &&
            d.DepthOrArraySize==1 && d.MipLevels==1 && d.Format==format && d.SampleDesc.Count==1 &&
            d.SampleDesc.Quality==0 && (d.Flags&flags)==flags && !(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    }
public:
    HRESULT create(ID3D12Device* device,Extent sourceExtent,Extent checkpointExtent,
        const WaterSceneSampling& copySampling,std::string* diagnostics=nullptr)
    {
        if(mDevice)return E_UNEXPECTED;
        if(!device || !sourceExtent.valid() || sourceExtent.width!=sourceExtent.height ||
            sourceExtent.width<256 || sourceExtent.width>2048 ||
            !checkpointExtent.valid() || checkpointExtent.width>4096 || checkpointExtent.height>4096 ||
            !copySampling.captured || copySampling.depthUnused || !copySampling.valid())return E_INVALIDARG;
        mDevice=device;mSourceExtent=sourceExtent;mExtent=checkpointExtent;
        const char shader[]=R"(
Texture2D<float4> sourceColor:register(t0);
Texture2D<float> sourceDepth:register(t1);
SamplerState colorSampler:register(s0);
SamplerState depthSampler:register(s1);
struct V {float4 p:SV_Position;float2 tc:TEXCOORD0;};
V vs(uint id:SV_VertexID) {V v;
// Preserve stock mScreenTriangleVB and copyV arithmetic before interpolation.
// Source aliases use GL row order, so the stock tc is sampled unchanged.
const float2 position[3]={float2(-1,1),float2(-1,-3),float2(3,1)};
v.p=float4(position[id],0,1);v.tc=position[id]*.5+.5;return v;}
struct P {float4 color:SV_Target;float depth:SV_Depth;};
P ps(V v) {P p;p.color=sourceColor.SampleLevel(colorSampler,v.tc,0);
p.depth=sourceDepth.SampleLevel(depthSampler,v.tc,0);return p;}
struct Alias {float4 color:SV_Target0;float depth:SV_Target1;};
Alias reverseRows(V v) {uint width,height;sourceColor.GetDimensions(width,height);
int2 coordinate=int2((int)v.p.x,(int)height-1-(int)v.p.y);Alias a;
a.color=sourceColor.Load(int3(coordinate,0));a.depth=sourceDepth.Load(int3(coordinate,0));return a;}
)";
        Com<ID3DBlob> vs,ps,alias,error,serialized;
        auto compile=[&](const char* entry,const char* target,Com<ID3DBlob>& blob) {
            error.Reset();HRESULT hr=D3DCompile(shader,sizeof(shader)-1,"native-probe-water-copy",nullptr,nullptr,
                entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&error);
            if(FAILED(hr) && diagnostics && error)diagnostics->assign(
                static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return hr;
        };
        HRESULT hr=compile("vs","vs_5_0",vs);if(FAILED(hr))return hr;
        hr=compile("ps","ps_5_0",ps);if(FAILED(hr))return hr;
        hr=compile("reverseRows","ps_5_0",alias);if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER root={};root.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        root.DescriptorTable={1,&range};root.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[2]={};
        for(unsigned i=0;i<2;++i) {
            const auto& observed=copySampling.samplers[i];auto& sampler=samplers[i];
            sampler.Filter=observed.filter==WaterSceneFilter::Point?D3D12_FILTER_MIN_MAG_MIP_POINT:D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            sampler.AddressU=address(observed.u);sampler.AddressV=address(observed.v);
            sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            sampler.ShaderRegister=i;sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC rd={1,&root,2,samplers,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr))return hr;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr))return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC p={};p.pRootSignature=mRoot.Get();
        p.VS={vs->GetBufferPointer(),vs->GetBufferSize()};p.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        p.SampleMask=UINT_MAX;p.SampleDesc.Count=1;p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        p.RasterizerState.DepthClipEnable=TRUE;
        auto& blend=p.BlendState.RenderTarget[0];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.LogicOp=D3D12_LOGIC_OP_NOOP;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        p.DepthStencilState.DepthEnable=TRUE;p.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        p.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        p.DepthStencilState.FrontFace.StencilFailOp=p.DepthStencilState.FrontFace.StencilDepthFailOp=
            p.DepthStencilState.FrontFace.StencilPassOp=D3D12_STENCIL_OP_KEEP;
        p.DepthStencilState.FrontFace.StencilFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        p.DepthStencilState.BackFace=p.DepthStencilState.FrontFace;
        p.NumRenderTargets=1;p.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;p.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
        hr=device->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&mPipeline));if(FAILED(hr))return hr;
        p.PS={alias->GetBufferPointer(),alias->GetBufferSize()};p.NumRenderTargets=2;
        p.RTVFormats[1]=DXGI_FORMAT_R32_FLOAT;p.DSVFormat=DXGI_FORMAT_UNKNOWN;
        p.DepthStencilState.DepthEnable=FALSE;p.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
        hr=device->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&mAliasPipeline));if(FAILED(hr))return hr;
        auto heap=[&](D3D12_DESCRIPTOR_HEAP_TYPE type,unsigned count,D3D12_DESCRIPTOR_HEAP_FLAGS flags,Com<ID3D12DescriptorHeap>& output) {
            D3D12_DESCRIPTOR_HEAP_DESC d={};d.Type=type;d.NumDescriptors=count;d.Flags=flags;
            return device->CreateDescriptorHeap(&d,IID_PPV_ARGS(&output));};
        hr=heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,4,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,mSrv);if(FAILED(hr))return hr;
        hr=heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV,3,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,mRtv);if(FAILED(hr))return hr;
        hr=heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,mDsv);if(FAILED(hr))return hr;
        D3D12_HEAP_PROPERTIES hp={};hp.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d={};d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width=mExtent.width;d.Height=mExtent.height;d.DepthOrArraySize=d.MipLevels=1;d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={};clear.Format=d.Format;
        hr=device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,
            &clear,IID_PPV_ARGS(&mColor));if(FAILED(hr))return hr;
        device->CreateRenderTargetView(mColor.Get(),nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        d.Format=DXGI_FORMAT_R24G8_TYPELESS;d.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={};clear.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;clear.DepthStencil.Depth=1.f;
        hr=device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clear,IID_PPV_ARGS(&mDepth));if(FAILED(hr))return hr;
        D3D12_DEPTH_STENCIL_VIEW_DESC dv={};dv.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;dv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(mDepth.Get(),&dv,mDsv->GetCPUDescriptorHandleForHeapStart());
        // Hardware bilinear filtering has fixed-point tie allocation. Sampling
        // a vertically mirrored image with 1-tc changes that allocation at
        // four-weight half-step ties. Reverse native source rows by integer
        // Load first, then retain stock GL tc at the actual filtered lookup.
        d.Width=mSourceExtent.width;d.Height=mSourceExtent.height;
        d.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        hr=device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&mGlRowColor));if(FAILED(hr))return hr;
        auto aliasRtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        const auto rtvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);aliasRtv.ptr+=rtvStep;
        device->CreateRenderTargetView(mGlRowColor.Get(),nullptr,aliasRtv);
        d.Format=DXGI_FORMAT_R32_FLOAT;
        hr=device->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&mGlRowDepth));if(FAILED(hr))return hr;
        aliasRtv.ptr+=rtvStep;device->CreateRenderTargetView(mGlRowDepth.Get(),nullptr,aliasRtv);return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* sourceColor,ID3D12Resource* sourceDepth)
    {
        if(mRecorded || !mPipeline || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            sourceColor==sourceDepth || sourceColor==mColor.Get() || sourceColor==mDepth.Get() ||
            sourceDepth==mColor.Get() || sourceDepth==mDepth.Get() ||
            sourceColor==mGlRowColor.Get() || sourceColor==mGlRowDepth.Get() ||
            sourceDepth==mGlRowColor.Get() || sourceDepth==mGlRowDepth.Get() ||
            !resource(sourceColor,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
            !resource(sourceDepth,DXGI_FORMAT_R32_TYPELESS,D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL))return E_INVALIDARG;
        Com<ID3D12Device> device;Com<IUnknown> a,b;
        if(FAILED(list->GetDevice(IID_PPV_ARGS(&device))) || FAILED(device.As(&a)) ||
            FAILED(mDevice.As(&b)) || a.Get()!=b.Get())return E_INVALIDARG;
        mSourceColor=sourceColor;mSourceDepth=sourceDepth;
        auto handle=mSrv->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC sv={};sv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        sv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;sv.Texture2D.MipLevels=1;sv.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        device->CreateShaderResourceView(sourceColor,&sv,handle);
        handle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        sv.Format=DXGI_FORMAT_R32_FLOAT;device->CreateShaderResourceView(sourceDepth,&sv,handle);
        handle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        sv.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;device->CreateShaderResourceView(mGlRowColor.Get(),&sv,handle);
        handle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        sv.Format=DXGI_FORMAT_R32_FLOAT;device->CreateShaderResourceView(mGlRowDepth.Get(),&sv,handle);
        transition(list,sourceColor,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,sourceDepth,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        list->SetGraphicsRootSignature(mRoot.Get());
        ID3D12DescriptorHeap* heaps[]={mSrv.Get()};list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(0,mSrv->GetGPUDescriptorHandleForHeapStart());
        const auto rtvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        auto aliasRtv=mRtv->GetCPUDescriptorHandleForHeapStart();aliasRtv.ptr+=rtvStep;
        D3D12_VIEWPORT sourceViewport={0,0,static_cast<float>(mSourceExtent.width),static_cast<float>(mSourceExtent.height),0,1};
        D3D12_RECT sourceRect={0,0,static_cast<LONG>(mSourceExtent.width),static_cast<LONG>(mSourceExtent.height)};
        list->RSSetViewports(1,&sourceViewport);list->RSSetScissorRects(1,&sourceRect);
        list->OMSetRenderTargets(2,&aliasRtv,TRUE,nullptr);list->SetPipelineState(mAliasPipeline.Get());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
        transition(list,mGlRowColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        transition(list,mGlRowDepth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        auto aliasSrv=mSrv->GetGPUDescriptorHandleForHeapStart();
        aliasSrv.ptr+=UINT64(2)*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        list->SetGraphicsRootDescriptorTable(0,aliasSrv);
        auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(),dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(1,&rtv,FALSE,&dsv);list->SetPipelineState(mPipeline.Get());
        D3D12_VIEWPORT vp={0,0,static_cast<float>(mExtent.width),static_cast<float>(mExtent.height),0,1};
        D3D12_RECT rect={0,0,static_cast<LONG>(mExtent.width),static_cast<LONG>(mExtent.height)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->DrawInstanced(3,1,0,0);
        transition(list,sourceColor,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,sourceDepth,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        mRecorded=true;return S_OK;
    }
    ID3D12Resource* color() const {return mColor.Get();}
    ID3D12Resource* depth() const {return mDepth.Get();}
    ID3D12Resource* glRowColor() const {return mGlRowColor.Get();}
    ID3D12Resource* glRowDepth() const {return mGlRowDepth.Get();}
    Extent extent() const {return mExtent;}
    bool recorded() const {return mRecorded;}
};
}
