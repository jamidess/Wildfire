// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_impostor_sampling.h"

#include <array>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>

// Private CPU reference for the shared native production sampling helper.
// This graph transports X differences to the lower logical quad row
// using the candidate primitive's own UV and reciprocal-W derivatives. It owns
// neither a GL observation nor an authored LOD/UV correction constant.
// reciprocalW below means the affine interpolated reciprocal clip-W, not the
// D3D pixel shader's SV_Position.w. The D3D caller computes 1/SV_Position.w
// unconditionally before this helper evaluates derivatives; GL gl_FragCoord.w
// already has the reciprocal-W meaning. The pure reference accepts the affine R.
namespace impostor_quad_rephase
{
using Pair=std::array<float,2>;
struct Result { Pair dx{}; bool valid=false; };

inline bool finite(const Pair& value)
{ return std::isfinite(value[0]) && std::isfinite(value[1]); }

// Explicit binary32 stores prevent host contraction/reassociation from silently
// replacing the staged HLSL arithmetic graph in this private CPU reference.
inline float add(float a,float b) { volatile float value=a+b; return value; }
inline float sub(float a,float b) { volatile float value=a-b; return value; }
inline float mul(float a,float b) { volatile float value=a*b; return value; }
inline float divide(float a,float b) { volatile float value=a/b; return value; }

inline Result reference(const Pair& q,float reciprocalW,const Pair& fineDX,const Pair& fineDY,
    float reciprocalDX,float reciprocalDY,const Pair& pixel,const Pair& viewportExtent,const Pair& nativeCoarseDX)
{
    Result result{nativeCoarseDX,false};
    if(!finite(q) || !finite(fineDX) || !finite(fineDY) || !finite(pixel) || !finite(viewportExtent) ||
       !finite(nativeCoarseDX) || !std::isfinite(reciprocalW) || reciprocalW<=0 ||
       !std::isfinite(reciprocalDX) || !std::isfinite(reciprocalDY)) return result;
    for(unsigned axis=0;axis<2;++axis)
        if(viewportExtent[axis]<1 || viewportExtent[axis]>512 || viewportExtent[axis]!=std::floor(viewportExtent[axis]) ||
           pixel[axis]<0 || pixel[axis]>=viewportExtent[axis] ||
           sub(pixel[axis],std::floor(pixel[axis]))!=.5f) return result;
    if(static_cast<unsigned>(viewportExtent[1])%2!=0) return result;
    const bool right=static_cast<unsigned>(std::floor(pixel[0]))%2!=0;
    const bool bottom=static_cast<unsigned>(std::floor(pixel[1]))%2!=0;
    const float stepX=right?-1.f:1.f,stepY=bottom?-1.f:1.f;
    Pair qX{},qY{},n{},nX{},nY{},sumN{},diagonalN{};
    const float rX=add(reciprocalW,mul(reciprocalDX,stepX));
    const float rY=add(reciprocalW,mul(reciprocalDY,stepY));
    const float sumR=add(rX,rY),diagonalR=sub(sumR,reciprocalW);
    for(unsigned lane=0;lane<2;++lane) {
        qX[lane]=add(q[lane],mul(fineDX[lane],stepX));
        qY[lane]=add(q[lane],mul(fineDY[lane],stepY));
        n[lane]=mul(q[lane],reciprocalW); nX[lane]=mul(qX[lane],rX); nY[lane]=mul(qY[lane],rY);
        sumN[lane]=add(nX[lane],nY[lane]); diagonalN[lane]=sub(sumN[lane],n[lane]);
    }
    if(!finite(qX) || !finite(qY) || !finite(n) || !finite(nX) || !finite(nY) ||
       !finite(sumN) || !finite(diagonalN) || !std::isfinite(rX) || !std::isfinite(rY) ||
       !std::isfinite(sumR) || !std::isfinite(diagonalR) || rX<=0 || rY<=0 || diagonalR<=0) return result;
    // Constant W makes UV affine: retain the actual original coarse X bits
    // instead of introducing q*r rounding or switching to another fine lane.
    if(reciprocalDX==0 && reciprocalDY==0) return {nativeCoarseDX,true};
    // At a lower-row invocation, ddx_fine already belongs to the requested row.
    if(bottom) return {fineDX,true};
    Pair diagonalQ{},candidate{};
    for(unsigned lane=0;lane<2;++lane) {
        diagonalQ[lane]=divide(diagonalN[lane],diagonalR);
        candidate[lane]=right?sub(qY[lane],diagonalQ[lane]):sub(diagonalQ[lane],qY[lane]);
    }
    if(!finite(diagonalQ) || !finite(candidate)) return result;
    return {candidate,true};
}

inline const char* shader()
{
    return firedodo_native::nativeImpostorQuadBottomRowSamplingShader();
}

inline unsigned CPUchecks()
{
    unsigned checks=0;
    const auto check=[&](bool value,const char* label) {
        ++checks; if(!value) throw std::runtime_error(std::string("private quad-row math: ")+label);
    };
    const auto same=[](const Pair& a,const Pair& b) { return std::memcmp(a.data(),b.data(),2*sizeof(float))==0; };
    const auto close=[](const Pair& a,const std::array<double,2>& b,double tolerance) {
        return std::fabs(double(a[0])-b[0])<=tolerance && std::fabs(double(a[1])-b[1])<=tolerance;
    };
    // Nonzero cross terms Nx*Ry-Rx*Ny make the horizontal difference vary
    // between rows. A denominator-only longitudinal transport is insufficient.
    const auto authored=[](double x,double y,bool constantW) {
        const double r=constantW?1.5:1.4+.21*x-.13*y;
        return std::array<double,3>{{(.2+.37*x+.11*y)/r,(.8-.17*x+.29*y)/r,r}};
    };
    for(bool constantW:{false,true}) {
        const auto tl=authored(0,0,constantW),tr=authored(1,0,constantW);
        const auto bl=authored(0,1,constantW),br=authored(1,1,constantW);
        const std::array<double,2> bottomOracle{{br[0]-bl[0],br[1]-bl[1]}};
        check(constantW || std::fabs((tr[0]-tl[0])-bottomOracle[0])>1e-3,"perspective cross-term changes row X difference nonvacuously");
        for(unsigned sy=0;sy<2;++sy) for(unsigned sx=0;sx<2;++sx) {
            const auto own=authored(sx,sy,constantW),left=authored(0,sy,constantW),right=authored(1,sy,constantW);
            const auto top=authored(sx,0,constantW),bottom=authored(sx,1,constantW);
            const Pair q{{float(own[0]),float(own[1])}};
            const Pair dx{{sub(float(right[0]),float(left[0])),sub(float(right[1]),float(left[1]))}};
            const Pair dy{{sub(float(bottom[0]),float(top[0])),sub(float(bottom[1]),float(top[1]))}};
            const float rx=sub(float(right[2]),float(left[2])),ry=sub(float(bottom[2]),float(top[2]));
            const Pair coarse{{sub(float(tr[0]),float(tl[0])),sub(float(tr[1]),float(tl[1]))}};
            const auto result=reference(q,float(own[2]),dx,dy,rx,ry,{{float(20+sx)+.5f,float(30+sy)+.5f}},{{64,64}},coarse);
            check(result.valid,"authored constant/perspective fixture admits each pixel parity");
            check(close(result.dx,bottomOracle,5e-7),"binary32 staged graph agrees with double rational bottom-row oracle");
            if(constantW) check(same(result.dx,coarse),"constant W retains original coarse X bits");
            else if(sy) check(same(result.dx,dx),"perspective lower row retains original fine X bits");
            if(!constantW && !sy) check(std::fabs(double(result.dx[0])-coarse[0])>1e-3,"top-row perspective candidate differs from original coarse row");
        }
    }
    const Pair q{{.125f,.25f}},dx{{.125f,-.0625f}},dy{{.03125f,.09375f}},pixel{{20.5f,30.5f}},viewportExtent{{64,64}};
    const Pair fallback{{-0.f,.3125f}};
    const float nan=std::numeric_limits<float>::quiet_NaN(),infinity=std::numeric_limits<float>::infinity();
    const Pair coarseULP{{std::nextafter(dx[0],infinity),dx[1]}};
    check(!same(dx,coarseULP),"constant-W identity control has distinct recorded coarse/fine bits");
    const auto constantIdentity=reference(q,1.5f,dx,dy,0,0,pixel,viewportExtent,coarseULP);
    check(constantIdentity.valid && same(constantIdentity.dx,coarseULP),"constant-W identity preserves actual coarse bits despite fine rounding difference");
    const auto rejects=[&](const Pair& candidateQ,float r,const Pair& candidateDX,const Pair& candidateDY,float rx,float ry,
        const Pair& candidatePixel,const Pair& candidateExtent,const char* label) {
        const auto result=reference(candidateQ,r,candidateDX,candidateDY,rx,ry,candidatePixel,candidateExtent,fallback);
        check(!result.valid,label); check(same(result.dx,fallback),"invalid candidate preserves original coarse X bits including signed zero");
    };
    const float fromPositionW=divide(1.f,4.f);
    check(fromPositionW==.25f,"PS position W is explicitly inverted before affine reciprocal-W reconstruction");
    const auto converted=reference(q,fromPositionW,dx,dy,0,0,pixel,viewportExtent,coarseULP);
    check(converted.valid && same(converted.dx,coarseULP),"positive finite PS-W conversion retains constant-W identity");
    for(float positionW:{0.f,-1.f,nan,infinity,std::numeric_limits<float>::denorm_min()})
        rejects(q,divide(1.f,positionW),dx,dy,0,0,pixel,viewportExtent,"invalid or overflowing PS-W reciprocal conversion falls back");
    for(float invalid:{0.f,-1.f,nan,infinity}) rejects(q,invalid,dx,dy,0,0,pixel,viewportExtent,"zero negative or nonfinite reciprocal W rejected");
    for(const Pair invalid:std::array<Pair,10>{{{{0,64}},{{513,64}},{{64,0}},{{64,513}},{{64,63}},{{64.25f,64}},{{64,64.5f}},{{nan,64}},{{64,nan}},{{64,infinity}}}})
        rejects(q,1,dx,dy,0,0,pixel,invalid,"invalid noninteger nonfinite or odd source viewportExtent rejected");
    for(const Pair invalid:std::array<Pair,8>{{{{-.5f,30.5f}},{{64.5f,30.5f}},{{20.5f,-.5f}},{{20.5f,64.5f}},{{20.25f,30.5f}},{{20.5f,30.25f}},{{nan,30.5f}},{{20.5f,infinity}}}})
        rejects(q,1,dx,dy,0,0,invalid,viewportExtent,"invalid pixel center rejected before integer parity conversion");
    rejects({{nan,.25f}},1,dx,dy,0,0,pixel,viewportExtent,"nonfinite original UV rejected");
    rejects({{.125f,infinity}},1,dx,dy,0,0,pixel,viewportExtent,"infinite original UV rejected");
    rejects(q,1,{{nan,0}},dy,0,0,pixel,viewportExtent,"nonfinite fine X rejected");
    rejects(q,1,dx,{{0,infinity}},0,0,pixel,viewportExtent,"nonfinite fine Y rejected");
    rejects(q,1,dx,dy,nan,0,pixel,viewportExtent,"nonfinite reciprocal X rejected");
    rejects(q,1,dx,dy,0,infinity,pixel,viewportExtent,"nonfinite reciprocal Y rejected");
    rejects(q,1,dx,dy,-1,0,pixel,viewportExtent,"zero horizontal helper denominator rejected");
    rejects(q,1,dx,dy,-2,0,pixel,viewportExtent,"negative horizontal helper denominator rejected");
    rejects(q,1,dx,dy,0,-1,pixel,viewportExtent,"zero vertical helper denominator rejected");
    rejects(q,1,dx,dy,0,-2,pixel,viewportExtent,"negative vertical helper denominator rejected");
    rejects(q,1,dx,dy,-.5f,-.5f,pixel,viewportExtent,"zero reconstructed diagonal denominator rejected");
    rejects(q,1,dx,dy,-.625f,-.625f,pixel,viewportExtent,"negative reconstructed diagonal denominator rejected");
    const float maximum=std::numeric_limits<float>::max();
    rejects({{maximum,.25f}},2,dx,dy,0,0,pixel,viewportExtent,"overflowing original numerator rejected");
    rejects({{maximum,.25f}},1,{{maximum,0}},dy,0,0,pixel,viewportExtent,"overflowing reconstructed helper UV rejected");
    rejects(q,maximum,dx,dy,maximum,0,pixel,viewportExtent,"overflowing helper reciprocal W rejected");
    rejects(q,maximum*.75f,dx,dy,0,0,pixel,viewportExtent,"overflowing intermediate reciprocal sum rejected");
    rejects({{0,0}},1,{{maximum*.5f,0}},{{0,0}},-.5f,-.49999988f,pixel,viewportExtent,"overflowing final diagonal quotient rejected");
    return checks;
}
}
