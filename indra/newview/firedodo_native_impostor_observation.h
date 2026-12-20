// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_atlas.h"
#include "firedodo_native_cloud_readback.h"
#include <filesystem>
#include <limits>
#include <sstream>

namespace firedodo_native
{
// Diagnostic interchange only. Every row is bottom-first, like GL texture
// readback. These pixels are never accepted as native renderer inputs.
struct ImpostorObservationPixels
{
    Extent extent;
    std::array<std::vector<float>,3> colors;
    std::vector<float> depth;
    bool valid() const {
        if(!extent.width || !extent.height || extent.width>512 || extent.height>512) return false;
        const auto count=std::size_t(extent.width)*extent.height;
        if(depth.size()!=count || !std::all_of(depth.begin(),depth.end(),[](float v){return std::isfinite(v);})) return false;
        for(const auto& plane:colors)
            if(plane.size()!=count*4 || !std::all_of(plane.begin(),plane.end(),[](float v){return std::isfinite(v);})) return false;
        return true;
    }
};

namespace impostor_observation_detail
{
inline bool validPrefix(const std::string& prefix)
{
    if(prefix.empty() || prefix.size()>64) return false;
    for(unsigned char c:prefix)
        if(!((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='-' || c=='_')) return false;
    return true;
}
inline constexpr std::array<const char*,5> suffixes{{
    "-diffuse.rgba32f","-specular.rgba32f","-normal.rgba32f","-depth.r32f","-manifest.json"}};

inline std::vector<unsigned char> floatBytes(const std::vector<float>& values)
{
    static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559,"observation ABI requires IEEE binary32");
    std::vector<unsigned char> bytes(values.size()*4);
    for(std::size_t at=0;at<values.size();++at) {
        std::uint32_t bits=0; std::memcpy(&bits,&values[at],sizeof(bits));
        for(unsigned lane=0;lane<4;++lane) bytes[at*4+lane]=static_cast<unsigned char>((bits>>(lane*8))&255u);
    }
    return bytes;
}
inline bool writeBytes(HANDLE file,const void* data,std::size_t bytes)
{
    if(bytes>MAXDWORD) return false;
    DWORD written=0;
    return WriteFile(file,data,static_cast<DWORD>(bytes),&written,nullptr) && written==bytes;
}
}

// All five names are reserved with CREATE_NEW before writing. Existing files
// are never truncated or replaced. On failure, only this call's new files are
// removed. A completed manifest is written last; no crash-atomic claim is made.
inline bool writeImpostorObservation(const std::filesystem::path& directory,const std::string& prefix,
    const ImpostorObservationPixels& pixels,std::string* diagnostic=nullptr)
{
    if(diagnostic) diagnostic->clear();
    const auto fail=[&](const char* text) { if(diagnostic) *diagnostic=text; return false; };
    if(!pixels.valid() || !impostor_observation_detail::validPrefix(prefix)) return fail("invalid-observation-pixels-or-prefix");
    struct Files {
        std::array<HANDLE,5> handles{{INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE}};
        std::array<std::filesystem::path,5> paths;
        std::array<bool,5> created{};
        bool complete=false;
        ~Files() {
            for(auto file:handles) if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
            if(!complete) for(std::size_t at=0;at<paths.size();++at) if(created[at]) DeleteFileW(paths[at].c_str());
        }
    } files;
    try {
        std::error_code error;
        if(!std::filesystem::is_directory(directory,error) || error) return fail("observation-directory-must-already-exist");
        for(std::size_t at=0;at<files.paths.size();++at) {
            files.paths[at]=directory/(prefix+impostor_observation_detail::suffixes[at]);
            if(std::filesystem::exists(files.paths[at],error) || error) return fail("observation-output-already-exists-or-inaccessible");
        }
        for(std::size_t at=0;at<files.paths.size();++at) {
            files.handles[at]=CreateFileW(files.paths[at].c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(files.handles[at]==INVALID_HANDLE_VALUE) return fail("observation-create-new-failed");
            files.created[at]=true;
        }
        for(unsigned plane=0;plane<4;++plane) {
            const auto bytes=impostor_observation_detail::floatBytes(plane<3?pixels.colors[plane]:pixels.depth);
            if(!impostor_observation_detail::writeBytes(files.handles[plane],bytes.data(),bytes.size())) return fail("observation-raw-write-failed");
        }
        std::ostringstream manifest;
        manifest<<"{\n  \"schema\":\"firedodo-impostor-source-observation-v1\",\n  \"width\":"<<pixels.extent.width
            <<",\n  \"height\":"<<pixels.extent.height
            <<",\n  \"scalar\":\"IEEE754-binary32\",\n  \"byteOrder\":\"little-endian\",\n  \"rowOrder\":\"bottom-first\",\n"
            <<"  \"colorChannels\":\"RGBA\",\n  \"depthChannels\":\"R\",\n  \"depthMeaning\":\"normalized-D24-as-float\",\n"
            <<"  \"files\":[";
        for(unsigned plane=0;plane<4;++plane) {
            if(plane) manifest<<",";
            manifest<<"{\"name\":\""<<prefix<<impostor_observation_detail::suffixes[plane]
                <<"\",\"bytes\":"<<(plane<3?pixels.colors[plane].size():pixels.depth.size())*4<<"}";
        }
        manifest<<"]\n}\n";
        const auto text=manifest.str();
        if(!impostor_observation_detail::writeBytes(files.handles[4],text.data(),text.size())) return fail("observation-manifest-write-failed");
        files.complete=true; return true;
    }
    catch(const std::exception&) { return fail("observation-write-exception"); }
}

// One read-only copy on the caller's existing terminal command list. The
// immutable atlas lease and all readback resources stay alive until that list's
// fence retires. This owner creates no queue/list/fence, submits no work and
// waits nowhere. copy's callerRetired is the caller's explicit fence proof.
class NativeImpostorSourceObservation
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct State {
        NativeImpostorAtlasImage image;
        std::array<CloudReadback,3> colors;
        Com<ID3D12Resource> depthReadback;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT depthFootprint{};
        UINT64 depthBytes=0;
        Com<IUnknown> deviceIdentity;
        bool attempted=false,recorded=false;
    };
    std::unique_ptr<State> m;
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&barrier);
    }
