// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Actual class3 material-alpha source transaction. Included only by the
// separate modern-material wrapper while the inherited binding campaign owns
// its hardware device, GL context and completed native publication.
#include "../firedodo_native_impostor_material_recorder.h"
#include "../firedodo_native_impostor_billboard.h"

namespace probe_binding_test::modern_material_alpha_test
{
constexpr unsigned extent=side,caseCount=32,controlCount=16;
using Pixel=std::array<float,4>;
using Matrix=std::array<float,16>;
using Geometry=std::array<Pixel,extent*extent>;
struct Image
{
    std::array<std::array<Pixel,extent*extent>,4> planes{};
    std::array<float,extent*extent> depth{};
};
inline std::filesystem::path evidenceFolder;
inline bool completed=false;
inline bool modernOnlyRequested=false;
inline Matrix identity()
{
    Matrix result{};for(unsigned at=0;at<4;++at)result[at*5]=1;return result;
}
inline Matrix projection()
{
    // Original dyadic native camera; its GL clip conversion is exact in F32.
    return {{1,0,0,0,0,1,0,0,0,0,-1.03125f,-.125f,0,0,-1,0}};
}
inline Matrix projectionGL()
{
    auto result=projection();
    for(unsigned column=0;column<4;++column)result[8+column]=2*result[8+column]-result[12+column];
    return result;
}
inline Matrix projectionGLColumns()
{
    const auto rows=projectionGL();Matrix columns{};
    for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)columns[column*4+row]=rows[row*4+column];
    return columns;
}
inline ImpostorDepthCamera camera(Id frame=frameNumber)
{
    ImpostorDepthCamera result;result.enabled=true;result.frame=frame;
    result.extent={extent,extent};result.projection=projection();result.view=identity();return result;
}
inline SkyTextureSnapshot authoredTexture(Id id,const std::array<Pixel,4>& values)
{
    auto result=forward_binding_detail::texture(id,values[0]);
    result.filter=SkyTextureFilter::Point;result.u=result.v=SkyTextureWrap::Repeat;
    auto& mip=result.mips[0];mip.width=mip.height=2;mip.bytes.resize(sizeof(values));
    std::memcpy(mip.bytes.data(),values.data(),sizeof(values));
    result.revision=skyTextureContentRevision(result);return result;
}
struct Draw
{
    bool pbr=false,rigged=false;
    unsigned maps=0,pose=0;
    std::array<LegacyMaterialVertex,4> legacyVertices{};
    std::array<PbrMeshVertex,4> pbrVertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,4> textures;
    LegacyAlphaMaterial legacyMaterial;
    PbrAlphaMaterial pbrMaterial;
    LegacyAlphaLights legacyLights;
    PbrAlphaLights pbrLights;
    AlphaBlendDrawState state;
    GrassDrawMatrices matrices;
    Matrix animation=identity();
    Draw(bool modernPbr=false,bool weighted=false,unsigned mapMask=0,unsigned phase=0,unsigned serial=0):
        pbr(modernPbr),rigged(weighted),maps(mapMask),pose(phase)
    {
        const std::array<std::array<float,3>,4> positions{{
            {{-1.6f,-1.6f,0}},{{-1.6f,1.6f,0}},{{1.6f,-1.6f,0}},{{1.6f,1.6f,0}}}};
        for(unsigned at=0;at<4;++at)
        {
            auto& legacy=legacyVertices[at];auto& material=pbrVertices[at];
            legacy.position=material.position=positions[at];
            legacy.normal=material.normal={{.12f,-.08f,.98954535f}};
            legacy.tangent=material.tangent={{.9928f,0,-.12f,1}};
            legacy.color=material.color={{187,211,163,223}};
            legacy.weights=material.weights={{.25f,109.75f,0,0}};
            const float u=(at>=2?1.f:0.f),v=(at&1?1.f:0.f);
            material.uv={{u,v}};
            for(unsigned role=0;role<3;++role)legacy.uv[role]={{u*(.83f+.11f*role)+.07f*role,
                v*(1.07f-.09f*role)+.09f*role}};
        }
        const std::array<Pixel,4> colored{{{{.61f,.17f,.33f,.25f}},{{.13f,.63f,.21f,.45f}},
            {{.52f,.29f,.69f,.65f}},{{.21f,.51f,.37f,.85f}}}};
        const std::array<Pixel,4> normals{{{{.31f,.63f,.87f,1}},{{.72f,.39f,.81f,1}},
            {{.4f,.29f,.9f,1}},{{.63f,.68f,.79f,1}}}};
        for(unsigned role=0;role<4;++role)textures[role]=authoredTexture(92000+serial*10+role,role==1?normals:colored);
        legacyMaterial.hasNormalMap=(maps&1)!=0;legacyMaterial.hasSpecularMap=(maps&2)!=0;
        legacyMaterial.specularColor={{.31f,.37f,.43f,.55f}};
        legacyMaterial.envIntensity=.23f;legacyMaterial.emissiveBrightness=.07f;
        pbrMaterial.metallicFactor=.67f;pbrMaterial.roughnessFactor=.5f;
        pbrMaterial.emissiveColor={{.03f,.02f,.01f}};pbrMaterial.minimumAlpha=-1;
        pbrMaterial.emissiveEnabled=true;pbrMaterial.doubleSided=true;
        for(unsigned role=0;role<4;++role)pbrMaterial.textureTransforms[role]=
            {{.81f+.03f*role,.93f-.04f*role,.13f*(role+1),0,.03f*role,.07f*role,0,0}};
        state.minimumAlpha=0;state.cullMode=AlphaBlendCullMode::None;state.waterPlane={{0,0,0,1}};
        matrices.modelView=identity();matrices.modelView[11]=-2;
        for(unsigned at=0;at<3;++at)matrices.normalTransform[at*5]=1;
        if(rigged)
        {
            std::array<float,12> joint{{1,0,0,0,0,1,0,0,0,0,1,0}};
            matrices.skin.joints.assign(110,joint);
            matrices.skin.joints[109][3]=phase?.17f:0;
            matrices.skin.joints[109][7]=phase?-.11f:0;
            matrices.modelViewProjection=projection();
        }
        else matrices.modelViewProjection=impostorDepthMultiply(projection(),matrices.modelView);
        animation[3]=phase?.25f:0;animation[7]=phase?-.125f:0;
    }
    void relocate(float x)
    {
        matrices.modelView[3]=x;
        if(!rigged)matrices.modelViewProjection=impostorDepthMultiply(projection(),matrices.modelView);
    }
};
struct Scene
{
    unsigned ordinal=0;
    std::array<std::vector<Draw>,2> draws;
    bool skipScreenCopy=false;
    float radianceScale=.5f,irradianceScale=.125f;
    bool identityEnvironment=false;
};
inline Scene authored(unsigned ordinal)
{
    check(ordinal<caseCount,"modern source case belongs to the fixed32 matrix");
    Scene result;result.ordinal=ordinal;
    // Both isolated IR controls must exceed the unchanged two-R8-step
    // sensitivity threshold after the original material/alpha arithmetic.
    if(ordinal==6||ordinal==16)result.irradianceScale=.5f;
    if(ordinal==6)result.radianceScale=2;
    if(ordinal<16)result.draws[0].emplace_back(false,((ordinal/4)&1)!=0,ordinal%4,ordinal/8);
    else if(ordinal<20)result.draws[0].emplace_back(true,(ordinal&1)!=0,3,(ordinal-16)/2);
    else if(ordinal==20 || ordinal==21)
    {
        if(ordinal==21){result.draws[0].emplace_back(false,true,3,1,1);result.draws[0].emplace_back(true,true,3,1,2);}
        result.draws[0].emplace_back(false,false,3,1,3);result.draws[0].emplace_back(true,false,3,1,4);
        for(unsigned at=0;at<result.draws[0].size();++at)result.draws[0][at].relocate((at&1)?.17f:-.17f);
    }
    else result.draws[0].emplace_back((ordinal&1)!=0,false,ordinal<28?0u:3u,1);
    auto& first=result.draws[0][0];
    if(ordinal==6)
    {
        // Keep roughness at its authored full-chain LOD2.25, while making
        // its specular RGB and grazing Fresnel survive R8 source storage.
        first.legacyMaterial.specularColor={{.7f,.8f,.9f,.55f}};
        for(auto& vertex:first.legacyVertices){vertex.normal={{.9539392f,0,.3f}};vertex.tangent={{0,1,0,1}};}
    }
    if(ordinal==22 || ordinal==23)
    {
        auto& texture=first.textures[0];
        for(unsigned pixel=0;pixel<4;++pixel){const float zero=0;std::memcpy(texture.mips[0].bytes.data()+(pixel*4+3)*4,&zero,4);}
        texture.revision=skyTextureContentRevision(texture);
        first.legacyMaterial.specularColor={};first.legacyMaterial.envIntensity=0;first.legacyMaterial.emissiveBrightness=0;
    }
    if(ordinal==26 || ordinal==27)result.skipScreenCopy=true;
    if(ordinal==28){first.pbr=true;first.indices={{0,1,2,2,1,3}};}
    if(ordinal==29){first.pbr=false;first.legacyMaterial.emissiveBrightness=1;}
    if(ordinal==30){first.pbr=true;first.pbrMaterial.metallicFactor=0;first.pbrMaterial.roughnessFactor=.9f;}
    if(ordinal==31)
    {
        first.pbr=false;first.legacyMaterial.hasNormalMap=false;first.legacyMaterial.hasSpecularMap=false;
        first.legacyMaterial.specularColor={{.2f,.3f,.4f,.8f}};
        first.legacyMaterial.envIntensity=0;first.legacyMaterial.emissiveBrightness=0;result.radianceScale=8;
        for(auto& vertex:first.legacyVertices){vertex.normal={{.9539392f,0,.3f}};vertex.tangent={{0,1,0,1}};}
    }
    result.draws[1]=result.draws[0];
    if(ordinal>=24 && ordinal<=27)for(auto& draw:result.draws[1])draw.relocate(100);
    return result;
}
inline ImpostorGenerationSource source(const Scene& scene,const ReflectionProbeGpuSourceInputs& environment,
    const std::shared_ptr<const ReflectionProbePublishedGeneration>& publication,ID3D12Device* device,
    bool cpuOnly=false)
{
    ImpostorGenerationSource result;result.variant=ImpostorSourceVariant::Material;
    result.identity={88001,88002,1,88003};result.census.complete=true;
    auto& output=result.materialSource;output.depthCamera=camera();
    output.nodes={{98001,1,ImpostorMeshSourceNode::noParent,0},{98002,1,0,0}};
    output.census.complete=true;output.census.rootCount=1;output.census.nodeCount=2;
    auto native=environment;native.radianceScale=scene.radianceScale;native.irradianceScale=scene.irradianceScale;
    for(unsigned sweep=0;sweep<2;++sweep)
    {
        auto& post=output.alphaPost[sweep];post.witnessedPhases.fill(true);post.skipScreenCopy=scene.skipScreenCopy;
        post.litInputs.enabled=true;auto& light=post.litInputs.lighting;
        light.classicMode=0;light.preExposure=1;light.sunlight={{.025f,.03f,.035f}};
        light.ambient={{.02f,.025f,.03f}};light.lightDirection=light.lightNorm={{.2f,.3f,.9327379f}};
        if(!cpuOnly)
        {
            post.litInputs.modernPbr=packet(native,true);
            post.litInputs.modernPbr.inverseProjection=terrainLightingInverseProjection(projectionGLColumns());
            post.litInputs.modernPbr.environmentTransform=scene.identityEnvironment?
                std::array<float,9>{{1,0,0,0,1,0,0,0,1}}:std::array<float,9>{{0,0,1,0,1,0,-1,0,0}};
            post.litInputs.modernPbr.defaultProbeCenterEye={{.375f,-.625f,-1.25f}};
            check(makeImpostorModernSourceNativeInputs(device,native,publication,post.litInputs.nativeInputs),
                "modern material source owns an actual complete retired native publication");
        }
        std::vector<LegacyAlphaDrawSource> legacy;
        std::vector<PbrAlphaDrawSource> pbr;
        for(std::size_t at=0;at<scene.draws[sweep].size();++at)
        {
            const auto& original=scene.draws[sweep][at];
            const Id serial=post.physical.size()+1;const auto firstIndex=static_cast<std::uint32_t>(7+serial*9);
            post.physical.push_back({serial,firstIndex,6,post.events.size(),1,1});
            auto state=original.state;state.depthWrite=original.rigged || sweep==1 || scene.skipScreenCopy;
            if(original.pbr)
            {
                PbrAlphaDrawSource draw;draw.resource=99100+at;draw.revision=1;
                draw.vertices=original.pbrVertices.data();draw.vertexCount=4;draw.indices=original.indices.data();draw.indexCount=6;
                draw.skinned=original.rigged;draw.hasLights=true;draw.lights=original.pbrLights;
                draw.state=state;draw.material=original.pbrMaterial;draw.textureMatrix=original.animation;
                for(unsigned role=0;role<4;++role)draw.textures[role]=&original.textures[role];
                post.events.push_back({ImpostorMaterialAlphaBank::Pbr,pbr.size()});pbr.push_back(draw);
                post.pbrDraws.push_back({1,serial,firstIndex,6});post.pbrView.matrices.push_back(original.matrices);
            }
            else
            {
                LegacyAlphaDrawSource draw;draw.resource=99200+at;draw.revision=1;
                draw.vertices=original.legacyVertices.data();draw.vertexCount=4;draw.indices=original.indices.data();draw.indexCount=6;
                draw.skinned=original.rigged;draw.hasLights=true;draw.lights=original.legacyLights;
                draw.state=state;draw.material=original.legacyMaterial;draw.textureMatrix=original.animation;
                for(unsigned role=0;role<3;++role)draw.textures[role]=&original.textures[role];
                post.events.push_back({ImpostorMaterialAlphaBank::Legacy,legacy.size()});legacy.push_back(draw);
                post.legacyDraws.push_back({1,serial,firstIndex,6});post.legacyView.matrices.push_back(original.matrices);
            }
            ++output.nodes[1].physicalDraws;++output.census.alphaPhaseRuns[sweep][original.rigged?0:1];
        }
        if(!legacy.empty())
        {
            post.legacyView.width=post.legacyView.height=extent;
            check(post.legacy.capture({frameNumber,1,99300+sweep,1},legacy.data(),legacy.size())==GrassCheck::Ready,
                "modern source owns complete legacy material-alpha geometry");
        }
        if(!pbr.empty())
        {
            post.pbrView.width=post.pbrView.height=extent;
            check(post.pbr.capture({frameNumber,1,99400+sweep,1},pbr.data(),pbr.size())==GrassCheck::Ready,
                "modern source owns complete PBR material-alpha geometry");
        }
        output.census.alphaPhysicalDraws[sweep]=post.physical.size();
        output.census.alphaNativeRuns[sweep]=post.runCount();
        output.census.alphaPhysicalNodeMemberships[sweep]=post.physical.size();
    }
    if(!cpuOnly)check(result.valid(),"complete two-sweep class3 source packet validates before GPU allocation");
    return result;
}
inline void cpu()
{
    for(unsigned at=0;at<caseCount;++at)
    {
        const auto scene=authored(at);const auto packet=source(scene,{},nullptr,nullptr,true);
        check(camera().valid() && !packet.valid(),"CPU-only matrix has valid camera and rejects missing native publication without devices");
        for(unsigned sweep=0;sweep<2;++sweep)for(const auto& draw:scene.draws[sweep])
        {
            check(draw.state.valid() && draw.matrices.valid(),"all32 original authored material/state/110joint poses remain finite without graphics");
            check(impostorDepthMatrixMatches(draw.matrices.modelViewProjection,draw.rigged?projection():
                impostorDepthMultiply(projection(),draw.matrices.modelView)),"source projection is linked to its actual source eye");
        }
    }
    std::cout<<"PASS modern material alpha authored CPU cases=32 devices=0 GLContexts=0"<<std::endl;
}
}

