// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Synthetic mip oracle on admitted geometry; not original normal contents.
#define FIREDODO_WATER_FOOTPRINT_46591
#define FIREDODO_WATER_RASTER46591_LIBRARY
#include "firedodo_water_raster46591_gpu_test.cpp"
namespace footprint46591_test {
using namespace raster46591_test;
static std::array<float,4> gradient(const Detail& d,unsigned wave,unsigned base){
    const unsigned lane=wave==1?2:0;
    return wave==2?d.derivative[base+2]:std::array<float,4>{{d.derivative[base][lane],d.derivative[base][lane+1],d.derivative[base+1][lane],d.derivative[base+1][lane+1]}};
}
static std::array<float,6> uv(const Packet& p){return {{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}};}
}
int main(){
    using namespace footprint46591_test;fixture();Context context;Api api;
    std::cout<<std::setprecision(17)<<"Footprint46591Input frame=46591 region=-1 pixel=628,1030 extent=1544,1335 primitive=14894 textureExtent=256,256 levels=9 format=RGBA32F linearMips=1 repeat=1 originalNormalsNotReplayed=1 productionAccepted=0 parityCertified=0\n";
    std::cout<<"Footprint46591GLAdapter renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<'\n';
    std::ostringstream hidden;auto* previous=std::cout.rdbuf(hidden.rdbuf());
    const auto beforeGL=runGL(api),beforeNative=runNative();std::cout.rdbuf(previous);
    const auto beforeGLDetail=glDetails[0][0],beforeNativeDetail=nativeDetails[0][1];
    for(unsigned a=0;a<2;++a)for(unsigned w=0;w<3;++w){
        const auto& d=a?beforeNativeDetail:beforeGLDetail;
        footprintGradients46591[3*a+w]=gradient(d,w,3); // actual fine, logical bottom-left DY
        std::cout<<"Footprint46591Borrow source="<<(a?"D3D12":"GL")<<" wave="<<w;
        print("fine",footprintGradients46591[3*a+w]);print("default",gradient(d,w,0));
        std::cout<<" defaultEqualsFine="<<(gradient(d,w,0)==footprintGradients46591[3*a+w])<<" freshGeometryOnly=1 originalGLGradientUnobserved=1\n";
    }
    previous=std::cout.rdbuf(hidden.rdbuf());const auto afterGL=runGL(api),afterNative=runNative();std::cout.rdbuf(previous);
    require(beforeGL[0][0]==afterGL[0][0] && beforeNative[0][1]==afterNative[0][1],"own baseline exact after shared-gradient uniforms");
    require(beforeGLDetail.derivative==glDetails[0][0].derivative && beforeNativeDetail.derivative==nativeDetails[0][1].derivative,"all own derivative modes exact after shared-gradient uniforms");
    const auto afterGLDetail=glDetails[0][0],afterNativeDetail=nativeDetails[0][1];
    const auto originalNativeClips=nativeClips[0][1];const auto originalNativePayload=nativePayload[0][1];
    for(unsigned a=0;a<2;++a){const auto& p=a?afterNative[0][1]:afterGL[0][0];const auto& d=a?afterNativeDetail:afterGLDetail;
        std::cout<<"Footprint46591Anchor api="<<(a?"D3D12":"GL");print("uv",uv(p));print("position",p[4]);std::cout<<" baselineRestoredExact=1\n";
        for(unsigned w=0;w<3;++w){for(float c:d.mip[w])require(std::isfinite(c),"finite fresh implicit/fine mip query");
            std::cout<<"Footprint46591Query api="<<(a?"D3D12":"GL")<<" wave="<<w;print("clampedUnclampedImplicitFine",d.mip[w]);
            std::cout<<" syntheticMipLevelsNotOriginalSamples=1\n";
        }
    }
    unsigned exactShared=0;
    for(unsigned source=0;source<2;++source)for(unsigned w=0;w<3;++w){const unsigned lane=3+source*3+w;
        const auto& g=afterGLDetail.mip[lane];const auto& n=afterNativeDetail.mip[lane];
        for(unsigned c=0;c<4;++c)require(std::isfinite(g[c])&&std::isfinite(n[c]),"finite shared footprint samples");
        exactShared+=(g==n);
        std::cout<<"Footprint46591Shared source="<<(source?"D3D12":"GL")<<" wave="<<w;
        print("gradient",footprintGradients46591[3*source+w]);print("glRGBA",g);print("nativeRGBA",n);
        std::cout<<" exact="<<(g==n)<<" constantSharedUV=.375,.625 uniformBothAPIs=1 nativeDySignRemapped=1 originalSampleNotReplayed=1\n";
    }
    previous=std::cout.rdbuf(hidden.rdbuf());const auto finalGL=runGL(api),finalNative=runNative();std::cout.rdbuf(previous);
    require(afterGL[0][0]==finalGL[0][0] && afterNative[0][1]==finalNative[0][1],"own packets repeat after retired mip companions");
    require(afterGLDetail.mip==glDetails[0][0].mip && afterNativeDetail.mip==nativeDetails[0][1].mip,"all mip controls repeat exact after retirement");
    // A-priori one-row origin phase, NOT changed clip/UV/W, viewport size or LOD.
    // Only native target gains a padding row; sparse logical pixels stay fixed.
    nativeFootprintRowPhase46591=1;
    previous=std::cout.rdbuf(hidden.rdbuf());const auto shifted=runNative();std::cout.rdbuf(previous);
    const auto shiftedDetail=nativeDetails[0][1];
    require(originalNativeClips==nativeClips[0][1] && originalNativePayload==nativePayload[0][1],"phase control unchanged emitted clip and SO payload");
    unsigned exactUV=0;float uvError=0;
    const auto shiftedUV=uv(shifted[0][1]),originalUV=uv(afterNative[0][1]);
    for(unsigned c=0;c<6;++c){exactUV+=bits(shiftedUV[c],originalUV[c]);uvError=std::max(uvError,std::abs(shiftedUV[c]-originalUV[c]));}
    std::cout<<"Footprint46591Phase phase=1 targetExtent=1544,1336 viewportOrigin=0,1 viewportExtent=1544,1335 logicalPixel=628,1030";
    print("uv",uv(shifted[0][1]));print("position",shifted[0][1][4]);
    std::cout<<" ownUVExact="<<(shiftedUV==originalUV)<<" exactUVComponents="<<exactUV<<" maximumUVError="<<uvError<<" ownRawDepthExact="<<bits(shifted[0][1][4][2],afterNative[0][1][4][2])<<" originalEmittedClipAndSOExact=1 originalColorNotReplayed=1 UVChangedCandidateNotProductionAdmitted=1\n";
    unsigned alignedQueries=0;
    for(unsigned w=0;w<3;++w){
        std::cout<<"Footprint46591PhaseQuery wave="<<w;
        print("nativePhase0",afterNativeDetail.mip[w]);print("nativePhase1",shiftedDetail.mip[w]);print("glPhase0",afterGLDetail.mip[w]);
        const bool same=shiftedDetail.mip[w]==afterGLDetail.mip[w];alignedQueries+=same;
        std::cout<<" exactGlMip="<<same<<" noLodBias=1 originalNormalSamplesUnobserved=1\n";
    }
    for(unsigned c=0;c<4;++c){std::cout<<"Footprint46591PhaseQuad corner="<<c<<" logicalPixel="<<(628+(c&1u))<<','<<(1030+c/2);
        print("uv0",shiftedDetail.quad[c][0]);print("uv1",shiftedDetail.quad[c][1]);print("position",shiftedDetail.quad[c][4]);
        std::cout<<" covered="<<(shiftedDetail.quad[c][4][3]>0)<<" originalNeighborUnobserved=1\n";
    }
    nativeFootprintRowPhase46591=0;
    previous=std::cout.rdbuf(hidden.rdbuf());const auto restored=runNative();std::cout.rdbuf(previous);
    require(restored[0][1]==afterNative[0][1] && nativeDetails[0][1].mip==afterNativeDetail.mip && nativeDetails[0][1].derivative==afterNativeDetail.derivative,"phase0 exact restoration after private padding-row control");
    std::cout<<"PASS Footprint46591 anchors=2 borrowedGradients=6 implicitQueries=6 sharedSamples=6 exactShared="<<exactShared<<" alignedPhaseQueries="<<alignedQueries<<" repeatExact=2 phaseRestoreExact=1 originalNormalTextureNotReplayed=1 originalWaterRGBNotReplayed=1 noLodBias=1 debugLayerErrors=0 productionAccepted=0 parityCertified=0\n";
    return 0;
}
