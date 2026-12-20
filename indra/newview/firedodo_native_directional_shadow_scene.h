// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow.h"
#include "firedodo_native_directional_shadow_shader.h"
#include "firedodo_native_directional_shadow_mask_upload.h"
#include "firedodo_native_terrain_deferred_scene.h"
#include "firedodo_native_opaque_geometry_frame.h"
#include "firedodo_native_directional_contact.h"
#include "firedodo_native_directional_shadow_filter.h"

#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <string>
#include <memory>

namespace firedodo_native
{
namespace directional_shadow_detail
{
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
inline bool sameDevice(ID3D12DeviceChild* object,IUnknown* expected)
{
    Com<ID3D12Device> device; Com<IUnknown> identity;
    return object && SUCCEEDED(object->GetDevice(IID_PPV_ARGS(&device))) &&
        SUCCEEDED(device.As(&identity)) && identity.Get()==expected;
}
inline HRESULT uploadBuffer(ID3D12Device* device,UINT64 bytes,const void* data,
    Com<ID3D12Resource>& result)
{
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
    desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&result));
    if(FAILED(hr) || !data) return hr;
    void* mapped=nullptr; D3D12_RANGE noRead={0,0};
    hr=result->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
    std::memcpy(mapped,data,static_cast<std::size_t>(bytes)); result->Unmap(0,nullptr); return S_OK;
}
inline HRESULT compile(const char* source,const char* entry,const char* target,
    Com<ID3DBlob>& shader,std::string* diagnostics)
{
    Com<ID3DBlob> error;
    HRESULT hr=D3DCompile(source,std::strlen(source),"native-directional-shadow",nullptr,nullptr,
        entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&shader,&error);
    if(FAILED(hr) && diagnostics && error)
        diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
    return hr;
}
inline void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    list->ResourceBarrier(1,&barrier);
}
constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
inline bool sameSampler(const DirectionalShadowMaskImage& a,const DirectionalShadowMaskImage& b)
{
    return a.filter==b.filter && a.u==b.u && a.v==b.v &&
        (!skyTextureUsesMips(a.filter) || a.mips.size()==b.mips.size());
}
}

