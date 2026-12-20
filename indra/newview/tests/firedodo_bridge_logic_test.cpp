// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_bridge_logic_test.cpp
 * @brief Layer 1 Offline Unit Tests for Firedodo Render Bridge logic.
 *
 * Standalone test executable requiring no GPU, no OpenGL context, and no viewer.
 * Tests pure mathematical translations, state mappings, and G-buffer reference logic.
 */

#include "../firedodo_bridge_testable.h"
#include "../firedodo_dlss_motion.h"
#include "../firedodo_dlss_camera_transform.h"
#include <glm/gtc/matrix_transform.hpp>
#include "../firedodo_dlss_patch_match.h"
#include "../firedodo_dlss_viewer_config.h"
#include "../firedodo_dlss_history_probe.h"
#include "../firedodo_common_return.h"
#include "../firedodo_raster_preparation.h"
#include "../firedodo_raster_history.h"
#include "../firedodo_composite_bounds.h"
#include "../firedodo_gbuffer_reference.h"
#include "../firedodo_scene_performance.h"
#include "../firedodo_auto_compare.h"
#include "../firedodo_render_target_binding.h"
#include "../firedodo_alpha_sampler_cache.h"
#include "../firedodo_gl_proc_cache.h"
#include "../../llrender/llglcontextrevision.h"
#include "../../llrender/llsamplerrevision.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>

static void require(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << std::endl;
        std::exit(1);
    }
}

#include "firedodo_common_return_logic_test.h"
#include "firedodo_native_frame_test.h"
#include "firedodo_native_sky_texture_test.h"
#include "firedodo_native_sky_constants_test.h"
#include "firedodo_native_sky_star_test.h"
#include "firedodo_native_sky_body_test.h"
#include "firedodo_native_terrain_test.h"
#include "firedodo_native_tree_test.h"
#include "firedodo_native_grass_test.h"
#include "firedodo_native_water_test.h"
#include "firedodo_ngx_ownership_test.h"
#include "firedodo_ngx_retirement_test.h"
#include "firedodo_adapter_identity_test.h"

