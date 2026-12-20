// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual producer leases -> actual terrain deferred lighting. Constant binary
// original assets admit an exact independent CPU upload reference after the
// stock packed/half storage steps. Neither GL
// pixels nor native readback pixels are ever used to construct native inputs.
#ifndef FIREDODO_NATIVE_BINDING_FILTER_FIXTURE
#error The test script supplies the entrypoint-renamed, otherwise unchanged filter fixture.
#endif
#include FIREDODO_NATIVE_BINDING_FILTER_FIXTURE
#include "firedodo_native_pbr_lighting_test.h"
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"
#include "../firedodo_native_reflection_probe_viewer_scope.h"
#include <functional>

namespace probe_binding_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
namespace material=firedodo_native_test;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=16;
constexpr Id frameNumber=1409;
constexpr std::array<float,3> base{{.0625f,.125f,.25f}};
static unsigned checks=0;
static unsigned cubeMaximumUnits=0;
static unsigned publicationSelections=0,scopeDriftRejections=0,legacyRuntimeComparisons=0;
static ID3D12InfoQueue* debugQueue=nullptr;
static std::vector<std::pair<UINT64,UINT64>> inheritedSamplerRanges;
struct InheritedSamplerScope {
    UINT64 start=debugQueue?debugQueue->GetNumStoredMessages():0;
    ~InheritedSamplerScope(){if(debugQueue)inheritedSamplerRanges.push_back({start,debugQueue->GetNumStoredMessages()});}
};
static void check(bool value,const std::string& message) { ++checks; ::require(value,message); }

struct BinaryPipeline
{
    Com<ID3D12RootSignature> root;
    Com<ID3D12PipelineState> pipeline;
    explicit BinaryPipeline(ID3D12Device* device)
    {
        const char* source=R"HLSL(
cbuffer Weights:register(b0){float radianceScale;float irradianceScale;float2 padding;};
TextureCube<float4> priorRadiance:register(t0);
TextureCube<float4> freshIrradiance:register(t1);
SamplerState linearClamp:register(s0);
struct V{float4 position:SV_Position;};
V vs(uint id:SV_VertexID){const float2 p[4]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(1,1)};
 V o;o.position=float4(p[id]*float2(1,-1),0,1);return o;}
float4 ps(V input):SV_Target{
 // Original authored assets sit two packed storage steps above the binary
 // filtered reference. The stock Gaussian weights sum to .9999, and its
 // packed->half->packed checkpoints do not preserve a boundary power of two.
 float3 value=irradianceScale>0?float3(.06640625,.1328125,.28125):float3(.064453125,.12890625,.265625);
 value+=priorRadiance.SampleLevel(linearClamp,float3(0,0,1),0).rgb*radianceScale;
 if(irradianceScale>0)value+=freshIrradiance.SampleLevel(linearClamp,float3(0,0,1),0).rgb*irradianceScale;
 return float4(value,.5);}
)HLSL";
        Com<ID3DBlob> vs,ps,error,serialized;
        check(SUCCEEDED(D3DCompile(source,std::strlen(source),"original-binary-source",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error)),"compile original native binary source VS");
        error.Reset();
        check(SUCCEEDED(D3DCompile(source,std::strlen(source),"original-binary-source",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error)),"compile source which samples actual native cubes");
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER roots[2]{};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[0].Constants.Num32BitValues=4; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[1].DescriptorTable={1,&range}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; sampler.MaxLOD=D3D12_FLOAT32_MAX;
        sampler.MaxAnisotropy=1; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd={2,roots,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
        check(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)) &&
            SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
                IID_PPV_ARGS(&root))),"original native source root and immutable cube samplers");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature=root.Get(); pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()}; pd.SampleMask=UINT_MAX;
        pd.SampleDesc.Count=1; pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=1;
        pd.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pf::sourcePipelineDefaults(pd);
        check(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline))),"binary native source PSO");
    }
};

struct BinaryDraw final:ReflectionProbeNativeSourceDraw
{
    Com<ID3D12Device> device;
    std::shared_ptr<BinaryPipeline> pipeline;
    Com<ID3D12DescriptorHeap> descriptors;
    ReflectionProbeGpuSourceInputs observed;
    BinaryDraw(ID3D12Device* value,std::shared_ptr<BinaryPipeline> shader):device(value),pipeline(std::move(shader)) {}
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource*,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation&,const ReflectionProbeGpuSourceInputs& inputs) override
    {
        check(inputs.matchesDevice(device.Get()),"producer callback supplies real same-device typed leases");
        observed=inputs;
        D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; hd.NumDescriptors=2;
        HRESULT hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&descriptors)); if(FAILED(hr)) return hr;
        auto destination=descriptors->GetCPUDescriptorHandleForHeapStart(); auto view=inputs.radiance.srv();
        device->CreateShaderResourceView(inputs.radiance.resource(),&view,destination);
        destination.ptr+=device->GetDescriptorHandleIncrementSize(hd.Type);
        if(inputs.irradiance.valid()) view=inputs.irradiance.srv();
        device->CreateShaderResourceView(inputs.irradiance.resource(),&view,destination);
        list->SetGraphicsRootSignature(pipeline->root.Get()); list->SetPipelineState(pipeline->pipeline.Get());
        ID3D12DescriptorHeap* heaps[]={descriptors.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(1,descriptors->GetGPUDescriptorHandleForHeapStart());
        const float weights[]={inputs.radianceScale,inputs.irradianceScale,0,0};
        list->SetGraphicsRoot32BitConstants(0,4,weights,0);
        const D3D12_VIEWPORT viewport={0,0,float(pf::sourceSize),float(pf::sourceSize),0,1};
        const D3D12_RECT rect={0,0,LONG(pf::sourceSize),LONG(pf::sourceSize)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&rect);
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4,1,0,0); return S_OK;
    }
};

