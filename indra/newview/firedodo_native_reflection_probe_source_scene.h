// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// One-use native default-probe source draw on its producer's command list.
#pragma once
#include "firedodo_native_reflection_probe_source_capture.h"
#include "firedodo_native_reflection_probe_producer.h"
#include "firedodo_native_sky_haze_pipeline.h"
#include "firedodo_native_cloud_pipeline.h"
#include "firedodo_native_cloud_geometry.h"
#include "firedodo_native_sky_body_pipeline.h"
#include "firedodo_native_sky_upload.h"
#include "firedodo_native_cloud_compose.h"
#include "firedodo_native_terrain_resources.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_terrain_snapshot.h"
#include "firedodo_native_terrain_compose.h"
#include "firedodo_native_scene_preprocess.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace firedodo_native
{
// The water implementation owns its independently sized CopyDepth/checkpoint,
// exclusion and water targets. It records on this list, returns color/depth in
// RT/DEPTH_WRITE, and is retained by the source callback through retirement.
class ReflectionProbeSourceWaterRecording
{
public:
    virtual ~ReflectionProbeSourceWaterRecording()=default;
    virtual HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const ReflectionProbeSourceScene& source,const ReflectionProbeGpuSourceInputs& environment,
        ID3D12Resource* color,ID3D12Resource* depth)=0;
};

namespace reflection_probe_source_detail
{
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
inline void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
{
    if(from==to)return;
    D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
    list->ResourceBarrier(1,&barrier);
}
inline HRESULT upload(ID3D12Device* device,const void* data,UINT64 bytes,
    Com<ID3D12Resource>& output,UINT64 alignment=1)
{
    if(!device || !data || !bytes || !alignment || bytes>UINT_MAX)return E_INVALIDARG;
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=((bytes+alignment-1)/alignment)*alignment;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;
    desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));
    if(FAILED(hr))return hr;
    void* mapped=nullptr;D3D12_RANGE empty{0,0};hr=output->Map(0,&empty,&mapped);
    if(FAILED(hr))return hr;
    std::memset(mapped,0,static_cast<std::size_t>(desc.Width));
    std::memcpy(mapped,data,static_cast<std::size_t>(bytes));output->Unmap(0,nullptr);return S_OK;
}
inline D3D12_STATIC_SAMPLER_DESC sampler(const D3D12_SAMPLER_DESC& source,UINT index,bool body=false)
{
    D3D12_STATIC_SAMPLER_DESC result{};result.Filter=source.Filter;
    result.AddressU=source.AddressU;result.AddressV=source.AddressV;result.AddressW=source.AddressW;
    result.MipLODBias=source.MipLODBias;result.MaxAnisotropy=source.MaxAnisotropy;
    result.ComparisonFunc=source.ComparisonFunc;result.MinLOD=source.MinLOD;result.MaxLOD=source.MaxLOD;
    result.ShaderRegister=index;result.ShaderVisibility=body?
        D3D12_SHADER_VISIBILITY_PIXEL:D3D12_SHADER_VISIBILITY_ALL;return result;
}
struct Geometry
{
    Com<ID3D12Resource> vertices,indices;UINT vertexBytes=0,indexBytes=0,indexCount=0;
    D3D12_PRIMITIVE_TOPOLOGY topology=D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    HRESULT create(ID3D12Device* device,const SkyVertex* vertex,std::size_t vertexCount,
        const std::uint32_t* index,std::size_t count,bool body=false)
    {
        if(!vertex || !index || !vertexCount || count<3 ||
            vertexCount>CloudGeometryBuffer::maxVertices || count>CloudGeometryBuffer::maxIndices)
            return E_INVALIDARG;
        vertexBytes=static_cast<UINT>(vertexCount*sizeof(SkyVertex));
        indexBytes=static_cast<UINT>(count*sizeof(std::uint32_t));indexCount=static_cast<UINT>(count);
        topology=body?D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST:D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
        HRESULT hr=upload(device,vertex,vertexBytes,vertices);
        return FAILED(hr)?hr:upload(device,index,indexBytes,indices);
    }
    void draw(ID3D12GraphicsCommandList* list) const
    {
        const D3D12_VERTEX_BUFFER_VIEW vb{vertices->GetGPUVirtualAddress(),vertexBytes,sizeof(SkyVertex)};
        const D3D12_INDEX_BUFFER_VIEW ib{indices->GetGPUVirtualAddress(),indexBytes,DXGI_FORMAT_R32_UINT};
        list->IASetPrimitiveTopology(topology);list->IASetVertexBuffers(0,1,&vb);list->IASetIndexBuffer(&ib);
        list->DrawIndexedInstanced(indexCount,1,0,0,0);
    }
};
struct TexturePair
{
    std::array<SkyTextureUpload,2> uploads;
    Com<ID3D12DescriptorHeap> views;
    D3D12_STATIC_SAMPLER_DESC samplers[2]{};
    HRESULT create(ID3D12Device* device,const SkyTextureSnapshot& first,
        const SkyTextureSnapshot& second,bool body=false)
    {
        HRESULT hr=uploads[0].create(device,first);if(FAILED(hr))return hr;
        hr=uploads[1].create(device,second);if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC desc{};desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors=2;desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&views));if(FAILED(hr))return hr;
        auto handle=views->GetCPUDescriptorHandleForHeapStart();
        const auto stride=device->GetDescriptorHandleIncrementSize(desc.Type);
        for(UINT n=0;n<2;++n){device->CreateShaderResourceView(uploads[n].texture.Get(),&uploads[n].srv,handle);
            handle.ptr+=stride;samplers[n]=sampler(uploads[n].sampler,n,body);}
        return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list) const
    { return uploads[0].record(list)&&uploads[1].record(list); }
    void bind(ID3D12GraphicsCommandList* list,UINT root) const
    { ID3D12DescriptorHeap* heaps[]{views.Get()};list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(root,views->GetGPUDescriptorHandleForHeapStart()); }
};