// The actual immutable light-pass depth maps rendered from the actual captured light passes.
// All source buffers, images, palettes, PSOs and descriptors remain owned until
// the bridge retires the generation's final GPU use.
template<unsigned MapCount,class ParameterPacket>
class SharedShadowMapRenderer
{
    static_assert(MapCount==2 || MapCount==4,"Only actual two/four map banks are admitted");
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
public:
    // Immutable consumers observe this retained proof after their map producer
    // records. Moving/destroying the wrapper cannot create a dangling borrow.
    class RecordingProof
    {
        friend class SharedShadowMapRenderer;
        Com<ID3D12GraphicsCommandList> mList;
    public:
        ID3D12GraphicsCommandList* recordedCommands() const { return mList.Get(); }
    };
private:
    std::shared_ptr<RecordingProof> mRecordingProof;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mDsv,mSrv,mImageSrv,mSamplers;
    std::array<Com<ID3D12Resource>,MapCount> mMaps;
    Com<ID3D12Resource> mVertices,mIndices,mConstants,mSkin,mAvatarSkin;
    Com<ID3D12GraphicsCommandList> mList;
    std::vector<DirectionalShadowMaskUpload> mImages;
    std::vector<unsigned> mImageSamplers,mDrawPipelines;
    std::vector<UINT64> mSkinOffsets,mAvatarSkinOffsets;
    std::vector<DirectionalShadowCasterDraw> mDraws;
    std::array<DirectionalShadowCascadeDraws,MapCount> mCascades{};
    struct Pipeline { DirectionalShadowDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    ParameterPacket mParameters;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    UINT mDsvStep=0,mSrvStep=0,mSamplerStep=0;
    bool mAttempted=false,mCreated=false,mRecorded=false;
    static constexpr unsigned constantWords=60,constantStride=256;
    static bool samePipeline(const DirectionalShadowDrawState& a,const DirectionalShadowDrawState& b)
    {
        return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.depthFunction==b.depthFunction &&
            a.depthClamp==b.depthClamp && a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace &&
            a.frontFace==b.frontFace;
    }
    HRESULT createInternal(ID3D12Device* device,const SharedShadowCasterSnapshot<MapCount,ParameterPacket>& snapshot,
        std::string* diagnostics)
    {
        using namespace directional_shadow_detail;
        mRecordingProof=std::make_shared<RecordingProof>();
        mParameters=snapshot.parameters(); mDraws=snapshot.draws(); mCascades=snapshot.cascades();
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&mDevice)); if(FAILED(hr)) return hr;
        Com<ID3DBlob> vertex,pixel,serialized,error;
        hr=directional_shadow_detail::compile(nativeDirectionalShadowCasterShader(),"vs","vs_5_0",vertex,diagnostics); if(FAILED(hr)) return hr;
        hr=directional_shadow_detail::compile(nativeDirectionalShadowCasterShader(),"ps","ps_5_0",pixel,diagnostics); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER parameters[5]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; parameters[0].Descriptor={0,0};
        for(unsigned index=0;index<2;++index)
        {
            parameters[index+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            parameters[index+1].DescriptorTable={1,&ranges[index]};
            parameters[index+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        parameters[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[3].Descriptor={1,0}; parameters[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        parameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[4].Descriptor={2,0}; parameters[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC root={5,parameters,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) { if(diagnostics && error) diagnostics->assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; }
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(const auto& draw:mDraws)
        {
            const auto& state=draw.state; unsigned index=0;
            for(;index<mPipelines.size();++index) if(samePipeline(state,mPipelines[index].state)) break;
            if(index==mPipelines.size())
            {
                if(mPipelines.size()>=64) return E_INVALIDARG;
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=mRoot.Get();
                desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                desc.InputLayout={input,4}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.DepthClipEnable=state.depthClamp?FALSE:TRUE;
                desc.RasterizerState.FrontCounterClockwise=state.frontFace==0x0901?TRUE:FALSE;
                desc.RasterizerState.CullMode=!state.cullEnabled?D3D12_CULL_MODE_NONE:
                    state.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                desc.DepthStencilState.DepthEnable=state.depthTest;
                desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?
                    D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
                desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
                Pipeline pipeline; pipeline.state=state;
                hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline.value)); if(FAILED(hr)) return hr;
                mPipelines.push_back(std::move(pipeline));
            }
            mDrawPipelines.push_back(index);
        }
        if(!mDraws.empty())
        {
            const UINT64 vertexBytes=snapshot.vertices().size()*sizeof(GrassVertex);
            const UINT64 indexBytes=snapshot.indices().size()*sizeof(std::uint32_t);
            hr=directional_shadow_detail::uploadBuffer(device,vertexBytes,snapshot.vertices().data(),mVertices); if(FAILED(hr)) return hr;
            hr=directional_shadow_detail::uploadBuffer(device,indexBytes,snapshot.indices().data(),mIndices); if(FAILED(hr)) return hr;
            mVertexView={mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(GrassVertex)};
            mIndexView={mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
            std::vector<std::array<float,12>> joints{{{1,0,0,0,0,1,0,0,0,0,1,0}}};
            // A separate raw45 bank keeps objectSkin110's row layout and
            // palette semantics intact. Each avatar draw owns its exact pose.
            std::vector<std::array<float,4>> avatarRows(45);
            for(const auto& draw:mDraws)
            {
                mSkinOffsets.push_back(draw.geometry.skinned?joints.size()*sizeof(joints[0]):0);
                if(draw.geometry.skinned)
                    joints.insert(joints.end(),draw.matrices.skin.joints.begin(),draw.matrices.skin.joints.end());
                mAvatarSkinOffsets.push_back(draw.avatarPose.enabled?avatarRows.size()*sizeof(avatarRows[0]):0);
                if(draw.avatarPose.enabled)
                    avatarRows.insert(avatarRows.end(),draw.avatarPose.palette.begin(),draw.avatarPose.palette.end());
            }
            hr=directional_shadow_detail::uploadBuffer(device,joints.size()*sizeof(joints[0]),joints.data(),mSkin); if(FAILED(hr)) return hr;
            hr=directional_shadow_detail::uploadBuffer(device,avatarRows.size()*sizeof(avatarRows[0]),avatarRows.data(),mAvatarSkin); if(FAILED(hr)) return hr;
            std::vector<std::uint8_t> constants(mDraws.size()*constantStride);
            for(std::size_t index=0;index<mDraws.size();++index)
            {
                const auto& draw=mDraws[index]; const auto& state=draw.state;
                std::array<float,constantWords> data{};
                std::copy(draw.matrices.modelViewProjection.begin(),draw.matrices.modelViewProjection.end(),data.begin());
                std::copy(draw.matrices.modelView.begin(),draw.matrices.modelView.end(),data.begin()+16);
                std::copy_n(draw.geometry.textureMatrix.begin(),8,data.begin()+32);
                std::copy(state.baseColorTransform.begin(),state.baseColorTransform.end(),data.begin()+40);
                data[48]=static_cast<float>(state.mask); data[49]=state.minimumAlpha;
                data[50]=draw.avatarPose.enabled?2.f:draw.geometry.skinned?1.f:0.f;
                data[51]=state.avatarAlpha;
                std::array<std::uint32_t,4> swizzle{};
                for(unsigned channel=0;channel<4;++channel) swizzle[channel]=state.textureSwizzle[channel]==0?4:
                    state.textureSwizzle[channel]==1?5:state.textureSwizzle[channel]-6403;
                std::memcpy(data.data()+52,swizzle.data(),sizeof(swizzle));
                data[56]=state.polygonOffsetFactor;
                data[57]=state.polygonOffsetUnits*state.polygonOffsetDepthUnit;
                data[58]=state.polygonOffsetFill?1.f:0.f;
                data[59]=state.shadowTargetWidth;
                std::memcpy(constants.data()+index*constantStride,data.data(),sizeof(data));
            }
            hr=directional_shadow_detail::uploadBuffer(device,constants.size(),constants.data(),mConstants); if(FAILED(hr)) return hr;
        }
        mImages.resize(snapshot.textures().size());
        for(std::size_t index=0;index<mImages.size();++index)
        { hr=mImages[index].create(device,snapshot.textures()[index]); if(FAILED(hr)) return hr; }
        std::vector<unsigned> samplerImages;
        for(unsigned image=0;image<mImages.size();++image)
        {
            unsigned sampler=0;
            for(;sampler<samplerImages.size();++sampler)
                if(directional_shadow_detail::sameSampler(snapshot.textures()[image],snapshot.textures()[samplerImages[sampler]])) break;
            if(sampler==samplerImages.size()) samplerImages.push_back(image);
            mImageSamplers.push_back(sampler+1);
        }
        if(samplerImages.size()+1>2048) return E_INVALIDARG;
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.NumDescriptors=MapCount;
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&mSrv)); if(FAILED(hr)) return hr;
        heapDesc.NumDescriptors=static_cast<UINT>(mImages.size()+1);
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&mImageSrv)); if(FAILED(hr)) return hr;
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; heapDesc.NumDescriptors=static_cast<UINT>(samplerImages.size()+1);
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&mSamplers)); if(FAILED(hr)) return hr;
        mDsvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        mSrvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        mSamplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        D3D12_SHADER_RESOURCE_VIEW_DESC imageView={}; imageView.Format=DXGI_FORMAT_R8_UNORM;
        imageView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; imageView.Texture2D.MipLevels=1;
        imageView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        auto imageHandle=mImageSrv->GetCPUDescriptorHandleForHeapStart();
        device->CreateShaderResourceView(nullptr,&imageView,imageHandle); imageHandle.ptr+=mSrvStep;
        for(const auto& image:mImages)
        { device->CreateShaderResourceView(image.texture.Get(),&image.srv,imageHandle); imageHandle.ptr+=mSrvStep; }
        D3D12_SAMPLER_DESC nullSampler={}; nullSampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
        nullSampler.AddressU=nullSampler.AddressV=nullSampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        nullSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; nullSampler.MaxLOD=D3D12_FLOAT32_MAX;
        nullSampler.MaxAnisotropy=1;
        auto samplerHandle=mSamplers->GetCPUDescriptorHandleForHeapStart();
        device->CreateSampler(&nullSampler,samplerHandle); samplerHandle.ptr+=mSamplerStep;
        for(auto image:samplerImages)
        {
            auto imageSampler=mImages[image].sampler;
            // Alpha lookup never performs a depth comparison. The shared
            // uploader's ignored ALWAYS value causes a D3D debug warning.
            imageSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            device->CreateSampler(&imageSampler,samplerHandle); samplerHandle.ptr+=mSamplerStep;
        }
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        auto dsv=mDsv->GetCPUDescriptorHandleForHeapStart(); auto srv=mSrv->GetCPUDescriptorHandleForHeapStart();
        for(unsigned cascade=0;cascade<MapCount;++cascade)
        {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=mParameters.cascadeExtent[cascade].width; desc.Height=mParameters.cascadeExtent[cascade].height;
            desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
            D3D12_CLEAR_VALUE clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,
                &clear,IID_PPV_ARGS(&mMaps[cascade])); if(FAILED(hr)) return hr;
            D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=DXGI_FORMAT_D32_FLOAT;
            depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
            device->CreateDepthStencilView(mMaps[cascade].Get(),&depthView,dsv); dsv.ptr+=mDsvStep;
            imageView.Format=DXGI_FORMAT_R32_FLOAT;
            device->CreateShaderResourceView(mMaps[cascade].Get(),&imageView,srv); srv.ptr+=mSrvStep;
        }
        mCreated=true; return S_OK;
    }
