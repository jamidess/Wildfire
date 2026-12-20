// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_impostor_observation.h"
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace impostor_observation_test
{
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
static unsigned checks=0;
static void require(bool condition,const char* label) { ++checks; if(!condition) throw std::runtime_error(label); }
static std::vector<unsigned char> read(const std::filesystem::path& path) {
    std::ifstream file(path,std::ios::binary);
    require(file.good(),"new observation output can be read independently");
    return std::vector<unsigned char>(std::istreambuf_iterator<char>(file),{});
}
struct Directory {
    std::filesystem::path path;
    Directory() {
        path=std::filesystem::current_path()/"build-vc170-64"/
            ("impostor-observation-test-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
        require(std::filesystem::create_directory(path),"test owns one fresh bounded workspace directory");
    }
    ~Directory() {
        // Only known fixture outputs are removed; never recursive deletion.
        for(const auto* prefix:{"native-source","collision"}) for(const auto* suffix:impostor_observation_detail::suffixes)
            DeleteFileW((path/(std::string(prefix)+suffix)).c_str());
        RemoveDirectoryW(path.c_str());
    }
};
static ImpostorObservationPixels pixels() {
    ImpostorObservationPixels result; result.extent={2,2};
    for(unsigned plane=0;plane<3;++plane) {
        result.colors[plane].resize(16);
        for(unsigned at=0;at<16;++at) result.colors[plane][at]=float(plane*16+at)/64;
    }
    result.colors[0][0]=1; result.colors[0][1]=-0.f; result.colors[0][2]=-2.5f;
    result.colors[0][3]=std::nextafter(1.f,2.f);
    result.depth={0,.25f,.75f,1}; return result;
}
static bool sameBits(const std::vector<float>& a,const std::vector<float>& b) {
    return a.size()==b.size() && std::memcmp(a.data(),b.data(),a.size()*sizeof(float))==0;
}
static void cpu() {
    const auto data=pixels(); require(data.valid(),"bounded exact RGBA/scalar diagnostic planes are valid");
    for(unsigned bad=0;bad<11;++bad) {
        auto changed=data;
        if(bad==0) changed.extent.width=0;
        else if(bad==1) changed.extent.height=513;
        else if(bad<5) changed.colors[bad-2].pop_back();
        else if(bad==5) changed.depth.push_back(0);
        else if(bad<9) changed.colors[bad-6][0]=std::numeric_limits<float>::infinity();
        else if(bad==9) changed.depth[0]=std::numeric_limits<float>::quiet_NaN();
        else changed.extent={UINT_MAX,UINT_MAX};
        require(!changed.valid()&&data.valid(),"invalid dimensions/plane sizes/nonfinite values cannot mutate the valid independent source");
    }
    Directory directory; std::string diagnostic;
    for(const auto& prefix:std::array<std::string,8>{{"","..","../escape","native/escape","native\\escape","native:stream",std::string(65,'x'),std::string("bad\nname")}})
        require(!writeImpostorObservation(directory.path,prefix,data,&diagnostic)&&!diagnostic.empty()&&
            std::filesystem::is_empty(directory.path),"unsafe/ambiguous output names reject before any file creation");
    require(!writeImpostorObservation(directory.path/"missing","native-source",data,&diagnostic)&&
        !std::filesystem::exists(directory.path/"missing"),"writer never creates an unapproved directory");
    auto invalid=data; invalid.depth.clear();
    require(!writeImpostorObservation(directory.path,"native-source",invalid,&diagnostic)&&std::filesystem::is_empty(directory.path),
        "invalid pixel payload refuses without speculative output files");
    require(writeImpostorObservation(directory.path,"native-source",data,&diagnostic)&&diagnostic.empty(),
        "all raw planes and manifest are created under the requested fresh prefix");
    for(unsigned plane=0;plane<4;++plane) {
        const auto& values=plane<3?data.colors[plane]:data.depth;
        const auto bytes=read(directory.path/(std::string("native-source")+impostor_observation_detail::suffixes[plane]));
        require(bytes.size()==values.size()*4,"raw ABI is exact tightly packed float32, with no row padding or header");
        for(std::size_t at=0;at<values.size();++at) {
            const std::uint32_t bits=std::uint32_t(bytes[at*4])|(std::uint32_t(bytes[at*4+1])<<8)|
                (std::uint32_t(bytes[at*4+2])<<16)|(std::uint32_t(bytes[at*4+3])<<24);
            float decoded=0; std::memcpy(&decoded,&bits,4);
            require(std::memcmp(&decoded,&values[at],4)==0,"independent little-endian decode preserves every scalar bit, signed zero, row and channel");
        }
    }
    const auto manifestBytes=read(directory.path/"native-source-manifest.json");
    const std::string manifest(manifestBytes.begin(),manifestBytes.end());
    require(manifest.find("\"width\":2")!=std::string::npos&&manifest.find("\"height\":2")!=std::string::npos&&
        manifest.find("bottom-first")!=std::string::npos&&manifest.find("little-endian")!=std::string::npos&&
        manifest.find("normalized-D24-as-float")!=std::string::npos,
        "manifest declares actual bounded extent, row/byte/channel and normalized source-depth ABI");
    const auto original=read(directory.path/"native-source-diffuse.rgba32f");
    auto replacement=data; replacement.colors[0].assign(16,.99f);
    require(!writeImpostorObservation(directory.path,"native-source",replacement,&diagnostic)&&
        read(directory.path/"native-source-diffuse.rgba32f")==original,
        "an existing observation is never overwritten or truncated");
    const std::vector<unsigned char> sentinel{19,37,73};
    { std::ofstream file(directory.path/"collision-normal.rgba32f",std::ios::binary); file.write(reinterpret_cast<const char*>(sentinel.data()),3); }
    require(!writeImpostorObservation(directory.path,"collision",data,&diagnostic)&&
        read(directory.path/"collision-normal.rgba32f")==sentinel&&
        !std::filesystem::exists(directory.path/"collision-diffuse.rgba32f")&&
        !std::filesystem::exists(directory.path/"collision-depth.r32f"),
        "a late-name collision preflights the complete file set without leaving partial outputs");
    NativeImpostorSourceObservation fresh; ImpostorObservationPixels preserved=data;
    require(fresh.create(nullptr,{},&diagnostic)==E_INVALIDARG&&fresh.record(nullptr)==E_UNEXPECTED&&
        fresh.copy(preserved,false,&diagnostic)==E_UNEXPECTED&&sameBits(preserved.depth,data.depth),
        "uncreated native observer exposes no speculative commands/map and preserves caller output");
    std::cout<<"[PASS] Impostor observation CPU checks="<<checks<<" devices=0 GLContexts=0"<<std::endl;
}

static ImpostorGenerationSource source() {
    constexpr Extent size{8,4};
    SkyTextureSnapshot texture; texture.resource=3101; texture.revision=1; texture.filter=SkyTextureFilter::Point;
    texture.mips.push_back({2,2,{255,0,0,255,0,255,0,255,0,0,255,255,255,255,0,0}});
    std::array<AvatarVertex,4> vertices{};
    const std::array<std::array<float,2>,4> corners{{{{-1,-1}},{{1,-1}},{{-1,1}},{{1,1}}}};
    for(unsigned at=0;at<4;++at) {
        vertices[at].position={{corners[at][0],corners[at][1],-1}};
        vertices[at].normal={{0,0,1}};
        vertices[at].uv={{(corners[at][0]+1)*.5f,(corners[at][1]+1)*.5f}};
    }
    const std::array<std::uint32_t,6> indices{{0,1,2,2,1,3}};
    AvatarDrawSource draw; draw.resource=3102; draw.revision=1; draw.body=true;
    draw.vertices=vertices.data(); draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
    draw.texture=&texture; draw.state.scope=AvatarDrawScope::ImpostorGeneration; draw.state.cullEnabled=false;
    AvatarDrawMatrices pose; pose.body=true;
    pose.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,-4.f/3.75f,-1.f/3.75f,0,0,-1,0}};
    for(unsigned joint=0;joint<15;++joint) {
        pose.palette[joint]={{1,0,0,0}}; pose.palette[joint+15]={{0,1,0,0}}; pose.palette[joint+30]={{0,0,1,0}};
    }
    ImpostorGenerationSource packet; packet.identity={3201,3202,1,3203};
    require(packet.avatar.capture({801,1,3103,1},&draw,1)==GrassCheck::Ready,"native fixture owns actual indexed weighted body and RGBA asset");
    packet.view.width=size.width; packet.view.height=size.height; packet.view.matrices={pose};
    packet.census.complete=true; packet.census.opaqueBodyDraws=1;
    packet.depthCamera.enabled=true; packet.depthCamera.frame=801; packet.depthCamera.extent=size;
    packet.depthCamera.projection=pose.modelViewProjection;
    packet.depthCamera.view={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    require(packet.valid(),"native observation fixture owns one admitted finite-perspective D24 source generation"); return packet;
}
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&barrier);
}
// Independent raw-byte observers prove that the diagnostic's transitions/copies
// leave all original texture bytes unchanged, including packed source D24.
struct RawRead {
    Com<ID3D12Resource> buffer; D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0;
    unsigned width=0,height=0,stride=0;
    void create(ID3D12Device* device,ID3D12Resource* resource) {
        const auto input=resource->GetDesc(); width=static_cast<unsigned>(input.Width); height=input.Height;
        stride=input.Format==DXGI_FORMAT_R16G16B16A16_UNORM?8u:4u;
        device->GetCopyableFootprints(&input,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC output{}; output.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; output.Width=bytes; output.Height=1;
        output.DepthOrArraySize=output.MipLevels=1; output.SampleDesc.Count=1; output.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&output,D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,IID_PPV_ARGS(&buffer))),"independent native texture-byte witness allocation");
    }
    void record(ID3D12GraphicsCommandList* list,ID3D12Resource* resource) {
        transition(list,resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource=resource; src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst{}; dst.pResource=buffer.Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=footprint;
        list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        transition(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    std::vector<unsigned char> read() const {
        std::vector<unsigned char> result(std::size_t(width)*height*stride); void* mapped=nullptr;
        const D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)};
        require(SUCCEEDED(buffer->Map(0,&range,&mapped)),"independent retired byte witness maps");
        for(unsigned y=0;y<height;++y) std::memcpy(result.data()+std::size_t(y)*width*stride,
            static_cast<const unsigned char*>(mapped)+footprint.Offset+std::size_t(y)*footprint.Footprint.RowPitch,std::size_t(width)*stride);
        const D3D12_RANGE empty{0,0}; buffer->Unmap(0,&empty); return result;
    }
};
static void gpu(ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto packet=source(); NativeImpostorAtlas producer; std::string diagnostic;
    require(SUCCEEDED(producer.create(device,queue,packet,&diagnostic))&&SUCCEEDED(producer.record())&&
        SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"real native source retires before immutable observation admission");
    auto image=producer.image(); require(image.valid()&&image.depth(),"real retired source exposes original source D24 and canonical planes");
    NativeImpostorSourceObservation observation;
    require(SUCCEEDED(observation.create(device,image,&diagnostic))&&observation.create(device,image)==E_UNEXPECTED,
        "observation owns one immutable lease and cannot silently replace a generation");
    CloudCommandContext terminal; require(SUCCEEDED(terminal.create(device,queue))&&SUCCEEDED(terminal.begin()),"test provides one existing terminal list");
    std::array<RawRead,4> before,after;
    for(unsigned plane=0;plane<4;++plane) {
        auto* resource=plane<3?image.color(plane):image.depth(); before[plane].create(device,resource); after[plane].create(device,resource);
        before[plane].record(terminal.list(),resource);
    }
    require(SUCCEEDED(observation.record(terminal.list()))&&observation.record(terminal.list())==E_UNEXPECTED,
        "observation appends copies once to the caller list and rejects repeated recording before commands");
    for(unsigned plane=0;plane<4;++plane) after[plane].record(terminal.list(),plane<3?image.color(plane):image.depth());
    ImpostorObservationPixels result=pixels(),unchanged=result;
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&
        SUCCEEDED(queue->Wait(gate.Get(),1)),"hold the caller terminal fence without changing observation scheduling");
    struct Release {
        ID3D12Fence* gate; CloudCommandContext* commands; bool submitted=false;
        ~Release() { gate->Signal(1); if(submitted) commands->wait(30000); }
    } release{gate.Get(),&terminal};
    require(SUCCEEDED(terminal.submit()),"caller alone submits the held terminal list"); release.submitted=true;
    producer={}; image={}; packet={};
    require(terminal.ready()==E_PENDING&&observation.copy(result,false,&diagnostic)==E_PENDING&&sameBits(result.depth,unchanged.depth),
        "held terminal forbids early mapping while observer alone retains all source resources after producer destruction");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(terminal.wait(30000))&&SUCCEEDED(observation.copy(result,true,&diagnostic))&&result.valid(),
        "caller retirement authorizes bottom-row-first canonical and normalized packed-D24 decoding");
    for(unsigned plane=0;plane<4;++plane) require(before[plane].read()==after[plane].read(),
        "all canonical material bytes and packed source D24 are unchanged by the observer");
    const auto nativeDepth=before[3].read();
    for(unsigned y=0;y<result.extent.height;++y) for(unsigned x=0;x<result.extent.width;++x) {
        const auto at=std::size_t(y)*result.extent.width+x;
        const auto top=std::size_t(result.extent.height-1-y)*result.extent.width+x;
        std::uint32_t packed=0; std::memcpy(&packed,nativeDepth.data()+top*4,4);
        require(result.depth[at]==(packed&0xffffffu)/16777215.f,"independent raw packed-D24 decode matches scalar export at every reversed row");
        for(unsigned plane=0;plane<3;++plane) {
            const auto raw=before[plane].read();
            for(unsigned c=0;c<4;++c) {
                float expected=0;
                if(plane==2) { std::uint16_t value=0; std::memcpy(&value,raw.data()+top*8+c*2,2); expected=value/65535.f; }
                else expected=raw[top*4+c]/255.f;
                require(result.colors[plane][at*4+c]==expected,"independent original UNORM bytes match all exported material channels");
            }
        }
    }
    const auto last=std::size_t(result.extent.height-1)*result.extent.width;
    require(result.colors[0][0]==1&&result.colors[0][2]==0&&result.colors[0][last*4]==0&&result.colors[0][last*4+2]==1,
        "asymmetric authored source proves bottom-first rows rather than a symmetric flip-insensitive comparison");
    require(result.depth.back()==1&&result.colors[0].back()==0&&result.depth.front()<1,
        "actual alpha-clipped clear source and covered source both survive decoding without fabricated coverage");
    std::cout<<"[PASS] Native observation planes=4 sourcePixels="<<result.depth.size()<<" originalTextureBitsUnchanged=1 heldSoleLease=1 extraSubmissionsByObserver=0 GLContexts=0"<<std::endl;
}
}

int main(int argc,char** argv) {
    try {
        using namespace impostor_observation_test;
        cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
        require(argc==1,"observation suite accepts only --cpu-only");
        Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"actual native debug layer available"); debug->EnableDebugLayer();
        Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
        require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"native observation hardware factory");
        for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at) {
            DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"native adapter description");
            if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
            adapter.Reset();
        }
        require(device!=nullptr,"native observation requires actual hardware"); Com<ID3D12InfoQueue> info;
        require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"native observation retains complete debug diagnostics");
        D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> queue;
        require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"caller owns native source/terminal queue");
        gpu(device.Get(),queue.Get());
        for(UINT64 at=0;at<info->GetNumStoredMessages();++at) {
            SIZE_T bytes=0; require(SUCCEEDED(info->GetMessage(at,nullptr,&bytes)),"complete native debug message size");
            std::vector<unsigned char> storage(bytes); auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            require(SUCCEEDED(info->GetMessage(at,message,&bytes)),"complete native debug message");
            if(message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION||message->Severity==D3D12_MESSAGE_SEVERITY_ERROR)
                throw std::runtime_error(message->pDescription);
        }
        return 0;
    }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
