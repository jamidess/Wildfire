// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only exact-rational reference; mathematical accuracy is NOT driver parity.
#define FIREDODO_WATER_RASTER_HELPERS_ONLY
#include "firedodo_water_raster20679_gpu_test.cpp"
#include <boost/multiprecision/cpp_int.hpp>
#include <boost/multiprecision/cpp_dec_float.hpp>
#include <map>
#include <sstream>
namespace perspective20679 {
using Q=boost::multiprecision::cpp_rational;
using I=boost::multiprecision::cpp_int;
using Decimal=boost::multiprecision::cpp_dec_float_50;
using V=std::array<Q,3>;
using M=std::array<V,3>;
struct Point {std::array<Q,6> uv{},numerator{};Q denominator=0;};
static Q exactFloat(float v){
    ::require(std::isfinite(v),"finite binary32 reference source");
    std::uint32_t bits=0;std::memcpy(&bits,&v,4);const unsigned exponent=(bits>>23)&255;
    I significand=bits&0x7fffff;if(exponent)significand+=1u<<23;
    if(bits>>31)significand=-significand;
    const int shift=exponent?int(exponent)-150:-149;
    return shift>=0?Q(significand<<shift):Q(significand,I(1)<<(-shift));
}
static float rounded(const Q& q){
    float f=static_cast<float>(q.convert_to<double>());
    for(unsigned attempt=0;attempt<3;++attempt){
        const float lo=std::nextafter(f,-std::numeric_limits<float>::infinity()),hi=std::nextafter(f,std::numeric_limits<float>::infinity());
        const Q lower=(exactFloat(lo)+exactFloat(f))/2,upper=(exactFloat(f)+exactFloat(hi))/2;
        std::uint32_t bits=0;std::memcpy(&bits,&f,4);const bool even=(bits&1)==0;
        if(q<lower || (q==lower&&!even)){f=lo;continue;}
        if(q>upper || (q==upper&&!even)){f=hi;continue;}
        return f;
    }
    ::require(false,"exact round-to-nearest-even interval");return 0;
}
static Q det(const M& m){return m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1])-
    m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0])+m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);}
