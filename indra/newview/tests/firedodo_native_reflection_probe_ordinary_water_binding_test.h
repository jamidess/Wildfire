// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Runtime-only native publication -> ordinary main-scene water checks. This
// header is included after the binding fixture's helpers; it has no entrypoint
// and writes no extra artifacts. CPU probe values are authored analytically,
// never copied from GL or native observations. This is a binding comparison,
// not an independent stock-water shader oracle.
#pragma once
#include "../firedodo_native_water_scene_recorder.h"

namespace probe_binding_test
{
static unsigned ordinaryWaterRuntimeComparisons=0;
static unsigned ordinaryWaterRadianceResponses=0,ordinaryWaterEnabledShadowResponses=0;
namespace ordinary_water_binding
{
static std::array<float,16> identity()
{
    std::array<float,16> result{};
    for(unsigned axis=0;axis<4;++axis)result[axis*5]=1;
    return result;
}

struct MainScene
{
    Com<ID3D12Resource> color,depth;
    Com<ID3D12DescriptorHeap> rtv,dsv;
    static constexpr std::array<float,4> background{{.125f,.25f,.375f,.5f}};
    explicit MainScene(ID3D12Device* device)
    {
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=desc.Height=side;desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;
        std::copy(background.begin(),background.end(),clear.Color);
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&color))),"ordinary water independently GPU-authored native HDR source");
        desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        clear={};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=.875f;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth))),"ordinary water actual main D32 source");
        D3D12_DESCRIPTOR_HEAP_DESC views{};views.NumDescriptors=1;views.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        check(SUCCEEDED(device->CreateDescriptorHeap(&views,IID_PPV_ARGS(&rtv))),"ordinary main HDR view");
        device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        views.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        check(SUCCEEDED(device->CreateDescriptorHeap(&views,IID_PPV_ARGS(&dsv))),"ordinary main D32 view");
        D3D12_DEPTH_STENCIL_VIEW_DESC view{};view.Format=DXGI_FORMAT_D32_FLOAT;
        view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&view,dsv->GetCPUDescriptorHandleForHeapStart());
    }
    void record(ID3D12GraphicsCommandList* list)
    {
        list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),background.data(),0,nullptr);
        list->ClearDepthStencilView(dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,.875f,0,0,nullptr);
    }
};

