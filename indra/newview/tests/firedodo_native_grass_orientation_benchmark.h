// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <chrono>

namespace grass_orientation_benchmark
{
namespace test=grass_orientation_test;namespace base=impostor_test;namespace vertex=vertex_replay;namespace inputs=orientation_test;namespace raster=raster_replay;namespace json=boost::json;
using namespace firedodo_native;template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned warmups=3,samples=11,frames=warmups+samples,points=8;
using Ticks=std::array<std::array<std::uint64_t,4>,frames>;
constexpr std::array<std::array<unsigned,2>,4> extents{{{{1280,720}},{{1920,1080}},{{2560,1440}},{{3840,2160}}}};
using Clock=std::chrono::steady_clock;
static void timingCheck(bool value,const char* label)
{if(!value)throw std::invalid_argument(label);}
static std::uint64_t ns(Clock::duration elapsed)
{const auto value=std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();require(value>=0,"monotonic CPU duration");return static_cast<std::uint64_t>(value);}
static json::object statistics(std::vector<double> values)
{
    timingCheck(values.size()==samples&&std::all_of(values.begin(),values.end(),[](double value){return std::isfinite(value)&&value>=0;}),"eleven finite nonnegative measured durations");std::sort(values.begin(),values.end());
    return {{"minimumMs",values.front()},{"medianMs",values[values.size()/2]},{"p95Ms",values[(95*values.size()+99)/100-1]},{"maximumMs",values.back()}};
}
static json::object timing(const Ticks& ticks,std::uint64_t frequency)
{
    timingCheck(frequency>0,"positive actual queue timestamp frequency");std::array<std::vector<double>,3> values;
    for(unsigned frame=0;frame<frames;++frame){const auto& row=ticks[frame];timingCheck(row[0]<row[1]&&row[1]<row[2]&&row[2]<=row[3]&&(!frame||ticks[frame-1][3]<=row[0]),"monotonic same-queue scopes retain all raw ticks without wrap");if(frame<warmups)continue;
        values[0].push_back(double(row[1]-row[0])/double(frequency)*1000.);values[1].push_back(double(row[2]-row[1])/double(frequency)*1000.);values[2].push_back(double(row[3]-row[0])/double(frequency)*1000.);}
    return {{"pattern",statistics(values[0])},{"normalization",statistics(values[1])},{"whole",statistics(values[2])}};
}
static std::array<std::array<unsigned,2>,points> locations(unsigned width,unsigned height)
{require(width>=3&&height>=3,"bounded large sample extent");return {{{{0,0}},{{width-1,0}},{{0,height-1}},{{width-1,height-1}},{{width/2,height/2}},{{width/3,height/4}},{{width-2,height-2}},{{1,1}}}};}
static std::string verificationShader()
{
    return R"(
cbuffer VerificationExtent:register(b0){uint width,height,seed,colors;};
Texture2D<float4> rawDiffuse:register(t0),rawSpecular:register(t1),rawNormal:register(t2);
Texture2D<float> rawDepth:register(t3);
Texture2D<float4> canonicalDiffuse:register(t5),canonicalSpecular:register(t6),canonicalNormal:register(t7);
Texture2D<float> canonicalDepth:register(t8);
#ifdef VERIFY_EMISSIVE
Texture2D<float4> rawEmissive:register(t4),canonicalEmissive:register(t9);
#endif
RWByteAddressBuffer result:register(u0);groupshared uint sums[7];
float4 observed(uint bank,uint role,int2 p){if(role==colors)return float4(bank?canonicalDepth.Load(int3(p,0)):rawDepth.Load(int3(p,0)),0,0,0);
if(role==0)return bank?canonicalDiffuse.Load(int3(p,0)):rawDiffuse.Load(int3(p,0));
if(role==1)return bank?canonicalSpecular.Load(int3(p,0)):rawSpecular.Load(int3(p,0));
if(role==2)return bank?canonicalNormal.Load(int3(p,0)):rawNormal.Load(int3(p,0));
#ifdef VERIFY_EMISSIVE
return bank?canonicalEmissive.Load(int3(p,0)):rawEmissive.Load(int3(p,0));
#else
return 0;
#endif
}
bool wrongPattern(float4 actual,uint role,uint2 p){if(role==colors){float expected=float(((p.x+1)*3+(p.y+1)*5+seed*7)%127+1)/256.;return any(asuint(actual)!=asuint(float4(expected,0,0,0)));}
[unroll]for(uint lane=0;lane<4;++lane){uint n=((p.x+1)*17+(p.y+1)*29+(role+1)*37+(lane+1)*43+seed*7)%251+1;n=n==128?129:n;
if(role<3){uint maximum=role==2?65535:255;uint expected=(n*maximum+128)/256;if(uint(round(actual[lane]*maximum))!=expected)return true;}
else if(asuint(actual[lane])!=asuint(float(n)/256.))return true;}return false;}
uint2 samplePoint(uint at){if(at==0)return uint2(0,0);if(at==1)return uint2(width-1,0);if(at==2)return uint2(0,height-1);if(at==3)return uint2(width-1,height-1);if(at==4)return uint2(width/2,height/2);if(at==5)return uint2(width/3,height/4);if(at==6)return uint2(width-2,height-2);return uint2(1,1);}
[numthreads(16,16,1)]void verify(uint3 thread:SV_DispatchThreadID,uint local:SV_GroupIndex){if(local<7)sums[local]=0;GroupMemoryBarrierWithGroupSync();
if(thread.x<width&&thread.y<height){uint2 p=thread.xy,reverse=uint2(p.x,height-1-p.y);bool rawBad=false,canonicalBad=false,transportBad=false,wrongY=false,nonfinite=false,emissive=false;
for(uint role=0;role<=colors;++role){float4 a=observed(0,role,p),b=observed(1,role,p),r=observed(0,role,reverse);rawBad=rawBad||wrongPattern(a,role,p);canonicalBad=canonicalBad||wrongPattern(b,role,reverse);transportBad=transportBad||any(asuint(r)!=asuint(b));wrongY=wrongY||any(asuint(a)!=asuint(b));nonfinite=nonfinite||!all(isfinite(a))||!all(isfinite(b));if(colors==4&&role==3)emissive=any(b!=0);
for(uint sampleIndex=0;sampleIndex<8;++sampleIndex)if(all(p==samplePoint(sampleIndex))){uint offset=32+(sampleIndex*2*(colors+1)+role)*16;result.Store4(offset,asuint(a));result.Store4(offset+(colors+1)*16,asuint(b));}}
uint unused;InterlockedAdd(sums[0],1,unused);if(rawBad)InterlockedAdd(sums[1],1,unused);if(canonicalBad)InterlockedAdd(sums[2],1,unused);if(transportBad)InterlockedAdd(sums[3],1,unused);if(wrongY)InterlockedAdd(sums[4],1,unused);if(nonfinite)InterlockedAdd(sums[5],1,unused);if(emissive)InterlockedAdd(sums[6],1,unused);}
GroupMemoryBarrierWithGroupSync();if(local<7){uint unused;result.InterlockedAdd(local*4,sums[local],unused);}}
)";
}
static Com<ID3DBlob> compile(const std::string& text,const char* entry,const char* profile,const char* source,const D3D_SHADER_MACRO* defines)
{
    Com<ID3DBlob> result,error;const auto hr=D3DCompile(text.data(),text.size(),source,defines,nullptr,entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
    if(FAILED(hr)&&error)std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));require(SUCCEEDED(hr),"bounded benchmark verification shader compiles");return result;
}
static void cpu()
{
    unsigned checks=0;Ticks ticks{};for(unsigned at=0;at<frames;++at)ticks[at]={{1000+at*100,1010+at*100,1030+at*100,1031+at*100}};
    const auto measured=timing(ticks,1000);require(measured.at("normalization").as_object().at("medianMs").as_double()==20,"GPU ticks convert using frequency independently");++checks;
    auto bad=ticks;bad[4][2]=bad[4][1];bool rejected=false;try{(void)timing(bad,1000);}catch(const std::exception&){rejected=true;}require(rejected,"zero pass duration rejected");++checks;
    rejected=false;try{(void)timing(ticks,0);}catch(const std::exception&){rejected=true;}require(rejected,"zero frequency rejected");++checks;
    std::vector<double> series;for(unsigned at=0;at<samples;++at)series.push_back(at);const auto stats=statistics(series);require(stats.at("medianMs").as_double()==5&&stats.at("p95Ms").as_double()==10,"eleven-sample median and nearest-rank p95 convention");++checks;
    for(unsigned profile=1;profile<=2;++profile){const D3D_SHADER_MACRO defines[]={{"VERIFY_EMISSIVE","1"},{nullptr,nullptr}};(void)compile(verificationShader(),"verify","cs_5_0","grass-orientation-benchmark-verification",profile==2?defines:nullptr);++checks;
        for(const auto& benchmarkExtent:extents){const auto coords=locations(benchmarkExtent[0],benchmarkExtent[1]);std::set<std::array<unsigned,2>> unique(coords.begin(),coords.end());require(unique.size()==points,"eight distinct bounded sample coordinates");++checks;}}
    std::cout<<"PASS: grass orientation benchmark CPU="<<checks<<" cases=8 warmups=3 samples=11 devices=0 GLContexts=0\n";
}
static unsigned pixelBytes(DXGI_FORMAT format)
{if(format==DXGI_FORMAT_R8G8B8A8_UNORM||format==DXGI_FORMAT_R32_TYPELESS)return 4;if(format==DXGI_FORMAT_R16G16B16A16_UNORM||format==DXGI_FORMAT_R16G16B16A16_FLOAT)return 8;require(false,"bounded actual bank format");return 0;}
static json::array bank(ID3D12Device* device,const std::array<ID3D12Resource*,5>& resources,unsigned colors)
{
    json::array result;for(unsigned plane=0;plane<=colors;++plane){require(resources[plane]!=nullptr,"bank retains every actual committed resource");const auto desc=resources[plane]->GetDesc();const auto allocation=device->GetResourceAllocationInfo(0,1,&desc);const auto logical=std::uint64_t(desc.Width)*desc.Height*pixelBytes(desc.Format);
        require(allocation.SizeInBytes!=UINT64_MAX&&allocation.SizeInBytes>=logical&&allocation.Alignment&&allocation.SizeInBytes%allocation.Alignment==0,"actual resource allocation requirement bounded and aligned");
        const char* role=plane==colors?"depth":plane==0?"diffuse":plane==1?"specular":plane==2?"normal":"emissive";
        result.push_back(json::object{{"role",role},{"format",static_cast<unsigned>(desc.Format)},{"width",desc.Width},{"height",desc.Height},{"logicalBytes",logical},{"allocationBytes",allocation.SizeInBytes},{"allocationAlignment",allocation.Alignment},{"dimension",static_cast<unsigned>(desc.Dimension)},{"mipLevels",desc.MipLevels},{"depthOrArraySize",desc.DepthOrArraySize},{"sampleCount",desc.SampleDesc.Count},{"resourceFlags",static_cast<unsigned>(desc.Flags)}});}
    return result;
}
struct Verification {
    Com<ID3D12RootSignature> root;Com<ID3D12PipelineState> pipeline;Com<ID3DBlob> bytecode;Com<ID3D12DescriptorHeap> heap;Com<ID3D12Resource> data,upload,read;unsigned bytes=0;
    void create(ID3D12Device* device,const std::array<ID3D12Resource*,5>& raw,const std::array<ID3D12Resource*,5>& canonical,unsigned colors) {
        const D3D_SHADER_MACRO defines[]={{"VERIFY_EMISSIVE","1"},{nullptr,nullptr}};bytecode=compile(verificationShader(),"verify","cs_5_0","grass-orientation-benchmark-verification",colors==4?defines:nullptr);
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,10,0,0,0};D3D12_ROOT_PARAMETER parameters[3]{};parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;parameters[0].DescriptorTable={1,&range};parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;parameters[1].Constants={0,0,4};parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;parameters[2].Descriptor={0,0};
        const D3D12_ROOT_SIGNATURE_DESC layout{3,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};Com<ID3DBlob> serialized,error;require(SUCCEEDED(D3D12SerializeRootSignature(&layout,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error))&&SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))),"compact verification root");D3D12_COMPUTE_PIPELINE_STATE_DESC state{};state.pRootSignature=root.Get();state.CS={bytecode->GetBufferPointer(),bytecode->GetBufferSize()};require(SUCCEEDED(device->CreateComputePipelineState(&state,IID_PPV_ARGS(&pipeline))),"untimed actual full-image verification PSO");
        D3D12_DESCRIPTOR_HEAP_DESC descriptors{};descriptors.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;descriptors.NumDescriptors=10;descriptors.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;require(SUCCEEDED(device->CreateDescriptorHeap(&descriptors,IID_PPV_ARGS(&heap))),"verification descriptors live through separate retired command");auto handle=heap->GetCPUDescriptorHandleForHeapStart();const auto stride=device->GetDescriptorHandleIncrementSize(descriptors.Type);
        for(unsigned side=0;side<2;++side)for(unsigned slot=0;slot<5;++slot){const auto role=slot==3?colors:slot==4?(colors==4?3:0):slot;auto* resource=(side?canonical:raw)[role];D3D12_SHADER_RESOURCE_VIEW_DESC view{};view.Format=role==colors?DXGI_FORMAT_R32_FLOAT:resource->GetDesc().Format;view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;view.Texture2D.MipLevels=1;device->CreateShaderResourceView(resource,&view,handle);handle.ptr+=stride;}
        bytes=32+points*2*(colors+1)*16;upload=vertex::buffer(device,bytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);std::vector<std::uint8_t> zero(bytes);vertex::upload(upload.Get(),zero.data(),zero.size());read=vertex::buffer(device,bytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_HEAP_PROPERTIES allocation{};allocation.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC description{};description.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;description.Width=bytes;description.Height=1;description.DepthOrArraySize=description.MipLevels=1;description.SampleDesc.Count=1;description.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;description.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;require(SUCCEEDED(device->CreateCommittedResource(&allocation,D3D12_HEAP_FLAG_NONE,&description,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&data))),"compact GPU-only verification counters and samples");
    }
    std::vector<std::uint32_t> run(ID3D12Device* device,ID3D12CommandQueue* queue,const std::array<ID3D12Resource*,5>& raw,const std::array<ID3D12Resource*,5>& canonical,unsigned width,unsigned height,unsigned seed,unsigned colors) {
        CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin(pipeline.Get())),"verification is outside all measured command scopes");auto* list=commands.list();base::transition(list,data.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);list->CopyResource(data.Get(),upload.Get());base::transition(list,data.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        for(unsigned role=0;role<=colors;++role){base::transition(list,raw[role],D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);base::transition(list,canonical[role],D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);}
        list->SetComputeRootSignature(root.Get());ID3D12DescriptorHeap* heaps[]={heap.Get()};list->SetDescriptorHeaps(1,heaps);list->SetComputeRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());const std::array<unsigned,4> constants{{width,height,seed,colors}};list->SetComputeRoot32BitConstants(1,4,constants.data(),0);list->SetComputeRootUnorderedAccessView(2,data->GetGPUVirtualAddress());list->Dispatch((width+15)/16,(height+15)/16,1);
        base::transition(list,data.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);list->CopyResource(read.Get(),data.Get());for(unsigned role=0;role<=colors;++role){base::transition(list,raw[role],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);base::transition(list,canonical[role],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);}if(FAILED(commands.submit())||FAILED(commands.wait(30000)))ExitProcess(2);
        void* mapped=nullptr;const D3D12_RANGE range{0,bytes};require(SUCCEEDED(read->Map(0,&range,&mapped)),"only compact verification data reaches CPU");std::vector<std::uint32_t> result(bytes/4);std::memcpy(result.data(),mapped,bytes);const D3D12_RANGE empty{};read->Unmap(0,&empty);return result;
    }
};
static json::object verify(raster::Files& files,ID3D12Device* device,ID3D12CommandQueue* queue,const std::array<ID3D12Resource*,5>& raw,const std::array<ID3D12Resource*,5>& canonical,unsigned width,unsigned height,unsigned seed,unsigned colors)
{
    Verification gpu;gpu.create(device,raw,canonical,colors);const auto words=gpu.run(device,queue,raw,canonical,width,height,seed,colors);const auto text=verificationShader();json::array counts,coords;
    for(unsigned at=0;at<8;++at)counts.push_back(words[at]);const auto pointsXY=locations(width,height);for(const auto& point:pointsXY)coords.push_back(json::array{point[0],point[1]});
    require(words[0]==width*height&&words[1]==0&&words[2]==0&&words[3]==0&&words[4]==width*height&&words[5]==0&&words[6]==(colors==4?width*height:0)&&words[7]==0,"full-image exact transport and independent quantized pattern controls pass outside timings");
    for(unsigned point=0;point<points;++point)for(unsigned side=0;side<2;++side)for(unsigned role=0;role<=colors;++role)for(unsigned lane=0;lane<4;++lane){const auto word=words[8+((point*2+side)*(colors+1)+role)*4+lane];const auto actual=vertex::scalar(word);const auto x=pointsXY[point][0],y=side?height-1-pointsXY[point][1]:pointsXY[point][1];require(std::isfinite(actual),"every compact observed lane finite");if(role==colors){const auto expected=lane?0.f:test::depth(x,y,seed);require(vertex::bits(actual)==vertex::bits(expected),"independent sampled depth and padding bits exact");}
        else if(role<3){const unsigned maximum=role==2?65535:255;const auto expected=(test::code(x,y,role,lane,seed)*maximum+128)/256;require(static_cast<unsigned>(std::llround(double(actual)*maximum))==expected,"independent sampled UNORM stored code exact");}else require(word==vertex::bits(float(test::code(x,y,role,lane,seed))/256.f),"independent sampled half-float stored value exact");}
    return {{"scope","source-bound-full-image-gpu-compute-and-independent-eight-point-pattern-check"},{"raw",inputs::raw(files,"verification.bin",words.data(),words.size()*4)},{"shader",inputs::raw(files,"verification.hlsl",text.data(),text.size())},{"bytecode",inputs::raw(files,"verification.dxbc",gpu.bytecode->GetBufferPointer(),gpu.bytecode->GetBufferSize())},{"sampleCount",points},{"sampleCoordinates",coords},{"counters",counts},{"wholeImageCPUReadback",false},{"timed",false},{"compileFlags",D3DCOMPILE_ENABLE_STRICTNESS},{"defines",colors==4?"VERIFY_EMISSIVE=1":"none"},{"rawCounterWords",8},{"sampleOrder","point,raw/canonical,physical color roles then depth,float4"}};
}
static json::object sources(raster::Files& files)
{
    json::object result;std::set<std::filesystem::path> seen;std::function<void(std::filesystem::path)> retain;
    retain=[&](std::filesystem::path path){path=std::filesystem::absolute(path).lexically_normal();if(!seen.insert(path).second)return;const auto relative=std::filesystem::relative(path,std::filesystem::current_path());require(relative.native().find(L"..")!=0,"benchmark source closure stays repository-local");const auto data=vertex::read(path,4u*1024u*1024u);result[relative.generic_u8string()]=inputs::raw(files,"source"+std::to_string(seen.size())+"-"+path.filename().u8string(),data.data(),data.size());std::istringstream stream(std::string(data.begin(),data.end()));std::string line;while(std::getline(stream,line)){const auto at=line.find("#include");if(at==std::string::npos)continue;const auto first=line.find('"',at+8);if(first==std::string::npos)continue;const auto last=line.find('"',first+1);if(last==std::string::npos)continue;const auto local=path.parent_path()/std::filesystem::u8path(line.substr(first+1,last-first-1));if(std::filesystem::is_regular_file(local))retain(local);}};
    retain("indra/newview/tests/firedodo_native_grass_orientation_benchmark.cpp");retain("scripts/benchmark_native_grass_orientation.ps1");return result;
}
static void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;const auto closure=sources(files);Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"benchmark requires actual strict debug layer");debug->EnableDebugLayer();Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"actual DXGI factory");json::object hardware;
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at){DXGI_ADAPTER_DESC1 desc{};require(SUCCEEDED(adapter->GetDesc1(&desc)),"actual adapter description");if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){hardware={{"vendorId",desc.VendorId},{"deviceId",desc.DeviceId},{"dedicatedVideoMemory",desc.DedicatedVideoMemory},{"software",false}};std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl;break;}adapter.Reset();}require(device!=nullptr,"benchmark requires real hardware");Com<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"unfiltered strict diagnostics retained");legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();D3D12_COMMAND_QUEUE_DESC description{};Com<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"single direct queue one frame in flight");UINT64 frequency=0;require(SUCCEEDED(queue->GetTimestampFrequency(&frequency))&&frequency>0,"actual direct queue timestamp frequency");json::array cases;
    for(unsigned profile=1;profile<=2;++profile)for(const auto& benchmarkExtent:extents){const unsigned index=static_cast<unsigned>(cases.size()),width=benchmarkExtent[0],height=benchmarkExtent[1],seed=17+index;const auto selected=test::config(profile);const auto name="hdr"+std::to_string(selected.targets())+"-"+std::to_string(width)+"x"+std::to_string(height);raster::Files caseFiles(output/name);caseFiles.complete=true;
        GrassRasterOrientation owner;std::string diagnostic;const auto createStart=Clock::now();const auto created=owner.create(device.Get(),selected,&diagnostic);const auto createNs=ns(Clock::now()-createStart);require(SUCCEEDED(created),"actual current production orientation owner setup");test::Pattern pattern;pattern.create(device.Get(),selected);TerrainTargetSet raw;CloudCommandContext commands;require(SUCCEEDED(commands.create(device.Get(),queue.Get())),"one retired command owner per case");Com<ID3D12QueryHeap> queries;D3D12_QUERY_HEAP_DESC queryDescription{};queryDescription.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;queryDescription.Count=4;require(SUCCEEDED(device->CreateQueryHeap(&queryDescription,IID_PPV_ARGS(&queries))),"bounded four-timestamp query heap");auto readback=vertex::buffer(device.Get(),sizeof(Ticks),D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);std::array<std::uint64_t,frames> recordNs{};
        for(unsigned frame=0;frame<frames;++frame){require(SUCCEEDED(owner.retireInputs())&&!owner.inputsHeld(),"prior normalization retired before frame reuse");const auto prior=raw.generations();require(SUCCEEDED(raw.prepare(device.Get(),selected,width,height))&&SUCCEEDED(commands.begin(pattern.pipeline.Get()))&&SUCCEEDED(raw.reserve(commands.fence(),commands.recordingValue())),"same-list pattern and normalization reservation");auto* list=commands.list();list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0);pattern.record(list,raw,selected,{width,height,seed,1},prior!=raw.generations());list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,1);
            const auto start=Clock::now();const auto recorded=owner.record(list,raw,width,height,commands.fence(),commands.recordingValue());recordNs[frame]=ns(Clock::now()-start);require(SUCCEEDED(recorded)&&owner.inputsHeld()&&owner.generations()==1&&raw.generations()==1,"same real normalization owner reuses both private banks");list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,2);list->EndQuery(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,3);list->ResolveQueryData(queries.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,4,readback.Get(),std::uint64_t(frame)*4*8);if(FAILED(commands.submit())||FAILED(commands.wait(30000)))ExitProcess(2);require(SUCCEEDED(owner.retireInputs())&&!owner.inputsHeld(),"each warmup/sample fully retires before the next frame");}
        Ticks ticks{};void* mapped=nullptr;const D3D12_RANGE range{0,sizeof(ticks)};require(SUCCEEDED(readback->Map(0,&range,&mapped)),"read raw timestamps only after authoritative completion");std::memcpy(ticks.data(),mapped,sizeof(ticks));const D3D12_RANGE empty{};readback->Unmap(0,&empty);const auto measured=timing(ticks,frequency);std::vector<double> cpuMs;for(unsigned frame=warmups;frame<frames;++frame)cpuMs.push_back(double(recordNs[frame])/1e6);
        const auto nativeRaw=test::resources(raw),canonical=test::resources(owner,selected.targets());const auto rawBank=bank(device.Get(),nativeRaw,selected.targets()),canonicalBank=bank(device.Get(),canonical,selected.targets());const auto verified=verify(caseFiles,device.Get(),queue.Get(),nativeRaw,canonical,width,height,seed,selected.targets());const auto patternText=test::shader();
        const json::object current{{"name",name},{"profile",profile},{"colorPlanes",selected.targets()},{"width",width},{"height",height},{"seed",seed},{"timestampFrequency",frequency},{"timestamps",inputs::raw(caseFiles,"timestamps.u64",ticks.data(),sizeof(ticks))},{"warmups",warmups},{"samples",samples},{"timingStatistics",measured},{"cpuRecordNanoseconds",inputs::raw(caseFiles,"cpu-record-ns.u64",recordNs.data(),sizeof(recordNs))},{"cpuRecordStatistics",statistics(cpuMs)},{"ownerCreateCPUNanoseconds",createNs},{"banks",json::object{{"raw",rawBank},{"canonical",canonicalBank}}},{"verification",verified},{"allocationQuery","ID3D12Device::GetResourceAllocationInfo"},{"memoryScope","logical texture bytes and committed allocation requirements; not measured resident VRAM or total process VRAM"},{"CPURecordScope","steady_clock around owner.record: validation, descriptor allocation and command recording; separate from GPU time"},{"patternShader",inputs::raw(caseFiles,"pattern.hlsl",patternText.data(),patternText.size())},{"patternVS",inputs::raw(caseFiles,"pattern-vs.dxbc",pattern.vs->GetBufferPointer(),pattern.vs->GetBufferSize())},{"patternPS",inputs::raw(caseFiles,"pattern-ps.dxbc",pattern.ps->GetBufferPointer(),pattern.ps->GetBufferSize())}};
        auto record=current;const std::string normalizer=nativeGrassOrientationShader();record["normalizationShader"]=inputs::raw(caseFiles,"normalization.hlsl",normalizer.data(),normalizer.size());record["normalizationCompileFlags"]=D3DCOMPILE_ENABLE_STRICTNESS;record["normalizationDefines"]=selected.emissive?"FIREDODO_GRASS_ORIENTATION_EMISSIVE=1":"none";
        const auto text=json::serialize(record);caseFiles.write("report.json",text.data(),text.size());cases.push_back(json::object{{"directory",name},{"measurement",record}});std::cout<<"OBSERVE "<<name<<" normalization="<<json::serialize(measured.at("normalization"))<<" CPURecord="<<json::serialize(current.at("cpuRecordStatistics"))<<'\n';}
    base::validateDebug();json::array messages;for(UINT64 at=0;at<info->GetNumStoredMessages();++at){SIZE_T size=0;require(SUCCEEDED(info->GetMessage(at,nullptr,&size)),"complete benchmark diagnostic extent");std::vector<std::uint8_t> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());require(SUCCEEDED(info->GetMessage(at,message,&size)),"complete benchmark diagnostic contents");messages.push_back(json::object{{"index",at},{"ID",static_cast<unsigned>(message->ID)},{"severity",static_cast<unsigned>(message->Severity)},{"text",message->pDescription}});}
    const auto text=json::serialize(json::object{{"schema","firedodo-native-grass-orientation-benchmark-v1"},{"technicalStatus","pass"},{"scope","offscreen-primitive-and-normalization"},{"viewerFPSMeasured",false},{"fullViewerPerformanceMeasured",false},{"oneInFlight",true},{"warmupFrames",warmups},{"sampleFrames",samples},{"caseCount",8},{"cases",cases},{"hardware",hardware},{"compileConfiguration",json::object{{"compiler","MSVC"},{"compilerFullVersion",_MSC_FULL_VER},{"cppFlags","/O2 /EHsc /std:c++17 /W4 /WX"},{"optimization","/O2"},{"shaderFlags",D3DCOMPILE_ENABLE_STRICTNESS},{"shaderOptimizationPolicy","unchanged production D3DCompile defaults"}}},{"sourceArtifacts",closure},{"graphicsDiagnosticsAccepted",true},{"unfilteredD3D12Messages",messages},{"timerScopes","frameBegin,patternEnd/passBegin,normalizationEnd,frameEnd; ResolveQueryData and correctness run outside scopes"},{"statisticsConvention","last11 rows only; median sorted[5]; nearest-rank p95 sorted[10]"},{"rendererImageInputs",0},{"productionChanged",false},{"maximumInFlight",1},{"memoryResidencyMeasured",false},{"allocationInformationIsEstimate",true},{"residentVRAMMeasured",false},{"busTrafficMeasured",false}});files.write("report.json",text.data(),text.size());std::cout<<"PASS: bounded orientation benchmark cases=8 warmups=3 samples=11 oneInFlight=1 viewerFPSMeasured=0\n";
}
}
