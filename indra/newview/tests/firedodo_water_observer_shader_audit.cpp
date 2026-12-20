// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_water_normal_frame_control.h"
#include "../firedodo_water_refraction_observer_source.h"
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool value,const char* message) {
    if(!value){std::cerr<<"FAIL: "<<message<<'\n';std::exit(1);}
}
static Microsoft::WRL::ComPtr<ID3DBlob> dump(const std::string& source,const D3D_SHADER_MACRO* macros,const std::string& path) {
    Microsoft::WRL::ComPtr<ID3DBlob> code,error,assembly;
    const auto hr=D3DCompile(source.data(),source.size(),"water-observer-audit",macros,nullptr,
        "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if(FAILED(hr) && error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"compile identical-policy pixel shader");
    if(path.empty())return code;
    require(SUCCEEDED(D3DDisassemble(code->GetBufferPointer(),code->GetBufferSize(),0,nullptr,&assembly)),"disassemble");
    std::ofstream file(path,std::ios::binary);
    require(bool(file),"open assembly artifact");
    file.write(static_cast<const char*>(assembly->GetBufferPointer()),assembly->GetBufferSize());
    require(bool(file),"save assembly artifact");
    std::cout<<"COMPILED "<<path<<" bytecodeBytes="<<code->GetBufferSize()<<'\n';
    return code;
}
static bool same(ID3DBlob* a,ID3DBlob* b) {
    return a->GetBufferSize()==b->GetBufferSize() &&
        std::memcmp(a->GetBufferPointer(),b->GetBufferPointer(),a->GetBufferSize())==0;
}
int main(int argc,char** argv) {
    using namespace firedodo_native;
    require(argc==2,"output directory required");const std::string directory=argv[1];
    const std::string original=nativeWaterShader();std::string frame,detached;
    require(waterNormalFrameSource(original.c_str(),2042,1749,0,0,true,false,frame) &&
        waterDetachedRefractionObserverSource(frame.c_str(),detached),"private frame/observer source");
    const D3D_SHADER_MACRO terms[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO color[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO observer[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{"WATER_REFRACTION","1"},{nullptr,nullptr}};
    dump(original,terms,directory+"/original.asm");
    const auto anchor=dump(frame,color,directory+"/color19.asm");
    const auto legacy=dump(frame,observer,directory+"/legacy-observer.asm");
    const auto changed=dump(detached,observer,directory+"/detached-observer.asm");
    const std::string exportBlock=
        "#ifdef WATER_REFRACTION\n"
        "    output.termRefraction=refractionReference;\n"
        "    output.termDirect=refractionWarp;\n"
        "    output.termReflection=refractionDepth;\n"
        "    output.termDirectFactors=refractionFadeGuard;\n"
        "    output.termHighlight=refractionDispersion;\n#endif\n";
    const auto at=detached.find(exportBlock);
    require(at!=std::string::npos && detached.find(exportBlock,at+exportBlock.size())==std::string::npos,"unique final observer exports");
    auto dead=detached;dead.erase(at,exportBlock.size());
    const auto deadCode=dump(dead,observer,directory+"/dead-export-control.asm");
    require(same(legacy.Get(),changed.Get()) && same(anchor.Get(),deadCode.Get()),"observed compiler identities retained");
    // Compile ONLY: all pixels would write the same indices, so this is NOT a
    // executable runtime observer or an ownership/admission test. It isolates
    // keeping all five original term outputs alive while exporting separately.
    auto uav=detached;uav.replace(at,exportBlock.size(),
        "#ifdef WATER_REFRACTION\n"
        "    observerStages[0]=refractionReference; observerStages[1]=refractionWarp;\n"
        "    observerStages[2]=refractionDepth; observerStages[3]=refractionFadeGuard;\n"
        "    observerStages[4]=refractionDispersion;\n#endif\n");
    uav.insert(0,"RWStructuredBuffer<float4> observerStages:register(u8);\n");
    dump(uav,observer,directory+"/uav-compile-only.asm");
    std::cout<<"INFO legacyDetachedByteExact="<<same(legacy.Get(),changed.Get())
        <<" deadExportColorByteExact="<<same(anchor.Get(),deadCode.Get())<<" uavCompileOnly=1 runtimeUavImplemented=0\n";
    unsigned controls=0;
    for(unsigned height:{1748u,1749u})for(unsigned mode=0;mode<3;++mode) {
        std::string variant,detachedVariant;
        require(waterNormalFrameSource(original.c_str(),2042,height,128,7,mode!=0,mode==2,variant) &&
            waterDetachedRefractionObserverSource(variant.c_str(),detachedVariant),"synthetic draw7 source controls");
        const auto colorCode=dump(variant,color,"");
        const auto oldCode=dump(variant,observer,"");
        const auto newCode=dump(detachedVariant,observer,"");
        const auto exportAt=detachedVariant.find(exportBlock);
        require(exportAt!=std::string::npos,"controlled export block available");
        detachedVariant.erase(exportAt,exportBlock.size());
        const auto noExportCode=dump(detachedVariant,observer,"");
        require(same(oldCode.Get(),newCode.Get()),"detached helper does not change instructions in either parity or ownership control");
        require(same(colorCode.Get(),noExportCode.Get()),"removing exports eliminates observer arithmetic delta in each source control");
        ++controls;
    }
    std::cout<<"INFO exportShapeControls="<<controls<<" heightParities=2 ownerModes=3 syntheticDraw=7 syntheticGlobalBase=128 legacyDetachedAllExact=1 deadExportColorAllExact=1 runtimeReplay=0\n";
    std::cout<<"PASS observerShaderAudit=1 variants=6 extent=2042,1749 compileFlags=strictness draw=0 globalBase=0 actualFrameReplay=0 productionSourceUntouched=1\n";
}
