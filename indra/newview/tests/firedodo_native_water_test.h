// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_water.h"
#include "../firedodo_native_water_lighting.h"
#include "../firedodo_native_water_probe.h"
#include "../firedodo_native_water_compare.h"
#include "../firedodo_native_water_terms.h"
#include "../firedodo_water_term_replay.h"
#include "../firedodo_gl_water_scene_sampling.h"
#include "../firedodo_gl_water_normal_binding.h"
#include "../firedodo_water_arithmetic_probe.h"
#include "../firedodo_water_reference_stage_probe.h"
#include "../firedodo_water_raster_probe.h"
#include "../firedodo_water_vertex_probe.h"
#include "../firedodo_water_uv_trace.h"
#include "../firedodo_water_wave_path.h"
#include "../firedodo_water_draw_constants.h"
#include "../firedodo_water_normal_control.h"
#include "../firedodo_water_guard_control.h"

#include <limits>
#include <cstring>

struct WaterSamplingApiFixture
{
    int active=0x84c7,program=91,units=8,error=0;
    std::array<int,3> unit{{3,1,5}},texture{{101,102,103}},sampler{};
    std::array<int,3> filter{{0x2601,0x2600,0x2601}};
    int wrapS=0x8370,wrapT=0x812f,base=0,compare=0;
    float anisotropy=1;
    int role() const { for(int index=0;index<3;++index) if(active==0x84c0+unit[index]) return index; return -1; }
    void glActiveTexture(std::uint32_t value) { active=int(value); }
    void glGetIntegerv(std::uint32_t name,int* value) {
        const auto index=role();
        if(name==0x84e0) *value=active;
        else if(name==0x8b8d) *value=program;
        else if(name==0x8b4d) *value=units;
        else if(name==0x8069) *value=index<0?0:texture[index];
        else if(name==0x8919) *value=index<0?0:sampler[index];
        else error=1;
    }
    int glGetUniformLocation(std::uint32_t,const char* name) {
        return (!std::strcmp(name,"screenTex") || !std::strcmp(name,"bumpMap"))?0:
            (!std::strcmp(name,"depthMap") || !std::strcmp(name,"bumpMap2"))?1:
            !std::strcmp(name,"exclusionTex")?2:-1;
    }
    void glGetUniformiv(std::uint32_t,int location,int* value) { *value=unit[location]; }
    void glGetTexParameteriv(std::uint32_t,std::uint32_t name,int* value) {
        if(name==0x2800 || name==0x2801) *value=filter[role()];
        else if(name==0x2802) *value=wrapS;
        else if(name==0x2803) *value=wrapT;
        else if(name==0x813c) *value=base;
        else if(name==0x884c) *value=compare;
        else error=1;
    }
    void glGetTexParameterfv(std::uint32_t,std::uint32_t,float* value) { *value=anisotropy; }
    unsigned glGetError() { return unsigned(error); }
};

