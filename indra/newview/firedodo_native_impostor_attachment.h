// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor.h"
#include "firedodo_native_avatar_renderer.h"
#include "firedodo_native_grass_resources.h"
#include "firedodo_native_grass_pipeline.h"
#include "firedodo_native_impostor_geometry_metadata.h"
#include "firedodo_native_impostor_mesh_recorder.h"
#include "firedodo_native_impostor_material_recorder.h"

namespace firedodo_native
{
// Source-only diffuse PSOs. Each owned physical draw explicitly selects
// OpaqueSimple or AlphaMask; cutoff zero does not identify an opaque shader.
// The shader arithmetic is the common diffuse path, while target precision, culling and source order belong
// to this D24 impostor producer. The ordinary main-scene D32 PSO is untouched.
class ImpostorSimpleAttachmentPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::vector<Com<ID3D12PipelineState>> mPipelines;
    ImpostorSourceSamplingPolicy mSamplingPolicy=ImpostorSourceSamplingPolicy::CanonicalReference;
public:
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline(std::size_t draw) const {
        return draw<mPipelines.size()?mPipelines[draw].Get():nullptr;
    }
    ImpostorSourceSamplingPolicy samplingPolicy() const { return mSamplingPolicy; }
    HRESULT create(ID3D12Device* device,const std::vector<AvatarDrawState>& states,std::string* diagnostic,
        bool geometryMetadata=false,bool mirroredSource=false,std::uint32_t alphaMaskDrawMask=0,
        ImpostorSourceSamplingPolicy samplingPolicy=ImpostorSourceSamplingPolicy::Auto,float packedViewport=0)
    {
        if(diagnostic) diagnostic->clear();
        if(mRoot) return E_UNEXPECTED;
        if(!device || states.empty() || states.size()>ImpostorGenerationSource::maxSimpleAttachmentDraws ||
           !std::all_of(states.begin(),states.end(),validImpostorSimpleAttachmentState) ||
           (alphaMaskDrawMask&~((std::uint32_t(1)<<states.size())-1))) return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,maskPixel,error,serialized;
        const auto report=[&](HRESULT hr) {
            if(FAILED(hr) && diagnostic && error)
                diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        };
        const auto effective=selectImpostorSourceSamplingPolicy(samplingPolicy,true,packedViewport,mirroredSource);
        const std::string source=impostorSimpleAttachmentSourceSamplingShader(
            geometryMetadata?nativeImpostorGeometrySimpleShader():std::string(legacyGrassShader(false)),effective);
        const auto* shader=source.c_str();
        const D3D_SHADER_MACRO defines[]={{"FIREDODO_OPAQUE_SIMPLE","1"},{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-impostor-simple-attachment",defines,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return report(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-impostor-simple-attachment",defines,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return report(hr);
        if(alphaMaskDrawMask) {
            const D3D_SHADER_MACRO maskDefines[]={{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
            error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-impostor-alpha-mask-attachment",maskDefines,nullptr,
                "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&maskPixel,&error);
            if(FAILED(hr)) return report(hr);
        }
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[4]={};
        roots[GrassGraphicsPipeline::constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[GrassGraphicsPipeline::constantRoot].Constants={0,0,GrassGraphicsPipeline::constantWords};
        roots[GrassGraphicsPipeline::constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at) {
            roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[at+1].DescriptorTable={1,&ranges[at]}; roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        roots[GrassGraphicsPipeline::skinRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        roots[GrassGraphicsPipeline::skinRoot].Descriptor={1,0};
        roots[GrassGraphicsPipeline::skinRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        const D3D12_ROOT_SIGNATURE_DESC root={4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
        for(std::size_t at=0;at<states.size();++at) {
            const auto& captured=states[at];
            auto* physicalPixel=(alphaMaskDrawMask&(std::uint32_t(1)<<at))?maskPixel.Get():pixel.Get();
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=mRoot.Get();
            state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
            state.PS={physicalPixel->GetBufferPointer(),physicalPixel->GetBufferSize()};
            state.InputLayout={input,5}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
            state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.DepthClipEnable=TRUE;
            state.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:
                captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            state.RasterizerState.FrontCounterClockwise=(captured.frontFace==0x0901)!=mirroredSource?TRUE:FALSE;
            state.BlendState.IndependentBlendEnable=TRUE;
            state.NumRenderTargets=geometryMetadata?4:3;
            for(unsigned plane=0;plane<3;++plane) {
                auto& blend=state.BlendState.RenderTarget[plane]; blend.BlendEnable=FALSE;
                blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
                blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
                blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                blend.RenderTargetWriteMask=captured.colorWriteMasks[plane]; state.RTVFormats[plane]=config.format(plane);
            }
            if(geometryMetadata) {
                auto& metadata=state.BlendState.RenderTarget[3]; metadata.BlendEnable=FALSE;
                metadata.SrcBlend=metadata.SrcBlendAlpha=D3D12_BLEND_ONE;
                metadata.DestBlend=metadata.DestBlendAlpha=D3D12_BLEND_ZERO;
                metadata.BlendOp=metadata.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                metadata.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
                state.RTVFormats[3]=impostorGeometryMetadataFormat;
            }
            state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; state.DepthStencilState.DepthEnable=TRUE;
            state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
            state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            Com<ID3D12PipelineState> pipeline; hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));
            if(FAILED(hr)) return hr;
            mPipelines.push_back(std::move(pipeline));
        }
        mSamplingPolicy=effective;return S_OK;
    }
};

// One complete source transaction: clear once, replay the approved attachment
// prefix, then the existing body/rigid/transparent avatar order. All draws use
// one actual D24 allocation; neither a separate attachment image nor a depth
// merge can reproduce the source's LEQUAL ties and per-draw target rounding.
class ImpostorSimpleAttachmentSourceRecorder
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct State {
        Com<ID3D12Device> device;
        AvatarSnapshot avatar;
        AvatarFrameView view;
        GrassSnapshot simple;
        GrassFrameView simpleView;
        std::vector<AvatarDrawState> simpleStates;
        AvatarGraphicsPipeline avatarPipeline;
        ImpostorGeometryAvatarPipeline geometryAvatarPipeline;
        ImpostorSimpleAttachmentPipeline simplePipeline;
        AvatarResourceSet avatarResources;
        GrassResourceSet simpleResources;
        Com<ID3D12Resource> avatarConstants,dummySkin;
        TerrainTargetSet targets;
        ImpostorSourceOrientation orientation;
        ImpostorGeometryMetadataTarget geometryMetadata;
        CloudCommandContext commands;
        float sourceRasterViewport=0;
        ImpostorAvatarRasterSelection sourceRasterSelection;
        bool sourceYMirrored=false;
        bool recorded=false,submitted=false,output=false,poisoned=false;
    };
    std::unique_ptr<State> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&barrier);
    }
    static HRESULT upload(ID3D12Device* device,const void* bytes,std::size_t size,Com<ID3D12Resource>& output)
    {
        if(!device || !bytes || !size) return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC description={}; description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        description.Width=size; description.Height=description.DepthOrArraySize=description.MipLevels=1;
        description.SampleDesc.Count=1; description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&description,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(&output)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE empty={0,0}; hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,bytes,size); const D3D12_RANGE written={0,size}; output->Unmap(0,&written); return S_OK;
    }
    static std::vector<std::uint8_t> avatarConstants(const AvatarSnapshot& source,const AvatarFrameView& view,
        const ImpostorAvatarRasterSelection& sourceRasterSelection)
    {
        // Same immutable CBV layout and arithmetic as AvatarRenderer. Source
        // palettes, cloth uniforms, UV transforms and texture swizzles retain
        // every captured value; no attachment matrix is applied to the body.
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
                const auto value=state.textureSwizzle[lane]; swizzle[lane]=value==0?4:value==1?5:value-6403;
            }
            std::memcpy(data.data()+52,swizzle.data(),sizeof(swizzle));
            for(unsigned row=0;row<45;++row) std::copy(pose.palette[row].begin(),pose.palette[row].end(),data.begin()+56+row*4);
            applyImpostorAvatarRasterConstants(pose,sourceRasterSelection,data);
            std::memcpy(bytes.data()+at*AvatarGraphicsPipeline::constantStride,data.data(),sizeof(data));
        }
        return bytes;
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorGenerationSource& source,
        std::string* diagnostic=nullptr,ImpostorSourceSamplingPolicy samplingPolicy=ImpostorSourceSamplingPolicy::Auto)
    {
        if(diagnostic) diagnostic->clear();
        if(m) return E_UNEXPECTED;
        if(!device || !queue || !source.valid() || !source.simpleAttachment.ready() ||
           !AvatarGraphicsPipeline::validStates(source.avatar) || !validImpostorSourceSamplingPolicy(samplingPolicy)) return E_INVALIDARG;
        try {
            auto candidate=std::make_unique<State>(); candidate->device=device;
            candidate->avatar=source.avatar; candidate->view=source.view;
            candidate->simple=source.simpleAttachment; candidate->simpleView=source.simpleAttachmentView;
            candidate->simpleStates=source.simpleAttachmentStates;
            // Select the body pixel variant only after the complete owned
            // source geometry/view has admitted its actual source viewport.
            candidate->sourceRasterSelection=selectImpostorAvatarSourceRaster(candidate->avatar,candidate->view);
            candidate->sourceRasterViewport=static_cast<float>(candidate->sourceRasterSelection.viewport);
            if(source.simpleAttachmentAlphaMaskDrawMask &&
               candidate->sourceRasterSelection.mode==ImpostorAvatarRasterMode::Disabled) {
                if(diagnostic) *diagnostic="alpha-mask-source-raster-selection-disabled";
                return E_INVALIDARG;
            }
            candidate->sourceYMirrored=candidate->sourceRasterSelection.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored ||
                source.simpleAttachmentAlphaMaskDrawMask!=0;
            const bool mirrored=candidate->sourceYMirrored;
            TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=false;
            HRESULT hr=candidate->commands.create(device,queue); if(FAILED(hr)) return hr;
            const bool metadata=source.depthCamera.enabled;
            if(metadata) {
                for(const auto& draw:candidate->simple.draws()) {
                    std::uint32_t base=0;
                    if(!impostorGeometryMetadataTriangleBase(draw,base)) return E_INVALIDARG;
                }
                hr=candidate->geometryAvatarPipeline.create(device,candidate->avatar,diagnostic,
                    samplingPolicy,candidate->sourceRasterViewport,DXGI_FORMAT_UNKNOWN,mirrored);
                if(FAILED(hr)) return hr;
                hr=candidate->geometryMetadata.create(device,{source.view.width,source.view.height});
            } else hr=candidate->avatarPipeline.create(device,config,candidate->avatar,diagnostic,DXGI_FORMAT_D24_UNORM_S8_UINT,
                samplingPolicy,candidate->sourceRasterViewport,mirrored);
            if(FAILED(hr)) return hr;
            hr=candidate->simplePipeline.create(device,candidate->simpleStates,diagnostic,metadata,mirrored,
                source.simpleAttachmentAlphaMaskDrawMask,samplingPolicy,candidate->sourceRasterViewport); if(FAILED(hr)) return hr;
            hr=candidate->avatarResources.create(device,candidate->avatar); if(FAILED(hr)) return hr;
            hr=candidate->simpleResources.create(device,candidate->simple); if(FAILED(hr)) return hr;
            // Both prefix and avatar share the same private raster orientation.
            // Materials, normal transforms, ordered draws and CPU poses remain owned.
            const auto constants=avatarConstants(candidate->avatar,candidate->view,candidate->sourceRasterSelection);
            hr=upload(device,constants.data(),constants.size(),candidate->avatarConstants); if(FAILED(hr)) return hr;
            const std::array<float,12> identitySkin{{1,0,0,0,0,1,0,0,0,0,1,0}};
            hr=upload(device,identitySkin.data(),sizeof(identitySkin),candidate->dummySkin); if(FAILED(hr)) return hr;
            hr=candidate->targets.prepare(device,config,source.view.width,source.view.height,DXGI_FORMAT_D24_UNORM_S8_UINT,
                &source.view.clear);
            if(FAILED(hr)) return hr;
            if(mirrored) {
                hr=candidate->orientation.create(device,config,metadata,diagnostic); if(FAILED(hr)) return hr;
            }
            m=std::move(candidate); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    HRESULT record()
    {
        if(!m || m->poisoned || m->recorded || m->submitted) return E_UNEXPECTED;
        HRESULT hr=m->commands.begin(m->simplePipeline.pipeline(0)); if(FAILED(hr)) return hr;
        m->poisoned=true; auto* list=m->commands.list();
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue()); if(FAILED(hr)) return hr;
        const bool metadata=m->geometryMetadata.resource()!=nullptr;
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE,4> rtv{};
        for(unsigned plane=0;plane<3;++plane) {
            rtv[plane]=m->targets.rtv(plane); list->ClearRenderTargetView(rtv[plane],m->view.clear.data(),0,nullptr);
        }
        if(metadata) {
            rtv[3]=m->geometryMetadata.rtv(); const std::array<float,4> empty{};
            list->ClearRenderTargetView(rtv[3],empty.data(),0,nullptr);
        }
        const auto dsv=m->targets.dsv(); list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
        list->OMSetRenderTargets(metadata?4:3,rtv.data(),FALSE,&dsv);
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(m->view.width),static_cast<float>(m->view.height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(m->view.width),static_cast<LONG>(m->view.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        if(!m->simpleResources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* simpleHeaps[]={m->simpleResources.srvHeap(),m->simpleResources.samplerHeap()};
        list->SetDescriptorHeaps(2,simpleHeaps); list->SetGraphicsRootSignature(m->simplePipeline.root());
        for(std::size_t at=0;at<m->simple.draws().size();++at) {
            const auto& pose=m->simpleView.matrices[at]; const auto& draw=m->simple.draws()[at];
            std::array<float,GrassGraphicsPipeline::constantWords> constants{};
            std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),constants.begin());
            if(m->sourceYMirrored)
                for(unsigned lane=0;lane<4;++lane) constants[4+lane]=-constants[4+lane];
            std::copy(pose.modelView.begin(),pose.modelView.end(),constants.begin()+16);
            std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),constants.begin()+32);
            std::copy_n(draw.textureMatrix.begin(),4,constants.begin()+44);
            std::copy_n(draw.textureMatrix.begin()+4,4,constants.begin()+48);
            constants[52]=draw.alphaCutoff; // Used only by the explicitly selected mask PSO.
            // The original shared shader's static branch; no skin inference.
            constants[53]=0;
            // The admitted attachment prefix is unskinned. Keep its triangle
            // owner in .w and use the inactive skin-count lane for owned extent.
            constants[54]=m->simplePipeline.samplingPolicy()==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1?
                m->sourceRasterViewport:0.f;
            if(metadata) {
                std::uint32_t base=0;
                if(!impostorGeometryMetadataTriangleBase(draw,base)) return E_INVALIDARG;
                constants[55]=static_cast<float>(base);
            }
            list->SetPipelineState(m->simplePipeline.pipeline(at));
            list->SetGraphicsRoot32BitConstants(GrassGraphicsPipeline::constantRoot,GrassGraphicsPipeline::constantWords,constants.data(),0);
            list->SetGraphicsRootShaderResourceView(GrassGraphicsPipeline::skinRoot,m->dummySkin->GetGPUVirtualAddress());
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::textureRoot,m->simpleResources.srv(draw.textureIndex));
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::samplerRoot,m->simpleResources.sampler(draw.textureIndex));
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        // Resource heaps, input streams, root signature and every body draw's
        // PSO/CBV are restored explicitly after the attachment prefix.
        if(!m->avatarResources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* avatarHeaps[]={m->avatarResources.srvHeap(),m->avatarResources.samplerHeap()};
        list->SetDescriptorHeaps(2,avatarHeaps);
        list->SetGraphicsRootSignature(metadata?m->geometryAvatarPipeline.root():m->avatarPipeline.root());
        for(std::size_t at=0;at<m->avatar.draws().size();++at) {
            const auto& draw=m->avatar.draws()[at]; const auto& state=m->avatar.states()[at];
            list->SetPipelineState(metadata?m->geometryAvatarPipeline.pipeline(state):m->avatarPipeline.pipeline(state));
            const auto blend=avatarNativeBlendConstant(state); list->OMSetBlendFactor(blend.data());
            list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,
                m->avatarConstants->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
            list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,m->avatarResources.srv(draw.textureIndex));
            list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,m->avatarResources.sampler(draw.samplerIndex));
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        for(unsigned plane=0;plane<4;++plane) transition(list,m->targets.resource(plane),
            plane==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(metadata) transition(list,m->geometryMetadata.resource(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(m->sourceYMirrored) {
            hr=m->orientation.record(list,m->targets,m->geometryMetadata.resource(),m->view.width,m->view.height,
                m->commands.fence(),m->commands.recordingValue());
            if(FAILED(hr)) return hr;
        }
        m->poisoned=false; m->recorded=true; m->output=true; return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const { return m && m->recorded && !m->poisoned?m->commands.list():nullptr; }
    float sourceRasterViewport() const { return m && m->output && !m->poisoned?m->sourceRasterViewport:0.f; }
    ImpostorAvatarRasterMode sourceRasterMode() const { return m && m->output && !m->poisoned?
        m->sourceRasterSelection.mode:ImpostorAvatarRasterMode::Disabled; }
    bool sourceYMirrored() const { return m && m->output && !m->poisoned && m->sourceYMirrored; }
    ImpostorSourceSamplingPolicy samplingPolicy() const {
        if(!m) return ImpostorSourceSamplingPolicy::CanonicalReference;
        return m->geometryMetadata.resource()?m->geometryAvatarPipeline.samplingPolicy():m->avatarPipeline.samplingPolicy();
    }
    const std::string& pixelShaderSource() const {
        static const std::string empty;
        if(!m) return empty;
        return m->geometryMetadata.resource()?m->geometryAvatarPipeline.pixelShaderSource():m->avatarPipeline.pixelShaderSource();
    }
    ID3DBlob* pixelShaderBytecode() const {
        if(!m) return nullptr;
        return m->geometryMetadata.resource()?m->geometryAvatarPipeline.pixelShaderBytecode():m->avatarPipeline.pixelShaderBytecode();
    }
    ID3D12Resource* output(unsigned plane) const { return m && m->output && !m->poisoned && plane<3?
        (m->sourceYMirrored?m->orientation.output(plane):m->targets.resource(plane)):nullptr; }
    ID3D12Resource* depthOutput() const { return m && m->output && !m->poisoned?
        (m->sourceYMirrored?m->orientation.depthOutput():m->targets.depth()):nullptr; }
    // Optional fifth source plane; canonical color(0..2) and D24 stay in their
    // original resources/indices. Atlas append passes own later transitions.
    ID3D12Resource* geometryMetadataOutput() const {
        return m && m->output && !m->poisoned?
            (m->sourceYMirrored?m->orientation.geometryOutput():m->geometryMetadata.resource()):nullptr;
    }
    ID3D12Fence* completionFence() const { return m?m->commands.fence():nullptr; }
    UINT64 recordingValue() const { return m && !m->poisoned?m->commands.recordingValue():0; }
    bool poisoned() const { return m && (m->poisoned || m->commands.poisoned()); }
    HRESULT submit() {
        if(!m || m->poisoned || !m->recorded || m->submitted) return E_UNEXPECTED;
        m->recorded=false; m->submitted=true; const auto hr=m->commands.submit();
        if(FAILED(hr)) m->poisoned=true; return hr;
    }
    HRESULT ready() {
        if(!m || m->poisoned || !m->submitted || m->recorded) return E_UNEXPECTED;
        const auto hr=m->commands.ready();
        if(FAILED(hr)) { if(m->commands.poisoned()) m->poisoned=true; return hr; }
        m->simpleResources.retireUploads(); m->avatarResources.retireUploads(); return S_OK;
    }
    HRESULT wait(DWORD timeout=5000) {
        if(!m || m->poisoned || !m->submitted || m->recorded) return E_UNEXPECTED;
        const auto hr=m->commands.wait(timeout);
        if(FAILED(hr)) { if(m->commands.poisoned()) m->poisoned=true; return hr; }
        return ready();
    }
};

// The established no-attachment source remains on AvatarRenderer unchanged.
// Only an admitted attachment packet selects the source-specific recorder.
class ImpostorAtlasSourceRenderer
{
    AvatarRenderer mAvatar;
    std::unique_ptr<ImpostorSimpleAttachmentSourceRecorder> mAttachment;
    std::unique_ptr<ImpostorMeshSourceRecorder> mMesh;
    std::unique_ptr<ImpostorMaterialSourceRecorder> mMaterial;
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainPipelineConfig& config,
        const ImpostorGenerationSource& source,std::string* diagnostic=nullptr,
        ImpostorSourceSamplingPolicy samplingPolicy=ImpostorSourceSamplingPolicy::Auto,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        if(!source.valid() || !validImpostorSourceSamplingPolicy(samplingPolicy)) return E_INVALIDARG;
        if(source.variant==ImpostorSourceVariant::Material) {
            if(mMaterial || mMesh || mAttachment || !config.valid() ||
               config.layout!=CloudTargetLayout::ViewerHDR || !config.emissive) return E_INVALIDARG;
            auto candidate=std::make_unique<ImpostorMaterialSourceRecorder>();
            const auto hr=candidate->create(device,queue,source.materialSource,diagnostic,samplingPolicy,ordinaryProbes);
            if(FAILED(hr))return hr;
            mMaterial=std::move(candidate);return S_OK;
        }
        if(source.variant==ImpostorSourceVariant::Mesh) {
            if(mMesh || mAttachment || !config.valid() || config.layout!=CloudTargetLayout::ViewerHDR || config.emissive)
                return E_INVALIDARG;
            auto candidate=std::make_unique<ImpostorMeshSourceRecorder>();
            const auto hr=candidate->create(device,queue,source.meshSource,diagnostic,samplingPolicy);
            if(FAILED(hr)) return hr;
            mMesh=std::move(candidate);return S_OK;
        }
        if(!source.simpleAttachment.ready())
            return mAvatar.create(device,queue,config,source.avatar,diagnostic,DXGI_FORMAT_D24_UNORM_S8_UINT,samplingPolicy);
        if(mAttachment) return E_UNEXPECTED;
        if(!config.valid() || config.layout!=CloudTargetLayout::ViewerHDR || config.emissive) return E_INVALIDARG;
        auto candidate=std::make_unique<ImpostorSimpleAttachmentSourceRecorder>();
        const auto hr=candidate->create(device,queue,source,diagnostic,samplingPolicy); if(FAILED(hr)) return hr;
        mAttachment=std::move(candidate); return S_OK;
    }
    HRESULT record(const ImpostorGenerationSource& source) { return mMaterial?mMaterial->record():mMesh?mMesh->record():mAttachment?mAttachment->record():mAvatar.record(source.avatar,source.view); }
    ID3D12GraphicsCommandList* readbackCommands() const { return mMaterial?mMaterial->readbackCommands():mMesh?mMesh->readbackCommands():mAttachment?mAttachment->readbackCommands():mAvatar.readbackCommands(); }
    ID3D12Resource* output(unsigned plane) const { return mMaterial?mMaterial->output(plane):mMesh?mMesh->output(plane):mAttachment?mAttachment->output(plane):mAvatar.output(plane); }
    ID3D12Resource* depthOutput() const { return mMaterial?mMaterial->depthOutput():mMesh?mMesh->depthOutput():mAttachment?mAttachment->depthOutput():mAvatar.depthOutput(); }
    float sourceRasterViewport() const { return mMaterial?mMaterial->sourceRasterViewport():mMesh?mMesh->sourceRasterViewport():mAttachment?mAttachment->sourceRasterViewport():mAvatar.sourceRasterViewport(); }
    ImpostorAvatarRasterMode sourceRasterMode() const { return mMaterial?mMaterial->sourceRasterMode():mMesh?mMesh->sourceRasterMode():mAttachment?mAttachment->sourceRasterMode():mAvatar.sourceRasterMode(); }
    bool sourceYMirrored() const { return mMaterial?mMaterial->sourceYMirrored():mMesh?mMesh->sourceYMirrored():mAttachment?mAttachment->sourceYMirrored():
        mAvatar.sourceRasterMode()==ImpostorAvatarRasterMode::DepthOnlyMirrored; }
    ImpostorSourceSamplingPolicy samplingPolicy() const { return mMaterial?mMaterial->samplingPolicy():mMesh?mMesh->samplingPolicy():mAttachment?mAttachment->samplingPolicy():mAvatar.samplingPolicy(); }
    const std::string& pixelShaderSource() const { return mMaterial?mMaterial->pixelShaderSource():mMesh?mMesh->pixelShaderSource():mAttachment?mAttachment->pixelShaderSource():mAvatar.pixelShaderSource(); }
    ID3DBlob* pixelShaderBytecode() const { return mMaterial?mMaterial->pixelShaderBytecode():mMesh?mMesh->pixelShaderBytecode():mAttachment?mAttachment->pixelShaderBytecode():mAvatar.pixelShaderBytecode(); }
    ID3D12Resource* geometryMetadataOutput() const { return mMaterial?mMaterial->geometryMetadataOutput():mMesh?mMesh->geometryMetadataOutput():mAttachment?mAttachment->geometryMetadataOutput():nullptr; }
    ID3D12Fence* completionFence() const { return mMaterial?mMaterial->completionFence():mMesh?mMesh->completionFence():mAttachment?mAttachment->completionFence():mAvatar.completionFence(); }
    UINT64 recordingValue() const { return mMaterial?mMaterial->recordingValue():mMesh?mMesh->recordingValue():mAttachment?mAttachment->recordingValue():mAvatar.recordingValue(); }
    bool poisoned() const { return mMaterial?mMaterial->poisoned():mMesh?mMesh->poisoned():mAttachment?mAttachment->poisoned():mAvatar.poisoned(); }
    unsigned nativeDefaultProbePostPasses() const {return mMaterial?mMaterial->nativeDefaultProbePostPasses():0;}
    unsigned nativeDefaultProbeMaterialPipelineCount() const {return mMaterial?mMaterial->nativeDefaultProbePipelineCount():0;}
    HRESULT submit() { return mMaterial?mMaterial->submit():mMesh?mMesh->submit():mAttachment?mAttachment->submit():mAvatar.submit(); }
    HRESULT ready() { return mMaterial?mMaterial->ready():mMesh?mMesh->ready():mAttachment?mAttachment->ready():mAvatar.ready(); }
    HRESULT wait(DWORD timeout=5000) { return mMaterial?mMaterial->wait(timeout):mMesh?mMesh->wait(timeout):mAttachment?mAttachment->wait(timeout):mAvatar.wait(timeout); }
};
}