static void glSource(pf::GlOracle& gl,GLuint prior,GLuint fresh,float radianceScale,float irradianceScale)
{
    // Independently authored GLSL; the original binary constants are the only
    // common assets. Native source images do not originate in this context.
    const auto program=gl.program(pf::shader("class1/interface/splattexturerectV.glsl"),R"GLSL(
uniform samplerCubeArray priorRadiance;uniform samplerCubeArray freshIrradiance;
uniform float radianceScale;uniform float irradianceScale;out vec4 frag_color;
void main(){vec3 color=irradianceScale>0?vec3(.06640625,.1328125,.28125):vec3(.064453125,.12890625,.265625);
 color+=textureLod(priorRadiance,vec4(0,0,1,0),0).rgb*radianceScale;
 if(irradianceScale>0)color+=textureLod(freshIrradiance,vec4(0,0,1,0),0).rgb*irradianceScale;
 frag_color=vec4(color,.5);}
)GLSL");
    gl.api.glUseProgram(program);
    gl.api.glUniform1i(gl.api.glGetUniformLocation(program,"priorRadiance"),0);
    gl.api.glUniform1i(gl.api.glGetUniformLocation(program,"freshIrradiance"),1);
    gl.api.glUniform1f(gl.api.glGetUniformLocation(program,"radianceScale"),radianceScale);
    gl.api.glUniform1f(gl.api.glGetUniformLocation(program,"irradianceScale"),irradianceScale);
    gl.api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,prior);
    gl.api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,fresh?fresh:prior);
    for(unsigned face=0;face<6;++face) { gl.target(gl.faces[face],pf::sourceSize); gl.draw(program); }
    gl.api.glActiveTexture(GL_TEXTURE0);
    for(unsigned face=0;face<6;++face) { gl.sourceFace(face); gl.vertical(face); gl.mips(face); }
}

static std::uint32_t packedConstant(float multiplier)
{
    std::uint32_t result=0;
    for(unsigned c=0;c<3;++c)
    {
        int exponent=0; const float fraction=std::frexp(base[c]*multiplier,&exponent);
        check(fraction==.5f,"analytic probe reference contains exact positive binary powers only");
        const unsigned mantissa=c==2?5u:6u,shift=c==0?0u:c==1?11u:22u;
        result|=static_cast<std::uint32_t>((exponent-1+15)<<mantissa)<<shift;
    }
    return result;
}

static void probeEvidence(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeNativeCube& cube,pf::GlOracle& gl,GLuint image,float multiplier,
    const std::filesystem::path& folder,const std::string& label)
{
    CloudCommandContext commands;
    check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"probe verification caller list");
    const unsigned levels=cube.info().mipLevels;
    std::vector<pf::Readback> reads(levels*6);
    for(unsigned face=0;face<6;++face) for(unsigned mip=0;mip<levels;++mip)
        reads[face*levels+mip].record(device,commands.list(),cube.resource(),mip+face*levels);
    check(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"probe evidence retires before mapping");
    const auto expected=packedConstant(multiplier);
    for(unsigned face=0;face<6;++face) for(unsigned mip=0;mip<levels;++mip)
    {
        const auto native=reads[face*levels+mip].read(true);
        const auto reference=gl.read(image,cube.info().extent.width>>mip,false,int(face),mip);
        check(native.size()==reference.size(),"complete independent stock GL/native constant probe pair");
        const auto name=label+"-face"+std::to_string(face)+"-mip"+std::to_string(mip);
        pf::writeFile(folder/(name+"-native.bin"),native); pf::writeFile(folder/(name+"-gl.bin"),reference);
        for(std::size_t at=0;at<native.size();at+=4)
        {
            // The filter's inherited contract is one representable packed
            // format step, including reciprocal/RT storage rounding. Typed
            // binding does not introduce a stronger all-mip identity claim.
            // The independent authored CPU provider below still requires
            // exact consumer output bits at the fixture's sampled LOD2.25.
            for(unsigned channel=0;channel<3;++channel) {
                const auto a=pf::channel(pf::wordAt(native,at),channel),
                    b=pf::channel(pf::wordAt(reference,at),channel),e=pf::channel(expected,channel);
                const auto difference=a>b?a-b:b-a;
                cubeMaximumUnits=std::max(cubeMaximumUnits,difference);
                check(pf::finiteChannel(a,channel) && pf::finiteChannel(b,channel) &&
                    difference<=pf::packedBound,"complete cube pair retains the inherited packed-format bound");
                check((b>e?b-e:e-b)<=pf::packedBound,
                    "independent stock GL filter retains the original analytic reference bound");
            }
        }
    }
}

