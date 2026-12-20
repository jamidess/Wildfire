// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_impostor_source_bounds.h"
#include <iostream>
#include <stdexcept>

namespace source_bounds_test
{
using namespace firedodo_native;
using Corners=std::array<std::array<float,3>,8>;
static unsigned checks=0;
static void check(bool value,const char* reason) { ++checks; if(!value) throw std::runtime_error(reason); }
static Corners box(float left,float right,float bottom,float top,float nearDistance,float farDistance)
{
    Corners result{};
    for(unsigned at=0;at<8;++at) result[at]={{at&1?right:left,at&2?top:bottom,-(at&4?farDistance:nearDistance)}};
    return result;
}
static Corners corners(const ImpostorSourceBounds& bounds)
{
    Corners result{};
    for(unsigned at=0;at<result.size();++at) for(unsigned axis=0;axis<3;++axis)
        result[at][axis]=(at&(1u<<axis))?bounds.maximum[axis]:bounds.minimum[axis];
    return result;
}
static bool equal(const ImpostorSourceFrustumFit& a,const ImpostorSourceFrustumFit& b)
{ return a.halfDimensions==b.halfDimensions && a.oldNdcMax==b.oldNdcMax && a.newNdcMax==b.newNdcMax; }
static void containment(const Corners& corners,float distance,unsigned width,unsigned height,const ImpostorSourceFrustumFit& fit)
{
    for(const auto& corner:corners) for(unsigned axis=0;axis<2;++axis) {
        const double actual=std::abs(double(corner[axis]))*distance/(-double(corner[2])*fit.halfDimensions[axis]);
        check(actual<=1.0-2.0/double(axis?height:width),"every actual eye-space corner is contained behind the full one-pixel source guard");
    }
}
static void run()
{
    checks=0;
    const auto front=box(-.5f,.5f,-1,1,2,4); ImpostorSourceFrustumFit fit;
    check(fitImpostorSourceFrustum(front,3,{{.5f,1}},512,512,.25f,8,fit),"near-front 3D source volume admits angular fit");
    check(fit.oldNdcMax[0]>1 && fit.oldNdcMax[1]>1 && fit.halfDimensions[0]>.5f && fit.halfDimensions[1]>1,
        "center-plane legacy dimensions decisively crop nearer eye-space corners"); containment(front,3,512,512,fit);
    const auto tall=box(-.45f,.45f,-.85f,1.35f,1.5f,2.25f);
    check(fitImpostorSourceFrustum(tall,2,{{.75f,.75f}},512,512,.25f,4,fit),"actual morphed crown well beyond a joint plus .25 allowance remains representable");
    check(fit.oldNdcMax[1]>2 && fit.newNdcMax[1]<=1-2.f/512,"tall-hair control requires the actual crown bounds rather than a fixed padding guess"); containment(tall,2,512,512,fit);
    const auto asymmetric=box(-2,.25f,-.2f,1,2,5);
    check(fitImpostorSourceFrustum(asymmetric,3,{{.5f,.5f}},16,32,.25f,8,fit),"off-center source volume and nonsquare texel guards admit"); containment(asymmetric,3,16,32,fit);
    check(std::abs(fit.newNdcMax[0]-(1-2.f/16))<1e-6f && std::abs(fit.newNdcMax[1]-(1-2.f/32))<1e-6f,
        "one pixel at each edge uses 1-2/extent independently on both axes");
    check(fitImpostorSourceFrustum(front,3,{{4,5}},512,512,.25f,8,fit) && fit.halfDimensions==std::array<float,2>{{4,5}},
        "already conservative inherited dimensions are never shrunk"); containment(front,3,512,512,fit);
    const ImpostorSourceFrustumFit sentinel{{{11,12}},{{13,14}},{{15,16}}};
    for(unsigned mode=0;mode<19;++mode) {
        auto bad=front; float distance=3,nearZ=.25f,farZ=8; unsigned width=512,height=512; std::array<float,2> inherited{{.5f,1}};
        switch(mode) {
        case 0: distance=0; break;
        case 1: distance=std::numeric_limits<float>::quiet_NaN(); break;
        case 2: nearZ=0; break;
        case 3: farZ=nearZ; break;
        case 4: farZ=std::numeric_limits<float>::infinity(); break;
        case 5: width=0; break;
        case 6: width=2; break;
        case 7: height=16385; break;
        case 8: inherited[0]=0; break;
        case 9: inherited[1]=std::numeric_limits<float>::infinity(); break;
        case 10: bad[0][0]=std::numeric_limits<float>::quiet_NaN(); break;
        case 11: bad[7][1]=std::numeric_limits<float>::infinity(); break;
        case 12: bad[3][2]=0; break;
        case 13: bad[2][2]=1; break;
        case 14: bad[1][2]=-nearZ; break;
        case 15: bad[4][2]=-farZ; break;
        case 16: distance=nearZ; break;
        case 17: distance=farZ; break;
        default: inherited[0]=std::numeric_limits<float>::denorm_min(); bad[0][0]=std::numeric_limits<float>::max(); break;
        }
        fit=sentinel;
        check(!fitImpostorSourceFrustum(bad,distance,inherited,width,height,nearZ,farZ,fit)&&equal(fit,sentinel),
            "nonfinite, clipped, invalid or unrepresentable source bounds reject atomically without publishing a partial fit");
    }
    const ImpostorSourceBounds body{{{-.5f,-1,-4}},{{.5f,1.35f,-2}}};
    ImpostorSourceBounds merged;
    check(mergeImpostorSourceBounds(body,nullptr,0,merged)&&merged.minimum==body.minimum&&merged.maximum==body.maximum,
        "attachment-free source union preserves the existing body and posed-hair bounds exactly");
    const std::array<ImpostorSourceBounds,2> contained{{
        {{{-.3f,-.6f,-3.8f}},{{.3f,.6f,-2.2f}}},
        {{{-.4f,-.8f,-3.9f}},{{.4f,.8f,-2.1f}}}}};
    ImpostorSourceFrustumFit original;
    check(fitImpostorSourceFrustum(corners(body),3,{{.5f,1}},512,512,.25f,8,original)&&
        mergeImpostorSourceBounds(body,contained.data(),1,merged)&&
        fitImpostorSourceFrustum(corners(merged),3,{{.5f,1}},512,512,.25f,8,fit)&&equal(fit,original),
        "a contained single root changes neither the old angular fit nor its numeric guard");
    check(mergeImpostorSourceBounds(body,contained.data(),contained.size(),merged)&&
        fitImpostorSourceFrustum(corners(merged),3,{{.5f,1}},512,512,.25f,8,fit)&&equal(fit,original),
        "already included two-root extents preserve the original source camera math exactly");
    const std::array<ImpostorSourceBounds,2> opposite{{
        {{{-4,-2,-3.8f}},{{-.3f,.3f,-2.4f}}},
        {{{.2f,-.2f,-3.6f}},{{6,2.5f,-2.2f}}}}};
    check(mergeImpostorSourceBounds(body,opposite.data(),opposite.size(),merged)&&
        merged.minimum==std::array<float,3>{{-4,-2,-4}}&&merged.maximum==std::array<float,3>{{6,2.5f,-2}},
        "both independently authored root bounds extend opposite sides of stale avatar extents without trimming");
    check(fitImpostorSourceFrustum(corners(merged),3,{{.5f,1}},512,512,.25f,8,fit)&&
        fit.halfDimensions[0]>original.halfDimensions[0]&&fit.halfDimensions[1]>original.halfDimensions[1],
        "the actual production union decisively expands the source frustum for both omitted roots");
    containment(corners(body),3,512,512,fit);
    for(const auto& root:opposite) containment(corners(root),3,512,512,fit);
    const std::array<ImpostorSourceBounds,2> oversized{{
        {{{-500,-1.5f,-3.8f}},{{-300,1.5f,-2.2f}}},
        {{{300,-2,-3.7f}},{{600,2,-2.1f}}}}};
    check(mergeImpostorSourceBounds(body,oversized.data(),oversized.size(),merged)&&
        merged.minimum[0]==-500&&merged.maximum[0]==600&&
        fitImpostorSourceFrustum(corners(merged),3,{{.5f,1}},512,512,.25f,8,fit),
        "oversized roots excluded by stock avatar span policy still enter the explicit bounded source fit");
    for(const auto& root:oversized) containment(corners(root),3,512,512,fit);
    const ImpostorSourceBounds boundsSentinel{{{11,12,13}},{{14,15,16}}};
    for(unsigned which=0;which<2;++which) for(unsigned axis=0;axis<3;++axis) for(unsigned mode=0;mode<3;++mode) {
        auto invalid=opposite;
        if(mode==0) invalid[which].minimum[axis]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==1) invalid[which].maximum[axis]=std::numeric_limits<float>::infinity();
        else invalid[which].minimum[axis]=invalid[which].maximum[axis]+1;
        merged=boundsSentinel;
        check(!mergeImpostorSourceBounds(body,invalid.data(),invalid.size(),merged)&&
            merged.minimum==boundsSentinel.minimum&&merged.maximum==boundsSentinel.maximum,
            "either root with nonfinite or inverted world bounds rejects the whole union atomically");
    }
    for(unsigned mode=0;mode<4;++mode) {
        auto invalid=body; auto count=std::size_t(2); const auto* roots=opposite.data();
        if(mode==0) invalid.minimum[0]=invalid.maximum[0]+1;
        else if(mode==1) invalid.maximum[2]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==2) count=3;
        else roots=nullptr;
        merged=boundsSentinel;
        check(!mergeImpostorSourceBounds(invalid,roots,count,merged)&&
            merged.minimum==boundsSentinel.minimum&&merged.maximum==boundsSentinel.maximum,
            "invalid base count or missing root bounds cannot publish a partial source volume");
    }
    auto crossing=opposite; crossing[1].maximum[2]=.1f;
    check(mergeImpostorSourceBounds(body,crossing.data(),crossing.size(),merged),
        "a finite ordered root crossing the source eye remains visible to the frustum admission proof");
    fit=sentinel;
    check(!fitImpostorSourceFrustum(corners(merged),3,{{.5f,1}},512,512,.25f,8,fit)&&equal(fit,sentinel),
        "source-eye crossing root geometry rejects before allocation instead of falling back to cached bounds");
    std::cout<<"[PASS] Impostor source angular bounds CPU="<<checks<<" devices=0 GLContexts=0 paddingGuess=0"<<std::endl;
}
}
int main() { source_bounds_test::run(); return 0; }
