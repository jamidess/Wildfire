// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// PRIVATE frame10073 guard-UV point replay; not the fixed guard residual. Reuse bounded GPU runners.
// No live viewer, normal texture, lighting, or production shader is changed.
#define FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#define FIREDODO_WATER_LOD_TRIANGLE_FRAME10073
#define main firedodoHistoricalTermTestMain
#include "firedodo_water_term_replay_gl_test.cpp"
#undef main

namespace depthUv10073_test {
using namespace firedodo_literal_test;
static const Fixture captured={15,1913,1645,{{
    {{{413.664307f,458.202942f,589.302856f,589.387817f}},{{413.664307f,458.202942f,589.345337f,589.387817f}},{{3.6568264961242676f,-23.031370162963867f,13.323928833007812f,-497.899658203125f,6.9749565124511719f,-111.11158752441406f}},{{3.6568264961242676f,-23.031370162963867f,13.323928833007812f,-497.899658203125f,6.9749565124511719f,-111.11158752441406f}}},
    {{{376.55899f,470.66626f,604.763489f,604.845398f}},{{376.55899f,470.66626f,604.804443f,604.845398f}},{{4.4962849617004395f,-23.031370162963867f,22.767837524414062f,-497.899658203125f,9.0736026763916016f,-111.11158752441406f}},{{4.4962854385375977f,-23.031370162963867f,22.767839431762695f,-497.899658203125f,9.073603630065918f,-111.11158752441406f}}},
    {{{350.275238f,448.397919f,577.139832f,577.227112f}},{{350.275238f,448.397949f,577.183472f,577.227112f}},{{4.4188666343688965f,-21.59136962890625f,21.896877288818359f,-465.4996337890625f,8.8800563812255859f,-103.91158294677734f}},{{4.4188666343688965f,-21.59136962890625f,21.896879196166992f,-465.49966430664062f,8.8800563812255859f,-103.91158294677734f}}}
}},4,1,false};
static const std::array<std::array<float,6>,2> originalUV{{
    {{4.1991076469421387f,-22.015163421630859f,19.424592971801758f,-475.03506469726562f,8.3306598663330078f,-106.03056335449219f}},
    {{4.1989197731018066f,-22.014007568359375f,19.422477722167969f,-475.00900268554688f,8.3301887512207031f,-106.02476501464844f}}
}};
template<std::size_t N> static void print(const char* name,const std::array<float,N>& a) {
    std::cout<<' '<<name<<'=';for(unsigned c=0;c<N;++c)std::cout<<(c?",":"")<<a[c];
}
static std::array<float,6> coordinates(const Packet& p){
    return {{p[0][0],p[0][1],p[0][2],p[0][3],p[1][0],p[1][1]}};
}
struct ViewportModel { std::array<double,6> uv{};std::array<double,3> windowX{},windowY{};double reciprocal=0; };
static ViewportModel model(unsigned combination,bool native) {
    // Fixed separate-f32 projection + ties-even eight-bit window snap. API
    // origin determines Y arithmetic. Not fitted; original driver instructions
    // and original shader interpolation remain unobserved.
    const auto data=vertices(captured,combination,native);ViewportModel out;
    for(unsigned v=0;v<3;++v){
        const float nx=data[v].clip[0]/data[v].clip[3],ny=data[v].clip[1]/data[v].clip[3];
        out.windowX[v]=even8(separateViewport(nx,float(width)*.5f));
        out.windowY[v]=native?height-even8(separateViewport(-ny,float(height)*.5f)):
            even8(separateViewport(ny,float(height)*.5f));
    }
    const auto& x=out.windowX;const auto& y=out.windowY;
    const double area=(y[1]-y[2])*(x[0]-x[2])+(x[2]-x[1])*(y[0]-y[2]);
    require(std::isfinite(area) && std::abs(area)>1e-12,"nondegenerate fixed CPU model");
    std::array<double,3> lambda{{
        ((y[1]-y[2])*(1913.5-x[2])+(x[2]-x[1])*(1645.5-y[2]))/area,
        ((y[2]-y[0])*(1913.5-x[2])+(x[0]-x[2])*(1645.5-y[2]))/area,0}};
    lambda[2]=1-lambda[0]-lambda[1];
    for(unsigned v=0;v<3;++v){require(lambda[v]>0,"original selected location inside model, not refitted");
        const double q=lambda[v]/data[v].clip[3];out.reciprocal+=q;
        for(unsigned c=0;c<6;++c)out.uv[c]+=q*(c<4?data[v].uv[c]:data[v].tail[c-4]);}
    for(auto& c:out.uv)c/=out.reciprocal;return out;
}
}
int main() {
    using namespace firedodo_literal_test;using namespace depthUv10073_test;
    fixtures[0]=captured;
    Context context;Api api;
    std::cout<<std::setprecision(17)<<"Residual10073Input frame=10073 extent=2341,1852 pixel=1913,1645 primitive=5777 draw=1 local=2705 vertices=3 captureSpecificInputs=1 originalShadersUnobserved=1\n";
    std::cout<<"Residual10073GLAdapter vendor="<<glGetString(GL_VENDOR)<<" renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<std::endl;
    for(unsigned v=0;v<3;++v){
        std::cout<<"Residual10073Vertex vertex="<<v;
        print("glClip",captured.vertex[v].glClip);print("nativeClip",captured.vertex[v].nativeClip);
        print("glUV",captured.vertex[v].glUV);print("nativeUV",captured.vertex[v].nativeUV);std::cout<<'\n';
    }
    const auto gl=runGL(api),native=runNative();
#ifdef FIREDODO_WATER_UV_PLANE_CONTROL_TEST
    firedodo_uv_plane_test::verify(gl,native);
#endif
    unsigned emitted=0,covered=0,uncovered=0,selectedExact=0,anchorExact=0;
    for(unsigned combination=0;combination<4;++combination)for(unsigned apiIndex=0;apiIndex<2;++apiIndex){
        const bool n=apiIndex!=0;const auto& packet=n?native[0][combination]:gl[0][combination];
        const auto& detail=n?nativeDetails[0][combination]:glDetails[0][combination];
        const auto input=vertices(captured,combination,n);
        const auto& clips=n?nativeClips[0][combination]:glClips[0][combination];
        for(unsigned v=0;v<3;++v){require(input[v].clip==clips[v],"independent emitted clip bits unchanged");++emitted;}
        require(detail.selectedCapturePixel==packet,"same selected pixel under one-pixel/full-quad scissor");
        require(packet[4][3]>0,"selected original pixel covered in each input combination");
        ++selectedExact;
        for(unsigned corner=0;corner<4;++corner){
            const bool active=detail.quad[corner][4][3]>0;
            if(active)++covered;else {require(detail.quad[corner]==Packet{},"uncovered quad packet remains cleared");++uncovered;}
            std::cout<<"Residual10073Quad combination="<<combination<<" api="<<(n?"D3D12":"GL")<<" corner="<<corner;
            print("uv",coordinates(detail.quad[corner]));std::cout<<" covered="<<active<<" skippedIsNotAgreement="<<!active<<" originalNeighborUnobserved=1\n";
        }
        if(combination==apiIndex){
            const auto fresh=coordinates(packet);anchorExact+=fresh==originalUV[apiIndex];
            std::cout<<"Residual10073Anchor api="<<(n?"D3D12":"GL");print("freshUV",fresh);print("originalUV",originalUV[apiIndex]);
            std::cout<<" allSixUVExact="<<(fresh==originalUV[apiIndex])<<" originalCompilerEquivalenceUnproven=1\n";
        }
        std::cout<<"Residual10073Coverage combination="<<combination<<" api="<<(n?"D3D12":"GL")<<" unchangedClips=3 selectedCovered=1 selectedScissorExact=1 productionAccepted=0\n";
        const auto hypothesis=model(combination,n);const auto observed=coordinates(packet);
        double maximum=0;for(unsigned c=0;c<6;++c)maximum=std::max(maximum,std::abs(hypothesis.uv[c]-observed[c]));
        std::cout<<"Residual10073ViewportModel combination="<<combination<<" api="<<(n?"D3D12":"GL");
        std::cout<<" windowX=";for(unsigned v=0;v<3;++v)std::cout<<(v?",":"")<<hypothesis.windowX[v];
        std::cout<<" windowY=";for(unsigned v=0;v<3;++v)std::cout<<(v?",":"")<<hypothesis.windowY[v];
        std::cout<<" uv=";for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<hypothesis.uv[c];
        std::cout<<" reciprocal="<<hypothesis.reciprocal<<" maximumFreshUVResidual="<<maximum
            <<" fixedF32SeparateEven8OriginModel=1 perPixelFit=0 driverViewportInstructionsUnobserved=1 originalInterpolationUnobserved=1 productionAccepted=0\n";
    }
    require(emitted==24 && covered+uncovered==32 && selectedExact==8,"all unchanged inputs and bounded coverage/scissor controls complete");
    require(anchorExact==2,"both original six-UV anchors reproduced before interpreting controls");
    require(gl[0][0][1][2]==0.0017214987892657518f &&
        native[0][1][1][2]==0.0017215715488418937f,
        "independent interpolation reciprocal planes reproduce capture10073");
    const auto g=coordinates(gl[0][0]),n=coordinates(native[0][1]);
    std::array<float,6> delta{};for(unsigned c=0;c<6;++c)delta[c]=n[c]-g[c];
    std::cout<<"Residual10073Pair";print("nativeMinusGLUV",delta);
    std::cout<<" originalUVAnchorsExact="<<anchorExact<<" requiredForOriginalUVReproduction=2 comparisonIsNotColorParity=1\n";
    for(unsigned combination=0;combination<4;++combination){
        const unsigned variant=24+combination;
        for(unsigned a=0;a<2;++a){const auto& original=a?native[0][combination]:gl[0][combination];
            const auto& candidate=a?native[0][variant]:gl[0][variant];
            const auto& emittedCandidate=a?nativeClips[0][variant]:glClips[0][variant];
            const auto originalVertices=vertices(captured,combination,a!=0);
            for(unsigned v=0;v<3;++v)for(unsigned c=2;c<4;++c)
                require(emittedCandidate[v][c]==originalVertices[v].clip[c],"viewport control retains every emitted original vertex Z/W bit");
            const auto target=coordinates(gl[0][combination]),fresh=coordinates(candidate),baseline=coordinates(original);
            double before=0,after=0;for(unsigned c=0;c<6;++c){before=std::max(before,std::abs(double(baseline[c])-target[c]));
                after=std::max(after,std::abs(double(fresh[c])-target[c]));}
            if(a){require(before>.02 && after<.000005,
                "fixed viewport transform reduces captured UV error for all four independent input combinations");}
            else require(candidate==original,"GL-origin transform is packet-exact idempotent on captured inputs");
            std::cout<<"Residual10073ViewportControl combination="<<combination<<" api="<<(a?"D3D12":"GL")
                <<" originalUVError="<<before<<" candidateUVError="<<after<<" originalPacketExact="<<(candidate==original)
                <<" localRasterDepthDelta="<<double(candidate[4][2])-original[4][2];
            print("freshUV",fresh);std::cout<<" WPreserving=1 fixedWholeTriangleTransform=1 inputUVNotChanged=1 actualExtentUsed=1"
                <<" originalDepthAndSceneRGBNotCertified=1 originalShadersUnobserved=1 productionAccepted=0\n";
        }
    }
    std::cout<<"PASS emittedClipsExact="<<emitted<<" coveredQuadPixels="<<covered<<" uncoveredQuadPixels="<<uncovered<<" selectedScissorExact="<<selectedExact
        <<" originalUVAnchorsExact="<<anchorExact<<" originalNeighborQuadUnobserved=1 textureNotReplayed=1 debugLayerErrors=0 productionAccepted=0 parityCertified=0\n";
}
