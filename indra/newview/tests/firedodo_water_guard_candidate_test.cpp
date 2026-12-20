// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define FIREDODO_WATER_GUARD_FOLDED_FOCUSED_TEST
#include <windows.h>
#include <d3d12sdklayers.h>
#include <cstdlib>
#include <iostream>
#include <limits>
#if defined(FIREDODO_WATER_OBSERVER_VALUE_MASK_GPU_TEST) && (defined(FIREDODO_WATER_OBSERVER_COMPILE_REJECTION_TEST) || defined(FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST) || defined(FIREDODO_WATER_OBSERVER_NORMAL_STRESS_TEST))
#error Value mask observations cannot combine independent source-transform policies
#endif
#ifdef FIREDODO_WATER_OBSERVER_VALUE_MASK_GPU_TEST
#include "firedodo_water_observer_value_mask_gpu_policy.h"
#elif defined(FIREDODO_WATER_OBSERVER_COMPILE_REJECTION_TEST)
#include "firedodo_water_observer_compile_rejection_policy.h"
#elif defined(FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST)
#include "firedodo_water_observer_color_stress_policy.h"
#elif defined(FIREDODO_WATER_OBSERVER_NORMAL_STRESS_TEST)
#include "firedodo_water_observer_normal_stress_policy.h"
#endif
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_water_pipeline_test.h"
#include "firedodo_native_water_optics_test.h"
#ifdef FIREDODO_WATER_RASTER_REFERENCE_FOCUSED_TEST
#include "firedodo_water_raster_reference_test.h"
#endif

