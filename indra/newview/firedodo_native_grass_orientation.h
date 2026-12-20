// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_terrain_targets.h"

#include <array>
#include <climits>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>

namespace firedodo_native
{
inline bool grassNativeMirroredRaster(TexturedMeshMode mode)
{
    return mode==TexturedMeshMode::AlphaMask;
}
inline bool grassRasterFrontCounterClockwise(bool mirrored)
{
    return !mirrored;
}
inline std::array<float,16> grassRasterProjection(const std::array<float,16>& projection,bool mirrored)
{
    auto result=projection;
    if(mirrored) for(unsigned lane=0;lane<4;++lane) result[4+lane]=-result[4+lane];
    return result;
}
inline bool grassCanonicalSourceRow(unsigned height,unsigned row,unsigned& sourceRow)
{
    if(!height || height>4096 || row>=height) return false;
    sourceRow=height-1u-row; return true;
}
// Shader register3 is always depth; register4, when present, is emissive.
// TerrainTargetSet instead stores depth after all configured color planes.
inline unsigned grassOrientationSourcePlane(unsigned colors,unsigned shaderRegister)
{
    if((colors!=3 && colors!=4) || shaderRegister>colors) return (std::numeric_limits<unsigned>::max)();
    return shaderRegister==3?colors:shaderRegister==4?3:shaderRegister;
}

inline const char* nativeGrassOrientationShader()
{
    return R"(
cbuffer NormalizeExtent:register(b0) { uint2 sourceExtent; };
Texture2D<float4> sourceDiffuse:register(t0);
Texture2D<float4> sourceSpecular:register(t1);
Texture2D<float4> sourceNormal:register(t2);
Texture2D<float> sourceDepth:register(t3);
#ifdef FIREDODO_GRASS_ORIENTATION_EMISSIVE
Texture2D<float4> sourceEmissive:register(t4);
#endif
float4 vs(uint vertex:SV_VertexID):SV_Position {
    float2 positions[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    return float4(positions[vertex],.5,1);
}
struct OrientationOutput {
    float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float depth:SV_Depth;
#ifdef FIREDODO_GRASS_ORIENTATION_EMISSIVE
    float4 emissive:SV_Target3;
#endif
};
OrientationOutput ps(float4 position:SV_Position) {
    uint2 destination=(uint2)position.xy;
    int2 sourcePoint=int2(destination.x,sourceExtent.y-1u-destination.y);
    OrientationOutput output;
    output.diffuse=sourceDiffuse.Load(int3(sourcePoint,0));
    output.specular=sourceSpecular.Load(int3(sourcePoint,0));
    output.normal=sourceNormal.Load(int3(sourcePoint,0));
    output.depth=sourceDepth.Load(int3(sourcePoint,0));
#ifdef FIREDODO_GRASS_ORIENTATION_EMISSIVE
    output.emissive=sourceEmissive.Load(int3(sourcePoint,0));
#endif
    return output;
}
)";
}

// Alpha-mask rasterization uses GL's numerical window-Y direction privately.
// Restore every native MRT and D32 row on the producer's own command list,
// before readbacks, snapshots or lighting see the ordinary top-first contract.
class GrassRasterOrientation
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct State {
        Com<ID3D12Device> device;
        Com<IUnknown> identity;
        Com<ID3D12RootSignature> root;
        Com<ID3D12PipelineState> pipeline;
        Com<ID3D12DescriptorHeap> sources;
        std::array<Com<ID3D12Resource>,5> inputs;
        Com<ID3D12Fence> fence;
        TerrainPipelineConfig config;
        TerrainTargetSet targets;
        UINT64 value=0;
        std::uint64_t descriptorHeapBuilds=0,descriptorViewWrites=0;
        unsigned writtenGeneration=0;
        bool output=false;
    };
    std::unique_ptr<State> m;
    static HRESULT idle(const State& state) {
        if(!state.fence) return S_OK;
        const auto completed=state.fence->GetCompletedValue();
        if(completed==(std::numeric_limits<UINT64>::max)()) return DXGI_ERROR_DEVICE_REMOVED;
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
public:
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,std::string* diagnostic=nullptr) {
        if(diagnostic) diagnostic->clear();
        if(m) return E_UNEXPECTED;
        if(!device || !config.valid()) return E_INVALIDARG;
        try {
            auto state=std::make_unique<State>(); state->device=device; state->config=config;
            HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&state->identity)); if(FAILED(hr)) return hr;
            hr=formatSupport(device,DXGI_FORMAT_R32_TYPELESS,D3D12_FORMAT_SUPPORT1_TEXTURE2D); if(FAILED(hr)) return hr;
            hr=formatSupport(device,DXGI_FORMAT_R32_FLOAT,D3D12_FORMAT_SUPPORT1_SHADER_LOAD); if(FAILED(hr)) return hr;
            hr=formatSupport(device,DXGI_FORMAT_D32_FLOAT,D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL); if(FAILED(hr)) return hr;
            for(unsigned plane=0;plane<config.targets();++plane) {
                hr=formatSupport(device,config.format(plane),static_cast<D3D12_FORMAT_SUPPORT1>(
                    D3D12_FORMAT_SUPPORT1_SHADER_LOAD|D3D12_FORMAT_SUPPORT1_RENDER_TARGET)); if(FAILED(hr)) return hr;
            }
            D3D12_DESCRIPTOR_RANGE range={}; range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            range.NumDescriptors=config.targets()+1; range.BaseShaderRegister=0;
            D3D12_ROOT_PARAMETER parameters[2]={};
            parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[0].DescriptorTable={1,&range}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            parameters[1].Constants={0,0,2}; parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
            const D3D12_ROOT_SIGNATURE_DESC layout={2,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
            Com<ID3DBlob> serialized,error,vertex,pixel;
            hr=D3D12SerializeRootSignature(&layout,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error); if(FAILED(hr)) return hr;
            hr=createCachedRootSignature(device,0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                &state->root); if(FAILED(hr)) return hr;
            const D3D_SHADER_MACRO emissive[]={{"FIREDODO_GRASS_ORIENTATION_EMISSIVE","1"},{nullptr,nullptr}};
            const auto compile=[&](const char* entry,const char* profile,Com<ID3DBlob>& output) {
                error.Reset(); const auto* shader=nativeGrassOrientationShader();
                const HRESULT result=D3DCompile(shader,std::strlen(shader),"native-grass-orientation",
                    config.emissive?emissive:nullptr,nullptr,entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&output,&error);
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
            pipeline.BlendState.IndependentBlendEnable=TRUE; pipeline.NumRenderTargets=config.targets();
            for(unsigned plane=0;plane<config.targets();++plane) {
                auto& blend=pipeline.BlendState.RenderTarget[plane]; blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
                blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO; blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; pipeline.RTVFormats[plane]=config.format(plane);
            }
            pipeline.DepthStencilState.DepthEnable=TRUE;
            pipeline.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
            pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            pipeline.DSVFormat=DXGI_FORMAT_D32_FLOAT;
            hr=createCachedGraphicsPipelineState(device,pipeline,&state->pipeline); if(FAILED(hr)) return hr;
            m=std::move(state); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    // Raw resource references may be dropped only after the exact producer
    // recording retires, including a later target resize. The cached heap
    // owns descriptor storage only; all its views are refreshed before reuse.
    HRESULT retireInputs() {
        if(!m) return S_OK;
        const HRESULT hr=idle(*m); if(FAILED(hr)) return hr;
        for(auto& input:m->inputs) input.Reset();
        return S_OK;
    }
    bool inputsHeld() const {
        if(!m) return false;
        for(const auto& input:m->inputs) if(input) return true;
        return false;
    }
    // Raw inputs enter and return COPY_SOURCE. Canonical destinations leave
    // COPY_SOURCE under the same authoritative list reservation as the source.
    HRESULT record(ID3D12GraphicsCommandList* list,const TerrainTargetSet& source,
        unsigned width,unsigned height,ID3D12Fence* fence,UINT64 value) {
        if(!m) return E_UNEXPECTED;
        HRESULT hr=idle(*m); if(FAILED(hr)) return hr;
        m->output=false;
        const unsigned colors=m->config.targets(),planes=colors+1;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !fence || !value ||
           value==(std::numeric_limits<UINT64>::max)() || !width || !height || width>4096 || height>4096 ||
           source.planes()!=planes || source.depthFormat()!=DXGI_FORMAT_D32_FLOAT) return E_INVALIDARG;
        hr=sameDevice(*m,list); if(FAILED(hr)) return hr;
        hr=sameDevice(*m,fence); if(FAILED(hr)) return hr;
        const auto completed=fence->GetCompletedValue();
        if(completed==(std::numeric_limits<UINT64>::max)()) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG;
        for(unsigned plane=0;plane<planes;++plane) {
            const bool depth=plane==colors;
            if(!texture(source.resource(plane),width,height,depth?DXGI_FORMAT_R32_TYPELESS:m->config.format(plane),
                depth?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return E_INVALIDARG;
            hr=sameDevice(*m,source.resource(plane)); if(FAILED(hr)) return hr;
            for(unsigned target=0;target<m->targets.planes();++target)
                if(source.resource(plane)==m->targets.resource(target)) return E_INVALIDARG;
        }
        try {
            const std::array<float,4> clear{};
            hr=m->targets.prepare(m->device.Get(),m->config,width,height,DXGI_FORMAT_D32_FLOAT,&clear); if(FAILED(hr)) return hr;
            Com<ID3D12DescriptorHeap> descriptors=m->sources;
            D3D12_DESCRIPTOR_HEAP_DESC layout={}; layout.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            layout.NumDescriptors=planes; layout.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            if(!descriptors) {
                hr=m->device->CreateDescriptorHeap(&layout,IID_PPV_ARGS(&descriptors)); if(FAILED(hr)) return hr;
                ++m->descriptorHeapBuilds;
            }
            hr=m->targets.reserve(fence,value); if(FAILED(hr)) return hr;
            m->sources=std::move(descriptors); m->fence=fence; m->value=value;
            for(unsigned plane=0;plane<planes;++plane) m->inputs[plane]=source.resource(plane);
            // idle() above proves no prior recording can still read this
            // heap. Refresh every SRV even when the source size is unchanged;
            // resource addresses are never used as a cache or lifetime proof.
            const auto stride=m->device->GetDescriptorHandleIncrementSize(layout.Type);
            auto handle=m->sources->GetCPUDescriptorHandleForHeapStart();
            for(unsigned shaderRegister=0;shaderRegister<planes;++shaderRegister) {
                const auto plane=grassOrientationSourcePlane(colors,shaderRegister);
                D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=plane==colors?DXGI_FORMAT_R32_FLOAT:m->config.format(plane);
                view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
                view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
                m->device->CreateShaderResourceView(m->inputs[plane].Get(),&view,handle);
                ++m->descriptorViewWrites; handle.ptr+=stride;
            }
            const bool fresh=m->writtenGeneration!=m->targets.generations();
            D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
            for(unsigned plane=0;plane<planes;++plane) {
                transition(list,m->inputs[plane].Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                if(!fresh) transition(list,m->targets.resource(plane),D3D12_RESOURCE_STATE_COPY_SOURCE,
                    plane==colors?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
                if(plane<colors) handles[plane]=m->targets.rtv(plane);
            }
            const auto dsv=m->targets.dsv(); list->OMSetRenderTargets(colors,handles,FALSE,&dsv);
            list->SetGraphicsRootSignature(m->root.Get()); list->SetPipelineState(m->pipeline.Get());
            ID3D12DescriptorHeap* heaps[]={m->sources.Get()}; list->SetDescriptorHeaps(1,heaps);
            list->SetGraphicsRootDescriptorTable(0,m->sources->GetGPUDescriptorHandleForHeapStart());
            const std::array<std::uint32_t,2> extent{{width,height}}; list->SetGraphicsRoot32BitConstants(1,2,extent.data(),0);
            const D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
            const D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0);
            for(unsigned plane=0;plane<planes;++plane) {
                transition(list,m->inputs[plane].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(list,m->targets.resource(plane),plane==colors?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                    D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            }
            m->writtenGeneration=m->targets.generations(); m->output=true; return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    ID3D12Resource* output(unsigned plane) const {
        return m && m->output && plane<m->config.targets()?m->targets.resource(plane):nullptr;
    }
    ID3D12Resource* depthOutput() const { return m && m->output?m->targets.depth():nullptr; }
    bool created() const { return m!=nullptr; }
    unsigned generations() const { return m?m->targets.generations():0; }
    std::uint64_t descriptorHeapBuilds() const { return m?m->descriptorHeapBuilds:0; }
    std::uint64_t descriptorViewWrites() const { return m?m->descriptorViewWrites:0; }
};
}