public:
    HRESULT create(ID3D12Device* device,const NativeImpostorAtlasImage& image,std::string* diagnostic=nullptr)
    {
        if(diagnostic) diagnostic->clear();
        if(m) return E_UNEXPECTED;
        const auto fail=[&](HRESULT hr,const char* text) { if(diagnostic) *diagnostic=text; return hr; };
        if(!device || !image.valid() || !image.matchesDevice(device) || !image.depth()) return fail(E_INVALIDARG,"invalid-retired-native-observation-image");
        const auto extent=image.extent();
        if(!extent.width || !extent.height || extent.width>512 || extent.height>512) return fail(E_INVALIDARG,"invalid-native-observation-extent");
        std::array<ID3D12Resource*,4> resources{{image.color(0),image.color(1),image.color(2),image.depth()}};
        for(unsigned plane=0;plane<4;++plane) {
            auto* resource=resources[plane]; if(!resource) return fail(E_INVALIDARG,"missing-native-observation-resource");
            for(unsigned previous=0;previous<plane;++previous) if(resource==resources[previous]) return fail(E_INVALIDARG,"aliased-native-observation-resource");
            const auto desc=resource->GetDesc();
            const auto expected=plane==3?DXGI_FORMAT_R24G8_TYPELESS:image.format(plane);
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Format!=expected || desc.Width!=extent.width ||
               desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count!=1)
                return fail(E_INVALIDARG,"unsupported-native-observation-resource-shape");
        }
        try {
            auto candidate=std::make_unique<State>(); candidate->image=image;
            HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&candidate->deviceIdentity)); if(FAILED(hr)) return hr;
            for(unsigned plane=0;plane<3;++plane) {
                hr=candidate->colors[plane].create(device,resources[plane],extent.width,extent.height,512); if(FAILED(hr)) return hr;
            }
            const auto depth=resources[3]->GetDesc();
            device->GetCopyableFootprints(&depth,0,1,0,&candidate->depthFootprint,nullptr,nullptr,&candidate->depthBytes);
            if(!candidate->depthBytes || candidate->depthBytes==UINT64_MAX) return fail(E_INVALIDARG,"invalid-native-observation-depth-footprint");
            D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=candidate->depthBytes;
            buffer.Height=1; buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(&candidate->depthReadback)); if(FAILED(hr)) return hr;
            m=std::move(candidate); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
    }
    HRESULT record(ID3D12GraphicsCommandList* list)
    {
        if(!m || m->attempted || !list || !m->image.valid() || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_UNEXPECTED;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(identity.Get()!=m->deviceIdentity.Get()) return E_INVALIDARG;
        const std::array<ID3D12Resource*,4> resources{{m->image.color(0),m->image.color(1),m->image.color(2),m->image.depth()}};
        for(auto* resource:resources) if(!resource) return E_UNEXPECTED;
        // All validation/allocation completed before the first command.
        m->attempted=true;
        for(unsigned plane=0;plane<4;++plane) {
            auto* resource=resources[plane];
            transition(list,resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            if(plane<3) hr=m->colors[plane].record(list,resource);
            else {
                D3D12_TEXTURE_COPY_LOCATION source{}; source.pResource=resource; source.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                D3D12_TEXTURE_COPY_LOCATION destination{}; destination.pResource=m->depthReadback.Get();
                destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; destination.PlacedFootprint=m->depthFootprint;
                list->CopyTextureRegion(&destination,0,0,0,&source,nullptr); hr=S_OK;
            }
            transition(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            if(FAILED(hr)) return hr;
        }
        m->recorded=true; return S_OK;
    }
    HRESULT copy(ImpostorObservationPixels& output,bool callerRetired,std::string* diagnostic=nullptr) const
    {
        if(diagnostic) diagnostic->clear();
        if(!m || !m->recorded) return E_UNEXPECTED;
        if(!callerRetired) return E_PENDING;
        try {
            ImpostorObservationPixels candidate; candidate.extent=m->image.extent();
            for(unsigned plane=0;plane<3;++plane) {
                const auto hr=m->colors[plane].copyRgba32f(candidate.colors[plane],true); if(FAILED(hr)) return hr;
            }
            candidate.depth.resize(std::size_t(candidate.extent.width)*candidate.extent.height);
            void* mapped=nullptr; const D3D12_RANGE range{0,static_cast<SIZE_T>(m->depthBytes)};
            const auto hr=m->depthReadback->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
            if(!mapped) { const D3D12_RANGE empty{0,0}; m->depthReadback->Unmap(0,&empty); return E_UNEXPECTED; }
            for(unsigned y=0;y<candidate.extent.height;++y) for(unsigned x=0;x<candidate.extent.width;++x) {
                std::uint32_t packed=0;
                std::memcpy(&packed,static_cast<const unsigned char*>(mapped)+m->depthFootprint.Offset+
                    std::size_t(y)*m->depthFootprint.Footprint.RowPitch+std::size_t(x)*4,sizeof(packed));
                candidate.depth[std::size_t(candidate.extent.height-1-y)*candidate.extent.width+x]=(packed&0xffffffu)/16777215.f;
            }
            const D3D12_RANGE empty{0,0}; m->depthReadback->Unmap(0,&empty);
            if(!candidate.valid()) { if(diagnostic) *diagnostic="invalid-native-observation-pixel-output"; return E_INVALIDARG; }
            output=std::move(candidate); return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
    }
};
}