static void runSource(ID3D12Device* device) {
    using namespace firedodo_native;
    std::string text="dirty";
    require(!waterWarpCandidateSource(nullptr,text) && text.empty(),"null source fails closed");
    require(!waterWarpCandidateSource("missing",text) && text.empty(),"missing guard source fails closed");
    require(!waterWarpCandidateSource("float decisionWarpZ=refPosition.z; float decisionWarpZ=refPosition.z;",text) &&
        text.empty(),"duplicate guard source fails closed");
    require(waterWarpCandidateInvariants(511,true,true,true),"unchanged active planes admitted");
    for(unsigned plane:{1u,2u,3u,5u,6u,7u,8u})
        require(!waterWarpCandidateInvariants(511u^(1u<<plane),true,true,true),"every non-refraction invariant required");
    require(waterWarpCandidateInvariants(511u^(1u<<0)^(1u<<4),true,true,true) &&
        !waterWarpCandidateInvariants(511,false,true,true) && !waterWarpCandidateInvariants(511,true,false,true) &&
        !waterWarpCandidateInvariants(511,true,true,false) && !waterWarpCandidateInvariants(1023,true,true,true),
        "only diffuse/refraction RGB may change; alpha/fade/coverage and bounded bits required");
    const std::string original=nativeWaterShader();
    auto legacy=original;
    const auto roundedStart=legacy.find("#ifdef WATER_WARP_ROUNDED_RECONSTRUCTION");
    // Nested private raster-reference block is inside the rounded helper block.
    const auto roundedEnd=legacy.find("#endif\n#endif",roundedStart);
    require(roundedStart!=std::string::npos && roundedEnd!=std::string::npos,"bounded private helper source block");
    legacy.erase(roundedStart,roundedEnd+13-roundedStart);
    const D3D_SHADER_MACRO termDefines[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
    for(bool terms:{false,true}) for(bool vertex:{false,true}) {
        Microsoft::WRL::ComPtr<ID3DBlob> before,after,error;
        const auto* entry=vertex?"vs":"ps"; const auto* target=vertex?"vs_5_0":"ps_5_0";
        const auto* defines=terms?termDefines:nullptr;
        require(SUCCEEDED(D3DCompile(legacy.data(),legacy.size(),"native-water",defines,nullptr,entry,target,
            D3DCOMPILE_ENABLE_STRICTNESS,0,&before,&error)) &&
            SUCCEEDED(D3DCompile(original.data(),original.size(),"native-water",defines,nullptr,entry,target,
            D3DCOMPILE_ENABLE_STRICTNESS,0,&after,&error)),"default shaders compile with/without inactive private helper");
        require(before->GetBufferSize()==after->GetBufferSize() && std::memcmp(before->GetBufferPointer(),
            after->GetBufferPointer(),before->GetBufferSize())==0,"ordinary and term VS/PS remain byte exact");
    }
    std::cout<<"[PASS] Default/term VS/PS: all four byte exact to source without rounded helper\n";
    require(waterWarpCandidateSource(original.c_str(),text),"one private guard source replacement");
    const auto marker=text.find("float decisionWarpZ=refPosition.z;");
    require(marker!=std::string::npos && original.substr(0,marker)==text.substr(0,marker),
        "all reference reconstruction, fade and pre-guard sampling source untouched");
    const auto tail=text.find("#ifdef WATER_GUARD_CONTROL",marker);
    const auto originalTail=original.find("#ifdef WATER_GUARD_CONTROL",marker);
    require(text.substr(tail)==original.substr(originalTail),"guard epsilon and all downstream source untouched");
    TerrainPipelineConfig config; config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    WaterGraphicsPipeline base,inactive,active;
    require(SUCCEEDED(base.create(device,config,nullptr,true)) &&
        SUCCEEDED(inactive.createWarpCandidate(device,base,WaterWarpCandidate::Inactive)) &&
        SUCCEEDED(active.createWarpCandidate(device,base,WaterWarpCandidate::Folded)),"private PSOs compile with retained original VS/root");
    bool exact=false;
    require(SUCCEEDED(base.comparePixelBytecode(inactive,exact)) && exact,"negative PS bytecode exact to original");
    require(SUCCEEDED(base.comparePixelBytecode(active,exact)) && !exact,"active PS is not accidentally inactive");
    for(auto mode:{WaterWarpCandidate::Inactive,WaterWarpCandidate::Folded}) {
        const auto& pipeline=mode==WaterWarpCandidate::Inactive?inactive:active;
        require(pipeline.warpCandidateIdentity(base,mode) && pipeline.root()==base.root() &&
            pipeline.vertexBytecode().pShaderBytecode==base.vertexBytecode().pShaderBytecode,
            "same owned root and exact cached VS object");
    }
    WaterGraphicsPipeline invalid;
    require(FAILED(invalid.createWarpCandidate(device,base,static_cast<WaterWarpCandidate>(7))) &&
        FAILED(invalid.createWarpCandidate(device,base,WaterWarpCandidate::None)) &&
        !validWaterWarpCandidate(static_cast<WaterWarpCandidate>(~0u)),"invalid selectors rejected");
    std::cout<<"[PASS] Guard-only source: unique atomic replacement, default source intact, inactive PS byte-exact, active distinct, retained VS/root and invalid selectors\n";
#ifdef FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST
    WaterGraphicsPipeline rounded;
    require(SUCCEEDED(rounded.createWarpCandidate(device,base,WaterWarpCandidate::Rounded)) &&
        rounded.warpCandidateIdentity(base,WaterWarpCandidate::Rounded),"rounded PS retains original ABI/VS/root");
    require(SUCCEEDED(base.comparePixelBytecode(rounded,exact)) && !exact,"rounded PS is active");
    const auto code=rounded.pixelBytecode(); Microsoft::WRL::ComPtr<ID3DBlob> assembly;
    require(SUCCEEDED(D3DDisassemble(code.pShaderBytecode,code.BytecodeLength,0,nullptr,&assembly)),"rounded PS disassembly");
    const std::string disassembly(static_cast<const char*>(assembly->GetBufferPointer()),assembly->GetBufferSize());
    for(const char* instruction:{"dadd ","dmul ","dtof ","ftod "})
        require(disassembly.find(instruction)!=std::string::npos,"double arithmetic and float-rounding boundaries survive compiler");
    std::cout<<"[PASS] Rounded PS bytecode: dadd/dmul/dtof/ftod present, active distinct, original cached ABI unchanged\n";
#endif
#ifdef FIREDODO_WATER_RASTER_REFERENCE_FOCUSED_TEST
    WaterGraphicsPipeline raster;
    require(SUCCEEDED(raster.createWarpCandidate(device,base,WaterWarpCandidate::RasterReference)) &&
        raster.warpCandidateIdentity(base,WaterWarpCandidate::RasterReference),"raster-reference PS retains cached original root/VS");
    require(SUCCEEDED(base.comparePixelBytecode(raster,exact)) && !exact,"raster-reference is active");
    std::cout<<"[PASS] Raster-reference private PS: active, cached original VS/root, original defaults unchanged\n";
#endif
#ifdef FIREDODO_WATER_PRODUCT_FIRST_FOCUSED_TEST
    WaterGraphicsPipeline product;
    require(SUCCEEDED(product.createWarpCandidate(device,base,WaterWarpCandidate::ProductFirst)) &&
        product.warpCandidateIdentity(base,WaterWarpCandidate::ProductFirst),"product-first PS retains original ABI/VS/root");
    require(SUCCEEDED(base.comparePixelBytecode(product,exact)) && !exact,"product-first PS is active");
    const auto productCode=product.pixelBytecode(); Microsoft::WRL::ComPtr<ID3DBlob> productAssembly;
    require(SUCCEEDED(D3DDisassemble(productCode.pShaderBytecode,productCode.BytecodeLength,0,nullptr,&productAssembly)),"product-first PS disassembly");
    const std::string productDisassembly(static_cast<const char*>(productAssembly->GetBufferPointer()),productAssembly->GetBufferSize());
    for(const char* instruction:{"dadd ","dmul ","dtof ","ftod "})
        require(productDisassembly.find(instruction)!=std::string::npos,"product-first rounding boundaries survive compiler");
    std::cout<<"[PASS] Product-first PS: active, original cached VS/root, default/term bytecode unchanged, dadd/dmul/dtof/ftod retained\n";
#endif
#ifdef FIREDODO_WATER_RGB_ONLY_FOCUSED_TEST
    std::string isolated;
    require(waterWarpRgbOnlyCandidateSource(original.c_str(),isolated),"atomic RGB-only source control");
    require(!waterWarpRgbOnlyCandidateSource(nullptr,text) && text.empty(),"null RGB-only source rejected");
    for(const char* mark:{"distorted=lerp(screenUv,distorted,saturate(mask*10));",
        "float decisionWarpZ=refPosition.z;",
        "output.specular=float4(sceneDepth.SampleLevel(sceneDepthSampler,distorted,0),mask,fresnel,1);"}) {
        auto missing=original; const auto pos=missing.find(mark); require(pos!=std::string::npos,"source negative marker present");
        missing.erase(pos,std::strlen(mark));
        require(!waterWarpRgbOnlyCandidateSource(missing.c_str(),text) && text.empty(),"missing RGB-only marker rejected");
        require(!waterWarpRgbOnlyCandidateSource((original+mark).c_str(),text) && text.empty(),"duplicate RGB-only marker rejected");
    }
    require(!waterWarpRgbOnlyCandidateSource(isolated.c_str(),text) && text.empty(),"RGB-only reapplication rejected");
    for(bool vertex:{false,true}) for(bool terms:{false,true}) {
        Microsoft::WRL::ComPtr<ID3DBlob> before,after,error;
        const auto* entry=vertex?"vs":"ps"; const auto* target=vertex?"vs_5_0":"ps_5_0";
        const auto* defines=terms?termDefines:nullptr;
        require(SUCCEEDED(D3DCompile(original.data(),original.size(),"same",defines,nullptr,entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&before,&error)) &&
            SUCCEEDED(D3DCompile(isolated.data(),isolated.size(),"same",defines,nullptr,entry,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&after,&error)) &&
            before->GetBufferSize()==after->GetBufferSize() && std::memcmp(before->GetBufferPointer(),after->GetBufferPointer(),before->GetBufferSize())==0,
            "inactive RGB-only source leaves default/term VS/PS byte exact");
    }
    WaterGraphicsPipeline rgbOnly;
    require(SUCCEEDED(rgbOnly.createWarpCandidate(device,base,WaterWarpCandidate::ProductFirstRgbOnly)) &&
        rgbOnly.warpCandidateIdentity(base,WaterWarpCandidate::ProductFirstRgbOnly),"RGB-only PS retains original ABI/VS/root");
    require(SUCCEEDED(base.comparePixelBytecode(rgbOnly,exact)) && !exact,"RGB-only PS is active");
    std::cout<<"[PASS] RGB-only source: three atomic markers, eight rejection controls, four inactive VS/PS byte-exact, active cached original VS/root, strict invariant mask unchanged\n";
#endif
}
int main() {
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer available");
    debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware D3D12 device");
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info)),"debug-layer queue available");
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC desc={}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"owned native queue");
    runSource(device.Get());
