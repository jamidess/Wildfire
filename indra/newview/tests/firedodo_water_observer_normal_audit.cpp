// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_water_refraction_stage_buffer.h"
#include "../firedodo_water_observer_compile_control.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#ifdef FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST
#include "firedodo_water_observer_color_stress_policy.h"
#endif
#ifdef FIREDODO_WATER_OBSERVER_EXPORT_MASK_AUDIT
#include "firedodo_water_observer_export_mask_policy.h"
#endif
#pragma comment(lib,"d3dcompiler.lib")
// Offline only. Never constructs a device or executes the compile-only controls.
static void require(bool good,const char* message) {
    if(!good){std::cerr<<"FAIL "<<message<<'\n';std::exit(1);}
}
static std::string assembly(const std::string& source,const D3D_SHADER_MACRO* macros) {
    Microsoft::WRL::ComPtr<ID3DBlob> code,error,disassembly;
    const auto hr=D3DCompile(source.data(),source.size(),"native-water-private-frame",macros,
        nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if(FAILED(hr)&&error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"compile runtime compiler policy");
    require(SUCCEEDED(D3DDisassemble(code->GetBufferPointer(),code->GetBufferSize(),
        D3D_DISASM_ENABLE_INSTRUCTION_NUMBERING,nullptr,&disassembly)),"disassemble");
    return std::string(static_cast<const char*>(disassembly->GetBufferPointer()),disassembly->GetBufferSize());
}
static void dump(const std::string& text,const std::string& path) {
    std::ofstream file(path,std::ios::binary);require(bool(file),"open audit assembly");
    file.write(text.data(),static_cast<std::streamsize>(text.size()));require(bool(file),"write audit assembly");
}
static std::string stream(const std::string& text) {
    std::istringstream input(text);std::string line,result;bool bodyStarted=false;
    while(std::getline(input,line)) {
        const auto at=line.find_first_not_of(" \t");if(at==std::string::npos)continue;
        const auto body=line.substr(at);
        if(body=="ps_5_0")bodyStarted=true;
        if(body.compare(0,2,"//")==0 && bodyStarted)break;
        if(bodyStarted)result+=body+'\n';
    }
    return result;
}
#ifdef FIREDODO_WATER_OBSERVER_EXPORT_MASK_AUDIT
static std::vector<std::string> instructions(const std::string& text) {
    std::istringstream input(text);std::string line;std::vector<std::string> result;
    while(std::getline(input,line)) {
        const auto at=line.find(':'),number=line.find_first_not_of(" \t");
        if(at==std::string::npos || number==std::string::npos || line[number]<'0' || line[number]>'9')continue;
        const auto first=line.find_first_not_of(" \t",at+1);
        require(first!=std::string::npos,"numbered instruction body");
        auto body=line.substr(first);const auto last=body.find_last_not_of(" \t\r");
        body.erase(last+1);result.push_back(body);
    }
    require(!result.empty() && result.back()=="ret","complete numbered stream");return result;
}
static unsigned exportMaskAudit(const std::string& buffered,const D3D_SHADER_MACRO* macros,
    const std::string& directory,const std::string& name) {
    using firedodo_native_test::observerExportMaskSource;
    auto baseline=buffered;require(observerExportMaskSource(baseline,0),"zero-valued export control");
    const auto zeroAssembly=assembly(baseline,macros),fullAssembly=assembly(buffered,macros);
    const auto zeroInstructions=instructions(zeroAssembly);
    unsigned cases=0;
    for(unsigned mask=0;mask<32;++mask) {
        auto candidate=buffered;require(observerExportMaskSource(candidate,mask),"export mask source");
        if(mask==31)require(candidate==buffered,"full mask source byte exact");
        const auto compiled=assembly(candidate,macros);
        const auto ops=instructions(compiled);
        unsigned stores=0,atomics=0;std::array<unsigned,6> offsets{};
        for(const auto& op:ops) {
            if(op.compare(0,17,"store_structured ")==0) {
                ++stores;
                for(unsigned i=0;i<6;++i) {
                    const unsigned offset=i<5?i*16:84;
                    if(op.find(", l("+std::to_string(offset)+"), ")!=std::string::npos) {
                        ++offsets[i];
                        if(i<5 && !(mask&(1u<<i)))
                            require(op.find("l(0,0,0,0)")!=std::string::npos,"unselected store compiled constant zero");
                    }
                }
            }
            if(op.compare(0,16,"imm_atomic_iadd ")==0)++atomics;
        }
        require(stores==6 && atomics==1,"same six stores and ownership atomic");
        for(unsigned n:offsets)require(n==1,"all six record offsets preserved once");
        require(compiled.find("dcl_resource_structured t14, 16")!=std::string::npos &&
            compiled.find("dcl_uav_structured u8, 96")!=std::string::npos,"request and record ABI preserved");
        if(mask==31)require(stream(compiled)==stream(fullAssembly),"full mask compiled whole stream exact");
        std::size_t prefix=0;
        while(prefix<ops.size() && prefix<zeroInstructions.size() && ops[prefix]==zeroInstructions[prefix])++prefix;
        unsigned sqrtCount=0,divCount=0,madCount=0;
        for(const auto& op:ops) {
            sqrtCount+=op.compare(0,5,"sqrt ")==0;
            divCount+=op.compare(0,4,"div ")==0;
            madCount+=op.compare(0,4,"mad ")==0 || op.compare(0,8,"mad_sat ")==0;
        }
        dump(compiled,directory+"/"+name+"-mask"+std::to_string(mask)+".asm");
        std::cout<<"INFO observerExportMaskAudit variant="<<name<<" mask="<<mask
            <<" instructionCount="<<ops.size()<<" zeroInstructionCount="<<zeroInstructions.size()
            <<" exactOperandPrefixToZero="<<prefix<<" wholeStreamExactToZero="<<(stream(compiled)==stream(zeroAssembly))
            <<" sqrtCount="<<sqrtCount<<" divCount="<<divCount<<" madCount="<<madCount
            <<" stores="<<stores<<" atomics="<<atomics<<" originalMrtSourceUntouched=1"
            <<" gpuSubmitted=0 stageAdmissionAttempted=0 liveCauseProven=0\n";
        ++cases;
    }
    return cases;
}
#endif
int main(int argc,char** argv) {
    using namespace firedodo_native;
    require(argc==2,"output directory required");const std::string directory=argv[1];
    const D3D_SHADER_MACRO color[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO observer[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{"WATER_REFRACTION","1"},{nullptr,nullptr}};
    const auto original=assembly(nativeWaterShader(),color);
    dump(original,directory+"/original.asm");
    unsigned variants=0;
#ifdef FIREDODO_WATER_OBSERVER_EXPORT_MASK_AUDIT
    unsigned exportVariants=0,exportSourceNegatives=0;
#endif
#ifdef FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST
    const unsigned auditCounts[]={1u,4u,7u};
    unsigned colorVariants=0,afterCallSameStream=0,preciseSameStream=0;
    unsigned colorSourceNegatives=0;
#else
    const unsigned auditCounts[]={1u,7u};
#endif
    for(unsigned height:{1748u,1749u})for(bool active:{false,true}) {
        std::string frame,buffered;
        require(waterNormalFrameSource(nativeWaterShader(),2042,height,128,7,active,false,frame),"frame source");
        const auto anchor=assembly(frame,color);
        const std::string stem=std::to_string(height)+(active?"-row":"-original");
        dump(anchor,directory+"/"+stem+"-anchor.asm");
        if(!active)require(stream(anchor)==stream(original),"inactive whole instruction/declaration stream exact");
        for(unsigned count:auditCounts) {
            require(waterBufferedRefractionObserverSource(frame.c_str(),2042,height,128,7,count,buffered),"buffered source");
            const auto name=stem+"-buffer"+std::to_string(count);
            dump(assembly(buffered,observer),directory+"/"+name+".asm");
#ifdef FIREDODO_WATER_OBSERVER_EXPORT_MASK_AUDIT
            if(exportSourceNegatives==0) {
                const std::array<std::string,9> markers{{
                    "waterStageRecords[stageSlot].reference=refractionReference;\n",
                    "waterStageRecords[stageSlot].warp=refractionWarp;\n",
                    "waterStageRecords[stageSlot].depth=refractionDepth;\n",
                    "waterStageRecords[stageSlot].guard=refractionFadeGuard;\n",
                    "waterStageRecords[stageSlot].dispersion=refractionDispersion;\n",
                    "#ifdef WATER_REFRACTION\nuint2 stagePixel=",
                    "InterlockedAdd(waterStageRecords[stageSlot].metadata.x,1u,previousStageWriter);",
                    "waterStageRecords[stageSlot].metadata.yzw=uint3(stageRequest.zw,0x57425246u);",
                    "#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n"}};
                for(const auto& marker:markers)for(bool duplicate:{false,true}) {
                    auto broken=buffered;const auto at=broken.find(marker);require(at!=std::string::npos,"mask negative marker");
                    if(duplicate)broken.insert(at,marker);else broken.erase(at,marker.size());
                    const auto immutable=broken;
                    require(!firedodo_native_test::observerExportMaskSource(broken,1) && broken==immutable,"malformed export mask source atomically rejected");
                    ++exportSourceNegatives;
                }
                for(unsigned bad:{32u,UINT_MAX}) {
                    auto broken=buffered;
                    require(!firedodo_native_test::observerExportMaskSource(broken,bad) && broken==buffered,"unknown export mask rejected");
                    ++exportSourceNegatives;
                }
                for(unsigned mask=0;mask<31;++mask) {
                    auto broken=buffered;require(firedodo_native_test::observerExportMaskSource(broken,mask),"mask first application");
                    const auto immutable=broken;
                    require(!firedodo_native_test::observerExportMaskSource(broken,mask) && broken==immutable,"partial mask reapplication rejected");
                    ++exportSourceNegatives;
                }
            }
            exportVariants+=exportMaskAudit(buffered,observer,directory,name);
#endif
#ifdef FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST
            const auto controlStream=stream(assembly(buffered,observer));
            if(colorSourceNegatives==0) {
                const std::string clamp="refractionReference.zw=clamp(screenUv+waveRaw.xy*3*refScale/max(sqrt(distanceToEye),1)*2,0,.999);\n";
                const std::string call="                distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade);";
                for(unsigned policy:{1u,2u})for(const auto& marker:{clamp,call})for(bool duplicate:{false,true}) {
                    auto broken=buffered;const auto at=broken.find(marker);require(at!=std::string::npos,"color negative marker");
                    if(duplicate)broken.insert(at,marker);else broken.erase(at,marker.size());
                    const auto immutable=broken;firedodo_native_test::observerColorStressPolicy=policy;
                    require(!firedodo_native_test::observerColorStressTransform(broken,true,true) && broken==immutable,"color malformed source rejected without mutation");
                    ++colorSourceNegatives;
                }
                auto invalid=buffered;firedodo_native_test::observerColorStressPolicy=3;
                require(!firedodo_native_test::observerColorStressTransform(invalid,true,true) && invalid==buffered,"color unknown selector rejected");
                ++colorSourceNegatives;
                for(bool refraction:{false,true})for(bool isBuffered:{false,true})if(!refraction || !isBuffered) {
                    auto inactive=buffered;require(firedodo_native_test::observerColorStressTransform(inactive,refraction,isBuffered) && inactive==buffered,"color nonobserver source unchanged");
                }
            }
            for(unsigned policy=0;policy<3;++policy) {
                firedodo_native_test::observerColorStressPolicy=policy;
                auto candidate=buffered;
                require(firedodo_native_test::observerColorStressTransform(candidate,true,true),"color source control");
                const auto disassembly=assembly(candidate,observer);
                const bool same=stream(disassembly)==controlStream;
                if(policy==0)require(same,"unmodified color control stream exact");
                if(policy==1)afterCallSameStream+=same;
                if(policy==2)preciseSameStream+=same;
                dump(disassembly,directory+"/"+name+"-color"+std::to_string(policy)+".asm");
                std::cout<<"INFO observerColorAudit height="<<height<<" active="<<active<<" count="<<count<<" policy="<<policy
                    <<" wholeInstructionDeclarationStreamExact="<<same<<" driverCodeInspected=0 liveCauseProven=0 productionAccepted=0\n";
                ++colorVariants;
            }
            firedodo_native_test::observerColorStressPolicy=0;
#endif
            // Remove only the selected-record export block. All original MRTs
            // stay live; any observer calculations now dead can be eliminated.
            // Retain the early-depth declaration to isolate it independently.
            auto dead=buffered;
            const std::string start="#ifdef WATER_REFRACTION\nuint2 stagePixel=";
            const auto at=dead.find(start);require(at!=std::string::npos,"export start unique");
            require(dead.find(start,at+start.size())==std::string::npos,"export start not duplicated");
            const auto end=dead.find("\n#endif\n",at);require(end!=std::string::npos,"export end");
            dead.erase(at,end+8-at);
            auto runtimeEarly=buffered;
            require(waterObserverCompileControlSource(runtimeEarly,WaterObserverCompileControl::DeadExportEarly) &&
                runtimeEarly==dead,"runtime early control exact source identity to independent audit");
            dump(assembly(dead,observer),directory+"/"+name+"-dead-export.asm");
            const std::string early="#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n";
            const auto earlyAt=dead.find(early);require(earlyAt!=std::string::npos,"early-depth unique");
            require(dead.find(early,earlyAt+early.size())==std::string::npos,"early-depth not duplicated");
            dead.erase(earlyAt,early.size());
            auto runtimeNoEarly=buffered;
            require(waterObserverCompileControlSource(runtimeNoEarly,WaterObserverCompileControl::DeadExportNoEarly) &&
                runtimeNoEarly==dead,"runtime no-early control exact source identity to independent audit");
            const auto noExport=assembly(dead,observer);
            require(stream(noExport)==stream(anchor),"dead observer without early flag retains whole instruction/declaration stream");
            dump(noExport,directory+"/"+name+"-dead-export-noearly.asm");
            ++variants;
        }
    }
    std::cout<<"PASS observerNormalAuditCompile=1 variants="<<variants
        <<" heightParities=2 activeModes=2 requestCounts="<<sizeof(auditCounts)/sizeof(*auditCounts)<<" inactiveAnchorWholeStreamExact=1"
        <<" deadExportNoEarlyWholeStreamExact=1 compileFlags=strictness"
        <<" syntheticDraw=7 syntheticGlobalBase=128 deviceCreated=0 gpuSubmitted=0"
        <<" actualFrameReplay=0 liveCauseProven=0 productionSourceUntouched=1\n";
#ifdef FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST
    std::cout<<"PASS observerColorAuditCompile=1 variants="<<colorVariants<<" afterCallSameStream="<<afterCallSameStream
        <<" preciseSameStream="<<preciseSameStream<<" rejectedSourceMutations="<<colorSourceNegatives<<" compileFlags=strictness opcodeRegisterOperandsNotNormalized=1"
        <<" deviceCreated=0 gpuSubmitted=0 actualFrameReplay=0 liveCauseProven=0 productionAccepted=0\n";
#endif
#ifdef FIREDODO_WATER_OBSERVER_EXPORT_MASK_AUDIT
    std::cout<<"PASS observerExportMaskAuditCompile=1 variants="<<exportVariants<<" masks=32 fields=5 sourceNegatives="<<exportSourceNegatives
        <<" fullMaskSourceAndStreamExact=1 allRecordOffsetsPreserved=1 originalMrtSourceUntouched=1 compileFlags=strictness"
        <<" deviceCreated=0 gpuSubmitted=0 stageAdmissionAttempted=0 actualFrameReplay=0 liveCauseProven=0 productionAccepted=0\n";
#endif
}
