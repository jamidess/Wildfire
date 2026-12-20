// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_submission.h"
#include "../firedodo_native_present_consumer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_scene_preprocess.h"
#include <functional>
#include <memory>

namespace firedodo_native_test
{
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
inline void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    list->ResourceBarrier(1,&barrier);
}
inline Com<ID3DBlob> compile(const char* source,const char* entry,const char* target)
{
    Com<ID3DBlob> code,error;
    HRESULT hr=D3DCompile(source,std::strlen(source),"native-scene-test",nullptr,nullptr,
        entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if (FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"native shader compile"); return code;
}
struct Readback
{
    Com<ID3D12Resource> buffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint={};
    UINT64 bytes=0;
    void create(ID3D12Device* device,ID3D12Resource* source)
    {
        auto desc=source->GetDesc();
        device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd={}; rd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width=bytes; rd.Height=1; rd.DepthOrArraySize=1; rd.MipLevels=1;
        rd.SampleDesc.Count=1; rd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&rd,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"native readback allocation");
    }
    void copy(ID3D12GraphicsCommandList* list,ID3D12Resource* source)
    {
        D3D12_TEXTURE_COPY_LOCATION src={}; src.pResource=source;
        src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst={}; dst.pResource=buffer.Get();
        dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=footprint;
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    }
    template<class T> T pixel(unsigned x,unsigned y)
    {
        void* data=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(bytes)};
        require(SUCCEEDED(buffer->Map(0,&range,&data)),"native readback map");
        T value;
        std::memcpy(&value,static_cast<unsigned char*>(data)+footprint.Offset
            +y*footprint.Footprint.RowPitch+x*sizeof(T),sizeof(T));
        D3D12_RANGE written={0,0}; buffer->Unmap(0,&written); return value;
    }
    void finiteHdr()
    {
        void* data=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(bytes)};
        require(SUCCEEDED(buffer->Map(0,&range,&data)),"native full HDR map");
        unsigned lit=0;
        for(unsigned y=0;y<footprint.Footprint.Height;++y) {
            const auto* row=reinterpret_cast<const unsigned short*>(static_cast<unsigned char*>(data)
                +footprint.Offset+y*footprint.Footprint.RowPitch);
            for(unsigned x=0;x<footprint.Footprint.Width;++x) {
                for(unsigned c=0;c<3;++c) require((row[4*x+c]&0x7c00)!=0x7c00,"native full image has no NaN/Inf RGB");
                if(row[4*x]>0x3800 && row[4*x]<0x7c00) ++lit;
            }
        }
        D3D12_RANGE written={0,0}; buffer->Unmap(0,&written);
        require(lit>footprint.Footprint.Width*footprint.Footprint.Height/20,"native image contains rendered scene");
    }
};