#ifdef FIREDODO_WATER_NORMAL_LITERAL_FOCUSED_TEST
    {
        using namespace firedodo_native;
        const std::string original=nativeWaterShader(); std::string text="dirty";
#ifdef FIREDODO_WATER_QUAD_SAMPLE_EXPORT_TEST
        require(!waterQuadSampleExportSource(nullptr,false,false,0,text) && text.empty(),
            "sampling-only null source atomic rejection");
        require(!waterQuadSampleExportSource("missing",false,false,0,text) && text.empty(),
            "sampling-only missing PS atomic rejection");
        require(waterQuadSampleExportSource(original.c_str(),false,false,0,text) &&
            text.find("waterQuadGradient(input.bigWave,1/input.position.w")!=std::string::npos &&
            text.find("#else\nPSOut ps(VSOut input")!=std::string::npos,
            "sampling-only native reciprocal W and retained inactive original PS");
        const auto exportSource=text;
        require(!waterQuadSampleExportSource(exportSource.c_str(),false,false,0,text) && text.empty(),
            "sampling-only source cannot be applied twice");
        require(waterQuadSampleExportSource(original.c_str(),false,true,0,text) &&
            text.find("waterQuadGradient(input.bigWave,0,input.position.xy")!=std::string::npos,
            "sampling-only explicit invalid reciprocal-W negative");
#endif
        WaterNormalLiteralControl control; control.width=16; control.height=16; control.x=6; control.y=7;
        for(auto& sample:control.samples) sample={-.25f,.5f,1.f,1.f};
        require(waterNormalLiteralSource(original.c_str(),control,1,text),"private normal literal source");
        const auto activeSource=text;
        require(text.find("uint2(6u,8u)")!=std::string::npos && text.find("normalLiteralPrimitive==1u")!=std::string::npos &&
            text.find(waterNormalLiteralFloat(-.25f))!=std::string::npos &&
            waterNormalLiteralFloat(-0.f)=="asfloat(2147483648u)","bottom-left ownership and exact literal bits");
        require(!waterNormalLiteralSource(nullptr,control,0,text) && text.empty() &&
            !waterNormalLiteralSource(activeSource.c_str(),control,0,text) && text.empty(),"null/reapplication atomic rejection");
        for(const char* marker:{"PSOut ps(VSOut input","float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5;"}) {
            auto missing=original; missing.erase(missing.find(marker),std::strlen(marker));
            require(!waterNormalLiteralSource(missing.c_str(),control,0,text) && text.empty() &&
                !waterNormalLiteralSource((original+marker).c_str(),control,0,text) && text.empty(),"all missing/duplicate markers fail closed");
        }
        auto bad=control; bad.samples[0][3]=0; require(!bad.valid(),"sample marker required");
        bad=control; bad.samples[2][1]=std::numeric_limits<float>::infinity(); require(!bad.valid(),"finite literal required");
        bad=control; bad.x=16; require(!bad.valid(),"one-pixel bounds required");
        bad=control; bad.width=4097; require(!bad.valid(),"private extent bound retained");
        bad=control; bad.quadSamplesOnly=true; require(!bad.valid(),"sampling export requires quad policy");
        bad=control; bad.quadWrongReciprocalW=true; require(!bad.valid(),"invalid W is sampling-only negative");
        bad=control; bad.quadSampleExportWave=3; require(!bad.valid(),"sampling wave bounds");
        bad=control; bad.quadSamplesOnly=true; bad.policy=WaterNormalSamplePolicy::QuadGradient;
        require(bad.valid(),"private sampling export valid, disabled by default");
        bad.observationWave=0; require(!bad.valid(),"sampling cannot be color observation");
        WaterNormalLiteralPoint sampleOriginal{},sampleFine{};
        const std::array<float,4> sampleImplicit{{.25f,.5f,.75f,1.f}};
        const std::array<float,2> sampleUV{{.125f,.625f}};
        sampleFine[4]=sampleImplicit; sampleFine[5]=sampleFine[6]=sampleImplicit;
        sampleFine[7]={sampleUV[0],sampleUV[1],1.f,1.f}; sampleFine[8]={1,1,1,1};
        require(waterNormalPairedSampleAnchorsExact(sampleOriginal,sampleFine,sampleImplicit,sampleUV) &&
            waterNormalPairedFineExact(sampleFine),"paired exact anchors and fine control admitted");
        for(auto target:{std::pair<unsigned,unsigned>{3,0},{3,3},{4,0},{4,3},{5,3},{6,3},{7,0},{7,1},{7,3},{8,0},{8,3}}) {
            auto mutated=sampleFine; mutated[target.first][target.second]=std::nextafter(mutated[target.first][target.second],2.f);
            require(!waterNormalPairedSampleAnchorsExact(sampleOriginal,mutated,sampleImplicit,sampleUV),
                "paired changed implicit/UV/D32/ownership/markers rejected without tolerance");
        }
        auto sampleInvalid=sampleFine; sampleInvalid[7][2]=0;
        require(waterNormalPairedInvalidExact(sampleFine,sampleInvalid),"paired invalid fine fallback exact");
        sampleInvalid[6][0]=std::nextafter(sampleInvalid[6][0],1.f);
        require(!waterNormalPairedInvalidExact(sampleFine,sampleInvalid),"paired changed invalid fallback rejected");
        auto sampleChanged=sampleFine; sampleChanged[6][0]=std::nextafter(sampleChanged[6][0],1.f);
        require(!waterNormalPairedFineExact(sampleChanged),"paired fine negative bit exact");
        sampleChanged=sampleFine; sampleChanged[7][2]=0;
        require(!waterNormalPairedFineExact(sampleChanged),"paired fine validity required");
        sampleChanged=sampleFine; sampleChanged[0][0]=std::numeric_limits<float>::quiet_NaN();
        require(!waterNormalPairedSampleAnchorsExact(sampleOriginal,sampleChanged,sampleImplicit,sampleUV) &&
            !waterNormalPairedFineExact(sampleChanged) && !waterNormalPairedInvalidExact(sampleFine,sampleChanged),
            "paired nonfinite anywhere rejected");
        WaterNormalLiteralPoint point{}; auto changed=point;
        require(waterNormalLiteralPointExact(point,changed) && waterNormalLiteralIndependentExact(point,changed) &&
            waterNormalLiteralExactPlaneMask(point,changed)==511,"exact empty gate fixtures");
        for(unsigned plane=0;plane<9;++plane) for(unsigned c=0;c<4;++c) {
            changed=point; changed[plane][c]=std::nextafter(0.f,1.f);
            require(!waterNormalLiteralPointExact(point,changed),"all nine negative packet components bit exact");
            require(waterNormalLiteralExactPlaneMask(point,changed)==(511u^(1u<<plane)),"exact per-plane negative mask");
        }
        for(auto target:{std::pair<unsigned,unsigned>{0,3},{3,0},{4,3}}) {
            changed=point; changed[target.first][target.second]=-0.f;
            require(!waterNormalLiteralIndependentExact(point,changed),"signed zero cannot waive independent invariant");
        }
        changed=point; changed[1][0]=std::numeric_limits<float>::quiet_NaN();
        require(!waterNormalLiteralPointExact(point,changed) && !waterNormalLiteralIndependentExact(point,changed),"nonfinite point rejected");
        TerrainPipelineConfig config; config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
        WaterGraphicsPipeline base,inactive,active;
        require(SUCCEEDED(base.create(device.Get(),config,nullptr,true)) &&
            SUCCEEDED(inactive.createNormalLiteralControl(device.Get(),base,control,1)),"inactive literal PSO");
        bool exact=false;
        require(SUCCEEDED(base.comparePixelBytecode(inactive,exact)) && exact && inactive.normalLiteralIdentity(base),
            "inactive source PS byte-exact, cached original VS/root");
        control.active=true;
        require(SUCCEEDED(active.createNormalLiteralControl(device.Get(),base,control,1)) && active.normalLiteralIdentity(base) &&
            SUCCEEDED(base.comparePixelBytecode(active,exact)) && !exact,"active literal PS distinct with cached original ABI");
        for(auto policy:{WaterNormalSamplePolicy::NativeGradient,WaterNormalSamplePolicy::NativeFineGradient}) {
            control.policy=policy; control.active=false;
            WaterGraphicsPipeline gradientInactive,gradientActive;
            require(SUCCEEDED(gradientInactive.createNormalLiteralControl(device.Get(),base,control,1)) &&
                SUCCEEDED(base.comparePixelBytecode(gradientInactive,exact)) && exact,
                "inactive native gradient PS remains byte-exact original");
            require(waterNormalLiteralSource(original.c_str(),control,1,text) &&
                text.find("[flatten] if")!=std::string::npos &&
                text.find("normalControlWave3=")<text.find("[flatten] if") &&
                text.find(".SampleGrad(")!=std::string::npos &&
                (policy!=WaterNormalSamplePolicy::NativeFineGradient || text.find("ddy_fine(input.littleWave.zw)")!=std::string::npos),
                "native gradient uses own unconditional derivatives before one-fragment selection");
            control.active=true;
            require(SUCCEEDED(gradientActive.createNormalLiteralControl(device.Get(),base,control,1)) &&
                gradientActive.normalLiteralIdentity(base),"active native gradient retains original cached ABI");
        }
        control.policy=WaterNormalSamplePolicy::QuadGradient;
        for(bool nativeFine:{false,true}) {
            control.quadNativeFine=nativeFine; control.active=false;
            WaterGraphicsPipeline quadInactive,quadActive;
            require(SUCCEEDED(quadInactive.createNormalLiteralControl(device.Get(),base,control,1)) &&
                SUCCEEDED(base.comparePixelBytecode(quadInactive,exact)) && exact,
                "inactive quad control byte-exact original");
            require(waterNormalLiteralSource(original.c_str(),control,1,text) &&
                text.find("[branch] if")!=std::string::npos &&
                text.find("normalControlWave3=")<text.find("[branch] if") &&
                text.find("1/input.position.w,input.position.xy,sceneExtent.y")!=std::string::npos &&
                text.find("normalControlQuad2.valid>.5")!=std::string::npos &&
                (text.find("#define WATER_QUAD_REPHASE_NATIVE_FINE 1")!=std::string::npos)==nativeFine &&
                (text.find("output.termHighlight.w=(")!=std::string::npos)==!nativeFine,
                "own unconditional quad derivatives, native-fine negative and candidate validity witness");
            control.active=true;
            require(SUCCEEDED(quadActive.createNormalLiteralControl(device.Get(),base,control,1)) &&
                quadActive.normalLiteralIdentity(base),"quad control retains cached original ABI");
        }
        auto badPolicy=control; badPolicy.policy=static_cast<WaterNormalSamplePolicy>(4);
        require(!badPolicy.valid(),"unknown sample policy rejected");
        badPolicy.policy=WaterNormalSamplePolicy::NativeFineGradient;
        require(!badPolicy.valid(),"quad negative flag rejected for nonquad policy");
        control.quadNativeFine=false;
        for(const char* marker:{"normalMap0.Sample(normalSampler0,input.bigWave)",
            "normalMap1.Sample(normalSampler1,input.bigWave)",
            "normalMap0.Sample(normalSampler0,input.littleWave.xy)",
            "normalMap1.Sample(normalSampler1,input.littleWave.xy)",
            "normalMap0.Sample(normalSampler0,input.littleWave.zw)",
            "normalMap1.Sample(normalSampler1,input.littleWave.zw)","\n    return output; }"}) {
            auto missing=original; const auto at=missing.find(marker,missing.find("PSOut ps(VSOut input"));
            require(at!=std::string::npos,"quad source anchor present");
            missing.erase(at,std::strlen(marker));
            require(!waterNormalLiteralSource(missing.c_str(),control,1,text) && text.empty() &&
                !waterNormalLiteralSource((original+marker).c_str(),control,1,text) && text.empty(),
                "quad all six sampler/validity-tail anchors missing or duplicated fail closed");
        }
        control.policy=WaterNormalSamplePolicy::Literal;
        for(unsigned wave=0;wave<3;++wave) {
            control.observationWave=wave; control.active=false;
            WaterGraphicsPipeline observeInactive,observeActive;
            require(SUCCEEDED(observeInactive.createNormalLiteralControl(device.Get(),base,control,1)) &&
                SUCCEEDED(base.comparePixelBytecode(observeInactive,exact)) && exact,
                "inactive derivative observation byte exact to cached original");
            require(waterNormalLiteralSource(original.c_str(),control,1,text) &&
                text.find("float3 normalObserveFine=")<text.find("[flatten] if") &&
                text.find("wave1=float3(")==std::string::npos && text.find("wave2=float3(")==std::string::npos &&
                text.find("wave3=float3(")==std::string::npos && text.find("normalObserveFineLOD=log2(")!=std::string::npos,
                "observation samples before selection, calculated fine LOD explicit, no normal injection");
            control.active=true;
            require(SUCCEEDED(observeActive.createNormalLiteralControl(device.Get(),base,control,1)) &&
                observeActive.normalLiteralIdentity(base) && SUCCEEDED(base.comparePixelBytecode(observeActive,exact)) && !exact,
                "active one-wave derivative observation retains original pipeline ABI");
            auto missing=original; const auto end=missing.find("\n    return output; }",missing.find("PSOut ps(VSOut input"));
            require(end!=std::string::npos,"observation final return anchor");
            missing.erase(end,std::strlen("\n    return output; }"));
            require(!waterNormalLiteralSource(missing.c_str(),control,1,text) && text.empty(),"missing observation return fails closed");
        }
        auto badObservation=control; badObservation.observationWave=4;
        require(!badObservation.valid(),"unknown observation wave rejected");
        badObservation=control; badObservation.policy=WaterNormalSamplePolicy::NativeFineGradient;
        require(!badObservation.valid(),"observation cannot change production wave normals");
        WaterNormalLiteralPoint observed{}; observed[8][3]=1;
        require(waterNormalObservationIndependentExact(point,observed) &&
            waterNormalObservationDefaultExact(observed,{0,0,0,1}),"observation gates positive controls");
        for(unsigned plane=0;plane<4;++plane) for(unsigned c=0;c<4;++c) {
            auto mutation=observed; mutation[plane][c]=-0.f;
            require(!waterNormalObservationIndependentExact(point,mutation),"observation all original invariant bits required");
        }
        auto mutation=observed; mutation[7][3]=-0.f;
        require(!waterNormalObservationIndependentExact(point,mutation),"observation original fade signed zero required");
        mutation=observed; mutation[8][3]=0;
        require(!waterNormalObservationIndependentExact(point,mutation),"missing selected primitive export not agreement");
        mutation=observed; mutation[4][0]=std::numeric_limits<float>::infinity();
        require(!waterNormalObservationIndependentExact(point,mutation),"nonfinite derivative unavailable");
        require(!waterNormalObservationDefaultExact(observed,{-0.f,0,0,1}) &&
            !waterNormalObservationDefaultExact(observed,{0,0,0,0}),"sample bit mismatch/marker negative controls");
        WaterWavePacket referenceWaves{}; WaterSamplingPacket referenceSampling{};
        referenceSampling[4][2]=1;
        auto referenceObserved=observed;
        referenceObserved[4][2]=referenceObserved[4][3]=-0.f;
        require(waterNormalObservationReferenceExact(referenceObserved,referenceWaves,referenceSampling,0),
            "native-to-bottom-left derivative convention and original UV/query exact");
        for(unsigned component=0;component<3;++component) {
            auto mismatch=referenceObserved; mismatch[6][component]=std::nextafter(0.f,1.f);
            require(!waterNormalObservationReferenceExact(mismatch,referenceWaves,referenceSampling,0),"each UV/query original component required");
        }
        for(unsigned component=0;component<4;++component) {
            auto mismatch=referenceObserved; mismatch[4][component]=std::nextafter(0.f,1.f);
            require(!waterNormalObservationReferenceExact(mismatch,referenceWaves,referenceSampling,0),"each original gradient component required");
        }
        require(!waterNormalObservationReferenceExact(referenceObserved,referenceWaves,referenceSampling,3),"invalid reference wave unavailable");
        std::cout<<"[PASS] Normal derivative observation: three active/inactive PSOs, no normal injection, retained ABI, exact invariants and invalid/missing/nonfinite negatives\n";
        std::cout<<"[PASS] Normal literal source: IEEE bits, atomic selectors, inactive original byte-exact, active distinct, cached VS/root/raster\n";
    }
#endif
#ifdef FIREDODO_WATER_RASTER_REFERENCE_FOCUSED_TEST
    firedodo_native_test::runWaterRasterReferencePosition(device.Get(),queue.Get());
    firedodo_native_test::runWaterRasterReference(device.Get(),queue.Get());
#endif
#ifndef FIREDODO_WATER_NORMAL_SOURCE_ONLY_TEST
    firedodo_native_test::runFoldedWaterReconstruction(device.Get(),queue.Get());
    firedodo_native_test::runWaterRenderer(device.Get(),queue.Get());
#endif
    for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"read D3D12 message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl; return 1;
        }
    }
#if defined(FIREDODO_WATER_NORMAL_SOURCE_ONLY_TEST)
    std::cout<<"[PASS] Normal source-only controls: no D3D12 debug-layer errors\n";
#elif defined(FIREDODO_WATER_NORMAL_QUAD_SMOKE_TEST)
    std::cout<<"[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors\n";
#else
    std::cout<<"[PASS] Focused guard candidate suite: eight owned raster fixtures, no D3D12 debug-layer errors\n";
#endif
}
