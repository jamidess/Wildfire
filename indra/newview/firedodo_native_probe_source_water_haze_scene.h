// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Caller-list water haze for a real cube source with independent D24/mask extents.
// The canonical fog/raster/blend shader is shared; only source sampling is explicit.
#pragma once
#include "firedodo_native_water_haze_scene.h"
#include <stdexcept>
namespace firedodo_native
{
class ProbeSourceWaterHazeRenderer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Device> mDevice;
    Com<IUnknown> mDeviceIdentity;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mDsv;
    Com<ID3D12Resource> mVertices,mIndices,mDrawConstants,mHazeConstants,mColor,mDepth,mMask,mSampleDepth;
    Com<ID3D12GraphicsCommandList> mList;
    struct Pipeline { WaterHazeDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    std::vector<WaterHazeDraw> mDraws;
    WaterHazeParameters mParameters;
    GrassIdentity mIdentity;
    Extent mExtent,mCheckpointExtent,mMaskExtent;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    bool mCreated=false,mAttempted=false,mRecorded=false;

    bool resourceValid(ID3D12Resource* resource,DXGI_FORMAT format,D3D12_RESOURCE_FLAGS flag,Extent extent) const
    {
        if(!water_haze_detail::sameDevice(resource,mDeviceIdentity.Get())) return false;
        const auto d=resource->GetDesc();
        return d.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && d.Width==extent.width && d.Height==extent.height &&
            d.DepthOrArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1 && d.SampleDesc.Quality==0 &&
            d.Format==format && (d.Flags&flag)==flag && !(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    }
    static bool sameRaster(const WaterHazeDrawState& a,const WaterHazeDrawState& b)
    { return a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace && a.frontFace==b.frontFace && a.depthClamp==b.depthClamp; }
    HRESULT createInternal(ID3D12Device* device,const WaterHazeSnapshot& snapshot,Extent checkpoint,Extent mask,std::string* diagnostics)
    {
        using namespace water_haze_detail;
        mDevice=device; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&mDeviceIdentity)); if(FAILED(hr)) return hr;
        mIdentity=snapshot.identity(); mExtent=snapshot.extent();mCheckpointExtent=checkpoint;mMaskExtent=mask; mParameters=snapshot.parameters(); mDraws=snapshot.draws();
        if(!mParameters.enabled || mDraws.empty()) return S_OK;
        const char* addressValues[]={"0","1","2"};
        std::vector<D3D_SHADER_MACRO> defines;
        const WaterSceneSampler samplers[]={mParameters.depthSampler,mParameters.exclusionSampler};
        const char* pointNames[]={"HAZE_DEPTH_POINT","HAZE_EXCLUSION_POINT"};
        const char* uNames[]={"HAZE_DEPTH_U","HAZE_EXCLUSION_U"},*vNames[]={"HAZE_DEPTH_V","HAZE_EXCLUSION_V"};
        for(unsigned i=0;i<2;++i) if(samplers[i].filter==WaterSceneFilter::Point) {
            defines.push_back({pointNames[i],"1"});
            defines.push_back({uNames[i],addressValues[static_cast<unsigned>(samplers[i].u)]});
            defines.push_back({vNames[i],addressValues[static_cast<unsigned>(samplers[i].v)]});
        }
        defines.push_back({nullptr,nullptr});
        auto source=std::string(shader());
        const auto replace=[&](const std::string& before,const std::string& after) {
            const auto at=source.find(before);if(at==std::string::npos || source.find(before,at+before.size())!=std::string::npos)
                throw std::logic_error("source water haze shader anchor");source.replace(at,before.size(),after);};
        replace("float4 controls; float4 extent;","float4 controls; float4 extent; float4 sampleExtents;");
        replace("int2 pointPixel(float2 glUv,uint u,uint v)","int2 pointPixel(float2 glUv,uint u,uint v,float2 dimensions)");
        replace("int2 maximum=int2(extent.xy)-1;","int2 maximum=int2(dimensions)-1;");
        replace("floor(uv*extent.xy)","floor(uv*dimensions)");
        replace("pointPixel(glUv,HAZE_DEPTH_U,HAZE_DEPTH_V)","pointPixel(glUv,HAZE_DEPTH_U,HAZE_DEPTH_V,sampleExtents.xy)");
        replace("pointPixel(glUv,HAZE_EXCLUSION_U,HAZE_EXCLUSION_V)","pointPixel(glUv,HAZE_EXCLUSION_U,HAZE_EXCLUSION_V,sampleExtents.zw)");
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto compile=[&](const char* entry,const char* target,Com<ID3DBlob>& result) {
            const HRESULT value=D3DCompile(source.data(),source.size(),"native-source-water-haze",defines.data(),nullptr,
                entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
            if(FAILED(value) && diagnostics && error) diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return value;
        };
        hr=compile("vs","vs_5_0",vertex); if(FAILED(hr)) return hr;
        hr=compile("ps","ps_5_0",pixel); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER roots[3]={};
        for(unsigned i=0;i<2;++i) { roots[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[i].Descriptor={i,0}; roots[i].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL; }
        roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[2].DescriptorTable={1,&range}; roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC staticSamplers[2]={};
        const auto address=[](WaterSceneAddress mode) { return mode==WaterSceneAddress::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
            mode==WaterSceneAddress::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP; };
        for(unsigned i=0;i<2;++i) {
            auto& s=staticSamplers[i]; s.Filter=samplers[i].filter==WaterSceneFilter::Point?D3D12_FILTER_MIN_MAG_MIP_POINT:D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            s.AddressU=address(samplers[i].u); s.AddressV=address(samplers[i].v); s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            s.MaxAnisotropy=1; s.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; s.MinLOD=0; s.MaxLOD=D3D12_FLOAT32_MAX;
            s.ShaderRegister=i; s.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC root={3,roots,2,staticSamplers,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) { if(diagnostics && error) diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; }
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot)); if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input={"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0};
        for(const auto& draw:mDraws) {
            unsigned index=0; for(;index<mPipelines.size();++index) if(sameRaster(draw.state,mPipelines[index].state)) break;
            if(index==mPipelines.size()) {
                if(mPipelines.size()>=24) return E_INVALIDARG;
                D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=mRoot.Get();
                state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                state.InputLayout={&input,1}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
                state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; state.NumRenderTargets=1;
                state.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
                state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.DepthClipEnable=draw.state.depthClamp?FALSE:TRUE;
                state.RasterizerState.FrontCounterClockwise=draw.state.frontFace==0x0901?TRUE:FALSE;
                state.RasterizerState.CullMode=!draw.state.cullEnabled || draw.state.cullFace==0x0408?D3D12_CULL_MODE_NONE:
                    draw.state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                state.DepthStencilState.DepthEnable=mParameters.aboveWater>0?TRUE:FALSE;
                state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;
                state.DepthStencilState.DepthFunc=mParameters.aboveWater>0?D3D12_COMPARISON_FUNC_LESS_EQUAL:D3D12_COMPARISON_FUNC_ALWAYS;
                state.DSVFormat=mParameters.aboveWater>0?DXGI_FORMAT_D32_FLOAT:DXGI_FORMAT_UNKNOWN;
                auto& blend=state.BlendState.RenderTarget[0]; blend.BlendEnable=TRUE; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
                blend.SrcBlend=D3D12_BLEND_ONE; blend.DestBlend=D3D12_BLEND_SRC_ALPHA; blend.BlendOp=D3D12_BLEND_OP_ADD;
                blend.SrcBlendAlpha=D3D12_BLEND_ZERO; blend.DestBlendAlpha=D3D12_BLEND_SRC_ALPHA; blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                blend.LogicOp=D3D12_LOGIC_OP_NOOP;
                Pipeline pipeline; pipeline.state=draw.state;
                hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                mPipelines.push_back(std::move(pipeline));
            }
            mDrawPipelines.push_back(index);
        }
        hr=buffer(device,snapshot.vertices().size()*sizeof(WaterHazeVertex),snapshot.vertices().data(),mVertices); if(FAILED(hr)) return hr;
        hr=buffer(device,snapshot.indices().size()*sizeof(std::uint32_t),snapshot.indices().data(),mIndices); if(FAILED(hr)) return hr;
        mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(snapshot.vertices().size()*sizeof(WaterHazeVertex)),sizeof(WaterHazeVertex)};
        mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(snapshot.indices().size()*sizeof(std::uint32_t)),DXGI_FORMAT_R32_UINT};
        std::vector<std::uint8_t> drawConstants(mDraws.size()*256);
        for(std::size_t i=0;i<mDraws.size();++i) std::memcpy(drawConstants.data()+i*256,mDraws[i].state.mvp.data(),sizeof(float)*16);
        hr=buffer(device,drawConstants.size(),drawConstants.data(),mDrawConstants); if(FAILED(hr)) return hr;
        std::array<float,64> hazeConstants{};
        std::copy(mParameters.inverseProjection.begin(),mParameters.inverseProjection.end(),hazeConstants.begin());
        std::copy(mParameters.waterPlane.begin(),mParameters.waterPlane.end(),hazeConstants.begin()+16);
        std::copy(mParameters.fogColor.begin(),mParameters.fogColor.end(),hazeConstants.begin()+20);
        hazeConstants[24]=mParameters.density; hazeConstants[25]=mParameters.ks; hazeConstants[26]=float(mParameters.aboveWater);
        hazeConstants[28]=float(mExtent.width); hazeConstants[29]=float(mExtent.height);
        hazeConstants[32]=float(checkpoint.width);hazeConstants[33]=float(checkpoint.height);
        hazeConstants[34]=float(mask.width);hazeConstants[35]=float(mask.height);
        hr=buffer(device,sizeof(hazeConstants),hazeConstants.data(),mHazeConstants); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap={}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors=2; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mSrv)); if(FAILED(hr)) return hr;
        heap={}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors=1;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
        if(mParameters.aboveWater>0) {
            heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
        }
        return S_OK;
    }
