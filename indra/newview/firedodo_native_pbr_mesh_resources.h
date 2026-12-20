// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_mesh.h"
#include "firedodo_native_sky_upload.h"

namespace firedodo_native
{
class PbrMeshResourceSet
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrvHeap,mSamplerHeap;
    std::vector<SkyTextureUpload> mTextures;
    std::vector<PbrMeshDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    GrassIdentity mIdentity{};
    UINT mSrvStep=0;
    bool mUploaded=false;
public:
    PbrMeshResourceSet()=default;
    PbrMeshResourceSet(const PbrMeshResourceSet&)=delete;
    PbrMeshResourceSet& operator=(const PbrMeshResourceSet&)=delete;
    PbrMeshResourceSet(PbrMeshResourceSet&&)=default;
    PbrMeshResourceSet& operator=(PbrMeshResourceSet&&)=default;
    bool ready() const { return mIdentity.valid() && mVertices && mIndices && mSrvHeap &&
        mSamplerHeap && !mTextures.empty() && !mDraws.empty(); }
    const std::vector<PbrMeshDraw>& draws() const { return mDraws; }
    ID3D12DescriptorHeap* srvHeap() const { return mSrvHeap.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const { return mSamplerHeap.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE srv(unsigned draw) const {
        auto handle=mSrvHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=static_cast<UINT64>(draw)*4*mSrvStep; return handle;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE sampler() const { return mSamplerHeap->GetGPUDescriptorHandleForHeapStart(); }
    bool stagingHeld() const { for(const auto& texture:mTextures) if(texture.staging) return true; return false; }
    HRESULT create(ID3D12Device* device,const PbrMeshSnapshot& source)
    {
        if(!device || !source.ready()) return E_INVALIDARG;
        PbrMeshResourceSet candidate;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        const auto makeBuffer=[&](UINT64 bytes,Com<ID3D12Resource>& output,const void* data) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output)); if(FAILED(hr)) return hr;
            void* mapped=nullptr; D3D12_RANGE empty={0,0};
            hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
            const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; output->Unmap(0,&written); return S_OK;
        };
        const UINT64 vertexBytes=source.vertices().size()*sizeof(PbrMeshVertex);
        const UINT64 indexBytes=source.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=makeBuffer(vertexBytes,candidate.mVertices,source.vertices().data()); if(FAILED(hr)) return hr;
        // D3D's first provoking vertex must be GL's last. Cyclic permutation
        // preserves the triangle's winding, depth and smooth interpolation.
        auto indices=source.indices();
        for(std::size_t i=0;i<indices.size();i+=3) { const auto a=indices[i];
            indices[i]=indices[i+2]; indices[i+2]=indices[i+1]; indices[i+1]=a; }
        hr=makeBuffer(indexBytes,candidate.mIndices,indices.data()); if(FAILED(hr)) return hr;
        candidate.mVertexView={candidate.mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(PbrMeshVertex)};
        candidate.mIndexView={candidate.mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        candidate.mTextures.resize(source.textures().size());
        for(std::size_t i=0;i<source.textures().size();++i)
        { hr=candidate.mTextures[i].create(device,source.textures()[i]); if(FAILED(hr)) return hr; }
        D3D12_DESCRIPTOR_HEAP_DESC descriptors={};
        descriptors.NumDescriptors=static_cast<UINT>(source.draws().size()*4);
        descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; descriptors.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&candidate.mSrvHeap)); if(FAILED(hr)) return hr;
        descriptors.NumDescriptors=512; descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        hr=device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&candidate.mSamplerHeap)); if(FAILED(hr)) return hr;
        candidate.mSrvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT samplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        auto srv=candidate.mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        for(const auto& draw:source.draws()) for(unsigned role=0;role<4;++role)
        {
            const auto& texture=candidate.mTextures[draw.textureIndices[role]];
            device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv); srv.ptr+=candidate.mSrvStep;
        }
        auto sampler=candidate.mSamplerHeap->GetCPUDescriptorHandleForHeapStart();
        // Fixed table is fully initialized. One sampler per owned texture,
        // rather than four per draw, keeps large captures below the HW limit.
        for(unsigned i=0;i<512;++i) { const auto& texture=candidate.mTextures[i<candidate.mTextures.size()?i:0];
            auto description=texture.sampler;
            // Material filters are non-comparison samplers. This field has no
            // sampling effect, but ALWAYS emits one debug warning per table
            // entry on current D3D12 runtimes; NEVER is the inert value.
            description.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            device->CreateSampler(&description,sampler); sampler.ptr+=samplerStep; }
        candidate.mDraws=source.draws(); candidate.mIdentity=source.identity(); *this=std::move(candidate); return S_OK;
    }
    bool recordUploads(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        if(!mUploaded) { for(const auto& texture:mTextures) if(!texture.record(list)) return false; mUploaded=true; }
        list->IASetVertexBuffers(0,1,&mVertexView); list->IASetIndexBuffer(&mIndexView);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); return true;
    }
    void retireUploads() { if(mUploaded) for(auto& texture:mTextures) texture.staging.Reset(); }
};
}
