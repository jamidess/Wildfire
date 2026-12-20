// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_NATIVE_LOCAL_BANK_FIXTURE
#error The script supplies the entrypoint-renamed native bank fixture.
#endif
#include FIREDODO_NATIVE_LOCAL_BANK_FIXTURE
#include "../firedodo_native_probe_pbr_source.h"
#include "firedodo_native_pbr_mesh_test.h"
#include "firedodo_native_pbr_lighting_test.h"

namespace local_source_test
{
using namespace firedodo_native;
namespace bank=spatial_bank_test;
namespace pf=probe_filter_test;
namespace material=firedodo_native_test;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
static unsigned checks=0;
static void need(bool condition,const char* message){++checks;::require(condition,message);}
constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

struct Read
{
    Com<ID3D12Resource> buffer;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 bytes=0; UINT width=0,height=0,bpp=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES state,UINT subresource=0)
    {
        const auto desc=resource->GetDesc(); const UINT mip=subresource%desc.MipLevels;
        width=static_cast<UINT>(desc.Width)>>mip; height=desc.Height>>mip;
        bpp=desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT || desc.Format==DXGI_FORMAT_R16G16B16A16_UNORM?8:4;
        device->GetCopyableFootprints(&desc,subresource,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC bd{};bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;bd.Width=bytes;
        bd.Height=bd.DepthOrArraySize=bd.MipLevels=1;bd.SampleDesc.Count=1;bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        need(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"owned raw evidence buffer");
        pf::transition(list,resource,state,D3D12_RESOURCE_STATE_COPY_SOURCE,subresource);
        D3D12_TEXTURE_COPY_LOCATION from{},to{};from.pResource=resource;
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;from.SubresourceIndex=subresource;
        to.pResource=buffer.Get();to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;to.PlacedFootprint=footprint;
        list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        pf::transition(list,resource,D3D12_RESOURCE_STATE_COPY_SOURCE,state,subresource);
    }
    std::vector<std::uint8_t> read() const
    {
        void* data=nullptr;const D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)};
        need(SUCCEEDED(buffer->Map(0,&range,&data)),"map retired evidence");
        std::vector<std::uint8_t> result(std::size_t(width)*height*bpp);
        for(UINT row=0;row<height;++row)std::memcpy(result.data()+std::size_t(row)*width*bpp,
            static_cast<const std::uint8_t*>(data)+footprint.Offset+std::size_t(row)*footprint.Footprint.RowPitch,width*bpp);
        const D3D12_RANGE noWrite{0,0};buffer->Unmap(0,&noWrite);return result;
    }
};

static std::array<float,16> multiply(const std::array<float,16>& a,const std::array<float,16>& b)
{
    std::array<float,16> result{};
    for(unsigned c=0;c<4;++c)for(unsigned r=0;r<4;++r)for(unsigned n=0;n<4;++n)
        result[c*4+r]+=a[n*4+r]*b[c*4+n];
    return result;
}

struct Room
{
    material::PbrMeshFixture assets=material::meshFixture();
    std::array<std::array<PbrMeshVertex,4>,6> vertices{};
    std::array<std::uint32_t,6> indices{{0,1,2,2,1,3}};
    Room()
    {
        for(unsigned face=0;face<6;++face)
        {
            const unsigned axis=face/2,a=(axis+1)%3,b=(axis+2)%3;
            const float sign=face%2?-1.f:1.f;
            for(unsigned corner=0;corner<4;++corner)
            {
                auto& v=vertices[face][corner];v.position[axis]=sign*4;
                v.position[a]=(corner&1)?4.f:-4.f;v.position[b]=(corner&2)?4.f:-4.f;
                v.normal[axis]=-sign;v.tangent[a]=1;v.tangent[3]=1;
                v.uv={{float(corner&1),float((corner>>1)&1)}};
                v.color={{static_cast<std::uint8_t>(100+face*20),180,210,255}};
            }
        }
        assets.material.doubleSided=true;assets.material.emissiveColor={{.03f,.02f,.01f}};
        for(std::size_t at=3;at<assets.textures[0].mips[0].bytes.size();at+=4)
            assets.textures[0].mips[0].bytes[at]=255;
        assets.textures[0].revision=skyTextureContentRevision(assets.textures[0]);
    }
    PbrMeshSnapshot capture(Id frame) const
    {
        std::array<PbrMeshDrawSource,6> draws;
        for(unsigned face=0;face<6;++face)
        {
            auto& draw=draws[face];draw=assets.source(6100+face);draw.vertices=vertices[face].data();
            draw.indices=indices.data();draw.indexCount=6;
        }
        PbrMeshSnapshot result;
        need(result.capture({frame,1,6010,1},draws.data(),draws.size())==GrassCheck::Ready,"nonempty original room geometry owned");
        return result;
    }
    GrassFrameView view(const ReflectionProbeFaceObservation& observation) const
    {
        GrassFrameView result;result.width=observation.extent.width;result.height=observation.extent.height;
        GrassDrawMatrices matrices;matrices.modelView=treeMatrixFromOpenGL(observation.view);
        matrices.modelViewProjection=treeClipFromOpenGL(multiply(observation.projection,observation.view));
        for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)matrices.normalTransform[r*4+c]=observation.view[c*4+r];
        result.matrices.assign(6,matrices);return result;
    }
};

