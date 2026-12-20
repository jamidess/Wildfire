// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_legacy_alpha_scene.h"
#include "../firedodo_native_pbr_alpha_scene.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_fullbright_shiny_scene.h"
#include "../firedodo_native_water_lighting.h"
#include "../firedodo_native_water_pipeline.h"

#include <cstdlib>
#include <iostream>
#include <limits>

namespace world_class2_source_test
{
using namespace firedodo_native;
using Microsoft::WRL::ComPtr;
static unsigned checks=0;
static void need(bool value,const char* label)
{ ++checks; if(!value) { std::cerr<<"FAIL "<<label<<std::endl; std::exit(1); } }

static SkyTextureSnapshot lookup(Id resource,bool legacy=false)
{
    SkyTextureSnapshot value; value.resource=resource; value.revision=3; value.lastMip=0;
    value.format=legacy?SkyTextureFormat::LinearRGBA32F:SkyTextureFormat::LinearRGBA8;
    value.filter=legacy?SkyTextureFilter::Point:SkyTextureFilter::Linear;
    value.u=value.v=SkyTextureWrap::Clamp;
    SkyTextureMip mip; mip.width=mip.height=2;
    if(legacy) {
        const float scalar=.4f; mip.bytes.resize(2u*2u*16u);
        for(std::size_t at=0;at<mip.bytes.size();at+=sizeof(float))
            std::memcpy(mip.bytes.data()+at,&scalar,sizeof(scalar));
    } else mip.bytes.assign(16u,127);
    value.mips.push_back(std::move(mip)); return value;
}
static WaterProbeSnapshot cube(Id frame=801,std::uint32_t width=64,
    std::uint32_t count=1,unsigned levels=1)
{
    WaterProbeSnapshot value; std::vector<WaterProbeMip> mips;
    for(unsigned level=0;level<levels;++level) {
        WaterProbeMip mip; mip.width=mip.height=width;
        mip.rgba.resize(std::size_t(width)*width*6u*4u);
        for(std::size_t at=0;at<mip.rgba.size();++at)
            mip.rgba[at]=float((at*17u+level*31u)%256u)/255.f;
        mips.push_back(std::move(mip)); width=width>1?width/2:1;
    }
    need(value.capture(frame,3,92001,count,std::move(mips))==WaterProbeCheck::Ready,
        "authored original cube carrier admits finite canonical faces");
    return value;
}
static TerrainPbrLightingSnapshot lighting()
{
    TerrainPbrLightingSnapshot value; value.frame=801; value.brdf=lookup(92002);
    value.legacyLightFunc=lookup(92003,true); value.radiance=cube();
    value.probesEnabled=false; value.class2CpuSky=true; value.reflectionProbeAmbiance=.3f;
    return value;
}
static ComPtr<ID3DBlob> compile(const std::string& source,bool pixel,bool model51=false)
{
    ComPtr<ID3DBlob> code,error;
    const auto hr=D3DCompile(source.data(),source.size(),"world-class2-source-cpu",nullptr,nullptr,
        pixel?"ps":"vs",pixel?(model51?"ps_5_1":"ps_5_0"):(model51?"vs_5_1":"vs_5_0"),
        D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if(FAILED(hr) && error)
        std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),std::streamsize(error->GetBufferSize()));
    need(SUCCEEDED(hr) && code,"complete selected native world shader compiles without a GPU context");
    return code;
}
static void run()
{
    auto value=lighting();
    need(value.validFor(801) && value.hasClass2CpuSky() && value.hasEnvironment(),
        "explicit class2 owns raw original sky and lookup inputs");
    need(!value.probesEnabled && !value.irradiance.ready(),"class2 never advertises class3 probes or fake irradiance");
    need(pbrLightingProviderMode(value)==3 && pbrLightingProviderMode(value,true)==3,
        "class2 cannot alias historical spatial mode two");
    auto none=value; none.class2CpuSky=false;
    need(none.validFor(801) && !none.hasEnvironment() && pbrLightingProviderMode(none)==0,
        "historical explicit None preserves its ambient-only meaning");
    auto probes=value; probes.class2CpuSky=false; probes.probesEnabled=true; probes.irradiance=cube();
    need(probes.validFor(801) && pbrLightingProviderMode(probes)==1 && pbrLightingProviderMode(probes,true)==2,
        "default and spatial class3 shader identities are unchanged");
    for(bool enabled:{false,true}) {
        value.specularOcclusion=enabled;
        need(value.validFor(801) && value.specularOcclusion==enabled,
            "actual main specular occlusion remains available after the class2 provider");
    }
    for(float ambiance:{0.f,.3f,1.f,4.f,10.f}) {
        value.reflectionProbeAmbiance=ambiance;
        need(value.validFor(801),"actual stock ambiance range permits unclamped HDR extrapolation through ten");
    }
    value=lighting();
    for(unsigned mutation=0;mutation<17;++mutation) {
        auto bad=value;
        switch(mutation) {
        case 0: bad.frame=802; break;
        case 1: bad.probesEnabled=true; break;
        case 2: bad.radiance.clear(); break;
        case 3: bad.radiance=cube(802); break;
        case 4: bad.radiance=cube(801,32); break;
        case 5: bad.radiance=cube(801,64,2); break;
        case 6: bad.radiance=cube(801,64,1,2); break;
        case 7: const_cast<WaterProbeMip&>(bad.radiance.mips()[0]).rgba[0]=.5f; break;
        case 8: const_cast<WaterProbeMip&>(bad.radiance.mips()[0]).rgba[0]=1.01f; break;
        case 9: bad.irradiance=cube(); break;
        case 10: bad.maxProbeLod=1; break;
        case 11: bad.radianceScale=.9f; break;
        case 12: bad.irradianceScale=0; break;
        case 13: bad.reflectionProbeAmbiance=-.001f; break;
        case 14: bad.reflectionProbeAmbiance=10.001f; break;
        case 15: bad.reflectionProbeAmbiance=std::numeric_limits<float>::quiet_NaN(); break;
        default: bad.environmentTransform[3]=std::numeric_limits<float>::infinity(); break;
        }
        need(!bad.validFor(801),"foreign, filtered, contradictory or incomplete class2 input fails closed");
    }
    WaterReflectionPolicy water; water.resolution=64; water.configuredCapacity=1;
    water.class2CpuSky=true; water.radianceAvailable=true; water.ambiance=10;
    need(water.valid(),"water class2 needs only its original raw radiance cube");
    WaterLightingSnapshot original,repeat,ordinary; TerrainLightingParameters sky;
    need(original.capture(801,3,sky,water)==WaterLightingCheck::Ready &&
        repeat.capture(801,3,sky,water)==WaterLightingCheck::Ready &&
        original.contentHash()==repeat.contentHash(),"water class2 policy content identity is stable");
    auto oldWater=water; oldWater.class2CpuSky=false;
    need(ordinary.capture(801,3,sky,oldWater)==WaterLightingCheck::Ready &&
        original.contentHash()!=ordinary.contentHash(),"new water provider identity cannot collide with the unchanged old policy");
    for(unsigned mutation=0;mutation<6;++mutation) {
        auto bad=water;
        switch(mutation) {
        case 0: bad.enabled=true; break;
        case 1: bad.radianceAvailable=false; break;
        case 2: bad.irradianceAvailable=true; break;
        case 3: bad.maxProbeLod=1; break;
        case 4: bad.ambiance=10.001f; break;
        default: bad.ambiance=std::numeric_limits<float>::infinity(); break;
        }
        need(!bad.valid(),"water rejects a mixed class3/class2 provider or invalid ambiance");
    }
    const std::array<std::pair<std::string,bool>,6> shaders{{
        {terrainLightingDiagnosticShader(),false},
        {nativeLegacyAlphaClass2Shader(),true}, {nativePbrAlphaClass2Shader(),true},
        {nativeAlphaBlendClass2Shader(),false}, {nativeFullbrightShinyClass2Shader(),false},
        {waterClass2CpuSkyPixelSource(),false}}};
    for(const auto& shader:shaders) {
        need(!shader.first.empty(),"selected class2 shader is a complete independent specialization");
        compile(shader.first,false,shader.second); compile(shader.first,true,shader.second);
    }
    const auto oldWaterVs=compile(nativeWaterShader(),false);
    const auto class2WaterVs=compile(waterClass2CpuSkyPixelSource(),false);
    need(oldWaterVs->GetBufferSize()==class2WaterVs->GetBufferSize() &&
        std::memcmp(oldWaterVs->GetBufferPointer(),class2WaterVs->GetBufferPointer(),oldWaterVs->GetBufferSize())==0,
        "class2 water changes only its pixel provider and preserves baseline VS bytecode");
    std::cout<<"PASS world class2 source CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}
}
int main() { world_class2_source_test::run(); return 0; }
