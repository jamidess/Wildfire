// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native multi-probe publication -> compact GPU bank -> unchanged production
// spatial selector. Native sources are GPU draws; readbacks are evidence only.
#ifndef FIREDODO_NATIVE_SPATIAL_FILTER_FIXTURE
#error The test script supplies an entrypoint-renamed original filter fixture.
#endif
#include FIREDODO_NATIVE_SPATIAL_FILTER_FIXTURE
#include "../firedodo_native_spatial_probe_resources.h"
#include "../firedodo_native_pbr_probe_shader.h"

namespace spatial_bank_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
static unsigned checks=0;
static void need(bool value,const char* message) { ++checks; ::require(value,message); }

struct Draw final:ReflectionProbeNativeSourceDraw
{
    Com<ID3D12Device> device;
    std::shared_ptr<pf::ProducerPipeline> shader;
    Com<ID3D12DescriptorHeap> views;
    unsigned pattern;
    Draw(ID3D12Device* d,std::shared_ptr<pf::ProducerPipeline> s,unsigned p)
        :device(d),shader(std::move(s)),pattern(p) {}
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource*,D3D12_CPU_DESCRIPTOR_HANDLE target,
        const ReflectionProbeFaceObservation& face,const ReflectionProbeGpuSourceInputs& inputs) override
    {
        if(!inputs.matchesDevice(device.Get())) return E_INVALIDARG;
        D3D12_DESCRIPTOR_HEAP_DESC desc{}; desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; desc.NumDescriptors=2;
        HRESULT hr=device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&views)); if(FAILED(hr)) return hr;
        auto cpu=views->GetCPUDescriptorHandleForHeapStart(); auto srv=inputs.radiance.srv();
        device->CreateShaderResourceView(inputs.radiance.resource(),&srv,cpu);
        cpu.ptr+=device->GetDescriptorHandleIncrementSize(desc.Type);
        if(inputs.irradiance.valid()) srv=inputs.irradiance.srv();
        device->CreateShaderResourceView(inputs.irradiance.resource(),&srv,cpu);
        list->SetGraphicsRootSignature(shader->root.Get()); list->SetPipelineState(shader->pipeline.Get());
        ID3D12DescriptorHeap* heaps[]{views.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(1,views->GetGPUDescriptorHandleForHeapStart());
        struct Constants { unsigned face,pattern; float radiance,irradiance; };
        const Constants constants{face.face,pattern,inputs.radianceScale,inputs.irradianceScale};
        list->SetGraphicsRoot32BitConstants(0,4,&constants,0);
        const D3D12_VIEWPORT viewport{0,0,float(pf::sourceSize),float(pf::sourceSize),0,1};
        const D3D12_RECT scissor{0,0,LONG(pf::sourceSize),LONG(pf::sourceSize)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&target,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4,1,0,0); return S_OK;
    }
};

static ReflectionProbeNativeGeneration produce(ReflectionProbeGpuProducer& producer,
    ID3D12Device* device,std::shared_ptr<pf::ProducerPipeline> shader,unsigned generation,unsigned pattern)
{
    pf::producerUntil(producer,[&]{return producer.retired();});
    need(SUCCEEDED(producer.begin(generation)),"complete native generation starts after retirement");
    for(unsigned phase=0;phase<2;++phase)
    {
        if(phase) pf::producerUntil(producer,[&]{return producer.policy().stage()==ReflectionProbeUpdateStage::BounceFaces;});
        for(unsigned face=0;face<6;++face)
            need(SUCCEEDED(producer.recordFace(pf::producerObservation(producer.policy().config(),generation,phase,face),
                std::make_shared<Draw>(device,shader,pattern))),"ordered native source draw without image import");
    }
    pf::producerUntil(producer,[&]{return producer.published().valid() && producer.retired();});
    return producer.published();
}

