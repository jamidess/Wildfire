// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_impostor_cache.h"
#include "../firedodo_native_impostor_billboard.h"
#include "../firedodo_native_impostor_completed_probes.h"

namespace impostor_scene_probes_test
{
using namespace firedodo_native;
namespace ordinary=ordinary_receivers_test;
namespace prior=default_update_test;namespace boot=bootstrap_test;namespace pf=probe_filter_test;
namespace local=local_source_test;
using Matrix=std::array<float,16>;
static unsigned checks=0;
static void need(bool condition,const char* label){++checks;::require(condition,label);}
constexpr unsigned side=32;
constexpr Id frameNumber=190001,sourceEpoch=7,backendEpoch=1703;
static Matrix identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};}
static Matrix projection(){return {{1,0,0,0,0,1,0,0,0,0,-1.03125f,-.125f,0,0,-1,0}};}
static Matrix sourceView(){return {{0,-1,0,.25f,1,0,0,-.125f,0,0,1,0,0,0,0,1}};}
static Matrix transpose(const Matrix& source){Matrix result{};for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)result[c*4+r]=source[r*4+c];return result;}
static Matrix projectionGL(){auto result=projection();for(unsigned c=0;c<4;++c)result[8+c]=2*result[8+c]-result[12+c];return transpose(result);}
static ImpostorDepthCamera camera(Id frame=frameNumber)
{ImpostorDepthCamera result;result.enabled=true;result.frame=frame;result.extent={side,side};result.projection=projection();result.view=sourceView();return result;}
static Matrix modelView(float distance=3.f,bool clipped=false)
{auto model=identity();model[11]=-distance;auto result=impostorDepthMultiply(sourceView(),model);if(clipped)result[3]+=100;return result;}
static std::array<float,3> localPosition(float x,float y)
{
    // Invert the actual source view's XY transform. Model/view and raw skin
    // palettes still execute that nonidentity transform in the native shader.
    return {{y+.125f,.25f-x,0}};
}
static GrassDrawMatrices pose(bool rigged,bool clipped=false)
{
    GrassDrawMatrices result;result.modelView=modelView(3,clipped);result.modelViewProjection=rigged?projection():impostorDepthMultiply(projection(),result.modelView);
    result.normalTransform={{0,-1,0,0,1,0,0,0,0,0,1,0}};
    if(rigged){const std::array<float,12> joint{{1,0,0,0,0,1,0,0,0,0,1,0}};result.skin.joints.assign(110,joint);result.skin.joints[1][3]=.125f;}return result;
}
static TerrainLightingParameters light()
{auto result=ordinary::light();result.sunlight={{.012f,.016f,.02f}};result.ambient={{.005f,.007f,.009f}};return result;}
static ProbeOrdinarySelectionObservation selection(const boot::Rows& rows,bool outside=false)
{
    auto result=ordinary::selection(rows,outside);result.frame=frameNumber;result.revision=191000+(outside?1:0);result.view=transpose(sourceView());
    auto influences=result.spatial.volume().influences();
    // Real bounded source-camera ambiance/fade metadata exposes completed
    // local IR changes after the original R8 source-atlas quantization.
    for(unsigned row=1;row<3;++row){influences[row].parameters[0]=32;influences[row].parameters[2]=.125f;}
    WaterProbeVolumeSnapshot volume;
    need(volume.capture(frameNumber,result.revision,191010,258,influences,result.spatial.volume().buckets())==WaterProbeVolumeCheck::Ready,"actual offscreen source camera retains the same sparse completed row identities");
    const std::array<float,9> environment{{0,0,1,0,1,0,-1,0,0}};
    need(result.spatial.capture(frameNumber,result.revision,3,std::move(volume),environment)==SpatialProbeCheck::Ready&&result.valid(),"offscreen source owns its actual nonidentity camera and reflection environment");return result;
}
static TerrainPbrLightingSnapshot pbr(const ProbeOrdinarySelectionObservation& selected)
{
    auto result=ordinary::pbr(selected);result.frame=frameNumber;result.inverseProjection=terrainLightingInverseProjection(projectionGL());
    result.defaultProbeCenterEye={{selected.spatial.volume().influences()[0].sphere[0],selected.spatial.volume().influences()[0].sphere[1],selected.spatial.volume().influences()[0].sphere[2]}};return result;
}
static NativeProbeOrdinaryResolution resolve(pf::GPU& gpu,const boot::Rows& rows,const std::array<ReflectionProbeNativeGeneration,3>& publications,bool outside=false)
{
    NativeProbePublicationRegistry registry;need(registry.reset(gpu.device.Get(),gpu.queue.Get(),900,901,1)==NativeProbeRegistryCheck::Ready,"source-camera control registry has an actual native backend scope");
    const auto identities=rows.all();for(unsigned at=0;at<3;++at)need(registry.publish(identities[at],publications[at].witness->identity,publications[at].witness->config,publications[at])==NativeProbeRegistryCheck::Ready,"source camera retains genuine unmodified completed default/local publications");
    NativeProbeOrdinaryResolution result;std::string diagnostic;need(registry.resolveOrdinary(selection(rows,outside),result,&diagnostic)==NativeProbeRegistryCheck::Ready,"same completed native bank resolves for the actual offscreen source camera");return result;
}
static SkyTextureSnapshot image(Id id,std::array<std::uint8_t,4> rgba)
{return ordinary::image(id,rgba);}
static ImpostorIdentity sourceIdentity(unsigned profile,unsigned ordinal)
{return {192000+profile,192010+profile,ordinal+1,backendEpoch};}