static SpatialProbeVolumeSnapshot volume(const ReflectionProbeFaceObservation& face,bool zeroIrradiance)
{
    const bool bounce=face.phase==ReflectionProbeSourcePhase::Bounce;
    const float rad=bounce?1.f:.5f,irr=bounce?1.f:0.f;
    WaterProbeInfluence global;global.sphere={{0,0,0,4096}};global.parameters={{irr,rad,1,0}};global.index={{0,-1,0,0}};
    WaterProbeInfluence own;own.sphere={{0,0,0,20}};own.parameters={{irr,rad,.05f,0}};own.index={{17,0,1,1}};own.neighbors={2};
    if(zeroIrradiance)own.parameters[0]=0;
    WaterProbeInfluence other;other.sphere={{0,0,-3,7}};other.parameters={{irr,rad,.05f,0}};other.index={{4,-1,0,1}};
    std::array<std::int32_t,256> buckets;buckets.fill(1);
    WaterProbeVolumeSnapshot observed;
    need(observed.capture(face.frame,31,750,258,{global,own,other},buckets)==WaterProbeVolumeCheck::Ready,"actual source-eye volume metadata");
    std::array<float,9> rotation{};
    for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)rotation[r*3+c]=face.view[r*4+c];
    SpatialProbeVolumeSnapshot result;
    need(result.capture(face.frame,31,3,std::move(observed),rotation)==SpatialProbeCheck::Ready,"phase-specific metadata without cube images");
    return result;
}