inline void runSceneColorPreprocessor(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    constexpr unsigned width=8,height=4;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=width; desc.Height=height; desc.DepthOrArraySize=1; desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.SampleDesc.Count=1;
    desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Com<ID3D12Resource> source;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&source))),
        "pre-resolve source allocation");
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heapDesc.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> rtv;
    require(SUCCEEDED(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv))),
        "pre-resolve RTV allocation");
    device->CreateRenderTargetView(source.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_PPV_ARGS(&allocator))) && SUCCEEDED(device->CreateCommandList(0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),
        "pre-resolve command allocation");
    const float hdr[4]={2.f,.25f,-.5f,.75f};
    list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),hdr,0,nullptr);
    transition(list.Get(),source.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    SceneColorPreprocessor preprocessor;
    require(SUCCEEDED(preprocessor.create(device,{width,height})),"pre-resolve clamp owner");
    ID3D12Resource* prepared=nullptr;
    require(SUCCEEDED(preprocessor.recordBefore(list.Get(),source.Get(),1,prepared)) && prepared,
        "record pre-resolve clamp");
    CloudReadback readback;
    require(SUCCEEDED(readback.create(device,prepared,width,height)),"pre-resolve readback allocation");
    transition(list.Get(),prepared,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(readback.record(list.Get(),prepared)),"pre-resolve readback record");
    transition(list.Get(),prepared,D3D12_RESOURCE_STATE_COPY_SOURCE,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(preprocessor.recordAfter(list.Get(),1,prepared)) && SUCCEEDED(list->Close()),
        "restore pre-resolve clamp target");
    Submission timeline;
    require(SUCCEEDED(timeline.create(device,queue)) && SUCCEEDED(timeline.submit(list.Get(),1)) &&
        SUCCEEDED(timeline.finishConsumers(1)) && SUCCEEDED(timeline.waitRetired(1,30000)),
        "retire pre-resolve clamp");
    CloudReadbackStats stats;
    require(SUCCEEDED(readback.inspect(stats)) && stats.valid() && stats.pixels==width*height &&
        stats.minimum==0.f && stats.maximum==1.f && SUCCEEDED(timeline.stopAndDrain()),
        "pre-resolve clamp readback range");
    std::cout<<"[PASS] Native legacy pre-resolve clamp: HDR [2,.25,-.5] -> [1,.25,0], three-slot owner and restored resource states"<<std::endl;

    Com<ID3D12Resource> legacySource;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&legacySource))),
        "legacy-sky source allocation");
    device->CreateRenderTargetView(legacySource.Get(),nullptr,
        rtv->GetCPUDescriptorHandleForHeapStart());
    Com<ID3D12CommandAllocator> legacyAllocator;
    Com<ID3D12GraphicsCommandList> legacyList;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_PPV_ARGS(&legacyAllocator))) && SUCCEEDED(device->CreateCommandList(0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,legacyAllocator.Get(),nullptr,
        IID_PPV_ARGS(&legacyList))),"legacy-sky command allocation");
    const float encoded[4]={.5f,.5f,.5f,.5f};
    legacyList->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),encoded,0,nullptr);
    transition(legacyList.Get(),legacySource.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    SceneColorPreprocessor legacyPreprocessor;
    require(SUCCEEDED(legacyPreprocessor.create(device,{width,height},
        SceneColorPreparation::LegacySkyGBuffer,1.f)) &&
        legacyPreprocessor.preparation()==SceneColorPreparation::LegacySkyGBuffer &&
        legacyPreprocessor.skyHdrScale()==1.f,"legacy-sky decode owner");
    ID3D12Resource* decoded=nullptr;
    require(SUCCEEDED(legacyPreprocessor.recordBefore(legacyList.Get(),legacySource.Get(),1,
        decoded)) && decoded,"record legacy-sky sRGB decode");
    CloudReadback legacyReadback;
    require(SUCCEEDED(legacyReadback.create(device,decoded,width,height)),
        "legacy-sky readback allocation");
    transition(legacyList.Get(),decoded,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(legacyReadback.record(legacyList.Get(),decoded)),
        "legacy-sky readback record");
    transition(legacyList.Get(),decoded,D3D12_RESOURCE_STATE_COPY_SOURCE,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(legacyPreprocessor.recordAfter(legacyList.Get(),1,decoded)) &&
        SUCCEEDED(legacyList->Close()),"restore legacy-sky decode target");
    Submission legacyTimeline;
    require(SUCCEEDED(legacyTimeline.create(device,queue)) &&
        SUCCEEDED(legacyTimeline.submit(legacyList.Get(),1)) &&
        SUCCEEDED(legacyTimeline.finishConsumers(1)) &&
        SUCCEEDED(legacyTimeline.waitRetired(1,30000)),"retire legacy-sky decode");
    CloudReadbackStats legacyStats;
    require(SUCCEEDED(legacyReadback.inspect(legacyStats)) && legacyStats.valid() &&
        legacyStats.pixels==width*height && std::abs(legacyStats.minimum-.214041f)<.001f &&
        std::abs(legacyStats.maximum-.5f)<.001f &&
        SUCCEEDED(legacyTimeline.stopAndDrain()),"legacy-sky sRGB decode range");
    std::cout<<"[PASS] Native legacy sky preparation: post-blend sRGB .5 -> linear .214041, alpha preserved and resource states restored"<<std::endl;
}

