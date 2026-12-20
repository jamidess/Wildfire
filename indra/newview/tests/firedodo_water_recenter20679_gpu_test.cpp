// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private counterfactual: whole-primitive integer UV translation, not an LOD
// bias, per-pixel gradient fit, or viewer shader replacement.
#define FIREDODO_WATER_RASTER_HELPERS_ONLY
#include "firedodo_water_raster20679_gpu_test.cpp"
#include <memory>
int main(int argc,char** argv) {
    using namespace firedodo_native;
    using namespace firedodo_literal_test;
    using namespace raster20679_test;
    require(argc==2,"Usage: water-recenter20679-gpu.exe normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary); WaterNormalReplay replay;
    require(readWaterNormalReplay(file,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 &&
        replay.width==width && replay.height==height && replay.primitive==23114 && replay.draw==8 &&
        replay.localPrimitive==74,"same original packet identity before recenter GPU creation");
    setupOriginalFixture(); const auto original=fixtures[0];
    std::array<float,6> origin{}; unsigned admittedComponents=0;
    // Select each integer origin ONLY from the complete primitive's captured
    // vertex range. Reject lossy CPU subtraction/restoration, independently of
    // selected UVs, gradients, LODs or desired samples. Origin zero is fallback.
    for(unsigned c=0;c<6;++c) {
        double low=original.vertex[0].glUV[c],high=low;
        for(const auto& vertex:original.vertex) {low=std::min(low,double(vertex.glUV[c]));high=std::max(high,double(vertex.glUV[c]));}
        const float proposed=float(std::floor((low+high)*.5)); bool lossless=std::isfinite(proposed);
        for(const auto& vertex:original.vertex) for(float source:{vertex.glUV[c],vertex.nativeUV[c]}) {
            const float local=source-proposed,restored=local+proposed;
            lossless=lossless && std::memcmp(&source,&restored,sizeof(float))==0;
        }
        origin[c]=lossless?proposed:0; admittedComponents+=origin[c]!=0;
    }
    Context context; Api api;
    std::cout<<std::setprecision(17)<<"Recenter20679Input frame=20679 pixel=2178,131 primitive=23114 draw=8 local=74"
        <<" wholePrimitiveIntegerOrigin=1 sourceSelectedPixelUsed=0 CPUVertexTranslationLossless=1 productionAccepted=0\n";
    print("origin",origin); std::cout<<" admittedComponents="<<admittedComponents<<std::endl;
    std::cout<<"Recenter20679GLAdapter renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<std::endl;
    const auto baseGL=runGL(api),baseNative=runNative();
    const auto baseGLDetail=std::make_unique<Details>(glDetails),baseNativeDetail=std::make_unique<Details>(nativeDetails);
    unsigned anchorWaves=0;
    for(unsigned a=0;a<2;++a) for(unsigned wave=0;wave<3;++wave) {
        const auto& detail=a?(*baseNativeDetail)[0][1]:(*baseGLDetail)[0][0];
        const auto& selected=a?baseNative[0][1]:baseGL[0][0];
        const unsigned p=wave==2?1:0,c=wave==1?2:0;
        require(selected[p][c]==replay.waves[a][p][c] && selected[p][c+1]==replay.waves[a][p][c+1] &&
            gradient(detail,wave,0)==replay.sampling[a][wave],"unaltered original UV and default gradient anchors before translation");
        ++anchorWaves;
    }
    for(unsigned vertex=0;vertex<3;++vertex) {
        auto& target=fixtures[0].vertex[vertex];
        for(unsigned c=0;c<6;++c) {target.glUV[c]-=origin[c];target.nativeUV[c]-=origin[c];}
        std::cout<<"Recenter20679Vertex vertex="<<vertex; print("original",original.vertex[vertex].glUV);
        print("local",target.glUV); std::cout<<" bothAPIInputUVExact=1 CPUExactRestore=1 clipUnchanged=1\n";
    }
    const auto localGL=runGL(api),localNative=runNative();
    const auto candidateGLDetail=std::make_unique<Details>(glDetails),candidateNativeDetail=std::make_unique<Details>(nativeDetails);
    unsigned candidateGradientPairs=0,candidateFinePairs=0,originalGradientPairs=0,clips=0,covered=0;
    for(unsigned combination=0;combination<4;++combination) {
        double originalDelta=0,candidateDelta=0;
        for(unsigned vertex=0;vertex<3;++vertex) for(unsigned a=0;a<2;++a) {
            const auto uploaded=vertices(fixtures[0],combination,a!=0);
            require((a?nativeClips[0][combination]:glClips[0][combination])[vertex]==uploaded[vertex].clip,"candidate clip bit-exact"); ++clips;
        }
        for(unsigned wave=0;wave<3;++wave) {
            const auto gd=gradient((*candidateGLDetail)[0][combination],wave,0),nd=gradient((*candidateNativeDetail)[0][combination],wave,0);
            candidateGradientPairs+=gd==nd;
            candidateFinePairs+=gradient((*candidateGLDetail)[0][combination],wave,3)==gradient((*candidateNativeDetail)[0][combination],wave,3);
            originalGradientPairs+=gradient((*baseGLDetail)[0][combination],wave,0)==gradient((*baseNativeDetail)[0][combination],wave,0);
            const auto bg=gradient((*baseGLDetail)[0][combination],wave,0),bn=gradient((*baseNativeDetail)[0][combination],wave,0);
            for(unsigned c=0;c<4;++c) {
                originalDelta=std::max(originalDelta,std::abs(double(bg[c])-bn[c]));
                candidateDelta=std::max(candidateDelta,std::abs(double(gd[c])-nd[c]));
            }
        }
        std::cout<<"Recenter20679Delta combination="<<combination<<" originalMaximum="<<originalDelta
            <<" candidateMaximum="<<candidateDelta<<" candidateGradientExact="<<(candidateDelta==0)
            <<" originalSampleMatchNotImplied=1\n";
        for(unsigned a=0;a<2;++a) {
            const auto& detail=a?(*candidateNativeDetail)[0][combination]:(*candidateGLDetail)[0][combination];
            const auto& selected=a?localNative[0][combination]:localGL[0][combination];
            require(detail.selectedCapturePixel==selected,"candidate selected scissor/full-quad exact");
            for(const auto& pixel:detail.quad) {require(pixel[4][3]>0,"candidate quad covered");++covered;}
            for(unsigned wave=0;wave<3;++wave) {
                const unsigned p=wave==2?1:0,c=wave==1?2:0;
                const std::array<float,2> uv{{selected[p][c],selected[p][c+1]}};
                const std::array<float,2> o{{origin[wave*2],origin[wave*2+1]}};
                std::cout<<"Recenter20679Candidate combination="<<combination<<" api="<<(a?"D3D12":"GL")<<" wave="<<wave;
                print("localUV",uv); print("origin",o); print("default",gradient(detail,wave,0)); print("fine",gradient(detail,wave,3));
                print("originalDefault",replay.sampling[a][wave]);
                std::cout<<" originalGradientExact="<<(gradient(detail,wave,0)==replay.sampling[a][wave])
                    <<" covered=1 originalShaderUnobserved=1 productionAccepted=0\n";
            }
        }
    }
    fixtures[0]=original;
    const auto restoreGL=runGL(api),restoreNative=runNative();
    require(restoreGL==baseGL && restoreNative==baseNative,
        "restored original results exact");
    // Detail has no aggregate operator==; compare its observed packet members.
    for(unsigned combination=0;combination<4;++combination) {
        const auto& g=glDetails[0][combination]; const auto& n=nativeDetails[0][combination];
        require(g.quad==(*baseGLDetail)[0][combination].quad && g.derivative==(*baseGLDetail)[0][combination].derivative &&
            n.quad==(*baseNativeDetail)[0][combination].quad && n.derivative==(*baseNativeDetail)[0][combination].derivative,
            "restored original quad and derivative bits exact");
    }
    require(anchorWaves==6 && covered==32 && clips==24,"complete candidate and original controls");
    std::cout<<"PASS recenterOriginalAnchorWaves="<<anchorWaves<<" candidateQuadPixels="<<covered<<" unchangedClipPackets="<<clips
        <<" originalGradientPairsExact="<<originalGradientPairs<<" candidateGradientPairsExact="<<candidateGradientPairs
        <<" candidateFinePairsExact="<<candidateFinePairs<<" originalRestoreExact=1 debugLayerErrors=0"
        <<" textureNotReplayed=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";
    return 0;
}
