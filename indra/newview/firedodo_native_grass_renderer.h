// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_frontend_state.h"
#include "firedodo_native_index_range.h"
#include "firedodo_native_grass_resources.h"
#include "firedodo_native_grass_pipeline.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_terrain_snapshot.h"

#include <cstring>
#include <memory>

namespace firedodo_native
{
inline bool sameGrassContent(const GrassSnapshot& a,const GrassSnapshot& b)
{
    if(!a.ready() || !b.ready() || a.identity().resource!=b.identity().resource ||
       a.vertices().size()!=b.vertices().size() || a.indices()!=b.indices() ||
       a.draws().size()!=b.draws().size() || a.textures().size()!=b.textures().size()) return false;
    if(!a.vertices().empty() && std::memcmp(a.vertices().data(),b.vertices().data(),
        a.vertices().size()*sizeof(GrassVertex))) return false;
    for(std::size_t index=0;index<a.draws().size();++index)
    {
        const auto& x=a.draws()[index]; const auto& y=b.draws()[index];
        if(x.resource!=y.resource || x.revision!=y.revision || x.firstVertex!=y.firstVertex ||
           x.vertexCount!=y.vertexCount || x.firstIndex!=y.firstIndex ||
           x.indexCount!=y.indexCount || x.textureIndex!=y.textureIndex ||
           x.model!=y.model || x.textureMatrix!=y.textureMatrix ||
           x.alphaCutoff!=y.alphaCutoff || x.skinned!=y.skinned) return false;
    }
    for(std::size_t index=0;index<a.textures().size();++index)
        if(a.textures()[index].resource!=b.textures()[index].resource ||
           a.textures()[index].revision!=b.textures()[index].revision ||
           skyTextureContentRevision(a.textures()[index])!=
               skyTextureContentRevision(b.textures()[index])) return false;
    return true;
}

// One-in-flight, offscreen classic-grass renderer. It consumes only the owned
// capture packet and leaves every output in COPY_SOURCE for independent
// readback; it does not touch the viewer's OpenGL resources or presentation.
class GrassRenderer
{
    struct State
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        TerrainPipelineConfig config;
        TexturedMeshMode mode=TexturedMeshMode::GrassMask;
        GrassGraphicsPipeline pipeline;
        CloudCommandContext commands;
        GrassResourceSet resources;
        TerrainTargetSet targets;
        GrassRasterOrientation orientation;
        GrassSnapshot source;
        Microsoft::WRL::ComPtr<ID3D12Resource> skinPalette;
        std::vector<UINT64> skinOffsets;
        unsigned resourceBuilds=0;
        bool finalizedRecordAttempted=false;
        bool mirroredRaster=false,poisoned=false,output=false,recorded=false;
    };
    std::unique_ptr<State> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
        list->ResourceBarrier(1,&barrier);
    }
