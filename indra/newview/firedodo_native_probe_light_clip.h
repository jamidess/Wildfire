// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable conservative no-fragment proof for actual deferred light-volume draws.
#pragma once
#include "firedodo_native_frame.h"
#include <array>
#include <cmath>
#include <limits>
#include <string>

namespace firedodo_native
{
enum class ProbeLightClipKind {PointBox,SpotBox};
enum class ProbeLightClipDepth {NegativeOneToOne,ZeroToOne};
struct ProbeLightClipProof
{
    Id frame=0;
    Extent extent;
    ProbeLightClipKind kind=ProbeLightClipKind::PointBox;
    // Actual original vertex-buffer positions, not a synthesized replacement.
    std::array<std::array<float,3>,8> positions{};
    std::array<float,16> modelViewProjectionGL{}; // linked column-major uniform
    std::array<float,3> center{};
    float size=0;
    ProbeLightClipDepth depthMode=ProbeLightClipDepth::NegativeOneToOne;
    bool depthClamp=false;
};

inline bool probeLightClipProvenEmpty(const ProbeLightClipProof& proof,Id frame,Extent extent,
    std::string* diagnostic=nullptr,unsigned* plane=nullptr)
{
    if(plane)*plane=(std::numeric_limits<unsigned>::max)();
    const auto reject=[&](const char* reason){if(diagnostic)*diagnostic=reason;return false;};
    if(!frame || frame==invalidCompletion || proof.frame!=frame)return reject("frame");
    if(!extent.valid() || !proof.extent.valid() || proof.extent.width!=extent.width ||
        proof.extent.height!=extent.height)return reject("extent");
    if(static_cast<unsigned>(proof.kind)>static_cast<unsigned>(ProbeLightClipKind::SpotBox))return reject("kind");
    if(static_cast<unsigned>(proof.depthMode)>static_cast<unsigned>(ProbeLightClipDepth::ZeroToOne))return reject("depth-mode");
    // This bounded profile cannot overflow a binary32 multiply or dot product.
    // It includes ordinary viewer coordinates/projections by a wide margin.
    constexpr double maximumMagnitude=1.e12;
    for(float value:proof.center)if(!std::isfinite(value) || std::abs(double(value))>maximumMagnitude)return reject("center");
    for(float value:proof.modelViewProjectionGL)
        if(!std::isfinite(value) || std::abs(double(value))>maximumMagnitude)return reject("matrix");
    if(!std::isfinite(proof.size) || proof.size<=.001f || proof.size>1000000.f)return reject("size");
    unsigned corners=0;
    for(const auto& vertex:proof.positions)
    {
        unsigned corner=0;
        for(unsigned axis=0;axis<3;++axis)
        {
            if(vertex[axis]!=-1.f && vertex[axis]!=1.f)return reject("positions-canonical");
            if(vertex[axis]>0)corner|=1u<<axis;
        }
        if(corners&(1u<<corner))return reject("positions-duplicate");
        corners|=1u<<corner;
    }
    if(corners!=255u)return reject("positions-canonical");
    struct Interval {double low=0,high=0;};
    std::array<std::array<Interval,4>,8> clips{};
    // pointLightV: p=position*size+center; clip=MVP*vec4(p,1).
    // Use a deliberately loose binary32 forward-error enclosure independent
    // of dot-product association and FMA contraction. eps (rather than eps/2)
    // and16 rounding steps dominate the shader's multiply/add chain. The
    // min-normal terms also cover a driver flushing subnormal inputs/results.
    constexpr double eps=double(std::numeric_limits<float>::epsilon());
    constexpr double tiny=double(std::numeric_limits<float>::min());
    constexpr double gamma=(16.*eps)/(1.-16.*eps);
    const double infinity=(std::numeric_limits<double>::infinity)();
    for(unsigned vertex=0;vertex<8;++vertex)
    {
        std::array<double,4> p{{0,0,0,1}},error{};
        for(unsigned axis=0;axis<3;++axis)
        {
            p[axis]=double(proof.positions[vertex][axis])*double(proof.size)+double(proof.center[axis]);
            error[axis]=4.*eps*(std::abs(double(proof.center[axis]))+std::abs(double(proof.size)))+8.*tiny;
        }
        for(unsigned row=0;row<4;++row)
        {
            double value=0,magnitude=0,inputError=0;
            for(unsigned column=0;column<4;++column)
            {
                const double coefficient=proof.modelViewProjectionGL[column*4+row];
                value+=coefficient*p[column];
                magnitude+=std::abs(coefficient)*(std::abs(p[column])+error[column]);
                inputError+=std::abs(coefficient)*error[column];
                // A subnormal uniform coefficient may itself flush to zero.
                if(std::abs(coefficient)<tiny)
                    inputError+=tiny*(std::abs(p[column])+error[column]);
            }
            const double bound=inputError+gamma*magnitude+64.*tiny;
            if(!std::isfinite(value) || !std::isfinite(bound))return reject("transform-range");
            clips[vertex][row]={std::nextafter(value-bound,-infinity),std::nextafter(value+bound,infinity)};
        }
    }
    static constexpr const char* names[]{"clipped-left","clipped-right","clipped-bottom","clipped-top","clipped-near","clipped-far"};
    for(unsigned candidate=0;candidate<6;++candidate)
    {
        if(proof.depthClamp && candidate>=4)continue;
        bool outside=true;
        for(const auto& clip:clips)
        {
            double upper=0;
            switch(candidate)
            {
            case 0:upper=clip[3].high+clip[0].high;break;
            case 1:upper=clip[3].high-clip[0].low;break;
            case 2:upper=clip[3].high+clip[1].high;break;
            case 3:upper=clip[3].high-clip[1].low;break;
            case 4:upper=proof.depthMode==ProbeLightClipDepth::ZeroToOne?clip[2].high:clip[3].high+clip[2].high;break;
            default:upper=clip[3].high-clip[2].low;break;
            }
            if(!(std::nextafter(upper,infinity)<0)){outside=false;break;}
        }
        if(outside)
        {
            if(plane)*plane=candidate;
            if(diagnostic)*diagnostic=names[candidate];
            return true;
        }
    }
    return reject("intersecting-or-uncertain");
}
}
