// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_normal_frame_control.h"
#include "firedodo_water_refraction_observer_source.h"
#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native {
// Diagnostic only: at most seven ROLE records (duplicate physical pixels are
// legal). CPU packet ownership is independently checked before GPU work.
struct WaterRefractionStageRequest {
    std::array<std::uint32_t,4> pixelOwner{}; // bottom-row x,y,global primitive,draw
};
struct WaterRefractionStageRecord {
    std::array<std::array<float,4>,5> stages{};
    std::array<std::uint32_t,4> metadata{}; // invocation count,primitive,draw,tag
};
using WaterRefractionStageRequests=std::vector<WaterRefractionStageRequest>;
using WaterRefractionStageRecords=std::array<WaterRefractionStageRecord,7>;
static_assert(sizeof(WaterRefractionStageRequest)==16,"uint4 request ABI");
static_assert(sizeof(WaterRefractionStageRecord)==96 && offsetof(WaterRefractionStageRecord,metadata)==80,"five float4 plus uint4 ABI");
inline bool waterRefractionStageRequestsValid(const WaterNormalFrame& packet,const WaterRefractionStageRequests& requests) {
    if(!packet.valid() || requests.empty() || requests.size()>7)return false;
    for(const auto& request:requests) {
        const auto& p=request.pixelOwner;
        if(p[0]>=packet.width || p[1]>=packet.height)return false;
        const auto& owner=packet.pixels[std::size_t(p[1])*packet.width+p[0]].owner;
        if(owner!=std::array<std::uint32_t,4>{{p[2],p[3],1,0}})return false;
    }
    return true;
}
inline bool waterRefractionStageRecordsValid(const WaterRefractionStageRequests& requests,const WaterRefractionStageRecords& records) {
    if(requests.empty() || requests.size()>records.size())return false;
    const WaterRefractionStageRecord zero{};
    for(std::size_t n=0;n<records.size();++n) {
        if(n>=requests.size()) {
            if(std::memcmp(&records[n],&zero,sizeof(zero)))return false;
            continue;
        }
        const auto& owner=requests[n].pixelOwner;
        // Duplicate invocations are rejected, never last-writer agreement.
        if(records[n].metadata!=std::array<std::uint32_t,4>{{1,owner[2],owner[3],0x57425246u}})return false;
        for(const auto& stage:records[n].stages)for(float value:stage)if(!std::isfinite(value))return false;
    }
    return true;
}
inline bool waterBufferedRefractionObserverSource(const char* original,unsigned width,unsigned height,
    unsigned globalBase,unsigned draw,unsigned count,std::string& result) {
    result.clear();
    if(!width || !height || width>4096 || height>4096 || count<1 || count>7 ||
        draw>=WaterSnapshot::maxDraws || globalBase>=WaterSnapshot::maxIndices/3)return false;
    std::string source;
    if(!waterDetachedRefractionObserverSource(original,source))return false;
    const std::string signature="PSOut ps(VSOut input";
    const std::string normal="    output.normal=float4(n.xy/f+.5,0,.34);";
    const std::string marker=
        "#ifdef WATER_REFRACTION\n"
        "    output.termRefraction=refractionReference;\n"
        "    output.termDirect=refractionWarp;\n"
        "    output.termReflection=refractionDepth;\n"
        "    output.termDirectFactors=refractionFadeGuard;\n"
        "    output.termHighlight=refractionDispersion;\n#endif\n";
    for(const auto& text:{signature,marker,normal,std::string("    output.termRefraction=refractionReference;")}) {
        const auto at=source.find(text);
        if(at==std::string::npos || source.find(text,at+text.size())!=std::string::npos)return false;
    }
    if(source.find("uint framePrimitive:SV_PrimitiveID")==std::string::npos)return false;
    // All original five optics MRTs stay live. Only selected, CPU-owned pixels
    // export to an additional UAV. Early tests exclude occluded invocations;
    // atomics detect unexpected duplicates rather than silently overwriting.
    std::string exports="#ifdef WATER_REFRACTION\nuint2 stagePixel=uint2(input.position.xy);\n";
    exports+="if(stagePixel.x<"+std::to_string(width)+"u && stagePixel.y<"+std::to_string(height)+"u) {\n";
    exports+="[loop] for(uint stageSlot=0u;stageSlot<"+std::to_string(count)+"u;++stageSlot) {\n";
    exports+="uint4 stageRequest=waterStageRequests[stageSlot];\n";
    exports+="if(stageRequest.x==stagePixel.x && stageRequest.y=="+std::to_string(height-1)+"u-stagePixel.y && "
        "stageRequest.z==framePrimitive+"+std::to_string(globalBase)+"u && stageRequest.w=="+std::to_string(draw)+"u) {\n";
    exports+="uint previousStageWriter; InterlockedAdd(waterStageRecords[stageSlot].metadata.x,1u,previousStageWriter);\n"
        "if(previousStageWriter==0u) {\n"
        "waterStageRecords[stageSlot].reference=refractionReference;\n"
        "waterStageRecords[stageSlot].warp=refractionWarp;\n"
        "waterStageRecords[stageSlot].depth=refractionDepth;\n"
        "waterStageRecords[stageSlot].guard=refractionFadeGuard;\n"
        "waterStageRecords[stageSlot].dispersion=refractionDispersion;\n"
        "waterStageRecords[stageSlot].metadata.yzw=uint3(stageRequest.zw,0x57425246u);\n"
        "} } } }\n#endif\n";
    // Keep the normal equation and inputs unchanged, but compute/export the
    // packed normal AFTER the private UAV block in the buffered observer.
    // Larger hardware fixtures reproduce one-code RT2 drift with the earlier
    // placement despite identical DXBC normal operands. This source-order
    // control removes that drift in those fixtures; live main4 admission is
    // still mandatory, not inferred from source order or synthetic agreement.
    // With WATER_REFRACTION absent, preserve the original normal placement.
    source.replace(source.find(normal),normal.size(),"#ifndef WATER_REFRACTION\n"+normal+"\n#endif\n");
    exports+="#ifdef WATER_REFRACTION\n"+normal+"\n#endif\n";
    source.replace(source.find(marker),marker.size(),exports);
    source.insert(source.find(signature),"#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n");
    source.insert(0,"#ifdef WATER_REFRACTION\n"
        "struct WaterRefractionStageRecord { float4 reference,warp,depth,guard,dispersion; uint4 metadata; };\n"
        "StructuredBuffer<uint4> waterStageRequests:register(t14);\n"
        "RWStructuredBuffer<WaterRefractionStageRecord> waterStageRecords:register(u8);\n#endif\n");
    result=std::move(source);return true;
}
// One-use owner, retained by the diagnostic through the renderer fence even
// after submit/wait failure. No mapping before that exact fence retires. No
// production descriptor table or main target is replaced by this buffer.
class WaterRefractionStageBuffer {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> requests,zero,output,readback;
    Com<ID3D12Fence> fence;
    Com<IUnknown> deviceIdentity;
    UINT64 value=0;
    WaterRefractionStageRequests requestValues;
    bool started=false,copied=false;
public:
    WaterRefractionStageBuffer()=default;
    WaterRefractionStageBuffer(const WaterRefractionStageBuffer&)=delete;
    WaterRefractionStageBuffer& operator=(const WaterRefractionStageBuffer&)=delete;
    HRESULT create(ID3D12Device* device,const WaterNormalFrame& packet,const WaterRefractionStageRequests& selected) {
        if(!device || output || started || !waterRefractionStageRequestsValid(packet,selected))return E_INVALIDARG;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&deviceIdentity));if(FAILED(hr))return hr;
        D3D12_RESOURCE_DESC desc={};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=sizeof(WaterRefractionStageRecords);desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        D3D12_HEAP_PROPERTIES props={};props.Type=D3D12_HEAP_TYPE_READBACK;
        hr=device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback));if(FAILED(hr))return hr;
        props.Type=D3D12_HEAP_TYPE_UPLOAD;
        hr=device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&zero));if(FAILED(hr))return hr;
        void* mapped=nullptr;D3D12_RANGE empty={0,0};hr=zero->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memset(mapped,0,sizeof(WaterRefractionStageRecords));zero->Unmap(0,nullptr);
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;props.Type=D3D12_HEAP_TYPE_DEFAULT;
        hr=device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&output));if(FAILED(hr))return hr;
        desc.Flags=D3D12_RESOURCE_FLAG_NONE;desc.Width=selected.size()*sizeof(WaterRefractionStageRequest);props.Type=D3D12_HEAP_TYPE_UPLOAD;
        hr=device->CreateCommittedResource(&props,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&requests));if(FAILED(hr))return hr;
        hr=requests->Map(0,&empty,&mapped);if(FAILED(hr))return hr;
        std::memcpy(mapped,selected.data(),static_cast<std::size_t>(desc.Width));requests->Unmap(0,nullptr);
        requestValues=selected;return S_OK;
    }
    HRESULT descriptors(ID3D12Device* device,D3D12_CPU_DESCRIPTOR_HANDLE requestHandle,D3D12_CPU_DESCRIPTOR_HANDLE outputHandle) const {
        if(!device || !requests || !output || requestValues.empty() || started || !requestHandle.ptr ||
            !outputHandle.ptr || requestHandle.ptr==outputHandle.ptr)return E_INVALIDARG;
        Com<IUnknown> identity;HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));if(FAILED(hr))return hr;
        if(identity.Get()!=deviceIdentity.Get())return E_INVALIDARG;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv={};srv.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.NumElements=static_cast<UINT>(requestValues.size());srv.Buffer.StructureByteStride=sizeof(WaterRefractionStageRequest);
        device->CreateShaderResourceView(requests.Get(),&srv,requestHandle);
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav={};uav.ViewDimension=D3D12_UAV_DIMENSION_BUFFER;
        uav.Buffer.NumElements=7;uav.Buffer.StructureByteStride=sizeof(WaterRefractionStageRecord);
        device->CreateUnorderedAccessView(output.Get(),nullptr,&uav,outputHandle);
        return S_OK;
    }
    HRESULT begin(ID3D12GraphicsCommandList* list,ID3D12Fence* completion,UINT64 reservation) {
        if(!list || !completion || !reservation || reservation==UINT64_MAX || !output || requestValues.empty() || started)return E_INVALIDARG;
        Com<ID3D12Device> device;Com<IUnknown> identity;
        HRESULT hr=completion->GetDevice(IID_PPV_ARGS(&device));if(FAILED(hr))return hr;
        hr=device.As(&identity);if(FAILED(hr))return hr;if(identity.Get()!=deviceIdentity.Get())return E_INVALIDARG;
        hr=list->GetDevice(IID_PPV_ARGS(&device));if(FAILED(hr))return hr;
        hr=device.As(&identity);if(FAILED(hr))return hr;if(identity.Get()!=deviceIdentity.Get())return E_INVALIDARG;
        const auto done=completion->GetCompletedValue();if(done==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
        if(done>=reservation)return E_INVALIDARG;
        fence=completion;value=reservation;started=true;
        list->CopyResource(output.Get(),zero.Get());
        D3D12_RESOURCE_BARRIER barrier={};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};
        list->ResourceBarrier(1,&barrier);return S_OK;
    }
    HRESULT finish(ID3D12GraphicsCommandList* list) {
        if(!list || !started || copied)return E_INVALIDARG;
        D3D12_RESOURCE_BARRIER barriers[2]={};barriers[0].Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;barriers[0].UAV.pResource=output.Get();
        barriers[1].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[1].Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(2,barriers);list->CopyResource(readback.Get(),output.Get());copied=true;return S_OK;
    }
    HRESULT copy(WaterRefractionStageRecords& result) const {
        result={};if(!copied || !fence || !value)return E_UNEXPECTED;
        const auto done=fence->GetCompletedValue();if(done==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
        if(done<value)return E_PENDING;
        void* mapped=nullptr;D3D12_RANGE range={0,sizeof(result)};
        HRESULT hr=readback->Map(0,&range,&mapped);if(FAILED(hr))return hr;
        WaterRefractionStageRecords candidate;std::memcpy(&candidate,mapped,sizeof(candidate));D3D12_RANGE empty={0,0};readback->Unmap(0,&empty);
        if(!waterRefractionStageRecordsValid(requestValues,candidate))return E_UNEXPECTED;
        result=candidate;return S_OK;
    }
};
} // namespace firedodo_native