inline void testNativeWater()
{
    using namespace firedodo_native;
    {
        const std::string source="out vec4 refCoord,view,littleWave; void main(){gl_Position=vec4(1); refCoord=view=littleWave=vec4(2);}";
        std::string clone;
        require(waterInterpolationVertex(source,clone) && clone.find("noperspective out")!=std::string::npos &&
            clone.find("/ gl_Position.w")!=std::string::npos && source.find("firedodoWaveLinear")==std::string::npos,
            "linear companion adds private varyings without changing source");
        require(!waterInterpolationVertex(clone,clone) && clone.empty(),"duplicate/aliased source rejects transactionally");
        WaterGLInterpolationObservation gl; gl.complete=true; gl.color={.1f,.2f,.3f,1};
        gl.reference={1,2,3,1}; gl.position={2.5f,4.5f,.5f,.25f};
        gl.wave={{{4,8,12,16},{20,24,0,0}}}; gl.linear={{{1,2,3,4},{5,6,.25f,0}}};
        WaterRawRasterObservation raw; raw.complete=true; raw.color=gl.color; raw.reference=gl.reference; raw.position=gl.position;
        WaterInterpolationPacket packet={{{4,8,12,16},{20,24,1,1},{1,2,3,4},{5,6,.25f,.25f},{1,2,3,4}}};
        std::vector<WaterDraw> draws(1); draws[0].firstIndex=0; draws[0].indexCount=3;
        WaterFragmentOwnership expected={0,0,0,true}; const auto uv=waterInterpolationUV(gl.wave);
        const std::array<float,3> reference={1,2,3}; WaterInterpolationTrace trace;
        const auto check=[&](const WaterGLInterpolationObservation& g,const WaterInterpolationPacket& n,
            const WaterFragmentOwnership& owner) {
            const std::array<float,3> baseline={raw.color[0],raw.color[1],raw.color[2]};
            return makeWaterInterpolationTrace(g,raw,raw.color,uv,n,raw.color,baseline,reference,uv,draws,3,owner,2,4,trace);
        };
        require(check(gl,packet,expected) && trace.complete && trace.numeratorDelta==std::array<double,6>{} &&
            trace.glQuotientResidual==std::array<double,6>{} && trace.nativeProductResidual==std::array<double,6>{},
            "exact independently exported numerator/denominator fixture passes all admission gates");
        for(unsigned row=0;row<5;++row) for(unsigned c=0;c<4;++c) {
            auto bad=packet; bad[row][c]=std::numeric_limits<float>::quiet_NaN();
            require(!check(gl,bad,expected) && !trace.complete,"all native exports reject nonfinite without stale trace");
        }
        auto badGL=gl; badGL.wave[0][0]+=.0001f;
        require(!check(badGL,packet,expected),"fresh GL UV drift is not accepted despite exact color");
        badGL=gl; badGL.color[3]=0; require(!check(badGL,packet,expected),"GL alpha mismatch remains an exact gate");
        badGL=gl; badGL.reference[0]+=.0001f; require(!check(badGL,packet,expected),"fresh reference drift rejects");
        auto bad=packet; bad[0][0]+=.0001f; require(!check(gl,bad,expected),"native fresh UV drift rejects");
        bad=packet; bad[1][2]=2; require(!check(gl,bad,expected),"different private primitive rejects");
        bad=packet; bad[3][2]=0; require(!check(gl,bad,expected),"zero linear denominator rejects");
        bad=packet; bad[3][3]=-1; require(!check(gl,bad,expected),"invalid GPU reciprocal rejects");
        bad=packet; bad[4][0]=0; require(!check(gl,bad,expected),"native reference drift rejects");
        auto wrong=expected; wrong.complete=false; require(!check(gl,packet,wrong),"missing previous ownership is not agreement");
        std::cout<<"  [PASS] Independent water interpolation exports: exact gates, six signed components, denominators, ownership and transactional failures"<<std::endl;
    }
    {
        std::vector<WaterGuardPointCandidate> points={{1,2,.4f,true},{1,2,.3f,true},
            {2,2,.2f,true},{3,2,.2f,true},{4,2,.1f,true},{5,2,.05f,true},
            {9,9,100,false},{8,8,std::numeric_limits<float>::infinity(),true},
            {7,7,-1,true},{6,6,std::numeric_limits<float>::quiet_NaN(),true}};
        require(selectWaterGuardPoints(points)==std::vector<std::size_t>({0,2,3,4}),
            "guard selection ranks four unique eligible pixels, excludes invalid scores and preserves ties");
        require(selectWaterGuardPoints(points,99)==selectWaterGuardPoints(points) &&
            selectWaterGuardPoints(points,1)==std::vector<std::size_t>({0}) &&
            selectWaterGuardPoints(points,0).empty() && selectWaterGuardPoints({}).empty(),
            "guard selection enforces its four-pixel bound, single water control and empty cases");
        points[1].score=.5f;
        require(selectWaterGuardPoints(points)[0]==1,
            "duplicate coordinates use only their highest-priority eligible observation");
        WaterColorErrorPixel location; location.valid=true; location.x=1; location.y=1;
        location.interior=true; location.before={0,0,0}; location.production={.2f,.3f,.4f};
        location.native={99,99,99}; location.maximumError=99;
        std::vector<float> baseline(16,0); baseline[12]=.1f; baseline[13]=.2f; baseline[14]=.3f; baseline[15]=1;
        WaterColorErrorPixel rebound;
        require(rebaseWaterProbePoint(location,baseline,2,2,rebound) && rebound.native==std::array<float,3>{.1f,.2f,.3f} &&
            rebound.production==location.production && rebound.before==location.before && rebound.interior &&
            !rebound.nativeMissing && std::abs(rebound.maximumError-.1f)<1e-7f,
            "candidate maximum uses original native baseline RGB for term admission, not candidate RGB/error");
        baseline[15]=0;
        require(rebaseWaterProbePoint(location,baseline,2,2,rebound) && rebound.nativeMissing,
            "candidate location cannot invent baseline coverage");
        baseline[13]=std::numeric_limits<float>::quiet_NaN();
        require(!rebaseWaterProbePoint(location,baseline,2,2,rebound) && !rebound.valid,
            "candidate rebasing rejects nonfinite original color transactionally");
        baseline[13]=.2f; location.x=2;
        require(!rebaseWaterProbePoint(location,baseline,2,2,rebound) && !rebound.valid &&
            !rebaseWaterProbePoint(location,baseline,4097,2,rebound),"candidate location rejects image bounds and unsupported extent");
        location.x=1;
        require(!rebaseWaterProbePoint(location,std::vector<float>(15,0),2,2,rebound),"candidate rebasing requires complete original image");
        std::cout<<"[PASS] Water diagnostic point selection: bounded unique guard ranking and candidate-location original-baseline rebasing"<<std::endl;
    }
    {
        std::vector<WaterVertexObservation> vertices(3);
        vertices[0]={{-1,-1,0,1},{0,0,2,0}};
        vertices[1]={{1,-1,0,1},{2,0,2,0}};
        vertices[2]={{-1,1,0,1},{0,2,2,0}};
        WaterVertexTriangleObservation triangle; triangle.vertices={vertices[0],vertices[1],vertices[2]};
        triangle.emittedCount=69120; triangle.primitive=23039;
        require(!validWaterVertexTriangleObservation(triangle),"ungated clone triangle is never paired");
        triangle.complete=true;
        require(validWaterVertexTriangleObservation(triangle),"gated last complete primitive admits indexed pair");
        for(unsigned v=0;v<3;++v) {
            triangle.vertices[v].reference[3]=float(v)+.125f;
            triangle.vertices[v].view[3]=float(v)+.25f;
            triangle.vertices[v].littleWave={{float(v)+.5f,float(v)+.75f,float(v)+1,float(v)+1.25f}};
        }
        std::array<std::array<float,6>,3> nativeWave{};
        for(unsigned v=0;v<3;++v) nativeWave[v]=waterVertexWaveCoordinates(triangle.vertices[v]);
        require(nativeWave[0]==std::array<float,6>{{.125f,.25f,.5f,.75f,1,1.25f}},
            "production packed refCoord/view/littleWave decode remains in three-wave order");
        WaterVertexWaveTrace waveTrace;
        require(makeWaterVertexWaveTrace(triangle,nativeWave,69120,true,23039,true,true,waveTrace) &&
            waveTrace.allVertexExact,"independently gated same-primitive exact pre-raster wave observation");
        nativeWave[2][3]=std::nextafter(nativeWave[2][3],4.f);
        require(makeWaterVertexWaveTrace(triangle,nativeWave,69120,true,23039,true,true,waveTrace) &&
            !waveTrace.allVertexExact && waveTrace.vertexExact[0] && waveTrace.vertexExact[1] &&
            !waveTrace.vertexExact[2] && waveTrace.delta[2][3]>0,
            "one-ULP vertex-wave negative control reports signed difference without interpolation attribution");
        for(unsigned gate=0;gate<5;++gate) require(!makeWaterVertexWaveTrace(triangle,nativeWave,
            gate==0?69117:69120,gate!=1,gate==2?23038:23039,gate!=3,gate!=4,waveTrace) &&
            waveTrace.delta==std::array<std::array<double,6>,3>{},
            "count, ownership, primitive and both color gates reject wave traces transactionally");
        nativeWave[1][0]=std::numeric_limits<float>::quiet_NaN();
        require(!makeWaterVertexWaveTrace(triangle,nativeWave,69120,true,23039,true,true,waveTrace) &&
            !waveTrace.allVertexExact,"nonfinite native vertex wave trace clears publication");
        auto invalidWave=triangle; invalidWave.vertices[0].littleWave[3]=std::numeric_limits<float>::infinity();
        require(!validWaterVertexTriangleObservation(invalidWave),"nonfinite GL little-wave feedback fails closed");
        invalidWave=triangle; invalidWave.vertices[0].view[3]=std::numeric_limits<float>::infinity();
        require(!validWaterVertexTriangleObservation(invalidWave),"nonfinite GL big-wave-y packing fails closed");
        std::cout<<"[PASS] Water vertex wave pairs: six-coordinate production packing, exact/ULP controls, count/primitive/color gates and finite transactional rejection"<<std::endl;
        triangle.primitive=23040;
        require(!validWaterVertexTriangleObservation(triangle),"primitive beyond full emitted count rejected");
        triangle.primitive=0; triangle.emittedCount=69119;
        require(!validWaterVertexTriangleObservation(triangle),"partial primitive count cannot pair");
        triangle.emittedCount=waterVertexProbeBound+3;
        require(!validWaterVertexTriangleObservation(triangle),"pairing count obeys geometry budget");
        triangle.emittedCount=3; triangle.vertices[0].reference[0]=std::numeric_limits<float>::infinity();
        require(!validWaterVertexTriangleObservation(triangle),"nonfinite GL vertex pairing fails closed");
        std::vector<WaterVertexObservation> capacity(69120,vertices[0]);
        require(validWaterVertexObservations(capacity),"live eight-draw 69120-index feedback exceeds old 16-bit bound but fits snapshot budget");
        capacity.resize(waterVertexProbeBound,vertices[0]);
        require(validWaterVertexObservations(capacity),"feedback admits exact existing native index budget");
        capacity.resize(waterVertexProbeBound+3,vertices[0]);
        require(!validWaterVertexObservations(capacity),"feedback still rejects data beyond native geometry budget");
        auto model=waterVertexInterpolationModel(vertices,16,16,3,4,-1);
        require(model.complete && model.matches==1 && model.reference[0]==.4375 && model.reference[1]==.5625 &&
            model.uv[0]==.609375 && model.uv[1]==.640625,"vertex model independent affine interpolation oracle");
        require(waterVertexInterpolationModel(vertices,16,16,3,4,8).reference==model.reference,
            "exact grid vertices unaffected by diagnostic snapping");
        require(!waterVertexInterpolationModel(vertices,16,16,7,8,8).complete,
            "vertex model fails closed on shared primitive boundary");
        auto overlapping=vertices; overlapping.insert(overlapping.end(),vertices.begin(),vertices.end());
        model=waterVertexInterpolationModel(overlapping,16,16,3,4,8);
        require(!model.complete && model.matches==2,"vertex model does not choose overlapping triangle by observed answer");
        vertices[1].clip[3]=2; vertices[1].clip[0]=2; vertices[1].clip[1]=-2;
        model=waterVertexInterpolationModel(vertices,16,16,3,4,8);
        const double lambda=3.5/16,denominator=1-lambda*.5;
        require(model.complete && std::abs(model.reference[0]-lambda/denominator)<1e-12 &&
            model.reciprocalW==denominator,
            "vertex model independent varying-w perspective oracle");
        vertices[0].clip[0]=-2;
        require(waterVertexInterpolationModel(vertices,16,16,3,4,8).complete,
            "homogeneous clipping retains covered non-boundary sample");
        auto invalid=vertices; invalid[0].reference[2]=std::numeric_limits<float>::quiet_NaN();
        require(!validWaterVertexObservations(invalid) && !waterVertexInterpolationModel(invalid,16,16,3,4,8).complete,
            "nonfinite feedback is rejected before clipping/interpolation");
        invalid.pop_back(); require(!validWaterVertexObservations(invalid),"incomplete emitted primitive rejected");
        require(!waterVertexInterpolationModel(vertices,16,16,16,0,8).complete &&
            !waterVertexInterpolationModel(vertices,16,16,3,4,17).complete,"raster model rejects bounds and unsupported precision");
        std::cout<<"[PASS] Water vertex feedback: native index-capacity bound, finite packet, clipping and independent perspective raster models"<<std::endl;
    }
    {
        std::array<WaterVertexObservation,3> gl{};
        gl[0]={{-1,-1,0,1},{0,0,2,1},{3,5,7,9},{0,0,0,2}};
        gl[1]={{2,-2,0,2},{2,0,2,5},{7,9,11,13},{0,0,0,6}};
        gl[2]={{-1,1,0,1},{0,2,2,9},{11,13,15,17},{0,0,0,10}};
        auto native=gl;
        for(auto& v:native) v.clip[2]=(v.clip[2]+v.clip[3])*.5f;
        const double lx=3.5/16,ly=4.5/16,den=1-lx*.5;
        const std::array<double,3> weights{{(1-lx-ly)/den,lx*.5/den,ly/den}};
        std::array<float,6> observed{};
        for(unsigned c=0;c<6;++c) {
            double value=0; for(unsigned v=0;v<3;++v) value+=weights[v]*waterVertexWaveCoordinates(gl[v])[c];
            observed[c]=float(value);
        }
        WaterWaveSetupTrace trace;
        require(makeWaterWaveSetupTrace(gl,native,observed,observed,16,16,3,4,8,trace) && trace.complete,
            "wave setup hypotheses support GL and direct D3D depth clipping without inverted remap");
        for(unsigned c=0;c<6;++c) {
            double expected=0; for(unsigned v=0;v<3;++v) expected+=weights[v]*waterVertexWaveCoordinates(gl[v])[c];
            require(std::abs(trace.models[0].wave[c]-expected)<1e-12 &&
                trace.models[2].wave[c]==trace.models[0].wave[c] && trace.uvContribution[c]==0 &&
                trace.setupContribution[c]==0 && trace.observedDelta[c]==0 && trace.closureResidual[c]==0,
                "all six UVs follow independently authored varying-w perspective weights");
        }
        native[1].littleWave[0]+=2;
        auto nativeObserved=observed; nativeObserved[2]+=.25f;
        require(makeWaterWaveSetupTrace(gl,native,observed,nativeObserved,16,16,3,4,-1,trace) &&
            std::abs(trace.uvContribution[2]-2*weights[1])<1e-12 && trace.setupContribution[2]==0 &&
            std::abs(trace.nativeModelResidual[2]-trace.glModelResidual[2]-(.25-2*weights[1]))<1e-12 &&
            std::abs(trace.closureResidual[2])<1e-12,
            "UV-only hybrid substitution and withheld observed residual close without fitting weights");
        native[2].clip[0]+=.125f;
        require(makeWaterWaveSetupTrace(gl,native,observed,nativeObserved,16,16,3,4,8,trace) &&
            trace.setupContribution[2]!=0 && trace.alternateSetupContribution[2]!=0 &&
            trace.uvContribution[2]!=trace.alternateUvContribution[2] &&
            std::abs(trace.uvContribution[2]+trace.setupContribution[2]-
                trace.alternateUvContribution[2]-trace.alternateSetupContribution[2])<1e-12 &&
            std::abs(trace.closureResidual[2])<1e-12,
            "UV/setup interaction exposes both hybrid orderings and signed residual closure");
        auto clipped=gl; clipped[0].clip[0]=-2;
        auto nativeClipped=clipped; for(auto& v:nativeClipped) v.clip[2]=(v.clip[2]+v.clip[3])*.5f;
        require(makeWaterWaveSetupTrace(clipped,nativeClipped,observed,observed,16,16,3,4,8,trace) &&
            trace.models[0].wave==trace.models[2].wave,
            "homogeneous clipping carries all wave components identically across depth conventions");
        // With one vertex behind the near plane, both depth conventions clip
        // the same edge: the affine screen-space x varying still yields x/16.
        auto near=gl;
        for(unsigned v=0;v<3;++v) {
            near[v].clip[3]=1; near[v].clip[0]=v==1?1.f:-1.f;
            near[v].clip[1]=v==2?1.f:-1.f; near[v].clip[2]=v==0?-2.f:0.f;
            near[v].reference[3]=v==1?1.f:0.f;
        }
        auto nativeNear=near; for(auto& v:nativeNear) v.clip[2]=(v.clip[2]+v.clip[3])*.5f;
        require(makeWaterWaveSetupTrace(near,nativeNear,observed,observed,16,16,5,4,-1,trace) &&
            std::abs(trace.models[0].wave[0]-5.5/16)<1e-12 &&
            trace.models[0].wave==trace.models[2].wave,
            "clipped near-plane UVs use carried attributes, not new authored vertices");
        auto invalid=gl; invalid[0].littleWave[1]=std::numeric_limits<float>::infinity();
        require(!makeWaterWaveSetupTrace(invalid,native,observed,observed,16,16,3,4,8,trace) &&
            !trace.complete && trace.models[0].wave==std::array<double,6>{},
            "nonfinite setup clears model publication transactionally");
        auto badFragment=observed; badFragment[0]=std::numeric_limits<float>::quiet_NaN();
        require(!makeWaterWaveSetupTrace(gl,native,badFragment,observed,16,16,3,4,8,trace) &&
            !makeWaterWaveSetupTrace(gl,native,observed,badFragment,16,16,3,4,8,trace) &&
            !makeWaterWaveSetupTrace(gl,native,observed,observed,16,16,3,4,7,trace) &&
            !makeWaterWaveSetupTrace(gl,native,observed,observed,16,16,16,4,8,trace) &&
            !makeWaterWaveSetupTrace(gl,native,observed,observed,16,16,7,8,8,trace),
            "nonfinite observations, fitted precision, out-of-bounds and shared-edge hypotheses fail closed");
        std::cout<<"[PASS] Water wave setup: six-UV clipping/perspective oracles, native depth convention, two hybrid orders, withheld residuals and transactional rejection"<<std::endl;
    }
    {
        WaterReferenceStagePacket packet{};
        for(unsigned plane=0;plane<3;++plane) packet[plane]={-.25f,.5f,.2f,1};
        packet[3]={-.125f,1.75f,-.125f,1.75f}; packet[4]=packet[3];
        require(validWaterReferenceStagePacket(packet),"signed and out-of-range finite reference stages are diagnostic data");
        auto invalid=packet; invalid[1][3]=0;
        require(!validWaterReferenceStagePacket(invalid),"reference stage rejects absent coverage");
        invalid=packet; invalid[2][2]=0;
        require(!validWaterReferenceStagePacket(invalid),"reference stage rejects zero division denominator");
        for(float bad:{0.f,-1.f}) {
            invalid=packet; invalid[2][3]=bad;
            require(!validWaterReferenceStagePacket(invalid),"zero/uncovered or negative raster W rejected");
        }
        WaterReconstructionObservation glRaster;
        glRaster.complete=glRaster.coordinatesComplete=glRaster.rasterPositionComplete=true;
        glRaster.packet[2]={-1,2,-1,2}; glRaster.packet[4][3]=1;
        glRaster.coordinates[0]={1,2,3,4}; glRaster.coordinates[2][3]=2;
        glRaster.coordinates[4]={.5f,.5f,1,0}; glRaster.rasterPosition={9.5f,7.5f,.5f,.25f};
        WaterRasterDenominator raster;
        auto nativeRaster=packet; nativeRaster[2][3]=4;
        require(waterRasterDenominator(glRaster,nativeRaster,9,7,raster) && raster.complete &&
            raster.glReciprocalW==.25 && raster.nativePositionW==4 && raster.nativeReciprocalW==.25 && raster.delta==0,
            "GL reciprocal W versus raw native harmonic W normalized explicitly in double");
        for(unsigned lane=0;lane<4;++lane) {
            auto bad=glRaster; bad.rasterPosition[lane]=std::numeric_limits<float>::quiet_NaN();
            require(!waterRasterDenominator(bad,nativeRaster,9,7,raster) && !raster.complete && raster.delta==0,
                "nonfinite raster data clears publication transactionally");
        }
        require(!waterRasterDenominator(glRaster,nativeRaster,8,7,raster) && !raster.complete,
            "raster center must match requested sparse pixel");
        auto absent=glRaster; absent.rasterPositionComplete=false;
        require(!waterRasterDenominator(absent,nativeRaster,9,7,raster) && !raster.complete,
            "missing raster evidence never reports agreement");
        absent=glRaster; absent.rasterPosition[3]=0;
        require(!waterRasterDenominator(absent,nativeRaster,9,7,raster) && !raster.complete,
            "zero clear rejected even with stale completion flag");
        WaterRawRasterObservation raw;
        raw.complete=true; raw.reference={1,2,3,1}; raw.position={9.5f,7.5f,.5f,.25f};
        raw.color={.1f,.2f,.3f,.4f};
        const std::array<float,4> nativeColor{{.2f,.3f,.4f,.5f}};
        const std::array<float,3> nativeBaseline{{.2f,.3f,.4f}};
        WaterRawRasterPair rawPair;
        const auto rawMatches=[&](const WaterRawRasterObservation& value) {
            return waterRawRasterPair(value,raw.color,nativeRaster,nativeColor,nativeBaseline,9,7,rawPair); };
        require(rawMatches(raw) && rawPair.complete && rawPair.denominator.delta==0 &&
            rawPair.referenceDelta==std::array<double,3>{-1.25,-1.5,double(.2f)-3},
            "independent raw pair admits exact clone RGBA/native RGB without reconstruction evidence");
        for(unsigned lane=0;lane<4;++lane) {
            auto bad=raw; bad.color[lane]=std::nextafter(bad.color[lane],1.f);
            require(!rawMatches(bad) && !rawPair.complete && rawPair.referenceDelta==std::array<double,3>{},
                "one-ULP raw clone RGBA disagreement fails closed and clears old evidence");
            bad=raw; bad.position[lane]=std::numeric_limits<float>::quiet_NaN();
            require(!rawMatches(bad) && !rawPair.complete,"nonfinite raw raster lane rejected");
            bad=raw; bad.reference[lane]=std::numeric_limits<float>::infinity();
            require(!rawMatches(bad) && !rawPair.complete,"nonfinite raw reference lane rejected");
        }
        for(unsigned lane=0;lane<3;++lane) {
            auto badColor=nativeColor; badColor[lane]=std::nextafter(badColor[lane],1.f);
            require(!waterRawRasterPair(raw,raw.color,nativeRaster,badColor,nativeBaseline,9,7,rawPair) &&
                !rawPair.complete,"fresh native color mismatch is not raw reference agreement");
        }
        auto badRaw=raw; badRaw.complete=false;
        require(!rawMatches(badRaw),"missing raw observation rejected independently of other packets");
        badRaw=raw; badRaw.reference[3]=0; require(!rawMatches(badRaw),"raw reference uncovered clear rejected");
        badRaw=raw; badRaw.position[0]+=1; require(!rawMatches(badRaw),"raw raster pixel center bound enforced");
        badRaw=raw; badRaw.position[3]=0; require(!rawMatches(badRaw),"raw reciprocal zero rejected");
        auto badNative=nativeRaster; badNative[2][3]=-1;
        require(!waterRawRasterPair(raw,raw.color,badNative,nativeColor,nativeBaseline,9,7,rawPair),
            "raw native harmonic-W convention remains finite and positive");
        std::vector<WaterDraw> ranges(2);
        ranges[0].firstIndex=0; ranges[0].indexCount=6;
        ranges[1].firstIndex=6; ranges[1].indexCount=3;
        WaterFragmentOwnership ownership;
        require(decodeWaterFragmentOwnership(packet,ranges,9,ownership) && ownership.complete &&
            ownership.primitive==0 && ownership.draw==0 && ownership.localPrimitive==0,
            "primitive zero and draw zero have nonzero uncovered-safe encoding");
        auto second=packet; second[0][3]=3; second[1][3]=2;
        require(decodeWaterFragmentOwnership(second,ranges,9,ownership) && ownership.primitive==2 &&
            ownership.draw==1 && ownership.localPrimitive==0,"draw-local ID restart maps to global first-index order");
        for(float bad:{0.f,-1.f,1.5f,float(WaterSnapshot::maxIndices/3+1)}) {
            invalid=packet; invalid[0][3]=bad;
            require(!decodeWaterFragmentOwnership(invalid,ranges,9,ownership) && !ownership.complete &&
                ownership.primitive==0 && ownership.draw==0 && ownership.localPrimitive==0,
                "invalid primitive encoding clears prior ownership transactionally");
        }
        for(float bad:{0.f,-1.f,1.5f,3.f,float(WaterSnapshot::maxDraws+1)}) {
            invalid=packet; invalid[1][3]=bad;
            require(!decodeWaterFragmentOwnership(invalid,ranges,9,ownership),"invalid draw encoding rejected");
        }
        second[0][3]=2;
        require(!decodeWaterFragmentOwnership(second,ranges,9,ownership),"primitive must belong to observed draw range");
        second[0][3]=4;
        require(!decodeWaterFragmentOwnership(second,ranges,9,ownership),"primitive outside emitted triangle count rejected");
        auto badRanges=ranges; badRanges[1].firstIndex=7; second[0][3]=3;
        require(!decodeWaterFragmentOwnership(second,badRanges,9,ownership),"unaligned draw first index rejected");
        badRanges=ranges; badRanges[1].indexCount=6;
        require(!decodeWaterFragmentOwnership(second,badRanges,9,ownership) &&
            !decodeWaterFragmentOwnership(packet,ranges,8,ownership),"truncated draw/count rejected");
        badRanges=ranges; badRanges[1].indexCount=0;
        require(!decodeWaterFragmentOwnership(second,badRanges,9,ownership),"empty draw ownership rejected");
        std::vector<WaterDraw> maximumRange(1); maximumRange[0].indexCount=std::uint32_t(WaterSnapshot::maxIndices);
        second=packet; second[0][3]=float(WaterSnapshot::maxIndices/3);
        require(decodeWaterFragmentOwnership(second,maximumRange,WaterSnapshot::maxIndices,ownership) &&
            ownership.primitive==WaterSnapshot::maxIndices/3-1,"maximum primitive encoding remains exact and bounded");
        for(unsigned plane=0;plane<5;++plane) for(unsigned channel=0;channel<4;++channel) {
            invalid=packet; invalid[plane][channel]=std::numeric_limits<float>::infinity();
            require(!validWaterReferenceStagePacket(invalid),"all reference stages reject nonfinite data");
        }
        std::cout<<"[PASS] Water reference stages: coverage/denominator/finite admission, signed UVs without clamp or quantization"<<std::endl;
    }
    {
        const std::array<float,16> matrix={1,0,0,0, 0,1,0,0, 1,2,3,4, 2,3,4,5};
        WaterArithmeticEvidence evidence;
        require(waterArithmeticEvidence(matrix,{.25f,.5f,.75f},evidence) &&
            evidence.referenceZ==5 && evidence.referenceW==6 && evidence.referenceDivide==5./6.,
            "offline arithmetic uses row-major full Z/W rows and literal UV/depth");
        for(const auto& model:evidence.models) require(model.valid && model.z==5 && model.w==6 &&
            model.divide==5.f/6.f,"all hypotheses agree for exactly representable full matrix arithmetic");
        const std::array<float,16> perspective={1,0,0,0, 0,1,0,0, 0,0,0,-1, 0,0,-4.99951172f,5.00048828f};
        require(waterArithmeticEvidence(perspective,{.25f,.75f,.999278426f},evidence),
            "near-cancelling perspective W accepted");
        require(evidence.models[0].valid && evidence.models[1].valid && evidence.models[2].valid &&
            evidence.models[3].valid && evidence.models[0].w!=evidence.models[1].w,
            "explicit staged FMA and separate rounding expose cancellation residual");
        require(std::abs(double(evidence.models[1].divide)-evidence.referenceDivide)<
            std::abs(double(evidence.models[0].divide)-evidence.referenceDivide),
            "double oracle separates rounding hypotheses without selecting a production fix");
        bool reciprocalDifference=false;
        auto reciprocalMatrix=perspective; reciprocalMatrix[11]=-3.25f;
        for(unsigned i=1;i<256;++i) {
            require(waterArithmeticEvidence(reciprocalMatrix,{.25f,.75f,1-float(i)/65536},evidence),
                "finite perspective depth sweep");
            for(const auto& model:evidence.models) if(model.valid && model.divide!=model.reciprocal) reciprocalDifference=true;
        }
        require(reciprocalDifference,"rounded divide and rounded reciprocal multiplication remain separate models");
        require(waterArithmeticEvidence(perspective,{0,0,1},evidence) && evidence.models[0].divide==-1024,
            "far-plane denominator is not clamped or discarded");
        auto singular=perspective; singular[14]=-5; singular[15]=5;
        require(!waterArithmeticEvidence(singular,{0,0,1},evidence) && !evidence.models[0].valid,
            "zero double denominator fails closed and clears prior evidence");
        auto overflow=perspective; overflow[8]=std::numeric_limits<float>::max();
        require(waterArithmeticEvidence(overflow,{1,0,.5f},evidence) &&
            evidence.models[0].valid && !evidence.models[2].valid,
            "overflowing affine coefficient rejects only that model, not finite staged evidence");
        for(unsigned invalid=0;invalid<4;++invalid) {
            auto badMatrix=matrix; std::array<float,3> input={.25f,.5f,.75f};
            if(invalid==0) badMatrix[0]=std::numeric_limits<float>::infinity();
            if(invalid==1) input[0]=std::numeric_limits<float>::quiet_NaN();
            if(invalid==2) input[2]=-.001f;
            if(invalid==3) input[2]=1.001f;
            require(!waterArithmeticEvidence(badMatrix,input,evidence) && !evidence.models[0].valid,
                "invalid matrix/UV/depth cannot publish offline evidence");
        }
        const int rounding=std::fegetround();
        require(std::fesetround(FE_DOWNWARD)==0 && !waterArithmeticEvidence(matrix,{.25f,.5f,.75f},evidence),
            "offline hypotheses reject non-nearest host rounding");
        require(std::fesetround(rounding)==0,"test restores host rounding");
        const float scene=-20,threshold=waterArithmeticAdd(scene,-.05f);
        require(!waterArithmeticGuard(threshold,scene) &&
            waterArithmeticGuard(std::nextafter(threshold,-INFINITY),scene) &&
            !waterArithmeticGuard(std::nextafter(threshold,INFINITY),scene),
            "guard keeps exact original less-than and float32 scene-minus-tolerance boundary");
        WaterUvBoundaryEvidence boundary;
        require(waterUvBoundaryEvidence({.25f,.375f},4,8,boundary) &&
            boundary.scaled==std::array<double,2>{1,3} &&
            boundary.nearestBoundaryDistance==std::array<double,2>{0,0} && boundary.floatStepTexels[0]>0,
            "literal UV boundary distances are in texels with float32 step evidence");
        WaterUvBoundaryEvidence below,above;
        require(waterUvBoundaryEvidence({.034365952f,.404994875f},3841,1978,below) &&
            waterUvBoundaryEvidence({.0343665853f,.404994667f},3841,1978,above) &&
            below.nearestBoundaryDistance[0]<0 && above.nearestBoundaryDistance[0]>0 &&
            std::floor(below.scaled[0])==131 && std::floor(above.scaled[0])==132,
            "frame 24096 worst literal UVs straddle a real depth column boundary");
        require(waterUvBoundaryEvidence({0,1},4,8,boundary) && boundary.scaled[1]==8,
            "unaddressed UV edge remains explicit, not a selected texel claim");
        require(!waterUvBoundaryEvidence({-.1f,0},4,8,boundary) && boundary.scaled[0]==0 &&
            !waterUvBoundaryEvidence({0,0},0,8,boundary) &&
            !waterUvBoundaryEvidence({0,std::numeric_limits<float>::infinity()},4,8,boundary),
            "boundary helper fails closed outside unit domain or valid extents");
        std::cout<<"[PASS] Offline water arithmetic hypotheses: full row-major matrix, FMA cancellation, folded overflow, divide/reciprocal, host rounding, exact guard and literal UV boundaries"<<std::endl;
    }
    {
        const std::string provider="vec3 getPositionWithNDC(vec3 ndc)\n{\n    vec4 pos = inv_proj * vec4(ndc, 1.0);\n    return pos.xyz / pos.w;\n}\n";
        std::string transformed;
        require(waterReconstructionProvider(provider,transformed) &&
            transformed.find("return pos.xyz / pos.w;")!=std::string::npos &&
            transformed.find("firedodoWaterObservedZW = pos.zw;")!=std::string::npos,
            "private provider observes original multiply without replacing divide");
        require(!waterReconstructionProvider(transformed,transformed) && transformed.empty(),
            "provider instrumentation rejects repeat transactionally");
        require(!waterReconstructionProvider(provider+provider,transformed) && transformed.empty() &&
            !waterReconstructionProvider("vec3 getPositionWithNDC(vec3 ndc) { return ndc; }",transformed),
            "ambiguous or changed provider fails closed");
        WaterReconstructionPacket packet{}; packet[2]={-1,2,-1,2}; packet[4][3]=1;
        require(validWaterReconstructionPacket(packet),"signed homogeneous reconstruction accepted");
        packet[2][1]=0;
        require(!validWaterReconstructionPacket(packet),"zero homogeneous denominator rejected");
        packet[2][1]=2; packet[4][3]=0;
        require(!validWaterReconstructionPacket(packet),"uncovered reconstruction rejected");
        WaterSceneSampler sampler{WaterSceneFilter::Point,WaterSceneAddress::Clamp,WaterSceneAddress::Clamp};
        std::vector<float> depths(16); for(unsigned i=0;i<16;++i) depths[i]=float(i)/16;
        WaterDepthSelectionEvidence e;
        require(waterDepthSelectionEvidence({.4f,.4f},depths[5],4,4,sampler,depths,e) &&
            e.expected==std::array<unsigned,2>{1,1} && e.expectedMatches && e.matchingLocalTexels==1 &&
            e.uniqueLocalMatch==e.expected,"point depth candidate agrees with uniquely valued floor texel");
        require(waterDepthSelectionEvidence({.4f,.4f},depths[6],4,4,sampler,depths,e) &&
            !e.expectedMatches && e.matchingLocalTexels==1 && e.uniqueLocalMatch==std::array<unsigned,2>{2,1},
            "neighbor value identifies only a local candidate, not an actual selected ID");
        depths[6]=depths[5];
        require(waterDepthSelectionEvidence({.4f,.4f},depths[5],4,4,sampler,depths,e) &&
            e.matchingLocalTexels==2 && e.uniqueLocalMatch==std::array<unsigned,2>{},
            "equal neighboring depths retain ambiguity");
        require(waterDepthSelectionEvidence({0,0},depths[0],4,4,sampler,depths,e) && e.matchingLocalTexels==1,
            "clamped edge aliases count each actual texel once");
        sampler.u=WaterSceneAddress::Repeat;
        require(waterDepthSelectionEvidence({-.1f,0},depths[3],4,4,sampler,depths,e) && e.expected[0]==3 && e.expectedMatches,
            "negative repeat UV addresses last texel");
        sampler.u=WaterSceneAddress::Mirror;
        require(waterDepthSelectionEvidence({1.1f,0},depths[3],4,4,sampler,depths,e) && e.expected[0]==3 && e.expectedMatches,
            "mirror UV addresses reflected texel");
        sampler.filter=WaterSceneFilter::Linear;
        require(!waterDepthSelectionEvidence({0,0},0,4,4,sampler,depths,e) && !e.matchingLocalTexels,
            "linear filtering cannot claim selected nearest texel");
        sampler.filter=WaterSceneFilter::Point;
        require(!waterDepthSelectionEvidence({std::numeric_limits<float>::quiet_NaN(),0},0,4,4,sampler,depths,e) &&
            !waterDepthSelectionEvidence({0,0},0,4,4,sampler,{},e),"invalid UV or missing source rejects value evidence");
        std::cout<<"[PASS] Full-expression water reconstruction transform and fail-closed local nearest-depth value evidence"<<std::endl;
    }
    {
        WaterSamplingApiFixture api; std::string diagnostic;
        require(resolveWaterNormalBinding(api,91,"bumpMap",101,diagnostic) &&
            api.active==0x84c7 && diagnostic.find("unit=3")!=std::string::npos,
            "normal binding resolves the actual shader unit and restores active state");
        for(unsigned rejection=0;rejection<7;++rejection) {
            api=WaterSamplingApiFixture{};
            switch(rejection) {
                case 0: api.sampler[0]=1; break;
                case 1: api.texture[0]=999; break;
                case 2: api.unit[0]=8; break;
                case 3: api.unit[0]=-1; break;
                case 4: api.error=1; break;
                case 5: api.program=92; break;
                default: api.units=0; break;
            }
            require(!resolveWaterNormalBinding(api,91,"bumpMap",101,diagnostic) && api.active==0x84c7 &&
                diagnostic.find("bindingSupported=0")!=std::string::npos,
                "unsupported normal bindings fail closed and restore on every rejection");
        }
        api=WaterSamplingApiFixture{};
        require(!resolveWaterNormalBinding(api,91,"missing",101,diagnostic) && api.active==0x84c7,
            "inactive sampler uniform cannot be guessed");
    }
    {
        WaterSceneSampler sampler;
        require(waterSceneSamplerFromGL(0x2600,0x2600,0x2901,0x8370,0,0,1,sampler) &&
            sampler.filter==WaterSceneFilter::Point && sampler.u==WaterSceneAddress::Repeat &&
            sampler.v==WaterSceneAddress::Mirror,"scene sampling maps independent point/repeat/mirror state");
        require(!waterSceneSamplerFromGL(0x2703,0x2601,0x812f,0x812f,0,0,1,sampler) &&
            !waterSceneSamplerFromGL(0x2600,0x2601,0x812f,0x812f,0,0,1,sampler) &&
            !waterSceneSamplerFromGL(0x2601,0x2601,0x812d,0x812f,0,0,1,sampler),
            "scene sampling rejects mip, mixed filtering and border state");
        WaterSamplingApiFixture api; WaterSceneSampling sampling; std::string diagnostic;
        const std::array<std::uint32_t,3> expected{{101,102,103}};
        require(captureWaterSceneSampling(api,91,expected,sampling,diagnostic) && api.active==0x84c7 &&
            sampling.captured && sampling.samplers[0].filter==WaterSceneFilter::Linear &&
            sampling.samplers[1].filter==WaterSceneFilter::Point &&
            sampling.samplers[2].filter==WaterSceneFilter::Linear &&
            sampling.samplers[1].u==WaterSceneAddress::Mirror,
            "scene sampling queries actual per-uniform units and restores active texture on success");
        for(unsigned rejection=0;rejection<8;++rejection) {
            api=WaterSamplingApiFixture{};
            switch(rejection) {
                case 0: api.sampler[1]=7; break;
                case 1: api.texture[1]=999; break;
                case 2: api.unit[1]=8; break;
                case 3: api.base=1; break;
                case 4: api.compare=0x884e; break;
                case 5: api.anisotropy=2; break;
                case 6: api.error=1; break;
                default: api.program=92; break;
            }
            sampling.captured=true;
            require(!captureWaterSceneSampling(api,91,expected,sampling,diagnostic) &&
                !sampling.captured && api.active==0x84c7 && sampling.samplers[1].filter==WaterSceneFilter::Linear,
                "scene sampling rejection restores unit and clears prior publication");
        }
        WaterSceneInputSnapshot scene; WaterSceneSampling owned;
        owned.captured=true; owned.samplers[1].filter=WaterSceneFilter::Point;
        require(scene.capture(1,1,1,1,std::vector<float>(4,.25f),{.5f},{1.f},owned)==WaterSceneCheck::Ready,
            "scene snapshot owns sampling metadata");
        owned.samplers[1].filter=WaterSceneFilter::Linear;
        require(scene.sampling().samplers[1].filter==WaterSceneFilter::Point,"scene sampler snapshot is deep-owned");
        owned.samplers[0].u=static_cast<WaterSceneAddress>(99);
        require(scene.capture(1,1,1,1,std::vector<float>(4,.25f),{.5f},{1.f},owned)==WaterSceneCheck::InvalidData &&
            !scene.ready() && !scene.sampling().captured,"invalid sampling clears scene publication");
        std::cout<<"[PASS] Native water scene sampling: independent filters/wrap, active-unit restoration, bound identity, unsupported sampler/state rejection and owned publication"<<std::endl;
    }
    WaterColorTerms termControl;
    {
        WaterProjectionInputs inputs{};
        for(auto& p:inputs) p={-.25f,1.25f,.999f,1};
        require(validWaterProjectionInputs(inputs),"projection allows finite UV outside image without addressing");
        inputs[0][2]=1.01f;
        require(!validWaterProjectionInputs(inputs),"projection rejects out-of-range literal depth");
        inputs[0][2]=.5f; inputs[0][3]=0;
        require(!validWaterProjectionInputs(inputs),"projection rejects missing coverage");
        inputs[0][3]=1; inputs[0][0]=std::numeric_limits<float>::infinity();
        require(!validWaterProjectionInputs(inputs),"projection rejects nonfinite UV");
        WaterProjectionSamples samples{};
        for(auto& p:samples) p={1,-1,.01f,-100};
        require(validWaterProjectionSamples(samples),"projection admits signed homogeneous values and far depth");
        samples[0][2]=0;
        require(!validWaterProjectionSamples(samples),"projection rejects zero homogeneous divisor");
    }
    {
        const std::string source="#version 420\n#define TRANSPARENT_WATER 1\nout vec4 frag_color;\n"
            "void main(){vec2 distort = (refCoord.xy/refCoord.z) * 0.5 + 0.5;"
            "vec3 waver = wavef*3;"
            "vec2 distort2 = distort + waver.xy * refScale / max(dmod, 1.0) * 2;"
            "distort2 = clamp(distort2, vec2(0), vec2(0.999));"
            "vec3 refPos = getPositionWithNDC(vec3(distort*2.0-vec2(1.0), depth*2.0-1.0));"
            "refPos = getPositionWithNDC(vec3(distort2 * 2.0 - vec2(1.0), depth * 2.0 - 1.0));"
            "if (pos.z < refPos.z - 0.05) { distort2 = distort; } vec2 disp_dir = distort2 - distort;"
            "pbrPunctual(diffuseColor, specularColor, perceptualRoughness, metallic, normalize(wavef+up*max(dist, 32.0)/32.0*(1.0-vdu)), v, normalize(light_dir), nl, diffPunc, specPunc);"
            "vec3 punctual = clamp(nl * (diffPunc + specPunc), vec3(0), vec3(10)) * sunlit_linear * shadow * atten;"
            "frag_color = min(vec4(1),max(vec4(color.rgb, spec * water_mask), vec4(0)));}";
        std::string changed;
        require(waterTermReplayFragment(source,changed) &&
            changed.find("uniform int firedodoWaterTermMode;")!=std::string::npos &&
            changed.find("vec4(radiance * fresnel_factor, df2.y)")!=std::string::npos &&
            changed.find("vec4(firedodoWaterUnshadowed, shadow)")!=std::string::npos &&
            changed.find("firedodoWaterTermMode == 5")!=std::string::npos &&
            changed.find("vec4(sunlit_linear * atten, perceptualRoughness)")!=std::string::npos &&
            source.find("firedodoWaterTermMode")==std::string::npos,
            "water diagnostic clone transforms known output and never mutates source");
        require(waterTermReplayFragment(source,changed,true) &&
            changed.find("vec2 firedodoWaterQuotient = refCoord.xy/refCoord.z;")!=std::string::npos &&
            changed.find("vec3 firedodoWaterRawWave = wavef;")!=std::string::npos &&
            changed.find("distort + firedodoWaterOffset;")!=std::string::npos &&
            changed.find("firedodoWaterTermMode == 36")!=std::string::npos &&
            source.find("firedodoWaterOffset")==std::string::npos,
            "coordinate staging is restricted to private reconstruction clone and preserves source");
        std::string base;
        require(waterTermReplayFragment(source,base) && waterTermReplayFragment(source,changed,false,false,true),
            "raw raster output clone built independently of coordinate instrumentation");
        const std::string rawOutputs=
            "\n    if (firedodoWaterTermMode == 64) frag_color = vec4(refCoord.xyz, 1);"
            "\n    else if (firedodoWaterTermMode == 65) frag_color = gl_FragCoord;\n";
        const auto rawOutputPosition=changed.find(rawOutputs);
        require(rawOutputPosition!=std::string::npos,"raw reference and hardware-position exports present");
        changed.erase(rawOutputPosition,rawOutputs.size());
        require(changed==base && base.find("firedodoWaterTermMode == 64")==std::string::npos &&
            !waterTermReplayFragment(source,changed,true,false,true) && changed.empty() &&
            !waterTermReplayFragment(source,changed,false,true,true) && changed.empty(),
            "raw clone differs ONLY by output branches; base and providers stay unchanged, instrumentation aliases rejected");
        require(waterTermReplayFragment(source,changed,false,true) &&
            changed.find("firedodoWaterShadowPlane(firedodoWaterTermMode-37)")!=std::string::npos &&
            changed.find("firedodoWaterQuotient")==std::string::npos &&
            !waterTermReplayFragment(source,changed,true,true) && changed.empty(),
            "shadow clone is separate from staged coordinates and rejects instrumentation alias");
        require(waterTermReplayFragment(source,changed,false,false,false,true) &&
            changed.find("firedodoWaterReflectionPlane(firedodoWaterTermMode-66)")!=std::string::npos &&
            changed.find("firedodoWaterQuotient")==std::string::npos &&
            !waterTermReplayFragment(source,changed,true,false,false,true) && changed.empty() &&
            !waterTermReplayFragment(source,changed,false,false,true,true) && changed.empty(),
            "reflection clone is independent and rejects coordinate/raw aliases");
        const WaterReflectionControl validReflection{4,5,-1},badReflection{4,5,2};
        require(validReflection.valid(6,7) && !validReflection.valid(4,7) && !badReflection.valid(6,7),
            "reflection pixel and page bounded before recording");
        WaterShadowPacket shadowPacket{};
        shadowPacket[1]={0,0,1,0}; shadowPacket[3]={-1,-1,-1,-1}; shadowPacket[4]={.5f,.5f,1,1};
        require(validWaterShadowPacket(shadowPacket),"far receiver accepts absent cascades with explicit sentinels");
        shadowPacket[2][0]=1;
        require(!validWaterShadowPacket(shadowPacket),"absent cascade cannot carry a weight");
        shadowPacket[3][0]=.25f;
        require(validWaterShadowPacket(shadowPacket),"covered PCF weight accepts finite comparison value");
        shadowPacket[1][3]=2;
        require(!validWaterShadowPacket(shadowPacket),"unknown PCF branch is not evidence");
        shadowPacket[1][3]=1; shadowPacket[0][0]=std::numeric_limits<float>::quiet_NaN();
        require(!validWaterShadowPacket(shadowPacket),"nonfinite shadow stages reject transactionally");
        WaterShadowInputPacket shadowInputs{};
        require(!validWaterShadowInputPacket(shadowInputs),"absent Poisson input planes cannot certify evidence");
        shadowInputs[0]={.4f,.6f,.5f,.7f}; shadowInputs[1]={1,.0003f,.4997f,2};
        shadowInputs[3]={1,0,.001f,.001f}; shadowInputs[4]={.4f,.6f,.4997f,.2f};
        require(validWaterShadowInputPacket(shadowInputs),"finite covered Poisson input stages");
        shadowInputs[3][0]=2;
        require(!validWaterShadowInputPacket(shadowInputs),"invalid rotation basis rejects");
        shadowInputs[3][0]=1; shadowInputs[1][3]=7;
        require(!validWaterShadowInputPacket(shadowInputs),"invalid rotation angle rejects");
        WaterShadowTapInputs rotatedInputs{},baselineInputs{};
        require(!makeWaterShadowRotationInputs(shadowInputs,shadowInputs,rotatedInputs) && rotatedInputs==WaterShadowTapInputs{},
            "invalid rotation reconstruction clears stale output");
        shadowInputs[1][3]=0; shadowInputs[3]={1,0,.125f,.25f};
        WaterShadowInputPacket otherRotation=shadowInputs;
        otherRotation[0]={9,8,7,1}; otherRotation[1]={0,0,6,1.5707963f};
        otherRotation[3]={0,1,3,4};
        require(makeWaterShadowRotationInputs(shadowInputs,shadowInputs,baselineInputs) &&
            makeWaterShadowRotationInputs(shadowInputs,otherRotation,rotatedInputs),"independent basis-only rotation batches");
        require(std::abs(rotatedInputs[0][0]-(.4f+.39906216f*.125f))<1e-7f &&
            std::abs(rotatedInputs[0][1]-(.6f-.94201624f*.25f))<1e-7f && rotatedInputs!=baselineInputs,
            "quarter-turn first-tap oracle keeps receiver XY and anisotropic filter radii");
        for(unsigned tap=0;tap<16;++tap)
            require(rotatedInputs[tap][2]==shadowInputs[1][2] && rotatedInputs[tap][3]==1 &&
                baselineInputs[tap][2]==rotatedInputs[tap][2],"all rotation-only taps preserve receiver comparison depth and coverage");
        otherRotation[3][1]=std::numeric_limits<float>::infinity();
        require(!makeWaterShadowRotationInputs(shadowInputs,otherRotation,rotatedInputs) && rotatedInputs==WaterShadowTapInputs{},
            "nonfinite substituted basis rejects transactionally");
        WaterShadowTapInputs tapInputs{};
        for(auto& tap:tapInputs) tap={-2,3,1.5f,1};
        require(validWaterShadowTapInputs(tapInputs),"literal shadow inputs retain out-of-range UV/depth for sampler semantics");
        tapInputs[15][3]=0;
        require(!validWaterShadowTapInputs(tapInputs),"all sixteen literal taps require coverage");
        tapInputs[15][3]=1; tapInputs[0][0]=std::numeric_limits<float>::infinity();
        require(!validWaterShadowTapInputs(tapInputs),"nonfinite literal shadow input rejects");
        WaterShadowTapSamples tapSamples{};
        for(auto& tap:tapSamples) tap={.5f,0,0,1};
        require(validWaterShadowTapSamples(tapSamples),"bounded comparison results and coverage publish");
        tapSamples[0][1]=1;
        require(!validWaterShadowTapSamples(tapSamples),"literal shadow reserved fields reject stale packet layouts");
        auto changedCoordinate=source;
        changedCoordinate.replace(changedCoordinate.find("refCoord.xy/refCoord.z"),21,"refCoord.xy/refCoord.w");
        require(!waterTermReplayFragment(changedCoordinate,changed,true) && changed.empty(),
            "coordinate staging rejects altered production reference arithmetic");
        require(!waterTermReplayFragment(source+"vec3 waver = wavef*3;",changed,true) && changed.empty(),
            "coordinate staging rejects duplicate stage anchors");
        for(const auto& invalid:{source+"out vec4 frag_color;",source+source,changed,
            std::string("out vec4 frag_color;")})
            require(!waterTermReplayFragment(invalid,changed) && changed.empty(),
                "water diagnostic clone rejects ambiguous, already instrumented or unsupported source");
        auto changedNormal=source;
        changedNormal.replace(changedNormal.find("max(dist, 32.0)"),15,"max(dist, 64.0)");
        require(!waterTermReplayFragment(changedNormal,changed) && changed.empty(),
            "normal export rejects a changed production BRDF argument instead of measuring a stale expression");
        auto changedWarp=source;
        changedWarp.replace(changedWarp.find("vec2(0.999)"),11,"vec2(0.99)");
        require(!waterTermReplayFragment(changedWarp,changed) && changed.empty(),
            "refraction exports reject a changed or ambiguous production stage");
        WaterProductionTermObservation production;
        production.complete=true; production.terms.refraction={.2f,.4f,.6f,.25f};
        production.terms.direct={.1f,.2f,.3f,.5f}; production.terms.reflection={.4f,.8f,1.2f,2};
        const auto color=production.terms.clamped();
        production.color={color[0],color[1],color[2],0};
        WaterColorTerms native=production.terms; native.refraction[0]+=.1f;
        native.direct[1]+=.2f; native.reflection[2]+=.3f; native.direct[3]+=.05f;
        WaterTermPairError pair;
        require(compareWaterTermPair(production,native,color,.0005f,pair) &&
            std::abs(pair.refraction[0]-.1f)<1e-6f && std::abs(pair.direct[1]-.2f)<1e-6f &&
            std::abs(pair.reflection[2]-.3f)<1e-6f && std::abs(pair.fresnel-.05f)<1e-6f,
            "water same-pixel term deltas preserve independent contributions and signs");
        production.color[0]+=.1f;
        require(!compareWaterTermPair(production,native,color,.0005f,pair) && pair.refraction[0]==0,
            "color-inconsistent replay cannot publish term differences");
        production.color[0]-=.1f; production.terms.refraction[0]+=.1f;
        require(!compareWaterTermPair(production,native,color,.0005f,pair),
            "separate mode contributions must reconstruct diagnostic mode-zero color");
        production.complete=false;
        require(!compareWaterTermPair(production,native,color,.0005f,pair),
            "incomplete production terms reject transactionally");
        production={}; production.complete=true;
        production.terms.refraction={std::numeric_limits<float>::max(),0,0,1};
        production.terms.direct={-std::numeric_limits<float>::max(),0,0,0};
        native=production.terms; native.refraction[0]=-native.refraction[0]; native.direct[0]=-native.direct[0];
        require(production.valid() && native.valid() &&
            !compareWaterTermPair(production,native,{0,0,0},.0005f,pair) && pair.refraction[0]==0,
            "overflowing finite-input term deltas reject without publication");
        production={}; production.complete=true;
        production.directFactors={2,4,6,.25f}; production.terms.direct={.5f,1,1.5f,0};
        native=production.terms; native.direct={1.5f,3,4.5f,0};
        WaterDirectFactorError factors;
        std::array<float,4> nativeFactors={3,6,9,.5f};
        require(compareWaterDirectFactors(production,native,nativeFactors,factors) &&
            factors.shadow==.25f && factors.lightContribution[0]==.25f &&
            factors.shadowContribution[0]==.75f &&
            factors.lightContribution[0]+factors.shadowContribution[0]==native.direct[0]-production.terms.direct[0],
            "independent light/shadow deltas reconstruct direct difference without a quotient");
        production.directFactors[3]=0; production.terms.direct={0,0,0,0};
        require(compareWaterDirectFactors(production,native,nativeFactors,factors) &&
            factors.lightContribution[0]==0 && factors.shadowContribution[0]==1.5f,
            "zero production shadow is observable without dividing by zero");
        for(unsigned rejection=0;rejection<4;++rejection) {
            auto bad=nativeFactors;
            if(rejection==0) bad[0]+=1;
            if(rejection==1) bad[3]=1.1f;
            if(rejection==2) bad[0]=std::numeric_limits<float>::quiet_NaN();
            if(rejection==3) bad[1]=-1;
            require(!compareWaterDirectFactors(production,native,bad,factors) && factors.shadow==0,
                "invalid or non-reconstructing direct factors reject transactionally");
        }
        production.highlight={0,0,1,2}; production.atmosphere={1,1,1,.1f};
        production.directFactors={2,4,6,1};
        const std::array<float,4> highlightNative={0,1,0,3};
        WaterHighlightError highlight;
        require(compareWaterHighlight(production,highlightNative,{6,6,6,1},highlight) &&
            highlight.normal==std::array<float,3>{0,1,-1} && highlight.bareRed==1 &&
            highlight.nativeAtmosphereRedKnown && highlight.nativeAtmosphereRed==2 &&
            highlight.atmosphereRedDelta==1,
            "highlight packet separates signed normal/bare BRDF and explicitly inferred atmosphere");
        require(compareWaterHighlight(production,{0,0,1,0},{0,0,0,1},highlight) &&
            !highlight.nativeAtmosphereRedKnown,"zero bare BRDF leaves native atmosphere indeterminate");
        for(const auto& bad:std::array<std::array<float,4>,4>{{
            {0,0,0,1},{0,0,1,-1},{0,0,1,11},{0,0,std::numeric_limits<float>::quiet_NaN(),1}}})
            require(!compareWaterHighlight(production,bad,{0,0,0,1},highlight) && highlight.bareRed==0,
                "highlight rejects nonunit/nonfinite normals and invalid bare BRDF transactionally");
        require(!compareWaterHighlight(production,{0,0,1,0},{1,0,0,1},highlight),
            "zero native bare BRDF cannot explain nonzero native unshadowed light");
        production.atmosphere[0]=2;
        require(!compareWaterHighlight(production,highlightNative,{6,6,6,1},highlight),
            "production bare BRDF and observed atmosphere must reconstruct unshadowed red");
        std::cout<<"[PASS] Water production term replay: source/normal guards, signed terms/factors, actual normal/bare BRDF, atmosphere reconstruction, zero-BRDF ambiguity and transactional rejection"<<std::endl;
    }
    {
        WaterCoordinatePacket packet{};
        packet[0]={1,2,3,4}; packet[2][3]=2; packet[4]={.979152739f,.921132445f,1,0};
        require(validWaterCoordinatePacket(packet),"coordinate stages preserve near-boundary finite float32 values");
        auto invalid=packet; invalid[0][2]=0;
        require(!validWaterCoordinatePacket(invalid),"coordinate stages reject zero reference divisor");
        invalid=packet; invalid[4][2]=0;
        require(!validWaterCoordinatePacket(invalid),"coordinate stages reject missing coverage");
        invalid=packet; invalid[4][3]=1;
        require(!validWaterCoordinatePacket(invalid),"coordinate stages reject invalid reserved marker");
        for(unsigned plane=0;plane<5;++plane) for(unsigned channel=0;channel<4;++channel) {
            invalid=packet; invalid[plane][channel]=std::numeric_limits<float>::quiet_NaN();
            require(!validWaterCoordinatePacket(invalid),"coordinate stages reject nonfinite components in every slot");
        }
    }
    termControl.refraction={.2f,.4f,.6f,.25f};
    {
        WaterDrawMatrices matrices;
        matrices.glModelViewProjection={{1,0,0,.125f,0,2,0,-.25f,0,0,.00001f,-.5f,0,0,-1,1}};
        matrices.glClipCaptured=true;
        matrices.modelViewProjection=matrices.glModelViewProjection;
        for(unsigned column=0;column<4;++column)
            matrices.modelViewProjection[8+column]=.5f*(matrices.glModelViewProjection[8+column]+matrices.glModelViewProjection[12+column]);
        require(matrices.valid() && matrices.validReferenceClip(),"original GL clip matrix requires congruent unchanged native raster matrix");
        WaterParameters parameters; parameters.refScale=.08f; parameters.phaseTime=13;
        parameters.normalScale={2,3,4}; parameters.waveDirection1={.25f,.75f};
        WaterReferenceDrawConstants packet;
        const auto baseline=waterDrawConstants(matrices,parameters,3841,1978,9);
        require(packWaterReferenceDrawConstants(matrices,parameters,3841,1978,9,packet) &&
            std::equal(baseline.begin(),baseline.end(),packet.begin()) &&
            std::equal(matrices.glModelViewProjection.begin(),matrices.glModelViewProjection.end(),packet.begin()+60) &&
            packet[48]==13 && packet[50]==3841 && packet[51]==1978 && packet[52]==9 && packet[53]==.08f &&
            packet[56]==2 && packet[57]==3 && packet[58]==4,
            "private CBV preserves all 60 default words and appends original GL matrix without inverse remapping");
        for(unsigned rejection=0;rejection<7;++rejection) {
            auto bad=matrices; auto badParameters=parameters; unsigned width=3841; float mode=9;
            if(rejection==0) bad.glClipCaptured=false;
            if(rejection==1) bad.glModelViewProjection[8]=std::numeric_limits<float>::quiet_NaN();
            if(rejection==2) bad.modelViewProjection[8]=std::nextafter(bad.modelViewProjection[8],INFINITY);
            if(rejection==3) bad.modelViewProjection[0]+=1;
            if(rejection==4) width=0;
            if(rejection==5) mode=std::numeric_limits<float>::infinity();
            if(rejection==6) badParameters.phaseTime=std::numeric_limits<float>::quiet_NaN();
            require(!packWaterReferenceDrawConstants(bad,badParameters,width,1978,mode,packet) &&
                packet==WaterReferenceDrawConstants{},"private reference constant packing rejects missing/nonfinite/noncongruent data transactionally");
        }
        matrices.glClipCaptured=false;
        matrices.glModelViewProjection[0]=std::numeric_limits<float>::quiet_NaN();
        require(matrices.valid() && !matrices.validReferenceClip(),"ordinary water requires no optional GL matrix");
        std::cout<<"[PASS] Water original GL clip reference: optional provenance, exact native matrix congruence, unchanged 60-word ABI and fail-closed private packing"<<std::endl;
    }
    {
        WaterProductionTermObservation production;
        production.complete=true;
        production.waves[3][3]=1; production.waves[4][3]=5;
        production.refraction[3]={-2,1,1,1};
        WaterTermPairError pair;
        const auto measured=production.terms.clamped();
        const bool replayMatched=compareWaterTermPair(production,production.terms,measured,.0005f,pair);
        require(replayMatched && waterUvProbeAdmission(replayMatched,production,0)==WaterUvProbeAdmission::Ready &&
            waterUvProbeAdmission(replayMatched,production,16)==WaterUvProbeAdmission::Ready &&
            waterUvProbeAdmission(replayMatched,production,17)==WaterUvProbeAdmission::Capacity,
            "UV probes preserve original replay gate and all 17 bounded worst-first slots");
        // Valid original color does not imply valid independent light factors.
        production.directFactors={1,1,1,1};
        WaterDirectFactorError factors;
        WaterHighlightError highlight;
        require(!compareWaterDirectFactors(production,production.terms,{0,0,0,1},factors) &&
            !compareWaterHighlight(production,{0,0,0,0},{0,0,0,1},highlight) &&
            waterUvProbeAdmission(replayMatched,production,0)==WaterUvProbeAdmission::Ready,
            "rejected light factors/highlight do not suppress valid original replay UV/refraction evidence");
        require(waterUvProbeAdmission(false,production,0)==WaterUvProbeAdmission::ReplayRejected,
            "color-inconsistent original replay cannot enter UV probes");
        auto bad=production; bad.complete=false;
        require(waterUvProbeAdmission(true,bad,0)==WaterUvProbeAdmission::ReplayRejected,
            "incomplete replay cannot enter UV probes even with a stale caller match");
        bad=production; bad.waves[4][3]=4;
        require(waterUvProbeAdmission(true,bad,0)==WaterUvProbeAdmission::InvalidWaves,
            "invalid wave packet is independently rejected at UV admission");
        bad=production; bad.refraction[3][3]=0;
        require(waterUvProbeAdmission(true,bad,0)==WaterUvProbeAdmission::InvalidRefraction,
            "unset refraction branch is independently rejected at UV admission");
        auto glWaves=production.waves,nativeWaves=glWaves;
        WaterRefractionPacket gl=production.refraction;
        gl[0]={.5f,.5f,.625f,.375f}; gl[1]={.625f,.375f,.625f,.375f};
        auto native=gl;
        const float step=std::ldexp(1.f,-23);
        native[0][1]+=step; native[0][3]+=step; native[1][1]+=step; native[1][3]+=step;
        WaterUvTrace trace;
        require(makeWaterUvTrace(glWaves,nativeWaves,gl,native,3841,1978,trace) &&
            trace.referenceDeltaTexels[1]==double(step)*1978 && trace.clampedOffsetDeltaTexels[1]==0 &&
            trace.fadeOffsetDeltaTexels[1]==0 && trace.blendedWaveDelta==std::array<double,3>{},
            "reference-only displacement is separated even when every sampled wave is identical");
        native=gl; native[0][3]-=step; native[1][1]-=step; native[1][3]-=step;
        nativeWaves[3][0]=.25f;
        require(makeWaterUvTrace(glWaves,nativeWaves,gl,native,3841,1978,trace) &&
            trace.referenceDeltaTexels==std::array<double,2>{} &&
            trace.clampedOffsetDeltaTexels[1]==-double(step)*1978 &&
            trace.blendedWaveDelta[0]==.05 && trace.clampedWarpDeltaTexels==trace.clampedOffsetDeltaTexels,
            "offset-only displacement and signed weighted-wave signal are independently observable");
        native[0][1]+=step; native[3][3]=2; native[1][2]=native[0][0]; native[1][3]=native[0][1];
        native[3][1]=0; nativeWaves[4][3]=7;
        require(makeWaterUvTrace(glWaves,nativeWaves,gl,native,3841,1978,trace) && trace.guardMismatch &&
            trace.referenceDeltaTexels[1]+trace.clampedOffsetDeltaTexels[1]==trace.clampedWarpDeltaTexels[1] &&
            trace.referenceDeltaTexels[1]+trace.fadeOffsetDeltaTexels[1]==trace.fadeWarpDeltaTexels[1] &&
            trace.finalDeltaTexels[1]!=trace.fadeWarpDeltaTexels[1] && trace.distanceDelta==2 && trace.fadeDelta==-1,
            "trace separates fade/clamped offsets and final guard fallback without attributing arithmetic to sampling");
        for(unsigned rejection=0;rejection<6;++rejection) {
            auto badWaves=nativeWaves; auto badRefraction=native;
            unsigned width=3841,height=1978;
            if(rejection==0) width=0;
            if(rejection==1) height=0;
            if(rejection==2) badWaves[0][0]=std::numeric_limits<float>::quiet_NaN();
            if(rejection==3) badWaves[4][3]=4;
            if(rejection==4) badRefraction[3][3]=0;
            if(rejection==5) badRefraction[0][1]=std::numeric_limits<float>::infinity();
            require(!makeWaterUvTrace(glWaves,badWaves,gl,badRefraction,width,height,trace) &&
                trace.referenceDeltaTexels==std::array<double,2>{} && trace.distanceDelta==0 && !trace.guardMismatch,
                "UV trace rejects invalid extents/nonfinite/unset packets transactionally");
        }
        std::cout<<"[PASS] Water UV trace: light-independent bounded admission, mandatory original color replay, literal reference/offset/fade/guard split and transactional rejection"<<std::endl;
    }
    {
        WaterWavePathInputs input;
        input.width=3841; input.height=1978; input.refScale=.02f;
        input.originalRasterColorAccepted=input.freshCoordinateColorAccepted=true;
        input.glWaves[4][3]=input.nativeWaves[4][3]=5;
        input.glCoordinates[0][2]=input.nativeCoordinates[0][2]=1;
        input.glCoordinates[2][3]=input.nativeCoordinates[2][3]=2;
        input.glCoordinates[4][2]=input.nativeCoordinates[4][2]=1;
        for(unsigned wave=0;wave<3;++wave) {
            input.glAtGL[wave][3]=input.nativeAtGL[wave][3]=1;
            input.glAtNative[wave][3]=input.nativeAtNative[wave][3]=1;
        }
        WaterWavePathTrace trace;
        require(makeWaterWavePathTrace(input,trace) && trace.apiAtGLExact && trace.apiAtNativeExact &&
            trace.glLiteralMatchesImplicit && trace.nativeLiteralMatchesImplicit &&
            trace.observedUnclampedTexels==std::array<double,2>{},"identical admitted wave path retains exact controls");
        // Distinct signed contributions; none may disappear into an API/LOD
        // agreement flag. Texture-zero sampling is paired only at zero blend.
        input.glAtGL[1][0]=.125f; input.nativeAtGL[1][0]=.25f;
        input.glAtNative[1][0]=.5f; input.nativeAtNative[1][0]=.375f;
        input.nativeWaves[3][0]=.625f; input.nativeCoordinates[2][0]=.125f;
        require(makeWaterWavePathTrace(input,trace) && !trace.apiAtGLExact && !trace.apiAtNativeExact &&
            !trace.glLiteralMatchesImplicit && !trace.nativeLiteralMatchesImplicit &&
            trace.uv[1][0]==.125 && trace.api[1][0]==.125 && trace.glLiteralResidual[1][0]==.125 &&
            trace.nativeImplicitResidual[1][0]==.25 && std::abs(trace.weightedClosureResidual[0])<1e-15 &&
            trace.waveArithmeticResidual[0]==0,"UV/API/GL-literal/native-implicit residuals close without conflation");
        input.nativeCoordinates[2][3]=4;
        input.nativeCoordinates[1][2]=.125f; input.nativeCoordinates[3][2]=.25f;
        input.nativeCoordinates[4][0]=.5f;
        require(makeWaterWavePathTrace(input,trace) && trace.waveOffsetTexels[0]>0 &&
            trace.distanceOffsetTexels[0]<0 && trace.offsetArithmeticTexels[0]>0 &&
            trace.referenceTexels[0]==.125*3841 && trace.additionArithmeticTexels[0]==.125*3841 &&
            std::abs(trace.referenceTexels[0]+trace.waveOffsetTexels[0]+trace.distanceOffsetTexels[0]+
                trace.offsetArithmeticTexels[0]+trace.additionArithmeticTexels[0]-trace.observedUnclampedTexels[0])<1e-10,
            "unclamped offset trace separates wave, distance, offset arithmetic and addition arithmetic");
        // Recorded frame32841 remaining maximum: explicit native-UV samples
        // reproduce the implicit differences; blend/reorder residual remains
        // a separate observational quantity, never rounded away by admission.
        auto recorded=input;
        const float glNormals[3][3]={{.0233615637f,-.081864655f,.939482689f},
            {-.0171358585f,-.0232394934f,.906797886f},{.0314793587f,-.0298924446f,.934233665f}};
        const float nativeNormals[3][3]={{.0233615637f,-.081864655f,.939482689f},
            {-.0170748234f,-.0231479406f,.906767368f},{.0316929817f,-.0312047005f,.934020042f}};
        for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c) {
            recorded.glWaves[wave+2][c]=recorded.glAtGL[wave][c]=recorded.nativeAtGL[wave][c]=glNormals[wave][c];
            recorded.nativeWaves[wave+2][c]=recorded.glAtNative[wave][c]=recorded.nativeAtNative[wave][c]=nativeNormals[wave][c];
        }
        recorded.glCoordinates[2]={.0176974181f,-.0545479618f,.931371033f,5.2943387f};
        recorded.nativeCoordinates[2]={.0177737121f,-.0549233258f,.931300819f,5.29433918f};
        recorded.glCoordinates[0]={17.9199677f,4.70696735f,19.3599415f,28.0300255f};
        recorded.nativeCoordinates[0]={17.9199677f,4.70697117f,19.3599434f,28.0300274f};
        recorded.glCoordinates[1]={.925620914f,.243129209f,.962810457f,.621564627f};
        recorded.nativeCoordinates[1]={.925620854f,.243129387f,.962810397f,.621564686f};
        recorded.glCoordinates[3]={.00106184511f,-.00327287754f,.000401124766f,-.00123636879f};
        recorded.nativeCoordinates[3]={.00106642279f,-.00329539925f,.00040285397f,-.00124487653f};
        recorded.glCoordinates[4]={.963211596f,.620328248f,1,0};
        recorded.nativeCoordinates[4]={.963213265f,.620319784f,1,0};
        require(makeWaterWavePathTrace(recorded,trace) && trace.apiAtGLExact && trace.apiAtNativeExact &&
            trace.glLiteralMatchesImplicit && trace.nativeLiteralMatchesImplicit && trace.weightedApi==std::array<double,3>{} &&
            trace.weightedGlResidual==std::array<double,3>{} && trace.weightedNativeResidual==std::array<double,3>{} &&
            std::abs(trace.weightedUv[1]+.0003753662109375)<1e-12 &&
            std::abs(trace.waveArithmeticResidual[1])<1e-8 &&
            std::abs(trace.waveOffsetTexels[1])>1000*std::abs(trace.distanceOffsetTexels[1]) &&
            std::abs(trace.offsetArithmeticTexels[1])<1e-6 &&
            trace.observedUnclampedTexels[1]==-.016741514205932617,
            "recorded residual maximum attributes decoded wave difference to shared-LOD UV change with bounded arithmetic residuals");
        std::cout<<"[INFO] Water wave path recorded32841 weightedUvY="<<trace.weightedUv[1]
            <<" waveArithmeticResidualY="<<trace.waveArithmeticResidual[1]
            <<" waveOffsetTexelsY="<<trace.waveOffsetTexels[1]
            <<" distanceOffsetTexelsY="<<trace.distanceOffsetTexels[1]
            <<" offsetArithmeticTexelsY="<<trace.offsetArithmeticTexels[1]
            <<" additionArithmeticTexelsY="<<trace.additionArithmeticTexels[1]<<std::endl;
        for(unsigned rejection=0;rejection<12;++rejection) {
            auto bad=recorded;
            if(rejection==0) bad.originalRasterColorAccepted=false;
            if(rejection==1) bad.freshCoordinateColorAccepted=false;
            if(rejection==2) bad.blendFactor=.001f;
            if(rejection==3) bad.blendFactor=std::numeric_limits<float>::quiet_NaN();
            if(rejection==4) bad.width=0;
            if(rejection==5) bad.height=4097;
            if(rejection==6) bad.refScale=std::numeric_limits<float>::infinity();
            if(rejection==7) bad.glAtGL[0][3]=0;
            if(rejection==8) bad.nativeAtGL[0][0]=std::numeric_limits<float>::quiet_NaN();
            if(rejection==9) bad.glAtNative[0][3]=0;
            if(rejection==10) bad.nativeWaves[4][3]=4;
            if(rejection==11) bad.nativeCoordinates[4][3]=1;
            require(!makeWaterWavePathTrace(bad,trace) && !trace.apiAtGLExact &&
                trace.weightedUv==std::array<double,3>{} && trace.observedUnclampedTexels==std::array<double,2>{},
                "wave path rejects unsupported blend, missing gates, extent and invalid packets transactionally");
        }
        std::cout<<"[PASS] Water wave path: color-gated bidirectional literal controls, signed sampling/arithmetic decomposition, recorded32841 and transactional rejection"<<std::endl;
    }
    {
        WaterRefractionPacket stages{}; stages[3]={-2,1,1,1};
        stages[0]={-.125f,1.125f,.25f,.75f}; stages[1]={1.f,-1.f,0,0};
        WaterSceneSampler sampler; sampler.u=sampler.v=WaterSceneAddress::Repeat;
        WaterDepthInputs inputs{};
        require(makeWaterDepthInputs(stages,8,4,sampler,inputs) &&
            inputs[0]==std::array<float,4>{-.125f,1.125f,7,0} &&
            inputs[1]==std::array<float,4>{.25f,.75f,2,3} &&
            inputs[2]==std::array<float,4>{1,-1,0,0},"literal depth UV and repeat texels including negative/boundary controls");
        sampler.u=sampler.v=WaterSceneAddress::Clamp;
        require(makeWaterDepthInputs(stages,8,4,sampler,inputs) && inputs[0][2]==0 && inputs[0][3]==3 &&
            inputs[2][2]==7 && inputs[2][3]==0,"clamped depth canonical texel");
        sampler.u=sampler.v=WaterSceneAddress::Mirror;
        require(makeWaterDepthInputs(stages,8,4,sampler,inputs) && inputs[0][2]==1 && inputs[0][3]==3 &&
            inputs[2][2]==7 && inputs[2][3]==3,"mirrored depth texel including negative UV");
        auto bad=inputs; bad[0][2]=.5f;
        require(!validWaterDepthInputs(bad,8,4),"depth fetch rejects fractional texel");
        bad=inputs; bad[0][2]=8;
        require(!validWaterDepthInputs(bad,8,4) && !validWaterDepthInputs(inputs,0,4) &&
            !validWaterDepthInputs(inputs,4097,4),"depth fetch rejects outside source and unsupported extent");
        stages[0][0]=std::numeric_limits<float>::infinity();
        require(!makeWaterDepthInputs(stages,8,4,sampler,inputs) && inputs==WaterDepthInputs{},
            "nonfinite depth UV clears control transactionally");
        WaterDepthSamples samples{}; for(auto& p:samples) p={.5f,.75f,0,1};
        require(validWaterDepthSamples(samples),"depth results carry independent sample/fetch and coverage");
        WaterLiteralDepthObservation literal;
        literal.width=8; literal.height=4; literal.format=0x81a6;
        literal.sampler=sampler; literal.samples=samples;
        stages[0]={.1f,.2f,.3f,.4f};
        require(makeWaterDepthInputs(stages,8,4,sampler,literal.inputs) && !literal.valid(),
            "literal depth request is not a completed observation");
        literal.complete=true; require(literal.valid(),"complete reverse-input depth observation validates inputs and outputs");
        auto invalidLiteral=literal; invalidLiteral.format=0;
        require(!invalidLiteral.valid(),"literal depth observation rejects absent source format");
        invalidLiteral=literal; invalidLiteral.samples[0][3]=0;
        require(!invalidLiteral.valid(),"literal depth observation rejects missing coverage");
        invalidLiteral=literal; invalidLiteral.width=0;
        require(!invalidLiteral.valid(),"literal depth observation rejects mismatched extent");
        samples[1][3]=0; require(!validWaterDepthSamples(samples),"unset depth result is not agreement");
        samples[1]={1.1f,.5f,0,1}; require(!validWaterDepthSamples(samples),"out-of-domain depth result rejects");
        std::cout<<"[PASS] Water literal depth controls: reference/warp UV, repeat/clamp/mirror texels, bounds and coverage rejection"<<std::endl;
    }
    {
        WaterRefractionPacket gl{}; gl[3]={-2,.5f,.75f,1};
        auto native=gl; native[1][0]=.125f; native[2][3]=-3; native[3][3]=2;
        WaterRefractionError error;
        require(compareWaterRefraction(gl,native,error) && error.delta[1][0]==.125f &&
            error.delta[2][3]==-3 && error.guardMismatch,
            "refraction packet keeps signed coordinates/depth/Z and categorical guard divergence");
        for(unsigned invalid=0;invalid<5;++invalid) {
            auto bad=native;
            if(invalid==0) bad[3][3]=0;
            if(invalid==1) bad[2][0]=1.1f;
            if(invalid==2) bad[3][1]=-1;
            if(invalid==3) bad[3][2]=1.1f;
            if(invalid==4) bad[4][1]=std::numeric_limits<float>::infinity();
            require(!compareWaterRefraction(gl,bad,error) && error.delta==WaterRefractionPacket{} && !error.guardMismatch,
                "unset/nonfinite/out-of-domain refraction rejects transactionally");
        }
        gl[0][0]=-std::numeric_limits<float>::max(); native=gl;
        native[0][0]=std::numeric_limits<float>::max();
        require(!compareWaterRefraction(gl,native,error) && error.delta==WaterRefractionPacket{},
            "finite input subtraction overflow does not publish refraction agreement");
        std::cout<<"[PASS] Water refraction packets: signed stage/depth inputs, actual guard marker and transactional domain/overflow rejection"<<std::endl;
    }
    {
        WaterGuardControl control{702,1780,-124.788475f};
        require(control.valid(3841,1978) && !control.valid(702,1978) && !control.valid(3841,1780) &&
            !control.valid(0,0),"literal guard control requires a finite in-bounds bottom-left pixel");
        control.waterZ=std::numeric_limits<float>::quiet_NaN();
        require(!control.valid(3841,1978),"literal guard control rejects nonfinite Z");
        WaterRefractionPacket baseline{};
        baseline[2]={{.998459756f,-61.f,.998459756f,-61.0595703125f}};
        baseline[3]={{-61.109481811523438f,.4f,1,1}};
        auto candidate=baseline;
        candidate[3][0]=-61.110195159912109f; candidate[3][3]=2;
        require(waterGuardControlInputsUnchanged(baseline,candidate,candidate[3][0]),
            "frame22811 equal-warp-Z boundary crosses only when GL water Z is substituted");
        for(unsigned slot=0;slot<20;++slot) {
            // Exclude post-guard UVs/dispersion and the substituted Z/marker.
            const unsigned plane=slot/4,c=slot%4;
            if(plane==4 || (plane==1 && c>=2) || (plane==3 && (c==0 || c==3))) continue;
            auto bad=candidate; bad[plane][c]=std::nextafter(bad[plane][c],INFINITY);
            require(!waterGuardControlInputsUnchanged(baseline,bad,candidate[3][0]),
                "one-ULP pre-guard coordinate/depth/fade/mask drift rejects the control");
        }
        candidate[3][0]=baseline[2][3]-.05f; candidate[3][3]=1;
        require(waterGuardControlInputsUnchanged(baseline,candidate,candidate[3][0]),
            "exact guard boundary retains warp with original strict less-than");
        candidate[3][3]=2;
        require(!waterGuardControlInputsUnchanged(baseline,candidate,candidate[3][0]),
            "incorrect marker does not count as guard agreement");
        std::cout<<"[PASS] Single-pixel guard control: observed equal-depth boundary, exact pre-guard bits, original epsilon, strict equality and invalid-input rejection"<<std::endl;
    }
    {
        WaterRefractionPacket baseline{};
        baseline[2]={{.994561076f,-18.0634804f,.994536579f,-17.9838619f}};
        baseline[3]={{-18.0337524f,1,1,1}};
        auto candidate=baseline; candidate[2][3]=-17.9837074f; candidate[3][3]=2;
        require(waterWarpGuardControlInputsUnchanged(baseline,candidate,candidate[2][3]),
            "frame40252 equal-fetched-depth boundary crosses with only observed GL warped Z");
        require(waterWarpFoldedInputsUnchanged(baseline,candidate),
            "independent warp-folded arithmetic is subject to the same strict non-target input gate");
        require(!waterGuardControlInputsUnchanged(baseline,candidate,baseline[3][0]),
            "warped-Z-only swap cannot pass the separate water-Z-only gate");
        for(unsigned slot=0;slot<20;++slot) {
            const unsigned plane=slot/4,c=slot%4;
            if(plane==4 || (plane==1 && c>=2) || (plane==2 && c==3) || (plane==3 && c==3)) continue;
            auto bad=candidate; bad[plane][c]=std::nextafter(bad[plane][c],INFINITY);
            require(!waterWarpGuardControlInputsUnchanged(baseline,bad,candidate[2][3]),
                "warped-Z-only rejects every one-ULP non-target pre-guard drift including water Z");
        }
        candidate[3][0]=candidate[2][3]-.05f; baseline[3][0]=candidate[3][0]; candidate[3][3]=1;
        require(waterWarpGuardControlInputsUnchanged(baseline,candidate,candidate[2][3]),
            "warp-Z control preserves original strict boundary equality");
        candidate[3][3]=2;
        require(!waterWarpGuardControlInputsUnchanged(baseline,candidate,candidate[2][3]) &&
            !waterWarpGuardControlInputsUnchanged(baseline,baseline,std::numeric_limits<float>::infinity()),
            "warp-Z control rejects wrong marker and nonfinite literal");
        std::cout<<"[PASS] Warped-scene-Z guard control: frame40252, strict equality and exact non-target inputs"<<std::endl;
    }
    {
        WaterWavePacket gl{}; gl[3][3]=.5f; gl[4][3]=5;
        auto native=gl; native[0][2]=.25f; native[1][3]=2; native[2][1]=-.1f;
        native[3][3]=.7f; native[4][3]=7;
        WaterWaveError error;
        require(compareWaterWaves(gl,native,error) && error.uv[2]==.25f &&
            error.view[1]==2 && error.waves[1]==-.1f && std::abs(error.vdu-.2f)<1e-6f &&
            error.distance==2,"wave packets retain signed UV, sampled wave, view and flattening deltas");
        native[1][0]=std::numeric_limits<float>::infinity();
        require(!compareWaterWaves(gl,native,error) && error.distance==0,
            "nonfinite wave packet is rejected transactionally");
        native=gl; native[3][3]=1.1f;
        require(!compareWaterWaves(gl,native,error),"wave flattening factor is bounded");
        native=gl; native[4][3]=4;
        require(!compareWaterWaves(gl,native,error),"wave distance retains production floor");
        WaterSamplingPacket glSampling{}; glSampling[4][2]=1;
        glSampling[3]={0,-3,2.5f,2.5f}; glSampling[4][0]=1; glSampling[4][1]=1;
        auto nativeSampling=glSampling;
        nativeSampling[1][3]=-.125f; nativeSampling[3][1]=-2; nativeSampling[4][0]=1.25f;
        WaterSamplingError samplingError;
        require(compareWaterSampling(glSampling,nativeSampling,samplingError) &&
            samplingError.derivatives[7]==-.125f && samplingError.queries[1]==1 &&
            samplingError.queries[4]==.25f,"sampling packet preserves signed derivatives and unclamped negative LOD");
        nativeSampling[4][2]=0;
        require(!compareWaterSampling(glSampling,nativeSampling,samplingError) && samplingError.queries[4]==0,
            "unset sampling marker is rejected transactionally");
        nativeSampling=glSampling; nativeSampling[3][1]=std::numeric_limits<float>::infinity();
        require(!compareWaterSampling(glSampling,nativeSampling,samplingError),
            "undefined/nonfinite LOD is not interpreted as mip agreement");
        gl[0]={-.25f,1.25f,.375f,.625f}; gl[1][0]=2; gl[1][1]=-3;
        WaterExplicitInputs explicitInputs{};
        require(makeWaterExplicitInputs(gl,glSampling,explicitInputs) &&
            explicitInputs[0]==std::array<float,4>{-.25f,1.25f,-3,1} &&
            explicitInputs[1]==std::array<float,4>{.375f,.625f,2.5f,1} &&
            explicitInputs[2]==std::array<float,4>{2,-3,1,1},
            "literal control retains all UVs, unclamped LOD and explicit validity marker");
        auto reverseWaves=gl; reverseWaves[1][0]=std::nextafter(2.f,3.f);
        require(makeWaterReverseNormalInputs(reverseWaves,glSampling,explicitInputs) &&
            explicitInputs[2][0]==reverseWaves[1][0] && explicitInputs[2][2]==glSampling[4][1],
            "reverse normal control retains native UV bits but shares original GL requested LOD");
        auto nativeLodSampling=glSampling;
        nativeLodSampling[3]={0,-3.078125f,1.2890625f,1.2890625f};
        nativeLodSampling[4]={0,-.87890625f,1,0};
        WaterExplicitInputs priorNativeInputs{};
        require(makeWaterReverseNormalInputs(reverseWaves,glSampling,priorNativeInputs) &&
            makeWaterNativeLodNormalInputs(reverseWaves,nativeLodSampling,explicitInputs) &&
            explicitInputs[0][2]==-3.078125f && explicitInputs[1][2]==1.2890625f &&
            explicitInputs[2][2]==-.87890625f,"native-query control preserves fractional and negative UNCLAMPED LOD, not clamped query");
        for(unsigned wave=0;wave<3;++wave)
            require(explicitInputs[wave][0]==priorNativeInputs[wave][0] && explicitInputs[wave][1]==priorNativeInputs[wave][1] &&
                explicitInputs[wave][3]==priorNativeInputs[wave][3],"native-query control changes only LOD, retaining UV and validity bits");
        auto invalidNativeSampling=nativeLodSampling; invalidNativeSampling[4][2]=0;
        require(!makeWaterNativeLodNormalInputs(reverseWaves,invalidNativeSampling,explicitInputs) && explicitInputs==WaterExplicitInputs{},
            "native-query control rejects missing sampling marker transactionally");
        invalidNativeSampling=nativeLodSampling; invalidNativeSampling[3][3]=std::numeric_limits<float>::infinity();
        require(!makeWaterNativeLodNormalInputs(reverseWaves,invalidNativeSampling,explicitInputs) && explicitInputs==WaterExplicitInputs{},
            "native-query control rejects nonfinite requested mip transactionally");
        WaterExplicitSamples previous{},atNativeGL{},atNativeD3D{};
        for(unsigned wave=0;wave<3;++wave) previous[wave][3]=atNativeGL[wave][3]=atNativeD3D[wave][3]=1;
        auto implicitWaves=gl;
        implicitWaves[3][0]=atNativeGL[1][0]=atNativeD3D[1][0]=-.000396728515625f;
        implicitWaves[3][1]=atNativeGL[1][1]=atNativeD3D[1][1]=.000152587890625f;
        implicitWaves[3][2]=atNativeGL[1][2]=atNativeD3D[1][2]=-.000030517578125f;
        WaterNormalLodTrace lodTrace;
        require(makeWaterNormalLodTrace(previous,atNativeGL,atNativeD3D,implicitWaves,lodTrace) &&
            lodTrace.apiExact && lodTrace.nativeLiteralMatchesImplicit &&
            lodTrace.lodShift[1][0]==-.000396728515625 &&
            lodTrace.weightedRemainingResidual==std::array<double,3>{} && lodTrace.closureResidual==std::array<double,3>{},
            "native LOD trace can close recorded21028-shaped residual without inferring hardware footprint parity");
        atNativeD3D[1][0]=.125f; implicitWaves[3][0]=.25f;
        require(makeWaterNormalLodTrace(previous,atNativeGL,atNativeD3D,implicitWaves,lodTrace) &&
            !lodTrace.apiExact && !lodTrace.nativeLiteralMatchesImplicit &&
            lodTrace.lodShift[1][0]==.125 && lodTrace.remainingImplicitResidual[1][0]==.125 &&
            std::abs(lodTrace.closureResidual[0])<1e-15,"remaining implicit residual and API mismatch stay separate from LOD shift");
        atNativeGL[0][3]=0;
        require(!makeWaterNormalLodTrace(previous,atNativeGL,atNativeD3D,implicitWaves,lodTrace) &&
            !lodTrace.apiExact && lodTrace.weightedLodShift==std::array<double,3>{},"invalid literal LOD packet clears trace transactionally");
        std::cout<<"[PASS] Water native-query LOD control: exact UV retention, unclamped mip provenance, signed LOD/residual/API split and transactional rejection"<<std::endl;
        reverseWaves[3][3]=2;
        require(!makeWaterReverseNormalInputs(reverseWaves,glSampling,explicitInputs) && explicitInputs==WaterExplicitInputs{},
            "reverse normal control rejects invalid native wave metadata transactionally");
        require(makeWaterExplicitInputs(gl,glSampling,explicitInputs),"restore explicit fixture");
        std::array<std::array<float,3>,3> explicitDelta{};
        auto explicitNative=explicitInputs; explicitNative[2][1]+=.125f;
        require(compareWaterExplicitSamples(explicitInputs,explicitNative,explicitDelta) &&
            explicitDelta[2][1]==.125f,"explicit decoded sample comparison retains signed differences");
        explicitNative[2][3]=0;
        require(!compareWaterExplicitSamples(explicitInputs,explicitNative,explicitDelta) &&
            explicitDelta==std::array<std::array<float,3>,3>{},"unset explicit sample clears error transactionally");
        explicitNative=explicitInputs; explicitNative[0][0]=std::numeric_limits<float>::infinity();
        require(!compareWaterExplicitSamples(explicitInputs,explicitNative,explicitDelta),"nonfinite explicit sample rejected");
        nativeSampling=glSampling; nativeSampling[4][1]=std::numeric_limits<float>::quiet_NaN();
        require(!makeWaterExplicitInputs(gl,nativeSampling,explicitInputs) &&
            explicitInputs==WaterExplicitInputs{},"undefined LOD clears literal control transactionally");
        SkyTextureSnapshot texture; texture.resource=1; texture.revision=2;
        texture.filter=SkyTextureFilter::Point; texture.u=texture.v=SkyTextureWrap::Repeat;
        texture.mips={{2,2,{0,0,0,255,255,128,0,255,0,255,128,255,128,0,255,255}}};
        WaterNormalControlSource normalSource;
        require(makeWaterNormalControlSource(texture,normalSource) && normalSource.valid() &&
            normalSource.resource==texture.resource && normalSource.revision==texture.revision &&
            normalSource.extent[0]==std::array<unsigned,2>{2,2},"normal control source retains owned identity and interpretation");
        auto invalidSource=normalSource; invalidSource.levels=15;
        require(!invalidSource.valid(),"normal control source mip count bounded");
        invalidSource=normalSource; invalidSource.resource=std::uint64_t(UINT32_MAX)+1;
        require(!invalidSource.valid(),"normal control rejects non-GL resource identity");
        auto invalidTexture=texture; invalidTexture.revision=0;
        require(!makeWaterNormalControlSource(invalidTexture,normalSource) && !normalSource.resource,
            "invalid normal source clears metadata publication");
        WaterPointSample sample;
        require(sampleWaterPoint(texture,{-.25f,1.25f},sample) &&
            sample.texel==std::array<unsigned,2>{1,0} && sample.wave[0]==1 && sample.wave[2]==-1 &&
            std::abs(sample.wave[1]-(256.f/255-1))<1e-6f && sample.boundaryDistance==.5f,
            "independent point oracle repeats negative UVs, decodes owned bytes and keeps bottom-row orientation");
        require(sampleWaterPoint(texture,{0,.25f},sample) && sample.boundaryDistance==0 &&
            sample.texel[0]==0,"texel boundary is explicitly ambiguous, not certified GPU agreement");
        texture.u=texture.v=SkyTextureWrap::Clamp;
        require(sampleWaterPoint(texture,{-2,3},sample) && sample.texel==std::array<unsigned,2>{0,1},
            "point oracle clamps independently in both axes");
        texture.filter=SkyTextureFilter::Linear;
        require(!sampleWaterPoint(texture,{.5f,.5f},sample),"point oracle never approximates linear filtering");
        texture.filter=SkyTextureFilter::Point; texture.format=SkyTextureFormat::SRGBA8;
        require(!sampleWaterPoint(texture,{.5f,.5f},sample),"point oracle rejects unsupported sRGB decode");
        texture.format=SkyTextureFormat::LinearRGBA8;
        require(!sampleWaterPoint(texture,{std::numeric_limits<float>::quiet_NaN(),0},sample),
            "point oracle rejects invalid coordinates");
        std::cout<<"[PASS] Water wave probes: signed packets, finite/domain rejection, independent point texel/byte/wrap controls and boundary ambiguity"<<std::endl;
    }
    termControl.direct={.1f,.2f,.3f,.5f};
    termControl.reflection={.4f,.8f,1.2f,2.f};
    require(termControl.valid(),"finite native water term packet");
    const auto termColor=termControl.clamped();
    require(std::abs(termColor[0]-.3f)<1e-6f && std::abs(termColor[1]-.6f)<1e-6f &&
        std::abs(termColor[2]-.9f)<1e-6f,"term reconstruction uses fade and Fresnel once");
    termControl.reflection[3]=7.f;
    require(termControl.clamped()==termColor,"reflected contribution already includes radiance factor");
    termControl.refraction[3]=0;
    require(termControl.clamped()[0]==.2f,"zero fade preserves raw refraction");
    termControl.refraction[3]=1;
    require(std::abs(termControl.preClamp()[2]-1.8f)<1e-6f && termControl.clamped()[2]==1.f,
        "native term reconstruction distinguishes HDR pre-clamp from output clamp");
    termControl.direct[3]=1.1f;
    require(!termControl.valid(),"term packet rejects invalid Fresnel");
    termControl.direct[3]=.5f; termControl.refraction[3]=-1;
    require(!termControl.valid(),"term packet rejects invalid fade");
    termControl.refraction[3]=1; termControl.reflection[0]=std::numeric_limits<float>::infinity();
    require(!termControl.valid(),"term packet rejects nonfinite contribution");
    termControl.reflection[0]=std::numeric_limits<float>::max();
    termControl.direct[0]=std::numeric_limits<float>::max();
    require(!termControl.valid(),"term packet rejects overflowing reconstruction");
    std::cout<<"[PASS] Native water term reconstruction: independent fade/Fresnel oracle, pre-clamp HDR, no double weighting and finite/domain rejection"<<std::endl;
    std::array<WaterVertex,4> vertices{};
    vertices[0].position={{-1.f,-1.f,0.f}};
    vertices[1].position={{-1.f, 1.f,0.f}};
    vertices[2].position={{ 1.f,-1.f,0.f}};
    vertices[3].position={{ 1.f, 1.f,0.f}};
    for(auto& vertex:vertices) vertex.normal={{0,0,1}};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot texture; texture.resource=51; texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::LinearRGBA8; texture.u=texture.v=SkyTextureWrap::Repeat;
    texture.filter=SkyTextureFilter::Trilinear; texture.lastMip=0;
    texture.mips={{1,1,{128,128,255,255}}}; texture.revision=skyTextureContentRevision(texture);
    WaterDrawSource sources[2];
    for(unsigned draw=0;draw<2;++draw)
    {
        sources[draw].resource=61+draw; sources[draw].revision=71+draw;
        sources[draw].vertices=vertices.data(); sources[draw].vertexCount=vertices.size();
        sources[draw].indices=indices.data(); sources[draw].indexCount=indices.size();
        sources[draw].edge=draw==1;
    }
    WaterParameters parameters; parameters.transparent=true; parameters.exposure=1.f;
    WaterParameters productionParameters=parameters; productionParameters.productionOptics=true;
    require(productionParameters.valid(),"production water optics accepts above-water transparency");
    for(const auto precision:{WaterColorPrecision::UNorm8,WaterColorPrecision::Float16,WaterColorPrecision::Float32})
    {
        productionParameters.comparisonColorPrecision=precision;
        require(productionParameters.valid(),"production optics accepts captured comparison precision");
        auto noOptics=productionParameters; noOptics.productionOptics=false;
        require(!noOptics.valid(),"comparison precision cannot change non-comparison water");
    }
    productionParameters.comparisonColorPrecision=static_cast<WaterColorPrecision>(99);
    require(!productionParameters.valid(),"water rejects unknown precision enum");
    productionParameters.comparisonColorPrecision=WaterColorPrecision::Unspecified;
    require(waterColorPrecisionFromGL(0x8058)==WaterColorPrecision::UNorm8 &&
        waterColorPrecisionFromGL(0x881a)==WaterColorPrecision::Float16 &&
        waterColorPrecisionFromGL(0x8814)==WaterColorPrecision::Float32 &&
        waterColorPrecisionFromGL(0x8c43)==WaterColorPrecision::Unspecified &&
        waterColorPrecisionFromGL(0x1908)==WaterColorPrecision::Unspecified &&
        waterColorPrecisionFromGL(0)==WaterColorPrecision::Unspecified,
        "water precision admits sized linear RGBA only, rejects sRGB/unsized/unknown");
    WaterColorReference reference; reference.frame=reference.framebuffer=reference.texture=1;
    reference.width=reference.height=1; reference.color={.25f,.5f,.75f,1.f};
    require(!reference.valid(),"water reference requires a supported observed attachment format");
    reference.internalFormat=0x881a;
    require(reference.valid(),"water reference retains observed FP16 attachment format");
    std::cout<<"[PASS] Native water comparison precision: captured linear RGBA8/16F/32F formats and fail-closed reference/gate validation"<<std::endl;
    productionParameters.underwater=true;
    require(!productionParameters.valid(),"production water optics rejects unsupported underwater path");
    productionParameters.underwater=false; productionParameters.transparent=false;
    require(!productionParameters.valid(),"production water optics rejects opaque-water path");
    WaterSnapshot snapshot;
    require(snapshot.capture({81,82,83,84},sources,2,&texture,1,parameters)==
        WaterCheck::Ready && snapshot.ready() && snapshot.draws().size()==2 &&
        snapshot.vertices().size()==8 && snapshot.indices().size()==12 &&
        snapshot.normalTextures().size()==1 && !snapshot.draws()[0].edge &&
        snapshot.draws()[1].edge,"native water deep geometry, state and normal ownership");
    parameters.phaseTime=std::numeric_limits<float>::infinity();
    require(snapshot.capture({81,82,83,84},sources,2,&texture,1,parameters)==
        WaterCheck::InvalidData && !snapshot.ready(),
        "native water failure clears prior publication");
    WaterSceneInputSnapshot scene;
    std::vector<float> color(4*3*2,.25f),depth(3*2,.75f),exclusion(3*2,1.f);
    require(scene.capture(91,92,3,2,color,depth,exclusion)==WaterSceneCheck::Ready &&
        scene.ready() && scene.color().size()==24 && scene.depth().size()==6 &&
        scene.exclusion().size()==6,"native water owns exact color, depth and exclusion planes");
    depth[0]=2.f;
    require(scene.capture(91,92,3,2,color,depth,exclusion)==WaterSceneCheck::InvalidData &&
        !scene.ready(),"native water scene failure clears prior publication");
    std::array<WaterShadowCascade,4> shadowCascades{};
    for(std::size_t cascade=0;cascade<shadowCascades.size();++cascade)
    {
        shadowCascades[cascade].width=2; shadowCascades[cascade].height=2;
        shadowCascades[cascade].depth.assign(4,.25f+.1f*static_cast<float>(cascade));
    }
    std::array<std::array<float,16>,4> shadowMatrices{};
    for(auto& matrix:shadowMatrices)
        matrix={{1.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f,
            0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f}};
    const std::array<float,16> shadowProjection{{1.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f,
        0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f}};
    WaterShadowSnapshot shadows;
    require(shadows.capture(93,94,std::move(shadowCascades),shadowMatrices,
        {{8.f,32.f,96.f,256.f}},{{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{2.f,2.f}},
        .001f,.002f,true,true,false,1.25f,shadowProjection,shadowProjection)==
        WaterShadowCheck::Ready &&
        shadows.ready() && shadows.valueCount()==16 && shadows.contentHash()!=0 &&
        shadows.contactShadows() && !shadows.replaceShadows(),
        "native water owns four directional-shadow cascades and exact controls");
    shadowCascades={};
    for(auto& cascade:shadowCascades)
    {
        cascade.width=1; cascade.height=1; cascade.depth={.5f};
    }
    shadowCascades[2].depth[0]=2.f;
    require(shadows.capture(93,94,std::move(shadowCascades),shadowMatrices,
        {{8.f,32.f,96.f,256.f}},{{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{1.f,1.f}},
        .001f,.002f,true,true,false,1.f,shadowProjection,shadowProjection)==
        WaterShadowCheck::InvalidData && !shadows.ready(),
        "native water shadow failure clears prior publication");
    TerrainLightingParameters lighting;
    WaterReflectionPolicy policy;
    policy.enabled=true; policy.radianceAvailable=true; policy.irradianceAvailable=true;
    policy.autoAdjustLegacy=true; policy.level=3; policy.detail=2; policy.resolution=128;
    policy.configuredCapacity=256; policy.activeMaps=7; policy.ambiance=.6f;
    policy.maxProbeLod=6.f; policy.maxLocalLightAmbiance=8.f;
    WaterLightingSnapshot waterLighting;
    require(waterLighting.capture(101,102,lighting,policy)==WaterLightingCheck::Ready &&
        waterLighting.ready() && waterLighting.contentHash()!=0 &&
        waterLighting.policy().activeMaps==7 && waterLighting.lighting().preExposure==1.f,
        "native water owns bounded atmospheric lighting and reflection policy metadata");
    policy.maxProbeLod=std::numeric_limits<float>::infinity();
    require(waterLighting.capture(101,102,lighting,policy)==WaterLightingCheck::InvalidData &&
        !waterLighting.ready(),"native water lighting failure clears prior publication");
    policy.maxProbeLod=6.f;
    WaterAtmosphereParameters productionAtmosphere; productionAtmosphere.distanceMultiplier=.7f;
    require(waterLighting.capture(101,102,lighting,policy,nullptr,&productionAtmosphere)==
        WaterLightingCheck::Ready && waterLighting.hasProductionAtmosphere() &&
        waterLighting.productionAtmosphere().distanceMultiplier==.7f,
        "production water owns additional active distance multiplier");
    auto atmosphereHash=waterLighting.contentHash();
    productionAtmosphere.distanceMultiplier=1.2f;
    require(waterLighting.capture(101,102,lighting,policy,nullptr,&productionAtmosphere)==
        WaterLightingCheck::Ready && waterLighting.contentHash()!=atmosphereHash,
        "production water distance multiplier participates in content identity");
    productionAtmosphere.distanceMultiplier=std::numeric_limits<float>::quiet_NaN();
    require(waterLighting.capture(101,102,lighting,policy,nullptr,&productionAtmosphere)==
        WaterLightingCheck::InvalidData && !waterLighting.ready() && !waterLighting.hasProductionAtmosphere(),
        "invalid production atmosphere clears prior publication");
    productionAtmosphere.distanceMultiplier=-1.f;
    require(!productionAtmosphere.valid(),"production atmosphere rejects negative distance multiplier");
    require(waterLighting.capture(101,102,lighting,policy)==WaterLightingCheck::Ready &&
        !waterLighting.hasProductionAtmosphere(),"diagnostic packet does not imply production atmosphere ownership");
    WaterParameters directParameters; directParameters.productionLighting=true;
    require(!directParameters.valid(),"production lighting requires production optics");
    directParameters.productionOptics=true;
    require(!directParameters.valid(),"production lighting rejects zero light direction");
    directParameters.lightDirection={{0,0,1}};
    require(directParameters.valid(),"production water lighting bounded source gate");
    directParameters.productionProbeSelection=true; directParameters.productionProbeLevel=3;
    require(directParameters.valid(),"production water probe selection bounded shader permutation");
    directParameters.productionLighting=false;
    require(!directParameters.valid(),"production water probe selection requires production lighting");
    directParameters.productionLighting=true; directParameters.productionProbeLevel=4;
    require(!directParameters.valid(),"production water probe selection rejects unsupported shader level");
    std::vector<WaterProbeMip> probeMips;
    WaterProbeMip probe0; probe0.width=2; probe0.height=2; probe0.rgba.assign(2*2*6*4,.25f);
    WaterProbeMip probe1; probe1.width=1; probe1.height=1; probe1.rgba.assign(1*1*6*4,.5f);
    probeMips.push_back(std::move(probe0)); probeMips.push_back(std::move(probe1));
    WaterProbeSnapshot probe;
    require(probe.capture(111,112,113,258,std::move(probeMips))==WaterProbeCheck::Ready &&
        probe.ready() && probe.mips().size()==2 && probe.valueCount()==120 &&
        probe.contentHash()!=0,"native water owns default radiance cube faces and mip chain");
    std::vector<WaterProbeMip> invalidProbe(1); invalidProbe[0].width=2;
    invalidProbe[0].height=2; invalidProbe[0].rgba.assign(7,.25f);
    require(probe.capture(111,112,113,258,std::move(invalidProbe))==WaterProbeCheck::Limit &&
        !probe.ready(),"native water probe failure clears prior publication");
    WaterProbeCanonicalization canonicalization;
    float nanValue=std::numeric_limits<float>::quiet_NaN();
    float positiveInfinity=std::numeric_limits<float>::infinity();
    float negativeInfinity=-std::numeric_limits<float>::infinity();
    float negativeValue=-1.f;
    canonicalizeWaterProbeValue(nanValue,65024.f,canonicalization);
    canonicalizeWaterProbeValue(positiveInfinity,65024.f,canonicalization);
    canonicalizeWaterProbeValue(negativeInfinity,65024.f,canonicalization);
    canonicalizeWaterProbeValue(negativeValue,65024.f,canonicalization);
    require(nanValue==0.f && positiveInfinity==65024.f && negativeInfinity==0.f &&
        negativeValue==0.f && canonicalization.nanValues==1 &&
        canonicalization.infiniteValues==2 && canonicalization.negativeValues==1 &&
        canonicalization.total()==4,
        "native water probe canonicalizes invalid packed-HDR radiance explicitly");
    std::vector<WaterProbeInfluence> influences(2);
    influences[0].sphere={{0.f,0.f,-10.f,64.f}};
    influences[0].parameters={{1.f,1.f,1.f,-74.f}};
    influences[0].index={{0,0,1,0}}; influences[0].neighbors={1};
    influences[1].box={{1.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f,
        0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f}};
    influences[1].sphere={{1.f,2.f,-12.f,8.f}};
    influences[1].parameters={{.5f,.8f,.75f,-20.f}};
    influences[1].index={{7,-1,0,-1}};
    std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> buckets{};
    buckets.fill(2); buckets[12]=1;
    WaterProbeVolumeSnapshot volumes;
    require(volumes.capture(121,122,123,258,std::move(influences),buckets)==
        WaterProbeVolumeCheck::Ready && volumes.ready() &&
        volumes.influences().size()==2 && volumes.neighborCount()==1 &&
        volumes.contentHash()!=0,
        "native water owns active probe influence volumes, neighbors and depth buckets");
    std::vector<WaterProbeInfluence> invalidInfluences(1);
    invalidInfluences[0].sphere={{0.f,0.f,0.f,1.f}};
    invalidInfluences[0].parameters={{1.f,1.f,1.f,0.f}};
    invalidInfluences[0].index={{0,0,1,0}}; invalidInfluences[0].neighbors={3};
    require(volumes.capture(121,122,123,258,std::move(invalidInfluences),buckets)==
        WaterProbeVolumeCheck::InvalidData && !volumes.ready(),
        "native water probe-volume failure clears prior publication");
    std::vector<WaterProbeCubeElement> irradianceCubes(2);
    irradianceCubes[0].cubeIndex=0; irradianceCubes[1].cubeIndex=7;
    for(auto& cube:irradianceCubes)
    {
        WaterProbeMip mip; mip.width=mip.height=16;
        mip.rgba.assign(16*16*6*4,.1f+cube.cubeIndex*.01f);
        cube.mips.push_back(std::move(mip));
    }
    WaterIrradianceArraySnapshot irradiance;
    require(irradiance.capture(121,122,124,258,std::move(irradianceCubes))==
        WaterIrradianceCheck::Ready && irradiance.ready() &&
        irradiance.cubes().size()==2 && irradiance.cubes()[0].cubeIndex==0 &&
        irradiance.valueCount()==2ull*16ull*16ull*6ull*4ull &&
        irradiance.contentHash()!=0,
        "native water owns default and local LOD-zero irradiance cubes");
    std::vector<WaterProbeCubeElement> localCubes(2);
    localCubes[0].cubeIndex=3; localCubes[1].cubeIndex=9;
    for(auto& cube:localCubes)
    {
        WaterProbeMip mip0; mip0.width=2; mip0.height=2;
        mip0.rgba.assign(2*2*6*4,.2f+cube.cubeIndex*.01f);
        WaterProbeMip mip1; mip1.width=1; mip1.height=1;
        mip1.rgba.assign(1*1*6*4,.4f+cube.cubeIndex*.01f);
        cube.mips.push_back(std::move(mip0)); cube.mips.push_back(std::move(mip1));
    }
    WaterProbeArraySnapshot localProbeArray;
    require(localProbeArray.capture(131,132,133,258,std::move(localCubes))==
        WaterProbeArrayCheck::Ready && localProbeArray.ready() &&
        localProbeArray.cubes().size()==2 && localProbeArray.valueCount()==240 &&
        localProbeArray.contentHash()!=0,
        "native water owns referenced local radiance cube faces and mip chains");
    std::vector<WaterProbeCubeElement> fullLocalCubes,fullIrradianceCubes;
    for(std::uint32_t index=0;index<258;++index)
    {
        WaterProbeCubeElement cube; cube.cubeIndex=index;
        WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.assign(24,.25f);
        cube.mips.push_back(std::move(mip));
        fullIrradianceCubes.push_back(cube);
        if(index) fullLocalCubes.push_back(std::move(cube));
    }
    require(localProbeArray.capture(131,132,133,258,std::move(fullLocalCubes))==
        WaterProbeArrayCheck::Ready && localProbeArray.cubes().size()==257 &&
        localProbeArray.cubes().back().cubeIndex==257 &&
        localProbeArray.valueCount()==257ull*24ull,
        "native water owns more than 64 radiance cubes through the last source identity");
    require(irradiance.capture(131,132,134,258,std::move(fullIrradianceCubes))==
        WaterIrradianceCheck::Ready && irradiance.cubes().size()==258 &&
        irradiance.cubes().back().cubeIndex==257 && irradiance.valueCount()==258ull*24ull,
        "native water owns more than 64 irradiance cubes including the default identity");
    require(localProbeArray.capture(131,132,133,258,
        std::vector<WaterProbeCubeElement>(259))==WaterProbeArrayCheck::Limit &&
        !localProbeArray.ready() && irradiance.capture(131,132,134,258,
        std::vector<WaterProbeCubeElement>(259))==WaterIrradianceCheck::Limit &&
        !irradiance.ready(),
        "native water oversized cube packets clear prior publication");
    static_assert(WaterProbeArraySnapshot::maxValues==64ull*1024ull*1024ull,
        "radiance identity expansion must not increase the memory budget");
    static_assert(WaterIrradianceArraySnapshot::maxValues==2ull*1024ull*1024ull,
        "irradiance identity expansion must not increase the memory budget");
    std::vector<WaterProbeCubeElement> oversizedIrradiance(2);
    for(std::uint32_t index=0;index<2;++index)
    {
        auto& cube=oversizedIrradiance[index]; cube.cubeIndex=index;
        WaterProbeMip mip; mip.width=mip.height=256;
        mip.rgba.assign(256*256*6*4,.25f); cube.mips.push_back(std::move(mip));
    }
    require(irradiance.capture(131,132,134,258,std::move(oversizedIrradiance))==
        WaterIrradianceCheck::Limit && !irradiance.ready(),
        "native water irradiance aggregate byte budget remains enforced");
    std::vector<WaterProbeCubeElement> duplicateCubes(2);
    for(auto& cube:duplicateCubes)
    {
        cube.cubeIndex=3; WaterProbeMip mip; mip.width=mip.height=1;
        mip.rgba.assign(24,.25f); cube.mips.push_back(std::move(mip));
    }
    require(localProbeArray.capture(131,132,133,258,std::move(duplicateCubes))==
        WaterProbeArrayCheck::InvalidData && !localProbeArray.ready(),
        "native water local probe-array duplicate rejection clears prior publication");
    std::vector<float> beforeColor(5*5*4,0.f),afterColor=beforeColor,nativeColor=beforeColor;
    for(unsigned y=1;y<4;++y) for(unsigned x=1;x<4;++x)
        for(unsigned channel=0;channel<3;++channel)
            afterColor[(y*5+x)*4+channel]=nativeColor[(y*5+x)*4+channel]=.25f;
    for(unsigned pixel=0;pixel<25;++pixel) nativeColor[pixel*4+3]=1.f;
    WaterColorComparison colorComparison;
    require(compareWaterColor(beforeColor,afterColor,nativeColor,5,5,.002f,colorComparison) &&
        colorComparison.changedPixels==9 && colorComparison.interiorPixels==1 &&
        colorComparison.nativeMissingPixels==0 && colorComparison.raw.mismatchedPixels==0 &&
        colorComparison.raw.meanAbsoluteError==0 && colorComparison.interiorRaw.samples==1,
        "water color comparison ignores diagnostic alpha and erodes changed RGB coverage");
    nativeColor[12*4+3]=0.f;
    require(compareWaterColor(beforeColor,afterColor,nativeColor,5,5,.002f,colorComparison) &&
        colorComparison.nativeMissingPixels==1 && colorComparison.raw.mismatchedPixels==1 &&
        colorComparison.interiorRaw.mismatchedPixels==1,
        "water color comparison does not hide missing native coverage by intersecting masks");
    nativeColor[12*4+3]=1.f; nativeColor[12*4]=2.f; afterColor[12*4]=1.f;
    require(compareWaterColor(beforeColor,afterColor,nativeColor,5,5,.002f,colorComparison) &&
        colorComparison.raw.mismatchedPixels==1 && colorComparison.raw.maximumError==1.f &&
        colorComparison.clamped.mismatchedPixels==0 && colorComparison.clamped.maximumError==0.f,
        "water color comparison reports unclamped diagnostic and clamped-native errors separately");
    afterColor=beforeColor; afterColor[0*4+3]=1.f;
    require(!compareWaterColor(beforeColor,afterColor,nativeColor,5,5,.002f,colorComparison),
        "water color comparison rejects empty or alpha-only production changes");
    afterColor[0]=.25f; nativeColor[0]=std::numeric_limits<float>::quiet_NaN();
    require(!compareWaterColor(beforeColor,afterColor,nativeColor,5,5,.002f,colorComparison) &&
        !compareWaterColor(beforeColor,afterColor,nativeColor,0,5,.002f,colorComparison) &&
        !compareWaterColor(beforeColor,afterColor,nativeColor,5,5,-1.f,colorComparison),
        "water color comparison rejects nonfinite, invalid extent and invalid tolerance");
    std::cout<<"[PASS] Native water color measurement: changed RGB, interior erosion, missing coverage, alpha exclusion and raw/clamped errors"<<std::endl;
    {
        std::vector<float> localizedBefore(8*8*4,0.f),localizedAfter(8*8*4,.25f);
        auto localizedNative=localizedAfter;
        for(unsigned pixel=0;pixel<64;++pixel) localizedNative[pixel*4+3]=1.f;
        localizedNative[0]=.375f; localizedNative[1]=.125f; // brighter R, darker G
        localizedNative[(4*8+4)*4+2]=.75f; // interior blue error .5
        localizedNative[(7*8+7)*4]=1.25f; // boundary red error 1
        localizedNative[(3*8+3)*4+3]=0.f; // exact RGB, but missing native coverage
        WaterColorComparison localized;
        require(compareWaterColor(localizedBefore,localizedAfter,localizedNative,8,8,.002f,localized) &&
            localized.changedPixels==64 && localized.interiorPixels==36 && localized.raw.mismatchedPixels==4 &&
            localized.nativeMissingPixels==1 && localized.interiorRaw.mismatchedPixels==2,
            "water error localization retains changed-mask and missing-coverage rules");
        require(localized.histogram[0]==61 && localized.histogram[4]==1 &&
            localized.histogram[5]==1 && localized.histogram[6]==1 &&
            localized.interiorHistogram[0]==35 && localized.interiorHistogram[5]==1,
            "water max-channel error histogram has inclusive bounds and separate interior counts");
        require(localized.worst.valid && localized.worst.x==7 && localized.worst.y==7 &&
            !localized.worst.interior && !localized.worst.nativeMissing && localized.worst.maximumError==1.f &&
            localized.worst.production[0]==.25f && localized.worst.native[0]==1.25f,
            "water worst-pixel coordinates and exact RGB use bottom-left origin");
        require(localized.regions[10].worst.x==4 && localized.regions[10].worst.y==4 &&
            localized.regions[10].worst.interior && localized.regions[10].worst.maximumError==.5f &&
            localized.regions[5].nativeMissingPixels==1 && localized.regions[0].nativeBrighterPixels==1 &&
            localized.regions[0].nativeDarkerPixels==1 && localized.regions[0].signedMeanDelta[0]==.03125 &&
            localized.regions[0].signedMeanDelta[1]==-.03125,
            "water region coordinates, interior maxima and nonexclusive signed channel differences");
        std::uint64_t samplesSum=0,mismatchSum=0,interiorSum=0,missingSum=0,histogramSum=0;
        double absoluteSum=0;
        for(const auto& region:localized.regions) {
            samplesSum+=region.raw.samples; mismatchSum+=region.raw.mismatchedPixels;
            interiorSum+=region.interiorRaw.samples; missingSum+=region.nativeMissingPixels;
            absoluteSum+=region.raw.meanAbsoluteError*double(region.raw.samples)*3; }
        for(auto count:localized.histogram) histogramSum+=count;
        require(samplesSum==localized.changedPixels && mismatchSum==localized.raw.mismatchedPixels &&
            interiorSum==localized.interiorPixels && missingSum==localized.nativeMissingPixels &&
            histogramSum==localized.changedPixels && std::abs(absoluteSum-1.75)<1e-12 &&
            std::abs(localized.raw.meanAbsoluteError-1.75/192)<1e-12,
            "water regions and histogram exactly partition the original comparison");
        std::vector<float> narrowBefore(5*3*4,0.f),narrowAfter(5*3*4,.25f),narrowNative=narrowAfter;
        for(unsigned pixel=0;pixel<15;++pixel) narrowNative[pixel*4+3]=1.f;
        require(compareWaterColor(narrowBefore,narrowAfter,narrowNative,5,3,.002f,localized) &&
            localized.regions[0].raw.samples==2 && localized.regions[3].raw.samples==1 &&
            localized.regions[8].raw.samples==2 && localized.regions[12].raw.samples==0 &&
            !localized.regions[12].worst.valid,
            "water localization handles uneven and sub-grid extents without phantom samples");
        narrowAfter[0]=std::numeric_limits<float>::max(); narrowNative[0]=-std::numeric_limits<float>::max();
        require(!compareWaterColor(narrowBefore,narrowAfter,narrowNative,5,3,.002f,localized) &&
            localized.changedPixels==0 && !localized.worst.valid && localized.regions[0].raw.samples==0,
            "water comparison rejects overflowing error and publishes no partial localization");
        std::cout<<"[PASS] Native water error localization: 4x4 region conservation, signed RGB, inclusive histogram, bottom-left worst pixels, interior/missing rules and transactional failure"<<std::endl;
    }
    {
        constexpr unsigned width=9,height=7;
        std::vector<float> before(width*height*4,0),after=before,native=before;
        const auto markChanged=[&](unsigned x,unsigned y) { after[(y*width+x)*4]=.25f; };
        const auto markCovered=[&](unsigned x,unsigned y) {
            native[(y*width+x)*4]=after[(y*width+x)*4]; native[(y*width+x)*4+3]=1;
        };
        // Distinct cases: immediate neighbor, radius two, no neighbor, corner,
        // last-column missing, and a row whose last pixel is unchanged.
        markChanged(2,2); markCovered(3,2);
        markChanged(6,2); markCovered(8,2);
        markChanged(0,6); markChanged(8,6); markChanged(0,0);
        // This native-only unchanged pixel is observed, not called extra geometry.
        markCovered(4,6);
        WaterColorComparison observation;
        require(compareWaterColor(before,after,native,width,height,.002f,observation) &&
            observation.nativeMissingPixels==5 && observation.raw.mismatchedPixels==5 &&
            observation.coverage.nativePixels==3 && observation.coverage.nativeUnchangedPixels==3 &&
            observation.coverage.missingNeighborCounts==std::array<std::uint64_t,3>{{1,1,3}} &&
            observation.coverage.missingInteriorPixels==0 &&
            observation.coverage.missingViewportBorderPixels==3 &&
            observation.coverage.missingRows==3 && observation.coverage.maximumMissingInRow==2 &&
            observation.coverage.maximumMissingRow==2 && observation.coverage.minX==0 &&
            observation.coverage.minY==0 && observation.coverage.maxX==9 && observation.coverage.maxY==7,
            "water coverage observes missing rows, bounded distances, border and unchanged native coverage without removing errors");
        const auto& adjacent=observation.regions[4].worstMissing;
        const auto& distant=observation.regions[6].worstMissing;
        const auto& corner=observation.regions[0].worstMissing;
        require(adjacent.pixel.valid && adjacent.pixel.x==2 && adjacent.pixel.y==2 &&
            adjacent.nearestDistance==1 && adjacent.nearestDx==1 && adjacent.nearestDy==0 &&
            adjacent.nativeMask==(1u<<13) && adjacent.changedMask==(1u<<12 | 1u<<0) &&
            adjacent.validMask==0x1ffffff && distant.nearestDistance==2 &&
            distant.nearestDx==2 && distant.nearestDy==0 && distant.nativeMask==(1u<<14),
            "water coverage 5x5 bit masks and nearest offsets preserve bottom-left coordinates");
        require(corner.pixel.valid && corner.validMask==0x1ce7000 &&
            corner.changedMask==(1u<<12 | 1u<<24) && corner.nativeMask==0 &&
            !corner.nearestDistance && corner.nearestDx==0 && corner.nearestDy==0,
            "water coverage clips neighborhood bounds without wrapping rows or treating out-of-image as covered");
        std::uint64_t regionMissing=0;
        for(const auto& region:observation.regions) regionMissing+=region.nativeMissingPixels;
        require(regionMissing==observation.nativeMissingPixels &&
            observation.coverage.missingNeighborCounts[0]+observation.coverage.missingNeighborCounts[1]+
            observation.coverage.missingNeighborCounts[2]==observation.nativeMissingPixels,
            "water coverage neighbor bins partition all missing pixels");
        for(unsigned pixel=0;pixel<width*height;++pixel) native[pixel*4+3]=1;
        require(compareWaterColor(before,after,native,width,height,.002f,observation) &&
            !observation.nativeMissingPixels && !observation.coverage.missingRows &&
            observation.coverage.minX==0 && observation.coverage.maxX==0 &&
            !observation.regions[0].worstMissing.pixel.valid,
            "water coverage clears bounds and representative points when no coverage is missing");
        after[0]=std::numeric_limits<float>::quiet_NaN();
        require(!compareWaterColor(before,after,native,width,height,.002f,observation) &&
            !observation.coverage.nativePixels && !observation.regions[0].worstMissing.pixel.valid,
            "water coverage publishes no partial observation after invalid input");
        std::vector<float> singleBefore(4,0),singleAfter(4,.25f),singleNative(4,0);
        require(compareWaterColor(singleBefore,singleAfter,singleNative,1,1,.002f,observation) &&
            observation.coverage.missingRows==1 && observation.coverage.maximumMissingInRow==1 &&
            observation.coverage.missingNeighborCounts[2]==1 &&
            observation.regions[0].worstMissing.validMask==(1u<<12),
            "water coverage handles a single-pixel viewport");
        std::cout<<"[PASS] Native water coverage: bounded neighbors, mask coordinates, row/bounds conservation, unchanged RGB ambiguity and transactional publication"<<std::endl;
    }
    std::cout<<"[PASS] Native water contract: owned indexed planes, normal maps, shader state, scene inputs, directional shadows, lighting policy and default radiance probe"
        <<std::endl;
}