inline void runSdrPresentConsumer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    constexpr unsigned sourceWidth=17,sourceHeight=9,outputWidth=31,outputHeight=13;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC sourceDesc={};
    sourceDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    sourceDesc.Width=sourceWidth; sourceDesc.Height=sourceHeight;
    sourceDesc.DepthOrArraySize=1; sourceDesc.MipLevels=1;
    sourceDesc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    sourceDesc.SampleDesc.Count=1; sourceDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Com<ID3D12Resource> source;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&sourceDesc,
        D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&source))),
        "SDR presentation source allocation");
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> rtv;
    require(SUCCEEDED(device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtv))),
        "SDR presentation source RTV");
    device->CreateRenderTargetView(source.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
    Com<ID3D12CommandAllocator> producerAllocator,readAllocator;
    Com<ID3D12GraphicsCommandList> producerList,readList;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&producerAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            producerAllocator.Get(),nullptr,IID_PPV_ARGS(&producerList))),
        "SDR presentation producer commands");
    const float hdr[]={2.f,.5f,.125f,.25f};
    producerList->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),hdr,0,nullptr);
    transition(producerList.Get(),source.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback sourceRead,resultRead;
    require(SUCCEEDED(sourceRead.create(device,source.Get(),sourceWidth,sourceHeight)) &&
        SUCCEEDED(sourceRead.record(producerList.Get(),source.Get())) &&
        SUCCEEDED(producerList->Close()),"SDR presentation source readback");

    SdrPresentConsumer present;
    require(SUCCEEDED(present.create(device,{outputWidth,outputHeight})) &&
        SUCCEEDED(present.record(source.Get())) && present.commands() && present.target() &&
        present.record(source.Get())==E_INVALIDARG,
        "single-use SDR presentation recording");
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&readAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            readAllocator.Get(),nullptr,IID_PPV_ARGS(&readList))) &&
        SUCCEEDED(resultRead.create(device,present.target(),outputWidth,outputHeight)) &&
        SUCCEEDED(resultRead.record(readList.Get(),present.target())) &&
        SUCCEEDED(readList->Close()),"SDR presentation result readback commands");

    Submission timeline;
    Com<ID3D12Fence> gate;
    require(SUCCEEDED(timeline.create(device,queue)) &&
        SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))) &&
        SUCCEEDED(queue->Wait(gate.Get(),1)) &&
        SUCCEEDED(timeline.submit(producerList.Get(),1)) &&
        SUCCEEDED(timeline.appendConsumer(present.commands(),1)) &&
        SUCCEEDED(timeline.appendConsumer(readList.Get(),1)),
        "ordered SDR presentation consumer chain");
    Id retired=99;
    require(SUCCEEDED(timeline.retired(retired)) && !retired &&
        timeline.waitReady(1,0)==HRESULT_FROM_WIN32(WAIT_TIMEOUT) &&
        SUCCEEDED(timeline.finishConsumers(1)) &&
        timeline.finishConsumers(1)==E_INVALIDARG &&
        timeline.waitRetired(1,0)==HRESULT_FROM_WIN32(WAIT_TIMEOUT),
        "SDR presentation remains pending until all consumers retire");
    require(SUCCEEDED(gate->Signal(1)) && SUCCEEDED(timeline.waitRetired(1,30000)),
        "retire SDR presentation consumer chain");
    CloudReadbackStats resultStats;
    CloudSdrReadbackStats parity;
    require(SUCCEEDED(resultRead.inspect(resultStats)) && resultStats.valid() &&
        resultStats.minimum>=0.f && resultStats.maximum<=1.f &&
        SUCCEEDED(CloudReadback::inspectSdrToneMap(sourceRead,resultRead,parity)) &&
        parity.valid() && SUCCEEDED(timeline.stopAndDrain()) &&
        SUCCEEDED(timeline.stoppedAndDrained()),
        "SDR presentation matches independent CPU oracle and drains");
    std::cout<<"[PASS] Native SDR presentation consumer: 17x9 RGBA16F -> 31x13 RGBA8, CPU oracle max="
        <<parity.maximumError<<", separate same-queue lists and delayed retirement"<<std::endl;

    // Repeat into a caller-owned PRESENT resource. A following diagnostic
    // consumer temporarily copies it and restores PRESENT, proving the state
    // contract required by a real swapchain backbuffer.
    D3D12_RESOURCE_DESC externalDesc={};
    externalDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    externalDesc.Width=outputWidth; externalDesc.Height=outputHeight;
    externalDesc.DepthOrArraySize=1; externalDesc.MipLevels=1;
    externalDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    externalDesc.SampleDesc.Count=1;
    externalDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Com<ID3D12Resource> external;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&externalDesc,
        D3D12_RESOURCE_STATE_PRESENT,nullptr,IID_PPV_ARGS(&external))),
        "external PRESENT target allocation");
    const SdrToneMapConfig legacyToneMap{SdrTransfer::CapturedLegacySky,.65f};
    SdrPresentConsumer externalPresent;
    require(SUCCEEDED(externalPresent.createForPresent(device,external.Get(),
            {outputWidth,outputHeight},legacyToneMap)) &&
        SUCCEEDED(externalPresent.record(source.Get())),
        "record caller-owned PRESENT target");
    Com<ID3D12CommandAllocator> externalProducerAllocator,externalReadAllocator;
    Com<ID3D12GraphicsCommandList> externalProducer,externalReadList;
    CloudReadback externalRead;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&externalProducerAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            externalProducerAllocator.Get(),nullptr,IID_PPV_ARGS(&externalProducer))) &&
        SUCCEEDED(externalProducer->Close()) &&
        SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&externalReadAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            externalReadAllocator.Get(),nullptr,IID_PPV_ARGS(&externalReadList))) &&
        SUCCEEDED(externalRead.create(device,external.Get(),outputWidth,outputHeight)),
        "external PRESENT diagnostic commands");
    transition(externalReadList.Get(),external.Get(),D3D12_RESOURCE_STATE_PRESENT,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(externalRead.record(externalReadList.Get(),external.Get())),
        "external PRESENT readback");
    transition(externalReadList.Get(),external.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,
        D3D12_RESOURCE_STATE_PRESENT);
    require(SUCCEEDED(externalReadList->Close()),"external PRESENT readback close");
    Submission externalTimeline;
    require(SUCCEEDED(externalTimeline.create(device,queue)) &&
        SUCCEEDED(externalTimeline.submit(externalProducer.Get(),1)) &&
        SUCCEEDED(externalTimeline.appendConsumer(externalPresent.commands(),1)) &&
        SUCCEEDED(externalTimeline.appendConsumer(externalReadList.Get(),1)) &&
        SUCCEEDED(externalTimeline.finishConsumers(1)) &&
        SUCCEEDED(externalTimeline.waitRetired(1,30000)),
        "external PRESENT same-queue retirement");
    CloudSdrReadbackStats externalParity;
    auto* const firstPresentationList=externalPresent.commands();
    require(SUCCEEDED(CloudReadback::inspectSdrToneMap(sourceRead,externalRead,
            externalParity,legacyToneMap)) && externalParity.valid(),
        "external PRESENT target matches independent CPU oracle");

    CloudReadback externalReadReuse;
    Com<ID3D12CommandAllocator> externalReadReuseAllocator;
    Com<ID3D12GraphicsCommandList> externalReadReuseList;
    require(SUCCEEDED(externalPresent.releasePresentTarget()) &&
        !externalPresent.commands() && !externalPresent.target() &&
        SUCCEEDED(externalPresent.resetForPresent(device,external.Get(),
            {outputWidth,outputHeight})) &&
        SUCCEEDED(externalPresent.record(source.Get())) &&
        externalPresent.commands()==firstPresentationList &&
        SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&externalReadReuseAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            externalReadReuseAllocator.Get(),nullptr,IID_PPV_ARGS(&externalReadReuseList))) &&
        SUCCEEDED(externalReadReuse.create(device,external.Get(),outputWidth,outputHeight)),
        "reuse immutable SDR presentation pipeline for a retired PRESENT target");
    transition(externalReadReuseList.Get(),external.Get(),D3D12_RESOURCE_STATE_PRESENT,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(externalReadReuse.record(externalReadReuseList.Get(),external.Get())),
        "reused external PRESENT readback");
    transition(externalReadReuseList.Get(),external.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,
        D3D12_RESOURCE_STATE_PRESENT);
    require(SUCCEEDED(externalReadReuseList->Close()) &&
        SUCCEEDED(externalTimeline.submit(externalProducer.Get(),2)) &&
        SUCCEEDED(externalTimeline.appendConsumer(externalPresent.commands(),2)) &&
        SUCCEEDED(externalTimeline.appendConsumer(externalReadReuseList.Get(),2)) &&
        SUCCEEDED(externalTimeline.finishConsumers(2)) &&
        SUCCEEDED(externalTimeline.waitRetired(2,30000)),
        "reused external PRESENT same-queue retirement");
    CloudSdrReadbackStats externalReuseParity;
    require(SUCCEEDED(CloudReadback::inspectSdrToneMap(sourceRead,externalReadReuse,
            externalReuseParity,legacyToneMap)) && externalReuseParity.valid() &&
        SUCCEEDED(externalTimeline.stopAndDrain()) &&
        SUCCEEDED(externalTimeline.stoppedAndDrained()),
        "reused external PRESENT target matches independent CPU oracle and drains");
    std::cout<<"[PASS] External D3D12 PRESENT target: caller-owned RGBA8, captured legacy-sky transfer, PRESENT -> RT -> PRESENT, retired pipeline/list reuse, diagnostic restore and CPU oracle max="
        <<std::max(externalParity.maximumError,externalReuseParity.maximumError)<<std::endl;
}

