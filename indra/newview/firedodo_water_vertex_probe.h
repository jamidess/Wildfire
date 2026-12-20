// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>
#include <utility>

namespace firedodo_native
{
// Interleaved transform-feedback layout, in emitted triangle order.
// A private re-link can perturb compilation: never call this original-program
// vertex output or promote its CPU interpolation model as a hardware oracle.
struct WaterVertexObservation
{
    std::array<float,4> clip{},reference{};
    std::array<float,4> littleWave{},view{};
};
static_assert(sizeof(WaterVertexObservation)==16*sizeof(float),"water feedback stride");
inline std::array<float,6> waterVertexWaveCoordinates(const WaterVertexObservation& value)
{
    // Actual production packing: refCoord.w and view.w carry bigWave.xy.
    return {{value.reference[3],value.view[3],value.littleWave[0],value.littleWave[1],
        value.littleWave[2],value.littleWave[3]}};
}
struct WaterVertexTriangleObservation
{
    std::array<WaterVertexObservation,3> vertices{};
    std::size_t primitive=0,emittedCount=0;
    bool complete=false; // exact clone color/ref gate and unique common primitive
};
// TF duplicates indexed vertices in emitted order. Its capacity must therefore
// follow the existing INDEX budget, not a 16-bit unique-vertex assumption.
constexpr std::size_t waterVertexProbeBound=WaterSnapshot::maxIndices; // 48 MiB maximum GL feedback
static_assert(waterVertexProbeBound%3==0,"feedback budget contains complete triangles");
inline bool validWaterVertexTriangleObservation(const WaterVertexTriangleObservation& value)
{
    if(!value.complete || !value.emittedCount || value.emittedCount>waterVertexProbeBound ||
       value.emittedCount%3 || value.primitive>=value.emittedCount/3) return false;
    for(const auto& vertex:value.vertices) {
        for(float c:vertex.clip) if(!std::isfinite(c)) return false;
        for(float c:vertex.reference) if(!std::isfinite(c)) return false;
        for(float c:vertex.littleWave) if(!std::isfinite(c)) return false;
        for(float c:vertex.view) if(!std::isfinite(c)) return false;
    }
    return true;
}
inline bool validWaterVertexObservations(const std::vector<WaterVertexObservation>& vertices)
{
    if(vertices.empty() || vertices.size()>waterVertexProbeBound || vertices.size()%3) return false;
    for(const auto& vertex:vertices) {
        for(float value:vertex.clip) if(!std::isfinite(value)) return false;
        for(float value:vertex.reference) if(!std::isfinite(value)) return false;
        for(float value:vertex.littleWave) if(!std::isfinite(value)) return false;
        for(float value:vertex.view) if(!std::isfinite(value)) return false;
    }
    return true;
}
struct WaterVertexWaveTrace
{
    std::array<std::array<double,6>,3> delta{};
    std::array<bool,3> vertexExact{};
    bool allVertexExact=false;
};
// Compare private pre-raster observations only after independent color gates
// and same emitted count/private native primitive versus GL CPU-model admission.
// The original GL fragment primitive remains unobserved. Exact varying agreement
// does NOT certify matching clip positions, interpolation or derivatives.
inline bool makeWaterVertexWaveTrace(const WaterVertexTriangleObservation& gl,
    const std::array<std::array<float,6>,3>& native,std::size_t nativeCount,
    bool ownershipValid,std::size_t nativePrimitive,bool originalColorAccepted,
    bool freshCoordinateColorAccepted,WaterVertexWaveTrace& result)
{
    result={};
    if(!validWaterVertexTriangleObservation(gl) || nativeCount!=gl.emittedCount || !ownershipValid ||
       nativePrimitive!=gl.primitive || !originalColorAccepted || !freshCoordinateColorAccepted) return false;
    WaterVertexWaveTrace candidate; candidate.allVertexExact=true;
    for(unsigned vertex=0;vertex<3;++vertex) {
        const auto glWave=waterVertexWaveCoordinates(gl.vertices[vertex]);
        candidate.vertexExact[vertex]=true;
        for(unsigned c=0;c<6;++c) {
            if(!std::isfinite(native[vertex][c])) return false;
            candidate.delta[vertex][c]=double(native[vertex][c])-glWave[c];
            candidate.vertexExact[vertex]=candidate.vertexExact[vertex] && native[vertex][c]==glWave[c];
        }
        candidate.allVertexExact=candidate.allVertexExact && candidate.vertexExact[vertex];
    }
    result=candidate; return true;
}
struct WaterVertexInterpolation
{
    std::array<double,3> reference{};
    std::array<double,6> wave{};
    std::array<double,2> uv{};
    std::size_t primitive=0;
    unsigned matches=0;
    double reciprocalW=0; // CPU hypothesis sum(lambda_i / clipW_i), not hardware
    bool complete=false;
};
enum class WaterVertexClipSpace { OpenGL, Direct3D };
// CPU hypothesis only. Clip in homogeneous GL space, then optionally round
// viewport x/y to a fixed-point grid. Reject shared edges and overlapping
// interiors instead of choosing a primitive by matching the observed answer.
inline WaterVertexInterpolation waterVertexInterpolationModel(
    const std::vector<WaterVertexObservation>& vertices,unsigned width,unsigned height,
    unsigned x,unsigned y,int fractionalBits,WaterVertexClipSpace clipSpace=WaterVertexClipSpace::OpenGL)
{
    WaterVertexInterpolation output;
    if(!validWaterVertexObservations(vertices) || !width || !height || width>4096 || height>4096 ||
       x>=width || y>=height || fractionalBits < -1 || fractionalBits>16 ||
       (clipSpace!=WaterVertexClipSpace::OpenGL && clipSpace!=WaterVertexClipSpace::Direct3D)) return output;
    struct Vertex { std::array<double,4> clip{},reference{}; std::array<double,6> wave{}; };
    const auto distance=[clipSpace](const Vertex& v,unsigned plane) {
        if(plane==4 && clipSpace==WaterVertexClipSpace::Direct3D) return v.clip[2];
        return v.clip[3]+(plane&1 ? -v.clip[plane/2] : v.clip[plane/2]); };
    bool boundary=false;
    for(std::size_t start=0;start<vertices.size();start+=3) {
        std::vector<Vertex> polygon;
        for(unsigned i=0;i<3;++i) {
            Vertex v; for(unsigned c=0;c<4;++c) {
                v.clip[c]=vertices[start+i].clip[c]; v.reference[c]=vertices[start+i].reference[c]; }
            const auto wave=waterVertexWaveCoordinates(vertices[start+i]);
            for(unsigned c=0;c<6;++c) v.wave[c]=wave[c];
            polygon.push_back(v);
        }
        for(unsigned plane=0;plane<6 && !polygon.empty();++plane) {
            std::vector<Vertex> clipped;
            for(std::size_t i=0;i<polygon.size();++i) {
                const auto& a=polygon[i]; const auto& b=polygon[(i+1)%polygon.size()];
                const double da=distance(a,plane),db=distance(b,plane);
                if(da>=0) clipped.push_back(a);
                if((da<0)!=(db<0)) {
                    const double t=da/(da-db); Vertex v;
                    for(unsigned c=0;c<4;++c) {
                        v.clip[c]=a.clip[c]+(b.clip[c]-a.clip[c])*t;
                        v.reference[c]=a.reference[c]+(b.reference[c]-a.reference[c])*t; }
                    for(unsigned c=0;c<6;++c) v.wave[c]=a.wave[c]+(b.wave[c]-a.wave[c])*t;
                    clipped.push_back(v);
                }
            }
            polygon=std::move(clipped);
        }
        for(std::size_t fan=1;fan+1<polygon.size();++fan) {
            const Vertex triangle[3]={polygon[0],polygon[fan],polygon[fan+1]};
            double sx[3]{},sy[3]{}; bool valid=true;
            for(unsigned i=0;i<3;++i) {
                const double w=triangle[i].clip[3]; if(w<=0) { valid=false; break; }
                sx[i]=(triangle[i].clip[0]/w*.5+.5)*width;
                sy[i]=(triangle[i].clip[1]/w*.5+.5)*height;
                if(fractionalBits>=0) {
                    const double grid=std::ldexp(1.,fractionalBits);
                    sx[i]=std::round(sx[i]*grid)/grid; sy[i]=std::round(sy[i]*grid)/grid; }
            }
            if(!valid) continue;
            const double area=(sy[1]-sy[2])*(sx[0]-sx[2])+(sx[2]-sx[1])*(sy[0]-sy[2]);
            if(std::abs(area)<1e-12) continue;
            std::array<double,3> weight{};
            weight[0]=((sy[1]-sy[2])*(x+.5-sx[2])+(sx[2]-sx[1])*(y+.5-sy[2]))/area;
            weight[1]=((sy[2]-sy[0])*(x+.5-sx[2])+(sx[0]-sx[2])*(y+.5-sy[2]))/area;
            weight[2]=1-weight[0]-weight[1];
            if(weight[0]<-1e-9 || weight[1]<-1e-9 || weight[2]<-1e-9) continue;
            if(weight[0]<=1e-9 || weight[1]<=1e-9 || weight[2]<=1e-9) { boundary=true; continue; }
            ++output.matches; output.primitive=start/3;
            double denominator=0; output.reference={}; output.wave={};
            for(unsigned i=0;i<3;++i) {
                const double q=weight[i]/triangle[i].clip[3]; denominator+=q;
                for(unsigned c=0;c<3;++c) output.reference[c]+=q*triangle[i].reference[c];
                for(unsigned c=0;c<6;++c) output.wave[c]+=q*triangle[i].wave[c]; }
            output.reciprocalW=denominator;
            for(double& value:output.reference) value/=denominator;
            for(double& value:output.wave) value/=denominator;
        }
    }
    if(boundary || output.matches!=1 || output.reference[2]==0 ||
       !std::isfinite(output.reciprocalW) || output.reciprocalW<=0) return output;
    for(double value:output.reference) if(!std::isfinite(value)) return output;
    for(double value:output.wave) if(!std::isfinite(value)) return output;
    for(unsigned axis=0;axis<2;++axis) output.uv[axis]=output.reference[axis]/output.reference[2]*.5+.5;
    output.complete=true; return output;
}
struct WaterWaveSetupTrace
{
    // GL setup/GL UV, GL setup/native UV, native setup/native UV,
    // native setup/GL UV. These are CPU hypotheses, never raster observations.
    std::array<WaterVertexInterpolation,4> models{};
    std::array<double,6> uvContribution{},setupContribution{},alternateUvContribution{},
        alternateSetupContribution{},glModelResidual{},nativeModelResidual{},
        observedDelta{},closureResidual{};
    bool complete=false;
};
// Caller retains the color/count/primitive admissions. Native clip z stays in
// D3D space; do not invert a rounded depth remap to invent a GL observation.
// Two fixed setup hypotheses (-1 and 8 bits) are reported, never fitted to the
// observed answer. Hybrid ordering is explicit because setup and UV interact.
inline bool makeWaterWaveSetupTrace(const std::array<WaterVertexObservation,3>& gl,
    const std::array<WaterVertexObservation,3>& native,
    const std::array<float,6>& glFragment,const std::array<float,6>& nativeFragment,
    unsigned width,unsigned height,unsigned x,unsigned y,int bits,WaterWaveSetupTrace& result)
{
    result={};
    if(bits!=-1 && bits!=8) return false;
    for(float c:glFragment) if(!std::isfinite(c)) return false;
    for(float c:nativeFragment) if(!std::isfinite(c)) return false;
    WaterWaveSetupTrace candidate;
    for(unsigned index=0;index<4;++index) {
        const bool nativeSetup=index>=2,nativeUV=index==1 || index==2;
        const auto& setup=nativeSetup?native:gl; const auto& uv=nativeUV?native:gl;
        std::vector<WaterVertexObservation> vertices(setup.begin(),setup.end());
        for(unsigned v=0;v<3;++v) {
            vertices[v].reference[3]=uv[v].reference[3]; vertices[v].view[3]=uv[v].view[3];
            vertices[v].littleWave=uv[v].littleWave;
        }
        candidate.models[index]=waterVertexInterpolationModel(vertices,width,height,x,y,bits,
            nativeSetup?WaterVertexClipSpace::Direct3D:WaterVertexClipSpace::OpenGL);
        if(!candidate.models[index].complete) return false;
    }
    for(unsigned c=0;c<6;++c) {
        const auto a=candidate.models[0].wave[c],b=candidate.models[1].wave[c],
            d=candidate.models[2].wave[c],e=candidate.models[3].wave[c];
        candidate.uvContribution[c]=b-a; candidate.setupContribution[c]=d-b;
        candidate.alternateSetupContribution[c]=e-a; candidate.alternateUvContribution[c]=d-e;
        candidate.glModelResidual[c]=double(glFragment[c])-a;
        candidate.nativeModelResidual[c]=double(nativeFragment[c])-d;
        candidate.observedDelta[c]=double(nativeFragment[c])-glFragment[c];
        candidate.closureResidual[c]=candidate.observedDelta[c]-(candidate.uvContribution[c]+
            candidate.setupContribution[c]+candidate.nativeModelResidual[c]-candidate.glModelResidual[c]);
    }
    candidate.complete=true; result=candidate; return true;
}
}