struct Source final:ReflectionProbeNativeSourceDraw
{
    Com<ID3D12Device> device;Com<ID3D12CommandQueue> queue;
    ReflectionProbeUpdateConfig config;ReflectionProbeUpdateIdentity identity;
    std::vector<NativeSpatialProbeElement> elements;
    bool missingGeometry=false,zeroIrradiance=false;
    ProbePbrSourceDraw translated;
    Read sourceRead;
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override
    {
        if(missingGeometry)
        {
            const float clear[4]{0,0,0,0};list->ClearRenderTargetView(rtv,clear,0,nullptr);
        }
        else
        {
            auto snapshot=volume(observation,zeroIrradiance);
            elements[1].expectedIdentity=identity;
            const auto reject=[&](std::uint32_t cube,Id generation,ReflectionProbeSourcePhase phase,
                const ReflectionProbeGpuSourceInputs& inputs,const std::vector<NativeSpatialProbeElement>& bank) {
                NativeSourceSpatialProbeResources invalid;
                need(FAILED(invalid.create(device.Get(),queue.Get(),snapshot,bank,cube,generation,phase,inputs,config)) &&
                    !invalid.ready(),"wrong source phase/generation/identity/scalars fail before recording");
            };
            reject(17,0,observation.phase,environment,elements);
            reject(17,1,observation.phase==ReflectionProbeSourcePhase::Direct?
                ReflectionProbeSourcePhase::Bounce:ReflectionProbeSourcePhase::Direct,environment,elements);
            reject(99,1,observation.phase,environment,elements);
            auto foreign=elements;++foreign[1].expectedIdentity.epoch;
            reject(17,1,observation.phase,environment,foreign);
            auto wrongScale=environment;wrongScale.radianceScale=observation.phase==ReflectionProbeSourcePhase::Direct?.75f:.5f;
            reject(17,1,observation.phase,wrongScale,elements);
            Room room;const auto mesh=room.capture(observation.frame);const auto view=room.view(observation);
            Frame frame;frame.number=observation.frame;frame.reset=Reset::FirstFrame;
            auto wrongFrame=frame;++wrongFrame.number;
            ProbePbrGeometryFrame rejectedGeometry;
            need(rejectedGeometry.record(device.Get(),list,mesh,view,wrongFrame,observation.extent)==E_INVALIDARG &&
                !rejectedGeometry.attempted(),"geometry rejects another source-eye frame before commands");
            auto pbr=material::pbrLightingFixture(observation.frame);pbr.radiance.clear();pbr.irradiance.clear();
            pbr.inverseProjection=terrainLightingInverseProjection(observation.projection);
            pbr.environmentTransform=snapshot.environmentTransform();pbr.maxProbeLod=5;
            pbr.radianceScale=snapshot.volume().influences()[0].parameters[1];
            pbr.irradianceScale=snapshot.volume().influences()[0].parameters[0];
            TerrainLightingParameters parameters;parameters.sunlight={{.4f,.5f,.65f}};
            parameters.ambient={{.2f,.15f,.1f}};parameters.preExposure=1;
            auto packet=std::make_shared<ProbePbrSourcePacket>();
            packet->producerIdentity=identity;packet->generation=1;packet->config=config;packet->observation=observation;
            packet->volume=snapshot;packet->bank=elements;packet->updatingCube=17;
            packet->geometry=mesh;packet->view=view;packet->lighting=parameters;packet->pbr=pbr;
            auto wrongPacket=std::make_shared<ProbePbrSourcePacket>(*packet);++wrongPacket->observation.frame;
            ProbePbrSourceDraw rejectedSource;
            need(rejectedSource.create(device.Get(),queue.Get(),wrongPacket)==E_INVALIDARG&&!rejectedSource.created(),
                "packet camera/frame drift rejects before source recording");
            need(SUCCEEDED(translated.create(device.Get(),queue.Get(),packet)),"production source callback owns immutable packet");
            // The caller still holds a mutable alias. The production callback
            // must own its copy, not observe these changes in a later stage.
            ++packet->observation.frame;packet->geometry.clear();packet->view={};
            const auto result=translated.record(list,target,rtv,observation,environment);
            if(FAILED(result))std::cerr<<translated.diagnostics()<<std::endl;
            need(SUCCEEDED(result)&&translated.recorded()&&translated.lightingFrame().spatialProbesEnabled(),
                "production PBR source callback consumes actual native spatial feedback");
            need(translated.feedbackBinding()&&translated.feedbackBinding()->validFor(device.Get(),list,observation.frame),
                "production source binding retains exact face/list/frame");
            need(translated.record(list,target,rtv,observation,environment)==E_UNEXPECTED,"production source callback refuses replay");
        }
        sourceRead.record(device.Get(),list,target,D3D12_RESOURCE_STATE_RENDER_TARGET);return S_OK;
    }
};

struct Run
{
    std::unique_ptr<ReflectionProbeGpuProducer> producer;
    ReflectionProbeNativeGeneration publication;
    std::vector<std::shared_ptr<Source>> draws;
    std::array<std::vector<std::uint8_t>,12> source;
    std::array<std::vector<std::uint8_t>,36> radiance;
};

