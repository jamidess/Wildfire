// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_targets.h"
#include <array>
#include <climits>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>

namespace firedodo_native
{
// The source raster can use GL's bottom-first edge ownership in a private
// target. Restore its rows on the same command list, before lighting, contact
// depth copies or terminal masks see the ordinary top-first atlas contract.
inline const char* nativeImpostorOrientationShader()
{
    return R"(
cbuffer NormalizeExtent:register(b0) { uint2 sourceExtent; };
Texture2D<float4> sourceDiffuse:register(t0);
Texture2D<float4> sourceSpecular:register(t1);
Texture2D<float4> sourceNormal:register(t2);
Texture2D<float> sourceDepth:register(t3);
#ifdef FIREDODO_ORIENTATION_EMISSIVE
Texture2D<float4> sourceEmissive:register(t5);
#endif
#ifdef FIREDODO_ORIENTATION_GEOMETRY
Texture2D<float4> sourceGeometry:register(t4);
#endif
float4 vs(uint vertex:SV_VertexID):SV_Position {
    float2 positions[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    return float4(positions[vertex],.5,1);
}
struct OrientationOutput {
    float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float depth:SV_Depth;
#ifdef FIREDODO_ORIENTATION_EMISSIVE
    float4 emissive:SV_Target3;
#endif
#ifdef FIREDODO_ORIENTATION_GEOMETRY
#ifdef FIREDODO_ORIENTATION_EMISSIVE
    float4 geometry:SV_Target4;
#else
    float4 geometry:SV_Target3;
#endif
#endif
};
OrientationOutput ps(float4 position:SV_Position) {
    uint2 pixelCoordinate=(uint2)position.xy;
    int2 sourcePoint=int2(pixelCoordinate.x,sourceExtent.y-1u-pixelCoordinate.y);
    OrientationOutput output;
    output.diffuse=sourceDiffuse.Load(int3(sourcePoint,0));
    output.specular=sourceSpecular.Load(int3(sourcePoint,0));
    output.normal=sourceNormal.Load(int3(sourcePoint,0));
    output.depth=sourceDepth.Load(int3(sourcePoint,0));
#ifdef FIREDODO_ORIENTATION_EMISSIVE
    output.emissive=sourceEmissive.Load(int3(sourcePoint,0));
#endif
#ifdef FIREDODO_ORIENTATION_GEOMETRY
    output.geometry=sourceGeometry.Load(int3(sourcePoint,0));
    // Only valid native triangle provenance carries derivatives. Preserve its
    // owner ID and all other lanes, including the canonical invalid zero.
    if(all(isfinite(output.geometry)) && output.geometry.w==1 &&
       output.geometry.z>=1 && output.geometry.z<=16777216 &&
       output.geometry.z==floor(output.geometry.z)) output.geometry.y=-output.geometry.y;
#endif
    return output;
}
)";
}

// One in-flight native GPU owner. The caller retains this object, its input
// producer and command context through the authoritative completion fence,
// including poisoned submissions. No destructor wait or foreign queue work.
class ImpostorSourceOrientation
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct State {
        Com<ID3D12Device> device;
        Com<IUnknown> identity;
        Com<ID3D12RootSignature> root;
        Com<ID3D12PipelineState> pipeline;
        Com<ID3D12DescriptorHeap> sources,geometryRtv;
        Com<ID3D12Resource> inputs[6],geometry;
        Com<ID3D12Fence> fence;
        TerrainPipelineConfig config;
        TerrainTargetSet targets;
        UINT64 value=0;
        unsigned geometryWidth=0,geometryHeight=0,writtenGeneration=0;
        bool withGeometry=false,geometryWritten=false,output=false;
    };
    std::unique_ptr<State> m;
    static HRESULT idle(const State& state) {
        if(!state.fence) return S_OK;
        const auto completed=state.fence->GetCompletedValue();
        if(completed==std::numeric_limits<UINT64>::max()) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=state.value?S_OK:E_PENDING;
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
        if(before==after) return;
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    static HRESULT formatSupport(ID3D12Device* device,DXGI_FORMAT format,D3D12_FORMAT_SUPPORT1 required) {
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support={}; support.Format=format;
        const HRESULT hr=device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT,&support,sizeof(support));
        if(FAILED(hr)) return hr;
        return (support.Support1&required)==required?S_OK:DXGI_ERROR_UNSUPPORTED;
    }
    static HRESULT sameDevice(const State& state,ID3D12DeviceChild* child) {
        if(!child) return E_INVALIDARG;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        HRESULT hr=child->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr;
        return identity.Get()==state.identity.Get()?S_OK:E_INVALIDARG;
    }
    static bool texture(ID3D12Resource* resource,unsigned width,unsigned height,DXGI_FORMAT format,
        D3D12_RESOURCE_FLAGS required) {
        if(!resource) return false;
        const auto desc=resource->GetDesc();
        return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==width && desc.Height==height &&
            desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1 && desc.Format==format &&
            (desc.Flags&required)==required && !(desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
    }
    static HRESULT geometryTarget(State& state,unsigned width,unsigned height) {
        if(!state.withGeometry || (state.geometry && state.geometryWidth==width && state.geometryHeight==height)) return S_OK;
        Com<ID3D12Resource> resource; Com<ID3D12DescriptorHeap> descriptors;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=width; desc.Height=height; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format;
        HRESULT hr=state.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&resource)); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC layout={}; layout.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; layout.NumDescriptors=1;
        hr=state.device->CreateDescriptorHeap(&layout,IID_PPV_ARGS(&descriptors)); if(FAILED(hr)) return hr;
        state.device->CreateRenderTargetView(resource.Get(),nullptr,descriptors->GetCPUDescriptorHandleForHeapStart());
        state.geometry=std::move(resource); state.geometryRtv=std::move(descriptors);
        state.geometryWidth=width; state.geometryHeight=height; state.geometryWritten=false; return S_OK;
    }