struct AvatarBody
{
    std::array<AvatarVertex,4> vertices{};std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot texture=image(193001,{{35,45,55,255}});AvatarDrawMatrices matrices;AvatarDrawState state;
    AvatarBody()
    {
        const auto mv=modelView(3.5f);matrices.body=true;matrices.modelViewProjection=projection();matrices.normalTransform={{0,-1,0,0,1,0,0,0,0,0,1,0}};
        for(unsigned joint=0;joint<15;++joint)for(unsigned row=0;row<3;++row)std::copy_n(mv.begin()+row*4,4,matrices.palette[joint+row*15].begin());
        for(unsigned at=0;at<4;++at){vertices[at].position=localPosition((at>=2?.94f:-.94f)*3.5f,(at&1?.94f:-.94f)*3.5f);vertices[at].normal={{0,0,1}};vertices[at].uv={{at>=2?1.f:0.f,at&1?1.f:0.f}};}
        state.scope=AvatarDrawScope::ImpostorGeneration;state.cullEnabled=false;state.minimumAlpha=0;
    }
    AvatarDrawSource source()const{AvatarDrawSource result;result.resource=193002;result.revision=1;result.vertices=vertices.data();result.vertexCount=4;result.indices=indices.data();result.indexCount=6;result.texture=&texture;result.state=state;result.body=true;return result;}
};
static ImpostorGenerationSource avatarPacket(unsigned ordinal,bool clipped=false)
{
    ImpostorGenerationSource result;result.identity=sourceIdentity(0,ordinal);result.census.complete=true;result.census.opaqueBodyDraws=1;result.hasAvatarPost=true;result.depthCamera=camera();
    AvatarBody body;const auto bodyDraw=body.source();need(result.avatar.capture({frameNumber,sourceEpoch,193003,1},&bodyDraw,1)==GrassCheck::Ready,"owned deferred source body is captured without a GL context");
    result.view.width=result.view.height=side;result.view.matrices.push_back(body.matrices);
    for(unsigned sweep=0;sweep<2;++sweep)
    {
        auto& post=result.avatarPost[sweep];std::array<GrassVertex,4> vertices{};const float left=sweep?.08f:-.80f,right=sweep?.80f:-.08f;
        for(unsigned at=0;at<4;++at){vertices[at].position=localPosition((at>=2?right:left)*3,(at&1?.65f:-.65f)*3);vertices[at].normal={{0,0,1}};vertices[at].uv={{at>=2?1.f:0.f,at&1?1.f:0.f}};vertices[at].color={{255,255,255,255}};}
        auto texture=image(193010+sweep,{{145,170,195,255}});AlphaBlendDrawSource draw;draw.geometry.resource=193020+sweep;draw.geometry.revision=1;
        draw.geometry.vertices=vertices.data();draw.geometry.vertexCount=4;draw.geometry.indices=body.indices.data();draw.geometry.indexCount=6;draw.geometry.texture=&texture;
        draw.state.avatarSkin.enabled=true;draw.state.depthWrite=true;draw.state.blendEnabled=false;draw.state.colorWriteMask=7;draw.state.minimumAlpha=0;draw.state.cullMode=AlphaBlendCullMode::None;
        const auto mv=modelView(3,clipped&&sweep==1);for(unsigned joint=0;joint<15;++joint)for(unsigned row=0;row<3;++row)std::copy_n(mv.begin()+row*4,4,draw.state.avatarSkin.palette[joint+row*15].begin());
        need(post.avatar.capture({frameNumber,sourceEpoch,193030+sweep,1},&draw,1)==GrassCheck::Ready,"each actual scalar-zero avatar invocation owns its raw45 source-eye palette");
        post.view.width=post.view.height=side;auto matrices=pose(false);matrices.modelViewProjection=projection();post.view.matrices.push_back(matrices);post.lighting=light();post.hasPbr=true;
    }
    result.census.postDeferredEyeDraws=result.census.postDeferredRepeatEyeDraws=1;return result;
}

