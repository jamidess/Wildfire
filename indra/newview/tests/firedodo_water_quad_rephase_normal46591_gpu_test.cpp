// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Two-stage private replay: gradients computed on admitted captured geometry,
// then literal sampling of canonical original texture bytes in both APIs.
// NOT original implicit raster/full water RGB replay or viewer activation.
#define FIREDODO_ORIGINAL_NORMAL_GRADIENT_TEST
#define FIREDODO_ORIGINAL_NORMAL_DEBUG_TEST
#define require originalNormalRequire
#define entry originalNormalEntry
#define Com OriginalNormalCom
#define exact originalNormalExact
#define runGL originalNormalRunGL
#define runNative originalNormalRunNative
#include "firedodo_water_normal_replay_gpu_test.cpp"
#include "firedodo_water_normal_gradient_probe.h"
#undef runNative
#undef runGL
#undef exact
#undef Com
#undef entry
#undef require
#define FIREDODO_WATER_FOOTPRINT_46591
#define FIREDODO_WATER_QUAD_REPHASE_46591
#define FIREDODO_WATER_RASTER46591_LIBRARY
#include "firedodo_water_raster46591_gpu_test.cpp"

namespace rephaseNormal46591 {
using namespace raster46591_test;
static std::array<float,4> fine(const Detail& d,unsigned wave){
    const unsigned lane=wave==1?2:0;
    return wave==2?d.derivative[5]:std::array<float,4>{{d.derivative[3][lane],d.derivative[3][lane+1],d.derivative[4][lane],d.derivative[4][lane+1]}};
}
static WaterExplicitSamples captured(const WaterNormalReplay& r,unsigned api){
    WaterExplicitSamples result{};for(unsigned wave=0;wave<3;++wave){for(unsigned c=0;c<3;++c)result[wave][c]=r.waves[api][wave+2][c];result[wave][3]=1;}return result;
}
}
int main(int argc,char** argv){
    using namespace rephaseNormal46591;
    require(argc==2,"Usage: water-quad-rephase-normal46591.exe original normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary);WaterNormalReplay r;
    require(readWaterNormalReplay(file,r) && r.frame==46591 && r.width==1544 && r.height==1335 && r.x==628 && r.y==1030 &&
        r.primitive==14894 && r.draw==7 && r.localPrimitive==46 && r.texture.resource==3947 && r.texture.revision==9865571360290721318ull,
        "canonical original capture/source/texture identity before GPU work");
    std::vector<std::uint8_t> before;require(encodeWaterNormalReplay(r,before),"canonical packet bytes");
    fixture();Packet gp{},np{};Detail gd{},nd{},wrong{};
    std::array<Packet,3> neighborGL{},neighborNative{};std::array<Detail,3> neighborGLDetail{},neighborNativeDetail{};
    {
        Context context;Api api;std::ostringstream hidden;auto* prior=std::cout.rdbuf(hidden.rdbuf());
        const auto g=runGL(api),n=runNative();gp=g[0][0];np=n[0][1];gd=glDetails[0][0];nd=nativeDetails[0][1];
        rephaseWControl46591=1;const auto negative=runNative();wrong=nativeDetails[0][1];
        require(negative[0][1]==np,"wrong-W control preserves original geometry packet");
        rephaseWControl46591=0;const auto restored=runNative();std::cout.rdbuf(prior);
        require(restored[0][1]==np && nativeDetails[0][1].rephase==nd.rephase && nativeDetails[0][1].derivative==nd.derivative,
            "retired geometry/gradient restoration exact");
        for(unsigned point=0;point<3;++point){fixtures[0].x=r.x+(point==0 || point==2);fixtures[0].y=r.y+(point>=1);
            prior=std::cout.rdbuf(hidden.rdbuf());const auto ng=runGL(api),nn=runNative();std::cout.rdbuf(prior);
            neighborGL[point]=ng[0][0];neighborNative[point]=nn[0][1];neighborGLDetail[point]=glDetails[0][0];neighborNativeDetail[point]=nativeDetails[0][1];
            require(neighborGL[point][4][3]>0 && neighborNative[point][4][3]>0,"fresh neighboring geometry point covered in both APIs");
        }
        fixture();prior=std::cout.rdbuf(hidden.rdbuf());const auto finalGL=runGL(api),finalNative=runNative();std::cout.rdbuf(prior);
        require(finalGL[0][0]==gp && finalNative[0][1]==np && glDetails[0][0].derivative==gd.derivative &&
            nativeDetails[0][1].rephase==nd.rephase && nativeDetails[0][1].derivative==nd.derivative,"exact original restoration after neighboring geometry controls");
    }
    std::vector<WaterExplicitInputs> points(17),gradients(17);
    for(unsigned set=0;set<points.size();++set)require(makeWaterExplicitInputs(r.waves[set==0?0:1],r.sampling[1],points[set]),"original UV anchor admission");
    for(unsigned wave=0;wave<3;++wave){
        const auto lane=wave<2?2*wave:0;const auto plane=wave<2?0u:1u;
        for(unsigned api=0;api<2;++api){const auto& packet=api?np:gp;
            require(bits(packet[plane][lane],points[api][wave][0]) && bits(packet[plane][lane+1],points[api][wave][1]),"all twelve original UV anchors exact");}
        gradients[0][wave]=r.sampling[0][wave];gradients[1][wave]=r.sampling[1][wave];
        // Both stored APIs already use bottom-left DY (native export negates ddy).
        // The literal probe performs the one native sign conversion at sampling.
        gradients[2][wave]=fine(gd,wave);gradients[3][wave]=fine(nd,wave);
        gradients[4][wave]=nd.rephase[wave];gradients[5][wave]=wrong.rephase[wave];gradients[7][wave]=gradients[1][wave];
        require(gradients[3][wave]==gradients[1][wave],"fresh native derivative exactly original captured derivative");
    }
    for(unsigned point=0;point<3;++point)for(unsigned kind=0;kind<3;++kind)for(unsigned wave=0;wave<3;++wave){
        const auto set=8+3*point+kind,plane=wave<2?0u:1u,lane=wave<2?2*wave:0u;
        const auto& packet=kind==0?neighborGL[point]:neighborNative[point];
        points[set][wave]={{packet[plane][lane],packet[plane][lane+1],0,1}};
        gradients[set][wave]=kind==0?fine(neighborGLDetail[point],wave):kind==1?fine(neighborNativeDetail[point],wave):neighborNativeDetail[point].rephase[wave];
    }
    std::cout<<std::setprecision(17)<<"RephaseNormal46591Input frame="<<r.frame<<" pixel="<<r.x<<','<<r.y<<" extent="<<r.width<<','<<r.height
        <<" primitive="<<r.primitive<<" draw="<<r.draw<<" local="<<r.localPrimitive<<" texture="<<r.texture.resource<<" revision="<<r.texture.revision
        <<" mips="<<r.texture.mips.size()<<" sets=17 neighborPoints=3 canonicalPacket=1 freshGradientGPUComputed=1 originalTextureBytes=1 originalRasterReplayed=0 fullWaterRGBReplayed=0 productionAccepted=0 parityCertified=0\n";
    const auto g=originalNormalRunGL(r.texture,points,&gradients);
    const auto n=originalNormalRunNative<OriginalNormalGradientProbe>(r.texture,points,&gradients);
    unsigned apiPairs=0,glAnchor=0,nativeAnchor=0,candidateGl=0,candidateChanged=0,wrongChanged=0;
    const auto observedGL=captured(r,0),observedNative=captured(r,1);
    for(unsigned set=0;set<points.size();++set){require(originalNormalExact(g[set],n[set]),"same literal original texture gradient API agreement");++apiPairs;
        for(unsigned wave=0;wave<3;++wave){std::cout<<"RephaseNormal46591Sample set="<<set<<" wave="<<wave;print("gradient",gradients[set][wave]);
            print("uv",std::array<float,2>{{points[set][wave][0],points[set][wave][1]}});print("gl",g[set][wave]);print("native",n[set][wave]);
            std::cout<<" apiExact=1 originalUVUsed=1 originalTextureUsed=1 literalGradientControl=1 productionAccepted=0\n";}
    }
    for(unsigned wave=0;wave<3;++wave)for(unsigned c=0;c<3;++c){
        glAnchor+=bits(g[0][wave][c],observedGL[wave][c]);nativeAnchor+=bits(n[1][wave][c],observedNative[wave][c]);
        candidateGl+=bits(n[4][wave][c],observedGL[wave][c]);candidateChanged+=!bits(n[4][wave][c],observedNative[wave][c]);
        wrongChanged+=!bits(n[5][wave][c],n[4][wave][c]);
    }
    require(glAnchor==9 && nativeAnchor==9 && originalNormalExact(n[1],n[3]) && originalNormalExact(n[1],n[7]),
        "both original implicit normal anchors and original native gradient restoration exact");
    require(!originalNormalExact(n[6],n[1]),"mip-zero gradient negative changes original texture sampling");
    require(candidateGl==9 && candidateChanged==2 && wrongChanged==3,"original-texture local candidate effect and wrong-W negative nonvacuous");
    unsigned neighborExact=0,neighborNativeExact=0;
    for(unsigned point=0;point<3;++point){unsigned match=0,nativeMatch=0;const auto set=8+3*point;
        for(unsigned wave=0;wave<3;++wave)for(unsigned c=0;c<3;++c){match+=bits(n[set+2][wave][c],g[set][wave][c]);nativeMatch+=bits(n[set+1][wave][c],g[set][wave][c]);}
        neighborExact+=match;neighborNativeExact+=nativeMatch;
        std::cout<<"RephaseNormal46591Neighbor point="<<point<<" pixel="<<r.x+(point==0 || point==2)<<','<<r.y+(point>=1)
            <<" candidateGLComponents="<<match<<" nativeGLComponents="<<nativeMatch<<" of=9 bothCovered=1 originalNeighborNotObserved=1 productionAccepted=0\n";
    }
    std::vector<std::uint8_t> after;require(encodeWaterNormalReplay(r,after) && before==after,"canonical capture bytes immutable");
    std::cout<<"PASS RephaseNormal46591 APIWavePairs="<<apiPairs*3<<" originalGLComponents="<<glAnchor<<" originalNativeComponents="<<nativeAnchor
        <<" candidateGLComponents="<<candidateGl<<" candidateChangedComponents="<<candidateChanged<<" wrongWChangedComponents="<<wrongChanged
        <<" neighborCandidateGLComponents="<<neighborExact<<" neighborNativeGLComponents="<<neighborNativeExact<<" neighborOf=27"
        <<" sourceIdentityValidated=1 allOriginalUVAnchorsExact=1 originalNativeGradientExact=1 originalNativeRestoreExact=1 uploadMipBytesExactBothAPIs=1"
        <<" canonicalPacketImmutable=1 zeroGradientNegative=1 candidateGradientNotCaptured=1 twoStageLiteralReplay=1 nativeLiteralDebugErrors=0 originalRasterReplayed=0 fullWaterRGBReplayed=0 productionAccepted=0 parityCertified=0\n";
}
