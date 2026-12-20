// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Offline compiler evidence only: no device, window, viewer or GPU submission.
// Match the existing pipeline's source name, macros, entry/profile and flags.
#define NOMINMAX
#include <windows.h>
#include <d3d11shader.h>
#include <iostream>
#include <array>
#include "../firedodo_native_water_pipeline.h"
#include "firedodo_water_precision_source_control.h"
#include "firedodo_water_output_shape_control.h"
#include "firedodo_water_gradient_source_control.h"
#include "firedodo_water_color_shape_control.h"
#include "firedodo_water_refraction_base_source_control.h"
#include "firedodo_water_light_product_source_control.h"
#pragma comment(lib,"d3dcompiler.lib")

struct ObserverDisassemblyMode {
    const char* name;
    firedodo_native::WaterObserverIsolation isolation;
    bool original;
    bool cachedFull;
};

int main(int argc,char** argv) {
    using namespace firedodo_native;
    if(argc==2 && std::strcmp(argv[1],"light-product-source-test")==0) {
        const std::string source=nativeWaterShader();
        const std::array<const char*,4> policies{{"color-direct-product-grouped",
            "color-reflection-product-grouped","color-direct-contribution-zero","color-reflection-contribution-zero"}};
        const std::string direct="punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
            "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
            "                        productionSunlit*productionAtten;";
        const std::string groupedDirect="punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
            "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
            "                        (productionSunlit*productionAtten);";
        const std::array<std::string,4> markers{{direct,
            "float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;",
            "output.diffuse.rgb+=punctual;","float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;"}};
        const std::array<std::string,4> replacements{{groupedDirect,
            "float3 reflectedLight=(radiance*probeScale)*(fresnel*radianceFactor);",
            "punctual=0; output.diffuse.rgb+=punctual;","float3 reflectedLight=float3(0,0,0);"}};
        for(unsigned policy=0;policy<policies.size();++policy) {
            const auto position=source.find(markers[policy]);
            if(position==std::string::npos) return 1;
            std::string expected=source,result="sentinel",missing=source;
            expected.replace(position,markers[policy].size(),replacements[policy]);
            missing.erase(position,markers[policy].size());
            if(!waterOfflineLightProductSource(source.c_str(),policies[policy],result) ||
                result!=expected || source!=nativeWaterShader()) return 1;
            for(const auto& invalid:{missing,source+markers[policy],source+replacements[policy],expected}) {
                result="sentinel";
                if(waterOfflineLightProductSource(invalid.c_str(),policies[policy],result) || !result.empty()) return 1;
            }
            if(waterOfflineLightProductSource(nullptr,policies[policy],result) || !result.empty()) return 1;
        }
        std::string result="sentinel";
        if(waterOfflineLightProductSource(source.c_str(),nullptr,result) || !result.empty() ||
            waterOfflineLightProductSource(source.c_str(),"invalid-policy",result) || !result.empty()) return 1;
        std::cout<<"OfflineWaterLightProductSourceTest policies=4 exactOneAssignment=1 defaultImmutable=1 atomicGuards=1 deviceCreated=0 gpuSubmitted=0\n";
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"refraction-base-source-test")==0) {
        const std::string source=nativeWaterShader();
        const std::string marker="output.diffuse=float4(refracted*(1-fresnel),1);";
        const std::array<const char*,3> policies{{"color-refraction-base-mad",
            "color-refraction-base-precise","color-refraction-base-zero"}};
        const std::array<const char*,3> replacements{{
            "output.diffuse=float4(mad(-refracted,fresnel,refracted),1);",
            "precise float3 refractionBase=refracted*(1-fresnel); output.diffuse=float4(refractionBase,1);",
            "output.diffuse=float4(0,0,0,1);"}};
        const auto position=source.find(marker);
        if(position==std::string::npos) return 1;
        for(unsigned policy=0;policy<policies.size();++policy) {
            std::string expected=source,result="sentinel",missing=source;
            expected.replace(position,marker.size(),replacements[policy]);
            missing.erase(position,marker.size());
            if(!waterOfflineRefractionBaseSource(source.c_str(),policies[policy],result) ||
                result!=expected || source!=nativeWaterShader()) return 1;
            for(const auto& invalid:{missing,source+marker,source+replacements[policy],
                source+"float refractionBase;",expected}) {
                result="sentinel";
                if(waterOfflineRefractionBaseSource(invalid.c_str(),policies[policy],result) || !result.empty()) return 1;
            }
            if(waterOfflineRefractionBaseSource(nullptr,policies[policy],result) || !result.empty()) return 1;
        }
        std::string result="sentinel";
        if(waterOfflineRefractionBaseSource(source.c_str(),nullptr,result) || !result.empty() ||
            waterOfflineRefractionBaseSource(source.c_str(),"invalid-policy",result) || !result.empty()) return 1;
        std::cout<<"OfflineWaterRefractionBaseSourceTest policies=3 exactFirstAssignment=1 defaultImmutable=1 atomicGuards=1 symbolCollisionRejected=1 deviceCreated=0 gpuSubmitted=0\n";
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"color-shape-source-test")==0) {
        const std::string source=nativeWaterShader();
        const std::array<const char*,4> policies{{"color-direct-add-reverse","color-reflection-add-reverse","color-shoreline-mad","color-shoreline-zero-weight"}};
        const std::array<const char*,4> markers{{"output.diffuse.rgb+=punctual;","output.diffuse.rgb+=reflectedLight;",
            "output.diffuse.rgb=saturate(lerp(refracted,output.diffuse.rgb,min(1,fade*60)));",
            "output.diffuse.rgb=saturate(lerp(refracted,output.diffuse.rgb,min(1,fade*60)));"}};
        const std::array<const char*,4> replacements{{"output.diffuse.rgb=punctual+output.diffuse.rgb;",
            "output.diffuse.rgb=reflectedLight+output.diffuse.rgb;",
            "output.diffuse.rgb=saturate(mad(output.diffuse.rgb-refracted,min(1,fade*60),refracted));",
            "output.diffuse.rgb=saturate(refracted);"}};
        for(unsigned policy=0;policy<4;++policy) {
            std::string expected=source,result="sentinel",missing=source;
            const auto position=source.find(markers[policy]);
            if(position==std::string::npos) return 1;
            expected.replace(position,std::strlen(markers[policy]),replacements[policy]);
            missing.erase(position,std::strlen(markers[policy]));
            if(!waterOfflineColorShape(source.c_str(),policies[policy],result) || result!=expected || source!=nativeWaterShader()) return 1;
            for(const auto& invalid:{missing,source+markers[policy],source+replacements[policy],expected}) {
                result="sentinel";
                if(waterOfflineColorShape(invalid.c_str(),policies[policy],result) || !result.empty()) return 1;
            }
            if(waterOfflineColorShape(nullptr,policies[policy],result) || !result.empty()) return 1;
        }
        std::string result="sentinel";
        if(waterOfflineColorShape(source.c_str(),nullptr,result) || !result.empty() ||
            waterOfflineColorShape(source.c_str(),"invalid-policy",result) || !result.empty()) return 1;
        std::cout<<"OfflineWaterColorShapeSourceTest policies=4 exactOneExpression=1 defaultImmutable=1 missingDuplicateNullReplacementReapplicationRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0\n";
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"normal-sample-source-test")==0) {
        const std::string source=nativeWaterShader();
        const std::array<const char*,6> declarations{{
            "float3 a0=normalMap0.Sample(normalSampler0,input.bigWave).xyz*2-1;",
            "float3 a1=normalMap0.Sample(normalSampler0,input.littleWave.xy).xyz*2-1;",
            "float3 a2=normalMap0.Sample(normalSampler0,input.littleWave.zw).xyz*2-1;",
            "float3 b0=normalMap1.Sample(normalSampler1,input.bigWave).xyz*2-1;",
            "float3 b1=normalMap1.Sample(normalSampler1,input.littleWave.xy).xyz*2-1;",
            "float3 b2=normalMap1.Sample(normalSampler1,input.littleWave.zw).xyz*2-1;"}};
        std::string expected=source,result;
        for(const auto* declaration:declarations) {
            const auto position=expected.find(declaration);
            if(position==std::string::npos) return 1;
            expected.insert(position,"precise ");
            std::string missing=source,qualified=source;
            missing.erase(missing.find(declaration),std::strlen(declaration));
            qualified.insert(qualified.find(declaration),"precise ");
            for(const auto& invalid:{missing,source+declaration,qualified}) {
                result="sentinel";
                if(waterOfflineNormalSamplePrecision(invalid.c_str(),result) || !result.empty()) return 1;
            }
        }
        if(!waterOfflineNormalSamplePrecision(source.c_str(),result) || result!=expected ||
            source!=nativeWaterShader()) return 1;
        result="sentinel";
        if(waterOfflineNormalSamplePrecision(expected.c_str(),result) || !result.empty() ||
            waterOfflineNormalSamplePrecision(nullptr,result) || !result.empty()) return 1;
        std::cout<<"OfflineWaterNormalSampleSourceTest exactSixDeclarations=1 defaultImmutable=1 missingDuplicateNullQualifiedReapplicationRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0\n";
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"gradient-source-test")==0) {
        const std::string source=nativeWaterShader();
        // Independent full-call literals, rather than the helper's generated markers.
        const std::array<std::pair<const char*,const char*>,6> samples{{
            {"normalMap0.Sample(normalSampler0,input.bigWave)","normalMap0.SampleGrad(normalSampler0,input.bigWave,ddx(input.bigWave),ddy(input.bigWave))"},
            {"normalMap0.Sample(normalSampler0,input.littleWave.xy)","normalMap0.SampleGrad(normalSampler0,input.littleWave.xy,ddx(input.littleWave.xy),ddy(input.littleWave.xy))"},
            {"normalMap0.Sample(normalSampler0,input.littleWave.zw)","normalMap0.SampleGrad(normalSampler0,input.littleWave.zw,ddx(input.littleWave.zw),ddy(input.littleWave.zw))"},
            {"normalMap1.Sample(normalSampler1,input.bigWave)","normalMap1.SampleGrad(normalSampler1,input.bigWave,ddx(input.bigWave),ddy(input.bigWave))"},
            {"normalMap1.Sample(normalSampler1,input.littleWave.xy)","normalMap1.SampleGrad(normalSampler1,input.littleWave.xy,ddx(input.littleWave.xy),ddy(input.littleWave.xy))"},
            {"normalMap1.Sample(normalSampler1,input.littleWave.zw)","normalMap1.SampleGrad(normalSampler1,input.littleWave.zw,ddx(input.littleWave.zw),ddy(input.littleWave.zw))"}
        }};
        std::string expected=source,result;
        for(const auto& sample:samples) {
            const auto position=expected.find(sample.first);
            if(position==std::string::npos) return 1;
            expected.replace(position,std::strlen(sample.first),sample.second);
            std::string missing=source;
            missing.erase(missing.find(sample.first),std::strlen(sample.first));
            for(const auto& invalid:{missing,source+sample.first}) {
                result="sentinel";
                if(waterOfflineNormalGradients(invalid.c_str(),result) || !result.empty()) return 1;
            }
        }
        if(!waterOfflineNormalGradients(source.c_str(),result) || result!=expected || source!=nativeWaterShader()) return 1;
        result="sentinel";
        if(waterOfflineNormalGradients(expected.c_str(),result) || !result.empty() ||
            waterOfflineNormalGradients(nullptr,result) || !result.empty()) return 1;
        std::cout<<"OfflineWaterGradientSourceTest exactSixCalls=1 defaultImmutable=1 missingDuplicateNullReapplicationRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0\n";
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"output-shape-test")==0) {
        const std::string originalSource=nativeWaterShader();
        const std::string fields="float4 termDirect:SV_Target4; float4 termReflection:SV_Target5;";
        const std::string reversedFields="float4 termReflection:SV_Target5; float4 termDirect:SV_Target4;";
        const std::string directBlock=R"(#if WATER_OBSERVER_EXPORT_MASK & 2
#ifndef WATER_OBSERVER_WAVE1_COMPONENTS
#define WATER_OBSERVER_WAVE1_COMPONENTS 3
#endif
    // Private split/constant controls keep the same MRT/VS interface. Zero
    // components are literal zero, not the original computed direct-light term.
#if WATER_OBSERVER_WAVE1_COMPONENTS == 0
    output.termDirect=float4(0,0,0,0);
#elif WATER_OBSERVER_WAVE1_COMPONENTS == 1
    output.termDirect=float4(input.littleWave.zw,0,0);
#elif WATER_OBSERVER_WAVE1_COMPONENTS == 2
    output.termDirect=float4(0,0,float(primitiveBase+primitiveId+1),float(primitiveDraw+1));
#else
    output.termDirect=float4(input.littleWave.zw,float(primitiveBase+primitiveId+1),float(primitiveDraw+1));
#endif
#endif
)";
        const std::string reflectionBlock=R"(#if WATER_OBSERVER_EXPORT_MASK & 4
    output.termReflection=input.waveLinear0;