// Original deferred sky formats. D24 is local to the sky draw order: stock
// WLSky::endDeferredPass clears depth before terrain and water are rendered.
struct SkyTargets
{
    std::array<Com<ID3D12Resource>,5> resources;Com<ID3D12DescriptorHeap> rtv,dsv;UINT stride=0;
    HRESULT create(ID3D12Device* device,Extent extent)
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=4;
        HRESULT hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv));if(FAILED(hr))return hr;
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=1;
        hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsv));if(FAILED(hr))return hr;
        stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        constexpr DXGI_FORMAT formats[]{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,
            DXGI_FORMAT_R16G16B16A16_UNORM,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R24G8_TYPELESS};
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        for(UINT index=0;index<5;++index){const bool depth=index==4;D3D12_RESOURCE_DESC desc{};
            desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=extent.width;desc.Height=extent.height;
            desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=formats[index];
            desc.Flags=depth?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE clear{};clear.Format=depth?DXGI_FORMAT_D24_UNORM_S8_UINT:formats[index];
            if(depth)clear.DepthStencil.Depth=1;else clear.Color[3]=1;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,
                &clear,IID_PPV_ARGS(&resources[index]));if(FAILED(hr))return hr;
            if(depth){D3D12_DEPTH_STENCIL_VIEW_DESC view{};view.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;
                view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
                device->CreateDepthStencilView(resources[index].Get(),&view,dsv->GetCPUDescriptorHandleForHeapStart());}
            else device->CreateRenderTargetView(resources[index].Get(),nullptr,color(index));}
        return S_OK;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE color(UINT index) const
    { auto handle=rtv->GetCPUDescriptorHandleForHeapStart();handle.ptr+=SIZE_T(index)*stride;return handle; }
    void begin(ID3D12GraphicsCommandList* list,Extent extent) const
    {
        const float clear[]{0,0,0,1};D3D12_CPU_DESCRIPTOR_HANDLE handles[4]{};
        for(UINT index=0;index<4;++index){handles[index]=color(index);list->ClearRenderTargetView(handles[index],clear,0,nullptr);}
        const auto depth=dsv->GetCPUDescriptorHandleForHeapStart();
        list->ClearDepthStencilView(depth,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(4,handles,FALSE,&depth);
        const D3D12_VIEWPORT vp{0,0,float(extent.width),float(extent.height),0,1};
        const D3D12_RECT rect{0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&rect);
    }
};
struct Dome
{
    TexturePair textures;Com<ID3D12Resource> constants;
    SkyHazeGraphicsPipeline haze;CloudGraphicsPipeline clouds;
    std::vector<Geometry> geometry;std::array<float,16> transform{};bool cloud=false;
    HRESULT create(ID3D12Device* device,const ReflectionProbeSourceSkyDomeDraw& draw,std::string* diagnostics)
    {
        const auto& sample=draw.sample;cloud=sample.parameters.pass==SkyDomePass::Clouds;
        if(sample.parameters.pass!=SkyDomePass::Haze&&!cloud)return E_INVALIDARG;
        const unsigned first=cloud?3:1,second=cloud?4:2;
        HRESULT hr=textures.create(device,*sample.textures[first],*sample.textures[second]);if(FAILED(hr))return hr;
        if(cloud){CloudConstants data;if(!packCloudConstants(*sample.effectiveUniforms,data))return E_INVALIDARG;
            hr=upload(device,&data,sizeof(data),constants,256);if(FAILED(hr))return hr;
            CloudPipelineConfig config;config.emissive=true;config.blend=true;
            hr=clouds.create(device,config,textures.samplers,diagnostics);}
        else{SkyHazeConstants data;if(!packSkyHazeConstants(*sample.effectiveUniforms,data))return E_INVALIDARG;
            hr=upload(device,&data,sizeof(data),constants,256);if(FAILED(hr))return hr;
            SkyHazePipelineConfig config;config.emissive=true;
            hr=haze.create(device,config,textures.samplers,diagnostics);}
        if(FAILED(hr))return hr;
        for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)for(unsigned k=0;k<4;++k)
            transform[row*4+column]+=sample.projection[k*4+row]*sample.modelView[column*4+k];
        if(draw.geometry.size()>CloudGeometryBuffer::maxSegments)return E_INVALIDARG;
        std::size_t vertices=0,indices=0;
        for(const auto& segment:draw.geometry){vertices+=segment.vertices.size();indices+=segment.indices.size();
            if(vertices>CloudGeometryBuffer::maxVertices||indices>CloudGeometryBuffer::maxIndices)return E_INVALIDARG;}
        geometry.resize(draw.geometry.size());
        for(std::size_t n=0;n<geometry.size();++n){const auto& segment=draw.geometry[n];
            hr=geometry[n].create(device,segment.vertices.data(),segment.vertices.size(),segment.indices.data(),segment.indices.size());
            if(FAILED(hr))return hr;}
        return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list) const
    {
        if(!textures.record(list))return E_FAIL;
        list->SetPipelineState(cloud?clouds.pipeline():haze.pipeline());
        list->SetGraphicsRootSignature(cloud?clouds.root():haze.root());
        textures.bind(list,CloudGraphicsPipeline::textureRoot);
        list->SetGraphicsRoot32BitConstants(CloudGraphicsPipeline::transformRoot,16,transform.data(),0);
        list->SetGraphicsRootConstantBufferView(CloudGraphicsPipeline::parameterRoot,constants->GetGPUVirtualAddress());
        for(const auto& segment:geometry)segment.draw(list);return S_OK;
    }
};
struct Body
{
    TexturePair textures;Geometry geometry;SkyBodyGraphicsPipeline pipeline;
    std::array<float,32> matrices{};std::array<float,4> parameters{};
    HRESULT create(ID3D12Device* device,const SkyBodySample& sample,Id frame,std::string* diagnostics)
    {
        if(!validReflectionProbeSourceBody(sample,frame))return E_INVALIDARG;
        const auto& current=*sample.current;const auto& next=sample.next?*sample.next:current;
        HRESULT hr=textures.create(device,current,next,true);if(FAILED(hr))return hr;
        SkyBodyPipelineConfig config;config.kind=sample.geometry.kind;config.emissive=true;
        hr=pipeline.create(device,config,textures.samplers,diagnostics);if(FAILED(hr))return hr;
        hr=geometry.create(device,sample.geometry.vertices.data(),sample.geometry.vertices.size(),
            sample.geometry.indices.data(),sample.geometry.indices.size(),true);if(FAILED(hr))return hr;
        const auto clip=SkyClipTransform::fromOpenGL(sample.clipGL);
        std::copy(clip.values.begin(),clip.values.end(),matrices.begin());
        for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
            matrices[16+row*4+column]=sample.textureGL[column*4+row];
        parameters={sample.blendFactor,sample.moonBrightness,sample.moonDirection[2],0};return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list) const
    {
        if(!textures.record(list))return E_FAIL;
        list->SetPipelineState(pipeline.pipeline());list->SetGraphicsRootSignature(pipeline.root());
        textures.bind(list,SkyBodyGraphicsPipeline::textureRoot);
        list->SetGraphicsRoot32BitConstants(SkyBodyGraphicsPipeline::matrixRoot,32,matrices.data(),0);
        list->SetGraphicsRoot32BitConstants(SkyBodyGraphicsPipeline::parameterRoot,4,parameters.data(),0);
        geometry.draw(list);return S_OK;
    }
};