static SpatialProbeVolumeSnapshot volume(bool empty=false)
{
    WaterProbeInfluence global; global.sphere={{0,0,0,4096}};
    global.parameters={{1,1,1,0}}; global.index={{0,-1,0,0}};
    WaterProbeInfluence sphere; sphere.sphere={{-3,0,-6,5}};
    sphere.parameters={{.8f,.7f,.03f,0}}; sphere.index={{17,0,1,1}}; sphere.neighbors={2};
    WaterProbeInfluence box; box.sphere={{3,0,-6,4}};
    box.parameters={{.6f,.9f,1,0}}; box.index={{4,-1,0,-1}};
    box.box={{.5f,0,0,0,0,.5f,0,0,0,0,.5f,0,-1.5f,0,3,1}};
    std::array<std::int32_t,256> buckets; buckets.fill(1);
    WaterProbeVolumeSnapshot observed;
    std::vector<WaterProbeInfluence> influences{global};
    if(!empty) { influences.push_back(sphere); influences.push_back(box); }
    need(observed.capture(510,31,750,258,std::move(influences),buckets)==WaterProbeVolumeCheck::Ready,
        "own sparse original eye-space sphere/box volume");
    SpatialProbeVolumeSnapshot result;
    need(result.capture(510,31,3,std::move(observed))==SpatialProbeCheck::Ready,
        "metadata-only spatial packet owns selector ABI");
    return result;
}

static void replace(std::string& value,const std::string& original,const std::string& replacement)
{
    const auto at=value.find(original);
    need(at!=std::string::npos && value.find(original,at+original.size())==std::string::npos,
        "reference changes only one texture binding expression");
    value.replace(at,original.size(),replacement);
}

static std::string selectorSource(bool direct,bool rotation)
{
    std::string source=R"HLSL(
TextureCube<float4> radianceMap:register(t0);
TextureCubeArray<float4> pbrProbeRadiance:register(t1);
TextureCubeArray<float4> alphaProbeIrradiance:register(t2);
ByteAddressBuffer alphaProbeVolume:register(t3);
TextureCube<float4> originalRad1:register(t4);
TextureCube<float4> originalRad2:register(t5);
TextureCube<float4> originalIrr0:register(t6);
TextureCube<float4> originalIrr1:register(t7);
TextureCube<float4> originalIrr2:register(t8);
SamplerState probeSampler:register(s0);
)HLSL";
    source+=rotation?
        "static const float4 environment0=float4(0,-1,0,0),environment1=float4(1,0,0,0),environment2=float4(0,0,1,0);\n":
        "static const float4 environment0=float4(1,0,0,0),environment1=float4(0,1,0,0),environment2=float4(0,0,1,0);\n";
    std::string functions=nativeAlphaProbeFunctions(); functions+=nativePbrProbeFunctions();
    if(direct)
    {
        // This reference tests bank packing/bindings, not selector arithmetic.
        // It samples the original producer cubes directly with the same selector.
        replace(functions,"alphaProbeIrradiance.SampleLevel(probeSampler,float4(direction,identity.x),0).rgb",
            "(identity.x==0?originalIrr0.SampleLevel(probeSampler,direction,0).rgb:"
            "identity.x==1?originalIrr1.SampleLevel(probeSampler,direction,0).rgb:"
            "originalIrr2.SampleLevel(probeSampler,direction,0).rgb)");
        replace(functions,"pbrProbeRadiance.SampleLevel(probeSampler,float4(fromProbe,identity.x-1),lod).rgb",
            "(identity.x==1?originalRad1.SampleLevel(probeSampler,fromProbe,lod).rgb:"
            "originalRad2.SampleLevel(probeSampler,fromProbe,lod).rgb)");
    }
    source+=functions;
    source+=R"HLSL(
struct V{float4 position:SV_Position;};
V vs(uint id:SV_VertexID){const float2 p[4]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(1,1)};
 V o;o.position=float4(p[id],0,1);return o;}
float4 ps(V input):SV_Target {
 float3 position=float3((input.position.x/64)*20-10,0,-6);
 float3 ambient,radiance; float lod=fmod(floor(input.position.y),6)+.25;
 pbrSpatialProbes(position,normalize(float3(.2,.3,1)),normalize(float3(-.3,.2,1)),
     float3(.1,.2,.3),lod,true,ambient,radiance);
 return float4(input.position.y<16?ambient:radiance,1);
}
)HLSL";
    return source;
}

static Com<ID3DBlob> compile(const std::string& source,const char* entry,const char* profile)
{
    Com<ID3DBlob> code,error;
    const HRESULT hr=D3DCompile(source.data(),source.size(),"native-spatial-bank-selector",nullptr,nullptr,
        entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer())<<std::endl;
    need(SUCCEEDED(hr),"unchanged production spatial selector compiles"); return code;
}

