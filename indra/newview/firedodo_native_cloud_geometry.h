// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_source.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <cstring>

namespace firedodo_native
{
inline bool sameCloudGeometry(const std::vector<SkyGeometrySource>& a,const std::vector<SkyGeometrySource>& b)
{
    if(a.size()!=b.size()) return false;
    for(std::size_t n=0;n<a.size();++n) {
        if(a[n].kind!=b[n].kind || a[n].indices!=b[n].indices || a[n].vertices.size()!=b[n].vertices.size()) return false;
        for(std::size_t v=0;v<a[n].vertices.size();++v) {
            const auto& x=a[n].vertices[v]; const auto& y=b[n].vertices[v];
            if(std::memcmp(x.position,y.position,sizeof(x.position)) || std::memcmp(x.uv,y.uv,sizeof(x.uv)) ||
                std::memcmp(x.color,y.color,sizeof(x.color))) return false;
        }
    }
    return true;
}

// Single-threaded, bounded dome owner. prepare -> reserve -> record -> submit,
// then signal the reserved fence AFTER the last consumer. Never CPU-signal an
// outstanding GPU consumer. Retain this owner through retirement/device teardown,
// even on submission failure. No submission, waits or implicit destructor wait.
// Other draw state (root/PSO, descriptors, constants, targets) belongs to caller.
class CloudGeometryBuffer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12Fence> mFence;
    UINT64 mValue=0;
    std::vector<SkyGeometrySource> mSource;
    std::vector<Com<ID3D12Resource>> mBuffers;
    bool mValid=false,mReserved=false,mRecorded=false;
    unsigned mUploads=0;
    HRESULT idle() const
    {
        if(!mFence) return S_OK;
        const auto value=mFence->GetCompletedValue();
        if(value==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return value>=mValue?S_OK:E_PENDING;
    }
    static HRESULT upload(ID3D12Device* device,const void* data,UINT bytes,Com<ID3D12Resource>& out)
    {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&out));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        hr=out->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,data,bytes); const D3D12_RANGE written={0,bytes}; out->Unmap(0,&written);
        return S_OK;
    }
public:
    static constexpr std::size_t maxSegments=64,maxVertices=262144,maxIndices=1048576;
    CloudGeometryBuffer()=default;
    CloudGeometryBuffer(const CloudGeometryBuffer&)=delete;
    CloudGeometryBuffer& operator=(const CloudGeometryBuffer&)=delete;
    unsigned uploads() const { return mUploads; }
    HRESULT prepare(ID3D12Device* device,const std::vector<SkyGeometrySource>& source)
    {
        HRESULT hr=idle(); if(FAILED(hr)) return hr;
        mValid=false; mReserved=false; mRecorded=false;
        if(!device || source.empty() || source.size()>maxSegments) return E_INVALIDARG;
        std::size_t vertices=0,indices=0;
        for(const auto& segment:source) {
            if(segment.kind!=SkyGeometryKind::DomeStrip || segment.validate()!=SkyGeometryResult::Ready) return E_INVALIDARG;
            vertices+=segment.vertices.size(); indices+=segment.indices.size();
            if(vertices>maxVertices || indices>maxIndices) return E_INVALIDARG;
        }
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && mDevice.Get()!=identity.Get()) return E_INVALIDARG;
        if(!sameCloudGeometry(source,mSource)) {
            // Publish only after every allocation and CPU snapshot succeeds.
            auto snapshot=source; std::vector<Com<ID3D12Resource>> buffers;
            buffers.reserve(source.size()*2);
            for(const auto& segment:source) {
                Com<ID3D12Resource> vb,ib;
                hr=upload(device,segment.vertices.data(),static_cast<UINT>(segment.vertices.size()*sizeof(SkyVertex)),vb);
                if(FAILED(hr)) return hr;
                hr=upload(device,segment.indices.data(),static_cast<UINT>(segment.indices.size()*sizeof(std::uint32_t)),ib);
                if(FAILED(hr)) return hr;
                buffers.push_back(std::move(vb)); buffers.push_back(std::move(ib));
            }
            mSource=std::move(snapshot); mBuffers=std::move(buffers); ++mUploads;
        }
        mDevice=std::move(identity); mValid=true; return S_OK;
    }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value)
    {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr;
        if(mReserved) return E_UNEXPECTED; // A new prepare is required for each recording.
        Com<ID3D12Device> device; Com<IUnknown> identity;
        hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const auto completed=fence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG;
        mFence=fence; mValue=value; mReserved=true; return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list)
    {
        if(!list) return E_INVALIDARG;
        if(!mValid || !mReserved || mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle();
        if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        if(list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for(std::size_t n=0;n<mSource.size();++n) {
            const auto& segment=mSource[n];
            D3D12_VERTEX_BUFFER_VIEW vb={mBuffers[n*2]->GetGPUVirtualAddress(),static_cast<UINT>(segment.vertices.size()*sizeof(SkyVertex)),sizeof(SkyVertex)};
            D3D12_INDEX_BUFFER_VIEW ib={mBuffers[n*2+1]->GetGPUVirtualAddress(),static_cast<UINT>(segment.indices.size()*sizeof(std::uint32_t)),DXGI_FORMAT_R32_UINT};
            list->IASetVertexBuffers(0,1,&vb); list->IASetIndexBuffer(&ib);
            list->DrawIndexedInstanced(static_cast<UINT>(segment.indices.size()),1,0,0,0);
        }
        mRecorded=true; return S_OK;
    }
};
}
