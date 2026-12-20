// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_harness_test.cpp
 * @brief Layer 2 Headless D3D12 GPU Integration Tests.
 *
 * Standalone executable requiring a DirectX 12 capable GPU; the optional mixed
 * image build also creates a hidden OpenGL context. Requires
 * NO viewer, and NO in-game login.
 * Tests D3D12 backend bootstrap, texture round-trip, fence sync, and D3D11<->D3D12 interop.
 */

#define NOMINMAX
#include <d3d12.h>
#include <dxgi1_4.h>
#include <dxgi1_6.h>
#include <d3d11.h>
#include <d3d11_4.h>
#include <d3dcompiler.h>

#include "../firedodo_gbuffer_shaders.h"
#include "../firedodo_gbuffer_pipeline.h"
#include "../firedodo_bridge_testable.h"
#include "../firedodo_dlss_d3d11_probe.h"
#include "../firedodo_d3d11_drain.h"
#include "firedodo_preflight_fixture.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>
#include <thread>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

static void require(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}

#ifdef FIREDODO_MIXED_IMAGE_TEST
#include "firedodo_mixed_image_test.h"
#endif
#include "firedodo_native_scene_test.h"
#include "firedodo_native_sky_gpu_test.h"
#include "firedodo_native_sky_body_gpu_test.h"
#include "firedodo_native_sky_body_owner_test.h"
#include "firedodo_native_sky_star_gpu_test.h"
#include "firedodo_native_sky_star_owner_test.h"
#include "firedodo_native_sky_replay_test.h"
#include "firedodo_native_sky_sampling_test.h"
#include "firedodo_native_cloud_test.h"
#include "firedodo_native_cloud_vertex_test.h"
#include "firedodo_native_cloud_buffer_test.h"
#include "firedodo_native_sky_haze_test.h"
#include "firedodo_native_terrain_resources_test.h"
#include "firedodo_native_terrain_pipeline_test.h"
#include "firedodo_native_tree_pipeline_test.h"
#include "firedodo_native_grass_pipeline_test.h"
#include "firedodo_native_water_pipeline_test.h"
#include "firedodo_native_water_optics_test.h"
#include "firedodo_native_water_direct_test.h"
#include "firedodo_native_water_selection_test.h"

// Helper template for safe COM release
template<typename T>
static void SafeRelease(T*& ptr)
{
    if (ptr)
    {
        ptr->Release();
        ptr = nullptr;
    }
}

