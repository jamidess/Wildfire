// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_sky_upload.h"
#include "firedodo_native_copy_texture_bindings.h"
#include "firedodo_native_finalized_texture_bindings.h"
#include "firedodo_native_grass_copy_geometry.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstring>

namespace firedodo_native
{
// Immutable grass snapshot -> explicit D3D12 upload owners.  Texture and
// sampler descriptors remain draw-addressable so a captured grass pass may
// retain more than one resident atlas without rebinding any OpenGL object.
class GrassResourceSet
{
    static_assert(GrassSnapshot::maxCaptureTextures<=D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE,
        "Captured textures must fit the shader-visible sampler heap");
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrvHeap,mSamplerHeap;
    std::vector<SkyTextureUpload> mTextures;
    NativeCopyTextureBindings mCopyTextures;
    NativeFinalizedTextureBindings mFinalizedTextures;
    NativeCopyGeometryBinding mCopyGeometry;
    std::vector<GrassDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    GrassIdentity mIdentity{};
    UINT mSrvStep=0,mSamplerStep=0;
    bool mUploaded=false;
public:
    GrassResourceSet()=default;
    GrassResourceSet(const GrassResourceSet&)=delete;
    GrassResourceSet& operator=(const GrassResourceSet&)=delete;
    GrassResourceSet(GrassResourceSet&&)=default;
    GrassResourceSet& operator=(GrassResourceSet&&)=default;

