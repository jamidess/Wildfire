// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define FIREDODO_ORIGINAL_NORMAL_GRADIENT_TEST
#include "firedodo_water_normal_replay_gpu_test.cpp"
#include "firedodo_water_normal_gradient_probe.h"
int main(int argc,char** argv) {
    require(argc==2,"Usage: water-normal-gradient-replay-gpu.exe normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary); WaterNormalReplay replay;
    require(readWaterNormalReplay(file,replay),"original packet validated before gradient GPU creation");
    std::vector<WaterExplicitInputs> points(16),gradients(16);
    for(unsigned uv=0;uv<2;++uv) for(unsigned gradient=0;gradient<2;++gradient) {
        const auto index=uv+2*gradient;
        require(makeWaterExplicitInputs(replay.waves[uv],replay.sampling[uv],points[index]),"literal captured UV admission");
        for(unsigned wave=0;wave<3;++wave) gradients[index][wave]=replay.sampling[gradient][wave];
    }
    points[4]=points[0]; points[5]=points[0]; points[6]=points[0]; gradients[6]=gradients[0];
    // Independent scale controls: zero is mip-zero magnification; large dx is last mip.
    for(unsigned wave=0;wave<3;++wave) gradients[5][wave]={1,0,0,1};
    // Wave1 has equal dx.u but different dx.v/dy.u/dy.v. Exhaust all eight
    // component substitutions at the SAME native UV, not a per-pixel correction.
    for(unsigned mask=0;mask<8;++mask) {
        points[7+mask]=points[1]; gradients[7+mask]=gradients[1];
        for(unsigned component=1;component<4;++component)
            if(mask&(1u<<(component-1))) gradients[7+mask][1][component]=replay.sampling[1][1][component];
    }
    points[15]=points[0]; gradients[15]=gradients[0];
    for(auto& wave:gradients[15]) { wave[2]=-wave[2]; wave[3]=-wave[3]; }
    std::cout<<std::setprecision(17)<<"Original normal gradients frame="<<replay.frame<<" pixel="<<replay.x<<","<<replay.y
        <<" mipBytesRevision="<<replay.texture.revision<<" pointSets="<<points.size()<<"\n";
    const auto gl=runGL(replay.texture,points,&gradients);
    const auto native=runNative<OriginalNormalGradientProbe>(replay.texture,points,&gradients);
    unsigned pairs=0,ownGL=0,ownNative=0,changed=0;
    for(unsigned point=0;point<points.size();++point) {
        const bool pair=exact(gl[point],native[point]); pairs+=pair;
        std::cout<<"gradientSet="<<point<<" APIBitExact="<<pair;
        for(unsigned wave=0;wave<3;++wave) {
            std::cout<<" wave="<<wave<<" UV="<<points[point][wave][0]<<","<<points[point][wave][1]
                <<" DXDY="<<gradients[point][wave][0]<<","<<gradients[point][wave][1]<<","<<gradients[point][wave][2]<<","<<gradients[point][wave][3]
                <<" GL="<<gl[point][wave][0]<<","<<gl[point][wave][1]<<","<<gl[point][wave][2]
                <<" native="<<native[point][wave][0]<<","<<native[point][wave][1]<<","<<native[point][wave][2];
        }
        std::cout<<"\n";
    }
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c) {
        ownGL+=std::memcmp(&gl[0][wave][c],&replay.waves[0][wave+2][c],sizeof(float))==0;
        ownNative+=std::memcmp(&native[3][wave][c],&replay.waves[1][wave+2][c],sizeof(float))==0;
        changed+=std::memcmp(&native[1][wave][c],&native[3][wave][c],sizeof(float))!=0;
    }
    require(pairs==points.size() && exact(gl[0],gl[6]) && exact(native[0],native[6]),"same literal gradient API agreement and restore");
    require(ownGL==9 && ownNative==9 && changed==3,"captured gradient samples reproduce both stored implicit normal anchors");
    require(exact(gl[0],gl[1]) && exact(gl[2],gl[3]),"captured UV delta has no effect under either gradient");
    require(exact(gl[0],gl[15]) && exact(native[0],native[15]),"isotropic gradient dy sign control");
    require(!exact(gl[0],gl[4]) && !exact(gl[0],gl[5]),"actual original texture gradient-scale controls nonvacuous");
    for(unsigned mask=0;mask<8;++mask) {
        const auto& value=native[7+mask][1]; unsigned changedComponents=0;
        for(unsigned c=0;c<3;++c) changedComponents+=std::memcmp(&value[c],&native[1][1][c],sizeof(float))!=0;
        std::cout<<"componentMask="<<mask<<" dxVNative="<<bool(mask&1)<<" dyUNative="<<bool(mask&2)
            <<" dyVNative="<<bool(mask&4)<<" RGBChangedFromGLGradient="<<changedComponents
            <<" normal="<<value[0]<<","<<value[1]<<","<<value[2]<<"\n";
    }
    std::cout<<"PASS exactGradientAPIPairs="<<pairs*3<<" storedGLImplicitComponentsMatched="<<ownGL
        <<" storedNativeImplicitComponentsMatched="<<ownNative<<" changedGradientComponents="<<changed
        <<" capturedUVEffectComponents=0 componentMasks=8 uploadMipBytesExactBothAPIs=1 originalAnchorRestoreExact=1 nativeDySignConverted=1 isotropicDySignControlExact=1"
        <<" originalRasterReplayed=0 originalQueryLODReplayed=0 productionAccepted=0 parityCertified=0\n";
    return 0;
}