struct Selector
{
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pipeline;
    Com<ID3D12DescriptorHeap> descriptors,targetView;
    Com<ID3D12Resource> target;
    Selector(ID3D12Device* device,bool direct,bool rotation)
    {
        const auto source=selectorSource(direct,rotation);
        const auto vs=compile(source,"vs","vs_5_0"),ps=compile(source,"ps","ps_5_0");
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,9,0,0,0};
        D3D12_ROOT_PARAMETER parameter{}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameter.DescriptorTable={1,&range}; parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; sampler.MaxLOD=D3D12_FLOAT32_MAX;
        sampler.MaxAnisotropy=1; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC desc{1,&parameter,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        Com<ID3DBlob> serialized,error;
        need(SUCCEEDED(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&root))),"selector descriptor root");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{}; pd.pRootSignature=root.Get();
        pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
        pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=1;
        pd.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pf::sourcePipelineDefaults(pd);
        need(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline))),"actual production spatial selector PSO");
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC texture{}; texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texture.Width=64; texture.Height=32; texture.DepthOrArraySize=texture.MipLevels=1;
        texture.Format=pd.RTVFormats[0]; texture.SampleDesc.Count=1;
        texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        need(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&texture,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target))),"selector HDR output");
        D3D12_DESCRIPTOR_HEAP_DESC views{}; views.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; views.NumDescriptors=1;
        need(SUCCEEDED(device->CreateDescriptorHeap(&views,IID_PPV_ARGS(&targetView))),"selector target descriptor");
        device->CreateRenderTargetView(target.Get(),nullptr,targetView->GetCPUDescriptorHandleForHeapStart());
        views.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; views.NumDescriptors=9;
        views.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        need(SUCCEEDED(device->CreateDescriptorHeap(&views,IID_PPV_ARGS(&descriptors))),"selector resource descriptors");
    }
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const NativeSpatialProbeResources& bank,
        const std::vector<NativeSpatialProbeElement>& elements,unsigned control=0)
    {
        auto cpu=descriptors->GetCPUDescriptorHandleForHeapStart();
        const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto bind=[&](ID3D12Resource* resource,const D3D12_SHADER_RESOURCE_VIEW_DESC& srv) {
            device->CreateShaderResourceView(resource,&srv,cpu); cpu.ptr+=stride;
        };
        bind(bank.defaultRadiance(),bank.defaultRadianceSrv());
        bind(bank.localRadiance(),bank.localRadianceSrv()); bind(bank.irradiance(),bank.irradianceSrv());
        bind(bank.volume(),bank.volumeSrv());
        for(unsigned index=1;index<3;++index)
        {
            const auto& cube=elements[control==1?3-index:index].publication.radiance;
            bind(control==2?nullptr:cube.resource(),cube.srv());
        }
        for(unsigned index=0;index<3;++index)
        {
            const auto& cube=elements[control==1 && index?3-index:index].publication.irradiance;
            bind(control==2 && index?nullptr:cube.resource(),cube.srv());
        }
        list->SetGraphicsRootSignature(root.Get()); list->SetPipelineState(pipeline.Get());
        ID3D12DescriptorHeap* heaps[]{descriptors.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(0,descriptors->GetGPUDescriptorHandleForHeapStart());
        const auto rtv=targetView->GetCPUDescriptorHandleForHeapStart();
        const D3D12_VIEWPORT viewport{0,0,64,32,0,1}; const D3D12_RECT rect{0,0,64,32};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&rect);
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP); list->DrawInstanced(4,1,0,0);
        pf::transition(list,target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
};

struct Pair
{
    std::string name,kind;
    unsigned cube=0,face=0,mip=0,width=0,height=0,bpp=4;
    pf::Readback reference,native;
};

static void cpu()
{
    const auto snapshot=volume();
    need(snapshot.cubeIndices()==std::vector<std::uint32_t>({0,17,4}),"sparse bank first-seen order");
    NativeSpatialProbeResources invalid;
    need(invalid.create(nullptr,nullptr,snapshot,{})==E_INVALIDARG && !invalid.ready(),"missing native sources cannot mint a bank");
    need(!invalid.record(nullptr,nullptr),"empty bank never records");
    for(bool direct:{false,true}) for(bool rotation:{false,true})
        (void)compile(selectorSource(direct,rotation),"ps","ps_5_0");
    std::cout<<"PASS spatial bank CPU/shader controls="<<checks<<" GPUExecuted=0"<<std::endl;
}

