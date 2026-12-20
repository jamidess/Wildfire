// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_water_refraction_projection_probe.h"
#include "../firedodo_water_shared_depth_probe.h"
#include <cstdlib>
#include <iostream>
#include <limits>
static void require(bool ok,const char* text){if(!ok){std::cerr<<"FAIL "<<text<<'\n';std::exit(1);}}
int main(){
    using namespace firedodo_native;
    WaterRefractionProjectionObservation good;
    good.stage=WaterRefractionProjectionStage::Accepted;
    good.originalBodyExact=true;
    good.baseReplay={WaterRefractionReplayStage::Accepted,6};good.bodyReplay=good.baseReplay;
    good.originalGL.complete=good.originalGL.colorExact=good.complete=true;
    good.originalGL.packet={{{.1f,.2f,.3f,.4f},{.3f,.4f,.3f,.4f},
        {1,-3,1,-3},{-2,1,1,1},{.3f,.4f,.3f,.4f}}};
    good.originalNative=good.originalGL.packet;good.originalNative[3][3]=2;
    good.bodyComparison=compareWaterBodyReplay(good.originalGL,good.originalGL);
    good.matrix={{1,0,0,0,0,1,0,0,0,0,.125f,-3.125f,0,0,0,1}};
    require(makeWaterRefractionProjectionInputs(good.originalGL.packet,good.originalNative,good.inputs),"equal-depth guard input control");
    require(good.inputs==WaterProjectionInputs{{{.1f,.2f,1,1},{.3f,.4f,1,1},{.3f,.4f,1,1}}},"reference/gl-warp/native-warp roles exact");
    for(auto& sample:good.samples)sample={1,-3,1,-3};
    require(good.valid() && waterRefractionProjectionNativeExact(good,good.matrix,good.samples),"positive exact context gate");
    unsigned rejected=0;const auto reject=[&](const WaterRefractionProjectionObservation& bad){
        require(!waterRefractionProjectionNativeExact(bad,good.matrix,good.samples),"fail closed projection policy");++rejected;};
    require(good.bodyComparison.exact() && good.bodyComparison.packetComponentExactBits==1048575,
        "v16 exact body comparison all twenty lanes");
    for(unsigned plane=0;plane<5;++plane)for(unsigned lane=0;lane<4;++lane){
        auto changed=good.originalGL;changed.packet[plane][lane]=std::nextafter(changed.packet[plane][lane],0.f);
        if(!validWaterRefractionPacket(changed.packet))changed.packet[plane][lane]=std::nextafter(good.originalGL.packet[plane][lane],INFINITY);
        if(plane==3 && lane==3)changed.packet[plane][lane]=2;
        const auto comparison=compareWaterBodyReplay(good.originalGL,changed);
        if(validWaterRefractionPacket(changed.packet))require(comparison.valid() && comparison.evaluated &&
            comparison.storageExact && comparison.originalColorExact && !comparison.exact() &&
            comparison.packetPlaneExactBits==(31u^(1u<<plane)) &&
            comparison.packetComponentExactBits==(1048575u^(1u<<(4*plane+lane))),"v16 changed lane maps to exact plane/component masks");
        else require(comparison.valid() && !comparison.evaluated,"v16 invalid packet exposes no comparison");
        auto mutated=good;mutated.bodyComparison=comparison;reject(mutated);
    }
    for(unsigned field=0;field<7;++field){auto mutated=good;
        switch(field){case 0:mutated.bodyComparison.evaluated=false;break;case 1:mutated.bodyComparison.storageExact=false;break;
        case 2:mutated.bodyComparison.originalColorExact=false;break;case 3:mutated.bodyComparison.packetPlaneExactBits=30;break;
        case 4:mutated.bodyComparison.packetComponentExactBits=1048574;break;
        case 5:mutated.bodyComparison.packetPlaneExactBits=32;break;case 6:mutated.bodyComparison.packetComponentExactBits=1048576;break;}
        reject(mutated);
    }
    auto changedBody=good.originalGL;changedBody.storageFormat=1;
    require(compareWaterBodyReplay(good.originalGL,changedBody).packetPlaneExactBits==31 &&
        !compareWaterBodyReplay(good.originalGL,changedBody).storageExact,"v16 storage-only failure distinct from packets");
    changedBody=good.originalGL;changedBody.originalColor[0]=std::nextafter(changedBody.originalColor[0],INFINITY);
    require(compareWaterBodyReplay(good.originalGL,changedBody).packetPlaneExactBits==31 &&
        !compareWaterBodyReplay(good.originalGL,changedBody).originalColorExact,"v16 original-color-only failure distinct from packets");
    changedBody=good.originalGL;changedBody.complete=false;
    require(!compareWaterBodyReplay(good.originalGL,changedBody).evaluated,"v16 incomplete comparison withheld");
    changedBody=good.originalGL;changedBody.packet[3][3]=std::nextafter(1.f,INFINITY);
    require(!compareWaterBodyReplay(good.originalGL,changedBody).evaluated,"v16 invalid categorical packet withheld");
    auto zeroBase=good.originalGL;zeroBase.packet[0][0]=0.f;changedBody=zeroBase;changedBody.packet[0][0]=-0.f;
    const auto zeroComparison=compareWaterBodyReplay(zeroBase,changedBody);
    require(zeroComparison.valid() && zeroComparison.evaluated && zeroComparison.packetPlaneExactBits==30 &&
        zeroComparison.packetComponentExactBits==1048574 && !zeroComparison.exact(),"v16 signed zero compared as bits, not float equality");
    for(unsigned field=0;field<4;++field){changedBody=good.originalGL;
        switch(field){case 0:changedBody.colorExact=false;break;case 1:changedBody.complete=false;break;
        case 2:changedBody.packet[0][0]=NAN;break;case 3:changedBody.packet[2][2]=2;break;}
        const auto comparison=compareWaterBodyReplay(good.originalGL,changedBody);
        require(comparison.valid() && !comparison.evaluated && !comparison.packetPlaneExactBits &&
            !comparison.packetComponentExactBits && !comparison.storageExact && !comparison.originalColorExact,
            "v16 incomplete/invalid body exposes zeroed status");
        require(!compareWaterBodyReplay(changedBody,good.originalGL).evaluated,"v16 invalid base also withheld");
    }
    auto bad=good;bad.complete=false;reject(bad);bad=good;bad.originalGL.complete=false;reject(bad);
    bad=good;bad.originalGL.colorExact=false;reject(bad);bad=good;bad.originalNative[3][3]=1;reject(bad);
    bad=good;bad.originalNative[2][2]=.5f;reject(bad);
    for(unsigned row=0;row<3;++row)for(unsigned c=0;c<4;++c){bad=good;bad.inputs[row][c]+=.125f;reject(bad);}
    for(unsigned c=0;c<16;++c){bad=good;bad.matrix[c]=std::nextafter(bad.matrix[c],INFINITY);reject(bad);}
    for(unsigned row=0;row<3;++row)for(unsigned c=0;c<4;++c){bad=good;
        bad.samples[row][c]=std::numeric_limits<float>::quiet_NaN();reject(bad);}
    bad=good;bad.samples[0][3]=std::nextafter(-3.f,INFINITY);reject(bad);
    bad=good;bad.samples[1][3]=std::nextafter(-3.f,INFINITY);reject(bad);
    bad=good;bad.samples[2][2]=0;reject(bad);bad=good;bad.samples[2][0]=1.01f;reject(bad);
    auto native=good.samples;native[2][3]=std::nextafter(-3.f,INFINITY);
    require(!waterRefractionProjectionNativeExact(good,good.matrix,native),"native own-context Z differs");++rejected;
    native=good.samples;native[2][2]=0;
    require(!waterRefractionProjectionNativeExact(good,good.matrix,native),"invalid native projection samples");++rejected;
    WaterProjectionInputs output=good.inputs;auto gl=good.originalGL.packet;auto n=good.originalNative;
    gl[2][2]=0.f;n[2][2]=-0.f;
    require(!makeWaterRefractionProjectionInputs(gl,n,output) && output==WaterProjectionInputs{},"signed-zero depth is not bit agreement");++rejected;
    auto opposite=good;opposite.originalGL.packet[3][3]=2;opposite.originalNative[3][3]=1;
    require(makeWaterRefractionProjectionInputs(opposite.originalGL.packet,opposite.originalNative,output),"both guard directions admitted without fitting");
    auto sameGuard=good;sameGuard.originalNative[3][3]=1;
    sameGuard.originalNative[2][3]=std::nextafter(-3.f,INFINITY);
    require(makeWaterRefractionProjectionInputs(sameGuard.originalGL.packet,sameGuard.originalNative,sameGuard.inputs) &&
        sameGuard.valid(),"equal guard and one-ULP reconstructed Z difference admitted without tolerance");
    native=good.samples;native[2][3]=sameGuard.originalNative[2][3];
    require(waterRefractionProjectionNativeExact(sameGuard,sameGuard.matrix,native),"equal-guard witness retains native own-Z gate");
    require(!waterRefractionProjectionNativeExact(sameGuard,sameGuard.matrix,good.samples),"equal-guard witness cannot waive native own-Z");++rejected;
    sameGuard.originalNative[2][2]=std::nextafter(1.f,0.f);
    output=good.inputs;
    require(!makeWaterRefractionProjectionInputs(sameGuard.originalGL.packet,sameGuard.originalNative,output) &&
        output==WaterProjectionInputs{},"different depth remains ineligible even with Z discrepancy");++rejected;
    sameGuard=good;sameGuard.originalNative[3][3]=1;sameGuard.originalNative[2][1]=std::nextafter(-3.f,INFINITY);
    require(!makeWaterRefractionProjectionInputs(sameGuard.originalGL.packet,sameGuard.originalNative,output),
        "reference-only difference does not change warped-depth selection");++rejected;
    bad=good;bad.originalBodyExact=false;reject(bad);
    for(unsigned i=0;i<11;++i){const auto stage=static_cast<WaterRefractionReplayStage>(i);
        require(std::strcmp(waterRefractionReplayStageName(stage),"invalid-stage")!=0,"all replay subchecks named");
        if(stage!=WaterRefractionReplayStage::Accepted){bad=good;bad.baseReplay.stage=stage;reject(bad);
            bad=good;bad.bodyReplay.stage=stage;reject(bad);}}
    for(unsigned count=0;count<=7;++count)if(count!=6){bad=good;bad.baseReplay.draws=count;reject(bad);
        bad=good;bad.bodyReplay.draws=count;reject(bad);}
    require(std::strcmp(waterRefractionReplayStageName(static_cast<WaterRefractionReplayStage>(255)),"invalid-stage")==0,
        "unknown replay subcheck not accepted");
    for(unsigned i=0;i<20;++i){const auto stage=static_cast<WaterRefractionProjectionStage>(i);
        require(std::strcmp(waterRefractionProjectionStageName(stage),"invalid-stage")!=0,"all rejection stages have bounded names");
        if(stage!=WaterRefractionProjectionStage::Accepted){bad=good;bad.stage=stage;reject(bad);}}
    require(std::strcmp(waterRefractionProjectionStageName(static_cast<WaterRefractionProjectionStage>(255)),"invalid-stage")==0,
        "unknown status cannot masquerade as accepted");
    auto audit=good;audit.replayOnly=true;audit.complete=false;
    audit.stage=WaterRefractionProjectionStage::BodyAuditAccepted;
    audit.inputs={};audit.samples={};audit.matrix={};audit.originalNative[2][2]=.5f;
    require(audit.validBodyAudit() && audit.bodyReplayExact(),"independent audit accepts unequal depths");
    reject(audit);
    audit.originalNative=audit.originalGL.packet;
    require(audit.validBodyAudit(),"independent audit accepts non-discrepant packet");reject(audit);
    const auto goodAudit=audit;
    for(unsigned field=0;field<9;++field){audit=goodAudit;
        switch(field){case 0:audit.originalBodyExact=false;break;case 1:audit.baseReplay.draws=5;break;
        case 2:audit.bodyReplay.stage=WaterRefractionReplayStage::StoredColorMismatch;break;
        case 3:audit.complete=true;break;case 4:audit.inputs[0][0]=.5f;break;
        case 5:audit.samples[0][0]=.5f;break;case 6:audit.matrix[0]=1;break;
        case 7:audit.originalGL.colorExact=false;break;case 8:audit.originalNative[2][2]=2;break;}
        require(!audit.validBodyAudit(),"invalid independent body audit rejected");reject(audit);}
    for(const auto stage:{WaterRefractionProjectionStage::ReferenceZMismatch,WaterRefractionProjectionStage::WarpedZMismatch,
        WaterRefractionProjectionStage::MatrixUnavailable,WaterRefractionProjectionStage::BodyNdcMismatch}){
        bad=good;bad.stage=stage;bad.complete=false;
        require(bad.bodyReplayExact() && !bad.validBodyAudit(),"body-only success retained after strict arithmetic failure");reject(bad);}
    bad=good;bad.replayOnly=true;reject(bad);
    WaterBodyInstrumentationAudit ladder;
    require(ladder.valid() && !ladder.interpretable(),"unstarted isolation is valid status only");
    ladder.started=ladder.complete=true;ladder.cloneReady={true,true,true};
    for(auto& c:ladder.controls)c={WaterRefractionReplayStage::Accepted,1};
    require(ladder.valid() && ladder.interpretable(),"five finite exact color controls interpreted");
    for(unsigned i=0;i<5;++i)require(!ladder.controls[i].accepted() && ladder.controls[i].colorAccepted(),
        "one color pass never grants six-pass packet admission");
    auto altered=ladder;altered.controls[2].stage=WaterRefractionReplayStage::StoredColorMismatch;
    require(altered.valid() && altered.interpretable(),"finite variant difference is interpreted as difference, not accepted parity");
    for(unsigned i=0;i<5;++i){altered=ladder;altered.controls[i].draws=6;
        require(!altered.valid() && !altered.interpretable(),"color-only control cannot masquerade as packet replay");++rejected;
        altered=ladder;altered.controls[i].stage=WaterRefractionReplayStage::PacketInvalid;
        require(!altered.valid(),"packet-export status invalid in mode0 control");++rejected;
    }
    for(unsigned i:{0u,4u}){altered=ladder;altered.controls[i].stage=WaterRefractionReplayStage::StoredColorMismatch;
        require(!altered.interpretable(),"original base before and after must match");++rejected;}
    altered=ladder;altered.cloneReady[1]=false;require(!altered.valid(),"ready flag cannot disagree with drawn control");++rejected;
    bad=good;bad.stage=WaterRefractionProjectionStage::BodyReplayRejected;bad.instrumentation=ladder;
    reject(bad);require(!bad.bodyReplayExact() && !bad.validBodyAudit(),"isolation successes do not waive original body failure");
    WaterSharedDepthObservation shared;shared.originalGL=good.originalGL;shared.originalNative=good.originalNative;
    shared.literal.width=shared.literal.height=4;shared.literal.format=0x81a6;
    shared.literal.sampler={WaterSceneFilter::Point,WaterSceneAddress::Clamp,WaterSceneAddress::Clamp};
    require(makeWaterSharedDepthInputs(shared.originalGL.packet,shared.originalNative,4,4,shared.literal.sampler,shared.literal.inputs),"shared depth roles built");
    require(shared.literal.inputs[0][0]==.1f && shared.literal.inputs[1][0]==.3f && shared.literal.inputs[2][0]==.3f,"shared GL reference/GL warp/native warp roles");
    for(auto& row:shared.literal.samples)row={1,1,0,1};
    shared.literal.complete=shared.complete=true;shared.stage="accepted";shared.draws=4;
    shared.afterReplay={WaterRefractionReplayStage::Accepted,1};
    WaterSharedDepthEvidence evidence;WaterDepthSamples sharedNative=shared.literal.samples;
    const std::vector<float> uploaded(16,1);
    require(shared.valid() && waterSharedDepthEvidence(shared,sharedNative,uploaded,evidence) &&
        evidence.nativeOwnDepthExact && evidence.fetchCpuExact && evidence.apiSampleExactCount==3,"literal depth independent exact own-context/source gates");
    sharedNative[0][0]=.5f;
    require(waterSharedDepthEvidence(shared,sharedNative,uploaded,evidence) && evidence.apiSampleExactCount==2,
        "API sample disagreement measured without parity certification");
    sharedNative[2][0]=.5f;
    require(!waterSharedDepthEvidence(shared,sharedNative,uploaded,evidence) && !evidence.nativeOwnDepthExact,"native original own depth required");++rejected;
    sharedNative=shared.literal.samples;sharedNative[0][1]=.5f;
    require(!waterSharedDepthEvidence(shared,sharedNative,uploaded,evidence) && !evidence.fetchCpuExact,"native load must match actual uploaded texel");++rejected;
    for(unsigned field=0;field<8;++field){auto changed=shared;
        switch(field){case 0:changed.literal.inputs[1][0]=.5f;break;case 1:changed.literal.samples[0][0]=.5f;break;
        case 2:changed.literal.samples[1][0]=.5f;break;case 3:changed.afterReplay.draws=6;break;
        case 4:changed.draws=5;break;case 5:changed.complete=false;break;case 6:changed.literal.samples[0][3]=0;break;
        case 7:changed.originalGL.colorExact=false;break;}
        require(!changed.valid(),"shared depth policy fail closed");++rejected;
    }
    evidence.nativeOwnDepthExact=true;
    require(!waterSharedDepthEvidence(shared,shared.literal.samples,{},evidence) && !evidence.nativeOwnDepthExact,
        "missing upload clears previous evidence");++rejected;
    WaterDepthNeighborhood neighborhood;
    require(waterDepthNeighborhood(shared,shared.literal.samples,uploaded,neighborhood) &&
        neighborhood[0][0].localCount==4 && neighborhood[0][0].matchingLocalTexels==4 &&
        neighborhood[0][0].uniqueLocalMatch==std::array<unsigned,2>{},"repeated corner depths never certify selection");
    auto invalidShared=shared;invalidShared.originalGL.colorExact=false;
    require(!waterDepthNeighborhood(invalidShared,shared.literal.samples,uploaded,neighborhood) &&
        neighborhood[0][0].localCount==0,"failed shared gate clears all neighborhood witnesses");++rejected;
    auto invalidNative=shared.literal.samples;invalidNative[2][0]=.5f;
    require(!waterDepthNeighborhood(shared,invalidNative,uploaded,neighborhood),"neighborhood cannot waive native own context");++rejected;
    auto lateInvalid=uploaded;lateInvalid[10]=NAN;
    require(!waterDepthNeighborhood(shared,shared.literal.samples,lateInvalid,neighborhood) &&
        !neighborhood[0][0].localCount && !neighborhood[2][1].localCount,"late neighbor failure withholds every role transactionally");++rejected;
    const std::array<float,2> center={.375f,.375f};
    std::vector<float> gradient(16);for(unsigned i=0;i<16;++i)gradient[i]=float(i)/16;
    WaterDepthSelectionEvidence local;
    require(waterDepthSelectionEvidence(center,gradient[1],4,4,shared.literal.sampler,gradient,local) &&
        local.localCount==9 && local.expected==std::array<unsigned,2>{1,1} && !local.expectedMatches &&
        local.matchingLocalTexels==1 && local.uniqueLocalMatch==std::array<unsigned,2>{1,0},"unique local neighbor value, not global coordinate proof");
    require(waterDepthSelectionEvidence(center,gradient[5],4,4,shared.literal.sampler,gradient,local) &&
        local.expectedMatches && local.uniqueLocalMatch==std::array<unsigned,2>{1,1},"expected local match retained");
    require(waterDepthSelectionEvidence(center,1,4,4,shared.literal.sampler,gradient,local) &&
        !local.matchingLocalTexels && local.uniqueLocalMatch==std::array<unsigned,2>{},"absent depth remains no match");
    gradient[0]=gradient[1];
    require(waterDepthSelectionEvidence(center,gradient[1],4,4,shared.literal.sampler,gradient,local) &&
        local.matchingLocalTexels==2 && local.uniqueLocalMatch==std::array<unsigned,2>{},"duplicate local matches withheld");
    for(const auto address:{WaterSceneAddress::Clamp,WaterSceneAddress::Repeat,WaterSceneAddress::Mirror}){
        const WaterSceneSampler sampler={WaterSceneFilter::Point,address,address};
        require(waterDepthSelectionEvidence({0,0},0,4,4,sampler,gradient,local) &&
            local.localCount==(address==WaterSceneAddress::Repeat?9u:4u),"addressed neighborhood deduplicates edge texels");
        const std::vector<float> one(1,.5f);
        require(waterDepthSelectionEvidence({0,0},.5f,1,1,sampler,one,local) && local.localCount==1 &&
            local.matchingLocalTexels==1,"single texel counted once for all wraps");
    }
    for(unsigned field=0;field<7;++field){auto source=gradient;auto sampler=shared.literal.sampler;auto uv=center;float value=.5f;
        switch(field){case 0:source.clear();break;case 1:source[0]=NAN;break;case 2:source[0]=1.01f;break;
        case 3:sampler.filter=WaterSceneFilter::Linear;break;case 4:sampler.u=static_cast<WaterSceneAddress>(255);break;
        case 5:uv[0]=INFINITY;break;case 6:value=NAN;break;}
        local.localCount=9;
        require(!waterDepthSelectionEvidence(uv,value,4,4,sampler,source,local) && !local.localCount &&
            !local.matchingLocalTexels,"invalid local data clears stale values");++rejected;
    }
    std::cout<<"[PASS] RefractionProjectionPolicy localNeighborhood=1 additionalGPUCalls=0 selectionCertified=0 rejected="<<rejected
        <<" colorIsolationBound=5 colorOnlyNotPacketAdmission=1 independentBodyAudit=1 noProjectionAdmission=1 statusGate=1 bothGuardDirections=1 sameGuardZDifference=1 sameDepthBits=1 exactInputRoles=1 matrixBits=1 glOwnZ=1 nativeOwnZ=1 productionAccepted=0 parityCertified=0\n";
}
