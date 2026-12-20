// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent fragment quotient construction, unchanged homogeneous vertices.
#define FIREDODO_WATER_EXPLICIT_QUOTIENT_TEST
#define FIREDODO_WATER_ORDER_HELPERS_ONLY
#include "firedodo_water_order20679_gpu_test.cpp"
int main(int argc,char** argv){
    using namespace firedodo_native;
    using namespace firedodo_literal_test;
    using namespace raster20679_test;
    using namespace order20679_test;
    require(argc==2,"Usage: water-quotient20679-gpu.exe normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary);WaterNormalReplay replay;
    require(readWaterNormalReplay(file,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 &&
        replay.width==width && replay.height==height && replay.primitive==23114 && replay.draw==8 && replay.localPrimitive==74,
        "original quotient fixture identity");
    setupOriginalFixture();Context context;Api api;
    std::cout<<std::setprecision(17)<<"Quotient20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" fragmentPaths=2 originalVertexOrder=1 clipsUnchanged=1 originalMipSamplesNotYetReplayed=1 productionAccepted=0\n";
    std::cout<<"Quotient20679GLAdapter renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<std::endl;
    Results baseG{},baseN{};std::unique_ptr<Details> baseGD,baseND;unsigned anchors=0,clips=0,quads=0,waves=0;
    for(unsigned path=0;path<2;++path){
        explicitQuotient=path!=0;Results g{},n{};{Quiet quiet;g=runGL(api);n=runNative();}
        if(path==0){
            baseG=g;baseN=n;baseGD=std::make_unique<Details>(glDetails);baseND=std::make_unique<Details>(nativeDetails);
            for(unsigned a=0;a<2;++a)for(unsigned w=0;w<3;++w){
                const auto selected=uv(a?n[0][1]:g[0][0]);const unsigned p=w==2?1:0,c=w==1?2:0;
                require(selected[2*w]==replay.waves[a][p][c] && selected[2*w+1]==replay.waves[a][p][c+1] &&
                    gradient(a?nativeDetails[0][1]:glDetails[0][0],w,0)==replay.sampling[a][w],"quotient original anchors exact");++anchors;
            }
        }
        for(unsigned combination=0;combination<4;++combination)for(unsigned a=0;a<2;++a){
            const auto& d=a?nativeDetails[0][combination]:glDetails[0][combination];const auto input=vertices(fixtures[0],combination,a!=0);
            const auto& emitted=a?nativeClips[0][combination]:glClips[0][combination];
            require(d.selectedCapturePixel==(a?n[0][combination]:g[0][combination]),"quotient selected scissor/full-quad exact");
            for(unsigned v=0;v<3;++v){require(emitted[v]==input[v].clip,"quotient unchanged emitted clip");
                std::cout<<"Quotient20679Clip path="<<path<<" combination="<<combination<<" api="<<(a?"D3D12":"GL")<<" vertex="<<v;
                print("clip",emitted[v]);std::cout<<" originalClipExact=1\n";++clips;}
            for(unsigned corner=0;corner<4;++corner){require(d.quad[corner][4][3]>0,"quotient quad covered");
                std::cout<<"Quotient20679Quad path="<<path<<" combination="<<combination<<" api="<<(a?"D3D12":"GL")<<" corner="<<corner;
                print("uv",uv(d.quad[corner]));print("numerator0",d.quad[corner][2]);print("numerator1",d.quad[corner][3]);
                std::cout<<" denominator="<<d.quad[corner][1][2]<<" covered=1 originalNeighborObservation=0\n";++quads;}
            for(unsigned w=0;w<3;++w){
                const auto gd=gradient(d,w,0),gf=gradient(d,w,3),gc=gradient(d,w,6);
                const auto value=[&](unsigned corner,unsigned c){return w==2?d.quad[corner][1][c]:d.quad[corner][0][2*w+c];};
                std::array<float,4> qf{},qc{};
                for(unsigned c=0;c<2;++c){qf[c]=value(3,c)-value(2,c);qf[c+2]=value(2,c)-value(0,c);
                    qc[c]=value(a?3:1,c)-value(a?2:0,c);qc[c+2]=qf[c+2];}
                require(gf==qf && gc==qc,"quotient fine/coarse quad reconstruction");
                std::cout<<"Quotient20679Wave path="<<path<<" combination="<<combination<<" api="<<(a?"D3D12":"GL")<<" wave="<<w;
                const auto selected=uv(a?n[0][combination]:g[0][combination]);print("UV",std::array<float,2>{{selected[2*w],selected[2*w+1]}});
                print("default",gd);print("fine",gf);print("coarse",gc);print("originalDefault",replay.sampling[a][w]);
                std::cout<<" fineQuadExact=1 coarseQuadExact=1 defaultFineExact="<<(gd==gf)<<" literalSourcePath="<<path
                    <<" originalShaderUnobserved=1 productionAccepted=0\n";++waves;
            }
        }
    }
    explicitQuotient=false;Results restoreG{},restoreN{};{Quiet quiet;restoreG=runGL(api);restoreN=runNative();}
    require(restoreG==baseG && restoreN==baseN,"quotient original results restore exact");
    for(unsigned c=0;c<4;++c)require(glDetails[0][c].quad==(*baseGD)[0][c].quad && glDetails[0][c].derivative==(*baseGD)[0][c].derivative &&
        nativeDetails[0][c].quad==(*baseND)[0][c].quad && nativeDetails[0][c].derivative==(*baseND)[0][c].derivative,"quotient original detail restore exact");
    require(anchors==6 && clips==48 && quads==64 && waves==48,"complete quotient controls");
    std::cout<<"PASS quotientOriginalAnchorWaves="<<anchors<<" emittedClips="<<clips<<" coveredQuadPixels="<<quads<<" gradientWaves="<<waves
        <<" originalRestoreExact=1 debugLayerErrors=0 textureNotReplayed=1 compiledInstructionEquivalenceUnproven=1"
        <<" originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}
