// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_probe.h"
#include "firedodo_native_spatial_probe.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstring>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Water binds the default cube separately from its local radiance array. Its
// selector therefore uses -1 for default and zero-based local cube indices,
// unlike the generic spatial packet's combined default/local compact indices.
// Keep every other captured byte, including neighbor rows and phase scales.
inline bool waterSpatialVolumeBytes(const SpatialProbeVolumeSnapshot& source,
    std::vector<std::uint8_t>& output)
{
    output.clear();
    if(!source.ready() || source.probeLevel()<1 || source.probeLevel()>3 ||
        source.volume().frame()!=source.frame() || source.volume().revision()!=source.revision() ||
        source.volumeBytes().size()!=SpatialProbeVolumeSnapshot::byteSize ||
        source.volume().influences().empty() ||
        source.volume().influences().size()>WaterProbeVolumeSnapshot::maxInfluences ||
        source.volume().arrayCubes()==0 || source.volume().arrayCubes()>258 ||
        source.cubeIndices().empty() || source.cubeIndices().size()>source.volume().arrayCubes() ||
        source.cubeIndices().front()!=0)return false;
    const auto& bytes=source.volumeBytes();
    std::array<std::int32_t,4> counts{};
    std::memcpy(counts.data(),bytes.data()+SpatialProbeVolumeSnapshot::countOffset,sizeof(counts));
    if(counts[0]!=static_cast<std::int32_t>(source.volume().influences().size()) ||
        counts[1]!=static_cast<std::int32_t>(source.probeLevel()) ||
        counts[2]!=static_cast<std::int32_t>(source.cubeIndices().size()) || counts[3]!=0)return false;
    for(std::size_t row=0;row<source.volume().influences().size();++row)
    {
        std::int32_t compact=0;
        std::memcpy(&compact,bytes.data()+SpatialProbeVolumeSnapshot::indexOffset+
            row*4*sizeof(std::int32_t),sizeof(compact));
        if(compact<0 || static_cast<std::size_t>(compact)>=source.cubeIndices().size() ||
            source.cubeIndices()[static_cast<std::size_t>(compact)]!=
                static_cast<std::uint32_t>(source.volume().influences()[row].index[0]))return false;
    }
    output=bytes;
    for(std::size_t row=0;row<source.volume().influences().size();++row)
    {
        auto* address=output.data()+SpatialProbeVolumeSnapshot::indexOffset+row*4*sizeof(std::int32_t);
        std::int32_t compact=0;std::memcpy(&compact,address,sizeof(compact));--compact;
        std::memcpy(address,&compact,sizeof(compact));
    }
    return true;
}

class WaterProbeTextureUpload
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mTexture,mStaging;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> mLayouts;
    std::vector<UINT> mRows;
    bool mRecorded=false;
