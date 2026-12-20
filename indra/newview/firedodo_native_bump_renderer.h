// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <utility>

#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_frontend_state.h"
#include "firedodo_native_index_range.h"
#include "firedodo_native_bump_pipeline.h"
#include "firedodo_native_legacy_material_resources.h"
#include "firedodo_native_terrain_targets.h"
#include "firedodo_native_terrain_snapshot.h"

#include <memory>

namespace firedodo_native
{
inline bool sameBumpContent(const LegacyMaterialSnapshot& a,const LegacyMaterialSnapshot& b)
{
    if(!a.ready() || !b.ready() || a.identity().resource!=b.identity().resource ||
       a.vertices().size()!=b.vertices().size() || a.indices()!=b.indices() ||
       a.draws().size()!=b.draws().size() || a.textures().size()!=b.textures().size() ||
       a.samplerTextureIndices()!=b.samplerTextureIndices()) return false;
    if(std::memcmp(a.vertices().data(),b.vertices().data(),a.vertices().size()*sizeof(LegacyMaterialVertex))) return false;
    for(std::size_t i=0;i<a.draws().size();++i)
    {
        const auto& x=a.draws()[i]; const auto& y=b.draws()[i];
        if(x.resource!=y.resource || x.revision!=y.revision || x.firstVertex!=y.firstVertex ||
           x.vertexCount!=y.vertexCount || x.firstIndex!=y.firstIndex || x.indexCount!=y.indexCount ||
           x.textureIndices!=y.textureIndices || x.samplerIndices!=y.samplerIndices ||
           x.model!=y.model || x.textureMatrix!=y.textureMatrix ||
           x.skinned!=y.skinned || !sameLegacyMaterialMaterial(x.material,y.material)) return false;
    }
    for(std::size_t i=0;i<a.textures().size();++i) if(!sameLegacyMaterialTexture(a.textures()[i],b.textures()[i])) return false;
    return true;
}

// Deferred BUMP producer. It retains the verified material resource/fence
// plumbing, while its dedicated pipeline defines all four G-buffer outputs.
class BumpRenderer
{
    struct State
    {
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        TerrainPipelineConfig config;
        BumpGraphicsPipeline pipeline;
        CloudCommandContext commands;
        LegacyMaterialResourceSet resources;
        TerrainTargetSet targets;
        LegacyMaterialSnapshot source;
        Microsoft::WRL::ComPtr<ID3D12Resource> constants;
        Microsoft::WRL::ComPtr<ID3D12Resource> skinPalette;
        std::vector<UINT64> skinOffsets;
        unsigned resourceBuilds=0;
        bool poisoned=false,output=false,recorded=false;
    };
    std::unique_ptr<State> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&barrier);
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainPipelineConfig& config,
        const LegacyMaterialSnapshot& initial,std::string* diagnostic=nullptr)
    {
        if(m) return E_UNEXPECTED;
        if(!device || !queue || !config.valid() || !config.emissive || !validBumpSnapshot(initial)) return E_INVALIDARG;
        auto candidate=std::make_unique<State>(); candidate->device=device; candidate->config=config;
        HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
        hr=candidate->pipeline.create(device,config,diagnostic); if(FAILED(hr)) return hr;
        hr=candidate->resources.create(device,initial); if(FAILED(hr)) return hr;
        candidate->source=initial; candidate->resourceBuilds=1; m=std::move(candidate); return S_OK;
    }
    HRESULT record(const LegacyMaterialSnapshot& source,const GrassFrameView& view)
    {
        if(!m || m->poisoned) return E_UNEXPECTED;
        HRESULT hr=m->commands.ready(); if(FAILED(hr)) return hr;
        m->resources.retireUploads(); m->output=false;
        if(!validBumpSnapshot(source) || !view.valid(source.draws().size())) return E_INVALIDARG;
        for(std::size_t draw=0;draw<source.draws().size();++draw)
        {
            const auto& input=source.draws()[draw];
            const auto& palette=view.matrices[draw].skin.joints;
            if(input.skinned!=!palette.empty()) return E_INVALIDARG;
            if(!input.skinned) continue;
            for(std::size_t vertex=input.firstVertex;vertex<input.firstVertex+input.vertexCount;++vertex)
                if(!validSkinWeights(source.vertices()[vertex].weights,palette.size())) return E_INVALIDARG;
        }
        if(!sameBumpContent(source,m->source))
        {
            LegacyMaterialResourceSet candidate; hr=candidate.create(m->device.Get(),source); if(FAILED(hr)) return hr;
            m->resources=std::move(candidate); m->source=source; ++m->resourceBuilds;
        }
        // Constants change with camera/animation without sharing mutable CPU
        // storage. The preceding ready() proves the previous GPU use retired.
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=source.draws().size()*LegacyMaterialDrawConstants::stride;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Microsoft::WRL::ComPtr<ID3D12Resource> constants=m->constants;
        if(!constants || constants->GetDesc().Width<desc.Width)
        {
            constants.Reset();
            hr=m->device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr,IID_PPV_ARGS(&constants)); if(FAILED(hr)) return hr;
        }
        void* mapped=nullptr; D3D12_RANGE empty={0,0}; hr=constants->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        for(std::size_t i=0;i<source.draws().size();++i)
        {
            const LegacyMaterialDrawConstants data(view.matrices[i],source.draws()[i]);
            std::memcpy(static_cast<std::uint8_t*>(mapped)+i*LegacyMaterialDrawConstants::stride,data.data.data(),sizeof(data.data));
        }
        constants->Unmap(0,nullptr); m->constants=std::move(constants);
        // Pose is a frame input rather than geometry-cache content. Keep the
        // entire upload owned until commands.ready() proves its GPU use retired.
        std::vector<std::array<float,12>> joints{{{1,0,0,0, 0,1,0,0, 0,0,1,0}}};
        std::vector<UINT64> offsets(source.draws().size(),0);
        for(std::size_t draw=0;draw<source.draws().size();++draw)
        {
            const auto& palette=view.matrices[draw].skin.joints;
            if(palette.empty()) continue;
            offsets[draw]=joints.size()*sizeof(joints[0]);
            joints.insert(joints.end(),palette.begin(),palette.end());
        }
        desc.Width=joints.size()*sizeof(joints[0]);
        Microsoft::WRL::ComPtr<ID3D12Resource> skinUpload=m->skinPalette;
        if(!skinUpload || skinUpload->GetDesc().Width<desc.Width)
        {
            skinUpload.Reset();
            hr=m->device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr,IID_PPV_ARGS(&skinUpload)); if(FAILED(hr)) return hr;
        }
        mapped=nullptr; hr=skinUpload->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,joints.data(),static_cast<std::size_t>(desc.Width));
        const D3D12_RANGE written={0,static_cast<SIZE_T>(desc.Width)};
        skinUpload->Unmap(0,&written);
        m->skinPalette=std::move(skinUpload); m->skinOffsets=std::move(offsets);
        const unsigned prior=m->targets.generations();
        hr=m->targets.prepare(m->device.Get(),m->config,view.width,view.height); if(FAILED(hr)) return hr;
        const bool fresh=prior!=m->targets.generations();
        hr=m->commands.begin(m->pipeline.pipeline()); if(FAILED(hr)) return hr;
        m->poisoned=true; auto* list=m->commands.list();
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        D3D12_CPU_DESCRIPTOR_HANDLE handles[4]={};
        for(unsigned i=0;i<5;++i)
        {
            if(!fresh) transition(list,m->targets.resource(i),D3D12_RESOURCE_STATE_COPY_SOURCE,
                i==4?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET);
            if(i<4) { handles[i]=m->targets.rtv(i); list->ClearRenderTargetView(handles[i],view.clear.data(),0,nullptr); }
        }
        const auto dsv=m->targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        list->OMSetRenderTargets(4,handles,FALSE,&dsv); list->SetGraphicsRootSignature(m->pipeline.root());
        if(!m->resources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={m->resources.srvHeap(),m->resources.samplerHeap()}; list->SetDescriptorHeaps(2,heaps);
        list->SetGraphicsRootDescriptorTable(BumpGraphicsPipeline::samplerRoot,m->resources.sampler());
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(view.width),static_cast<float>(view.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(view.width),static_cast<LONG>(view.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        for(std::size_t i=0;i<source.draws().size();++i)
        {
            const auto& draw=source.draws()[i]; list->SetPipelineState(m->pipeline.pipeline());
            list->SetGraphicsRootConstantBufferView(BumpGraphicsPipeline::constantRoot,
                m->constants->GetGPUVirtualAddress()+i*LegacyMaterialDrawConstants::stride);
            list->SetGraphicsRootDescriptorTable(BumpGraphicsPipeline::textureRoot,m->resources.srv(static_cast<unsigned>(i)));
            list->SetGraphicsRootShaderResourceView(BumpGraphicsPipeline::skinRoot,
                m->skinPalette->GetGPUVirtualAddress()+m->skinOffsets[i]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        for(unsigned i=0;i<5;++i) transition(list,m->targets.resource(i),
            i==4?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        m->poisoned=false; m->output=true; m->recorded=true; return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const { return m && !m->poisoned && m->recorded?m->commands.list():nullptr; }
    ID3D12Resource* output(unsigned index) const { return m && !m->poisoned && m->output && index<4?m->targets.resource(index):nullptr; }
    ID3D12Resource* depthOutput() const { return m && !m->poisoned && m->output?m->targets.depth():nullptr; }
    HRESULT snapshot(TerrainOutputSnapshot& output)
    {
        if(!m || m->poisoned || !m->output || !m->recorded) return E_UNEXPECTED;
        std::array<ID3D12Resource*,5> sources{};
        for(unsigned i=0;i<5;++i) sources[i]=m->targets.resource(i);
        HRESULT hr=output.create(m->device.Get(),m->config,sources.data(),5); if(FAILED(hr)) return hr;
        return output.record(m->commands.list(),sources.data(),5);
    }
    unsigned resourceBuilds() const { return m?m->resourceBuilds:0; }
    unsigned targetGenerations() const { return m?m->targets.generations():0; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    HRESULT submit()
    {
        if(!m || m->poisoned || !m->recorded) return E_UNEXPECTED;
        m->recorded=false; const HRESULT hr=m->commands.submit();
        if(FAILED(hr)) { m->poisoned=true; m->output=false; } return hr;
    }
    HRESULT ready()
    {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.ready();
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        m->resources.retireUploads(); return S_OK;
    }
    HRESULT wait(DWORD timeout=5000)
    {
        if(!m || m->poisoned || !m->output || m->recorded) return E_UNEXPECTED;
        const HRESULT hr=m->commands.wait(timeout);
        if(FAILED(hr)) { if(m->commands.poisoned()) { m->poisoned=true; m->output=false; } return hr; }
        return ready();
    }

    static bool populateFromFrontendDraw(
        const NativeFrontendFramePacket& packet,
        const std::vector<NativeVertexBufferContract>& sourceBuffers,
        const std::vector<SkyTextureSnapshot>& sourceTextures,
        LegacyMaterialSnapshot& outSnapshot,
        GrassFrameView& outView);
};

inline bool populateBumpFromFrontendDraw(
    const NativeFrontendFramePacket& packet,
    const std::vector<NativeVertexBufferContract>& sourceBuffers,
    const std::vector<SkyTextureSnapshot>& sourceTextures,
    LegacyMaterialSnapshot& outSnapshot,
    GrassFrameView& outView)
{
    outSnapshot.clear();
    outView = {};
    if (!packet.valid())
        return false;

    std::vector<std::vector<LegacyMaterialVertex>> convertedVertices;
    std::vector<LegacyMaterialDrawSource> sources;
    std::vector<GrassDrawMatrices> matrices;

    for (const auto& cmd : packet.sceneDraws)
    {
        const bool isBump =
            (cmd.shader.program == NativeShaderProgramKind::Bump) ||
            (cmd.material.family == NativeMaterialFamily::Bump);
        if (!isBump) continue;

        const NativeVertexBufferContract* vb = nullptr;
        for (const auto& b : sourceBuffers)
        {
            if (b.bufferId == cmd.vertexBufferId && b.revision == cmd.vertexBufferRevision)
            {
                vb = &b;
                break;
            }
        }
        if (!vb || !nativeDrawIndexRangeFits(cmd.firstIndex, cmd.indexCount, vb->indices.size()) || cmd.material.slotCount == 0)
            return false;

        const auto& slot0 = cmd.material.slots[0];
        const auto& slot1 = (cmd.material.slotCount >= 2) ? cmd.material.slots[1] : slot0;
        const SkyTextureSnapshot* diffuseTex = nullptr;
        const SkyTextureSnapshot* bumpTex = nullptr;
        for (const auto& t : sourceTextures)
        {
            if (t.resource == slot0.assetId && t.revision == slot0.contentRevision)
                diffuseTex = &t;
            if (t.resource == slot1.assetId && t.revision == slot1.contentRevision)
                bumpTex = &t;
        }
        if (!diffuseTex || !bumpTex) return false;

        GrassDrawMatrices drawMat{};
        if (!packet.camera.deriveDrawMatrices(cmd.modelMatrix, drawMat))
            return false;
        drawMat.skin.joints = cmd.skinJoints;
        if (!drawMat.skin.joints.empty())
            drawMat.modelViewProjection = packet.camera.projection;
        if (!drawMat.valid())
            return false;

        std::vector<LegacyMaterialVertex> verts(vb->vertices.size());
        for (std::size_t i = 0; i < vb->vertices.size(); ++i)
        {
            const auto& srcV = vb->vertices[i];
            auto& dstV = verts[i];
            dstV.position = srcV.position;
            dstV.normal = srcV.normal;
            if (dstV.normal[0] == 0.f && dstV.normal[1] == 0.f && dstV.normal[2] == 0.f)
                dstV.normal = {0.f, 0.f, 1.f};
            dstV.uv = {srcV.uv, srcV.uv, srcV.uv};
            dstV.color = srcV.color;
            const float nx = dstV.normal[0], ny = dstV.normal[1], nz = dstV.normal[2];
            float tx = (std::fabs(nx) < 0.9f) ? 1.f : 0.f;
            float ty = (std::fabs(nx) < 0.9f) ? 0.f : 1.f;
            float tz = 0.f;
            const float dot = tx * nx + ty * ny + tz * nz;
            tx -= dot * nx;
            ty -= dot * ny;
            tz -= dot * nz;
            const float len = std::sqrt(tx * tx + ty * ty + tz * tz);
            if (len > 1e-6f) { tx /= len; ty /= len; tz /= len; }
            else { tx = 1.f; ty = 0.f; tz = 0.f; }
            dstV.tangent = {tx, ty, tz, 1.f};
            dstV.weights = srcV.weights;
        }
        convertedVertices.push_back(std::move(verts));

        LegacyMaterialDrawSource src{};
        src.resource = cmd.drawId;
        src.revision = cmd.vertexBufferRevision ^ cmd.material.revision;
        if (!src.revision) src.revision = 1;
        src.vertexCount = convertedVertices.back().size();
        src.indices = vb->indices.data() + cmd.firstIndex;
        src.indexCount = cmd.indexCount;
        src.model = cmd.modelMatrix;
        src.textureMatrix = {
            slot0.uvRow0[0], slot0.uvRow0[1], slot0.uvRow0[2], slot0.uvRow0[3],
            slot0.uvRow1[0], slot0.uvRow1[1], slot0.uvRow1[2], slot0.uvRow1[3],
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f};
        src.material.specularColor = {0.f, 0.f, 0.f, 0.f};
        src.material.envIntensity = 0.f;
        src.material.minimumAlpha = cmd.material.alphaCutoff;
        src.material.emissiveBrightness = 0.f;
        src.material.hasNormalMap = true;
        src.material.hasSpecularMap = false;
        src.material.alphaMode = (cmd.material.alphaCutoff > 0.f)
            ? LegacyMaterialAlphaMode::AlphaMask
            : LegacyMaterialAlphaMode::Opaque;
        // validBumpSnapshot requires textureIndices[2]==textureIndices[0] && samplerIndices[2]==samplerIndices[0].
        src.textures = {diffuseTex, bumpTex, diffuseTex};
        src.skinned = cmd.shader.skinned;
        sources.push_back(src);
        matrices.push_back(std::move(drawMat));
    }
    if (sources.empty())
        return false;
    for (std::size_t i = 0; i < sources.size(); ++i)
        sources[i].vertices = convertedVertices[i].data();

    GrassIdentity identity{};
    identity.frame = packet.frame.number;
    identity.epoch = packet.epoch;
    identity.resource = sources[0].resource;
    identity.revision = sources[0].revision;
    if (outSnapshot.capture(identity, sources.data(), sources.size()) != GrassCheck::Ready)
        return false;
    if (!validBumpSnapshot(outSnapshot))
        return false;

    outView.width = packet.sceneTarget.extent.width;
    outView.height = packet.sceneTarget.extent.height;
    outView.clear = packet.sceneClearColor;
    outView.matrices = std::move(matrices);
    return outView.valid(outSnapshot.draws().size());
}

inline bool BumpRenderer::populateFromFrontendDraw(
    const NativeFrontendFramePacket& packet,
    const std::vector<NativeVertexBufferContract>& sourceBuffers,
    const std::vector<SkyTextureSnapshot>& sourceTextures,
    LegacyMaterialSnapshot& outSnapshot,
    GrassFrameView& outView)
{
    return populateBumpFromFrontendDraw(packet, sourceBuffers, sourceTextures, outSnapshot, outView);
}
}