public:
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,bool geometry=false,
        std::string* diagnostic=nullptr) {
        if(diagnostic) diagnostic->clear();
        if(m) return E_UNEXPECTED;
        if(!device || !config.valid() || (config.targets()!=3 && config.targets()!=4)) return E_INVALIDARG;
        try {
            auto state=std::make_unique<State>(); state->device=device; state->config=config; state->withGeometry=geometry;
            HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&state->identity)); if(FAILED(hr)) return hr;
            hr=formatSupport(device,DXGI_FORMAT_R24G8_TYPELESS,D3D12_FORMAT_SUPPORT1_TEXTURE2D); if(FAILED(hr)) return hr;
            hr=formatSupport(device,DXGI_FORMAT_R24_UNORM_X8_TYPELESS,D3D12_FORMAT_SUPPORT1_SHADER_LOAD); if(FAILED(hr)) return hr;
            hr=formatSupport(device,DXGI_FORMAT_D24_UNORM_S8_UINT,D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL); if(FAILED(hr)) return hr;
            for(unsigned plane=0;plane<config.targets()+(geometry?1u:0u);++plane) {
                const auto format=plane==config.targets()?DXGI_FORMAT_R32G32B32A32_FLOAT:config.format(plane);
                hr=formatSupport(device,format,static_cast<D3D12_FORMAT_SUPPORT1>(
                    D3D12_FORMAT_SUPPORT1_SHADER_LOAD|D3D12_FORMAT_SUPPORT1_RENDER_TARGET)); if(FAILED(hr)) return hr;
            }
            D3D12_DESCRIPTOR_RANGE range={}; range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            range.NumDescriptors=config.emissive?6u:(geometry?5u:4u); range.BaseShaderRegister=0;
            D3D12_ROOT_PARAMETER parameters[2]={};
            parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[0].DescriptorTable={1,&range}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            parameters[1].Constants={0,0,2}; parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            const D3D12_ROOT_SIGNATURE_DESC layout={2,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
            Com<ID3DBlob> serialized,error,vertex,pixel;
            hr=D3D12SerializeRootSignature(&layout,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error); if(FAILED(hr)) return hr;
            hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&state->root)); if(FAILED(hr)) return hr;
            const std::string shader=(geometry?std::string("#define FIREDODO_ORIENTATION_GEOMETRY 1\n"):std::string())+
                (config.emissive?std::string("#define FIREDODO_ORIENTATION_EMISSIVE 1\n"):std::string())+
                nativeImpostorOrientationShader();
            const auto compile=[&](const char* entry,const char* profile,Com<ID3DBlob>& output) {
                error.Reset(); const HRESULT result=D3DCompile(shader.data(),shader.size(),"native-impostor-orientation",
                    nullptr,nullptr,entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&output,&error);
                if(FAILED(result) && diagnostic && error) diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),
                    error->GetBufferSize()); return result;
            };
            hr=compile("vs","vs_5_0",vertex); if(FAILED(hr)) return hr;
            hr=compile("ps","ps_5_0",pixel); if(FAILED(hr)) return hr;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={}; pipeline.pRootSignature=state->root.Get();
            pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
            pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1;
            pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
            pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; pipeline.RasterizerState.DepthClipEnable=TRUE;
            pipeline.BlendState.IndependentBlendEnable=TRUE; pipeline.NumRenderTargets=config.targets()+(geometry?1u:0u);
            for(unsigned plane=0;plane<pipeline.NumRenderTargets;++plane) {
                auto& blend=pipeline.BlendState.RenderTarget[plane]; blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
                blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO; blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
                pipeline.RTVFormats[plane]=plane==config.targets()?DXGI_FORMAT_R32G32B32A32_FLOAT:config.format(plane);
            }
            pipeline.DepthStencilState.DepthEnable=TRUE;
            pipeline.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
            pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            pipeline.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
            hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&state->pipeline)); if(FAILED(hr)) return hr;
            m=std::move(state); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    bool created() const { return m!=nullptr; }
    // Finished output planes are independent of the source SRV bank. Drop only
    // those retired input references so a later unmirrored resize cannot keep
    // an obsolete raw target bank alive alongside both current target banks.
    HRESULT retireInputs() {
        if(!m) return S_OK;
        const HRESULT hr=idle(*m); if(FAILED(hr)) return hr;
        for(auto& input:m->inputs) input.Reset();
        m->sources.Reset(); return S_OK;
    }
    bool inputsHeld() const {
        if(!m) return false;
        if(m->sources) return true;
        for(const auto& input:m->inputs) if(input) return true;
        return false;
    }
    // All supplied source planes must enter COPY_SOURCE. They return to that
    // state; every exposed destination also exits COPY_SOURCE. The fence/value
    // must be the same-list reservation owned by the raw source producer.
    HRESULT record(ID3D12GraphicsCommandList* list,const TerrainTargetSet& source,ID3D12Resource* geometry,
        unsigned width,unsigned height,ID3D12Fence* fence,UINT64 value) {
        if(!m) return E_UNEXPECTED;
        HRESULT hr=idle(*m); if(FAILED(hr)) return hr;
        m->output=false;
        if(!list || !fence || !value || value==std::numeric_limits<UINT64>::max() ||
           !width || !height || width>512 || height>512 || source.planes()!=m->config.targets()+1 ||
           source.depthFormat()!=DXGI_FORMAT_D24_UNORM_S8_UINT || bool(geometry)!=m->withGeometry) return E_INVALIDARG;
        hr=sameDevice(*m,list); if(FAILED(hr)) return hr;
        hr=sameDevice(*m,fence); if(FAILED(hr)) return hr;
        const auto completed=fence->GetCompletedValue();
        if(completed==std::numeric_limits<UINT64>::max()) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG;
        const auto colors=m->config.targets();
        for(unsigned plane=0;plane<=colors;++plane) {
            const bool depth=plane==colors;
            if(!texture(source.resource(plane),width,height,depth?DXGI_FORMAT_R24G8_TYPELESS:m->config.format(plane),
                depth?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return E_INVALIDARG;
            hr=sameDevice(*m,source.resource(plane)); if(FAILED(hr)) return hr;
            if(source.resource(plane)==m->targets.resource(plane)) return E_INVALIDARG;
        }
        if(geometry) {
            if(!texture(geometry,width,height,DXGI_FORMAT_R32G32B32A32_FLOAT,
                D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) || geometry==m->geometry.Get()) return E_INVALIDARG;
            hr=sameDevice(*m,geometry); if(FAILED(hr)) return hr;
        }
        try {
            const std::array<float,4> clear{};
            hr=m->targets.prepare(m->device.Get(),m->config,width,height,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear);
            if(FAILED(hr)) return hr;
            hr=geometryTarget(*m,width,height); if(FAILED(hr)) return hr;
            // A fresh heap per retired recording prevents an outstanding GPU
            // descriptor from being overwritten after a target generation.
            Com<ID3D12DescriptorHeap> descriptors;
            D3D12_DESCRIPTOR_HEAP_DESC layout={}; layout.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            layout.NumDescriptors=m->config.emissive?6u:(m->withGeometry?5u:4u); layout.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=m->device->CreateDescriptorHeap(&layout,IID_PPV_ARGS(&descriptors)); if(FAILED(hr)) return hr;
            const auto stride=m->device->GetDescriptorHandleIncrementSize(layout.Type);
            auto handle=descriptors->GetCPUDescriptorHandleForHeapStart();
            for(unsigned plane=0;plane<layout.NumDescriptors;++plane) {
                D3D12_SHADER_RESOURCE_VIEW_DESC view={};
                view.Format=plane==5?m->config.format(3):plane==4?DXGI_FORMAT_R32G32B32A32_FLOAT:plane==3?
                    DXGI_FORMAT_R24_UNORM_X8_TYPELESS:m->config.format(plane);
                view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
                view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
                auto* resource=plane==5?source.resource(3):plane==4?geometry:plane==3?source.depth():source.resource(plane);
                m->device->CreateShaderResourceView(resource,&view,handle); handle.ptr+=stride;
            }
            hr=m->targets.reserve(fence,value); if(FAILED(hr)) return hr;
            m->sources=std::move(descriptors); m->fence=fence; m->value=value;
            for(unsigned plane=0;plane<=colors;++plane) m->inputs[plane]=source.resource(plane);
            m->inputs[colors+1]=geometry;
            const bool fresh=m->writtenGeneration!=m->targets.generations();
            D3D12_CPU_DESCRIPTOR_HANDLE handles[5]={};
            for(unsigned plane=0;plane<=colors;++plane) {
                transition(list,m->inputs[plane].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                if(!fresh) transition(list,m->targets.resource(plane),D3D12_RESOURCE_STATE_COPY_SOURCE,
                    plane==colors?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
                if(plane<colors) handles[plane]=m->targets.rtv(plane);
            }
            if(geometry) {
                transition(list,geometry,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                if(m->geometryWritten) transition(list,m->geometry.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
                handles[colors]=m->geometryRtv->GetCPUDescriptorHandleForHeapStart();
            }
            const auto dsv=m->targets.dsv(); list->OMSetRenderTargets(colors+(m->withGeometry?1u:0u),handles,FALSE,&dsv);
            list->SetGraphicsRootSignature(m->root.Get()); list->SetPipelineState(m->pipeline.Get());
            ID3D12DescriptorHeap* heaps[]={m->sources.Get()}; list->SetDescriptorHeaps(1,heaps);
            list->SetGraphicsRootDescriptorTable(0,m->sources->GetGPUDescriptorHandleForHeapStart());
            const std::array<std::uint32_t,2> sourceSize{{width,height}}; list->SetGraphicsRoot32BitConstants(1,2,sourceSize.data(),0);
            const D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
            const D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0);
            for(unsigned plane=0;plane<=colors;++plane) {
                transition(list,m->inputs[plane].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(list,m->targets.resource(plane),plane==colors?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                    D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            }
            if(geometry) {
                transition(list,geometry,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(list,m->geometry.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                m->geometryWritten=true;
            }
            m->writtenGeneration=m->targets.generations(); m->output=true; return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    ID3D12Resource* output(unsigned plane) const { return m && m->output?m->targets.resource(plane):nullptr; }
    ID3D12Resource* depthOutput() const { return m && m->output?m->targets.depth():nullptr; }
    ID3D12Resource* geometryOutput() const { return m && m->output?m->geometry.Get():nullptr; }
    unsigned generations() const { return m?m->targets.generations():0; }
};
}