public:
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    bool ready() const { return mTexture && mStaging && !mLayouts.empty(); }
    ID3D12Resource* texture() const { return mTexture.Get(); }

    HRESULT create(ID3D12Device* device,const WaterProbeSnapshot& source)
    {
        if(mTexture) return E_UNEXPECTED;
        if(!device || !source.ready() || source.mips().size()>UINT16_MAX) return E_INVALIDARG;
        const UINT mipCount=static_cast<UINT>(source.mips().size());
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=source.mips()[0].width; desc.Height=source.mips()[0].height;
        desc.DepthOrArraySize=6; desc.MipLevels=static_cast<UINT16>(mipCount);
        desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
        Com<ID3D12Resource> texture;
        HRESULT hr=device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&texture));
        if(FAILED(hr)) return hr;
        const UINT subresources=mipCount*6;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(subresources);
        std::vector<UINT> rows(subresources); std::vector<UINT64> rowBytes(subresources);
        UINT64 bytes=0; device->GetCopyableFootprints(&desc,0,subresources,0,
            layouts.data(),rows.data(),rowBytes.data(),&bytes);
        if(!bytes) return E_UNEXPECTED;
        D3D12_RESOURCE_DESC upload={}; upload.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        upload.Width=bytes; upload.Height=upload.DepthOrArraySize=upload.MipLevels=1;
        upload.SampleDesc.Count=1; upload.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
        Com<ID3D12Resource> staging;
        hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&upload,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&staging));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
        hr=staging->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        for(UINT face=0;face<6;++face)
            for(UINT mip=0;mip<mipCount;++mip)
            {
                const UINT subresource=mip+face*mipCount;
                const auto& sourceMip=source.mips()[mip];
                const std::size_t sourcePitch=std::size_t(sourceMip.width)*4*sizeof(float);
                const auto* sourceBytes=reinterpret_cast<const std::uint8_t*>(
                    sourceMip.rgba.data()+std::size_t(face)*sourceMip.width*sourceMip.height*4);
                auto* destination=static_cast<std::uint8_t*>(mapped)+layouts[subresource].Offset;
                for(UINT row=0;row<rows[subresource];++row)
                    std::memcpy(destination+std::size_t(row)*layouts[subresource].Footprint.RowPitch,
                        sourceBytes+std::size_t(row)*sourcePitch,sourcePitch);
            }
        const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; staging->Unmap(0,&written);
        srv.Format=desc.Format; srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
        srv.TextureCube.MostDetailedMip=0; srv.TextureCube.MipLevels=mipCount;
        srv.TextureCube.ResourceMinLODClamp=0.f;
        mTexture=std::move(texture); mStaging=std::move(staging);
        mLayouts=std::move(layouts); mRows=std::move(rows); return S_OK;
    }

    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || mRecorded) return false;
        for(UINT subresource=0;subresource<mLayouts.size();++subresource)
        {
            D3D12_TEXTURE_COPY_LOCATION destination={}; destination.pResource=mTexture.Get();
            destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            destination.SubresourceIndex=subresource;
            D3D12_TEXTURE_COPY_LOCATION source={}; source.pResource=mStaging.Get();
            source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            source.PlacedFootprint=mLayouts[subresource];
            list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={mTexture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&barrier); mRecorded=true; return true;
    }
    void retire() { if(mRecorded) mStaging.Reset(); }
};

// Compact D3D12 TextureCubeArray containing only the active local radiance
// elements retained by WaterProbeArraySnapshot.  The original OpenGL cube
// index remains in the snapshot; array slice N here corresponds to cubes()[N].
class WaterProbeArrayTextureUpload
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mTexture,mStaging;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> mLayouts;
    bool mRecorded=false,mEmptyValidated=false;