int main()
{
    testNgxOwnership();
    testNgxRetirement();
    testAdapterIdentity();
    testNativeSkyTexture();
    testNativeSkyHazeConstants();
    testNativeSkyStarState();
    testNativeSkyBodyState();
    testNativeTerrain();
    testNativeTree();
    testNativeGrass();
    testNativeWater();
    {
        double maxOld=0,maxNew=0;
        for(float height : {2509.f,8192.f,20000.f})
        {
            const glm::mat4 projection=glm::perspective(1.1f,1.94f,.1f,2048.f);
            const glm::vec3 eye(82.f,253.f,height);
            const glm::mat4 view=glm::lookAt(eye,eye+glm::vec3(.2f,.5f,-1.f),glm::vec3(0,1,0));
            const glm::mat4 vp=projection*view;
            const glm::mat4 old=vp*glm::inverse(vp);
            const glm::mat4 relative=firedodo_dlss::relativeClipTransform(vp,vp);
            for(float x : {-.7f,0.f,.7f}) for(float y : {-.6f,0.f,.6f})
            {
                const glm::vec4 clip(x,y,.997f,1.f);
                const auto a=old*clip,b=relative*clip;
                const double oldError=glm::length(glm::vec2(a)/a.w-glm::vec2(clip))*1280.;
                const double newError=glm::length(glm::vec2(b)/b.w-glm::vec2(clip))*1280.;
                maxOld=std::fmax(maxOld,oldError); maxNew=std::fmax(maxNew,newError);
                require(newError<.001,"stationary elevated camera has no false pixel movement");
            }
            // Independently project a world point with each input VP. Compare
            // against the relative transform; exercise translation and zoom.
            const glm::vec4 world(eye+glm::vec3(.2f,.5f,-1.f)*20.f,1.f);
            const glm::mat4 previous=glm::perspective(1.08f,1.94f,.1f,2048.f)
                *glm::lookAt(eye+glm::vec3(.02f,0,0),eye+glm::vec3(.2f,.5f,-1.f),glm::vec3(0,1,0));
            const glm::dvec4 c=glm::dmat4(vp)*glm::dvec4(world),p=glm::dmat4(previous)*glm::dvec4(world);
            const glm::vec4 actual=firedodo_dlss::relativeClipTransform(vp,previous)*glm::vec4(c/c.w);
            require(glm::length(glm::dvec2(actual)/double(actual.w)-glm::dvec2(p)/p.w)*1280.<.01,
                "relative reprojection agrees with independent world-point projection during movement/zoom");
        }
        require(maxOld>.05 && maxNew<.001,"float cancellation negative control must expose old stationary drift");
        std::cout<<"[PASS] Camera precision: old drift="<<maxOld<<" pixels, corrected="<<maxNew<<" pixels"<<std::endl;
    }
    {
        firedodo_dlss::ImagePatch previous{},current{};
        unsigned seed=12345;
        for(auto& value:previous) { seed=1664525u*seed+1013904223u; value=float(seed&65535)/65535.f; }
        for(int dx : {-5,0,4,12}) for(int dy : {-3,0,6})
        {
            current.fill(0);
            for(int y=0;y<48;++y) for(int x=0;x<48;++x)
                if(x+dx>=0 && x+dx<48 && y+dy>=0 && y+dy<48) current[y*48+x]=previous[(y+dy)*48+x+dx];
            const auto result=firedodo_dlss::matchPatch(previous,current);
            require(result.dx==dx && result.dy==dy && result.mse==0,"image patch recovers signed previous-pixel displacement");
            require(result.usable==(dx!=12),"reject match on search boundary");
        }
        previous.fill(.5f); current=previous;
        require(!firedodo_dlss::matchPatch(previous,current).usable,"reject flat image patch");
        for(unsigned i=0;i<previous.size();++i) previous[i]=float(i%2);
        current=previous;
        require(!firedodo_dlss::matchPatch(previous,current).usable,"reject ambiguous repeated pattern");
        current[0]=std::numeric_limits<float>::quiet_NaN();
        require(!firedodo_dlss::matchPatch(previous,current).usable,"reject nonfinite image patch");
        std::cout<<"[PASS] Image patch probe: signed translation, stationary, boundary, flat, repeated and nonfinite controls"<<std::endl;
    }
    for(unsigned w : {640u,2228u,3841u}) for(unsigned h : {480u,1147u,1978u})
    {
        const float x=.5f/w,y=-.75f/h;
        const auto uv=firedodo_dlss::projectionJitterToUV(x,y);
        const auto pixels=firedodo_dlss::projectionJitterToPixels(x,y,w,h);
        require(std::fabs(uv[0]*w+.25f)<1e-6f && std::fabs(uv[1]*h-.375f)<1e-6f,
            "projection jitter maps to actual signed UV displacement");
        require(std::fabs(pixels[0]+.25f)<1e-6f && std::fabs(pixels[1]-.375f)<1e-6f,
            "NGX jitter is input pixels independent of resolution");
    }
#if FIREDODO_HAS_NVIDIA_NGX_SDK
    require(firedodo_dlss::viewerFeatureFlags()==NVSDK_NGX_DLSS_Feature_Flags_MVLowRes,
        "viewer declares render-resolution motion without HDR/jitter/inverted-depth flags");
#else
    require(firedodo_dlss::viewerFeatureFlags()==0,
        "viewer feature flags return 0 when built without proprietary NVIDIA NGX SDK headers");
#endif
    {
        firedodo_dlss::HistoryProbe p;
        require(!p.active(0),"history probe off by default");
        p.matrix(10); p.matrix(10); p.jitter(10); p.jitter(10);
        require(p.current==10 && p.previous==10 && p.updates==2 && p.jitterUpdates==2,
            "history probe exposes duplicate same-frame setters");
        p.matrix(11); p.jitter(11); p.arm(11);
        require(p.previous==10 && p.updates==1 && p.jitterUpdates==1 && p.active(6001)
            && !p.active(6011) && !p.active(10) && !p.active(12),"history probe bounded window and frame transitions");
        unsigned samples=0;
        for(unsigned frame=11;frame<=6011;++frame) samples+=p.active(frame);
        require(samples==600,"extended history window logs exactly 600 frame samples");
        p.arm(200); require(!p.active(130) && p.active(200),"history probe rearm discards old window");
    }
    for(const auto size : {std::array<unsigned,2>{2228,1147}, {1920,1080}, {1,1}, {3841,1978}})
    {
        const auto scale=firedodo_dlss::ngxScaleFromCurrentMinusPreviousUV(size[0],size[1]);
        // A feature moved +12.5,-7.25 pixels: history lookup must move -12.5,+7.25.
        require(std::fabs((12.5f/size[0])*scale[0]+12.5f)<1e-5f
            && std::fabs((-7.25f/size[1])*scale[1]-7.25f)<1e-5f,
            "NGX SR motion direction and input-pixel units across resize");
        require(scale[0]*0.f==0 && scale[1]*0.f==0,"stationary motion remains zero");
    }
    std::cout<<"[PASS] NGX SR current-minus-previous UV to previous-minus-current input pixels"<<std::endl;
    testNativeFrame();
    {
        using namespace llrt_telemetry;
        auto& data=llrt_telemetry::state();
        data.clear(); data.enabled=false;
        { Scope timer(Stage::Bind); }
        require(data.samples[0][0].count==0,"GL attribution disabled gate");
        data.enabled=true;
        {
            ContextScope reflection(Context::Reflection);
            { Scope timer(Stage::Bind); timer.finish(); timer.finish(); }
            { ContextScope ui(Context::UI2D); Scope timer(Stage::Restore); }
            require(data.context==Context::Reflection,"nested GL attribution context restores");
        }
        require(data.context==Context::Other,"outer GL attribution context restores");
        require(data.samples[0][1].count==1 && data.samples[1][2].count==1,
            "GL attribution records context and finishes once");
        { Scope timer(Stage::Bind); data.clear(); }
        require(data.samples[0][0].count==0,"GL attribution discards scope across reset");
        [&](){ Scope timer(Stage::UI2D); return; }();
        require(data.samples[4][0].count==1,"GL attribution handles early return");
        firedodo_perf::state().clearWindow();
        for (const auto& stage:data.samples) for (const auto& sample:stage)
            require(sample.count==0 && sample.total==0 && sample.maximum==0,"GL attribution window reset");
        data.enabled=false;
        std::cout<<"[PASS] OpenGL attribution: gates, contexts, early return and epoch/reset"<<std::endl;
        for (unsigned i=static_cast<unsigned>(Stage::UISetup); i<static_cast<unsigned>(Stage::Count); ++i)
        {
            { Scope timer(static_cast<Stage>(i)); }
            require(data.samples[i][0].count==0,"UI detail disabled gate");
            data.enabled=true;
            { ContextScope ui(Context::UI2D); Scope timer(static_cast<Stage>(i)); timer.finish(); }
            require(data.samples[i][2].count==1,"UI detail sample attributed exactly once");
            data.enabled=false;
        }
        data.clear();
        for (const auto& stage:data.samples) for (const auto& sample:stage)
            require(sample.count==0,"UI detail buckets reset");
        data.enabled=true;
        [&]() { ContextScope ui(Context::UI2D); Scope text(Stage::UITextDraw);
            Scope widget(Stage::UITextWidget);
            { Scope button(Stage::UIButton); Scope editor(Stage::UILineEditor);
              Scope generate(Stage::FontGenerate); Scope core(Stage::FontCore); }
            { Scope replay(Stage::FontReplay); }
            return;
        }();
        for (Stage stage : {Stage::UITextDraw, Stage::FontGenerate, Stage::FontReplay,
                           Stage::UITextWidget, Stage::UIButton, Stage::UILineEditor, Stage::FontCore})
            require(data.samples[static_cast<unsigned>(stage)][2].count==1,
                "text attribution nested scopes and early return");
        { Scope replay(Stage::FontReplay); data.clear(); }
        require(data.samples[static_cast<unsigned>(Stage::FontReplay)][0].count==0,
            "font attribution drops interrupted window");
        data.enabled=false;
        { HighlightObservation disabled; disabled.line(); disabled.dimension(); disabled.finish(0); }
        require(data.highlights[0].calls==0,"highlight disabled gate");
        data.enabled=true;
        {
            ContextScope ui(Context::UI2D);
            HighlightObservation empty; empty.line(); empty.dimension(); empty.dimension();
            empty.finish(0); empty.finish(0);
            HighlightObservation marked; marked.line(); marked.dimension(); marked.finish(2);
            HighlightObservation incomplete; incomplete.dimension();
        }
        const auto& highlights=data.highlights[2];
        require(highlights.calls==2 && highlights.emptyCalls==1 && highlights.lines==2
            && highlights.dimensions==3 && highlights.emptyDimensions==2 && highlights.rectangles==2,
            "highlight empty/nonempty counts, completion and single finish");
        require(data.highlights[0].calls==0 && data.highlights[1].calls==0,
            "highlight context isolation");
        { HighlightObservation interrupted; interrupted.dimension(); data.clear(); interrupted.finish(0); }
        for (const auto& value:data.highlights)
            require(value.calls==0 && value.emptyCalls==0 && value.lines==0 && value.dimensions==0
                && value.emptyDimensions==0 && value.rectangles==0,"highlight epoch and reset");
        { HighlightObservation stopped; stopped.dimension(); data.enabled=false; stopped.finish(1); }
        require(data.highlights[0].calls==0,"highlight disabling drops observation");
        data.clear(); data.enabled=true;
        {
            ContextScope ui(Context::UI2D);
            Scope button(Stage::UIButton);
            Scope stateTimer(Stage::UIButtonState); stateTimer.finish();
            Scope images(Stage::UIButtonImages); images.finish();
            Scope label(Stage::UIButtonLabel);
            { Scope prepare(Stage::UIButtonLabelPrepare); prepare.finish(); }
            label.finish();
            Scope children(Stage::UIButtonChildren);
        }
        for (Stage stage : {Stage::UIButton, Stage::UIButtonState, Stage::UIButtonImages,
                           Stage::UIButtonLabel, Stage::UIButtonChildren, Stage::UIButtonLabelPrepare})
            require(data.samples[static_cast<unsigned>(stage)][2].count==1,
                "button phases and nested preparation complete once");
        data.clear();
        {
            Scope mainFrame(Stage::FrameMain);
            { Scope idle(Stage::FrameIdle); }
            Scope display(Stage::FrameDisplay);
            data.clear(); // endFrame reports/resets before swap and doFrame return
            { Scope swap(Stage::FrameSwap); }
        }
        require(data.samples[static_cast<unsigned>(Stage::FrameMain)][0].count==0
            && data.samples[static_cast<unsigned>(Stage::FrameDisplay)][0].count==0
            && data.samples[static_cast<unsigned>(Stage::FrameIdle)][0].count==0
            && data.samples[static_cast<unsigned>(Stage::FrameSwap)][0].count==1,
            "frame reset drops spanning scopes and retains subsequent swap");
        data.clear();
        data.enabled=false;
    }
    {
        auto& perf=firedodo_perf::state();
        perf.enabled=false;
        for(auto& stage:perf.rasterRecordCPU) { firedodo_perf::Scope timer(stage); }
        for(const auto& stage:perf.rasterRecordCPU)
            require(stage.count==0,"disabled recording timers collect nothing");
        perf.enabled=true;
        for(auto& stage:perf.rasterRecordCPU)
        {
            { firedodo_perf::Scope timer(stage,false); }
            require(stage.count==0,"combined diagnostics excluded from recording timers");
            { firedodo_perf::Scope timer(stage); timer.finish(); timer.finish(); }
            require(stage.count==1 && stage.sum>=0,"explicit finish and destructor count stage once");
            [&](){ firedodo_perf::Scope timer(stage); return; }();
            require(stage.count==2,"early return records reached stage");
        }
        perf.clearWindow();
        for(const auto& stage:perf.rasterRecordCPU)
            require(stage.count==0 && stage.sum==0 && stage.maximum==0,"recording window clears every stage");
        perf.enabled=false;
        std::cout<<"[PASS] Raster recording telemetry: disabled/combined gates, single finish, early return and window reset"<<std::endl;
    }
    {
        int owner=0, other=0;
        unsigned reads=0;
        std::uint64_t value=0, current=42;
        bool available=true;
        auto read=[&](std::uint64_t& out) { ++reads; out=current; return available; };
        const firedodo_bridge::LiveAssetPreflight token{&owner,42};
        require(firedodo_bridge::readLiveAssetSignature(&owner,true,&token,read,value) &&
            value==42 && reads==0,"immediate neighbour reuses verified owner signature");
        current=43;
        require(firedodo_bridge::readLiveAssetSignature(&owner,false,&token,read,value) &&
            value==43 && reads==1,"real presentation always sees subsequent asset edit");
        require(firedodo_bridge::readLiveAssetSignature(&other,true,&token,read,value) &&
            reads==2,"different owner cannot reuse signature");
        require(firedodo_bridge::readLiveAssetSignature(&owner,true,nullptr,read,value) &&
            reads==3,"new preflight without token reads fresh data");
        const firedodo_bridge::LiveAssetPreflight empty{&owner,0};
        available=false;
        require(!firedodo_bridge::readLiveAssetSignature(&owner,true,&empty,read,value) &&
            reads==4,"empty token retains failure handling");
        require(!firedodo_bridge::readLiveAssetSignature(nullptr,true,&token,read,value) &&
            reads==5,"null owner never reuses a token");
    }
    {
        using Run=firedodo_compare::Run;
        Run run;
        require(run.tick(0,true,false)==Run::Event::None,"idle comparison does nothing");
        run.start(100,640,480);
        require(!run.replacement(),"comparison starts off");
        run.tick(10099,true,false); run.tick(10101,true,false);
        require(run.results[0].frames.empty(),"exclude warmup boundary frame");
        run.tick(10111,true,false);
        require(run.results[0].mean()==10,"measure complete frame interval");
        require(run.tick(40101,true,false)==Run::Event::Phase && run.replacement(),"advance to on");
        run.tick(50101,true,true); run.tick(50111,true,true);
        require(run.results[1].presented==1,"track actual replacement coverage");
        require(run.tick(80102,true,true)==Run::Event::Phase && !run.replacement(),"advance to off");
        require(run.tick(120103,true,false)==Run::Event::Phase && run.replacement(),"second round starts on");
        require(run.tick(160104,true,true)==Run::Event::Phase && !run.replacement(),"second round off");
        require(run.tick(200105,true,false)==Run::Event::Phase && run.replacement(),"second round ends on");
        require(run.tick(240106,true,true)==Run::Event::Complete && !run.active,"complete six phases once");
        require(!run.valid(),"incomplete sampled durations invalidate completed scheduler");
        require(run.tick(250000,true,false)==Run::Event::None,"no restart on completion");
        run.start(0,640,480);
        for(unsigned phase=0;phase<Run::phaseCount;++phase)
        {
            const double base=phase*40000.;
            run.tick(base+10000,true,run.replacement());
            for(unsigned frame=1;frame<=3000;++frame)
                run.tick(base+10000+frame*10,true,run.replacement());
        }
        require(run.valid(),"six full balanced phases with coverage are valid");
        run.results[1].presented=2849;
        require(!run.valid(),"less than 95 percent on coverage invalidates run");
        run.results[1].presented=2850;
        require(run.valid(),"95 percent coverage accepted");
        run.results[0].presented=1;
        require(!run.valid(),"off phases must not present replacement");
        run.start(0,640,480);
        require(run.results[0].frames.empty(),"restart clears samples");
        require(run.tick(1,false,false)==Run::Event::Abort && !run.active,"abort unhealthy run");
        run.start(5,640,480);
        require(run.tick(4,true,false)==Run::Event::Abort,"reject clock regression");
    }
    {
        // Instrument the production history helper with a small matrix type;
        // multiplication itself remains LLMatrix4 in the viewer.
        struct Matrix
        {
            std::array<float,4> v{};
            unsigned* calls=nullptr;
            Matrix& operator*=(const Matrix& b)
            {
                ++*calls;
                const auto a=v;
                v={a[0]*b.v[0]+a[1]*b.v[2], a[0]*b.v[1]+a[1]*b.v[3],
                   a[2]*b.v[0]+a[3]*b.v[2], a[2]*b.v[1]+a[3]*b.v[3]};
                return *this;
            }
        };
        struct Object { Matrix previousClip; float previousViewportScale[2]={-1,-1}; bool havePreviousClip=false; };
        struct Slot { float viewportScale[2]; };
        struct Record { unsigned slotIndex; };
        const Slot slots[]={{{1.f,.5f}},{{.75f,1.f}},{{.25f,.8f}}};
        for (unsigned n=0;n<=16;++n) for(unsigned count=1;count<=2;++count)
        for(unsigned first=0;first<3;++first) for(unsigned second=0;second<3;++second)
        {
            if(count==2 && first==second) continue;
            unsigned calls=0;
            const Record records[]={{first},{second}};
            std::vector<Object> actual(n), expected(n);
            for(unsigned frame=0;frame<3;++frame)
            {
                const Matrix camera{{1.f,float(frame+1),-.5f,2.f},&calls};
                std::vector<Matrix> transforms;
                for(unsigned i=0;i<n;++i) transforms.push_back({{float(i+1),.25f,float(frame),-2.f},&calls});
                calls=0;
                for(unsigned r=0;r<count;++r) for(unsigned i=0;i<n;++i)
                {
                    expected[i].previousClip=transforms[i];
                    expected[i].previousClip*=camera;
                    for(unsigned c=0;c<2;++c) expected[i].previousViewportScale[c]=slots[records[r].slotIndex].viewportScale[c];
                    expected[i].havePreviousClip=true;
                }
                require(calls==n*count,"legacy history count");
                calls=0;
                firedodo_bridge::publishRasterHistory(actual,transforms,camera,records,count,slots);
                require(calls==n,"history multiplies once per object, including a pair");
                for(unsigned i=0;i<n;++i)
                    require(actual[i].previousClip.v==expected[i].previousClip.v &&
                        actual[i].previousViewportScale[0]==expected[i].previousViewportScale[0] &&
                        actual[i].previousViewportScale[1]==expected[i].previousViewportScale[1] &&
                        actual[i].havePreviousClip==expected[i].havePreviousClip,
                        "single/pair history matches old last-record semantics over moving frames");
                calls=0;
                firedodo_bridge::publishRasterHistory(actual,transforms,camera,records,0,slots);
                require(calls==0,"empty history publication does no work");
            }
        }
        std::cout << "[PASS] Raster history: old/new values, last-slot scale, moving frames and one multiplication per object" << std::endl;
    }
    {
        const size_t combined = (std::numeric_limits<size_t>::max)();
        for (size_t count = 1; count <= 16; ++count)
        {
            for (size_t selected = 0; selected < count; ++selected)
            {
                std::vector<size_t> visited;
                size_t validated = 0;
                require(firedodo_bridge::prepareRasterDraws(count, selected,
                    [&](size_t) { ++validated; return true; },
                    [&](size_t i) { visited.push_back(i); }), "isolated preparation succeeds");
                require(validated == count && visited == std::vector<size_t>{selected},
                    "isolated preparation validates all but prepares only selected draw");
                visited.clear();
                require(firedodo_bridge::prepareRasterDraws(count, selected,
                    [](size_t) { return true; }, [&](size_t i) { visited.push_back(i); }, true),
                    "legacy isolated preparation succeeds");
                require(visited.size()==count, "legacy mode prepares every group");
                for (size_t i=0;i<count;++i)
                    require(visited[i]==i, "legacy preparation preserves source order");
            }
            std::vector<size_t> visited;
            require(firedodo_bridge::prepareRasterDraws(count, combined,
                [](size_t) { return true; }, [&](size_t i) { visited.push_back(i); }),
                "combined preparation succeeds");
            for (size_t i = 0; i < count; ++i)
                require(visited[i] == i, "combined preparation preserves source order");
            for (size_t bad = 0; bad < count; ++bad)
            {
                size_t prepared = 0;
                require(!firedodo_bridge::prepareRasterDraws(count, size_t(0),
                    [&](size_t i) { return i != bad; }, [&](size_t) { ++prepared; }),
                    "invalid unselected draw still rejects batch");
                require(prepared == 0, "invalid batch has no preparation side effects");
            }
            require(!firedodo_bridge::prepareRasterDraws(count, count,
                [](size_t) { return true; }, [](size_t) {}), "invalid isolated index rejected");
        }
    }
    testCommonReturnOwnership();
    {
        float clip[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        float lo[3]={-.5f,-.25f,0}, hi[3]={.5f,.25f,.1f}; int rect[4]{};
        require(firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect) &&
            rect[0]==22 && rect[1]==27 && rect[2]==56 && rect[3]==26,"bounded composite outward margin");
        lo[1]=.5f; hi[1]=.75f;
        require(firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect) && rect[1]==57,
            "bounded composite converts top-left raster to bottom-left GL");
        for (float z : {-2.f,-1.f,1.f,2.f})
        {
            lo[2]=hi[2]=z;
            require(!firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect),"near/far crossing uses full viewport");
        }
        lo[2]=hi[2]=0;
        clip[15]=0;
        require(!firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect),"eye-plane fallback");
        clip[15]=1; clip[0]=std::numeric_limits<float>::quiet_NaN();
        require(!firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect),"nonfinite matrix fallback");
        clip[0]=1; lo[0]=2; hi[0]=3;
        require(!firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect),"offscreen conservative fallback");
        lo[0]=-2; hi[0]=2;
        require(firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect) && rect[0]==0 && rect[2]==100,
            "partially offscreen bounds clamp before integer conversion");
        require(!firedodo_bridge::liveCompositeRect(lo,hi,clip,0,80,rect),"invalid extent fallback");
        lo[0]=3;
        require(!firedodo_bridge::liveCompositeRect(lo,hi,clip,100,80,rect),"inverted bounds fallback");
        for(int width : {93,160,2228}) for(int height : {69,120,1147})
        for(float angle : {-1.f,0.f,.7f})
        {
            const float c=std::cos(angle), s=std::sin(angle);
            const float projected[16]={c,s,0,.1f,-s,c,0,.05f,0,0,.1f,.1f,.1f,-.2f,0,1};
            const float minimum[3]={-.3f,-.2f,-.1f}, maximum[3]={.4f,.3f,.2f};
            require(firedodo_bridge::liveCompositeRect(minimum,maximum,projected,width,height,rect),
                "finite rotated perspective bounds accepted");
            for(int x=0;x<=4;++x) for(int y=0;y<=4;++y) for(int z=0;z<=4;++z)
            {
                const float p[4]={minimum[0]+(maximum[0]-minimum[0])*x/4,
                    minimum[1]+(maximum[1]-minimum[1])*y/4,minimum[2]+(maximum[2]-minimum[2])*z/4,1};
                float q[4]{};
                for(unsigned row=0;row<4;++row) for(unsigned col=0;col<4;++col) q[col]+=p[row]*projected[row*4+col];
                const float px=(q[0]/q[3]*.5f+.5f)*width, py=(q[1]/q[3]*.5f+.5f)*height;
                require(px>=rect[0] && px<=rect[0]+rect[2] && py>=rect[1] && py<=rect[1]+rect[3],
                    "projected interior remains inside rounded GL rectangle across resolutions");
            }
        }
        auto& perf=firedodo_perf::state(); perf.boundedComposites=2; perf.fullComposites=3;
        perf.compositePixels=10; perf.compositeFullPixels=20; perf.clearWindow();
        require(!perf.boundedComposites && !perf.fullComposites && !perf.compositePixels && !perf.compositeFullPixels,
            "bounded composite telemetry resets");
        std::cout<<"[PASS] Composite bounds: clipping, margin, origin, invalid input and telemetry reset"<<std::endl;
    }
    for (unsigned a=0; a<3; ++a) for (unsigned b=0; b<3; ++b)
    for (unsigned released=0; released<4; ++released) for (unsigned failed=0; failed<4; ++failed)
    {
        firedodo_bridge::LivePairAcquire pair;
        require(!pair.begin(a,b,3,9), "disabled acquire cannot own resources");
        pair.enabled=true;
        require(!pair.begin(a,b,0,9) && !pair.begin(a,b,3,0), "zero generation rejected");
        if (a==b) { require(!pair.begin(a,b,3,9), "same slot cannot be acquired twice"); continue; }
        require(pair.begin(a,b,3,9), "distinct generations can be acquired together");
        require(!pair.begin(b,a,11,13), "a scope cannot acquire a second pair");
        require(pair.owns(a,3) && pair.owns(b,9) && !pair.owns(a,4), "ownership includes generation");
        pair.released(a,4);
        require(pair.pending==3, "stale release cannot free current generation");
        if (released&1) pair.released(a,3);
        if (released&2) pair.released(b,9);
        unsigned callbacks=0;
        const bool ok=pair.finish([&](unsigned index,std::uint64_t value)
        {
            const unsigned bit=index==a ? 1u : 2u;
            require(value==(index==a ? 3u : 9u), "cleanup returns the acquired generation");
            callbacks |= bit;
            return !(failed&bit);
        });
        require(callbacks==(3u^released), "all and only unreleased slots are returned after any partial exit");
        require(pair.pending==((3u^released)&failed) && ok==(pair.pending==0),
            "failed cleanup remains owned and fails closed while other cleanup proceeds");
        require(!pair.enabled, "scope cannot acquire again after finish");
    }
    {
        firedodo_perf::State perf;
        perf.pairAcquire=true;
        perf.pairAcquires=perf.pairAcquireReuses=perf.pairAcquireReturns=perf.pairAcquireFailures=7;
        perf.clearWindow();
        require(perf.pairAcquire && !perf.pairAcquires && !perf.pairAcquireReuses &&
            !perf.pairAcquireReturns && !perf.pairAcquireFailures,"pair acquire telemetry window reset");
    }
    std::cout << "[PASS] Pair acquire: 144 slot/release/failure cases, generation ownership and cleanup" << std::endl;
    {
        auto& perf = firedodo_perf::state();
        perf.enabled = false;
        { firedodo_perf::Scope timer(perf.probeOcclusion[0].cpu); }
        require(!perf.probeOcclusion[0].cpu.count, "disabled probe telemetry collects no CPU samples");
        perf.enabled = true;
        { firedodo_perf::Scope timer(perf.probeOcclusion[0].cpu); }
        { firedodo_perf::Scope timer(perf.probeOcclusion[1].cpu); }
        { firedodo_perf::Scope timer(perf.probeOcclusion[1].cpu); }
        require(perf.probeOcclusion[0].cpu.count == 1 && perf.probeOcclusion[1].cpu.count == 2,
            "probe telemetry separates regular and repeated hero invocations");
        for (auto& probe : perf.probeOcclusion)
            probe.visited=probe.inside=probe.profileSkipped=probe.ready=probe.pending=probe.issued=7;
        perf.clearWindow();
        for (const auto& probe : perf.probeOcclusion)
            require(!probe.cpu.count && !probe.cpu.sum && !probe.cpu.maximum && !probe.visited &&
                !probe.inside && !probe.profileSkipped && !probe.ready && !probe.pending && !probe.issued,
                "all probe telemetry resets per measurement window");
        perf.enabled = false;
    }
    std::cout << "[PASS] Probe occlusion telemetry: disabled, manager attribution and window reset" << std::endl;
    for (bool isolated : {false,true}) for (bool skip : {false,true})
        require(firedodo_bridge::runLiveHybridResolve(isolated,skip) == (!isolated || !skip),
            "HYBRID can only be skipped for isolated replacement draws");
    {
        firedodo_bridge::LiveHybridValidity validity;
        require(!validity.presentable(true,false), "new slot has no HYBRID output");
        validity.publish(true);
        require(validity.presentable(true,false) && !validity.presentable(false,false) &&
            !validity.presentable(true,true), "HYBRID requires successful publication and completed, unpoisoned submission");
        validity.invalidate(); // Re-record begins; failure must not revive old output.
        require(!validity.presentable(true,false), "recording failure hides the previous HYBRID generation");
        validity.publish(false); // Successful replacement without compute.
        require(!validity.presentable(true,false), "skipped HYBRID cannot display stale texture contents");
        validity.invalidate();
        validity.publish(true); // Combined diagnostic after replacement toggle.
        require(validity.presentable(true,false), "diagnostic recompute restores valid HYBRID output");
        validity.invalidate(); // Resize/retirement.
        require(!validity.presentable(true,false), "new storage cannot inherit HYBRID validity");
        firedodo_perf::State perf;
        perf.skipReplacementHybrid=true; perf.hybridDispatches=3; perf.hybridSkips=4;
        perf.clearWindow();
        require(perf.skipReplacementHybrid && !perf.hybridDispatches && !perf.hybridSkips,
            "HYBRID telemetry clears counts without changing mode");
    }
    std::cout << "[PASS] Optional HYBRID: diagnostic policy, generation validity and telemetry reset" << std::endl;
    // Exhaust first/second success and post-composite failure, plus lease gate.
    for (bool firstOK : {false,true}) for (bool firstDrawn : {false,true})
    for (bool lease : {false,true}) for (bool secondOK : {false,true})
    for (bool secondDrawn : {false,true})
    {
        std::vector<unsigned> events;
        const auto result = firedodo_bridge::presentLivePair(
            [&]() { events.push_back(0); return firedodo_bridge::LivePresentationOutcome{firstOK,firstDrawn}; },
            [&]() { events.push_back(1); return lease; },
            [&]() { events.push_back(2); return firedodo_bridge::LivePresentationOutcome{secondOK,secondDrawn}; });
        const bool attempted = firstOK && lease;
        const unsigned consumed = (firstOK || firstDrawn ? 1u : 0u) +
            (attempted && (secondOK || secondDrawn) ? 1u : 0u);
        require(result.consumed == consumed && result.secondAttempted == attempted &&
            result.completedPair == (attempted && secondOK),
            "pair presentation consumes committed output even after release failure; uncommitted draws fall back");
        require(events == (attempted ? std::vector<unsigned>{0,1,2} :
            firstOK ? std::vector<unsigned>{0,1} : std::vector<unsigned>{0}),
            "pair order is first/lease/second; no second attempt after first failure or lost lease");
        // The outer alpha loop skips consumed-1 additional entries, then its
        // normal increment advances once. Never skip the uncomposited second.
        require(result.consumed <= 2, "pair cannot advance past immediate neighbour");
    }
    {
        firedodo_perf::State perf;
        perf.pairPresentation = true;
        perf.pairPresentationAttempts = 5;
        perf.pairPresentationCompleted = 3;
        perf.pairPresentationPartial = 2;
        perf.presentationCommittedFailures = 1;
        perf.clearWindow();
        require(perf.pairPresentation && !perf.pairPresentationAttempts &&
            !perf.pairPresentationCompleted && !perf.pairPresentationPartial &&
            !perf.presentationCommittedFailures, "pair presentation telemetry resets without changing mode");
    }
    std::cout << "[PASS] Pair presentation: ordered consumption, partial failures, lease gate and telemetry reset" << std::endl;
    for (bool active : {false,true}) for (bool releasedOnly : {false,true})
    for (bool deferred : {false,true})
        require(firedodo_bridge::suppressLiveDiagnosticAfterDeferral(active,releasedOnly,deferred) ==
            (active && releasedOnly && deferred),
            "diagnostic suppression requires active released-only and actual same-frame deferral");
    {
        firedodo_perf::State perf;
        perf.diagnosticReleaseSkips=4;
        perf.clearWindow();
        require(perf.diagnosticReleaseSkips==0,"diagnostic deferral skips reset per window");
    }
    {
        firedodo_perf::State perf;
        using Kind=firedodo_perf::RasterJobKind;
        using Fence=firedodo_perf::FenceState;
        require(firedodo_perf::rasterJobKind(1,0)==Kind::Single &&
            firedodo_perf::rasterJobKind(2,0)==Kind::PairFirst &&
            firedodo_perf::rasterJobKind(2,1)==Kind::PairSecond,
            "split and batched pairs retain global first/second job identity");
        perf.recordBusyRaster(0,Kind::Single,Fence::Pending,1.,4,8);
        require(perf.busyRasterJobs[0][0].count==0,"disabled busy detail telemetry is inert");
        perf.enabled=true;
        for (unsigned slot=0;slot<3;++slot) for (unsigned job=0;job<3;++job)
        {
            const auto kind=static_cast<Kind>(job);
            perf.recordBusyRaster(slot,kind,Fence::Pending,0.25,11,20);
            perf.recordBusyRaster(slot,kind,Fence::Ready,0.75,12,21);
            perf.recordBusyRaster(slot,kind,Fence::Unknown,-1.,13,22);
            const auto& detail=perf.busyRasterJobs[slot][job];
            require(detail.count==3 && detail.releaseStates==std::array<unsigned,3>{1,1,1} &&
                detail.enqueueAge.count==2 && detail.enqueueAge.mean()==0.5 && detail.enqueueAge.maximum==0.75 &&
                detail.lastDraw==13 && detail.lastCompletion==22,
                "busy telemetry partitions slot/job/release, excludes unknown age and records last identity");
        }
        perf.recordBusyRaster(3,Kind::Single,Fence::Pending,1.,0,0);
        perf.recordBusyRaster(0,Kind::Count,Fence::Pending,1.,0,0);
        require(perf.busyRasterJobs[0][0].count==3,"out-of-range busy telemetry ignored");
        perf.clearWindow();
        for (const auto& slot : perf.busyRasterJobs) for (const auto& detail : slot)
            require(detail.count==0 && detail.releaseStates==std::array<unsigned,3>{0,0,0} &&
                detail.enqueueAge.count==0 && detail.lastDraw==0 && detail.lastCompletion==0,
                "all busy telemetry resets with measurement window");
        std::cout<<"[PASS] Busy raster diagnostics: slot/job/release attribution, age, disabled, bounds and reset"<<std::endl;
    }
    // End-to-end queue-schedule -> viewer presentation gate regression. The
    // old completion == submitted check rejected exactly the first split job.
    for (unsigned count : {1u,2u}) for (bool split : {false,true})
    {
        const std::uint64_t previous = 40;
        std::uint64_t submitted = previous, completion[2] = {}, ready[2] = {};
        bool poisoned = false;
        const bool published = firedodo_bridge::submitLiveRasterBatch(count,split,
            [](unsigned) { return true; },
            [&](unsigned, unsigned) { poisoned=true; return true; },
            [&](unsigned first, unsigned n) {
                ++submitted;
                for (unsigned i=first;i<first+n;++i) completion[i]=submitted;
                return true;
            }, [&](unsigned i) { ready[i]=7; return true; });
        if (published) poisoned=false;
        for (unsigned i=0;i<count;++i)
        {
            const auto matches = [&](std::uint64_t c, std::uint64_t r, bool prefetch,
                                      bool valid, bool failed, unsigned actual) {
                return firedodo_bridge::liveRasterPresentationMatches(c,r,
                    prefetch ? submitted : previous,submitted,prefetch,valid,failed,actual,i);
            };
            require(matches(completion[i],ready[i],false,published,poisoned,i), "fresh single/batch/split output accepted");
            require(matches(completion[i],ready[i],true,published,poisoned,i), "validated prefetch accepted without new submission");
            require(!matches(previous,ready[i],false,true,false,i), "stale fresh output rejected");
            require(!matches(submitted+1,ready[i],false,true,false,i), "future completion rejected");
            require(!matches(0,ready[i],true,true,false,i), "zero completion rejected even for prefetch");
            require(!matches(completion[i],0,false,true,false,i), "missing ready rejected");
            require(!matches(completion[i],ready[i],false,false,false,i), "unpublished output rejected");
            require(!matches(completion[i],ready[i],false,true,true,i), "partial failed submission rejected");
            require(!matches(completion[i],ready[i],false,true,false,i+1), "wrong draw rejected");
        }
        if (split && count==2)
            require(completion[0]!=submitted && completion[1]==submitted,
                "negative control: old latest-submission equality rejects first split result");
    }
    std::cout << "[PASS] Viewer presentation gate: single/batch/split, validated prefetch, stale/future/invalid/failed output rejection" << std::endl;
    // The runtime uses this same queue schedule. Every simulated failure must
    // stop the sequence immediately; presentation publication belongs after it.
    for (unsigned count : {1u, 2u}) for (bool split : {false, true})
    {
        const std::vector<unsigned> expected = count == 1 ? std::vector<unsigned>{10,21,31,40} :
            (split ? std::vector<unsigned>{10,21,31,40,11,23,33,41} :
                     std::vector<unsigned>{10,11,22,32,40,41});
        for (unsigned failure = 0; failure <= expected.size(); ++failure)
        {
            std::vector<unsigned> events;
            auto step = [&](unsigned event) { events.push_back(event); return events.size() != failure + 1; };
            const bool ok = firedodo_bridge::submitLiveRasterBatch(count, split,
                [&](unsigned i) { return step(10+i); },
                [&](unsigned first, unsigned n) { return step(20+first*2+n); },
                [&](unsigned first, unsigned n) { return step(30+first*2+n); },
                [&](unsigned i) { return step(40+i); });
            const unsigned size = (std::min)(failure+1, static_cast<unsigned>(expected.size()));
            require(ok == (failure == expected.size()) && events.size() == size &&
                std::equal(events.begin(), events.end(), expected.begin()), "split/batch queue order and fail-fast boundary");
        }
    }
    for (bool strict : {false,true}) for (bool needsWait : {false,true})
    for (bool priorError : {false,true}) for (bool waitError : {false,true})
    {
        bool pending = priorError;
        unsigned drains=0, waits=0, checks=0;
        const bool accepted = firedodo_bridge::liveGLWaitBoundary(strict,needsWait,
            [&]() { ++drains; pending=false; },
            [&](bool enqueue) {
                if(enqueue) { ++waits; pending = pending || waitError; }
                ++checks;
                return !pending;
            });
        require(drains == unsigned(!strict) && waits == unsigned(needsWait) &&
            checks == unsigned(strict || needsWait), "GL boundary keeps wait and required status checks");
        require(accepted == !((strict && priorError) || (needsWait && waitError)),
            "strict boundary rejects earlier and wait errors without clearing them");
    }
    for (bool reused : {false,true}) for (bool priorError : {false,true})
    for (bool boundaryError : {false,true})
    {
        std::vector<unsigned> events;
        const bool accepted = firedodo_bridge::liveGLCheckedPairReuse(reused,
            [&]() { events.push_back(1); return !priorError; },
            [&]() { events.push_back(2); return !boundaryError; });
        const std::vector<unsigned> expected = !reused ? std::vector<unsigned>{2} :
            priorError ? std::vector<unsigned>{1} : std::vector<unsigned>{1,2};
        require(events == expected && accepted == (!(reused && priorError) && !boundaryError),
            "pair reuse precheck rejects prior errors before normal boundary without affecting non-reuse");
    }
    {
        auto& perf = firedodo_perf::state();
        perf.pairReusePrecheck.add(0.25);
        perf.clearWindow();
        require(perf.pairReusePrecheck.count == 0 && perf.pairReusePrecheck.sum == 0 &&
            perf.pairReusePrecheck.maximum == 0, "pair reuse precheck telemetry resets");
    }
    std::cout << "Running Firedodo Bridge Logic Tests (Layer 1)..." << std::endl;

    using namespace firedodo_bridge;

    {
        auto& perf=firedodo_perf::state();
        perf.clearWindow();
        perf.enabled=false;
        { firedodo_perf::Attempt disabled; disabled.stage(firedodo_perf::Outcome::Presented); }
        require(perf.attempts==0, "disabled outcome telemetry must be inert");
        perf.enabled=true;
        for (unsigned i=0; i<perf.outcomes.size(); ++i)
        {
            // Destruction on early return must record exactly the current stage.
            const auto exitAtStage=[&]() {
                firedodo_perf::Attempt attempt;
                attempt.stage(static_cast<firedodo_perf::Outcome>(i));
                return;
            };
            exitAtStage();
            require(perf.outcomes[i]==1, "attempt outcome counted once on exit");
        }
        require(perf.attempts==8, "outcomes reconcile with admitted attempts");
        perf.busySubmissions=2; perf.busyFenceSlots=6; perf.busySampleSlots=3; perf.failedSubmissions=1;
        perf.busyGLDependencySlots=2;
        {
            firedodo_perf::Attempt oldWindow;
            perf.clearWindow();
        }
        unsigned total=0; for (auto count:perf.outcomes) total+=count;
        require(total==0 && perf.attempts==0 && perf.busySubmissions==0 &&
                perf.busyFenceSlots==0 && perf.busySampleSlots==0 && perf.failedSubmissions==0 &&
                perf.busyGLDependencySlots==0,
                "outcome reset and old-window exclusion");
        perf.enabled=false;
        std::cout << "  [PASS] Replacement outcomes: disabled, early-return, duplicate/presented, reset" << std::endl;
    }

    {
        struct Target
        {
            unsigned colors = 0, depth = 0;
            unsigned getNumTextures() const { return colors; }
            unsigned getDepth() const { return depth; }
        } target;
        struct Unit
        {
            int binding = -1;
            void bind(Target* target, bool depth)
            {
                require(depth ? target->depth != 0 : target->colors != 0,
                        "optional target read a missing attachment");
                binding = depth ? 2 : 1;
            }
            void bindFast(int texture) { binding = texture; }
        } unit;
        constexpr int white = 3;
        for (unsigned cycle = 0; cycle < 3; ++cycle)
        {
            for (unsigned colors = 0; colors < 2; ++colors)
            {
                for (unsigned depth = 0; depth < 2; ++depth)
                {
                    target.colors = colors;
                    target.depth = depth;
                    bindOptionalRenderTarget(unit, target, white);
                    require(unit.binding == (colors ? 1 : white), "color binding/fallback mismatch");
                    bindOptionalRenderTarget(unit, target, white, true);
                    require(unit.binding == (depth ? 2 : white), "depth binding/fallback mismatch");
                }
            }
            target = {};
            bindOptionalRenderTarget(unit, target, white);
            require(unit.binding == white, "released target kept stale binding");
        }
        std::cout << "  [PASS] Optional scene target bindings: absent, color-only, depth-only, complete, released" << std::endl;
    }

    {
        unsigned char id[16]={}, flags[3]={};
        float color[4]={1,1,1,1}, transform[5]={1,1,0,0,0}, glow=0;
        const auto signature=[&]() {
            std::uint64_t result=14695981039346656037ULL;
            const auto hash=[&](const void* data,size_t count) {
                const auto* bytes=static_cast<const unsigned char*>(data);
                for(size_t i=0;i<count;++i) { result^=bytes[i]; result*=1099511628211ULL; }
            };
            hashLiveTextureEntry(hash,id,color,transform,flags,glow);
            return result;
        };
        const auto baseline=signature();
        require(signature()==baseline,"legacy entry hash is deterministic");
        for(auto& byte:id) { byte=1; require(signature()!=baseline,"texture UUID edit invalidates signature"); byte=0; }
        for(auto& value:color) { value=.5f; require(signature()!=baseline,"color/alpha edit invalidates signature"); value=1; }
        for(auto& value:transform) { const float old=value; value+=.25f;
            require(signature()!=baseline,"UV scale/offset/rotation edit invalidates signature"); value=old; }
        for(auto& byte:flags) { byte=1; require(signature()!=baseline,"material flag edit invalidates signature"); byte=0; }
        glow=.5f; require(signature()!=baseline,"glow edit invalidates signature"); glow=0;
        require(signature()==baseline,"restored entry restores signature");
        std::cout<<"  [PASS] Allocation-free legacy texture signature covers every field"<<std::endl;
    }

    {
        firedodo_perf::Samples samples;
        require(samples.mean()==0,"empty performance samples");
        samples.add(2); samples.add(6);
        require(samples.mean()==4 && samples.maximum==6 && samples.count==2,"CPU sample aggregate");
        auto& perf=firedodo_perf::state();
        perf.enabled=false;
        { firedodo_perf::Scope disabled(samples); }
        require(samples.count==2,"disabled telemetry does not record samples");
        perf.enabled=true;
        { firedodo_perf::Scope enabled(samples); }
        require(samples.count==3,"enabled telemetry records scope exit");
        const auto oldEpoch=perf.epoch;
        perf.frames.push_back(12); perf.submit.add(3); perf.presented=2; perf.frameDraws=2;
        perf.d3dRasterGPU.add(.2); perf.glWaitResolveGPU.add(.3);
        perf.validationLookup.add(.1); perf.validationViewport.add(.2);
        perf.validationSetup.add(.3); perf.validationOwner.add(.4);
        perf.clearWindow();
        require(perf.frames.empty() && perf.submit.count==0 && perf.presented==0 && perf.frameDraws==0,
            "measurement windows do not retain earlier samples");
        require(perf.epoch!=oldEpoch && perf.d3dRasterGPU.count==0 && perf.glWaitResolveGPU.count==0,
            "GPU samples are invalidated at measurement-window boundaries");
        require(perf.validationLookup.count==0 && perf.validationViewport.count==0 &&
            perf.validationSetup.count==0 && perf.validationOwner.count==0,
            "all detailed validation counters reset between windows");
        { firedodo_perf::Scope once(samples); once.finish(); once.finish(); }
        require(samples.count==4,"explicit scope finish and destruction count only once");
        for (unsigned i=0; i<static_cast<unsigned>(firedodo_perf::HandoffStage::Count); ++i)
        {
            auto& stage=perf.handoff(static_cast<firedodo_perf::HandoffStage>(i));
            perf.enabled=false;
            { firedodo_perf::Scope disabled(stage); }
            require(stage.count==0,"disabled handoff telemetry is inert");
            perf.enabled=true;
            { firedodo_perf::Scope once(stage); once.finish(); once.finish(); }
            { firedodo_perf::Scope earlyExit(stage); } // same RAII path as a fallback return
            require(stage.count==2 && stage.sum>=stage.maximum,"handoff scope finish/exit counts once");
        }
        perf.interopEntryHits=1; perf.interopEntryLoads=2; perf.interopEntryFailures=3;
        perf.clearWindow();
        require(perf.interopEntryHits==0 && perf.interopEntryLoads==0 && perf.interopEntryFailures==0,
            "interop entry cache telemetry resets between windows");
        for (const auto& stage : perf.handoffCPU)
            require(stage.count==0 && stage.sum==0 && stage.maximum==0,
                "all handoff stages reset between windows");
        perf.enabled=false;
        unsigned probeCalls=0;
        auto probe=[&]() { ++probeCalls; return 2u; };
        perf.preSubmitProbe=true;
        firedodo_perf::measurePreSubmitDrain(probe);
        require(probeCalls==0,"performance disabled skips pre-submit GL probe");
        perf.enabled=true; perf.preSubmitProbe=false;
        firedodo_perf::measurePreSubmitDrain(probe);
        require(probeCalls==0,"baseline skips pre-submit GL probe");
        perf.preSubmitProbe=true;
        firedodo_perf::measurePreSubmitDrain(probe);
        require(probeCalls==1 && perf.preSubmitDrain.count==1 && perf.preSubmitErrors==2,
            "diagnostic probe measured once and errors counted");
        perf.clearWindow();
        require(perf.preSubmitDrain.count==0 && perf.preSubmitErrors==0 && perf.preSubmitProbe,
            "window reset clears probe samples but preserves mode");
        perf.enabled=false; perf.preSubmitProbe=false;
        unsigned flushCalls=0;
        auto flush=[&]() { ++flushCalls; };
        perf.releaseFlushProbe=true;
        firedodo_perf::measureReleaseFlush(flush);
        require(flushCalls==0,"performance disabled skips release flush");
        perf.enabled=true; perf.releaseFlushProbe=false;
        firedodo_perf::measureReleaseFlush(flush);
        require(flushCalls==0,"baseline skips release flush");
        perf.releaseFlushProbe=true;
        firedodo_perf::measureReleaseFlush(flush);
        require(flushCalls==1 && perf.releaseFlushCPU.count==1,"release flush measured exactly once");
        perf.clearWindow();
        require(perf.releaseFlushCPU.count==0 && perf.releaseFlushProbe,
            "reset clears release flush samples but preserves mode");
        perf.enabled=false; perf.releaseFlushProbe=false;
        for (bool enabled : {false, true})
        {
            perf.clearWindow(); perf.enabled=enabled;
            unsigned step=0;
            firedodo_perf::measureReleaseSignal(
                [&]() { require(step++==0,"release value precedes signal"); },
                [&]() { require(step++==1,"release signal executes exactly once after value"); });
            require(step==2,"required release calls execute even without telemetry");
            for (const auto* sample : {&perf.releaseSetValueCPU, &perf.releaseSignalCPU})
                require(sample->count==(enabled ? 1u : 0u),"release calls measured only when enabled");
            perf.releaseSetValueCPU.add(2.0); perf.releaseSignalCPU.add(3.0);
            perf.clearWindow();
            for (const auto* sample : {&perf.releaseSetValueCPU, &perf.releaseSignalCPU})
                require(sample->count==0 && sample->sum==0 && sample->maximum==0,
                    "release call samples fully reset between windows");
        }
        perf.pairReturn=true;
        for (bool enabled : {false, true})
        for (bool glTimestamps : {false, true})
        {
            perf.clearWindow(); perf.enabled=enabled;
            perf.glTimestamps=glTimestamps;
            require(perf.collectGLTimestamps()==(enabled && glTimestamps),"GL timestamps require both controls");
            unsigned step=0;
            firedodo_perf::measureAcquireWait(
                [&]() { require(step++==0,"acquire value precedes wait"); },
                [&]() { require(step++==1,"acquire wait executes once after value"); });
            require(step==2,"acquire calls execute with telemetry disabled too");
            for (const auto* sample : {&perf.acquireSetValueCPU,&perf.acquireWaitCPU})
                require(sample->count==(enabled ? 1u : 0u),"acquire samples require telemetry");
            perf.acquireSetValueCPU.add(2.0); perf.acquireWaitCPU.add(3.0);
            perf.clearWindow();
            require(perf.glTimestamps==glTimestamps,"window reset retains GL timestamp mode");
            for (const auto* sample : {&perf.acquireSetValueCPU,&perf.acquireWaitCPU})
                require(!sample->count && !sample->sum && !sample->maximum,"acquire samples reset fully");
        }
        perf.clearWindow(); perf.enabled=false;
        const firedodo_perf::AcquireContext context{7,0,1,2,firedodo_perf::RasterJobKind::PairFirst,42};
        perf.recordAcquire(context,100,1,2);
        require(!perf.slowAcquireCount,"disabled acquire context records nothing");
        perf.enabled=true;
        for(unsigned i=0;i<20;++i) perf.recordAcquire(context,100+i,double(i),0.25);
        require(perf.slowAcquireCount==8 && perf.acquireByOrdinal[0].count==20 &&
            perf.acquireBySlotJob[1][1].count==20,"bounded context storage with all-call buckets");
        for(const auto& e:perf.slowAcquires)
            require(e.setMs>=12 && e.context.draw==42 && e.context.semaphoreSlot==2 &&
                e.startMs==100+e.setMs && e.waitMs==0.25,"top8 retains slow setters and exact context");
        auto later=context; later.ordinal=3;
        perf.recordAcquire(later,150,0.5,0.1);
        require(perf.acquireByOrdinal[1].count==1,"later presentation bucket distinct");
        later.slot=3; perf.recordAcquire(later,160,100,0);
        require(perf.acquireByOrdinal[1].count==1,"invalid slot ignored");
        perf.clearWindow();
        require(!perf.slowAcquireCount && !perf.acquireByOrdinal[0].count &&
            !perf.acquireBySlotJob[1][1].count,"acquire context clears between windows");
        perf.commonReturnPairs=2; perf.commonReturnPartial=1; perf.commonReturnFailures=1;
        perf.commonReturnCPU.add(3.0);
        perf.clearWindow();
        require(perf.pairReturn && !perf.commonReturnPairs && !perf.commonReturnPartial &&
            !perf.commonReturnFailures && !perf.commonReturnCPU.count && !perf.commonReturnCPU.sum &&
            !perf.commonReturnCPU.maximum,"common return telemetry resets while retaining mode");
        perf.pairReturn=false;
        perf.enabled=false;
        std::cout<<"  [PASS] Opt-in CPU performance aggregation and reset"<<std::endl;
    }

    {
        using namespace firedodo_perf;
        require(fenceState(true,4,5)==FenceState::Pending,"unsatisfied fence target is pending");
        require(fenceState(true,5,5)==FenceState::Ready && fenceState(true,6,5)==FenceState::Ready,
            "equal or advanced fence completion satisfies target");
        require(fenceState(true,0,0)==FenceState::Ready,"zero dependency is already satisfied");
        require(fenceState(false,0,0)==FenceState::Unknown &&
            fenceState(true,(std::numeric_limits<std::uint64_t>::max)(),0)==FenceState::Unknown,
            "absent fence and device-removal sentinel must not appear ready");
        auto& perf=state();
        perf.clearWindow(); perf.enabled=false;
        unsigned reads=0, drains=0;
        auto read=[&]() -> FenceSnapshot { ++reads; return {}; };
        measureFenceDrain(read,[&]() { ++drains; });
        require(reads==0 && drains==1 && perf.fenceProbeCPU.count==0,
            "disabled fence diagnostics call only the original drain");
        perf.enabled=true;
        for (unsigned before=0; before<3; ++before)
            for (unsigned after=0; after<3; ++after)
            {
                unsigned phase=0;
                measureFenceDrain([&]() -> FenceSnapshot
                {
                    ++reads;
                    FenceSnapshot snapshot;
                    snapshot.fill(static_cast<FenceState>(phase++ ? after : before));
                    return snapshot;
                },[&]() { ++drains; });
                require(phase==2,"exactly two non-polling snapshots per drain");
            }
        require(reads==18 && drains==10 && perf.fenceProbeCPU.count==18 &&
            perf.handoff(HandoffStage::ErrorDrain).count==9,"snapshot and drain counts");
        for (const auto& transitions : perf.drainFenceTransitions)
            for (const auto& sample : transitions)
                require(sample.count==1,"all nine fence transitions are disjoint per fence");
        for (auto& sample : perf.queueCPU)
        {
            { Scope ineligible(sample,false); }
            require(sample.count==0,"non-isolated draws do not enter queue telemetry");
            { Scope eligible(sample,true); }
            require(sample.count==1,"isolated queue calls are measured");
        }
        perf.clearWindow();
        require(perf.fenceProbeCPU.count==0,"fence probe timing resets");
        for (const auto& transitions : perf.drainFenceTransitions)
            for (const auto& sample : transitions)
                require(sample.count==0 && sample.sum==0 && sample.maximum==0,"fence transitions reset");
        for (const auto& sample : perf.queueCPU)
            require(sample.count==0 && sample.sum==0 && sample.maximum==0,"queue timings reset");
        perf.enabled=false;
        std::cout<<"  [PASS] Fence diagnostics: disabled, exactly two snapshots, nine transitions, device removal, isolated queue scopes and reset"<<std::endl;
    }

    {
        using Cache = FiredodoGLProcCache<void(*)(), 3>;
        Cache cache;
        Cache::Procedures output{};
        const Cache::Procedures expected{+[](){}, +[](){}, +[](){}};
        int contextA=0, contextB=0;
        unsigned reads=0;
        auto read=[&](auto& procedures) { ++reads; procedures=expected; };
        require(cache.get(nullptr,1,read,output)==Cache::Result::Invalid && reads==0,
            "no context means no procedure lookup");
        require(cache.get(&contextA,1,read,output)==Cache::Result::Loaded && output==expected,
            "complete procedure bundle loads");
        for (unsigned frame=0; frame<60; ++frame)
            require(cache.get(&contextA,1,read,output)==Cache::Result::Cached && output==expected,
                "procedure bundle persists across draws and frames");
        require(reads==1,"cached procedures must not call loader");
        require(cache.get(&contextB,1,read,output)==Cache::Result::Loaded && reads==2,
            "native context change reloads even without revision change");
        require(cache.get(&contextB,2,read,output)==Cache::Result::Loaded && reads==3,
            "same handle with new revision reloads");
        require(cache.get(nullptr,2,read,output)==Cache::Result::Invalid && output==Cache::Procedures{},
            "context loss clears output and invalidates cached bundle");
        require(cache.get(&contextB,2,read,output)==Cache::Result::Loaded && reads==4,
            "return after context loss reloads");
        const std::uintptr_t failures[]={0,1,2,3,(std::numeric_limits<std::uintptr_t>::max)()};
        std::uint64_t revision=3;
        for (auto failure : failures)
            for (unsigned index=0; index<3; ++index)
            {
                auto badRead=[&](auto& procedures)
                { procedures=expected; procedures[index]=reinterpret_cast<void(*)()>(failure); };
                require(cache.get(&contextA,revision,badRead,output)==Cache::Result::Invalid &&
                    output==Cache::Procedures{},"partial/invalid WGL bundle must not expose stale pointers");
                require(cache.get(&contextA,revision,read,output)==Cache::Result::Loaded && output==expected,
                    "failed procedure lookup must remain retryable");
                ++revision;
            }
        std::cout<<"  [PASS] Context-safe GL entry cache: frame reuse, context/revision change, loss, partial failures and WGL sentinels"<<std::endl;
    }

    {
        const float minimum[3] = { -0.5f, -0.25f, 0.f };
        const float maximum[3] = { 0.5f, 0.25f, 0.f };
        float clip[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        float bounds[4] = {};
        require(liveSceneRasterBounds(minimum, maximum, clip, 200, 100, bounds) &&
                bounds[0] == 50 && bounds[1] == 37.5f && bounds[2] == 150 && bounds[3] == 62.5f,
                "raster envelope must use a top-left origin and the actual viewport dimensions");
        // Rotation, translation and perspective division together distinguish
        // the runtime row-vector convention from a transposed matrix.
        const float transformed[16] = { 0,1,0,0, -1,0,0,0, 0,0,1,0, 0.5f,-0.5f,0,2 };
        require(liveSceneRasterBounds(minimum, maximum, transformed, 200, 100, bounds) &&
                bounds[0] == 112.5f && bounds[1] == 50 && bounds[2] == 137.5f && bounds[3] == 75,
                "raster envelope must preserve row-major translation, rotation and homogeneous division");
        clip[15] = 0;
        require(!liveSceneRasterBounds(minimum, maximum, clip, 200, 100, bounds),
                "eye-plane intersections have no safe finite projected envelope");
        clip[15] = -1;
        require(!liveSceneRasterBounds(minimum, maximum, clip, 200, 100, bounds),
                "geometry behind the eye must not report a diagnostic match");
        clip[15] = 1;
        clip[0] = std::nanf("");
        require(!liveSceneRasterBounds(minimum, maximum, clip, 200, 100, bounds),
                "non-finite transforms must not report a diagnostic match");
    }
    std::cout << "  [PASS] Live placement raster envelope diagnostics" << std::endl;

    // =========================================================================
    // 1. Halton Sequence & Sub-pixel Jitter Tests
    // =========================================================================
    {
        require(halton(0, 2) == 0.0f, "halton(0, 2) must be 0.0");
        require(std::abs(halton(1, 2) - 0.5f) < 1e-5f, "halton(1, 2) == 0.5");
        require(std::abs(halton(2, 2) - 0.25f) < 1e-5f, "halton(2, 2) == 0.25");
        require(std::abs(halton(3, 2) - 0.75f) < 1e-5f, "halton(3, 2) == 0.75");
        require(std::abs(halton(4, 2) - 0.125f) < 1e-5f, "halton(4, 2) == 0.125");

        require(std::abs(halton(1, 3) - 1.0f / 3.0f) < 1e-5f, "halton(1, 3) == 1/3");
        require(std::abs(halton(2, 3) - 2.0f / 3.0f) < 1e-5f, "halton(2, 3) == 2/3");
        require(std::abs(halton(3, 3) - 1.0f / 9.0f) < 1e-5f, "halton(3, 3) == 1/9");

        // Test haltonJitter zero dimension handling
        float jx = 1.0f, jy = 1.0f;
        haltonJitter(0, 0, 1080, jx, jy);
        require(jx == 0.0f && jy == 0.0f, "haltonJitter width=0 must produce 0.0 offsets");

        haltonJitter(0, 1920, 0, jx, jy);
        require(jx == 0.0f && jy == 0.0f, "haltonJitter height=0 must produce 0.0 offsets");

        // Test 16-phase periodicity
        float jx0 = 0.0f, jy0 = 0.0f;
        float jx16 = 0.0f, jy16 = 0.0f;
        haltonJitter(0, 1920, 1080, jx0, jy0);
        haltonJitter(16, 1920, 1080, jx16, jy16);
        require(std::abs(jx0 - jx16) < 1e-7f && std::abs(jy0 - jy16) < 1e-7f,
                "haltonJitter must be periodic with period 16");

        // Verify jitter is strictly within NDC sub-pixel bounds: [-1/W, 1/W] x [-1/H, 1/H]
        for (uint32_t f = 0; f < 32; ++f)
        {
            float x = 0.0f, y = 0.0f;
            haltonJitter(f, 1920, 1080, x, y);
            require(std::abs(x) <= (1.0f / 1920.0f) + 1e-6f, "jitter X must not exceed sub-pixel boundary");
            require(std::abs(y) <= (1.0f / 1080.0f) + 1e-6f, "jitter Y must not exceed sub-pixel boundary");
        }
    }
    std::cout << "  [PASS] Halton sequence and sub-pixel jitter" << std::endl;

    // =========================================================================
    // 2. DLSS Resolution Scaling & Render Size Tests
    // =========================================================================
    {
        require(std::abs(dlssResolutionScale(DLSSMode::UltraPerformance) - 0.333f) < 1e-5f, "UltraPerf scale == 0.333");
        require(std::abs(dlssResolutionScale(DLSSMode::Performance) - 0.500f) < 1e-5f, "Perf scale == 0.500");
        require(std::abs(dlssResolutionScale(DLSSMode::Balanced) - 0.580f) < 1e-5f, "Balanced scale == 0.580");
        require(std::abs(dlssResolutionScale(DLSSMode::Quality) - 0.667f) < 1e-5f, "Quality scale == 0.667");
        require(std::abs(dlssResolutionScale(DLSSMode::DLAA) - 1.000f) < 1e-5f, "DLAA scale == 1.000");
        require(std::abs(dlssResolutionScale(DLSSMode::Disabled) - 1.000f) < 1e-5f, "Disabled scale == 1.000");

        // Test 4K (3840x2160) scaling
        uint32_t rw = 0, rh = 0;
        dlssRenderSize(DLSSMode::Performance, 3840, 2160, rw, rh);
        require(rw == 1920 && rh == 1080, "4K DLSS Performance must render at exactly 1920x1080");

        // Verify that render dimensions are always even numbers (required by video/scaler codecs)
        dlssRenderSize(DLSSMode::Quality, 1921, 1081, rw, rh);
        require((rw % 2 == 0) && (rh % 2 == 0), "render size dimensions must always be even numbers");

        dlssRenderSize(DLSSMode::Balanced, 2560, 1440, rw, rh);
        require((rw % 2 == 0) && (rh % 2 == 0), "1440p Balanced render dimensions must be even");
    }
    std::cout << "  [PASS] DLSS resolution scaling and render sizing" << std::endl;

    // =========================================================================
    // 3. NGX PerfQuality Mapping Tests
    // =========================================================================
    {
        require(ngxPerfQualityValue(DLSSMode::UltraPerformance) == 3, "NGX UltraPerf value == 3");
        require(ngxPerfQualityValue(DLSSMode::Performance) == 0, "NGX MaxPerf value == 0");
        require(ngxPerfQualityValue(DLSSMode::Balanced) == 1, "NGX Balanced value == 1");
        require(ngxPerfQualityValue(DLSSMode::Quality) == 2, "NGX MaxQuality value == 2");
        require(ngxPerfQualityValue(DLSSMode::DLAA) == 5, "NGX DLAA value == 5");
        require(ngxPerfQualityValue(DLSSMode::Disabled) == 2, "NGX Disabled fallback == 2");
    }
    std::cout << "  [PASS] NGX PerfQuality value mapping" << std::endl;

    // =========================================================================
    // 4. G-Buffer Palette Distance Delta Tests
    // =========================================================================
    {
        std::vector<uint32_t> emptyPalette;
        const uint8_t testPixel[4] = { 100, 150, 200, 255 };
        require(nearestGBufferPaletteDelta(emptyPalette, testPixel) == 256,
                "empty palette must return max delta 256");

        // Palette with exact match (0xAABBGGRR in memory: byte 0=R, 1=G, 2=B, 3=A)
        // testPixel: R=100, G=150, B=200, A=255 -> 0xFFC89664
        uint32_t matchColor = 100u | (150u << 8) | (200u << 16) | (255u << 24);
        std::vector<uint32_t> palette = { 0x00000000, matchColor, 0xFFFFFFFF };
        require(nearestGBufferPaletteDelta(palette, testPixel) == 0,
                "exact color in palette must return delta 0");

        // 1-bit difference in Red component
        const uint8_t offByOnePixel[4] = { 101, 150, 200, 255 };
        require(nearestGBufferPaletteDelta(palette, offByOnePixel) == 1,
                "1-bit difference must return delta 1");

        // Difference in Alpha component
        const uint8_t alphaDiffPixel[4] = { 100, 150, 200, 250 };
        require(nearestGBufferPaletteDelta(palette, alphaDiffPixel) == 5,
                "alpha difference of 5 must return delta 5");
    }
    std::cout << "  [PASS] G-Buffer palette delta computation" << std::endl;

    // =========================================================================
    // 5. G-buffer sRGB decode used by diffuse validation palettes
    // =========================================================================
    {
        require(decodeSrgbByte(0) == 0, "sRGB zero must remain linear zero");
        require(decodeSrgbByte(255) == 255, "sRGB one must remain linear one");
        require(decodeSrgbByte(128) == 55,
                "sRGB midpoint 128 must decode to linear UNORM 55");
        require(std::abs(decodeSrgbChannel(0.5f) - 0.214041f) < 0.00001f,
                "sRGB float midpoint must use the standard transfer function");
    }
    std::cout << "  [PASS] G-Buffer sRGB diffuse validation decode" << std::endl;

    // =========================================================================
    // 6. Bounded live-generation retry circuit
    // =========================================================================
    {
        require(liveGBufferRetryDelayMilliseconds(0) == 0,
                "no failure must not schedule a retry delay");
        require(liveGBufferShouldRetry(1) && liveGBufferRetryDelayMilliseconds(1) == 1000,
                "first failure must retry after one second");
        require(liveGBufferShouldRetry(2) && liveGBufferRetryDelayMilliseconds(2) == 2000,
                "second failure must retry after two seconds");
        require(!liveGBufferShouldRetry(3),
                "third consecutive failure must open the frame-pacing circuit");
    }
    std::cout << "  [PASS] Bounded live G-Buffer retry circuit" << std::endl;

    // =========================================================================
    // 7. Live G-Buffer Raster Sizing & Aspect Clamping Tests
    // =========================================================================
    {
        uint32_t w = 0, h = 0;
        // Square aspect ratio
        liveGBufferRasterSize(1.0f, 256, w, h);
        require(w == 256 && h == 256, "aspect 1.0f with longestSide 256 must yield 256x256");

        // 2:1 Landscape aspect ratio
        liveGBufferRasterSize(2.0f, 256, w, h);
        require(w == 256 && h == 128, "aspect 2.0f with longestSide 256 must yield 256x128");

        // 1:2 Portrait aspect ratio
        liveGBufferRasterSize(0.5f, 256, w, h);
        require(w == 128 && h == 256, "aspect 0.5f with longestSide 256 must yield 128x256");

        // Clamp longestSide lower bound (128) and upper bound (1024)
        liveGBufferRasterSize(1.0f, 64, w, h);
        require(w == 128 && h == 128, "longestSide 64 must be clamped to 128");

        liveGBufferRasterSize(1.0f, 2048, w, h);
        require(w == 1024 && h == 1024, "longestSide 2048 must be clamped to 1024");

        // Clamp aspect ratio bounds [0.25, 4.0]
        liveGBufferRasterSize(10.0f, 256, w, h);
        require(w == 256 && h == 64, "aspect > 4.0 must clamp to 4.0 (256x64)");

        liveGBufferRasterSize(0.01f, 256, w, h);
        require(w == 64 && h == 256, "aspect < 0.25 must clamp to 0.25 (64x256)");
    }
    std::cout << "  [PASS] Live G-Buffer raster sizing and clamping" << std::endl;

    // =========================================================================
    // 6. Asynchronous presentation transform congruence
    // =========================================================================
    {
        float captured[16] = {};
        float current[16] = {};
        captured[0] = captured[5] = captured[10] = captured[15] = 1.f;
        current[0] = current[5] = current[10] = current[15] = 1.f;
        require(matrixMaxDelta(captured, current, 16) == 0.f,
                "identical presentation matrices must have zero delta");
        current[12] = 0.00009f;
        require(matrixMaxDelta(captured, current, 16) < 0.0001f,
                "sub-threshold presentation drift must remain compatible");
        current[7] = -0.002f;
        require(std::abs(matrixMaxDelta(captured, current, 16) - 0.002f) < 1e-7f,
                "matrix delta must detect the largest camera/object change");
    }
    std::cout << "  [PASS] Asynchronous presentation transform congruence" << std::endl;

    // =========================================================================
    // 7. Camera-motion presentation settling
    // =========================================================================
    {
        require(!liveSceneCameraSettled(0.001f, 1000),
                "moving camera must retain ordinary OpenGL alpha");
        require(!liveSceneCameraSettled(0.f, liveSceneCameraSettleMilliseconds - 1),
                "unchanged camera must complete its settling interval");
        require(liveSceneCameraSettled(0.f, liveSceneCameraSettleMilliseconds),
                "stable camera may resume D3D12 replacement after settling");
    }
    std::cout << "  [PASS] Camera-motion presentation settling" << std::endl;

    // =========================================================================
    // 8. Automatic live-scene candidate priority
    // =========================================================================
    {
        require(liveSceneCandidatePriority(true, true, true) < liveSceneCandidatePriority(false, true, true),
                "selected compatible alpha owner must have first priority");
        require(liveSceneCandidatePriority(false, true, true) < liveSceneCandidatePriority(true, true, false),
                "a replacement-compatible alpha owner must precede incompatible alpha");
        require(liveSceneCandidatePriority(true, true, false) < liveSceneCandidatePriority(true, false, false),
                "selected alpha context must precede selected opaque context");
        require(liveSceneCandidatePriority(false, true, false) < liveSceneCandidatePriority(false, false, false),
                "unselected alpha context must not be starved by opaque context");
        require(liveSceneReplacementCandidateInWindow(0, 0, 2) &&
                liveSceneReplacementCandidateInWindow(1, 0, 2) &&
                !liveSceneReplacementCandidateInWindow(2, 0, 2),
                "a two-owner capture window must admit exactly its first two compatible owners");
        require(!liveSceneReplacementCandidateInWindow(0, 1, 2) &&
                liveSceneReplacementCandidateInWindow(1, 1, 2) &&
                liveSceneReplacementCandidateInWindow(2, 1, 2),
                "candidate failover must advance the complete multi-owner window");
        require(liveSceneReplacementOwnerAdmitted(true, true, 0, 2) &&
                !liveSceneReplacementOwnerAdmitted(true, false, 0, 2),
                "an explicit selection must admit only selected compatible alpha owners");
        require(liveSceneReplacementOwnerAdmitted(false, false, 1, 2),
                "automatic capture may admit an unselected alpha owner when no selection exists");
        require(!liveSceneReplacementOwnerAdmitted(false, false, 2, 2),
                "automatic alpha ownership must remain bounded by its owner window");
        require(!liveGBufferRequiresAutomaticGenerationRebuild(true, true),
                "same-object scene asset changes must wait for an explicit rebuild to protect frame pacing");
        require(liveGBufferRequiresAutomaticGenerationRebuild(true, false),
                "a changed scene object set must still invalidate immediately");
        require(liveGBufferRequiresAutomaticGenerationRebuild(false, true),
                "selected-object diagnostics must preserve automatic generation updates");
        require(liveGBufferSceneSignaturePending(true, true, true, false),
                "a same-object scene signature change must latch ordinary-renderer ownership");
        require(liveGBufferSceneSignaturePending(true, true, false, true),
                "the scene signature latch must survive a transient return to the retained LOD");
        require(!liveGBufferSceneSignaturePending(true, false, true, true) &&
                !liveGBufferSceneSignaturePending(false, true, true, true),
                "object-set invalidation and selected-object mode must not use the scene signature latch");
        require(!liveGBufferSceneHotRefreshReady(true, true, true, 2999, 1000, true) &&
                liveGBufferSceneHotRefreshReady(true, true, true, 3000, 1000, true),
                "a pending same-object generation must remain on GL until its signature is stable for two seconds");
        require(!liveGBufferSceneHotRefreshReady(true, true, true, 4000, 1000, false) &&
                !liveGBufferSceneHotRefreshReady(true, false, true, 4000, 1000, true) &&
                !liveGBufferSceneHotRefreshReady(false, true, true, 4000, 1000, true),
                "hot refresh must wait for idle private slots and remain confined to the same-object scene path");
        require(liveGBufferSceneHotRefreshNeedsAssetRecapture(true, 42, 42) &&
                liveGBufferSceneHotRefreshNeedsAssetRecapture(true, 43, 42) &&
                !liveGBufferSceneHotRefreshNeedsAssetRecapture(false, 42, 42),
                "any observed mismatch must recapture draw identities and transform bases even if the settled hash returns to the retained value");
        require(!liveSceneInitialGenerationRequested(false, false, false, false),
                "an armed scene batch without a consumer must not allocate before replacement mode is known");
        require(liveSceneInitialGenerationRequested(true, false, false, false) &&
                liveSceneInitialGenerationRequested(false, true, false, false) &&
                liveSceneInitialGenerationRequested(false, false, true, false) &&
                liveSceneInitialGenerationRequested(false, false, false, true),
                "each visible consumer and the explicit rebuild must authorize initial generation allocation");
    }
    std::cout << "  [PASS] Automatic live-scene alpha candidate priority" << std::endl;

    // =========================================================================
    // 9. Sorted-alpha replacement ownership boundary
    // =========================================================================
    {
        require(liveSceneReplacementSupported(1, 1, true),
                "one presentation-compatible alpha draw may use its replacement boundary");
        require(!liveSceneReplacementSupported(1, 1, false),
                "a lit or otherwise unresolved alpha material must retain Firestorm rendering");
        require(!liveSceneReplacementSupported(0, 0, true),
                "a generation without alpha must retain ordinary OpenGL");
        require(liveSceneReplacementSupported(2, 2, true),
                "multiple owners may use independent sorted boundaries");
        require(liveSceneReplacementSupported(1, 2, true),
                "multiple materials from one owner may use independent private rasters");
        require(!liveSceneReplacementSupported(1, 2, true, false),
                "duplicate or invalid draw identities must retain ordinary OpenGL");
    }
    std::cout << "  [PASS] Live-scene sorted-alpha replacement ownership gate" << std::endl;

    // =========================================================================
    // 10. Same-frame replacement raster capacity
    // =========================================================================
    {
        require(liveSceneReplacementDrawAdmitted(true, 0, 3) &&
                liveSceneReplacementDrawAdmitted(true, 2, 3),
                "the first three compatible draws must receive stable D3D12 ownership");
        require(!liveSceneReplacementDrawAdmitted(true, 3, 3) &&
                !liveSceneReplacementDrawAdmitted(true, 8, 3),
                "compatible draws beyond raster capacity must remain on Firestorm OpenGL");
        require(!liveSceneReplacementDrawAdmitted(false, 0, 3),
                "an unresolved material must remain on Firestorm even when capacity is available");
        require(!liveSceneReplacementDrawAdmitted(true, 0, 0),
                "zero raster capacity must never authorize visible replacement");
    }
    std::cout << "  [PASS] Deterministic live-scene replacement capacity" << std::endl;

    // =========================================================================
    // 11. Face-edit interaction ownership
    // =========================================================================
    {
        require(liveSceneReplacementInteractionSupported(false),
                "ordinary world rendering may use visible D3D12 replacement");
        require(!liveSceneReplacementInteractionSupported(true),
                "texture-entry face edit must retain Firestorm OpenGL alpha");
    }
    std::cout << "  [PASS] Live-scene face-edit OpenGL fallback gate" << std::endl;

    // =========================================================================
    // 12. Per-material face identity
    // =========================================================================
    {
        require(liveSceneFaceBit(0) == 1ull && liveSceneFaceBit(5) == 32ull,
                "valid texture-entry faces must map to stable identity bits");
        require(liveSceneFaceBit(-1) == 0 && liveSceneFaceBit(64) == 0,
                "unrepresentable faces must force ordinary-renderer fallback");
        const uint64_t retained = liveSceneFaceBit(1) | liveSceneFaceBit(4);
        require(liveSceneDrawIdentityMatches(retained, retained),
                "the exact retained face set must match its Firestorm draw");
        require(!liveSceneDrawIdentityMatches(retained, liveSceneFaceBit(1)),
                "a partial Firestorm batch must not suppress a combined D3D12 group");
        require(!liveSceneDrawIdentityMatches(0, 0),
                "an unavailable face identity must never authorize suppression");
    }
    std::cout << "  [PASS] Per-material Firestorm/D3D12 face identity" << std::endl;

    // =========================================================================
    // 13. Exact render-VBO index normalization
    // =========================================================================
    {
        uint16_t local = 99;
        require(liveSceneLocalRenderIndex(120, 120, 8, local) && local == 0,
                "the first shared-VBO index must map to private vertex zero");
        require(liveSceneLocalRenderIndex(127, 120, 8, local) && local == 7,
                "the final shared-VBO index must map inside the private face slice");
        require(!liveSceneLocalRenderIndex(119, 120, 8, local) && local == 0,
                "an index before the face slice must reject D3D12 replacement");
        require(!liveSceneLocalRenderIndex(128, 120, 8, local) && local == 0,
                "an index after the face slice must reject D3D12 replacement");
        require(!liveSceneLocalRenderIndex(120, 120, 0, local),
                "an empty render slice must reject D3D12 replacement");
        require(liveSceneLocalRenderIndex(122, 120, 3, local) && local == 2 &&
                !liveSceneLocalRenderIndex(123, 120, 3, local),
                "a padded four-vertex VBO slice must only address its three copied source vertices");
    }
    std::cout << "  [PASS] Exact render-VBO face index normalization" << std::endl;

    // =========================================================================
    // 14. Per-face replacement geometry congruence
    // =========================================================================
    {
        require(liveSceneSingleFaceIdentity(liveSceneFaceBit(7)) &&
                !liveSceneSingleFaceIdentity(0) &&
                !liveSceneSingleFaceIdentity(liveSceneFaceBit(1) | liveSceneFaceBit(4)),
                "visible replacement must carry exactly one texture-entry face identity");
        const float retained[3] = { 128.0f, 64.0f, 23.0f };
        const float exact[3] = { 128.0f, 64.0f, 23.0f };
        const float withinTolerance[3] = { 128.006f, 64.0f, 23.0f };
        const float detached[3] = { 128.02f, 64.0f, 23.0f };
        const float invalid[3] = { NAN, 64.0f, 23.0f };
        float distance = -1.f;
        require(liveSceneGeometryCenterCongruent(retained, exact, 0.01f, distance) &&
                std::abs(distance) < 1e-6f,
                "an exact retained/current face center must authorize replacement");
        require(liveSceneGeometryCenterCongruent(retained, withinTolerance, 0.01f, distance) &&
                distance > 0.005f && distance < 0.007f,
                "small floating-point center drift must remain inside the replacement tolerance");
        require(!liveSceneGeometryCenterCongruent(retained, detached, 0.01f, distance) &&
                distance > 0.019f,
                "a detached retained face must fall back to Firestorm before suppression");
        require(!liveSceneGeometryCenterCongruent(retained, invalid, 0.01f, distance) && distance < 0.f,
                "non-finite geometry must never authorize visible replacement");
    }
    std::cout << "  [PASS] Per-face replacement geometry congruence" << std::endl;

    // =========================================================================
    // 15. Mixed-material alpha depth validation
    // =========================================================================
    {
        require(gbufferCompositeDepthAccepted(0, false, true, 0.f),
                "an exact opaque depth validation must pass");
        require(gbufferCompositeDepthAccepted(1, true, true, 0.0082f),
                "one bounded mixed-alpha interpolation outlier may pass when all owner targets match");
        require(!gbufferCompositeDepthAccepted(2, true, true, 0.0082f),
                "multiple depth failures must remain rejected");
        require(!gbufferCompositeDepthAccepted(1, false, true, 0.0082f),
                "an opaque-only batch must not use the alpha outlier allowance");
        require(!gbufferCompositeDepthAccepted(1, true, false, 0.0082f),
                "a material, motion or hybrid mismatch must reject the depth outlier");
        require(!gbufferCompositeDepthAccepted(1, true, true, 0.0101f),
                "an outlier beyond the calibrated bound must remain rejected");
    }
    std::cout << "  [PASS] Mixed-material alpha depth validation" << std::endl;

    // =========================================================================
    // 16. Material-target preflight coverage policy
    // =========================================================================
    {
        require(gbufferMaterialTargetAccepted(true, true, true, false),
                "a matching covered opaque target must pass");
        require(gbufferMaterialTargetAccepted(true, false, false, false),
                "an empty target may pass when the CPU projection also has no coverage");
        require(gbufferMaterialTargetAccepted(true, false, true, true),
                "a transparent alpha-blend sample may produce an empty GPU target despite geometry coverage");
        require(!gbufferMaterialTargetAccepted(true, false, true, false),
                "opaque and alpha-mask geometry coverage must still produce a matching GPU pixel");
        require(!gbufferMaterialTargetAccepted(false, true, true, true),
                "a failed readback must reject even an otherwise matching alpha-blend target");
    }
    std::cout << "  [PASS] Material-target preflight coverage policy" << std::endl;

    // =========================================================================
    // 17. Opaque/Alpha Draw Ordering & Camera-Depth Tests
    // =========================================================================
    {
        const float identity[16] = {
            1.f, 0.f, 0.f, 0.f,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f
        };
        const float nearCenter[3] = { 0.f, 0.f, 0.2f };
        const float farCenter[3] = { 0.f, 0.f, 0.8f };
        require(std::abs(gbufferGroupDepth(nearCenter, identity) - 0.2f) < 1e-6f,
                "identity clip depth must preserve near center Z");
        require(std::abs(gbufferGroupDepth(farCenter, identity) - 0.8f) < 1e-6f,
                "identity clip depth must preserve far center Z");

        std::vector<GBufferDrawSortKey> keys = {
            { 0, true, 0.2f }, { 1, false, 0.7f }, { 2, true, 0.8f },
            { 3, false, 0.1f }, { 4, true, 0.8f }
        };
        const auto forward = gbufferDrawOrder(keys);
        require(forward == std::vector<std::size_t>({ 1, 3, 2, 4, 0 }),
                "opaque draws must remain first and alpha draws must be stable far-to-near");
        keys[0].depth = 0.9f;
        keys[2].depth = 0.1f;
        keys[4].depth = 0.1f;
        const auto reversed = gbufferDrawOrder(keys);
        require(reversed == std::vector<std::size_t>({ 1, 3, 0, 2, 4 }),
                "camera-relative depth changes must reverse transparent draw ownership");
    }
    std::cout << "  [PASS] G-Buffer opaque/alpha camera-depth draw ordering" << std::endl;

    // =========================================================================
    // 18. G-Buffer Reference & Packaging Logic Tests
    // =========================================================================
    {
        using namespace firedodo_gbuffer;

        // Bit packing tests
        require(packMaterialFlags(0, false, 0) == 0, "default material flags");
        require(packMaterialFlags(0, true, 0) == 128, "fullbright flag high bit");
        require(packMaterialFlags(2, false, 0) == 2, "alpha mode masked to 2 bits");
        require(packMaterialFlags(3, false, 31) == 127, "max glow (31<<2 = 124) + alpha mode 3 = 127");
        require(packMaterialFlags(3, true, 31) == 255, "all flags set == 255");

        // Glow quantization
        require(quantizeMaterialGlow(0.0f) == 0, "0.0f glow -> 0");
        require(quantizeMaterialGlow(1.0f) == 31, "1.0f glow -> 31");
        require(quantizeMaterialGlow(-0.5f) == 0, "negative glow clamped to 0");
        require(quantizeMaterialGlow(2.0f) == 31, "excessive glow clamped to 31");

        // Shininess response
        require(legacyShinyResponse(0) == 0.0f, "shiny 0 -> 0.0");
        require(legacyShinyResponse(1) == 0.25f, "shiny 1 -> 0.25");
        require(legacyShinyResponse(2) == 0.50f, "shiny 2 -> 0.50");
        require(legacyShinyResponse(3) == 0.75f, "shiny 3 -> 0.75");
        require(legacyShinyResponse(7) == 0.75f, "shiny 7 masked to 3 -> 0.75");

        // Coverage and bump packing
        require(packCoverageAndBump(0, 0) == 0, "0 cutoff, 0 bump -> 0");
        require(packCoverageAndBump(255, 31) == 0xFF1F, "255 cutoff, 31 bump -> 0xFF1F");
        require(packCoverageAndBump(128, 1) == 32769u, "128 cutoff, 1 bump -> 32769");
    }
    std::cout << "  [PASS] G-Buffer reference bit-packing and quantization" << std::endl;

    {
        using firedodo_bridge::liveSceneLitAlphaSupported;
        require(liveSceneLitAlphaSupported(false,true,true,false,false,false,0,0,0), "plain lit alpha admitted");
        require(!liveSceneLitAlphaSupported(true,true,true,false,false,false,0,0,0), "fullbright retains its existing path");
        require(!liveSceneLitAlphaSupported(false,false,true,false,false,false,0,0,0), "opaque is not lit alpha");
        require(!liveSceneLitAlphaSupported(false,true,false,false,false,false,0,0,0), "missing normals/colors retain GL");
        require(!liveSceneLitAlphaSupported(false,true,true,true,false,false,0,0,0), "LLMaterial shader retains GL");
        require(!liveSceneLitAlphaSupported(false,true,true,false,true,false,0,0,0), "normal map retains GL");
        require(!liveSceneLitAlphaSupported(false,true,true,false,false,true,0,0,0), "specular map retains GL");
        require(!liveSceneLitAlphaSupported(false,true,true,false,false,false,1,0,0), "glow retains GL");
        require(!liveSceneLitAlphaSupported(false,true,true,false,false,false,0,1,0), "shiny retains GL");
        require(!liveSceneLitAlphaSupported(false,true,true,false,false,false,0,0,1), "bump retains GL");
    }
    std::cout << "  [PASS] Simple lit alpha admission and unsupported-material fallback" << std::endl;
    {
        require(liveSceneAlphaNeedsOwnGroup(true, false, false, .5f),
                "plain transparent cube faces must not merge despite identical texture entries");
        require(liveSceneAlphaNeedsOwnGroup(true, true, false, 1.f),
                "authored blend with opaque vertex alpha still needs face identity");
        require(!liveSceneAlphaNeedsOwnGroup(true, false, false, 1.f) &&
                !liveSceneAlphaNeedsOwnGroup(true, false, true, .5f) &&
                !liveSceneAlphaNeedsOwnGroup(false, false, false, .5f),
                "opaque, masked and selected-object diagnostic batching must stay unchanged");

        // Reproduce six equal material entries on one cube. The same grouping
        // policy drives scene-budget estimation and actual retained capture.
        const auto cubeGroups = [](bool scene, float alpha)
        {
            std::vector<uint64_t> groups;
            for (int face = 0; face < 6; ++face)
            {
                if (groups.empty() || liveSceneAlphaNeedsOwnGroup(scene, false, false, alpha))
                    groups.push_back(liveSceneFaceBit(face));
                else groups.front() |= liveSceneFaceBit(face);
            }
            return groups;
        };
        const auto captured = cubeGroups(true, .5f);
        require(captured.size() == 6, "transparent cube must reserve and capture six groups, not one");
        require(cubeGroups(true, 1.f) == std::vector<uint64_t>{63} &&
                cubeGroups(false, .5f) == std::vector<uint64_t>{63},
                "opaque and diagnostic cubes must retain one merged six-face group");
        size_t privateDraws = 0, glDraws = 0;
        for (size_t face = 0; face < captured.size(); ++face)
        {
            require(captured[face] == liveSceneFaceBit(static_cast<int>(face)) &&
                    liveSceneSingleFaceIdentity(captured[face]),
                    "each equal-material cube face must retain a unique single-bit draw identity");
            if (liveSceneReplacementDrawAdmitted(true, face, 3)) ++privateDraws;
            else ++glDraws;
        }
        require(privateDraws == 3 && glDraws == 3,
                "six equal cube faces must yield three private draws and three GL capacity fallbacks");
        require(!liveSceneSingleFaceIdentity(63),
                "the old merged cube must still be rejected rather than suppressing unrelated faces");
    }
    std::cout << "  [PASS] Six identical alpha cube faces: grouping, budget and three-slot fallback" << std::endl;
    {
        const float logicalAspect = 3841.f / 1978.f;
        float scale[2] = {};
        liveGBufferViewportScale(true, logicalAspect, 2228, 1147, scale);
        require(scale[0] == 1.f && scale[1] == 1.f,
                "replacement must not refit the logical aspect into the rounded DLSS target");
        liveGBufferViewportScale(false, logicalAspect, 2228, 1147, scale);
        require(scale[0] < 1.f && scale[1] == 1.f,
                "diagnostic fitting reproduces the old fractional-width replacement bug");
        require(2228.f * scale[0] < 2227.5f,
                "logged window/target pair must reproduce the reported 2227-pixel private width");
        liveGBufferViewportScale(true, .7f, 777, 1148, scale);
        require(scale[0] == 1.f && scale[1] == 1.f, "portrait replacement must also use exact pixels");
        const int viewport[4] = {0,0,2228,1147};
        require(liveSceneReplacementRasterMatches(2228,1147,2228,1147,viewport), "exact active target admitted");
        require(!liveSceneReplacementRasterMatches(1024,527,2228,1147,viewport), "mode-toggle resize retains GL");
        require(!liveSceneReplacementRasterMatches(2227,1147,2228,1147,viewport), "one-pixel mismatch retains GL");
        require(!liveSceneReplacementRasterMatches(2228,1148,2228,1147,viewport), "height resize retains GL");
        const int offset[4] = {1,0,2228,1147}, logical[4] = {0,0,3841,1978};
        require(!liveSceneReplacementRasterMatches(2228,1147,2228,1147,offset) &&
                !liveSceneReplacementRasterMatches(2228,1147,2228,1147,logical) &&
                !liveSceneReplacementRasterMatches(0,0,0,0,viewport),
                "unsupported viewport or empty targets must not suppress GL");
    }
    std::cout << "  [PASS] Exact replacement sample grid and resize fallback" << std::endl;
    {
        require(liveSceneNormalAlphaSupported(false,true,true,true,true,true,false,0,0,0),
                "normal-only legacy alpha with valid tangent inputs admitted");
        require(!liveSceneNormalAlphaSupported(true,true,true,true,true,true,false,0,0,0) &&
                !liveSceneNormalAlphaSupported(false,false,true,true,true,true,false,0,0,0),
                "fullbright and opaque normal materials stay GL");
        require(!liveSceneNormalAlphaSupported(false,true,false,true,true,true,false,0,0,0) &&
                !liveSceneNormalAlphaSupported(false,true,true,false,true,true,false,0,0,0),
                "missing vertex normals/colors/tangents/normal UVs stay GL");
        require(!liveSceneNormalAlphaSupported(false,true,true,true,false,true,false,0,0,0) &&
                !liveSceneNormalAlphaSupported(false,true,true,true,true,false,false,0,0,0),
                "a real legacy normal material is required");
        require(!liveSceneNormalAlphaSupported(false,true,true,true,true,true,true,0,0,0) &&
                !liveSceneNormalAlphaSupported(false,true,true,true,true,true,false,1,0,0) &&
                !liveSceneNormalAlphaSupported(false,true,true,true,true,true,false,0,1,0) &&
                !liveSceneNormalAlphaSupported(false,true,true,true,true,true,false,0,0,1),
                "specular, glow, shiny and legacy bump remain GL");
    }
    std::cout << "  [PASS] Normal-only alpha admission and unsupported-material fallback" << std::endl;
    require(liveSceneSpecularCoverageSupported(.5f,true,true) &&
            !liveSceneSpecularCoverageSupported(.5f,true,false) &&
            !liveSceneSpecularCoverageSupported(.5f,false,true) &&
            !liveSceneSpecularCoverageSupported(0.f,true,true) &&
            !liveSceneSpecularCoverageSupported(1.f/255.f,true,true),
            "unsupported diffuse filtering and vertex coverage retain GL");
    require(liveSceneSpecularAlphaSupported(false,true,true,true,true,true,true,true,true,0,0,0),
            "normal/specular legacy alpha admitted");
    require(!liveSceneSpecularAlphaSupported(false,true,true,true,true,true,true,false,true,0,0,0) &&
            !liveSceneSpecularAlphaSupported(false,true,true,true,true,true,true,true,false,0,0,0) &&
            !liveSceneSpecularAlphaSupported(false,true,true,false,true,true,true,true,true,0,0,0) &&
            !liveSceneSpecularAlphaSupported(true,true,true,true,true,true,true,true,true,0,0,0) &&
            !liveSceneSpecularAlphaSupported(false,true,true,true,true,true,true,true,true,1,0,0),
            "varying alpha, missing UV2/tangent for mapped normal, fullbright and glow retain GL");
    require(liveSceneSpecularAlphaSupported(false,true,true,false,true,false,true,true,true,0,0,0) &&
            !liveSceneSpecularAlphaSupported(false,true,false,false,true,false,true,true,true,0,0,0) &&
            !liveSceneSpecularAlphaSupported(false,true,true,false,true,false,true,true,false,0,0,0),
            "smooth specular requires vertex normals/colors and UV2, but not tangent or UV1");
    std::cout << "  [PASS] Specular alpha admission and unsupported-input fallback" << std::endl;
    {
        // Exhaust every combination of D3D readiness, sample ownership and
        // GL release for three slots, with each round-robin starting point.
        for (unsigned bits = 0; bits < 512; ++bits)
        for (unsigned next = 0; next < 3; ++next)
        {
            bool eligible[3] = {}, released[3] = {};
            unsigned eligibilityReads[3] = {}, releaseReads[3] = {};
            for (unsigned i = 0; i < 3; ++i)
            {
                const unsigned state = (bits >> (3*i)) & 7;
                eligible[i] = (state & 1) && !(state & 2);
                released[i] = (state & 4) != 0;
            }
            unsigned expected = 3;
            for (unsigned offset = 0; offset < 3; ++offset)
            {
                const unsigned i = (next + offset) % 3;
                if (eligible[i] && released[i]) { expected = i; break; }
            }
            if (expected == 3)
                for (unsigned offset = 0; offset < 3; ++offset)
                {
                    const unsigned i = (next + offset) % 3;
                    if (eligible[i]) { expected = i; break; }
                }
            const auto selected = selectLiveRasterSlot(3, next,
                [&](unsigned i) { ++eligibilityReads[i]; return eligible[i]; },
                [&](unsigned i) { ++releaseReads[i]; return released[i]; });
            require(selected.index == expected, "prefer released slots; retain ordered fallback or busy sentinel");
            unsigned firstEligible = 3;
            for (unsigned offset = 0; offset < 3; ++offset)
            {
                const unsigned i = (next + offset) % 3;
                if (eligible[i]) { firstEligible = i; break; }
            }
            const auto expectedChoice = expected == 3 ? LiveRasterSlotChoice::Busy :
                !released[expected] ? LiveRasterSlotChoice::PendingRelease :
                expected == firstEligible ? LiveRasterSlotChoice::FirstReleased :
                LiveRasterSlotChoice::AlternateReleased;
            require(selected.choice == expectedChoice,
                    "selection telemetry must classify the existing reads without changing selection");
            const auto releasedOnly = selectLiveRasterSlot(3, next,
                [&](unsigned i) { return eligible[i]; },
                [&](unsigned i) { return released[i]; }, true);
            const bool defer = expected != 3 && !released[expected];
            require(releasedOnly.index == (defer ? 3u : expected) &&
                releasedOnly.choice == (defer ? LiveRasterSlotChoice::ReleaseDeferred : expectedChoice),
                "released-only keeps released choices and busy distinct from intentional GL-release deferral");
            for (unsigned i = 0; i < 3; ++i)
                require(eligibilityReads[i] <= 1 && releaseReads[i] <= 1 &&
                        (eligible[i] || releaseReads[i] == 0),
                        "bounded reads and no GL release check for an ineligible slot");
        }
    }
    {
        firedodo_perf::State perf;
        perf.recordRasterSelection(static_cast<unsigned>(LiveRasterSlotChoice::ReleaseDeferred));
        require(perf.rasterSelections[4]==0,"disabled release deferral telemetry is inert");
        perf.enabled=true;
        perf.recordRasterSelection(static_cast<unsigned>(LiveRasterSlotChoice::ReleaseDeferred));
        require(perf.rasterSelections[4]==1 && perf.rasterSelections[3]==0 && perf.failedSubmissions==0,
            "intentional release deferral is neither producer busy nor submission failure");
        perf.clearWindow();
        require(perf.rasterSelections[4]==0,"release deferral resets with performance window");
        const auto empty=selectLiveRasterSlot(0,0,[](unsigned){return true;},[](unsigned){return true;},true);
        require(empty.index==0 && empty.choice==LiveRasterSlotChoice::Busy,"empty released-only pool remains busy");
    }
    std::cout << "  [PASS] GL-release-aware raster selection: 1536 states in both policies, ordered fallback, intentional deferral and ownership" << std::endl;
    {
        // Exhaust D3D readiness, pending readback, GL release and a prefetched
        // presentation lease independently for each of the three raster slots.
        for (unsigned bits = 0; bits < 4096; ++bits)
        for (unsigned next = 0; next < 3; ++next)
        {
            bool eligible[3] = {}, released[3] = {}, leased[3] = {};
            unsigned eligibleReads[3] = {}, releaseReads[3] = {}, leaseReads[3] = {};
            for (unsigned i = 0; i < 3; ++i)
            {
                const unsigned state = (bits >> (4*i)) & 15;
                eligible[i] = (state & 1) && !(state & 2);
                released[i] = (state & 4) != 0;
                leased[i] = (state & 8) != 0;
            }
            std::vector<unsigned> expected;
            for (unsigned offset = 0; offset < 3; ++offset)
            {
                const unsigned i = (next + offset) % 3;
                if (eligible[i] && released[i] && !leased[i]) expected.push_back(i);
            }
            const auto plan = planLiveRasterPair(3, next,
                [&](unsigned i) { ++eligibleReads[i]; return eligible[i]; },
                [&](unsigned i) { ++releaseReads[i]; return released[i]; },
                [&](unsigned i) { ++leaseReads[i]; return leased[i]; });
            require(plan.valid == (expected.size() >= 2), "pair needs two independently reusable slots");
            if (plan.valid)
                require(plan.first == expected[0] && plan.second == expected[1] && plan.first != plan.second,
                        "pair follows round-robin order with distinct outputs");
            else
                require(plan.first == 3 && plan.second == 3, "failed pair publishes no partial reservation");
            for (unsigned i = 0; i < 3; ++i)
                require(eligibleReads[i] <= 1 && releaseReads[i] <= 1 && leaseReads[i] <= 1 &&
                        (!leased[i] || (eligibleReads[i] == 0 && releaseReads[i] == 0)) &&
                        (eligible[i] || releaseReads[i] == 0),
                        "pair planning is bounded and does not inspect owned or ineligible slot fences");
        }
        unsigned reads = 0;
        const auto query = [&](unsigned) { ++reads; return true; };
        for (unsigned count = 0; count < 2; ++count)
        {
            const auto plan = planLiveRasterPair(count, 0, query, query, query);
            require(!plan.valid && plan.first == count && plan.second == count && reads == 0,
                    "undersized pools fail without invoking callbacks");
        }
    }
    std::cout << "  [PASS] Two-draw slot planning: 12288 states, leases and all-or-nothing fallback" << std::endl;
    {
        auto& perf=firedodo_perf::state();
        perf.clearWindow(); perf.enabled=false;
        perf.recordPairAdmission(false,{1,1,1,0},0);
        perf.recordPairAdmission(true,{0,0,0,0},2);
        require(!perf.pairAdmissionAccepted && !perf.pairAdmissionRejected &&
            perf.pairAdmissionBlocked==std::array<unsigned,4>{},"disabled pair admission telemetry is inert");
        perf.enabled=true;
        perf.recordPairAdmission(false,{1,1,1,0},0);
        perf.recordPairAdmission(false,{0,1,0,1},1);
        perf.recordPairAdmission(true,{0,0,0,1},2);
        require(perf.pairAdmissionAccepted==1 && perf.pairAdmissionRejected==2 &&
            perf.pairAdmissionBlocked==std::array<unsigned,4>{1,2,1,1} &&
            perf.pairAdmissionAvailable==std::array<unsigned,2>{1,1},
            "pair admission counts failed plans and disjoint blockers, not successful scan blockers");
        perf.clearWindow();
        require(!perf.pairAdmissionAccepted && !perf.pairAdmissionRejected &&
            perf.pairAdmissionBlocked==std::array<unsigned,4>{} &&
            perf.pairAdmissionAvailable==std::array<unsigned,2>{},"pair admission window fully resets");
        perf.enabled=false;
        std::cout<<"  [PASS] Pair admission telemetry: disabled, success/reject, blocker attribution and reset"<<std::endl;
    }
    {
        float prepared[16] = {}, current[16] = {};
        require(liveRasterPrefetchMatrixMatches(prepared,current,16), "unchanged prefetch matrix accepted");
        for (unsigned i=0; i<16; ++i)
        {
            current[i] = 0.01f;
            require(!liveRasterPrefetchMatrixMatches(prepared,current,16), "every changed component rejects prefetch");
            current[i] = std::numeric_limits<float>::quiet_NaN();
            require(!liveRasterPrefetchMatrixMatches(prepared,current,16), "NaN current matrix rejects prefetch");
            current[i] = 0.f;
            prepared[i] = std::numeric_limits<float>::infinity();
            require(!liveRasterPrefetchMatrixMatches(prepared,current,16), "nonfinite prepared matrix rejects prefetch");
            prepared[i] = 0.f;
        }
        auto& perf = firedodo_perf::state();
        perf.enabled = true; perf.clearWindow();
        { firedodo_perf::Attempt speculative(false); }
        require(perf.attempts == 0, "lookahead preflight is not a presented-draw attempt");
        perf.pairBatch = true; perf.pairSubmissions = 2; perf.pairHits = 1; perf.pairCancellations = 1;
        perf.clearWindow();
        require(perf.pairBatch && !perf.pairSubmissions && !perf.pairHits && !perf.pairCancellations,
                "pair telemetry resets without changing mode");
        perf.enabled = false;
    }
    {
        firedodo_perf::State perf;
        for (unsigned choice = 0; choice < 5; ++choice) perf.recordRasterSelection(choice);
        require(perf.rasterSelections == std::array<unsigned,5>{}, "disabled selection telemetry is inert");
        perf.enabled = true;
        for (unsigned choice = 0; choice < 5; ++choice)
            for (unsigned repeat = 0; repeat <= choice; ++repeat) perf.recordRasterSelection(choice);
        require(perf.rasterSelections == std::array<unsigned,5>{1,2,3,4,5},
                "selection decisions counted once in disjoint categories");
        perf.clearWindow();
        require(perf.rasterSelections == std::array<unsigned,5>{}, "selection telemetry resets per window");
    }
    std::cout << "  [PASS] Raster selection telemetry: disabled, disjoint counts and reset" << std::endl;
    {
        using Cache = FiredodoAlphaSamplerCache;
        int simple, normal, context, otherContext;
        Cache cache;
        Cache::Key key{&simple, &context, 17, 1, 5, llgl_context::revision()};
        Cache::Units units{}, values{2,3,4,5,6,-1};
        unsigned reads = 0;
        bool valid = true;
        const auto read = [&](Cache::Units& output) { ++reads; output = values; return valid; };
        require(cache.get(0,key,read,units) == Cache::Result::Loaded && units == values && reads == 1,
                "first sampler use must read and validate GL state");
        require(cache.get(0,key,read,units) == Cache::Result::Cached && reads == 1,
                "repeated sampler use must reuse validated values");
        const Cache::Key normalKey{&normal, &context, 18, 1, 6};
        require(cache.get(1,normalKey,read,units) == Cache::Result::Loaded &&
                cache.get(0,key,read,units) == Cache::Result::Cached,
                "normal and simple shaders must retain independent entries across binding switches");
        values = {7,8,9,10,11,-1}; ++key.revision;
        require(cache.get(0,key,read,units) == Cache::Result::Loaded && units == values,
                "uniform write or same-ID relink/reload must invalidate prior sampler values");
        for (unsigned change = 0; change < 4; ++change)
        {
            if (change == 0) ++key.program;
            if (change == 1) key.context = &otherContext;
            if (change == 2) key.shader = &normal;
            if (change == 3) key.count = 6;
            require(cache.get(0,key,read,units) == Cache::Result::Loaded,
                    "program/context/shader/shape change must query again");
        }
        ++key.revision; valid = false;
        const auto beforeFailure = reads;
        require(cache.get(0,key,read,units) == Cache::Result::Invalid &&
                cache.get(0,key,read,units) == Cache::Result::Invalid && reads == beforeFailure + 2,
                "invalid sampler input must retain GL fallback and never become a cache hit");
        valid = true;
        require(cache.get(0,key,read,units) == Cache::Result::Loaded, "corrected state must be retried");
        const auto original = key;
        key.program = 0;
        const auto beforeInvalid = reads;
        require(cache.get(0,key,read,units) == Cache::Result::Invalid && reads == beforeInvalid,
                "unloaded program must reject without querying");
        key = original;
        require(cache.get(0,key,read,units) == Cache::Result::Loaded,
                "invalid program must discard the old entry");
        const auto beforeFrames = reads;
        for (unsigned frame = 0; frame < 60; ++frame)
            for (unsigned pass = 0; pass < 3; ++pass)
                require(cache.get(0,key,read,units) == Cache::Result::Cached && units == values,
                        "unchanged samplers must survive frame/pass/target boundaries");
        require(reads == beforeFrames, "persistent hits must issue no state queries");
        const auto beforeContext = llgl_context::revision();
        llgl_context::invalidate();
        require(llgl_context::revision() != beforeContext, "context invalidation advances revision");
        key.contextRevision = llgl_context::revision();
        require(cache.get(0,key,read,units) == Cache::Result::Loaded && reads == beforeFrames + 1,
                "same native handle after context recreation/switch must query again");
        ++key.revision; values = {1,2,3,4,5,-1};
        require(cache.get(0,key,read,units) == Cache::Result::Loaded && units == values,
                "uniform mutation after many frames must refresh cached units");
        Cache freshCache;
        require(freshCache.get(0,key,read,units) == Cache::Result::Loaded,
                "new cache instance must read its own initial state");
        firedodo_perf::State perf;
        perf.samplerCacheHits=1; perf.samplerCacheLoads=2; perf.samplerCacheFailures=3;
        perf.samplerReadCPU.add(4); perf.samplerCachedCPU.add(5); perf.transformValidationCPU.add(6);
        perf.clearWindow();
        require(perf.samplerCacheHits == 0 && perf.samplerCacheLoads == 0 && perf.samplerCacheFailures == 0 &&
                perf.samplerReadCPU.count == 0 && perf.samplerCachedCPU.count == 0 && perf.transformValidationCPU.count == 0,
                "sampler telemetry must reset with its measurement window");
    }
    std::cout << "  [PASS] Persistent sampler cache: frame/pass reuse, mutations, same-ID reload, context epochs and failure retry" << std::endl;
    {
        using Cache = FiredodoAlphaSamplerCache;
        int shader, otherShader, context, otherContext;
        const Cache::Key baseline{&shader,&context,17,3,5,9};
        Cache cache;
        Cache::Units units{}, values{0,1,2,3,4,-1};
        unsigned reads=0;
        const auto read = [&](Cache::Units& output) { ++reads; output=values; return true; };
        require(cache.diagnose(0,baseline).reasons == (1u << Cache::Empty), "diagnose initially empty entry");
        require(cache.get(0,baseline,read,units) == Cache::Result::Loaded, "seed diagnostic baseline");
        firedodo_perf::State perf;
        perf.recordSamplerMiss(1u << Cache::UniformRevision, 0);
        require(perf.samplerCacheMisses == 0 && perf.samplerMissReasons == std::array<unsigned,9>{},
                "disabled sampler diagnostics must not count");
        perf.enabled=true;
        perf.recordSamplerMiss(0,0);
        require(perf.samplerCacheMisses == 0, "cache hits are not misses");
        for (unsigned mask=0; mask<64; ++mask)
        {
            auto key=baseline;
            if (mask & 1) key.shader=&otherShader;
            if (mask & 2) key.context=&otherContext;
            if (mask & 4) ++key.program;
            if (mask & 8) ++key.revision;
            if (mask & 16) key.count=6;
            if (mask & 32) ++key.contextRevision;
            const auto diagnostic=cache.diagnose(0,key);
            require(diagnostic.reasons == (mask << Cache::Shader), "all 64 overlapping key differences attributed exactly");
            require(diagnostic.comparable == (mask == 0 || mask == 8), "compare units only for same program/context/shape");
            if (diagnostic.comparable) require(diagnostic.previousUnits == values, "comparison uses last validated units");
            require(reads == 1 && cache.matches(0,baseline), "diagnostic observation must not query or mutate cache");
            perf.recordSamplerMiss(diagnostic.reasons, mask % 2);
        }
        require(perf.samplerCacheMisses == 63 && perf.samplerMissShaders == std::array<unsigned,2>{31,32},
                "one miss per attempt despite overlapping differences");
        for (unsigned i=Cache::Shader; i<Cache::MissCount; ++i)
            require(perf.samplerMissReasons[i] == 32, "each changed field counted independently");
        require(cache.diagnose(2,baseline).reasons == (1u << Cache::Slot), "invalid slot diagnostic");
        auto invalid=baseline; invalid.program=0;
        require(cache.diagnose(0,invalid).reasons == (1u << Cache::InvalidKey), "invalid key diagnostic");
        require(cache.matches(0,baseline), "invalid diagnostic alone must not invalidate entry");
        auto changed=baseline; ++changed.revision;
        const auto old=cache.diagnose(0,changed);
        values[0]=5;
        require(cache.get(0,changed,read,units) == Cache::Result::Loaded && units != old.previousUnits,
                "changed reloaded units distinguished from stale validated units");
        ++changed.revision;
        require(cache.get(0,changed,[](Cache::Units&) { return false; },units) == Cache::Result::Invalid &&
                cache.diagnose(0,changed).reasons == (1u << Cache::Empty), "failed read leaves retry classified as empty");
        perf.samplerReloadSame=3; perf.samplerReloadChanged=4;
        perf.clearWindow();
        require(perf.samplerCacheMisses == 0 && perf.samplerMissReasons == std::array<unsigned,9>{} &&
                perf.samplerMissShaders == std::array<unsigned,2>{} && perf.samplerReloadSame == 0 && perf.samplerReloadChanged == 0,
                "all sampler miss diagnostics reset with measurement window");
    }
    std::cout << "  [PASS] Sampler miss diagnostics: 64 key combinations, read-only observation, retries, disabled telemetry and reset" << std::endl;
    {
        LLSamplerRevision revision;
        revision.registerNonSampler(7);
        revision.registerNonSampler(7);
        revision.registerNonSampler(-1);
        const auto baseline=revision.value();
        for (unsigned frame=0; frame<60; ++frame) revision.write(7);
        require(revision.value() == baseline, "proven non-sampler controls must not invalidate sampler cache");
        revision.write(8);
        require(revision.value() == baseline+1, "sampler/unknown locations must invalidate");
        revision.write(7,2);
        require(revision.value() == baseline+2, "array writes remain conservative even at a known scalar location");
        revision.write(-1);
        require(revision.value() == baseline+3, "unrecognized locations are not exempted");
        revision.reset();
        require(revision.value() == baseline+4, "reload must advance revision");
        revision.write(7);
        require(revision.value() == baseline+5, "reload must discard old reflected locations");
        revision.registerNonSampler(7);
        revision.write(7);
        require(revision.value() == baseline+5, "fresh reflection can restore a non-sampler exemption");
    }
    std::cout << "  [PASS] Sampler revision: known controls, unknown/sampler writes, arrays and metadata reset" << std::endl;
    {
        uint32_t optW = 1707u, optH = 915u;
        firedodo_bridge::normalizeDLSSOptimalRenderSize(firedodo_bridge::DLSSMode::Quality, optW, optH);
        require(optW == 1706u && optH == 914u,
                "NGX fixed-ratio optimal dimensions (1707x915 for 2560x1373) must round down to even 1706x914");
        uint32_t dlaaW = 2561u, dlaaH = 1373u;
        firedodo_bridge::normalizeDLSSOptimalRenderSize(firedodo_bridge::DLSSMode::DLAA, dlaaW, dlaaH);
        require(dlaaW == 2561u && dlaaH == 1373u,
                "DLAA optimal dimensions must preserve exact native output dimensions");
        require(!firedodo_bridge::shouldAllocateDLSSResources(true, 1706u, 914u, 1707u, 915u),
                "evaluateDLSS must defer resource/feature allocation when pre-resize src differs from valid optimal size");
        require(firedodo_bridge::shouldAllocateDLSSResources(true, 1706u, 914u, 1706u, 914u),
                "evaluateDLSS must allocate once src matches valid optimal size");
        require(firedodo_bridge::shouldAllocateDLSSResources(false, 0u, 0u, 1706u, 914u),
                "evaluateDLSS must allow fallback allocation when NGX optimal settings are unavailable");
    }
    std::cout << "  [PASS] DLSS optimal render size normalization and single-allocation guard" << std::endl;
    std::cout << "\nAll Firedodo Bridge Logic Tests PASSED successfully!" << std::endl;
    return 0;
}