static void gpu(const std::filesystem::path& output)
{
    need(!std::filesystem::exists(output) && std::filesystem::create_directories(output),"create-only evidence folder");
    Com<ID3D12Debug> debug;
    need(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 hardware debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    need(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"hardware factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
        IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index)
    {
        DXGI_ADAPTER_DESC1 desc{}; need(SUCCEEDED(adapter->GetDesc1(&desc)),"adapter identity");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(),
            D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<desc.Description<<std::endl; break; }
        adapter.Reset();
    }
    need(device!=nullptr,"software adapters cannot prove hardware bank execution");
    Com<ID3D12InfoQueue> messages; need(SUCCEEDED(device.As(&messages)),"full debug queue");
    need(SUCCEEDED(messages->SetMessageCountLimit(1000000)),"no truncated debug queue");
    D3D12_COMMAND_QUEUE_DESC qd{}; Com<ID3D12CommandQueue> queue,foreignQueue;
    need(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))) &&
        SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&foreignQueue))),"actual distinct direct queues");
    auto shader=std::make_shared<pf::ProducerPipeline>(device.Get());
    std::array<std::unique_ptr<ReflectionProbeGpuProducer>,3> producers;
    std::vector<NativeSpatialProbeElement> elements;
    const std::array<unsigned,3> indices{{0,17,4}};
    ReflectionProbeUpdateConfig config; config.resolution=64; config.probeLevel=3;
    for(unsigned index=0;index<3;++index)
    {
        producers[index]=std::make_unique<ReflectionProbeGpuProducer>();
        ReflectionProbeUpdateIdentity id{900,901,10+index,1000+index,0,0};
        need(SUCCEEDED(producers[index]->create(device.Get(),queue.Get(),id,config)),"independent native probe owner");
        const auto publication=produce(*producers[index],device.Get(),shader,1,1+index*5);
        elements.push_back({indices[index],publication.witness->identity,publication});
    }
    auto snapshot=volume();
    auto rejected=[&](const std::vector<NativeSpatialProbeElement>& value) {
        NativeSpatialProbeResources bank;
        need(FAILED(bank.create(device.Get(),queue.Get(),snapshot,value)) && !bank.ready(),
            "foreign/incomplete/reordered publication rejects transactionally");
    };
    { auto wrong=elements; std::swap(wrong[1],wrong[2]); rejected(wrong); }
    { auto wrong=elements; ++wrong[1].expectedIdentity.epoch; rejected(wrong); }
    { auto wrong=elements; ++wrong[1].expectedIdentity.provider; rejected(wrong); }
    { auto wrong=elements; wrong[1].publication.irradiance=wrong[2].publication.irradiance; rejected(wrong); }
    { auto wrong=elements; auto witness=std::make_shared<ReflectionProbePublishedGeneration>(*wrong[1].publication.witness);
      witness->completedFence=0; wrong[1].publication.witness=witness; rejected(wrong); }
    { NativeSpatialProbeResources wrongQueue;
      need(FAILED(wrongQueue.create(device.Get(),foreignQueue.Get(),snapshot,elements)) && !wrongQueue.ready(),"foreign queue rejected before allocating bank"); }
    // A bank may coherently combine different completed generations per probe.
    {
        const auto previous=elements[1].publication;
        elements[1].publication=produce(*producers[1],device.Get(),shader,2,9);
        auto mixed=elements; mixed[1].publication.irradiance=previous.irradiance;
        rejected(mixed); // Same probe/epoch, but irradiance is from generation 1.
    }
    auto bank=std::make_unique<NativeSpatialProbeResources>();
    need(SUCCEEDED(bank->create(device.Get(),queue.Get(),snapshot,elements)) && bank->ready(),"native compact bank with per-probe generations");
    need(bank->defaultRadiance()==elements[0].publication.radiance.resource(),"default radiance is a retained native view without copy");
    need(bank->create(device.Get(),queue.Get(),snapshot,elements)==E_UNEXPECTED,"created bank cannot be replaced in place");
    NativeSpatialProbeResources empty;
    need(SUCCEEDED(empty.create(device.Get(),queue.Get(),volume(true),{elements[0]})) &&
        empty.localRadianceEmpty() && !empty.localRadiance(),"no-local metadata has a typed null local bank");
    CloudCommandContext commands;
    need(SUCCEEDED(commands.create(device.Get(),queue.Get())) && SUCCEEDED(commands.begin()),"caller owns bank copy list");
    need(!bank->record(commands.list(),foreignQueue.Get()) && bank->record(commands.list(),queue.Get()) &&
        !bank->record(commands.list(),queue.Get()),"wrong queue does not consume one-use recording guard");
    need(empty.record(commands.list(),queue.Get()),"no-local bank records only native irradiance");
    std::vector<Pair> pairs;
    for(unsigned index=0;index<3;++index)
    {
        for(unsigned face=0;face<6;++face)
        {
            Pair p; p.cube=indices[index]; p.face=face; p.width=p.height=16; p.kind="irradiance-copy";
            p.name="irr-cube"+std::to_string(p.cube)+"-face"+std::to_string(face);
            p.reference.record(device.Get(),commands.list(),elements[index].publication.irradiance.resource(),face);
            p.native.record(device.Get(),commands.list(),bank->irradiance(),index*6+face); pairs.push_back(std::move(p));
        }
        if(!index) continue;
        for(unsigned face=0;face<6;++face) for(unsigned mip=0;mip<6;++mip)
        {
            Pair p; p.cube=indices[index]; p.face=face; p.mip=mip; p.width=p.height=64>>mip; p.kind="radiance-copy";
            p.name="rad-cube"+std::to_string(p.cube)+"-face"+std::to_string(face)+"-mip"+std::to_string(mip);
            p.reference.record(device.Get(),commands.list(),elements[index].publication.radiance.resource(),mip+face*6);
            p.native.record(device.Get(),commands.list(),bank->localRadiance(),mip+((index-1)*6+face)*6);
            pairs.push_back(std::move(p));
        }
    }
    std::vector<std::unique_ptr<Selector>> selectors;
    for(bool rotation:{false,true})
    {
        auto reference=std::make_unique<Selector>(device.Get(),true,rotation);
        auto packed=std::make_unique<Selector>(device.Get(),false,rotation);
        reference->record(device.Get(),commands.list(),*bank,elements);
        packed->record(device.Get(),commands.list(),*bank,elements);
        Pair p; p.name=rotation?"selector-envRotation":"selector-normal"; p.kind="selector";
        p.width=64; p.height=32; p.bpp=8;
        p.reference.record(device.Get(),commands.list(),reference->target.Get());
        p.native.record(device.Get(),commands.list(),packed->target.Get()); pairs.push_back(std::move(p));
        selectors.push_back(std::move(reference)); selectors.push_back(std::move(packed));
    }
    std::array<pf::Readback,2> controlReads;
    for(unsigned control=1;control<=2;++control)
    {
        auto loss=std::make_unique<Selector>(device.Get(),true,false);
        loss->record(device.Get(),commands.list(),*bank,elements,control);
        controlReads[control-1].record(device.Get(),commands.list(),loss->target.Get());
        selectors.push_back(std::move(loss));
    }
    std::array<std::weak_ptr<const void>,6> owners;
    for(unsigned index=0;index<3;++index)
    { owners[index*2]=elements[index].publication.radiance.artifact().owner();
      owners[index*2+1]=elements[index].publication.irradiance.artifact().owner(); }
    {
        pf::Gate gate(device.Get(),queue.Get());
        need(SUCCEEDED(commands.submit()) && commands.ready()==E_PENDING,"actual consumer fence remains pending behind gate");
        for(auto& producer:producers) producer.reset(); elements.clear(); shader.reset(); snapshot.clear();
        for(const auto& owner:owners) need(!owner.expired(),"bank retains native source owners while consumer is pending");
        gate.release(); need(SUCCEEDED(commands.wait(30000)),"caller fence authorizes reads and owner retirement");
    }
    std::vector<std::string> entries;
    std::vector<std::uint8_t> normal;
    for(auto& p:pairs)
    {
        const auto reference=p.reference.read(true),native=p.native.read(true);
        need(reference==native && native.size()==std::size_t(p.width)*p.height*p.bpp,"every original bank/selector pixel is bit exact");
        if(p.bpp==8) for(std::size_t offset=0;offset<native.size();offset+=2)
        { std::uint16_t half=0; std::memcpy(&half,native.data()+offset,2); need((half&0x7c00)!=0x7c00,"selector half values finite"); }
        if(p.name=="selector-normal") normal=native;
        const auto ref=p.name+"-reference.bin",actual=p.name+"-native.bin";
        pf::writeFile(output/ref,reference); pf::writeFile(output/actual,native);
        std::ostringstream record;
        record<<"{\"name\":"<<std::quoted(p.name)<<",\"kind\":"<<std::quoted(p.kind)
            <<",\"cube\":"<<p.cube<<",\"face\":"<<p.face<<",\"mip\":"<<p.mip
            <<",\"width\":"<<p.width<<",\"height\":"<<p.height<<",\"bytesPerPixel\":"<<p.bpp
            <<",\"reference\":"<<std::quoted(ref)<<",\"native\":"<<std::quoted(actual)<<'}';
        entries.push_back(record.str());
    }
    std::array<unsigned,2> changed{};
    for(unsigned index=0;index<2;++index)
    {
        const auto loss=controlReads[index].read(true); need(loss.size()==normal.size(),"complete selector control");
        for(std::size_t offset=0;offset<loss.size();offset+=8)
        {
            bool different=false;
            for(unsigned channel=0;channel<4;++channel)
            {
                std::uint16_t actual=0,reference=0;
                std::memcpy(&actual,loss.data()+offset+channel*2,2);
                std::memcpy(&reference,normal.data()+offset+channel*2,2);
                need((actual&0x7c00)!=0x7c00,"control half channels finite");
                if(!(actual&0x7fff)) actual=0;
                if(!(reference&0x7fff)) reference=0;
                if(channel<3 && actual!=reference) different=true;
            }
            if(different) ++changed[index];
        }
        pf::writeFile(output/(index?"control-zeroLocals.bin":"control-reorderedBindings.bin"),loss);
        need(changed[index]>0,"selector output responds to omitted or reordered original local cubes");
    }
    bank.reset();
    // empty still owns default only; local publication owners must now expire.
    for(unsigned index=2;index<owners.size();++index) need(owners[index].expired(),"local source leases release with retired bank");
    need(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"debug messages never truncated");
    for(UINT64 index=0;index<messages->GetNumStoredMessages();++index)
    {
        SIZE_T size=0; need(SUCCEEDED(messages->GetMessage(index,nullptr,&size)),"debug message size");
        std::vector<std::uint8_t> bytes(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        need(SUCCEEDED(messages->GetMessage(index,message,&size)),"complete debug message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING)
        { std::cerr<<message->pDescription<<std::endl; need(false,"no bank debug warning/error/corruption"); }
    }
    need(entries.size()==92,"closed bank artifact role inventory");
    std::ofstream report(output/"report.json");
    report<<"{\"schema\":\"firedodo-native-spatial-probe-bank-v1\",\"status\":\"pass\","
        "\"hardwareGPUExecuted\":true,\"sourceNativeGPUGenerated\":true,\"GLImageUploadsToNative\":0,"
        "\"localSceneClaimed\":false,\"packedCopyBitsExact\":true,\"selectorsBitsExact\":true,"
        "\"retainedThroughFence\":true,\"sourceCubeIndices\":[0,17,4],\"irradianceFormat\":\"R11G11B10_FLOAT\","
        "\"radianceFormat\":\"R11G11B10_FLOAT\",\"irradianceResolution\":16,\"radianceResolution\":64,"
        "\"radianceMipLevels\":6,\"copiedPairs\":90,\"selectorPairs\":2,\"pairs\":92,"
        "\"controlsChangedPixels\":{\"reorderedBindings\":"<<changed[0]<<",\"zeroLocals\":"<<changed[1]<<"},\"pairsData\":[";
    for(std::size_t index=0;index<entries.size();++index) { if(index) report<<','; report<<entries[index]; }
    report<<"]}\n"; report.close(); need(bool(report),"publish bank report after all checks");
    std::cout<<"PASS native spatial bank pairs=92 bitExact=1 retainedThroughFence=1 checks="<<checks<<std::endl;
}
}

int main(int argc,char** argv)
{
    spatial_bank_test::cpu();
    if(argc==2 && !std::strcmp(argv[1],"--cpu-only")) return 0;
    ::require(argc==3 && !std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    spatial_bank_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2]))); return 0;
}
