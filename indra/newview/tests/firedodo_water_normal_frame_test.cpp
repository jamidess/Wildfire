// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_water_normal_frame_control.h"
#include "../firedodo_water_normal_frame_witness.h"
#include <cstdlib>
#include <iostream>
#include <limits>
static void require(bool value,const char* text) {
    if(!value) { std::cerr<<text<<'\n';std::exit(1); }
}
int main() {
    using namespace firedodo_native;
    WaterNormalFrame frame; frame.identity={1,2,3,4};frame.width=3;frame.height=5;
    frame.drawPrimitives={{{0,2}},{{2,3}}};frame.pixels.resize(15);
    for(auto& pixel:frame.pixels)for(auto& wave:pixel.samples)wave[3]=1;
    frame.pixels[1].owner={{0,0,1,0}};frame.pixels[9].owner={{4,1,1,0}};
    require(frame.valid() && frame.matches(frame.identity,3,5),"finite owned odd-height packet admitted");
    unsigned rejected=0;
    for(unsigned mutation=0;mutation<18;++mutation) {
        auto bad=frame;
        switch(mutation) {
        case 0:bad.width=0;break;
        case 1:bad.height=4097;break;
        case 2:bad.pixels.pop_back();break;
        case 3:bad.identity.frame=0;break;
        case 4:bad.drawPrimitives.clear();break;
        case 5:bad.drawPrimitives[1][0]=1;break;
        case 6:bad.drawPrimitives[1][1]=0;break;
        case 7:bad.drawPrimitives[1][1]=~0u;break;
        case 8:bad.pixels[1].owner[2]=2;break;
        case 9:bad.pixels[1].owner[3]=1;break;
        case 10:bad.pixels[1].owner[1]=2;break;
        case 11:bad.pixels[1].owner[0]=2;break;
        case 12:bad.pixels[9].owner[0]=1;break;
        case 13:bad.pixels[0].owner[0]=1;break;
        case 14:bad.pixels[0].owner[1]=1;break;
        case 15:bad.pixels[0].samples[2][3]=0;break;
        case 16:bad.pixels[9].samples[0][1]=std::numeric_limits<float>::quiet_NaN();break;
        case 17:bad.pixels[9].samples[1][2]=std::numeric_limits<float>::infinity();break;
        }
        require(!bad.valid(),"malformed packet rejected before GPU upload");++rejected;
    }
    for(unsigned field=0;field<4;++field) {
        auto id=frame.identity;
        if(field==0)++id.frame;if(field==1)++id.epoch;if(field==2)++id.resource;if(field==3)++id.revision;
        require(!frame.matches(id,3,5),"each stale identity dimension rejected");++rejected;
    }
    require(!frame.matches(frame.identity,4,5) && !frame.matches(frame.identity,3,4),"stale odd/even extent rejected");
    const char* source="PSOut ps(VSOut input) { float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5; }";
    std::string text="dirty";
    require(waterNormalFrameSource(source,3,5,2,1,true,false,text) &&
        text.find("StructuredBuffer<WaterNormalFramePixel>")!=std::string::npos &&
        text.find("framePixel.x+(4u-framePixel.y)*3u")!=std::string::npos &&
        text.find("framePrimitive+2u")!=std::string::npos && text.find("packet.owner.y==1u")!=std::string::npos,
        "bottom-row pixel indexing, zero-based global/draw owner and private SRV source");
    require(waterNormalFrameSource(source,3,5,2,1,true,true,text) && text.find("packet.owner.y==2147483649u")!=std::string::npos,
        "wrong-owner negative keeps live buffer-dependent selection graph");
    require(!waterNormalFrameSource(nullptr,3,5,0,0,true,false,text) && text.empty(),"null source fails closed");
    require(!waterNormalFrameSource(source,4097,5,0,0,true,false,text) && text.empty(),"oversize source fails closed");
    require(!waterNormalFrameSource("missing",3,5,0,0,true,false,text) && text.empty(),"missing signature fails closed");
    auto duplicate=std::string(source)+source;
    require(!waterNormalFrameSource(duplicate.c_str(),3,5,0,0,true,false,text) && text.empty(),"ambiguous source fails closed");
    std::cout<<"[PASS] Normal frame packet: 22 malformed/stale mutations rejected, extent/owner/source/origin bounds, no production activation\n";
    require(rejected==22,"all negative mutations executed");
    std::array<float,4> implicit={{-.0f,.25f,.75f,1}},fine={{.5f,.125f,.5f,1}},transported=fine,row{};
    require(waterNormalRowSample(implicit,fine,transported,row) &&
        std::memcmp(implicit.data(),row.data(),sizeof(row))==0,"even row identity copies original bits despite fine differing");
    transported[1]=.625f;
    require(waterNormalRowSample(implicit,fine,transported,row) && row[1]==.75f &&
        std::memcmp(&implicit[0],&row[0],sizeof(float))==0 && row[2]==implicit[2],
        "odd correction adds ONLY transport-minus-fine; unchanged components preserve signed zero");
    transported[3]=0;
    require(!waterNormalRowSample(implicit,fine,transported,row),"unavailable row sample rejected");
    transported=fine;transported[1]=std::numeric_limits<float>::quiet_NaN();
    require(!waterNormalRowSample(implicit,fine,transported,row),"nonfinite row sample rejected");
    implicit[0]=std::numeric_limits<float>::max();fine[0]=-std::numeric_limits<float>::max();
    transported=fine;transported[0]=std::numeric_limits<float>::max();
    require(!waterNormalRowSample(implicit,fine,transported,row),"nonfinite additive row result rejected");
    std::cout<<"[PASS] Anchored row packet: exact even/signed-zero identity, odd delta only, unavailable/nonfinite/overflow rejection\n";
    WaterNormalWaveWitness witness;witness.uv={{.25f,.75f}};
    auto nativePixel=frame.pixels[1],finePixel=nativePixel,rowPixel=nativePixel;
    nativePixel.samples[0]={{.25f,.5f,.75f,1}};finePixel.samples[0]={{.5f,.5f,.5f,1}};
    const std::array<float,4> raw={{.5f,.75f,.5f,1}},uv={{.25f,.75f,1,1}},owner={{1,1,1,1}};
    rowPixel.samples[0]={{.25f,.75f,.75f,1}};
    require(waterNormalWitnessSample(witness,nativePixel.samples[0],finePixel.samples[0],raw,uv,owner,
        nativePixel,finePixel,rowPixel,0),"exact owner/UV/sample/recomputed-row witness admitted");
    for(unsigned mutation=0;mutation<10;++mutation) {
        auto n=nativePixel,f=finePixel,r=rowPixel;auto u=uv,o=owner,t=raw;auto w=witness;
        if(mutation==0)o[0]=2;if(mutation==1)o[1]=2;if(mutation==2)u[0]+=.125f;
        if(mutation==3)u[2]=0;if(mutation==4)u[3]=0;if(mutation==5)n.owner[2]=0;
        if(mutation==6)f.owner[1]=1;if(mutation==7)r.samples[0][0]+=.125f;
        if(mutation==8)t[1]=std::numeric_limits<float>::quiet_NaN();if(mutation==9)t[3]=0;
        require(!waterNormalWitnessSample(w,n.samples[0],f.samples[0],t,u,o,n,f,r,0) && !w.accepted,
            "wrong owner/UV/availability/row/nonfinite witness rejected");
    }
    require(!waterNormalWitnessSample(witness,nativePixel.samples[0],finePixel.samples[0],raw,uv,owner,
        nativePixel,finePixel,rowPixel,3),"out-of-range wave rejected");
    WaterFrameStageTrace trace;trace.complete=true;trace.newMismatchLocations=3;
    for(unsigned p=0;p<3;++p) { trace.largestNewMismatches[p].valid=true;trace.largestNewMismatches[p].x=1; }
    trace.candidateWorst=trace.baselineWorst=trace.largestRegressions[0]=trace.outsideMaskWorst=trace.largestNewMismatches[0];
    std::array<WaterNormalPixelWitness,7> selected{};
    require(selectWaterNormalWitnesses(trace,frame,selected)==7 && selected[0].quadInBounds==3 &&
        selected[0].quadOwners[1]==frame.pixels[1].owner && selected[0].rank==0 && selected[2].rank==2,
        "bounded seven roles; odd-height bottom row maps to partial D3D12 screen quad");
    trace.complete=false;require(selectWaterNormalWitnesses(trace,frame,selected)==0,"incomplete trace not witnessed");
    const unsigned extent=6;
    std::vector<float> before(extent*4,0),after(extent*4,0),base(extent*4,0),output(extent*4,0),depth(extent,.5f);
    for(unsigned p=0;p<extent;++p) {
        after[p*4]=1;base[p*4]=1;output[p*4]=1+float(p+1)*.003f;
        base[p*4+3]=output[p*4+3]=1;
    }
    base[4]=.5f; // Largest regression here is NOT a newly crossing mismatch.
    output[4]=2;
    require(makeWaterFramePairTrace(false,before,after,base,depth,output,depth,3,2,.002f,true,true,trace) &&
        trace.newMismatches==5 && trace.newMismatchLocations==3 && trace.largestNewMismatches[0].x==2 &&
        trace.largestNewMismatches[0].y==1 && trace.largestNewMismatches[2].x==0 &&
        trace.largestNewMismatches[2].y==1,"top three NEW mismatches exclude pre-existing largest regression");
    std::cout<<"[PASS] Bounded witnesses: exact samples, 11 invalid controls, seven roles, odd quad origin, fixed-mask new-mismatch selection\n";
    WaterFrameStagePixel opticsPoint;opticsPoint.valid=opticsPoint.baselineCovered=opticsPoint.candidateCovered=true;
    opticsPoint.baseline={{.2f,.3f,.4f,1}};opticsPoint.candidate={{.25f,.35f,.45f,1}};
    opticsPoint.baselineDepth=opticsPoint.candidateDepth=.5f;
    const std::array<std::array<float,4>,5> terms={{{{.25f,.5f,.75f,1}},{{.01f,.02f,.03f,.2f}},
        {{.1f,.1f,.1f,2}},{{.02f,.04f,.06f,.5f}},{{-.1f,.2f,.8f,.3f}}}};
    WaterNormalOpticsWitness optics;
    require(waterNormalOpticsAnchor(optics,opticsPoint,opticsPoint.baseline,opticsPoint.candidate,.5f,.5f),
        "original/candidate color and depth bit anchors admitted");
    for(unsigned plane=0;plane<5;++plane)require(waterNormalOpticsPlane(optics,plane,terms[plane],terms[plane]),
        "each finite original/candidate term read once");
    require(optics.accepted() && optics.exact(),"all five finite terms and invariant fade accepted");
    for(unsigned plane=0;plane<5;++plane) {
        auto bad=optics;bad.readPlanes&=~(1u<<plane);require(!bad.accepted(),"missing optics plane rejected");
        bad=optics;bad.candidate[plane][0]=std::numeric_limits<float>::quiet_NaN();
        require(!bad.accepted(),"nonfinite optics plane rejected");
    }
    for(unsigned mutation=0;mutation<8;++mutation) {
        WaterNormalOpticsWitness bad;auto point=opticsPoint;auto a=point.baseline,b=point.candidate;float d=.5f;
        if(mutation==0)point.valid=false;if(mutation==1)point.baselineCovered=false;
        if(mutation==2)a[0]+=.01f;if(mutation==3)b[0]+=.01f;if(mutation==4)d=.6f;
        if(mutation==5)d=std::numeric_limits<float>::infinity();if(mutation==6)b[3]=.5f;
        if(mutation==7)point.candidateDepth=.6f;
        require(!waterNormalOpticsAnchor(bad,point,a,b,.5f,d) && !bad.accepted(),
            "invalid point/original/candidate/depth/alpha anchor rejected");
    }
    auto badOptics=optics;
    require(!waterNormalOpticsPlane(badOptics,0,terms[0],terms[0]) && !badOptics.accepted(),"duplicate plane poisons witness");
    badOptics={};require(!waterNormalOpticsPlane(badOptics,5,terms[0],terms[0]),"out-of-range/unanchored term rejected");
    badOptics=optics;badOptics.candidate[0][3]=.5f;require(!badOptics.accepted(),"changed shoreline fade rejected");
    badOptics=optics;badOptics.candidate[1][3]=2;require(!badOptics.accepted(),"invalid Fresnel rejected");
    badOptics=optics;badOptics.candidate[2][3]=-1;require(!badOptics.accepted(),"invalid radiance factor rejected");
    badOptics=optics;badOptics.candidate[3][3]=2;require(!badOptics.accepted(),"invalid shadow factor rejected");
    badOptics=optics;
    require(!waterNormalOpticsAnchor(badOptics,opticsPoint,opticsPoint.baseline,opticsPoint.candidate,.5f,.5f) &&
        !badOptics.accepted(),"a witnessed original cannot be rebased");
    std::cout<<"[PASS] Read-only optics witnesses: five planes, exact color/depth anchors, 25 missing/nonfinite/identity/range/duplicate controls, no GPU passes added\n";
    const std::array<std::array<float,4>,5> stages={{{{.2f,.3f,.21f,.31f}},{{.21f,.31f,.21f,.31f}},
        {{.5f,3,.55f,1}},{{1,1,1,1}},{{.2108f,.3108f,.2092f,.3092f}}}};
    WaterNormalRefractionWitness refraction;refraction.colorsAnchored=true;
    for(unsigned plane=0;plane<5;++plane)require(waterNormalRefractionPlane(refraction,plane,stages[plane],stages[plane]),
        "five anchored finite refraction planes admitted");
    require(refraction.accepted() && refraction.exact(),"same original/ROW stages preserve even identity");
    auto switched=refraction;switched.candidate[3][3]=2;switched.candidate[2][3]=2;
    switched.candidate[1][2]=switched.candidate[0][0];switched.candidate[1][3]=switched.candidate[0][1];
    require(switched.accepted() && !switched.exact(),"odd guard switch observed, never forced to match original");
    for(unsigned mutation=0;mutation<22;++mutation) {
        auto bad=refraction;
        if(mutation<5)bad.readPlanes&=~(1u<<mutation);
        else if(mutation<10)bad.candidate[mutation-5][0]=std::numeric_limits<float>::quiet_NaN();
        else if(mutation==10)bad.colorsAnchored=false;
        else if(mutation==11)bad.rejected=true;
        else if(mutation==12)bad.candidate[0][0]+=.01f;
        else if(mutation==13)bad.candidate[2][0]+=.01f;
        else if(mutation==14)bad.candidate[3][0]+=.01f;
        else if(mutation==15)bad.candidate[3][1]=.5f;
        else if(mutation==16)bad.candidate[3][2]=.5f;
        else if(mutation==17)bad.candidate[2][2]=2;
        else if(mutation==18)bad.candidate[3][3]=0;
        else if(mutation==19)bad.candidate[3][1]=2;
        else if(mutation==20)bad.candidate[3][2]=-1;
        else if(mutation==21)bad.candidate[1][2]=.7f;
        require(!bad.accepted(),"missing/unanchored/nonfinite/changed-reference/range/post-guard stage rejected");
    }
    auto badRefraction=refraction;
    require(!waterNormalRefractionPlane(badRefraction,0,stages[0],stages[0]) && !badRefraction.accepted(),"duplicate stage poisoned");
    badRefraction={};require(!waterNormalRefractionPlane(badRefraction,5,stages[0],stages[0]),"out-of-range stage rejected");
    std::cout<<"[PASS] Refraction witnesses: five stages, legal guard switch, 24 missing/anchor/reference/range/duplicate controls\n";
}
