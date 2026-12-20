// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Executes the verbatim LLViewerCamera::setPerspective cache-commit block.
// The driver extracts production text; no camera gate is reimplemented here.
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include "../firedodo_dlss_history_probe.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

static unsigned checks=0,cacheCalls=0;
static void require(bool value,const char* message)
{++checks;if(!value)throw std::runtime_error(message);}
struct LLMatrix4
{
    std::array<float,16> values{};
    LLMatrix4()=default;
    explicit LLMatrix4(const float* input){std::memcpy(values.data(),input,sizeof(values));}
    bool operator==(const LLMatrix4& other) const{return values==other.values;}
};
static LLMatrix4 matrix(const glm::mat4& value){return LLMatrix4(glm::value_ptr(value));}
struct LLFrameTimer
{
    static std::uint64_t frame;
    static std::uint64_t getFrameCount(){return frame;}
};
std::uint64_t LLFrameTimer::frame=0;
static bool gCubeSnapshot=false;
static std::array<float,16> cachedView{};
static void set_current_modelview(const glm::mat4& value)
{std::memcpy(cachedView.data(),glm::value_ptr(value),sizeof(cachedView));++cacheCalls;}
static glm::mat4 get_current_modelview(){return glm::make_mat4(cachedView.data());}
class LLViewerCamera
{
public:
    static LLViewerCamera* singleton;
    static LLViewerCamera* getInstance(){return singleton;}
    float mZoomFactor=1.f;
    LLMatrix4 mPrevViewProjMatrix,mCurrentViewProjMatrix;
    LLMatrix4 mPrevSkyViewProjMatrix,mCurrentSkyViewProjMatrix;
    void commit(bool for_selection,const glm::mat4& proj_mat,const glm::mat4& modelview)
    {
#include "camera-view-cache-body.h"
    }
};
LLViewerCamera* LLViewerCamera::singleton=nullptr;
static bool historyEqual(const LLViewerCamera& a,const LLViewerCamera& b)
{return a.mPrevViewProjMatrix==b.mPrevViewProjMatrix && a.mCurrentViewProjMatrix==b.mCurrentViewProjMatrix &&
    a.mPrevSkyViewProjMatrix==b.mPrevSkyViewProjMatrix && a.mCurrentSkyViewProjMatrix==b.mCurrentSkyViewProjMatrix;}
static bool probeEqual(const firedodo_dlss::HistoryProbe& a,const firedodo_dlss::HistoryProbe& b)
{return a.current==b.current && a.previous==b.previous && a.jitterFrame==b.jitterFrame && a.start==b.start &&
    a.updates==b.updates && a.jitterUpdates==b.jitterUpdates && a.valid==b.valid && a.armed==b.armed;}