static Run run(ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::vector<NativeSpatialProbeElement>& seed,unsigned ordinal,const std::filesystem::path& folder)
{
    Run result;result.producer=std::make_unique<ReflectionProbeGpuProducer>();
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    config.sourceDomain=ReflectionProbeSourceDomain::BoundedPbrGeometry;
    ReflectionProbeUpdateIdentity identity{900,901,30+ordinal,2000+ordinal,0,0};
    need(SUCCEEDED(result.producer->create(device,queue,identity,config)),"real source producer");
    identity=result.producer->policy().identity();
    pf::producerUntil(*result.producer,[&]{return result.producer->retired();});
    need(SUCCEEDED(result.producer->begin(1)),"source direct cycle begins");
    for(unsigned phase=0;phase<2;++phase)
    {
        if(phase)pf::producerUntil(*result.producer,[&]{return result.producer->policy().stage()==ReflectionProbeUpdateStage::BounceFaces;});
        for(unsigned face=0;face<6;++face)
        {
            auto draw=std::make_shared<Source>();draw->device=device;draw->queue=queue;
            draw->identity=identity;draw->config=config;draw->elements=seed;
            draw->missingGeometry=ordinal==1;draw->zeroIrradiance=ordinal==2;
            auto observation=pf::producerObservation(config,1,phase,face);observation.origin={{0,0,0}};
            need(SUCCEEDED(result.producer->recordFace(observation,draw)),"actual source callback enters producer");
            result.draws.push_back(std::move(draw));
        }
    }
    pf::producerUntil(*result.producer,[&]{return result.producer->published().valid()&&result.producer->retired();});
    result.publication=result.producer->published();
    for(unsigned index=0;index<12;++index)
    {
        result.source[index]=result.draws[index]->sourceRead.read();
        pf::writeFile(folder/("case"+std::to_string(ordinal)+"-source"+std::to_string(index)+".bin"),result.source[index]);
    }
    CloudCommandContext reads;need(SUCCEEDED(reads.create(device,queue))&&SUCCEEDED(reads.begin()),"published output evidence list");
    std::array<Read,36> rad;
    for(unsigned face=0;face<6;++face)for(unsigned mip=0;mip<6;++mip)
        rad[face*6+mip].record(device,reads.list(),result.publication.radiance.resource(),
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,mip+face*6);
    need(SUCCEEDED(reads.submit())&&SUCCEEDED(reads.wait(30000)),"published output read fence retires");
    for(unsigned index=0;index<36;++index)
    {
        result.radiance[index]=rad[index].read();
        pf::writeFile(folder/("case"+std::to_string(ordinal)+"-radiance"+std::to_string(index)+".bin"),result.radiance[index]);
    }
    return result;
}

static void cpu()
{
    ReflectionProbeUpdateConfig pbr;pbr.resolution=64;pbr.probeLevel=3;
    pbr.sourceDomain=ReflectionProbeSourceDomain::BoundedPbrGeometry;
    auto environment=pbr;environment.sourceDomain=ReflectionProbeSourceDomain::DefaultEnvironment;
    need(reflectionProbeSourceStorageCompatible(pbr,environment)&&!(pbr==environment),
        "source-only storage compatibility preserves distinct certified domains");
    auto wrong=environment;wrong.resolution=128;
    need(!reflectionProbeSourceStorageCompatible(pbr,wrong),"source storage rejects different resolution");
    wrong=environment;wrong.probeLevel=2;
    need(!reflectionProbeSourceStorageCompatible(pbr,wrong),"source storage rejects different probe level");
    wrong=environment;wrong.shadows=true;
    need(!reflectionProbeSourceStorageCompatible(pbr,wrong),"source storage rejects different shadow profile");
    wrong=environment;wrong.sourceDomain=static_cast<ReflectionProbeSourceDomain>(255);
    need(!reflectionProbeSourceStorageCompatible(pbr,wrong),"source storage rejects uncertified domain");
    NativeSourceSpatialProbeResources invalid;SpatialProbeVolumeSnapshot snapshot;
    need(invalid.create(nullptr,nullptr,snapshot,{},17,1,ReflectionProbeSourcePhase::Direct,{}, {})==E_INVALIDARG,
        "source environment cannot fabricate native leases");
    need(!invalid.binding()&&!invalid.record(nullptr,nullptr),"uncreated source bank unavailable");
    ProbePbrGeometryFrame geometry;Frame frame;frame.number=1;
    need(geometry.record(nullptr,nullptr,{}, {},frame,{256,256})==E_INVALIDARG&&!geometry.attempted(),
        "missing geometry refuses recording before commands");
    Room room;need(room.capture(1).draws().size()==6,"authored geometry is nonempty");
    std::cout<<"PASS local source CPU controls="<<checks<<" GPUExecuted=0"<<std::endl;
}