public:
    ~GrassRenderer()
    {
        // Never free command/descriptor owners after unproven GPU execution.
        if(m && (m->poisoned || m->commands.poisoned() ||
            (!m->recorded && m->commands.submitted() && m->commands.ready()!=S_OK)))
            (void)m.release();
    }
    NativeCopyTextureCache* copyCache() const noexcept { return m?m->resources.copyCache():nullptr; }
    GrassGeometryCopyPacket* copyGeometry() const noexcept { return m?m->resources.copyGeometry():nullptr; }
    bool usesCopyGeometry() const noexcept { return m && m->resources.usesCopyGeometry(); }
    bool usesFinalizedTextures() const noexcept { return m && m->resources.usesFinalizedTextures(); }
    std::uint64_t finalizedReservation() const noexcept { return m?m->resources.finalizedReservation():0; }
    HRESULT finalizedTextureView(std::size_t index,NativeCachedTextureLease& output) const noexcept
    {
        output={}; return m?m->resources.finalizedTextureView(index,output):E_UNEXPECTED;
    }
    HRESULT finalizedDrawSampler(std::size_t index,D3D12_SAMPLER_DESC& output) const noexcept
    {
        output={}; return m?m->resources.finalizedDrawSampler(index,output):E_UNEXPECTED;
    }
    NativeFinalizedSamplingPolicy finalizedSamplingPolicy() const noexcept
    { return m?m->resources.finalizedSamplingPolicy():NativeFinalizedSamplingPolicy::PreserveCaptured; }
    HRESULT geometryView(NativeGeometryCopyView& output) const noexcept
    {
        output={}; return m?m->resources.geometryView(output):E_UNEXPECTED;
    }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        const TerrainPipelineConfig& config,const GrassSnapshot& initial,
        std::string* diagnostics=nullptr,TexturedMeshMode mode=TexturedMeshMode::GrassMask,
        NativeCopyTextureCache* copyCache=nullptr,GrassGeometryCopyPacket* copyGeometry=nullptr,
        NativeCopyTextureBindings* preparedTextures=nullptr,
        NativeFinalizedTextureBindings* preparedFinalized=nullptr)
    {
        if(m) return E_UNEXPECTED;
        if(copyCache && !copyCache->matchesConsumerQueue(queue)) return E_INVALIDARG;
        if(!device || !queue || !config.valid() || !initial.ready() || !validTexturedMeshMode(mode)) return E_INVALIDARG;
        if(preparedTextures && (!copyCache || preparedTextures->cache()!=copyCache ||
            !preparedTextures->preparedFor(initial.textures()))) return E_INVALIDARG;
        if(preparedFinalized && (copyCache || preparedTextures ||
            !preparedFinalized->matchesConsumerQueue(queue) || !preparedFinalized->matchesDevice(device) ||
            initial.identity().epoch!=preparedFinalized->epoch() ||
            !preparedFinalized->preparedFor(initial.textures()))) return E_INVALIDARG;
        if(preparedFinalized)
        {
            const HRESULT valid=preparedFinalized->validForUse();
            if(valid!=S_OK) return valid;
        }
        if(copyGeometry)
        {
            if(!copyGeometry->matches(initial) || !copyGeometry->matchesConsumerQueue(queue)) return E_INVALIDARG;
            // Keep the renderer uncreated on Pending. The caller retains and
            // retries this same immutable packet; no fallback geometry is used.
            const HRESULT geometry=copyGeometry->poll();
            if(geometry!=S_OK) return geometry;
        }
        auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
        candidate->mode=mode;
        candidate->mirroredRaster=grassNativeMirroredRaster(mode);
        HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
        hr=candidate->pipeline.create(device,config,diagnostics,mode,candidate->mirroredRaster); if(FAILED(hr)) return hr;
        if(candidate->mirroredRaster) {
            hr=candidate->orientation.create(device,config,diagnostics); if(FAILED(hr)) return hr;
        }
        // Finish the last potentially allocating source copy before adopting
        // the coordinator's exact early texture leases.
        candidate->source=initial;
        hr=candidate->resources.create(device,initial,0,copyCache,copyGeometry,preparedTextures,preparedFinalized); if(hr!=S_OK) return hr;
        candidate->resourceBuilds=1; m=std::move(candidate); return S_OK;
    }
    HRESULT record(const GrassSnapshot& source,const GrassFrameView& view)
    {
        if(!m || m->poisoned) return E_UNEXPECTED;
        if(m->resources.usesFinalizedTextures())
        {
            // This branch borrows one actual caller reservation, not a reusable
            // resource owner. Consume even a rejected first attempt before any
            // allocation, command mutation or legacy source-rebuild fallback.
            if(m->finalizedRecordAttempted) return E_UNEXPECTED;
            m->finalizedRecordAttempted=true;
            const auto& expected=m->source.identity(); const auto& actual=source.identity();
            if(actual.frame!=expected.frame || actual.epoch!=expected.epoch ||
                actual.resource!=expected.resource || actual.revision!=expected.revision ||
                !sameGrassContent(source,m->source)) return E_INVALIDARG;
            const HRESULT valid=m->resources.finalizedValidForUse();
            if(valid!=S_OK) return valid;
        }
        if(auto* geometry=m->resources.copyGeometry(); geometry && !geometry->matches(source)) return E_INVALIDARG;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        hr=m->orientation.retireInputs(); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false;
        if(!source.ready() || !view.valid(source.draws().size())) return E_INVALIDARG;
        std::vector<std::array<float,12>> joints{{{1,0,0,0, 0,1,0,0, 0,0,1,0}}};
        std::vector<UINT64> offsets(source.draws().size(),0);
        for(std::size_t index=0;index<source.draws().size();++index)
        {
            const auto& palette=view.matrices[index].skin.joints;
            if(source.draws()[index].skinned!=!palette.empty()) return E_INVALIDARG;
            if(palette.empty()) continue;
            if(m->mode==TexturedMeshMode::GrassMask) return E_INVALIDARG;
            const auto& draw=source.draws()[index];
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validSkinWeights(source.vertices()[vertex].weights,palette.size())) return E_INVALIDARG;
            offsets[index]=joints.size()*sizeof(joints[0]);
            joints.insert(joints.end(),palette.begin(),palette.end());
        }
        // ready() above proves the prior frame retired. Keep this upload alive
        // until this frame's fence retires, independently of geometry caching.
        D3D12_HEAP_PROPERTIES skinHeap={}; skinHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC skinDesc={}; skinDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        skinDesc.Width=joints.size()*sizeof(joints[0]); skinDesc.Height=1;
        skinDesc.DepthOrArraySize=skinDesc.MipLevels=1; skinDesc.SampleDesc.Count=1;
        skinDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> skinUpload=m->skinPalette;
        if(!skinUpload || skinUpload->GetDesc().Width<skinDesc.Width)
        {
            skinUpload.Reset();
            hr=m->device->CreateCommittedResource(&skinHeap,D3D12_HEAP_FLAG_NONE,&skinDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&skinUpload));
            if(FAILED(hr)) return hr;
        }
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        hr=skinUpload->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,joints.data(),static_cast<std::size_t>(skinDesc.Width));
        const D3D12_RANGE written={0,static_cast<SIZE_T>(skinDesc.Width)};
        skinUpload->Unmap(0,&written);
        m->skinPalette=std::move(skinUpload); m->skinOffsets=std::move(offsets);
        if(!sameGrassContent(source,m->source))
        {
            if(m->resources.usesFinalizedTextures()) return E_INVALIDARG;
            GrassResourceSet candidate; hr=candidate.create(m->device.Get(),source,0,
                m->resources.copyCache(),m->resources.copyGeometry());
            if(hr!=S_OK) return hr;
            m->resources=std::move(candidate); m->source=source; ++m->resourceBuilds;
        }
        const auto prior=m->targets.generations();
        hr=m->targets.prepare(m->device.Get(),m->config,view.width,view.height); if(FAILED(hr)) return hr;
        const bool fresh=prior!=m->targets.generations();
        hr=m->resources.acquireCopyTextures(); if(hr!=S_OK) return hr;
        struct UnsubmittedCopyReads
        {
            GrassResourceSet& resources;
            bool retained=false;
            ~UnsubmittedCopyReads() { if(!retained) (void)resources.cancelCopyTextures(); }
        } copyReads{m->resources};
        hr=m->commands.begin(m->pipeline.pipeline()); if(FAILED(hr)) return hr;
        m->poisoned=true; auto* list=m->commands.list();
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        const unsigned count=m->config.targets(); D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
        for(unsigned index=0;index<m->targets.planes();++index)
        {
            const bool depth=index==count;
            if(!fresh) transition(list,m->targets.resource(index),D3D12_RESOURCE_STATE_COPY_SOURCE,
                depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
            if(!depth)
            {
                handles[index]=m->targets.rtv(index);
                list->ClearRenderTargetView(handles[index],view.clear.data(),0,nullptr);
            }
        }
        const auto dsv=m->targets.dsv();
        list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(count,handles,FALSE,&dsv);
        list->SetGraphicsRootSignature(m->pipeline.root());
        m->resources.beginCopyReads(list);
        if(!m->resources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={m->resources.srvHeap(),m->resources.samplerHeap()};
        list->SetDescriptorHeaps(2,heaps);
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(view.width),static_cast<float>(view.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(view.width),static_cast<LONG>(view.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        for(std::size_t index=0;index<m->resources.draws().size();++index)
        {
            std::array<float,GrassGraphicsPipeline::constantWords> constants{};
            // Only the private raster's window-Y direction changes. Object,
            // skin, normal, UV and material data keep their captured values.
            const auto rasterProjection=grassRasterProjection(view.matrices[index].modelViewProjection,m->mirroredRaster);
            std::copy(rasterProjection.begin(),rasterProjection.end(),constants.begin());
            std::copy(view.matrices[index].modelView.begin(),view.matrices[index].modelView.end(),
                constants.begin()+16);
            std::copy(view.matrices[index].normalTransform.begin(),
                view.matrices[index].normalTransform.end(),constants.begin()+32);
            const auto& draw=source.draws()[index];
            std::copy_n(draw.textureMatrix.begin(),4,constants.begin()+44);
            std::copy_n(draw.textureMatrix.begin()+4,4,constants.begin()+48);
            constants[52]=draw.alphaCutoff;
            constants[53]=view.matrices[index].skin.joints.empty()?0.f:1.f;
            constants[54]=static_cast<float>(view.matrices[index].skin.joints.size());
            list->SetGraphicsRoot32BitConstants(GrassGraphicsPipeline::constantRoot,
                GrassGraphicsPipeline::constantWords,constants.data(),0);
            list->SetGraphicsRootShaderResourceView(GrassGraphicsPipeline::skinRoot,
                m->skinPalette->GetGPUVirtualAddress()+m->skinOffsets[index]);
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::textureRoot,
                m->resources.srv(draw.textureIndex));
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::samplerRoot,
                m->resources.sampler(draw.textureIndex));
            const auto& gpuDraw=m->resources.draws()[index];
            list->DrawIndexedInstanced(gpuDraw.indexCount,1,gpuDraw.firstIndex,0,0);
        }
        m->resources.endCopyReads(list);
        for(unsigned index=0;index<m->targets.planes();++index)
            transition(list,m->targets.resource(index),index==count?D3D12_RESOURCE_STATE_DEPTH_WRITE:
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(m->mirroredRaster) {
            hr=m->orientation.record(list,m->targets,view.width,view.height,
                m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        }
        m->poisoned=false; m->output=true; m->recorded=true;
        copyReads.retained=true; return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const
        { return m && !m->poisoned && m->recorded?m->commands.list():nullptr; }
    ID3D12Resource* output(unsigned index) const
        { return m && !m->poisoned && m->output?
            (m->mirroredRaster?(index==m->config.targets()?m->orientation.depthOutput():m->orientation.output(index)):
                m->targets.resource(index)):nullptr; }
    ID3D12Resource* depthOutput() const
        { return m && !m->poisoned && m->output?
            (m->mirroredRaster?m->orientation.depthOutput():m->targets.depth()):nullptr; }
    HRESULT snapshot(TerrainOutputSnapshot& output)
    {
        if(!m || m->poisoned || !m->output || !m->recorded) return E_UNEXPECTED;
        std::array<ID3D12Resource*,5> sources{};
        for(unsigned index=0;index<m->targets.planes();++index)
            sources[index]=this->output(index);
        HRESULT hr=output.create(m->device.Get(),m->config,sources.data(),m->targets.planes());
        if(FAILED(hr)) return hr;
        return output.record(m->commands.list(),sources.data(),m->targets.planes());
    }
    unsigned resourceBuilds() const { return m?m->resourceBuilds:0; }
    unsigned targetGenerations() const { return m?m->targets.generations():0; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    HRESULT submit()
    {
        if(!m || m->poisoned || !m->recorded) return E_UNEXPECTED;
        if(m->resources.usesFinalizedTextures())
        {
            // Recheck logical freshness immediately before actual Execute. N+1
            // is allowed; remove/reset/closing must not submit stale recording.
            const HRESULT valid=m->resources.finalizedValidForUse();
            if(valid!=S_OK) { m->recorded=false; m->output=false; return valid; }
        }
        m->resources.copyExecutionPossible();
        m->recorded=false; HRESULT hr=m->commands.submit();
        if(hr==S_OK) hr=m->resources.sealCopyTextures();
        if(hr!=S_OK)
        {
            m->resources.poisonCopyTextures(hr);
            m->poisoned=true; m->output=false;
        }
        return hr;
    }
    HRESULT ready()
    {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.ready();
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        const HRESULT orientation=m->orientation.retireInputs();
        if(FAILED(orientation)) { m->poisoned=true; m->output=false; return orientation; }
        m->resources.retireUploads(); return S_OK;
    }
    HRESULT wait(DWORD timeout=5000)
    {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.wait(timeout);
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        return ready();
    }
};

inline bool populateGrassSceneInputFromFrontendDraw(
    const NativeCameraStateContract& camera,
    const NativeSceneDrawCommand& cmd,
    const NativeVertexBufferContract& vb,
    const SkyTextureSnapshot& tex,
    GrassDrawSource& outSource,
    GrassDrawMatrices& outMatrices) noexcept
{
    outSource = {};
    outMatrices = {};
    if (!camera.valid() || !cmd.valid(camera.viewport) || !vb.valid() ||
        vb.bufferId != cmd.vertexBufferId || vb.revision != cmd.vertexBufferRevision)
        return false;
    if (!nativeDrawIndexRangeFits(cmd.firstIndex, cmd.indexCount, vb.indices.size()) || cmd.material.slotCount == 0)
        return false;
    const auto& slot = cmd.material.slots[0];
    if (tex.validate() != SkyTextureCheck::Ready || tex.resource != slot.assetId ||
        tex.revision != slot.contentRevision)
        return false;
    if (!camera.deriveDrawMatrices(cmd.modelMatrix, outMatrices))
        return false;
    outMatrices.skin.joints = cmd.skinJoints;
    if (!outMatrices.skin.joints.empty())
        outMatrices.modelViewProjection = camera.projection;
    if (!outMatrices.valid())
        return false;

    outSource.resource = cmd.drawId;
    outSource.revision = cmd.vertexBufferRevision ^ cmd.material.revision;
    if (!outSource.revision) outSource.revision = 1;
    outSource.vertices = vb.vertices.data();
    outSource.vertexCount = vb.vertices.size();
    outSource.indices = vb.indices.data() + cmd.firstIndex;
    outSource.indexCount = cmd.indexCount;
    outSource.model = cmd.modelMatrix;
    outSource.textureMatrix = {
        slot.uvRow0[0], slot.uvRow0[1], slot.uvRow0[2], slot.uvRow0[3],
        slot.uvRow1[0], slot.uvRow1[1], slot.uvRow1[2], slot.uvRow1[3],
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    outSource.alphaCutoff = cmd.material.alphaCutoff;
    outSource.texture = &tex;
    outSource.skinned = cmd.shader.skinned;
    return true;
}

inline bool populateFromFrontendDraw(
    const NativeFrontendFramePacket& packet,
    const std::vector<NativeVertexBufferContract>& sourceBuffers,
    const std::vector<SkyTextureSnapshot>& sourceTextures,
    GrassSnapshot& outSnapshot,
    GrassFrameView& outView,
    TexturedMeshMode mode = TexturedMeshMode::GrassMask)
{
    outSnapshot.clear();
    outView = {};
    if (!packet.valid() || !validTexturedMeshMode(mode))
        return false;

    std::vector<GrassDrawSource> sources;
    std::vector<GrassDrawMatrices> matrices;
    for (const auto& cmd : packet.sceneDraws)
    {
        const bool matchMode =
            (mode == TexturedMeshMode::GrassMask &&
             (cmd.shader.program == NativeShaderProgramKind::GrassMask ||
              cmd.material.family == NativeMaterialFamily::GrassMask)) ||
            (mode == TexturedMeshMode::OpaqueSimple &&
             cmd.shader.program == NativeShaderProgramKind::SimpleOpaque) ||
            (mode == TexturedMeshMode::AlphaMask &&
             cmd.shader.program == NativeShaderProgramKind::SimpleAlphaMask);
        if (!matchMode) continue;

        const NativeVertexBufferContract* vb = nullptr;
        for (const auto& b : sourceBuffers)
        {
            if (b.bufferId == cmd.vertexBufferId && b.revision == cmd.vertexBufferRevision)
            {
                vb = &b;
                break;
            }
        }
        const SkyTextureSnapshot* tex = nullptr;
        if (cmd.material.slotCount > 0)
        {
            for (const auto& t : sourceTextures)
            {
                if (t.resource == cmd.material.slots[0].assetId &&
                    t.revision == cmd.material.slots[0].contentRevision)
                {
                    tex = &t;
                    break;
                }
            }
        }
        if (!vb || !tex) return false;

        GrassDrawSource drawSrc{};
        GrassDrawMatrices drawMat{};
        if (!populateGrassSceneInputFromFrontendDraw(packet.camera, cmd, *vb, *tex, drawSrc, drawMat))
            return false;
        sources.push_back(drawSrc);
        matrices.push_back(std::move(drawMat));
    }
    if (sources.empty())
        return false;

    GrassIdentity identity{};
    identity.frame = packet.frame.number;
    identity.epoch = packet.epoch;
    identity.resource = sources[0].resource;
    identity.revision = sources[0].revision;
    if (outSnapshot.capture(identity, sources.data(), sources.size()) != GrassCheck::Ready)
        return false;

    outView.width = packet.sceneTarget.extent.width;
    outView.height = packet.sceneTarget.extent.height;
    outView.clear = packet.sceneClearColor;
    outView.matrices = std::move(matrices);
    return outView.valid(outSnapshot.draws().size());
}
}