int main(int argc,char** argv)
{
    const bool skyReplay=argc==3 && std::strcmp(argv[1],"--sky-replay")==0;
    const bool starReplay=argc==3 && std::strcmp(argv[1],"--star-replay")==0;
    require(argc==1 || skyReplay || starReplay,"usage: harness [--sky-replay file | --star-replay file]");
    std::cout << "Running Firedodo D3D12 Headless GPU Tests (Layer 2)..." << std::endl;

    // =========================================================================
    // 0. DXGI Adapter Discovery (Vendor-Agnostic)
    // =========================================================================
    IDXGIFactory4* dxgiFactory = nullptr;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory));
    require(SUCCEEDED(hr) && dxgiFactory, "CreateDXGIFactory1 failed");

    IDXGIAdapter1* chosenAdapter = nullptr;
    DXGI_ADAPTER_DESC1 chosenDesc = {};
    SIZE_T maxDedicatedVRAM = 0;

    for (UINT i = 0;; ++i)
    {
        IDXGIAdapter1* cand = nullptr;
        if (dxgiFactory->EnumAdapters1(i, &cand) == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }

        DXGI_ADAPTER_DESC1 desc = {};
        cand->GetDesc1(&desc);

        // Skip software / basic render drivers
        if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
        {
            if (desc.DedicatedVideoMemory > maxDedicatedVRAM || chosenAdapter == nullptr)
            {
                if (chosenAdapter) chosenAdapter->Release();
                chosenAdapter = cand;
                chosenAdapter->AddRef();
                chosenDesc = desc;
                maxDedicatedVRAM = desc.DedicatedVideoMemory;
            }
        }
        cand->Release();
    }

    require(chosenAdapter != nullptr, "No hardware DXGI graphics adapter found");

    char adapterName[256] = { 0 };
    WideCharToMultiByte(CP_UTF8, 0, chosenDesc.Description, -1, adapterName, sizeof(adapterName) - 1, nullptr, nullptr);
    std::cout << "  Selected GPU Adapter: " << adapterName << std::endl;
    std::cout << "  Vendor ID: 0x" << std::hex << chosenDesc.VendorId << std::dec
              << ", Dedicated VRAM: " << (chosenDesc.DedicatedVideoMemory >> 20) << " MB" << std::endl;

    // =========================================================================
    // 1. D3D12 Device, Queue, Allocator, List, Fence Bootstrap
    // =========================================================================
    ID3D12Device* d3d12Device = nullptr;
    hr = D3D12CreateDevice(chosenAdapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d3d12Device));
    require(SUCCEEDED(hr) && d3d12Device, "D3D12CreateDevice failed with FL 11.0");

    // Check Hardware Feature Options (Raytracing, VRS, Mesh Shaders)
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5 = {};
    if (SUCCEEDED(d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5))))
    {
        std::cout << "  DXR Raytracing Tier: " << static_cast<uint32_t>(options5.RaytracingTier) << std::endl;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS6 options6 = {};
    if (SUCCEEDED(d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &options6, sizeof(options6))))
    {
        std::cout << "  VRS Tier: " << static_cast<uint32_t>(options6.VariableShadingRateTier)
                  << " (Tile Size: " << options6.ShadingRateImageTileSize << "x" << options6.ShadingRateImageTileSize << ")" << std::endl;
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
    if (SUCCEEDED(d3d12Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))))
    {
        std::cout << "  Mesh Shader Tier: " << static_cast<uint32_t>(options7.MeshShaderTier) << std::endl;
    }

    // Direct Command Queue
    D3D12_COMMAND_QUEUE_DESC queueDesc = {};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue* commandQueue = nullptr;
    hr = d3d12Device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&commandQueue));
    require(SUCCEEDED(hr) && commandQueue, "CreateCommandQueue failed");

    // Command Allocator
    ID3D12CommandAllocator* commandAllocator = nullptr;
    hr = d3d12Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&commandAllocator));
    require(SUCCEEDED(hr) && commandAllocator, "CreateCommandAllocator failed");

    // Command List
    ID3D12GraphicsCommandList* commandList = nullptr;
    hr = d3d12Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, commandAllocator, nullptr, IID_PPV_ARGS(&commandList));
    require(SUCCEEDED(hr) && commandList, "CreateCommandList failed");
    commandList->Close();

    // Fence
    ID3D12Fence* d3d12Fence = nullptr;
    hr = d3d12Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&d3d12Fence));
    require(SUCCEEDED(hr) && d3d12Fence, "CreateFence failed");

    HANDLE fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    require(fenceEvent != nullptr, "CreateEventW failed");

    std::cout << "  [PASS] Test 1: D3D12 Device, Queue, Allocator, List & Fence Bootstrap" << std::endl;

    // =========================================================================
    // 2. D3D12 Fence Synchronization Test
    // =========================================================================
    {
        uint64_t targetValue = 42;
        hr = commandQueue->Signal(d3d12Fence, targetValue);
        require(SUCCEEDED(hr), "commandQueue->Signal failed");

        if (d3d12Fence->GetCompletedValue() < targetValue)
        {
            hr = d3d12Fence->SetEventOnCompletion(targetValue, fenceEvent);
            require(SUCCEEDED(hr), "SetEventOnCompletion failed");
            DWORD waitRes = WaitForSingleObject(fenceEvent, 5000);
            require(waitRes == WAIT_OBJECT_0, "Fence wait timed out");
        }
        require(d3d12Fence->GetCompletedValue() == targetValue, "Completed fence value mismatch");
    }
    std::cout << "  [PASS] Test 2: D3D12 GPU-CPU Fence Synchronization" << std::endl;
    firedodo_native_test::run(d3d12Device,commandQueue);
    firedodo_native_test::runSceneColorPreprocessor(d3d12Device,commandQueue);
    firedodo_native_test::runSdrPresentConsumer(d3d12Device,commandQueue);
    firedodo_native_test::runSkyGeometry(d3d12Device,commandQueue);
    firedodo_native_test::runSkyBodyGpu(d3d12Device,commandQueue);
    firedodo_native_test::runSkyBodyShaderContract();
    firedodo_native_test::runSkyBodyPipelineOwner(d3d12Device);
    firedodo_native_test::runSkyBodyFrameSnapshot();
    firedodo_native_test::runSkyBodyResourceOwners(d3d12Device);
    firedodo_native_test::runSkyBodyRenderer(d3d12Device,commandQueue);
    firedodo_native_test::runSkyBodyScene(d3d12Device,commandQueue);
    firedodo_native_test::runSkyStarGpu(d3d12Device,commandQueue);
    firedodo_native_test::runSkyStarShaderContract();
    firedodo_native_test::runSkyStarPipelineOwner(d3d12Device);
    firedodo_native_test::runSkyStarFrameSnapshot();
    firedodo_native_test::runSkyStarResourceOwners(d3d12Device);
    firedodo_native_test::runSkyStarRenderer(d3d12Device,commandQueue);
    firedodo_native_test::runSkyStarScene(d3d12Device,commandQueue);
    firedodo_native_test::runSkyUploads(d3d12Device,commandQueue);
    firedodo_native_test::runTerrainResources(d3d12Device,commandQueue);
    firedodo_native_test::runTerrainPipeline(d3d12Device,commandQueue);
    firedodo_native_test::runTreeMatrixContract();
    firedodo_native_test::runTreePipeline(d3d12Device,commandQueue);
    firedodo_native_test::runTreeRenderer(d3d12Device,commandQueue);
    firedodo_native_test::runGrassRenderer(d3d12Device,commandQueue);
    firedodo_native_test::runProductionWaterSelection(d3d12Device,commandQueue);
    firedodo_native_test::runWaterRenderer(d3d12Device,commandQueue);
    firedodo_native_test::runProductionWaterOptics(d3d12Device,commandQueue);
    firedodo_native_test::runProductionWaterDirect(d3d12Device,commandQueue);
    firedodo_native_test::runSkySampling(d3d12Device,commandQueue);
    firedodo_native_test::runCloudArithmetic(d3d12Device,commandQueue);
    firedodo_native_test::runCloudVertex(d3d12Device,commandQueue);
    firedodo_native_test::runSkyHazeVertex(d3d12Device,commandQueue);
    firedodo_native_test::runSkyHazeFragment(d3d12Device,commandQueue);
    firedodo_native_test::runSkyHazeShaderContract();
    firedodo_native_test::runSkyHazePipelineOwner(d3d12Device);
    firedodo_native_test::runSkyHazeBufferOwner(d3d12Device);
    firedodo_native_test::runSkyHazeTextureOwner(d3d12Device);
    firedodo_native_test::runCloudBufferReuse(d3d12Device,commandQueue);
    firedodo_native_test::runCloudShaderContract();
    firedodo_native_test::runCloudPipelineOwner(d3d12Device);
    if(skyReplay) firedodo_native_test::runSkyReplay(d3d12Device,commandQueue,argv[2]);
    if(starReplay) firedodo_native_test::runSkyStarReplay(d3d12Device,commandQueue,argv[2]);

    {
        UINT64 frequency=0;
        require(SUCCEEDED(commandQueue->GetTimestampFrequency(&frequency)) && frequency>0,"GPU timestamp frequency");
        ID3D12QueryHeap* queries=nullptr;
        D3D12_QUERY_HEAP_DESC q={}; q.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP; q.Count=3;
        require(SUCCEEDED(d3d12Device->CreateQueryHeap(&q,IID_PPV_ARGS(&queries))),"timestamp heap");
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=3*sizeof(UINT64); desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ID3D12Resource* result=nullptr;
        require(SUCCEEDED(d3d12Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&result))),"timestamp readback buffer");
        require(SUCCEEDED(commandAllocator->Reset()) && SUCCEEDED(commandList->Reset(commandAllocator,nullptr)),"timestamp command reset");
        for(UINT i=0;i<3;++i) commandList->EndQuery(queries,D3D12_QUERY_TYPE_TIMESTAMP,i);
        commandList->ResolveQueryData(queries,D3D12_QUERY_TYPE_TIMESTAMP,0,3,result,0);
        require(SUCCEEDED(commandList->Close()),"timestamp command close");
        ID3D12CommandList* lists[]={commandList}; commandQueue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(commandQueue->Signal(d3d12Fence,43)),"timestamp fence signal");
        // Bounded polling is test-only. Runtime samples are simply deferred.
        const ULONGLONG start=GetTickCount64();
        while(d3d12Fence->GetCompletedValue()<43 && GetTickCount64()-start<5000) Sleep(1);
        require(d3d12Fence->GetCompletedValue()>=43,"timestamp asynchronous completion");
        void* data=nullptr; const D3D12_RANGE read={0,3*sizeof(UINT64)}, written={0,0};
        require(SUCCEEDED(result->Map(0,&read,&data)),"timestamp result map");
        UINT64 ticks[3]; memcpy(ticks,data,sizeof(ticks)); result->Unmap(0,&written);
        require(ticks[0]<=ticks[1] && ticks[1]<=ticks[2],"ordered D3D12 GPU timestamps");
        SafeRelease(result); SafeRelease(queries);
        std::cout<<"  [PASS] D3D12 timestamp frequency, query resolve and completed-only readback"<<std::endl;
    }

    // =========================================================================
    // Two independent outputs in one ExecuteCommandLists call. Per-output
    // ready fences follow the common producer completion, just as in a pair.
    {
        ID3D12CommandAllocator* allocators[2] = {};
        ID3D12GraphicsCommandList* lists[2] = {};
        ID3D12Resource* uploads[2] = {};
        ID3D12Resource* readbacks[2] = {};
        ID3D12Fence* readyFences[2] = {};
        ID3D12Fence* completion = nullptr;
        ID3D12Fence* secondGate = nullptr;
        UINT64 completionValue = 0;
        require(SUCCEEDED(d3d12Device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&secondGate))), "split second-job gate");
        require(SUCCEEDED(d3d12Device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&completion))), "pair completion fence");
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width = 16;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        for (UINT i=0; i<2; ++i)
        {
            require(SUCCEEDED(d3d12Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&allocators[i]))), "pair allocator");
            require(SUCCEEDED(d3d12Device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
                allocators[i],nullptr,IID_PPV_ARGS(&lists[i]))) && SUCCEEDED(lists[i]->Close()), "pair list");
            require(SUCCEEDED(d3d12Device->CreateFence(0,D3D12_FENCE_FLAG_NONE,
                IID_PPV_ARGS(&readyFences[i]))), "pair ready fence");
            D3D12_HEAP_PROPERTIES heap = {}; heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            require(SUCCEEDED(d3d12Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&uploads[i]))), "pair upload");
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            require(SUCCEEDED(d3d12Device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readbacks[i]))), "pair readback");
        }
        for (UINT round=1; round<=64; ++round)
        {
            for (UINT i=0; i<2; ++i)
            {
                require(SUCCEEDED(allocators[i]->Reset()) && SUCCEEDED(lists[i]->Reset(allocators[i],nullptr)), "pair safe reset");
                UINT* data=nullptr; const D3D12_RANGE empty={0,0}, written={0,16};
                require(SUCCEEDED(uploads[i]->Map(0,&empty,reinterpret_cast<void**>(&data))), "pair upload map");
                for (UINT j=0; j<4; ++j) data[j]=round*100+i*10+j;
                uploads[i]->Unmap(0,&written);
                lists[i]->CopyBufferRegion(readbacks[i],0,uploads[i],0,16);
                require(SUCCEEDED(lists[i]->Close()), "pair close");
            }
            ID3D12CommandList* batch[2]={lists[round%2],lists[1-round%2]};
            const bool split = round > 32;
            const UINT order[2] = {round%2, 1-round%2};
            require(firedodo_bridge::submitLiveRasterBatch(2, split,
                [&](unsigned i)
                {
                    require(SUCCEEDED(commandQueue->Wait(readyFences[order[i]],round-1)), "pair previous consumer wait");
                    if (split && i == 1)
                        require(SUCCEEDED(commandQueue->Wait(secondGate,round)), "split hold second job");
                    return true;
                }, [&](unsigned first, unsigned n)
                { commandQueue->ExecuteCommandLists(n,batch+first); return true; },
                [&](unsigned, unsigned)
                { return SUCCEEDED(commandQueue->Signal(completion,++completionValue)); },
                [&](unsigned i)
                { return SUCCEEDED(commandQueue->Signal(readyFences[order[i]],round)); }), "runtime pair submission schedule");
            if (split)
            {
                const bool firstReady = SUCCEEDED(readyFences[order[0]]->SetEventOnCompletion(round,fenceEvent)) &&
                    WaitForSingleObject(fenceEvent,5000)==WAIT_OBJECT_0;
                const bool secondPending = readyFences[order[1]]->GetCompletedValue() < round;
                const bool firstCompletion = completion->GetCompletedValue() == completionValue-1;
                // Release the artificial gate before asserting, even on failure.
                require(SUCCEEDED(secondGate->Signal(round)), "split release second job");
                require(firstReady && secondPending && firstCompletion, "first ready and complete while second job is blocked");
            }
            require(SUCCEEDED(readyFences[order[1]]->SetEventOnCompletion(round,fenceEvent)) &&
                WaitForSingleObject(fenceEvent,5000)==WAIT_OBJECT_0, "pair bounded completion wait");
            require(completion->GetCompletedValue()>=completionValue && readyFences[order[0]]->GetCompletedValue()>=round,
                "both outputs complete before reading or resetting");
            for (UINT i=0; i<2; ++i)
            {
                UINT* data=nullptr; const D3D12_RANGE read={0,16}, empty={0,0};
                require(SUCCEEDED(readbacks[i]->Map(0,&read,reinterpret_cast<void**>(&data))), "pair readback map");
                for (UINT j=0; j<4; ++j)
                    require(data[j]==round*100+i*10+j, "pair outputs retain separate identity and generation");
                readbacks[i]->Unmap(0,&empty);
            }
        }
        for (UINT i=0; i<2; ++i)
        {
            SafeRelease(lists[i]); SafeRelease(allocators[i]);
            SafeRelease(uploads[i]); SafeRelease(readbacks[i]); SafeRelease(readyFences[i]);
        }
        SafeRelease(completion);
        SafeRelease(secondGate);
        std::cout << "  [PASS] Paired D3D12 submission: 32 batch + 32 split generations, reversed order, independent outputs; first ready while second blocked" << std::endl;
    }

    // 3. D3D12 Texture Upload & Readback Round-Trip Test (64x64 RGBA8)
    // =========================================================================
    {
        constexpr UINT texWidth = 64;
        constexpr UINT texHeight = 64;
        constexpr UINT rowPitch = ((texWidth * 4 + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) & ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1));
        constexpr UINT uploadBufferSize = rowPitch * texHeight;

        // 1. Default Texture Resource
        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;

        D3D12_RESOURCE_DESC texDesc = {};
        texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texDesc.Width = texWidth;
        texDesc.Height = texHeight;
        texDesc.DepthOrArraySize = 1;
        texDesc.MipLevels = 1;
        texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        texDesc.SampleDesc.Count = 1;
        texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;

        ID3D12Resource* defaultTexture = nullptr;
        hr = d3d12Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                                                  D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                  IID_PPV_ARGS(&defaultTexture));
        require(SUCCEEDED(hr) && defaultTexture, "CreateCommittedResource defaultTexture failed");

        // 2. Upload Buffer
        D3D12_HEAP_PROPERTIES uploadHeap = {};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

        D3D12_RESOURCE_DESC bufferDesc = {};
        bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufferDesc.Width = uploadBufferSize;
        bufferDesc.Height = 1;
        bufferDesc.DepthOrArraySize = 1;
        bufferDesc.MipLevels = 1;
        bufferDesc.SampleDesc.Count = 1;
        bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ID3D12Resource* uploadBuffer = nullptr;
        hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                                  D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                  IID_PPV_ARGS(&uploadBuffer));
        require(SUCCEEDED(hr) && uploadBuffer, "CreateCommittedResource uploadBuffer failed");

        // Fill upload buffer with a test pattern (checkerboard)
        uint8_t* mappedUpload = nullptr;
        hr = uploadBuffer->Map(0, nullptr, reinterpret_cast<void**>(&mappedUpload));
        require(SUCCEEDED(hr) && mappedUpload, "uploadBuffer->Map failed");

        for (UINT y = 0; y < texHeight; ++y)
        {
            uint8_t* row = mappedUpload + y * rowPitch;
            for (UINT x = 0; x < texWidth; ++x)
            {
                bool checker = ((x / 8) ^ (y / 8)) & 1;
                row[x * 4 + 0] = checker ? 255 : 32;  // R
                row[x * 4 + 1] = checker ? 128 : 64;  // G
                row[x * 4 + 2] = checker ? 64 : 128;  // B
                row[x * 4 + 3] = 255;                 // A
            }
        }
        uploadBuffer->Unmap(0, nullptr);

        // 3. Readback Buffer
        D3D12_HEAP_PROPERTIES readbackHeap = {};
        readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;

        ID3D12Resource* readbackBuffer = nullptr;
        hr = d3d12Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                                  D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                  IID_PPV_ARGS(&readbackBuffer));
        require(SUCCEEDED(hr) && readbackBuffer, "CreateCommittedResource readbackBuffer failed");

        // Record copies: UploadBuffer -> DefaultTexture -> ReadbackBuffer
        commandAllocator->Reset();
        commandList->Reset(commandAllocator, nullptr);

        D3D12_TEXTURE_COPY_LOCATION srcLocation = {};
        srcLocation.pResource = uploadBuffer;
        srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        srcLocation.PlacedFootprint.Offset = 0;
        srcLocation.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        srcLocation.PlacedFootprint.Footprint.Width = texWidth;
        srcLocation.PlacedFootprint.Footprint.Height = texHeight;
        srcLocation.PlacedFootprint.Footprint.Depth = 1;
        srcLocation.PlacedFootprint.Footprint.RowPitch = rowPitch;

        D3D12_TEXTURE_COPY_LOCATION dstLocation = {};
        dstLocation.pResource = defaultTexture;
        dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dstLocation.SubresourceIndex = 0;

        commandList->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation, nullptr);

        // Transition DefaultTexture to COPY_SOURCE
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = defaultTexture;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        commandList->ResourceBarrier(1, &barrier);

        // Copy DefaultTexture -> ReadbackBuffer
        D3D12_TEXTURE_COPY_LOCATION readbackDst = srcLocation;
        readbackDst.pResource = readbackBuffer;

        D3D12_TEXTURE_COPY_LOCATION readbackSrc = dstLocation;

        commandList->CopyTextureRegion(&readbackDst, 0, 0, 0, &readbackSrc, nullptr);
        commandList->Close();

        ID3D12CommandList* lists[] = { commandList };
        commandQueue->ExecuteCommandLists(1, lists);

        // Sync execution
        uint64_t syncFenceVal = 100;
        commandQueue->Signal(d3d12Fence, syncFenceVal);
        d3d12Fence->SetEventOnCompletion(syncFenceVal, fenceEvent);
        require(WaitForSingleObject(fenceEvent, 5000) == WAIT_OBJECT_0,
                "Copy execution fence wait timed out");
        require(d3d12Fence->GetCompletedValue() == syncFenceVal, "Copy execution sync failed");

        // Verify readback pixels
        uint8_t* mappedReadback = nullptr;
        D3D12_RANGE readRange = { 0, uploadBufferSize };
        hr = readbackBuffer->Map(0, &readRange, reinterpret_cast<void**>(&mappedReadback));
        require(SUCCEEDED(hr) && mappedReadback, "readbackBuffer->Map failed");

        bool mismatchFound = false;
        for (UINT y = 0; y < texHeight && !mismatchFound; ++y)
        {
            const uint8_t* row = mappedReadback + y * rowPitch;
            for (UINT x = 0; x < texWidth; ++x)
            {
                bool checker = ((x / 8) ^ (y / 8)) & 1;
                uint8_t expR = checker ? 255 : 32;
                uint8_t expG = checker ? 128 : 64;
                uint8_t expB = checker ? 64 : 128;
                uint8_t expA = 255;

                if (row[x * 4 + 0] != expR || row[x * 4 + 1] != expG ||
                    row[x * 4 + 2] != expB || row[x * 4 + 3] != expA)
                {
                    mismatchFound = true;
                    std::cerr << "Pixel mismatch at (" << x << ", " << y << "): expected ("
                              << (int)expR << "," << (int)expG << "," << (int)expB << "," << (int)expA
                              << ") got ("
                              << (int)row[x * 4 + 0] << "," << (int)row[x * 4 + 1] << ","
                              << (int)row[x * 4 + 2] << "," << (int)row[x * 4 + 3] << ")" << std::endl;
                    break;
                }
            }
        }
        readbackBuffer->Unmap(0, nullptr);
        require(!mismatchFound, "Texture upload and readback verification failed");

        SafeRelease(readbackBuffer);
        SafeRelease(uploadBuffer);
        SafeRelease(defaultTexture);
    }
    std::cout << "  [PASS] Test 3: D3D12 Texture Upload & Readback Round-Trip" << std::endl;

    // =========================================================================
    // 4. D3D12 Shared Handle Export
    // =========================================================================
    {
        ID3D12Fence* sharedFence12 = nullptr;
        hr = d3d12Device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&sharedFence12));
        require(SUCCEEDED(hr) && sharedFence12, "CreateFence(SHARED) failed");

        HANDLE sharedFenceHandle = nullptr;
        hr = d3d12Device->CreateSharedHandle(sharedFence12, nullptr, GENERIC_ALL, nullptr, &sharedFenceHandle);
        require(SUCCEEDED(hr) && sharedFenceHandle != nullptr, "CreateSharedHandle for fence failed");

        CloseHandle(sharedFenceHandle);
        SafeRelease(sharedFence12);
    }
    std::cout << "  [PASS] Test 4: D3D12 Shared Handle Export" << std::endl;

    // =========================================================================
    // 5. D3D11 <-> D3D12 Cross-API Shared Fence Test
    // =========================================================================
    ID3D11Device* d3d11Device = nullptr;
    ID3D11DeviceContext* d3d11Context = nullptr;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;

    hr = D3D11CreateDevice(chosenAdapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                           &featureLevel, 1, D3D11_SDK_VERSION,
                           &d3d11Device, nullptr, &d3d11Context);
    require(SUCCEEDED(hr) && d3d11Device && d3d11Context, "D3D11CreateDevice failed");
    require(firedodo_native::drainD3D11(nullptr,d3d11Context,1)==E_INVALIDARG &&
            firedodo_native::drainD3D11(d3d11Device,nullptr,1)==E_INVALIDARG &&
            firedodo_native::drainD3D11(d3d11Device,d3d11Context,INFINITE)==E_INVALIDARG,
            "D3D11 drain must reject missing owners and an unbounded timeout");
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=4; desc.Height=4; desc.MipLevels=1; desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1;
        desc.Usage=D3D11_USAGE_DEFAULT; desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        ID3D11Texture2D* texture=nullptr;
        ID3D11RenderTargetView* target=nullptr;
        require(SUCCEEDED(d3d11Device->CreateTexture2D(&desc,nullptr,&texture)) && texture,
                "D3D11 drain fixture texture creation failed");
        require(SUCCEEDED(d3d11Device->CreateRenderTargetView(texture,nullptr,&target)) && target,
                "D3D11 drain fixture RTV creation failed");
        const FLOAT color[4]={0.25f,0.5f,0.75f,1.f};
        d3d11Context->ClearRenderTargetView(target,color);
        require(firedodo_native::drainD3D11(d3d11Device,d3d11Context,30000)==S_OK,
                "D3D11 event query did not retire prior immediate-context work");
        SafeRelease(target);
        SafeRelease(texture);
    }
    std::cout<<"[PASS] D3D11 bounded drain: ordered event query retires prior GPU work"<<std::endl;
    for (DXGI_FORMAT format : {DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R16G16_FLOAT})
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=18; desc.Height=12; desc.MipLevels=1; desc.ArraySize=1;
        desc.Format=format; desc.SampleDesc.Count=1; desc.Usage=D3D11_USAGE_DEFAULT;
        std::array<std::uint32_t,216> pattern{};
        for(unsigned i=0;i<pattern.size();++i) pattern[i]=0x38003800u+i;
        D3D11_SUBRESOURCE_DATA data{pattern.data(),18*4,0};
        ID3D11Texture2D* texture=nullptr;
        require(SUCCEEDED(d3d11Device->CreateTexture2D(&desc,&data,&texture)),"probe fixture texture");
        std::array<std::uint32_t,15> actual{},flipped{};
        require(SUCCEEDED(firedodo_dlss::readD3D11Probe(texture,actual,flipped)),"D3D11 probe staging readback");
        unsigned i=0;
        for(unsigned gy=1;gy<=3;++gy) for(unsigned gx=1;gx<=5;++gx,++i)
        {
            const unsigned x=18*gx/6,y=12*gy/4;
            require(actual[i]==pattern[y*18+x] && flipped[i]==pattern[(11-y)*18+x],"probe row pitch and flipped coordinates");
            require(actual[i]!=flipped[i],"probe orientation negative control");
        }
        texture->Release();
    }
    std::cout<<"[PASS] DLSS D3D11 probe: both formats, exact staging bits, row pitch and vertical-flip negative controls"<<std::endl;

    ID3D11Device5* d3d11Device5 = nullptr;
    ID3D11DeviceContext4* d3d11Context4 = nullptr;
    hr = d3d11Device->QueryInterface(IID_PPV_ARGS(&d3d11Device5));
    if (SUCCEEDED(hr) && d3d11Device5)
    {
        hr = d3d11Context->QueryInterface(IID_PPV_ARGS(&d3d11Context4));
    }

    if (SUCCEEDED(hr) && d3d11Device5 && d3d11Context4)
    {
        ID3D12Fence* interopFence12 = nullptr;
        hr = d3d12Device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&interopFence12));
        require(SUCCEEDED(hr) && interopFence12, "CreateFence(SHARED) for interop failed");

        HANDLE fenceHandle = nullptr;
        hr = d3d12Device->CreateSharedHandle(interopFence12, nullptr, GENERIC_ALL, nullptr, &fenceHandle);
        require(SUCCEEDED(hr) && fenceHandle, "CreateSharedHandle failed");

        ID3D11Fence* interopFence11 = nullptr;
        hr = d3d11Device5->OpenSharedFence(fenceHandle, IID_PPV_ARGS(&interopFence11));
        CloseHandle(fenceHandle);
        require(SUCCEEDED(hr) && interopFence11, "d3d11Device5->OpenSharedFence failed");

        // 1. Signal from D3D11, wait in D3D12
        hr = d3d11Context4->Signal(interopFence11, 10);
        require(SUCCEEDED(hr), "D3D11 context Signal failed");

        hr = commandQueue->Wait(interopFence12, 10);
        require(SUCCEEDED(hr), "D3D12 queue Wait failed");

        // 2. Signal from D3D12, wait in D3D11
        hr = commandQueue->Signal(interopFence12, 20);
        require(SUCCEEDED(hr), "D3D12 queue Signal failed");

        hr = d3d11Context4->Wait(interopFence11, 20);
        require(SUCCEEDED(hr), "D3D11 context Wait failed");

        d3d11Context->Flush();
        interopFence12->SetEventOnCompletion(20, fenceEvent);
        require(WaitForSingleObject(fenceEvent, 5000) == WAIT_OBJECT_0,
                "Cross-API fence wait timed out");
        require(interopFence12->GetCompletedValue() >= 20, "Cross-API fence values not observed");

        SafeRelease(interopFence11);
        SafeRelease(interopFence12);
        std::cout << "  [PASS] Test 5: D3D11 <-> D3D12 Cross-API Shared Fence Synchronization" << std::endl;
    }
    else
    {
        std::cout << "  [SKIP] Test 5: ID3D11Device5 / ID3D11DeviceContext4 not supported on this OS" << std::endl;
    }

    // =========================================================================
    // 6. D3D11 <-> D3D12 Shared Texture Copy
    // =========================================================================
    {
        std::vector<uint8_t> sharedPixels(64 * 64 * 4);
        for (UINT y = 0; y < 64; ++y)
        {
            for (UINT x = 0; x < 64; ++x)
            {
                uint8_t* pixel = sharedPixels.data() + (y * 64 + x) * 4;
                pixel[0] = static_cast<uint8_t>(x * 4);
                pixel[1] = static_cast<uint8_t>(y * 4);
                pixel[2] = static_cast<uint8_t>((x ^ y) * 4);
                pixel[3] = 255;
            }
        }
        D3D11_SUBRESOURCE_DATA initialData = {};
        initialData.pSysMem = sharedPixels.data();
        initialData.SysMemPitch = 64 * 4;

        D3D11_TEXTURE2D_DESC desc11 = {};
        desc11.Width = 64;
        desc11.Height = 64;
        desc11.MipLevels = 1;
        desc11.ArraySize = 1;
        desc11.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc11.SampleDesc.Count = 1;
        desc11.Usage = D3D11_USAGE_DEFAULT;
        desc11.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc11.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

        ID3D11Texture2D* sharedTexture11 = nullptr;
        hr = d3d11Device->CreateTexture2D(&desc11, &initialData, &sharedTexture11);
        require(SUCCEEDED(hr) && sharedTexture11, "CreateTexture2D(SHARED) failed");

        d3d11Context->Flush();

        IDXGIResource* dxgiResource = nullptr;
        hr = sharedTexture11->QueryInterface(IID_PPV_ARGS(&dxgiResource));
        require(SUCCEEDED(hr) && dxgiResource, "QueryInterface(IDXGIResource) failed");

        HANDLE sharedTexHandle = nullptr;
        hr = dxgiResource->GetSharedHandle(&sharedTexHandle);
        require(SUCCEEDED(hr) && sharedTexHandle, "GetSharedHandle failed");
        dxgiResource->Release();

        ID3D12Resource* sharedTexture12 = nullptr;
        hr = d3d12Device->OpenSharedHandle(sharedTexHandle, IID_PPV_ARGS(&sharedTexture12));
        require(SUCCEEDED(hr) && sharedTexture12, "OpenSharedHandle in D3D12 failed");

        D3D12_RESOURCE_DESC sharedDesc = sharedTexture12->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT sharedFootprint = {};
        UINT sharedRows = 0;
        UINT64 sharedRowSize = 0;
        UINT64 sharedReadbackSize = 0;
        d3d12Device->GetCopyableFootprints(&sharedDesc, 0, 1, 0, &sharedFootprint,
                                           &sharedRows, &sharedRowSize, &sharedReadbackSize);
        require(sharedRows == 64 && sharedRowSize == 64 * 4 && sharedReadbackSize > 0,
                "Unexpected shared texture copy footprint");

        D3D12_HEAP_PROPERTIES readbackHeap = {};
        readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC readbackDesc = {};
        readbackDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        readbackDesc.Width = sharedReadbackSize;
        readbackDesc.Height = 1;
        readbackDesc.DepthOrArraySize = 1;
        readbackDesc.MipLevels = 1;
        readbackDesc.SampleDesc.Count = 1;
        readbackDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        ID3D12Resource* sharedReadback = nullptr;
        hr = d3d12Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &readbackDesc,
                                                  D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                  IID_PPV_ARGS(&sharedReadback));
        require(SUCCEEDED(hr) && sharedReadback, "CreateCommittedResource sharedReadback failed");

        // Record CopyResource in D3D12
        commandAllocator->Reset();
        commandList->Reset(commandAllocator, nullptr);

        D3D12_RESOURCE_BARRIER toCopySrc = {};
        toCopySrc.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toCopySrc.Transition.pResource = sharedTexture12;
        toCopySrc.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
        toCopySrc.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        toCopySrc.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        commandList->ResourceBarrier(1, &toCopySrc);

        D3D12_TEXTURE_COPY_LOCATION sharedSource = {};
        sharedSource.pResource = sharedTexture12;
        sharedSource.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION sharedDestination = {};
        sharedDestination.pResource = sharedReadback;
        sharedDestination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        sharedDestination.PlacedFootprint = sharedFootprint;
        commandList->CopyTextureRegion(&sharedDestination, 0, 0, 0, &sharedSource, nullptr);

        D3D12_RESOURCE_BARRIER toCommon = toCopySrc;
        toCommon.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        toCommon.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
        commandList->ResourceBarrier(1, &toCommon);

        commandList->Close();

        ID3D12CommandList* lists[] = { commandList };
        commandQueue->ExecuteCommandLists(1, lists);

        uint64_t sharedCopyFenceVal = 300;
        commandQueue->Signal(d3d12Fence, sharedCopyFenceVal);
        d3d12Fence->SetEventOnCompletion(sharedCopyFenceVal, fenceEvent);
        require(WaitForSingleObject(fenceEvent, 5000) == WAIT_OBJECT_0,
                "Shared texture copy fence wait timed out");
        require(d3d12Fence->GetCompletedValue() == sharedCopyFenceVal, "D3D11->D3D12 shared copy sync failed");

        uint8_t* mappedShared = nullptr;
        D3D12_RANGE sharedRange = { 0, static_cast<SIZE_T>(sharedReadbackSize) };
        hr = sharedReadback->Map(0, &sharedRange, reinterpret_cast<void**>(&mappedShared));
        require(SUCCEEDED(hr) && mappedShared, "sharedReadback->Map failed");
        bool sharedMismatch = false;
        for (UINT y = 0; y < 64 && !sharedMismatch; ++y)
        {
            const uint8_t* actual = mappedShared + sharedFootprint.Offset +
                                    static_cast<size_t>(y) * sharedFootprint.Footprint.RowPitch;
            const uint8_t* expected = sharedPixels.data() + static_cast<size_t>(y) * 64 * 4;
            sharedMismatch = std::memcmp(actual, expected, 64 * 4) != 0;
        }
        sharedReadback->Unmap(0, nullptr);
        require(!sharedMismatch, "D3D11->D3D12 shared texture data mismatch");

        SafeRelease(sharedReadback);
        SafeRelease(sharedTexture12);
        SafeRelease(sharedTexture11);
        std::cout << "  [PASS] Test 6: D3D11 <-> D3D12 Shared Texture Data Integrity" << std::endl;
    }

    // =========================================================================
    // 7. Exact runtime G-buffer and HYBRID HLSL compilation
    // =========================================================================
    {
        const std::string gbufferShader = firedodo_gbuffer_shader::selectedTexturedObjectShaderSource();
        ID3DBlob* vertexShader = nullptr;
        ID3DBlob* pixelShader = nullptr;
        ID3DBlob* computeShader = nullptr;
        ID3DBlob* errors = nullptr;
        hr = D3DCompile(gbufferShader.data(), gbufferShader.size(), "FiredodoDirectGBuffer.hlsl", nullptr, nullptr,
                        "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS,
                        0, &vertexShader, &errors);
        if (FAILED(hr) && errors) std::cerr.write(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        SafeRelease(errors);
        require(SUCCEEDED(hr) && vertexShader, "Runtime G-buffer vertex shader compilation failed");
        hr = D3DCompile(gbufferShader.data(), gbufferShader.size(), "FiredodoDirectGBuffer.hlsl", nullptr, nullptr,
                        "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS,
                        0, &pixelShader, &errors);
        if (FAILED(hr) && errors) std::cerr.write(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        SafeRelease(errors);
        require(SUCCEEDED(hr) && pixelShader, "Runtime G-buffer pixel shader compilation failed");
        hr = D3DCompile(firedodo_gbuffer_shader::hybridComputeShaderSource,
                        sizeof(firedodo_gbuffer_shader::hybridComputeShaderSource) - 1,
                        "FiredodoHybridResolve.hlsl", nullptr, nullptr, "CSMain", "cs_5_0",
                        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS,
                        0, &computeShader, &errors);
        if (FAILED(hr) && errors) std::cerr.write(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        SafeRelease(errors);
        require(SUCCEEDED(hr) && computeShader, "Runtime HYBRID compute shader compilation failed");
        SafeRelease(computeShader);
        SafeRelease(pixelShader);
        SafeRelease(vertexShader);
    }
    std::cout << "  [PASS] Test 7: Exact Runtime G-Buffer & HYBRID HLSL Compilation" << std::endl;

    // =========================================================================
    // 8. Execute exact runtime bump shader and verify opposite normal response
    // =========================================================================
    {
        constexpr UINT width = 64;
        constexpr UINT height = 288;
        constexpr UINT textureSize = 16;

        const std::string shaderSource = firedodo_gbuffer_shader::selectedTexturedObjectShaderSource();
        ID3DBlob* vertexShader = nullptr;
        ID3DBlob* pixelShader = nullptr;
        ID3DBlob* errors = nullptr;
        hr = D3DCompile(shaderSource.data(), shaderSource.size(), "FiredodoDirectGBuffer.hlsl", nullptr, nullptr,
                        "VSMain", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS,
                        0, &vertexShader, &errors);
        if (FAILED(hr) && errors) std::cerr.write(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        SafeRelease(errors);
        require(SUCCEEDED(hr) && vertexShader, "Bump execution vertex shader compilation failed");
        hr = D3DCompile(shaderSource.data(), shaderSource.size(), "FiredodoDirectGBuffer.hlsl", nullptr, nullptr,
                        "PSMain", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_WARNINGS_ARE_ERRORS,
                        0, &pixelShader, &errors);
        if (FAILED(hr) && errors) std::cerr.write(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        SafeRelease(errors);
        require(SUCCEEDED(hr) && pixelShader, "Bump execution pixel shader compilation failed");

        D3D12_DESCRIPTOR_RANGE diffuseRange = {};
        diffuseRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        diffuseRange.NumDescriptors = 4;
        diffuseRange.BaseShaderRegister = 0;
        diffuseRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
        D3D12_ROOT_PARAMETER rootParameters[2] = {};
        rootParameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rootParameters[0].Constants.ShaderRegister = 0;
        rootParameters[0].Constants.Num32BitValues = 63;
        rootParameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        rootParameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rootParameters[1].DescriptorTable.NumDescriptorRanges = 1;
        rootParameters[1].DescriptorTable.pDescriptorRanges = &diffuseRange;
        rootParameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        auto materialSamplers = firedodo_gbuffer_pipeline::materialSamplers();
        auto& sampler = materialSamplers[0];
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc = {};
        rootDesc.NumParameters = 2;
        rootDesc.pParameters = rootParameters;
        rootDesc.NumStaticSamplers = static_cast<UINT>(materialSamplers.size());
        rootDesc.pStaticSamplers = materialSamplers.data();
        rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        ID3DBlob* rootBlob = nullptr;
        ID3D12RootSignature* rootSignature = nullptr;
        hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rootBlob, &errors);
        if (FAILED(hr) && errors) std::cerr.write(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        SafeRelease(errors);
        require(SUCCEEDED(hr) && rootBlob, "Bump root signature serialization failed");
        hr = d3d12Device->CreateRootSignature(0, rootBlob->GetBufferPointer(), rootBlob->GetBufferSize(),
                                               IID_PPV_ARGS(&rootSignature));
        require(SUCCEEDED(hr) && rootSignature, "Bump root signature creation failed");

        D3D12_INPUT_ELEMENT_DESC inputElements[7] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 3 * sizeof(float),
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 5 * sizeof(float),
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 7 * sizeof(float),
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 9 * sizeof(float),
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12 * sizeof(float),
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16 * sizeof(float),
              D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc = {};
        pipelineDesc.pRootSignature = rootSignature;
        pipelineDesc.VS = { vertexShader->GetBufferPointer(), vertexShader->GetBufferSize() };
        pipelineDesc.PS = { pixelShader->GetBufferPointer(), pixelShader->GetBufferSize() };
        pipelineDesc.InputLayout = { inputElements, 7 };
        pipelineDesc.BlendState.AlphaToCoverageEnable = FALSE;
        pipelineDesc.BlendState.IndependentBlendEnable = FALSE;
        for (UINT i = 0; i < 5; ++i)
        {
            pipelineDesc.BlendState.RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            pipelineDesc.RTVFormats[i] = i == 3 ? DXGI_FORMAT_R32G32_FLOAT :
                                               (i == 4 ? DXGI_FORMAT_R32_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM);
        }
        pipelineDesc.SampleMask = UINT_MAX;
        pipelineDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pipelineDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pipelineDesc.RasterizerState.DepthClipEnable = TRUE;
        pipelineDesc.DepthStencilState.DepthEnable = FALSE;
        pipelineDesc.DepthStencilState.StencilEnable = FALSE;
        pipelineDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipelineDesc.NumRenderTargets = 5;
        pipelineDesc.SampleDesc.Count = 1;
        ID3D12PipelineState* pipelineState = nullptr;
        hr = d3d12Device->CreateGraphicsPipelineState(&pipelineDesc, IID_PPV_ARGS(&pipelineState));
        require(SUCCEEDED(hr) && pipelineState, "Bump graphics pipeline creation failed");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC alphaBlendPipelineDesc = pipelineDesc;
        alphaBlendPipelineDesc.BlendState.IndependentBlendEnable = TRUE;
        auto& alphaTarget = alphaBlendPipelineDesc.BlendState.RenderTarget[0];
        alphaTarget.BlendEnable = TRUE;
        alphaTarget.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        alphaTarget.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        alphaTarget.BlendOp = D3D12_BLEND_OP_ADD;
        alphaTarget.SrcBlendAlpha = D3D12_BLEND_ONE;
        alphaTarget.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        alphaTarget.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        ID3D12PipelineState* alphaBlendPipelineState = nullptr;
        hr = d3d12Device->CreateGraphicsPipelineState(&alphaBlendPipelineDesc,
                                                       IID_PPV_ARGS(&alphaBlendPipelineState));
        require(SUCCEEDED(hr) && alphaBlendPipelineState, "Alpha-blend graphics pipeline creation failed");
        firedodo_gbuffer_pipeline::configureReplacementRasterizer(alphaBlendPipelineDesc.RasterizerState);
        ID3D12PipelineState* replacementAlphaPipelineState = nullptr;
        hr = d3d12Device->CreateGraphicsPipelineState(&alphaBlendPipelineDesc,
                                                       IID_PPV_ARGS(&replacementAlphaPipelineState));
        require(SUCCEEDED(hr) && replacementAlphaPipelineState, "Replacement alpha pipeline creation failed");
        firedodo_gbuffer_pipeline::configureStraightMaterial(alphaBlendPipelineDesc);
        ID3D12PipelineState* straightMaterialPipelineState = nullptr;
        hr = d3d12Device->CreateGraphicsPipelineState(&alphaBlendPipelineDesc,
            IID_PPV_ARGS(&straightMaterialPipelineState));
        require(SUCCEEDED(hr) && straightMaterialPipelineState, "Straight material pipeline creation failed");


        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.NumDescriptors = 5;
        ID3D12DescriptorHeap* rtvHeap = nullptr;
        hr = d3d12Device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&rtvHeap));
        require(SUCCEEDED(hr) && rtvHeap, "Bump RTV heap creation failed");
        D3D12_DESCRIPTOR_HEAP_DESC srvHeapDesc = {};
        srvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvHeapDesc.NumDescriptors = 20;
        srvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        ID3D12DescriptorHeap* srvHeap = nullptr;
        hr = d3d12Device->CreateDescriptorHeap(&srvHeapDesc, IID_PPV_ARGS(&srvHeap));
        require(SUCCEEDED(hr) && srvHeap, "Bump SRV heap creation failed");

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_CLEAR_VALUE clearValues[5] = {};
        ID3D12Resource* renderTargets[5] = {};
        const DXGI_FORMAT targetFormats[5] = { DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                               DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R32G32_FLOAT,
                                               DXGI_FORMAT_R32_FLOAT };
        auto rtvHandle = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        const UINT rtvStep = d3d12Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for (UINT i = 0; i < 5; ++i)
        {
            D3D12_RESOURCE_DESC targetDesc = {};
            targetDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            targetDesc.Width = width;
            targetDesc.Height = height;
            targetDesc.DepthOrArraySize = 1;
            targetDesc.MipLevels = 1;
            targetDesc.Format = targetFormats[i];
            targetDesc.SampleDesc.Count = 1;
            targetDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            targetDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            clearValues[i].Format = targetFormats[i];
            hr = d3d12Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &targetDesc,
                                                       D3D12_RESOURCE_STATE_RENDER_TARGET, &clearValues[i],
                                                       IID_PPV_ARGS(&renderTargets[i]));
            require(SUCCEEDED(hr) && renderTargets[i], "Bump render-target creation failed");
            d3d12Device->CreateRenderTargetView(renderTargets[i], nullptr, rtvHandle);
            rtvHandle.ptr += rtvStep;
        }

        std::vector<uint8_t> texturePixels(textureSize * textureSize * 4);
        for (UINT y = 0; y < textureSize; ++y)
        {
            for (UINT x = 0; x < textureSize; ++x)
            {
                const uint8_t value = static_cast<uint8_t>(32 + x * 8 + y * 4);
                uint8_t* pixel = texturePixels.data() + (y * textureSize + x) * 4;
                pixel[0] = value;
                pixel[1] = value;
                pixel[2] = value;
                pixel[3] = 255;
            }
        }
        D3D12_RESOURCE_DESC textureDesc = {};
        textureDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        textureDesc.Width = textureSize;
        textureDesc.Height = textureSize;
        textureDesc.DepthOrArraySize = 1;
        textureDesc.MipLevels = 1;
        textureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        textureDesc.SampleDesc.Count = 1;
        textureDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        D3D12_RESOURCE_DESC diffuseTextureDesc = textureDesc;
        diffuseTextureDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        ID3D12Resource* diffuseTexture = nullptr;
        hr = d3d12Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &diffuseTextureDesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&diffuseTexture));
        require(SUCCEEDED(hr) && diffuseTexture, "Bump diffuse texture creation failed");
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT textureFootprint = {};
        UINT textureRows = 0;
        UINT64 textureRowSize = 0;
        UINT64 textureUploadSize = 0;
        d3d12Device->GetCopyableFootprints(&diffuseTextureDesc, 0, 1, 0, &textureFootprint,
                                           &textureRows, &textureRowSize, &textureUploadSize);

        D3D12_HEAP_PROPERTIES uploadHeap = {};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bufferDesc = {};
        bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufferDesc.Width = textureUploadSize;
        bufferDesc.Height = 1;
        bufferDesc.DepthOrArraySize = 1;
        bufferDesc.MipLevels = 1;
        bufferDesc.SampleDesc.Count = 1;
        bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_RESOURCE_DESC parameterDesc = bufferDesc;
        parameterDesc.Width = sizeof(float) * 20;
        ID3D12Resource* textureParameters = nullptr;
        hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &parameterDesc,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&textureParameters));
        require(SUCCEEDED(hr) && textureParameters, "Bump texture-parameter buffer creation failed");
        float flatTextureParameters[20] = { 1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f,
                                            1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f,
                                            1.f, 1.f, 1.f, 0.f };
        void* mappedParameters = nullptr;
        hr = textureParameters->Map(0, nullptr, &mappedParameters);
        require(SUCCEEDED(hr) && mappedParameters, "Bump texture-parameter buffer map failed");
        std::memcpy(mappedParameters, flatTextureParameters, sizeof(flatTextureParameters));
        textureParameters->Unmap(0, nullptr);
        ID3D12Resource* mappedNormalParameters[2] = {};
        const float mappedParameterValues[2][20] = {
            { 1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f,
              1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 0.f },
            { 1.f, 1.f, 0.5f, 0.f, 1.f, 0.f, 1.f, 0.f,
              1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 0.f }
        };
        for (UINT group = 0; group < 2; ++group)
        {
            hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &parameterDesc,
                                                       D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                       IID_PPV_ARGS(&mappedNormalParameters[group]));
            require(SUCCEEDED(hr) && mappedNormalParameters[group],
                    "Normal-map parameter buffer creation failed");
            void* mapped = nullptr;
            hr = mappedNormalParameters[group]->Map(0, nullptr, &mapped);
            require(SUCCEEDED(hr) && mapped, "Normal-map parameter buffer map failed");
            std::memcpy(mapped, mappedParameterValues[group], sizeof(mappedParameterValues[group]));
            mappedNormalParameters[group]->Unmap(0, nullptr);
        }
        ID3D12Resource* textureUpload = nullptr;
        hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&textureUpload));
        require(SUCCEEDED(hr) && textureUpload, "Bump texture upload buffer creation failed");
        uint8_t* mappedUpload = nullptr;
        hr = textureUpload->Map(0, nullptr, reinterpret_cast<void**>(&mappedUpload));
        require(SUCCEEDED(hr) && mappedUpload, "Bump texture upload map failed");
        for (UINT y = 0; y < textureSize; ++y)
        {
            std::memcpy(mappedUpload + textureFootprint.Offset + static_cast<size_t>(y) * textureFootprint.Footprint.RowPitch,
                        texturePixels.data() + static_cast<size_t>(y) * textureSize * 4, textureSize * 4);
        }
        textureUpload->Unmap(0, nullptr);
        std::vector<uint8_t> normalMapPixels(textureSize * textureSize * 4);
        for (UINT y = 0; y < textureSize; ++y)
        {
            for (UINT x = 0; x < textureSize; ++x)
            {
                uint8_t* pixel = normalMapPixels.data() + (y * textureSize + x) * 4;
                const bool positiveX = x < textureSize / 2;
                pixel[0] = positiveX ? 218 : 38;
                pixel[1] = y < textureSize / 2 ? 192 : 64;
                pixel[2] = 218;
                pixel[3] = 255;
            }
        }
        ID3D12Resource* normalTextures[2] = {};
        ID3D12Resource* normalUploads[2] = {};
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT normalTextureFootprints[2] = {};
        for (UINT group = 0; group < 2; ++group)
        {
            hr = d3d12Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &textureDesc,
                                                       D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                       IID_PPV_ARGS(&normalTextures[group]));
            require(SUCCEEDED(hr) && normalTextures[group], "Normal-map texture creation failed");
            UINT rows = 0;
            UINT64 rowSize = 0;
            UINT64 uploadSize = 0;
            d3d12Device->GetCopyableFootprints(&textureDesc, 0, 1, 0, &normalTextureFootprints[group],
                                               &rows, &rowSize, &uploadSize);
            D3D12_RESOURCE_DESC normalUploadDesc = bufferDesc;
            normalUploadDesc.Width = uploadSize;
            hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &normalUploadDesc,
                                                       D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                       IID_PPV_ARGS(&normalUploads[group]));
            require(SUCCEEDED(hr) && normalUploads[group], "Normal-map upload buffer creation failed");
            uint8_t* mappedNormalUpload = nullptr;
            hr = normalUploads[group]->Map(0, nullptr, reinterpret_cast<void**>(&mappedNormalUpload));
            require(SUCCEEDED(hr) && mappedNormalUpload, "Normal-map upload buffer map failed");
            for (UINT y = 0; y < textureSize; ++y)
            {
                std::memcpy(mappedNormalUpload + normalTextureFootprints[group].Offset +
                            static_cast<size_t>(y) * normalTextureFootprints[group].Footprint.RowPitch,
                            normalMapPixels.data() + static_cast<size_t>(y) * textureSize * 4,
                            textureSize * 4);
            }
            normalUploads[group]->Unmap(0, nullptr);
        }
        std::vector<uint8_t> specularMapPixels(textureSize * textureSize * 4);
        for (UINT y = 0; y < textureSize; ++y)
        {
            for (UINT x = 0; x < textureSize; ++x)
            {
                uint8_t* pixel = specularMapPixels.data() + (y * textureSize + x) * 4;
                const bool lowResponse = x < textureSize / 2;
                pixel[0] = pixel[1] = pixel[2] = lowResponse ? 48 : 208;
                pixel[3] = lowResponse ? 64 : 192;
            }
        }
        ID3D12Resource* specularTextures[2] = {};
        ID3D12Resource* specularUploads[2] = {};
        ID3D12Resource* mappedSpecularParameters[2] = {};
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT specularTextureFootprints[2] = {};
        const float specularParameterValues[2][20] = {
            { 1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f,
              1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 1.f, 1.f, 1.f, 0.f },
            { 1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f,
              1.f, 1.f, 0.5f, 0.f, 1.f, 0.f, 1.f, 0.f, 1.f, 1.f, 1.f, 0.f }
        };
        for (UINT group = 0; group < 2; ++group)
        {
            hr = d3d12Device->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &textureDesc,
                                                       D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                       IID_PPV_ARGS(&specularTextures[group]));
            require(SUCCEEDED(hr) && specularTextures[group], "Specular-map texture creation failed");
            UINT rows = 0;
            UINT64 rowSize = 0;
            UINT64 uploadSize = 0;
            d3d12Device->GetCopyableFootprints(&textureDesc, 0, 1, 0, &specularTextureFootprints[group],
                                               &rows, &rowSize, &uploadSize);
            D3D12_RESOURCE_DESC specularUploadDesc = bufferDesc;
            specularUploadDesc.Width = uploadSize;
            hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &specularUploadDesc,
                                                       D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                       IID_PPV_ARGS(&specularUploads[group]));
            require(SUCCEEDED(hr) && specularUploads[group], "Specular-map upload buffer creation failed");
            uint8_t* mappedSpecularUpload = nullptr;
            hr = specularUploads[group]->Map(0, nullptr, reinterpret_cast<void**>(&mappedSpecularUpload));
            require(SUCCEEDED(hr) && mappedSpecularUpload, "Specular-map upload buffer map failed");
            for (UINT y = 0; y < textureSize; ++y)
            {
                std::memcpy(mappedSpecularUpload + specularTextureFootprints[group].Offset +
                            static_cast<size_t>(y) * specularTextureFootprints[group].Footprint.RowPitch,
                            specularMapPixels.data() + static_cast<size_t>(y) * textureSize * 4,
                            textureSize * 4);
            }
            specularUploads[group]->Unmap(0, nullptr);
            hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &parameterDesc,
                                                       D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                       IID_PPV_ARGS(&mappedSpecularParameters[group]));
            require(SUCCEEDED(hr) && mappedSpecularParameters[group],
                    "Specular-map parameter buffer creation failed");
            void* mapped = nullptr;
            hr = mappedSpecularParameters[group]->Map(0, nullptr, &mapped);
            require(SUCCEEDED(hr) && mapped, "Specular-map parameter buffer map failed");
            std::memcpy(mapped, specularParameterValues[group], sizeof(specularParameterValues[group]));
            mappedSpecularParameters[group]->Unmap(0, nullptr);
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Texture2D.MipLevels = 1;
        D3D12_SHADER_RESOURCE_VIEW_DESC linearSrvDesc = srvDesc;
        linearSrvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        auto srvHandle = srvHeap->GetCPUDescriptorHandleForHeapStart();
        const UINT srvStep = d3d12Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        d3d12Device->CreateShaderResourceView(diffuseTexture, &srvDesc, srvHandle);
        srvHandle.ptr += srvStep;
        d3d12Device->CreateShaderResourceView(diffuseTexture, &srvDesc, srvHandle);
        srvHandle.ptr += srvStep;
        D3D12_SHADER_RESOURCE_VIEW_DESC parameterSrv = {};
        parameterSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        parameterSrv.Format = DXGI_FORMAT_UNKNOWN;
        parameterSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        parameterSrv.Buffer.StructureByteStride = sizeof(float) * 4;
        parameterSrv.Buffer.NumElements = 5;
        d3d12Device->CreateShaderResourceView(textureParameters, &parameterSrv, srvHandle);
        srvHandle.ptr += srvStep;
        d3d12Device->CreateShaderResourceView(diffuseTexture, &srvDesc, srvHandle);
        srvHandle.ptr += srvStep;
        for (UINT group = 0; group < 2; ++group)
        {
            d3d12Device->CreateShaderResourceView(diffuseTexture, &srvDesc, srvHandle);
            srvHandle.ptr += srvStep;
            d3d12Device->CreateShaderResourceView(normalTextures[group], &linearSrvDesc, srvHandle);
            srvHandle.ptr += srvStep;
            d3d12Device->CreateShaderResourceView(mappedNormalParameters[group], &parameterSrv, srvHandle);
            srvHandle.ptr += srvStep;
            d3d12Device->CreateShaderResourceView(diffuseTexture, &srvDesc, srvHandle);
            srvHandle.ptr += srvStep;
        }
        for (UINT group = 0; group < 2; ++group)
        {
            d3d12Device->CreateShaderResourceView(diffuseTexture, &srvDesc, srvHandle);
            srvHandle.ptr += srvStep;
            d3d12Device->CreateShaderResourceView(diffuseTexture, &srvDesc, srvHandle);
            srvHandle.ptr += srvStep;
            d3d12Device->CreateShaderResourceView(mappedSpecularParameters[group], &parameterSrv, srvHandle);
            srvHandle.ptr += srvStep;
            d3d12Device->CreateShaderResourceView(specularTextures[group], &linearSrvDesc, srvHandle);
            srvHandle.ptr += srvStep;
        }

        using Vertex = firedodo_preflight_test::Vertex;
        std::vector<Vertex> vertices = {
            { { -1.f, -1.f, 0.f }, { 0.f, 1.f }, { 0.f, 1.f }, { 0.f, 1.f } },
            { { -1.f,  3.f, 0.f }, { 0.f, -1.f }, { 0.f, -1.f }, { 0.f, -1.f } },
            { {  3.f, -1.f, 0.f }, { 2.f, 1.f }, { 2.f, 1.f }, { 2.f, 1.f } }
        };
        const auto rawPreflight = firedodo_preflight_test::cubes(false);
        const auto commonPreflight = firedodo_preflight_test::cubes(true);
        vertices.insert(vertices.end(), rawPreflight.begin(), rawPreflight.end());
        vertices.insert(vertices.end(), commonPreflight.begin(), commonPreflight.end());
        D3D12_RESOURCE_DESC vertexDesc = bufferDesc;
        vertexDesc.Width = vertices.size() * sizeof(Vertex);
        ID3D12Resource* vertexBuffer = nullptr;
        hr = d3d12Device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &vertexDesc,
                                                   D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                   IID_PPV_ARGS(&vertexBuffer));
        require(SUCCEEDED(hr) && vertexBuffer, "Bump vertex buffer creation failed");
        void* mappedVertices = nullptr;
        hr = vertexBuffer->Map(0, nullptr, &mappedVertices);
        require(SUCCEEDED(hr) && mappedVertices, "Bump vertex buffer map failed");
        std::memcpy(mappedVertices, vertices.data(), vertices.size() * sizeof(Vertex));
        vertexBuffer->Unmap(0, nullptr);
        D3D12_VERTEX_BUFFER_VIEW vertexView = {};
        vertexView.BufferLocation = vertexBuffer->GetGPUVirtualAddress();
        vertexView.SizeInBytes = static_cast<UINT>(vertices.size() * sizeof(Vertex));
        vertexView.StrideInBytes = sizeof(Vertex);

        D3D12_RESOURCE_DESC normalDesc = renderTargets[1]->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT normalFootprint = {};
        UINT normalRows = 0;
        UINT64 normalRowSize = 0;
        UINT64 normalReadbackSize = 0;
        d3d12Device->GetCopyableFootprints(&normalDesc, 0, 1, 0, &normalFootprint,
                                           &normalRows, &normalRowSize, &normalReadbackSize);
        D3D12_HEAP_PROPERTIES readbackHeap = {};
        readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC readbackDesc = bufferDesc;
        readbackDesc.Width = normalReadbackSize;
        ID3D12Resource* normalReadback = nullptr;
        hr = d3d12Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &readbackDesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&normalReadback));
        require(SUCCEEDED(hr) && normalReadback, "Bump normal readback creation failed");
        ID3D12Resource* materialReadback = nullptr;
        hr = d3d12Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &readbackDesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&materialReadback));
        require(SUCCEEDED(hr) && materialReadback, "Specular material readback creation failed");
        ID3D12Resource* albedoReadback = nullptr;
        hr = d3d12Device->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &readbackDesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&albedoReadback));
        require(SUCCEEDED(hr) && albedoReadback, "Alpha-blend albedo readback creation failed");

        float constants[63] = {};
        constants[0] = constants[5] = constants[10] = constants[15] = 1.f;
        constants[16] = constants[17] = constants[18] = constants[19] = 1.f;
        constants[24] = constants[25] = 1.f;
        constants[28] = 1.f;
        constants[30] = 0.f;
        constants[31] = 1.f;
        constants[32] = constants[37] = constants[42] = constants[47] = 1.f;
        constants[60] = constants[61] = constants[62] = 1.f;

        hr = commandAllocator->Reset();
        require(SUCCEEDED(hr), "Bump command allocator reset failed");
        hr = commandList->Reset(commandAllocator, pipelineState);
        require(SUCCEEDED(hr), "Bump command list reset failed");
        D3D12_TEXTURE_COPY_LOCATION textureSource = {};
        textureSource.pResource = textureUpload;
        textureSource.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        textureSource.PlacedFootprint = textureFootprint;
        D3D12_TEXTURE_COPY_LOCATION textureDestination = {};
        textureDestination.pResource = diffuseTexture;
        textureDestination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        commandList->CopyTextureRegion(&textureDestination, 0, 0, 0, &textureSource, nullptr);
        D3D12_RESOURCE_BARRIER textureBarrier = {};
        textureBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        textureBarrier.Transition.pResource = diffuseTexture;
        textureBarrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        textureBarrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        textureBarrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        commandList->ResourceBarrier(1, &textureBarrier);
        for (UINT group = 0; group < 2; ++group)
        {
            D3D12_TEXTURE_COPY_LOCATION normalTextureSource = {};
            normalTextureSource.pResource = normalUploads[group];
            normalTextureSource.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            normalTextureSource.PlacedFootprint = normalTextureFootprints[group];
            D3D12_TEXTURE_COPY_LOCATION normalTextureDestination = {};
            normalTextureDestination.pResource = normalTextures[group];
            normalTextureDestination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            commandList->CopyTextureRegion(&normalTextureDestination, 0, 0, 0,
                                           &normalTextureSource, nullptr);
            D3D12_RESOURCE_BARRIER normalTextureBarrier = textureBarrier;
            normalTextureBarrier.Transition.pResource = normalTextures[group];
            commandList->ResourceBarrier(1, &normalTextureBarrier);
        }
        for (UINT group = 0; group < 2; ++group)
        {
            D3D12_TEXTURE_COPY_LOCATION specularTextureSource = {};
            specularTextureSource.pResource = specularUploads[group];
            specularTextureSource.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            specularTextureSource.PlacedFootprint = specularTextureFootprints[group];
            D3D12_TEXTURE_COPY_LOCATION specularTextureDestination = {};
            specularTextureDestination.pResource = specularTextures[group];
            specularTextureDestination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            commandList->CopyTextureRegion(&specularTextureDestination, 0, 0, 0,
                                           &specularTextureSource, nullptr);
            D3D12_RESOURCE_BARRIER specularTextureBarrier = textureBarrier;
            specularTextureBarrier.Transition.pResource = specularTextures[group];
            commandList->ResourceBarrier(1, &specularTextureBarrier);
        }

        commandList->SetGraphicsRootSignature(rootSignature);
        ID3D12DescriptorHeap* heaps[] = { srvHeap };
        commandList->SetDescriptorHeaps(1, heaps);
        commandList->SetGraphicsRootDescriptorTable(1, srvHeap->GetGPUDescriptorHandleForHeapStart());
        commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commandList->IASetVertexBuffers(0, 1, &vertexView);
        D3D12_CPU_DESCRIPTOR_HANDLE targetHandles[5] = {};
        targetHandles[0] = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 1; i < 5; ++i) targetHandles[i].ptr = targetHandles[i - 1].ptr + rtvStep;
        commandList->OMSetRenderTargets(5, targetHandles, FALSE, nullptr);
        const float clearColor[4] = {};
        for (UINT i = 0; i < 4; ++i) commandList->ClearRenderTargetView(targetHandles[i], clearColor, 0, nullptr);
        const float clearDepthTarget[4] = { 1.f, 0.f, 0.f, 0.f };
        commandList->ClearRenderTargetView(targetHandles[4], clearDepthTarget, 0, nullptr);
        for (UINT mode = 0; mode < 2; ++mode)
        {
            constants[23] = static_cast<float>(mode + 1);
            commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
            D3D12_VIEWPORT viewport = { 0.f, static_cast<float>(mode * 16), 16.f, 16.f, 0.f, 1.f };
            D3D12_RECT scissor = { 0, static_cast<LONG>(mode * 16), 16, static_cast<LONG>((mode + 1) * 16) };
            commandList->RSSetViewports(1, &viewport);
            commandList->RSSetScissorRects(1, &scissor);
            commandList->DrawInstanced(3, 1, 0, 0);
        }
        for (UINT group = 0; group < 2; ++group)
        {
            constants[23] = 18.f;
            commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
            auto mappedHandle = srvHeap->GetGPUDescriptorHandleForHeapStart();
            mappedHandle.ptr += static_cast<UINT64>((group + 1) * 4) * srvStep;
            commandList->SetGraphicsRootDescriptorTable(1, mappedHandle);
            const UINT tile = group + 2;
            D3D12_VIEWPORT viewport = { 0.f, static_cast<float>(tile * 16), 16.f, 16.f, 0.f, 1.f };
            D3D12_RECT scissor = { 0, static_cast<LONG>(tile * 16), 16, static_cast<LONG>((tile + 1) * 16) };
            commandList->RSSetViewports(1, &viewport);
            commandList->RSSetScissorRects(1, &scissor);
            commandList->DrawInstanced(3, 1, 0, 0);
        }
        for (UINT group = 0; group < 2; ++group)
        {
            constants[20] = 1.f;
            constants[21] = 1.f;
            constants[23] = 0.f;
            commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
            auto mappedHandle = srvHeap->GetGPUDescriptorHandleForHeapStart();
            mappedHandle.ptr += static_cast<UINT64>((group + 3) * 4) * srvStep;
            commandList->SetGraphicsRootDescriptorTable(1, mappedHandle);
            const UINT tile = group + 4;
            D3D12_VIEWPORT viewport = { 0.f, static_cast<float>(tile * 16), 16.f, 16.f, 0.f, 1.f };
            D3D12_RECT scissor = { 0, static_cast<LONG>(tile * 16), 16, static_cast<LONG>((tile + 1) * 16) };
            commandList->RSSetViewports(1, &viewport);
            commandList->RSSetScissorRects(1, &scissor);
            commandList->DrawInstanced(3, 1, 0, 0);
        }
        commandList->SetPipelineState(alphaBlendPipelineState);
        commandList->SetGraphicsRootDescriptorTable(1, srvHeap->GetGPUDescriptorHandleForHeapStart());
        constants[20] = constants[21] = 0.f;
        constants[22] = 1.f / 255.f;
        constants[23] = 0.f;
        constants[16] = 1.f; constants[17] = 0.f; constants[18] = 0.f; constants[19] = 0.5f;
        commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
        const D3D12_VIEWPORT alphaViewport = { 0.f, 96.f, 16.f, 16.f, 0.f, 1.f };
        const D3D12_RECT alphaScissor = { 0, 96, 16, 112 };
        commandList->RSSetViewports(1, &alphaViewport);
        commandList->RSSetScissorRects(1, &alphaScissor);
        commandList->DrawInstanced(3, 1, 0, 0);
        constants[16] = 0.f; constants[17] = 1.f;
        commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
        commandList->DrawInstanced(3, 1, 0, 0);

        // Exercise the live camera path with rotation, translation and w=2,
        // rather than only the identity matrix used by the material fixtures.
        const float transformedClip[16] = {
            0,.25f,0,0, -.25f,0,0,0, 0,0,1,0, .25f,-.25f,0,2
        };
        memcpy(constants, transformedClip, sizeof(transformedClip));
        constants[30] = 1.f; // Same GL depth remap / baked UV path as live rendering.
        commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
        const D3D12_VIEWPORT placementViewport = { 0.f, 112.f, 16.f, 16.f, 0.f, 1.f };
        const D3D12_RECT placementScissor = { 0, 112, 16, 128 };
        commandList->RSSetViewports(1, &placementViewport);
        commandList->RSSetScissorRects(1, &placementScissor);
        commandList->DrawInstanced(3, 1, 0, 0);

        // The fixture vertices are clockwise in GL clip XY. Reflect X for a
        // front-facing (CCW) copy, then use the original back-facing order.
        // Both use the exact live shader and replacement rasterizer policy.
        commandList->SetPipelineState(replacementAlphaPipelineState);
        for (UINT side = 0; side < 2; ++side)
        {
            memset(constants, 0, 16 * sizeof(float));
            constants[0] = side == 0 ? -1.f : 1.f;
            constants[5] = constants[10] = constants[15] = 1.f;
            commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
            const D3D12_VIEWPORT faceViewport = { 0.f, static_cast<float>(128 + side * 16),
                                                  16.f, 16.f, 0.f, 1.f };
            const D3D12_RECT faceScissor = { 0, static_cast<LONG>(128 + side * 16),
                                           16, static_cast<LONG>(144 + side * 16) };
            commandList->RSSetViewports(1, &faceViewport);
            commandList->RSSetScissorRects(1, &faceScissor);
            commandList->DrawInstanced(3, 1, 0, 0);
        }

        // Exact runtime HLSL and vertex stride: raw mixed bases must reproduce
        // the empty diagnostic, while the common-space copy restores pixels.
        commandList->SetPipelineState(pipelineState);
        commandList->SetGraphicsRootDescriptorTable(1, srvHeap->GetGPUDescriptorHandleForHeapStart());
        constants[16] = constants[17] = constants[18] = constants[19] = 1.f;
        constants[22] = constants[23] = constants[30] = 0.f;
        for (UINT variant = 0; variant < 2; ++variant)
        {
            const auto projection = firedodo_gbuffer::projection(variant ? commonPreflight : rawPreflight);
            const auto previous = firedodo_gbuffer::staticPreviousProjection(projection);
            memcpy(constants, projection.data(), sizeof(float) * 16);
            memcpy(constants + 48, previous.data(), sizeof(float) * 12);
            commandList->SetGraphicsRoot32BitConstants(0, 63, constants, 0);
            const LONG top = 160 + variant * 64;
            const D3D12_VIEWPORT preflightViewport = {0.f, static_cast<float>(top), 64.f, 64.f, 0.f, 1.f};
            const D3D12_RECT preflightScissor = {0, top, 64, top + 64};
            commandList->RSSetViewports(1, &preflightViewport);
            commandList->RSSetScissorRects(1, &preflightScissor);
            commandList->DrawInstanced(72, 1, 3 + variant * 72, 0);
        }

        D3D12_RESOURCE_BARRIER readbackBarriers[3] = {};
        for (UINT target = 0; target < 3; ++target)
        {
            readbackBarriers[target].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            readbackBarriers[target].Transition.pResource = renderTargets[target];
            readbackBarriers[target].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            readbackBarriers[target].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            readbackBarriers[target].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        }
        commandList->ResourceBarrier(3, readbackBarriers);
        D3D12_TEXTURE_COPY_LOCATION albedoSource = {};
        albedoSource.pResource = renderTargets[0];
        albedoSource.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION albedoDestination = {};
        albedoDestination.pResource = albedoReadback;
        albedoDestination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        albedoDestination.PlacedFootprint = normalFootprint;
        commandList->CopyTextureRegion(&albedoDestination, 0, 0, 0, &albedoSource, nullptr);
        D3D12_TEXTURE_COPY_LOCATION normalSource = {};
        normalSource.pResource = renderTargets[1];
        normalSource.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION normalDestination = {};
        normalDestination.pResource = normalReadback;
        normalDestination.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        normalDestination.PlacedFootprint = normalFootprint;
        commandList->CopyTextureRegion(&normalDestination, 0, 0, 0, &normalSource, nullptr);
        D3D12_TEXTURE_COPY_LOCATION materialSource = normalSource;
        materialSource.pResource = renderTargets[2];
        D3D12_TEXTURE_COPY_LOCATION materialDestination = normalDestination;
        materialDestination.pResource = materialReadback;
        commandList->CopyTextureRegion(&materialDestination, 0, 0, 0, &materialSource, nullptr);
        hr = commandList->Close();
        require(SUCCEEDED(hr), "Bump command list close failed");
        ID3D12CommandList* bumpLists[] = { commandList };
        commandQueue->ExecuteCommandLists(1, bumpLists);
        constexpr uint64_t bumpFenceValue = 400;
        hr = commandQueue->Signal(d3d12Fence, bumpFenceValue);
        require(SUCCEEDED(hr), "Bump execution fence signal failed");
        hr = d3d12Fence->SetEventOnCompletion(bumpFenceValue, fenceEvent);
        require(SUCCEEDED(hr) && WaitForSingleObject(fenceEvent, 5000) == WAIT_OBJECT_0,
                "Bump execution fence wait timed out");

        uint8_t* mappedNormals = nullptr;
        D3D12_RANGE normalRange = { 0, static_cast<SIZE_T>(normalReadbackSize) };
        hr = normalReadback->Map(0, &normalRange, reinterpret_cast<void**>(&mappedNormals));
        require(SUCCEEDED(hr) && mappedNormals, "Bump normal readback map failed");
        const uint8_t* brightness = mappedNormals + normalFootprint.Offset + 8 * normalFootprint.Footprint.RowPitch + 8 * 4;
        const uint8_t* darkness = mappedNormals + normalFootprint.Offset + 24 * normalFootprint.Footprint.RowPitch + 8 * 4;
        const int brightnessX = static_cast<int>(brightness[0]) - 128;
        const int brightnessY = static_cast<int>(brightness[1]) - 128;
        const int darknessX = static_cast<int>(darkness[0]) - 128;
        const int darknessY = static_cast<int>(darkness[1]) - 128;
        const bool oppositeX = brightnessX * darknessX < 0 && std::abs(brightnessX - darknessX) >= 8;
        const bool oppositeY = brightnessY * darknessY < 0 && std::abs(brightnessY - darknessY) >= 8;
        require(brightness[3] == 255 && darkness[3] == 255,
                "Bump shader did not write covered normal pixels");
        require(oppositeX || oppositeY,
                "Brightness and Darkness did not produce opposite normal perturbations");
        std::cout << "    Brightness normal RGBA: " << static_cast<UINT>(brightness[0]) << ","
                  << static_cast<UINT>(brightness[1]) << "," << static_cast<UINT>(brightness[2]) << ","
                  << static_cast<UINT>(brightness[3]) << std::endl;
        std::cout << "    Darkness normal RGBA: " << static_cast<UINT>(darkness[0]) << ","
                  << static_cast<UINT>(darkness[1]) << "," << static_cast<UINT>(darkness[2]) << ","
                  << static_cast<UINT>(darkness[3]) << std::endl;
        const uint8_t* normalIdentity = mappedNormals + normalFootprint.Offset +
                                        40 * normalFootprint.Footprint.RowPitch + 8 * 4;
        const uint8_t* normalOffset = mappedNormals + normalFootprint.Offset +
                                      56 * normalFootprint.Footprint.RowPitch + 8 * 4;
        require(normalIdentity[3] == 255 && normalOffset[3] == 255,
                "Per-material normal-map draws did not cover their validation pixels");
        require(normalIdentity[0] < 80 && normalOffset[0] > 175 &&
                normalIdentity[2] > 175 && normalOffset[2] > 175,
                "Per-material normal SRVs or normal UV offsets produced incorrect normals");
        std::cout << "    Normal group 0 (identity UV) RGBA: "
                  << static_cast<UINT>(normalIdentity[0]) << "," << static_cast<UINT>(normalIdentity[1]) << ","
                  << static_cast<UINT>(normalIdentity[2]) << "," << static_cast<UINT>(normalIdentity[3]) << std::endl;
        std::cout << "    Normal group 1 (U offset 0.5) RGBA: "
                  << static_cast<UINT>(normalOffset[0]) << "," << static_cast<UINT>(normalOffset[1]) << ","
                  << static_cast<UINT>(normalOffset[2]) << "," << static_cast<UINT>(normalOffset[3]) << std::endl;
        normalReadback->Unmap(0, nullptr);

        uint8_t* mappedMaterials = nullptr;
        hr = materialReadback->Map(0, &normalRange, reinterpret_cast<void**>(&mappedMaterials));
        require(SUCCEEDED(hr) && mappedMaterials, "Specular material readback map failed");
        const uint8_t* specularIdentity = mappedMaterials + normalFootprint.Offset +
                                          72 * normalFootprint.Footprint.RowPitch + 8 * 4;
        const uint8_t* specularOffset = mappedMaterials + normalFootprint.Offset +
                                        88 * normalFootprint.Footprint.RowPitch + 8 * 4;
        const UINT lowSpecular = std::min<UINT>(specularIdentity[0], specularOffset[0]);
        const UINT highSpecular = std::max<UINT>(specularIdentity[0], specularOffset[0]);
        const UINT lowEnvironment = std::min<UINT>(specularIdentity[1], specularOffset[1]);
        const UINT highEnvironment = std::max<UINT>(specularIdentity[1], specularOffset[1]);
        require(lowSpecular < 96 && highSpecular > 160 &&
                lowEnvironment < 96 && highEnvironment > 160,
                "Per-material specular SRVs or specular UV offsets produced incorrect material response");
        require(specularIdentity[2] == 0 && specularOffset[2] == 0 &&
                specularIdentity[3] == 8 && specularOffset[3] == 8,
                "Specular-map sampling corrupted material flags or bump transport");
        std::cout << "    Specular group 0 (identity UV) RGBA: "
                  << static_cast<UINT>(specularIdentity[0]) << "," << static_cast<UINT>(specularIdentity[1]) << ","
                  << static_cast<UINT>(specularIdentity[2]) << "," << static_cast<UINT>(specularIdentity[3]) << std::endl;
        std::cout << "    Specular group 1 (U offset 0.5) RGBA: "
                  << static_cast<UINT>(specularOffset[0]) << "," << static_cast<UINT>(specularOffset[1]) << ","
                  << static_cast<UINT>(specularOffset[2]) << "," << static_cast<UINT>(specularOffset[3]) << std::endl;
        materialReadback->Unmap(0, nullptr);

        uint8_t* mappedAlbedo = nullptr;
        hr = albedoReadback->Map(0, &normalRange, reinterpret_cast<void**>(&mappedAlbedo));
        require(SUCCEEDED(hr) && mappedAlbedo, "Alpha-blend albedo readback map failed");
        const uint8_t* blended = mappedAlbedo + normalFootprint.Offset +
                                 104 * normalFootprint.Footprint.RowPitch + 8 * 4;
        const uint8_t* srgbDecoded = mappedAlbedo + normalFootprint.Offset +
                                     8 * normalFootprint.Footprint.RowPitch + 8 * 4;
        require(srgbDecoded[0] >= 53 && srgbDecoded[0] <= 57 &&
                srgbDecoded[1] == srgbDecoded[0] && srgbDecoded[2] == srgbDecoded[0] &&
                srgbDecoded[3] == 255,
                "Diffuse SRV did not decode sRGB texels before writing linear G-buffer albedo");
        std::cout << "    sRGB diffuse 128 -> linear UNORM: "
                  << static_cast<UINT>(srgbDecoded[0]) << std::endl;
        require(blended[0] > 0 && blended[1] > blended[0] && blended[1] >= blended[0] * 3 / 2 &&
                blended[2] == 0 && blended[3] >= 190 && blended[3] <= 192,
                "Two-layer alpha blend did not produce the expected source-over color and coverage");
        std::cout << "    Alpha blend (red 0.5 then green 0.5) RGBA: "
                  << static_cast<UINT>(blended[0]) << "," << static_cast<UINT>(blended[1]) << ","
                  << static_cast<UINT>(blended[2]) << "," << static_cast<UINT>(blended[3]) << std::endl;
        UINT placementPixels = 0;
        for (UINT y = 112; y < 128; ++y) for (UINT x = 0; x < 16; ++x)
        {
            const uint8_t alpha = mappedAlbedo[normalFootprint.Offset +
                y * normalFootprint.Footprint.RowPitch + x * 4 + 3];
            if (!alpha) continue;
            ++placementPixels;
            require(x >= 6 && x < 10 && y >= 118 && y < 122,
                    "Live HLSL transformed pixels escaped the analytically projected triangle bounds");
        }
        require(placementPixels >= 6 && placementPixels <= 10,
                "Live HLSL transformed triangle has incorrect coverage or homogeneous division");
        std::cout << "  [PASS] Test 12: Live HLSL Rotated/Translated Perspective Raster Placement ("
                  << placementPixels << " pixels)" << std::endl;
        UINT frontPixels = 0, backPixels = 0;
        for (UINT y = 128; y < 160; ++y) for (UINT x = 0; x < 16; ++x)
        {
            const uint8_t alpha = mappedAlbedo[normalFootprint.Offset +
                y * normalFootprint.Footprint.RowPitch + x * 4 + 3];
            if (y < 144)
            {
                if (alpha) ++frontPixels;
                require(alpha >= 127 && alpha <= 128, "front-facing 50% alpha must preserve coverage");
            }
            else if (alpha) ++backPixels;
        }
        require(frontPixels == 256 && backPixels == 0,
                "replacement alpha must keep GL-CCW fronts and discard backs");
        std::cout << "  [PASS] Test 13: Replacement Alpha Front/Back Culling ("
                  << frontPixels << " front pixels, " << backPixels << " back pixels)" << std::endl;
        UINT preflightPixels[2] = {};
        const auto preflightReference = firedodo_preflight_test::reference(commonPreflight,
            firedodo_gbuffer::projection(commonPreflight));
        UINT referencePixels = 0;
        for (UINT variant = 0; variant < 2; ++variant)
            for (UINT pixel = 0; pixel < 64 * 64; ++pixel)
            {
                const UINT row = 160 + variant * 64 + pixel / 64;
                const auto alpha = mappedAlbedo[normalFootprint.Offset +
                    row * normalFootprint.Footprint.RowPitch + (pixel % 64) * 4 + 3];
                if (alpha) ++preflightPixels[variant];
                const auto& sample = preflightReference[pixel];
                if (variant && sample.group >= 0)
                {
                    ++referencePixels;
                    if (sample.interior && !sample.ambiguous)
                        require(alpha == 255, "common-space GPU preflight lost a CPU interior sample");
                }
            }
        require(preflightPixels[0] == 0, "raw mixed-space GPU negative control must have zero coverage");
        require(preflightPixels[1] > 1000 &&
                std::abs(static_cast<int>(preflightPixels[1]) - static_cast<int>(referencePixels)) <= 4,
                "common-space GPU preflight coverage must match the CPU reference");
        std::cout << "  [PASS] Test 14: Mixed-Space Preflight (raw=" << preflightPixels[0]
                  << ", corrected=" << preflightPixels[1] << ", CPU=" << referencePixels << ")" << std::endl;
        albedoReadback->Unmap(0, nullptr);