public:
    ProbeSourceWaterHazeRenderer()=default;
    ProbeSourceWaterHazeRenderer(const ProbeSourceWaterHazeRenderer&)=delete;
    ProbeSourceWaterHazeRenderer& operator=(const ProbeSourceWaterHazeRenderer&)=delete;
    ProbeSourceWaterHazeRenderer(ProbeSourceWaterHazeRenderer&&)=default;
    ProbeSourceWaterHazeRenderer& operator=(ProbeSourceWaterHazeRenderer&&)=default;
    HRESULT create(ID3D12Device* device,const WaterHazeSnapshot& snapshot,Extent checkpoint,Extent mask,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mCreated || mAttempted) return E_UNEXPECTED;
        if(!device || !snapshot.ready() || !checkpoint.valid() || !mask.valid() ||
            checkpoint.width>4096 || checkpoint.height>4096 || mask.width>4096 || mask.height>4096)return E_INVALIDARG;
        try { ProbeSourceWaterHazeRenderer candidate; const HRESULT hr=candidate.createInternal(device,snapshot,checkpoint,mask,diagnostics);
            if(FAILED(hr)) return hr; candidate.mCreated=true; *this=std::move(candidate); return S_OK; }
        catch(...) { if(diagnostics) *diagnostics="water-haze-allocation"; return E_OUTOFMEMORY; }
    }
    bool ready() const { return mCreated; }
    bool recorded() const { return mRecorded; }
    Id frame() const { return mIdentity.frame; }
    Extent extent() const { return mExtent; }
    const WaterHazeParameters& parameters() const { return mParameters; }
    std::size_t drawCount() const { return mDraws.size(); }
    bool matchesDevice(ID3D12Device* device) const {
        Com<IUnknown> identity; return device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDeviceIdentity.Get();
    }
    HRESULT preflight(ID3D12Resource* color,ID3D12Resource* depth,ID3D12Resource* sampledDepth,ID3D12Resource* mask) const
    {
        if(!mCreated || mAttempted || mRecorded || color==depth || color==mask || depth==mask ||
            color==sampledDepth || depth==sampledDepth || mask==sampledDepth ||
            !resourceValid(color,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,mExtent) ||
            !resourceValid(depth,DXGI_FORMAT_R32_TYPELESS,D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,mExtent) ||
            !resourceValid(sampledDepth,DXGI_FORMAT_R24G8_TYPELESS,D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,mCheckpointExtent) ||
            !resourceValid(mask,DXGI_FORMAT_R8_UNORM,D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,mMaskExtent)) return E_INVALIDARG;
        return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        ID3D12Resource* sampledDepth,ID3D12Resource* mask,unsigned width,unsigned height)
    {
        using namespace water_haze_detail;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || width!=mExtent.width || height!=mExtent.height ||
            !sameDevice(list,mDeviceIdentity.Get())) return E_INVALIDARG;
        HRESULT hr=preflight(color,depth,sampledDepth,mask); if(FAILED(hr)) return hr;
        mColor=color; mDepth=depth; mMask=mask;mSampleDepth=sampledDepth; mList=list; mAttempted=true;
        if(!mParameters.enabled || mDraws.empty()) { mRecorded=true; return S_OK; }
        D3D12_SHADER_RESOURCE_VIEW_DESC srv={}; srv.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS; srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srv.Texture2D.MipLevels=1;
        auto descriptor=mSrv->GetCPUDescriptorHandleForHeapStart(); mDevice->CreateShaderResourceView(sampledDepth,&srv,descriptor);
        descriptor.ptr+=mDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        srv.Format=DXGI_FORMAT_R8_UNORM; mDevice->CreateShaderResourceView(mask,&srv,descriptor);
        mDevice->CreateRenderTargetView(color,nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        const bool above=mParameters.aboveWater>0;
        D3D12_CPU_DESCRIPTOR_HANDLE dsv={};
        if(above) {
            D3D12_DEPTH_STENCIL_VIEW_DESC view={}; view.Format=DXGI_FORMAT_D32_FLOAT;
            view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D; view.Flags=D3D12_DSV_FLAG_READ_ONLY_DEPTH;
            dsv=mDsv->GetCPUDescriptorHandleForHeapStart(); mDevice->CreateDepthStencilView(depth,&view,dsv);
        }
        // Stock above-water haze applies BOTH hardware LEQUAL at the raster
        // pixel and its sampled-depth guard. Filtered lookups may differ at
        // a discontinuity, so neither comparison can replace the other.
        if(above)transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_DEPTH_READ);
        transition(list,sampledDepth,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart(); list->OMSetRenderTargets(1,&rtv,FALSE,above?&dsv:nullptr);
        const D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1}; const D3D12_RECT scissor={0,0,LONG(width),LONG(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->SetGraphicsRootSignature(mRoot.Get()); ID3D12DescriptorHeap* heaps[]={mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(2,mSrv->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootConstantBufferView(1,mHazeConstants->GetGPUVirtualAddress());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        for(std::size_t draw=0;draw<mDraws.size();++draw) {
            const auto& source=mDraws[draw]; if(source.state.cullEnabled && source.state.cullFace==0x0408) continue;
            list->SetPipelineState(mPipelines[mDrawPipelines[draw]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,mDrawConstants->GetGPUVirtualAddress()+draw*256);
            list->DrawIndexedInstanced(source.indexCount,1,source.firstIndex,static_cast<INT>(source.firstVertex),0);
        }
        transition(list,sampledDepth,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        if(above)transition(list,depth,D3D12_RESOURCE_STATE_DEPTH_READ,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        mRecorded=true; return S_OK;
    }
};
}