struct Surface
{
    TerrainRenderer producer;
    LegacyMaterialRenderer legacyProducer;
    TerrainSceneFrameOwner owner;
    TerrainSceneInput input;
    bool legacy=false;
    Surface(ID3D12Device* device,ID3D12CommandQueue* queue,bool legacyMaterial=false):legacy(legacyMaterial)
    {
        InheritedSamplerScope inheritedSamplers;
        if(legacy)
        {
            auto fixture=material::legacyFixture();
            for(auto& vertex:fixture.vertices)
            {
                vertex.normal={{0,0,1}}; vertex.tangent={{1,0,0,1}};
                vertex.color={{153,204,89,255}};
            }
            fixture.material.hasNormalMap=fixture.material.hasSpecularMap=false;
            fixture.material.minimumAlpha=0; fixture.material.emissiveBrightness=0;
            // Opaque original diffuse assets; gloss and environment remain
            // observable independent consumers of native radiance.
            for(std::size_t at=3;at<fixture.textures[0].mips[0].bytes.size();at+=4)
                fixture.textures[0].mips[0].bytes[at]=255;
            fixture.textures[0].revision=skyTextureContentRevision(fixture.textures[0]);
            auto snapshot=fixture.capture(frameNumber);
            check(SUCCEEDED(legacyProducer.create(device,queue,material::legacyConfig(CloudTargetLayout::ViewerHDR),snapshot)) &&
                SUCCEEDED(legacyProducer.record(snapshot,material::legacyView())),"actual opaque legacy MATERIAL producer");
            TerrainOutputSnapshot output;
            check(SUCCEEDED(legacyProducer.snapshot(output)) && SUCCEEDED(legacyProducer.submit()) &&
                SUCCEEDED(legacyProducer.wait(30000)),"actual legacy MATERIAL G-buffer retires before adoption");
            Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame;
            check(owner.adopt(std::move(output),frame,{side,side},input,Opaque),"typed opaque legacy MATERIAL adoption");
            return;
        }
        auto fixture=material::pbrTerrainFixture(-1,true);
        fixture.texture(TerrainTextureRole::PaintMap).mips[0].bytes={{0,0,0,255}};
        fixture.texture(TerrainTextureRole::MetalRough0).mips[0].bytes={{128,255,255,255}};
        fixture.material.slots[0].metallic=.35f; fixture.material.slots[0].roughness=.45f;
        const auto snapshot=fixture.capture();
        TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
        check(SUCCEEDED(producer.create(device,queue,config,snapshot)),"actual terrain material producer");
        TerrainFrameView view; view.width=view.height=side; view.matrices={material::terrainPoolMatrices()};
        check(SUCCEEDED(producer.record(snapshot,view)),"draw original terrain geometry and material assets");
        TerrainOutputSnapshot output;
        check(SUCCEEDED(producer.snapshot(output)) && SUCCEEDED(producer.submit()) &&
            SUCCEEDED(producer.wait(30000)),"real terrain G-buffer retires before adoption");
        Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame;
        check(owner.adopt(std::move(output),frame,{side,side},input,Terrain),"typed actual terrain scene adoption");
    }
};

static WaterProbeSnapshot cpuCube(unsigned width,unsigned levels,float multiplier,Id resource)
{
    // These image values are authored directly from the original analytic
    // assets, not obtained from either API's rendered/filtered images.
    std::vector<WaterProbeMip> mips;
    for(unsigned level=0;level<levels;++level)
    {
        WaterProbeMip mip; mip.width=mip.height=width>>level;
        mip.rgba.resize(std::size_t(mip.width)*mip.height*6*4);
        for(std::size_t pixel=0;pixel<mip.rgba.size()/4;++pixel)
        {
            for(unsigned c=0;c<3;++c) mip.rgba[pixel*4+c]=base[c]*multiplier;
            mip.rgba[pixel*4+3]=1;
        }
        mips.push_back(std::move(mip));
    }
    WaterProbeSnapshot result;
    check(result.capture(frameNumber,1,resource,1,std::move(mips))==WaterProbeCheck::Ready,"analytic CPU control cube");
    return result;
}

static TerrainPbrLightingSnapshot packet(const ReflectionProbeGpuSourceInputs& environment,bool legacy=false)
{
    auto result=legacy?material::legacyLightingSnapshot(frameNumber,material::LegacyLightingFixture{}):
        material::pbrLightingFixture(frameNumber);
    result.radiance.clear(); result.irradiance.clear();
    result.maxProbeLod=static_cast<float>(environment.radiance.info().mipLevels-1);
    result.radianceScale=environment.radianceScale; result.irradianceScale=environment.irradianceScale;
    const auto metadata=environment.metadata();
    check(result.validFor(frameNumber,&metadata) && !result.validFor(frameNumber),"explicit native metadata admits no fake CPU-ready bank");
    return result;
}

static HRESULT lighting(TerrainLightingDiagnosticFrame& result,ID3D12Device* device,
    ID3D12GraphicsCommandList* list,const TerrainDeferredSceneFrame& scene,
    const TerrainPbrLightingSnapshot& pbr,const ReflectionProbeGpuSourceInputs* environment,bool legacy=false)
{
    InheritedSamplerScope inheritedSamplers;
    TerrainLightingParameters light; light.ambient={{.2f,.15f,.1f}}; light.sunlight={{.4f,.5f,.65f}};
    return result.record(device,list,scene,light,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&pbr,
        legacy,nullptr,nullptr,nullptr,nullptr,nullptr,{},nullptr,nullptr,false,false,environment,false);
}

struct PublicationSelection
{
    ReflectionProbeViewerScope captured,current;
    ReflectionProbeUpdateIdentity producer;
    std::shared_ptr<const ReflectionProbePublishedGeneration> witness;
    bool valid() const { return reflectionProbeViewerPublicationValid(captured,current,producer,witness); }
};

static ReflectionProbeViewerScope viewerScope(const ReflectionProbeUpdateIdentity& identity,
    const ReflectionProbeUpdateConfig& config)
{
    ReflectionProbeViewerScope result;
    result.backend=identity.backend; result.provider=identity.provider; result.defaultProbe=identity.defaultProbe;
    result.backendEpoch=identity.epoch; result.managerEpoch=identity.epoch; result.config=config;
    // This fixture's retained viewer scheduling witness is deliberately a
    // different identity domain from the producer's actual COM queue token.
    result.queue=607;
    return result;
}

