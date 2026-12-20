// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent odd-height capture. No original water shader, texture or LOD bias.
#define FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#define FIREDODO_WATER_LOD_TRIANGLE_FRAME46591
#define main firedodoHistoricalTermTestMain
#include "firedodo_water_term_replay_gl_test.cpp"
#undef main
#include <sstream>
namespace raster46591_test {
using namespace firedodo_literal_test;
static void fixture(){
    fixtures[0]={-1,628,1030,{{
        {{{-20.3901215f,40.3477249f,78.5342484f,78.718895f}},{{-20.3901215f,40.3477249f,78.6265717f,78.718895f}},
         {{2.9122099876403809f,2.1731052398681641f,-3.7063679695129395f,75.518280029296875f,4.4392275810241699f,16.169282913208008f}},
         {{2.9122099876403809f,2.1731052398681641f,-3.7063679695129395f,75.518280029296875f,4.4392275810241699f,16.169282913208008f}}},
        {{{6.5267334f,57.2697601f,103.146088f,103.325928f}},{{6.5267334f,57.2697601f,103.236f,103.325928f}},
         {{2.9166190624237061f,.89310538768768311f,-3.6567654609680176f,46.718280792236328f,4.4502506256103516f,9.769282341003418f}},
         {{2.916618824005127f,.89310538768768311f,-3.6567671298980713f,46.718280792236328f,4.4502501487731934f,9.769282341003418f}}},
        {{{-60.039875f,51.8355103f,95.2423782f,95.4237595f}},{{-60.039875f,51.8355103f,95.3330688f,95.4237595f}},
         {{4.6327509880065918f,2.1731052398681641f,15.64971923828125f,75.518280029296875f,8.7405805587768555f,16.169282913208008f}},
         {{4.6327509880065918f,2.1731052398681641f,15.64971923828125f,75.518280029296875f,8.7405805587768555f,16.169282913208008f}}}
    }}};
}
template<std::size_t N> static void print(const char* name,const std::array<float,N>& v){
    std::cout<<' '<<name<<'=';for(unsigned c=0;c<N;++c)std::cout<<(c?",":"")<<v[c];
}
static bool bits(float a,float b){return std::memcmp(&a,&b,sizeof(float))==0;}
}
#ifndef FIREDODO_WATER_RASTER46591_LIBRARY
int main(){
    using namespace raster46591_test;fixture();Context context;Api api;
    std::cout<<std::setprecision(17)<<"Raster46591Input frame=46591 region=-1 pixel=628,1030 extent=1544,1335 primitive=14894 draw=7 local=46 loggedVertices=3 oddHeight=1 originalShadersUnobserved=1 productionAccepted=0 parityCertified=0\n";
    std::cout<<"Raster46591GLAdapter vendor="<<glGetString(GL_VENDOR)<<" renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<'\n';
    std::ostringstream telemetry;auto* previous=std::cout.rdbuf(telemetry.rdbuf());
    const auto gl=runGL(api),native=runNative();std::cout.rdbuf(previous);
    const std::array<std::array<float,6>,2> observed{{
        {{3.3937819004058838f,1.5252373218536377f,1.7113208770751953f,60.941249847412109f,5.6431584358215332f,12.929943084716797f}},
        {{3.3937819004058838f,1.5252374410629272f,1.7113223075866699f,60.941249847412109f,5.6431589126586914f,12.929943084716797f}}
    }};
    const std::array<std::array<float,4>,3> observedNativeGradient{{
        {{-.0036804676055908203f,-.0018621683120727539f,-.037654399871826172f,.032412171363830566f}},
        {{-.041408061981201172f,-.041900634765625f,-.42361736297607422f,.72927474975585938f}},
        {{-.0092020034790039062f,-.009311676025390625f,-.094136714935302734f,.16206169128417969f}}
    }};
    unsigned own=0,derivativeMatches=0,covered=0;
    for(unsigned variant=0;variant<4;++variant)for(unsigned a=0;a<2;++a){
        const auto input=vertices(fixtures[0],variant,a!=0);const auto& clip=a?nativeClips[0][variant]:glClips[0][variant];
        for(unsigned v=0;v<3;++v){for(unsigned c=0;c<4;++c)require(bits(input[v].clip[c],clip[v][c]),"original pass-through clip bits");
            std::cout<<"Raster46591Vertex variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" vertex="<<v;
            print("inputClip",input[v].clip);print("emittedClip",clip[v]);
            print("inputUV",std::array<float,6>{{input[v].uv[0],input[v].uv[1],input[v].uv[2],input[v].uv[3],input[v].tail[0],input[v].tail[1]}});std::cout<<'\n';
        }
        const auto& p=a?native[0][variant]:gl[0][variant];const auto& d=a?nativeDetails[0][variant]:glDetails[0][variant];
        const std::array<float,6> uv{{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}};
        const bool baseline=variant==(a?1u:0u);unsigned matching=0;for(unsigned c=0;c<6;++c)matching+=bits(uv[c],observed[a][c]);if(baseline)own+=matching;
        std::cout<<"Raster46591Point variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" ownBaseline="<<baseline;
        print("uv",uv);print("observedUV",observed[a]);std::cout<<" originalComponents="<<matching<<" of=6 geometryOnly=1\n";
        for(unsigned wave=0;wave<3;++wave){const unsigned lane=2*wave;
            std::array<float,4> gradient=wave==2?d.derivative[2]:std::array<float,4>{{d.derivative[0][lane],d.derivative[0][lane+1],d.derivative[1][lane],d.derivative[1][lane+1]}};
            // Helper reports logical bottom-left DY; original native log is top-left.
            if(a){gradient[2]=-gradient[2];gradient[3]=-gradient[3];}
            unsigned dm=0;for(unsigned c=0;c<4;++c)dm+=bits(gradient[c],observedNativeGradient[wave][c]);if(a&&baseline)derivativeMatches+=dm;
            std::cout<<"Raster46591Gradient variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" wave="<<wave;
            print("value",gradient);print("nativeObserved",observedNativeGradient[wave]);
            std::cout<<" nativeObservedComponents="<<dm<<" nativeTopLeftDy="<<a<<" ownNativeBaseline="<<(a&&baseline)<<" originalGLGradientUnobserved=1\n";
        }
        const unsigned row=height-1-fixtures[0].y;
        const unsigned startY=a?height-2-(row&~1u):(fixtures[0].y&~1u);
        for(unsigned c=0;c<4;++c){const auto& q=d.quad[c];const bool present=q[4][3]>0;covered+=present;
            std::cout<<"Raster46591Quad variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" corner="<<c<<" logicalPixel="<<((fixtures[0].x&~1u)+(c&1u))<<','<<(startY+c/2);
            print("uv0",q[0]);print("uv1",q[1]);print("position",q[4]);std::cout<<" covered="<<present<<" hardwareQuadRows="<<startY<<','<<startY+1<<" unavailableNotAgreement=1 originalNeighborUnobserved=1\n";
        }
    }
    const auto originalGLDetail=glDetails[0][0],originalNativeDetail=nativeDetails[0][1];
    previous=std::cout.rdbuf(telemetry.rdbuf());const auto glAfter=runGL(api),nativeAfter=runNative();std::cout.rdbuf(previous);
    require(std::memcmp(&gl[0][0],&glAfter[0][0],sizeof(Packet))==0 && std::memcmp(&native[0][1],&nativeAfter[0][1],sizeof(Packet))==0,"exact own repeat after retired companions");
    require(originalGLDetail.derivative==glDetails[0][0].derivative && originalNativeDetail.derivative==nativeDetails[0][1].derivative && originalGLDetail.quad==glDetails[0][0].quad && originalNativeDetail.quad==nativeDetails[0][1].quad,"exact own derivatives and hardware quad repeat after retirement");
    require(own==12,"both original six-UV anchors reproduced");
    // Derivative equality is observed, not assumed: lowering may differ.
    std::cout<<"PASS Raster46591 emittedVertices=24 points=8 gradients=24 attemptedQuadPixels=32 coveredQuadPixels="<<covered<<" ownOriginalUVComponents="<<own<<" nativeOriginalGradientComponents="<<derivativeMatches<<" gradientOf=12 repeatExact=2 oddHeightHardwareQuadRecorded=1 originalGLGradientUnobserved=1 normalTexturesNotReplayed=1 productionShaderNotExecuted=1 debugLayerErrors=0 productionAccepted=0 parityCertified=0\n";
    return 0;
}
#endif