struct Fixture
{
    WaterSnapshot source;
    WaterFrameView view;
    TerrainPipelineConfig config;
    WaterLightingSnapshot lighting;
    WaterProbeArraySnapshot local;
    WaterProbeVolumeSnapshot volume;
    WaterProbeSnapshot radiance;
    WaterIrradianceArraySnapshot irradiance;
    Fixture(const ReflectionProbeGpuSourceInputs& environment,float radianceMultiplier,float irradianceMultiplier)
    {
        std::array<WaterVertex,4> vertices{};
        vertices[0].position={-.75f,-.75f,.25f};vertices[0].uv={0,1};
        vertices[1].position={-.75f,.75f,.25f};vertices[1].uv={0,0};
        vertices[2].position={.75f,-.75f,.25f};vertices[2].uv={1,1};
        vertices[3].position={.75f,.75f,.25f};vertices[3].uv={1,0};
        for(auto& vertex:vertices)vertex.normal={0,0,1};
        const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
        SkyTextureSnapshot normal;normal.resource=8101;normal.role=SkyTextureRole::Environment;
        normal.format=SkyTextureFormat::LinearRGBA8;normal.u=normal.v=SkyTextureWrap::Repeat;
        normal.filter=SkyTextureFilter::Point;normal.mips={{1,1,{192,96,255,255}}};
        normal.revision=skyTextureContentRevision(normal);
        WaterDrawSource draw;draw.resource=8102;draw.revision=1;
        draw.vertices=vertices.data();draw.vertexCount=vertices.size();
        draw.indices=indices.data();draw.indexCount=indices.size();
        WaterParameters parameters;
        parameters.productionOptics=parameters.productionLighting=parameters.productionProbeSelection=true;
        parameters.productionProbeLevel=0;parameters.comparisonColorPrecision=WaterColorPrecision::Float16;
        parameters.normalScale={1,1,1};parameters.fresnelOffset=.4f;parameters.blurMultiplier=.25f;
        parameters.refScale=.3f;parameters.specular={1,.8f,.6f};parameters.lightDirection={0,0,1};
        parameters.eye={0,0,10.25f};
        check(source.capture({frameNumber,1,8103,1},&draw,1,&normal,1,parameters)==WaterCheck::Ready,
            "ordinary water owns original quad, normal asset, actual optical parameters");
        WaterDrawMatrices matrices;matrices.modelView=identity();matrices.modelView[11]=-10.25f;
        matrices.modelViewProjection=identity();matrices.modelViewProjection[10]=-.0625f;
        matrices.modelViewProjection[11]=.265625f;
        matrices.glModelViewProjection=identity();matrices.glModelViewProjection[10]=-.125f;
        matrices.glModelViewProjection[11]=-.46875f;matrices.glClipCaptured=true;
        matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1;
        view.width=view.height=side;view.matrices={matrices};
        config.layout=CloudTargetLayout::ViewerHDR;config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
        TerrainLightingParameters illumination;illumination.sunlight={1,.8f,.6f};illumination.ambient={.1f,.1f,.1f};
        WaterReflectionPolicy policy;policy.enabled=policy.radianceAvailable=policy.irradianceAvailable=true;
        policy.resolution=environment.radiance.info().extent.width;policy.configuredCapacity=policy.activeMaps=1;
        policy.maxProbeLod=static_cast<float>(environment.radiance.info().mipLevels-1);
        policy.ambiance=environment.irradianceScale;
        WaterAtmosphereParameters atmosphere;
        check(lighting.capture(frameNumber,1,illumination,policy,&parameters.environmentTransform,&atmosphere)==WaterLightingCheck::Ready,
            "ordinary water scalar lighting/environment remains independent of native probe pixels");
        check(local.captureEmpty(frameNumber,1,8104,1)==WaterProbeArrayCheck::Ready,"ordinary default-only local metadata has no CPU cube images");
        WaterProbeInfluence influence;influence.sphere={0,0,0,4096};
        influence.parameters={environment.irradianceScale,environment.radianceScale,1,-1000};
        influence.index={0,-1,0,0};std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> buckets{};buckets.fill(1);
        check(volume.capture(frameNumber,1,8105,1,{influence},buckets)==WaterProbeVolumeCheck::Ready,
            "ordinary default influence retains exact native publication scales");
        radiance=cpuCube(pf::resolution,pf::levelCount(pf::resolution),radianceMultiplier,8106);
        const auto cpuIrradiance=cpuCube(16,1,irradianceMultiplier,8107);
        WaterProbeCubeElement cube;cube.cubeIndex=0;cube.mips=cpuIrradiance.mips();
        check(irradiance.capture(frameNumber,1,8108,1,{std::move(cube)})==WaterIrradianceCheck::Ready,
            "ordinary CPU reference irradiance is authored from the original analytic asset");
    }
};

