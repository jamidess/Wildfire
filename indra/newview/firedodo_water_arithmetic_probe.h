// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cfenv>
#include <cmath>

namespace firedodo_native
{
// Offline hypotheses, NOT a GPU instruction emulator. Explicit rounding stops
// the host compiler contracting/reassociating the separate-operation model.
inline float waterArithmeticRound(double value) { volatile float rounded=static_cast<float>(value); return rounded; }
inline float waterArithmeticAdd(float a,float b) { return waterArithmeticRound(double(a)+double(b)); }
inline float waterArithmeticMul(float a,float b) { return waterArithmeticRound(double(a)*double(b)); }
inline float waterArithmeticFma(float a,float b,float c) { volatile float rounded=std::fma(a,b,c); return rounded; }

struct WaterArithmeticModel
{
    float z=0,w=0,divide=0,reciprocal=0;
    bool valid=false;
};
struct WaterArithmeticEvidence
{
    // Staged separate / staged FMA / affine-folded separate / affine-folded FMA.
    std::array<WaterArithmeticModel,4> models{};
    double referenceZ=0,referenceW=0,referenceDivide=0;
};
inline const char* waterArithmeticModelName(unsigned model)
{
    const char* names[]={"staged-separate","staged-fma","folded-separate","folded-fma"};
    return model<4?names[model]:"invalid";
}
inline bool waterArithmeticEvidence(const std::array<float,16>& rowMajorMatrix,
    const std::array<float,3>& uvDepth,WaterArithmeticEvidence& result)
{
    result={};
    if(std::fegetround()!=FE_TONEAREST) return false;
    for(float value:rowMajorMatrix) if(!std::isfinite(value)) return false;
    for(float value:uvDepth) if(!std::isfinite(value)) return false;
    if(uvDepth[2]<0 || uvDepth[2]>1) return false;
    std::array<float,3> ndc{};
    for(unsigned axis=0;axis<3;++axis) ndc[axis]=waterArithmeticAdd(waterArithmeticMul(uvDepth[axis],2),-1);
    WaterArithmeticEvidence candidate;
    for(unsigned row=2;row<4;++row) {
        const float* m=rowMajorMatrix.data()+row*4;
        double reference=m[3];
        for(unsigned axis=0;axis<3;++axis) reference+=double(m[axis])*(double(uvDepth[axis])*2-1);
        if(row==2) candidate.referenceZ=reference; else candidate.referenceW=reference;
        const float constant=waterArithmeticAdd(waterArithmeticAdd(waterArithmeticAdd(m[3],-m[0]),-m[1]),-m[2]);
        for(unsigned model=0;model<4;++model) {
            const bool folded=model>=2,fused=(model&1)!=0;
            std::array<float,3> coefficient{};
            for(unsigned axis=0;axis<3;++axis) coefficient[axis]=folded?waterArithmeticMul(m[axis],2):m[axis];
            const auto& input=folded?uvDepth:ndc;
            // Fixed constant-first, Z/Y/X dot order. Other compiler schedules are
            // not enumerated; agreement cannot establish actual shader lowering.
            float sum=folded?constant:m[3];
            for(unsigned index=3;index>0;--index) { const unsigned axis=index-1; sum=fused?
                waterArithmeticFma(coefficient[axis],input[axis],sum):
                waterArithmeticAdd(sum,waterArithmeticMul(coefficient[axis],input[axis])); }
            if(row==2) candidate.models[model].z=sum; else candidate.models[model].w=sum;
        }
    }
    if(!std::isfinite(candidate.referenceZ) || !std::isfinite(candidate.referenceW) || candidate.referenceW==0) return false;
    candidate.referenceDivide=candidate.referenceZ/candidate.referenceW;
    if(!std::isfinite(candidate.referenceDivide)) return false;
    for(auto& model:candidate.models) {
        if(!std::isfinite(model.z) || !std::isfinite(model.w) || model.w==0) continue;
        model.divide=waterArithmeticRound(double(model.z)/double(model.w));
        model.reciprocal=waterArithmeticMul(model.z,waterArithmeticRound(1./double(model.w)));
        model.valid=std::isfinite(model.divide) && std::isfinite(model.reciprocal);
    }
    result=candidate; return true;
}
inline bool waterArithmeticGuard(float waterZ,float sceneZ)
{
    // Preserve the original comparison, not an algebraically rearranged margin.
    return waterZ<waterArithmeticAdd(sceneZ,-.05f);
}
struct WaterUvBoundaryEvidence
{
    std::array<double,2> scaled{},nearestBoundaryDistance{},floatStepTexels{};
};
inline bool waterUvBoundaryEvidence(const std::array<float,2>& uv,unsigned width,unsigned height,
    WaterUvBoundaryEvidence& result)
{
    result={};
    if(!width || !height || width>4096 || height>4096) return false;
    WaterUvBoundaryEvidence candidate;
    for(unsigned axis=0;axis<2;++axis) {
        if(!std::isfinite(uv[axis]) || uv[axis]<0 || uv[axis]>1) return false;
        const double extent=axis?height:width;
        candidate.scaled[axis]=double(uv[axis])*extent;
        candidate.nearestBoundaryDistance[axis]=candidate.scaled[axis]-std::round(candidate.scaled[axis]);
        candidate.floatStepTexels[axis]=(double(std::nextafter(uv[axis],INFINITY))-double(uv[axis]))*extent;
    }
    result=candidate; return true;
}
}