// Two one-use caller-list copies. The final color copy changes only row
// convention: the original GL cube's row zero is the native scene's last row.
class Copies
{
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> colorPipeline,depthPipeline;
    Com<ID3D12DescriptorHeap> views,dsv;UINT stride=0;
public:
    HRESULT create(ID3D12Device* device)
    {
        const char* shader=R"(
Texture2D<float4> source:register(t0);cbuffer Copy:register(b0){uint height;};
struct V{float4 position:SV_Position;};
V vs(uint id:SV_VertexID){float2 p=float2((id<<1)&2,id&2);V o;o.position=float4(p*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 color(float4 p:SV_Position):SV_Target{return source.Load(int3(uint(p.x),height-1-uint(p.y),0));}
float depth(float4 p:SV_Position):SV_Depth{return source.Load(int3(uint2(p.xy),0)).x;}
)";
        Com<ID3DBlob> vertex,color,depth,error,serialized;
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-probe-source-row-depth-copy",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);if(FAILED(hr))return hr;
        hr=D3DCompile(shader,std::strlen(shader),"native-probe-source-row-depth-copy",nullptr,nullptr,"color","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&color,&error);if(FAILED(hr))return hr;
        hr=D3DCompile(shader,std::strlen(shader),"native-probe-source-row-depth-copy",nullptr,nullptr,"depth","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&depth,&error);if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};D3D12_ROOT_PARAMETER params[2]{};
        params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;params[0].DescriptorTable={1,&range};params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;params[1].Constants.Num32BitValues=1;params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd{2,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        hr=D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr))return hr;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root));if(FAILED(hr))return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};pd.pRootSignature=root.Get();pd.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        pd.PS={color->GetBufferPointer(),color->GetBufferSize()};pd.SampleMask=UINT_MAX;pd.SampleDesc.Count=1;
        pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pd.RasterizerState.DepthClipEnable=TRUE;
        auto& blend=pd.BlendState.RenderTarget[0];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.LogicOp=D3D12_LOGIC_OP_NOOP;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        D3D12_DEPTH_STENCILOP_DESC stencil{};stencil.StencilFailOp=stencil.StencilDepthFailOp=
            stencil.StencilPassOp=D3D12_STENCIL_OP_KEEP;stencil.StencilFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        pd.DepthStencilState.FrontFace=pd.DepthStencilState.BackFace=stencil;
        pd.NumRenderTargets=1;pd.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        hr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&colorPipeline));if(FAILED(hr))return hr;
        pd.PS={depth->GetBufferPointer(),depth->GetBufferSize()};pd.NumRenderTargets=0;pd.RTVFormats[0]=DXGI_FORMAT_UNKNOWN;
        pd.DSVFormat=DXGI_FORMAT_D32_FLOAT;pd.DepthStencilState.DepthEnable=TRUE;
        pd.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        hr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&depthPipeline));if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;hd.NumDescriptors=2;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&views));if(FAILED(hr))return hr;
        stride=device->GetDescriptorHandleIncrementSize(hd.Type);hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;hd.NumDescriptors=1;hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        return device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsv));
    }
    void bind(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,
        DXGI_FORMAT format,Extent extent,UINT slot)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=format;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;
        auto cpu=views->GetCPUDescriptorHandleForHeapStart();cpu.ptr+=SIZE_T(slot)*stride;
        device->CreateShaderResourceView(source,&view,cpu);ID3D12DescriptorHeap* heaps[]{views.Get()};list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootSignature(root.Get());auto gpu=views->GetGPUDescriptorHandleForHeapStart();gpu.ptr+=UINT64(slot)*stride;
        list->SetGraphicsRootDescriptorTable(0,gpu);list->SetGraphicsRoot32BitConstant(1,extent.height,0);
        const D3D12_VIEWPORT vp{0,0,float(extent.width),float(extent.height),0,1};const D3D12_RECT sc{0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&sc);list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
    void seedDepth(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,
        ID3D12Resource* destination,Extent extent)
    {
        transition(list,source,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bind(device,list,source,DXGI_FORMAT_R24_UNORM_X8_TYPELESS,extent,0);D3D12_DEPTH_STENCIL_VIEW_DESC view{};
        view.Format=DXGI_FORMAT_D32_FLOAT;view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        const auto handle=dsv->GetCPUDescriptorHandleForHeapStart();device->CreateDepthStencilView(destination,&view,handle);
        list->SetPipelineState(depthPipeline.Get());list->OMSetRenderTargets(0,nullptr,FALSE,&handle);list->DrawInstanced(3,1,0,0);
        transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
    void flipColor(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source,
        D3D12_CPU_DESCRIPTOR_HANDLE destination,Extent extent)
    {
        transition(list,source,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        bind(device,list,source,DXGI_FORMAT_R16G16B16A16_FLOAT,extent,1);list->SetPipelineState(colorPipeline.Get());
        list->OMSetRenderTargets(1,&destination,FALSE,nullptr);list->DrawInstanced(3,1,0,0);
        transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
    }
};
struct Terrain
{
    TerrainResourceSet resources;TerrainGraphicsPipeline legacy,pbr;TerrainTargetSet targets;
    Com<ID3D12Resource> pbrConstants;TerrainOutputSnapshot snapshot;TerrainSceneInput input;
    TerrainDeferredSceneFrame deferred;TerrainLightingDiagnosticFrame lighting;TerrainLitSceneInput lit;
    TerrainLitSceneComposer composer;TerrainPipelineConfig config;bool legacyReceivers=false;
    HRESULT create(ID3D12Device* device,const ReflectionProbeSourceTerrainBatch& batch,std::string* diagnostics)
    {
        config.emissive=batch.snapshot.requiresEmissive();
        // The original soften terminal samples default-probe irradiance for
        // ordinary legacy terrain too; the simpler atmospheric terminal does
        // not. PBR G-buffer pixels retain their earlier material branch.
        for(std::size_t n=0;n<batch.snapshot.materialBatchCount();++n)
            legacyReceivers=legacyReceivers||batch.snapshot.materialAt(n).mode==TerrainMode::LegacyTextures;
        HRESULT hr=legacy.create(device,config,diagnostics);if(FAILED(hr))return hr;
        if(batch.snapshot.hasPbrMaterials()){hr=pbr.create(device,config,diagnostics,TerrainMode::PbrMaterials);if(FAILED(hr))return hr;
            std::vector<std::uint8_t> constants(batch.snapshot.draws().size()*PbrTerrainDrawConstants::stride);
            for(std::size_t n=0;n<batch.snapshot.draws().size();++n){const auto& material=batch.snapshot.materialAt(batch.snapshot.draws()[n].materialBatch);
                if(material.mode!=TerrainMode::PbrMaterials)continue;const PbrTerrainDrawConstants data(batch.view.matrices[n],material);
                std::memcpy(constants.data()+n*PbrTerrainDrawConstants::stride,data.data.data(),sizeof(data.data));}
            hr=upload(device,constants.data(),constants.size(),pbrConstants,256);if(FAILED(hr))return hr;}
        hr=resources.create(device,batch.snapshot);if(FAILED(hr))return hr;
        hr=targets.prepare(device,config,batch.view.width,batch.view.height,
            DXGI_FORMAT_D32_FLOAT,&batch.view.clear);if(FAILED(hr))return hr;
        return composer.create(device);
    }
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const ReflectionProbeSourceTerrainBatch& batch,
        const ReflectionProbeSourceScene& scene,const ReflectionProbeGpuSourceInputs& environment,
        ID3D12Resource* color,ID3D12Resource* depth,std::string* diagnostics,
        std::shared_ptr<const NativeSpatialProbeBinding> nativeSpatial={},
        const TerrainPointLightSnapshot* pointLights=nullptr,
        const TerrainSpotLightSnapshot* spotLights=nullptr)
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handles[4]{};for(unsigned n=0;n<config.targets();++n){handles[n]=targets.rtv(n);
            list->ClearRenderTargetView(handles[n],batch.view.clear.data(),0,nullptr);}
        const auto dsv=targets.dsv();list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(config.targets(),handles,FALSE,&dsv);
        if(!resources.recordUploads(list))return E_FAIL;ID3D12DescriptorHeap* heaps[]{resources.srvHeap(),resources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);
        const D3D12_VIEWPORT vp{0,0,float(batch.view.width),float(batch.view.height),0,1};const D3D12_RECT sc{0,0,LONG(batch.view.width),LONG(batch.view.height)};
        list->RSSetViewports(1,&vp);list->RSSetScissorRects(1,&sc);
        for(unsigned n=0;n<resources.draws().size();++n){const auto& draw=resources.draws()[n];const auto& material=batch.snapshot.materialAt(draw.materialBatch);
            const bool isPbr=material.mode==TerrainMode::PbrMaterials;auto& pipeline=isPbr?pbr:legacy;
            list->SetPipelineState(pipeline.pipeline());list->SetGraphicsRootSignature(pipeline.root());
            list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::textureRoot,resources.materialSrv(device,draw.materialBatch));
            list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::samplerRoot,resources.materialSampler(device,draw.materialBatch));
            if(isPbr)list->SetGraphicsRootConstantBufferView(TerrainGraphicsPipeline::constantRoot,pbrConstants->GetGPUVirtualAddress()+UINT64(n)*PbrTerrainDrawConstants::stride);
            else{std::array<float,TerrainGraphicsPipeline::constantWords> values{};const auto& matrices=batch.view.matrices[n];
                std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),values.begin());
                std::copy(matrices.modelView.begin(),matrices.modelView.end(),values.begin()+16);
                std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),values.begin()+32);
                std::copy(material.objectPlaneS.begin(),material.objectPlaneS.end(),values.begin()+48);
                std::copy(material.objectPlaneT.begin(),material.objectPlaneT.end(),values.begin()+52);
                list->SetGraphicsRoot32BitConstants(TerrainGraphicsPipeline::constantRoot,TerrainGraphicsPipeline::constantWords,values.data(),0);}
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);}
        ID3D12Resource* planes[5]{};for(unsigned n=0;n<targets.planes();++n){planes[n]=targets.resource(n);
            transition(list,planes[n],n==config.targets()?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);}
        HRESULT hr=snapshot.create(device,config,planes,targets.planes());if(FAILED(hr))return hr;
        hr=snapshot.record(list,planes,targets.planes());if(FAILED(hr))return hr;
        Frame frame;frame.number=scene.observation.frame;frame.reset=Reset::FirstFrame;frame.preExposure=1;
        if(!input.bind(snapshot,frame,scene.observation.extent))return E_INVALIDARG;
        hr=deferred.record(device,list,input);if(FAILED(hr))return hr;
        // Cube shadow/SSAO/SSR receivers return their original unshadowed/no-AO
        // result. No main-view image or four-map receiver is substituted here.
        hr=lighting.record(device,list,deferred,scene.lighting,diagnostics,nullptr,nullptr,pointLights,spotLights,
            nullptr,&scene.pbrLighting,legacyReceivers,nullptr,scene.waterAbsorption?&*scene.waterAbsorption:nullptr,
            nullptr,nullptr,nullptr,{},nullptr,nullptr,false,false,nativeSpatial?nullptr:&environment,true,nativeSpatial);
        if(FAILED(hr))return hr;if(!lit.bind(lighting,deferred))return E_INVALIDARG;
        return composer.record(list,lit,color,depth,scene.observation.extent.width,scene.observation.extent.height);
    }
};
} // namespace reflection_probe_source_detail