public:
    SharedShadowMapRenderer()=default;
    SharedShadowMapRenderer(const SharedShadowMapRenderer&)=delete;
    SharedShadowMapRenderer& operator=(const SharedShadowMapRenderer&)=delete;
    SharedShadowMapRenderer(SharedShadowMapRenderer&&)=default;
    SharedShadowMapRenderer& operator=(SharedShadowMapRenderer&&)=default;
    bool ready() const { return mCreated; }
    bool recorded() const { return mRecorded; }
    ID3D12GraphicsCommandList* recordedCommands() const { return mRecorded?mList.Get():nullptr; }
    std::shared_ptr<const RecordingProof> recordingProof() const { return mCreated?mRecordingProof:nullptr; }
    Id frame() const { return mParameters.identity.frame; }
    const ParameterPacket& parameters() const { return mParameters; }
    std::size_t drawCount() const { return mCreated?mDraws.size():0; }
    std::vector<Com<IUnknown>> retainDependencies() const
    {
        std::vector<Com<IUnknown>> result;
        if(!mCreated) return result;
        // Snapshot admission bounds image/draw/PSO counts. Reserve the exact
        // upper count before retaining COM dependencies, without per-item growth.
        result.reserve(12+MapCount+mImages.size()*2+mPipelines.size());
        const auto retain=[&](IUnknown* object) { if(object) result.emplace_back(object); };
        retain(mDevice.Get()); retain(mRoot.Get()); retain(mDsv.Get()); retain(mSrv.Get());
        retain(mImageSrv.Get()); retain(mSamplers.Get()); retain(mVertices.Get());
        retain(mIndices.Get()); retain(mConstants.Get()); retain(mSkin.Get()); retain(mAvatarSkin.Get()); retain(mList.Get());
        for(const auto& map:mMaps) retain(map.Get());
        for(const auto& image:mImages) { retain(image.texture.Get()); retain(image.staging.Get()); }
        for(const auto& pipeline:mPipelines) retain(pipeline.value.Get());
        return result;
    }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity; return mCreated && device &&
            SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDevice.Get();
    }
    ID3D12Resource* resource(unsigned cascade) const { return mCreated && cascade<MapCount?mMaps[cascade].Get():nullptr; }
    ID3D12DescriptorHeap* srvHeap() const { return mCreated?mSrv.Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv(unsigned cascade) const
    {
        if(!mCreated || cascade>=MapCount) return {};
        auto handle=mSrv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=SIZE_T(cascade)*mSrvStep; return handle;
    }
    HRESULT create(ID3D12Device* device,const SharedShadowCasterSnapshot<MapCount,ParameterPacket>& snapshot,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !snapshot.ready() || !snapshot.parameters().valid()) return E_INVALIDARG;
        mAttempted=true; SharedShadowMapRenderer candidate;
        HRESULT hr=candidate.createInternal(device,snapshot,diagnostics);
        if(SUCCEEDED(hr)) { candidate.mAttempted=true; *this=std::move(candidate); }
        return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list)
    {
        using namespace directional_shadow_detail;
        if(!mCreated || mRecorded) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !directional_shadow_detail::sameDevice(list,mDevice.Get())) return E_INVALIDARG;
        for(const auto& image:mImages) if(!image.record(list)) return E_UNEXPECTED;
        if(!mDraws.empty())
        {
            list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
            list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D12DescriptorHeap* heaps[]={mImageSrv.Get(),mSamplers.Get()}; list->SetDescriptorHeaps(2,heaps);
            list->SetGraphicsRootSignature(mRoot.Get());
        }
        auto dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        for(unsigned cascade=0;cascade<MapCount;++cascade)
        {
            const auto cascadeSize=mParameters.cascadeExtent[cascade];
            D3D12_VIEWPORT viewport={0,0,static_cast<float>(cascadeSize.width),static_cast<float>(cascadeSize.height),0,1};
            D3D12_RECT scissor={0,0,static_cast<LONG>(cascadeSize.width),static_cast<LONG>(cascadeSize.height)};
            list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
            list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
            list->OMSetRenderTargets(0,nullptr,FALSE,&dsv);
            const auto range=mCascades[cascade];
            for(std::size_t index=range.first;index<range.first+range.count;++index)
            {
                const auto& draw=mDraws[index]; const auto& geometry=draw.geometry;
                list->SetPipelineState(mPipelines[mDrawPipelines[index]].value.Get());
                list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+index*constantStride);
                auto image=mImageSrv->GetGPUDescriptorHandleForHeapStart();
                auto sampler=mSamplers->GetGPUDescriptorHandleForHeapStart();
                if(geometry.textureIndex!=UINT32_MAX)
                {
                    image.ptr+=UINT64(geometry.textureIndex+1)*mSrvStep;
                    sampler.ptr+=UINT64(mImageSamplers[geometry.textureIndex])*mSamplerStep;
                }
                list->SetGraphicsRootDescriptorTable(1,image); list->SetGraphicsRootDescriptorTable(2,sampler);
                list->SetGraphicsRootShaderResourceView(3,mSkin->GetGPUVirtualAddress()+mSkinOffsets[index]);
                list->SetGraphicsRootShaderResourceView(4,mAvatarSkin->GetGPUVirtualAddress()+mAvatarSkinOffsets[index]);
                list->DrawIndexedInstanced(geometry.indexCount,1,geometry.firstIndex,
                    static_cast<INT>(geometry.firstVertex),0);
            }
            directional_shadow_detail::transition(list,mMaps[cascade].Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,shaderRead); dsv.ptr+=mDsvStep;
        }
        mList=list; mRecordingProof->mList=list; mRecorded=true; return S_OK;
    }
};

