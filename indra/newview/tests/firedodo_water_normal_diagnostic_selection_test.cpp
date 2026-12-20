// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_water_normal_diagnostic_selection.h"
#include <cstdlib>
#include <iostream>
#include <limits>
static void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<'\n'; std::exit(1); }
}
int main() {
    using namespace firedodo_native;
    constexpr float tolerance=.002f;
    std::vector<WaterNormalDiagnosticCandidate> points={
        // Frame29958 logged errors and maximum individual sample LOD effects.
        {1612,1,.000732422f,.000091552734375f,true},
        {2098,54,.000549316f,.000091552734375f,true},
        {3761,14,.000366211f,.00128173828125f,true},
        {1778,793,.000671387f,.001800537109375f,true},
        {3631,495,.0000610352f,.000091552734375f,true},
        {854,1209,.000488281f,.00225830078125f,true},
        {2595,550,.00517273f,0,true},
        {1914,1048,.00631714f,0,true},
        {2039,1802,.0074749f,0,true},
        {3740,1779,.00230217f,0,true},
        {338,634,.000488281f,0,true},
        // Unavailable cohort members remain unmeasured even if scored high.
        {321,639,99,99,false},{500,489,99,99,false},{2365,1483,99,99,false},
        {3228,1367,99,99,false},{328,1663,99,99,false},{1687,1569,99,99,false}};
    auto selection=selectWaterNormalDiagnosticPoint(points,tolerance);
    require(selection.valid && selection.fallback && selection.indices==std::vector<std::size_t>{5} &&
        selection.eligibleObservations==6 && selection.aboveToleranceObservations==0 &&
        selection.unavailableObservations==11,"captured below-threshold LOD cohort chooses pixel854,1209, not a large-error zero-LOD point");
    // A large-error admitted point keeps previous priority even with smaller
    // LOD effect. Production tolerance and mismatch meaning are unchanged.
    points[1].colorError=.01f; points[2].colorError=.02f;
    selection=selectWaterNormalDiagnosticPoint(points,tolerance);
    require(!selection.fallback && selection.indices==std::vector<std::size_t>{2} &&
        selection.aboveToleranceObservations==2,"legacy highest-RGB-error priority retained");
    points[1].colorError=points[2].colorError=tolerance;
    require(selectWaterNormalDiagnosticPoint(points,tolerance).fallback,"exact threshold is not above tolerance");
    points[0].colorError=0; points[0].sampleLodShift=2;
    require(selectWaterNormalDiagnosticPoint(points,tolerance).indices==std::vector<std::size_t>{0},
        "zero RGB error may be measured, never called recovered by selection");
    points[0].sampleLodShift=points[5].sampleLodShift;
    require(selectWaterNormalDiagnosticPoint(points,tolerance).indices==std::vector<std::size_t>{0},"equal scores preserve input priority");
    points[3].x=points[0].x; points[3].y=points[0].y; points[3].sampleLodShift=3;
    require(selectWaterNormalDiagnosticPoint(points,tolerance).indices==std::vector<std::size_t>{3},
        "duplicate pixel uses highest-priority admitted observation, remains one pixel");
    unsigned negatives=0;
    for(auto bad:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),-1.f}) {
        for(bool changeColor:{false,true}) {
            auto invalid=points;
            for(auto& point:invalid) { if(changeColor) point.colorError=bad; else point.sampleLodShift=bad; }
            require(selectWaterNormalDiagnosticPoint(invalid,tolerance).indices.empty(),"nonfinite/negative ranking evidence excluded");
            ++negatives;
        }
    }
    auto invalid=points; for(auto& point:invalid) point.admitted=false;
    require(selectWaterNormalDiagnosticPoint(invalid,tolerance).indices.empty(),"missing prior gates is not agreement");
    invalid=points; for(auto& point:invalid) point.x=4096;
    require(selectWaterNormalDiagnosticPoint(invalid,tolerance).indices.empty(),"out-of-bounds points rejected");
    invalid=points; invalid.resize(18);
    require(!selectWaterNormalDiagnosticPoint(invalid,tolerance).valid,"17-observation bound fails closed");
    for(float bad:{0.f,-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
        require(!selectWaterNormalDiagnosticPoint(points,bad).valid,"invalid tolerance cannot enable fallback");
    selection=selectWaterNormalDiagnosticPoint({},tolerance);
    require(selection.valid && selection.indices.empty() && !selection.fallback,"empty cohort is unmeasured");
    std::vector<WaterNormalDiagnosticCandidate> survey={
        {1,1,.1f,0,true},{2,2,.08f,.01f,true},{3,3,0,0,true},
        {4,4,.001f,2,true},{1,1,.09f,1,true},{9,9,99,99,false}};
    auto broad=selectWaterNormalDiagnosticSurvey(survey,tolerance);
    require(broad.valid && broad.indices==std::vector<std::size_t>{0,1,2} &&
        broad.roles==std::vector<unsigned>{0,0,2} && broad.eligibleObservations==5 &&
        broad.unavailableObservations==1,"survey reserves lowest-error zero-LOD control, ranks two errors, deduplicates");
    require(std::string(waterNormalDiagnosticRole(broad,2))=="low-error-control","explicit per-point role");
    for(auto& p:survey)if(p.admitted)p.colorError=0;
    broad=selectWaterNormalDiagnosticSurvey(survey,tolerance);
    require(broad.fallback && broad.indices==std::vector<std::size_t>{3,1,0} &&
        broad.roles==std::vector<unsigned>{1,1,2},"agreeing survey keeps LOD priorities and reserved zero-error control");
    survey={{1,1,0,0,true},{1,1,.1f,1,true},{2,2,.2f,0,true}};
    broad=selectWaterNormalDiagnosticSurvey(survey,tolerance);
    require(broad.indices==std::vector<std::size_t>{2,1} && broad.roles==std::vector<unsigned>{0,0},
        "same-pixel agreeing duplicate is not independent low-error evidence");
    for(auto& p:survey)p.admitted=false;
    require(selectWaterNormalDiagnosticSurvey(survey,tolerance).indices.empty(),"unavailable survey cannot certify agreement");
    survey.resize(18); require(!selectWaterNormalDiagnosticSurvey(survey,tolerance).valid,"survey observation bound");
    for(float bad:{0.f,-1.f,std::numeric_limits<float>::quiet_NaN()})
        require(!selectWaterNormalDiagnosticSurvey({},bad).valid,"survey invalid tolerance fails closed");
    for(float bad:{-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        survey={{1,1,bad,0,true},{2,2,0,bad,true},{4096,1,0,0,true}};
        require(selectWaterNormalDiagnosticSurvey(survey,tolerance).indices.empty(),"invalid survey score/bounds excluded");
    }
    require(!selectWaterNormalDiagnosticSurvey({},tolerance).fallback,"empty survey is not measured fallback");
    for(unsigned count=0;count<=17;++count) {
        survey.clear();
        for(unsigned i=0;i<count;++i)survey.push_back({i,i,i==0?0.f:.01f*i,0.f,true});
        broad=selectWaterNormalDiagnosticSurvey(survey,tolerance);
        require(broad.valid && broad.indices.size()<=3 && broad.indices.size()==broad.roles.size(),"survey bounds/role completeness for entire cohort bound");
        if(count)require(std::count(broad.roles.begin(),broad.roles.end(),2u)==1 && broad.indices.back()==0,
            "reserved distinct zero-error control never crowded out");
    }
    std::cout<<"[PASS] Native normal diagnostic selection: bounded three-point survey plus unchanged one-pixel fallback, high-RGB priority, zero/exact-threshold RGB, ties/duplicates, bounds, missing gates, "
        <<negatives<<" nonfinite/negative score controls; production tolerance unchanged\n";
}
