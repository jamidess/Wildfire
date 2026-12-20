// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_LOCAL_SOURCE_FIXTURE
#error The script supplies the entrypoint-renamed original local-source fixture.
#endif
#include FIREDODO_NATIVE_LOCAL_SOURCE_FIXTURE
#include "../firedodo_native_probe_pbr_transport.h"

// The original filter/bank/local fixtures expose native helpers, but no shared
// GPU context. Helpers included below use this hardware-only fixture context.
namespace probe_filter_test
{
struct GPU
{
    Com<ID3D12Device> device;
    Com<ID3D12CommandQueue> queue;
    Com<ID3D12InfoQueue> messages;
    GPU()
    {
        Com<ID3D12Debug> debug;
        check(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"transport hardware debug layer");
        debug->EnableDebugLayer();
        Com<IDXGIFactory6> factory;
        check(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"transport hardware factory");
        for(UINT index=0;;++index)
        {
            Com<IDXGIAdapter1> adapter;
            const HRESULT result=factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                IID_PPV_ARGS(&adapter));
            if(result==DXGI_ERROR_NOT_FOUND)break;
            check(SUCCEEDED(result),"enumerate actual transport hardware adapter");
            DXGI_ADAPTER_DESC1 description{};
            check(SUCCEEDED(adapter->GetDesc1(&description)),"transport adapter identity");
            if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
                SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))
            {
                std::wcout<<description.Description<<std::endl;
                break;
            }
        }
        check(device!=nullptr,"transport requires actual hardware; no software fallback");
        check(SUCCEEDED(device.As(&messages)) &&
            SUCCEEDED(messages->SetMessageCountLimit(1000000)),"complete transport debug queue");
        D3D12_COMMAND_QUEUE_DESC description{};
        check(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),
            "transport actual DIRECT queue");
    }
};
}

#include "firedodo_native_probe_source_transport_composition.h"
#include "firedodo_native_probe_source_transport_chain.h"

namespace transport_entry_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
static unsigned checks=0;
static void need(bool condition,const char* message){++checks;::require(condition,message);}

static void cpu()
{
    local_source_test::cpu();
    ProbePbrCapturedFace uncaptured;
    NativeProbeSourceResolution unresolved;
    std::shared_ptr<const ProbePbrSourcePacket> packet=std::make_shared<ProbePbrSourcePacket>();
    std::string diagnostic;
    need(!makeProbePbrSourcePacket(uncaptured,unresolved,packet,&diagnostic) && !packet && !diagnostic.empty(),
        "unresolved CPU metadata rejects and clears a previously held packet");
    NativeProbePublicationRegistry registry;
    need(registry.reset(nullptr,nullptr,1,2,3,&diagnostic)!=NativeProbeRegistryCheck::Ready &&
        !registry.ready() && registry.size()==0,
        "missing device/queue cannot establish a native registry");
    unresolved.generation=9;unresolved.sources.push_back({1,2,3,4,17});
    unresolved.elements.push_back({});
    need(registry.resolve(uncaptured,{}, {},1,{},unresolved,&diagnostic)!=NativeProbeRegistryCheck::Ready &&
        unresolved.generation==0 && unresolved.sources.empty() && unresolved.elements.empty() &&
        !unresolved.ready(),"failed unresolved CPU lookup clears all prior resolution metadata");
    auto asset=firedodo_native_test::meshFixture();
    Frame frame;frame.number=9201;frame.reset=Reset::FirstFrame;
    const auto opaque=asset.capture(frame.number);
    auto draw=asset.source();draw.material.minimumAlpha=.5f;
    PbrMeshSnapshot mask;
    need(mask.capture({frame.number,1,9210,1},&draw,1,nullptr,PbrMeshMode::AlphaMask)==GrassCheck::Ready,
        "transport CPU owns an actual alpha-mask snapshot");
    auto view=firedodo_native_test::meshView();view.width=view.height=64;
    const std::vector<ProbePbrGeometryBatch> valid{
        {PbrMeshMode::Opaque,true,opaque,view},{PbrMeshMode::AlphaMask,true,mask,view}};
    const auto validate=[&](const std::vector<ProbePbrGeometryBatch>& batches) {
        return ProbePbrGeometryFrame::validateBatches(batches,frame,{64,64});
    };
    need(FAILED(validate({})),"an omitted material-family vector cannot create a source");
    need(SUCCEEDED(validate({valid.front()})),"one independently owned family remains admitted");
    need(SUCCEEDED(validate(valid)),"two actual material families admit before any device exists");
    auto wrong=valid;std::swap(wrong[0],wrong[1]);
    need(FAILED(validate(wrong)),"mask cannot move before opaque");
    wrong=valid;wrong[1].observed=false;
    need(FAILED(validate(wrong)),"missing material invocation cannot become empty");
    wrong=valid;wrong[1].mode=PbrMeshMode::Opaque;
    need(FAILED(validate(wrong)),"duplicate material family rejects");
    wrong=valid;wrong[1].geometry=opaque;
    need(FAILED(validate(wrong)),"alpha-mask label cannot relabel an opaque snapshot");
    wrong=valid;wrong[1].view.width=32;
    need(FAILED(validate(wrong)),"second family must retain exact source extent");
    wrong=valid;wrong[1].view.clear[0]=.25f;
    need(FAILED(validate(wrong)),"families cannot request contradictory initial clears");
    wrong=valid;wrong[1]={PbrMeshMode::AlphaMask,true,{}, {}};
    need(SUCCEEDED(validate(wrong)),"explicitly observed empty mask preserves real opaque geometry");
    wrong[0]={PbrMeshMode::Opaque,true,{}, {}};
    need(FAILED(validate(wrong)),"two empty contributions cannot mint a scene source");
    auto anotherFrame=frame;++anotherFrame.number;
    need(FAILED(ProbePbrGeometryFrame::validateBatches(valid,anotherFrame,{64,64})),
        "another frame cannot consume the original geometry");
    need(SUCCEEDED(ProbePbrGeometryFrame::validate(opaque,view,frame,{64,64})),
        "legacy one-family geometry remains admitted");
    std::cout<<"PASS source transport CPU controls="<<checks
        <<" devices=0 GPUExecuted=0 fullSceneComplete=0"<<std::endl;
}

