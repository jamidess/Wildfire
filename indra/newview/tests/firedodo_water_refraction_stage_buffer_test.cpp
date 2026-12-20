// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_water_refraction_stage_buffer.h"
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_water_normal_frame_measure.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool good,const char* message) { if(!good){std::cerr<<"FAIL "<<message<<'\n';std::exit(1);} }
static Microsoft::WRL::ComPtr<ID3DBlob> compile(const std::string& text,const D3D_SHADER_MACRO* macros,bool vertex=false) {
    Microsoft::WRL::ComPtr<ID3DBlob> code,error;
    const auto hr=D3DCompile(text.data(),text.size(),"buffered-observer-test",macros,nullptr,vertex?"vs":"ps",vertex?"vs_5_0":"ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if(FAILED(hr)&&error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"compile exact compiler policy");return code;
}
int main() {
    using namespace firedodo_native;
    WaterNormalFrame packet;packet.identity={1,2,3,4};packet.width=3;packet.height=5;
    packet.drawPrimitives={{{0,2}},{{2,3}}};packet.pixels.resize(15);
    for(auto& p:packet.pixels)for(auto& wave:p.samples)wave[3]=1;
    packet.pixels[1].owner={{0,0,1,0}};packet.pixels[9].owner={{4,1,1,0}};
    WaterRefractionStageRequests requests={{{{1,0,0,0}}},{{{0,3,4,1}}},{{{1,0,0,0}}}};
    require(waterRefractionStageRequestsValid(packet,requests),"bottom-row two owners and duplicate role valid");
    unsigned negatives=0;
    for(unsigned mutation=0;mutation<8;++mutation) {
        auto bad=requests;auto invalidPacket=packet;
        if(mutation==0)bad.clear();
        if(mutation==1)bad.resize(8,bad[0]);
        if(mutation==2)bad[0].pixelOwner[0]=3;
        if(mutation==3)bad[0].pixelOwner[1]=5;
        if(mutation==4)bad[0].pixelOwner[2]=1;
        if(mutation==5)bad[0].pixelOwner[3]=1;
        if(mutation==6)bad[0].pixelOwner={{0,0,0,0}};
        if(mutation==7)invalidPacket.pixels[1].owner[3]=1;
        require(!waterRefractionStageRequestsValid(invalidPacket,bad),"malformed request rejected");++negatives;
    }
    WaterRefractionStageRecords records{};
    for(unsigned n=0;n<requests.size();++n)records[n].metadata={{1,requests[n].pixelOwner[2],requests[n].pixelOwner[3],0x57425246u}};
    require(waterRefractionStageRecordsValid(requests,records),"exact write count and role owners");
    for(unsigned mutation=0;mutation<8;++mutation) {
        auto bad=records;
        if(mutation==0)bad[0].metadata[0]=0;
        if(mutation==1)bad[0].metadata[0]=2;
        if(mutation==2)bad[0].metadata[1]^=1;
        if(mutation==3)bad[0].metadata[2]^=1;
        if(mutation==4)bad[0].metadata[3]^=1;
        if(mutation==5)bad[0].stages[4][3]=std::numeric_limits<float>::infinity();
        if(mutation==6)bad[6].metadata[0]=1;
        if(mutation==7)bad[6].stages[0][0]=-0.f;
        require(!waterRefractionStageRecordsValid(requests,bad),"missing/duplicate/stale/nonfinite/unrequested output rejected");++negatives;
    }
    const D3D_SHADER_MACRO color[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO observer[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{"WATER_REFRACTION","1"},{nullptr,nullptr}};
    unsigned variants=0,identities=0;
    for(unsigned height:{1748u,1749u})for(unsigned count:{1u,7u})for(unsigned mode=0;mode<3;++mode) {
        std::string frame,buffered;
        require(waterNormalFrameSource(nativeWaterShader(),2042,height,128,7,mode!=0,mode==2,frame) &&
            waterBufferedRefractionObserverSource(frame.c_str(),2042,height,128,7,count,buffered),"bounded source");
        compile(buffered,observer);++variants;
        for(bool vertex:{false,true}) {
            const auto a=compile(frame,color,vertex),b=compile(buffered,color,vertex);
            require(a->GetBufferSize()==b->GetBufferSize() && !std::memcmp(a->GetBufferPointer(),b->GetBufferPointer(),a->GetBufferSize()),"nonobserver frame VS/PS byte exact");++identities;
        }
        std::string rejected="dirty";
        require(!waterBufferedRefractionObserverSource(buffered.c_str(),2042,height,128,7,count,rejected) && rejected.empty(),"reapplication atomic rejection");
    }
    std::string frame,result;
    require(waterNormalFrameSource(nativeWaterShader(),3,5,0,0,true,false,frame),"small source");
    for(unsigned count:{0u,8u})require(!waterBufferedRefractionObserverSource(frame.c_str(),3,5,0,0,count,result) && result.empty(),"count bounds");
    require(!waterBufferedRefractionObserverSource(nullptr,3,5,0,0,1,result) && result.empty(),"null source");
    for(const char* marker:{"PSOut ps(VSOut input","    output.termRefraction=refractionReference;","    output.normal=float4(n.xy/f+.5,0,.34);"}) {
        auto missing=frame;missing.erase(missing.find(marker),std::strlen(marker));
        require(!waterBufferedRefractionObserverSource(missing.c_str(),3,5,0,0,1,result) && result.empty(),"missing marker atomic");
        require(!waterBufferedRefractionObserverSource((frame+marker).c_str(),3,5,0,0,1,result) && result.empty(),"duplicate marker atomic");
    }
    WaterNormalFrameResult admitted;admitted.split=true;admitted.complete=true;admitted.covered=1;
    admitted.anchorsExact=admitted.candidateMeasured=admitted.fineMeasured=true;
    admitted.trace.complete=admitted.trace.exactDepth=admitted.fineTrace.complete=admitted.fineTrace.exactDepth=true;
    admitted.witnessesRequested=admitted.witnessSamplesExact=admitted.opticsRequested=true;
    admitted.refractionRequested=admitted.refractionMainExact=admitted.bufferedRefraction=true;
    admitted.refractionBufferReadPhaseBits=3;admitted.refractionMainPlaneBits={{15,15}};admitted.refractionMainReadPlaneBits={{15,15}};
    for(auto* phases:{admitted.phases.data(),admitted.witnessPhases.data(),admitted.refractionPhases.data()}) {
        const unsigned count=phases==admitted.phases.data()?21:phases==admitted.witnessPhases.data()?5:3;
        for(unsigned p=0;p<count;++p) { phases[p].hr=S_OK;phases[p].attempted=phases[p].retired=phases[p].retained=phases[p].readable=true;phases[p].exactPlanes=511; }
    }
    for(auto& drift:admitted.observerDrift)drift.complete=true;
    for(auto& drift:admitted.observerNormalDrift)drift.image.complete=true;
    admitted.witnessCount=1;auto& witness=admitted.witnesses[0];witness.owner[2]=1;
    for(auto& wave:witness.waves)wave.accepted=true;
    witness.optics.colorsAnchored=true;witness.optics.readPlanes=31;
    witness.refraction.colorsAnchored=true;witness.refraction.readPlanes=31;
    witness.refraction.original[3][3]=witness.refraction.candidate[3][3]=1;
    require(admitted.invariantsAccepted(),"synthetic full buffered result accepted only with all original gates");
    auto valueControlled=admitted;valueControlled.valueMaskControlsRequested=true;
    require(!valueControlled.invariantsAccepted() && !valueControlled.refractionAccepted(),
        "missing requested value controls cannot be agreement or stage admission");
    valueControlled.valueMasks.requested=valueControlled.valueMasks.complete=true;
    valueControlled.valueMasks.completed=16;valueControlled.valueMasks.observations.resize(16);
    for(auto& o:valueControlled.valueMasks.observations)o.restore={S_OK,"retire",true,true,true,true,511};
    require(valueControlled.invariantsAccepted(),"value controls preserve independent original admission gates");
    unsigned valueRestoreNegatives=1;
    for(unsigned index=0;index<16;++index)for(unsigned plane=0;plane<9;++plane) {
        auto bad=valueControlled;bad.valueMasks.observations[index].restore.originalNineBits^=1u<<plane;
        require(!bad.invariantsAccepted() && !bad.refractionAccepted(),"every supplemental value restore plane mandatory");++valueRestoreNegatives;
    }
    auto incompleteValues=valueControlled;incompleteValues.valueMasks.completed=15;
    require(!incompleteValues.invariantsAccepted() && !incompleteValues.refractionAccepted(),"partial value sequence never accepted");++valueRestoreNegatives;
    std::cout<<"PASS observerValueRestoreCpu=1 rejectedMutations="<<valueRestoreNegatives<<" stageAdmissionUnchanged=1 productionAccepted=0\n";
    auto controlled=admitted;controlled.observerControlsRequested=true;
    require(!controlled.invariantsAccepted() && !controlled.refractionAccepted(),"missing supplemental original restore rejected");
    controlled.observerControlPhases[3]=admitted.refractionPhases[2];
    require(controlled.invariantsAccepted(),"supplemental controls never replace original admission");
    for(unsigned plane=0;plane<9;++plane) {
        auto bad=controlled;bad.observerControlPhases[3].exactPlanes&=~(1u<<plane);
        require(!bad.invariantsAccepted() && !bad.refractionAccepted(),"supplemental final nine exact mandatory");
    }
    unsigned sourceNegatives=0;
    auto rowControlled=controlled;rowControlled.rowObserverControlsRequested=true;
    require(!rowControlled.invariantsAccepted() && !rowControlled.refractionAccepted(),"missing ROW supplemental restore rejected");
    rowControlled.rowObserverControlPhases[3]=admitted.refractionPhases[2];
    require(rowControlled.invariantsAccepted(),"ROW observations cannot replace original admission");
    for(unsigned plane=0;plane<9;++plane) {
        auto bad=rowControlled;bad.rowObserverControlPhases[3].exactPlanes&=~(1u<<plane);
        require(!bad.invariantsAccepted() && !bad.refractionAccepted(),"ROW supplemental nine-plane restore mandatory");
    }
    std::cout<<"PASS rowObserverRestoreCpu=1 rejectedMutations=10 productionAccepted=0\n";
    const auto restored=admitted.refractionPhases[2];
    auto rejectedOriginal=restored;rejectedOriginal.exactPlanes=350;
    auto rowColor=restored;rowColor.exactPlanes=8; // not required to match ORIGINAL
    require(waterRowObserverColorControlsEligible(rowColor,true,rejectedOriginal,restored,restored,false,false),
        "independent ROW colors allowed after safe ORIGINAL main rejection, never stage admission");
    unsigned independentNegatives=0;
    for(unsigned state=0;state<4;++state)for(unsigned mutation=0;mutation<5;++mutation) {
        std::array<WaterNormalFramePhase,4> phases{{rowColor,rejectedOriginal,restored,restored}};
        auto& bad=phases[state];
        if(mutation==0)bad.attempted=false;
        if(mutation==1)bad.hr=E_FAIL;
        if(mutation==2)bad.retired=false;
        if(mutation==3)bad.retained=false;
        if(mutation==4)bad.readable=false;
        require(!waterRowObserverColorControlsEligible(phases[0],true,phases[1],phases[2],phases[3],false,false),
            "unsafe prerequisite never opens independent ROW colors");++independentNegatives;
    }
    for(unsigned restore=0;restore<2;++restore)for(unsigned plane=0;plane<9;++plane) {
        auto a=restored,b=restored;(restore?b:a).exactPlanes&=~(1u<<plane);
        require(!waterRowObserverColorControlsEligible(rowColor,true,rejectedOriginal,a,b,false,false),
            "each intervening original restore bit mandatory");++independentNegatives;
    }
    for(unsigned mutation=0;mutation<3;++mutation) {
        require(!waterRowObserverColorControlsEligible(rowColor,mutation!=0,rejectedOriginal,restored,restored,mutation==1,mutation==2),
            "missing saved colors or in-flight work cannot open ROW controls");++independentNegatives;
    }
    std::cout<<"PASS independentRowEligibilityCpu=1 rejectedMutations="<<independentNegatives
        <<" originalMainRejectionAllowedForColorOnly=1 productionAccepted=0\n";
    require(waterBufferedRefractionObserverSource(frame.c_str(),3,5,0,0,1,result),"compile control fixture source");
    for(auto mode:{WaterObserverCompileControl::DeadExportEarly,WaterObserverCompileControl::DeadExportNoEarly}) {
        auto controlledSource=result;
        require(waterObserverCompileControlSource(controlledSource,mode),"compile control source accepted");
        require(controlledSource.find("uint2 stagePixel=")==std::string::npos &&
            controlledSource.find("output.normal=float4(n.xy/f+.5,0,.34);")!=std::string::npos,"no export but original normal retained");
        for(const std::string marker:{std::string("#ifdef WATER_REFRACTION\nuint2 stagePixel="),
            std::string("#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n")})for(bool duplicate:{false,true}) {
            auto broken=result;const auto at=broken.find(marker);require(at!=std::string::npos,"control marker present");
            if(duplicate)broken.insert(at,marker);else broken.erase(at,marker.size());
            const auto immutable=broken;
            require(!waterObserverCompileControlSource(broken,mode) && broken==immutable,"source controls atomic rejection");++sourceNegatives;
        }
        const auto immutable=controlledSource;
        require(!waterObserverCompileControlSource(controlledSource,mode) && controlledSource==immutable,"control reapplication rejected");++sourceNegatives;
    }
    auto invalidMode=result;
    require(!waterObserverCompileControlSource(invalidMode,static_cast<WaterObserverCompileControl>(4)) && invalidMode==result,"unknown control rejected");++sourceNegatives;
    auto literal=result,maskZero=result;
    require(waterObserverCompileControlSource(literal,WaterObserverCompileControl::ZeroExportEarly) &&
        waterObserverValueMaskSource(maskZero,0) && literal==maskZero && literal.find("uint2 stagePixel=")!=std::string::npos,
        "literal runtime control exact source to compile-only mask zero");
    unsigned literalNegatives=0;
    const std::array<std::string,9> literalMarkers{{
        "waterStageRecords[stageSlot].reference=refractionReference;\n",
        "waterStageRecords[stageSlot].warp=refractionWarp;\n",
        "waterStageRecords[stageSlot].depth=refractionDepth;\n",
        "waterStageRecords[stageSlot].guard=refractionFadeGuard;\n",
        "waterStageRecords[stageSlot].dispersion=refractionDispersion;\n",
        "#ifdef WATER_REFRACTION\nuint2 stagePixel=",
        "InterlockedAdd(waterStageRecords[stageSlot].metadata.x,1u,previousStageWriter);",
        "waterStageRecords[stageSlot].metadata.yzw=uint3(stageRequest.zw,0x57425246u);",
        "#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n"}};
    for(const auto& marker:literalMarkers)for(bool duplicate:{false,true}) {
        auto broken=result;const auto at=broken.find(marker);require(at!=std::string::npos,"literal negative marker");
        if(duplicate)broken.insert(at,marker);else broken.erase(at,marker.size());
        const auto immutable=broken;
        require(!waterObserverCompileControlSource(broken,WaterObserverCompileControl::ZeroExportEarly) && broken==immutable,
            "malformed runtime literal export atomically rejected");++literalNegatives;
    }
    for(unsigned mask=0;mask<31;++mask) {
        auto broken=result;require(waterObserverValueMaskSource(broken,mask),"compile-only partial mask");const auto immutable=broken;
        require(!waterObserverValueMaskSource(broken,mask) && broken==immutable,"partial mask reapplication rejected");++literalNegatives;
    }
    for(unsigned mask:{32u,UINT_MAX}) {
        auto broken=result;require(!waterObserverValueMaskSource(broken,mask) && broken==result,"unknown mask atomically rejected");++literalNegatives;
    }
    auto fullMask=result;require(waterObserverValueMaskSource(fullMask,31) && fullMask==result,"full mask source byte identical");
    std::cout<<"PASS observerCompileControlCpu=1 sourceNegatives="<<sourceNegatives<<" literalSourceNegatives="<<literalNegatives
        <<" supplementalRestoreNegatives=10 stageAdmissionUnchanged=1 productionAccepted=0\n";
    unsigned gateNegatives=0;
    for(unsigned phase=0;phase<2;++phase) {
        auto rejected=admitted;rejected.observerNormalDrift[phase].image.complete=false;
        require(!rejected.invariantsAccepted(),"missing normal observation cannot be agreement");++gateNegatives;
        rejected=admitted;rejected.observerNormalDrift[phase].image.rgbaBitChanged=1;
        require(!rejected.invariantsAccepted(),"normal drift cannot be admitted");++gateNegatives;
    }
    for(unsigned bits:{0u,1u,2u,4u,7u}) {
        auto rejected=admitted;rejected.refractionBufferReadPhaseBits=bits;
        require(!rejected.invariantsAccepted(),"both bounded buffer phase reads mandatory");++gateNegatives;
    }
    for(unsigned phase=0;phase<2;++phase)for(unsigned plane=0;plane<4;++plane) {
        auto rejected=admitted;rejected.refractionMainPlaneBits[phase]&=~(1u<<plane);
        require(!rejected.invariantsAccepted(),"each whole-image main plane exact, no tolerance");++gateNegatives;
    }
    for(unsigned plane=0;plane<9;++plane) {
        auto rejected=admitted;rejected.refractionPhases[2].exactPlanes&=~(1u<<plane);
        require(!rejected.invariantsAccepted(),"every original restoration plane exact");++gateNegatives;
    }
    std::cout<<"PASS refractionStageBufferCpu=1 requestRecordNegatives="<<negatives<<" gateNegatives="<<gateNegatives<<" compiledVariants="<<variants<<" nonobserverByteExact="<<identities<<" stages=5 capacity=7 outputBytes="<<sizeof(records)<<" runtimeReplay=0 productionAccepted=0\n";
}