static HRESULT selectedLighting(TerrainLightingDiagnosticFrame& result,ID3D12Device* device,
    ID3D12GraphicsCommandList* list,const TerrainDeferredSceneFrame& scene,
    const TerrainPbrLightingSnapshot& pbr,const ReflectionProbeGpuSourceInputs& environment,
    const PublicationSelection& selection,bool legacy)
{
    if(!selection.valid()) return E_PENDING;
    if(!environment.matchesIdentity(selection.producer) ||
        environment.radiance.artifact().owner().get()!=selection.witness->radiance.owner().get() ||
        environment.irradiance.artifact().owner().get()!=selection.witness->irradiance.owner().get() ||
        environment.radiance.info().resource!=selection.witness->radiance.info().resource ||
        environment.irradiance.info().resource!=selection.witness->irradiance.info().resource) return E_INVALIDARG;
    ++publicationSelections;
    return lighting(result,device,list,scene,pbr,&environment,legacy);
}

static void colorRead(ID3D12Device* device,ID3D12GraphicsCommandList* list,
    ID3D12Resource* color,pf::Readback& read)
{
    // Preserve the lighting frame's public COPY_SOURCE boundary after the
    // reusable filter readback observer temporarily enters its PSR contract.
    pf::transition(list,color,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    read.record(device,list,color);
    pf::transition(list,color,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
}

static bool differentRgb(const std::vector<std::uint8_t>& first,const std::vector<std::uint8_t>& second)
{
    check(first.size()==second.size() && first.size()==std::size_t(side)*side*8,
        "opaque response control observes every original half RGB pixel");
    for(std::size_t at=0;at<first.size();at+=8)
        if(std::memcmp(first.data()+at,second.data()+at,6)!=0) return true;
    return false;
}

static std::vector<std::uint8_t> compareLighting(ID3D12Device* device,ID3D12CommandQueue* queue,
    const Surface& surface,const ReflectionProbeGpuSourceInputs& environment,float radianceMultiplier,
    float irradianceMultiplier,const std::filesystem::path& folder,const std::string& label,
    const std::function<void()>& releaseCaller={},const PublicationSelection* selection=nullptr,bool persist=true)
{
    auto nativePacket=packet(environment,surface.legacy); auto cpuPacket=nativePacket;
    cpuPacket.radiance=cpuCube(pf::resolution,pf::levelCount(pf::resolution),radianceMultiplier,7001);
    cpuPacket.irradiance=cpuCube(16,1,irradianceMultiplier,7002);
    check(cpuPacket.validFor(frameNumber),"unchanged CPU snapshot/upload reference remains valid");
    CloudCommandContext commands;
    check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"terrain binding caller-list commands");
    TerrainDeferredSceneFrame scene;
    check(SUCCEEDED(scene.record(device,commands.list(),surface.input)),"real native terrain deferred scene");
    auto native=std::make_unique<TerrainLightingDiagnosticFrame>(); TerrainLightingDiagnosticFrame cpu;
    auto mixed=cpuPacket; TerrainLightingDiagnosticFrame invalid;
    check(lighting(invalid,device,commands.list(),scene,mixed,&environment,surface.legacy)==E_INVALIDARG && !invalid.color(),
        "mixed native leases/CPU image banks rejected before GPU work");
    check(SUCCEEDED(selection?selectedLighting(*native,device,commands.list(),scene,nativePacket,environment,*selection,surface.legacy):
        lighting(*native,device,commands.list(),scene,nativePacket,&environment,surface.legacy)),"actual typed native ordinary opaque probe binding");
    check(native->nativeDefaultProbes() && native->defaultProbeUploadCount()==0,"native path has no probe upload resource or copy");
    check(SUCCEEDED(lighting(cpu,device,commands.list(),scene,cpuPacket,nullptr,surface.legacy)) &&
        !cpu.nativeDefaultProbes() && cpu.defaultProbeUploadCount()==2,"unchanged CPU control owns two actual probe uploads");
    pf::Readback nativeRead,cpuRead;
    colorRead(device,commands.list(),native->color(),nativeRead); colorRead(device,commands.list(),cpu.color(),cpuRead);
    pf::Gate held(device,queue);
    check(SUCCEEDED(commands.submit()) && commands.ready()==E_PENDING,"consumer queue held before native cube reads retire");
    nativePacket={}; cpuPacket={};
    if(releaseCaller) releaseCaller();
    held.release(); check(SUCCEEDED(commands.wait(30000)),"consumer ownership survives released caller packets and producer");
    const auto actual=nativeRead.read(true),reference=cpuRead.read(true);
    check(actual==reference,"every original half output bit matches the independent analytic CPU-upload provider");
    if(persist)
    {
        pf::writeFile(folder/(label+"-native-half.bin"),actual);
        pf::writeFile(folder/(label+"-cpu-half.bin"),reference);
    }
    if(surface.legacy) ++legacyRuntimeComparisons;
    native.reset(); return actual;
}

static void cpu()
{
    const auto old=material::pbrLightingFixture(frameNumber);
    check(old.validFor(frameNumber),"original CPU PBR fixture remains admissible");
    auto empty=old; empty.radiance.clear(); empty.irradiance.clear();
    check(!empty.validFor(frameNumber),"empty CPU banks remain invalid on old API");
    ReflectionProbeSourceInputs absent;
    check(!empty.validFor(frameNumber,&absent),"an origin/readiness assertion cannot mint a native artifact");
    ReflectionProbeGpuSourceInputs invalid;
    check(!invalid.valid() && !invalid.metadata().ready && !invalid.matches(absent),"empty typed lease rejects without devices");
    ReflectionProbeUpdateIdentity identity;
    identity.backend=501; identity.provider=503; identity.epoch=509; identity.defaultProbe=521;
    identity.queue=541; identity.fence=547;
    ReflectionProbeUpdateConfig config; config.resolution=pf::resolution;
    const auto scope=viewerScope(identity,config);
    check(scope.valid() && scope.queue!=identity.queue,"portable scope does not relabel the producer queue identity");
    check(!reflectionProbeViewerPublicationValid(scope,scope,identity,{}),"ordinary selection rejects missing publication without devices");
    const auto emptyPublication=std::make_shared<ReflectionProbePublishedGeneration>();
    check(!reflectionProbeViewerPublicationValid(scope,scope,identity,emptyPublication),"metadata alone cannot mint a completed native publication");
    auto missingScope=scope; missingScope.backendEpoch=0;
    check(!reflectionProbeViewerPublicationValid(missingScope,scope,identity,emptyPublication),"incomplete viewer scope cannot select a publication");
    std::cout<<"PASS native probe typed binding CPU checks="<<checks<<" devices=0 GLContexts=0"<<std::endl;
}

inline void forwardBindings(ID3D12Device*,ID3D12CommandQueue*,const ReflectionProbeGpuSourceInputs&,float,float);
inline void shinyBindings(ID3D12Device*,ID3D12CommandQueue*,const ReflectionProbeGpuSourceInputs&,float,float);
inline void impostorBindings(ID3D12Device*,ID3D12CommandQueue*,const ReflectionProbeGpuSourceInputs&,
    const std::shared_ptr<const ReflectionProbePublishedGeneration>&,float,float);
static void ordinaryWaterBindings(ID3D12Device*,ID3D12CommandQueue*,const ReflectionProbeGpuSourceInputs&,float,float);
#ifdef FIREDODO_NATIVE_MODERN_MATERIAL_ALPHA_FIXTURE
inline void modernMaterialAlphaBindings(ID3D12Device*,ID3D12CommandQueue*);
#endif

static void campaign(ID3D12Device* device,ID3D12CommandQueue* queue,const std::filesystem::path& folder)
{
    auto pipeline=std::make_shared<BinaryPipeline>(device);
    auto producer=std::make_unique<ReflectionProbeGpuProducer>();
    ReflectionProbeUpdateConfig config; config.resolution=pf::resolution;
    ReflectionProbeUpdateIdentity identity; identity.backend=501; identity.provider=503;
    identity.epoch=509; identity.defaultProbe=521;
    check(SUCCEEDED(producer->create(device,queue,identity,config)),"actual native typed probe producer");
    PublicationSelection selection;
    selection.producer=producer->policy().identity();
    selection.captured=selection.current=viewerScope(selection.producer,producer->policy().config());
    check(selection.captured.valid() && selection.captured.queue!=selection.producer.queue && !selection.valid(),
        "actual queue identity remains distinct and no unpublished generation is selected");
    pf::producerUntil(*producer,[&]{return producer->retired();});
    check(SUCCEEDED(producer->poll()) && SUCCEEDED(producer->begin(1)),"native bootstrap retired before first direct face");
    std::vector<std::shared_ptr<BinaryDraw>> draws;
    for(unsigned phase=0;phase<2;++phase)
    {
        if(phase) pf::producerUntil(*producer,[&]{return producer->policy().stage()==ReflectionProbeUpdateStage::BounceFaces;});
        for(unsigned face=0;face<6;++face)
        {
            auto draw=std::make_shared<BinaryDraw>(device,pipeline);
            check(SUCCEEDED(producer->recordFace(pf::producerObservation(config,1,phase,face),draw)),"actual ordered native source phase draw");
            draws.push_back(std::move(draw));
        }
    }
    pf::producerUntil(*producer,[&]{return producer->published().valid() && producer->retired();});
    auto generation=producer->published();
    selection.witness=generation.witness;
    check(selection.valid(),"actual completed publication admits ordinary selection under its retained owner scope");
    {
        const std::array<Id ReflectionProbeViewerScope::*,6> members{{&ReflectionProbeViewerScope::backend,
            &ReflectionProbeViewerScope::queue,&ReflectionProbeViewerScope::provider,&ReflectionProbeViewerScope::backendEpoch,
            &ReflectionProbeViewerScope::managerEpoch,&ReflectionProbeViewerScope::defaultProbe}};
        for(auto member:members)
        {
            selection.current=selection.captured; ++(selection.current.*member);
            check(!selection.valid(),"actual completed publication rejects drifted viewer owner witness for new selection");
            ++scopeDriftRejections;
        }
        selection.current=selection.captured; selection.current.hdr=!selection.current.hdr;
        check(!selection.valid(),"ordinary selection rejects changed viewer HDR domain"); ++scopeDriftRejections;
        selection.current=selection.captured; selection.current.config.resolution*=2;
        check(!selection.valid(),"ordinary selection rejects changed probe resolution policy"); ++scopeDriftRejections;
        selection.current=selection.captured;
        auto foreignProducer=selection.producer; ++foreignProducer.fence;
        check(!reflectionProbeViewerPublicationValid(selection.captured,selection.current,foreignProducer,selection.witness),
            "actual completed publication cannot cross its producer fence identity");
        auto incomplete=std::make_shared<ReflectionProbePublishedGeneration>(*selection.witness);
        incomplete->completedFence=0;
        check(!reflectionProbeViewerPublicationValid(selection.captured,selection.current,selection.producer,incomplete),
            "actual resource leases do not admit a publication without completed-fence metadata");
    }
    {
        pf::Gate held(device,queue);
        check(SUCCEEDED(producer->begin(2)),"actual replacement generation begins while completed publication remains available");
        auto replacementDraw=std::make_shared<BinaryDraw>(device,pipeline);
        check(SUCCEEDED(producer->recordFace(pf::producerObservation(config,2,0,0),replacementDraw)) && !producer->retired(),
            "replacement source work is actually submitted behind its caller fence gate");
        check(producer->published().witness==selection.witness && selection.valid(),
            "new ordinary selection retains the previous completed generation during in-flight replacement");
        producer->cancel();
        check(producer->published().witness==selection.witness && selection.valid() && !producer->retired(),
            "replacement cancellation preserves completed publication while pending work remains retained");
        held.release(); pf::producerUntil(*producer,[&]{return producer->retired();});
        replacementDraw.reset();
        check(producer->published().witness==selection.witness && selection.valid(),
            "retired canceled replacement never republishes an incomplete generation");
    }
    auto direct=draws[0]->observed,bounce=draws[6]->observed;
    check(direct.irradiance.empty() && direct.irradianceScale==0 && bounce.irradiance.valid() &&
        bounce.irradiance.info().generation==1,"direct null irradiance and fresh bounce irradiance were actually supplied");
    pf::GlOracle bootstrap,glDirect,glBounce; bootstrap.clearRadiance();
    glSource(glDirect,bootstrap.radiance,0,.5f,0); glDirect.convolution(true);
    glSource(glBounce,bootstrap.radiance,glDirect.irradiance,1,1); glBounce.convolution(false);
    probeEvidence(device,queue,generation.irradiance,glDirect,glDirect.irradiance,1,folder,"irradiance");
    probeEvidence(device,queue,generation.radiance,glBounce,glBounce.radiance,2,folder,"radiance");
    ReflectionProbeGpuSourceInputs final;
    final.radiance=generation.radiance; final.irradiance=generation.irradiance;
    final.radianceScale=1; final.irradianceScale=.4f;
    check(final.valid() && final.matches(final.metadata()) && final.matchesIdentity(generation.witness->identity),"exact native owner/epoch metadata match");
    check(final.aliases(final.radiance.resource()) && final.aliases(final.irradiance.resource()) && !final.aliases(nullptr),"sampled cube alias checks");
    auto wrongIdentity=generation.witness->identity; ++wrongIdentity.epoch;
    check(!final.matchesIdentity(wrongIdentity),"foreign epoch metadata rejected");
    auto wrongMetadata=final.metadata(); wrongMetadata.radiance=wrongMetadata.irradiance;
    check(!final.matches(wrongMetadata),"foreign role/owner metadata rejected");
    auto alias=final; alias.irradiance=alias.radiance;
    check(!alias.valid(),"one resource cannot masquerade as both native cube roles");
    check(!final.matchesDevice(nullptr),"missing consumer device rejected");
    wrongMetadata={}; alias={};
    Surface surface(device,queue);
    const auto directImage=compareLighting(device,queue,surface,direct,0,0,folder,"direct-null-irradiance");
    bounce.irradianceScale*=.4f;
    const auto bounceImage=compareLighting(device,queue,surface,bounce,0,1,folder,"bounce-base-ambiance");
    const auto finalImage=compareLighting(device,queue,surface,final,2,1,folder,"published",{},&selection);
    auto noRad=final; noRad.radianceScale=0;
    const auto noRadImage=compareLighting(device,queue,surface,noRad,2,1,folder,"control-zero-radiance",{},&selection);
    auto noIrr=final; noIrr.irradianceScale=0;
    const auto noIrrImage=compareLighting(device,queue,surface,noIrr,2,1,folder,"control-zero-irradiance",{},&selection);
    check(directImage!=bounceImage && finalImage!=noRadImage && finalImage!=noIrrImage,
        "actual terrain GPU output responds to fresh irradiance and independent native radiance/irradiance controls");
    {
        Surface legacy(device,queue,true);
        const auto ordinary=compareLighting(device,queue,legacy,final,2,1,folder,"legacy-runtime",{},&selection,false);
        const auto withoutRadiance=compareLighting(device,queue,legacy,noRad,2,1,folder,"legacy-runtime-zero-radiance",{},&selection,false);
        const auto withoutIrradiance=compareLighting(device,queue,legacy,noIrr,2,1,folder,"legacy-runtime-zero-irradiance",{},&selection,false);
        check(differentRgb(ordinary,withoutRadiance) && differentRgb(ordinary,withoutIrradiance),
            "actual opaque legacy MATERIAL terminal responds independently to native radiance and irradiance");
    }
    forwardBindings(device,queue,final,2,1);
    shinyBindings(device,queue,final,2,1);
    ordinaryWaterBindings(device,queue,final,2,1);
    impostorBindings(device,queue,final,generation.witness,2,1);
    auto retained=final;
    std::weak_ptr<const void> radOwner=retained.radiance.artifact().owner(),irrOwner=retained.irradiance.artifact().owner();
    const auto retainedImage=compareLighting(device,queue,surface,retained,2,1,folder,"retained-after-producer",[&]{
        ++selection.current.managerEpoch;
        check(!selection.valid() && retained.valid() && !radOwner.expired() && !irrOwner.expired(),
            "scope drift rejects new selection while already recorded consumer retains its completed native leases");
        ++scopeDriftRejections;
        // A rejected NEW consumer cannot acquire resources or record work.
        TerrainLightingDiagnosticFrame rejected; TerrainDeferredSceneFrame unusedScene;
        const auto retainedPacket=packet(retained);
        check(selectedLighting(rejected,device,nullptr,unusedScene,retainedPacket,retained,selection,false)==E_PENDING && !rejected.color(),
            "drifted ordinary publication gate rejects before attempting a new native consumer record");
        selection.witness.reset();
        producer.reset(); generation={}; direct={}; bounce={}; final={}; noRad={}; noIrr={}; draws.clear(); retained={};
        check(!radOwner.expired() && !irrOwner.expired(),"pending terrain consumer alone retains native image owners");
    },&selection);
    check(retainedImage==finalImage && radOwner.expired() && irrOwner.expired(),"consumer fence protects original pixels and owners release after frame destruction");
}
}