    void clear()
    {
        mVertices.Reset(); mIndices.Reset(); mSrvHeap.Reset(); mSamplerHeap.Reset();
        mCopyTextures=NativeCopyTextureBindings{};
        mFinalizedTextures=NativeFinalizedTextureBindings{};
        mCopyGeometry=NativeCopyGeometryBinding{};
        mTextures.clear(); mDraws.clear(); mVertexView={}; mIndexView={}; mIdentity={};
        mSrvStep=mSamplerStep=0; mUploaded=false;
    }
    bool ready() const
    {
        const bool geometry=mCopyGeometry.created()?
            mCopyGeometry.view().vertexBuffer && mCopyGeometry.view().indexBuffer:
            mVertices && mIndices;
        if(!mIdentity.valid() || !geometry || !mSrvHeap || !mSamplerHeap ||
           mTextures.empty() || mDraws.empty()) return false;
        for(const auto& draw:mDraws) if(draw.textureIndex>=mTextures.size()) return false;
        return true;
    }
    const std::vector<GrassDraw>& draws() const { return mDraws; }
    ID3D12DescriptorHeap* srvHeap() const { return mSrvHeap.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const { return mSamplerHeap.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE srv(unsigned index) const
    {
        auto handle=mSrvHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=static_cast<UINT64>(index)*mSrvStep; return handle;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE sampler(unsigned index) const
    {
        auto handle=mSamplerHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=static_cast<UINT64>(index)*mSamplerStep; return handle;
    }
    bool stagingHeld() const
    {
        for(const auto& texture:mTextures) if(texture.staging) return true;
        return false;
    }

    // Extra bounded SRV slots are initialized by the owning scene recorder;
    // material sampler count and image indices retain their original layout.
    HRESULT create(ID3D12Device* device,const GrassSnapshot& source,UINT additionalSrvDescriptors=0,
        NativeCopyTextureCache* copyCache=nullptr,GrassGeometryCopyPacket* copyGeometry=nullptr,
        NativeCopyTextureBindings* preparedTextures=nullptr,
        NativeFinalizedTextureBindings* preparedFinalized=nullptr)
    {
        clear();
        if(!device || !source.ready() || source.vertices().empty() || source.indices().empty() ||
           source.textures().size()>GrassSnapshot::maxCaptureTextures ||
           additionalSrvDescriptors>GrassSnapshot::maxCaptureTextures)
            return E_INVALIDARG;
        if(preparedFinalized && (copyCache || preparedTextures ||
            !preparedFinalized->matchesDevice(device) || source.identity().epoch!=preparedFinalized->epoch() ||
            !preparedFinalized->preparedFor(source.textures()))) return E_INVALIDARG;
        if(preparedFinalized)
        {
            const HRESULT valid=preparedFinalized->validForUse();
            if(valid!=S_OK) return valid;
        }
        GrassResourceSet candidate;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        const auto makeBuffer=[&](UINT64 bytes,Com<ID3D12Resource>& output,const void* data) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));
            if(FAILED(hr)) return hr;
            void* mapped=nullptr; D3D12_RANGE empty={0,0};
            hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
            const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)};
            output->Unmap(0,&written); return S_OK;
        };
        const UINT64 vertexBytes=source.vertices().size()*sizeof(GrassVertex);
        const UINT64 indexBytes=source.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=S_OK;
        if(copyGeometry)
        {
            hr=candidate.mCopyGeometry.create(*copyGeometry,source);
            if(hr!=S_OK) return hr; // Pending is E_PENDING, never a partial success.
            Com<ID3D12Device> geometryDevice; Com<IUnknown> expected,actual;
            hr=device->QueryInterface(IID_PPV_ARGS(&expected));
            if(SUCCEEDED(hr)) hr=candidate.mCopyGeometry.view().vertexBuffer->GetDevice(IID_PPV_ARGS(&geometryDevice));
            if(SUCCEEDED(hr)) hr=geometryDevice.As(&actual);
            if(FAILED(hr)) return hr;
            if(expected.Get()!=actual.Get()) return E_INVALIDARG;
            candidate.mVertexView=candidate.mCopyGeometry.view().vertexView;
            candidate.mIndexView=candidate.mCopyGeometry.view().indexView;
        }
        else
        {
            hr=makeBuffer(vertexBytes,candidate.mVertices,source.vertices().data());
            if(FAILED(hr)) return hr;
            hr=makeBuffer(indexBytes,candidate.mIndices,source.indices().data());
            if(FAILED(hr)) return hr;
            candidate.mVertexView={candidate.mVertices->GetGPUVirtualAddress(),
                static_cast<UINT>(vertexBytes),sizeof(GrassVertex)};
            candidate.mIndexView={candidate.mIndices->GetGPUVirtualAddress(),
                static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        }
        candidate.mTextures.resize(source.textures().size());
        if(preparedTextures && (!copyCache || preparedTextures->cache()!=copyCache ||
            !preparedTextures->preparedFor(source.textures()))) return E_INVALIDARG;
        if(copyCache && !preparedTextures)
        {
            hr=candidate.mCopyTextures.create(*copyCache,source.textures());
            if(hr!=S_OK) return hr;
        }
        else if(!copyCache && !preparedFinalized) for(std::size_t index=0;index<source.textures().size();++index)
        {
            hr=candidate.mTextures[index].create(device,source.textures()[index]);
            if(FAILED(hr)) return hr;
        }
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={};
        descriptor.NumDescriptors=static_cast<UINT>(candidate.mTextures.size())+additionalSrvDescriptors;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSrvHeap));
        if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        descriptor.NumDescriptors=static_cast<UINT>(candidate.mTextures.size());
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSamplerHeap));
        if(FAILED(hr)) return hr;
        candidate.mSrvStep=device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        candidate.mSamplerStep=device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto srv=candidate.mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        auto sampler=candidate.mSamplerHeap->GetCPUDescriptorHandleForHeapStart();
        for(std::size_t index=0;index<candidate.mTextures.size();++index)
        {
            const auto& texture=candidate.mTextures[index];
            const auto* bindings=preparedTextures?preparedTextures:&candidate.mCopyTextures;
            const auto* copy=bindings->created()?&bindings->view(index):nullptr;
            NativeCachedTextureLease finalized;
            if(preparedFinalized)
            {
                hr=preparedFinalized->textureView(index,finalized);
                if(hr!=S_OK) return hr;
            }
            auto* image=preparedFinalized?finalized.texture:copy?copy->texture:texture.texture.Get();
            const auto* imageSrv=preparedFinalized?&finalized.srv:copy?&copy->srv:&texture.srv;
            device->CreateShaderResourceView(image,imageSrv,srv);
            auto nativeSampler=preparedFinalized?finalized.sampler:copy?bindings->sampler(index):texture.sampler;
            if(preparedFinalized)
            {
                hr=preparedFinalized->drawSampler(index,nativeSampler);
                if(hr!=S_OK) return hr;
            }
            // The comparison function has no effect for these filter modes;
            // retain the captured descriptor and normalize only its ignored
            // native descriptor field instead of suppressing debug warnings.
            if(D3D12_DECODE_FILTER_REDUCTION(nativeSampler.Filter)!=D3D12_FILTER_REDUCTION_TYPE_COMPARISON)
                nativeSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            device->CreateSampler(&nativeSampler,sampler);
            srv.ptr+=candidate.mSrvStep; sampler.ptr+=candidate.mSamplerStep;
        }
        candidate.mDraws=source.draws(); candidate.mIdentity=source.identity();
        // Consume exact pre-acquired N leases only after all allocations and
        // descriptor construction succeeded. Never re-query publication N+1.
        if(preparedFinalized)
        {
            const HRESULT valid=preparedFinalized->validForUse();
            if(valid!=S_OK) return valid;
        }
        if(preparedTextures) candidate.mCopyTextures=std::move(*preparedTextures);
        if(preparedFinalized) candidate.mFinalizedTextures=std::move(*preparedFinalized);
        *this=std::move(candidate); return S_OK;
    }

    bool recordUploads(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        if(!mUploaded && !mCopyTextures.created() && !mFinalizedTextures.created())
        {
            for(const auto& texture:mTextures) if(!texture.record(list)) return false;
            mUploaded=true;
        }
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        return true;
    }
    NativeCopyTextureCache* copyCache() const noexcept { return mCopyTextures.cache(); }
    bool usesFinalizedTextures() const noexcept { return mFinalizedTextures.created(); }
    std::uint64_t finalizedReservation() const noexcept { return mFinalizedTextures.reservation(); }
    HRESULT finalizedTextureView(std::size_t index,NativeCachedTextureLease& output) const noexcept
        { return mFinalizedTextures.textureView(index,output); }
    HRESULT finalizedDrawSampler(std::size_t index,D3D12_SAMPLER_DESC& output) const noexcept
        { return mFinalizedTextures.drawSampler(index,output); }
    NativeFinalizedSamplingPolicy finalizedSamplingPolicy() const noexcept
        { return mFinalizedTextures.samplingPolicy(); }
    HRESULT finalizedValidForUse() noexcept
        { return mFinalizedTextures.created()?mFinalizedTextures.validForUse():S_OK; }
    GrassGeometryCopyPacket* copyGeometry() const noexcept { return mCopyGeometry.packet(); }
    bool usesCopyGeometry() const noexcept { return mCopyGeometry.created(); }
    HRESULT geometryView(NativeGeometryCopyView& output) const noexcept
    {
        output={};
        if(!ready() || !mCopyGeometry.created()) return E_UNEXPECTED;
        output=mCopyGeometry.view();
        // Report the exact views bound by recordUploads, including their offsets.
        output.vertexView=mVertexView; output.indexView=mIndexView; return S_OK;
    }
    // Existing callers use these names for the complete set of COPY reads.
    // Acquire is atomic across texture and geometry leases before recording.
    HRESULT acquireCopyTextures()
    {
        const HRESULT finalized=finalizedValidForUse();
        if(finalized!=S_OK) return finalized;
        HRESULT hr=mCopyTextures.created() && !mCopyTextures.acquired()?mCopyTextures.acquire():S_OK;
        if(hr!=S_OK) return hr;
        hr=mCopyGeometry.created()?mCopyGeometry.acquire():S_OK;
        if(hr!=S_OK)
        {
            const HRESULT cancelled=cancelCopyTextures();
            if(cancelled!=S_OK) return cancelled;
        }
        return hr;
    }
    HRESULT cancelCopyTextures() noexcept
    {
        const HRESULT geometry=mCopyGeometry.cancelUnsubmitted();
        const HRESULT textures=mCopyTextures.cancelUnsubmitted();
        const HRESULT hr=geometry!=S_OK?geometry:textures;
        if(hr!=S_OK) poisonCopyTextures(hr);
        return hr;
    }
    void beginCopyReads(ID3D12GraphicsCommandList* list) const
    {
        if(mCopyTextures.created()) mCopyTextures.beginReads(list);
        if(mFinalizedTextures.created()) mFinalizedTextures.beginReads(list);
        if(mCopyGeometry.created()) mCopyGeometry.beginReads(list);
    }
    void endCopyReads(ID3D12GraphicsCommandList* list) const
    {
        if(mCopyGeometry.created()) mCopyGeometry.endReads(list);
        if(mCopyTextures.created()) mCopyTextures.endReads(list);
        if(mFinalizedTextures.created()) mFinalizedTextures.endReads(list);
    }
    void copyExecutionPossible() noexcept
        { mCopyTextures.executionPossible(); mFinalizedTextures.executionPossible(); mCopyGeometry.executionPossible(); }
    HRESULT sealCopyTextures() noexcept
    {
        const HRESULT textures=mCopyTextures.sealSubmitted();
        if(textures!=S_OK) return textures;
        const HRESULT geometry=mCopyGeometry.sealSubmitted();
        return geometry==S_OK?mFinalizedTextures.submissionSucceeded():geometry;
    }
    void poisonCopyTextures(HRESULT reason) noexcept
        { mCopyTextures.poison(reason); mFinalizedTextures.poison(reason); mCopyGeometry.poison(reason); }
    void retireUploads()
    {
        if(mUploaded) for(auto& texture:mTextures) texture.staging.Reset();
    }
};
}