#ifdef FIREDODO_MIXED_IMAGE_TEST
        firedodo_mixed_test::run(d3d12Device, commandQueue, rootSignature,
                                 replacementAlphaPipelineState, srvHeap, straightMaterialPipelineState,
                                 skyReplay?argv[2]:nullptr,starReplay?argv[2]:nullptr);
#endif

        SafeRelease(albedoReadback);
        SafeRelease(materialReadback);
        SafeRelease(normalReadback);
        SafeRelease(vertexBuffer);
        SafeRelease(textureParameters);
        for (UINT group = 0; group < 2; ++group)
        {
            SafeRelease(mappedNormalParameters[group]);
            SafeRelease(normalUploads[group]);
            SafeRelease(normalTextures[group]);
            SafeRelease(mappedSpecularParameters[group]);
            SafeRelease(specularUploads[group]);
            SafeRelease(specularTextures[group]);
        }
        SafeRelease(textureUpload);
        SafeRelease(diffuseTexture);
        for (UINT i = 0; i < 5; ++i) SafeRelease(renderTargets[i]);
        SafeRelease(srvHeap);
        SafeRelease(rtvHeap);
        SafeRelease(alphaBlendPipelineState);
        SafeRelease(replacementAlphaPipelineState);
        SafeRelease(straightMaterialPipelineState);
        SafeRelease(pipelineState);
        SafeRelease(rootSignature);
        SafeRelease(rootBlob);
        SafeRelease(pixelShader);
        SafeRelease(vertexShader);
    }
    std::cout << "  [PASS] Test 8: Exact Runtime Brightness/Darkness Normal Perturbation" << std::endl;
    std::cout << "  [PASS] Test 9: Per-Material Normal Texture/SRV & UV Transform" << std::endl;
    std::cout << "  [PASS] Test 10: Per-Material Specular Texture/SRV & UV Transform" << std::endl;
        std::cout << "  [PASS] Test 11: sRGB Diffuse Decode & Two-Layer Alpha Blend Source-Over Composition" << std::endl;

    // Cleanup
    SafeRelease(d3d11Context4);
    SafeRelease(d3d11Device5);
    SafeRelease(d3d11Context);
    SafeRelease(d3d11Device);

    CloseHandle(fenceEvent);
    SafeRelease(d3d12Fence);
    SafeRelease(commandList);
    SafeRelease(commandAllocator);
    SafeRelease(commandQueue);
    SafeRelease(d3d12Device);
    SafeRelease(chosenAdapter);
    SafeRelease(dxgiFactory);

    std::cout << "\nAll Firedodo D3D12 Headless GPU Tests PASSED successfully!" << std::endl;
    return 0;
}