using DirectionalShadowRenderer=SharedShadowMapRenderer<4,DirectionalShadowParameters>;

// The existing layer receiver and the whole opaque receiver share one R32
// visibility plane contract. Lighting consumes it directly on the GPU.
class DirectionalShadowVisibilityFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mOutputSrv;
    Com<ID3D12Resource> mConstants,mOutput;
    std::array<Com<ID3D12Resource>,6> mInputs;
    std::array<Com<IUnknown>,28> mOpaqueDependencies{};
    std::vector<Com<IUnknown>> mShadowDependencies;
    std::unique_ptr<DirectionalShadowFilterFrame> mFilter;
    std::array<float,16> mReceiverInverse{};
    bool mFilterAttempted=false;
    Com<ID3D12GraphicsCommandList> mList;
    Id mFrame=0;
    Extent mExtent;
    bool mAttempted=false,mValid=false;
public:
    DirectionalShadowVisibilityFrame()=default;
    DirectionalShadowVisibilityFrame(const DirectionalShadowVisibilityFrame&)=delete;
    DirectionalShadowVisibilityFrame& operator=(const DirectionalShadowVisibilityFrame&)=delete;
    DirectionalShadowVisibilityFrame(DirectionalShadowVisibilityFrame&&)=default;
    DirectionalShadowVisibilityFrame& operator=(DirectionalShadowVisibilityFrame&&)=default;
    bool valid() const { return mValid; }
    bool validFor(Id frame,Extent extent) const { return mValid && frame==mFrame &&
        extent.width==mExtent.width && extent.height==mExtent.height; }
    Id frame() const { return mFrame; }
    Extent extent() const { return mExtent; }
    ID3D12Resource* rawResource() const { return mValid?mOutput.Get():nullptr; }
    ID3D12Resource* filterRawResource() const { return mValid && mFilter?mFilter->raw():nullptr; }
    ID3D12Resource* firstBlurResource() const { return mValid && mFilter?mFilter->firstBlur():nullptr; }
    bool filtered() const { return mValid && mFilter && mFilter->valid(); }
    ID3D12Resource* resource() const { return filtered()?mFilter->resource():rawResource(); }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv() const
        { return filtered()?mFilter->cpuSrv():(mValid?mOutputSrv->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{}); }
    bool matchesDevice(ID3D12Device* device) const
    {
        Com<IUnknown> identity; return mValid && device &&
            SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDevice.Get();
    }