#include "firedodo_native_impostor_modern_material_alpha_gl.h"

namespace probe_binding_test::modern_material_alpha_test
{
constexpr std::array<unsigned,controlCount> controlBases{{6,16,6,16,6,16,6,16,21,16,6,12,19,6,16,31}};
constexpr std::array<const char*,controlCount> controlNames{{"legacy-radiance-loss","pbr-radiance-loss",
    "legacy-irradiance-loss","pbr-irradiance-loss","legacy-original-sampler-mip0","pbr-original-sampler-mip0",
    "legacy-repeat-sweep-loss","pbr-repeat-sweep-loss","mixed-sorted-order-loss","pbr-khr-transform-loss",
    "legacy-independent-uv-loss","legacy-joint109-loss","pbr-joint109-loss","legacy-environment-rotation-loss",
    "pbr-environment-rotation-loss","legacy-hdr-radiance-gain-loss"}};
inline Scene control(unsigned at)
{
    auto value=authored(controlBases[at]);
    if(at<2)value.radianceScale=0;
    else if(at<4)value.irradianceScale=0;
    else if(at==6||at==7)for(auto& draw:value.draws[1])draw.relocate(100);
    else if(at==8)for(auto& draws:value.draws)
    {
        std::stable_sort(draws.begin(),draws.end(),[](const Draw& a,const Draw& b){return a.rigged>b.rigged;});
        auto middle=std::find_if(draws.begin(),draws.end(),[](const Draw& draw){return !draw.rigged;});
        std::reverse(draws.begin(),middle);std::reverse(middle,draws.end());
    }
    else if(at==9)for(auto& draws:value.draws)for(auto& draw:draws)
        for(auto& transform:draw.pbrMaterial.textureTransforms)transform={{1,1,0,0,0,0,0,0}};
    else if(at==10)for(auto& draws:value.draws)for(auto& draw:draws)
        for(auto& vertex:draw.legacyVertices)vertex.uv[1]=vertex.uv[2]=vertex.uv[0];
    else if(at==11||at==12)for(auto& draws:value.draws)for(auto& draw:draws)
        draw.matrices.skin.joints[109]=draw.matrices.skin.joints[0];
    else if(at==13||at==14)value.identityEnvironment=true;
    else if(at==15)value.radianceScale=1;
    return value;
}
inline std::vector<std::uint8_t> imageBytes(const Image& image)
{
    std::vector<std::uint8_t> result(sizeof(image.planes)+sizeof(image.depth));
    std::memcpy(result.data(),image.planes.data(),sizeof(image.planes));
    std::memcpy(result.data()+sizeof(image.planes),image.depth.data(),sizeof(image.depth));return result;
}
inline std::vector<std::uint8_t> geometryBytes(const Geometry& geometry)
{
    std::vector<std::uint8_t> result(sizeof(geometry));std::memcpy(result.data(),geometry.data(),sizeof(geometry));return result;
}
inline unsigned changed(const Image& left,const Image& right)
{
    unsigned count=0;for(unsigned pixel=0;pixel<extent*extent;++pixel)
    {
        bool different=(left.depth[pixel]<1)!=(right.depth[pixel]<1);
        for(unsigned channel=0;channel<3;++channel)
            different|=std::fabs(left.planes[0][pixel][channel]-right.planes[0][pixel][channel])>=.0041f;
        count+=different;
    }return count;
}
inline float maximumRgbDifference(const Image& left,const Image& right)
{
    float result=0;for(unsigned pixel=0;pixel<extent*extent;++pixel)for(unsigned channel=0;channel<3;++channel)
        result=std::max(result,std::fabs(left.planes[0][pixel][channel]-right.planes[0][pixel][channel]));return result;
}
inline void compare(const Image& actual,const Image& reference,bool sourceImage)
{
    constexpr std::array<float,4> bounds{{.0041f,.0041f,.00006f,.002f}};
    for(unsigned pixel=0;pixel<extent*extent;++pixel)
    {
        const auto a=actual.depth[pixel],b=reference.depth[pixel];
        check(std::isfinite(a)&&std::isfinite(b)&&a>=0&&a<=1&&b>=0&&b<=1&&
            std::fabs(a-b)<(sourceImage?2.f/16777215.f:.00002f),"every original source D24/terminal D32 depth keeps inherited bounds");
        check((a<1)==(b<1),"every original source/terminal coverage bit agrees without cropping");
        for(unsigned plane=0;plane<4;++plane)for(unsigned channel=0;channel<4;++channel)
        {
            const auto x=actual.planes[plane][pixel][channel],y=reference.planes[plane][pixel][channel];
            check(std::isfinite(x)&&std::isfinite(y)&&std::fabs(x-y)<bounds[plane],
                "all original quantized material components preserve inherited per-plane bounds");
        }
    }
}
struct Artifacts
{
    std::filesystem::path folder;std::vector<std::string> files;
    std::array<unsigned,controlCount> nativeChanged{},glChanged{};
    std::array<Image,caseCount> nativePre{},glPre{};
    unsigned prePairs=0,sourcePairs=0,terminalPairs=0,geometryPairs=0,cubePairs=0,sourceRawPairs=0;
    unsigned pendingOwners=0,retiredWitnesses=0,policyRejections=0;
    unsigned originalBindingCaptures=0,originalBindingSamplerRejections=0;
    unsigned ineffectualControls=0;
    float legacyGlossMax=0;unsigned legacyGlossClampedComponents=0;
    explicit Artifacts(const std::filesystem::path& path):folder(path)
    {check(!std::filesystem::exists(folder)&&std::filesystem::create_directories(folder),"new closed source evidence directory");}
    void bytes(const std::string& name,const std::vector<std::uint8_t>& data)
    {check(std::find(files.begin(),files.end(),name)==files.end(),"each original evidence artifact written once");
        std::filesystem::create_directories((folder/name).parent_path());pf::writeFile(folder/name,data);files.push_back(name);}
    void pair(const std::string& stem,const Image& actual,const Image& reference,unsigned kind,bool matchedInputs=true)
    {
        bytes(stem+"-native.f32",imageBytes(actual));bytes(stem+"-gl.f32",imageBytes(reference));
        if(matchedInputs)compare(actual,reference,kind<2);
        else {compare(actual,actual,kind<2);compare(reference,reference,kind<2);}
        if(kind==0)++prePairs;else if(kind==1)++sourcePairs;else ++terminalPairs;
        if(kind==1)for(unsigned pixel=0;pixel<extent*extent;++pixel)
            check(actual.planes[0][pixel][3]==(actual.depth[pixel]<1?1.f:0.f),"final mask is exactly original commonD24 coverage");
    }
    void geometry(const std::string& stem,const Geometry& actual,const Geometry& reference)
    {
        bytes(stem+"-geometry-native.f32",geometryBytes(actual));bytes(stem+"-geometry-gl.f32",geometryBytes(reference));
        for(unsigned pixel=0;pixel<extent*extent;++pixel)for(unsigned channel=0;channel<4;++channel)
        {
            const auto a=actual[pixel][channel],b=reference[pixel][channel];
            check(std::isfinite(a)&&std::isfinite(b)&&(channel<2?std::fabs(a-b)<2.f/16777215.f:a==b),
                "all original triangle derivatives and exact owner/validity survive source cache");
        }++geometryPairs;
    }
    void packed(const std::string& stage,unsigned face,unsigned mip,unsigned size,
        const std::vector<std::uint8_t>& actual,const std::vector<std::uint8_t>& reference)
    {
        const auto stem="probe-"+stage+"-face"+std::to_string(face)+"-mip"+std::to_string(mip);
        bytes(stem+"-native.bin",actual);bytes(stem+"-gl.bin",reference);
        check(actual.size()==std::size_t(size)*size*4&&reference.size()==actual.size(),"all packed HDR cube rows retained");
        for(std::size_t at=0;at<actual.size();at+=4)
        {
            std::uint32_t a=0,b=0;std::memcpy(&a,actual.data()+at,4);std::memcpy(&b,reference.data()+at,4);
            for(unsigned c=0;c<3;++c){const unsigned bits=c==2?10:11,shift=c==0?0:c==1?11:22,mask=(1u<<bits)-1;
                const auto x=(a>>shift)&mask,y=(b>>shift)&mask;
                check((x>>(bits-5))<31&&(y>>(bits-5))<31&&std::abs(int(x)-int(y))<=1,
                    "all six native/originalGL filtered HDR faces preserve inherited one packed-unit bound");}
        }++cubePairs;
    }
};
struct Pattern
{
    std::unique_ptr<ReflectionProbeGpuProducer> producer;
    std::unique_ptr<pf::GlOracle> bootstrap,direct,bounce;
    ReflectionProbeNativeGeneration published;
    ReflectionProbeGpuSourceInputs environment;
    Pattern(ID3D12Device* device,ID3D12CommandQueue* queue,Artifacts& output)
    {
        bootstrap=std::make_unique<pf::GlOracle>();bootstrap->clearRadiance();
        direct=std::make_unique<pf::GlOracle>();bounce=std::make_unique<pf::GlOracle>();
        producer=std::make_unique<ReflectionProbeGpuProducer>();ReflectionProbeUpdateConfig config;config.resolution=pf::resolution;
        ReflectionProbeUpdateIdentity identity;identity.backend=5501;identity.provider=5502;identity.epoch=5503;identity.defaultProbe=5504;
        auto pipeline=std::make_shared<pf::ProducerPipeline>(device);
        check(SUCCEEDED(producer->create(device,queue,identity,config)),"extra real producer owns independent nonconstant original HDR source");
        pf::producerUntil(*producer,[&]{return producer->retired();});check(SUCCEEDED(producer->poll())&&SUCCEEDED(producer->begin(1)),"native original patterned generation begins after bootstrap retirement");
        std::array<std::array<std::shared_ptr<pf::ProducerDraw>,6>,2> draws;
        direct->producerSource(1,bootstrap->radiance,0,false);
        for(unsigned phase=0;phase<2;++phase)
        {
            if(phase){pf::producerUntil(*producer,[&]{return producer->policy().stage()==ReflectionProbeUpdateStage::BounceFaces;});bounce->producerSource(1,bootstrap->radiance,direct->irradiance,true);}
            auto& oracle=phase?*bounce:*direct;
            for(unsigned face=0;face<6;++face)
            {
                output.bytes("probe-"+std::string(phase?"bounce":"direct")+"-source-face"+std::to_string(face)+"-gl.bin",oracle.read(oracle.faces[face],pf::sourceSize,true));
                draws[phase][face]=std::make_shared<pf::ProducerDraw>(device,pipeline,1);
                check(SUCCEEDED(producer->recordFace(pf::producerObservation(config,1,phase,face),draws[phase][face])),"actual native source callback records all12 faces in direct/freshIR/bounce order");
                oracle.sourceFace(face);oracle.vertical(face);oracle.mips(face);
            }oracle.convolution(phase==0);
        }
        pf::producerUntil(*producer,[&]{return producer->published().valid()&&producer->retired();});published=producer->published();
        check(published.valid()&&published.witness->generation==1&&published.witness->faces.size()==12,"source material controls consume only complete real two-phase publication");
        for(unsigned phase=0;phase<2;++phase)for(unsigned face=0;face<6;++face)
        {output.bytes("probe-"+std::string(phase?"bounce":"direct")+"-source-face"+std::to_string(face)+"-native.bin",draws[phase][face]->source.read(true));++output.sourceRawPairs;}
        CloudCommandContext commands;check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"full native filtered cube audit consumer");
        std::array<pf::Readback,6> ir;std::array<pf::Readback,36> rad;
        for(unsigned face=0;face<6;++face){ir[face].record(device,commands.list(),published.irradiance.resource(),face);
            for(unsigned mip=0;mip<6;++mip)rad[face*6+mip].record(device,commands.list(),published.radiance.resource(),mip+face*6);}
        check(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native filtered pixel readback retires authoritatively");
        for(unsigned face=0;face<6;++face){output.packed("irradiance",face,0,16,ir[face].read(true),direct->read(direct->irradiance,16,false,int(face)));
            for(unsigned mip=0;mip<6;++mip)output.packed("radiance",face,mip,pf::resolution>>mip,rad[face*6+mip].read(true),bounce->read(bounce->radiance,pf::resolution>>mip,false,int(face),mip));}
        environment.radiance=published.radiance;environment.irradiance=published.irradiance;environment.radianceScale=environment.irradianceScale=.125f;
    }
};

struct Observed { Image premask,image;Geometry geometry{};NativeImpostorAtlasImage lease; };
inline Image readImage(const std::array<CloudReadback,4>& colors,const impostor_binding_detail::Readback& depth,bool bottomFirst)
{
    const auto raw=depth.read();Image result;
    for(unsigned y=0;y<extent;++y)for(unsigned x=0;x<extent;++x)
    {
        const unsigned row=bottomFirst?extent-1-y:y,at=y*extent+x;
        std::uint32_t value=0;std::memcpy(&value,raw.data()+(row*extent+x)*4,4);result.depth[at]=float(value&0xffffffu)/16777215.f;
        for(unsigned plane=0;plane<4;++plane)check(SUCCEEDED(colors[plane].copyRgbaPixel(x,row,result.planes[plane][at])),"decode complete original typed source plane after fence retirement");
    }return result;
}
inline Observed produce(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorGenerationSource input,
    const std::shared_ptr<const void>& radOwner,long radBaseline,const std::shared_ptr<const void>& irOwner,long irBaseline,Artifacts& output)
{
    ImpostorMaterialSourceRecorder raw;NativeImpostorAtlas atlas;std::string diagnostic;InheritedSamplerScope inherited;
    auto hr=raw.create(device,queue,input.materialSource,&diagnostic);
    if(FAILED(hr))std::cerr<<"modern raw source create hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    check(SUCCEEDED(hr)&&SUCCEEDED(atlas.create(device,queue,input,&diagnostic))&&SUCCEEDED(raw.record())&&SUCCEEDED(atlas.record()),"actual raw producer and complete native Atlas record class3 material source");
    std::array<CloudReadback,4> rawColors,colors;
    for(unsigned plane=0;plane<4;++plane)
    {
        check(SUCCEEDED(rawColors[plane].create(device,raw.rawMaterialOutput(plane),extent,extent))&&SUCCEEDED(rawColors[plane].record(raw.readbackCommands(),raw.rawMaterialOutput(plane))),"actual complete pre-mask source plane readback");
        auto* resource=atlas.output(plane);pf::transition(atlas.readbackCommands(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        check(SUCCEEDED(colors[plane].create(device,resource,extent,extent))&&SUCCEEDED(colors[plane].record(atlas.readbackCommands(),resource)),"actual complete final source plane readback");
        pf::transition(atlas.readbackCommands(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    }
    impostor_binding_detail::Readback rawDepth,depth;rawDepth.record(device,raw.readbackCommands(),raw.rawDepthOutput(),D3D12_RESOURCE_STATE_COPY_SOURCE,4);
    depth.record(device,atlas.readbackCommands(),atlas.depthOutput(),atlas.depthOutputState(),4);
    pf::Gate held(device,queue);check(SUCCEEDED(raw.submit())&&SUCCEEDED(atlas.submit())&&raw.ready()==E_PENDING&&atlas.ready()==E_PENDING,"source recorders stay pending behind actual queue fence");
    check(!atlas.image().valid()&&atlas.image().retiredSourceWitness().empty(),"no source cache or retired witness is published before its real fence");
    input={};check(radOwner.use_count()>radBaseline&&irOwner.use_count()>irBaseline,"recorders retain real native RAD/IR after all caller source capabilities are dropped");++output.pendingOwners;
    held.release();check(SUCCEEDED(raw.wait(30000))&&SUCCEEDED(atlas.wait(30000)),"all source planes and transient probe dependencies retire at authoritative fences");
    Observed result;result.premask=readImage(rawColors,rawDepth,true);result.image=readImage(colors,depth,false);result.lease=atlas.image();
    const auto* retired=result.lease.retiredSourcePacket();
    check(result.lease.valid()&&result.lease.materialPlaneCount()==4&&result.lease.nativeDefaultProbePostPasses()==2&&
        retired&&!retired->valid()&&result.lease.retiredSourceWitness().matches(*retired)&&
        retired->materialSource.alphaPost[0].litInputs.nativeInputs.empty()&&retired->materialSource.alphaPost[1].litInputs.nativeInputs.empty(),
        "only exact retired source witness admits cached planes after native capabilities release");
    check(radOwner.use_count()==radBaseline&&irOwner.use_count()==irBaseline,"cached image retains no transient native default cube leases after retirement");++output.retiredWitnesses;
    CloudCommandContext copies;CloudReadback geometry;
    check(result.lease.geometry()&&SUCCEEDED(copies.create(device,queue))&&SUCCEEDED(copies.begin())&&
        SUCCEEDED(geometry.create(device,result.lease.geometry(),extent,extent)),"complete independent triangle ownership/derivative resource");
    pf::transition(copies.list(),result.lease.geometry(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    check(SUCCEEDED(geometry.record(copies.list(),result.lease.geometry())),"source geometry copied in original RGBA32F domain");
    pf::transition(copies.list(),result.lease.geometry(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    check(SUCCEEDED(copies.submit())&&SUCCEEDED(copies.wait(30000)),"independent geometry readback retires before mapping");
    for(unsigned y=0;y<extent;++y)for(unsigned x=0;x<extent;++x)
        check(SUCCEEDED(geometry.copyRgbaPixel(x,y,result.geometry[y*extent+x])),"all independent triangle gradients and owner IDs retained");
    return result;
}
inline ImpostorBillboardDraw billboard(const NativeImpostorAtlasImage& lease,bool depth)
{
    ImpostorBillboardDraw result;result.image=lease;result.identity=lease.identity();result.state.cullEnabled=false;
    const std::array<std::array<float,2>,6> corners{{{{-1,-1}},{{-1,1}},{{1,-1}},{{-1,1}},{{1,1}},{{1,-1}}}};
    for(unsigned at=0;at<6;++at){result.vertices[at].position={{corners[at][0],corners[at][1],0}};
        result.vertices[at].uv={{(corners[at][0]+1)*.5f,(corners[at][1]+1)*.5f}};}
    result.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,0,.5f,0,0,0,1}};
    if(depth)
    {
        result.depthCamera=camera(frameNumber+1);result.modelViewProjection=projection();
        // Depth continuation requires the production canonical six-UV tape.
        // Its physical plane also covers this authored perspective frustum;
        // the depth VS derives its actual reference plane from those UV rays.
        constexpr std::array<std::array<float,2>,6> uv{{{{0,0}},{{1,0}},{{1,1}},{{0,0}},{{1,1}},{{0,1}}}};
        for(unsigned at=0;at<6;++at){result.vertices[at].uv=uv[at];
            result.vertices[at].position={{uv[at][0]*4-2,uv[at][1]*4-2,-2}};}
    }
    return result;
}
inline Image terminal(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorBillboardDraw draw)
{
    ImpostorBillboardFrame frame;frame.frame=frameNumber+1;frame.backend=draw.identity.backend;frame.width=frame.height=extent;frame.draws.push_back(draw);
    TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    NativeImpostorBillboardFrame owner;std::string diagnostic;InheritedSamplerScope inherited;
    if(!frame.valid(&diagnostic))std::cerr<<"modern terminal actual frame gate "<<diagnostic<<std::endl;
    auto hr=owner.create(device,queue,config,frame,&diagnostic);if(FAILED(hr))std::cerr<<"modern terminal create "<<diagnostic<<std::endl;
    check(SUCCEEDED(hr)&&SUCCEEDED(owner.record()),"actual planar/depth cache consumer records all4 material planes");
    std::array<CloudReadback,4> colors;CloudReadback depth;
    for(unsigned plane=0;plane<4;++plane)check(SUCCEEDED(colors[plane].create(device,owner.output(plane),extent,extent))&&SUCCEEDED(colors[plane].record(owner.readbackCommands(),owner.output(plane))),"terminal copies all original MRT components");
    check(SUCCEEDED(depth.create(device,owner.depthOutput(),extent,extent))&&SUCCEEDED(depth.record(owner.readbackCommands(),owner.depthOutput())),"terminal original D32 observation");
    pf::Gate held(device,queue);frame={};draw={};check(SUCCEEDED(owner.submit())&&owner.ready()==E_PENDING,"terminal owns cache lease behind authoritative held fence");
    held.release();check(SUCCEEDED(owner.wait(30000)),"cached source consumer completes on actual fence");Image result;
    for(unsigned y=0;y<extent;++y)for(unsigned x=0;x<extent;++x){const auto at=y*extent+x;
        for(unsigned plane=0;plane<4;++plane)check(SUCCEEDED(colors[plane].copyRgbaPixel(x,y,result.planes[plane][at])),"complete original terminal material pixels");
        check(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"complete original terminal depth pixels");}return result;
}

template<class Array>inline void jsonArray(std::ostream& stream,const Array& values)
{stream<<'[';bool first=true;for(const auto& value:values){if(!first)stream<<',';first=false;stream<<+value;}stream<<']';}
inline void state(Artifacts& output,const std::string& stem,const Scene& scene,const ImpostorGenerationSource& input,bool forceMip0)
{
    std::ostringstream stream;stream<<std::setprecision(9)<<"{\"ordinal\":"<<scene.ordinal<<",\"frame\":"<<frameNumber
        <<",\"sourceClass\":3,\"reflectionLevel\":0,\"nativeCubeBanks\":2,\"cpuCubeBanks\":0,\"originalGLSamplerMip0Loss\":"<<(forceMip0?"true":"false")
        <<",\"radianceScale\":"<<scene.radianceScale<<",\"irradianceScale\":"<<scene.irradianceScale<<",\"skipScreenCopy\":"<<(scene.skipScreenCopy?"true":"false")
        <<",\"projection\":";jsonArray(stream,projection());stream<<",\"sweeps\":[";
    for(unsigned sweep=0;sweep<2;++sweep)
    {
        if(sweep)stream<<',';const auto& lighting=input.materialSource.alphaPost[sweep].litInputs;
        check(lighting.modern()&&lighting.textureCount()==2&&lighting.nativeInputs.validFor(frameNumber,lighting.modernPbr),"actual source packet retains exactly2 authored lookup assets and typed native cubes");
        stream<<"{\"environmentTransform\":";jsonArray(stream,lighting.modernPbr.environmentTransform);
        stream<<",\"inverseProjection\":";jsonArray(stream,lighting.modernPbr.inverseProjection);
        stream<<",\"centerEye\":";jsonArray(stream,lighting.modernPbr.defaultProbeCenterEye);
        stream<<",\"maxProbeLod\":"<<lighting.modernPbr.maxProbeLod<<",\"draws\":[";
        for(std::size_t at=0;at<scene.draws[sweep].size();++at)
        {
            if(at)stream<<',';const auto& draw=scene.draws[sweep][at];
            stream<<"{\"pbr\":"<<(draw.pbr?"true":"false")<<",\"rigged\":"<<(draw.rigged?"true":"false")<<",\"maps\":"<<draw.maps<<",\"pose\":"<<draw.pose
                <<",\"depthWrite\":"<<((draw.rigged||sweep||scene.skipScreenCopy)?"true":"false")<<",\"RGBAWriteMask\":15,\"alphaCutoff\":0,\"joints\":"<<draw.matrices.skin.joints.size()
                <<",\"indices\":";jsonArray(stream,draw.indices);stream<<",\"modelView\":";jsonArray(stream,draw.matrices.modelView);
            stream<<",\"MVP\":";jsonArray(stream,draw.matrices.modelViewProjection);stream<<",\"animation\":";jsonArray(stream,draw.animation);
            stream<<",\"joint109\":";if(draw.rigged)jsonArray(stream,draw.matrices.skin.joints[109]);else stream<<"[]";
            stream<<",\"textureBytes\":[";for(unsigned role=0;role<4;++role){if(role)stream<<',';jsonArray(stream,draw.textures[role].mips[0].bytes);}stream<<"]}";
        }stream<<"]}";
    }stream<<"]}\n";const auto text=stream.str();output.bytes(stem+"-state.json",{text.begin(),text.end()});
}
inline ImpostorMaterialAlphaLighting cpuLighting(const ImpostorMaterialAlphaLighting& modern)
{
    auto result=modern;result.nativeInputs={};result.brdf=modern.modernPbr.brdf;result.legacyLightFunc=modern.modernPbr.legacyLightFunc;result.modernPbr={};
    for(auto& face:result.skyFaces){face.resource=99401;face.revision=1;face.role=SkyTextureRole::Environment;face.format=SkyTextureFormat::LinearRGBA8;
        face.u=face.v=SkyTextureWrap::Clamp;face.filter=SkyTextureFilter::Linear;face.lastMip=0;SkyTextureMip mip;mip.width=mip.height=64;mip.bytes.assign(64*64*4,128);face.mips.push_back(std::move(mip));}
    check(result.valid(),"CPU/native switch controls use a separately valid complete original class2 provider");return result;
}
inline void negatives(ID3D12Device* device,ID3D12CommandQueue* queue,const Pattern& pattern,Artifacts& output)
{
    const auto original=source(authored(21),pattern.environment,pattern.published.witness,device);
    // The four-draw case21 fills the32-owner budget with native's two LUTs.
    // Use a compact mixed-family packet when replacing them with class2's
    // three assets, so a provider-switch rejection cannot be a budget failure.
    const auto compact=source(authored(20),pattern.environment,pattern.published.witness,device);
    for(unsigned which=0;which<14;++which)
    {
        auto bad=(which==9||which==10)?compact:original;auto& lit=bad.materialSource.alphaPost[1].litInputs;
        switch(which)
        {
            case 0:lit.nativeInputs={};break;
            case 1:++lit.modernPbr.frame;break;
            case 2:lit.lighting.classicMode=1;break;
            case 3:lit.skyFaces[0]=authoredTexture(99501,{{{{.2f,.3f,.4f,1}},{{.2f,.3f,.4f,1}},{{.2f,.3f,.4f,1}},{{.2f,.3f,.4f,1}}}});break;
            case 4:lit.brdf=lit.modernPbr.brdf;break;
            case 5:lit.modernPbr.maxProbeLod=0;break;
            case 6:lit.modernPbr.radianceScale+=1;break;
            case 7:lit.modernPbr.legacyLightFunc={};break;
            case 8:lit.modernPbr.brdf={};break;
            case 9:bad.materialSource.alphaPost[0].litInputs=cpuLighting(lit);break;
            case 10:lit=cpuLighting(lit);break;
            case 11:
            {
                const auto copied=std::make_shared<const ReflectionProbePublishedGeneration>(*pattern.published.witness);
                auto environment=pattern.environment;environment.radianceScale=lit.modernPbr.radianceScale;environment.irradianceScale=lit.modernPbr.irradianceScale;
                ImpostorModernSourceNativeInputs other;check(makeImpostorModernSourceNativeInputs(device,environment,copied,other),"same device/resources but separately owned publication control can be observed independently");lit.nativeInputs=other;break;
            }
            case 12:lit.reflectionProbeAmbiance=1;break;
            case 13:lit.environmentTransform={{0,0,1,0,1,0,-1,0,0}};break;
        }
        NativeImpostorAtlas rejected;check(!bad.valid()&&rejected.create(device,queue,bad)==E_INVALIDARG,"modern source provenance/provider/asset mismatch rejects before GPU allocation");++output.policyRejections;
    }
    auto cpu=compact;for(auto& pass:cpu.materialSource.alphaPost)pass.litInputs=cpuLighting(pass.litInputs);
    check(cpu.materialSource.alphaPost[0].textureCount()+cpu.materialSource.alphaPost[1].textureCount()==20&&cpu.valid(),
        "two complete CPU source sweeps fit the original texture budget and remain independently valid");
}
inline unsigned validateDebug(ID3D12InfoQueue* info,UINT64 start)
{
    check(info&&info->GetNumMessagesDiscardedByMessageCountLimit()==0,"new source campaign retains complete native debug inventory");unsigned notices=0;
    for(UINT64 at=start;at<info->GetNumStoredMessages();++at)
    {
        SIZE_T size=0;check(SUCCEEDED(info->GetMessage(at,nullptr,&size)),"new source debug message size");std::vector<std::uint8_t> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());check(SUCCEEDED(info->GetMessage(at,message,&size)),"new source complete debug message");bool inherited=false;
        if(message->ID==static_cast<D3D12_MESSAGE_ID>(1361)&&message->Severity==D3D12_MESSAGE_SEVERITY_WARNING)
        {
            const bool scoped=std::any_of(inheritedSamplerRanges.begin(),inheritedSamplerRanges.end(),[&](const auto& span){return at>=span.first&&at<span.second;});
            if(scoped)for(const char* filter:{"MIN_MAG_MIP_POINT","MIN_MAG_MIP_LINEAR","MIN_MAG_LINEAR_MIP_POINT","MIN_POINT_MAG_MIP_LINEAR"})
            {
                const std::string text="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_"+std::string(filter)+
                    " is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
                inherited|=text==message->pDescription;
            }
        }
        if(inherited)++notices;else if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING){std::cerr<<message->pDescription<<std::endl;check(false,"no unclassified modern source warning/error/corruption");}
    }check(glGetError()==GL_NO_ERROR&&debugErrors==0,"original class3 source/terminal GL campaign has no correctness errors");return notices;
}
inline void run(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // The two original32-image control banks exceed the default thread stack.
    // Own their unchanged full-pixel evidence on the heap before any capture.
    auto evidence=std::make_unique<Artifacts>(evidenceFolder);auto& output=*evidence;
    const auto debugStart=debugQueue->GetNumStoredMessages();Pattern pattern(device,queue,output);
    negatives(device,queue,pattern,output);gl_oracle::Oracle oracle(*pattern.bounce);
    for(unsigned at=0;at<caseCount+controlCount;++at)
    {
        const bool isControl=at>=caseCount;const unsigned index=isControl?at-caseCount:at;
        const auto scene=isControl?control(index):authored(index);const bool forceMip0=isControl&&(index==4||index==5);
        const std::string stem=(isControl?"control":"case")+std::to_string(index);
        const auto radOwner=pattern.environment.radiance.artifact().owner(),irOwner=pattern.environment.irradiance.artifact().owner();
        const auto radBaseline=radOwner.use_count(),irBaseline=irOwner.use_count();auto input=source(scene,pattern.environment,pattern.published.witness,device);
        state(output,stem,scene,input,forceMip0);const auto reference=oracle.render(input.materialSource,pattern.bounce->radiance,pattern.direct->irradiance,forceMip0);
        const auto draws=input.materialSource.alphaPost[0].events.size()+input.materialSource.alphaPost[1].events.size();
        check(reference.productionBindingCaptures==(forceMip0?0:draws)&&reference.productionBindingRejectedControls==(forceMip0?draws:0),
            "real production observer checks every actual original GL source binding and rejects only intentional sampler-loss bindings");
        output.originalBindingCaptures+=reference.productionBindingCaptures;output.originalBindingSamplerRejections+=reference.productionBindingRejectedControls;
        const auto actual=produce(device,queue,std::move(input),radOwner,radBaseline,irOwner,irBaseline,output);
        output.pair(stem+"-premask",actual.premask,reference.premask,0,!forceMip0);
        output.pair(stem+"-source",actual.image,reference.image,1,!forceMip0);output.geometry(stem,actual.geometry,reference.geometry);
        if(!isControl)
        {
            output.nativePre[index]=actual.premask;output.glPre[index]=reference.premask;
            for(unsigned depth=0;depth<2;++depth){const auto draw=billboard(actual.lease,depth!=0);
                output.pair(stem+(depth?"-depth":"-planar"),terminal(device,queue,draw),oracle.terminal(reference,draw,depth!=0),2);}
            if(index==31){output.legacyGlossMax=reference.legacyGlossMax;output.legacyGlossClampedComponents=reference.legacyGlossClampedComponents;
                for(unsigned post=0;post<2;++post)output.bytes("case31-original-provider-post"+std::to_string(post)+"-gl.f32",geometryBytes(reference.legacyGlossObservations[post]));
                check(output.legacyGlossMax==10&&output.legacyGlossClampedComponents>0,"unchanged original class3 provider actually exceeds LDR and exercises mandatory gloss clamp10");}
        }
        else
        {
            output.nativeChanged[index]=changed(actual.premask,output.nativePre[controlBases[index]]);
            output.glChanged[index]=changed(reference.premask,output.glPre[controlBases[index]]);
            std::cout<<"modern control="<<index<<" name="<<controlNames[index]<<" nativeChanged="<<output.nativeChanged[index]
                <<" originalGLChanged="<<output.glChanged[index]<<" nativeMaxRGBDelta="<<std::setprecision(9)
                <<maximumRgbDifference(actual.premask,output.nativePre[controlBases[index]])<<" originalGLMaxRGBDelta="
                <<maximumRgbDifference(reference.premask,output.glPre[controlBases[index]])<<std::endl;
            if(!(output.glChanged[index]>0&&(forceMip0?output.nativeChanged[index]==0:output.nativeChanged[index]>0)))
                ++output.ineffectualControls;
            if(forceMip0)check(imageBytes(actual.premask)==imageBytes(output.nativePre[controlBases[index]]),"GL-only mip-loss control preserves every native baseline component/depth bit");
        }
    }
    // Calibrate the whole fixed matrix in one run. Matched-input parity and
    // geometry still fail immediately; any weak sensitivity control prevents
    // the report from existing after all16 named diagnostics are retained.
    check(output.ineffectualControls==0,"every one of the16 original source loss controls must be decisive; see all named diagnostics");
    std::vector<std::string> originalFiles,wrapperFiles;
    for(const auto& item:oracle.originalSources()){const auto name="original-shaders/"+item.first;output.bytes(name,{item.second.begin(),item.second.end()});originalFiles.push_back(name);}
    for(const auto& item:oracle.observationWrappers()){const auto name="observation-wrappers/"+item.first+".glsl";output.bytes(name,{item.second.begin(),item.second.end()});wrapperFiles.push_back(name);}
    const auto notices=validateDebug(debugQueue,debugStart);
    check(output.prePairs==48&&output.sourcePairs==48&&output.geometryPairs==48&&output.terminalPairs==64&&output.cubePairs==42&&output.sourceRawPairs==12&&
        output.pendingOwners==48&&output.retiredWitnesses==48&&output.policyRejections==14&&output.originalBindingCaptures==106&&output.originalBindingSamplerRejections==4,"closed32case16control automatic campaign completed");
    std::ofstream report(output.folder/"report.json");report<<std::setprecision(9)
        <<"{\"schema\":\"firedodo-native-impostor-modern-material-alpha-v1\",\"status\":\"pass\",\"width\":16,\"height\":16,\"cases\":32,\"controls\":16,\"preMaskPairs\":48,\"sourcePairs\":48,\"geometryPairs\":48,\"terminalPairs\":64,\"cubePairs\":42,\"sourceRawPairs\":12,\"matchedInputImagePairs\":156,\"deliberateOriginalSamplerLossImagePairs\":4,\"sourceClass\":3,\"reflectionLevel\":0,\"RADmips\":6,\"IRsize\":16,\"sourceFormats\":[\"RGBA8\",\"RGBA8\",\"RGBA16_UNORM\",\"RGBA16F\"],\"sourceDepth\":\"D24\",\"terminalFormats\":[\"RGBA16F\",\"RGBA8\",\"RGBA16_UNORM\",\"RGBA16F\"],\"terminalDepth\":\"D32\",\"geometryFormat\":\"RGBA32F\",\"bounds\":[0.0041,0.0041,0.00006,0.002],\"sourceDepthBound\":1.19209297e-7,\"terminalDepthBound\":0.00002,\"cubeBoundFormatUnits\":1,\"sourceDependencyModel\":\"independent-original-assets-and-per-API-fresh-IR\",\"sourceCrossApiBitExactClaimed\":false,\"hardwareGPUExecuted\":true,\"actualNativeAtlas\":true,\"actualNativePlanarAndDepthConsumers\":true,\"originalStockClass3MaterialAndPbrAlpha\":true,\"originalGLFilteredCubes\":true,\"nativeProbeUploads\":0,\"GLImagesUploadedToNative\":0,\"allOriginalPixelsCompared\":true,\"boundsChanged\":false,\"croppedPixels\":0,\"excludedPixels\":0,\"liveViewerExecuted\":false,\"arbitrarySceneParityClaimed\":false,\"productionPerformanceMeasured\":false,\"pendingOwnershipChecks\":"<<output.pendingOwners
        <<",\"retiredWitnessChecks\":"<<output.retiredWitnesses<<",\"policyRejections\":"<<output.policyRejections<<",\"legacyGlossMax\":"<<output.legacyGlossMax<<",\"legacyGlossClampedComponents\":"<<output.legacyGlossClampedComponents
        <<",\"originalBindingCaptures\":"<<output.originalBindingCaptures<<",\"originalBindingSamplerRejections\":"<<output.originalBindingSamplerRejections
        <<",\"inheritedScopedSamplerNotices\":"<<notices<<",\"unclassifiedWarnings\":0,\"errors\":0,\"discardedMessages\":0,\"controlNames\":[";
    for(unsigned at=0;at<controlCount;++at){if(at)report<<',';report<<std::quoted(controlNames[at]);}report<<"],\"controlBases\":";jsonArray(report,controlBases);
    report<<",\"nativeChangedPixels\":";jsonArray(report,output.nativeChanged);report<<",\"originalGLChangedPixels\":";jsonArray(report,output.glChanged);
    report<<",\"originalShaderFiles\":[";for(std::size_t at=0;at<originalFiles.size();++at){if(at)report<<',';report<<std::quoted(originalFiles[at]);}
    report<<"],\"observationWrapperFiles\":[";for(std::size_t at=0;at<wrapperFiles.size();++at){if(at)report<<',';report<<std::quoted(wrapperFiles[at]);}
    report<<"],\"artifacts\":"<<output.files.size()+1<<"}\n";check(report.good(),"publish complete source report only after every original pixel and debug check passes");completed=true;
    std::cout<<"PASS modern native material alpha cases=32 controls=16 originalGL=class3 sourcePairs=48 terminals=64"<<std::endl;
}
}

namespace probe_binding_test
{
inline void modernMaterialAlphaBindings(ID3D12Device* device,ID3D12CommandQueue* queue)
{modern_material_alpha_test::run(device,queue);}
}