static std::unique_ptr<DirectionalShadowRenderer> shadows(ID3D12Device* device,ID3D12CommandQueue* queue,bool enabled)
{
    DirectionalShadowParameters parameters;parameters.identity={frameNumber,1,8121,1};
    parameters.enabled=enabled;parameters.inverseProjection=identity();parameters.clip={8,32,96,256};
    for(unsigned cascade=0;cascade<4;++cascade)
    {
        parameters.cascadeExtent[cascade]={side,side};
        parameters.eyeToShadow[cascade]={{.5f,0,0,.5f,0,.5f,0,.5f,0,0,.01f,.8f,0,0,0,1}};
    }
    std::array<GrassVertex,4> vertices{};
    // The caster ABI already consumes a D3D-depth MVP. Identity therefore
    // requires z in [0,1]; a GL-style negative z would clip the entire caster.
    vertices[0].position={-.4f,-.4f,.25f};vertices[1].position={-.4f,.4f,.25f};
    vertices[2].position={.4f,-.4f,.25f};vertices[3].position={.4f,.4f,.25f};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    DirectionalShadowCasterSource caster;caster.geometry.resource=8122;caster.geometry.revision=1;
    caster.geometry.vertices=vertices.data();caster.geometry.vertexCount=vertices.size();
    caster.geometry.indices=indices.data();caster.geometry.indexCount=indices.size();
    caster.matrices.modelView=caster.matrices.modelViewProjection=identity();
    caster.matrices.normalTransform[0]=caster.matrices.normalTransform[5]=caster.matrices.normalTransform[10]=1;
    caster.state.cullEnabled=false;
    std::array<DirectionalShadowCascadeSource,4> cascades;
    for(auto& cascade:cascades)cascade={true,enabled?&caster:nullptr,enabled?1u:0u};
    DirectionalShadowSnapshot snapshot;
    check(snapshot.capture(parameters,cascades)==GrassCheck::Ready,"ordinary water actual complete directional caster packet");
    auto result=std::make_unique<DirectionalShadowRenderer>();
    check(SUCCEEDED(result->create(device,snapshot)),"ordinary water actual directional map producer");
    CloudCommandContext commands;
    check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()) && SUCCEEDED(result->record(commands.list())) &&
        SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"ordinary water native directional maps retire before immutable sampling");
    return result;
}

static WaterShadowSnapshot shadowMetadata(const DirectionalShadowRenderer& renderer)
{
    const auto& parameters=renderer.parameters();
    auto projection=identity(),inverse=identity();projection[10]=-.125f;projection[11]=-1.75f;
    inverse[10]=-8;inverse[11]=-14;
    WaterShadowSnapshot result;
    check(result.captureParameters(frameNumber,1,parameters.cascadeExtent,parameters.eyeToShadow,parameters.clip,
        parameters.sunDirection,parameters.moonDirection,{float(parameters.cascadeExtent[0].width),float(parameters.cascadeExtent[0].height)},
        parameters.bias,parameters.offset,parameters.sunUp,false,parameters.replaceShadows,parameters.penumbra,
        projection,inverse)==WaterShadowCheck::Ready,"ordinary water owns real native shadow metadata and original GL camera inverse");
    return result;
}

static std::shared_ptr<WaterExclusionRenderer> mask(ID3D12Device* device)
{
    WaterExclusionSnapshot source;
    check(source.capture({frameNumber,1,8131,1},{side,side},nullptr,0)==GrassCheck::Ready,
        "ordinary empty exclusion invocation owns a real clear-white native mask");
    auto result=std::make_shared<WaterExclusionRenderer>();
    check(SUCCEEDED(result->create(device,source)),"ordinary native mask producer creation");return result;
}

static NativeWaterSceneInputs sceneInputs(ID3D12Device* device,const WaterExclusionRenderer& exclusion,bool underwater=false)
{
    WaterSceneSampling sampling;sampling.captured=true;sampling.depthUnused=underwater;
    NativeWaterSceneInputs result;
    check(SUCCEEDED(result.capture(device,frameNumber,1,{side,side},exclusion.texture(),sampling)) && !result.probeCheckpoint(),
        "ordinary inputs retain actual main extent/D32 policy without source checkpoint spoofing");return result;
}

