// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only fixed hypotheses for separately exported noperspective basis.
// No driver weights, original implicit internals, pixel offsets or fits inferred.
#define FIREDODO_SETUP_REFERENCE_HELPERS_ONLY
#include "firedodo_water_setup20679_reference_test.cpp"
namespace basismodel20679 {
using namespace setup20679;
struct Vertex {V clip{},basis{};};
using Polygon=std::vector<Vertex>;
static V projected(const V& clip){return {{(clip[0]/clip[2]+1)*firedodo_literal_test::width/2,
    (clip[1]/clip[2]+1)*firedodo_literal_test::height/2,1}};}
static V at(const setup20679::Polygon& original,const V& pixel){
    std::array<V,3> s{};M m{};for(unsigned v=0;v<3;++v){s[v]=screen(original[v]);for(unsigned r=0;r<3;++r)m[r][v]=original[v].clip[r];}
    const Q a=area(s[0],s[1],s[2]);V lambda{{area(pixel,s[1],s[2])/a,area(s[0],pixel,s[2])/a,area(s[0],s[1],pixel)/a}};
    const V rhs{{2*pixel[0]/firedodo_literal_test::width-1,2*pixel[1]/firedodo_literal_test::height-1,1}};
    for(unsigned v=0;v<3;++v){auto replaced=m;for(unsigned r=0;r<3;++r)replaced[r][v]=rhs[r];
        ::require(lambda[v]==det(replaced)/det(m)*original[v].clip[2],"independent projected/homogeneous affine basis");}
    ::require(lambda[0]+lambda[1]+lambda[2]==1,"exact ideal basis partition");return lambda;
}
static Polygon lift(const setup20679::Polygon& original,const setup20679::Polygon& polygon){Polygon out;
    for(const auto& vertex:polygon)out.push_back({vertex.clip,at(original,screen(vertex))});return out;}
static Polygon snapped(Polygon polygon){for(auto& vertex:polygon){const auto s=projected(vertex.clip);
    vertex.clip[0]=(2*snap8(s[0])/firedodo_literal_test::width-1)*vertex.clip[2];
    vertex.clip[1]=(2*snap8(s[1])/firedodo_literal_test::height-1)*vertex.clip[2];}return polygon;}
static V fanPoint(const Polygon& polygon,unsigned root,unsigned corner){
    const V pixel{{Q(2*(2178+(corner&1))+1)/2,Q(2*(130+corner/2)+1)/2,1}};V found{};unsigned covered=0;
    for(unsigned i=1;i+1<polygon.size();++i){const std::array<Vertex,3> t{{polygon[root],polygon[(root+i)%polygon.size()],polygon[(root+i+1)%polygon.size()]}};
        std::array<V,3> s{};for(unsigned v=0;v<3;++v)s[v]=projected(t[v].clip);const Q a=area(s[0],s[1],s[2]);
        ::require(a!=0,"nondegenerate fixed basis fan");const V lambda{{area(pixel,s[1],s[2])/a,area(s[0],pixel,s[2])/a,area(s[0],s[1],pixel)/a}};
        if(lambda[0]<0 || lambda[1]<0 || lambda[2]<0)continue;V result{};
        for(unsigned v=0;v<3;++v)for(unsigned c=0;c<3;++c)result[c]+=lambda[v]*t[v].basis[c];
        ::require(result[0]+result[1]+result[2]==1,"modeled affine basis exact sum");
        if(covered)::require(result==found,"fixed pixel on fan boundary has unique modeled basis");found=result;++covered;
    }::require(covered>0,"fixed basis pixel covered by every model/fan");return found;
}
static void printQ(const char* name,const V& value){std::cout<<' '<<name<<'=';
    for(unsigned c=0;c<3;++c)std::cout<<(c?",":"")<<std::setprecision(30)<<decimal(value[c]);std::cout<<std::setprecision(17);}
static std::array<float,3> roundV(const V& value){return {{rounded(value[0]),rounded(value[1]),rounded(value[2])}};}
static void printErrors(const char* name,const std::array<double,3>& errors){std::cout<<' '<<name<<'=';
    for(unsigned c=0;c<3;++c)std::cout<<(c?",":"")<<errors[c];}
}
#ifndef FIREDODO_BASISMODEL_REFERENCE_HELPERS_ONLY
int main(int argc,char** argv){try{
    using namespace basismodel20679;using namespace raster20679_test;
    ::require(argc==2,"Usage: water-basismodel20679-reference.exe vertexplanes-gpu.log");setupOriginalFixture();
    std::ifstream file(argv[1]);::require(file.good(),"unchanged private vertex/basis archive");
    file.seekg(0,std::ios::end);const auto bytes=file.tellg();::require(bytes>0 && bytes<=1048576,"bounded basis archive");file.seekg(0);
    using Observed=std::array<std::array<std::array<std::array<float,4>,4>,2>,4>;
    Observed observed{};std::array<std::array<std::array<bool,4>,2>,4> seen{};
    std::array<std::array<std::array<bool,3>,2>,4> vsSeen{};unsigned identity=0,completion=0,quads=0,vs=0;std::string line;
    while(std::getline(file,line)){::require(line.size()<4096,"bounded basis archive row");
        ::require(line.find("FAIL:")==std::string::npos && line.find("truncated")==std::string::npos,"untruncated successful source archive");
        if(line.rfind("VertexPlanes20679Input ",0)==0){const auto r=fields(line);
            for(const auto& gate:std::array<std::pair<const char*,const char*>,11>{{{"frame","20679"},{"pixel","2178,131"},{"extent","3841,1978"},
                {"primitive","23114"},{"draw","8"},{"local","74"},{"sameVSBinaryCompanions","1"},{"originalImplicitInternalsUnobserved","1"},
                {"rawBasisNotRenormalized","1"},{"perPixelFit","0"},{"productionAccepted","0"}}})::require(r.at(gate.first)==gate.second,"original basis fixture identity/limitations");++identity;}
        if(line.rfind("PASS vertexPlanePackets=",0)==0){const auto r=fields(line);
            for(const auto& gate:std::array<std::pair<const char*,const char*>,10>{{{"vertexPlanePackets","24"},{"coveredBasisQuads","32"},{"exactPartitions","224"},
                {"originalAnchorWaves","6"},{"baselineExact","1"},{"restoreExact","1"},{"debugLayerErrors","0"},
                {"hiddenInterpolationWeightsUnobserved","1"},{"productionAccepted","0"},{"parityCertified","0"}}})::require(r.at(gate.first)==gate.second,"complete private basis observation");++completion;}
        const bool vertex=line.rfind("VertexPlanes20679VS ",0)==0,quad=line.rfind("VertexPlanes20679Quad ",0)==0;
        if(!vertex && !quad)continue;const auto r=fields(line);const unsigned comb=index(r.at("combination"),4);
        ::require(r.at("api")=="GL" || r.at("api")=="D3D12","basis observed API");const unsigned a=unsigned(r.at("api")=="D3D12");
        if(vertex){const unsigned v=index(r.at("vertex"),3);::require(!vsSeen[comb][a][v],"unique source VS basis");
            const auto input=firedodo_literal_test::vertices(firedodo_literal_test::fixtures[0],comb,a!=0);const auto& source=input[v];
            ::require(values<4>(r.at("clip"))==source.clip && values<1>(r.at("sourceW"))[0]==source.sourceW,"unchanged source emitted clip/W");
            std::array<float,6> uv{};for(unsigned c=0;c<6;++c)uv[c]=c<4?source.uv[c]:source.tail[c-4];
            ::require(values<6>(r.at("uploadedUV"))==uv,"unchanged original uploaded UV");const auto b=values<3>(r.at("actualBasis"));
            for(unsigned c=0;c<3;++c)::require(b[c]==float(c==v),"source VS one-hot basis");vsSeen[comb][a][v]=true;++vs;
        }else{const unsigned corner=index(r.at("corner"),4);::require(!seen[comb][a][corner],"unique covered basis quad");
            const auto pixel=values<2>(r.at("pixel"));::require(pixel[0]==float(2178+(corner&1)) && pixel[1]==float(130+corner/2),"fixed original quad center");
            const auto basis=values<4>(r.at("rawBasis"));::require(basis[3]==1 && r.at("baselineExact")=="1" && r.at("originalNeighborObservation")=="0","covered unchanged private raw basis");
            for(unsigned c=0;c<3;++c)::require(basis[c]>=0 && basis[c]<=1,"bounded raw basis, not renormalized");
            observed[comb][a][corner]=basis;seen[comb][a][corner]=true;++quads;
        }
    }::require(identity==1 && completion==1 && quads==32 && vs==24,"complete source before basis model arithmetic");
    std::cout<<std::setprecision(17)<<"BasisModel20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" models=4 subpixelBits=8 rounding=nearestEven clipping=exactXY affineNoperspective=1 sourceVSOneHot=24 observedQuads=32"
        <<" allFanRoots=1 rawBasisNotRenormalized=1 chosenBeforeComparison=1 fittedPixelOffset=0 closedRoundingIntervals=1 GPUNotExecuted=1 hiddenWeightsObserved=0 productionAccepted=0\n";
    std::array<unsigned,2> normalizedExcluded{};
    for(unsigned comb=0;comb<4;++comb)for(unsigned a=0;a<2;++a)for(unsigned corner=0;corner<4;++corner){Q sum=0,lower=0,upper=0;
        for(unsigned c=0;c<3;++c){const float f=observed[comb][a][corner][c];sum+=exactFloat(f);
            lower+=(exactFloat(std::nextafter(f,-std::numeric_limits<float>::infinity()))+exactFloat(f))/2;
            upper+=(exactFloat(std::nextafter(f,std::numeric_limits<float>::infinity()))+exactFloat(f))/2;}
        const bool notExcluded=lower<=1 && upper>=1;normalizedExcluded[a]+=!notExcluded;
        std::cout<<"BasisModel20679Observed combination="<<comb
        <<" api="<<(a?"D3D12":"GL")<<" corner="<<corner;print("rawBasis",observed[comb][a][corner]);
        std::cout<<std::setprecision(30)<<" sum="<<decimal(sum)<<" roundSumMin="<<decimal(lower)<<" roundSumMax="<<decimal(upper)
            <<std::setprecision(17)<<" normalizedNearestNotExcluded="<<notExcluded<<" closedBoundsOnly=1 originalNeighborObservation=0 sourceBitsUnchanged=1\n";}
    constexpr std::array<const char*,4> names{{"originalExact","clipExact","snapOriginal8","snapClipped8"}};
    std::array<std::array<std::array<unsigned,2>,5>,4> matches{},wholeMatches{};std::array<std::array<std::array<double,2>,5>,4> maxError{};
    unsigned modelVertices=0,modelPoints=0,comparisons=0,exactComponents=0,changedFans=0,clipOrders=0;
    for(unsigned comb=0;comb<4;++comb){const auto source=setup20679::original(comb),clip=clipped(source,{{0,1,2,3}});
        const auto original=lift(source,source),clippedBasis=lift(source,clip);std::array<unsigned,4> order{{0,1,2,3}};
        do{const auto candidate=lift(source,clipped(source,order));::require(candidate.size()==clippedBasis.size(),"exact clip order size");
            for(const auto& v:candidate){bool found=false;for(const auto& ref:clippedBasis)found|=v.clip==ref.clip && v.basis==ref.basis;::require(found,"exact clip-order basis polygon invariant");}
            for(unsigned root=0;root<candidate.size();++root)for(unsigned corner=0;corner<4;++corner){const auto result=basismodel20679::fanPoint(candidate,root,corner);
                ::require(result==basismodel20679::fanPoint(original,0,corner),"exact XY clipping preserves affine basis for every root");clipOrders+=3;}
        }while(std::next_permutation(order.begin(),order.end()));
        const std::array<basismodel20679::Polygon,4> models{{original,clippedBasis,basismodel20679::snapped(original),basismodel20679::snapped(clippedBasis)}};
        for(unsigned model=0;model<4;++model){const auto& polygon=models[model];
            for(unsigned v=0;v<polygon.size();++v){std::cout<<"BasisModel20679Vertex combination="<<comb<<" model="<<names[model]<<" vertex="<<v<<" of="<<polygon.size();
                printQ("xyw",polygon[v].clip);printQ("basis",polygon[v].basis);printQ("screen",projected(polygon[v].clip));std::cout<<" modeledNotObserved=1\n";++modelVertices;}
            for(unsigned root=0;root<polygon.size();++root)for(unsigned corner=0;corner<4;++corner){const auto b=basismodel20679::fanPoint(polygon,root,corner),base=basismodel20679::fanPoint(polygon,0,corner);
                unsigned changed=0;for(unsigned c=0;c<3;++c)changed+=b[c]!=base[c];if(root)changedFans+=changed;
                if(model<2){::require(b==basismodel20679::fanPoint(original,0,corner),"unclipped/exact-clipped ideal affine basis agrees");exactComponents+=3;}
                const auto quantized=roundV(b);std::cout<<"BasisModel20679Point combination="<<comb<<" model="<<names[model]<<" root="<<root<<" corner="<<corner;
                printQ("referenceBasis",b);print("roundedBasis",quantized);
                for(unsigned a=0;a<2;++a){std::array<float,3> raw{};std::array<double,3> errors{};unsigned nearest=0;
                    for(unsigned c=0;c<3;++c){raw[c]=observed[comb][a][corner][c];const Q gap=exactFloat(std::nextafter(quantized[c],std::numeric_limits<float>::infinity()))-exactFloat(quantized[c]);
                        errors[c]=((exactFloat(raw[c])-b[c])/gap).convert_to<double>();nearest+=raw[c]==quantized[c];
                        maxError[model][root][a]=std::max(maxError[model][root][a],std::abs(errors[c]));++comparisons;}
                    matches[model][root][a]+=nearest;wholeMatches[model][root][a]+=nearest==3;printErrors(a?"nativeErrorULP":"GLErrorULP",errors);
                    std::cout<<(a?" nativeNearest=":" GLNearest=")<<nearest;
                }std::cout<<" changedFromRoot0="<<changed<<" rootNotFitted=1 covered=1 modelNotParity=1\n";++modelPoints;
            }
        }
    }
    for(unsigned model=0;model<4;++model)for(unsigned root=0;root<(model%2?5u:3u);++root)for(unsigned a=0;a<2;++a)
        std::cout<<"BasisModel20679Summary model="<<names[model]<<" root="<<root<<" api="<<(a?"D3D12":"GL")<<" of=48 nearest="<<matches[model][root][a]
            <<" wholeBasisExact="<<wholeMatches[model][root][a]<<" points=16 maxErrorULP="<<maxError[model][root][a]<<" noModelSelected=1 parityCertified=0\n";
    ::require(modelVertices==64 && modelPoints==256 && comparisons==1536 && exactComponents==384 && clipOrders==5760,"complete fixed models/all roots/basis comparisons");
    std::cout<<"PASS basisModelVertices="<<modelVertices<<" basisModelPoints="<<modelPoints<<" basisComparisonComponents="<<comparisons<<" exactUnsnappedComponents="<<exactComponents
        <<" clipOrderBasisComponents="<<clipOrders<<" changedFanComponents="<<changedFans<<" GLNormalizedNearestExcluded="<<normalizedExcluded[0]
        <<" nativeNormalizedNearestExcluded="<<normalizedExcluded[1]<<" textureNotReplayed=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: basis model: "<<error.what()<<'\n';return 1;}}
#endif