public:
    WaterProbeArrayTextureUpload()=default;
    WaterProbeArrayTextureUpload(const WaterProbeArrayTextureUpload&)=delete;
    WaterProbeArrayTextureUpload& operator=(const WaterProbeArrayTextureUpload&)=delete;
    WaterProbeArrayTextureUpload(WaterProbeArrayTextureUpload&& other) noexcept
    {
        *this=std::move(other);
    }
    WaterProbeArrayTextureUpload& operator=(WaterProbeArrayTextureUpload&& other) noexcept
    {
        if(this!=&other)
        {
            mTexture=std::move(other.mTexture); mStaging=std::move(other.mStaging);
            mLayouts=std::move(other.mLayouts); mRecorded=other.mRecorded;
            mEmptyValidated=other.mEmptyValidated; srv=other.srv;
            other.mLayouts.clear(); other.mRecorded=false; other.mEmptyValidated=false;
            other.srv={};
        }
        return *this;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    bool ready() const
    {
        return mEmptyValidated || (mTexture && mStaging && !mLayouts.empty());
    }
    bool emptyValidated() const { return mEmptyValidated; }
    ID3D12Resource* texture() const { return mTexture.Get(); }

    HRESULT create(ID3D12Device* device,const WaterProbeArraySnapshot& source)
    {
        if(mTexture || mEmptyValidated) return E_UNEXPECTED;
        if(!device || !source.ready()) return E_INVALIDARG;
        if(source.emptyValidated())
        {
            // The default cube is independently bound. Supply an unused typed
            // null descriptor for the absent compact local bank, not fake data.
            srv.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
            srv.TextureCubeArray.MostDetailedMip=0; srv.TextureCubeArray.MipLevels=1;
            srv.TextureCubeArray.First2DArrayFace=0; srv.TextureCubeArray.NumCubes=1;
            srv.TextureCubeArray.ResourceMinLODClamp=0.f;
            mEmptyValidated=true; return S_OK;
        }
        if(source.cubes().empty()) return E_INVALIDARG;
        const UINT cubeCount=static_cast<UINT>(source.cubes().size());
        const UINT mipCount=static_cast<UINT>(source.cubes()[0].mips.size());
        if(!mipCount || mipCount>UINT16_MAX || cubeCount>UINT16_MAX/6) return E_INVALIDARG;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=source.cubes()[0].mips[0].width;
        desc.Height=source.cubes()[0].mips[0].height;
        desc.DepthOrArraySize=static_cast<UINT16>(cubeCount*6);
        desc.MipLevels=static_cast<UINT16>(mipCount);
        desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
        Com<ID3D12Resource> texture;
        HRESULT hr=device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&texture));
        if(FAILED(hr)) return hr;
        const UINT subresources=mipCount*cubeCount*6;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(subresources);
        std::vector<UINT> rows(subresources); std::vector<UINT64> rowBytes(subresources);
        UINT64 bytes=0; device->GetCopyableFootprints(&desc,0,subresources,0,
            layouts.data(),rows.data(),rowBytes.data(),&bytes);
        if(!bytes) return E_UNEXPECTED;
        D3D12_RESOURCE_DESC upload={}; upload.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        upload.Width=bytes; upload.Height=upload.DepthOrArraySize=upload.MipLevels=1;
        upload.SampleDesc.Count=1; upload.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
        Com<ID3D12Resource> staging;
        hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&upload,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&staging));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
        hr=staging->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        for(UINT cube=0;cube<cubeCount;++cube)
            for(UINT face=0;face<6;++face)
                for(UINT mip=0;mip<mipCount;++mip)
                {
                    const UINT slice=cube*6+face;
                    const UINT subresource=mip+slice*mipCount;
                    const auto& sourceMip=source.cubes()[cube].mips[mip];
                    const std::size_t sourcePitch=std::size_t(sourceMip.width)*4*sizeof(float);
                    const auto* sourceBytes=reinterpret_cast<const std::uint8_t*>(
                        sourceMip.rgba.data()+std::size_t(face)*sourceMip.width*sourceMip.height*4);
                    auto* destination=static_cast<std::uint8_t*>(mapped)+layouts[subresource].Offset;
                    for(UINT row=0;row<rows[subresource];++row)
                        std::memcpy(destination+std::size_t(row)*layouts[subresource].Footprint.RowPitch,
                            sourceBytes+std::size_t(row)*sourcePitch,sourcePitch);
                }
        const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; staging->Unmap(0,&written);
        srv.Format=desc.Format; srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        srv.TextureCubeArray.MostDetailedMip=0; srv.TextureCubeArray.MipLevels=mipCount;
        srv.TextureCubeArray.First2DArrayFace=0; srv.TextureCubeArray.NumCubes=cubeCount;
        srv.TextureCubeArray.ResourceMinLODClamp=0.f;
        mTexture=std::move(texture); mStaging=std::move(staging);
        mLayouts=std::move(layouts); return S_OK;
    }

    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || mRecorded) return false;
        if(mEmptyValidated) { mRecorded=true; return true; }
        for(UINT subresource=0;subresource<mLayouts.size();++subresource)
        {
            D3D12_TEXTURE_COPY_LOCATION destination={}; destination.pResource=mTexture.Get();
            destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            destination.SubresourceIndex=subresource;
            D3D12_TEXTURE_COPY_LOCATION source={}; source.pResource=mStaging.Get();
            source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            source.PlacedFootprint=mLayouts[subresource];
            list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={mTexture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&barrier); mRecorded=true; return true;
    }
    void retire() { if(mRecorded) mStaging.Reset(); }
};

// Compact LOD-zero TextureCubeArray for the irradiance elements referenced by
// the active volume. Element zero is always the default cube; subsequent
// elements must mirror WaterProbeArrayTextureUpload's compact local order.
class WaterIrradianceArrayTextureUpload
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mTexture,mStaging;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> mLayouts;
    bool mRecorded=false;
