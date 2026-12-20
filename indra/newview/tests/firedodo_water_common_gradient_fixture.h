// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Included inside firedodo_literal_test, after Vertex/Detail declarations.
// Offline candidate only: derive a rational plane from the three saved vertices.
// No captured fragment values, raster gradients, pixel-specific constants or LOD bias.
struct CommonPlane {
    std::array<double,2> origin{};
    std::array<std::array<double,3>,7> plane{}; // dx, dy, value at primitive centroid
    std::array<float,32> gpu{}; // seven float4 planes + float4 origin, b1 on D3D12
};
static CommonPlane commonPlane(const std::array<Vertex,3>& vertex)
{
    CommonPlane result{}; std::array<std::array<double,2>,3> window{};
    for(unsigned i=0;i<3;++i) {
        require(vertex[i].clip[3]>0,"common plane requires positive source W");
        for(unsigned axis=0;axis<2;++axis) {
            window[i][axis]=(double(vertex[i].clip[axis])/vertex[i].clip[3]+1)*
                (axis?height:width)*.5;
            result.origin[axis]+=window[i][axis]/3;
        }
    }
    // One rounding of the centroid, independent of whichever fragment is inspected.
    for(unsigned axis=0;axis<2;++axis) {
        result.origin[axis]=float(result.origin[axis]); result.gpu[28+axis]=float(result.origin[axis]);
    }
    const double x1=window[1][0]-window[0][0],y1=window[1][1]-window[0][1];
    const double x2=window[2][0]-window[0][0],y2=window[2][1]-window[0][1];
    const double determinant=x1*y2-x2*y1;
    require(std::isfinite(determinant) && std::abs(determinant)>1e-10,"common plane nondegenerate primitive");
    for(unsigned c=0;c<7;++c) {
        std::array<double,3> value{};
        for(unsigned i=0;i<3;++i)
            value[i]=(c==6?1.0:double(c<4?vertex[i].uv[c]:vertex[i].tail[c-4]))/vertex[i].clip[3];
        auto& p=result.plane[c];
        p[0]=((value[1]-value[0])*y2-(value[2]-value[0])*y1)/determinant;
        p[1]=(x1*(value[2]-value[0])-x2*(value[1]-value[0]))/determinant;
        p[2]=value[0]+p[0]*(result.origin[0]-window[0][0])+p[1]*(result.origin[1]-window[0][1]);
        for(unsigned k=0;k<3;++k) {
            require(std::isfinite(p[k]),"common plane finite coefficient"); result.gpu[4*c+k]=float(p[k]);
        }
        for(unsigned i=0;i<3;++i) {
            const double reconstructed=p[2]+p[0]*(window[i][0]-result.origin[0])+p[1]*(window[i][1]-result.origin[1]);
            require(std::abs(reconstructed-value[i])<1e-10*(1+std::abs(value[i])),"independent plane reconstructs all source vertices");
        }
    }
    return result;
}
static double commonValue(const CommonPlane& p,unsigned c,double x,double y)
{
    return p.plane[c][2]+p.plane[c][0]*(x-p.origin[0])+p.plane[c][1]*(y-p.origin[1]);
}
static std::array<double,4> commonReference(const CommonPlane& p,unsigned wave,unsigned x,unsigned y)
{
    std::array<double,4> result{};
    for(unsigned axis=0;axis<2;++axis) {
        const double px=(axis?x:(x&~1u))+.5,py=(axis?(y&~1u):y)+.5;
        const double d=commonValue(p,6,px,py),next=d+p.plane[6][axis];
        require(d>0 && next>0,"common reference positive quad denominators");
        for(unsigned c=0;c<2;++c) {
            const unsigned component=wave*2+c;
            const double n=commonValue(p,component,px,py);
            result[2*axis+c]=(p.plane[component][axis]*d-n*p.plane[6][axis])/(d*next);
            const double q0=n/d,q1=commonValue(p,component,px+(axis?0:1),py+(axis?1:0))/next;
            require(std::abs(result[2*axis+c]-(q1-q0))<1e-10*(1+std::abs(q0)),
                "rational difference identity independently matches two quotient evaluations");
        }
    }
    return result;
}
static std::string commonShader(bool native)
{
    // Identical operation graph in both fragment stages, with explicit no-contraction.
    std::string s=R"SHADER(
float commonScalar(int c, VEC2 pixel) {
    precise VEC2 delta=pixel-commonOrigin.xy;
    precise float x=commonPlanes[c].x*delta.x;
    precise float y=commonPlanes[c].y*delta.y;
    precise float sum=x+y;
    precise float value=sum+commonPlanes[c].z; return value;
}
float commonDelta(int c, int axis, VEC2 pixel) {
    precise float n=commonScalar(c,pixel), d=commonScalar(6,pixel);
    precise float ns=axis==0?commonPlanes[c].x:commonPlanes[c].y;
    precise float ds=axis==0?commonPlanes[6].x:commonPlanes[6].y;
    precise float a=ns*d, b=n*ds;
    precise float numerator=a-b;
    precise float next=d+ds, denominator=d*next;
    precise float value=numerator/denominator; return value;
}
VEC2 commonUV(int wave, VEC2 pixel) {
    precise float d=commonScalar(6,pixel);
    precise float u=commonScalar(2*wave,pixel)/d;
    precise float v=commonScalar(2*wave+1,pixel)/d; return VEC2(u,v);
}
VEC4 commonGradient(int wave, VEC2 pixel) {
    VEC2 left=VEC2(floor(pixel.x*.5)*2+.5,pixel.y);
    VEC2 bottom=VEC2(pixel.x,floor(pixel.y*.5)*2+.5);
    return VEC4(commonDelta(2*wave,0,left),commonDelta(2*wave+1,0,left),
        commonDelta(2*wave,1,bottom),commonDelta(2*wave+1,1,bottom));
}
)SHADER";
    for(const auto& replacement:std::array<std::pair<const char*,const char*>,2>{{
        {"VEC2",native?"float2":"vec2"},{"VEC4",native?"float4":"vec4"}}}) {
        std::size_t at=0;
        while((at=s.find(replacement.first,at))!=std::string::npos) {
            s.replace(at,std::strlen(replacement.first),replacement.second); at+=std::strlen(replacement.second);
        }
    }
    return (native?"cbuffer Common:register(b1){float4 commonPlanes[7];float4 commonOrigin;}\n":
        "uniform vec4 commonPlanes[7];uniform vec4 commonOrigin;\n")+s;
}
static void commonReport(const Results& gl,const Results& native)
{
    unsigned exactGradients=0,exactSamples=0,points=0,negativeControls=0,uncovered=0,coverageDifferent=0;
    double maxReferenceRelative=0,maxBaselineRelative=0,maxUVChange=0;
    unsigned clipped=0;
    const auto print=[](const char* name,const auto& value) {
        std::cout<<' '<<name<<'=';
        for(unsigned c=0;c<value.size();++c) std::cout<<(c?",":"")<<value[c];
    };
    for(unsigned f=0;f<fixtureCount;++f) {
        const auto& fixture=fixtures[f]; clipped+=fixture.clipped;
        for(unsigned combination=0;combination<4;++combination) {
            const auto gd=vertices(fixture,combination,false),nd=vertices(fixture,combination,true);
            const auto plane=commonPlane(gd),nativePlane=commonPlane(nd);
            require(plane.gpu==nativePlane.gpu,"same selected XYW/UV gives identical primitive coefficients across APIs");
            for(bool nativeAPI:{false,true}) {
                const auto& uploaded=nativeAPI?nd:gd;
                const auto& emitted=nativeAPI?nativeClips[f][combination]:glClips[f][combination];
                for(unsigned v=0;v<3;++v) require(uploaded[v].clip==emitted[v],"candidate retains exact uploaded vertex clips");
            }
            require(glDetails[f][combination].quad[(fixture.x&1u)+2*(fixture.y&1u)]==gl[f][combination] &&
                nativeDetails[f][combination].quad[(fixture.x&1u)+2*(fixture.y&1u)]==native[f][combination],
                "candidate baseline remains unchanged with full quad scissor");
            auto altered=plane; altered.plane[0][0]+=.01;
            const auto clean=commonReference(plane,0,fixture.x,fixture.y),bad=commonReference(altered,0,fixture.x,fixture.y);
            require(std::abs(clean[0]-bad[0])>1e-5,"independent oracle rejects wrong numerator slope"); ++negativeControls;
            auto wrongOrigin=plane; wrongOrigin.origin[0]+=32;
            require(std::abs(commonValue(plane,6,fixture.x+.5,fixture.y+.5)-
                commonValue(wrongOrigin,6,fixture.x+.5,fixture.y+.5))>1e-12,
                "independent oracle detects wrong coordinate origin"); ++negativeControls;
            std::cout<<std::setprecision(17)<<"WaterCommonPrimitive frame="<<(f?17224:34667)<<" fixture="<<f
                <<" combination="<<combination<<" clipped="<<fixture.clipped<<" pixel="<<fixture.x<<','<<fixture.y
                <<" coefficientsSame=1 sourceVertices=3 vertexReconstruction=1 centroidOrigin=1 capturedGradientUsed=0"
                <<" pixelSpecificFit=0 lodBias=0 emittedClipsExact=1 baselineSelectedUnchanged=1 productionAccepted=0";
            print("coefficients",plane.gpu); std::cout<<std::endl;
            for(unsigned v=0;v<3;++v) {
                const std::array<float,3> clipXYW{{gd[v].clip[0],gd[v].clip[1],gd[v].clip[3]}};
                const std::array<float,6> uv{{gd[v].uv[0],gd[v].uv[1],gd[v].uv[2],gd[v].uv[3],gd[v].tail[0],gd[v].tail[1]}};
                std::cout<<"WaterCommonVertex fixture="<<f<<" combination="<<combination<<" vertex="<<v;
                print("clipXYW",clipXYW); print("uv",uv); std::cout<<std::endl;
            }
            if(f==0) for(bool nativeAPI:{false,true}) {
                const auto& baseline=nativeAPI?native[f][combination]:gl[f][combination];
                const auto& d=nativeAPI?nativeDetails[f][combination]:glDetails[f][combination];
                for(unsigned p=0;p<5;++p) {
                    std::cout<<"WaterCommonBaseline combination="<<combination<<" api="<<(nativeAPI?"D3D12":"GL")<<" plane="<<p;
                    print("value",baseline[p]); std::cout<<std::endl;
                }
                for(unsigned w=0;w<3;++w) {
                    const unsigned pair=w==1?2:0;
                    const auto gradient=w==2?d.derivative[2]:std::array<float,4>{{
                        d.derivative[0][pair],d.derivative[0][pair+1],d.derivative[1][pair],d.derivative[1][pair+1]}};
                    std::cout<<"WaterCommonBaselineGradient combination="<<combination<<" api="<<(nativeAPI?"D3D12":"GL")<<" wave="<<w;
                    print("value",gradient); std::cout<<std::endl;
                }
            }
            for(unsigned corner=0;corner<4;++corner) {
                const unsigned x=(fixture.x&~1u)+(corner&1u),y=(fixture.y&~1u)+corner/2;
                const auto& g=glDetails[f][combination].commonQuad[corner];
                const auto& n=nativeDetails[f][combination].commonQuad[corner];
                const bool gc=glDetails[f][combination].quad[corner][4][3]>0,nc=nativeDetails[f][combination].quad[corner][4][3]>0;
                if(!gc || !nc) {
                    for(unsigned p=0;p<8;++p) {
                        if(!gc) require(g[p]==std::array<float,4>{},"uncovered GL candidate remains cleared");
                        if(!nc) require(n[p]==std::array<float,4>{},"uncovered native candidate remains cleared");
                    }
                    ++uncovered; coverageDifferent+=(gc!=nc);
                    std::cout<<"WaterCommonCoverage fixture="<<f<<" combination="<<combination<<" corner="<<corner
                        <<" glCovered="<<gc<<" nativeCovered="<<nc<<" gradientAccepted=0 clearedAgreementCredited=0 productionAccepted=0"<<std::endl;
                    continue;
                }
                require(g[7][3]==1 && n[7][3]==1 && g[7][2]>0 && n[7][2]>0,"candidate quad covered with positive denominator");
                for(unsigned p=0;p<8;++p) for(unsigned c=0;c<4;++c)
                    require(std::isfinite(g[p][c]) && std::isfinite(n[p][c]),"common GPU finite outputs");
                require(g[6]==n[6] && g[7]==n[7],"primitive quotient UV and denominator exact across APIs");
                double uvReference=0,uvChange=0;
                for(unsigned c=0;c<6;++c) {
                    const double observed=c<4?g[6][c]:g[7][c-4];
                    const double reference=commonValue(plane,c,x+.5,y+.5)/commonValue(plane,6,x+.5,y+.5);
                    uvReference=std::max(uvReference,std::abs(observed-reference));
                    for(const auto* d:{&glDetails[f][combination],&nativeDetails[f][combination]}) {
                        const double baseline=c<4?d->quad[corner][0][c]:d->quad[corner][1][c-4];
                        uvChange=std::max(uvChange,std::abs(observed-baseline));
                    }
                }
                maxUVChange=std::max(maxUVChange,uvChange);
                std::cout<<"WaterCommonUV fixture="<<f<<" combination="<<combination<<" corner="<<corner
                    <<" pixel="<<x<<','<<y<<" bothCovered=1 exactUV=1 maxDoubleReferenceError="<<uvReference
                    <<" maxBaselineUVChange="<<uvChange<<" productionAccepted=0";
                print("common0",g[6]); print("common1",g[7]); std::cout<<std::endl;
                for(unsigned wave=0;wave<3;++wave) {
                    const auto reference=commonReference(plane,wave,x,y);
                    double scale=0,error=0,baselineError=0;
                    bool baselineQuadAvailable=true;
                    for(unsigned c=0;c<4;++c) {
                        scale=std::max(scale,std::abs(reference[c]));
                        error=std::max(error,std::abs(double(g[wave][c])-reference[c]));
                        for(const auto* d:{&glDetails[f][combination],&nativeDetails[f][combination]}) {
                            const unsigned axis=c/2,component=2*wave+c%2;
                            const unsigned lo=axis?(corner&1u):(corner&2u),hi=lo+(axis?2:1);
                            if(d->quad[lo][4][3]<=0 || d->quad[hi][4][3]<=0) { baselineQuadAvailable=false; continue; }
                            const auto value=[&](unsigned q) {return component<4?d->quad[q][0][component]:d->quad[q][1][component-4];};
                            baselineError=std::max(baselineError,std::abs(double(value(hi))-value(lo)-reference[c]));
                        }
                    }
                    require(scale>1e-8,"gradient oracle nonzero and not vacuous");
                    const double relative=error/scale,baselineRelative=baselineError/scale;
                    maxReferenceRelative=std::max(maxReferenceRelative,relative);
                    if(baselineQuadAvailable) maxBaselineRelative=std::max(maxBaselineRelative,baselineRelative);
                    require(g[wave]==n[wave],"common vertex-derived gradients exact across APIs"); ++exactGradients;
                    require(g[3+wave]==n[3+wave] && g[3+wave][3]==1,"common gradient synthetic mip sample exact across APIs"); ++exactSamples;
                    std::cout<<"WaterCommonGradient fixture="<<f<<" combination="<<combination<<" corner="<<corner<<" wave="<<wave
                        <<" exactGradient=1 exactSample=1 referenceRelativeError="<<relative<<" baselineReferenceRelativeError="<<baselineRelative
                        <<" baselineQuadAvailable="<<baselineQuadAvailable
                        <<" accuracyWithin1e4="<<(relative<1e-4)<<" fullWaterParityCertified=0";
                    print("gl",g[wave]); print("native",n[wave]); print("doubleReference",reference);
                    print("sample",g[3+wave]); std::cout<<std::endl;
                }
                ++points;
            }
            for(unsigned wave=0;wave<3;++wave) {
                std::cout<<"WaterCommonSelectedMip fixture="<<f<<" combination="<<combination<<" wave="<<wave
                    <<" commonLevel="<<glDetails[f][combination].mip[6+wave][0]*8;
                print("baselineGL",glDetails[f][combination].mip[wave]);
                print("baselineNative",nativeDetails[f][combination].mip[wave]); std::cout<<std::endl;
            }
        }
    }
    require(points+uncovered==128 && points>=32 && exactGradients==points*3 && exactSamples==points*3 && clipped==3 && negativeControls==64,
        "complete eight primitive clipped/unclipped four-combination quad matrix and negative controls");
    std::cout<<"WaterCommonSummary fixtures=8 unclipped=5 clipped="<<clipped<<" combinations=4 points="<<points
        <<" exactGradients="<<exactGradients<<" exactSamples="<<exactSamples<<" negativeControls="<<negativeControls
        <<" uncoveredCorners="<<uncovered<<" coverageDifferent="<<coverageDifferent<<" clearedAgreementCredited=0"
        <<" maxReferenceRelativeError="<<maxReferenceRelative<<" maxBaselineReferenceRelativeError="<<maxBaselineRelative
        <<" maxBaselineUVChange="<<maxUVChange<<" candidateAccuracyWithin1e4="<<(maxReferenceRelative<1e-4)
        <<" originalNormalTextureReplayed=0 originalGLExecutionUnobserved=1 fullObserverGateUnwaived=1 productionAccepted=0"<<std::endl;
    std::cout<<"[PASS] Common vertex-derived GPU gradients: eight primitives, all quad corners accounted for, exact covered dual-API gradients and synthetic mip samples; production parity NOT certified"<<std::endl;
}
