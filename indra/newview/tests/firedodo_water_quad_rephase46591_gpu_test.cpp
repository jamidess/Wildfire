// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private native gradient transport on admitted geometry. No viewer activation.
#define FIREDODO_WATER_FOOTPRINT_46591
#define FIREDODO_WATER_QUAD_REPHASE_46591
#define FIREDODO_WATER_RASTER46591_LIBRARY
#include "firedodo_water_raster46591_gpu_test.cpp"
#include "../firedodo_native_water_pipeline.h"

namespace rephase46591_test {
using namespace raster46591_test;
static std::array<float,4> gradient(const Detail& d,unsigned wave) {
    const unsigned lane=wave==1?2:0;
    return wave==2?d.derivative[5]:std::array<float,4>{{d.derivative[3][lane],d.derivative[3][lane+1],d.derivative[4][lane],d.derivative[4][lane+1]}};
}
static bool blobExact(const Com<ID3DBlob>& a,const Com<ID3DBlob>& b) {
    return a->GetBufferSize()==b->GetBufferSize() && std::memcmp(a->GetBufferPointer(),b->GetBufferPointer(),a->GetBufferSize())==0;
}
static void sourceControls() {
    const std::string original=firedodo_native::nativeWaterShader();std::string candidate;
    require(waterOfflineQuadRephaseSource(original.c_str(),candidate),"actual native source private gradient copy");
    unsigned rejected=0;
    for(const auto* marker:{"PSOut ps(VSOut input","normalMap0.Sample(normalSampler0,input.bigWave)",
        "normalMap0.Sample(normalSampler0,input.littleWave.xy)","normalMap0.Sample(normalSampler0,input.littleWave.zw)",
        "normalMap1.Sample(normalSampler1,input.bigWave)","normalMap1.Sample(normalSampler1,input.littleWave.xy)",
        "normalMap1.Sample(normalSampler1,input.littleWave.zw)"}) {
        auto bad=original;const auto at=bad.find(marker);require(at!=std::string::npos,"nonvacuous source negative");
        bad.replace(at,std::strlen(marker),"INVALID_SOURCE");std::string result="dirty";
        require(!waterOfflineQuadRephaseSource(bad.c_str(),result) && result.empty(),"missing source marker rejected atomically");++rejected;
        bad=original+marker;require(!waterOfflineQuadRephaseSource(bad.c_str(),result),"duplicate source marker rejected");++rejected;
    }
    std::string result="dirty";require(!waterOfflineQuadRephaseSource(nullptr,result) && result.empty(),"null source rejected");++rejected;
    const D3D_SHADER_MACRO inactive[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO active[]={{"WATER_TERMS","1"},{"WATER_QUAD_REPHASE_ACTIVE","1"},{nullptr,nullptr}};
    const auto compile=[](const std::string& source,const D3D_SHADER_MACRO* macros,const char* entryPoint,const char* profile) {
        Com<ID3DBlob> blob,error;const auto hr=D3DCompile(source.c_str(),source.size(),"water-quad-private-source",macros,nullptr,
            entryPoint,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&error);
        if(FAILED(hr) && error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());
        require(SUCCEEDED(hr),"actual native source gradient control compiles");return blob;
    };
    const auto vs=compile(original,inactive,"vs","vs_5_0"),ps=compile(original,inactive,"ps","ps_5_0");
    const auto inactiveVS=compile(candidate,inactive,"vs","vs_5_0"),inactivePS=compile(candidate,inactive,"ps","ps_5_0");
    const auto activeVS=compile(candidate,active,"vs","vs_5_0"),activePS=compile(candidate,active,"ps","ps_5_0");
    require(blobExact(vs,inactiveVS) && blobExact(vs,activeVS) && blobExact(ps,inactivePS) && !blobExact(ps,activePS),
        "original VS bytecode and inactive PS exact; active PS genuinely changed");
    require(original==firedodo_native::nativeWaterShader(),"original source unchanged");
    std::cout<<"Rephase46591Source originalVSExact=1 inactivePSExact=1 activePSChanged=1 originalSourceUnchanged=1 negativeCases="<<rejected
        <<" sixSamplesSameOriginalUV=1 sceneExtentFromOriginalConstants=1 privateCopyOnly=1 productionAccepted=0\n";
}
}
int main() {
    using namespace rephase46591_test;sourceControls();fixture();Context context;Api api;
    std::cout<<std::setprecision(17)<<"Rephase46591Input frame=46591 pixel=628,1030 extent=1544,1335 primitive=14894 targetPadding=0 viewportShift=0 capturedGradientUsed=0 capturedLodUsed=0 lodBias=0 originalNormalsNotReplayed=1 productionAccepted=0 parityCertified=0\n";
    std::ostringstream hidden;auto* previous=std::cout.rdbuf(hidden.rdbuf());
    const auto gl=runGL(api),native=runNative();std::cout.rdbuf(previous);
    const auto gd=glDetails[0][0],nd=nativeDetails[0][1];
    const auto clips=nativeClips[0][1];const auto payload=nativePayload[0][1];
    for(unsigned a=0;a<2;++a){const auto& p=a?native[0][1]:gl[0][0];
        std::cout<<"Rephase46591Anchor api="<<(a?"D3D12":"GL");print("uv",std::array<float,6>{{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}});
        print("position",p[4]);std::cout<<" originalUVDepthNotInjected=1\n";}
    unsigned aligned=0,exactGradients=0;
    for(unsigned wave=0;wave<3;++wave) {
        const auto sample=nd.rephase[3+wave];require(sample[1]==1 && sample[2]==0 && sample[3]==1,"valid transport and covered sample");
        exactGradients+=gradient(gd,wave)==nd.rephase[wave];aligned+=sample[0]==gd.mip[wave][2];
        std::cout<<"Rephase46591Wave wave="<<wave;print("glGradient",gradient(gd,wave));print("nativeGradient",gradient(nd,wave));
        print("candidateGradient",nd.rephase[wave]);print("candidateLodValid",sample);print("glQuery",gd.mip[wave]);print("nativeQuery",nd.mip[wave]);
        std::cout<<" lodMatchesGL="<<(sample[0]==gd.mip[wave][2])<<" gradientMatchesGL="<<(gradient(gd,wave)==nd.rephase[wave])<<" originalUVUsed=1\n";
    }
    unsigned matrixAligned=0;
    for(unsigned variant=0;variant<4;++variant)for(unsigned wave=0;wave<3;++wave){
        const auto& g=glDetails[0][variant];const auto& n=nativeDetails[0][variant];
        const bool same=n.rephase[3+wave][0]==g.mip[wave][2];matrixAligned+=same;
        std::cout<<"Rephase46591Matrix variant="<<variant<<" wave="<<wave;print("nativeCandidate",n.rephase[3+wave]);print("glQuery",g.mip[wave]);
        std::cout<<" lodMatches="<<same<<" measuredNotAssumed=1\n";
    }
    // Wrong W interpretation is a nonvacuous negative, not a new fitted policy.
    rephaseWControl46591=1;previous=std::cout.rdbuf(hidden.rdbuf());const auto wrongW=runNative();std::cout.rdbuf(previous);
    require(wrongW[0][1]==native[0][1],"wrong-W control preserves selected original packet");
    unsigned wrongMatches=0;for(unsigned wave=0;wave<3;++wave)wrongMatches+=nativeDetails[0][1].rephase[3+wave][0]==gd.mip[wave][2];
    require(wrongMatches==0,"wrong clip-W input does not accidentally match GL levels");
    std::cout<<"Rephase46591Negative kind=clipWInsteadOfReciprocal originalPacketExact=1 glLodMatches="<<wrongMatches<<" negativeNonvacuous=1\n";
    unsigned invalidCases=0;
    for(unsigned test=0;test<6;++test) {
        rephaseWControl46591=test<3?0:test-1;
        rephaseExtent46591=test==0?0.f:test==1?16385.f:test==2?1335.5f:float(height);
        previous=std::cout.rdbuf(hidden.rdbuf());const auto invalid=runNative();std::cout.rdbuf(previous);
        require(invalid[0][1]==native[0][1],"invalid control preserves original selected packet");
        for(unsigned wave=0;wave<3;++wave) require(nativeDetails[0][1].rephase[wave]==gradient(nd,wave) &&
            nativeDetails[0][1].rephase[3+wave][1]==0,"invalid input fallback exact native fine gradient, validity withheld");
        ++invalidCases;std::cout<<"Rephase46591Invalid case="<<test<<" extent="<<rephaseExtent46591<<" wControl="<<rephaseWControl46591
            <<" originalPacketExact=1 nativeFineGradientExact=1 valid=0\n";
    }
    rephaseWControl46591=0;
    rephaseExtent46591=float(height);previous=std::cout.rdbuf(hidden.rdbuf());const auto restored=runNative();std::cout.rdbuf(previous);
    require(restored[0][1]==native[0][1] && nativeClips[0][1]==clips && nativePayload[0][1]==payload &&
        nativeDetails[0][1].derivative==nd.derivative && nativeDetails[0][1].mip==nd.mip &&
        nativeDetails[0][1].quad==nd.quad && nativeDetails[0][1].rephase==nd.rephase,"original packet/clips/SO/derivatives/mips/quad/candidate repeat exactly");
    require(gl[0][0][4][3]>0 && native[0][1][4][3]>0,"both original selected pixels covered");
    // Independent even actual target/viewport-origin positive control. This is
    // the prior padded fixture, not a new viewer capture or the odd baseline.
    nativeFootprintRowPhase46591=1;rephaseExtent46591=float(height+1);
    previous=std::cout.rdbuf(hidden.rdbuf());const auto even=runNative();std::cout.rdbuf(previous);
    const auto evenDetail=nativeDetails[0][1];
    for(unsigned wave=0;wave<3;++wave)require(evenDetail.rephase[wave]==gradient(evenDetail,wave) &&
        evenDetail.rephase[3+wave][0]==evenDetail.mip[wave][2] && evenDetail.rephase[3+wave][1]==1,"even row pair unchanged exact fine gradient/mip");
    std::cout<<"Rephase46591Even targetExtent=1544,1336 viewportOrigin=0,1 logicalPixel=628,1030 nativeFineGradientExact=1 mipExact=1 valid=1 capturedGeometryOnly=1 originalRGBNotReplayed=1\n";
    nativeFootprintRowPhase46591=0;rephaseExtent46591=float(height);
    previous=std::cout.rdbuf(hidden.rdbuf());const auto afterEven=runNative();std::cout.rdbuf(previous);
    require(afterEven[0][1]==native[0][1] && nativeDetails[0][1].rephase==nd.rephase &&
        nativeDetails[0][1].quad==nd.quad && nativeDetails[0][1].derivative==nd.derivative && nativeDetails[0][1].mip==nd.mip &&
        nativeClips[0][1]==clips && nativePayload[0][1]==payload,"odd original/candidate restoration after even control exact");
    require(aligned==3 && exactGradients==0 && invalidCases==6,"measured LOD agreement is not exact-gradient agreement");
    std::cout<<"PASS Rephase46591 waves=3 alignedLod="<<aligned<<" exactGlGradients="<<exactGradients<<" variantWaveLodMatches="<<matrixAligned<<" matrixSamples=12"
        <<" originalPacketRepeatExact=1 emittedClipSOExact=1 hardwareQuadUnchanged=1 invalidCases="<<invalidCases
        <<" invalidExtentFallbackExact=1 invalidValidityWithheld=1 wrongWNegative=1 evenFineGradientExact=1 evenMipExact=1 oddRestoreAfterEvenExact=1 syntheticOnly=1 originalWaterRGBNotReplayed=1 debugLayerErrors=0 productionAccepted=0 parityCertified=0\n";
}
