// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_vertex_probe.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <cstring>

namespace firedodo_native
{
struct NativeWaterVertexOutput
{
    std::array<float,4> clip{}; // D3D pre-raster clip space, NOT GL depth
    std::array<float,3> reference{};
    std::array<float,2> bigWave{};
    std::array<float,4> littleWave{};
};
static_assert(sizeof(NativeWaterVertexOutput)==13*sizeof(float),"native water SO stride");
inline std::array<float,6> nativeWaterVertexWaveCoordinates(const NativeWaterVertexOutput& value)
{
    return {{value.bigWave[0],value.bigWave[1],value.littleWave[0],value.littleWave[1],
        value.littleWave[2],value.littleWave[3]}};
}
inline bool validNativeWaterVertexOutput(const std::vector<NativeWaterVertexOutput>& values,
    std::size_t expected,std::uint64_t filled,std::uint64_t written,std::uint64_t needed)
{
    if(!expected || expected>waterVertexProbeBound || expected%3 || values.size()!=expected ||
       filled!=expected*sizeof(NativeWaterVertexOutput) || written!=expected/3 || needed!=written) return false;
    for(const auto& value:values) {
        for(float c:value.clip) if(!std::isfinite(c)) return false;
        for(float c:value.reference) if(!std::isfinite(c)) return false;
        for(float c:value.bigWave) if(!std::isfinite(c)) return false;
        for(float c:value.littleWave) if(!std::isfinite(c)) return false;
    }
    return true;
}
// Owner lives with WaterRenderer until its queue has retired, including timeout
// or signal failure. Buffer/counter/query reads are never published before wait.
class NativeWaterVertexOutputBuffer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mData,mCounter,mZero,mReadback;
    Com<ID3D12QueryHeap> mQuery;
    std::size_t mCount=0;
public:
    HRESULT create(ID3D12Device* device,std::size_t count)
    {
        if(!device || !count || count%3 || count>waterVertexProbeBound) return E_INVALIDARG;
        NativeWaterVertexOutputBuffer candidate;
        const auto buffer=[&](UINT64 bytes,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state,Com<ID3D12Resource>& resource) {
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=type;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            return device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&resource)); };
        const UINT64 bytes=count*sizeof(NativeWaterVertexOutput);
        HRESULT hr=buffer(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_STREAM_OUT,candidate.mData);
        if(SUCCEEDED(hr)) hr=buffer(8,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST,candidate.mCounter);
        if(SUCCEEDED(hr)) hr=buffer(8,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ,candidate.mZero);
        if(SUCCEEDED(hr)) hr=buffer(((bytes+7)&~UINT64(7))+8+sizeof(D3D12_QUERY_DATA_SO_STATISTICS),D3D12_HEAP_TYPE_READBACK,
            D3D12_RESOURCE_STATE_COPY_DEST,candidate.mReadback);
        if(FAILED(hr)) return hr;
        D3D12_QUERY_HEAP_DESC query={}; query.Type=D3D12_QUERY_HEAP_TYPE_SO_STATISTICS; query.Count=1;
        hr=device->CreateQueryHeap(&query,IID_PPV_ARGS(&candidate.mQuery)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        hr=candidate.mZero->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memset(mapped,0,8); D3D12_RANGE written={0,8}; candidate.mZero->Unmap(0,&written);
        candidate.mCount=count; *this=std::move(candidate); return S_OK;
    }
    void begin(ID3D12GraphicsCommandList* list)
    {
        list->CopyBufferRegion(mCounter.Get(),0,mZero.Get(),0,8);
        transition(list,mCounter.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_STREAM_OUT);
        D3D12_STREAM_OUTPUT_BUFFER_VIEW view={mData->GetGPUVirtualAddress(),mCount*sizeof(NativeWaterVertexOutput),mCounter->GetGPUVirtualAddress()};
        list->SOSetTargets(0,1,&view); list->BeginQuery(mQuery.Get(),D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0,0);
    }
    void end(ID3D12GraphicsCommandList* list)
    {
        list->EndQuery(mQuery.Get(),D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0,0); list->SOSetTargets(0,0,nullptr);
        transition(list,mData.Get(),D3D12_RESOURCE_STATE_STREAM_OUT,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list,mCounter.Get(),D3D12_RESOURCE_STATE_STREAM_OUT,D3D12_RESOURCE_STATE_COPY_SOURCE);
        const UINT64 bytes=mCount*sizeof(NativeWaterVertexOutput);
        const UINT64 trailer=(bytes+7)&~UINT64(7);
        list->CopyBufferRegion(mReadback.Get(),0,mData.Get(),0,bytes);
        list->CopyBufferRegion(mReadback.Get(),trailer,mCounter.Get(),0,8);
        list->ResolveQueryData(mQuery.Get(),D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0,0,1,mReadback.Get(),trailer+8);
    }
    HRESULT copy(std::vector<NativeWaterVertexOutput>& output) const
    {
        output.clear(); if(!mReadback || !mCount) return E_UNEXPECTED;
        const SIZE_T bytes=mCount*sizeof(NativeWaterVertexOutput);
        const SIZE_T trailer=(bytes+7)&~SIZE_T(7);
        D3D12_RANGE range={0,trailer+8+sizeof(D3D12_QUERY_DATA_SO_STATISTICS)}; void* mapped=nullptr;
        HRESULT hr=mReadback->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        std::uint64_t filled=0; D3D12_QUERY_DATA_SO_STATISTICS stats{};
        std::memcpy(&filled,static_cast<const char*>(mapped)+trailer,8);
        std::memcpy(&stats,static_cast<const char*>(mapped)+trailer+8,sizeof(stats));
        std::vector<NativeWaterVertexOutput> candidate;
        if(filled!=bytes || stats.NumPrimitivesWritten!=mCount/3 || stats.PrimitivesStorageNeeded!=mCount/3) hr=E_FAIL;
        try { if(SUCCEEDED(hr)) { candidate.resize(mCount); std::memcpy(candidate.data(),mapped,bytes); } }
        catch(const std::exception&) { hr=E_OUTOFMEMORY; }
        D3D12_RANGE empty={0,0}; mReadback->Unmap(0,&empty);
        if(FAILED(hr)) return hr;
        if(!validNativeWaterVertexOutput(candidate,mCount,filled,stats.NumPrimitivesWritten,stats.PrimitivesStorageNeeded)) return E_FAIL;
        output=std::move(candidate); return S_OK;
    }
private:
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&barrier);
    }
};
}
