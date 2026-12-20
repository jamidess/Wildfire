// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_probe_ordinary_resources.h"
#include "../firedodo_native_pbr_alpha_scene.h"
#include "../firedodo_native_legacy_alpha_scene.h"
#include "../firedodo_native_alpha_blend_scene.h"

namespace ordinary_receivers_test
{
using namespace firedodo_native;
namespace prior=default_update_test;namespace boot=bootstrap_test;namespace pf=probe_filter_test;
namespace local=local_source_test;namespace opaque=opaque_source_test;namespace material=material_source_test;
namespace env=environment_source_test;namespace shiny=shiny_source_test;
static unsigned checks=0;
static void need(bool value,const char* message){++checks;::require(value,message);}
constexpr unsigned side=32;
constexpr Id frameNumber=170001;
static constexpr std::array<const char*,9> families{{"simple-opaque","legacy-material","pbr-opaque","terrain",
    "simple-alpha","legacy-alpha","pbr-alpha","fullbright-shiny","water"}};
static std::array<float,16> identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};}
static GrassFrameView view()
{
    auto result=opaque::quadView(side);auto& matrices=result.matrices[0];
    // Original vertex z=.5 is ordinary eye z=-3, with native clip z=.5.
    matrices.modelView=identity();matrices.modelView[11]=-3.5f;
    matrices.modelViewProjection[10]=-1;matrices.modelViewProjection[11]=1;
    return result;
}
static std::array<float,16> glProjection()
{auto result=identity();result[10]=-2;result[14]=-6;return result;}
static ProbeOrdinarySelectionObservation selection(const boot::Rows& rows,bool outside=false)
{
    ProbeOrdinarySelectionObservation result;result.frame=frameNumber;result.revision=171000+(outside?1:0);
    result.managerEpoch=1;result.view=identity();result.rows=rows.all();
    WaterProbeInfluence global;global.sphere={{0,0,0,4096}};global.parameters={{1,1,1,0}};global.index={{0,-1,0,0}};
    WaterProbeInfluence a;a.sphere={{-.5f,0,outside?-100.f:-8.f,6.5f}};a.parameters={{1,1,.03f,0}};a.index={{17,0,1,1}};a.neighbors={2};
    WaterProbeInfluence b;b.sphere={{.5f,0,outside?-100.f:-8.f,6.5f}};b.parameters={{1,1,.03f,0}};b.index={{4,-1,0,1}};
    std::array<std::int32_t,256> buckets;buckets.fill(1);WaterProbeVolumeSnapshot volume;
    need(volume.capture(frameNumber,result.revision,171010,258,{global,a,b},buckets)==WaterProbeVolumeCheck::Ready,
        "ordinary selector owns exact sparse row metadata without any probe pixels");
    need(result.spatial.capture(frameNumber,result.revision,3,std::move(volume))==SpatialProbeCheck::Ready&&result.valid(),
        "ordinary main-camera selection admits settled complete-generation scales");return result;
}
static TerrainLightingParameters light()
{
    TerrainLightingParameters result;result.preExposure=1;result.sunlight={{.1f,.12f,.15f}};
    result.ambient={{.03f,.04f,.05f}};result.lightDirection={{0,0,1}};result.lightNorm={{0,1,0}};return result;
}
static TerrainPbrLightingSnapshot pbr(const ProbeOrdinarySelectionObservation& selected)
{
    auto result=fullbright_source_test::lightingInput(frameNumber);result.probesEnabled=true;
    result.maxProbeLod=5;result.radianceScale=result.irradianceScale=1;result.environmentTransform=selected.spatial.environmentTransform();
    result.inverseProjection=terrainLightingInverseProjection(glProjection());return result;
}
static SkyTextureSnapshot image(Id id,std::array<std::uint8_t,4> pixel)
{auto result=transport_test::compositionTexture(id,pixel);result.revision=skyTextureContentRevision(result);return result;}
static ProbePbrGeometryBatch pbrGeometry()
{
    auto input=firedodo_native_test::meshFixture();
    for(auto& vertex:input.vertices){vertex.position[2]=.5f;vertex.normal={{0,0,1}};vertex.color={{255,255,255,255}};}
    input.textures[0]=image(172001,{{150,95,190,255}});input.textures[1]=image(172002,{{128,128,255,255}});
    input.textures[2]=image(172003,{{255,150,160,255}});input.textures[3]=image(172004,{{0,0,0,255}});
    input.material.emissiveColor={{0,0,0}};input.material.metallicFactor=.5f;input.material.roughnessFactor=.4f;input.material.doubleSided=true;
    auto draw=input.source(172005);ProbePbrGeometryBatch result;result.observed=true;result.mode=PbrMeshMode::Opaque;result.view=view();
    need(result.geometry.capture({frameNumber,1,172006,1},&draw,1,nullptr,PbrMeshMode::Opaque)==GrassCheck::Ready,"ordinary PBR receiver owns original material geometry");return result;
}
static ProbeLegacyGeometryBatch legacyGeometry()
{
    auto input=material::legacyInput(LegacyMaterialAlphaMode::Opaque,.5f,false);input.material.emissiveBrightness=0;
    input.material.envIntensity=.8f;input.material.specularColor={{.7f,.6f,.8f,.7f}};
    input.textures[0]=image(172101,{{100,155,190,255}});input.textures[1]=image(172102,{{128,128,255,128}});input.textures[2]=image(172103,{{180,160,200,128}});
    for(auto& vertex:input.vertices){vertex.normal={{0,0,1}};vertex.color={{255,255,255,255}};}
    auto draw=input.source(172104);ProbeLegacyGeometryBatch result;result.observed=true;result.view=view();
    need(result.geometry.capture({frameNumber,1,172105,1},&draw,1)==GrassCheck::Ready,"ordinary legacy receiver owns original normal/specular maps");return result;
}
static PbrAlphaSnapshot pbrAlpha()
{
    const auto geometry=pbrGeometry();const auto& original=geometry.geometry.draws()[0];PbrAlphaDrawSource draw;
    draw.resource=172201;draw.revision=1;draw.vertices=geometry.geometry.vertices().data();draw.vertexCount=4;
    draw.indices=geometry.geometry.indices().data();draw.indexCount=geometry.geometry.indices().size();
    static_cast<PbrMeshMaterial&>(draw.material)=original.material;draw.state.cullMode=AlphaBlendCullMode::None;
    draw.state.colorWriteMask=7;for(unsigned role=0;role<4;++role)draw.textures[role]=&geometry.geometry.textures()[original.textureIndices[role]];
    std::array<PbrMeshVertex,4> vertices;std::copy_n(draw.vertices,4,vertices.begin());for(auto& vertex:vertices)vertex.color[3]=160;draw.vertices=vertices.data();
    PbrAlphaSnapshot result;need(result.capture({frameNumber,1,172202,1},&draw,1)==GrassCheck::Ready,"ordinary PBR BLEND retains authored alpha and material maps");return result;
}
static LegacyAlphaSnapshot legacyAlpha()
{
    const auto geometry=legacyGeometry();const auto& original=geometry.geometry.draws()[0];LegacyAlphaDrawSource draw;
    draw.resource=172301;draw.revision=1;draw.vertices=geometry.geometry.vertices().data();draw.vertexCount=4;
    draw.indices=geometry.geometry.indices().data();draw.indexCount=geometry.geometry.indices().size();
    draw.material.specularColor=original.material.specularColor;draw.material.envIntensity=original.material.envIntensity;
    draw.material.hasNormalMap=draw.material.hasSpecularMap=true;draw.state.cullMode=AlphaBlendCullMode::None;draw.state.colorWriteMask=7;
    for(unsigned role=0;role<3;++role)draw.textures[role]=&geometry.geometry.textures()[original.textureIndices[role]];
    std::array<LegacyMaterialVertex,4> vertices;std::copy_n(draw.vertices,4,vertices.begin());for(auto& vertex:vertices)vertex.color[3]=160;draw.vertices=vertices.data();
    LegacyAlphaSnapshot result;need(result.capture({frameNumber,1,172302,1},&draw,1)==GrassCheck::Ready,"ordinary legacy BLEND retains authored alpha and normal/specular maps");return result;
}
static AlphaBlendSnapshot simpleAlpha()
{
    const auto geometry=opaque::simpleQuad(TexturedMeshMode::OpaqueSimple,.5f,frameNumber,side);const auto& original=geometry.geometry.draws()[0];
    AlphaBlendDrawSource draw;draw.geometry.resource=172401;draw.geometry.revision=1;draw.geometry.vertices=geometry.geometry.vertices().data();draw.geometry.vertexCount=4;
    draw.geometry.indices=geometry.geometry.indices().data();draw.geometry.indexCount=geometry.geometry.indices().size();draw.geometry.texture=&geometry.geometry.textures()[original.textureIndex];
    draw.state.cullMode=AlphaBlendCullMode::None;draw.state.colorWriteMask=7;
    AlphaBlendSnapshot result;need(result.capture({frameNumber,1,172402,1},&draw,1)==GrassCheck::Ready,"ordinary SIMPLE BLEND owns linked original alpha state");return result;
}
struct Targets
{
    local::Com<ID3D12Resource> color,depth;local::Com<ID3D12DescriptorHeap> rtv,dsv;
    void create(ID3D12Device* device)
    {
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=desc.Height=side;desc.MipLevels=desc.DepthOrArraySize=1;desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;D3D12_CLEAR_VALUE clear{};clear.Format=desc.Format;
        clear.Color[0]=.03f;clear.Color[1]=.05f;clear.Color[2]=.07f;clear.Color[3]=1;
        need(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&color))),"ordinary receiver owns native HDR target");
        desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;clear={};clear.Format=DXGI_FORMAT_D32_FLOAT;clear.DepthStencil.Depth=1;
        need(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&clear,IID_PPV_ARGS(&depth))),"ordinary receiver owns native D32 target");
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};heapDesc.NumDescriptors=1;heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        need(SUCCEEDED(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv))),"ordinary native target RTV ownership");heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        need(SUCCEEDED(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&dsv))),"ordinary native target DSV ownership");device->CreateRenderTargetView(color.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView{};depthView.Format=DXGI_FORMAT_D32_FLOAT;depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&depthView,dsv->GetCPUDescriptorHandleForHeapStart());
    }
    void clear(ID3D12GraphicsCommandList* list)
    {const float value[]{.03f,.05f,.07f,1};list->ClearRenderTargetView(rtv->GetCPUDescriptorHandleForHeapStart(),value,0,nullptr);
        list->ClearDepthStencilView(dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);}
};
struct WaterInput
{
    WaterSnapshot geometry;WaterFrameView view;WaterLightingSnapshot lighting;WaterShadowSnapshot shadow;
    NativeWaterSceneInputs checkpoint;std::shared_ptr<WaterExclusionRenderer> exclusion;
    DirectionalShadowRenderer shadows;WaterSceneComposer compose;
    void create(ID3D12Device* device,const ProbeOrdinarySelectionObservation& selected)
    {
        std::array<WaterVertex,4> vertices{};const std::array<std::array<float,2>,4> corners{{{{-1,-1}},{{-1,1}},{{1,-1}},{{1,1}}}};
        for(unsigned index=0;index<4;++index){vertices[index].position={{corners[index][0],corners[index][1],.5f}};
            vertices[index].normal={{0,0,1}};vertices[index].uv={{float(index>=2),float(index%2)}};}
        const std::array<std::uint32_t,12> indices{{0,2,1,2,3,1,0,1,2,2,1,3}};auto normal=image(172801,{{192,96,255,255}});
        WaterDrawSource draw;draw.resource=172802;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=4;draw.indices=indices.data();draw.indexCount=indices.size();
        WaterParameters parameters;parameters.productionOptics=parameters.productionLighting=parameters.productionProbeSelection=true;
        parameters.productionProbeLevel=3;parameters.comparisonColorPrecision=WaterColorPrecision::Float16;
        // Keep native refraction while making ordinary probe transport visible:
        // stock Fresnel=.48 and radianceFactor=.4 at every authored view ray.
        parameters.eye={{0,0,3.5f}};parameters.fresnelOffset=.4f;parameters.fresnelScale=0;parameters.normalScale={{1,1,1}};parameters.lightDirection={{0,0,1}};
        parameters.environmentTransform=selected.spatial.environmentTransform();parameters.specular={{1,.8f,.6f}};parameters.refScale=.3f;parameters.blurMultiplier=.25f;
        need(geometry.capture({frameNumber,1,172803,1},&draw,1,&normal,1,parameters)==WaterCheck::Ready,"ordinary optical water owns genuine original geometry and normal image");
        view.width=view.height=side;WaterDrawMatrices matrices;const auto pose=ordinary_receivers_test::view().matrices[0];
        matrices.modelView=pose.modelView;matrices.modelViewProjection=pose.modelViewProjection;std::copy_n(pose.normalTransform.begin(),12,matrices.normalTransform.begin());view.matrices.push_back(matrices);
        WaterReflectionPolicy policy;policy.enabled=policy.radianceAvailable=policy.irradianceAvailable=true;policy.level=3;policy.resolution=64;
        policy.configuredCapacity=256;policy.activeMaps=3;policy.maxProbeLod=5;policy.ambiance=1;WaterAtmosphereParameters atmosphere;atmosphere.distanceMultiplier=0;
        const auto environment=selected.spatial.environmentTransform();need(lighting.capture(frameNumber,1,light(),policy,&environment,&atmosphere)==WaterLightingCheck::Ready,"ordinary water captures unchanged main-view class3 lighting policy");
        DirectionalShadowParameters shadowParameters;shadowParameters.identity={frameNumber,1,172804,1};shadowParameters.enabled=false;
        std::array<DirectionalShadowCascadeSource,4> cascades{};for(auto& cascade:cascades)cascade.complete=true;DirectionalShadowSnapshot shadowSource;
        need(shadowSource.capture(shadowParameters,cascades)==GrassCheck::Ready&&SUCCEEDED(shadows.create(device,shadowSource)),"ordinary water retains original neutral native directional receiver maps");
        std::array<Extent,4> extents;extents.fill({1,1});std::array<std::array<float,16>,4> shadowMatrices;shadowMatrices.fill(identity());
        need(shadow.captureParameters(frameNumber,1,extents,shadowMatrices,{{4,8,16,32}},{{0,0,1}},{{0,0,-1}},{{32,32}},0,0,true,false,false,0,
            glProjection(),prior::originalGlInverse(glProjection()))==WaterShadowCheck::Ready,"ordinary water keeps main-camera shadow metadata without CPU depth maps");
        WaterExclusionSnapshot mask;need(mask.capture({frameNumber,1,172805,1},{side,side},nullptr,0)==GrassCheck::Ready,"ordinary empty exclusion is an explicitly observed native mask pass");
        exclusion=std::make_shared<WaterExclusionRenderer>();need(SUCCEEDED(exclusion->create(device,mask)),"ordinary water exclusion creates before any caller list");
        WaterSceneSampling sampling;sampling.captured=true;for(auto& sampler:sampling.samplers)sampler.filter=WaterSceneFilter::Point;
        need(SUCCEEDED(checkpoint.capture(device,frameNumber,1,{side,side},exclusion->texture(),sampling))&&SUCCEEDED(compose.create(device)),"ordinary water checkpoint and canonical composer retain native scene inputs only");
    }
};
}
