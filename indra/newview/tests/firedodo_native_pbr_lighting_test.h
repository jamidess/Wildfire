// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_terrain_test.h"
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_lighting_projection.h"

namespace firedodo_native_test
{
inline firedodo_native::TerrainPbrLightingSnapshot pbrLightingFixture(firedodo_native::Id frame)
{
    using namespace firedodo_native;
    TerrainPbrLightingSnapshot result; result.frame=frame;
    result.inverseProjection[10]=-2; result.inverseProjection[14]=-.5f;
    result.maxProbeLod=1; result.radianceScale=1.3f; result.irradianceScale=1;
    result.brdf.resource=1511; result.brdf.role=SkyTextureRole::Environment;
    result.brdf.format=SkyTextureFormat::LinearRGBA32F; result.brdf.filter=SkyTextureFilter::Point;
    result.brdf.u=result.brdf.v=SkyTextureWrap::Mirror;
    const PbrVec4 brdf{{.65f,.08f,0,1}};
    std::vector<std::uint8_t> bytes(sizeof(brdf)); std::memcpy(bytes.data(),brdf.data(),sizeof(brdf));
    result.brdf.mips={{1,1,std::move(bytes)}}; result.brdf.revision=skyTextureContentRevision(result.brdf);
    const auto cube=[&](WaterProbeSnapshot& target,Id resource,const std::vector<PbrVec3>& colors)
    {
        std::vector<WaterProbeMip> mips;
        for(unsigned level=0;level<colors.size();++level)
        {
            WaterProbeMip mip; mip.width=mip.height=level?1:2;
            mip.rgba.resize(std::size_t(mip.width)*mip.height*6*4);
            for(std::size_t pixel=0;pixel<mip.rgba.size()/4;++pixel)
            {
                for(unsigned c=0;c<3;++c) mip.rgba[pixel*4+c]=colors[level][c];
                mip.rgba[pixel*4+3]=1;
            }
            mips.push_back(std::move(mip));
        }
        require(target.capture(frame,1,resource,1,std::move(mips))==WaterProbeCheck::Ready,
            "PBR lighting owns uniform six-face HDR probe mips");
    };
    cube(result.radiance,1523,{{{.4f,.25f,.1f}},{{.1f,.5f,.35f}}});
    cube(result.irradiance,1531,{{{.3f,.2f,.1f}}});
    require(result.validFor(frame),"PBR lighting constant LUT/probes match source frame");
    return result;
}

inline float pbrTestDot(const PbrVec3& a,const PbrVec3& b)
    { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
inline float pbrTestClamp(float value,float low=0,float high=1)
    { return std::max(low,std::min(high,value)); }
inline float pbrTestEncode(float linear)
    { return linear<=.0031308f?linear*12.92f:1.055f*std::pow(linear,1.f/2.4f)-.055f; }
inline PbrVec3 pbrTestCubeColor(const firedodo_native::WaterProbeSnapshot& probe,unsigned mip,const PbrVec3& direction)
{
    const auto ax=std::fabs(direction[0]),ay=std::fabs(direction[1]),az=std::fabs(direction[2]);
    const unsigned axis=ax>=ay && ax>=az?0:(ay>=az?1:2);
    const unsigned face=axis*2+(direction[axis]<0?1:0);
    const auto& level=probe.mips()[mip];
    const std::size_t offset=std::size_t(face)*level.width*level.height*4;
    return {{level.rgba[offset],level.rgba[offset+1],level.rgba[offset+2]}};
}
inline void runPbrLightingProjectionContract()
{
    using namespace firedodo_native;
    const float nearPlane=.25f,farPlane=128,sx=1.2f,sy=1.6f,ox=.17f,oy=-.11f;
    const float c=-(farPlane+nearPlane)/(farPlane-nearPlane);
    const float d=-2*farPlane*nearPlane/(farPlane-nearPlane);
    // Explicit OpenGL columns, independent of the production converter.
    const std::array<float,16> gl{{sx,0,0,0, 0,sy,0,0, ox,oy,c,-1, 0,0,d,0}};
    const auto inverse=terrainLightingInverseProjection(gl);
    for(const PbrVec3 point:std::array<PbrVec3,3>{{{{.07f,-.04f,-.4f}},{{.37f,-.42f,-3.2f}},{{-2.3f,1.7f,-37.f}}}})
    {
        const float glZ=c*point[2]+d,w=-point[2];
        const PbrVec4 clip{{sx*point[0]+ox*point[2],sy*point[1]+oy*point[2],(glZ+w)*.5f,w}};
        PbrVec4 reconstructed{},wrong{};
        for(unsigned component=0;component<4;++component) for(unsigned row=0;row<4;++row)
        {
            reconstructed[component]+=clip[row]*inverse[row*4+component];
            wrong[component]+=clip[row]*inverse[component*4+row];
        }
        float wrongError=0;
        for(unsigned component=0;component<3;++component)
        {
            const float expected=point[component];
            require(std::fabs(reconstructed[component]/reconstructed[3]-expected)<.00003f*std::max(1.f,std::fabs(expected)),
                "row-vector native inverse reconstructs off-axis GL perspective at multiple depths");
            wrongError=std::max(wrongError,std::fabs(wrong[component]/wrong[3]-expected));
        }
        require(wrongError>.05f,"off-axis/depth inverse fixture rejects the previous untransposed layout");
    }
    std::cout<<"[PASS] Native lighting inverse projection: explicit off-axis GL columns, row-vector reconstruction at three depths and old transpose negative control"<<std::endl;
}

// Independent scalar GLSL pbrPunctual + pbrIbl + pbrBaseLight oracle. The
// material shader is tested separately; these inputs are its actual typed
// ViewerHDR G-buffer values so 8-bit/half-float quantization is accounted for.
inline PbrVec3 pbrLightingOracle(const std::array<PbrVec4,4>& planes,float depth,
    unsigned x,unsigned y,unsigned width,unsigned height,
    const firedodo_native::TerrainLightingParameters& parameters,
    const firedodo_native::TerrainPbrLightingSnapshot& packet,float shadow=1,float screenAo=1)
{
    const float ex=planes[2][0]*4-2,ey=planes[2][1]*4-2,f=ex*ex+ey*ey;
    const float g=std::sqrt(std::max(0.f,1-f/4)); const PbrVec3 n{{ex*g,ey*g,1-f/2}};
    const PbrVec4 clip{{(x+.5f)*2/width-1,1-(y+.5f)*2/height,depth,1}};
    PbrVec4 eye{};
    for(unsigned c=0;c<4;++c) for(unsigned row=0;row<4;++row)
        eye[c]+=clip[row]*packet.inverseProjection[row*4+c];
    const auto v=pbrNormalize({{-eye[0]/eye[3],-eye[1]/eye[3],-eye[2]/eye[3]}});
    const auto l=parameters.lightDirection;
    const auto h=pbrNormalize({{l[0]+v[0],l[1]+v[1],l[2]+v[2]}});
    const float nl=pbrTestClamp(pbrTestDot(n,l),.001f,1),nv=pbrTestClamp(std::fabs(pbrTestDot(n,v)),.001f,1);
    const float nh=pbrTestClamp(pbrTestDot(n,h)),vh=pbrTestClamp(pbrTestDot(v,h));
    const float rough=pbrTestClamp(planes[1][1]),metal=pbrTestClamp(planes[1][2]),ao=pbrTestClamp(planes[1][0]);
    PbrVec3 diffuseColor{},specularColor{};
    for(unsigned c=0;c<3;++c)
    {
        diffuseColor[c]=planes[0][c]*.96f*(1-metal);
        specularColor[c]=.04f*(1-metal)+planes[0][c]*metal;
    }
    const float reflectance90=pbrTestClamp(*std::max_element(specularColor.begin(),specularColor.end())*25);
    const float alpha=std::pow(std::max(rough,8.f/255.f),2.f),alphaSquare=alpha*alpha;
    const float visibility=(2*nl/(nl+std::sqrt(alphaSquare+(1-alphaSquare)*nl*nl)))*
        (2*nv/(nv+std::sqrt(alphaSquare+(1-alphaSquare)*nv*nv)));
    constexpr float pi=3.141592653589793f;
    const float denominator=(nh*alphaSquare-nh)*nh+1;
    const float distribution=alphaSquare/(pi*denominator*denominator);
    PbrVec3 punctualDiffuse{},punctualSpecular{};
    for(unsigned c=0;c<3;++c)
    {
        const float fresnel=specularColor[c]+(reflectance90-specularColor[c])*std::pow(1-vh,5.f);
        punctualDiffuse[c]=(1-fresnel)*diffuseColor[c]/pi;
        punctualSpecular[c]=fresnel*visibility*distribution/(4*nl*nv);
    }
    const float opposite=pbrTestClamp(std::fabs(pbrTestDot(n,l)));
    const float ambientLighting=1-.25f*opposite*opposite;
    PbrVec3 irradiance{},radiance{},sunlit{};
    for(unsigned c=0;c<3;++c)
    {
        const float attenuation=(parameters.blueDensity[c]+parameters.hazeDensity*.25f)*
            parameters.densityMultiplier*parameters.maxY/std::max(.000001f,parameters.lightNorm[1]);
        sunlit[c]=parameters.sunlight[c]*std::exp(-attenuation);
        const float cloudAmbient=parameters.ambient[c]+(1-parameters.ambient[c])*parameters.cloudShadow*.5f;
        irradiance[c]=std::pow(std::max(0.f,cloudAmbient),.9f)*.57f*ambientLighting;
        if(parameters.classicMode==0) { sunlit[c]=pbrDecode(sunlit[c]); irradiance[c]=pbrDecode(irradiance[c]); }
        sunlit[c]*=parameters.skySunlightScale*(parameters.classicMode==1?1.35f:1.f);
        irradiance[c]*=parameters.skyAmbientScale;
    }
    if(packet.probesEnabled)
    {
        const auto direction=[&](PbrVec3 input)
        {
            input=pbrNormalize(input);
            PbrVec3 centerFromEye{}; float distanceSquare=0,tca=0;
            for(unsigned c=0;c<3;++c)
            {
                centerFromEye[c]=packet.defaultProbeCenterEye[c]-eye[c]/eye[3];
                distanceSquare+=centerFromEye[c]*centerFromEye[c];
                tca+=centerFromEye[c]*input[c];
            }
            const float t=tca+std::sqrt(packet.defaultProbeRadius*packet.defaultProbeRadius-distanceSquare+tca*tca);
            for(unsigned c=0;c<3;++c) input[c]=eye[c]/eye[3]+input[c]*t-packet.defaultProbeCenterEye[c];
            PbrVec3 result{};
            for(unsigned row=0;row<3;++row) for(unsigned c=0;c<3;++c)
                result[row]+=packet.environmentTransform[row*3+c]*input[c];
            return result;
        };
        const float nvSigned=pbrTestDot(n,v);
        const auto reflection=direction({{-v[0]+2*nvSigned*n[0],-v[1]+2*nvSigned*n[1],-v[2]+2*nvSigned*n[2]}});
        const float lod=pbrTestClamp(rough*packet.maxProbeLod,0,static_cast<float>(packet.radiance.mips().size()-1));
        const auto low=static_cast<unsigned>(std::floor(lod));
        const auto high=std::min(low+1,static_cast<unsigned>(packet.radiance.mips().size()-1));
        const float fraction=lod-low;
        const auto lowColor=pbrTestCubeColor(packet.radiance,low,reflection);
        const auto highColor=pbrTestCubeColor(packet.radiance,high,reflection);
        const auto diffuseProbe=pbrTestCubeColor(packet.irradiance,0,direction(n));
        for(unsigned c=0;c<3;++c)
        {
            radiance[c]=(lowColor[c]*(1-fraction)+highColor[c]*fraction)*packet.radianceScale;
            if(parameters.classicMode==0)
            {
                const float probe=diffuseProbe[c]*packet.irradianceScale;
                irradiance[c]=irradiance[c]*(1-std::min(packet.irradianceScale,1.f))+probe*std::min(packet.irradianceScale,1.f);
            }
        }
    }
    PbrVec3 capped{};
    for(unsigned c=0;c<3;++c) capped[c]=std::min(irradiance[c]*parameters.ssaoIrradianceScale,parameters.ssaoIrradianceMax);
    const float diagonal=(parameters.ssaoEffectValue+2*parameters.ssaoEffectSaturation)/3;
    const float offDiagonal=(parameters.ssaoEffectValue-parameters.ssaoEffectSaturation)/3;
    for(unsigned c=0;c<3;++c)
        irradiance[c]=(diagonal*capped[c]+offDiagonal*(capped[(c+1)%3]+capped[(c+2)%3]))*(1-screenAo)+irradiance[c]*screenAo;
    if(shadow<.05f && screenAo<.85f)
    {
        const float luminance=.2126f*irradiance[0]+.7152f*irradiance[1]+.0722f*irradiance[2];
        const float weight=pbrTestClamp((1-shadow*20)*(1-screenAo)*.70f,0,.80f);
        for(float& value:irradiance) value=value*(1-weight)+luminance*.75f*weight;
    }
    if(packet.specularOcclusion)
    {
        const float safeAo=pbrTestClamp(std::min(ao,screenAo));
        const float specularAo=pbrTestClamp(std::pow(nv+safeAo,2.f)-1+safeAo);
        const float weight=pbrTestClamp((1-rough)*.75f,0,.85f);
        for(float& value:radiance) value*=specularAo*(1-weight)+weight;
    }
    PbrVec4 brdf{}; std::memcpy(brdf.data(),packet.brdf.mips[0].bytes.data(),sizeof(brdf));
    PbrVec3 color{};
    for(unsigned c=0;c<3;++c)
    {
        color[c]=irradiance[c]*diffuseColor[c]*ao;
        if(parameters.classicMode==1)
        {
            const float finalAmbient=pbrDecode(irradiance[c]*.9f)*diffuseColor[c];
            const float sun=pbrDecode(pbrTestEncode(std::min(std::pow(nl,1.2f),shadow))*sunlit[c]*.7f)*pi;
            const float finalSun=pbrTestClamp(sun*(punctualDiffuse[c]+punctualSpecular[c])*shadow,0,10);
            color[c]=pbrDecode(pbrTestEncode(finalAmbient)+pbrTestEncode(finalSun)*1.1f);
        }
        else color[c]+=pbrTestClamp(nl*(punctualDiffuse[c]+punctualSpecular[c]),0,10)*sunlit[c]*3*shadow;
        color[c]+=radiance[c]*(specularColor[c]*brdf[0]+brdf[1])*ao+planes[3][c];
        color[c]=std::max(0.f,color[c])*parameters.preExposure;
    }
    return color;
}

inline PbrVec3 pbrLocalLightingOracle(const std::array<PbrVec4,4>& planes,PbrVec3 eye,
    const firedodo_native::TerrainLightingParameters& parameters,
    const firedodo_native::TerrainPointLightSnapshot* points,
    const firedodo_native::TerrainSpotLightSnapshot* spots,float projectorShadow)
{
    const float x=planes[2][0]*4-2,y=planes[2][1]*4-2,f=x*x+y*y,g=std::sqrt(std::max(0.f,1-f/4));
    const PbrVec3 n{{x*g,y*g,1-f/2}},v=pbrNormalize({{-eye[0],-eye[1],-eye[2]}});
    const float metal=pbrTestClamp(planes[1][2]),rough=std::max(pbrTestClamp(planes[1][1]),8.f/255.f);
    const auto punctual=[&](PbrVec3 l)
    {
        const auto h=pbrNormalize({{l[0]+v[0],l[1]+v[1],l[2]+v[2]}});
        const float nl=pbrTestClamp(pbrTestDot(n,l),.001f,1),nv=pbrTestClamp(std::fabs(pbrTestDot(n,v)),.001f,1);
        const float nh=pbrTestClamp(pbrTestDot(n,h)),vh=pbrTestClamp(pbrTestDot(v,h));
        PbrVec3 dc{},sc{};
        for(unsigned c=0;c<3;++c) { dc[c]=planes[0][c]*.96f*(1-metal); sc[c]=.04f*(1-metal)+planes[0][c]*metal; }
        const float r90=pbrTestClamp(*std::max_element(sc.begin(),sc.end())*25);
        const float a=rough*rough,a2=a*a;
        const float visibility=(2*nl/(nl+std::sqrt(a2+(1-a2)*nl*nl)))*
            (2*nv/(nv+std::sqrt(a2+(1-a2)*nv*nv)));
        const float denominator=(nh*a2-nh)*nh+1;
        const float distribution=a2/(3.141592653589793f*denominator*denominator);
        PbrVec3 result{};
        for(unsigned c=0;c<3;++c)
        {
            const float fresnel=sc[c]+(r90-sc[c])*std::pow(1-vh,5.f);
            const float diffuse=(1-fresnel)*dc[c]/3.141592653589793f;
            const float specular=fresnel*visibility*distribution/(4*nl*nv);
            result[c]=pbrTestClamp(nl*(diffuse+specular),0,10);
        }
        return result;
    };
    const auto attenuation=[](float distance,float radius,float falloff)
    {
        const float d=pbrTestClamp(distance/radius);
        float window=pbrTestClamp(1-d*d*d*d); window*=window;
        const float base=1-pbrTestClamp((d+falloff)/(1+falloff));
        return base*base*window*2;
    };
    PbrVec3 color{};
    if(points) for(const auto& point:points->lights)
    {
        PbrVec3 lv{}; float length=0;
        for(unsigned c=0;c<3;++c) { lv[c]=point.positionEye[c]-eye[c]; length+=lv[c]*lv[c]; }
        length=std::sqrt(length); if(length<=0 || length>point.radius) continue;
        const auto lobes=punctual(pbrNormalize(lv));
        for(unsigned c=0;c<3;++c) color[c]+=point.colorLinear[c]*attenuation(length,point.radius,point.falloff)*3*lobes[c];
    }
    if(spots) for(const auto& spot:spots->lights)
    {
        PbrVec3 centerVector{},originVector{}; float distance=0;
        for(unsigned c=0;c<3;++c)
        {
            centerVector[c]=spot.positionEye[c]-eye[c]; originVector[c]=spot.projectorOriginEye[c]-eye[c];
            distance+=centerVector[c]*centerVector[c];
        }
        distance=std::sqrt(distance); PbrVec4 projected{}; const PbrVec4 p{{eye[0],eye[1],eye[2],1}};
        for(unsigned c=0;c<4;++c) for(unsigned row=0;row<4;++row) projected[c]+=p[row]*spot.projection[row*4+c];
        if(distance<=0 || distance>=spot.radius || projected[2]<0 || projected[3]==0) continue;
        for(unsigned c=0;c<3;++c) projected[c]/=projected[3];
        if(projected[0]<=0 || projected[0]>=1 || projected[1]<=0 || projected[1]>=1) continue;
        const auto l=pbrNormalize(originVector),lobes=punctual(l);
        const float nl=pbrTestClamp(pbrTestDot(n,l),.001f,1),initialNl=pbrTestClamp(pbrTestDot(n,l),.000001f,1);
        const float lDistance=-pbrTestDot(centerVector,spot.projectorNormalEye);
        const float lod=pbrTestClamp((lDistance-spot.projectorParameters[0])/spot.projectorParameters[1])*spot.projectorParameters[2];
        const auto sample=[&](float level)
        {
            const auto& texture=spots->projector;
            level=pbrTestClamp(level,0,static_cast<float>(texture.mips.size()-1));
            const unsigned low=static_cast<unsigned>(std::floor(level)),high=std::min(low+1,static_cast<unsigned>(texture.mips.size()-1));
            PbrVec4 value{};
            for(unsigned c=0;c<4;++c) value[c]=(texture.mips[low].bytes[c]*(1-(level-low))+texture.mips[high].bytes[c]*(level-low))/255.f;
            return value;
        };
        const auto direct=sample(lod),ambient=sample(spot.projectorParameters[2]);
        const float edge=.25f*std::min(lod/(spot.projectorParameters[2]*.5f),1.f);
        const float edgeFade=pbrTestClamp(std::min(.5f-std::fabs(projected[0]-.5f),.5f-std::fabs(projected[1]-.5f))/edge);
        const float px=projected[0]-.5f,py=projected[1]-.5f;
        const float radial=pbrTestClamp((.25f-px*px-py*py)/.25f);
        const float atten=attenuation(distance,spot.radius,spot.falloff);
        const float ambientAmount=std::min(((initialNl*.5f+.5f)+1+(nl*nl*.5f+.5f))*spot.ambiance*atten,1.f);
        const float shadow=spot.projectorParameters[3]<0?1:pbrTestClamp(projectorShadow+spot.projectorParameters[3]);
        for(unsigned c=0;c<3;++c)
        {
            const float directColor=pbrDecode(direct[c])*direct[3]*edgeFade*edgeFade;
            const float ambientColor=pbrDecode(ambient[c])*ambient[3]*radial*radial*ambientAmount;
            color[c]+=spot.colorLinear[c]*(directColor*atten*shadow+ambientColor)*3.25f*lobes[c];
        }
    }
    for(float& c:color) c*=parameters.preExposure*(parameters.classicMode==1?.9f:1.f);
    return color;
}

inline void runPbrTerrainLighting(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=16,height=16;
    const auto run=[&](float metallic,float roughness,bool emissive,bool probes,bool legacy,
        bool specularOcclusion=false,bool classic=false,bool oriented=false,bool parallax=false,unsigned local=0)
    {
        auto fixture=pbrTerrainFixture(emissive?0:-1,true);
        fixture.texture(TerrainTextureRole::PaintMap).mips[0].bytes={{0,0,0,255}};
        fixture.texture(TerrainTextureRole::MetalRough0).mips[0].bytes={{128,255,255,255}};
        auto& slot=fixture.material.slots[0]; slot.metallic=metallic; slot.roughness=roughness;
        slot.emissive={{2,1.5f,.5f}};
        auto snapshot=legacy?terrainPoolFixture(false,.4f,1,.25f,false,1409):fixture.capture();
        TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; config.emissive=emissive;
        TerrainRenderer producer; require(SUCCEEDED(producer.create(device,queue,config,snapshot)),"PBR lighting terrain producer");
        TerrainFrameView view; view.width=width; view.height=height; view.matrices={terrainPoolMatrices()};
        require(SUCCEEDED(producer.record(snapshot,view)),"PBR lighting native geometry record");
        TerrainOutputSnapshot output; require(SUCCEEDED(producer.snapshot(output)),"PBR lighting owned G-buffer generation");
        std::array<CloudReadback,4> gbuffer;
        for(unsigned plane=0;plane<config.targets();++plane)
            require(SUCCEEDED(gbuffer[plane].create(device,producer.output(plane),width,height)) &&
                SUCCEEDED(gbuffer[plane].record(producer.readbackCommands(),producer.output(plane))),"PBR lighting typed material readback");
        snapshot.clear();
        require(SUCCEEDED(producer.submit()) && SUCCEEDED(producer.wait(30000)),"PBR material GPU generation retires before scene adoption");
        Frame frame; frame.number=1409; frame.reset=Reset::FirstFrame; frame.preExposure=1;
        TerrainSceneFrameOwner owner; TerrainSceneInput input;
        require(owner.adopt(std::move(output),frame,{width,height},input,Terrain),"PBR optional emissive scene adoption");
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"PBR lighting private commands");
        TerrainDeferredSceneFrame scene; require(SUCCEEDED(scene.record(device,commands.list(),input)) &&
            (scene.emissive()!=nullptr)==emissive && scene.depth()==scene.resource(3),"PBR scene preserves optional emissive and depth ABI");
        auto packet=pbrLightingFixture(frame.number); packet.probesEnabled=probes; packet.specularOcclusion=specularOcclusion;
        if(parallax) packet.defaultProbeCenterEye={{3000,0,0}};
        if(oriented)
        {
            packet.environmentTransform={{0,0,1, 0,1,0, -1,0,0}};
            const auto distinguishFaces=[&](WaterProbeSnapshot& probe,bool diffuse)
            {
                auto mips=probe.mips();
                for(unsigned mip=0;mip<mips.size();++mip)
                {
                    auto& level=mips[mip];
                    // Keep tested directions inside a face's bilinear
                    // footprint; 1x1 cubes seamlessly mix neighboring face
                    // colors even for ordinary interior sample directions.
                    level.width=level.height=32u>>mip;
                    level.rgba.assign(std::size_t(level.width)*level.height*6*4,1);
                    for(unsigned face=0;face<6;++face)
                    for(std::size_t pixel=0;pixel<std::size_t(level.width)*level.height;++pixel)
                        for(unsigned c=0;c<3;++c)
                        {
                            const std::size_t offset=(std::size_t(face)*level.width*level.height+pixel)*4+c;
                            level.rgba[offset]=diffuse?.1f+.04f*face+.03f*c:
                                .15f+.07f*face+.06f*c+.11f*mip;
                        }
                }
                require(probe.capture(frame.number,1,probe.resource(),1,std::move(mips))==WaterProbeCheck::Ready,
                    "PBR lighting owns distinct per-face HDR colors for orientation oracle");
            };
            distinguishFaces(packet.radiance,false); distinguishFaces(packet.irradiance,true);
        }
        TerrainLightingParameters parameters; parameters.sunlight={{.4f,.5f,.65f}};
        parameters.ambient={{.2f,.15f,.1f}}; parameters.skySunlightScale=.9f;
        parameters.preExposure=1.25f; parameters.classicMode=classic?1.f:0.f;
        TerrainSunShadowSnapshot shadow; shadow.extent={width,height}; shadow.texels.assign(width*height,.7f);
        TerrainAmbientOcclusionSnapshot ao; ao.extent={width,height}; ao.texels.assign(width*height,specularOcclusion?.65f:1.f);
        TerrainPointLightSnapshot points; TerrainSpotLightSnapshot spots; TerrainSpotShadowSnapshot spotShadow;
        if(local==1)
        {
            points.inverseProjection=packet.inverseProjection; TerrainPointLight point;
            point.positionEye={{.4f,-.2f,.7f}}; point.radius=5; point.falloff=.1f;
            point.colorLinear={{.3f,.2f,.15f}}; points.lights={point};
        }
        if(local==2)
        {
            spots.inverseProjection=packet.inverseProjection; spots.shadowChannel=2; TerrainSpotLight spot;
            spot.positionEye={{.6f,.35f,1.4f}}; spot.projectorOriginEye={{-.35f,.15f,.65f}};
            spot.radius=6; spot.falloff=.15f; spot.colorLinear={{.7f,.5f,.3f}}; spot.ambiance=.55f;
            spot.projectorParameters={{.3f,4,2,.12f}}; spot.projection={};
            spot.projection[0]=spot.projection[5]=.025f; spot.projection[12]=.1f;
            spot.projection[13]=.5f; spot.projection[14]=.5f; spot.projection[15]=1;
            spots.lights={spot}; spots.projector.resource=1543; spots.projector.role=SkyTextureRole::Environment;
            spots.projector.format=SkyTextureFormat::LinearRGBA8; spots.projector.filter=SkyTextureFilter::Trilinear;
            spots.projector.u=spots.projector.v=SkyTextureWrap::Clamp;
            const std::array<std::array<std::uint8_t,4>,3> rgba{{{{128,64,32,200}},{{192,96,64,160}},{{64,160,224,192}}}};
            for(unsigned mip=0;mip<3;++mip)
            {
                SkyTextureMip value; value.width=value.height=4u>>mip;
                for(unsigned pixel=0;pixel<value.width*value.height;++pixel)
                    value.bytes.insert(value.bytes.end(),rgba[mip].begin(),rgba[mip].end());
                spots.projector.mips.push_back(std::move(value));
            }
            spots.projector.revision=skyTextureContentRevision(spots.projector);
            spotShadow.extent={width,height}; spotShadow.texels.assign(width*height,.6f);
        }
        auto stale=packet; ++stale.frame;
        TerrainLightingDiagnosticFrame staleLighting;
        require(staleLighting.record(device,commands.list(),scene,parameters,nullptr,&shadow,&ao,nullptr,nullptr,nullptr,&stale)==E_INVALIDARG &&
            staleLighting.color()==nullptr,"PBR lighting rejects stale LUT/probe packet transactionally");
        auto missing=packet; missing.brdf.mips.clear(); TerrainLightingDiagnosticFrame missingLighting;
        require(missingLighting.record(device,commands.list(),scene,parameters,nullptr,&shadow,&ao,nullptr,nullptr,nullptr,&missing)==E_INVALIDARG,
            "PBR lighting rejects missing owned BRDF LUT");
        auto invalidRadius=packet; invalidRadius.defaultProbeRadius=2; TerrainLightingDiagnosticFrame invalidRadiusLighting;
        require(invalidRadiusLighting.record(device,commands.list(),scene,parameters,nullptr,&shadow,&ao,nullptr,nullptr,nullptr,&invalidRadius)==E_INVALIDARG,
            "PBR default probe preserves the viewer's fixed 4096 sphere radius");
        TerrainPointLightSnapshot inconsistentPoint; TerrainPointLight point;
        point.positionEye={{0,0,1}}; point.radius=4; point.colorLinear={{1,1,1}}; inconsistentPoint.lights={point};
        TerrainLightingDiagnosticFrame inconsistentLighting;
        require(inconsistentLighting.record(device,commands.list(),scene,parameters,nullptr,&shadow,&ao,&inconsistentPoint,nullptr,nullptr,&packet)==E_INVALIDARG,
            "PBR and local lighting reject inconsistent inverse projection packets");
        TerrainLightingDiagnosticFrame lighting; std::string diagnostics;
        const HRESULT recorded=lighting.record(device,commands.list(),scene,parameters,&diagnostics,&shadow,&ao,
            local==1?&points:nullptr,local==2?&spots:nullptr,local==2?&spotShadow:nullptr,&packet);
        if(FAILED(recorded)) std::cerr<<"PBR lighting compile: "<<diagnostics<<std::endl;
        require(SUCCEEDED(recorded) && lighting.coverage()==Terrain,"PBR GGX and default-probe IBL native lighting record");
        CloudReadback color; require(SUCCEEDED(color.create(device,lighting.color(),width,height)) &&
            SUCCEEDED(color.record(commands.list(),lighting.color())),"PBR HDR lighting readback");
        const auto expectedPacket=packet;
        const auto expectedPoints=points; const auto expectedSpots=spots;
        Com<ID3D12Fence> gate;
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))) &&
            SUCCEEDED(queue->Wait(gate.Get(),1)) && SUCCEEDED(commands.submit()),"PBR lighting queue held before consuming owned probe uploads");
        packet={}; fixture.textures.clear(); shadow.texels.clear(); ao.texels.clear();
        points={}; spots={}; spotShadow.texels.clear();
        require(SUCCEEDED(gate->Signal(1)) && SUCCEEDED(commands.wait(30000)),"PBR LUT/probe/shadow uploads outlive destroyed caller packets");
        bool parallaxDiscriminating=false;
        for(const auto pixel:std::array<std::array<unsigned,2>,3>{{{{4,5}},{{8,8}},{{11,10}}}})
        {
            std::array<PbrVec4,4> planes{};
            for(unsigned plane=0;plane<config.targets();++plane)
                require(SUCCEEDED(gbuffer[plane].copyRgbaPixel(pixel[0],pixel[1],planes[plane])),"PBR quantized material oracle input");
            PbrVec4 actual{}; require(SUCCEEDED(color.copyRgbaPixel(pixel[0],pixel[1],actual)),"PBR lit pixel readback");
            PbrVec3 expected{};
            if(legacy)
            {
                const auto oracle=shadeTerrainLightingDiagnostic(planes[0],planes[2],.4f,parameters,.7f,specularOcclusion?.65f:1.f);
                std::copy_n(oracle.begin(),3,expected.begin());
            }
            else expected=pbrLightingOracle(planes,.4f,pixel[0],pixel[1],width,height,parameters,expectedPacket,.7f,specularOcclusion?.65f:1.f);
            if(local)
            {
                const PbrVec3 eye{{(pixel[0]+.5f)*2/width-1,1-(pixel[1]+.5f)*2/height,-1.3f}};
                const auto contribution=pbrLocalLightingOracle(planes,eye,parameters,
                    local==1?&expectedPoints:nullptr,local==2?&expectedSpots:nullptr,.6f);
                for(unsigned c=0;c<3;++c) expected[c]+=contribution[c];
                require(*std::max_element(contribution.begin(),contribution.end())>.0005f,
                    "PBR local-light fixture has a discriminating point/projector contribution");
            }
            if(oriented && !parallax)
            {
                auto unrotated=expectedPacket; unrotated.environmentTransform={{1,0,0,0,1,0,0,0,1}};
                const auto wrong=pbrLightingOracle(planes,.4f,pixel[0],pixel[1],width,height,parameters,unrotated,.7f,1);
                float difference=0; for(unsigned c=0;c<3;++c) difference=std::max(difference,std::fabs(expected[c]-wrong[c]));
                require(difference>.005f,"distinct cube faces make captured environment rotation discriminating");
            }
            if(parallax)
            {
                auto originCentered=expectedPacket; originCentered.defaultProbeCenterEye={{0,0,0}};
                const auto wrong=pbrLightingOracle(planes,.4f,pixel[0],pixel[1],width,height,parameters,originCentered,.7f,1);
                for(unsigned c=0;c<3;++c) if(std::fabs(expected[c]-wrong[c])>.005f) parallaxDiscriminating=true;
            }
            for(unsigned c=0;c<3;++c)
            {
                const float tolerance=.0005f*std::max(1.f,std::fabs(expected[c]));
                if(std::fabs(actual[c]-expected[c])>=tolerance)
                    std::cerr<<"PBR light metal="<<metallic<<" rough="<<roughness<<" emissive="<<emissive
                        <<" pixel="<<pixel[0]<<","<<pixel[1]
                        <<" probes="<<probes<<" legacy="<<legacy<<" classic="<<classic<<" c="<<c
                        <<" actual="<<actual[c]<<" expected="<<expected[c]<<std::endl;
                require(std::isfinite(actual[c]) && std::fabs(actual[c]-expected[c])<tolerance,
                    "native PBR lighting matches independent GGX/IBL or unchanged legacy oracle");
            }
            require(actual[3]==1,"native PBR and legacy lighting emits opaque HDR alpha");
            if(!legacy)
            {
                require(std::fabs(planes[1][1]-roughness)<1.f/255 && std::fabs(planes[1][2]-metallic)<1.f/255 &&
                    std::fabs(planes[2][3]-.67f)<2.f/65535,"PBR lighting uses captured ORM and material flag");
                const PbrVec3 albedo{{pbrDecode(128.f/255.f)*.8f,pbrDecode(64.f/255.f)*.6f,.2f}};
                for(unsigned c=0;c<3;++c) require(std::fabs(planes[0][c]-albedo[c])<1.f/255,
                    "PBR material albedo enters lighting already linear");
                if(emissive) require(planes[3][0]>.1f && planes[3][1]>.3f,"PBR owned half-float emissive reaches lighting");
                else require(planes[3]==PbrVec4{{0,0,0,0}},"three-target PBR has explicit zero-emissive oracle");
            }
        }
        if(parallax) require(parallaxDiscriminating,"default sphere center changes sampled cube face at captured eye position");
    };
    run(0,.2f,true,true,false);
    run(1,.2f,true,true,false);
    run(0,.8f,true,true,false);
    run(1,.8f,true,true,false);
    run(0,.6f,false,true,false);
    run(0,.6f,false,false,false);
    run(1,.6f,true,true,false,true);
    run(0,.5f,true,true,false,false,true);
    run(1,.4f,true,true,false,false,false,true);
    run(1,.4f,true,true,false,false,false,true,true);
    run(.4f,.45f,true,true,false,false,false,false,false,1);
    run(.4f,.45f,true,true,false,false,false,false,false,2);
    run(0,.5f,false,true,true);
    std::cout<<"[PASS] Native PBR lighting: real linear G-buffer/ORM/emissive, independent GGX/IBL metallic/roughness oracle, BRDF/probe ownership, optional emissive, rotated cube faces, specular occlusion, classic/legacy branches and stale rejection"<<std::endl;
}
}