#ifdef FIREDODO_MIXED_IMAGE_TEST
inline void runDxgiPresentConsumer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    constexpr unsigned sourceWidth=23,sourceHeight=11;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC sourceDesc={};
    sourceDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    sourceDesc.Width=sourceWidth; sourceDesc.Height=sourceHeight;
    sourceDesc.DepthOrArraySize=1; sourceDesc.MipLevels=1;
    sourceDesc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    sourceDesc.SampleDesc.Count=1; sourceDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    Com<ID3D12Resource> source;
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> sourceRtv;
    Com<ID3D12CommandAllocator> setupAllocator;
    Com<ID3D12GraphicsCommandList> setupList;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&sourceDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&source))) &&
        SUCCEEDED(device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&sourceRtv))) &&
        SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&setupAllocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            setupAllocator.Get(),nullptr,IID_PPV_ARGS(&setupList))),
        "DXGI presentation source setup");
    const auto sourceHandle=sourceRtv->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(source.Get(),nullptr,sourceHandle);
    const float hdr[]={4.f,1.f,.25f,1.f};
    setupList->ClearRenderTargetView(sourceHandle,hdr,0,nullptr);
    transition(setupList.Get(),source.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback sourceRead;
    require(SUCCEEDED(sourceRead.create(device,source.Get(),sourceWidth,sourceHeight)) &&
        SUCCEEDED(sourceRead.record(setupList.Get(),source.Get())) &&
        SUCCEEDED(setupList->Close()),"DXGI presentation source readback");
    ID3D12CommandList* setupLists[]={setupList.Get()}; queue->ExecuteCommandLists(1,setupLists);
    Com<ID3D12Fence> setupFence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&setupFence))) &&
        SUCCEEDED(queue->Signal(setupFence.Get(),1)),"DXGI presentation source signal");
    while(setupFence->GetCompletedValue()<1) Sleep(1);

    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc={}; wc.lpfnWndProc=DefWindowProcW; wc.hInstance=instance;
    wc.lpszClassName=L"FiredodoNativeDxgiPresentTest";
    require(RegisterClassW(&wc)!=0,"register native DXGI presentation window");
    HWND window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,127,83,
        nullptr,nullptr,instance,nullptr);
    require(window!=nullptr,"create native DXGI presentation window");
    Com<IDXGIFactory4> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),
        "native DXGI presentation factory");
    DXGI_SWAP_CHAIN_DESC1 desc={};
    desc.Width=127; desc.Height=83; desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount=2; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    Com<IDXGISwapChain1> initial;
    Com<IDXGISwapChain3> swap;
    require(SUCCEEDED(factory->CreateSwapChainForHwnd(queue,window,&desc,nullptr,nullptr,&initial)) &&
        SUCCEEDED(initial.As(&swap)) &&
        SUCCEEDED(factory->MakeWindowAssociation(window,DXGI_MWA_NO_ALT_ENTER)),
        "native DXGI presentation swapchain");

    const unsigned widths[]={127,191},heights[]={83,107};
    for(unsigned frame=0;frame<2;++frame)
    {
        if(frame)
        {
            require(SUCCEEDED(swap->ResizeBuffers(2,widths[frame],heights[frame],
                DXGI_FORMAT_R8G8B8A8_UNORM,0)),"retired native DXGI ResizeBuffers");
        }
        Com<ID3D12Resource> back;
        require(SUCCEEDED(swap->GetBuffer(swap->GetCurrentBackBufferIndex(),
            IID_PPV_ARGS(&back))),"native DXGI current backbuffer");
        SdrPresentConsumer present;
        require(SUCCEEDED(present.createForPresent(device,back.Get(),
                {widths[frame],heights[frame]})) &&
            SUCCEEDED(present.record(source.Get())),"native DXGI presentation recording");
        Com<ID3D12CommandAllocator> producerAllocator,readAllocator;
        Com<ID3D12GraphicsCommandList> producer,readList;
        CloudReadback read;
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&producerAllocator))) &&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
                producerAllocator.Get(),nullptr,IID_PPV_ARGS(&producer))) &&
            SUCCEEDED(producer->Close()) &&
            SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&readAllocator))) &&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
                readAllocator.Get(),nullptr,IID_PPV_ARGS(&readList))) &&
            SUCCEEDED(read.create(device,back.Get(),widths[frame],heights[frame])),
            "native DXGI presentation diagnostics");
        transition(readList.Get(),back.Get(),D3D12_RESOURCE_STATE_PRESENT,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(read.record(readList.Get(),back.Get())),
            "native DXGI presentation readback");
        transition(readList.Get(),back.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_PRESENT);
        require(SUCCEEDED(readList->Close()),"native DXGI presentation readback close");
        Submission timeline;
        require(SUCCEEDED(timeline.create(device,queue)) &&
            SUCCEEDED(timeline.submit(producer.Get(),1)) &&
            SUCCEEDED(timeline.appendConsumer(present.commands(),1)) &&
            SUCCEEDED(timeline.appendConsumer(readList.Get(),1)),
            "native DXGI presentation ordered consumer lists");
        const HRESULT presented=swap->Present(0,0);
        require(SUCCEEDED(presented) && SUCCEEDED(timeline.finishConsumers(1)) &&
            SUCCEEDED(timeline.waitRetired(1,30000)),"native DXGI Present and retirement");
        CloudSdrReadbackStats parity;
        require(SUCCEEDED(CloudReadback::inspectSdrToneMap(sourceRead,read,parity)) &&
            parity.valid() && SUCCEEDED(timeline.stopAndDrain()) &&
            SUCCEEDED(timeline.stoppedAndDrained()),
            "native DXGI presented image CPU oracle and drain");
        back.Reset();
    }
    swap.Reset(); initial.Reset(); factory.Reset();
    DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName,instance);
    std::cout<<"[PASS] Native DXGI presentation: two real hidden Presents, caller-owned backbuffers, retired ResizeBuffers 127x83 -> 191x107, no GL ownership"<<std::endl;
}
#endif