public:
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    bool ready() const { return mTexture && mStaging && !mLayouts.empty(); }
    ID3D12Resource* texture() const { return mTexture.Get(); }

    HRESULT create(ID3D12Device* device,const WaterIrradianceArraySnapshot& source,
        const WaterProbeArraySnapshot& local)
    {
        if(mTexture) return E_UNEXPECTED;
        if(!device || !source.ready() || !local.ready() ||
           source.frame()!=local.frame() || source.revision()!=local.revision() ||
           source.cubes().size()!=local.cubes().size()+1 ||
           source.cubes()[0].cubeIndex!=0) return E_INVALIDARG;
        for(std::size_t index=0;index<local.cubes().size();++index)
            if(source.cubes()[index+1].cubeIndex!=local.cubes()[index].cubeIndex)
                return E_INVALIDARG;
        const UINT cubeCount=static_cast<UINT>(source.cubes().size());
        const auto& first=source.cubes()[0].mips[0];
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=first.width; desc.Height=first.height;
        desc.DepthOrArraySize=static_cast<UINT16>(cubeCount*6); desc.MipLevels=1;
        desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
        D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
        Com<ID3D12Resource> texture;
        HRESULT hr=device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&texture));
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
        Com<ID3D12Resource> staging;
        hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&upload,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&staging));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
        hr=staging->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        for(UINT cube=0;cube<cubeCount;++cube)
            for(UINT face=0;face<6;++face)
            {
                const UINT subresource=cube*6+face;
                const auto& mip=source.cubes()[cube].mips[0];
                const std::size_t sourcePitch=std::size_t(mip.width)*4*sizeof(float);
                const auto* sourceBytes=reinterpret_cast<const std::uint8_t*>(
                    mip.rgba.data()+std::size_t(face)*mip.width*mip.height*4);
                auto* destination=static_cast<std::uint8_t*>(mapped)+layouts[subresource].Offset;
                for(UINT row=0;row<rows[subresource];++row)
                    std::memcpy(destination+std::size_t(row)*layouts[subresource].Footprint.RowPitch,
                        sourceBytes+std::size_t(row)*sourcePitch,sourcePitch);
            }
        const D3D12_RANGE written={0,static_cast<SIZE_T>(bytes)}; staging->Unmap(0,&written);
        srv.Format=desc.Format; srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        srv.TextureCubeArray.MostDetailedMip=0; srv.TextureCubeArray.MipLevels=1;
        srv.TextureCubeArray.First2DArrayFace=0; srv.TextureCubeArray.NumCubes=cubeCount;
        srv.TextureCubeArray.ResourceMinLODClamp=0.f;
        mTexture=std::move(texture); mStaging=std::move(staging);
        mLayouts=std::move(layouts); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list)
    {
        if(!ready() || !list || mRecorded) return false;
        for(UINT subresource=0;subresource<mLayouts.size();++subresource)
        {
            D3D12_TEXTURE_COPY_LOCATION destination={}; destination.pResource=mTexture.Get();
            destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            destination.SubresourceIndex=subresource;
            D3D12_TEXTURE_COPY_LOCATION source={}; source.pResource=mStaging.Get();
            source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            source.PlacedFootprint=mLayouts[subresource];
            list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={mTexture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&barrier); mRecorded=true; return true;
    }
    void retire() { if(mRecorded) mStaging.Reset(); }
};