static HRESULT create(NativeWaterSceneRecorder& result,ID3D12Device* device,const Fixture& fixture,
    const NativeWaterSceneInputs& inputs,const WaterShadowSnapshot& shadow,const DirectionalShadowRenderer& maps,
    std::shared_ptr<WaterExclusionRenderer> exclusion,const ReflectionProbeGpuSourceInputs* native,
    const WaterProbeSnapshot* cpuProbe=nullptr,const WaterIrradianceArraySnapshot* cpuIrradiance=nullptr,
    const WaterProbeVolumeSnapshot* volume=nullptr,const ReflectionProbeGpuSourceInputs* sourceNative=nullptr,
    const WaterSourceCamera* sourceCamera=nullptr)
{
    InheritedSamplerScope originalSamplerDescriptors;
    std::string diagnostics;
    const auto hr=result.create(device,fixture.config,fixture.source,fixture.view,inputs,&diagnostics,&fixture.lighting,
        cpuProbe,&fixture.local,volume?volume:&fixture.volume,true,cpuIrradiance,&shadow,false,&maps,
        std::move(exclusion),false,nullptr,sourceNative,sourceCamera,native);
    if(FAILED(hr) && hr!=E_INVALIDARG)std::cerr<<"ordinary native water create="<<std::hex<<hr<<std::dec<<" "<<diagnostics<<std::endl;
    return hr;
}