#include "firedodo_native_reflection_probe_forward_binding_test.h"
#include "firedodo_native_reflection_probe_shiny_binding_test.h"
#include "firedodo_native_reflection_probe_ordinary_water_binding_test.h"
#include "firedodo_native_reflection_probe_impostor_binding_test.h"
#ifdef FIREDODO_NATIVE_MODERN_MATERIAL_ALPHA_FIXTURE
#include "firedodo_native_impostor_modern_material_alpha_test.h"
#endif

int main(int argc,char** argv)
{
    namespace t=probe_binding_test; t::cpu();
    if(argc==2 && !std::strcmp(argv[1],"--cpu-only")) return 0;
    ::require(argc==3 && !std::strcmp(argv[1],"--output"),"usage: --cpu-only | --output <new-directory>");
    t::Com<ID3D12Debug> debug;
    ::require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"typed binding debug layer"); debug->EnableDebugLayer();
    t::Com<IDXGIFactory6> factory; t::Com<IDXGIAdapter1> adapter; t::Com<ID3D12Device> device;
    ::require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"typed binding DXGI factory");
    for(UINT at=0;factory->EnumAdapterByGpuPreference(at,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++at)
    {
        DXGI_ADAPTER_DESC1 desc{}; ::require(SUCCEEDED(adapter->GetDesc1(&desc)),"hardware adapter description");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) && SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    ::require(device!=nullptr,"typed binding proof refuses software/WARP");
    t::Com<ID3D12InfoQueue> info;
    ::require(SUCCEEDED(device.As(&info)) && SUCCEEDED(info->SetMessageCountLimit(1000000)),"complete native binding debug inventory");
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; t::Com<ID3D12CommandQueue> queue;
    ::require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"typed binding native direct queue");
    Context context;
