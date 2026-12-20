// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include "firedodo_native_sky_upload.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstring>

namespace firedodo_native
{
// Immutable avatar snapshot -> explicit D3D12 upload owners.  Texture and
// sampler descriptors remain draw-addressable so a captured avatar pass may
// retain more than one resident atlas without rebinding any OpenGL object.
class AvatarResourceSet
{
    static_assert(AvatarSnapshot::maxSamplers<=D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE,
        "Captured textures must fit the shader-visible sampler heap");
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrvHeap,mSamplerHeap;
    std::vector<SkyTextureUpload> mTextures;
    std::vector<AvatarDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    GrassIdentity mIdentity{};
    UINT mSrvStep=0,mSamplerStep=0,mSamplerCount=0;
    bool mUploaded=false;
public:
    AvatarResourceSet()=default;
    AvatarResourceSet(const AvatarResourceSet&)=delete;
    AvatarResourceSet& operator=(const AvatarResourceSet&)=delete;
    AvatarResourceSet(AvatarResourceSet&&)=default;
    AvatarResourceSet& operator=(AvatarResourceSet&&)=default;

    void clear()
    {
        mVertices.Reset(); mIndices.Reset(); mSrvHeap.Reset(); mSamplerHeap.Reset();
        mTextures.clear(); mDraws.clear(); mVertexView={}; mIndexView={}; mIdentity={};
        mSrvStep=mSamplerStep=mSamplerCount=0; mUploaded=false;
    }
    bool ready() const
    {
        if(!mIdentity.valid() || !mVertices || !mIndices || !mSrvHeap || !mSamplerHeap ||
           mTextures.empty() || mDraws.empty()) return false;
        for(const auto& draw:mDraws)
            if(draw.textureIndex>=mTextures.size() || draw.samplerIndex>=mSamplerCount) return false;
        return true;
    }
    const std::vector<AvatarDraw>& draws() const { return mDraws; }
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

    // Samplers are deduplicated by exact interpretation including accessible mip
    // count, independently of immutable material image ownership.
    HRESULT create(ID3D12Device* device,const AvatarSnapshot& source)
    {
        clear();
        if(!device || !source.ready() || source.vertices().empty() || source.indices().empty() ||
           source.textures().size()>AvatarSnapshot::maxTextures || source.samplerTextureIndices().empty() ||
           source.samplerTextureIndices().size()>AvatarSnapshot::maxSamplers)
            return E_INVALIDARG;
        AvatarResourceSet candidate;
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
        const UINT64 vertexBytes=source.vertices().size()*sizeof(AvatarVertex);
        const UINT64 indexBytes=source.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=makeBuffer(vertexBytes,candidate.mVertices,source.vertices().data());
        if(FAILED(hr)) return hr;
        hr=makeBuffer(indexBytes,candidate.mIndices,source.indices().data());
        if(FAILED(hr)) return hr;
        candidate.mVertexView={candidate.mVertices->GetGPUVirtualAddress(),
            static_cast<UINT>(vertexBytes),sizeof(AvatarVertex)};
        candidate.mIndexView={candidate.mIndices->GetGPUVirtualAddress(),
            static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        candidate.mTextures.resize(source.textures().size());
        for(std::size_t index=0;index<source.textures().size();++index)
        {
            hr=candidate.mTextures[index].create(device,source.textures()[index]);
            if(FAILED(hr)) return hr;
        }
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={};
        descriptor.NumDescriptors=static_cast<UINT>(candidate.mTextures.size());
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSrvHeap));
        if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        candidate.mSamplerCount=static_cast<UINT>(source.samplerTextureIndices().size());
        descriptor.NumDescriptors=candidate.mSamplerCount;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSamplerHeap));
        if(FAILED(hr)) return hr;
        candidate.mSrvStep=device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        candidate.mSamplerStep=device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto srv=candidate.mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        auto sampler=candidate.mSamplerHeap->GetCPUDescriptorHandleForHeapStart();
        for(const auto& texture:candidate.mTextures) {
            device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv);
            srv.ptr+=candidate.mSrvStep;
        }
        for(auto image:source.samplerTextureIndices()) {
            auto nativeSampler=candidate.mTextures[image].sampler;
            // ComparisonFunc is ignored by noncomparison filters. Give the
            // native descriptor its neutral value without changing captured
            // sampler provenance, filtering, addressing or mip interpretation.
            if(D3D12_DECODE_FILTER_REDUCTION(nativeSampler.Filter)!=D3D12_FILTER_REDUCTION_TYPE_COMPARISON)
                nativeSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            device->CreateSampler(&nativeSampler,sampler);
            sampler.ptr+=candidate.mSamplerStep;
        }
        candidate.mDraws=source.draws(); candidate.mIdentity=source.identity();
        *this=std::move(candidate); return S_OK;
    }

    bool recordUploads(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        if(!mUploaded)
        {
            for(const auto& texture:mTextures) if(!texture.record(list)) return false;
            mUploaded=true;
        }
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        return true;
    }
    void retireUploads()
    {
        if(mUploaded) for(auto& texture:mTextures) texture.staging.Reset();
    }
};
}