private:
    HRESULT recordInternal(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const DirectionalShadowRenderer& renderer,Id frame,Extent extent,
        ID3D12Resource* depth,ID3D12Resource* normal,
        const std::array<float,16>* inverseProjectionOverride,
        const DirectionalContactShadowParameters* contact,
        std::array<Com<IUnknown>,28> opaqueDependencies,
        std::vector<Com<IUnknown>> shadowDependencies,std::string* diagnostics)
    {
        using namespace directional_shadow_detail;
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !renderer.ready() || !renderer.recorded() || !renderer.matchesDevice(device) ||
            frame!=renderer.frame() || !extent.valid() ||
            (contact && !contact->validFor(frame,extent))) return E_INVALIDARG;
        Com<IUnknown> identity; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(!sameDevice(list,identity.Get())) return E_INVALIDARG;
        const auto& params=renderer.parameters();
        const auto& inverse=inverseProjectionOverride?*inverseProjectionOverride:params.inverseProjection;
        for(float value:inverse) if(!std::isfinite(value)) return E_INVALIDARG;
        if(params.enabled && !directionalShadowMatrixValid(inverse)) return E_INVALIDARG;
        std::array<ID3D12Resource*,6> inputs{{depth,normal,renderer.resource(0),
            renderer.resource(1),renderer.resource(2),renderer.resource(3)}};
        for(unsigned index=0;index<inputs.size();++index)
        {
            auto* input=inputs[index]; if(!sameDevice(input,identity.Get())) return E_INVALIDARG;
            const auto desc=input->GetDesc(); const auto expected=index<2?extent:params.cascadeExtent[index-2];
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=expected.width ||
                desc.Height!=expected.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count!=1)
                return E_INVALIDARG;
            if(index!=1 && desc.Format!=DXGI_FORMAT_R32_TYPELESS && desc.Format!=DXGI_FORMAT_D32_FLOAT &&
                desc.Format!=DXGI_FORMAT_R32_FLOAT) return E_INVALIDARG;
            if(index==1 && desc.Format!=DXGI_FORMAT_R16G16B16A16_UNORM &&
                desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT && desc.Format!=DXGI_FORMAT_R32G32B32A32_FLOAT)
                return E_INVALIDARG;
        }
        mAttempted=true; DirectionalShadowVisibilityFrame candidate;
        candidate.mDevice=identity; candidate.mFrame=renderer.frame(); candidate.mExtent=extent;
        candidate.mReceiverInverse=inverse;
        candidate.mOpaqueDependencies=std::move(opaqueDependencies);
        candidate.mShadowDependencies=std::move(shadowDependencies);
        Com<ID3DBlob> vertex,pixel,serialized,error;
        const auto* shader=contact?nativeOpaqueDirectionalShadowVisibilityShader():nativeDirectionalShadowVisibilityShader();
        hr=compile(shader,"vs","vs_5_0",vertex,diagnostics); if(FAILED(hr)) return hr;
        hr=compile(shader,"ps","ps_5_0",pixel,diagnostics); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,6,0,0,0};
        D3D12_ROOT_PARAMETER roots[2]={}; roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        roots[0].Descriptor={0,0}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[1].DescriptorTable={1,&range};
        roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL; sampler.MaxLOD=D3D12_FLOAT32_MAX;
        sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL; sampler.MaxAnisotropy=1;
        std::array<D3D12_STATIC_SAMPLER_DESC,2> samplers{{sampler,{}}};
        if(contact)
        {
            auto& depthSampler=samplers[1]; depthSampler.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            const auto address=[](SkyTextureWrap wrap) {
                return wrap==SkyTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                    wrap==SkyTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            };
            depthSampler.AddressU=address(contact->depthWrapU); depthSampler.AddressV=address(contact->depthWrapV);
            depthSampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; depthSampler.MaxAnisotropy=1;
            depthSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; depthSampler.MaxLOD=D3D12_FLOAT32_MAX;
            depthSampler.ShaderRegister=1; depthSampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC root={2,roots,contact?2u:1u,samplers.data(),D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) { if(diagnostics && error) diagnostics->assign(
            static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; }
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&candidate.mRoot));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={}; pipeline.pRootSignature=candidate.mRoot.Get();
        pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1;
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipeline.RasterizerState.DepthClipEnable=TRUE;
        pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED;
        pipeline.NumRenderTargets=1; pipeline.RTVFormats[0]=DXGI_FORMAT_R32_FLOAT;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&candidate.mPipeline)); if(FAILED(hr)) return hr;
        std::array<float,144> constants{};
        std::copy(inverse.begin(),inverse.end(),constants.begin());
        for(unsigned cascade=0;cascade<4;++cascade)
            std::copy(params.eyeToShadow[cascade].begin(),params.eyeToShadow[cascade].end(),constants.begin()+16+cascade*16);
        std::copy(params.clip.begin(),params.clip.end(),constants.begin()+80);
        std::copy(params.sunDirection.begin(),params.sunDirection.end(),constants.begin()+84); constants[87]=params.sunUp?1.f:0.f;
        std::copy(params.moonDirection.begin(),params.moonDirection.end(),constants.begin()+88);
        constants[92]=static_cast<float>(params.cascadeExtent[0].width);
        constants[93]=static_cast<float>(params.cascadeExtent[0].height); constants[94]=params.bias; constants[95]=params.offset;
        constants[96]=params.penumbra; constants[98]=params.replaceShadows?1.f:0.f; constants[99]=params.enabled?1.f:0.f;
        constants[100]=contact?contact->screenResolution[0]:static_cast<float>(extent.width);
        constants[101]=contact?contact->screenResolution[1]:static_cast<float>(extent.height);
        if(contact) {
            std::copy(contact->projection.begin(),contact->projection.end(),constants.begin()+104);
            std::copy(contact->inverseProjection.begin(),contact->inverseProjection.end(),constants.begin()+120);
            constants[136]=static_cast<float>(extent.width); constants[137]=static_cast<float>(extent.height);
            constants[138]=contact->enabled?1.f:0.f; constants[139]=contact->depthLinear?1.f:0.f;
            constants[140]=static_cast<float>(contact->depthWrapU);
            constants[141]=static_cast<float>(contact->depthWrapV);
        }
        std::vector<std::uint8_t> aligned(contact?768:512);
        std::memcpy(aligned.data(),constants.data(),sizeof(float)*(contact?144:104));
        hr=uploadBuffer(device,aligned.size(),aligned.data(),candidate.mConstants); if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.NumDescriptors=6; heapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&candidate.mSrv)); if(FAILED(hr)) return hr;
        heapDesc.NumDescriptors=1; heapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&candidate.mOutputSrv)); if(FAILED(hr)) return hr;
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&candidate.mRtv)); if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=extent.width; desc.Height=extent.height; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.Format=DXGI_FORMAT_R32_FLOAT; desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format; clear.Color[0]=1;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            &clear,IID_PPV_ARGS(&candidate.mOutput)); if(FAILED(hr)) return hr;
        device->CreateRenderTargetView(candidate.mOutput.Get(),nullptr,candidate.mRtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels=1; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(candidate.mOutput.Get(),&view,candidate.mOutputSrv->GetCPUDescriptorHandleForHeapStart());
        auto srv=candidate.mSrv->GetCPUDescriptorHandleForHeapStart();
        const UINT step=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        for(unsigned index=0;index<inputs.size();++index)
        {
            view.Format=index==1?inputs[index]->GetDesc().Format:DXGI_FORMAT_R32_FLOAT;
            device->CreateShaderResourceView(inputs[index],&view,srv); srv.ptr+=step; candidate.mInputs[index]=inputs[index];
        }
        // Allocation, compilation and foreign-device validation all precede
        // the first command, so failure cannot leave a partial receiver pass.
        const auto rtv=candidate.mRtv->GetCPUDescriptorHandleForHeapStart();
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(extent.width),static_cast<float>(extent.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(extent.width),static_cast<LONG>(extent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        ID3D12DescriptorHeap* heaps[]={candidate.mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootSignature(candidate.mRoot.Get()); list->SetPipelineState(candidate.mPipeline.Get());
        list->SetGraphicsRootConstantBufferView(0,candidate.mConstants->GetGPUVirtualAddress());
        list->SetGraphicsRootDescriptorTable(1,candidate.mSrv->GetGPUDescriptorHandleForHeapStart());
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0);
        transition(list,candidate.mOutput.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead);
        candidate.mList=list; candidate.mValid=true; candidate.mAttempted=true; *this=std::move(candidate); return S_OK;
    }
public:
    // Existing layer-local PCF API and its depth/matrix convention are retained.
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const DirectionalShadowRenderer& renderer,const TerrainDeferredSceneFrame& scene,
        const std::array<float,16>* inverseProjectionOverride=nullptr,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!scene.valid()) return E_INVALIDARG;
        return recordInternal(device,list,renderer,scene.frame().number,scene.extent(),
            scene.depth(),scene.resource(2),inverseProjectionOverride,nullptr,{}, {},diagnostics);
    }
    // One whole opaque bank supplies both receivers and cross-layer occluders.
    // The caller orders/retire-checks its producer before recording this pass;
    // retained dependencies keep both producers alive through the final fence.
    // No alpha/water bank or caller-supplied GL depth image is admitted here.
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const DirectionalShadowRenderer& renderer,const OpaqueGeometryFrame& geometry,
        const DirectionalContactShadowParameters* contact,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        if(!device || !geometry.valid() || !geometry.matchesDevice(device) || !contact ||
           !contact->validFor(geometry.frame(),geometry.extent())) return E_INVALIDARG;
        return recordInternal(device,list,renderer,geometry.frame(),geometry.extent(),
            geometry.depth(),geometry.normal(),nullptr,contact,geometry.retainDependencies(),
            renderer.retainDependencies(),diagnostics);
    }
    std::vector<Com<IUnknown>> retainDependencies() const
    {
        if(filtered()) return mFilter->retainDependencies();
        std::vector<Com<IUnknown>> result; if(!mValid) return result;
        result.reserve(45+mShadowDependencies.size());
        const auto retain=[&](IUnknown* value) { if(value) result.emplace_back(value); };
        retain(mDevice.Get()); retain(mRoot.Get()); retain(mPipeline.Get());
        retain(mSrv.Get()); retain(mRtv.Get()); retain(mOutputSrv.Get());
        retain(mConstants.Get()); retain(mOutput.Get()); retain(mList.Get());
        for(const auto& input:mInputs) retain(input.Get());
        for(const auto& value:mOpaqueDependencies) retain(value.Get());
        for(const auto& value:mShadowDependencies) retain(value.Get());
        return result;
    }
    // Filter only this same-list whole-opaque receiver. All parent resources
    // are flattened into retained COM references before publishing the helper;
    // no retained owner points back to this frame and no cycle can form.
    HRESULT recordFilter(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const OpaqueGeometryFrame& geometry,const DirectionalShadowFilterParameters& parameters,
        std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mFilterAttempted || mFilter) return E_UNEXPECTED;
        if(!mValid || !device || !list || list!=mList.Get() || !matchesDevice(device) ||
           !geometry.valid() || !geometry.matchesDevice(device) ||
           !parameters.validFor(mFrame,mExtent) || geometry.frame()!=mFrame ||
           geometry.extent().width!=mExtent.width || geometry.extent().height!=mExtent.height ||
           geometry.depth()!=mInputs[0].Get() || geometry.normal()!=mInputs[1].Get()) return E_INVALIDARG;
        if(parameters.blurEnabled)
            for(const auto& phase:parameters.blur)
                if(!waterAbsorptionProjectionMatches(mReceiverInverse,phase.inverseProjection)) return E_INVALIDARG;
        auto candidate=std::make_unique<DirectionalShadowFilterFrame>();
        auto dependencies=retainDependencies(); mFilterAttempted=true;
        const HRESULT hr=candidate->record(device,list,geometry,mOutput.Get(),parameters,std::move(dependencies),diagnostics);
        if(FAILED(hr)) return hr;
        mFilter=std::move(candidate); return S_OK;
    }
};
}
