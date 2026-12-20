// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_material_pipeline.h"
#include "firedodo_native_avatar_resources.h"
#include "firedodo_native_grass_resources.h"
#include "firedodo_native_pbr_mesh_resources.h"
#include "firedodo_native_legacy_material_resources.h"
#include "firedodo_native_impostor_orientation.h"
#include "firedodo_native_cloud_commands.h"

namespace firedodo_native
{
// A complete owned source transaction. Typed material banks retain stock
// physical order through one event tape and share one D24 allocation. Emission
// and private triangle provenance are distinct MRTs and remain distinct after
// same-list orientation normalization and cache-fence retirement.
class ImpostorMaterialSourceRecorder
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    struct PbrBank {
        ImpostorMaterialPbrPipeline pipeline;PbrMeshResourceSet resources;
        Com<ID3D12Resource> constants,palettes;std::vector<UINT64> paletteOffsets;
    };
    struct LegacyBank {
        ImpostorMaterialLegacyPipeline pipeline;LegacyMaterialResourceSet resources;
        Com<ID3D12Resource> constants,palettes;std::vector<UINT64> paletteOffsets;
    };
    struct State {
        Com<ID3D12Device> device;ImpostorMaterialSourcePacket source;
        ImpostorMaterialSimplePipeline simplePipeline;GrassResourceSet simpleResources;
        Com<ID3D12Resource> simplePalettes;std::vector<UINT64> simplePaletteOffsets;
        std::array<PbrBank,2> pbr;
        LegacyBank legacy;
        std::array<ImpostorMaterialFullbrightPipeline,2> fullbrightPost;
        std::array<ImpostorMaterialAlphaPipeline,2> alphaPost;
        std::array<ImpostorMaterialLitAlphaPipeline<false>,2> legacyAlphaPost;
        std::array<ImpostorMaterialLitAlphaPipeline<true>,2> pbrAlphaPost;
        std::array<bool,2> modernAlphaPost{},completedAlphaPost{};
        ImpostorMaterialAvatarPipeline avatarPipeline;AvatarResourceSet avatarResources;
        Com<ID3D12Resource> avatarConstants;
        TerrainTargetSet targets;ImpostorGeometryMetadataTarget geometry;
        ImpostorSourceOrientation orientation;CloudCommandContext commands;
        bool recorded=false,submitted=false,output=false,poisoned=false;
    };
    std::unique_ptr<State> m;
    static HRESULT upload(ID3D12Device* device,const void* data,std::size_t bytes,Com<ID3D12Resource>& output) {
        if(!device || !data || !bytes)return E_INVALIDARG;D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC description={};description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;description.Width=bytes;
        description.Height=description.DepthOrArraySize=description.MipLevels=1;description.SampleDesc.Count=1;description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&description,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));if(FAILED(hr))return hr;
        void* mapped=nullptr;const D3D12_RANGE empty={0,0};hr=output->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,data,bytes);const D3D12_RANGE written={0,bytes};output->Unmap(0,&written);return S_OK;
    }
    static HRESULT palettes(ID3D12Device* device,const GrassFrameView& view,Com<ID3D12Resource>& output,std::vector<UINT64>& offsets) {
        std::vector<std::array<float,12>> values{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
        for(const auto& pose:view.matrices){offsets.push_back(pose.skin.joints.empty()?0:values.size()*sizeof(values[0]));values.insert(values.end(),pose.skin.joints.begin(),pose.skin.joints.end());}
        return upload(device,values.data(),values.size()*sizeof(values[0]),output);
    }
    static std::vector<std::uint8_t> avatarConstants(const ImpostorMaterialSourcePacket& source) {
        std::vector<std::uint8_t> bytes(source.avatar.draws().size()*AvatarGraphicsPipeline::constantStride,0);
        for(std::size_t at=0;at<source.avatar.draws().size();++at) {
            const auto& pose=source.avatarView.matrices[at];const auto& state=source.avatar.states()[at];std::array<float,AvatarGraphicsPipeline::constantWords> data{};
            std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),data.begin());std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),data.begin()+16);std::copy_n(pose.textureMatrix.begin(),8,data.begin()+28);
            data[36]=pose.body?1.f:0.f;data[37]=pose.cloth?1.f:0.f;data[38]=state.minimumAlpha;
            std::copy(pose.wind.begin(),pose.wind.end(),data.begin()+40);std::copy(pose.sine.begin(),pose.sine.end(),data.begin()+44);std::copy(pose.gravity.begin(),pose.gravity.end(),data.begin()+48);
            std::array<std::uint32_t,4> swizzle{};for(unsigned lane=0;lane<4;++lane){const auto value=state.textureSwizzle[lane];swizzle[lane]=value==0?4:value==1?5:value-6403;}std::memcpy(data.data()+52,swizzle.data(),sizeof(swizzle));
            for(unsigned row=0;row<45;++row)std::copy(pose.palette[row].begin(),pose.palette[row].end(),data.begin()+56+row*4);
            applyImpostorAvatarRasterConstants(pose,source.rasterSelection(),data);std::memcpy(bytes.data()+at*AvatarGraphicsPipeline::constantStride,data.data(),sizeof(data));
        }return bytes;
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier={};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};list->ResourceBarrier(1,&barrier);
    }
    static HRESULT createPbr(State& state,unsigned index,std::string* diagnostic) {
        const auto& data=index?state.source.mask:state.source.opaque;const auto& view=index?state.source.maskView:state.source.opaqueView;
        const auto& proofs=index?state.source.maskDraws:state.source.opaqueDraws;if(!data.ready())return S_OK;auto& bank=state.pbr[index];
        HRESULT hr=bank.pipeline.create(state.device.Get(),data,proofs,diagnostic);if(FAILED(hr))return hr;
        hr=bank.resources.create(state.device.Get(),data);if(FAILED(hr))return hr;hr=palettes(state.device.Get(),view,bank.palettes,bank.paletteOffsets);if(FAILED(hr))return hr;
        std::vector<std::uint8_t> constants(data.draws().size()*PbrMeshDrawConstants::stride,0);
        for(std::size_t at=0;at<data.draws().size();++at) {
            PbrMeshDrawConstants draw(view.matrices[at],data.draws()[at]);for(unsigned lane=0;lane<4;++lane)draw.data[4+lane]=-draw.data[4+lane];
            for(std::size_t event=0;event<state.source.events.size();++event)if(state.source.events[event].bank==(index?ImpostorMaterialSourceBank::Mask:ImpostorMaterialSourceBank::Opaque) && state.source.events[event].draw==at){
                const auto base=state.source.triangleBase(event);if(!base)return E_INVALIDARG;draw.data[122]=static_cast<float>(base);break;}
            std::memcpy(constants.data()+at*PbrMeshDrawConstants::stride,draw.data.data(),sizeof(draw.data));
        }
        return upload(state.device.Get(),constants.data(),constants.size(),bank.constants);
    }
    static HRESULT createLegacy(State& state,std::string* diagnostic) {
        const auto& data=state.source.legacy;const auto& view=state.source.legacyView;
        if(!data.ready())return S_OK;auto& bank=state.legacy;
        HRESULT hr=bank.pipeline.create(state.device.Get(),data,state.source.legacyDraws,diagnostic);if(FAILED(hr))return hr;
        hr=bank.resources.create(state.device.Get(),data);if(FAILED(hr))return hr;
        hr=palettes(state.device.Get(),view,bank.palettes,bank.paletteOffsets);if(FAILED(hr))return hr;
        std::vector<std::uint8_t> constants(data.draws().size()*LegacyMaterialDrawConstants::stride,0);
        for(std::size_t at=0;at<data.draws().size();++at) {
            LegacyMaterialDrawConstants draw(view.matrices[at],data.draws()[at]);
            for(unsigned lane=0;lane<4;++lane)draw.data[4+lane]=-draw.data[4+lane];
            for(std::size_t event=0;event<state.source.events.size();++event)
                if(state.source.events[event].bank==ImpostorMaterialSourceBank::Legacy && state.source.events[event].draw==at) {
                    const auto base=state.source.triangleBase(event);if(!base)return E_INVALIDARG;
                    draw.data[90]=static_cast<float>(base);break;
                }
            std::memcpy(constants.data()+at*LegacyMaterialDrawConstants::stride,draw.data.data(),sizeof(draw.data));
        }
        return upload(state.device.Get(),constants.data(),constants.size(),bank.constants);
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorMaterialSourcePacket& source,
        std::string* diagnostic=nullptr,ImpostorSourceSamplingPolicy policy=ImpostorSourceSamplingPolicy::Auto,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        if(diagnostic)diagnostic->clear();if(m)return E_UNEXPECTED;
        if(!device || !queue || !source.valid() || !validImpostorSourceSamplingPolicy(policy))return E_INVALIDARG;
        try {
            auto candidate=std::make_unique<State>();candidate->device=device;candidate->source=source;
            for(unsigned sweep=0;sweep<2;++sweep){candidate->modernAlphaPost[sweep]=source.alphaPost[sweep].litInputs.modern();
                candidate->completedAlphaPost[sweep]=source.alphaPost[sweep].litInputs.nativeInputs.completedSpatial();}
            HRESULT hr=candidate->commands.create(device,queue);if(FAILED(hr))return hr;
            if(source.simple.geometry.ready()) {
                hr=candidate->simplePipeline.create(device,source.simple,diagnostic);if(FAILED(hr))return hr;
                hr=candidate->simpleResources.create(device,source.simple.geometry);if(FAILED(hr))return hr;
                hr=palettes(device,source.simple.view,candidate->simplePalettes,candidate->simplePaletteOffsets);if(FAILED(hr))return hr;
            }
            hr=createLegacy(*candidate,diagnostic);if(FAILED(hr))return hr;
            for(unsigned bank=0;bank<2;++bank){hr=createPbr(*candidate,bank,diagnostic);if(FAILED(hr))return hr;}
            if(source.hasFullbrightPost())for(unsigned sweep=0;sweep<2;++sweep){hr=candidate->fullbrightPost[sweep].create(device,source,sweep,diagnostic);if(FAILED(hr))return hr;}
            if(source.hasAlphaPost())for(unsigned sweep=0;sweep<2;++sweep){
                hr=candidate->alphaPost[sweep].create(device,source,sweep,diagnostic);if(FAILED(hr))return hr;
                hr=candidate->legacyAlphaPost[sweep].create(device,source,sweep,diagnostic,candidate->completedAlphaPost[sweep]?ordinaryProbes:nullptr);if(FAILED(hr))return hr;
                hr=candidate->pbrAlphaPost[sweep].create(device,source,sweep,diagnostic,candidate->completedAlphaPost[sweep]?ordinaryProbes:nullptr);if(FAILED(hr))return hr;
                if(candidate->modernAlphaPost[sweep] &&
                   ((source.alphaPost[sweep].legacy.ready() && !candidate->legacyAlphaPost[sweep].nativeDefaultProbes()) ||
                    (source.alphaPost[sweep].pbr.ready() && !candidate->pbrAlphaPost[sweep].nativeDefaultProbes()) ||
                    candidate->legacyAlphaPost[sweep].defaultProbeUploadCount() ||
                    candidate->pbrAlphaPost[sweep].defaultProbeUploadCount()))return E_INVALIDARG;
            }
            if(source.hasAvatar()) {
                hr=candidate->avatarPipeline.create(device,source.avatar,diagnostic,ImpostorSourceSamplingPolicy::CanonicalReference,0,DXGI_FORMAT_UNKNOWN,true);if(FAILED(hr))return hr;
                hr=candidate->avatarResources.create(device,source.avatar);if(FAILED(hr))return hr;
                const auto constants=avatarConstants(source);hr=upload(device,constants.data(),constants.size(),candidate->avatarConstants);if(FAILED(hr))return hr;
            }
            TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;const std::array<float,4> clear{};
            hr=candidate->targets.prepare(device,config,source.extent().width,source.extent().height,DXGI_FORMAT_D24_UNORM_S8_UINT,&clear);if(FAILED(hr))return hr;
            hr=candidate->geometry.create(device,source.extent());if(FAILED(hr))return hr;
            hr=candidate->orientation.create(device,config,true,diagnostic);if(FAILED(hr))return hr;
            m=std::move(candidate);return S_OK;
        }catch(const std::bad_alloc&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}
    }
    HRESULT record()
    {
        if(!m || m->poisoned || m->recorded || m->submitted)return E_UNEXPECTED;
        HRESULT hr=m->commands.begin();if(FAILED(hr))return hr;m->poisoned=true;auto* list=m->commands.list();
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue());if(FAILED(hr))return hr;
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE,5> targets{};const std::array<float,4> clear{};
        for(unsigned plane=0;plane<4;++plane){targets[plane]=m->targets.rtv(plane);list->ClearRenderTargetView(targets[plane],clear.data(),0,nullptr);}
        targets[4]=m->geometry.rtv();list->ClearRenderTargetView(targets[4],clear.data(),0,nullptr);
        const auto dsv=m->targets.dsv();list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);list->OMSetRenderTargets(5,targets.data(),FALSE,&dsv);
        const auto size=m->source.extent();const D3D12_VIEWPORT viewport={0,0,static_cast<float>(size.width),static_cast<float>(size.height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(size.width),static_cast<LONG>(size.height)};list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);
        for(std::size_t eventIndex=0;eventIndex<m->source.events.size();++eventIndex) {
            const auto& event=m->source.events[eventIndex];const auto at=event.draw;
            if(event.bank==ImpostorMaterialSourceBank::Simple) {
                const auto& draw=m->source.simple.geometry.draws()[at];const auto& pose=m->source.simple.view.matrices[at];
                if(!m->simpleResources.recordUploads(list))return E_UNEXPECTED;
                ID3D12DescriptorHeap* heaps[]={m->simpleResources.srvHeap(),m->simpleResources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);
                list->SetGraphicsRootSignature(m->simplePipeline.root());list->SetPipelineState(m->simplePipeline.pipeline(at));
                const auto packed=packImpostorAvatarRasterViewport(size.width,size.height);list->SetGraphicsRoot32BitConstants(ImpostorMaterialSimplePipeline::samplingRoot,1,&packed,0);
                std::array<float,GrassGraphicsPipeline::constantWords> constants{};std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),constants.begin());for(unsigned lane=0;lane<4;++lane)constants[4+lane]=-constants[4+lane];
                std::copy(pose.modelView.begin(),pose.modelView.end(),constants.begin()+16);std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),constants.begin()+32);
                std::copy_n(draw.textureMatrix.begin(),4,constants.begin()+44);std::copy_n(draw.textureMatrix.begin()+4,4,constants.begin()+48);
                constants[52]=draw.alphaCutoff;constants[53]=draw.skinned?1.f:0.f;constants[54]=static_cast<float>(pose.skin.joints.size());const auto base=m->source.triangleBase(eventIndex);if(!base)return E_INVALIDARG;constants[55]=static_cast<float>(base);
                list->SetGraphicsRoot32BitConstants(GrassGraphicsPipeline::constantRoot,GrassGraphicsPipeline::constantWords,constants.data(),0);
                list->SetGraphicsRootShaderResourceView(GrassGraphicsPipeline::skinRoot,m->simplePalettes->GetGPUVirtualAddress()+m->simplePaletteOffsets[at]);
                list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::textureRoot,m->simpleResources.srv(draw.textureIndex));list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::samplerRoot,m->simpleResources.sampler(draw.textureIndex));list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            } else if(event.bank==ImpostorMaterialSourceBank::Legacy) {
                auto& bank=m->legacy;const auto& draw=m->source.legacy.draws()[at];
                if(!bank.resources.recordUploads(list))return E_UNEXPECTED;
                ID3D12DescriptorHeap* heaps[]={bank.resources.srvHeap(),bank.resources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);
                list->SetGraphicsRootSignature(bank.pipeline.root());list->SetPipelineState(bank.pipeline.pipeline(at));
                list->SetGraphicsRootConstantBufferView(LegacyMaterialGraphicsPipeline::constantRoot,bank.constants->GetGPUVirtualAddress()+at*LegacyMaterialDrawConstants::stride);
                list->SetGraphicsRootShaderResourceView(LegacyMaterialGraphicsPipeline::skinRoot,bank.palettes->GetGPUVirtualAddress()+bank.paletteOffsets[at]);
                list->SetGraphicsRootDescriptorTable(LegacyMaterialGraphicsPipeline::textureRoot,bank.resources.srv(static_cast<unsigned>(at)));
                list->SetGraphicsRootDescriptorTable(LegacyMaterialGraphicsPipeline::samplerRoot,bank.resources.sampler());
                list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            } else if(event.bank==ImpostorMaterialSourceBank::Avatar) {
                const auto& draw=m->source.avatar.draws()[at];const auto& state=m->source.avatar.states()[at];if(!m->avatarResources.recordUploads(list))return E_UNEXPECTED;
                ID3D12DescriptorHeap* heaps[]={m->avatarResources.srvHeap(),m->avatarResources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);list->SetGraphicsRootSignature(m->avatarPipeline.root());list->SetPipelineState(m->avatarPipeline.pipeline(state));
                const auto blend=avatarNativeBlendConstant(state);list->OMSetBlendFactor(blend.data());list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,m->avatarConstants->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
                list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,m->avatarResources.srv(draw.textureIndex));list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,m->avatarResources.sampler(draw.samplerIndex));list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            } else {
                const unsigned index=event.bank==ImpostorMaterialSourceBank::Mask?1u:0u;auto& bank=m->pbr[index];const auto& data=index?m->source.mask:m->source.opaque;const auto& draw=data.draws()[at];
                if(!bank.resources.recordUploads(list))return E_UNEXPECTED;ID3D12DescriptorHeap* heaps[]={bank.resources.srvHeap(),bank.resources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);
                list->SetGraphicsRootSignature(bank.pipeline.root());list->SetPipelineState(bank.pipeline.pipeline(at));
                list->SetGraphicsRootConstantBufferView(PbrMeshGraphicsPipeline::constantRoot,bank.constants->GetGPUVirtualAddress()+at*PbrMeshDrawConstants::stride);
                list->SetGraphicsRootShaderResourceView(PbrMeshGraphicsPipeline::skinRoot,bank.palettes->GetGPUVirtualAddress()+bank.paletteOffsets[at]);
                list->SetGraphicsRootDescriptorTable(PbrMeshGraphicsPipeline::textureRoot,bank.resources.srv(static_cast<unsigned>(at)));list->SetGraphicsRootDescriptorTable(PbrMeshGraphicsPipeline::samplerRoot,bank.resources.sampler());list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            }
        }
        // Material generation witnesses AvatarPost0/1 empty. Each real alpha
        // sorted invocation follows its own fullbright pool traversal.
        for(unsigned sweep=0;sweep<2;++sweep) {
            if(m->source.hasFullbrightPost()){hr=m->fullbrightPost[sweep].record(list);if(FAILED(hr))return hr;}
            if(m->source.hasAlphaPost())for(std::size_t at=0;at<m->source.alphaPost[sweep].runCount();++at){
                const auto event=m->source.alphaPost[sweep].event(at);
                if(event.bank==ImpostorMaterialAlphaBank::Simple)hr=m->alphaPost[sweep].recordRange(list,event.draw,1);
                else if(event.bank==ImpostorMaterialAlphaBank::Legacy)hr=m->legacyAlphaPost[sweep].recordDraw(list,event.draw);
                else hr=m->pbrAlphaPost[sweep].recordDraw(list,event.draw);
                if(FAILED(hr))return hr;
            }
        }
        for(unsigned plane=0;plane<5;++plane)transition(list,m->targets.resource(plane),plane==4?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,m->geometry.resource(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        hr=m->orientation.record(list,m->targets,m->geometry.resource(),size.width,size.height,m->commands.fence(),m->commands.recordingValue());if(FAILED(hr))return hr;
        m->recorded=m->output=true;m->poisoned=false;return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const {return m&&m->recorded&&!m->poisoned?m->commands.list():nullptr;}
    // Diagnostic observation of the actual producer before orientation and the
    // atlas coverage mask. These borrowed targets remain owned by this recorder,
    // are COPY_SOURCE after record(), and may be copied on readbackCommands().
    ID3D12Resource* rawMaterialOutput(unsigned plane) const {return m&&m->recorded&&m->output&&!m->poisoned&&plane<4?m->targets.resource(plane):nullptr;}
    ID3D12Resource* rawDepthOutput() const {return m&&m->recorded&&m->output&&!m->poisoned?m->targets.resource(4):nullptr;}
    ID3D12Resource* output(unsigned plane) const {return m&&m->output&&!m->poisoned&&plane<4?m->orientation.output(plane):nullptr;}
    ID3D12Resource* depthOutput() const {return m&&m->output&&!m->poisoned?m->orientation.depthOutput():nullptr;}
    ID3D12Resource* geometryMetadataOutput() const {return m&&m->output&&!m->poisoned?m->orientation.geometryOutput():nullptr;}
    ID3D12Fence* completionFence() const {return m?m->commands.fence():nullptr;}
    UINT64 recordingValue() const {return m&&!m->poisoned?m->commands.recordingValue():0;}
    float sourceRasterViewport() const {return 0;}
    ImpostorAvatarRasterMode sourceRasterMode() const {return m&&m->output&&!m->poisoned?ImpostorAvatarRasterMode::DepthOnlyMirrored:ImpostorAvatarRasterMode::Disabled;}
    bool sourceYMirrored() const {return m&&m->output&&!m->poisoned;}
    unsigned nativeDefaultProbePostPasses() const {return m?unsigned(m->modernAlphaPost[0])+unsigned(m->modernAlphaPost[1]):0;}
    unsigned nativeDefaultProbePipelineCount() const {
        unsigned count=0;if(m)for(unsigned sweep=0;sweep<2;++sweep)
            count+=unsigned(m->legacyAlphaPost[sweep].nativeDefaultProbes())+unsigned(m->pbrAlphaPost[sweep].nativeDefaultProbes());
        return count;
    }
    ImpostorSourceSamplingPolicy samplingPolicy() const {return ImpostorSourceSamplingPolicy::CanonicalReference;}
    const std::string& pixelShaderSource() const {
        if(!m || m->source.opaque.ready() || m->source.mask.ready())return nativeImpostorMaterialPbrShader();
        if(m->source.legacy.ready())return nativeImpostorMaterialLegacyShader();
        if(m->source.hasFullbrightPost())return nativeImpostorFullbrightPostShader();
        if(m->source.hasAlphaPost()){const auto e=m->source.alphaPost[0].event(0);
            return e.bank==ImpostorMaterialAlphaBank::Simple?nativeImpostorAlphaPostShader():
                e.bank==ImpostorMaterialAlphaBank::Legacy?nativeImpostorLegacyAlphaShader(m->modernAlphaPost[0],m->completedAlphaPost[0]):
                nativeImpostorPbrAlphaShader(m->modernAlphaPost[0],m->completedAlphaPost[0]);}
        return nativeImpostorMaterialPbrShader();
    }
    ID3DBlob* pixelShaderBytecode() const {
        if(!m)return nullptr;if(m->source.opaque.ready())return m->pbr[0].pipeline.pixelShaderBytecode();
        if(m->source.mask.ready())return m->pbr[1].pipeline.pixelShaderBytecode();if(m->source.legacy.ready())return m->legacy.pipeline.pixelShaderBytecode();
        if(m->source.hasFullbrightPost())return m->fullbrightPost[0].pixelShaderBytecode();
        if(m->source.hasAlphaPost()){const auto e=m->source.alphaPost[0].event(0);
            return e.bank==ImpostorMaterialAlphaBank::Simple?m->alphaPost[0].pixelShaderBytecode():
                e.bank==ImpostorMaterialAlphaBank::Legacy?m->legacyAlphaPost[0].pixelShaderBytecode():m->pbrAlphaPost[0].pixelShaderBytecode();}
        return nullptr;
    }
    bool poisoned() const {return m&&(m->poisoned||m->commands.poisoned());}
    HRESULT submit(){if(!m||m->poisoned||!m->recorded||m->submitted)return E_UNEXPECTED;m->recorded=false;m->submitted=true;const auto hr=m->commands.submit();if(FAILED(hr))m->poisoned=true;return hr;}
    HRESULT ready(){
        if(!m||m->poisoned||!m->submitted||m->recorded)return E_UNEXPECTED;
        const auto hr=m->commands.ready();
        if(FAILED(hr)){if(m->commands.poisoned())m->poisoned=true;return hr;}
        m->simpleResources.retireUploads();m->legacy.resources.retireUploads();
        for(auto& bank:m->pbr)bank.resources.retireUploads();
        for(auto& post:m->fullbrightPost)post.retireUploads();
        for(auto& post:m->alphaPost)post.retireUploads();
        for(auto& post:m->legacyAlphaPost)post.retireUploads();
        for(auto& post:m->pbrAlphaPost)post.retireUploads();
        m->avatarResources.retireUploads();
        // This is the same authoritative source fence that retires orientation
        // normalization and the caller-appended final atlas mask. Cached image
        // pixels no longer depend on the native probe input generations.
        for(unsigned sweep=0;sweep<2;++sweep)if(m->modernAlphaPost[sweep]) {
            m->legacyAlphaPost[sweep].retireNativeProbeInputs();m->pbrAlphaPost[sweep].retireNativeProbeInputs();
            m->source.alphaPost[sweep].litInputs.nativeInputs={};
        }
        return S_OK;
    }
    HRESULT wait(DWORD timeout=5000){if(!m||m->poisoned||!m->submitted||m->recorded)return E_UNEXPECTED;const auto hr=m->commands.wait(timeout);if(FAILED(hr)){if(m->commands.poisoned())m->poisoned=true;return hr;}return ready();}
};
}