static std::vector<std::uint8_t> pair(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& supplied,float radianceMultiplier,float irradianceMultiplier,bool enabled,bool negatives)
{
    std::weak_ptr<const void> radianceOwner=supplied.radiance.artifact().owner();
    const auto ownersBefore=radianceOwner.use_count();
    auto environment=supplied;
    Fixture fixture(environment,radianceMultiplier,irradianceMultiplier);
    auto maps=shadows(device,queue,enabled);auto shadow=shadowMetadata(*maps);
    auto nativeMask=mask(device),cpuMask=mask(device);
    auto nativeInputs=sceneInputs(device,*nativeMask),cpuInputs=sceneInputs(device,*cpuMask);
    MainScene nativeScene(device),cpuScene(device);
    if(negatives)
    {
        NativeWaterSceneRecorder rejected;
        check(create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment,&fixture.radiance)==E_INVALIDARG && !rejected.ready(),
            "ordinary water rejects a mixed native and ready CPU probe bank before record");
        check(create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment,nullptr,&fixture.irradiance)==E_INVALIDARG,
            "ordinary water rejects a mixed native and CPU irradiance bank");
        check(create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment,nullptr,nullptr,nullptr,&environment)==E_INVALIDARG,
            "source and ordinary native providers cannot be supplied together");
        auto invalid=environment;invalid.irradiance=invalid.radiance;
        check(create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&invalid)==E_INVALIDARG,
            "ordinary water rejects wrong-role aliased native cube leases");
        invalid=environment;invalid.irradiance={};invalid.irradianceScale=0;
        check(invalid.valid() && create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&invalid)==E_INVALIDARG,
            "source-feedback readiness without completed irradiance is insufficient for ordinary water");
        auto influence=fixture.volume.influences().front();influence.parameters[1]+=1;
        WaterProbeVolumeSnapshot wrong;
        check(wrong.capture(frameNumber,1,8141,1,{influence},fixture.volume.buckets())==WaterProbeVolumeCheck::Ready &&
            create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment,nullptr,nullptr,&wrong)==E_INVALIDARG,
            "ordinary water rejects stale default influence scale metadata");
        influence=fixture.volume.influences().front();influence.parameters[0]+=.125f;
        check(wrong.capture(frameNumber,1,8143,1,{influence},fixture.volume.buckets())==WaterProbeVolumeCheck::Ready &&
            create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment,nullptr,nullptr,&wrong)==E_INVALIDARG,
            "ordinary water validates the native irradiance influence scale even though stock water discards its ambient result");
        influence=fixture.volume.influences().front();influence.index[1]=0;influence.index[2]=1;influence.neighbors={0};
        check(wrong.capture(frameNumber,1,8142,1,{influence},fixture.volume.buckets())==WaterProbeVolumeCheck::Ready &&
            create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment,nullptr,nullptr,&wrong)==E_INVALIDARG,
            "ordinary default-only water rejects unexpected influence neighbors");
        NativeWaterSceneInputs checkpoint;
        WaterSceneSampling sampling;sampling.captured=true;
        check(SUCCEEDED(checkpoint.captureProbeCheckpoint(device,frameNumber,1,{256,256},{side,side},nativeMask->texture(),sampling)) &&
            create(rejected,device,fixture,checkpoint,shadow,*maps,nativeMask,&environment)==E_INVALIDARG,
            "ordinary water cannot consume a source-only checkpoint packet");
        auto p=identity(),inverse=identity();p[10]=-.125f;p[11]=-1.75f;inverse[10]=-8;inverse[11]=-14;
        WaterSourceCamera camera;check(camera.capture(frameNumber,1,p,inverse),"negative source camera is an actually valid original GL pair");
        check(create(rejected,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment,nullptr,nullptr,nullptr,nullptr,&camera)==E_INVALIDARG,
            "ordinary water cannot masquerade as the source camera path");
        auto undersideParameters=fixture.source.parameters();
        undersideParameters.underwater=true;undersideParameters.productionLighting=undersideParameters.productionProbeSelection=false;
        undersideParameters.eye={0,0,-10.25f};
        undersideParameters.underwaterFog.captured=true;undersideParameters.underwaterFog.waterPlane={0,0,1,-1};
        undersideParameters.underwaterFog.fogColor={.1f,.2f,.3f,1};undersideParameters.underwaterFog.density=.8f;
        WaterDrawSource undersideDraw;undersideDraw.resource=8151;undersideDraw.revision=1;
        undersideDraw.vertices=fixture.source.vertices().data();undersideDraw.vertexCount=fixture.source.vertices().size();
        undersideDraw.indices=fixture.source.indices().data();undersideDraw.indexCount=fixture.source.indices().size();
        WaterSnapshot underside;
        check(underside.capture({frameNumber,1,8152,1},&undersideDraw,1,fixture.source.normalTextures().data(),
            fixture.source.normalTextures().size(),undersideParameters)==WaterCheck::Ready,"underwater admission uses genuinely valid owned optical/fog metadata");
        const auto undersideInputs=sceneInputs(device,*nativeMask,true);
        NativeWaterSceneRecorder oldUnderside;
        {
            InheritedSamplerScope inheritedDescriptors;
            check(SUCCEEDED(oldUnderside.create(device,fixture.config,underside,fixture.view,undersideInputs)) &&
                oldUnderside.ready() && !oldUnderside.nativeDefaultProbes(),
                "existing no-probe main underwater optical admission remains available unchanged");
            NativeWaterSceneRecorder rejectedUnderside;
            check(rejectedUnderside.create(device,fixture.config,underside,fixture.view,undersideInputs,nullptr,nullptr,
                nullptr,nullptr,nullptr,false,nullptr,nullptr,false,nullptr,nullptr,false,nullptr,nullptr,nullptr,&environment)==E_INVALIDARG &&
                !rejectedUnderside.ready(),"ordinary native defaults cannot invent a lit/probe-sampling underwater branch");
        }
    }
    auto native=std::make_unique<NativeWaterSceneRecorder>();NativeWaterSceneRecorder cpu;
    check(SUCCEEDED(create(*native,device,fixture,nativeInputs,shadow,*maps,nativeMask,&environment)) &&
        native->nativeDefaultProbes() && native->defaultProbeUploadCount()==0 && native->sceneUploadCount()==0 &&
        native->nativeDirectionalShadows() && native->shadowDepthUploadCount()==0,
        "ordinary NativeWaterSceneRecorder binds immutable publication and actual native maps without probe/scene/depth uploads");
    check(native->preflight(environment.radiance.resource(),nativeScene.depth.Get())==E_INVALIDARG &&
        native->preflight(nativeScene.color.Get(),environment.irradiance.resource())==E_INVALIDARG && !native->recorded(),
        "ordinary water rejects actual native cube/scene aliases before any record attempt");
    check(SUCCEEDED(create(cpu,device,fixture,cpuInputs,shadow,*maps,cpuMask,nullptr,&fixture.radiance,&fixture.irradiance)) &&
        !cpu.nativeDefaultProbes() && cpu.defaultProbeUploadCount()==2 && cpu.sceneUploadCount()==0,
        "ordinary water keeps the independent original-asset CPU probe upload provider");
    CloudCommandContext commands;
    check(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"ordinary water shared caller command list");
    nativeScene.record(commands.list());cpuScene.record(commands.list());
    check(SUCCEEDED(native->record(commands.list(),nativeScene.color.Get(),nativeScene.depth.Get(),side,side)) &&
        SUCCEEDED(cpu.record(commands.list(),cpuScene.color.Get(),cpuScene.depth.Get(),side,side)),
        "actual ordinary water shadow mode and native main checkpoint are recorded for both providers");
    pf::Readback nativeRead,cpuRead;colorRead(device,commands.list(),native->outputColor(),nativeRead);
    colorRead(device,commands.list(),cpu.outputColor(),cpuRead);
    pf::Gate held(device,queue);
    check(SUCCEEDED(commands.submit()) && commands.ready()==E_PENDING,"ordinary water consumer is held before cube reads retire");
    environment={};fixture.source.clear();fixture.lighting.clear();fixture.local.clear();fixture.volume.clear();
    fixture.radiance.clear();fixture.irradiance.clear();nativeMask.reset();cpuMask.reset();maps.reset();shadow.clear();
    check(radianceOwner.use_count()>ownersBefore,"ordinary water frame retains native cube ownership after caller lease/metadata release");
    held.release();check(SUCCEEDED(commands.wait(30000)),"ordinary water frame dependencies survive their actual queue fence");
    const auto actual=nativeRead.read(true),reference=cpuRead.read(true);
    check(actual==reference,"every ordinary water output half bit matches the independent analytic CPU probe provider");
    bool covered=false,nonzeroRgb=false;
    for(std::size_t at=0;at<actual.size();at+=8)
    {
        std::uint16_t alpha=0;std::memcpy(&alpha,actual.data()+at+6,2);covered|=alpha!=0;
        for(unsigned channel=0;channel<3;++channel)
        {std::uint16_t bits=0;std::memcpy(&bits,actual.data()+at+channel*2,2);check((bits&0x7c00)!=0x7c00,"ordinary water RGB is finite");nonzeroRgb|=(bits&0x7fff)!=0;}
    }
    check(covered && nonzeroRgb,"ordinary water actually shades covered RGB pixels");
    native.reset();
    check(radianceOwner.use_count()==ownersBefore,"ordinary water releases its native cube owners only after actual consumer retirement");
    ++ordinaryWaterRuntimeComparisons;return actual;
}
}