// One instance records exactly one immutable source face. It never closes,
// executes, signals or waits on a command list. The producer owns this instance
// until its authoritative fence retires, including canceled/failed submissions.
class DefaultProbeSourceDraw final : public ReflectionProbeNativeSourceDraw
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    using Dome=reflection_probe_source_detail::Dome;
    using Body=reflection_probe_source_detail::Body;
    using Terrain=reflection_probe_source_detail::Terrain;
    Com<ID3D12Device> mDevice;Com<IUnknown> mDeviceIdentity;
    std::shared_ptr<const ReflectionProbeSourceScene> mSource;
    std::shared_ptr<ReflectionProbeSourceWaterRecording> mWater;
    ReflectionProbeUpdateConfig mConfig;
    ReflectionProbeGpuSourceInputs mEnvironment;
    reflection_probe_source_detail::SkyTargets mSky;
    reflection_probe_source_detail::Copies mCopies;
    std::vector<std::unique_ptr<Dome>> mDomes;
    std::vector<std::unique_ptr<Body>> mBodies;
    std::vector<std::unique_ptr<Terrain>> mTerrain;
    CloudOutputSnapshot mSkySnapshot;CloudEmissiveComposer mSkyComposer;
    SceneColorPreprocessor mSkyDecoder;
    Com<ID3D12Resource> mColor,mDepth;Com<ID3D12DescriptorHeap> mRtv,mDsv;
    std::string mDiagnostics;
    bool mCreated=false,mAttempted=false,mRecorded=false;

    static bool sameObservation(const ReflectionProbeFaceObservation& a,const ReflectionProbeFaceObservation& b)
    {
        return a.frame==b.frame&&a.camera==b.camera&&a.phase==b.phase&&a.face==b.face&&
            reflectionProbeSourceSameExtent(a.extent,b.extent)&&a.origin==b.origin&&
            a.view==b.view&&a.projection==b.projection&&a.nearClip==b.nearClip&&
            a.farClip==b.farClip&&a.profile==b.profile;
    }
    static bool originalMultiplyMatches(float actual,float expected)
    {
        if(!std::isfinite(actual)||!std::isfinite(expected))return false;
        if(actual==expected)return true;
        if(expected==0)return false;
        // Only the adjacent float produced by an original scalar multiply;
        // this is not an absolute epsilon that could admit a nonzero dead input.
        return actual==std::nextafter(expected,-std::numeric_limits<float>::infinity())||
            actual==std::nextafter(expected,std::numeric_limits<float>::infinity());
    }
    bool sameDevice(ID3D12Device* device) const
    { Com<IUnknown> identity;return device&&SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity)))&&identity.Get()==mDeviceIdentity.Get(); }
    HRESULT sceneTargets()
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;hd.NumDescriptors=1;
        HRESULT hr=mDevice->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&mRtv));if(FAILED(hr))return hr;
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=mDevice->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&mDsv));if(FAILED(hr))return hr;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=mSource->observation.extent.width;desc.Height=mSource->observation.extent.height;
        desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_CLEAR_VALUE colorClear{};colorClear.Format=desc.Format;colorClear.Color[3]=1;
        hr=mDevice->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            &colorClear,IID_PPV_ARGS(&mColor));if(FAILED(hr))return hr;
        mDevice->CreateRenderTargetView(mColor.Get(),nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE clear{};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
        hr=mDevice->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clear,IID_PPV_ARGS(&mDepth));if(FAILED(hr))return hr;
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};dsv.Format=DXGI_FORMAT_D32_FLOAT;dsv.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        mDevice->CreateDepthStencilView(mDepth.Get(),&dsv,mDsv->GetCPUDescriptorHandleForHeapStart());return S_OK;
    }
    HRESULT createInternal(ID3D12Device* device,std::shared_ptr<const ReflectionProbeSourceScene> source,
        std::shared_ptr<ReflectionProbeSourceWaterRecording> water)
    {
        const auto fail=[&](HRESULT hr,const char* stage){mDiagnostics=std::string(stage)+
            (mDiagnostics.empty()?std::string{}:": "+mDiagnostics);return hr;};
        if(!device||!source)return fail(E_INVALIDARG,"native-probe-source-device-packet");
        const auto extent=source->observation.extent;
        if(extent.width%4||extent.height!=extent.width)return fail(E_INVALIDARG,"native-probe-source-standard-extent");
        ReflectionProbeUpdateConfig config;config.resolution=extent.width/4;
        config.shadows=source->observation.profile.sunShadowCascades==2;
        const auto validity=validateReflectionProbeSourceScene(*source,config);
        if(validity!=ReflectionProbeSourceCheck::Ready){mDiagnostics="check="+std::to_string(unsigned(validity));
            return fail(E_INVALIDARG,"native-probe-source-packet-validation");}
        if(!source->water.empty()&&!water){mDiagnostics="native-probe-source-water-recorder-missing";return E_NOTIMPL;}
        mDevice=device;mSource=std::move(source);mWater=std::move(water);mConfig=config;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&mDeviceIdentity));if(FAILED(hr))return fail(hr,"native-probe-source-device-identity");
        hr=sceneTargets();if(FAILED(hr))return fail(hr,"native-probe-source-scene-targets");
        hr=mSky.create(device,extent);if(FAILED(hr))return fail(hr,"native-probe-source-sky-targets");
        hr=mCopies.create(device);if(FAILED(hr))return fail(hr,"native-probe-source-row-copy");
        hr=mSkyComposer.create(device);if(FAILED(hr))return fail(hr,"native-probe-source-sky-composer");
        hr=mSkyDecoder.create(device,extent,SceneColorPreparation::LegacySkyGBuffer,mSource->skyPolicy.scale());
        if(FAILED(hr))return fail(hr,"native-probe-source-sky-decoder");
        for(const auto& draw:mSource->skyDomes){auto item=std::make_unique<Dome>();
            hr=item->create(device,draw,&mDiagnostics);if(FAILED(hr))return fail(hr,"native-probe-source-dome");mDomes.push_back(std::move(item));}
        for(const auto& draw:mSource->skyBodies){auto item=std::make_unique<Body>();
            hr=item->create(device,draw,mSource->observation.frame,&mDiagnostics);if(FAILED(hr))return fail(hr,"native-probe-source-body");mBodies.push_back(std::move(item));}
        for(const auto& batch:mSource->terrain){auto item=std::make_unique<Terrain>();
            hr=item->create(device,batch,&mDiagnostics);if(FAILED(hr))return fail(hr,"native-probe-source-terrain");
            if(item->legacyReceivers&&!mSource->pbrLighting.hasLegacyLightFunc()){
                mDiagnostics="native-probe-source-legacy-light-function-missing";return E_INVALIDARG;}
            mTerrain.push_back(std::move(item));}
        return S_OK;
    }
