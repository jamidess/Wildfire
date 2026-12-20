// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain.h"

#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native
{
struct TerrainTextureUpload
{
    Microsoft::WRL::ComPtr<ID3D12Resource> texture,staging;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    D3D12_SAMPLER_DESC sampler{};
    bool sharedPrimary=false;

    static UINT component(TerrainTextureComponent value)
    {
        switch(value)
        {
            case TerrainTextureComponent::Red: return D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0;
            case TerrainTextureComponent::Green: return D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_1;
            case TerrainTextureComponent::Blue: return D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_2;
            case TerrainTextureComponent::Alpha: return D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_3;
            case TerrainTextureComponent::Zero: return D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0;
            case TerrainTextureComponent::One: return D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_1;
        }
        return D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0;
    }

    HRESULT create(ID3D12Device* device,const TerrainTexture& source)
    {
        *this={};
        if(!device || source.validate()!=TerrainCheck::Ready) return E_INVALIDARG;
        TerrainTextureUpload candidate;
        const bool hdr=source.format==TerrainTextureFormat::LinearRGBA32F;
        const auto format=hdr ? DXGI_FORMAT_R32G32B32A32_FLOAT :
            source.format==TerrainTextureFormat::SRGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                                                       : DXGI_FORMAT_R8G8B8A8_UNORM;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=source.mips.front().width; desc.Height=source.mips.front().height;
        desc.DepthOrArraySize=1; desc.MipLevels=static_cast<UINT16>(source.mips.size());
        desc.Format=format; desc.SampleDesc.Count=1;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&candidate.texture));
        if(FAILED(hr)) return hr;
        candidate.footprints.resize(source.mips.size()); UINT64 bytes=0;
        device->GetCopyableFootprints(&desc,0,desc.MipLevels,0,candidate.footprints.data(),nullptr,nullptr,&bytes);
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=bytes; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&candidate.staging));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        hr=candidate.staging->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        for(std::size_t level=0;level<source.mips.size();++level)
        {
            const auto& mip=source.mips[level]; const auto& footprint=candidate.footprints[level];
            const std::size_t row=std::size_t(mip.width)*(hdr?16:4);
            for(std::uint32_t y=0;y<mip.height;++y)
                std::memcpy(static_cast<std::uint8_t*>(mapped)+footprint.Offset
                    +std::size_t(y)*footprint.Footprint.RowPitch,mip.bytes.data()+std::size_t(y)*row,row);
        }
        candidate.staging->Unmap(0,nullptr);
        candidate.srv.Format=format; candidate.srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        candidate.srv.Shader4ComponentMapping=D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
            component(source.swizzle[0]),component(source.swizzle[1]),
            component(source.swizzle[2]),component(source.swizzle[3]));
        candidate.srv.Texture2D.MipLevels=desc.MipLevels;
        candidate.sampler.Filter=source.filter==TerrainTextureFilter::Point ? D3D12_FILTER_MIN_MAG_MIP_POINT :
            source.filter==TerrainTextureFilter::Linear ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT
                                                       : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        const auto address=[](TerrainTextureWrap wrap) {
            return wrap==TerrainTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                wrap==TerrainTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        };
        candidate.sampler.AddressU=address(source.u); candidate.sampler.AddressV=address(source.v);
        candidate.sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        candidate.sampler.MaxAnisotropy=1; candidate.sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        candidate.sampler.MaxLOD=source.filter==TerrainTextureFilter::Trilinear
            ? static_cast<float>(desc.MipLevels-1) : 0.f;
        *this=std::move(candidate); return S_OK;
    }

    HRESULT createSharedView(const Microsoft::WRL::ComPtr<ID3D12Resource>& primaryTexture,
        const TerrainTexture& source)
    {
        *this={};
        if(!primaryTexture || source.validate()!=TerrainCheck::Ready) return E_INVALIDARG;
        TerrainTextureUpload candidate;
        candidate.texture=primaryTexture;
        candidate.sharedPrimary=true;
        const auto format=source.format==TerrainTextureFormat::LinearRGBA32F ? DXGI_FORMAT_R32G32B32A32_FLOAT :
            source.format==TerrainTextureFormat::SRGBA8 ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
                                                        : DXGI_FORMAT_R8G8B8A8_UNORM;
        const auto mipLevels=static_cast<UINT16>(source.mips.size());
        candidate.srv.Format=format; candidate.srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        candidate.srv.Shader4ComponentMapping=D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(
            component(source.swizzle[0]),component(source.swizzle[1]),
            component(source.swizzle[2]),component(source.swizzle[3]));
        candidate.srv.Texture2D.MipLevels=mipLevels;
        candidate.sampler.Filter=source.filter==TerrainTextureFilter::Point ? D3D12_FILTER_MIN_MAG_MIP_POINT :
            source.filter==TerrainTextureFilter::Linear ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT
                                                        : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        const auto address=[](TerrainTextureWrap wrap) {
            return wrap==TerrainTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                wrap==TerrainTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        };
        candidate.sampler.AddressU=address(source.u); candidate.sampler.AddressV=address(source.v);
        candidate.sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        candidate.sampler.MaxAnisotropy=1; candidate.sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        candidate.sampler.MaxLOD=source.filter==TerrainTextureFilter::Trilinear
            ? static_cast<float>(mipLevels-1) : 0.f;
        *this=std::move(candidate); return S_OK;
    }

    bool record(ID3D12GraphicsCommandList* list) const
    {
        if(!list || !texture) return false;
        if(sharedPrimary) return true;
        if(!staging || footprints.empty()) return false;
        for(UINT level=0;level<footprints.size();++level)
        {
            D3D12_TEXTURE_COPY_LOCATION source={},destination={};
            source.pResource=staging.Get(); source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            source.PlacedFootprint=footprints[level];
            destination.pResource=texture.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            destination.SubresourceIndex=level;
            list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={texture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&barrier); return true;
    }
};