static Q area(const V& a,const V& b,const V& c){return (b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);}
static Point evaluate(const firedodo_literal_test::Fixture& fixture,unsigned combination,unsigned x,unsigned y,bool homogeneous){
    const Q px=Q(2*x+1)/2,py=Q(2*y+1)/2;
    V rhs{{2*px/firedodo_literal_test::width-1,2*py/firedodo_literal_test::height-1,1}},t{};
    M m{};std::array<V,3> screen{};std::array<Q,3> w{};
    for(unsigned v=0;v<3;++v){const auto& c=(combination&1)?fixture.vertex[v].nativeClip:fixture.vertex[v].glClip;
        m[0][v]=exactFloat(c[0]);m[1][v]=exactFloat(c[1]);m[2][v]=w[v]=exactFloat(c[3]);
        ::require(w[v]>0,"positive original W");
        screen[v]={{(m[0][v]/w[v]+1)*firedodo_literal_test::width/2,(m[1][v]/w[v]+1)*firedodo_literal_test::height/2,1}};
    }
    if(homogeneous){const Q determinant=det(m);::require(determinant!=0,"nondegenerate homogeneous primitive");
        for(unsigned v=0;v<3;++v){auto replaced=m;for(unsigned r=0;r<3;++r)replaced[r][v]=rhs[r];t[v]=det(replaced)/determinant;}}
    else{const Q a=area(screen[0],screen[1],screen[2]);::require(a!=0,"nondegenerate projected primitive");
        const V p{{px,py,1}};t={{area(p,screen[1],screen[2])/a/w[0],area(screen[0],p,screen[2])/a/w[1],area(screen[0],screen[1],p)/a/w[2]}};}
    Point result;
    Q screenSum=0;
    for(unsigned v=0;v<3;++v){::require(t[v]*w[v]>=0 && t[v]*w[v]<=1,"mathematical point inside original primitive");
        screenSum+=t[v]*w[v];
        result.denominator+=t[v];const auto& u=(combination==1 || combination==2)?fixture.vertex[v].nativeUV:fixture.vertex[v].glUV;
        for(unsigned c=0;c<6;++c)result.numerator[c]+=t[v]*exactFloat(u[c]);}
    ::require(result.denominator>0,"positive mathematical reciprocal-W plane");
    ::require(screenSum==1,"exact partition of unity");
    for(unsigned c=0;c<6;++c)result.uv[c]=result.numerator[c]/result.denominator;return result;
}
static std::map<std::string,std::string> fields(const std::string& line){
    std::istringstream stream(line);std::string token;std::map<std::string,std::string> r;
    while(stream>>token){const auto at=token.find('=');if(at!=std::string::npos)::require(r.emplace(token.substr(0,at),token.substr(at+1)).second,"unique reference input fields");}return r;
}
template<unsigned N>static std::array<float,N> values(const std::string& text){
    ::require(!text.empty() && text.back()!=',',"complete reference vector");
    std::istringstream stream(text);std::string part;std::array<float,N> r{};
    for(auto& v:r){::require(bool(std::getline(stream,part,',')),"reference vector size");char* end=nullptr;v=std::strtof(part.c_str(),&end);
        ::require(end==part.c_str()+part.size() && end!=part.c_str() && std::isfinite(v),"finite complete reference vector component");}
    ::require(!std::getline(stream,part,','),"no excess reference components");return r;
}
static unsigned index(const std::string& text,unsigned limit){const float x=values<1>(text)[0];::require(x>=0 && x<limit && x==std::floor(x),"bounded reference coordinates");return unsigned(x);}
static Decimal decimal(const Q& q){return numerator(q).convert_to<Decimal>()/denominator(q).convert_to<Decimal>();}
}
#ifndef FIREDODO_PERSPECTIVE_REFERENCE_HELPERS_ONLY
int main(int argc,char** argv){try{
    using namespace perspective20679;using namespace firedodo_literal_test;using namespace raster20679_test;
    ::require(argc==2,"Usage: water-perspective20679-reference.exe original-raster.log");
    setupOriginalFixture();const auto original=fixtures[0];
    std::ifstream file(argv[1]);::require(file.good(),"original independently measured raster input");
    file.seekg(0,std::ios::end);const auto bytes=file.tellg();::require(bytes>0 && bytes<=1048576,"bounded original raster log");file.seekg(0);
    std::array<std::array<std::array<std::array<float,6>,4>,2>,4> observed{};
    std::array<std::array<std::array<bool,4>,2>,4> seen{};unsigned identity=0,completed=0,records=0;
    std::string line;
    while(std::getline(file,line)){::require(line.size()<4096,"bounded original row");
        if(line.rfind("Raster20679Input ",0)==0){const auto r=fields(line);::require(r.at("frame")=="20679" && r.at("pixel")=="2178,131" &&
            r.at("extent")=="3841,1978" && r.at("primitive")=="23114" && r.at("draw")=="8" && r.at("local")=="74" && r.at("originalNeighborQuadAvailable")=="0","original reference identity");++identity;}
        if(line.rfind("PASS rasterQuads=",0)==0){const auto r=fields(line);::require(r.at("rasterQuads")=="32" && r.at("ownUVWaveAnchorsExact")=="6" &&
            r.at("ownGradientWaveAnchorsExact")=="6" && r.at("originalNeighborQuadReplayed")=="0" && r.at("productionAccepted")=="0" && r.at("parityCertified")=="0","complete diagnostic original raster");++completed;}
        if(line.rfind("Raster20679Quad ",0)!=0)continue;const auto r=fields(line);
        const unsigned comb=index(r.at("combination"),4),corner=index(r.at("corner"),4);
        ::require(r.at("api")=="GL"||r.at("api")=="D3D12","reference source API");const unsigned a=unsigned(r.at("api")=="D3D12");
        ::require(!seen[comb][a][corner] && r.at("covered")=="1" && r.at("originalNeighborObservation")=="0","unique observed covered quad");
        const auto pixel=values<2>(r.at("pixel"));::require(pixel[0]==float(2178+(corner&1)) && pixel[1]==float(130+corner/2),"unchanged reference pixel centers");
        observed[comb][a][corner]=values<6>(r.at("uv"));seen[comb][a][corner]=true;++records;
    }
    ::require(identity==1 && completed==1 && records==32,"complete original input before exact reference arithmetic");
    unsigned roundingChecks=0;
    for(float f:{1.0f,-1.0f,128.0f,-128.0f,.125f,-.125f,std::numeric_limits<float>::min(),std::numeric_limits<float>::denorm_min()}){
        ::require(rounded(exactFloat(f))==f,"exact binary32 rational round trip");++roundingChecks;
        std::uint32_t bits=0;std::memcpy(&bits,&f,4);
        for(float neighbor:{std::nextafter(f,-std::numeric_limits<float>::infinity()),std::nextafter(f,std::numeric_limits<float>::infinity())}){
            ::require(rounded((exactFloat(f)+exactFloat(neighbor))/2)==((bits&1)?neighbor:f),"independent neighboring midpoint ties to even");++roundingChecks;}
    }
    std::cout<<std::setprecision(17)<<"Perspective20679Input frame=20679 pixel=2178,131 extent=3841,1978 primitive=23114 draw=8 local=74"
        <<" exactBinary32Sources=1 rationalArithmetic=1 independentModels=2 observedQuads=32 roundingSelfChecks="<<roundingChecks
        <<" hardwareClippingUnmodeled=1 GPUNotExecuted=1 productionAccepted=0\n";
    unsigned modelComponents=0,permutationComponents=0,glCloser=0,nativeCloser=0,ties=0,glRound=0,nativeRound=0;
    constexpr std::array<std::array<unsigned,3>,6> orders{{{{0,1,2}},{{1,2,0}},{{2,0,1}},{{0,2,1}},{{2,1,0}},{{1,0,2}}}};
    for(unsigned comb=0;comb<4;++comb){std::array<Point,4> p{};std::array<std::array<float,6>,4> quantized{};
        for(unsigned corner=0;corner<4;++corner){const unsigned x=2178+(corner&1),y=130+corner/2;p[corner]=evaluate(original,comb,x,y,true);
            const auto independent=evaluate(original,comb,x,y,false);
            ::require(p[corner].uv==independent.uv && p[corner].numerator==independent.numerator && p[corner].denominator==independent.denominator,"exact homogeneous/projected-barycentric closure");modelComponents+=6;
            for(const auto& order:orders){auto permutation=original;for(unsigned v=0;v<3;++v)permutation.vertex[v]=original.vertex[order[v]];
                ::require(evaluate(permutation,comb,x,y,true).uv==p[corner].uv,"exact rational permutation invariance");permutationComponents+=6;}
            for(unsigned c=0;c<6;++c)quantized[corner][c]=rounded(p[corner].uv[c]);
            std::cout<<"Perspective20679Point combination="<<comb<<" corner="<<corner<<" pixel="<<x<<','<<y;print("roundedUV",quantized[corner]);
            std::cout<<" referenceUV=";for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<std::setprecision(50)<<decimal(p[corner].uv[c]);
            std::cout<<std::setprecision(17)<<" modelsExact=1 permutationsExact=1\n";
            for(unsigned a=0;a<2;++a){std::array<double,6> error{};unsigned exact=0;
                for(unsigned c=0;c<6;++c){const Q gap=exactFloat(std::nextafter(quantized[corner][c],std::numeric_limits<float>::infinity()))-exactFloat(quantized[corner][c]);
                    error[c]=((exactFloat(observed[comb][a][corner][c])-p[corner].uv[c])/gap).convert_to<double>();exact+=observed[comb][a][corner][c]==quantized[corner][c];}
                (a?nativeRound:glRound)+=exact;
                std::cout<<"Perspective20679Compare combination="<<comb<<" api="<<(a?"D3D12":"GL")<<" corner="<<corner;
                print("observedUV",observed[comb][a][corner]);std::cout<<" errorULP=";for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<error[c];std::cout<<" nearestRoundedComponents="<<exact<<" of=6 mathematicalReferenceOnly=1\n";
            }
            for(unsigned c=0;c<6;++c){const Q ge=abs(exactFloat(observed[comb][0][corner][c])-p[corner].uv[c]),ne=abs(exactFloat(observed[comb][1][corner][c])-p[corner].uv[c]);
                if(ge<ne)++glCloser;else if(ne<ge)++nativeCloser;else ++ties;}
        }
        for(unsigned w=0;w<3;++w){std::array<float,4> quantizedFine{},exactFine{},analytic{};
            for(unsigned c=0;c<2;++c){const unsigned component=2*w+c;quantizedFine[c]=quantized[3][component]-quantized[2][component];quantizedFine[c+2]=quantized[2][component]-quantized[0][component];
                exactFine[c]=rounded(p[3].uv[component]-p[2].uv[component]);exactFine[c+2]=rounded(p[2].uv[component]-p[0].uv[component]);
                const Q d=p[2].denominator,n=p[2].numerator[component],nx=p[3].numerator[component]-n,dx=p[3].denominator-d,
                    ny=n-p[0].numerator[component],dy=d-p[0].denominator;
                analytic[c]=rounded((nx*d-n*dx)/(d*d));analytic[c+2]=rounded((ny*d-n*dy)/(d*d));}
            std::cout<<"Perspective20679Wave combination="<<comb<<" wave="<<w;print("UV",std::array<float,2>{{quantized[2][2*w],quantized[2][2*w+1]}});
            print("quantizedFine",quantizedFine);print("exactFine",exactFine);print("analytic",analytic);std::cout<<" bottomLeftDy=1 implicitGPUFootprintNotCertified=1\n";
        }
    }
    ::require(modelComponents==96 && permutationComponents==576 && glCloser+nativeCloser+ties==96,"complete exact reference controls");
    std::cout<<"PASS perspectiveModelComponents="<<modelComponents<<" permutationComponents="<<permutationComponents<<" originalGLCloser="<<glCloser<<" nativeCloser="<<nativeCloser
        <<" equalDistance="<<ties<<" originalGLNearestRounded="<<glRound<<" nativeNearestRounded="<<nativeRound
        <<" of=96 floatRoundingIntervalsExact=1 textureNotReplayed=1 originalObserverNotCertified=1 productionAccepted=0 parityCertified=0\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAIL: perspective reference exception: "<<error.what()<<std::endl;return 1;}}
#endif
