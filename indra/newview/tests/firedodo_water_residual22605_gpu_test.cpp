// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// PRIVATE captured second/small-window frame only. Reuse bounded GPU runners.
// No live viewer, normal texture, lighting, or production shader is changed.
#define FIREDODO_WATER_LOD_TRIANGLE_FOCUSED_TEST
#define FIREDODO_WATER_LOD_TRIANGLE_FRAME22605
#define main firedodoHistoricalTermTestMain
#include "firedodo_water_term_replay_gl_test.cpp"
#undef main

namespace residual22605_test {
using namespace firedodo_literal_test;
static const Fixture captured={-2,454,1569,{{
        {{{-325.3302f,406.089783f,584.605469f,584.691345f}},{{-325.3302f,406.089783f,584.648376f,584.691345f}},{{25.106758117675781f,-13.053864479064941f,220.8885498046875f,-248.76925659179688f,57.970535278320312f,-56.316112518310547f}},{{25.106758117675781f,-13.053864479064941f,220.8885498046875f,-248.76925659179688f,57.970535278320312f,-56.316112518310547f}}},
        {{{-362.588013f,417.265259f,600.198486f,600.28125f}},{{-362.588013f,417.265259f,600.239868f,600.28125f}},{{26.638429641723633f,-13.053866386413574f,238.119873046875f,-248.769287109375f,61.799713134765625f,-56.316120147705078f}},{{26.638429641723633f,-13.053866386413574f,238.11985778808594f,-248.769287109375f,61.799713134765625f,-56.316120147705078f}}},
        {{{-385.707397f,399.255554f,575.069763f,575.157471f}},{{-385.707397f,399.255554f,575.113586f,575.157471f}},{{26.651641845703125f,-11.773865699768066f,238.26849365234375f,-219.96928405761719f,61.832744598388672f,-49.916118621826172f}},{{26.651641845703125f,-11.773866653442383f,238.26847839355469f,-219.96929931640625f,61.832740783691406f,-49.916118621826172f}}}
    }},4,1,false};
static const std::array<std::array<float,6>,2> originalUV{{
    {{26.536054611206055f,-12.837667465209961f,236.96815490722656f,-243.90481567382812f,61.543781280517578f,-55.235122680664062f}},
    {{26.540050506591797f,-12.840085983276367f,237.01309204101562f,-243.95925903320312f,61.553764343261719f,-55.247226715087891f}}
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
        ((y[1]-y[2])*(454.5-x[2])+(x[2]-x[1])*(1569.5-y[2]))/area,
        ((y[2]-y[0])*(454.5-x[2])+(x[0]-x[2])*(1569.5-y[2]))/area,0}};
    lambda[2]=1-lambda[0]-lambda[1];
    for(unsigned v=0;v<3;++v){require(lambda[v]>0,"original selected location inside model, not refitted");
        const double q=lambda[v]/data[v].clip[3];out.reciprocal+=q;
        for(unsigned c=0;c<6;++c)out.uv[c]+=q*(c<4?data[v].uv[c]:data[v].tail[c-4]);}
    for(auto& c:out.uv)c/=out.reciprocal;return out;
}
}
int main() {
    using namespace firedodo_literal_test;using namespace residual22605_test;
    fixtures[0]=captured;
    Context context;Api api;
    std::cout<<std::setprecision(17)<<"Residual22605Input frame=22605 extent=2341,1852 pixel=454,1569 primitive=14733 draw=6 local=13 vertices=3 accidentalFirstCaptureExcluded=1 originalShadersUnobserved=1\n";
    std::cout<<"Residual22605GLAdapter vendor="<<glGetString(GL_VENDOR)<<" renderer="<<glGetString(GL_RENDERER)<<" version="<<glGetString(GL_VERSION)<<std::endl;
    for(unsigned v=0;v<3;++v){
        std::cout<<"Residual22605Vertex vertex="<<v;
        print("glClip",captured.vertex[v].glClip);print("nativeClip",captured.vertex[v].nativeClip);
        print("glUV",captured.vertex[v].glUV);print("nativeUV",captured.vertex[v].nativeUV);std::cout<<'\n';
    }
    const auto gl=runGL(api),native=runNative();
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
            std::cout<<"Residual22605Quad combination="<<combination<<" api="<<(n?"D3D12":"GL")<<" corner="<<corner;
            print("uv",coordinates(detail.quad[corner]));std::cout<<" covered="<<active<<" skippedIsNotAgreement="<<!active<<" originalNeighborUnobserved=1\n";
        }
        if(combination==apiIndex){
            const auto fresh=coordinates(packet);anchorExact+=fresh==originalUV[apiIndex];
            std::cout<<"Residual22605Anchor api="<<(n?"D3D12":"GL");print("freshUV",fresh);print("originalUV",originalUV[apiIndex]);
            std::cout<<" allSixUVExact="<<(fresh==originalUV[apiIndex])<<" originalCompilerEquivalenceUnproven=1\n";
        }
        std::cout<<"Residual22605Coverage combination="<<combination<<" api="<<(n?"D3D12":"GL")<<" unchangedClips=3 selectedCovered=1 selectedScissorExact=1 productionAccepted=0\n";
        const auto hypothesis=model(combination,n);const auto observed=coordinates(packet);
        double maximum=0;for(unsigned c=0;c<6;++c)maximum=std::max(maximum,std::abs(hypothesis.uv[c]-observed[c]));
        std::cout<<"Residual22605ViewportModel combination="<<combination<<" api="<<(n?"D3D12":"GL");
        std::cout<<" windowX=";for(unsigned v=0;v<3;++v)std::cout<<(v?",":"")<<hypothesis.windowX[v];
        std::cout<<" windowY=";for(unsigned v=0;v<3;++v)std::cout<<(v?",":"")<<hypothesis.windowY[v];
        std::cout<<" uv=";for(unsigned c=0;c<6;++c)std::cout<<(c?",":"")<<hypothesis.uv[c];
        std::cout<<" reciprocal="<<hypothesis.reciprocal<<" maximumFreshUVResidual="<<maximum
            <<" fixedF32SeparateEven8OriginModel=1 perPixelFit=0 driverViewportInstructionsUnobserved=1 originalInterpolationUnobserved=1 productionAccepted=0\n";
    }
    require(emitted==24 && covered+uncovered==32 && selectedExact==8,"all unchanged inputs and bounded coverage/scissor controls complete");
    const auto g=coordinates(gl[0][0]),n=coordinates(native[0][1]);
    std::array<float,6> delta{};for(unsigned c=0;c<6;++c)delta[c]=n[c]-g[c];
    std::cout<<"Residual22605Pair";print("nativeMinusGLUV",delta);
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
            std::cout<<"Residual22605ViewportControl combination="<<combination<<" api="<<(a?"D3D12":"GL")
                <<" originalUVError="<<before<<" candidateUVError="<<after<<" originalPacketExact="<<(candidate==original);
            print("freshUV",fresh);std::cout<<" WPreserving=1 fixedWholeTriangleTransform=1 inputUVNotChanged=1 actualExtentUsed=1"
                <<" originalDepthAndSceneRGBNotCertified=1 originalShadersUnobserved=1 productionAccepted=0\n";
        }
    }
    std::cout<<"PASS emittedClipsExact="<<emitted<<" coveredQuadPixels="<<covered<<" uncoveredQuadPixels="<<uncovered<<" selectedScissorExact="<<selectedExact
        <<" originalUVAnchorsExact="<<anchorExact<<" originalNeighborQuadUnobserved=1 textureNotReplayed=1 debugLayerErrors=0 productionAccepted=0 parityCertified=0\n";
}
