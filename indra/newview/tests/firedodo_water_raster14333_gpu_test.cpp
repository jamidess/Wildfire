// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Offline pass-through of logged private TF/SO vertices, not the original VS,
// raster PSO or a production water correction. Keep subpixel controls separate.
#define FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#define FIREDODO_WATER_LOD_TRIANGLE_FRAME14333
#define main firedodoHistoricalTermTestMain
#include "firedodo_water_term_replay_gl_test.cpp"
#undef main
#include <sstream>
namespace raster14333_test {
using namespace firedodo_literal_test;
static const std::array<std::array<float,6>,2> observed{{
    {{12.24808406829834f,-29.255863189697266f,109.71710968017578f,-637.76214599609375f,28.432966232299805f,-142.19648742675781f}},
    {{12.249479293823242f,-29.2601318359375f,109.73281097412109f,-637.858154296875f,28.436452865600586f,-142.21778869628906f}}
}};
static constexpr std::array<double,2> observedReciprocalW{{.0012503948528319597,.0012502394181014584}};
static void fixture(){
    fixtures[0]={14,1542,1727,{{
        {{{251.204285f,682.763062f,788.998474f,789.044312f}},{{251.204285f,682.763062f,789.021362f,789.044373f}},
         {{12.088396072387695f,-28.803182601928711f,107.92061614990234f,-627.57672119140625f,28.033744812011719f,-139.93305969238281f}},
         {{12.088397026062012f,-28.803184509277344f,107.92062377929688f,-627.5767822265625f,28.033744812011719f,-139.93305969238281f}}},
        {{{277.519562f,706.731323f,816.127258f,816.167847f}},{{277.519592f,706.731323f,816.147522f,816.167908f}},
         {{12.085494041442871f,-30.243181228637695f,107.88796997070312f,-659.97674560546875f,28.0264892578125f,-147.133056640625f}},
         {{12.085494041442871f,-30.243185043334961f,107.88796997070312f,-659.976806640625f,28.0264892578125f,-147.13307189941406f}}},
        {{{214.116623f,696.200317f,804.207581f,804.250488f}},{{214.116638f,696.200317f,804.229004f,804.250549f}},
         {{13.210524559020996f,-28.803182601928711f,120.54457092285156f,-627.57672119140625f,30.839065551757812f,-139.93305969238281f}},
         {{13.210524559020996f,-28.803182601928711f,120.54457092285156f,-627.57672119140625f,30.839065551757812f,-139.93305969238281f}}}
    }}};
}
template<std::size_t N> static void print(const char* name,const std::array<float,N>& v){
    std::cout<<' '<<name<<'=';for(unsigned c=0;c<N;++c)std::cout<<(c?",":"")<<v[c];
}
static bool bits(float a,float b){return std::memcmp(&a,&b,sizeof(float))==0;}
}
int main(){
    using namespace raster14333_test;
    fixture(); Context context; Api api;
    std::cout<<std::setprecision(17)<<"Raster14333Input frame=14333 region=14 pixel=1542,1727 extent=2341,1852 primitive=5550 draw=1 local=2478"
        <<" loggedVertices=3 originalShadersUnobserved=1 originalNeighborQuadUnobserved=1 geometryOnly=1 productionAccepted=0 parityCertified=0\n";
    std::cout<<"Raster14333GLAdapter vendor="<<glGetString(GL_VENDOR)<<" renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<'\n';
    // Suppress historical helper telemetry, NOT failures/assertions. Only its
    // bounded first fixture and baseline/snapped variants execute under this flag.
    std::ostringstream telemetry;auto* previous=std::cout.rdbuf(telemetry.rdbuf());
    const auto gl=runGL(api),native=runNative();std::cout.rdbuf(previous);
    // runNative prints its actual DXGI identity through std::wcout separately.
    unsigned emitted=0,covered=0,attemptedQuad=0,ownMatches=0,restored=0;
    for(unsigned variant:{0u,1u,2u,3u,24u,25u,26u,27u})for(unsigned a=0;a<2;++a){
        const auto input=vertices(fixtures[0],variant,a!=0);const auto& clip=a?nativeClips[0][variant]:glClips[0][variant];
        for(unsigned v=0;v<3;++v){
            for(unsigned c=0;c<4;++c){float expected=input[v].clip[c];
                // Setup6 deliberately snaps XY inside the VS; it is NOT an
                // unchanged position control or an original raster observation.
                if(variant<4)require(bits(clip[v][c],expected),"unchanged baseline pass-through clip bits");
            }
            std::cout<<"Raster14333Vertex variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" vertex="<<v;
            print("inputClip",input[v].clip);print("emittedClip",clip[v]);
            std::array<float,6> inputUV{{input[v].uv[0],input[v].uv[1],input[v].uv[2],input[v].uv[3],input[v].tail[0],input[v].tail[1]}};
            print("inputUV",inputUV);std::cout<<" unchangedRequired="<<(variant<4)<<'\n';++emitted;
        }
        const auto& packet=a?native[0][variant]:gl[0][variant];const auto& detail=a?nativeDetails[0][variant]:glDetails[0][variant];
        std::array<float,6> uv{{packet[0][0],packet[0][1],packet[0][2],packet[0][3],packet[1][0],packet[1][1]}};
        unsigned matching=0;for(unsigned c=0;c<6;++c)matching+=bits(uv[c],observed[a][c]);
        const bool own=variant==(a?1u:0u);if(own)ownMatches+=matching;
        const double reciprocal=a?1/double(packet[4][3]):double(packet[4][3]);
        std::cout<<"Raster14333Point variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" ownBaseline="<<own;
        print("uv",uv);print("observedUV",observed[a]);
        std::cout<<" originalComponents="<<matching<<" of=6 reciprocalW="<<reciprocal<<" observedReciprocalW="<<observedReciprocalW[a]
            <<" rasterEquivalenceUnproven=1 geometryOnly=1 productionAccepted=0 parityCertified=0\n";
        for(unsigned corner=0;corner<4;++corner){const auto& q=detail.quad[corner];
            const bool present=q[4][3]>0;require(std::isfinite(q[4][3]),"finite quad coverage lane");
            std::cout<<"Raster14333Quad variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" corner="<<corner;
            print("uv0",q[0]);print("uv1",q[1]);print("position",q[4]);
            std::cout<<" covered="<<present<<" originalNeighborUnobserved=1 unavailableNotAgreement=1\n";covered+=present;++attemptedQuad;
        }
    }
    // Recreate private runners and repeat own baseline values after companions.
    previous=std::cout.rdbuf(telemetry.rdbuf());const auto glAfter=runGL(api),nativeAfter=runNative();std::cout.rdbuf(previous);
    for(unsigned a=0;a<2;++a){const unsigned v=a?1:0;const auto& before=a?native[0][v]:gl[0][v];const auto& after=a?nativeAfter[0][v]:glAfter[0][v];
        require(std::memcmp(&before,&after,sizeof(before))==0,"same private input exact repeat after retirement");++restored;
    }
    // Separate payload experiment: same logged clip packets, but interpolate
    // logged reference XYZ rather than wave UV. No production quotient or
    // lighting shader is run, and unchanged waves are already anchored above.
    const std::array<std::array<std::array<float,3>,3>,2> referenceVertices{{
        {{{{251.204285f,682.763062f,789.198486f}},{{277.519562f,706.731323f,816.327271f}},{{214.116623f,696.200317f,804.407593f}}}},
        {{{{251.204285f,682.763062f,789.198364f}},{{277.519592f,706.731323f,816.327148f}},{{214.116638f,696.200317f,804.407471f}}}}
    }};
    const std::array<std::array<float,3>,2> observedReference{{
        {{254.1688232421875f,692.22100830078125f,799.90362548828125f}},
        {{254.20039367675781f,692.30877685546875f,800.00286865234375f}}
    }};
    const auto savedFixture=fixtures[0];
    for(unsigned a=0;a<2;++a)for(unsigned v=0;v<3;++v){
        std::cout<<"Raster14333ReferenceVertex api="<<(a?"D3D12":"GL")<<" vertex="<<v;
        print("input",referenceVertices[a][v]);std::cout<<" loggedPayload=1 originalVertexExecutionUnobserved=1\n";
    }
    for(unsigned v=0;v<3;++v){fixtures[0].vertex[v].glUV={};fixtures[0].vertex[v].nativeUV={};
        for(unsigned c=0;c<3;++c){fixtures[0].vertex[v].glUV[c]=referenceVertices[0][v][c];fixtures[0].vertex[v].nativeUV[c]=referenceVertices[1][v][c];}
    }
    previous=std::cout.rdbuf(telemetry.rdbuf());const auto glReference=runGL(api),nativeReference=runNative();std::cout.rdbuf(previous);
    unsigned referenceMatches=0;
    for(unsigned variant=0;variant<4;++variant)for(unsigned a=0;a<2;++a){const auto& p=a?nativeReference[0][variant]:glReference[0][variant];
        std::array<float,3> value{{p[0][0],p[0][1],p[0][2]}};unsigned matching=0;
        for(unsigned c=0;c<3;++c)matching+=bits(value[c],observedReference[a][c]);const bool own=variant==(a?1u:0u);if(own)referenceMatches+=matching;
        std::cout<<"Raster14333Reference variant="<<variant<<" api="<<(a?"D3D12":"GL")<<" ownBaseline="<<own;
        print("value",value);print("observed",observedReference[a]);
        std::cout<<" originalComponents="<<matching<<" of=3 originalDivisionNotExecuted=1 productionAccepted=0 parityCertified=0\n";
    }
    fixtures[0]=savedFixture;
    require(emitted==48 && attemptedQuad==64 && covered>0 && restored==2,"bounded captured triangle controls and restoration");
    std::cout<<"PASS Raster14333 emittedVertices="<<emitted<<" attemptedQuadPixels="<<attemptedQuad<<" coveredQuadPixels="<<covered<<" unavailableQuadPixels="<<(attemptedQuad-covered)<<" ownOriginalUVComponents="<<ownMatches
        <<" of=12 referenceOriginalComponents="<<referenceMatches<<" referenceOf=6 repeatExact="<<restored<<" debugLayerErrors=0 normalTexturesNotReplayed=1 productionShaderNotExecuted=1"
        <<" originalRasterEquivalenceUnproven=1 productionAccepted=0 parityCertified=0\n";
    return 0;
}
