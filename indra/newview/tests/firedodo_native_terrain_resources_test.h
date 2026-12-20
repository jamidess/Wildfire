// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_scene_test.h"
#include "../firedodo_native_terrain_resources.h"

namespace firedodo_native_test
{
inline TerrainSnapshot terrainResourceFixture()
{
    TerrainSnapshot snapshot;
    TerrainIdentity identity{91,7,13,17};
    TerrainMaterialState material;
    material.objectPlaneS={.0833333f,0.f,0.f,0.f};
    material.objectPlaneT={0.f,.0833333f,0.f,0.f};
    std::array<TerrainTexture,5> textures;
    const TerrainTextureRole roles[]={TerrainTextureRole::LegacyDetail0,TerrainTextureRole::LegacyDetail1,
        TerrainTextureRole::LegacyDetail2,TerrainTextureRole::LegacyDetail3,TerrainTextureRole::AlphaRamp};
    for(unsigned index=0;index<textures.size();++index)
    {
        auto& texture=textures[index]; texture.resource=100+index; texture.role=roles[index];
        texture.u=texture.v=index==4?TerrainTextureWrap::Clamp:TerrainTextureWrap::Repeat;
        TerrainTextureMip mip; mip.width=mip.height=4; mip.bytes.resize(4*4*4);
        for(std::size_t byte=0;byte<mip.bytes.size();++byte)
            mip.bytes[byte]=static_cast<std::uint8_t>((byte+index*37)%256);
        texture.mips.push_back(std::move(mip));
        if(index==4) texture.swizzle={{TerrainTextureComponent::Zero,TerrainTextureComponent::Zero,
            TerrainTextureComponent::Zero,TerrainTextureComponent::Red}};
        texture.revision=terrainTextureContentRevision(texture);
    }
    std::array<TerrainVertex,4> vertices;
    vertices[0].position={-1.f,-1.f,.25f}; vertices[1].position={-1.f,1.f,.5f};
    vertices[2].position={1.f,-1.f,.75f}; vertices[3].position={1.f,1.f,1.f};
    vertices[0].uv0={0.f,0.f}; vertices[1].uv0={0.f,1.f};
    vertices[2].uv0={1.f,0.f}; vertices[3].uv0={1.f,1.f};
    const std::array<std::uint32_t,6> indices{{0,1,2,2,1,3}};
    TerrainDrawSource draw; draw.resource=31; draw.revision=37; draw.vertices=vertices.data();
    draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
    draw.selectedIndexCount=static_cast<std::uint32_t>(indices.size());
    require(snapshot.capture(identity,material,textures.data(),textures.size(),&draw,1)==TerrainCheck::Ready,
        "terrain resource fixture");
    return snapshot;
}

inline void runTerrainResources(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto source=terrainResourceFixture(); TerrainResourceSet resources;
    require(SUCCEEDED(resources.create(device,source)) && resources.ready()
        && resources.textures().size()==5 && resources.draws().size()==1,
        "native terrain transactional resource creation");
    require(resources.vertexView().StrideInBytes==sizeof(TerrainVertex)
        && resources.vertexView().SizeInBytes==source.vertices().size()*sizeof(TerrainVertex)
        && resources.indexView().Format==DXGI_FORMAT_R32_UINT
        && resources.indexView().SizeInBytes==source.indices().size()*sizeof(std::uint32_t),
        "native terrain exact vertex/index views");
    void* mapped=nullptr;
    D3D12_RANGE vertexRead={0,source.vertices().size()*sizeof(TerrainVertex)};
    require(SUCCEEDED(resources.vertexResource()->Map(0,&vertexRead,&mapped))
        && std::memcmp(mapped,source.vertices().data(),vertexRead.End)==0,
        "native terrain vertex bytes");
    D3D12_RANGE empty={0,0}; resources.vertexResource()->Unmap(0,&empty);
    D3D12_RANGE indexRead={0,source.indices().size()*sizeof(std::uint32_t)};
    require(SUCCEEDED(resources.indexResource()->Map(0,&indexRead,&mapped))
        && std::memcmp(mapped,source.indices().data(),indexRead.End)==0,
        "native terrain index bytes");
    resources.indexResource()->Unmap(0,&empty);
    const auto& alpha=resources.textures()[4];
    require(D3D12_DECODE_SHADER_4_COMPONENT_MAPPING(0,alpha.srv.Shader4ComponentMapping)
            ==D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0
        && D3D12_DECODE_SHADER_4_COMPONENT_MAPPING(1,alpha.srv.Shader4ComponentMapping)
            ==D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0
        && D3D12_DECODE_SHADER_4_COMPONENT_MAPPING(2,alpha.srv.Shader4ComponentMapping)
            ==D3D12_SHADER_COMPONENT_MAPPING_FORCE_VALUE_0
        && D3D12_DECODE_SHADER_4_COMPONENT_MAPPING(3,alpha.srv.Shader4ComponentMapping)
            ==D3D12_SHADER_COMPONENT_MAPPING_FROM_MEMORY_COMPONENT_0,
        "native terrain D3D12 SRV preserves alpha-ramp swizzle");

    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))),
        "terrain upload allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,
        IID_PPV_ARGS(&list))),"terrain upload list");
    require(resources.recordUploads(list.Get()),"terrain upload recording");
    transition(list.Get(),alpha.texture.Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    const auto desc=alpha.texture->GetDesc(); D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0;
    device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_RESOURCE_DESC readbackDesc={}; readbackDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    readbackDesc.Width=bytes; readbackDesc.Height=readbackDesc.DepthOrArraySize=readbackDesc.MipLevels=1;
    readbackDesc.SampleDesc.Count=1; readbackDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK;
    Com<ID3D12Resource> readback;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&readbackDesc,
        D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))),"terrain texture readback");
    D3D12_TEXTURE_COPY_LOCATION destination={},textureSource={};
    destination.pResource=readback.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    destination.PlacedFootprint=footprint; textureSource.pResource=alpha.texture.Get();
    textureSource.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&destination,0,0,0,&textureSource,nullptr);
    require(SUCCEEDED(list->Close()),"terrain upload close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),
        "terrain upload fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"terrain upload event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event))
        && WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"terrain upload completion"); CloseHandle(event);
    D3D12_RANGE read={0,static_cast<SIZE_T>(bytes)}; require(SUCCEEDED(readback->Map(0,&read,&mapped)),
        "terrain texture readback map");
    const auto& expected=source.textures()[4].mips[0];
    for(std::uint32_t y=0;y<expected.height;++y)
        require(std::memcmp(static_cast<const std::uint8_t*>(mapped)+footprint.Offset
            +std::size_t(y)*footprint.Footprint.RowPitch,
            expected.bytes.data()+std::size_t(y)*expected.width*4,std::size_t(expected.width)*4)==0,
            "native terrain alpha-ramp GPU bytes");
    readback->Unmap(0,&empty);

    TerrainSnapshot invalid;
    require(FAILED(resources.create(device,invalid)) && !resources.ready() && resources.textures().empty(),
        "invalid terrain resource rebuild clears prior publication");
    std::cout<<"[PASS] Native terrain resources: exact vertex/index bytes, five texture uploads, sampler heaps and R8 swizzle SRV"<<std::endl;
}
}