struct MaterialDraw
{
    bool pbr=false,rigged=false;std::array<LegacyMaterialVertex,4> legacy{};std::array<PbrMeshVertex,4> mesh{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};std::array<SkyTextureSnapshot,4> textures;
    LegacyAlphaMaterial legacyMaterial;PbrAlphaMaterial pbrMaterial;GrassDrawMatrices matrices;AlphaBlendDrawState state;
    MaterialDraw(unsigned panel,unsigned sweep,bool clipped):pbr((panel&1)!=0),rigged(panel<2),matrices(pose(rigged,clipped&&sweep==1))
    {
        const float left=-.88f+.44f*panel,right=left+.36f;
        for(unsigned at=0;at<4;++at){auto& l=legacy[at];auto& p=mesh[at];l.position=p.position=localPosition((at>=2?right:left)*3,(at&1?.67f:-.67f)*3);
            l.normal=p.normal={{0,0,1}};l.tangent=p.tangent={{1,0,0,1}};l.color=p.color={{255,255,255,255}};l.weights=p.weights={{.5f,1.5f,0,0}};
            p.uv={{at>=2?1.f:0.f,at&1?1.f:0.f}};for(auto& uv:l.uv)uv=p.uv;}
        textures[0]=image(194000+panel*10,{{110,145,180,155}});textures[1]=image(194001+panel*10,{{128,128,255,255}});
        textures[2]=image(194002+panel*10,{{255,150,180,180}});textures[3]=image(194003+panel*10,{{0,0,0,255}});
        legacyMaterial.hasNormalMap=legacyMaterial.hasSpecularMap=true;legacyMaterial.specularColor={{.7f,.65f,.8f,.7f}};legacyMaterial.envIntensity=.7f;
        pbrMaterial.metallicFactor=.5f;pbrMaterial.roughnessFactor=.4f;pbrMaterial.minimumAlpha=-1;pbrMaterial.doubleSided=true;
        state.cullMode=AlphaBlendCullMode::None;state.colorWriteMask=15;state.minimumAlpha=0;state.depthWrite=rigged||sweep==1;
    }
};
static ImpostorGenerationSource materialPacket(unsigned ordinal,bool clipped=false)
{
    ImpostorGenerationSource result;result.identity=sourceIdentity(1,ordinal);result.variant=ImpostorSourceVariant::Material;result.census.complete=true;
    auto& out=result.materialSource;out.depthCamera=camera();out.nodes={{194100,1,ImpostorMeshSourceNode::noParent,0},{194101,1,0,0}};out.census.complete=true;out.census.rootCount=1;out.census.nodeCount=2;
    for(unsigned sweep=0;sweep<2;++sweep)
    {
        auto& post=out.alphaPost[sweep];post.witnessedPhases.fill(true);post.litInputs.enabled=true;post.litInputs.lighting=light();
        std::array<MaterialDraw,4> inputs{{MaterialDraw(0,sweep,clipped),MaterialDraw(1,sweep,clipped),MaterialDraw(2,sweep,clipped),MaterialDraw(3,sweep,clipped)}};
        std::vector<LegacyAlphaDrawSource> legacy;std::vector<PbrAlphaDrawSource> pbrDraws;
        for(unsigned panel=0;panel<4;++panel)
        {
            const auto& input=inputs[panel];const Id serial=panel+1;const auto first=10+panel*8;
            post.physical.push_back({serial,first,6,post.events.size(),1,1});
            if(input.pbr){PbrAlphaDrawSource draw;draw.resource=194200+panel;draw.revision=1;draw.vertices=input.mesh.data();draw.vertexCount=4;draw.indices=input.indices.data();draw.indexCount=6;
                draw.skinned=input.rigged;draw.hasLights=true;draw.state=input.state;draw.material=input.pbrMaterial;for(unsigned role=0;role<4;++role)draw.textures[role]=&input.textures[role];
                post.events.push_back({ImpostorMaterialAlphaBank::Pbr,pbrDraws.size()});pbrDraws.push_back(draw);post.pbrDraws.push_back({1,serial,first,6});post.pbrView.matrices.push_back(input.matrices);}
            else{LegacyAlphaDrawSource draw;draw.resource=194200+panel;draw.revision=1;draw.vertices=input.legacy.data();draw.vertexCount=4;draw.indices=input.indices.data();draw.indexCount=6;
                draw.skinned=input.rigged;draw.hasLights=true;draw.state=input.state;draw.material=input.legacyMaterial;for(unsigned role=0;role<3;++role)draw.textures[role]=&input.textures[role];
                post.events.push_back({ImpostorMaterialAlphaBank::Legacy,legacy.size()});legacy.push_back(draw);post.legacyDraws.push_back({1,serial,first,6});post.legacyView.matrices.push_back(input.matrices);}
            ++out.nodes[1].physicalDraws;++out.census.alphaPhaseRuns[sweep][input.rigged?0:1];
        }
        post.legacyView.width=post.legacyView.height=post.pbrView.width=post.pbrView.height=side;
        need(post.legacy.capture({frameNumber,sourceEpoch,194300+sweep,1},legacy.data(),legacy.size())==GrassCheck::Ready&&
            post.pbr.capture({frameNumber,sourceEpoch,194310+sweep,1},pbrDraws.data(),pbrDraws.size())==GrassCheck::Ready,"both physical material sweeps own legacy/PBR static and raw110 rigged event banks");
        out.census.alphaPhysicalDraws[sweep]=post.physical.size();out.census.alphaNativeRuns[sweep]=post.runCount();out.census.alphaPhysicalNodeMemberships[sweep]=post.physical.size();
    }
    return result;
}
static ImpostorGenerationSource packet(unsigned profile,unsigned ordinal,const NativeProbeOrdinaryResolution* resolution=nullptr,ID3D12Device* device=nullptr,ID3D12CommandQueue* queue=nullptr,bool clipped=false)
{
    auto result=profile?materialPacket(ordinal,clipped):avatarPacket(ordinal,clipped);
    if(resolution){ImpostorModernSourceNativeInputs carrier;const auto gl=projectionGL();need(makeImpostorCompletedProbeInputs(device,queue,*resolution,result.identity,sourceEpoch,carrier,&gl)&&carrier.completedSpatial(),"actual completed mixed publications mint a sealed source-camera-only native carrier");
        const auto lighting=pbr(resolution->selection);for(unsigned sweep=0;sweep<2;++sweep)if(profile){result.materialSource.alphaPost[sweep].litInputs.modernPbr=lighting;result.materialSource.alphaPost[sweep].litInputs.nativeInputs=carrier;}
            else{result.avatarPost[sweep].pbr=lighting;result.avatarPost[sweep].nativeInputs=carrier;}
        need(result.valid(),"both physical traversals share one exact completed bank seal and actual source-camera metadata");}
    return result;
}
}