class TerrainResourceSet
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mVertices,mIndices;
    Com<ID3D12DescriptorHeap> mSrvHeap,mSamplerHeap;
    std::vector<TerrainTextureUpload> mTextures;
    std::vector<UINT> mMaterialOffsets;
    std::vector<TerrainDraw> mDraws;
    D3D12_VERTEX_BUFFER_VIEW mVertexView{};
    D3D12_INDEX_BUFFER_VIEW mIndexView{};
    TerrainIdentity mIdentity{};
    bool mUploaded=false;
public:
    TerrainResourceSet()=default;
    TerrainResourceSet(const TerrainResourceSet&)=delete;
    TerrainResourceSet& operator=(const TerrainResourceSet&)=delete;
    TerrainResourceSet(TerrainResourceSet&&)=default;
    TerrainResourceSet& operator=(TerrainResourceSet&&)=default;
    void clear()
    {
        mVertices.Reset(); mIndices.Reset(); mSrvHeap.Reset(); mSamplerHeap.Reset();
        mTextures.clear(); mMaterialOffsets.clear();
        mDraws.clear(); mVertexView={}; mIndexView={}; mIdentity={};
        mUploaded=false;
    }
    bool ready() const { return mVertices && mIndices && mSrvHeap && mSamplerHeap &&
        !mTextures.empty() && !mMaterialOffsets.empty(); }
    const TerrainIdentity& identity() const { return mIdentity; }
    const D3D12_VERTEX_BUFFER_VIEW& vertexView() const { return mVertexView; }
    const D3D12_INDEX_BUFFER_VIEW& indexView() const { return mIndexView; }
    const std::vector<TerrainDraw>& draws() const { return mDraws; }
    const std::vector<TerrainTextureUpload>& textures() const { return mTextures; }
    ID3D12Resource* vertexResource() const { return mVertices.Get(); }
    ID3D12Resource* indexResource() const { return mIndices.Get(); }
    ID3D12DescriptorHeap* srvHeap() const { return mSrvHeap.Get(); }
    ID3D12DescriptorHeap* samplerHeap() const { return mSamplerHeap.Get(); }
    D3D12_GPU_DESCRIPTOR_HANDLE materialSrv(ID3D12Device* device,std::size_t batch) const
    {
        if(!device || !ready() || batch>=mMaterialOffsets.size()) return {};
        auto handle=mSrvHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=UINT64(mMaterialOffsets[batch])*
            device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return handle;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE materialSampler(ID3D12Device* device,std::size_t batch) const
    {
        if(!device || !ready() || batch>=mMaterialOffsets.size()) return {};
        auto handle=mSamplerHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=UINT64(mMaterialOffsets[batch])*
            device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        return handle;
    }

    HRESULT create(ID3D12Device* device,const TerrainSnapshot& source)
    {
        clear();
        if(!device || !source.ready() || source.vertices().empty() || source.indices().empty()) return E_INVALIDARG;
        TerrainResourceSet candidate;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        const auto makeBuffer=[&](UINT64 bytes,Com<ID3D12Resource>& output,const void* data) {
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output));
            if(FAILED(hr)) return hr;
            void* mapped=nullptr; D3D12_RANGE empty={0,0}; hr=output->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,data,static_cast<std::size_t>(bytes));
            const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; output->Unmap(0,&written); return S_OK;
        };
        const UINT64 vertexBytes=source.vertices().size()*sizeof(TerrainVertex);
        const UINT64 indexBytes=source.indices().size()*sizeof(std::uint32_t);
        HRESULT hr=makeBuffer(vertexBytes,candidate.mVertices,source.vertices().data()); if(FAILED(hr)) return hr;
        std::vector<std::uint32_t> nativeIndices;
        if(source.hasPbrMaterials())
        {
            nativeIndices=source.indices();
            for(const auto& draw:source.draws())
            {
                if(draw.materialBatch>=source.materialBatchCount()) return E_INVALIDARG;
                if(source.materialAt(draw.materialBatch).mode!=TerrainMode::PbrMaterials) continue;
                // GL's default flat-varying provoking vertex is the last
                // triangle vertex; D3D uses the first. A cyclic rotation
                // preserves winding/geometry while matching tangent signs.
                for(std::size_t at=draw.firstIndex;at<std::size_t(draw.firstIndex)+draw.indexCount;at+=3)
                {
                    const auto last=nativeIndices[at+2];
                    nativeIndices[at+2]=nativeIndices[at+1];
                    nativeIndices[at+1]=nativeIndices[at]; nativeIndices[at]=last;
                }
            }
        }
        hr=makeBuffer(indexBytes,candidate.mIndices,
            nativeIndices.empty()?source.indices().data():nativeIndices.data()); if(FAILED(hr)) return hr;
        candidate.mVertexView={candidate.mVertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(TerrainVertex)};
        candidate.mIndexView={candidate.mIndices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        std::size_t textureCount=0;
        for(std::size_t batch=0;batch<source.materialBatchCount();++batch)
            textureCount+=source.texturesAt(batch).size();
        candidate.mTextures.resize(textureCount);
        for(const auto& draw:source.draws())
            if(draw.materialBatch>=source.materialBatchCount()) return E_INVALIDARG;
        std::size_t textureIndex=0;
        std::vector<const TerrainTexture*> primarySources(textureCount,nullptr);
        std::vector<UINT> bindingTextures;
        for(std::size_t batch=0;batch<source.materialBatchCount();++batch)
        {
            candidate.mMaterialOffsets.push_back(static_cast<UINT>(bindingTextures.size()));
            const auto textureBase=static_cast<UINT>(textureIndex);
            for(const auto& texture:source.texturesAt(batch))
            {
                std::size_t prior=0;
                for(;prior<textureIndex;++prior)
                    if(primarySources[prior] && sameTerrainTexturePixels(*primarySources[prior],texture)) break;
                if(prior<textureIndex)
                {
                    hr=candidate.mTextures[textureIndex].createSharedView(candidate.mTextures[prior].texture,texture);
                }
                else
                {
                    hr=candidate.mTextures[textureIndex].create(device,texture);
                    if(SUCCEEDED(hr)) primarySources[textureIndex]=&texture;
                }
                ++textureIndex;
                if(FAILED(hr)) return hr;
            }
            const bool pbr=source.materialAt(batch).mode==TerrainMode::PbrMaterials;
            const auto appendRole=[&](TerrainTextureRole role) {
                const auto& textures=source.texturesAt(batch);
                UINT selected=textureBase;
                for(std::size_t at=0;at<textures.size();++at)
                    if(textures[at].role==role) { selected+=static_cast<UINT>(at); break; }
                // Disabled PBR detail tiers still receive valid descriptors;
                // the runtime detail branch never samples their filler.
                bindingTextures.push_back(selected);
            };
            if(pbr)
            {
                for(unsigned role=static_cast<unsigned>(TerrainTextureRole::BaseColor0);
                    role<=static_cast<unsigned>(TerrainTextureRole::Emissive3);++role)
                    appendRole(static_cast<TerrainTextureRole>(role));
                appendRole(source.materialAt(batch).paint==TerrainPaintMode::PaintMap?
                    TerrainTextureRole::PaintMap:TerrainTextureRole::AlphaRamp);
            }
            else for(unsigned role=0;role<5;++role) appendRole(static_cast<TerrainTextureRole>(role));
        }
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.NumDescriptors=static_cast<UINT>(bindingTextures.size());
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; descriptor.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSrvHeap)); if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&candidate.mSamplerHeap)); if(FAILED(hr)) return hr;
        auto srv=candidate.mSrvHeap->GetCPUDescriptorHandleForHeapStart();
        auto sampler=candidate.mSamplerHeap->GetCPUDescriptorHandleForHeapStart();
        const auto srvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const auto samplerStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        for(const auto selected:bindingTextures)
        {
            const auto& texture=candidate.mTextures[selected];
            device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,srv);
            // These admitted filters are non-comparison texture filters. Keep
            // captured metadata unchanged and normalize only the ignored field
            // in the native descriptor, matching the other material owners.
            auto nativeSampler=texture.sampler;
            nativeSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
            device->CreateSampler(&nativeSampler,sampler);
            srv.ptr+=srvStep; sampler.ptr+=samplerStep;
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
        if(!mUploaded) return;
        for(auto& texture:mTextures) texture.staging.Reset();
    }
};
}
