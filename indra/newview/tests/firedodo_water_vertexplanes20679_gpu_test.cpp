// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Private same-VS exports. Neither exported one-hot basis nor this ideal model
// is a certificate of hardware's hidden interpolation weights/instructions.
#define FIREDODO_WATER_VERTEX_PLANE_EXPORT_TEST
#define FIREDODO_PERSPECTIVE_REFERENCE_HELPERS_ONLY
#include "firedodo_water_perspective20679_reference_test.cpp"
#include <memory>
namespace vertexplanes20679 {
using namespace perspective20679;
using namespace firedodo_literal_test;
struct Quiet {std::ostringstream stream;std::streambuf* previous=std::cout.rdbuf(stream.rdbuf());~Quiet(){std::cout.rdbuf(previous);}};
static std::array<float,6> uv(const Packet& p){return {{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}};}
static bool same(const Detail& a,const Detail& b){return a.quad==b.quad && a.derivative==b.derivative &&
    a.selectedCapturePixel==b.selectedCapturePixel && a.neighbor==b.neighbor;}
static V weights(unsigned comb,unsigned corner){
    std::array<V,3> s{};
    for(unsigned v=0;v<3;++v){const auto& clip=(comb&1)?fixtures[0].vertex[v].nativeClip:fixtures[0].vertex[v].glClip;
        const Q w=exactFloat(clip[3]);s[v]={{(exactFloat(clip[0])/w+1)*width/2,(exactFloat(clip[1])/w+1)*height/2,1}};}
    const V p{{Q(2*(2178+(corner&1))+1)/2,Q(2*(130+corner/2)+1)/2,1}};
    const Q a=area(s[0],s[1],s[2]);const V r{{area(p,s[1],s[2])/a,area(s[0],p,s[2])/a,area(s[0],s[1],p)/a}};
    ::require(r[0]+r[1]+r[2]==1,"exact ideal screen partition");return r;
}
static Q spacing(const Q& q){const float f=rounded(q);return exactFloat(std::nextafter(f,std::numeric_limits<float>::infinity()))-exactFloat(f);}
struct Terms {Q vertex,basis,remaining,total;};
static Terms partition(const V& lambda,const std::array<float,4>& basis,const V& ideal,const V& emitted,float observed){
    Q n=0,m=0,b=0;for(unsigned v=0;v<3;++v){n+=lambda[v]*ideal[v];m+=lambda[v]*emitted[v];b+=exactFloat(basis[v])*emitted[v];}
    const Terms r{m-n,b-m,exactFloat(observed)-b,exactFloat(observed)-n};
    ::require(r.vertex+r.basis+r.remaining==r.total,"exact rational predivision partition");return r;
}
static void report(const Terms& t,const Q& gap){std::cout<<" vertexULP="<<decimal(t.vertex/gap)<<" basisULP="<<decimal(t.basis/gap)
    <<" remainingULP="<<decimal(t.remaining/gap)<<" totalULP="<<decimal(t.total/gap)<<" exactClosure=1 hiddenWeightsUnobserved=1\n";}
}
int main(int argc,char** argv){try{
    using namespace firedodo_native;using namespace firedodo_literal_test;using namespace raster20679_test;
    using namespace perspective20679;using namespace vertexplanes20679;
    ::require(argc==2,"Usage: water-vertexplanes20679-gpu.exe normal-depth.wnrp");
    std::ifstream file(argv[1],std::ios::binary);WaterNormalReplay replay;
    ::require(readWaterNormalReplay(file,replay) && replay.frame==20679 && replay.x==2178 && replay.y==131 &&
        replay.width==width && replay.height==height && replay.primitive==23114 && replay.draw==8 && replay.localPrimitive==74,
        "unchanged original packet identity before GPU allocation");
    setupOriginalFixture();Context context;Api api;
    Results baseG{},baseN{};{Quiet quiet;baseG=runGL(api);baseN=runNative();}
    const auto gd=std::make_unique<Details>(glDetails),nd=std::make_unique<Details>(nativeDetails);
    const auto gc=glClips,nc=nativeClips;const auto gp=planeGLPayload;const auto np=nativePayload;
    exportVertexPlanes=true;Results g{},n{};{Quiet quiet;g=runGL(api);n=runNative();}
    ::require(g==baseG && n==baseN && glClips==gc && nativeClips==nc && planeGLPayload==gp && nativePayload==np,
        "opt-in exports leave selected results and original VS payload bits unchanged");
    std::cout<<std::setprecision(17)<<"VertexPlanes20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" sameVSBinaryCompanions=1 originalImplicitInternalsUnobserved=1 rawBasisNotRenormalized=1 perPixelFit=0 productionAccepted=0\n";
    std::cout<<"VertexPlanes20679GLAdapter renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<'\n';
    unsigned anchors=0,verticesExported=0,quads=0,closures=0,nearestVS=0;
    std::array<std::array<Decimal,4>,2> maxima{};
    for(unsigned a=0;a<2;++a)for(unsigned w=0;w<3;++w){const auto selected=vertexplanes20679::uv(a?n[0][1]:g[0][0]);
        const unsigned p=w==2?1:0,c=w==1?2:0;
        ::require(selected[2*w]==replay.waves[a][p][c] && selected[2*w+1]==replay.waves[a][p][c+1] &&
            gradient(a?nativeDetails[0][1]:glDetails[0][0],w,0)==replay.sampling[a][w],"six untouched original UV/gradient anchors");++anchors;}
    for(unsigned comb=0;comb<4;++comb)for(unsigned a=0;a<2;++a){
        const char* apiName=a?"D3D12":"GL";const auto input=vertices(fixtures[0],comb,a!=0);
        const auto& detail=a?nativeDetails[0][comb]:glDetails[0][comb];
        ::require(same(detail,a?(*nd)[0][comb]:(*gd)[0][comb]),"all original quad/derivative/neighbor bits unchanged by basis draw");
        std::array<V,6> idealN{},actualN{};V idealD{},actualD{};
        for(unsigned v=0;v<3;++v){
            // GL and native storage layouts differ only in length; export all six
            // predivided N components and D without inferring a reciprocal opcode.
            const auto get=[&](unsigned c){return a?nativePayload[0][comb][v][c]:planeGLPayload[0][comb][v][c];};
            std::array<float,6> sourceUV{},actual{};std::array<float,4> clip{};std::array<float,3> basis{};
            for(unsigned c=0;c<4;++c)clip[c]=get(c);
            ::require(clip==input[v].clip,"same-VS clip unchanged");
            for(unsigned c=0;c<6;++c){sourceUV[c]=c<4?input[v].uv[c]:input[v].tail[c-4];actual[c]=get(4+c);
                idealN[c][v]=exactFloat(sourceUV[c])/exactFloat(input[v].sourceW);actualN[c][v]=exactFloat(actual[c]);
                nearestVS+=actual[c]==rounded(idealN[c][v]);}
            idealD[v]=Q(1)/exactFloat(input[v].sourceW);actualD[v]=exactFloat(get(10));nearestVS+=get(10)==rounded(idealD[v]);
            ::require(get(11)==0 && get(10)>0,"finite positive actual VS reciprocal-W and unused zero");
            for(unsigned c=0;c<3;++c){basis[c]=a?planeNativeBasisPayload[0][comb][v][10+c]:planeGLPayload[0][comb][v][12+c];
                ::require(basis[c]==float(c==v),"actual VS one-hot basis");}
            if(a){const auto& companion=planeNativeBasisPayload[0][comb][v];
                for(unsigned c=0;c<4;++c)::require(companion[c]==clip[c],"companion emitted clip exact");
                for(unsigned c=0;c<6;++c)::require(companion[4+c]==sourceUV[c],"same-native-VS original UV exact");}
            std::cout<<"VertexPlanes20679VS combination="<<comb<<" api="<<apiName<<" vertex="<<v;
            print("clip",clip);print("uploadedUV",sourceUV);print("actualN",actual);print("actualBasis",basis);
            std::cout<<" sourceW="<<input[v].sourceW<<" actualD="<<get(10)<<" originalUVObserved="<<a
                <<" emittedClipExact=1 oneHotExact=1 originalImplicitInternalsUnobserved=1\n";++verticesExported;
        }
        for(unsigned corner=0;corner<4;++corner){const auto lambda=weights(comb,corner);const auto ideal=evaluate(fixtures[0],comb,2178+(corner&1),130+corner/2,true);
            const auto& basis=a?planeNativeBasis[0][comb][corner]:planeGLBasis[0][comb][corner];const auto& packet=detail.quad[corner];
            ::require(basis[3]==1 && packet[4][3]>0,"four-pixel raw basis coverage");
            std::array<float,6> numerator{};for(unsigned c=0;c<6;++c)numerator[c]=c<4?packet[2][c]:packet[3][c-4];
            std::cout<<"VertexPlanes20679Quad combination="<<comb<<" api="<<apiName<<" corner="<<corner<<" pixel="<<2178+(corner&1)<<','<<130+corner/2;
            print("rawBasis",basis);print("numerator",numerator);print("implicitUV",vertexplanes20679::uv(packet));
            std::cout<<" denominator="<<packet[1][2]<<" baselineExact=1 originalNeighborObservation=0\n";++quads;
            for(unsigned c=0;c<7;++c){const bool d=c==6;const auto& iv=d?idealD:idealN[c];const auto& ev=d?actualD:actualN[c];
                Q independently=0;for(unsigned v=0;v<3;++v)independently+=lambda[v]*iv[v];
                const Q reference=d?ideal.denominator:ideal.numerator[c];::require(independently==reference,"independent homogeneous/projected ideal plane exact");
                const auto terms=partition(lambda,basis,iv,ev,d?packet[1][2]:numerator[c]);const Q gap=spacing(reference);
                std::cout<<std::setprecision(50)<<"VertexPlanes20679Partition combination="<<comb<<" api="<<apiName<<" corner="<<corner
                    <<" component="<<c<<" plane="<<(d?"D":"N");report(terms,gap);std::cout<<std::setprecision(17);++closures;
                const std::array<Q,4> t{{terms.vertex,terms.basis,terms.remaining,terms.total}};
                for(unsigned k=0;k<4;++k){const Decimal value=decimal(abs(t[k]/gap));if(value>maxima[a][k])maxima[a][k]=value;}
            }
        }
    }
    exportVertexPlanes=false;Results restoreG{},restoreN{};{Quiet quiet;restoreG=runGL(api);restoreN=runNative();}
    ::require(restoreG==baseG && restoreN==baseN && glClips==gc && nativeClips==nc && planeGLPayload==gp && nativePayload==np,"original results/VS bits restored");
    for(unsigned comb=0;comb<4;++comb)::require(same(glDetails[0][comb],(*gd)[0][comb]) && same(nativeDetails[0][comb],(*nd)[0][comb]),"original quad/derivative/neighbor restore");
    for(unsigned a=0;a<2;++a)std::cout<<std::setprecision(50)<<"VertexPlanes20679Maximum api="<<(a?"D3D12":"GL")<<" vertexULP="<<maxima[a][0]
        <<" basisULP="<<maxima[a][1]<<" remainingULP="<<maxima[a][2]<<" totalULP="<<maxima[a][3]<<" planeOwnUpwardSpacing=1 hiddenStageAttribution=0\n";
    ::require(verticesExported==24 && quads==32 && closures==224 && anchors==6,"complete original private vertex/basis exports");
    std::cout<<"PASS vertexPlanePackets="<<verticesExported<<" coveredBasisQuads="<<quads<<" exactPartitions="<<closures<<" originalAnchorWaves="<<anchors
        <<" nearestVSProducts="<<nearestVS<<" of=168 baselineExact=1 restoreExact=1 debugLayerErrors=0 vertexOpcodeUnobserved=1"
        <<" hiddenInterpolationWeightsUnobserved=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: vertex planes: "<<error.what()<<'\n';return 1;}}
