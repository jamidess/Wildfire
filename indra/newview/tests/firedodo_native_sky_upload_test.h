// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
#include "../firedodo_native_sky_upload.h"
namespace firedodo_native_test
{
inline void testSkyUpload(ID3D12Device* device,ID3D12CommandQueue* queue,const SkyTextureSnapshot& source)
{
    SkyTextureUpload upload;
    require(SUCCEEDED(upload.create(device,source)),"native sky texture allocation");
    require(upload.texture->GetDesc().MipLevels==source.mips.size()
        && upload.srv.Texture2D.MipLevels==source.mips.size(),"native sky exact mip range");
    require(upload.sampler.MaxLOD==(source.filter==SkyTextureFilter::Trilinear ? static_cast<float>(source.mips.size()-1) : 0.f),
        "native sky sampler LOD limit");
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))),"sky upload allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),"sky upload list");
    require(upload.record(list.Get()),"sky upload recording");
    transition(list.Get(),upload.texture.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    auto desc=upload.texture->GetDesc(); UINT64 bytes=0;
    device->GetCopyableFootprints(&desc,0,desc.MipLevels,0,nullptr,nullptr,nullptr,&bytes);
    D3D12_RESOURCE_DESC rd={}; rd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width=bytes;
    rd.Height=rd.DepthOrArraySize=rd.MipLevels=1; rd.SampleDesc.Count=1; rd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK;
    Com<ID3D12Resource> readback;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&rd,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))),"sky mip readback");
    for(UINT level=0;level<source.mips.size();++level) {
        D3D12_TEXTURE_COPY_LOCATION src={},dst={}; src.pResource=upload.texture.Get(); src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; src.SubresourceIndex=level;
        dst.pResource=readback.Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=upload.footprints[level];
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    }
    require(SUCCEEDED(list->Close()),"sky upload close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"sky upload fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"sky upload event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)),"sky upload signal");
    require(WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"sky upload completion"); CloseHandle(event);
    void* data=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(bytes)};
    require(SUCCEEDED(readback->Map(0,&range,&data)),"sky upload map");
    for(std::size_t level=0;level<source.mips.size();++level) {
        const auto& mip=source.mips[level]; const auto& fp=upload.footprints[level];
        const auto row=std::size_t(mip.width)*(source.format==SkyTextureFormat::LinearRGBA32F?16:4);
        for(unsigned y=0;y<mip.height;++y)
            require(std::memcmp(static_cast<const std::uint8_t*>(data)+fp.Offset+std::size_t(y)*fp.Footprint.RowPitch,
                mip.bytes.data()+std::size_t(y)*row,row)==0,"native sky every mip byte matches source");
    }
    D3D12_RANGE empty={0,0}; readback->Unmap(0,&empty);
    SkyTextureSnapshot invalid=source; invalid.mips[0].bytes.pop_back();
    require(FAILED(upload.create(device,invalid)) && !upload.texture && !upload.staging,"invalid upload clears stale resources");
}
inline void runSkyUploads(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    for(unsigned format=0;format<3;++format) {
        SkyTextureSnapshot s; s.resource=1; s.revision=1; s.format=static_cast<SkyTextureFormat>(format);
        s.filter=SkyTextureFilter::Trilinear; s.lastMip=2;
        for(unsigned level=0;level<3;++level) {
            SkyTextureMip mip; mip.width=8u>>level; mip.height=32u>>level;
            mip.bytes.resize(std::size_t(mip.width)*mip.height*(format==2?16:4));
            if(format==2) {
                for(std::size_t at=0;at<mip.bytes.size();at+=4) {
                    const float value=static_cast<float>(at%37)+static_cast<float>(level)*.25f;
                    std::memcpy(mip.bytes.data()+at,&value,4);
                }
            } else for(std::size_t at=0;at<mip.bytes.size();++at) mip.bytes[at]=static_cast<std::uint8_t>((at+level*23)%256);
            s.mips.push_back(std::move(mip));
        }
        testSkyUpload(device,queue,s);
    }
    std::cout<<"[PASS] Native sky texture upload: three formats, limited mip chains, exact GPU bytes and stale-output rejection"<<std::endl;
}
}