static void ordinaryWaterBindings(ID3D12Device* device,ID3D12CommandQueue* queue,
    const ReflectionProbeGpuSourceInputs& environment,float radianceMultiplier,float irradianceMultiplier)
{
    check(environment.matchesDevice(device),"ordinary water fixture receives actual producer-minted native cube leases");
    auto withoutRadiance=environment;withoutRadiance.radianceScale=0;
    std::vector<std::uint8_t> disabledShadow;
    for(bool enabled:{false,true})
    {
        const auto original=ordinary_water_binding::pair(device,queue,environment,radianceMultiplier,irradianceMultiplier,enabled,!enabled);
        const auto missing=ordinary_water_binding::pair(device,queue,withoutRadiance,radianceMultiplier,irradianceMultiplier,enabled,false);
        check(differentRgb(original,missing),"ordinary water RGB responds decisively to native publication radiance in both shadow policies");
        ++ordinaryWaterRadianceResponses;
        if(!enabled)disabledShadow=original;
        else {
            check(differentRgb(disabledShadow,original),"ordinary water samples the actual enabled directional caster maps");
            ++ordinaryWaterEnabledShadowResponses;
        }
    }
    // Irradiance is bound and validated but the inherited stock metallic water
    // terminal discards that ambient value. No decisive IR claim is made.
}
}