// Raw shader-readable packet for the active influence volume. Original cube
// indices are remapped to the compact TextureCubeArray; -1 denotes the
// independently bound default cube. The byte layout is mirrored in HLSL.
class WaterProbeVolumeBuffer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mBuffer;
public:
    static constexpr std::size_t boxOffset=0;
    static constexpr std::size_t sphereOffset=16384;
    static constexpr std::size_t parameterOffset=20480;
    static constexpr std::size_t indexOffset=24576;
    static constexpr std::size_t neighborOffset=28672;
    static constexpr std::size_t bucketOffset=45056;
    static constexpr std::size_t countOffset=46080;
    static constexpr std::size_t byteSize=46096;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    bool ready() const { return mBuffer!=nullptr; }
    ID3D12Resource* buffer() const { return mBuffer.Get(); }

    HRESULT createSpatial(ID3D12Device* device,const SpatialProbeVolumeSnapshot& volume)
    {
        static_assert(boxOffset==SpatialProbeVolumeSnapshot::boxOffset &&
            sphereOffset==SpatialProbeVolumeSnapshot::sphereOffset &&
            parameterOffset==SpatialProbeVolumeSnapshot::parameterOffset &&
            indexOffset==SpatialProbeVolumeSnapshot::indexOffset &&
            neighborOffset==SpatialProbeVolumeSnapshot::neighborOffset &&
            bucketOffset==SpatialProbeVolumeSnapshot::bucketOffset &&
            countOffset==SpatialProbeVolumeSnapshot::countOffset &&
            byteSize==SpatialProbeVolumeSnapshot::byteSize,"water spatial metadata layout must match");
        if(mBuffer)return E_UNEXPECTED;
        if(!device)return E_INVALIDARG;
        std::vector<std::uint8_t> bytes;
        if(!waterSpatialVolumeBytes(volume,bytes))return E_INVALIDARG;
        return createBytes(device,bytes);
    }

    HRESULT create(ID3D12Device* device,const WaterProbeVolumeSnapshot& volume,
        const WaterProbeArraySnapshot& local)
    {
        if(mBuffer) return E_UNEXPECTED;
        if(!device || !volume.ready() || !local.ready() ||
           volume.frame()!=local.frame() || volume.revision()!=local.revision() ||
           volume.arrayCubes()!=local.arrayCubes()) return E_INVALIDARG;
        std::array<std::int32_t,258> remap{}; remap.fill(-2);
        remap[0]=-1;
        for(std::size_t compact=0;compact<local.cubes().size();++compact)
            remap[local.cubes()[compact].cubeIndex]=static_cast<std::int32_t>(compact);
        std::vector<std::uint8_t> bytes(byteSize,0); std::size_t neighborCursor=0;
        for(std::size_t i=0;i<volume.influences().size();++i)
        {
            const auto& influence=volume.influences()[i];
            const auto sourceCube=static_cast<std::size_t>(influence.index[0]);
            if(sourceCube>=remap.size() || remap[sourceCube]==-2) return E_INVALIDARG;
            std::memcpy(bytes.data()+boxOffset+i*16*sizeof(float),influence.box.data(),16*sizeof(float));
            std::memcpy(bytes.data()+sphereOffset+i*4*sizeof(float),influence.sphere.data(),4*sizeof(float));
            std::memcpy(bytes.data()+parameterOffset+i*4*sizeof(float),influence.parameters.data(),4*sizeof(float));
            auto index=influence.index; index[0]=remap[sourceCube];
            if(influence.neighbors.empty()) { index[1]=-1; index[2]=0; }
            else
            {
                if(neighborCursor+influence.neighbors.size()>4096) return E_INVALIDARG;
                index[1]=static_cast<std::int32_t>(neighborCursor/4);
                index[2]=static_cast<std::int32_t>(influence.neighbors.size());
                std::memcpy(bytes.data()+neighborOffset+neighborCursor*sizeof(std::int32_t),
                    influence.neighbors.data(),influence.neighbors.size()*sizeof(std::int32_t));
                neighborCursor+=influence.neighbors.size();
                neighborCursor=(neighborCursor+3)&~std::size_t(3);
            }
            std::memcpy(bytes.data()+indexOffset+i*4*sizeof(std::int32_t),index.data(),
                4*sizeof(std::int32_t));
        }
        std::memcpy(bytes.data()+bucketOffset,volume.buckets().data(),
            volume.buckets().size()*sizeof(std::int32_t));
        const std::array<std::int32_t,4> counts={
            static_cast<std::int32_t>(volume.influences().size()),
            static_cast<std::int32_t>(local.cubes().size()),
            static_cast<std::int32_t>(neighborCursor),0};
        std::memcpy(bytes.data()+countOffset,counts.data(),sizeof(counts));
        return createBytes(device,bytes);
    }
private:
    HRESULT createBytes(ID3D12Device* device,const std::vector<std::uint8_t>& bytes)
    {
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=byteSize; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        Com<ID3D12Resource> buffer;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffer));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
        hr=buffer->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,bytes.data(),bytes.size());
        const D3D12_RANGE written={0,byteSize}; buffer->Unmap(0,&written);
        srv.Format=DXGI_FORMAT_R32_TYPELESS;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER; srv.Buffer.FirstElement=0;
        srv.Buffer.NumElements=static_cast<UINT>(byteSize/sizeof(std::uint32_t));
        srv.Buffer.StructureByteStride=0; srv.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
        mBuffer=std::move(buffer); return S_OK;
    }
};
}
