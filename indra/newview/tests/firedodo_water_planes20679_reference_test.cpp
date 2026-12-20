// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Offline comparison of exported diagnostic planes, not hidden implicit varyings.
#define FIREDODO_PERSPECTIVE_REFERENCE_HELPERS_ONLY
#include "firedodo_water_perspective20679_reference_test.cpp"
namespace planes20679 {
using namespace perspective20679;
struct Observed {std::array<float,6> uv{},numerator{};float denominator=0;bool seen=false;};
static std::uint32_t bits(float v){std::uint32_t r=0;std::memcpy(&r,&v,4);return r;}
static Q spacing(const Q& v){const float f=rounded(v);return exactFloat(std::nextafter(f,std::numeric_limits<float>::infinity()))-exactFloat(f);}
template<unsigned N>static void printQ(const char* name,const std::array<Q,N>& v){std::cout<<' '<<name<<'=';
    for(unsigned c=0;c<N;++c)std::cout<<(c?",":"")<<std::setprecision(50)<<decimal(v[c]);std::cout<<std::setprecision(17);}
template<unsigned N>static void printD(const char* name,const std::array<double,N>& v){std::cout<<' '<<name<<'=';
    for(unsigned c=0;c<N;++c)std::cout<<(c?",":"")<<v[c];}
}
int main(int argc,char** argv){try{using namespace planes20679;using namespace raster20679_test;
    ::require(argc==2,"Usage: water-planes20679-reference.exe quotient-raster.log");setupOriginalFixture();
    std::ifstream file(argv[1]);::require(file.good(),"independently exported quotient log");file.seekg(0,std::ios::end);
    const auto bytes=file.tellg();::require(bytes>0 && bytes<=1048576,"bounded plane input");file.seekg(0);
    std::array<std::array<std::array<std::array<Observed,4>,2>,4>,2> observed{};
    unsigned identity=0,completed=0,records=0;std::string line;
    while(std::getline(file,line)){::require(line.size()<4096,"bounded plane input row");
        if(line.rfind("Quotient20679Input ",0)==0){const auto r=fields(line);::require(r.at("frame")=="20679" && r.at("pixel")=="2178,131" &&
            r.at("extent")=="3841,1978" && r.at("primitive")=="23114" && r.at("draw")=="8" && r.at("local")=="74" &&
            r.at("fragmentPaths")=="2" && r.at("originalVertexOrder")=="1" && r.at("clipsUnchanged")=="1" && r.at("productionAccepted")=="0","plane original identity");++identity;}
        if(line.rfind("PASS quotientOriginalAnchorWaves=",0)==0){const auto r=fields(line);::require(r.at("quotientOriginalAnchorWaves")=="6" && r.at("emittedClips")=="48" &&
            r.at("coveredQuadPixels")=="64" && r.at("gradientWaves")=="48" && r.at("originalRestoreExact")=="1" && r.at("debugLayerErrors")=="0" &&
            r.at("textureNotReplayed")=="1" && r.at("compiledInstructionEquivalenceUnproven")=="1" && r.at("originalObserverNotCertified")=="1" &&
            r.at("productionAccepted")=="0" && r.at("parityCertified")=="0","complete bounded quotient evidence");++completed;}
        if(line.rfind("Quotient20679Quad ",0)!=0)continue;const auto r=fields(line);
        const unsigned path=index(r.at("path"),2),comb=index(r.at("combination"),4),corner=index(r.at("corner"),4);
        ::require(r.at("api")=="GL" || r.at("api")=="D3D12","plane observed API");const unsigned a=unsigned(r.at("api")=="D3D12");auto& o=observed[path][comb][a][corner];
        ::require(!o.seen && r.at("covered")=="1" && r.at("originalNeighborObservation")=="0","unique covered plane packet");
        o.uv=values<6>(r.at("uv"));const auto n0=values<4>(r.at("numerator0")),n1=values<4>(r.at("numerator1"));
        ::require(n1[2]==0 && n1[3]==0,"unused numerator components remain zero");
        for(unsigned c=0;c<6;++c)o.numerator[c]=c<4?n0[c]:n1[c-4];o.denominator=values<1>(r.at("denominator"))[0];
        ::require(o.denominator>0,"positive exported reciprocal-W denominator");o.seen=true;++records;
    }
    ::require(identity==1 && completed==1 && records==64,"complete plane input before rational arithmetic");
    for(unsigned comb=0;comb<4;++comb)for(unsigned a=0;a<2;++a)for(unsigned corner=0;corner<4;++corner){const auto& p=observed[0][comb][a][corner];const auto& q=observed[1][comb][a][corner];
        ::require(p.numerator==q.numerator && p.denominator==q.denominator,"unchanged exported planes across implicit/explicit paths");}
    std::cout<<std::setprecision(17)<<"Planes20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" observedQuads=64 independentExactModels=2 exportedPlanesNotImplicitInternals=1 VSPredivisionIncludedInPlaneError=1"
        <<" implicitResidualNotDivisionError=1 GPUNotExecuted=1 fittedCorrection=0 productionAccepted=0\n";
    unsigned closure=0,planeComponents=0,denominators=0;std::array<unsigned,2> nearest{},overOne{};std::array<double,2> maxTotal{},maxPlane{},maxResidual{};
    double maxNumerator=0,maxDenominator=0;
    for(unsigned comb=0;comb<4;++comb)for(unsigned corner=0;corner<4;++corner){const auto ideal=evaluate(firedodo_literal_test::fixtures[0],comb,2178+(corner&1),130+corner/2,true);
        const auto independent=evaluate(firedodo_literal_test::fixtures[0],comb,2178+(corner&1),130+corner/2,false);
        ::require(ideal.uv==independent.uv && ideal.numerator==independent.numerator && ideal.denominator==independent.denominator,"independent ideal plane closure");
        std::cout<<"Planes20679Ideal combination="<<comb<<" corner="<<corner;printQ("numerator",ideal.numerator);
        std::cout<<" denominator="<<std::setprecision(50)<<decimal(ideal.denominator)<<std::setprecision(17);printQ("UV",ideal.uv);std::cout<<" mathematicalReferenceOnly=1\n";
        for(unsigned a=0;a<2;++a){const auto& o=observed[0][comb][a][corner];std::array<double,6> ne{};unsigned nNearest=0;
            for(unsigned c=0;c<6;++c){ne[c]=((exactFloat(o.numerator[c])-ideal.numerator[c])/spacing(ideal.numerator[c])).convert_to<double>();nNearest+=o.numerator[c]==rounded(ideal.numerator[c]);}
            const double de=((exactFloat(o.denominator)-ideal.denominator)/spacing(ideal.denominator)).convert_to<double>();
            planeComponents+=6;denominators+=1;
            std::cout<<"Planes20679Observed combination="<<comb<<" api="<<(a?"D3D12":"GL")<<" corner="<<corner;print("numerator",o.numerator);
            std::cout<<" denominator="<<o.denominator;printD("numeratorErrorULP",ne);std::cout<<" denominatorErrorULP="<<de<<" numeratorNearest="<<nNearest
                <<" denominatorNearest="<<(o.denominator==rounded(ideal.denominator))<<" planesPathInvariant=1 originalNeighborUnobserved=1\n";
            for(unsigned path=0;path<2;++path){const auto& obs=observed[path][comb][a][corner];std::array<Q,6> ratio{},nTerm{},dTerm{},residual{},total{};
                std::array<double,6> nU{},dU{},rU{},tU{},pU{};std::array<float,6> ratioRounded{};std::array<unsigned,6> distance{};
                const Q den=exactFloat(obs.denominator);
                for(unsigned c=0;c<6;++c){const Q num=exactFloat(obs.numerator[c]),uv=exactFloat(obs.uv[c]),gap=spacing(ideal.uv[c]);
                    ratio[c]=num/den;nTerm[c]=(num-ideal.numerator[c])/den;
                    dTerm[c]=ideal.numerator[c]*(ideal.denominator-den)/(den*ideal.denominator);
                    residual[c]=uv-ratio[c];total[c]=uv-ideal.uv[c];
                    ::require(nTerm[c]+dTerm[c]+residual[c]==total[c],"exact no-fit three-term decomposition");++closure;
                    ratioRounded[c]=rounded(ratio[c]);distance[c]=unsigned(std::abs(std::int64_t(bits(obs.uv[c]))-std::int64_t(bits(ratioRounded[c]))));
                    nearest[path]+=distance[c]==0;overOne[path]+=distance[c]>1;
                    nU[c]=(nTerm[c]/gap).convert_to<double>();dU[c]=(dTerm[c]/gap).convert_to<double>();rU[c]=(residual[c]/gap).convert_to<double>();
                    tU[c]=(total[c]/gap).convert_to<double>();pU[c]=((nTerm[c]+dTerm[c])/gap).convert_to<double>();
                    maxNumerator=std::max(maxNumerator,std::abs(nU[c]));maxDenominator=std::max(maxDenominator,std::abs(dU[c]));
                    maxTotal[path]=std::max(maxTotal[path],std::abs(tU[c]));maxPlane[path]=std::max(maxPlane[path],std::abs(pU[c]));maxResidual[path]=std::max(maxResidual[path],std::abs(rU[c]));
                }
                std::cout<<"Planes20679Decompose combination="<<comb<<" api="<<(a?"D3D12":"GL")<<" corner="<<corner<<" path="<<path;print("observedUV",obs.uv);print("ratioRounded",ratioRounded);
                printD("numeratorTermULP",nU);printD("denominatorTermULP",dU);printD("planeTermULP",pU);printD("residualULP",rU);printD("totalULP",tU);
                std::cout<<" roundedRatioDistance=";for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<distance[c];
                std::cout<<" closureExact=1 residualKind="<<(path?"explicitQuotient":"implicitPathDifference")<<" hiddenInstructionAttribution=0\n";
            }
        }
    }
    ::require(maxNumerator>1 && maxPlane[1]>1 && maxResidual[1]<1,"nonvacuous exported predivision error, explicit division residual bounded at this fixture");
    for(unsigned path=0;path<2;++path)std::cout<<"Planes20679Summary path="<<path<<" of=192 roundedRatioExact="<<nearest[path]<<" beyondOneFloatStep="<<overOne[path]
        <<" maxTotalULP="<<maxTotal[path]<<" maxPlaneULP="<<maxPlane[path]<<" maxResidualULP="<<maxResidual[path]<<" denominatorNotSoleCause=1 productionAccepted=0\n";
    ::require(closure==384 && planeComponents==192 && denominators==32 && nearest[1]==140 && overOne[1]==0,"complete explicit quotient reconstruction controls");
    std::cout<<"PASS planesClosureComponents="<<closure<<" observedNumeratorComponents="<<planeComponents<<" observedDenominators="<<denominators
        <<" maxNumeratorTermULP="<<maxNumerator<<" maxDenominatorTermULP="<<maxDenominator
        <<" textureNotReplayed=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: planes reference exception: "<<e.what()<<std::endl;return 1;}}
