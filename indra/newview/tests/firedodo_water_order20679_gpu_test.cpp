// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private classification: all six vertex orders, unchanged clips and varyings.
// No desired gradient, texture result, per-pixel correction or viewer change.
#define FIREDODO_WATER_RASTER_HELPERS_ONLY
#include "firedodo_water_raster20679_gpu_test.cpp"
#include <memory>
#include <sstream>
namespace order20679_test {
struct Quiet {
    std::ostringstream stream;
    std::streambuf* previous=std::cout.rdbuf(stream.rdbuf());
    ~Quiet(){std::cout.rdbuf(previous);}
};
static bool bits(float a,float b){return std::memcmp(&a,&b,sizeof(float))==0;}
static std::array<float,6> uv(const firedodo_literal_test::Packet& p){
    return {{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}};
}
}
#ifndef FIREDODO_WATER_ORDER_HELPERS_ONLY
int main(int argc,char** argv){
    using namespace firedodo_native;
    using namespace firedodo_literal_test;
    using namespace raster20679_test;
    using namespace order20679_test;
    require(argc==2,"Usage: water-order20679-gpu.exe normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary); WaterNormalReplay replay;
    require(readWaterNormalReplay(file,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 &&
        replay.width==width && replay.height==height && replay.primitive==23114 && replay.draw==8 &&
        replay.localPrimitive==74,"same original packet identity before order GPU creation");
    setupOriginalFixture(); const auto original=fixtures[0];
    Context context; Api api;
    std::cout<<std::setprecision(17)<<"Order20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" permutations=6 vertexValuesUnchanged=1 cullingDisabled=1 originalNeighborUnobserved=1 productionAccepted=0\n";
    std::cout<<"Order20679GLAdapter renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<std::endl;
    Results baseGL{},baseNative{};
    {Quiet quiet; baseGL=runGL(api);baseNative=runNative();}
    const auto baseG=std::make_unique<Details>(glDetails),baseN=std::make_unique<Details>(nativeDetails);
    unsigned anchors=0;
    for(unsigned a=0;a<2;++a) for(unsigned wave=0;wave<3;++wave){
        const auto selected=uv(a?baseNative[0][1]:baseGL[0][0]);
        const unsigned p=wave==2?1:0,c=wave==1?2:0;
        const auto& detail=a?(*baseN)[0][1]:(*baseG)[0][0];
        require(selected[wave*2]==replay.waves[a][p][c] && selected[wave*2+1]==replay.waves[a][p][c+1] &&
            gradient(detail,wave,0)==replay.sampling[a][wave],"six original selected UV/gradient anchors"); ++anchors;
    }
    constexpr std::array<std::array<unsigned,3>,6> orders{{{{0,1,2}},{{1,2,0}},{{2,0,1}},{{0,2,1}},{{2,1,0}},{{1,0,2}}}};
    unsigned clips=0,quads=0,waves=0,fineChecks=0,coarseChecks=0;
    for(unsigned permutation=0;permutation<orders.size();++permutation){
        for(unsigned v=0;v<3;++v)fixtures[0].vertex[v]=original.vertex[orders[permutation][v]];
        Results g{},n{};{Quiet quiet;g=runGL(api);n=runNative();}
        std::cout<<"Order20679Permutation permutation="<<permutation;
        std::cout<<" order="<<orders[permutation][0]<<','<<orders[permutation][1]<<','<<orders[permutation][2]
            <<" windingReversed="<<(permutation>=3)<<" textureNotReplayed=1 productionAccepted=0\n";
        for(unsigned combination=0;combination<4;++combination)for(unsigned a=0;a<2;++a){
            const auto& d=a?nativeDetails[0][combination]:glDetails[0][combination];
            const auto& ownBase=a?(*baseN)[0][combination]:(*baseG)[0][combination];
            const auto input=vertices(fixtures[0],combination,a!=0);
            const auto& emitted=a?nativeClips[0][combination]:glClips[0][combination];
            require(d.selectedCapturePixel==(a?n[0][combination]:g[0][combination]),"order selected scissor/full-quad exact");
            for(unsigned v=0;v<3;++v){
                require(emitted[v]==input[v].clip,"ordered emitted clip bits unchanged");
                std::cout<<"Order20679Clip permutation="<<permutation<<" combination="<<combination<<" api="<<(a?"D3D12":"GL")
                    <<" vertex="<<v<<" sourceVertex="<<orders[permutation][v];print("clip",emitted[v]);std::cout<<" inputExact=1\n";++clips;
            }
            unsigned ownQuad=0,glQuad=0,ownGrad=0,glGrad=0;
            for(unsigned corner=0;corner<4;++corner){
                require(d.quad[corner][4][3]>0,"order quad covered");const auto q=uv(d.quad[corner]);
                const auto b=uv(ownBase.quad[corner]),bg=uv((*baseG)[0][0].quad[corner]);
                for(unsigned c=0;c<6;++c){ownQuad+=bits(q[c],b[c]);glQuad+=bits(q[c],bg[c]);}
                std::cout<<"Order20679Quad permutation="<<permutation<<" combination="<<combination<<" api="<<(a?"D3D12":"GL")
                    <<" corner="<<corner<<" pixel="<<2178+(corner&1u)<<','<<130+corner/2;print("uv",q);std::cout<<" covered=1\n";++quads;
            }
            for(unsigned wave=0;wave<3;++wave){
                const auto gd=gradient(d,wave,0),gf=gradient(d,wave,3),gc=gradient(d,wave,6);
                const auto value=[&](unsigned corner,unsigned c){return wave==2?d.quad[corner][1][c]:d.quad[corner][0][2*wave+c];};
                std::array<float,4> qf{},qc{};
                for(unsigned c=0;c<2;++c){qf[c]=value(3,c)-value(2,c);qf[c+2]=value(2,c)-value(0,c);
                    qc[c]=value(a?3:1,c)-value(a?2:0,c);qc[c+2]=qf[c+2];}
                require(gf==qf && gc==qc,"order own-quad fine/coarse reconstruction exact");++fineChecks;++coarseChecks;
                const auto bd=gradient(ownBase,wave,0),bgl=gradient((*baseG)[0][0],wave,0);
                for(unsigned c=0;c<4;++c){ownGrad+=bits(gd[c],bd[c]);glGrad+=bits(gd[c],bgl[c]);}
                std::cout<<"Order20679Gradient permutation="<<permutation<<" combination="<<combination<<" api="<<(a?"D3D12":"GL")<<" wave="<<wave;
                print("default",gd);print("fine",gf);print("coarse",gc);
                std::cout<<" fineQuadExact=1 coarseQuadExact=1 defaultFineExact="<<(gd==gf)<<" bottomLeftDy=1\n";++waves;
            }
            std::cout<<"Order20679Agreement permutation="<<permutation<<" combination="<<combination<<" api="<<(a?"D3D12":"GL")
                <<" ownBaseQuadComponents="<<ownQuad<<" ofQuad=24 ownBaseGradientComponents="<<ownGrad<<" ofGradient=12"
                <<" originalGLQuadComponents="<<glQuad<<" originalGLGradientComponents="<<glGrad
                <<" selectedScissorExact=1 sampleAgreementNotImplied=1 productionAccepted=0\n";
        }
    }
    fixtures[0]=original;Results restoreG{},restoreN{};{Quiet quiet;restoreG=runGL(api);restoreN=runNative();}
    require(restoreG==baseGL && restoreN==baseNative,"original order results restored exactly");
    for(unsigned combination=0;combination<4;++combination){
        require(glDetails[0][combination].quad==(*baseG)[0][combination].quad &&
            glDetails[0][combination].derivative==(*baseG)[0][combination].derivative &&
            nativeDetails[0][combination].quad==(*baseN)[0][combination].quad &&
            nativeDetails[0][combination].derivative==(*baseN)[0][combination].derivative,"original quad/derivative restore exact");
    }
    require(anchors==6 && clips==144 && quads==192 && waves==144 && fineChecks==144 && coarseChecks==144,"complete order classification controls");
    std::cout<<"PASS orderOriginalAnchorWaves="<<anchors<<" emittedClips="<<clips<<" coveredQuadPixels="<<quads<<" gradientWaves="<<waves
        <<" fineQuadReconstructions="<<fineChecks<<" coarseQuadReconstructions="<<coarseChecks
        <<" originalRestoreExact=1 debugLayerErrors=0 textureNotReplayed=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";
    return 0;
}
#endif
