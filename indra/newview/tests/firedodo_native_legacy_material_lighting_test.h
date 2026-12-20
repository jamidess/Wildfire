// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_terrain_lighting.h"

namespace firedodo_native_test
{
inline float legacyDecode(float x) { return x<=.04045f?x/12.92f:std::pow((x+.055f)/1.055f,2.4f); }
inline float legacyEncode(float x) { return x<=.0031308f?12.92f*x:1.055f*std::pow(x,1.f/2.4f)-.055f; }
inline float legacyClamp(float x,float minimum=0,float maximum=1) { return std::max(minimum,std::min(maximum,x)); }
inline float legacyDot(const LegacyV3& a,const LegacyV3& b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
struct LegacyLightingFixture
{
    LegacyV3 radiance{{30,.2f,.3f}},irradiance{{.13f,.19f,.23f}};
    float lutScale=1,radianceScale=1,irradianceScale=1,shadow=1,ao=1;
    bool probes=true,specularOcclusion=false;
    bool pointLight=false;
    TerrainPointLight point{{{.25f,-.15f,.4f}},4,{{1.3f,.9f,1.8f}},.3f};
};
inline TerrainPbrLightingSnapshot legacyLightingSnapshot(Id frame,const LegacyLightingFixture& source)
{
    TerrainPbrLightingSnapshot result; result.frame=frame;
    // Row-vector inverse D3D projection reconstructs an eye-space surface in
    // front of the camera, with a varying view angle across the native quad.
    result.inverseProjection[10]=-2; result.inverseProjection[14]=-.5f;
    result.probesEnabled=source.probes; result.specularOcclusion=source.specularOcclusion;
    result.radianceScale=source.radianceScale; result.irradianceScale=source.irradianceScale;
    result.brdf.resource=3601; result.brdf.revision=1; result.brdf.filter=SkyTextureFilter::Point;
    result.brdf.mips={{1,1,{255,0,0,255}}};
    auto& lut=result.legacyLightFunc; lut.resource=3603; lut.revision=1;
    lut.role=SkyTextureRole::Environment; lut.format=SkyTextureFormat::LinearRGBA32F;
    lut.u=lut.v=SkyTextureWrap::Clamp; lut.filter=SkyTextureFilter::Point; lut.lastMip=0;
    SkyTextureMip mip; mip.width=mip.height=2; mip.bytes.resize(64);
    const std::array<float,4> reds{{.11f,.37f,.53f,.79f}};
    for(unsigned pixel=0;pixel<4;++pixel)
    {
        const LegacyV4 value{{reds[pixel]*source.lutScale,0,0,1}};
        std::memcpy(mip.bytes.data()+pixel*16,value.data(),16);
    }
    lut.mips.push_back(std::move(mip));
    for(unsigned role=0;role<2;++role)
    {
        auto& cube=role==0?result.radiance:result.irradiance;
        const auto& value=role==0?source.radiance:source.irradiance;
        WaterProbeMip probe; probe.width=probe.height=2; probe.rgba.resize(2*2*6*4);
        for(unsigned pixel=0;pixel<24;++pixel)
        {
            for(unsigned c=0;c<3;++c) probe.rgba[pixel*4+c]=value[c];
            probe.rgba[pixel*4+3]=1;
        }
        require(cube.capture(frame,1,3611+role,1,{std::move(probe)})==WaterProbeCheck::Ready,"legacy lighting owned constant six-face probe");
    }
    require(result.validFor(frame) && result.hasLegacyLightFunc(),"legacy lighting explicit LUT/default-probe ownership contract");
    return result;
}
// A scalar reference specialized to constant cube faces and a 2x2 LUT. The
// material/lighting source equations remain observable through independent
// controls for LUT, gloss, probe, emissive, shadow and SSAO contributions.
inline LegacyV3 legacyLitOracle(const LegacyFixture& fixture,const TerrainLightingParameters& params,
    const LegacyLightingFixture& light,unsigned x,unsigned y)
{
    auto material=legacyOracle(fixture,legacyVertexOracle(fixture,legacyMatrices(),false),{{(x+.5f)/16,1-(y+.5f)/16}});
    // Typed scene adoption uses the viewer's UNORM G-buffer ABI.
    for(unsigned plane=0;plane<2;++plane) for(float& value:material.planes[plane])
        value=static_cast<float>(std::round(static_cast<double>(legacyClamp(value))*255)/255);
    const auto& diffuse=material.planes[0]; const auto& spec=material.planes[1]; const float env=material.planes[2][2];
    const LegacyV3 n{{0,0,1}},eye{{(x+.5f)/8-1,1-(y+.5f)/8,-1.3f}};
    const auto v=legacyUnit({{-eye[0],-eye[1],-eye[2]}});
    auto h=legacyUnit({{params.lightDirection[0]+v[0],params.lightDirection[1]+v[1],params.lightDirection[2]+v[2]}});
    const float nh=legacyClamp(legacyDot(n,h),.000001f),nl=legacyClamp(legacyDot(n,params.lightDirection),.000001f);
    const float nv=legacyClamp(legacyDot(n,v),.000001f),vh=legacyClamp(legacyDot(v,h),.000001f);
    const float fres=std::pow(1-vh,5.f)*.4f+.5f;
    const float gt=std::max(0.f,std::min(2*nh*nv/vh,2*nh*nl/vh));
    // These fixtures are magnified in the LUT, so stock MAG_LINEAR bilinear
    // interpolation is required even though storage metadata says Point.
    const float tx=legacyClamp(nh*2-.5f),ty=legacyClamp(spec[3]*2-.5f);
    const float lut=((.11f*(1-tx)+.37f*tx)*(1-ty)+(.53f*(1-tx)+.79f*tx)*ty)*light.lutScale;
    const float specTerm=std::min(nl*6,1.f)*fres*lut*gt/(nh*nl);
    const float shadow=std::max(light.shadow,legacyClamp(diffuse[3]));
    LegacyV3 ambient{},sun{};
    float fallbackLuma=0;
    const float opposite=std::min(std::fabs(legacyDot(n,params.lightDirection)),1.f);
    const float ambientLighting=1-.25f*opposite*opposite;
    for(unsigned c=0;c<3;++c)
    {
        const float ambientRaw=std::pow(params.ambient[c],.9f)*.57f*ambientLighting;
        ambient[c]=(params.classicMode>0?ambientRaw:legacyDecode(ambientRaw))*params.skyAmbientScale;
        sun[c]=(params.classicMode>0?params.sunlight[c]*1.35f:legacyDecode(params.sunlight[c]))*params.skySunlightScale;
    }
    fallbackLuma=legacyDot(ambient,{{.2126f,.7152f,.0722f}});
    const float specOcclusion=light.specularOcclusion?
        .75f*legacyClamp(std::pow(legacyClamp(nv,.001f)+light.ao,2.f)-1+light.ao)+.25f:1;
    LegacyV3 irradiance{},capped{};
    for(unsigned c=0;c<3;++c)
    {
        irradiance[c]=params.classicMode>0?ambient[c]:fallbackLuma;
        if(light.probes && params.classicMode==0)
        {
            const float scale=light.irradianceScale,blend=std::min(scale,1.f);
            irradiance[c]=irradiance[c]*(1-blend)+light.irradiance[c]*scale*blend;
        }
        capped[c]=std::min(irradiance[c]*params.ssaoIrradianceScale,params.ssaoIrradianceMax);
    }
    const float diagonal=(params.ssaoEffectValue+2*params.ssaoEffectSaturation)/3;
    const float offDiagonal=(params.ssaoEffectValue-params.ssaoEffectSaturation)/3;
    LegacyV3 output{};
    for(unsigned c=0;c<3;++c)
    {
        const float adjustedIrradiance=(diagonal*capped[c]+offDiagonal*(capped[(c+1)%3]+capped[(c+2)%3]))*(1-light.ao)+
            irradiance[c]*light.ao;
        const float incident=params.classicMode>0?
            legacyDecode(adjustedIrradiance*.9f+legacyEncode(std::min(std::pow(nl,1.2f),shadow))*sun[c]*.7f):
            adjustedIrradiance+std::min(nl,shadow)*sun[c];
        float color=legacyDecode(diffuse[c])*incident;
        if(spec[3]>0)
        {
            color+=shadow*specTerm*(params.classicMode>0?legacyDecode(sun[c]):sun[c])*legacyDecode(spec[c]);
            const float reflection=light.probes?legacyClamp(light.radiance[c]*light.radianceScale,0,10)*specOcclusion:0;
            const float reflectionFresnel=std::pow(legacyClamp(1-nv,.3f),2.f)*spec[3];
            color+=reflection*.25f*legacyDecode(spec[c])*reflectionFresnel*(1-color);
        }
        color=color*(1-diffuse[3])+legacyDecode(diffuse[c])*diffuse[3];
        if(env>0)
        {
            const float reflection=light.probes?light.radiance[c]*light.radianceScale*specOcclusion:0;
            const float envFresnel=std::min((1-nv)*(1-nv)+env,1.f);
            color=color*(1-env)+reflection*.5f*(env*envFresnel)*env;
        }
        output[c]=std::max(0.f,color)*(params.classicMode>0?1.1f:1)*params.preExposure;
        if(light.pointLight)
        {
            LegacyV3 lv{}; for(unsigned axis=0;axis<3;++axis) lv[axis]=light.point.positionEye[axis]-eye[axis];
            const float distance=std::sqrt(legacyDot(lv,lv)); const auto l=legacyUnit(lv);
            const float d=legacyClamp(distance/light.point.radius);
            const float window=legacyClamp(1-std::pow(d,4.f));
            const float base=1-legacyClamp((d+light.point.falloff)/(1+light.point.falloff));
            const float attenuation=2*base*base*window*window;
            const auto half=legacyUnit({{l[0]+v[0],l[1]+v[1],l[2]+v[2]}});
            const float localNh=legacyClamp(legacyDot(n,half),.000001f),localNl=legacyClamp(legacyDot(n,l),.000001f);
            const float localVh=legacyClamp(legacyDot(v,half),.000001f);
            const float localTx=legacyClamp(localNh*2-.5f);
            const float localLut=((.11f*(1-localTx)+.37f*localTx)*(1-ty)+
                (.53f*(1-localTx)+.79f*localTx)*ty)*light.lutScale;
            const float localFresnel=.4f*std::pow(1-localVh,5.f)+.5f;
            const float localGeometric=std::max(0.f,std::min(2*localNh*nv/localVh,2*localNh*localNl/localVh));
            const float localSpec=spec[3]>0?std::min(localNl*6,1.f)*localFresnel*localLut*localGeometric/(localNh*localNl):0;
            const float scale=params.classicMode>0?.9f:1;
            output[c]+=light.point.colorLinear[c]*attenuation*(localNl*legacyDecode(diffuse[c])+localSpec*legacyDecode(spec[c]))*
                scale*params.preExposure;
        }
    }
    return output;
}
inline void runLegacyMaterialLighting(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    LegacyLightingFixture light; auto fixture=legacyFixture();
    for(auto& vertex:fixture.vertices) { vertex.normal={{0,0,1}}; vertex.tangent={{1,0,0,1}}; }
    fixture.material.hasNormalMap=false; fixture.material.hasSpecularMap=false;
    fixture.material.envIntensity=.21f; fixture.material.emissiveBrightness=.23f;
    TerrainLightingParameters params; params.sunlight={{.3f,.4f,.5f}}; params.ambient={{.24f,.17f,.31f}};
    params.preExposure=1.25f;
    const auto run=[&](const LegacyFixture& draw,const LegacyLightingFixture& source,const char* label)
    {
        auto packet=draw.capture(); LegacyMaterialRenderer producer;
        require(SUCCEEDED(producer.create(device,queue,legacyConfig(CloudTargetLayout::ViewerHDR),packet)) && SUCCEEDED(producer.record(packet,legacyView())),
            "legacy lit native producer record");
        TerrainOutputSnapshot output; require(SUCCEEDED(producer.snapshot(output)) && SUCCEEDED(producer.submit()) &&
            SUCCEEDED(producer.wait(30000)),"legacy lit producer owns and retires G-buffer");
        Frame frame; frame.number=3101; frame.reset=Reset::FirstFrame;
        TerrainSceneFrameOwner owner; TerrainSceneInput input;
        require(owner.adopt(std::move(output),frame,{16,16},input,Opaque),"legacy typed scene owns exact depth/material outputs");
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"legacy lit consumer commands");
        TerrainDeferredSceneFrame scene; require(SUCCEEDED(scene.record(device,commands.list(),input)),"legacy lit typed deferred scene");
        auto snapshot=legacyLightingSnapshot(frame.number,source);
        TerrainSunShadowSnapshot shadow; shadow.extent={16,16}; shadow.texels.assign(256,source.shadow);
        TerrainAmbientOcclusionSnapshot ao; ao.extent={16,16}; ao.texels.assign(256,source.ao);
        TerrainPointLightSnapshot points; points.inverseProjection=snapshot.inverseProjection;
        if(source.pointLight) points.lights={source.point};
        TerrainLightingDiagnosticFrame lighting; std::string diagnostic;
        HRESULT hr=lighting.record(device,commands.list(),scene,params,&diagnostic,&shadow,&ao,
            source.pointLight?&points:nullptr,nullptr,nullptr,&snapshot,true);
        if(FAILED(hr)) std::cerr<<"legacy lighting: "<<diagnostic<<" hr="<<std::hex<<hr<<std::dec<<std::endl;
        require(SUCCEEDED(hr),"legacy lit branch accepts owned actual LUT and default probes");
        CloudReadback readback;
        require(SUCCEEDED(readback.create(device,lighting.color(),16,16)) && SUCCEEDED(readback.record(commands.list(),lighting.color())),
            "legacy lit HDR readback");
        packet.clear(); snapshot={}; points={};
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"legacy lit GPU owns inputs after caller packets destroyed");
        for(unsigned x:{6u,9u})
        {
            LegacyV4 actual{}; require(SUCCEEDED(readback.copyRgbaPixel(x,8,actual)),"legacy lit result pixel");
            const auto expected=legacyLitOracle(draw,params,source,x,8);
            for(unsigned c=0;c<3;++c)
            {
                const float tolerance=.002f+.001f*std::fabs(expected[c]);
                if(std::fabs(actual[c]-expected[c])>=tolerance) std::cerr<<label<<" x="<<x<<" c="<<c<<" actual="<<actual[c]<<" expected="<<expected[c]<<std::endl;
                require(std::isfinite(actual[c]) && std::fabs(actual[c]-expected[c])<tolerance,"legacy lit HDR independent scalar oracle");
            }
            require(actual[3]==1,"legacy lit coverage alpha retained");
        }
    };
    run(fixture,light,"legacy diffuse/specular/IBL/env/emissive combination");
    auto noSpec=fixture; noSpec.material.specularColor[3]=0; run(noSpec,light,"zero gloss removes direct and glossy specular");
    auto noEnv=fixture; noEnv.material.envIntensity=0; run(noEnv,light,"zero env removes separate legacy reflection blend");
    auto noLut=light; noLut.lutScale=0; run(fixture,noLut,"zero LUT removes direct specular while IBL remains");
    auto noProbe=light; noProbe.probes=false; run(fixture,noProbe,"no probe uses desaturated decoded ambient fallback");
    auto fullbright=fixture; fullbright.material.emissiveBrightness=1; fullbright.material.envIntensity=0;
    run(fullbright,noProbe,"fullbright ignores irradiance and direct specular");
    auto shadowed=light; shadowed.shadow=.37f; shadowed.ao=.45f; run(fixture,shadowed,"independent captured sun shadow and SSAO");
    auto occluded=light; occluded.specularOcclusion=true; occluded.ao=0; run(fixture,occluded,"default probe specular occlusion");
    auto partial=light; partial.irradianceScale=.4f; run(fixture,partial,"partial default probe mixes ambient and scaled irradiance");
    auto strong=fixture; strong.material.specularColor={{1,1,1,.68f}};
    strong.material.envIntensity=strong.material.emissiveBrightness=0;
    run(strong,noProbe,"LUT MAG_LINEAR control with strong independent direct specular");
    const float gloss=std::round(.68f*255)/255,interpolation=legacyClamp(gloss*2-.5f);
    const float linearValue=.37f*(1-interpolation)+.79f*interpolation;
    auto incorrectNearest=noProbe; incorrectNearest.lutScale=.79f/linearValue;
    const auto correct=legacyLitOracle(strong,params,noProbe,9,8),incorrect=legacyLitOracle(strong,params,incorrectNearest,9,8);
    require(std::fabs(correct[2]-incorrect[2])>.008f,"legacy LUT nearest-vs-linear negative control exceeds HDR comparison tolerance");
    auto points=noProbe; points.pointLight=true;
    run(strong,points,"legacy point-light diffuse and independently computed LUT specular");
    auto pointNoSpec=strong; pointNoSpec.material.specularColor[3]=0;
    run(pointNoSpec,points,"zero point-light gloss removes local specular independently of local diffuse");
    params.classicMode=1;
    run(fixture,light,"legacy classic-mode irradiance/sun conversions and 1.1 final scale");
    run(strong,points,"legacy classic-mode point diffuse/specular .9 scale");
    params.sunlight={{0,0,0}}; params.ambient={{0,.5f,1}};
    params.ssaoEffectValue=0; params.ssaoEffectSaturation=4;
    auto extremeAo=noProbe; extremeAo.ao=0;
    run(strong,extremeAo,"classic colored SSAO matrix negative channels remain finite after inactive gamma branch");
    params.classicMode=0;
    std::cout<<"[PASS] Legacy material lighting: independent HDR oracle, MAG_LINEAR 2x2 LUT with decisive nearest negative control, direct/point specular, clamped gloss IBL, env, decoded gray ambient, fullbright/emissive, sun shadow/full SSAO matrix/specular occlusion, classic conversions/local .9 scale, negative SSAO finite channels and destroyed caller inputs"<<std::endl;
}
}