static bool near(float a,float b){return std::abs(a-b)<.00002f;}
static bool near3(const glm::vec4& a,float x,float y,float z)
{return near(a.x,x)&&near(a.y,y)&&near(a.z,z)&&near(a.w,1.f);}
static LLMatrix4 sky(const glm::mat4& projection,glm::mat4 view)
{view[3]=glm::vec4(0,0,0,1);return matrix(projection*view);}
static LLViewerCamera seeded()
{
    LLViewerCamera result;
    result.mPrevViewProjMatrix=matrix(glm::translate(glm::mat4(1),glm::vec3(2,3,5)));
    result.mCurrentViewProjMatrix=matrix(glm::translate(glm::mat4(1),glm::vec3(7,11,13)));
    result.mPrevSkyViewProjMatrix=matrix(glm::scale(glm::mat4(1),glm::vec3(2,4,8)));
    result.mCurrentSkyViewProjMatrix=matrix(glm::scale(glm::mat4(1),glm::vec3(3,6,12)));
    return result;
}
int main()
{
    try
    {
        LLViewerCamera camera=seeded();LLViewerCamera::singleton=&camera;
        auto& observer=firedodo_dlss::historyProbe();observer={};observer.jitter(97);observer.arm(90);
        const auto initial=camera;
        const glm::vec3 mainOrigin(11,13,17);
        const auto mainView=glm::lookAt(mainOrigin,mainOrigin+glm::normalize(glm::vec3(2,3,-1)),glm::vec3(0,0,1));
        const auto mainProjection=glm::perspective(glm::radians(63.f),1.5f,.25f,256.f);
        LLFrameTimer::frame=100;camera.commit(false,mainProjection,mainView);
        require(matrix(get_current_modelview())==matrix(mainView)&&cacheCalls==1,"ordinary setup commits the actual current view exactly once");
        require(camera.mPrevViewProjMatrix==initial.mCurrentViewProjMatrix,"ordinary setup advances previous scene matrix from the old main state");
        require(camera.mCurrentViewProjMatrix==matrix(mainProjection*mainView),"ordinary current scene matrix is actual projection times view");
        require(camera.mPrevSkyViewProjMatrix==initial.mCurrentSkyViewProjMatrix&&camera.mCurrentSkyViewProjMatrix==sky(mainProjection,mainView),"ordinary scene and translation-free sky history advance together");
        require(observer.valid&&observer.current==100&&observer.updates==1,"singleton main history records one actual matrix commit");
        require(observer.jitterFrame==97&&observer.jitterUpdates==1,"cache commit never invents a jitter update");
        const auto savedCamera=camera;const auto savedView=get_current_modelview();const auto savedProbe=observer;
        const glm::vec3 origin(127.25f,-73.5f,83.75f);
        // Same direction/up ordering as LLViewerWindow::cubeSnapshot.
        const std::array<glm::vec3,6> directions{{{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}}};
        const std::array<glm::vec3,6> ups{{{0,-1,0},{0,-1,0},{0,0,1},{0,0,-1},{0,-1,0},{0,-1,0}}};
        const auto cubeProjection=glm::perspective(glm::radians(90.f),1.f,1.f,64.f);
        for(unsigned face=0;face<6;++face)
        {
            const auto view=glm::lookAt(origin,origin+directions[face],ups[face]);
            const auto beforeCalls=cacheCalls;gCubeSnapshot=true;LLFrameTimer::frame=101+face;
            camera.commit(false,cubeProjection,view);
            require(cacheCalls==beforeCalls+1,"each real cube axis commits its modelview despite the cube flag");
            require(matrix(get_current_modelview())==matrix(view),"deferred-pool cache reload retains the current source view exactly");
            require(!(matrix(get_current_modelview())==matrix(savedView)),"a stale main-view reload is detected for every cube axis");
            require(historyEqual(camera,savedCamera),"cube setup preserves all four main scene/sky history matrices");
            require(probeEqual(observer,savedProbe),"cube setup advances neither temporal matrix nor jitter diagnostics");
            const auto reload=get_current_modelview();
            require(near3(reload*glm::vec4(origin,1),0,0,0),"nonzero cube origin transforms to actual eye origin after cache reload");
            require(near3(reload*glm::vec4(origin+directions[face],1),0,0,-1),"actual selected cube axis points down negative eye Z");
            require(near3(reload*glm::vec4(origin+ups[face],1),0,1,0),"stock per-face up vector remains positive eye Y");
            const auto right=glm::normalize(glm::cross(directions[face],ups[face]));
            const glm::vec4 light(origin+4.f*directions[face]+.5f*right+.25f*ups[face],1);
            const auto clip=cubeProjection*reload*light;
            require(near(clip.w,4.f)&&near(clip.x/clip.w,.125f)&&near(clip.y/clip.w,.0625f),"source-space light projects to its authored source viewport after deferred reload");
            const auto staleClip=cubeProjection*savedView*light;
            require(!near(staleClip.x,clip.x)||!near(staleClip.y,clip.y)||!near(staleClip.w,clip.w),"the old main-cache path fails the source light transform control");
            // Model cubeSnapshot's existing saved-camera/cache restoration;
            // this fixture executes the production commit block, not that full method.
            camera=savedCamera;set_current_modelview(savedView);gCubeSnapshot=false;
            require(historyEqual(camera,savedCamera)&&matrix(get_current_modelview())==matrix(savedView),"per-face camera and current-view restoration preserve the caller exactly");
            require(probeEqual(observer,savedProbe),"restoring the caller does not fabricate a main-frame history event");
        }
        require(cacheCalls==13,"six cube commits and six exact restores supplement one main commit");
        const auto nextView=glm::lookAt(mainOrigin+glm::vec3(1,-2,3),mainOrigin+glm::vec3(2,2,0),glm::vec3(0,0,1));
        LLFrameTimer::frame=200;camera.commit(false,mainProjection,nextView);
        require(camera.mPrevViewProjMatrix==savedCamera.mCurrentViewProjMatrix,"next main previous scene matrix comes from main history, never the last cube");
        require(camera.mPrevSkyViewProjMatrix==savedCamera.mCurrentSkyViewProjMatrix,"next main previous sky matrix comes from main history, never the last cube");
        require(camera.mCurrentViewProjMatrix==matrix(mainProjection*nextView)&&camera.mCurrentSkyViewProjMatrix==sky(mainProjection,nextView),"next main scene and sky matrices use their actual respective transforms");
        require(observer.previous==100&&observer.current==200&&observer.updates==1,"only the real next main setup advances the singleton history");
        require(observer.jitterFrame==97&&observer.jitterUpdates==1,"cube cache repair leaves jitter ownership outside this block");
        for(unsigned cube=0;cube<2;++cube)
        {
            camera.mZoomFactor=1;gCubeSnapshot=cube!=0;const auto before=camera;const auto viewBefore=cachedView;const auto probeBefore=observer;const auto calls=cacheCalls;
            camera.commit(true,cubeProjection,glm::mat4(1));
            require(cacheCalls==calls&&cachedView==viewBefore,"selection setup does not replace the ordinary or cube cache");
            require(historyEqual(camera,before)&&probeEqual(observer,probeBefore),"selection setup does not advance scene, sky or diagnostic history");
            for(float zoom:{0.f,.5f,std::nextafter(1.f,2.f),2.f})
            {
                camera.mZoomFactor=zoom;const auto prior=camera;
                camera.commit(false,cubeProjection,glm::mat4(1));
                require(cacheCalls==calls&&cachedView==viewBefore,"zoom subregion never masquerades as the full current-view cache");
                require(historyEqual(camera,prior)&&probeEqual(observer,probeBefore),"nonunit zoom preserves all temporal state in both render roles");
            }
        }
        camera.mZoomFactor=1;gCubeSnapshot=false;LLViewerCamera other=seeded();const auto otherBefore=other;const auto observerBefore=observer;const auto callsBefore=cacheCalls;
        other.commit(false,cubeProjection,glm::mat4(1));
        require(cacheCalls==callsBefore+1&&matrix(get_current_modelview())==matrix(glm::mat4(1)),"non-singleton ordinary camera still commits the active render cache");
        require(other.mPrevViewProjMatrix==otherBefore.mCurrentViewProjMatrix&&other.mCurrentViewProjMatrix==matrix(cubeProjection),"non-singleton camera maintains its own scene history");
        require(other.mPrevSkyViewProjMatrix==otherBefore.mCurrentSkyViewProjMatrix&&other.mCurrentSkyViewProjMatrix==matrix(cubeProjection),"non-singleton camera maintains its own sky history");
        require(probeEqual(observer,observerBefore),"non-singleton history never impersonates singleton temporal telemetry");
        const auto otherHistory=other;gCubeSnapshot=true;other.commit(false,cubeProjection,savedView);
        require(matrix(get_current_modelview())==matrix(savedView)&&historyEqual(other,otherHistory)&&probeEqual(observer,observerBefore),"non-singleton cube view also commits cache while preserving all temporal histories");
        std::cout<<"PASS camera view cache CPU="<<checks<<" extractedProductionBlock=1 cubeFaces=6 actualGLExecuted=0 GPUExecuted=0 fullCameraMethodExecuted=0"<<std::endl;
        return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL camera view cache: "<<error.what()<<std::endl;return 1;}
}
