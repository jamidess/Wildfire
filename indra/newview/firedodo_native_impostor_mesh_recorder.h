// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_mesh_source.h"
#include "firedodo_native_avatar_resources.h"
#include "firedodo_native_avatar_pipeline.h"
#include "firedodo_native_grass_resources.h"
#include "firedodo_native_grass_pipeline.h"
#include "firedodo_native_impostor_geometry_metadata.h"
#include "firedodo_native_impostor_orientation.h"
#include "firedodo_native_cloud_commands.h"
#include "firedodo_native_terrain_targets.h"

namespace firedodo_native
{
// Source-profile-only PSOs. The shared main-scene shader/resource contracts and
// the historical static max8 source pipeline are deliberately untouched.
class ImpostorMeshSourcePipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::vector<Com<ID3D12PipelineState>> mPipelines;
    std::string mShader;
    Com<ID3DBlob> mPixel;
public:
    static constexpr unsigned samplingRoot=4;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline(std::size_t draw) const { return draw<mPipelines.size()?mPipelines[draw].Get():nullptr; }
    const std::string& pixelShaderSource() const { return mShader; }
    ID3DBlob* pixelShaderBytecode() const { return mPixel.Get(); }
    HRESULT create(ID3D12Device* device,const ImpostorMeshSourcePacket& source,std::string* diagnostic=nullptr)
    {
        if(diagnostic) diagnostic->clear();if(mRoot) return E_UNEXPECTED;
        if(!device || !source.valid()) return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,maskPixel,error,serialized;
        const auto report=[&](HRESULT hr) {
            if(FAILED(hr)&&diagnostic&&error) diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return hr;
        };
        // Physical Y reflection already restores GL quad-row orientation, so
        // canonical implicit derivatives are authoritative. The dedicated b1
        // constant is reserved for this profile's source extent; alphaData.z
        // remains the real object palette size for all skinned invocations.
        mShader=std::string(nativeImpostorGeometrySimpleShader())+
            "\ncbuffer ImpostorMeshSourceSampling:register(b1) { float sourcePackedViewport; };\n";
        const D3D_SHADER_MACRO opaque[]={{"FIREDODO_OPAQUE_SIMPLE","1"},{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
        HRESULT hr=D3DCompile(mShader.data(),mShader.size(),"native-impostor-mesh-source",opaque,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);if(FAILED(hr)) return report(hr);
        error.Reset();hr=D3DCompile(mShader.data(),mShader.size(),"native-impostor-mesh-source",opaque,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);if(FAILED(hr)) return report(hr);
        const bool masked=std::any_of(source.draws.begin(),source.draws.end(),[](const ImpostorMeshSourceDraw& draw){return draw.family==ImpostorMeshSourceFamily::Mask;});
        if(masked) {
            const D3D_SHADER_MACRO mask[]={{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
            error.Reset();hr=D3DCompile(mShader.data(),mShader.size(),"native-impostor-mesh-mask-source",mask,nullptr,
                "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&maskPixel,&error);if(FAILED(hr)) return report(hr);
        }
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[5]={};
        roots[GrassGraphicsPipeline::constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[GrassGraphicsPipeline::constantRoot].Constants={0,0,GrassGraphicsPipeline::constantWords};
        roots[GrassGraphicsPipeline::constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at) {
            roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[at+1].DescriptorTable={1,&ranges[at]};
            roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        roots[GrassGraphicsPipeline::skinRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        roots[GrassGraphicsPipeline::skinRoot].Descriptor={1,0};roots[GrassGraphicsPipeline::skinRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        roots[samplingRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;roots[samplingRoot].Constants={1,0,1};
        roots[samplingRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        static_assert(GrassGraphicsPipeline::constantWords+1+1+2+1<=64,"Mesh source root arguments remain within D3D12's64 DWORD bound");
        const D3D12_ROOT_SIGNATURE_DESC root={5,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr)) return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=false;
        for(const auto& draw:source.draws) {
            const auto& captured=draw.state;auto* shader=draw.family==ImpostorMeshSourceFamily::Mask?maskPixel.Get():pixel.Get();
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state={};state.pRootSignature=mRoot.Get();
            state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};state.PS={shader->GetBufferPointer(),shader->GetBufferSize()};
            state.InputLayout={layout,5};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;
            state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.DepthClipEnable=TRUE;
            state.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:(captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT);
            state.RasterizerState.FrontCounterClockwise=captured.frontFace!=0x0901?TRUE:FALSE;
            state.BlendState.IndependentBlendEnable=TRUE;state.NumRenderTargets=4;
            for(unsigned plane=0;plane<4;++plane) {
                auto& blend=state.BlendState.RenderTarget[plane];blend.BlendEnable=FALSE;
                blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
                blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
                state.RTVFormats[plane]=plane<3?config.format(plane):impostorGeometryMetadataFormat;
            }
            state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;state.DepthStencilState.DepthEnable=TRUE;
            state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            Com<ID3D12PipelineState> pipeline;hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));if(FAILED(hr)) return hr;
            mPipelines.push_back(std::move(pipeline));
        }
        mPixel=std::move(pixel);return S_OK;
    }
};

// A single complete source transaction. All static/skinned SIMPLE/MASK runs,
// optional system eyes/body and raster provenance share the original D24 and
// three source material allocations. The cache retains this owner until the
// authoritative fence retires; source GL pixels are never an input.
class ImpostorMeshSourceRecorder
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct State {
        Com<ID3D12Device> device;
        ImpostorMeshSourcePacket source;
        ImpostorMeshSourcePipeline meshPipeline;
        ImpostorGeometryAvatarPipeline avatarPipeline;
        GrassResourceSet meshResources;AvatarResourceSet avatarResources;
        Com<ID3D12Resource> palettes,avatarConstants;
        std::vector<UINT64> paletteOffsets;
        TerrainTargetSet targets;
        ImpostorGeometryMetadataTarget geometry;
        ImpostorSourceOrientation orientation;
        CloudCommandContext commands;
        bool recorded=false,submitted=false,output=false,poisoned=false;
    };
    std::unique_ptr<State> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
        D3D12_RESOURCE_BARRIER barrier={};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};list->ResourceBarrier(1,&barrier);
    }
    static HRESULT upload(ID3D12Device* device,const void* bytes,std::size_t size,Com<ID3D12Resource>& output) {
        if(!device || !bytes || !size) return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_UPLOAD;D3D12_RESOURCE_DESC description={};
        description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;description.Width=size;description.Height=description.DepthOrArraySize=description.MipLevels=1;
        description.SampleDesc.Count=1;description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&description,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));if(FAILED(hr)) return hr;
        void* mapped=nullptr;const D3D12_RANGE empty={0,0};hr=output->Map(0,&empty,&mapped);if(FAILED(hr)) return hr;
        std::memcpy(mapped,bytes,size);const D3D12_RANGE written={0,size};output->Unmap(0,&written);return S_OK;
    }
    static std::vector<std::uint8_t> avatarConstants(const ImpostorMeshSourcePacket& source) {
        std::vector<std::uint8_t> bytes(source.avatar.draws().size()*AvatarGraphicsPipeline::constantStride,0);
        for(std::size_t at=0;at<source.avatar.draws().size();++at) {
            const auto& pose=source.avatarView.matrices[at];const auto& state=source.avatar.states()[at];
            std::array<float,AvatarGraphicsPipeline::constantWords> data{};
            std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),data.begin());
            std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),data.begin()+16);std::copy_n(pose.textureMatrix.begin(),8,data.begin()+28);
            data[36]=pose.body?1.f:0.f;data[37]=pose.cloth?1.f:0.f;data[38]=state.minimumAlpha;
            std::copy(pose.wind.begin(),pose.wind.end(),data.begin()+40);std::copy(pose.sine.begin(),pose.sine.end(),data.begin()+44);
            std::copy(pose.gravity.begin(),pose.gravity.end(),data.begin()+48);std::array<std::uint32_t,4> swizzle{};
            for(unsigned lane=0;lane<4;++lane) {const auto value=state.textureSwizzle[lane];swizzle[lane]=value==0?4:value==1?5:value-6403;}
            std::memcpy(data.data()+52,swizzle.data(),sizeof(swizzle));
            for(unsigned row=0;row<45;++row)std::copy(pose.palette[row].begin(),pose.palette[row].end(),data.begin()+56+row*4);
            applyImpostorAvatarRasterConstants(pose,source.rasterSelection(),data);
            std::memcpy(bytes.data()+at*AvatarGraphicsPipeline::constantStride,data.data(),sizeof(data));
        }return bytes;
    }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,const ImpostorMeshSourcePacket& source,
        std::string* diagnostic=nullptr,ImpostorSourceSamplingPolicy samplingPolicy=ImpostorSourceSamplingPolicy::Auto)
    {
        if(diagnostic) diagnostic->clear();if(m) return E_UNEXPECTED;
        if(!device || !queue || !source.valid() || !validImpostorSourceSamplingPolicy(samplingPolicy)) return E_INVALIDARG;
        try {
            auto candidate=std::make_unique<State>();candidate->device=device;candidate->source=source;
            HRESULT hr=candidate->commands.create(device,queue);if(FAILED(hr)) return hr;
            hr=candidate->meshPipeline.create(device,source,diagnostic);if(FAILED(hr)) return hr;
            hr=candidate->meshResources.create(device,source.geometry);if(FAILED(hr)) return hr;
            std::vector<std::array<float,12>> palettes{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
            for(const auto& pose:source.view.matrices) {
                candidate->paletteOffsets.push_back(pose.skin.joints.empty()?0:palettes.size()*sizeof(palettes[0]));
                palettes.insert(palettes.end(),pose.skin.joints.begin(),pose.skin.joints.end());
            }
            hr=upload(device,palettes.data(),palettes.size()*sizeof(palettes[0]),candidate->palettes);if(FAILED(hr)) return hr;
            if(source.hasAvatar()) {
                hr=candidate->avatarPipeline.create(device,source.avatar,diagnostic,ImpostorSourceSamplingPolicy::CanonicalReference,0,DXGI_FORMAT_UNKNOWN,true);if(FAILED(hr)) return hr;
                hr=candidate->avatarResources.create(device,source.avatar);if(FAILED(hr)) return hr;
                const auto constants=avatarConstants(source);hr=upload(device,constants.data(),constants.size(),candidate->avatarConstants);if(FAILED(hr)) return hr;
            }
            TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=false;
            hr=candidate->targets.prepare(device,config,source.view.width,source.view.height,DXGI_FORMAT_D24_UNORM_S8_UINT,&source.view.clear);if(FAILED(hr)) return hr;
            hr=candidate->geometry.create(device,source.extent());if(FAILED(hr)) return hr;
            hr=candidate->orientation.create(device,config,true,diagnostic);if(FAILED(hr)) return hr;
            m=std::move(candidate);return S_OK;
        } catch(const std::bad_alloc&) {return E_OUTOFMEMORY;}catch(...) {return E_FAIL;}
    }
    HRESULT record()
    {
        if(!m || m->poisoned || m->recorded || m->submitted) return E_UNEXPECTED;
        HRESULT hr=m->commands.begin(m->meshPipeline.pipeline(0));if(FAILED(hr)) return hr;
        m->poisoned=true;auto* list=m->commands.list();
        hr=m->targets.reserve(m->commands.fence(),m->commands.recordingValue());if(FAILED(hr)) return hr;
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE,4> rtv{};
        for(unsigned plane=0;plane<3;++plane) {rtv[plane]=m->targets.rtv(plane);list->ClearRenderTargetView(rtv[plane],m->source.view.clear.data(),0,nullptr);}
        rtv[3]=m->geometry.rtv();const std::array<float,4> empty{};list->ClearRenderTargetView(rtv[3],empty.data(),0,nullptr);
        const auto dsv=m->targets.dsv();list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);list->OMSetRenderTargets(4,rtv.data(),FALSE,&dsv);
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(m->source.view.width),static_cast<float>(m->source.view.height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(m->source.view.width),static_cast<LONG>(m->source.view.height)};
        list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&scissor);
        if(!m->meshResources.recordUploads(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* meshHeaps[]={m->meshResources.srvHeap(),m->meshResources.samplerHeap()};list->SetDescriptorHeaps(2,meshHeaps);
        list->SetGraphicsRootSignature(m->meshPipeline.root());const auto packed=packImpostorAvatarRasterViewport(m->source.view.width,m->source.view.height);
        list->SetGraphicsRoot32BitConstants(ImpostorMeshSourcePipeline::samplingRoot,1,&packed,0);
        for(std::size_t at=0;at<m->source.geometry.draws().size();++at) {
            const auto& draw=m->source.geometry.draws()[at];const auto& pose=m->source.view.matrices[at];
            std::array<float,GrassGraphicsPipeline::constantWords> constants{};
            std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),constants.begin());
            for(unsigned lane=0;lane<4;++lane) constants[4+lane]=-constants[4+lane];
            std::copy(pose.modelView.begin(),pose.modelView.end(),constants.begin()+16);std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),constants.begin()+32);
            std::copy_n(draw.textureMatrix.begin(),4,constants.begin()+44);std::copy_n(draw.textureMatrix.begin()+4,4,constants.begin()+48);
            constants[52]=draw.alphaCutoff;constants[53]=draw.skinned?1.f:0.f;constants[54]=static_cast<float>(pose.skin.joints.size());
            std::uint32_t triangle=0;if(!impostorGeometryMetadataTriangleBase(draw,triangle)) return E_INVALIDARG;constants[55]=static_cast<float>(triangle);
            list->SetPipelineState(m->meshPipeline.pipeline(at));list->SetGraphicsRoot32BitConstants(GrassGraphicsPipeline::constantRoot,GrassGraphicsPipeline::constantWords,constants.data(),0);
            list->SetGraphicsRootShaderResourceView(GrassGraphicsPipeline::skinRoot,m->palettes->GetGPUVirtualAddress()+m->paletteOffsets[at]);
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::textureRoot,m->meshResources.srv(draw.textureIndex));
            list->SetGraphicsRootDescriptorTable(GrassGraphicsPipeline::samplerRoot,m->meshResources.sampler(draw.textureIndex));
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        if(m->source.hasAvatar()) {
            if(!m->avatarResources.recordUploads(list)) return E_UNEXPECTED;
            ID3D12DescriptorHeap* heaps[]={m->avatarResources.srvHeap(),m->avatarResources.samplerHeap()};list->SetDescriptorHeaps(2,heaps);list->SetGraphicsRootSignature(m->avatarPipeline.root());
            for(std::size_t at=0;at<m->source.avatar.draws().size();++at) {
                const auto& draw=m->source.avatar.draws()[at];const auto& state=m->source.avatar.states()[at];
                list->SetPipelineState(m->avatarPipeline.pipeline(state));const auto blend=avatarNativeBlendConstant(state);list->OMSetBlendFactor(blend.data());
                list->SetGraphicsRootConstantBufferView(AvatarGraphicsPipeline::constantRoot,m->avatarConstants->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride);
                list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::textureRoot,m->avatarResources.srv(draw.textureIndex));
                list->SetGraphicsRootDescriptorTable(AvatarGraphicsPipeline::samplerRoot,m->avatarResources.sampler(draw.samplerIndex));list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
            }
        }
        for(unsigned plane=0;plane<4;++plane)transition(list,m->targets.resource(plane),plane==3?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,m->geometry.resource(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        hr=m->orientation.record(list,m->targets,m->geometry.resource(),m->source.view.width,m->source.view.height,m->commands.fence(),m->commands.recordingValue());if(FAILED(hr)) return hr;
        m->recorded=m->output=true;m->poisoned=false;return S_OK;
    }
    ID3D12GraphicsCommandList* readbackCommands() const {return m&&m->recorded&&!m->poisoned?m->commands.list():nullptr;}
    ID3D12Resource* output(unsigned plane) const {return m&&m->output&&!m->poisoned&&plane<3?m->orientation.output(plane):nullptr;}
    ID3D12Resource* depthOutput() const {return m&&m->output&&!m->poisoned?m->orientation.depthOutput():nullptr;}
    ID3D12Resource* geometryMetadataOutput() const {return m&&m->output&&!m->poisoned?m->orientation.geometryOutput():nullptr;}
    ID3D12Fence* completionFence() const {return m?m->commands.fence():nullptr;}
    UINT64 recordingValue() const {return m&&!m->poisoned?m->commands.recordingValue():0;}
    float sourceRasterViewport() const {return 0;}
    ImpostorAvatarRasterMode sourceRasterMode() const {return m&&m->output&&!m->poisoned?ImpostorAvatarRasterMode::DepthOnlyMirrored:ImpostorAvatarRasterMode::Disabled;}
    bool sourceYMirrored() const {return m&&m->output&&!m->poisoned;}
    ImpostorSourceSamplingPolicy samplingPolicy() const {return ImpostorSourceSamplingPolicy::CanonicalReference;}
    const std::string& pixelShaderSource() const {static const std::string empty;return m?m->meshPipeline.pixelShaderSource():empty;}
    ID3DBlob* pixelShaderBytecode() const {return m?m->meshPipeline.pixelShaderBytecode():nullptr;}
    bool poisoned() const {return m&&(m->poisoned||m->commands.poisoned());}
    HRESULT submit() {if(!m||m->poisoned||!m->recorded||m->submitted)return E_UNEXPECTED;m->recorded=false;m->submitted=true;const auto hr=m->commands.submit();if(FAILED(hr))m->poisoned=true;return hr;}
    HRESULT ready() {if(!m||m->poisoned||!m->submitted||m->recorded)return E_UNEXPECTED;const auto hr=m->commands.ready();if(FAILED(hr)){if(m->commands.poisoned())m->poisoned=true;return hr;}m->meshResources.retireUploads();if(m->source.hasAvatar())m->avatarResources.retireUploads();return S_OK;}
    HRESULT wait(DWORD timeout=5000) {if(!m||m->poisoned||!m->submitted||m->recorded)return E_UNEXPECTED;const auto hr=m->commands.wait(timeout);if(FAILED(hr)){if(m->commands.poisoned())m->poisoned=true;return hr;}return ready();}
};
}
