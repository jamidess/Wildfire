// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_probe.h"

#include <d3d12.h>
#include <wrl/client.h>
#include <cstring>

namespace firedodo_native
{
// Compact owned LOD-zero irradiance array and remapped eye-space influence
// buffer. These resources have no queue/fence and retain staging until their
// containing recorder retires. Original cube zero is compact element zero.
class AlphaProbeResources
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mIrradiance,mStaging,mVolume;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> mLayouts;
    bool mRecorded=false;
public:
    AlphaProbeResources()=default;
    AlphaProbeResources(const AlphaProbeResources&)=delete;
    AlphaProbeResources& operator=(const AlphaProbeResources&)=delete;
    static constexpr std::size_t boxOffset=0,sphereOffset=16384,parameterOffset=20480;
    static constexpr std::size_t indexOffset=24576,neighborOffset=28672,bucketOffset=45056;
    static constexpr std::size_t countOffset=46080,byteSize=46096;
    D3D12_SHADER_RESOURCE_VIEW_DESC irradianceSrv{},volumeSrv{};
    bool ready() const { return mIrradiance && mStaging && mVolume && !mLayouts.empty(); }
    ID3D12Resource* irradiance() const { return mIrradiance.Get(); }
    ID3D12Resource* volume() const { return mVolume.Get(); }

    HRESULT create(ID3D12Device* device,const AlphaProbeSnapshot& source)
    {
        if(mIrradiance || mVolume) return E_UNEXPECTED;
        if(!device || !source.ready()) return E_INVALIDARG;
        const auto& cubes=source.irradiance().cubes();
        const auto& first=cubes[0].mips[0];
        const UINT cubeCount=static_cast<UINT>(cubes.size());
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=first.width; desc.Height=first.height;
        desc.DepthOrArraySize=static_cast<UINT16>(cubeCount*6); desc.MipLevels=1;
        desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
        Com<ID3D12Resource> irradiance;
        HRESULT hr=device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&irradiance));
        if(FAILED(hr)) return hr;
        const UINT subresources=cubeCount*6;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(subresources);
        std::vector<UINT> rows(subresources); std::vector<UINT64> rowBytes(subresources);
        UINT64 bytes=0; device->GetCopyableFootprints(&desc,0,subresources,0,
            layouts.data(),rows.data(),rowBytes.data(),&bytes);
        if(!bytes) return E_UNEXPECTED;
        D3D12_RESOURCE_DESC upload={}; upload.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        upload.Width=bytes; upload.Height=upload.DepthOrArraySize=upload.MipLevels=1;
        upload.SampleDesc.Count=1; upload.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
        Com<ID3D12Resource> staging,volume;
        hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&upload,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&staging));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
        hr=staging->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        for(UINT cube=0;cube<cubeCount;++cube)
            for(UINT face=0;face<6;++face)
            {
                const UINT subresource=cube*6+face;
                const auto& mip=cubes[cube].mips[0];
                const std::size_t pitch=std::size_t(mip.width)*4*sizeof(float);
                const auto* input=reinterpret_cast<const std::uint8_t*>(
                    mip.rgba.data()+std::size_t(face)*mip.width*mip.height*4);
                auto* destination=static_cast<std::uint8_t*>(mapped)+layouts[subresource].Offset;
                for(UINT row=0;row<rows[subresource];++row)
                    std::memcpy(destination+std::size_t(row)*layouts[subresource].Footprint.RowPitch,
                        input+std::size_t(row)*pitch,pitch);
            }
        const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; staging->Unmap(0,&written);
        std::array<std::int32_t,258> remap{}; remap.fill(-1);
        for(std::size_t compact=0;compact<cubes.size();++compact)
            remap[cubes[compact].cubeIndex]=static_cast<std::int32_t>(compact);
        std::vector<std::uint8_t> volumeBytes(byteSize,0);
        std::size_t neighborCursor=0;
        for(std::size_t index=0;index<source.volume().influences().size();++index)
        {
            const auto& influence=source.volume().influences()[index];
            std::memcpy(volumeBytes.data()+boxOffset+index*16*sizeof(float),influence.box.data(),16*sizeof(float));
            std::memcpy(volumeBytes.data()+sphereOffset+index*4*sizeof(float),influence.sphere.data(),4*sizeof(float));
            std::memcpy(volumeBytes.data()+parameterOffset+index*4*sizeof(float),influence.parameters.data(),4*sizeof(float));
            auto identity=influence.index; identity[0]=remap[static_cast<std::size_t>(identity[0])];
            if(identity[0]<0) return E_INVALIDARG;
            if(identity[1]<0) { identity[1]=-1; identity[2]=0; }
            else if(influence.neighbors.empty()) identity[1]=0;
            else
            {
                if(neighborCursor+influence.neighbors.size()>4096) return E_INVALIDARG;
                identity[1]=static_cast<std::int32_t>(neighborCursor/4);
                std::memcpy(volumeBytes.data()+neighborOffset+neighborCursor*sizeof(std::int32_t),
                    influence.neighbors.data(),influence.neighbors.size()*sizeof(std::int32_t));
                neighborCursor=(neighborCursor+influence.neighbors.size()+3)&~std::size_t(3);
            }
            std::memcpy(volumeBytes.data()+indexOffset+index*4*sizeof(std::int32_t),identity.data(),4*sizeof(std::int32_t));
        }
        std::memcpy(volumeBytes.data()+bucketOffset,source.volume().buckets().data(),
            source.volume().buckets().size()*sizeof(std::int32_t));
        const std::array<std::int32_t,4> counts={{
            static_cast<std::int32_t>(source.volume().influences().size()),
            static_cast<std::int32_t>(source.probeLevel()),static_cast<std::int32_t>(cubeCount),0}};
        std::memcpy(volumeBytes.data()+countOffset,counts.data(),sizeof(counts));
        upload.Width=byteSize;
        hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&upload,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&volume));
        if(FAILED(hr)) return hr;
        hr=volume->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,volumeBytes.data(),volumeBytes.size());
        const D3D12_RANGE volumeWritten={0,byteSize}; volume->Unmap(0,&volumeWritten);
        irradianceSrv.Format=desc.Format;
        irradianceSrv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        irradianceSrv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        irradianceSrv.TextureCubeArray.MipLevels=1; irradianceSrv.TextureCubeArray.NumCubes=cubeCount;
        volumeSrv.Format=DXGI_FORMAT_R32_TYPELESS;
        volumeSrv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        volumeSrv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        volumeSrv.Buffer.NumElements=static_cast<UINT>(byteSize/sizeof(std::uint32_t));
        volumeSrv.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
        mIrradiance=std::move(irradiance); mStaging=std::move(staging); mVolume=std::move(volume);
        mLayouts=std::move(layouts); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || mRecorded) return false;
        for(UINT index=0;index<mLayouts.size();++index)
        {
            D3D12_TEXTURE_COPY_LOCATION destination={}; destination.pResource=mIrradiance.Get();
            destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; destination.SubresourceIndex=index;
            D3D12_TEXTURE_COPY_LOCATION source={}; source.pResource=mStaging.Get();
            source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; source.PlacedFootprint=mLayouts[index];
            list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={mIrradiance.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&barrier); mRecorded=true; return true;
    }
};
}