static void requireCleanDebugQueue(const pf::GPU& gpu)
{
    need(gpu.messages->GetNumMessagesDiscardedByMessageCountLimit()==0,
        "transport debug queue must not truncate evidence");
    bool failed=false;
    for(UINT64 index=0;index<gpu.messages->GetNumStoredMessages();++index)
    {
        SIZE_T size=0;
        need(SUCCEEDED(gpu.messages->GetMessage(index,nullptr,&size)),"transport debug message size");
        std::vector<std::uint8_t> storage(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        need(SUCCEEDED(gpu.messages->GetMessage(index,message,&size)),"transport complete debug message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING)
        {
            std::cerr<<message->pDescription<<std::endl;
            failed=true;
        }
    }
    need(!failed,"transport records no D3D12 warning/error/corruption");
}

static void gpu(const std::filesystem::path& folder)
{
    need(!std::filesystem::exists(folder) && std::filesystem::create_directories(folder),
        "create-only transport evidence directory");
    pf::GPU hardware;
    transport_test::composition(hardware,folder);
    const std::size_t rejected=transport_test::chain(hardware,folder/"chain");
    need(rejected>0 && rejected<=65536,"positive reported stable-identity registry rejection controls");
    requireCleanDebugQueue(hardware);
    std::ofstream report(folder/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-source-transport-v1\",\"status\":\"pass\","
        "\"hardwareGPUExecuted\":true,\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,"
        "\"GLImageUploadsToNative\":0,\"compositionSize\":64,\"compositionCases\":4,\"compositionRoles\":5,"
        "\"collectorToNativeSource\":true,\"chainSubdirectory\":\"chain\",\"fullSceneComplete\":false,"
        "\"independentShaderArithmeticOracle\":false,\"crossAPIPixelParityClaimed\":false,"
        "\"registryRejectedControls\":"<<rejected<<"}\n";
    report.close();need(bool(report),"transport report committed after all native controls and debug checks");
    std::cout<<"PASS collector -> stable native leases -> shared opaque/mask G-buffer -> source/filter publication"
        <<" registryRejectedControls="<<rejected<<" checks="<<checks
        <<" liveViewerCaptureClaimed=0 GLParityClaimed=0 fullSceneComplete=0"<<std::endl;
}
}

int main(int argc,char** argv)
{
    try
    {
        const bool cpuOnly=argc==2 && !std::strcmp(argv[1],"--cpu-only");
        const bool hardware=argc==3 && !std::strcmp(argv[1],"--output");
        ::require(cpuOnly||hardware,"usage: --cpu-only | --output <new-directory>");
        transport_entry_test::cpu();
        if(cpuOnly)return 0;
        transport_entry_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));
        return 0;
    }
    catch(const std::exception& error)
    {
        std::cerr<<"FAIL native probe source transport: "<<error.what()<<std::endl;
        return 1;
    }
}
