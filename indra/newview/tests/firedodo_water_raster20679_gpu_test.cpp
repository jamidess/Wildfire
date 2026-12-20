// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Test-only original captured triangle. Reuse the private, fenced GPU runners;
// never call the historical fixture suite or change viewer/shader settings.
#define FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#define FIREDODO_WATER_LOD_TRIANGLE_FRAME20679
#define main firedodoHistoricalTermTestMain
#include "firedodo_water_term_replay_gl_test.cpp"
#undef main
#include "../firedodo_water_normal_replay_io.h"

namespace raster20679_test {
using namespace firedodo_literal_test;
static std::array<float,4> gradient(const Detail& detail,unsigned wave,unsigned base) {
    const unsigned pair=wave==1?2:0;
    return wave==2?detail.derivative[base+2]:std::array<float,4>{{
        detail.derivative[base][pair],detail.derivative[base][pair+1],
        detail.derivative[base+1][pair],detail.derivative[base+1][pair+1]}};
}
template<std::size_t N> static void print(const char* name,const std::array<float,N>& value) {
    std::cout<<' '<<name<<'=';
    for(unsigned c=0;c<N;++c) std::cout<<(c?",":"")<<value[c];
}
static unsigned changed(const std::array<float,4>& a,const std::array<float,4>& b) {
    unsigned count=0;
    for(unsigned c=0;c<4;++c) count+=std::memcmp(&a[c],&b[c],sizeof(float))!=0;
    return count;
}
}
namespace raster20679_test {
static void setupOriginalFixture() {
    // Logged GL transform feedback and retained native VS stream output. Nine
    // decimal clip digits round-trip float32; full UV decimals are not fitted.
    fixtures[0]={2,2178,131,{{
        {{{5.48292351f,-20.0740509f,2.06626892f,2.26583862f}},{{5.48292351f,-20.0740509f,2.16604614f,2.26583862f}},{{-.52271413803100586f,5.0840873718261719f,-34.670116424560547f,135.40953063964844f,-3.5497970581054688f,29.607433319091797f}},{{-.52271413803100586f,5.0840873718261719f,-34.670116424560547f,135.40953063964844f,-3.5497970581054688f,29.607433319091797f}}},
        {{{20.2460918f,-.709701538f,27.0722656f,27.2669525f}},{{20.2460899f,-.709701538f,27.1696014f,27.2669525f}},{{-.37685900926589966f,3.8040876388549805f,-33.029247283935547f,106.60953521728516f,-3.18515944480896f,23.207431793212891f}},{{-.37685900926589966f,3.8040876388549805f,-33.029247283935547f,106.60953521728516f,-3.18515944480896f,23.207431793212891f}}},
        {{{-18.9450378f,-8.37110901f,17.178772f,17.3753967f}},{{-18.9450359f,-8.37110901f,17.2770691f,17.3753967f}},{{.81088036298751831f,5.0840873718261719f,-19.667179107666016f,135.40953063964844f,-.21581077575683594f,29.607433319091797f}},{{.81088036298751831f,5.0840873718261719f,-19.667179107666016f,135.40953063964844f,-.21581077575683594f,29.607433319091797f}}}
    }},4,1,true};
    for(const auto& vertex:fixtures[0].vertex) require(vertex.glUV==vertex.nativeUV,"captured vertex UVs bit-exact before GPU execution");
}
}
#ifndef FIREDODO_WATER_RASTER_HELPERS_ONLY
int main(int argc,char** argv) {
    using namespace firedodo_native;
    using namespace firedodo_literal_test;
    using namespace raster20679_test;
    require(argc==2,"Usage: water-raster20679-gpu.exe normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary); WaterNormalReplay replay;
    require(readWaterNormalReplay(file,replay),"original canonical packet before GPU allocation");
    require(replay.frame==20679 && replay.x==2178 && replay.y==131 &&
        replay.width==width && replay.height==height && replay.primitive==23114 &&
        replay.draw==8 && replay.localPrimitive==74,"same original selected packet identity");
    setupOriginalFixture();
    Context context; Api api;
    std::cout<<std::setprecision(17)<<"Raster20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" originalNeighborQuadAvailable=0 loggedVertexPackets=3 vertexUVExact=1 hardwareXYClipping=1 originalShadersUnobserved=1\n";
    std::cout<<"Raster20679GLAdapter vendor="<<glGetString(GL_VENDOR)<<" renderer="<<glGetString(GL_RENDERER)
        <<" version="<<glGetString(GL_VERSION)<<std::endl;
    const auto gl=runGL(api),native=runNative();
    unsigned quads=0,ownUV=0,ownGradient=0,quadFineExact=0,quadCoarseExact=0,clipPackets=0;
    for(unsigned combination=0;combination<4;++combination) for(unsigned apiIndex=0;apiIndex<2;++apiIndex) {
        const auto& detail=apiIndex?nativeDetails[0][combination]:glDetails[0][combination];
        const auto& selected=apiIndex?native[0][combination]:gl[0][combination];
        const auto input=vertices(fixtures[0],combination,apiIndex!=0);
        const auto& emitted=apiIndex?nativeClips[0][combination]:glClips[0][combination];
        for(unsigned vertex=0;vertex<3;++vertex) { require(emitted[vertex]==input[vertex].clip,"captured clips survive independent VS exactly"); ++clipPackets; }
        require(detail.selectedCapturePixel==selected,"original selected one-pixel observation exact under aligned quad");
        std::cout<<"Raster20679Coverage combination="<<combination<<" api="<<(apiIndex?"D3D12":"GL")
            <<" selectedCovered=1 selectedScissorExact=1 emittedClipsExact=1 productionAccepted=0\n";
        for(unsigned corner=0;corner<4;++corner) {
            const auto& pixel=detail.quad[corner]; std::array<float,6> uv{};
            for(unsigned c=0;c<6;++c) uv[c]=c<4?pixel[0][c]:pixel[1][c-4];
            std::cout<<"Raster20679Quad combination="<<combination<<" api="<<(apiIndex?"D3D12":"GL")<<" corner="<<corner
                <<" pixel="<<2178+(corner&1u)<<','<<130+corner/2;
            print("uv",uv); std::cout<<" covered=1 originalNeighborObservation=0\n"; ++quads;
        }
        for(unsigned wave=0;wave<3;++wave) {
            const auto gd=gradient(detail,wave,0),gf=gradient(detail,wave,3),gc=gradient(detail,wave,6);
            const auto value=[&](unsigned corner,unsigned c) { return wave==2?detail.quad[corner][1][c]:detail.quad[corner][0][2*wave+c]; };
            std::array<float,4> qf{},qc{};
            for(unsigned c=0;c<2;++c) {
                qf[c]=value(3,c)-value(2,c); qf[c+2]=value(2,c)-value(0,c);
                qc[c]=value(apiIndex?3:1,c)-value(apiIndex?2:0,c); qc[c+2]=qf[c+2];
            }
            quadFineExact+=gf==qf; quadCoarseExact+=gc==qc;
            std::cout<<"Raster20679Gradient combination="<<combination<<" api="<<(apiIndex?"D3D12":"GL")<<" wave="<<wave;
            print("default",gd); print("fine",gf); print("coarse",gc); print("quadFine",qf); print("quadCoarse",qc);
            std::cout<<" fineQuadExact="<<(gf==qf)<<" coarseQuadExact="<<(gc==qc)<<" defaultFineExact="<<(gd==gf)
                <<" defaultCoarseExact="<<(gd==gc)<<" bottomLeftDy=1 originalShaderUnobserved=1\n";
            if(combination==apiIndex) {
                const unsigned plane=wave==2?1:0,offset=wave==1?2:0;
                std::array<float,2> uv{{selected[plane][offset],selected[plane][offset+1]}};
                const std::array<float,2> original{{replay.waves[apiIndex][plane][offset],replay.waves[apiIndex][plane][offset+1]}};
                ownUV+=uv==original; ownGradient+=gd==replay.sampling[apiIndex][wave];
                std::cout<<"Raster20679OriginalAnchor api="<<(apiIndex?"D3D12":"GL")<<" wave="<<wave;
                print("freshUV",uv); print("originalUV",original); print("freshDefault",gd); print("originalDefault",replay.sampling[apiIndex][wave]);
                std::cout<<" UVExact="<<(uv==original)<<" gradientExact="<<(gd==replay.sampling[apiIndex][wave])
                    <<" changedGradientComponents="<<changed(gd,replay.sampling[apiIndex][wave])<<" originalCompilerEquivalenceUnproven=1\n";
            }
        }
    }
    unsigned sameInputControls=0;
    for(unsigned combination=0;combination<4;++combination) {
        for(unsigned apiIndex=0;apiIndex<2;++apiIndex) {
            const auto& detail=apiIndex?nativeDetails[0][combination]:glDetails[0][combination];
            const auto& baseline=apiIndex?nativeDetails[0][1]:glDetails[0][0];
            for(unsigned corner=0;corner<4;++corner) for(unsigned c=0;c<6;++c) {
                const unsigned plane=c<4?0:1,component=c<4?c:c-4;
                require(detail.quad[corner][plane][component]==baseline.quad[corner][plane][component],
                    "clip/UV cross-input controls leave each API's six quad UV components unchanged");
            }
            // Deliberately cross-input clip Z remaps are NOT depth-equivalent.
            require(detail.derivative==baseline.derivative,"same API cross-input gradient bits unchanged");
            std::cout<<"Raster20679SameInput combination="<<combination<<" api="<<(apiIndex?"D3D12":"GL")
                <<" ownQuadUVExact=1 ownGradientsExact=1 depthAgreementNotImplied=1 originalRasterEquivalenceUnproven=1\n";
            ++sameInputControls;
        }
        const auto& g=glDetails[0][combination]; const auto& n=nativeDetails[0][combination];
        const float gt=g.quad[2][0][3],gb=g.quad[0][0][3],nt=n.quad[2][0][3],nb=n.quad[0][0][3];
        require(gt==nt && gb!=nb && gradient(g,1,0)[3]==gt-gb && gradient(n,1,0)[3]==nt-nb,
            "selected V agrees; fresh lower-row V difference independently reconstructs both stored dy.v anchors");
        std::cout<<"Raster20679Wave1Dy combination="<<combination<<" selectedV="<<gt<<" glLowerV="<<gb
            <<" nativeLowerV="<<nb<<" nativeMinusGLLowerV="<<double(nb)-gb
            <<" glDyV="<<double(gt)-gb<<" nativeDyV="<<double(nt)-nb
            <<" selectedVExact=1 originalLowerNeighborUnobserved=1 diagnosticOnly=1\n";
    }
    require(quads==32 && clipPackets==24 && ownUV==6 && ownGradient==6 && quadFineExact==24 && quadCoarseExact==24,
        "all selected original UV/gradient anchors and freshly covered own-quad derivative controls exact");
    std::cout<<"PASS rasterQuads="<<quads<<" unchangedEmittedClipPackets="<<clipPackets<<" ownUVWaveAnchorsExact="<<ownUV
        <<" ownGradientWaveAnchorsExact="<<ownGradient<<" quadFineWavePairsExact="<<quadFineExact<<" quadCoarseWavePairsExact="<<quadCoarseExact
        <<" sameInputControls="<<sameInputControls<<" debugLayerErrors=0 textureNotReplayed=1 originalHiddenInterpolationUnobserved=1"
        <<" originalNeighborQuadReplayed=0 productionAccepted=0 parityCertified=0\n";
    return 0;
}
#endif
