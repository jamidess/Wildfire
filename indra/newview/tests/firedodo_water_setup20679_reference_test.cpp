// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Offline hypotheses, NOT observations of hidden driver clip/setup operations.
#define FIREDODO_PERSPECTIVE_REFERENCE_HELPERS_ONLY
#include "firedodo_water_perspective20679_reference_test.cpp"
namespace setup20679 {
using namespace perspective20679;
struct Vertex {V clip{};std::array<Q,6> uv{};};
using Polygon=std::vector<Vertex>;
static Q distance(const Vertex& v,unsigned plane){return v.clip[2]+((plane&1)?-v.clip[plane/2]:v.clip[plane/2]);}
static Polygon original(unsigned combination){Polygon p;
    for(const auto& vertex:firedodo_literal_test::fixtures[0].vertex){Vertex v;
        const auto& c=(combination&1)?vertex.nativeClip:vertex.glClip;
        v.clip={{exactFloat(c[0]),exactFloat(c[1]),exactFloat(c[3])}};
        const auto& u=(combination==1 || combination==2)?vertex.nativeUV:vertex.glUV;
        for(unsigned i=0;i<6;++i)v.uv[i]=exactFloat(u[i]);p.push_back(v);}return p;
}
static Polygon clipped(Polygon p,const std::array<unsigned,4>& order){
    for(unsigned plane:order){Polygon next;::require(!p.empty(),"nonempty whole-primitive XY clip input");
        for(unsigned i=0;i<p.size();++i){const auto& a=p[i];const auto& b=p[(i+1)%p.size()];
            const Q da=distance(a,plane),db=distance(b,plane);
            if(da>=0)next.push_back(a);
            if((da<0 && db>0)||(da>0 && db<0)){const Q t=da/(da-db);Vertex v;
                for(unsigned c=0;c<3;++c)v.clip[c]=a.clip[c]+t*(b.clip[c]-a.clip[c]);
                for(unsigned c=0;c<6;++c)v.uv[c]=a.uv[c]+t*(b.uv[c]-a.uv[c]);
                ::require(distance(v,plane)==0 && t>0 && t<1,"exact homogeneous edge/plane intersection");next.push_back(v);}
        }p=next;
    }
    ::require(p.size()>=3 && p.size()<=7,"bounded clipped triangle polygon");
    for(const auto& v:p){::require(v.clip[2]>0,"positive clipped W");for(unsigned plane=0;plane<4;++plane)::require(distance(v,plane)>=0,"all exact XY clip constraints");}
    return p;
}
static Q snap8(const Q& position){const Q scaled=position*256;const I n=numerator(scaled),d=denominator(scaled);
    I floor=n/d;if(n<0 && n%d!=0)--floor;const Q fraction=scaled-Q(floor);
    if(fraction>Q(1)/2 || (fraction==Q(1)/2 && floor%2!=0))++floor;
    return Q(floor)/256;
}
static V screen(const Vertex& v){return {{(v.clip[0]/v.clip[2]+1)*firedodo_literal_test::width/2,
    (v.clip[1]/v.clip[2]+1)*firedodo_literal_test::height/2,1}};}
static Polygon snapped(Polygon p){for(auto& v:p){const auto s=screen(v);
    v.clip[0]=(2*snap8(s[0])/firedodo_literal_test::width-1)*v.clip[2];
    v.clip[1]=(2*snap8(s[1])/firedodo_literal_test::height-1)*v.clip[2];}return p;}
static bool trianglePoint(const std::array<Vertex,3>& vertices,unsigned corner,Point& result){
    const V p{{Q(2*(2178+(corner&1))+1)/2,Q(2*(130+corner/2)+1)/2,1}};
    std::array<V,3> s{};for(unsigned i=0;i<3;++i)s[i]=screen(vertices[i]);const Q a=area(s[0],s[1],s[2]);
    ::require(a!=0,"nondegenerate model fan triangle");
    const V lambda{{area(p,s[1],s[2])/a,area(s[0],p,s[2])/a,area(s[0],s[1],p)/a}};
    if(lambda[0]<0 || lambda[1]<0 || lambda[2]<0)return false;
    ::require(lambda[0]+lambda[1]+lambda[2]==1,"exact model partition of unity");
    M m{};for(unsigned v=0;v<3;++v)for(unsigned r=0;r<3;++r)m[r][v]=vertices[v].clip[r];
    const V rhs{{2*p[0]/firedodo_literal_test::width-1,2*p[1]/firedodo_literal_test::height-1,1}};
    result=Point{};for(unsigned v=0;v<3;++v){auto replaced=m;for(unsigned r=0;r<3;++r)replaced[r][v]=rhs[r];
        const Q t=lambda[v]/vertices[v].clip[2];::require(t==det(replaced)/det(m),"independent exact projected/homogeneous model closure");
        result.denominator+=t;for(unsigned c=0;c<6;++c)result.numerator[c]+=t*vertices[v].uv[c];}
    ::require(result.denominator>0,"positive model denominator");
    for(unsigned c=0;c<6;++c)result.uv[c]=result.numerator[c]/result.denominator;return true;
}
static Point fanPoint(const Polygon& p,unsigned root,unsigned corner){Point found;unsigned covered=0;
    for(unsigned i=1;i+1<p.size();++i){Point candidate;const std::array<Vertex,3> triangle{{p[root],p[(root+i)%p.size()],p[(root+i+1)%p.size()]}};
        if(!trianglePoint(triangle,corner,candidate))continue;
        if(covered)::require(candidate.uv==found.uv,"model boundary fan triangles agree exactly");found=candidate;++covered;}
    ::require(covered>0,"all four fixed pixel centers covered by model");return found;
}
static void printUV(const std::array<Q,6>& uv){std::array<float,6> f{};for(unsigned c=0;c<6;++c)f[c]=rounded(uv[c]);
    raster20679_test::print("roundedUV",f);std::cout<<" referenceUV=";
    for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<std::setprecision(50)<<decimal(uv[c]);std::cout<<std::setprecision(17);}
}
#ifndef FIREDODO_SETUP_REFERENCE_HELPERS_ONLY
int main(int argc,char** argv){try{using namespace setup20679;using namespace raster20679_test;
    ::require(argc==2,"Usage: water-setup20679-reference.exe original-raster.log");setupOriginalFixture();
    std::ifstream file(argv[1]);::require(file.good(),"original independently measured raster input");
    file.seekg(0,std::ios::end);const auto bytes=file.tellg();::require(bytes>0 && bytes<=1048576,"bounded model input");file.seekg(0);
    std::array<std::array<std::array<std::array<float,6>,4>,2>,4> observed{};
    std::array<std::array<std::array<bool,4>,2>,4> seen{};unsigned identity=0,completed=0,records=0;std::string line;
    while(std::getline(file,line)){::require(line.size()<4096,"bounded model input row");
        if(line.rfind("Raster20679Input ",0)==0){const auto r=fields(line);::require(r.at("frame")=="20679" && r.at("pixel")=="2178,131" &&
            r.at("extent")=="3841,1978" && r.at("primitive")=="23114" && r.at("draw")=="8" && r.at("local")=="74" && r.at("originalNeighborQuadAvailable")=="0","model original identity");++identity;}
        if(line.rfind("PASS rasterQuads=",0)==0){const auto r=fields(line);::require(r.at("rasterQuads")=="32" && r.at("ownUVWaveAnchorsExact")=="6" &&
            r.at("ownGradientWaveAnchorsExact")=="6" && r.at("originalNeighborQuadReplayed")=="0" && r.at("productionAccepted")=="0" && r.at("parityCertified")=="0","complete original diagnostic");++completed;}
        if(line.rfind("Raster20679Quad ",0)!=0)continue;const auto r=fields(line);const unsigned comb=index(r.at("combination"),4),corner=index(r.at("corner"),4);
        ::require(r.at("api")=="GL" || r.at("api")=="D3D12","model observed API");const unsigned a=unsigned(r.at("api")=="D3D12");
        ::require(!seen[comb][a][corner] && r.at("covered")=="1" && r.at("originalNeighborObservation")=="0","unique model input quad");
        const auto pixel=values<2>(r.at("pixel"));::require(pixel[0]==float(2178+(corner&1)) && pixel[1]==float(130+corner/2),"original model pixel centers");
        observed[comb][a][corner]=values<6>(r.at("uv"));seen[comb][a][corner]=true;++records;}
    ::require(identity==1 && completed==1 && records==32,"complete input before model arithmetic");
    unsigned snapChecks=0;for(int n=-4;n<=4;++n){::require(snap8(Q(2*n+1)/512)==Q((n%2==0)?n:n+1)/256,"positive/negative subpixel ties-to-even");++snapChecks;}
    for(int n=-4;n<=4;++n){::require(snap8(Q(n)/256)==Q(n)/256,"subpixel lattice identity");++snapChecks;}
    std::cout<<std::setprecision(17)<<"Setup20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" models=4 subpixelBits=8 rounding=nearestEven clipping=exactXY observedQuads=32 snapSelfChecks="<<snapChecks
        <<" chosenBeforeComparison=1 fittedPixelOffset=0 GPUNotExecuted=1 hiddenDriverVerticesObserved=0 productionAccepted=0\n";
    const std::array<const char*,4> names{{"originalExact","clipExact","snapOriginal8","snapClipped8"}};
    std::array<unsigned,4> glMatches{},nativeMatches{},idealChanged{};std::array<double,4> maxGL{},maxNative{};
    unsigned clipOrderComponents=0,rootComponents=0,modelComponents=0,fanChanges=0;
    for(unsigned comb=0;comb<4;++comb){const auto source=original(comb);const auto clip=clipped(source,{{0,1,2,3}});
        std::array<unsigned,4> planes{{0,1,2,3}};
        do{const auto candidate=clipped(source,planes);::require(candidate.size()==clip.size(),"clip plane orders preserve polygon count");
            for(const auto& v:candidate){bool found=false;for(const auto& ref:clip)found|=v.clip==ref.clip && v.uv==ref.uv;::require(found,"clip plane orders preserve exact polygon vertices");}
            for(unsigned corner=0;corner<4;++corner){const auto ref=evaluate(firedodo_literal_test::fixtures[0],comb,2178+(corner&1),130+corner/2,true);
                for(unsigned root=0;root<candidate.size();++root){const auto point=fanPoint(candidate,root,corner);
                    ::require(point.uv==ref.uv && point.numerator==ref.numerator && point.denominator==ref.denominator,"whole-primitive exact clipping preserves perspective planes for all fan roots");rootComponents+=6;}
                clipOrderComponents+=6;}
        }while(std::next_permutation(planes.begin(),planes.end()));
        const std::array<setup20679::Polygon,4> models{{source,clip,snapped(source),snapped(clip)}};
        for(unsigned model=0;model<4;++model){const auto& polygon=models[model];
            for(unsigned v=0;v<polygon.size();++v){const auto s=screen(polygon[v]);std::cout<<"Setup20679Vertex combination="<<comb<<" model="<<names[model]<<" vertex="<<v<<" of="<<polygon.size()<<" xyw=";
                for(unsigned c=0;c<3;++c)std::cout<<(c?",":"")<<std::setprecision(50)<<decimal(polygon[v].clip[c]);std::cout<<" uv=";
                for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<decimal(polygon[v].uv[c]);std::cout<<" screen="<<decimal(s[0])<<','<<decimal(s[1])<<std::setprecision(17)<<" modeledNotObserved=1\n";}
            std::array<std::array<float,6>,4> quantized{};
            for(unsigned corner=0;corner<4;++corner){const auto point=fanPoint(polygon,0,corner);
                const auto ideal=evaluate(firedodo_literal_test::fixtures[0],comb,2178+(corner&1),130+corner/2,true);
                std::cout<<"Setup20679Point combination="<<comb<<" model="<<names[model]<<" corner="<<corner<<" root=0";printUV(point.uv);
                std::cout<<" covered=1 independentModelsExact=1 modelNotParity=1\n";modelComponents+=6;
                for(unsigned c=0;c<6;++c){quantized[corner][c]=rounded(point.uv[c]);idealChanged[model]+=point.uv[c]!=ideal.uv[c];}
                for(unsigned a=0;a<2;++a){unsigned matched=0;std::array<double,6> error{};
                    for(unsigned c=0;c<6;++c){const Q gap=exactFloat(std::nextafter(quantized[corner][c],std::numeric_limits<float>::infinity()))-exactFloat(quantized[corner][c]);
                        matched+=observed[comb][a][corner][c]==quantized[corner][c];error[c]=((exactFloat(observed[comb][a][corner][c])-point.uv[c])/gap).convert_to<double>();
                        (a?maxNative[model]:maxGL[model])=std::max(a?maxNative[model]:maxGL[model],std::abs(error[c]));}
                    (a?nativeMatches[model]:glMatches[model])+=matched;
                    std::cout<<"Setup20679Compare combination="<<comb<<" model="<<names[model]<<" api="<<(a?"D3D12":"GL")<<" corner="<<corner;print("observedUV",observed[comb][a][corner]);
                    std::cout<<" errorULP=";for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<error[c];std::cout<<" nearestRoundedComponents="<<matched<<" of=6 originalObservationUnchanged=1\n";
                }
                if(model==3)for(unsigned root=1;root<polygon.size();++root){const auto alternative=fanPoint(polygon,root,corner);unsigned changed=0;
                    for(unsigned c=0;c<6;++c)changed+=alternative.uv[c]!=point.uv[c];fanChanges+=changed;
                    std::cout<<"Setup20679Fan combination="<<comb<<" corner="<<corner<<" root="<<root;printUV(alternative.uv);
                    std::cout<<" changedFromRoot0="<<changed<<" rootNotFitted=1\n";}
            }
            for(unsigned wave=0;wave<3;++wave){std::array<float,4> fine{};for(unsigned c=0;c<2;++c){fine[c]=quantized[3][2*wave+c]-quantized[2][2*wave+c];fine[c+2]=quantized[2][2*wave+c]-quantized[0][2*wave+c];}
                std::cout<<"Setup20679Wave combination="<<comb<<" model="<<names[model]<<" wave="<<wave;print("quantizedFine",fine);std::cout<<" bottomLeftDy=1 implicitFootprintNotCertified=1\n";}
        }
    }
    for(unsigned model=0;model<4;++model)std::cout<<"Setup20679Summary model="<<names[model]<<" of=96 GLNearest="<<glMatches[model]<<" nativeNearest="<<nativeMatches[model]
        <<" changedFromIdeal="<<idealChanged[model]<<" maxGLErrorULP="<<maxGL[model]<<" maxNativeErrorULP="<<maxNative[model]<<" noModelSelected=1 parityCertified=0\n";
    ::require(modelComponents==384 && clipOrderComponents==2304 && idealChanged[0]==0 && idealChanged[1]==0,"complete bounded model controls");
    std::cout<<"PASS setupModelComponents="<<modelComponents<<" clipOrderComponents="<<clipOrderComponents<<" fanRootClosureComponents="<<rootComponents<<" snappedFanChangedComponents="<<fanChanges
        <<" textureNotReplayed=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: setup model exception: "<<error.what()<<std::endl;return 1;}}
#endif
