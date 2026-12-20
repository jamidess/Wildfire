// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_tree.h"
#include "firedodo_native_sky_upload.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstring>

namespace firedodo_native
{
// Immutable CPU snapshot -> explicit D3D12 upload owners.  Creation never
// submits work; the caller owns command-list submission and upload retirement.
class TreeResourceSet
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrvHeap,mSamplerHeap;
    SkyTextureUpload mTexture;
    std::vector<TreeDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    TreeIdentity mIdentity{};
    bool mUploaded=false;
public:
    TreeResourceSet()=default;
    TreeResourceSet(const TreeResourceSet&)=delete;
    TreeResourceSet& operator=(const TreeResourceSet&)=delete;
    TreeResourceSet(TreeResourceSet&&)=default;
    TreeResourceSet& operator=(TreeResourceSet&&)=default;

    void clear()
    {
        mVertices.Reset(); mIndices.Reset(); mSrvHeap.Reset(); mSamplerHeap.Reset();
        mTexture={}; mDraws.clear(); mVertexView={}; mIndexView={}; mIdentity={};
        mUploaded=false;
    }
    bool ready() const
    {
        return mIdentity.valid() && mVertices && mIndices && mTexture.texture &&
            mSrvHeap && mSamplerHeap && !mDraws.empty();
    }
    const TreeIdentity& identity() const { return mIdentity; }
    const std::vector<TreeDraw>& draws() const { return mDraws; }
    ID3D12DescriptorHeap* srvHeap() const { return mSrvHeap.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const { return mSamplerHeap.Get(); }
    const D3D12_VERTEX_BUFFER_VIEW& vertexView() const { return mVertexView; }
    const D3D12_INDEX_BUFFER_VIEW& indexView() const { return mIndexView; }
    bool stagingHeld() const { return mTexture.staging!=nullptr; }

    HRESULT create(ID3D12Device* device,const TreeSnapshot& source)
    {
        clear();
        if(!device || !source.ready() || source.vertices().empty() || source.indices().empty())
            return E_INVALIDARG;
        TreeResourceSet candidate;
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
        const UINT64 vertexBytes=source.vertices().size()*sizeof(TreeVertex);
        const UINT64 indexBytes=source.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=makeBuffer(vertexBytes,candidate.mVertices,source.vertices().data());
        if(FAILED(hr)) return hr;
        hr=makeBuffer(indexBytes,candidate.mIndices,source.indices().data());
        if(FAILED(hr)) return hr;
        candidate.mVertexView={candidate.mVertices->GetGPUVirtualAddress(),
            static_cast<UINT>(vertexBytes),sizeof(TreeVertex)};
        candidate.mIndexView={candidate.mIndices->GetGPUVirtualAddress(),
            static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        hr=candidate.mTexture.create(device,source.texture()); if(FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.NumDescriptors=1;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSrvHeap));
        if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSamplerHeap));
        if(FAILED(hr)) return hr;
        device->CreateShaderResourceView(candidate.mTexture.texture.Get(),&candidate.mTexture.srv,
            candidate.mSrvHeap->GetCPUDescriptorHandleForHeapStart());
        auto nativeSampler=candidate.mTexture.sampler;
        nativeSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
        device->CreateSampler(&nativeSampler,
            candidate.mSamplerHeap->GetCPUDescriptorHandleForHeapStart());
        candidate.mDraws=source.draws(); candidate.mIdentity=source.identity();
        *this=std::move(candidate); return S_OK;
    }

    bool recordUploads(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        if(!mUploaded)
        {
            if(!mTexture.record(list)) return false;
            mUploaded=true;
        }
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        return true;
    }
    void retireUploads()
    {
        if(mUploaded) mTexture.staging.Reset();
    }
};
}