public:
    DefaultProbeSourceDraw()=default;
    DefaultProbeSourceDraw(const DefaultProbeSourceDraw&)=delete;
    DefaultProbeSourceDraw& operator=(const DefaultProbeSourceDraw&)=delete;
    HRESULT create(ID3D12Device* device,std::shared_ptr<const ReflectionProbeSourceScene> source,
        std::string* diagnostics=nullptr,std::shared_ptr<ReflectionProbeSourceWaterRecording> water={})
    {
        if(diagnostics)diagnostics->clear();if(mCreated||mAttempted||mDevice)return E_UNEXPECTED;
        HRESULT hr=E_FAIL;
        try{hr=createInternal(device,std::move(source),std::move(water));}
        catch(const std::bad_alloc&){hr=E_OUTOFMEMORY;}
        if(diagnostics)*diagnostics=mDiagnostics;mCreated=SUCCEEDED(hr);return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* hdrTarget,
        D3D12_CPU_DESCRIPTOR_HANDLE rtv,const ReflectionProbeFaceObservation& observation,
        const ReflectionProbeGpuSourceInputs& environment) override
    {
        if(!mCreated||mAttempted||!list||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||!hdrTarget||!rtv.ptr)
            return E_INVALIDARG;
        if(!sameObservation(observation,mSource->observation)||!environment.matchesDevice(mDevice.Get())||
            !environment.matchesIdentity(mSource->identity)||environment.aliases(hdrTarget))return E_INVALIDARG;
        Com<ID3D12Device> listDevice,targetDevice;
        if(FAILED(list->GetDevice(IID_PPV_ARGS(&listDevice)))||!sameDevice(listDevice.Get())||
            FAILED(hdrTarget->GetDevice(IID_PPV_ARGS(&targetDevice)))||!sameDevice(targetDevice.Get()))return E_INVALIDARG;
        const auto target=hdrTarget->GetDesc();const auto extent=observation.extent;
        if(target.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||target.Width!=extent.width||target.Height!=extent.height||
            target.DepthOrArraySize!=1||target.MipLevels!=1||target.SampleDesc.Count!=1||
            target.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||!(target.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))return E_INVALIDARG;
        const auto& radiance=environment.radiance.info();
        if(radiance.generation>=mSource->generation)return E_INVALIDARG;
        if(observation.phase==ReflectionProbeSourcePhase::Bounce){if(!environment.irradiance.valid()||
            environment.irradiance.info().generation!=mSource->generation)return E_INVALIDARG;}
        else if(!environment.irradiance.empty()&&environment.irradiance.info().generation!=radiance.generation)return E_INVALIDARG;
        if(!originalMultiplyMatches(mSource->pbrLighting.radianceScale,environment.radianceScale)||
            !originalMultiplyMatches(mSource->pbrLighting.irradianceScale,
                environment.irradianceScale*mSource->baseDefaultAmbiance))return E_INVALIDARG;
        mEnvironment=environment;mEnvironment.radianceScale=mSource->pbrLighting.radianceScale;
        mEnvironment.irradianceScale=mSource->pbrLighting.irradianceScale;
        if(!mEnvironment.matchesDevice(mDevice.Get()))return E_INVALIDARG;
        if(!mSource->terrain.empty()){const auto metadata=mEnvironment.metadata();
            if(!mSource->pbrLighting.validFor(observation.frame,&metadata))return E_INVALIDARG;}
        mAttempted=true;
        using reflection_probe_source_detail::transition;
        mSky.begin(list,extent);
        for(const auto& draw:mDomes)if(!draw->cloud){const auto hr=draw->record(list);if(FAILED(hr))return hr;}
        for(const auto& draw:mBodies){const auto hr=draw->record(list);if(FAILED(hr))return hr;}
        for(const auto& draw:mDomes)if(draw->cloud){const auto hr=draw->record(list);if(FAILED(hr))return hr;}
        ID3D12Resource* skyPlanes[4]{};for(unsigned n=0;n<4;++n){skyPlanes[n]=mSky.resources[n].Get();
            transition(list,skyPlanes[n],D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);}
        HRESULT hr=mSkySnapshot.create(mDevice.Get(),skyPlanes,4);if(FAILED(hr))return hr;
        hr=mSkySnapshot.record(list,skyPlanes,4);if(FAILED(hr))return hr;
        const float black[]{0,0,0,1};list->ClearRenderTargetView(mRtv->GetCPUDescriptorHandleForHeapStart(),black,0,nullptr);
        list->ClearDepthStencilView(mDsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        hr=mSkyComposer.record(list,mSkySnapshot,mColor.Get(),extent.width,extent.height);if(FAILED(hr))return hr;
        // WLSky::endDeferredPass clears the stock G-buffer depth after sky.
        // Keep the scene's just-cleared depth1; disc/cloud depth is sky-local.
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        ID3D12Resource* prepared=nullptr;hr=mSkyDecoder.recordBefore(list,mColor.Get(),1,prepared);if(FAILED(hr))return hr;
        transition(list,prepared,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(mColor.Get(),prepared);
        transition(list,mColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,prepared,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        hr=mSkyDecoder.recordAfter(list,1,prepared);if(FAILED(hr))return hr;
        for(std::size_t n=0;n<mTerrain.size();++n){hr=mTerrain[n]->record(mDevice.Get(),list,mSource->terrain[n],
            *mSource,mEnvironment,mColor.Get(),mDepth.Get(),&mDiagnostics);if(FAILED(hr))return hr;}
        if(mWater){hr=mWater->record(mDevice.Get(),list,*mSource,mEnvironment,mColor.Get(),mDepth.Get());if(FAILED(hr))return hr;}
        mCopies.flipColor(mDevice.Get(),list,mColor.Get(),rtv,extent);mRecorded=true;return S_OK;
    }
    bool ready() const {return mCreated&&!mAttempted;}
    bool recorded() const {return mRecorded;}
    const std::string& diagnostics() const {return mDiagnostics;}
    // Native screen convention. These views are diagnostic only and remain
    // owned by this callback; the producer target is the flipped cube image.
    ID3D12Resource* nativeSceneColor() const {return mRecorded?mColor.Get():nullptr;}
    ID3D12Resource* nativeSceneDepth() const {return mRecorded?mDepth.Get():nullptr;}
};
}
