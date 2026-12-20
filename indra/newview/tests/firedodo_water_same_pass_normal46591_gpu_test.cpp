// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private captured-geometry replay. Original RGBA8 mips are sampled at the
// raster's own UV, with implicit/fine/transport gradients evaluated in that PS.
// This is not the production VS/full water-color pass or viewer admission.
#include <fstream>
#define FIREDODO_WATER_FOOTPRINT_46591
#define FIREDODO_WATER_QUAD_REPHASE_46591
#define FIREDODO_WATER_SAME_PASS_NORMAL_46591
#define FIREDODO_WATER_RASTER46591_LIBRARY
#include "firedodo_water_raster46591_gpu_test.cpp"

int main(int argc,char** argv){
    using namespace raster46591_test;using namespace firedodo_native;
    require(argc==2,"Usage: water-same-pass-normal46591.exe canonical normal-depth.wnrp");
    std::ifstream input(argv[1],std::ios::binary);WaterNormalReplay replay;
    require(readWaterNormalReplay(input,replay) && replay.frame==46591 && replay.width==1544 && replay.height==1335 &&
        replay.x==628 && replay.y==1030 && replay.primitive==14894 && replay.draw==7 && replay.localPrimitive==46 &&
        replay.texture.resource==3947 && replay.texture.revision==9865571360290721318ull && replay.texture.mips.size()==6,
        "canonical capture/source/original texture identity before GPU work");
    std::vector<std::uint8_t> before;require(encodeWaterNormalReplay(replay,before),"canonical input bytes");
    samePassTexture46591=&replay.texture;fixture();Context context;Api api;
    std::ostringstream hidden;auto* prior=std::cout.rdbuf(hidden.rdbuf());
    const auto originalGL=runGL(api),originalNative=runNative();
    const auto baseGL=glDetails[0][0],baseNative=nativeDetails[0][1];
    rephaseWControl46591=1;const auto wrongPacket=runNative();const auto wrong=nativeDetails[0][1];rephaseWControl46591=0;
    std::cout.rdbuf(prior);
    require(wrongPacket[0][1]==originalNative[0][1],"wrong-W leaves geometry packet intact");
    unsigned glAnchors=0,nativeAnchors=0,wrongChanged=0;
    for(unsigned wave=0;wave<3;++wave){for(unsigned c=0;c<3;++c){
        glAnchors+=bits(baseGL.normals[wave][c],replay.waves[0][wave+2][c]);
        nativeAnchors+=bits(baseNative.normals[wave][c],replay.waves[1][wave+2][c]);
        wrongChanged+=!bits(wrong.normals[wave+6][c],baseNative.normals[wave+6][c]);}
        require(baseGL.normals[wave]==baseGL.normals[wave+3],"GL implicit equals same-pass fine sample");
        require(baseNative.normals[wave]==baseNative.normals[wave+3],"native implicit equals same-pass fine sample");
    }
    require(glAnchors==9 && nativeAnchors==9,"both original implicit normal anchors exact");
    require(wrong.normals[0]==baseNative.normals[0] && wrong.normals[1]==baseNative.normals[1] &&
        wrong.normals[2]==baseNative.normals[2] && wrongChanged>0,"wrong reciprocal-W is an active transport-only negative");
    std::cout<<std::setprecision(17)<<"SamePassNormal46591Input frame="<<replay.frame<<" pixel="<<replay.x<<','<<replay.y
        <<" extent="<<replay.width<<','<<replay.height<<" primitive="<<replay.primitive<<" draw="<<replay.draw<<" local="<<replay.localPrimitive
        <<" texture="<<replay.texture.resource<<" revision="<<replay.texture.revision
        <<" mips=6 originalTextureBytes=1 ownRasterUV=1 shaderComputedGradient=1 literalGradientUsed=0 productionVSReplayed=0 fullWaterRGBReplayed=0 productionAccepted=0 parityCertified=0\n";
    unsigned fallbackControls=0;
    for(unsigned control=0;control<6;++control){
        rephaseWControl46591=control<3?control+2:0;
        rephaseExtent46591=control<3?1335.f:control==3?0.f:control==4?1335.5f:16385.f;
        prior=std::cout.rdbuf(hidden.rdbuf());const auto invalidPacket=runNative();const auto invalid=nativeDetails[0][1];std::cout.rdbuf(prior);
        require(invalidPacket[0][1]==originalNative[0][1],"invalid inputs leave original raster geometry intact");
        for(unsigned wave=0;wave<3;++wave)require(invalid.rephase[wave+3][1]==0 &&
            invalid.normals[wave+6]==baseNative.normals[wave+3] && invalid.normals[wave]==baseNative.normals[wave],
            "invalid transport inputs fall back to exact same-pass native fine normal sample");
        ++fallbackControls;std::cout<<"SamePassNormal46591Fallback control="<<control<<" wControl="<<rephaseWControl46591
            <<" extent="<<rephaseExtent46591<<" waves=3 candidateValid=0 fineSampleExact=1 implicitUnchanged=1 geometryUnchanged=1 productionAccepted=0\n";
    }
    rephaseWControl46591=0;rephaseExtent46591=1335;
    unsigned candidateGL=0,nativeFineGL=0,candidateChanges=0,covered=0;
    for(unsigned point=0;point<4;++point){
        Detail gd=baseGL,nd=baseNative;Packet gp=originalGL[0][0],np=originalNative[0][1];
        if(point){fixtures[0].x=replay.x+(point==1 || point==3);fixtures[0].y=replay.y+(point>=2);
            prior=std::cout.rdbuf(hidden.rdbuf());const auto g=runGL(api),n=runNative();std::cout.rdbuf(prior);
            gd=glDetails[0][0];nd=nativeDetails[0][1];gp=g[0][0];np=n[0][1];}
        require(gp[4][3]>0 && np[4][3]>0,"each original/neighbour raster point covered in both APIs");covered+=2;
        for(unsigned wave=0;wave<3;++wave){
            require(gd.normals[wave][3]==1 && nd.normals[wave][3]==1 && nd.normals[wave+6][3]==1,"normal sample coverage alpha exact");
            require(nd.rephase[wave+3][1]==1,"all candidate gradients valid");
            require(gd.normals[wave]==gd.normals[wave+3] && nd.normals[wave]==nd.normals[wave+3],"implicit/fine agreement at every point");
            unsigned matches=0;for(unsigned c=0;c<3;++c){matches+=bits(nd.normals[wave+6][c],gd.normals[wave][c]);
                nativeFineGL+=bits(nd.normals[wave+3][c],gd.normals[wave][c]);candidateChanges+=!bits(nd.normals[wave+6][c],nd.normals[wave][c]);}
            candidateGL+=matches;
            std::cout<<"SamePassNormal46591Sample point="<<point<<" pixel="<<fixtures[0].x<<','<<fixtures[0].y<<" wave="<<wave;
            print("glImplicit",gd.normals[wave]);print("nativeImplicit",nd.normals[wave]);print("nativeFine",nd.normals[wave+3]);
            print("candidate",nd.normals[wave+6]);print("gradient",nd.rephase[wave]);
            std::cout<<" candidateGLComponents="<<matches<<" candidateValid=1 ownRasterUV=1 originalTextureBytes=1 literalGradientUsed=0 productionAccepted=0\n";
        }
    }
    require(candidateGL==36 && candidateChanges>0,"GPU same-pass transport matches all four GL normal points and changes native baseline");
    fixture();prior=std::cout.rdbuf(hidden.rdbuf());const auto restoreGL=runGL(api),restoreNative=runNative();std::cout.rdbuf(prior);
    require(restoreGL[0][0]==originalGL[0][0] && restoreNative[0][1]==originalNative[0][1] &&
        glDetails[0][0].normals==baseGL.normals && nativeDetails[0][1].normals==baseNative.normals &&
        glDetails[0][0].derivative==baseGL.derivative && nativeDetails[0][1].derivative==baseNative.derivative &&
        nativeDetails[0][1].rephase==baseNative.rephase,"retired original geometry/derivative/normal restoration exact");
    std::vector<std::uint8_t> after;require(encodeWaterNormalReplay(replay,after) && after==before,"immutable original capture bytes");
    samePassTexture46591=nullptr;
    std::cout<<"SamePassNormal46591Summary glAnchorComponents="<<glAnchors<<" nativeAnchorComponents="<<nativeAnchors
        <<" candidateGLComponents="<<candidateGL<<" nativeFineGLComponents="<<nativeFineGL<<" candidateChangedComponents="<<candidateChanges
        <<" wrongWChangedComponents="<<wrongChanged<<" coveredAPIPoints="<<covered
        <<" fallbackControls="<<fallbackControls<<" points=4 implicitFineExact=1 glMipBytesExact=1 nativeMipBytesExact=1 originalRestored=1 inputImmutable=1 debugErrors=0"
        <<" productionVSReplayed=0 fullWaterRGBReplayed=0 productionAccepted=0 parityCertified=0\n"
        <<"PASS: private same-pass original normal texture sampling, captured geometry, GPU gradient, active wrong-W negative and exact restoration; full color unproven\n";
}
