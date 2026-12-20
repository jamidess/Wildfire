// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <utility>
#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_avatar_resources.h"
#include "firedodo_native_avatar_pipeline.h"
#include "firedodo_native_impostor_orientation.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_terrain_snapshot.h"
#include <memory>

namespace firedodo_native
{
inline bool sameAvatarContent(const AvatarSnapshot& a,const AvatarSnapshot& b)
{
    if(!a.ready() || !b.ready() || a.identity().resource!=b.identity().resource ||
        a.vertices().size()!=b.vertices().size() || a.indices()!=b.indices() ||
        a.draws().size()!=b.draws().size() || a.textures().size()!=b.textures().size() ||
        a.samplerTextureIndices()!=b.samplerTextureIndices()) return false;
    if(std::memcmp(a.vertices().data(),b.vertices().data(),a.vertices().size()*sizeof(AvatarVertex))) return false;
    for(std::size_t at=0;at<a.draws().size();++at) {
        const auto& x=a.draws()[at]; const auto& y=b.draws()[at];
        if(x.resource!=y.resource || x.revision!=y.revision || x.firstVertex!=y.firstVertex ||
            x.vertexCount!=y.vertexCount || x.firstIndex!=y.firstIndex || x.indexCount!=y.indexCount ||
            x.textureIndex!=y.textureIndex || x.samplerIndex!=y.samplerIndex || x.body!=y.body ||
            !sameAvatarDrawState(a.states()[at],b.states()[at])) return false;
    }
    for(std::size_t at=0;at<a.textures().size();++at)
        if(!sameAvatarTexture(a.textures()[at],b.textures()[at])) return false;
    return true;
}

// One-in-flight offscreen native system-avatar producer. Main-view inputs stay
// opaque; explicitly scoped impostor draws retain source-format MRT blending. Inputs
// and the effective raw45 palettes/cloth constants are owned independently of
// GL. Outputs enter COPY_SOURCE for the existing typed native scene transfer.
class AvatarRenderer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct State {
        Com<ID3D12Device> device;
        TerrainPipelineConfig config;
        DXGI_FORMAT depthFormat=DXGI_FORMAT_D32_FLOAT;
        ImpostorSourceSamplingPolicy samplingRequest=ImpostorSourceSamplingPolicy::Auto;
        AvatarGraphicsPipeline pipeline;
        CloudCommandContext commands;
        AvatarResourceSet resources;
        TerrainTargetSet targets;
        ImpostorSourceOrientation orientation;
        AvatarSnapshot source;
        Com<ID3D12Resource> constants;
        unsigned resourceBuilds=0;
        std::size_t body=0,rigid=0,cloth=0;
        float sourceRasterViewport=0;
        ImpostorAvatarRasterSelection sourceRasterSelection;
        bool poisoned=false,output=false,recorded=false,orientationNormalized=false;
    };
    std::unique_ptr<State> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        list->ResourceBarrier(1,&barrier);
    }
    static bool validScope(const TerrainPipelineConfig& config,const AvatarSnapshot& source,DXGI_FORMAT depthFormat) {
        for(const auto& state:source.states()) if(state.scope==AvatarDrawScope::ImpostorGeneration) {
            // Blended cache draws require the actual source target precision at
            // every draw, never a float main-view intermediate rounded later.
            if(depthFormat!=DXGI_FORMAT_D24_UNORM_S8_UINT || config.layout!=CloudTargetLayout::ViewerHDR || config.emissive ||
               config.format(0)!=DXGI_FORMAT_R8G8B8A8_UNORM || config.format(1)!=DXGI_FORMAT_R8G8B8A8_UNORM ||
               config.format(2)!=DXGI_FORMAT_R16G16B16A16_UNORM) return false;
        }
        return true;
    }
    static HRESULT uploadConstants(ID3D12Device* device,const std::vector<std::uint8_t>& bytes,
        Com<ID3D12Resource>& output) {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes.size(); desc.Height=1; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE empty={0,0};
        hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,bytes.data(),bytes.size()); const D3D12_RANGE written={0,bytes.size()};
        output->Unmap(0,&written); return S_OK;
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        const TerrainPipelineConfig& config,const AvatarSnapshot& initial,std::string* diagnostic=nullptr,
        DXGI_FORMAT depthFormat=DXGI_FORMAT_D32_FLOAT,
        ImpostorSourceSamplingPolicy samplingPolicy=ImpostorSourceSamplingPolicy::Auto)
    {
        if(diagnostic) diagnostic->clear();
        if(m) return E_UNEXPECTED;
        if(!device || !queue || !config.valid() || !AvatarGraphicsPipeline::validStates(initial) ||
           !validImpostorSourceSamplingPolicy(samplingPolicy) ||
           (depthFormat!=DXGI_FORMAT_D32_FLOAT && depthFormat!=DXGI_FORMAT_D24_UNORM_S8_UINT) ||
           !validScope(config,initial,depthFormat)) return E_INVALIDARG;
        try {
            auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
            candidate->depthFormat=depthFormat; candidate->samplingRequest=samplingPolicy;
            HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
            // No view exists yet: retain a canonical PS until record admits the
            // complete source geometry and its actual per-view source extent.
            hr=candidate->pipeline.create(device,config,initial,diagnostic,depthFormat,
                samplingPolicy); if(FAILED(hr)) return hr;
            hr=candidate->resources.create(device,initial); if(FAILED(hr)) return hr;
            candidate->source=initial; candidate->resourceBuilds=1; m=std::move(candidate); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    HRESULT record(const AvatarSnapshot& source,const AvatarFrameView& view)
    {
        if(!m || m->poisoned || m->recorded) return E_UNEXPECTED;
        // All source/matrix/deformation and state-budget admission is before
        // the first allocation or command of this producer generation.
        if(!source.ready() || !view.valid(source.draws().size()) ||
            !AvatarGraphicsPipeline::validStates(source) || !validScope(m->config,source,m->depthFormat)) return E_INVALIDARG;
        std::size_t body=0,cloth=0;
        for(std::size_t at=0;at<source.draws().size();++at) {
            const auto& draw=source.draws()[at]; const auto& pose=view.matrices[at];
            if(draw.body!=pose.body) return E_INVALIDARG;
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validAvatarTransformedVertex(source.vertices()[vertex],pose)) return E_INVALIDARG;
            body+=draw.body; cloth+=pose.cloth;
        }
        // Eligibility is evaluated once for the complete source packet.
        // XY-clipped sources can retain late depth conversion without moving
        // their original X/Y/W. Missing metadata and unsafe W/Z keep baseline.
        const auto sourceRasterSelection=m->depthFormat==DXGI_FORMAT_D24_UNORM_S8_UINT?
            selectImpostorAvatarSourceRaster(source,view):ImpostorAvatarRasterSelection{};
        const bool mirroredSource=sourceRasterSelection.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored;
        const float sourceRasterViewport=static_cast<float>(sourceRasterSelection.viewport);
        const bool sourceRaster=m->depthFormat==DXGI_FORMAT_D24_UNORM_S8_UINT &&
            std::all_of(source.states().begin(),source.states().end(),[](const AvatarDrawState& state) {
                return state.scope==AvatarDrawScope::ImpostorGeneration;
            });
        const auto effectiveSampling=selectImpostorSourceSamplingPolicy(m->samplingRequest,
            sourceRaster,sourceRasterViewport);
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        hr=m->orientation.retireInputs(); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false;
        try {
            // A completed prior fence allows resources/constants to change;
            // no caller pose/palette pointer is retained by these CBVs.
            std::vector<std::uint8_t> bytes(source.draws().size()*AvatarGraphicsPipeline::constantStride,0);
            for(std::size_t at=0;at<source.draws().size();++at) {
                const auto& pose=view.matrices[at]; const auto& state=source.states()[at];
                std::array<float,AvatarGraphicsPipeline::constantWords> data{};
                std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),data.begin());
                std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),data.begin()+16);
                std::copy_n(pose.textureMatrix.begin(),8,data.begin()+28);
                data[36]=pose.body?1.f:0.f; data[37]=pose.cloth?1.f:0.f; data[38]=state.minimumAlpha;
                std::copy(pose.wind.begin(),pose.wind.end(),data.begin()+40);
                std::copy(pose.sine.begin(),pose.sine.end(),data.begin()+44);
                std::copy(pose.gravity.begin(),pose.gravity.end(),data.begin()+48);
                std::array<std::uint32_t,4> swizzle{};
                for(unsigned lane=0;lane<4;++lane) {
                    const auto value=state.textureSwizzle[lane];
                    swizzle[lane]=value==0?4:value==1?5:value-6403;
                }
                std::memcpy(data.data()+52,swizzle.data(),sizeof(swizzle));
                for(unsigned row=0;row<45;++row) std::copy(pose.palette[row].begin(),pose.palette[row].end(),data.begin()+56+row*4);
                applyImpostorAvatarRasterConstants(pose,sourceRasterSelection,data);
                std::memcpy(bytes.data()+at*AvatarGraphicsPipeline::constantStride,data.data(),sizeof(data));
            }
            Com<ID3D12Resource> constants;
            hr=uploadConstants(m->device.Get(),bytes,constants); if(FAILED(hr)) return hr;
            if(!m->pipeline.contains(source,effectiveSampling,mirroredSource)) {
                AvatarGraphicsPipeline pipeline;
                hr=pipeline.create(m->device.Get(),m->config,source,nullptr,m->depthFormat,
                    effectiveSampling,sourceRasterViewport,mirroredSource); if(FAILED(hr)) return hr;
                m->pipeline=std::move(pipeline);
            }
            if(!sameAvatarContent(source,m->source)) {
                AvatarResourceSet resources; hr=resources.create(m->device.Get(),source); if(FAILED(hr)) return hr;
                AvatarSnapshot owned=source;
                m->resources=std::move(resources); m->source=std::move(owned); ++m->resourceBuilds;
            }
            m->constants=std::move(constants);
            if(mirroredSource && !m->orientation.created()) {
                hr=m->orientation.create(m->device.Get(),m->config); if(FAILED(hr)) return hr;
            }
            const auto prior=m->targets.generations();
            hr=m->targets.prepare(m->device.Get(),m->config,view.width,view.height,m->depthFormat,
                &view.clear); if(FAILED(hr)) return hr;
            const bool fresh=prior!=m->targets.generations();
            hr=m->commands.begin(m->pipeline.pipeline(source.states()[0])); if(FAILED(hr)) return hr;
            m->poisoned=true; auto* list=m->commands.list();
            hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
            const unsigned count=m->config.targets(); D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
            for(unsigned at=0;at<m->targets.planes();++at) {
                const bool depth=at==count;
                if(!fresh) transition(list,m->targets.resource(at),D3D12_RESOURCE_STATE_COPY_SOURCE,
                    depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
                if(!depth) {
                    handles[at]=m->targets.rtv(at); list->ClearRenderTargetView(handles[at],view.clear.data(),0,nullptr);
                }
            }
            const auto dsv=m->targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
            list->OMSetRenderTargets(count,handles,FALSE,&dsv);
            list->SetGraphicsRootSignature(m->pipeline.root());
            if(!m->resources.recordUploads(list)) return E_UNEXPECTED;
            ID3D12DescriptorHeap* heaps[]={m->resources.srvHeap(),m->resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
            const D3D12_VIEWPORT viewport={0,0,static_cast<float>(view.width),static_cast<float>(view.height),0,1};
            const D3D12_RECT scissor={0,0,static_cast<LONG>(view.width),static_cast<LONG>(view.height)};
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
            for(std::size_t at=0;at<source.draws().size();++at) {
                const auto& draw=source.draws()[at]; list->SetPipelineState(m->pipeline.pipeline(source.states()[at]));
                const auto blend=avatarNativeBlendConstant(source.states()[at]); list->OMSetBlendFactor(blend.data());
                list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,
                    m->constants->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
                list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,m->resources.srv(draw.textureIndex));
                list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,m->resources.sampler(draw.samplerIndex));
                list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            }
            for(unsigned at=0;at<m->targets.planes();++at)
                transition(list,m->targets.resource(at),at==count?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                    D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            if(mirroredSource) {
                hr=m->orientation.record(list,m->targets,nullptr,view.width,view.height,
                    m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
            }
            m->body=body; m->rigid=source.draws().size()-body; m->cloth=cloth;
            m->sourceRasterViewport=sourceRasterViewport;
            m->sourceRasterSelection=sourceRasterSelection;
            m->orientationNormalized=mirroredSource;
            m->poisoned=false; m->output=true; m->recorded=true; return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    ID3D12GraphicsCommandList* readbackCommands() const {
        return m && !m->poisoned && m->recorded?m->commands.list():nullptr;
    }
    ID3D12Resource* output(unsigned index) const {
        return m && !m->poisoned && m->output?(m->orientationNormalized?
            m->orientation.output(index):m->targets.resource(index)):nullptr;
    }
    ID3D12Resource* depthOutput() const { return m && !m->poisoned && m->output?(m->orientationNormalized?
        m->orientation.depthOutput():m->targets.depth()):nullptr; }
    ID3D12Fence* completionFence() const { return m?m->commands.fence():nullptr; }
    UINT64 recordingValue() const { return m && !m->poisoned?m->commands.recordingValue():0; }
    UINT64 completionValue() const { return m && !m->poisoned?m->commands.submitted():0; }
    DXGI_FORMAT depthFormat() const { return m?m->depthFormat:DXGI_FORMAT_UNKNOWN; }
    float sourceRasterViewport() const { return m && m->output?m->sourceRasterViewport:0.f; }
    ImpostorAvatarRasterMode sourceRasterMode() const { return m && m->output?
        m->sourceRasterSelection.mode:ImpostorAvatarRasterMode::Disabled; }
    bool orientationNormalized() const { return m && m->output && !m->poisoned && m->orientationNormalized; }
    bool orientationInputsHeld() const { return m && m->orientation.inputsHeld(); }
    ImpostorSourceSamplingPolicy samplingPolicy() const {
        return m?m->pipeline.samplingPolicy():ImpostorSourceSamplingPolicy::CanonicalReference;
    }
    ImpostorSourceSamplingPolicy requestedSamplingPolicy() const {
        return m?m->samplingRequest:ImpostorSourceSamplingPolicy::Auto;
    }
    const std::string& pixelShaderSource() const {
        static const std::string empty; return m?m->pipeline.pixelShaderSource():empty;
    }
    ID3DBlob* pixelShaderBytecode() const { return m?m->pipeline.pixelShaderBytecode():nullptr; }
    HRESULT snapshot(TerrainOutputSnapshot& output) {
        if(!m || m->poisoned || !m->output || !m->recorded) return E_UNEXPECTED;
        // TerrainOutputSnapshot is the established D32 main-view contract.
        // A source-depth24 impostor atlas is consumed only through its typed
        // native atlas lease, never reinterpreted as that D32 scene source.
        if(m->depthFormat!=DXGI_FORMAT_D32_FLOAT) return E_INVALIDARG;
        std::array<ID3D12Resource*,5> sources{};
        for(unsigned at=0;at<m->targets.planes();++at) sources[at]=m->targets.resource(at);
        HRESULT hr=output.create(m->device.Get(),m->config,sources.data(),m->targets.planes());
        if(FAILED(hr)) return hr;
        return output.record(m->commands.list(),sources.data(),m->targets.planes());
    }
    unsigned resourceBuilds() const { return m?m->resourceBuilds:0; }
    unsigned targetGenerations() const { return m?m->targets.generations():0; }
    bool stagingHeld() const { return m && m->resources.stagingHeld(); }
    std::size_t bodyCount() const { return m && m->output?m->body:0; }
    std::size_t rigidCount() const { return m && m->output?m->rigid:0; }
    std::size_t clothCount() const { return m && m->output?m->cloth:0; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    HRESULT submit() {
        if(!m || m->poisoned || !m->recorded) return E_UNEXPECTED;
        m->recorded=false; const HRESULT hr=m->commands.submit();
        if(FAILED(hr)) { m->poisoned=true; m->output=false; } return hr;
    }
    HRESULT ready() {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.ready();
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        const HRESULT retired=m->orientation.retireInputs(); if(FAILED(retired)) return retired;
        m->resources.retireUploads(); return S_OK;
    }
    HRESULT wait(DWORD timeout=5000) {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.wait(timeout);
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        return ready();
    }
};
}