static void gpu(const std::filesystem::path& folder)
{
    need(!std::filesystem::exists(folder)&&std::filesystem::create_directories(folder),"create-only local source evidence");
    Com<ID3D12Debug> debug;need(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"hardware debug layer");debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;
    need(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index)
    {DXGI_ADAPTER_DESC1 desc{};need(SUCCEEDED(adapter->GetDesc1(&desc)),"adapter identity");
     if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<desc.Description<<std::endl;break;}adapter.Reset();}
    need(device!=nullptr,"actual hardware only");Com<ID3D12InfoQueue> messages;
    need(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(1000000)),"full debug queue");
    D3D12_COMMAND_QUEUE_DESC qd{};Com<ID3D12CommandQueue> queue;
    need(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"actual direct queue");
    auto shader=std::make_shared<pf::ProducerPipeline>(device.Get());
    std::vector<NativeSpatialProbeElement> seed(3);
    std::array<std::unique_ptr<ReflectionProbeGpuProducer>,2> external;
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    for(unsigned index=0;index<2;++index)
    {
        external[index]=std::make_unique<ReflectionProbeGpuProducer>();
        ReflectionProbeUpdateIdentity identity{900,901,10+index,1000+index,0,0};
        need(SUCCEEDED(external[index]->create(device.Get(),queue.Get(),identity,config)),"other probe native producer");
        auto publication=bank::produce(*external[index],device.Get(),shader,1,1+index*5);
        seed[index?2:0]={index?4u:0u,publication.witness->identity,publication};
    }
    seed[1].cubeIndex=17;
    auto baseline=run(device.Get(),queue.Get(),seed,0,folder);
    auto noGeometry=run(device.Get(),queue.Get(),seed,1,folder);
    auto noIrradiance=run(device.Get(),queue.Get(),seed,2,folder);
    unsigned geometrySourceChanged=0,bounceChanged=0,radianceChanged=0,geometryRadianceChanged=0;
    for(unsigned index=0;index<12;++index)
    {
        if(baseline.source[index]!=noGeometry.source[index])++geometrySourceChanged;
        if(index<6)need(baseline.source[index]==noIrradiance.source[index],"irradiance-loss control leaves direct sources exact");
        else if(baseline.source[index]!=noIrradiance.source[index])++bounceChanged;
    }
    for(unsigned index=0;index<36;++index)
    {
        if(baseline.radiance[index]!=noIrradiance.radiance[index])++radianceChanged;
        if(baseline.radiance[index]!=noGeometry.radiance[index])++geometryRadianceChanged;
    }
    need(geometrySourceChanged==12&&bounceChanged==6&&radianceChanged>0&&geometryRadianceChanged>0,
        "real geometry and fresh irradiance both affect published outputs");
    need(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"debug queue not truncated");
    bool debugFailure=false;
    for(UINT64 index=0;index<messages->GetNumStoredMessages();++index)
    {SIZE_T size=0;need(SUCCEEDED(messages->GetMessage(index,nullptr,&size)),"debug size");std::vector<std::uint8_t> bytes(size);
     auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());need(SUCCEEDED(messages->GetMessage(index,message,&size)),"debug message");
     if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING){std::cerr<<message->pDescription<<std::endl;debugFailure=true;}}
    need(!debugFailure,"no source warning/error/corruption");
    std::ofstream report(folder/"report.json");
    report<<"{\"schema\":\"firedodo-native-local-source-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,"
        "\"liveViewerCaptureClaimed\":false,\"GLParityClaimed\":false,\"GLImageUploadsToNative\":0,\"cases\":3,"
        "\"sourceFacesPerCase\":12,\"radianceSubresourcesPerCase\":36,\"sourceResolution\":256,\"radianceResolution\":64,"
        "\"geometryDrawsPerFace\":6,\"geometrySourceChangedFaces\":"<<geometrySourceChanged
        <<",\"geometryChangedRadianceSubresources\":"<<geometryRadianceChanged
        <<",\"freshIrradianceChangedBounceFaces\":"<<bounceChanged<<",\"freshIrradianceChangedRadianceSubresources\":"<<radianceChanged<<"}\n";
    report.close();need(bool(report),"local source report committed");
    std::cout<<"PASS native PBR source -> phase bank -> native filter publication checks="<<checks<<std::endl;
}
}
int main(int argc,char** argv)
{
    local_source_test::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
    ::require(argc==3&&!std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    local_source_test::gpu(std::filesystem::absolute(std::filesystem::u8path(argv[2])));return 0;
}