#endif
)";
        for(const char* policy:{"observer-field-order","observer-export-order"}) {
            const std::string marker=std::strcmp(policy,"observer-field-order")==0?fields:directBlock+reflectionBlock;
            const std::string replacement=std::strcmp(policy,"observer-field-order")==0?reversedFields:reflectionBlock+directBlock;
            const auto position=originalSource.find(marker);
            if(position==std::string::npos) return 1;
            std::string expected=originalSource,result="sentinel";
            expected.replace(position,marker.size(),replacement);
            if(!waterOfflineOutputShape(originalSource.c_str(),policy,result) || result!=expected ||
                originalSource!=nativeWaterShader()) return 1;
            std::string missing=originalSource; missing.erase(position,marker.size());
            for(const std::string& invalid:{missing,originalSource+marker,expected}) {
                result="sentinel";
                if(waterOfflineOutputShape(invalid.c_str(),policy,result) || !result.empty()) return 1;
            }
            result="sentinel";
            if(waterOfflineOutputShape(nullptr,policy,result) || !result.empty()) return 1;
        }
        // A malformed endpoint or ambiguous endpoint must not publish a partial swap.
        const std::string endpoint="#if WATER_OBSERVER_EXPORT_MASK & 8\n";
        const std::string middle="#if WATER_OBSERVER_EXPORT_MASK & 4\n";
        for(const auto& marker:{endpoint,middle}) {
            std::string missing=originalSource; missing.erase(missing.find(marker),marker.size());
            std::string result="sentinel";
            if(waterOfflineOutputShape(missing.c_str(),"observer-export-order",result) || !result.empty() ||
                waterOfflineOutputShape((originalSource+marker).c_str(),"observer-export-order",result) || !result.empty()) return 1;
        }
        std::string result="sentinel";
        if(waterOfflineOutputShape(originalSource.c_str(),nullptr,result) || !result.empty() ||
            waterOfflineOutputShape(originalSource.c_str(),"invalid-policy",result) || !result.empty()) return 1;
        std::cout<<"OfflineWaterOutputShapeSourceTest exactCopies=1 defaultImmutable=1 missingDuplicateNullReapplicationRejected=1 partialPublication=0 policies=2 deviceCreated=0 gpuSubmitted=0\n";
        return 0;
    }
    if(argc==2 && std::strcmp(argv[1],"source-policy-test")==0) {
        const std::string originalSource=nativeWaterShader();
        std::string result,expected=originalSource;
        for(const char* name:{"a0","a1","a2","b0","b1","b2"}) {
            const std::string marker=std::string("float3 ")+name+"=normalMap";
            expected.insert(expected.find(marker),"precise ");
        }
        if(!waterOfflineNormalSamplePrecision(originalSource.c_str(),result) || result!=expected ||
            originalSource!=nativeWaterShader()) return 1;
        for(const char* name:{"a0","a1","a2","b0","b1","b2"}) {
            const std::string marker=std::string("float3 ")+name+"=normalMap";
            std::string missing=originalSource;
            missing.erase(missing.find(marker),marker.size());
            result="must be cleared";
            if(waterOfflineNormalSamplePrecision(missing.c_str(),result) || !result.empty() ||
                waterOfflineNormalSamplePrecision((originalSource+marker).c_str(),result) || !result.empty()) return 1;
        }
        const std::string waveMarker="float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5;";
        expected=originalSource; expected.insert(expected.find(waveMarker),"precise ");
        if(!waterOfflineWaveSumPrecision(originalSource.c_str(),result) || result!=expected ||
            originalSource!=nativeWaterShader()) return 1;
        std::string missingWave=originalSource; missingWave.erase(missingWave.find(waveMarker),waveMarker.size());
        if(waterOfflineWaveSumPrecision(missingWave.c_str(),result) || !result.empty() ||
            waterOfflineWaveSumPrecision((originalSource+waveMarker).c_str(),result) || !result.empty() ||
            waterOfflineWaveSumPrecision(nullptr,result) || !result.empty() ||
            waterOfflineNormalSamplePrecision(nullptr,result) || !result.empty()) return 1;
        // Independent literal oracles; do not obtain expected markers from the
        // policy implementation under test. Every dependency copy is atomic.
        const std::array<std::pair<const char*,const char*>,8> dependencies{{
            {"precise-wave-normalized","float3 wave=normalize(waveRaw);"},
            {"precise-surface-normal","float3 n=normalize(input.normal+float3(wave.xy*.35,wave.z*.15));"},
            {"precise-fresnel","float fresnel=saturate(factors.x+factors.y+factors.z);"},
            {"precise-view-vector","float3 viewVector=normalize(input.viewPosition);"},
            {"precise-fresnel-fallback-factors","float3 factors=max(float3(0,0,0),float3(dot(viewVector,wave1),"},
            {"precise-fresnel-production-factors","float3 factors=max(0,float3(dot(worldView,wave1),dot(worldView,(wave2+wave3)*.5),"},
            {"precise-fresnel-schlick-cosine","float cosine=saturate(abs(dot(iblNormal,-eyeView)));"},
            {"precise-radiance-factor","float radianceFactor=1;"}
        }};
        for(const auto& dependency:dependencies) {
            const std::string marker=dependency.second;
            expected=originalSource; expected.insert(expected.find(marker),"precise ");
            if(!waterOfflineDependencyPrecision(originalSource.c_str(),dependency.first,result) || result!=expected ||
                originalSource!=nativeWaterShader()) return 1;
            std::string missing=originalSource; missing.erase(missing.find(marker),marker.size());
            result="must be cleared";
            if(waterOfflineDependencyPrecision(missing.c_str(),dependency.first,result) || !result.empty() ||
                waterOfflineDependencyPrecision((originalSource+marker).c_str(),dependency.first,result) || !result.empty() ||
                waterOfflineDependencyPrecision(nullptr,dependency.first,result) || !result.empty()) return 1;
        }
        expected=originalSource;
        expected.insert(expected.find("float radianceFactor=1;"),"precise ");
        result="must be cleared";
        if(waterOfflineDependencyPrecision(expected.c_str(),"precise-radiance-factor",result) || !result.empty()) return 1;
        if(waterOfflineDependencyPrecision(originalSource.c_str(),nullptr,result) || !result.empty() ||
            waterOfflineDependencyPrecision(originalSource.c_str(),"invalid-policy",result) || !result.empty()) return 1;
        const std::string worldViewMarker="float2 df=productionWaterFresnel(normalize(input.worldView),wave1,wave2,wave3,";
        for(const bool precise:{false,true}) {
            const char* policy=precise?"precise-world-view":"world-view-shape";
            const std::string replacement=std::string(precise?"precise ":"")+
                "float3 productionWorldView=normalize(input.worldView);\n                "
                "float2 df=productionWaterFresnel(productionWorldView,wave1,wave2,wave3,";
            expected=originalSource; expected.replace(expected.find(worldViewMarker),worldViewMarker.size(),replacement);
            result="must be replaced";
            if(!waterOfflineDependencyPrecision(originalSource.c_str(),policy,result) || result!=expected ||
                originalSource!=nativeWaterShader()) return 1;
            std::string missing=originalSource; missing.erase(missing.find(worldViewMarker),worldViewMarker.size());
            for(const std::string& invalid:{missing,originalSource+worldViewMarker,originalSource+"productionWorldView",expected}) {
                result="must be cleared";
                if(waterOfflineDependencyPrecision(invalid.c_str(),policy,result) || !result.empty()) return 1;
            }
            result="must be cleared";
            if(waterOfflineDependencyPrecision(nullptr,policy,result) || !result.empty()) return 1;
        }
        std::cout<<"OfflineWaterPrecisionSourceTest exactCopies=1 defaultImmutable=1 missingDuplicateNullRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0\n";
        return 0;
    }
    const std::array<ObserverDisassemblyMode,20> modes{{
        {"original",WaterObserverIsolation::None,true,false},
        {"full",WaterObserverIsolation::PixelFull,false,true},
        {"noexports",WaterObserverIsolation::PixelNoExports,false,false},
        {"bit4",WaterObserverIsolation::PixelLinear0,false,false},
        {"minimal",WaterObserverIsolation::PixelWave1OwnershipLinear0,false,false},
        {"uv",WaterObserverIsolation::PixelWave1UvLinear0,false,false},
        {"ids",WaterObserverIsolation::PixelOwnershipLinear0,false,false},
        {"zero",WaterObserverIsolation::PixelConstantZeroLinear0,false,false},
        {"precision-base",WaterObserverIsolation::PixelPreciseComputed,false,false},
        {"precision-zero",WaterObserverIsolation::PixelPreciseConstantZeroLinear0,false,false},
        {"wave-precision-base",WaterObserverIsolation::PixelPreciseWaveComputed,false,false},
        {"wave-precision-zero",WaterObserverIsolation::PixelPreciseWaveConstantZeroLinear0,false,false},
        {"normalized-wave-precision-base",WaterObserverIsolation::PixelPreciseNormalizedWaveComputed,false,false},
        {"normalized-wave-precision-zero",WaterObserverIsolation::PixelPreciseNormalizedWaveConstantZeroLinear0,false,false},
        {"surface-normal-precision-base",WaterObserverIsolation::PixelPreciseSurfaceNormalComputed,false,false},
        {"surface-normal-precision-zero",WaterObserverIsolation::PixelPreciseSurfaceNormalConstantZeroLinear0,false,false},
        {"view-vector-precision-base",WaterObserverIsolation::PixelPreciseViewVectorComputed,false,false},
        {"view-vector-precision-zero",WaterObserverIsolation::PixelPreciseViewVectorConstantZeroLinear0,false,false},
        {"world-view-precision-base",WaterObserverIsolation::PixelPreciseWorldViewComputed,false,false},
        {"world-view-precision-zero",WaterObserverIsolation::PixelPreciseWorldViewConstantZeroLinear0,false,false}
    }};
    const ObserverDisassemblyMode* selected=nullptr;
    const bool requestedPreciseDiffuse=argc==3 && std::strcmp(argv[2],"precise-diffuse")==0;
    const bool preciseFade=argc==3 && std::strcmp(argv[2],"precise-fade")==0;
    const bool preciseReflection=argc==3 && std::strcmp(argv[2],"precise-reflection")==0;
    const bool preciseNormalSamples=argc==3 && std::strcmp(argv[2],"precise-normal-samples")==0;
    const bool requestedPreciseWaveSum=argc==3 && std::strcmp(argv[2],"precise-wave-sum")==0;
    const char* preciseDependency=argc==3 && waterOfflineDependencyMarker(argv[2])?argv[2]:nullptr;
    const char* shapePolicy=argc==3 && waterOfflineOutputShapePolicy(argv[2])?argv[2]:nullptr;
    const bool normalGradients=argc==3 && std::strcmp(argv[2],"normal-explicit-gradients")==0;
    const char* colorPolicy=argc==3 && (waterOfflineColorShapePolicy(argv[2]) ||
        waterOfflineRefractionBasePolicy(argv[2]) || waterOfflineLightProductPolicy(argv[2]))?argv[2]:nullptr;
    const bool precisionExperiment=requestedPreciseDiffuse || preciseFade || preciseReflection || preciseNormalSamples || requestedPreciseWaveSum || preciseDependency;
    if(argc==2 || precisionExperiment || shapePolicy || normalGradients || colorPolicy) for(const auto& mode:modes) if(std::strcmp(argv[1],mode.name)==0) selected=&mode;
    if(!selected) {
        std::cerr<<"Usage: firedodo-water-observer-disassembly original|full|noexports|bit4|minimal|uv|ids|zero|precision-base|precision-zero|wave-precision-base|wave-precision-zero|normalized-wave-precision-base|normalized-wave-precision-zero|surface-normal-precision-base|surface-normal-precision-zero|view-vector-precision-base|view-vector-precision-zero|world-view-precision-base|world-view-precision-zero [precise-diffuse|precise-fade|precise-reflection|precise-normal-samples|precise-wave-sum|precise-wave-normalized|precise-surface-normal|precise-fresnel|precise-view-vector|precise-fresnel-fallback-factors|precise-fresnel-production-factors|precise-fresnel-schlick-cosine|precise-radiance-factor|world-view-shape|precise-world-view]\n";
        std::cerr<<"Offline output shape policies: observer-field-order|observer-export-order (not combinable with precision policies)\n";
        std::cerr<<"Offline sampling policy: normal-explicit-gradients (not combinable with precision policies)\n";
        std::cerr<<"Offline color policies: color-direct-add-reverse|color-reflection-add-reverse|color-shoreline-mad (not combinable)\n";
        std::cerr<<"Offline first-color policies: color-refraction-base-mad|color-refraction-base-precise|color-refraction-base-zero (not combinable)\n";
        std::cerr<<"Offline light-product policies: color-direct-product-grouped|color-reflection-product-grouped|color-direct-contribution-zero|color-reflection-contribution-zero (not combinable)\n";
        return 2;
    }
    const auto mask=std::to_string(waterObserverExportMask(selected->isolation));
    const auto components=std::to_string(waterObserverWave1Components(selected->isolation));
    const D3D_SHADER_MACRO original[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO full[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
        {"WATER_WAVE_INTERPOLATION","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO factor[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
        {"WATER_WAVE_INTERPOLATION","1"},{"WATER_OBSERVER_EXPORT_MASK",mask.c_str()},
        {"WATER_OBSERVER_WAVE1_COMPONENTS",components.c_str()},{nullptr,nullptr}};
    const auto* macros=selected->original?original:selected->cachedFull?full:factor;
    const char* sourceName=selected->original || selected->cachedFull?"native-water":"native-water-export-group";
    // Modify only this offline copy. Precise propagates through the color's
    // contributing arithmetic; it is not a local one-instruction intervention.
    std::string shaderSource=nativeWaterShader();
    const bool preciseDiffuse=requestedPreciseDiffuse || waterObserverPreciseDiffuse(selected->isolation);
    const bool preciseWaveSum=requestedPreciseWaveSum || waterObserverPreciseWaveSum(selected->isolation);
    if((waterObserverPreciseDiffuse(selected->isolation) || waterObserverPreciseWaveSum(selected->isolation) ||
        waterObserverPreciseNormalizedWave(selected->isolation) || waterObserverPreciseSurfaceNormal(selected->isolation) ||
        waterObserverPreciseViewVector(selected->isolation) || waterObserverPreciseWorldView(selected->isolation)) && (precisionExperiment || shapePolicy || normalGradients || colorPolicy)) {
        std::cerr<<"Named precision controls cannot combine precision policies\n"; return 2;
    }
    if(colorPolicy) {
        if(!(waterOfflineLightProductPolicy(colorPolicy)?
            waterOfflineLightProductSource(nativeWaterShader(),colorPolicy,shaderSource):
            waterOfflineRefractionBasePolicy(colorPolicy)?
            waterOfflineRefractionBaseSource(nativeWaterShader(),colorPolicy,shaderSource):
            waterOfflineColorShape(nativeWaterShader(),colorPolicy,shaderSource))) return 1;
    } else if(normalGradients) {
        if(!waterOfflineNormalGradients(nativeWaterShader(),shaderSource)) return 1;
    } else if(shapePolicy) {
        if(!waterOfflineOutputShape(nativeWaterShader(),shapePolicy,shaderSource)) return 1;
    } else if(preciseDiffuse) {
        if(!waterObserverPreciseSource(nativeWaterShader(),shaderSource)) return 1;
    } else if(preciseNormalSamples) {
        // Six independent sample-remap declarations, not the final color.
        // Measure actual precise propagation in DXBC rather than assuming locality.
        if(!waterOfflineNormalSamplePrecision(nativeWaterShader(),shaderSource)) return 1;
    } else if(preciseWaveSum) {
        if(!waterOfflineWaveSumPrecision(nativeWaterShader(),shaderSource)) return 1;
    } else if(preciseDependency) {
        if(!waterOfflineDependencyPrecision(nativeWaterShader(),preciseDependency,shaderSource)) return 1;
    } else if(waterObserverPreciseNormalizedWave(selected->isolation)) {
        if(!waterObserverPreciseNormalizedWaveSource(nativeWaterShader(),shaderSource)) return 1;
    } else if(waterObserverPreciseSurfaceNormal(selected->isolation)) {
        if(!waterObserverPreciseSurfaceNormalSource(nativeWaterShader(),shaderSource)) return 1;
    } else if(waterObserverPreciseViewVector(selected->isolation)) {
        if(!waterObserverPreciseViewVectorSource(nativeWaterShader(),shaderSource)) return 1;
    } else if(waterObserverPreciseWorldView(selected->isolation)) {
        if(!waterObserverPreciseWorldViewSource(nativeWaterShader(),shaderSource)) return 1;
    } else if(precisionExperiment) {
        const std::string marker=preciseDiffuse?"struct PSOut { float4 diffuse:SV_Target0;":
            preciseFade?"float fade=mask;":"float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;";
        const std::string replacement=preciseDiffuse?"struct PSOut { precise float4 diffuse:SV_Target0;":
            preciseFade?"precise float fade=mask;":"precise float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;";
        const auto position=shaderSource.find(marker);
        if(position==std::string::npos || shaderSource.find(marker,position+marker.size())!=std::string::npos) {
            std::cerr<<"Precision source marker must occur exactly once\n";
            return 1;
        }
        shaderSource.replace(position,marker.size(),replacement);
    }
    const char* shader=shaderSource.c_str();
    Microsoft::WRL::ComPtr<ID3DBlob> bytecode,error,assembly;
    HRESULT hr=D3DCompile(shader,std::strlen(shader),sourceName,macros,nullptr,"ps","ps_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS,0,&bytecode,&error);
    if(FAILED(hr)) {
        std::cerr<<"Compile failed HRESULT="<<std::hex<<hr<<'\n';
        if(error) std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),
            static_cast<std::streamsize>(error->GetBufferSize()));
        return 1;
    }
    bool baselineBytecodeExact=false;
    if(shapePolicy || normalGradients || colorPolicy) {
        Microsoft::WRL::ComPtr<ID3DBlob> baseline,baselineError;
        const char* baselineSource=nativeWaterShader();
        hr=D3DCompile(baselineSource,std::strlen(baselineSource),sourceName,macros,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&baseline,&baselineError);
        if(FAILED(hr)) return 1;
        baselineBytecodeExact=baseline->GetBufferSize()==bytecode->GetBufferSize() &&
            std::memcmp(baseline->GetBufferPointer(),bytecode->GetBufferPointer(),bytecode->GetBufferSize())==0;
    }
    Microsoft::WRL::ComPtr<ID3D11ShaderReflection> reflection;
    D3D11_SHADER_DESC desc{};
    hr=D3DReflect(bytecode->GetBufferPointer(),bytecode->GetBufferSize(),IID_PPV_ARGS(&reflection));
    if(FAILED(hr) || FAILED(reflection->GetDesc(&desc))) return 1;
    hr=D3DDisassemble(bytecode->GetBufferPointer(),bytecode->GetBufferSize(),
        D3D_DISASM_ENABLE_INSTRUCTION_NUMBERING,nullptr,&assembly);
    if(FAILED(hr)) return 1;
    std::cout<<"OfflineWaterPS mode="<<selected->name<<" sourceName="<<sourceName
        <<" exportMask="<<mask<<" wave1ComponentMask="<<components
        <<" bytes="<<bytecode->GetBufferSize()<<" instructions="<<desc.InstructionCount
        <<" temporaryRegisters="<<desc.TempRegisterCount<<" inputs="<<desc.InputParameters
        <<" outputs="<<desc.OutputParameters<<" floatInstructions="<<desc.FloatInstructionCount
        <<" macroDefaultsPreserved="<<selected->cachedFull
        <<" preciseDiffuse="<<preciseDiffuse
        <<" preciseFade="<<preciseFade<<" preciseReflection="<<preciseReflection
        <<" preciseNormalSamples="<<preciseNormalSamples
        <<" preciseWaveSum="<<preciseWaveSum
        <<" preciseDependency="<<(preciseDependency?preciseDependency:
            waterObserverPreciseNormalizedWave(selected->isolation)?"precise-wave-normalized":
            waterObserverPreciseSurfaceNormal(selected->isolation)?"precise-surface-normal":
            waterObserverPreciseViewVector(selected->isolation)?"precise-view-vector":
            waterObserverPreciseWorldView(selected->isolation)?"precise-world-view":"none");
    if(shapePolicy) std::cout<<" sourceShape="<<shapePolicy<<" baselineBytecodeExact="<<baselineBytecodeExact;
    if(normalGradients) std::cout<<" samplingPolicy=normal-explicit-gradients baselineBytecodeExact="<<baselineBytecodeExact;
    if(colorPolicy) std::cout<<" colorPolicy="<<colorPolicy<<" baselineBytecodeExact="<<baselineBytecodeExact;
    std::cout<<" strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0\n";
    std::cout.write(static_cast<const char*>(assembly->GetBufferPointer()),
        static_cast<std::streamsize>(assembly->GetBufferSize()-1));
    std::cout<<"\nOfflineWaterPSEnd mode="<<selected->name<<" complete=1\n";
    return 0;
}