struct TemporalResolver
{
    virtual ~TemporalResolver()=default;
    virtual void begin(ID3D12GraphicsCommandList*,Config,Submission&,Id)=0;
    virtual void evaluate(ID3D12GraphicsCommandList*,Targets&,Id,bool,float,float)=0;
    virtual void pending()=0;
    virtual void drained()=0;
};
using Capture=std::function<void(ID3D12Resource*,Config)>;
inline float sampleJitter(unsigned n,unsigned base)
{
    float value=0,weight=1;
    while(n) { weight/=static_cast<float>(base); value+=weight*(n%base); n/=base; }
    return value-.5f;
}
inline float animationX(unsigned frame)
{
    // A synthetic camera cut at frame 60; the following frame resumes motion.
    return .12f*std::sin(static_cast<float>(frame)*.08f)+(frame>=60 ? -.12f : .12f);
}
using LiveCapture=std::function<void(ID3D12Resource*,ID3D12Resource*,Config)>;
inline void run(ID3D12Device* device,ID3D12CommandQueue* queue,TemporalResolver* temporal=nullptr,Capture capture={},bool animated=false,const Config* requested=nullptr,
    LiveCapture live={},std::function<bool()> stop={},Submission* ownedTimeline=nullptr)
{
    // A native raster scene (not a GL import): overlapping near/far triangles,
    // synthetic horizontal translation, true previous-current motion, depth.
    const char* shader=R"(
cbuffer Params : register(b0) {
 float currentX; float previousX; float jitterX; float jitterY;
 float width; float height; float reset; float depth;
 float red; float green; float blue; float exposure;
};
struct V { float4 p:SV_Position; float2 motion:TEXCOORD0; };
V vs(uint id:SV_VertexID) {
 float2 p[3]={float2(-.75,-.75),float2(0,.75),float2(.75,-.75)};
 V o; o.p=float4(p[id]+float2(currentX+2*jitterX/width,-2*jitterY/height),depth,1);
 o.motion=reset>0 ? float2(0,0) : float2((previousX-currentX)*width*.5,0); return o;
}
struct G { float4 color:SV_Target0; float2 motion:SV_Target1; };
G ps(V i) { G o; o.color=float4(float3(red,green,blue)*exposure,1); o.motion=i.motion; return o; }
Texture2D<float4> inputColor:register(t0);
RWTexture2D<float4> outputColor:register(u0);
[numthreads(8,8,1)] void cs(uint3 id:SV_DispatchThreadID) {
 uint w,h,iw,ih; outputColor.GetDimensions(w,h); inputColor.GetDimensions(iw,ih);
 if(id.x<w && id.y<h) outputColor[id.xy]=inputColor.Load(int3(id.xy*uint2(iw,ih)/uint2(w,h),0));
})";
    auto vs=compile(shader,"vs","vs_5_0"), ps=compile(shader,"ps","ps_5_0");
    auto cs=compile(shader,"cs","cs_5_0");
    D3D12_ROOT_PARAMETER params[3]={};
    params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.Num32BitValues=12;
    D3D12_DESCRIPTOR_RANGE ranges[2]={};
    ranges[0].RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[0].NumDescriptors=1;
    ranges[1].RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_UAV; ranges[1].NumDescriptors=1;
    for(unsigned i=0;i<2;++i) {
        params[i+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[i+1].DescriptorTable={1,&ranges[i]};
    }
    D3D12_ROOT_SIGNATURE_DESC rootDesc={}; rootDesc.NumParameters=3; rootDesc.pParameters=params;
    Com<ID3DBlob> blob,error;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"native root serialize");
    Com<ID3D12RootSignature> root;
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"native root create");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=root.Get();
    desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; desc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; desc.RasterizerState.DepthClipEnable=TRUE;
    for(auto& rt:desc.BlendState.RenderTarget) rt.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.DepthStencilState.DepthEnable=TRUE; desc.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
    desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS;
    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets=2; desc.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.RTVFormats[1]=DXGI_FORMAT_R32G32_FLOAT; desc.DSVFormat=DXGI_FORMAT_D32_FLOAT;
    Com<ID3D12PipelineState> raster,resolve;
    require(SUCCEEDED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&raster))),"native raster PSO");
    D3D12_COMPUTE_PIPELINE_STATE_DESC compute={}; compute.pRootSignature=root.Get();
    compute.CS={cs->GetBufferPointer(),cs->GetBufferSize()};
    require(SUCCEEDED(device->CreateComputePipelineState(&compute,IID_PPV_ARGS(&resolve))),"native resolve PSO");

    Submission localTimeline;
    Submission& timeline=ownedTimeline?*ownedTimeline:localTimeline;
    Submission rejectedTimeline; rejectedTimeline.poison();
    require(FAILED(rejectedTimeline.create(device,queue)),"native poisoned owner cannot initialize");
    if(!ownedTimeline) require(SUCCEEDED(timeline.create(device,queue)),"native submission component");
    require(FAILED(timeline.create(device,queue)) && FAILED(timeline.finishConsumers(1))
        && FAILED(timeline.waitReady(1)) && FAILED(timeline.submit(nullptr,1)),"native invalid submission rejected");
    Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"native test delay gate");
    auto completed=[&]() { Id value=0; require(SUCCEEDED(timeline.retired(value)),"native retirement query"); return value; };
    UINT64 signal=0;
    // Separate generations exercise odd output sizes and real reallocations.
    const bool large=temporal || static_cast<bool>(capture);
    const Config first=requested ? *requested : (animated ? Config{{320,180},{640,360}} : (large ? Config{{640,360},{1280,720}} : Config{{32,24},{64,48}}));
    FrameRing ring(91,92,first);
        struct Slot : FrameCommands {
            Com<ID3D12DescriptorHeap> rtv,dsv,views;
            std::array<Readback,4> reads;
            Ticket ticket;
            Com<ID3D12Resource> snapshot;
        };
    auto owned=std::make_unique<std::array<Slot,3>>();
    const unsigned batches=live ? 1000000u : (animated?40u:2u);
    for(unsigned generation=0;generation<batches;++generation)
    {
        Config config=(animated || requested) ? first : (generation ? (large ? Config{{768,432},{1536,864}} : Config{{40,30},{73,55}}) : first);
        if(generation && !animated) {
            require(ring.reconfigure(config),"native GPU drained reconfigure");
            owned=std::make_unique<std::array<Slot,3>>();
        }
        auto& slots=*owned;
        for(unsigned index=0;index<3;++index)
        {
            auto& s=slots[index];
            const bool reused=animated && generation>0;
            if(!reused) {
            require(SUCCEEDED(s.create(device,config,raster.Get())),"native frame resource component");
            require(FAILED(s.targets.create(device,config)),"native no live target replacement");
            require(FAILED(s.recycle(raster.Get())),"native cannot recycle recording frame");
            D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=2;
            require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s.rtv))),"native RTV heap");
            hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; hd.NumDescriptors=1;
            require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s.dsv))),"native DSV heap");
            hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors=2; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&s.views))),"native view heap");
            } else {
                require(completed()>=static_cast<UINT64>(generation)*3,"native reuse only after retirement");
                require(SUCCEEDED(s.recycle(raster.Get())),"native component recycled targets/list");
            }
            auto rt=s.rtv->GetCPUDescriptorHandleForHeapStart(); auto motion=rt;
            motion.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            device->CreateRenderTargetView(s.targets.color.Get(),nullptr,rt);
            device->CreateRenderTargetView(s.targets.motion.Get(),nullptr,motion);
            D3D12_DEPTH_STENCIL_VIEW_DESC dd={}; dd.Format=DXGI_FORMAT_D32_FLOAT; dd.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
            auto depth=s.dsv->GetCPUDescriptorHandleForHeapStart(); device->CreateDepthStencilView(s.targets.depth.Get(),&dd,depth);
            auto srv=s.views->GetCPUDescriptorHandleForHeapStart(); auto uav=srv;
            const UINT stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV); uav.ptr+=stride;
            D3D12_SHADER_RESOURCE_VIEW_DESC sd={}; sd.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
            sd.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(s.targets.color.Get(),&sd,srv);
            D3D12_UNORDERED_ACCESS_VIEW_DESC ud={}; ud.Format=DXGI_FORMAT_R16G16B16A16_FLOAT; ud.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
            device->CreateUnorderedAccessView(s.targets.resolved.Get(),nullptr,&ud,uav);
            const Id number=static_cast<Id>(generation)*3+index+1;
            const unsigned step=live ? (generation*3+index)%120 : generation*3+index;
            const bool reset=animated ? (step==0 || step==60) : index==0;
            const float jx=animated?sampleJitter(step%32+1,2):0, jy=animated?sampleJitter(step%32+1,3):0;
            Frame frame{number,reset ? 0 : number-1,reset ? (generation ? (animated?Reset::CameraCut:Reset::Resize) : Reset::FirstFrame) : Reset::None};
            frame.jitterX=jx; frame.jitterY=jy; frame.preExposure=2;
            require(ring.begin(index,frame,s.ticket),"native GPU reservation");
            auto* list=s.list.Get();
            if(temporal && index==0 && (!animated || generation==0)) temporal->begin(list,config,timeline,signal+1);
            list->SetPipelineState(raster.Get());
            D3D12_VIEWPORT vp={0,0,static_cast<float>(config.render.width),static_cast<float>(config.render.height),0,1};
            D3D12_RECT scissor={0,0,static_cast<LONG>(config.render.width),static_cast<LONG>(config.render.height)};
            list->RSSetViewports(1,&vp); list->RSSetScissorRects(1,&scissor);
            list->OMSetRenderTargets(2,&rt,TRUE,&depth);
            const float black[4]={0,0,0,1},zero[4]={};
            list->ClearRenderTargetView(rt,black,0,nullptr); list->ClearRenderTargetView(motion,zero,0,nullptr);
            list->ClearDepthStencilView(depth,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
            list->SetGraphicsRootSignature(root.Get()); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            const float x=animated?animationX(step):static_cast<float>(index)*.125f;
            float constants[12]={x,x-.125f,.25f,-.25f,static_cast<float>(config.render.width),static_cast<float>(config.render.height),reset?1.f:0.f,.25f,1,.25f,.125f,2};
            // Static public DLSS smoke uses zero jitter. Animated pairs use
            // the same Halton displacement; motion excludes this displacement.
            if(large) constants[2]=constants[3]=0;
            if(animated) { constants[1]=reset?x:animationX(step-1); constants[2]=jx; constants[3]=jy; }
            list->SetGraphicsRoot32BitConstants(0,12,constants,0); list->DrawInstanced(3,1,0,0);
            // Draw the far triangle LAST. Depth rejection must preserve near color/motion.
            constants[7]=.75f; constants[8]=0; constants[9]=0; constants[10]=1;
            list->SetGraphicsRoot32BitConstants(0,12,constants,0); list->DrawInstanced(3,1,0,0);
            transition(list,s.targets.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transition(list,s.targets.motion.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transition(list,s.targets.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            require(ring.finishPass(s.ticket,Pass::Scene),"native GPU scene boundary");
            if(temporal) temporal->evaluate(list,s.targets,signal+1,reset,jx,jy);
            else {
            list->SetPipelineState(resolve.Get()); list->SetComputeRootSignature(root.Get());
            ID3D12DescriptorHeap* heaps[]={s.views.Get()}; list->SetDescriptorHeaps(1,heaps);
            auto gpu=s.views->GetGPUDescriptorHandleForHeapStart(); list->SetComputeRootDescriptorTable(1,gpu); gpu.ptr+=stride;
            list->SetComputeRootDescriptorTable(2,gpu);
            list->Dispatch((config.output.width+7)/8,(config.output.height+7)/8,1);
            }
            transition(list,s.targets.resolved.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            require(ring.finishPass(s.ticket,Pass::Resolve),"native GPU resolve boundary");
            transition(list,s.targets.resolved.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(list,s.targets.finalColor.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);
            list->CopyResource(s.targets.finalColor.Get(),s.targets.resolved.Get());
            transition(list,s.targets.finalColor.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
            require(ring.finishPass(s.ticket,Pass::Compose),"native GPU compose boundary");
            if(capture) {
                // Playback owns immutable copies, never a reusable scene slot.
                s.snapshot.Reset(); auto snapshotDesc=s.targets.finalColor->GetDesc();
                snapshotDesc.Flags=D3D12_RESOURCE_FLAG_NONE;
                D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
                require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&snapshotDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&s.snapshot))),"native playback snapshot");
                list->CopyResource(s.snapshot.Get(),s.targets.finalColor.Get());
                transition(list,s.snapshot.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
            }
            ID3D12Resource* sources[]={s.targets.color.Get(),s.targets.depth.Get(),s.targets.motion.Get(),s.targets.finalColor.Get()};
            for(unsigned i=0;i<4;++i) {
                if(i<3) transition(list,sources[i],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
                if(!reused) s.reads[i].create(device,sources[i]);
                s.reads[i].copy(list,sources[i]);
            }
            require(SUCCEEDED(list->Close()),"native list close");
            require(ring.seal(s.ticket,++signal),"native GPU seal includes readbacks");
            // Deliberately block the entire generation before executing any work.
            if(index==0) require(SUCCEEDED(queue->Wait(gate.Get(),generation+1)),"native delayed producer gate");
            require(SUCCEEDED(s.submit(timeline,signal)),"native component submission");
            require(FAILED(s.submit(timeline,signal)),"native duplicate frame submission rejected");
            require(timeline.submit(list,signal)==E_INVALIDARG && timeline.finishConsumers(signal+1)==E_INVALIDARG,
                "native duplicate producer and future retirement rejected");
            if(!live) require(SUCCEEDED(timeline.finishConsumers(signal)),"native offscreen final consumer");
        }
        Ticket refused;
        require(!ring.begin(0,{100,0,Reset::CameraCut},refused) && !ring.reconfigure(config),"native actual inflight cannot overwrite");
        require(completed()<signal,"native gate really delays completion");
        if(temporal) temporal->pending();
        require(slots[0].recycle(raster.Get())==DXGI_ERROR_WAS_STILL_DRAWING,"native busy slot cannot reset allocator");
        require(timeline.waitReady(signal,0)==HRESULT_FROM_WIN32(WAIT_TIMEOUT),"native ready polling times out safely");
        if(generation==0) require(timeline.waitReady(signal,1)==HRESULT_FROM_WIN32(WAIT_TIMEOUT),"native event timeout retains ownership");
        require(SUCCEEDED(gate->Signal(generation+1)),"native release producer gate");
        require(SUCCEEDED(timeline.waitReady(signal)),"native bounded producer completion");
        if(!live) {
            require(SUCCEEDED(timeline.waitRetired(signal)),"native bounded retirement");
            require(ring.retire(92,completed()),"native retire real fence");
        } else require(slots[0].recycle(raster.Get())==DXGI_ERROR_WAS_STILL_DRAWING,"native producer ready cannot recycle before presentation");
        struct Half4 { unsigned short r,g,b,a; };
        struct Float2 { float x,y; };
        for(unsigned index=0;index<3;++index) {
            auto& s=slots[index]; unsigned x=config.render.width/2,y=config.render.height/2;
            s.reads[3].finiteHdr();
            const auto c=s.reads[0].pixel<Half4>(x,y), out=s.reads[3].pixel<Half4>(config.output.width/2,config.output.height/2);
            require(c.r==0x4000 && c.g==0x3800 && c.b==0x3400 && c.a==0x3c00,"native HDR color and depth occlusion");
            if(!temporal) require(std::memcmp(&c,&out,sizeof(c))==0,"native resolve/composition preserved HDR");
            else {
                // A constant interior must remain HDR and non-black. DLSS is
                // not bit-exact; alpha is not part of this feature contract.
                require(out.r>0x3c00 && out.r<0x4200 && out.g>0x3400 && out.g<0x3c00
                    && out.b>0x3000 && out.b<0x3800,"native DLSS HDR interior");
            }
            require(std::abs(s.reads[1].pixel<float>(x,y)-.25f)<1e-6f,"native near depth");
            auto mv=s.reads[2].pixel<Float2>(x,y);
            const unsigned step=live ? (generation*3+index)%120 : generation*3+index;
            const float expected=animated ? ((step==0 || step==60)?0:(animationX(step-1)-animationX(step))*static_cast<float>(config.render.width)*.5f)
                : (index ? -.0625f*static_cast<float>(config.render.width) : 0);
            require(std::abs(mv.x-expected)<1e-5f && std::abs(mv.y)<1e-6f,"native motion excludes jitter and resets");
            const auto bg=s.reads[0].pixel<Half4>(0,0);
            require(bg.r==0 && bg.g==0 && bg.b==0 && bg.a==0x3c00,"native background color");
            require(s.reads[1].pixel<float>(0,0)==1,"native background depth");
            auto bgMotion=s.reads[2].pixel<Float2>(0,0);
            require(bgMotion.x==0 && bgMotion.y==0,"native background motion");
            if(capture) capture(s.snapshot.Get(),config);
            if(live && (!stop || !stop())) live(s.targets.finalColor.Get(),s.targets.color.Get(),config);
        }
        if(live) {
            // The live callback is part of the reserved frame's consumer chain.
            // It submits presentation on this same queue and waits before return.
            // Producer completion alone must never free the frame ring.
            Ticket refusedAfterReady;
            require(!ring.begin(0,{10000000,0,Reset::CameraCut},refusedAfterReady),"live ready is not retired");
            if(temporal) temporal->pending();
            require(SUCCEEDED(timeline.finishConsumers(signal)) && SUCCEEDED(timeline.waitRetired(signal)),"live last-consumer retirement");
            require(ring.retire(92,completed()),"live retire after all presentations");
        }
        const bool finish=generation+1==batches || (stop && stop());
        if(temporal && (!animated || finish)) temporal->drained();
        if(finish) break;
    }
    require(!timeline.poisoned(),"native component remained healthy");
    require(SUCCEEDED(timeline.stopAndDrain()) && SUCCEEDED(timeline.stoppedAndDrained()),"native epoch terminal drain");
    require(timeline.finishConsumers(signal)==E_UNEXPECTED,"stopped epoch stays closed");
    if(!ownedTimeline) {
        timeline.poison(); Id rejected=0;
        require(FAILED(timeline.retired(rejected)) && FAILED(timeline.finishConsumers(signal)),"native poison is terminal");
    }
    std::cout<<(live?"[PASS] Live scene epoch drained: HDR/depth/motion and reused slots validated":(animated?"[PASS] Native animation: 120 frames, Halton jitter, analytic motion, camera-cut reset, finite HDR and retirement"
        :"[PASS] Native D3D12 scene: six frames, HDR/depth/motion, native resolve, readback, delayed retirement and resize"))<<std::endl;
}
}
