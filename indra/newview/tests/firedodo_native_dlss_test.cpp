// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Opt-in hardware smoke test. Only public SuperSampling; no Feature 18,
// D3D11 device, OpenGL context, shared texture or viewer dependency.
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#pragma comment(lib,"user32.lib")
#include "../firedodo_native_session.h"
#include "../firedodo_native_dlss_scene_resolve.h"
#include "../firedodo_native_present_consumer.h"
#include "../firedodo_native_resolved_scene_queue.h"
static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_scene_test.h"
#include "firedodo_native_preview.h"
using namespace firedodo_native_test;
static unsigned faultEvaluations=0;
static DlssDispatch linkedDispatch()
{
    return {
        NVSDK_NGX_D3D12_Init_with_ProjectID,
        NVSDK_NGX_D3D12_GetCapabilityParameters,
        NVSDK_NGX_D3D12_CreateFeature,
        NVSDK_NGX_D3D12_EvaluateFeature,
        NVSDK_NGX_D3D12_ReleaseFeature,
        NVSDK_NGX_D3D12_DestroyParameters,
        NVSDK_NGX_D3D12_Shutdown1
    };
}
static NVSDK_NGX_Result NVSDK_CONV failAfterRecording(ID3D12GraphicsCommandList* list,
    const NVSDK_NGX_Handle* handle,const NVSDK_NGX_Parameter* parameters,PFN_NVSDK_NGX_ProgressCallback callback)
{
    const auto result=NVSDK_NGX_D3D12_EvaluateFeature(list,handle,parameters,callback);
    require(NVSDK_NGX_SUCCEED(result),"real NGX recording succeeds before synthetic failure");
    return ++faultEvaluations==6?NVSDK_NGX_Result_FAIL_PlatformError:result;
}
struct TestDlss final:TemporalResolver
{
    NgxOwnership ownership;
    NgxLease lease;
    Session session;
    firedodo_native::Dlss& backend;
    bool first=true;
    bool fault=false;
    explicit TestDlss(bool inject=false):session(linkedDispatch(),inject?failAfterRecording:nullptr),backend(session.dlss()),fault(inject) {}
    void check(HRESULT hr,const char* message)
    {
        if(FAILED(hr)) std::cerr<<"HRESULT 0x"<<std::hex<<hr<<", NGX 0x"<<backend.lastNgxResult()<<std::dec<<std::endl;
        require(SUCCEEDED(hr),message);
    }
    bool hasFeature() const { return backend.hasFeature(); }
    void init(ID3D12Device* device,ID3D12CommandQueue* queue)
    {
        require(backend.close()==E_UNEXPECTED,"uninitialized DLSS close rejected");
        require(backend.init(nullptr,"project","version",L"data",L"runtime")==E_INVALIDARG,"invalid DLSS init rejected");
        wchar_t runtime[32768],data[32768];
        DWORD n=GetFullPathNameW(L"third_party\\NVIDIA-DLSS\\v310.9.1",32768,runtime,nullptr);
        require(n>0 && n<32768,"DLSS runtime absolute path");
        n=GetFullPathNameW(L"build-vc170-64",32768,data,nullptr);
        require(n>0 && n<32768,"NGX data absolute path");
        require(ownership.acquire(NgxOwner::NativeD3D12,lease)==NgxOwnershipResult::Granted,
            "test obtains exclusive native NGX lease");
        require(session.close()==E_UNEXPECTED,"unopened session close rejected");
        require(session.open(device,nullptr,ownership,lease,"project","version",data,runtime)==E_INVALIDARG,"session rejects missing queue");
        check(session.open(device,queue,ownership,lease,"24480451-f00d-421a-ab97-8e6f1f42d2a0","7.2.5",data,runtime),"public D3D12 session init");
        require(session.device()==device && session.queue()==queue,"session retains device and queue");
        require(session.open(device,queue,ownership,lease,"project","version",data,runtime)==E_UNEXPECTED,"duplicate session open rejected");
        require(backend.init(device,"project","version",data,runtime)==E_UNEXPECTED,"duplicate DLSS init rejected");
    }
    void begin(ID3D12GraphicsCommandList* list,Config config,Submission& timeline,Id reservation) override
    {
        require(backend.begin(nullptr,config,timeline,reservation)==E_INVALIDARG,"null DLSS list rejected");
        require(backend.begin(list,Config{},timeline,reservation)==E_INVALIDARG,"invalid DLSS extent rejected");
        require(backend.begin(list,config,timeline,0)==E_INVALIDARG,"zero DLSS reservation rejected");
        check(backend.begin(list,config,timeline,reservation),"create public D3D12 DLSS");
        require(backend.close()==DXGI_ERROR_WAS_STILL_DRAWING,"live DLSS shutdown rejected");
        require(backend.releaseRetired()==DXGI_ERROR_WAS_STILL_DRAWING,"unsubmitted DLSS history cannot release");
        first=true;
    }
    void evaluate(ID3D12GraphicsCommandList* list,Targets& targets,Id reservation,bool reset,float jx,float jy) override
    {
        if(first) {
            require(backend.evaluate(list,targets,reservation,false,jx,jy,2.f,16.6667f)==E_INVALIDARG,"first DLSS frame requires reset");
            first=false;
        }
        require(backend.evaluate(list,targets,reservation,reset,jx,jy,0.f,16.6667f)==E_INVALIDARG,"invalid DLSS exposure rejected");
        Targets missing;
        require(backend.evaluate(list,missing,reservation,reset,jx,jy,2.f,16.6667f)==E_INVALIDARG,"missing DLSS textures rejected");
        require(backend.evaluate(list,targets,reservation,reset,NAN,jy,2.f,16.6667f)==E_INVALIDARG,"nonfinite DLSS jitter rejected");
        const HRESULT hr=backend.evaluate(list,targets,reservation,reset,jx,jy,2.f,16.6667f);
        if(fault && faultEvaluations==6) {
            require(hr==E_FAIL && backend.failed(),"recording failure is terminal for new work");
            require(backend.firstNgxFailure()==NVSDK_NGX_Result_FAIL_PlatformError,"first NGX failure captured");
            require(backend.evaluate(list,targets,reservation+1,true,jx,jy,2.f,16.6667f)==E_UNEXPECTED,"failed DLSS rejects further recording");
            require(backend.close()==DXGI_ERROR_WAS_STILL_DRAWING,"failed DLSS cannot shutdown before drain");
            return; // Only this controlled test submits a known-valid recording.
        }
        check(hr,"evaluate public D3D12 DLSS");
        require(backend.evaluate(list,targets,reservation,reset,jx,jy,2.f,16.6667f)==E_INVALIDARG,"duplicate DLSS reservation rejected");
    }
    void pending() override
    {
        require(backend.releaseRetired()==DXGI_ERROR_WAS_STILL_DRAWING,"DLSS release requires final consumer retirement");
    }
    void drained() override { check(backend.releaseRetired(),"release retired DLSS history"); }
    Submission* epoch()
    {
        Submission* result=nullptr;
        check(session.beginEpoch(result),"begin owned native epoch");
        Submission* rejected=nullptr;
        require(FAILED(session.beginEpoch(rejected)) && !rejected,"running epoch cannot be replaced");
        return result;
    }
    void close()
    {
        check(session.close(),"shutdown public D3D12 session");
        require(!session.device() && !session.queue() && !backend.initialized(),"session releases owners only after NGX shutdown");
        require(ownership.release(lease,true,true)==NgxOwnershipResult::Granted,
            "caller releases native lease after successful session close");
        lease={};
        check(session.close(),"idempotent session close");
        Submission* rejected=nullptr;
        require(session.beginEpoch(rejected)==E_UNEXPECTED && !rejected,"closed session rejects new epoch");
    }
};
struct TestSceneDlss final:TemporalResolver
{
    NgxOwnership ownership;
    NgxLease lease;
    Session session;
    std::unique_ptr<DlssSceneResolver> resolver;
    Config config{};
    Id frame=0;
    TestSceneDlss():session(linkedDispatch()) {}
    void check(HRESULT hr,const char* message)
    {
        if(FAILED(hr)) std::cerr<<"HRESULT 0x"<<std::hex<<hr<<", NGX 0x"<<
            session.dlss().lastNgxResult()<<std::dec<<std::endl;
        require(SUCCEEDED(hr),message);
    }
    void init(ID3D12Device* device,ID3D12CommandQueue* queue)
    {
        wchar_t runtime[32768],data[32768];
        DWORD n=GetFullPathNameW(L"third_party\\NVIDIA-DLSS\\v310.9.1",32768,runtime,nullptr);
        require(n>0 && n<32768,"resolver DLSS runtime absolute path");
        n=GetFullPathNameW(L"build-vc170-64",32768,data,nullptr);
        require(n>0 && n<32768,"resolver NGX data absolute path");
        require(ownership.acquire(NgxOwner::NativeD3D12,lease)==NgxOwnershipResult::Granted,
            "resolver obtains exclusive native NGX lease");
        check(session.open(device,queue,ownership,lease,"24480451-f00d-421a-ab97-8e6f1f42d2a0",
            "7.2.5",data,runtime),"resolver public D3D12 session init");
    }
    Submission* epoch()
    {
        Submission* result=nullptr;
        check(session.beginEpoch(result),"resolver begin owned native epoch");
        return result;
    }
    void begin(ID3D12GraphicsCommandList*,Config requested,Submission& timeline,Id) override
    {
        require(!resolver,"resolver creates exactly once per history epoch");
        const int automatic=Dlss::featureFlags(true);
        const int fixed=Dlss::featureFlags(false);
        require((automatic&NVSDK_NGX_DLSS_Feature_Flags_AutoExposure)!=0 &&
            (fixed&NVSDK_NGX_DLSS_Feature_Flags_AutoExposure)==0 &&
            (automatic&~NVSDK_NGX_DLSS_Feature_Flags_AutoExposure)==fixed,
            "fixed exposure changes only the NGX auto-exposure creation flag");
        resolver=std::make_unique<DlssSceneResolver>();
        DlssSceneResolver invalid;
        require(invalid.create(session.dlss(),timeline,Config{},16.6667f)==E_INVALIDARG,
            "scene resolver rejects invalid configuration");
        require(invalid.create(session.dlss(),timeline,requested,16.6667f,DlssQuality::DLAA)==E_INVALIDARG &&
            invalid.create(session.dlss(),timeline,requested,16.6667f,
                static_cast<DlssQuality>(99))==E_INVALIDARG,
            "scene resolver rejects scaled DLAA and unknown quality modes");
        check(resolver->create(session.dlss(),timeline,requested,16.6667f,DlssQuality::Performance),
            "create public D3D12 scene resolver");
        require(resolver->autoExposure(),"generic scene resolver retains NGX auto exposure");
        config=requested; frame=0;
    }
    void evaluate(ID3D12GraphicsCommandList* list,Targets& targets,Id reservation,
        bool reset,float jitterX,float jitterY) override
    {
        const Id current=++frame;
        Frame metadata{current,reset?0:current-1,
            reset?(current==1?Reset::FirstFrame:Reset::CameraCut):Reset::None};
        metadata.jitterX=jitterX; metadata.jitterY=jitterY; metadata.preExposure=2.f;
        check(resolver->record(list,targets,config,metadata,reservation),
            "record DLSS through native scene resolver");
        require(resolver->began() && !resolver->failed() &&
            session.dlss().quality()==DlssQuality::Performance,
            "native scene resolver owns one healthy DLSS history");
    }
    void pending() override
    {
        require(session.dlss().releaseRetired()==DXGI_ERROR_WAS_STILL_DRAWING,
            "scene resolver history waits for final consumer retirement");
    }
    void drained() override
    {
        check(session.dlss().releaseRetired(),"release retired scene resolver history");
        resolver.reset();
        config={}; frame=0;
    }
    void close()
    {
        check(session.close(),"close native scene resolver session");
        require(ownership.release(lease,true,true)==NgxOwnershipResult::Granted,
            "resolver caller releases native lease after close");
        lease={};
    }
};
static void createSceneSnapshot(ID3D12Device* device,ID3D12CommandQueue* queue,
    Extent extent,CloudOutputSnapshot& snapshot)
{
    std::array<Com<ID3D12Resource>,4> sources;
    Com<ID3D12DescriptorHeap> rtv;
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    Com<ID3D12Fence> fence;
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc={};
    heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heapDesc.NumDescriptors=4;
    require(SUCCEEDED(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv))),
        "queue fixture RTV heap");
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc={};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width=extent.width; desc.Height=extent.height;
    desc.DepthOrArraySize=1; desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
    desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    const UINT stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    for(unsigned n=0;n<sources.size();++n) {
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&sources[n]))),
            "queue fixture HDR source");
        auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=std::size_t(n)*stride;
        device->CreateRenderTargetView(sources[n].Get(),nullptr,handle);
    }
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),
            nullptr,IID_PPV_ARGS(&list))) &&
        SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),
        "queue fixture command owners");
    for(unsigned n=0;n<sources.size();++n) {
        auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=std::size_t(n)*stride;
        const float color[4]={n==3?.75f:0.f,n==3?.25f:0.f,n==3?.125f:0.f,1.f};
        list->ClearRenderTargetView(handle,color,0,nullptr);
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={sources[n].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&barrier);
    }
    ID3D12Resource* raw[]={sources[0].Get(),sources[1].Get(),sources[2].Get(),sources[3].Get()};
    require(SUCCEEDED(snapshot.create(device,raw,4)) && SUCCEEDED(snapshot.record(list.Get(),raw,4)) &&
        SUCCEEDED(list->Close()),"record immutable HDR scene snapshot fixture");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    require(SUCCEEDED(queue->Signal(fence.Get(),1)),"submit scene snapshot fixture");
    const ULONGLONG start=GetTickCount64();
    while(fence->GetCompletedValue()<1 && GetTickCount64()-start<30000) Sleep(1);
    require(fence->GetCompletedValue()>=1,"retire scene snapshot fixture");
}
static void submissionBackedSceneDlss(ID3D12Device* device,ID3D12CommandQueue* commandQueue,
    TestDlss& owner)
{
    const Config config{{640,360},{1280,720}};
    CloudOutputSnapshot snapshot;
    createSceneSnapshot(device,commandQueue,config.render,snapshot);
    Submission* timeline=owner.epoch();
    {
        struct QueueDlssResolver final : SceneResolver
        {
            DlssSceneResolver inner;
            HRESULT record(ID3D12GraphicsCommandList* list,Targets& targets,Config config,
                Frame frame,Id reservation) override
            {
                const HRESULT hr=inner.record(list,targets,config,frame,reservation);
                if(FAILED(hr)) {
                    const auto color=targets.color->GetDesc(),depth=targets.depth->GetDesc();
                    const auto motion=targets.motion->GetDesc(),resolved=targets.resolved->GetDesc();
                    std::cerr<<"Resolver resources: color="<<color.Width<<'x'<<color.Height<<"/"<<color.Format
                        <<" depth="<<depth.Width<<'x'<<depth.Height<<"/"<<depth.Format
                        <<" motion="<<motion.Width<<'x'<<motion.Height<<"/"<<motion.Format
                        <<" resolved="<<resolved.Width<<'x'<<resolved.Height<<"/"<<resolved.Format
                        <<" reset="<<static_cast<int>(frame.reset)<<std::endl;
                }
                return hr;
            }
        } resolver;
        require(SUCCEEDED(resolver.inner.create(owner.backend,*timeline,config,16.6667f,
            DlssQuality::Performance)),"queue create public D3D12 DLSS resolver");
        ResolvedSceneQueue queue;
        require(SUCCEEDED(queue.create(device,*timeline,resolver,config,3)),
            "queue create Submission-backed DLSS scene owner");
        std::array<ResolvedSceneSubmission,3> frames;
        std::array<SdrPresentConsumer,3> presentations;
        Com<ID3D12Fence> presentationGate;
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,
                IID_PPV_ARGS(&presentationGate))) &&
            SUCCEEDED(commandQueue->Wait(presentationGate.Get(),1)),
            "hold three-frame DLSS presentation work on the real GPU queue");
        for(unsigned index=0;index<frames.size();++index) {
            Frame frame{index+1,index?index:0,index?Reset::None:Reset::FirstFrame};
            frame.jitterX=sampleJitter(index+1,2);
            frame.jitterY=sampleJitter(index+1,3);
            frame.preExposure=2.f;
            const HRESULT begun=queue.begin(snapshot,frame,frames[index]);
            if(FAILED(begun)) std::cerr<<"Queue DLSS begin frame "<<index+1<<
                " failed: HRESULT 0x"<<std::hex<<begun<<", NGX 0x"<<
                owner.backend.lastNgxResult()<<std::dec<<", last reservation "<<
                owner.backend.lastReservation()<<", requested "<<index+1<<std::endl;
            require(SUCCEEDED(begun) &&
                frames[index].reservation==index+1,
                "queue record scene through public D3D12 DLSS");
            ResolvedSceneRecording recording;
            ResolvedSceneConsumer presentationLease;
            require(SUCCEEDED(queue.recording(frames[index],recording)) &&
                SUCCEEDED(presentations[index].create(device,config.output)) &&
                SUCCEEDED(presentations[index].record(recording.finalColor)) &&
                SUCCEEDED(queue.submitForConsumers(frames[index],presentationLease)) &&
                SUCCEEDED(queue.appendConsumer(presentationLease,
                    presentations[index].commands())) &&
                SUCCEEDED(queue.finishConsumers(presentationLease)),
                "queue submit one public D3D12 DLSS frame with a later SDR presentation consumer");
        }
        ResolvedSceneSubmission full;
        require(queue.inFlight()==frames.size() &&
            queue.begin(snapshot,{4,3,Reset::None},full)==E_PENDING && !full.owner,
            "three unresolved presentation frames remain owned and apply backpressure");
        require(SUCCEEDED(presentationGate->Signal(1)),
            "release three-frame DLSS presentation work");
        for(auto frame:frames)
            require(SUCCEEDED(queue.wait(frame,30000)) && SUCCEEDED(queue.release(frame)),
                "queue retire and release DLSS scene and SDR presentation frame");
        require(!queue.inFlight() && !queue.poisoned() && resolver.inner.began() &&
            !resolver.inner.failed() &&
            owner.backend.quality()==DlssQuality::Performance,
            "queue completes one healthy public D3D12 DLSS history");
    }
    require(SUCCEEDED(owner.backend.releaseRetired()),
        "queue releases DLSS history only after final retirement");
    require(SUCCEEDED(timeline->stopAndDrain()) && SUCCEEDED(timeline->stoppedAndDrained()),
        "queue terminally drains its Submission epoch before replacement");
    std::cout<<"[PASS] Submission-backed special scene queue: three public D3D12 DLSS frames and three later SDR presentation consumers remain GPU-in-flight behind a real queue gate, apply bounded backpressure, then retire in order with no GL/D3D11"<<std::endl;
}
static void canceledEpoch(ID3D12Device* device,ID3D12CommandQueue* queue,bool ownerClose=false)
{
    TestDlss test; test.init(device,queue);
    Submission& timeline=*test.epoch();
    Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"cancel gate");
    Com<ID3D12CommandAllocator> submittedAllocator,canceledAllocator;
    Com<ID3D12GraphicsCommandList> submitted,canceled;
    auto make=[&](Com<ID3D12CommandAllocator>& a,Com<ID3D12GraphicsCommandList>& l) {
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a))),"cancel allocator");
        require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(&l))),"cancel list");
    };
    make(submittedAllocator,submitted); make(canceledAllocator,canceled);
    require(SUCCEEDED(submitted->Close()),"cancel prior list close");
    require(SUCCEEDED(queue->Wait(gate.Get(),1)),"cancel prior work held");
    require(SUCCEEDED(timeline.submit(submitted.Get(),1)),"cancel prior work submitted");
    Config config{{320,180},{640,360}};
    test.check(test.backend.begin(canceled.Get(),config,timeline,9),"cancel unsubmitted DLSS creation");
    require(test.backend.releaseStopped()==E_UNEXPECTED,"cancel needs stopped timeline");
    require(SUCCEEDED(canceled->Close()),"close discarded creation recording");
    canceled.Reset(); canceledAllocator.Reset(); // Never execute this recording.
    require(timeline.stopAndDrain(0)==HRESULT_FROM_WIN32(WAIT_TIMEOUT),"cancel waits for prior queue work");
    require(test.backend.releaseStopped()==DXGI_ERROR_WAS_STILL_DRAWING,"cancel cannot release while prior work pending");
    if(ownerClose) {
        require(test.session.close(0)==HRESULT_FROM_WIN32(WAIT_TIMEOUT),"session close timeout retains ownership");
        require(test.session.device()==device && test.session.queue()==queue && test.hasFeature(),"timed-out session retains all owners");
        Submission* rejected=nullptr;
        require(test.session.beginEpoch(rejected)==E_UNEXPECTED && !rejected,"closing session cannot start new work");
    }
    require(timeline.submit(submitted.Get(),2)==E_UNEXPECTED && timeline.finishConsumers(1)==E_UNEXPECTED,"stopped epoch rejects all new work");
    require(SUCCEEDED(gate->Signal(1)),"cancel unblock prior work");
    if(ownerClose) {
        test.close();
        std::cout<<"[PASS] Session close: timeout retention, refused restart, retry drains and releases canceled history"<<std::endl;
        return;
    }
    require(SUCCEEDED(timeline.stopAndDrain()),"cancel retry bounded drain");
    Id retired=0; require(SUCCEEDED(timeline.retired(retired)) && retired==0,"terminal drain does not advance frame retirement");
    require(test.backend.releaseRetired()==E_UNEXPECTED,"stopped drain uses distinct release path");
    test.check(test.backend.releaseStopped(),"release canceled history after queue drain");
    require(test.backend.begin(submitted.Get(),config,timeline,10)==E_UNEXPECTED,"stopped timeline cannot recreate history");
    test.close();
    std::cout<<"[PASS] Canceled unsubmitted NGX creation: discard, terminal stop, blocked drain, retry, explicit release"<<std::endl;
}
int main(int argc,char** argv)
{
    const bool animated=argc==2 && (std::strcmp(argv[1],"--animate")==0 || std::strcmp(argv[1],"--test-animation")==0);
    const bool resizing=argc==2 && (std::strcmp(argv[1],"--resize")==0 || std::strcmp(argv[1],"--test-resize")==0);
    const bool live=argc==2 && (std::strcmp(argv[1],"--live")==0 || std::strcmp(argv[1],"--test-live")==0);
    const bool queueOnly=argc==2 && std::strcmp(argv[1],"--test-queue")==0;
    const bool ownershipOnly=argc==2 && std::strcmp(argv[1],"--test-ownership")==0;
    const bool interactive=argc==2 && (std::strcmp(argv[1],"--preview")==0 || std::strcmp(argv[1],"--animate")==0 || std::strcmp(argv[1],"--resize")==0 || std::strcmp(argv[1],"--live")==0);
    require(argc==1 || (argc==2 && (animated || interactive || resizing || live || queueOnly || ownershipOnly)),"usage: native-dlss-test [--preview|--animate|--test-animation|--resize|--test-resize|--live|--test-live|--test-queue|--test-ownership]");
    require(Dlss::ngxQuality(DlssQuality::Performance)==NVSDK_NGX_PerfQuality_Value_MaxPerf &&
        Dlss::ngxQuality(DlssQuality::Balanced)==NVSDK_NGX_PerfQuality_Value_Balanced &&
        Dlss::ngxQuality(DlssQuality::Quality)==NVSDK_NGX_PerfQuality_Value_MaxQuality &&
        Dlss::ngxQuality(DlssQuality::UltraPerformance)==NVSDK_NGX_PerfQuality_Value_UltraPerformance &&
        Dlss::ngxQuality(DlssQuality::DLAA)==NVSDK_NGX_PerfQuality_Value_DLAA &&
        Dlss::ngxQuality(static_cast<DlssQuality>(99))<0,
        "native DLSS quality modes map exactly and reject unknown values");
    Com<ID3D12Debug> debug;
    if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
    else std::cout<<"[NOTE] D3D12 debug layer unavailable"<<std::endl;
    Com<IDXGIFactory6> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(desc.VendorId==0x10de && SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"NVIDIA D3D12 hardware required for opt-in test");
    Com<ID3D12InfoQueue> validationMessages;
    if(SUCCEEDED(device.As(&validationMessages))) {
        D3D12_MESSAGE_SEVERITY denied[]={D3D12_MESSAGE_SEVERITY_WARNING,
            D3D12_MESSAGE_SEVERITY_INFO,D3D12_MESSAGE_SEVERITY_MESSAGE};
        D3D12_INFO_QUEUE_FILTER filter={};
        filter.DenyList.NumSeverities=static_cast<UINT>(std::size(denied));
        filter.DenyList.pSeverityList=denied;
        require(SUCCEEDED(validationMessages->AddStorageFilterEntries(&filter)),
            "D3D12 validation stores only errors and corruption");
    }
    D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native queue");
    {
        NgxOwnership legacyOwnership;
        NgxLease legacyLease;
        require(legacyOwnership.acquire(NgxOwner::LegacyD3D11,legacyLease)==NgxOwnershipResult::Granted,
            "legacy session rejection fixture obtains lease");
        Session unauthorized;
        require(unauthorized.open(device.Get(),queue.Get(),legacyOwnership,legacyLease,
            "project","version",L"data",L"runtime")==E_ACCESSDENIED &&
            !unauthorized.device() && !unauthorized.queue(),
            "native session rejects a live D3D11 NGX lease before initialization");

        NgxOwnership invalidOwnership;
        NgxLease invalidLease;
        require(invalidOwnership.acquire(NgxOwner::NativeD3D12,invalidLease)==NgxOwnershipResult::Granted,
            "invalid session fixture obtains native lease");
        Session invalid;
        require(invalid.open(device.Get(),queue.Get(),invalidOwnership,invalidLease,
            nullptr,"version",L"data",L"runtime")==E_INVALIDARG,"session validates NGX initialization arguments");
        Submission* rejected=nullptr;
        require(invalid.beginEpoch(rejected)==E_UNEXPECTED && !rejected,"failed session initialization forbids frames");
        require(SUCCEEDED(invalid.close()) && !invalid.device() && !invalid.queue(),"session cleans partially opened ownership");
        require(invalidOwnership.release(invalidLease,true,true)==NgxOwnershipResult::Granted,
            "failed initialization caller releases native lease after cleanup");
    }
    if(ownershipOnly)
    {
        require(!validationMessages || validationMessages->GetNumStoredMessages()==0,
            "ownership-only D3D12 test has no debug errors/corruption");
        std::cout<<"[PASS] Native session ownership: live D3D11 lease rejected, native lease required and partial-open cleanup explicit"<<std::endl;
        return 0;
    }
    std::vector<CapturedFrame> reference,upscaled;
    TestDlss dlss; dlss.init(device.Get(),queue.Get());
    auto generate=[&](const Config* config) {
        require(!dlss.hasFeature(),"resize has no live DLSS history");
        reference.clear(); upscaled.clear();
        run(device.Get(),queue.Get(),nullptr,[&](ID3D12Resource* color,Config c){ reference.push_back({color,c}); },animated,config);
        run(device.Get(),queue.Get(),&dlss,[&](ID3D12Resource* color,Config c){ upscaled.push_back({color,c}); },animated,config,{},{},dlss.epoch());
        for(const auto& frame:upscaled) {
            auto desc=frame.color->GetDesc();
            require(desc.Width==frame.config.output.width && desc.Height==frame.config.output.height,"DLSS output physical extent matches contract");
        }
    };
    std::function<void(unsigned,unsigned)> rebuild;
    if(resizing) rebuild=[&](unsigned width,unsigned height) {
        // Bounded allocation envelope for a six-frame diagnostic recording,
        // not yet a production dynamic-resolution policy.
        width=std::clamp(width,320u,1920u); height=std::clamp(height,180u,1080u);
        Config config{{width/2,height/2},{width,height}};
        std::cout<<"[RESIZE] scene "<<config.render.width<<"x"<<config.render.height<<" -> "<<width<<"x"<<height<<", new DLSS history"<<std::endl;
        generate(&config);
    };
    if(live) {
        unsigned epochs=0,frames=0;
        LiveRunner runner=[&](LiveDraw draw,std::function<Config()> currentConfig) {
            for(;;) {
                const Config config=currentConfig();
                if(!config.output.width || !config.output.height) break;
                bool stop=false; ++epochs;
                run(device.Get(),queue.Get(),&dlss,{},true,&config,
                    [&](ID3D12Resource* color,ID3D12Resource* input,Config c) {
                        if(!draw(color,input,c)) stop=true; else ++frames;
                    },[&](){return stop;},dlss.epoch());
                require(!dlss.hasFeature(),"live epoch releases DLSS only after drain");
            }
        };
        preview(factory.Get(),device.Get(),queue.Get(),reference,upscaled,interactive,false,{},runner);
        if(!interactive) require(frames>=240 && epochs>=15,"live renders and rebuilds across six resizes and eight explicit restarts");
        std::cout<<"[PASS] Live native scene/DLSS: "<<frames<<" presentations, "<<epochs<<" resource/history epochs; no recorded playback"<<std::endl;
    } else {
        if(resizing) rebuild(1280,720); else generate(nullptr);
        preview(factory.Get(),device.Get(),queue.Get(),reference,upscaled,interactive,animated,rebuild);
    }
    if(!interactive) {
        submissionBackedSceneDlss(device.Get(),queue.Get(),dlss);
        dlss.close();
        if(!queueOnly) {
            canceledEpoch(device.Get(),queue.Get());
            canceledEpoch(device.Get(),queue.Get(),true);
            faultEvaluations=0;
            TestDlss faulty(true); faulty.init(device.Get(),queue.Get());
            run(device.Get(),queue.Get(),&faulty,{},false,nullptr,{},{},faulty.epoch());
            require(faultEvaluations==6 && !faulty.hasFeature(),"failed recording released only after retirement");
            faulty.close();
            require(faulty.backend.firstNgxFailure()==NVSDK_NGX_Result_FAIL_PlatformError,"cleanup preserves original NGX failure");
            require(faulty.backend.init(device.Get(),"project","version",L"data",L"runtime")==E_UNEXPECTED,"failed adapter cannot silently restart");
            std::cout<<"[PASS] Injected NGX recording failure: reject new work, retain until final retirement, release and shutdown, preserve cause"<<std::endl;
        }
    } else dlss.close();
    if(validationMessages) {
        bool clean=true;
        for(UINT64 i=0;i<validationMessages->GetNumStoredMessages();++i) {
            SIZE_T size=0; validationMessages->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
            auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
            if(SUCCEEDED(validationMessages->GetMessage(i,message,&size)) &&
               message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) {
                std::cerr<<message->pDescription<<std::endl; clean=false;
            }
        }
        require(clean,"D3D12 debug layer has no errors/corruption");
        std::cout<<"[PASS] D3D12 debug layer: no errors/corruption"<<std::endl;
    }
    std::cout<<"[PASS] Public D3D12 DLSS: no GL/D3D11 or fallback"<<std::endl;
    std::cout<<"[PASS] Native swapchain presentation; run with --preview for manual Space A/B, arrows, Escape"<<std::endl;
}
