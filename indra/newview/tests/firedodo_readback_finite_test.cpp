// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_native_cloud_readback.h"
#include <d3d12sdklayers.h>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
static void require(bool good,const char* message) {
    if(!good){std::cerr<<"FAIL "<<message<<'\n';std::exit(1);}
}
static unsigned bytesFor(DXGI_FORMAT format) {
    switch(format) {
    case DXGI_FORMAT_R32G32B32A32_FLOAT:return 16;
    case DXGI_FORMAT_R32G32_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:return 8;
    case DXGI_FORMAT_R16_FLOAT:return 2;
    default:return 4;
    }
}
static void cpu() {
    unsigned halfCases=0,scalarHalfCases=0,floatCases=0;
    for(unsigned bits=0;bits<65536;++bits) {
        const unsigned exponent=(bits>>10)&31,fraction=bits&1023;
        float decoded=exponent==31?(fraction?std::numeric_limits<float>::quiet_NaN():
            std::numeric_limits<float>::infinity()):exponent?std::ldexp(1.f+fraction/1024.f,int(exponent)-15):
            std::ldexp(float(fraction),-24);
        if(bits&0x8000u)decoded=-decoded;
        const float fast=readbackDecodeHalf(static_cast<std::uint16_t>(bits));
        require(!std::memcmp(&decoded,&fast,sizeof(float)),"all65536 half decodes bit-exact to legacy ldexp incl NaN/sign/zero");
        const std::array<std::uint16_t,3> scalar{{0,static_cast<std::uint16_t>(bits),0}};
        require(readbackFiniteRow(DXGI_FORMAT_R16_FLOAT,scalar.data(),3)==std::isfinite(decoded),
            "all65536 scalar half encodings independently classified in an R16 row");++scalarHalfCases;
        for(unsigned component=0;component<4;++component) {
            std::array<std::uint16_t,8> values{};values[4+component]=static_cast<std::uint16_t>(bits);
            require(readbackFiniteRow(DXGI_FORMAT_R16G16B16A16_FLOAT,values.data(),2)==std::isfinite(decoded),
                "exhaustive signed half bits across every component");++halfCases;
        }
    }
    for(auto format:{DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_TYPELESS,DXGI_FORMAT_R32G32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT}) {
        const unsigned components=bytesFor(format)/4;
        for(unsigned sign=0;sign<2;++sign)for(unsigned exponent=0;exponent<256;++exponent)
            for(unsigned fraction:{0u,1u,0x3fffffu,0x400000u,0x7fffffu})for(unsigned c=0;c<components;++c) {
                std::array<std::uint32_t,12> values{};
                const std::uint32_t bits=(sign<<31)|(exponent<<23)|fraction;float decoded=0;
                std::memcpy(&decoded,&bits,4);values[components+c]=bits;
                require(readbackFiniteRow(format,values.data(),3)==std::isfinite(decoded),"IEEE32 sign/exponent/mantissa oracle");++floatCases;
            }
    }
    std::array<unsigned char,65> bytes;bytes.fill(255);
    for(auto format:{DXGI_FORMAT_R16G16B16A16_UNORM,DXGI_FORMAT_R10G10B10A2_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM})
        require(readbackFiniteRow(format,bytes.data()+1,4),"all encoded UNORM values finite, unaligned row supported");
    std::array<std::uint32_t,3> row{{0x3f800000u,0x80000000u,0x7f800000u}};
    require(readbackFiniteRow(DXGI_FORMAT_R32_FLOAT,row.data(),2) &&
        !readbackFiniteRow(DXGI_FORMAT_R32_FLOAT,row.data(),3),"only pixel bytes, not row padding");
    const std::array<std::uint16_t,3> scalarPadding{{0x3c00u,0x8000u,0x7c00u}};
    std::array<unsigned char,7> unalignedHalf{};
    std::memcpy(unalignedHalf.data()+1,scalarPadding.data(),6);
    require(readbackFiniteRow(DXGI_FORMAT_R16_FLOAT,unalignedHalf.data()+1,2) &&
        !readbackFiniteRow(DXGI_FORMAT_R16_FLOAT,unalignedHalf.data()+1,3),
        "unaligned scalar half row reads exactly two bytes per pixel and ignores padding");
    require(!readbackFiniteRow(DXGI_FORMAT_UNKNOWN,bytes.data(),1) &&
        !readbackFiniteRow(DXGI_FORMAT_R32_FLOAT,nullptr,1) && !readbackFiniteRow(DXGI_FORMAT_R32_FLOAT,row.data(),0),
        "invalid formats/pointers/zero count denied");
    std::cout<<"PASS finiteCpu halfRgbaComponentCases="<<halfCases<<" scalarHalfCases="<<scalarHalfCases
        <<" halfDecodeBitExact=65536 floatCases="<<floatCases<<" finiteNotEquality=1\n";
}
static void decodeBenchmark() {
    const std::size_t components=std::size_t(2042)*1749*4;
    std::vector<std::uint16_t> input(components);
    for(std::size_t p=0;p<components;++p)input[p]=static_cast<std::uint16_t>(p%0x7c00u);
    std::vector<float> legacy(components),fast(components);
    const auto start=std::chrono::steady_clock::now();
    for(std::size_t p=0;p<components;++p) {
        const unsigned exponent=(input[p]>>10)&31,fraction=input[p]&1023;
        float value=exponent?std::ldexp(1.f+fraction/1024.f,int(exponent)-15):std::ldexp(float(fraction),-24);
        if(input[p]&0x8000u)value=-value;legacy[p]=value;
    }
    const auto oldEnd=std::chrono::steady_clock::now();
    for(std::size_t p=0;p<components;++p)fast[p]=readbackDecodeHalf(input[p]);
    const auto end=std::chrono::steady_clock::now();
    require(!std::memcmp(legacy.data(),fast.data(),components*sizeof(float)),"large decoded image exact");
    const auto oldMs=std::chrono::duration<double,std::milli>(oldEnd-start).count(),newMs=std::chrono::duration<double,std::milli>(end-oldEnd).count();
    std::cout<<"INFO halfDecodeBenchmark extent=2042x1749 rgba=1 legacyMs="<<oldMs<<" bitDecodeMs="<<newMs
        <<" speedup="<<oldMs/newMs<<" imageBitsExact=1 syntheticDecodeOnly=1 livePauseUnverified=1\n";
}
class Fixture {
public:
    Com<ID3D12Device> device;Com<ID3D12CommandQueue> queue;Com<ID3D12Fence> fence;
    Com<ID3D12CommandAllocator> allocator;Com<ID3D12GraphicsCommandList> list;Com<ID3D12InfoQueue> info;
    UINT64 sequence=0;
    Fixture() {
        Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"debug layer available");
        debug->EnableDebugLayer();require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"device");
        require(SUCCEEDED(device.As(&info)),"debug info queue");
        D3D12_COMMAND_QUEUE_DESC desc={};desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
        require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))) &&
            SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))) &&
            SUCCEEDED(device->CreateCommandAllocator(desc.Type,IID_PPV_ARGS(&allocator))) &&
            SUCCEEDED(device->CreateCommandList(0,desc.Type,allocator.Get(),nullptr,IID_PPV_ARGS(&list))) &&
            SUCCEEDED(list->Close()),"command owners");
    }
    void begin() {require(SUCCEEDED(allocator->Reset()) && SUCCEEDED(list->Reset(allocator.Get(),nullptr)),"reset after retirement");}
    void retire() {
        require(SUCCEEDED(list->Close()),"close");ID3D12CommandList* lists[]={list.Get()};queue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(queue->Signal(fence.Get(),++sequence)),"signal");
        HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);require(event!=nullptr,"event");
        require(SUCCEEDED(fence->SetEventOnCompletion(sequence,event)),"retirement event");
        const auto waited=WaitForSingleObject(event,30000);CloseHandle(event);
        require(waited==WAIT_OBJECT_0 && fence->GetCompletedValue()>=sequence && SUCCEEDED(device->GetDeviceRemovedReason()),"retired");
    }
    std::vector<CloudReadback> copy(DXGI_FORMAT format,unsigned width,unsigned height,std::uint32_t bad,unsigned count) {
        begin();Com<ID3D12Resource> texture,upload;
        D3D12_HEAP_PROPERTIES heap={};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=width;desc.Height=height;
        desc.DepthOrArraySize=1;desc.MipLevels=1;desc.Format=format;desc.SampleDesc.Count=1;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,IID_PPV_ARGS(&texture))),"texture");
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 size=0;
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&size);
        D3D12_RESOURCE_DESC buffer={};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=size;
        buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(&upload))),"upload");
        void* mapped=nullptr;const D3D12_RANGE empty={0,0};require(SUCCEEDED(upload->Map(0,&empty,&mapped)),"upload map");
        std::memset(mapped,255,static_cast<std::size_t>(size)); // NaN-like row padding must be ignored.
        const unsigned bytes=bytesFor(format);
        const unsigned componentBytes=(format==DXGI_FORMAT_R16G16B16A16_FLOAT || format==DXGI_FORMAT_R16_FLOAT)?2:4;
        for(unsigned y=0;y<height;++y) {
            auto* row=static_cast<unsigned char*>(mapped)+footprint.Offset+std::size_t(y)*footprint.Footprint.RowPitch;
            std::memset(row,0,std::size_t(width)*bytes);
            if(bad && y==height-1) {
                auto* finalComponent=row+std::size_t(width)*bytes-componentBytes;
                std::memcpy(finalComponent,&bad,componentBytes);
            }
        }
        upload->Unmap(0,nullptr);
        D3D12_TEXTURE_COPY_LOCATION src={},dst={};src.pResource=upload.Get();src.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint=footprint;dst.pResource=texture.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        D3D12_RESOURCE_BARRIER barrier={};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;barrier.Transition.pResource=texture.Get();
        barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_DEST;barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
        list->ResourceBarrier(1,&barrier);std::vector<CloudReadback> result(count);
        for(auto& r:result)require(SUCCEEDED(r.create(device.Get(),texture.Get(),width,height)) &&
            SUCCEEDED(r.record(list.Get(),texture.Get())),"readback record");
        retire();return result;
    }
    void noErrors() {
        unsigned errors=0;
        for(UINT64 n=0;n<info->GetNumStoredMessages();++n) {
            SIZE_T size=0;info->GetMessage(n,nullptr,&size);std::vector<unsigned char> data(size);
            auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());require(SUCCEEDED(info->GetMessage(n,message,&size)),"debug message");
            if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
                ++errors;std::cerr<<message->pDescription<<'\n';
            }
        }
        require(!errors,"debug layer error free");std::cout<<"PASS finiteGpu debugErrors=0\n";
    }
};
static void gpu(bool benchmark) {
    Fixture f;unsigned cases=0;
    for(auto format:{DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32_FLOAT,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32_TYPELESS,
        DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R16_FLOAT,DXGI_FORMAT_R16G16B16A16_UNORM,DXGI_FORMAT_R10G10B10A2_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM}) {
        const bool half=format==DXGI_FORMAT_R16G16B16A16_FLOAT || format==DXGI_FORMAT_R16_FLOAT;
        const bool fp=half || format==DXGI_FORMAT_R32G32B32A32_FLOAT || format==DXGI_FORMAT_R32G32_FLOAT ||
            format==DXGI_FORMAT_R32_FLOAT || format==DXGI_FORMAT_R32_TYPELESS;
        const std::vector<std::uint32_t> patterns=fp?(half?std::vector<std::uint32_t>{0,0x7c00,0xfc00,0x7c01,0xfe00,0x0001,0x8000}:
            std::vector<std::uint32_t>{0,0x7f800000,0xff800000,0x7f800001,0xffc00001,0x00000001,0x80000000}):std::vector<std::uint32_t>{0,0xffffffff};
        for(auto bits:patterns)for(unsigned height:{4u,5u}) {
            auto copies=f.copy(format,7,height,bits,2);std::uint64_t pixels=99;bool finite=true;CloudReadbackStats stats;
            require(FAILED(copies[0].inspectFinitePixels(false,pixels,finite)) && !pixels && !finite,"retirement denial");
            require(SUCCEEDED(copies[0].inspect(stats)) && SUCCEEDED(copies[0].inspectFinitePixels(true,pixels,finite)) &&
                pixels==stats.pixels && pixels==7*height && finite==stats.finite,"GPU finite matches full statistics oracle");
            bool exact=false;require(SUCCEEDED(copies[0].comparePixelBits(copies[1],true,exact)) && exact,"exact comparison unchanged");++cases;
        }
    }
    CloudReadback unavailable;std::uint64_t pixels=99;bool finite=true;
    require(FAILED(unavailable.inspectFinitePixels(true,pixels,finite)) && !pixels && !finite,"unrecorded denial");
    std::cout<<"PASS finiteGpu cases="<<cases<<" formats=9 oddEven=1 nonfiniteRejected=1 paddingIgnored=1 exactComparisonUnchanged=1\n";
    if(benchmark)for(auto format:{DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32_FLOAT}) {
        auto copies=f.copy(format,2042,1749,0,9);
        auto start=std::chrono::steady_clock::now();
        for(const auto& r:copies) {CloudReadbackStats stats;require(SUCCEEDED(r.inspect(stats)) && stats.finite && stats.pixels==3571458,"large reference");}
        const auto oldEnd=std::chrono::steady_clock::now();
        for(const auto& r:copies) {std::uint64_t count=0;bool valid=false;
            require(SUCCEEDED(r.inspectFinitePixels(true,count,valid)) && valid && count==3571458,"large finite");}
        const auto end=std::chrono::steady_clock::now();
        const auto oldMs=std::chrono::duration<double,std::milli>(oldEnd-start).count(),newMs=std::chrono::duration<double,std::milli>(end-oldEnd).count();
        std::cout<<"INFO finiteBenchmark format="<<int(format)<<" extent=2042x1749 images=9 inspectMs="<<oldMs<<" finiteMs="<<newMs
            <<" speedup="<<oldMs/newMs<<" syntheticReadbackOnly=1 livePauseUnverified=1\n";
    }
    f.noErrors();
}
int main(int argc,char** argv) {
    cpu();if(argc>1) {require(std::string(argv[1])=="--gpu" || std::string(argv[1])=="--benchmark","known test mode");
        if(std::string(argv[1])=="--benchmark")decodeBenchmark();gpu(std::string(argv[1])=="--benchmark");}
    return 0;
}