#ifdef FIREDODO_NATIVE_MODERN_MATERIAL_ALPHA_FIXTURE
    if(t::modern_material_alpha_test::modernOnlyRequested)
    {
        // Explicit diagnostic entrypoint only. Final full campaigns still
        // execute and audit the unchanged original96 before the new source.
        t::debugQueue=info.Get();t::modernMaterialAlphaBindings(device.Get(),queue.Get());return 0;
    }
#endif
    const auto folder=std::filesystem::absolute(std::filesystem::u8path(argv[2]));
    ::require(!std::filesystem::exists(folder) && std::filesystem::create_directories(folder),"create-only binding evidence folder");
    t::debugQueue=info.Get();
    t::campaign(device.Get(),queue.Get(),folder);
    ::require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"no discarded native binding debug messages");
    unsigned inheritedSamplerNotices=0;
    for(UINT64 at=0;at<info->GetNumStoredMessages();++at)
    {
        SIZE_T size=0; ::require(SUCCEEDED(info->GetMessage(at,nullptr,&size)),"debug message size");
        std::vector<std::uint8_t> bytes(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        ::require(SUCCEEDED(info->GetMessage(at,message,&size)),"original debug message");
        bool inherited=false;
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING && message->ID==static_cast<D3D12_MESSAGE_ID>(1361)) {
            bool scoped=false;for(const auto& range:t::inheritedSamplerRanges)scoped|=at>=range.first && at<range.second;
            if(scoped)for(const char* filter:{"MIN_MAG_MIP_POINT","MIN_MAG_MIP_LINEAR","MIN_MAG_LINEAR_MIP_POINT","MIN_POINT_MAG_MIP_LINEAR"}) {
                const std::string text="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_"+
                    std::string(filter)+" is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
                inherited|=text==message->pDescription;
            }
        }
        if(inherited)++inheritedSamplerNotices;
        else if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING)
        { std::cerr<<message->pDescription<<std::endl; ::require(false,"no unclassified typed binding GPU warning/error/corruption"); }
    }
    ::require(glGetError()==GL_NO_ERROR && debugErrors==0,"independent GL source/filter has no correctness errors");
    std::ofstream report(folder/"report.json");
    report<<"{\"schema\":\"firedodo-native-probe-binding-v1\",\"status\":\"pass\",\"nativeProbeUploads\":0,"
        "\"cpuProbeUploadsPerReference\":2,\"allOriginalHalfOutputBitsExact\":true,\"allCubeFacesMipsExact\":false,"
        "\"cubeBoundFormatUnits\":1,\"cubeObservedMaximumUnits\":"<<t::cubeMaximumUnits<<","<<
        "\"directNullIrradiance\":true,\"freshBounceIrradiance\":true,\"baseAmbiance\":0.4,"
        "\"radianceLossControl\":true,\"irradianceLossControl\":true,\"ownershipAfterProducerRelease\":true,"
        "\"ordinarySourceCube\":false,\"publicationReadySelected\":true,\"previousGenerationDuringReplacement\":true,"
        "\"previousGenerationAfterCancellation\":true,\"scopeDriftRejectsNewSelection\":true,\"heldConsumerSurvivesScopeDrift\":true,"
        "\"publicationSelections\":"<<t::publicationSelections<<",\"scopeDriftRejections\":"<<t::scopeDriftRejections<<","
        "\"opaqueFamilies\":[\"pbr-terrain\",\"legacy-material\"],\"simpleOpaqueClaimed\":false,"
        "\"persistedTerrainConsumerPairs\":6,\"legacyRuntimeComparisons\":"<<t::legacyRuntimeComparisons<<","
        "\"legacyRuntimeAllHalfBitsExact\":true,\"legacyRuntimeIndependentRgbLossControls\":true,\"legacyRuntimeArtifactsPersisted\":false,"
        "\"forwardRuntimeComparisons\":"<<t::forwardRuntimeComparisons<<",\"forwardRuntimeExactHalfComponents\":"<<t::forwardRuntimeExactHalfComponents<<","
        "\"forwardRuntimeMixedBankRejections\":"<<t::forwardRuntimeMixedBankRejections<<",\"forwardRuntimeDecisiveControls\":"<<t::forwardRuntimeDecisiveControls<<","
        "\"forwardRuntimePendingOwnershipChecks\":"<<t::forwardRuntimePendingOwnershipChecks<<",\"forwardRuntimeMaskChecks\":"<<t::forwardRuntimeMaskChecks<<","
        "\"forwardRuntimeArtifactsPersisted\":false,\"ordinaryWaterRuntimeComparisons\":"<<t::ordinaryWaterRuntimeComparisons<<",\"ordinaryWaterRuntimeArtifactsPersisted\":false,"
        "\"ordinaryWaterRadianceResponses\":"<<t::ordinaryWaterRadianceResponses<<",\"ordinaryWaterEnabledShadowResponses\":"<<t::ordinaryWaterEnabledShadowResponses<<","
        "\"shinyRuntimeComparisons\":"<<t::shinyRuntimeComparisons<<",\"shinyRuntimeExactHalfComponents\":"<<t::shinyRuntimeExactHalfComponents<<","
        "\"shinyRuntimeEndpointCertifications\":"<<t::shinyRuntimeEndpointCertifications<<",\"shinyRuntimeAnalyticEndpointBoundUnits\":2,"
        "\"shinyRuntimeConsumerHalfBoundUnits\":0,\"shinyRuntimeNativeProbeUploads\":0,\"shinyRuntimeCpuProbeUploadsPerReference\":1,"
        "\"shinyRuntimeDecisiveControls\":"<<t::shinyRuntimeDecisiveControls<<",\"shinyRuntimePendingOwnershipChecks\":"<<t::shinyRuntimePendingOwnershipChecks<<","
        "\"shinyRuntimeMaskChecks\":"<<t::shinyRuntimeMaskChecks<<",\"shinyRuntimePolicyRejections\":"<<t::shinyRuntimePolicyRejections<<","
        "\"shinyRuntimeArtifactsPersisted\":false,\"shinyRuntimeTightLod0CubeEqualityClaimed\":false,"
        "\"impostorRuntimeComparisons\":"<<t::impostorRuntimeComparisons<<",\"impostorRuntimeExactU16Components\":"<<t::impostorRuntimeExactU16Components<<","
        "\"impostorRuntimeExactByteComponents\":"<<t::impostorRuntimeExactByteComponents<<",\"impostorRuntimeDepthPixels\":"<<t::impostorRuntimeDepthPixels<<","
        "\"impostorRuntimePendingOwnershipChecks\":"<<t::impostorRuntimePendingOwnershipChecks<<",\"impostorRuntimeSourceCameraChecks\":"<<t::impostorRuntimeSourceCameraChecks<<","
        "\"impostorRuntimePostPasses\":"<<t::impostorRuntimePostPasses<<",\"impostorRuntimePolicyRejections\":"<<t::impostorRuntimePolicyRejections<<","
        "\"impostorRuntimeCollectorPairs\":"<<t::impostorRuntimeCollectorPairs<<","
        "\"impostorRuntimeRetiredWitnessChecks\":"<<t::impostorRuntimeRetiredWitnessChecks<<","
        "\"impostorRuntimeDecisiveControls\":"<<t::impostorRuntimeDecisiveControls<<",\"impostorRuntimeRadianceInvariantControls\":"<<t::impostorRuntimeRadianceInvariantControls<<","
        "\"impostorRuntimeSourceFormats\":[\"RGBA8\",\"RGBA8\",\"RGBA16_UNORM\"],\"impostorRuntimeDepthBits\":24,\"impostorRuntimeArtifactsPersisted\":false,"
        "\"GLImageUploadsToNative\":0,\"cpuReferenceFromOriginalAnalyticAssets\":true,"
        "\"arbitrarySceneParityClaimed\":false,\"liveViewerExecuted\":false,\"inheritedScopedSamplerNotices\":"<<inheritedSamplerNotices
        <<",\"unclassifiedWarnings\":0,\"errors\":0,\"discardedMessages\":0,\"checks\":"<<t::checks<<"}\n";
    ::require(bool(report),"publish report only after complete original pixels and debug checks");
    std::cout<<"PASS native typed reflection probe binding GPU checks="<<t::checks<<" probeUploads=0 fullHalfBitsExact=1"<<std::endl;
#ifdef FIREDODO_NATIVE_MODERN_MATERIAL_ALPHA_FIXTURE
    // New source checks/debug messages cannot change the original96 report.
    report.close();t::modernMaterialAlphaBindings(device.Get(),queue.Get());
#endif
    return 0;
}
