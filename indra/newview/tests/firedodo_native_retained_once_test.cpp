// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual retained request: early exact texture lease -> async DEFAULT geometry
// -> real GrassRenderer adoption. No viewer, bridge or GL context is executed.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define main firedodo_retained_texture_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_retained_once.h"
#include "../firedodo_native_retained_once_renderer.h"
#include <cmath>

namespace
{
struct RetainedWarning
{
    unsigned id=0,category=0;std::uint64_t count=0;std::string sample;bool truncated=false;
};
struct RetainedDiagnostics
{
    std::uint64_t stored=0,discarded=0,warnings=0,errors=0,corruptions=0,info=0,messages=0,overflow=0;
    std::vector<RetainedWarning> histogram;
    std::string json() const
    {
        std::string out="{\"stored\":"+std::to_string(stored)+",\"discarded\":"+std::to_string(discarded)+
            ",\"warnings\":"+std::to_string(warnings)+",\"errors\":"+std::to_string(errors)+
            ",\"corruptions\":"+std::to_string(corruptions)+",\"info\":"+std::to_string(info)+
            ",\"messages\":"+std::to_string(messages)+",\"histogram_overflow\":"+std::to_string(overflow)+
            ",\"warning_histogram\":[";
        bool first=true;
        for(const auto& row:histogram)
        {
            if(!first)out+=',';first=false;
            out+="{\"id\":"+std::to_string(row.id)+",\"category\":"+std::to_string(row.category)+
                ",\"count\":"+std::to_string(row.count)+",\"sample_truncated\":"+(row.truncated?"true":"false")+
                ",\"raw_description_sample\":"+quote(row.sample)+"}";
        }
        return out+"]}";
    }
};
RetainedDiagnostics retainedDiagnostics(ID3D12InfoQueue* queue)
{
    RetainedDiagnostics out;out.stored=queue->GetNumStoredMessages();
    out.discarded=queue->GetNumMessagesDiscardedByMessageCountLimit();
    need(out.stored<=8192,"retained diagnostics have bounded message count");
    for(UINT64 index=0;index<out.stored;++index)
    {
        SIZE_T bytes=0;ok(queue->GetMessage(index,nullptr,&bytes),"query retained validation message");
        need(bytes>=sizeof(D3D12_MESSAGE)&&bytes<=65536,"bounded retained validation message allocation");
        std::vector<std::uint8_t> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        ok(queue->GetMessage(index,message,&bytes),"read raw retained validation message");
        switch(message->Severity)
        {
            case D3D12_MESSAGE_SEVERITY_ERROR:++out.errors;break;
            case D3D12_MESSAGE_SEVERITY_CORRUPTION:++out.corruptions;break;
            case D3D12_MESSAGE_SEVERITY_INFO:++out.info;break;
            case D3D12_MESSAGE_SEVERITY_MESSAGE:++out.messages;break;
            case D3D12_MESSAGE_SEVERITY_WARNING:++out.warnings;break;
            default:break;
        }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING)continue;
        const auto id=static_cast<unsigned>(message->ID);
        auto row=std::find_if(out.histogram.begin(),out.histogram.end(),[id](const RetainedWarning& value){return value.id==id;});
        if(row!=out.histogram.end()){++row->count;continue;}
        if(out.histogram.size()==64){++out.overflow;continue;}
        RetainedWarning warning;warning.id=id;warning.category=static_cast<unsigned>(message->Category);warning.count=1;
        const auto sample=(std::min)(static_cast<std::size_t>(message->DescriptionByteLength),std::size_t(2048));
        if(message->pDescription && sample)warning.sample.assign(message->pDescription,sample);
        if(!warning.sample.empty() && warning.sample.back()=='\0')warning.sample.pop_back();
        warning.truncated=static_cast<std::size_t>(message->DescriptionByteLength)>sample;
        out.histogram.push_back(std::move(warning));
    }
    return out;
}
struct RetainedTestState
{
    // Request wrappers, not merely their internal quarantined state, outlive
    // every renderer/resource binding borrowing the geometry packet.
    std::vector<std::unique_ptr<RetainedGrassOnceRequest>> requests;
    std::vector<std::unique_ptr<RetainedGrassOnceJob>> jobs;
    std::vector<Com<ID3D12Fence>> copyGates;
    TestState actual;
};
class RetainedTestOwner
{
    std::unique_ptr<RetainedTestState> state=std::make_unique<RetainedTestState>();
public:
    RetainedTestState& get(){return *state;}
    bool close() noexcept
    {
        if(!state)return true;
        for(auto& gate:state->copyGates)if(FAILED(gate->Signal(1)))return false;
        if(!state->actual.fixture.releaseGateNoThrow() || !state->actual.fixture.drain())return false;
        state->actual.renderers.clear();const auto start=GetTickCount64();
        for(auto& job:state->jobs)for(;;)
        {
            const auto hr=job->closeNonBlocking();if(hr==S_OK)break;
            if(FAILED(hr)||GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
        for(auto& request:state->requests)for(;;)
        {
            const auto hr=request->closeNonBlocking();if(hr==S_OK)break;
            if(FAILED(hr)||GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
        if(state->actual.cacheCreated)for(;;)
        {
            const auto hr=state->actual.cache.closeNonBlocking();
            if(hr==S_OK){state->actual.cacheCreated=false;break;}
            if(FAILED(hr)||GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
        return true;
    }
    void quarantine() noexcept{(void)state.release();}
    ~RetainedTestOwner(){if(!close())quarantine();}
};
bool sameRetainedJobDiagnostics(const RetainedGrassOnceStats& a,const RetainedGrassOnceStats& b)
{
    return a.phase==b.phase && a.plane==b.plane && a.failurePhase==b.failurePhase &&
        a.failurePlane==b.failurePlane && a.failureRecorded==b.failureRecorded && a.failureHRESULT==b.failureHRESULT && a.failure==b.failure &&
        a.rasterSubmitAttempted==b.rasterSubmitAttempted && a.lightingSubmitAttempted==b.lightingSubmitAttempted &&
        a.gbufferInspectAttempted==b.gbufferInspectAttempted && a.gbufferInspectSucceeded==b.gbufferInspectSucceeded &&
        a.gbufferInspectHRESULT==b.gbufferInspectHRESULT && a.depthInspectAttempted==b.depthInspectAttempted &&
        a.depthInspectSucceeded==b.depthInspectSucceeded && a.depthInspectHRESULT==b.depthInspectHRESULT &&
        a.lightingInspectAttempted==b.lightingInspectAttempted && a.lightingInspectSucceeded==b.lightingInspectSucceeded &&
        a.lightingInspectHRESULT==b.lightingInspectHRESULT && a.closeResultHRESULT==b.closeResultHRESULT &&
        a.closeFailureHRESULT==b.closeFailureHRESULT && a.closeFailureRecorded==b.closeFailureRecorded &&
        a.closeFailurePhase==b.closeFailurePhase && a.closeFailurePlane==b.closeFailurePlane &&
        a.diffuseZeroAlphaPixels==b.diffuseZeroAlphaPixels && a.normalMaterialAlphaPixels==b.normalMaterialAlphaPixels &&
        a.rasterCoveragePixels==b.rasterCoveragePixels && a.rasterCoveragePlane==b.rasterCoveragePlane &&
        a.depthActivePixels==b.depthActivePixels && a.lightingZeroAlphaPixels==b.lightingZeroAlphaPixels &&
        a.lightingOneAlphaPixels==b.lightingOneAlphaPixels;
}
std::string retainedJobPlaneJson(const CloudReadbackStats& stats,bool attempted,bool succeeded,HRESULT hr)
{
    return "{\"attempted\":"+std::string(attempted?"true":"false")+",\"succeeded\":"+(succeeded?"true":"false")+
        ",\"hresult_i32\":"+std::to_string(static_cast<std::int32_t>(hr))+",\"pixels\":"+std::to_string(stats.pixels)+
        ",\"nonzero_pixels\":"+std::to_string(stats.nonzeroPixels)+",\"finite\":"+(stats.finite?"true":"false")+
        ",\"minimum\":"+(std::isfinite(stats.minimum)?std::to_string(stats.minimum):"null")+
        ",\"maximum\":"+(std::isfinite(stats.maximum)?std::to_string(stats.maximum):"null")+"}";
}
struct RetainedImageFailureEvidence
{
    bool completed=false;RetainedGrassOnceStats beforeClose,afterClose;
    std::string json(const char* label="finite_simple_geometry_outside_clip_volume") const
    {
        const auto& s=beforeClose;
        std::string result="{\"completed\":"+std::string(completed?"true":"false")+
            ",\"case\":"+quote(label)+",\"phase_before_close\":"+quote(retainedOncePhaseName(s.phase))+
            ",\"phase_after_close\":"+quote(retainedOncePhaseName(afterClose.phase))+
            ",\"failure_phase\":"+quote(retainedOncePhaseName(s.failurePhase))+
            ",\"failure_plane\":"+quote(retainedOncePlaneName(s.failurePlane))+
            ",\"failure_phase_after_close\":"+quote(retainedOncePhaseName(afterClose.failurePhase))+
            ",\"failure_recorded\":"+(s.failureRecorded?"true":"false")+
            ",\"failure_hresult_i32\":"+std::to_string(static_cast<std::int32_t>(s.failureHRESULT))+
            ",\"failure_hresult_after_close_i32\":"+std::to_string(static_cast<std::int32_t>(afterClose.failureHRESULT))+
            ",\"raster_submit_attempted\":"+(s.rasterSubmitAttempted?"true":"false")+
            ",\"gbuffer_submitted\":"+(s.gbufferSubmitted?"true":"false")+
            ",\"gbuffer_verified\":"+(s.gbufferVerified?"true":"false")+
            ",\"readbacks_verified\":"+(s.readbacksVerified?"true":"false")+
            ",\"lighting_requested\":"+(s.lightingRequested?"true":"false")+
            ",\"lighting_submit_attempted\":"+(s.lightingSubmitAttempted?"true":"false")+
            ",\"lighting_submitted\":"+(s.lightingSubmitted?"true":"false")+
            ",\"lighting_verified\":"+(s.lightingVerified?"true":"false")+
            ",\"diffuse_zero_alpha_pixels\":"+std::to_string(s.diffuseZeroAlphaPixels)+
            ",\"normal_material_alpha_pixels\":"+std::to_string(s.normalMaterialAlphaPixels)+
            ",\"raster_coverage_pixels\":"+std::to_string(s.rasterCoveragePixels)+
            ",\"raster_coverage_plane\":"+quote(retainedOncePlaneName(s.rasterCoveragePlane))+
            ",\"depth_active_pixels\":"+std::to_string(s.depthActivePixels)+
            ",\"lighting_zero_alpha_pixels\":"+std::to_string(s.lightingZeroAlphaPixels)+
            ",\"lighting_one_alpha_pixels\":"+std::to_string(s.lightingOneAlphaPixels)+
            ",\"close_hresult_i32\":"+std::to_string(static_cast<std::int32_t>(afterClose.closeResultHRESULT))+
            ",\"close_failure_recorded\":"+(afterClose.closeFailureRecorded?"true":"false")+
            ",\"gbuffer\":[";
        for(unsigned plane=0;plane<3;++plane)
        {
            if(plane)result+=',';
            result+=retainedJobPlaneJson(s.gbuffer[plane],s.gbufferInspectAttempted[plane],
                s.gbufferInspectSucceeded[plane],s.gbufferInspectHRESULT[plane]);
        }
        return result+"],\"depth\":"+retainedJobPlaneJson(s.depth,s.depthInspectAttempted,s.depthInspectSucceeded,s.depthInspectHRESULT)+
            ",\"lighting\":"+retainedJobPlaneJson(s.lighting,s.lightingInspectAttempted,s.lightingInspectSucceeded,s.lightingInspectHRESULT)+
            ",\"manual_failure_cause_inferred\":false,\"test_hooks_added\":false}";
    }
} retainedImageFailureEvidence;
struct RetainedContentCaseEvidence
{
    const char* name="not_observed";bool expectedPass=false,allClipped=false,fullscreen=false;
    float depth=.5f;std::array<float,4> clear{};NativeOnceResult result=NativeOnceResult::Inactive;
    RetainedImageFailureEvidence job;
    bool matches() const {return job.completed && result==(expectedPass?NativeOnceResult::Submitted:NativeOnceResult::Failed);}
    std::string json() const
    {
        const char* observed=result==NativeOnceResult::Submitted?"Submitted":result==NativeOnceResult::Failed?"Failed":
            result==NativeOnceResult::Pending?"Pending":"Inactive";
        std::string value="{\"name\":"+quote(name)+",\"expected_final_result\":"+quote(expectedPass?"Submitted":"Failed")+
            ",\"observed_final_result\":"+quote(observed)+",\"matches_expected_final\":"+(matches()?"true":"false")+
            ",\"black_rgb_opaque_alpha\":true,\"geometry_fully_clipped\":"+(allClipped?"true":"false")+
            ",\"fullscreen\":"+(fullscreen?"true":"false")+",\"source_depth\":"+std::to_string(depth)+",\"clear\":[";
        for(unsigned n=0;n<clear.size();++n){if(n)value+=',';value+=std::to_string(clear[n]);}
        return value+"],\"job\":"+job.json(name)+"}";
    }
};
std::array<RetainedContentCaseEvidence,4> retainedContentCases;
std::string retainedContentCasesJson()
{
    std::string value="[";
    for(unsigned n=0;n<retainedContentCases.size();++n){if(n)value+=',';value+=retainedContentCases[n].json();}
    return value+"]";
}
struct RetainedLightingContentEvidence
{
    const char* name="not_observed";bool farPlane=false;
    NativeOnceResult result=NativeOnceResult::Inactive;
    std::uint64_t observedDepthActivePixels=0,observedLightingAlphaOnePixels=0,observedLightingAlphaZeroPixels=0;
    std::uint64_t observedLightingFinitePixels=0,observedLightingRgbZeroPixels=0,observedAlphaDepthMismatches=0;
    RetainedImageFailureEvidence job;
    bool matches() const {return job.completed && result==NativeOnceResult::Submitted;}
    std::string json() const
    {
        const char* observed=result==NativeOnceResult::Submitted?"Submitted":result==NativeOnceResult::Failed?"Failed":
            result==NativeOnceResult::Pending?"Pending":"Inactive";
        return "{\"name\":"+quote(name)+",\"expected_final_result\":\"Submitted\",\"observed_final_result\":"+quote(observed)+
            ",\"matches_expected_final\":"+(matches()?"true":"false")+
            ",\"black_rgb_opaque_alpha\":true,\"default_lighting_parameters\":true,\"source_depth\":"+(farPlane?"1.0":"0.5")+
            ",\"clear_alpha\":"+(farPlane?"0.34":"0.0")+
            ",\"observed_depth_active_pixels\":"+std::to_string(observedDepthActivePixels)+
            ",\"observed_lighting_alpha_one_pixels\":"+std::to_string(observedLightingAlphaOnePixels)+
            ",\"observed_lighting_alpha_zero_pixels\":"+std::to_string(observedLightingAlphaZeroPixels)+
            ",\"observed_lighting_finite_pixels\":"+std::to_string(observedLightingFinitePixels)+
            ",\"observed_lighting_rgb_zero_pixels\":"+std::to_string(observedLightingRgbZeroPixels)+
            ",\"observed_alpha_depth_mismatches\":"+std::to_string(observedAlphaDepthMismatches)+
            ",\"interior_rgb_zero_count_is_observation_only\":true,\"job\":"+job.json(name)+"}";
    }
};
std::array<RetainedLightingContentEvidence,2> retainedLightingCases;
std::string retainedLightingCasesJson()
{
    std::string value="[";
    for(unsigned n=0;n<retainedLightingCases.size();++n){if(n)value+=',';value+=retainedLightingCases[n].json();}
    return value+"]";
}
struct RetainedLightingCloseEvidence
{
    bool completed=false,rasterReady=false,heldJob=false,heldRequest=false,heldGeometry=false,heldRenderer=false;
    bool heldGbuffer=false,heldDepth=false,heldLighting=false,pendingProven=false,poisonedWhileBlocked=false;
    bool latePollUnchanged=false,gateReleased=false,tailDrained=false,gettersCleared=false,duplicateUnchanged=false,closedPollUnchanged=false;
    bool fixtureInspectAttempted=false,fixtureInspectSucceeded=false,fixtureInspectMetadataUnchanged=false;
    std::array<HRESULT,3> blockedResults{{E_UNEXPECTED,E_UNEXPECTED,E_UNEXPECTED}};
    HRESULT releasedClose=E_UNEXPECTED,duplicateClose=E_UNEXPECTED,fixtureInspectHRESULT=E_UNEXPECTED;
    std::uint64_t geometryCopiesBefore=0,geometryCopiesAfterLate=0;
    NativeOnceResult beforeResult=NativeOnceResult::Inactive,blockedResult=NativeOnceResult::Inactive,afterResult=NativeOnceResult::Inactive;
    bool beforeCreated=false,blockedCreated=false,afterCreated=false;
    RetainedGrassOnceStats before{},blocked{},after{};CloudReadbackStats fixturePixels{};
    static std::string snapshot(const RetainedGrassOnceStats& s,NativeOnceResult result,bool created)
    {
        const auto flag=[](bool value){return value?"true":"false";};
        const char* resultName=result==NativeOnceResult::Submitted?"Submitted":result==NativeOnceResult::Failed?"Failed":
            result==NativeOnceResult::Pending?"Pending":"Inactive";
        return "{\"phase\":"+quote(retainedOncePhaseName(s.phase))+",\"result\":"+quote(resultName)+",\"created\":"+flag(created)+
            ",\"failure_recorded\":"+flag(s.failureRecorded)+",\"failure_phase\":"+quote(retainedOncePhaseName(s.failurePhase))+
            ",\"failure_plane\":"+quote(retainedOncePlaneName(s.failurePlane))+
            ",\"failure_hresult_i32\":"+std::to_string(static_cast<std::int32_t>(s.failureHRESULT))+
            ",\"failure_i32\":"+std::to_string(static_cast<std::int32_t>(s.failure))+
            ",\"close_result_hresult_i32\":"+std::to_string(static_cast<std::int32_t>(s.closeResultHRESULT))+
            ",\"close_failure_recorded\":"+flag(s.closeFailureRecorded)+
            ",\"gbuffer_submitted\":"+flag(s.gbufferSubmitted)+",\"gbuffer_verified\":"+flag(s.gbufferVerified)+
            ",\"lighting_submit_attempted\":"+flag(s.lightingSubmitAttempted)+",\"lighting_submitted\":"+flag(s.lightingSubmitted)+
            ",\"lighting_inspect_attempted\":"+flag(s.lightingInspectAttempted)+",\"lighting_inspect_succeeded\":"+flag(s.lightingInspectSucceeded)+
            ",\"lighting_inspect_hresult_i32\":"+std::to_string(static_cast<std::int32_t>(s.lightingInspectHRESULT))+
            ",\"lighting_verified\":"+flag(s.lightingVerified)+",\"readbacks_verified\":"+flag(s.readbacksVerified)+",\"passed\":"+flag(s.passed)+
            ",\"depth_active_pixels\":"+std::to_string(s.depthActivePixels)+
            ",\"lighting_zero_alpha_pixels\":"+std::to_string(s.lightingZeroAlphaPixels)+
            ",\"lighting_one_alpha_pixels\":"+std::to_string(s.lightingOneAlphaPixels)+"}";
    }
    std::string json() const
    {
        const auto flag=[](bool value){return value?"true":"false";};
        std::string value="{\"completed\":"+std::string(flag(completed))+",\"gate_value\":8,\"raster_ready_before_lighting\":"+flag(rasterReady)+
            ",\"before_close\":"+snapshot(before,beforeResult,beforeCreated)+",\"blocked_close_results_i32\":[";
        for(unsigned n=0;n<blockedResults.size();++n){if(n)value+=',';value+=std::to_string(static_cast<std::int32_t>(blockedResults[n]));}
        return value+"],\"blocked_close\":"+snapshot(blocked,blockedResult,blockedCreated)+",\"after_release\":"+snapshot(after,afterResult,afterCreated)+
            ",\"held_job_identity\":"+flag(heldJob)+",\"held_request_identity\":"+flag(heldRequest)+
            ",\"held_geometry_identity\":"+flag(heldGeometry)+",\"held_renderer_identity\":"+flag(heldRenderer)+
            ",\"held_gbuffer_readbacks\":"+flag(heldGbuffer)+",\"held_depth_readback\":"+flag(heldDepth)+
            ",\"held_lighting_readback\":"+flag(heldLighting)+",\"lighting_fence_pending_proven\":"+flag(pendingProven)+
            ",\"poisoned_while_blocked\":"+flag(poisonedWhileBlocked)+",\"late_poll_frame\":200,\"late_poll_failed_metadata_unchanged\":"+flag(latePollUnchanged)+
            ",\"geometry_copy_submissions_before\":"+std::to_string(geometryCopiesBefore)+
            ",\"geometry_copy_submissions_after_late_poll\":"+std::to_string(geometryCopiesAfterLate)+
            ",\"test_gate_released\":"+flag(gateReleased)+",\"tail_drained\":"+flag(tailDrained)+
            ",\"fixture_post_drain\":"+retainedJobPlaneJson(fixturePixels,fixtureInspectAttempted,fixtureInspectSucceeded,fixtureInspectHRESULT)+
            ",\"fixture_post_drain_job_metadata_unchanged\":"+flag(fixtureInspectMetadataUnchanged)+
            ",\"after_release_close_hresult_i32\":"+std::to_string(static_cast<std::int32_t>(releasedClose))+
            ",\"owner_getters_cleared\":"+flag(gettersCleared)+",\"duplicate_close_hresult_i32\":"+std::to_string(static_cast<std::int32_t>(duplicateClose))+
            ",\"duplicate_close_metadata_unchanged\":"+flag(duplicateUnchanged)+",\"post_close_poll_failed_metadata_unchanged\":"+flag(closedPollUnchanged)+
            ",\"manual_failure_cause_inferred\":false,\"scope\":\"One real lighting submission held behind an existing DIRECT gate; pending proof is production CloseLightingWait/S_FALSE, no raw lighting-fence counter exported; fixture-only post-drain Map is distinct from Job inspection; no viewer or submission-failure injection\"}";
    }
} retainedLightingClose;
GrassSnapshot retainedMesh(const SkyTextureSnapshot& texture,std::uint64_t revision,std::size_t drawCount=2,
    bool allClipped=false,bool fullscreen=false,float depth=.5f)
{
    std::vector<std::array<GrassVertex,4>> vertices(drawCount);
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::vector<GrassDrawSource> draws(drawCount);
    for(std::size_t draw=0;draw<drawCount;++draw)
    {
        const float left=fullscreen?-1.f:draw%2? .1f:-.9f,right=fullscreen?1.f:draw%2? .9f:-.1f;
        const float bottom=fullscreen?-1.f:-.65f,top=fullscreen?1.f:.65f;
        auto& quad=vertices[draw];quad[0].position={left,bottom,depth};quad[1].position={left,top,depth};
        quad[2].position={right,bottom,depth};quad[3].position={right,top,depth};
        for(std::size_t vertex=0;vertex<quad.size();++vertex)
        {
            quad[vertex].normal={0,0,1};quad[vertex].color={128,255,64,255};
            quad[vertex].uv={(vertex>=2)?1.f:0.f,(vertex%2)?0.f:1.f};
            if(allClipped)quad[vertex].position[0]+=4.f;
        }
        auto& source=draws[draw];source.resource=1001+draw%2;source.revision=revision;
        source.vertices=quad.data();source.vertexCount=quad.size();source.indices=indices.data();source.indexCount=indices.size();
        source.texture=&texture;
    }
    GrassSnapshot result;
    need(result.capture({revision,17,991,revision},draws.data(),draws.size())==GrassCheck::Ready,
        "prepare owned retained-request geometry and texture source");
    return result;
}
GrassFrameView retainedCamera(std::size_t draws=2)
{
    auto view=camera();while(view.matrices.size()<draws)view.matrices.push_back(view.matrices.front());return view;
}
SkyTextureSnapshot freshRetainedTexture(RetainedTestState& state,std::uint8_t seed)
{
    const auto token=ViewerTextureInbox::allocateResourceToken();publish(state.actual,token,seed);
    return waitPublished(state.actual,token);
}
RetainedGrassOnceRequest& newRetainedRequest(RetainedTestState& state)
{
    auto request=std::make_unique<RetainedGrassOnceRequest>();auto& reference=*request;
    state.requests.push_back(std::move(request));return reference;
}
Com<ID3D12Fence> gateRetainedGeometry(RetainedTestState& state,RetainedGrassOnceRequest& request)
{
    need(request.geometry()!=nullptr,"accepted request owns an immutable geometry packet");
    Com<ID3D12Fence> gate;
    ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"separate retained geometry COPY gate");
    state.copyGates.push_back(gate);auto* queue=request.geometry()->copyQueueForTesting();
    need(queue && queue->GetDesc().Type==D3D12_COMMAND_LIST_TYPE_COPY,"retained request exposes actual COPY owner to test gate");
    ok(queue->Wait(gate.Get(),1),"block geometry COPY with independent test-owned fence");return gate;
}
RetainedOnceKey retainedKey(std::uint64_t request,NativeOnceKind kind=NativeOnceKind::Grass)
    {return {request,991,73,kind};}
void acceptRetained(RetainedTestState& state,RetainedGrassOnceRequest& request,RetainedOnceKey key,
    const GrassSnapshot& source,std::uint64_t start=10,std::uint64_t frame=11,std::uint64_t deadline=130,
    std::size_t selectedSources=2)
{
    auto temporary=source;auto temporaryView=retainedCamera(source.draws().size());
    need(request.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        key,start,frame,deadline,selectedSources,temporary,temporaryView,nullptr)==S_OK,
        "actual retained owner accepts one fixed-deadline owned request");
    temporary.clear();temporaryView.matrices.front().modelViewProjection.fill(0);
    need(request.status()==RetainedOnceResult::Pending && request.result()==NativeOnceResult::Pending &&
        request.source() && request.view() && request.source()->vertices().size()==source.vertices().size() &&
        std::memcmp(request.source()->vertices().data(),source.vertices().data(),source.vertices().size()*sizeof(GrassVertex))==0 &&
        request.view()->matrices.front().modelViewProjection[0]==1.f,
        "accepted capture and pose remain owned after caller snapshot is cleared and caller pose mutated");
    need(request.deadline()==deadline && request.selectedSourceDrawCount()==selectedSources &&
        request.retainedCpuBytes()>0 && request.retainedCpuBytes()<=RetainedGrassOnceRequest::maxRetainedCpuBytes,
        "accepted source count, bounded CPU charge and original deadline are explicit");
    need(request.texturesForAdoption() && request.texturesForAdoption()->acquired() &&
        request.geometry()->telemetry().copySubmissions==0,
        "exact texture holds are acquired before any geometry COPY submission");
}
void waitRetained(RetainedGrassOnceRequest& request,RetainedOnceKey key,std::uint64_t frame=12)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        const auto hr=request.poll(key,key.deviceEpoch,frame);
        if(hr==S_OK){need(request.status()==RetainedOnceResult::Ready,"geometry-ready retained owner reports typed Ready");return;}
        need(hr==E_PENDING && request.result()==NativeOnceResult::Pending,"pending owner never reports submitted or success");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("retained test-only geometry progress deadline");
        Sleep(1);
    }
}
void closeRetained(RetainedGrassOnceRequest& request)
{
    const auto start=GetTickCount64();
    for(;;)
    {
        const auto hr=request.closeNonBlocking();if(hr==S_OK)return;
        need(hr==S_FALSE,"closing retained owner preserves unresolved GPU or descriptor borrows");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("retained test-only close deadline");
        Sleep(1);
    }
}
std::size_t recordRetainedRenderer(RetainedTestState& state,const GrassSnapshot& source,const GrassFrameView& view,
    TexturedMeshMode mode,RetainedGrassOnceRequest* request=nullptr)
{
    auto renderer=std::make_unique<GrassRenderer>();TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;
    std::string diagnostics;
    auto* prepared=request?request->texturesForAdoption():nullptr;
    const auto hr=renderer->create(state.actual.fixture.device(),state.actual.fixture.direct(),config,source,&diagnostics,
        mode,request?&state.actual.cache:nullptr,request?request->geometry():nullptr,prepared);
    if(hr!=S_OK)throw std::runtime_error("actual retained renderer creation: "+diagnostics);
    const auto index=state.actual.renderers.size();state.actual.renderers.push_back(std::move(renderer));
    auto& actual=*state.actual.renderers.back();
    need(actual.usesCopyGeometry()==(request!=nullptr) && actual.copyGeometry()==(request?request->geometry():nullptr),
        "retained renderer uses selected DEFAULT geometry rather than a hidden upload fallback");
    if(request)
    {
        NativeGeometryCopyView bound,published;
        need(actual.geometryView(bound)==S_OK && request->geometry()->view(source,published)==S_OK,
            "real retained renderer exposes exact recorded geometry views");
        D3D12_HEAP_PROPERTIES vertex{},indices{};
        ok(bound.vertexBuffer->GetHeapProperties(&vertex,nullptr),"retained actual vertex heap");
        ok(bound.indexBuffer->GetHeapProperties(&indices,nullptr),"retained actual index heap");
        need(vertex.Type==D3D12_HEAP_TYPE_DEFAULT && indices.Type==D3D12_HEAP_TYPE_DEFAULT &&
            bound.vertexView.BufferLocation==published.vertexView.BufferLocation &&
            bound.indexView.BufferLocation==published.indexView.BufferLocation &&
            bound.vertexView.BufferLocation==bound.vertexBuffer->GetGPUVirtualAddress() &&
            bound.indexView.BufferLocation==bound.indexBuffer->GetGPUVirtualAddress() &&
            bound.vertexView.StrideInBytes==sizeof(GrassVertex) && bound.indexView.Format==DXGI_FORMAT_R32_UINT,
            "actual IA views address this packet's DEFAULT VB and R32 IB resources");
        need(actual.copyCache()==&state.actual.cache && prepared && !prepared->created(),
            "actual renderer consumes early exact texture bindings by move exactly once");
    }
    need(actual.record(source,view)==S_OK,"record real GrassRenderer after held-texture adoption");
    state.actual.images.emplace_back();auto& images=state.actual.images.back();
    for(unsigned plane=0;plane<4;++plane)
    {
        auto* output=plane==3?actual.depthOutput():actual.output(plane);
        ok(images[plane].create(state.actual.fixture.device(),output,16,16),"retained MRT/depth readback allocation");
        ok(images[plane].record(actual.readbackCommands(),output),"retained actual MRT/depth readback commands");
    }
    return index;
}
void compareRetained(RetainedTestState& state,std::size_t actual,std::size_t frozenControl,std::size_t newerControl)
{
    need(state.actual.fixture.drain(),"bounded actual retained renderer DIRECT tail drain");
    for(const auto index:{actual,frozenControl,newerControl})
        need(state.actual.renderers[index]->ready()==S_OK,"actual retained/control renderer has completed");
    for(unsigned plane=0;plane<4;++plane)
    {
        bool same=false;
        ok(state.actual.images[actual][plane].comparePixelBits(state.actual.images[frozenControl][plane],true,same),
            "all-pixel retained versus immutable N control comparison");
        need(same,"retained texture N and DEFAULT geometry match every MRT/depth bit of owned UPLOAD N control");
    }
    bool accidentallyNew=true;
    ok(state.actual.images[actual][0].comparePixelBits(state.actual.images[newerControl][0],true,accidentallyNew),
        "compare retained source against actually different N+1 image");
    need(!accidentallyNew,"retained renderer cannot silently sample newly published N+1");
    CloudReadbackStats stats;ok(state.actual.images[actual][0].inspect(stats),"inspect retained shader coverage");
    need(stats.finite && stats.nonzeroPixels>16 && stats.nonzeroPixels<240,
        "retained parity requires visible geometry and untouched background");
}
void earlyExactHoldThroughActualDraw(RetainedTestState& state,NativeOnceKind kind,bool resetAfterSubmit)
{
    const auto texture=freshRetainedTexture(state,83);const auto source=retainedMesh(texture,resetAfterSubmit?2:1);
    const auto key=retainedKey(resetAfterSubmit?102:101,kind);auto& request=newRetainedRequest(state);
    const auto acquisitions=state.actual.cache.telemetry().consumerAcquires;
    acceptRetained(state,request,key,source);auto gate=gateRetainedGeometry(state,request);
    const auto oldPhysical=request.texturesForAdoption()->view(0);
    const auto beforeTexturePublication=state.actual.cache.queue().telemetry();
    need(state.actual.cache.queue().telemetry().consumerHolds==1 &&
        state.actual.cache.telemetry().consumerAcquires==acquisitions+1,"accept acquired exactly one early physical texture N lease");
    for(unsigned retry=0;retry<3;++retry)
        need(request.poll(key,key.deviceEpoch,12)==E_PENDING && request.deadline()==130 &&
            request.geometry()->telemetry().copySubmissions==1,"repeated pending frames retain one capture and one geometry submission");
    publish(state.actual,texture.resource,173);const auto newer=waitPublished(state.actual,texture.resource,texture.revision);
    NativeCopyTextureTicket rejected;NativeCopyTextureView view;NativeCopyConsumerLease lease;
    need(state.actual.cache.view(texture.resource,texture.revision,rejected,view)==S_FALSE &&
        state.actual.cache.acquire(texture.resource,texture.revision,lease,view)==S_FALSE,
        "after N+1 publication fresh cache lookup/acquire of old N is unavailable");
    const auto afterTexturePublication=state.actual.cache.queue().telemetry();
    const auto heldSerial=request.texturesForAdoption()->view(0).ticket.serial;
    NativeCopyTextureView retiringView;
    const auto oldTicketState=state.actual.cache.queue().ready(oldPhysical.ticket,retiringView);
    const std::string heldDetail="early exact lease preserves one additional N+1 destination and retiring N ticket: beforeVersions="+
        std::to_string(beforeTexturePublication.liveVersions)+" afterVersions="+std::to_string(afterTexturePublication.liveVersions)+
        " holds="+std::to_string(afterTexturePublication.consumerHolds)+" expectedSerial="+std::to_string(oldPhysical.ticket.serial)+
        " heldSerial="+std::to_string(heldSerial)+" oldTicketHRESULT="+std::to_string(oldTicketState);
    need(afterTexturePublication.liveVersions==beforeTexturePublication.liveVersions+1 &&
        afterTexturePublication.consumerHolds==1 && heldSerial==oldPhysical.ticket.serial && oldTicketState==S_FALSE,
        heldDetail.c_str());
    D3D12_HEAP_PROPERTIES oldHeap{};
    ok(oldPhysical.texture->GetHeapProperties(&oldHeap,nullptr),"old N physical resource remains owned behind its exact early lease");
    const auto oldDescription=oldPhysical.texture->GetDesc();
    const auto allocation=state.actual.fixture.device()->GetResourceAllocationInfo(0,1,&oldDescription).SizeInBytes;
    const std::string residentDetail="N+1 adds exactly one physical destination while N stays retained: beforeBytes="+
        std::to_string(beforeTexturePublication.residentDestinationBytes)+" afterBytes="+
        std::to_string(afterTexturePublication.residentDestinationBytes)+" expectedAdditional="+std::to_string(allocation);
    need(oldHeap.Type==D3D12_HEAP_TYPE_DEFAULT &&
        afterTexturePublication.residentDestinationBytes==beforeTexturePublication.residentDestinationBytes+allocation,
        residentDetail.c_str());
    ok(gate->Signal(1),"release separate retained geometry COPY gate");waitRetained(request,key);
    const auto mode=kind==NativeOnceKind::Grass?TexturedMeshMode::GrassMask:TexturedMeshMode::OpaqueSimple;
    const auto actual=recordRetainedRenderer(state,*request.source(),*request.view(),mode,&request);
    const auto control=recordRetainedRenderer(state,source,retainedCamera(),mode);
    const auto newSource=retainedMesh(newer,source.identity().revision);
    const auto newControl=recordRetainedRenderer(state,newSource,retainedCamera(),mode);
    need(state.actual.cache.telemetry().consumerAcquires==acquisitions+1,
        "actual recording reuses the already-acquired N lease without a second lookup or acquire");
    const auto seals=state.actual.cache.telemetry().consumerSeals;
    state.actual.fixture.blockConsumer(resetAfterSubmit?2:1);
    submitDraw(state.actual,actual);
    need(request.markSubmitted(key)==S_OK && request.result()==NativeOnceResult::Submitted,
        "typed Submitted is assigned only after actual renderer Execute and lease seals");
    submitDraw(state.actual,control);submitDraw(state.actual,newControl);
    need(state.actual.cache.telemetry().consumerSeals==seals+1,
        "actual retained submit seals the same early texture consumer");
    if(resetAfterSubmit)
    {
        state.actual.inbox.configure(false,key.deviceEpoch);state.actual.inbox.configure(true,key.deviceEpoch);
        need(FAILED(request.poll(key,key.deviceEpoch,13)) && request.failureReason()==RetainedOnceFailure::Reset,
            "post-submit same-epoch reset cancels intent without accepting a stale future request");
        ok(state.actual.cache.pump(0,0),"consume reset while old real DIRECT texture consumer remains blocked");
    }
    else need(request.cancel(key)==S_OK,"post-submit cancellation is intent rather than GPU completion evidence");
    need(request.closeNonBlocking()==S_FALSE && request.geometry()->telemetry().residentDestinationBytes>0 &&
        state.actual.cache.queue().telemetry().liveVersions>=1,
        "cancellation/reset never frees geometry or old texture behind actual DIRECT work");
    state.actual.fixture.releaseConsumer();compareRetained(state,actual,control,newControl);
    state.actual.renderers[actual].reset();closeRetained(request);
    ok(state.actual.cache.pump(0,0),"reclaim old N only after exact sealed DIRECT completion");
    need(FAILED(state.actual.cache.queue().ready(oldPhysical.ticket,view)),
        "old texture N is finally retired after held renderer completion, not retained forever");
}
void guardCountsAndFixedDeadline(RetainedTestState& state)
{
    const auto texture=freshRetainedTexture(state,97);const auto source=retainedMesh(texture,3,9);
    const auto key=retainedKey(201,NativeOnceKind::Simple);auto& request=newRetainedRequest(state);
    acceptRetained(state,request,key,source,20,21,140,2);
    need(request.source()->draws().size()==9 && request.selectedSourceDrawCount()==2,
        "two selected original draws may expand beyond eight native draws");
    const auto hold=state.actual.cache.queue().telemetry().consumerHolds;
    for(unsigned field=0;field<4;++field)
    {
        auto wrong=key;
        if(field==0)++wrong.requestId;else if(field==1)++wrong.ownerId;
        else if(field==2)++wrong.deviceEpoch;else wrong.kind=NativeOnceKind::Grass;
        need(request.poll(wrong,key.deviceEpoch,22)==E_INVALIDARG && request.cancel(wrong)==E_INVALIDARG &&
            request.key()==key && request.status()==RetainedOnceResult::Pending && request.deadline()==140 &&
            state.actual.cache.queue().telemetry().consumerHolds==hold,
            "wrong caller request/owner/epoch/kind cannot mutate or cancel legitimate retained ownership");
    }
    need(FAILED(request.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        key,22,22,142,2,source,retainedCamera(9),nullptr)) && request.deadline()==140,
        "repeated accept cannot rearm the original fixed deadline or recapture source");
    need(request.cancel(key)==S_OK && state.actual.cache.queue().telemetry().consumerHolds==0,
        "pre-execute cancellation releases exact early texture reservations");closeRetained(request);
    auto& invalid=newRetainedRequest(state);
    need(FAILED(invalid.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        retainedKey(202),20,21,140,9,source,retainedCamera(9),nullptr)) && !invalid.created() &&
        state.actual.cache.queue().telemetry().consumerHolds==0,"nine selected original source draws are rejected before ownership acquisition");
}
void pendingStopCases(RetainedTestState& state)
{
    for(unsigned reason=0;reason<6;++reason)
    {
        const auto texture=freshRetainedTexture(state,static_cast<std::uint8_t>(111+reason));
        const auto source=retainedMesh(texture,10+reason);const auto key=retainedKey(300+reason);
        auto& request=newRetainedRequest(state);acceptRetained(state,request,key,source,30,31,150);
        auto gate=gateRetainedGeometry(state,request);
        need(request.poll(key,key.deviceEpoch,32)==E_PENDING,"stop oracle has real pending geometry COPY");
        HRESULT stopped=E_FAIL;RetainedOnceFailure expected=RetainedOnceFailure::None;
        if(reason==0){stopped=request.poll(key,key.deviceEpoch,150);expected=RetainedOnceFailure::Expired;}
        else if(reason==1){stopped=request.poll(key,key.deviceEpoch+1,33);expected=RetainedOnceFailure::StaleEpoch;}
        else if(reason==2)
        {
            state.actual.inbox.configure(false,key.deviceEpoch);state.actual.inbox.configure(true,key.deviceEpoch);
            stopped=request.poll(key,key.deviceEpoch,33);expected=RetainedOnceFailure::Reset;
        }
        else if(reason==3)
        {
            state.actual.inbox.remove(texture.resource);stopped=request.poll(key,key.deviceEpoch,33);expected=RetainedOnceFailure::Removed;
        }
        else if(reason==4)
        {
            state.actual.inbox.remove(texture.resource);
            ok(state.actual.cache.pump(2,2048),"consume actual Remove before retained request observes freshness");
            need(state.actual.inbox.pendingStatus(texture.resource,key.deviceEpoch)!=TextureCopyMiss::Removed,
                "consumed Remove is no longer visible through inbox pendingStatus");
            stopped=request.poll(key,key.deviceEpoch,33);expected=RetainedOnceFailure::Removed;
        }
        else {stopped=request.poll(key,key.deviceEpoch,31);expected=RetainedOnceFailure::ReversedFrame;}
        need(FAILED(stopped) && stopped!=E_PENDING && request.result()==NativeOnceResult::Failed &&
            request.failureReason()==expected && state.actual.cache.queue().telemetry().consumerHolds==0,
            "deadline/epoch/reset/remove/frame reversal stop before Execute and return all early texture reservations");
        need(request.closeNonBlocking()==S_FALSE && request.geometry()->telemetry().inFlightCopies==1,
            "failed request still retains blocked geometry COPY owner until actual completion");
        ok(gate->Signal(1),"release failed request's separate geometry COPY gate");closeRetained(request);
        ok(state.actual.cache.pump(0,0),"consume pending reset/remove and reclaim safe prior texture versions");
    }
}
void actualProductionJob(RetainedTestState& state,bool withLighting)
{
    const auto texture=freshRetainedTexture(state,withLighting?157:153);
    const auto source=retainedMesh(texture,withLighting?31:30);const auto view=retainedCamera();
    const auto kind=withLighting?NativeOnceKind::Simple:NativeOnceKind::Grass;
    const auto key=retainedKey(withLighting?502:501,kind);
    auto owned=std::make_unique<RetainedGrassOnceJob>();auto& job=*owned;state.jobs.push_back(std::move(owned));
    TerrainLightingParameters lighting;lighting.preExposure=1.25f;lighting.ambient={.1f,.2f,.3f};
    need(lighting.valid(),"optional actual-job lighting input is valid");
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        key,40,41,160,2,source,view,withLighting?&lighting:nullptr)==S_OK,
        "same production Job used by bridge accepts retained source without GPU waits");
    need(job.result()==NativeOnceResult::Pending && job.request() && job.stats().sourceFrame==source.identity().frame,
        "production Job preserves source frame and reports Pending on acceptance");
    if(withLighting)
    {
        lighting.preExposure=4.f;lighting.ambient.fill(0);
        need(job.request()->lighting() && job.request()->lighting()->preExposure==1.25f &&
            job.request()->lighting()->ambient[1]==.2f,"optional lighting packet is owned independently of caller mutation");
    }
    auto gate=gateRetainedGeometry(state,*job.request());
    const UINT64 directGate=withLighting?4:3;
    state.actual.fixture.blockConsumer(directGate);
    for(unsigned retry=0;retry<2;++retry)
    {
        state.actual.fixture.markExternalExecutionPossible();
        need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending && !job.stats().gbufferSubmitted &&
            job.request()->geometry()->telemetry().copySubmissions==1,
            "production Job remains pending on one blocked geometry COPY without recapture or early DIRECT submission");
    }
    auto wrong=key;++wrong.ownerId;
    const auto beforeWrong=job.stats();
    need(job.poll(wrong,key.deviceEpoch,42)==NativeOnceResult::Failed && job.result()==NativeOnceResult::Pending,
        "wrong Job caller receives rejection without mutating legitimate Job progress");
    need(sameRetainedJobDiagnostics(beforeWrong,job.stats()),
        "wrong Job caller cannot mutate detailed phase failure or inspect metadata");
    publish(state.actual,texture.resource,199);const auto newer=waitPublished(state.actual,texture.resource,texture.revision);
    NativeCopyTextureTicket unavailable;NativeCopyTextureView noView;
    need(state.actual.cache.view(texture.resource,texture.revision,unavailable,noView)==S_FALSE,
        "production Job must use adopted old N bindings after N+1 removes old N from fresh lookup");
    ok(gate->Signal(1),"release production Job geometry COPY gate");
    const auto start=GetTickCount64();
    while(!job.stats().gbufferSubmitted)
    {
        state.actual.fixture.markExternalExecutionPossible();
        need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending,"production Job asynchronously records and submits actual raster");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("production Job raster submit test deadline");
        Sleep(1);
    }
    need(job.renderer() && job.renderer()->usesCopyGeometry() && job.renderer()->copyGeometry()==job.request()->geometry() &&
        job.result()==NativeOnceResult::Pending && !job.stats().readbacksVerified && !job.stats().lightingSubmitted,
        "real Job raster submission is not terminal Submitted while DIRECT and readbacks remain blocked");
    NativeGeometryCopyView actualGeometry,publishedGeometry;
    need(job.renderer()->geometryView(actualGeometry)==S_OK,"actual production Job exposes recorded DEFAULT IA views");
    need(job.request()->geometry()->view(*job.request()->source(),publishedGeometry)==S_OK,"actual Job packet publication exists");
    D3D12_HEAP_PROPERTIES heap{},indexHeap{};
    ok(actualGeometry.vertexBuffer->GetHeapProperties(&heap,nullptr),"production Job actual vertex heap");
    ok(actualGeometry.indexBuffer->GetHeapProperties(&indexHeap,nullptr),"production Job actual index heap");
    need(heap.Type==D3D12_HEAP_TYPE_DEFAULT && indexHeap.Type==D3D12_HEAP_TYPE_DEFAULT &&
        actualGeometry.vertexView.BufferLocation==publishedGeometry.vertexView.BufferLocation &&
        actualGeometry.indexView.BufferLocation==publishedGeometry.indexView.BufferLocation,
        "production Job actual renderer binds this exact DEFAULT VB/IB packet");
    state.actual.fixture.releaseConsumer();need(state.actual.fixture.drain(),"complete production Job raster fence only");
    if(withLighting)
    {
        // Install a second distinct gate AFTER raster retirement but BEFORE
        // the Job's next poll can submit actual optional-lighting commands.
        state.actual.fixture.blockConsumer(5);state.actual.fixture.markExternalExecutionPossible();
        need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending && job.stats().gbufferVerified &&
            job.stats().lightingSubmitted && !job.stats().lightingVerified && !job.stats().readbacksVerified,
            "production Job stays Pending behind a separately held optional-lighting completion fence");
        state.actual.fixture.releaseConsumer();need(state.actual.fixture.drain(),"complete optional-lighting DIRECT fence");
    }
    for(;;)
    {
        state.actual.fixture.markExternalExecutionPossible();const auto result=job.poll(key,key.deviceEpoch,42);
        if(result==NativeOnceResult::Submitted)break;
        need(result==NativeOnceResult::Pending,"production Job waits for real raster/lighting readback validation");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("production Job final readback test deadline");
        Sleep(1);
    }
    need(job.stats().passed && job.stats().gbufferVerified && job.stats().readbacksVerified &&
        job.stats().lightingVerified && job.stats().lightingRequested==withLighting,
        "typed production Job Submitted requires every requested readback to pass");
    need(job.stats().phase==RetainedOncePhase::Complete && !job.stats().failureRecorded &&
        job.stats().failureHRESULT==S_OK && job.stats().rasterSubmitAttempted &&
        job.stats().lightingSubmitAttempted==withLighting,
        "successful production Job has complete phase without a fabricated first failure");
    for(unsigned plane=0;plane<3;++plane)
        need(job.stats().gbufferInspectAttempted[plane] && job.stats().gbufferInspectSucceeded[plane] &&
            job.stats().gbufferInspectHRESULT[plane]==S_OK,
            "successful production Job records each actual G-buffer inspect return");
    need(job.stats().depthInspectAttempted && job.stats().depthInspectSucceeded && job.stats().depthInspectHRESULT==S_OK &&
        job.stats().lightingInspectAttempted==withLighting && job.stats().lightingInspectSucceeded==withLighting &&
        job.stats().lightingInspectHRESULT==(withLighting?S_OK:S_FALSE),
        "skipped optional lighting is distinct from an executed successful inspect");
    need(job.stats().rasterCoveragePlane==RetainedOncePlane::GBuffer2 && job.stats().rasterCoveragePixels>0 &&
        job.stats().rasterCoveragePixels==job.stats().normalMaterialAlphaPixels,
        "successful Grass and Simple production Jobs use the normal alpha witness under zero clear");
    const auto mode=kind==NativeOnceKind::Simple?TexturedMeshMode::OpaqueSimple:TexturedMeshMode::GrassMask;
    const auto frozenControl=recordRetainedRenderer(state,source,view,mode);
    const auto newerControl=recordRetainedRenderer(state,retainedMesh(newer,source.identity().revision),view,mode);
    submitDraw(state.actual,frozenControl);submitDraw(state.actual,newerControl);
    need(state.actual.fixture.drain() && state.actual.renderers[frozenControl]->ready()==S_OK &&
        state.actual.renderers[newerControl]->ready()==S_OK,"retire independent production Job image controls");
    for(unsigned plane=0;plane<4;++plane)
    {
        const auto* image=job.readback(plane);bool same=false;
        need(image!=nullptr,"production Job retains actual MRT/depth readback owner");
        ok(image->comparePixelBits(state.actual.images[frozenControl][plane],true,same),"production Job all-pixel image comparison");
        need(same,"same production Job bridge uses matches every frozen-N UPLOAD MRT/depth pixel bit");
    }
    bool sampledNew=true;
    ok(job.readback(0)->comparePixelBits(state.actual.images[newerControl][0],true,sampledNew),"production Job N+1 control comparison");
    need(!sampledNew,"production Job actually uses held N rather than newly published N+1");
    need(job.stats().gbuffer[0].nonzeroPixels>16 && job.stats().gbuffer[0].nonzeroPixels<240,
        "production Job parity requires visible geometry and background");
    if(withLighting)
    {
        CloudReadbackStats stats;need(job.lightingReadback()!=nullptr,"actual optional-lighting output remains owned");
        ok(job.lightingReadback()->inspect(stats),"independently inspect actual optional-lighting readback");
        need(stats.finite && stats.pixels==256 && stats.nonzeroPixels>0,
            "production Job optional-lighting GPU output is finite and nonempty");
    }
    need(job.closeNonBlocking()==S_OK && !job.created() && job.result()==NativeOnceResult::Submitted,
        "actual completed Job destroys renderer before packet and preserves final success acknowledgement");
    need(job.stats().phase==RetainedOncePhase::Closed && !job.stats().failureRecorded &&
        job.stats().closeResultHRESULT==S_OK && !job.stats().closeFailureRecorded,
        "successful close keeps independent cleanup diagnostics without inventing a Job failure");
    ok(state.actual.cache.pump(0,0),"retire production Job's completed exact texture consumer");
}
void actualSubmittedRasterValidationFailure(RetainedTestState& state)
{
    const auto texture=freshRetainedTexture(state,159);const auto source=retainedMesh(texture,39,2,true);
    auto view=retainedCamera();view.clear.fill(0.f);
    for(auto& matrix:view.matrices)
    {
        matrix.modelViewProjection.fill(0.f);
        for(unsigned diagonal=0;diagonal<4;++diagonal)matrix.modelViewProjection[diagonal*5]=1.f;
    }
    for(const auto& vertex:source.vertices())
        need(std::isfinite(vertex.position[0]) && vertex.position[0]>1.f,
            "synthetic failure uses valid finite geometry wholly outside identity clip volume");
    const auto key=retainedKey(503,NativeOnceKind::Simple);
    auto owned=std::make_unique<RetainedGrassOnceJob>();auto& job=*owned;state.jobs.push_back(std::move(owned));
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        key,40,41,160,2,source,view,nullptr)==S_OK,
        "accept real Job with legal all-clipped geometry and unchanged image oracle");
    const auto start=GetTickCount64();
    while(!job.stats().gbufferSubmitted)
    {
        state.actual.fixture.markExternalExecutionPossible();
        need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending,
            "all-clipped Job reaches real raster submission before any final image result");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("all-clipped Job raster submit test deadline");
        Sleep(1);
    }
    need(job.stats().rasterSubmitAttempted && job.stats().gbufferSubmitted && !job.stats().failureRecorded &&
        !job.stats().gbufferVerified && !job.stats().readbacksVerified && job.result()==NativeOnceResult::Pending,
        "actual GPU submission remains Pending before intentional failed image verification");
    need(state.actual.fixture.drain() && job.renderer() && job.renderer()->ready()==S_OK && job.renderer()->usesCopyGeometry(),
        "complete actual all-clipped DEFAULT-geometry raster and readback commands");
    state.actual.fixture.markExternalExecutionPossible();
    need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Failed && job.result()==NativeOnceResult::Failed,
        "actual submitted raster fails the existing nonempty image oracle");
    const auto stats=job.stats();const auto pixels=static_cast<std::uint64_t>(view.width)*view.height;
    need(stats.phase==RetainedOncePhase::Failed && stats.failureRecorded && stats.failure==E_FAIL &&
        stats.failureHRESULT==E_FAIL && stats.failurePhase==RetainedOncePhase::RasterValidate &&
        stats.failurePlane==RetainedOncePlane::None && stats.gbufferSubmitted && !stats.passed &&
        !stats.gbufferVerified && !stats.readbacksVerified && !stats.lightingRequested && !stats.lightingSubmitted,
        "failed image verification preserves submitted fact and precise aggregate failure phase and HRESULT");
    for(unsigned plane=0;plane<3;++plane)
        need(stats.gbufferInspectAttempted[plane] && stats.gbufferInspectSucceeded[plane] &&
            stats.gbufferInspectHRESULT[plane]==S_OK && stats.gbuffer[plane].finite && stats.gbuffer[plane].pixels==pixels &&
            stats.gbuffer[plane].nonzeroPixels==0 && stats.gbuffer[plane].minimum==0.f && stats.gbuffer[plane].maximum==0.f,
            "all-clipped MRT inspection succeeds and records finite empty pixels rather than a readback API failure");
    need(stats.depthInspectAttempted && stats.depthInspectSucceeded && stats.depthInspectHRESULT==S_OK && stats.depth.finite &&
        stats.depth.pixels==pixels && stats.depth.nonzeroPixels==pixels && stats.depth.minimum==1.f && stats.depth.maximum==1.f,
        "all-clipped depth inspection records the actual finite untouched clear plane");
    need(stats.diffuseZeroAlphaPixels==pixels && stats.normalMaterialAlphaPixels==0 && stats.rasterCoveragePixels==0 &&
        stats.rasterCoveragePlane==RetainedOncePlane::GBuffer2,
        "zero-clear synthetic failure selects zero normal coverage despite a full diffuse zero-alpha clear");
    retainedImageFailureEvidence.beforeClose=stats;
    need(job.closeNonBlocking()==S_OK && !job.created() && job.result()==NativeOnceResult::Failed &&
        job.stats().phase==RetainedOncePhase::Closed && job.stats().failureRecorded &&
        job.stats().failurePhase==stats.failurePhase && job.stats().failurePlane==stats.failurePlane &&
        job.stats().failureHRESULT==E_FAIL && job.stats().closeResultHRESULT==S_OK && !job.stats().closeFailureRecorded,
        "successful cleanup does not overwrite the first raster-validation failure");
    retainedImageFailureEvidence.afterClose=job.stats();retainedImageFailureEvidence.completed=true;
    ok(state.actual.cache.pump(0,0),"retire actual all-clipped Job's completed texture consumer");
}
SkyTextureSnapshot opaqueBlackRetainedTexture(RetainedTestState& state)
{
    const auto token=ViewerTextureInbox::allocateResourceToken();
    const std::array<std::uint8_t,16> pixels{{0,0,0,255,0,0,0,255,0,0,0,255,0,0,0,255}};
    auto prepared=state.actual.inbox.prepareRaw(token,pixels.data(),pixels.size(),2,2,4);
    need(prepared && state.actual.inbox.publish(std::move(prepared)),
        "real inbox owns legal opaque black RGBA texture for content-dependent oracle controls");
    return waitPublished(state.actual,token);
}
void actualRealisticImageContentCases(RetainedTestState& state)
{
    const std::array<const char*,4> names{{"opaque_black_visible_clear_zero","all_clipped_nonzero_clear",
        "opaque_black_far_plane_nonzero_clear","opaque_black_fullscreen_near_plane_clear_zero"}};
    for(unsigned index=0;index<retainedContentCases.size();++index)
    {
        auto& evidence=retainedContentCases[index];evidence.name=names[index];evidence.allClipped=index==1;
        evidence.fullscreen=index==3;evidence.expectedPass=!evidence.allClipped;
        evidence.depth=index==2?1.f:index==3?0.f:.5f;
        evidence.clear.fill((index==1 || index==2)?.34f:0.f);
        const std::size_t draws=evidence.fullscreen?1:2;
        const auto texture=opaqueBlackRetainedTexture(state);
        const auto source=retainedMesh(texture,60+index,draws,evidence.allClipped,evidence.fullscreen,evidence.depth);
        auto view=retainedCamera(draws);view.clear=evidence.clear;
        const auto key=retainedKey(701+index,NativeOnceKind::Simple);
        auto owned=std::make_unique<RetainedGrassOnceJob>();auto& job=*owned;state.jobs.push_back(std::move(owned));
        need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
            key,40,41,160,draws,source,view,nullptr)==S_OK,
            "real content-control Job accepts immutable source and legal viewport parameters");
        const auto start=GetTickCount64();
        while(!job.stats().gbufferSubmitted)
        {
            state.actual.fixture.markExternalExecutionPossible();
            need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending,
                "real content-control Job records raster before terminal validation");
            if(GetTickCount64()-start>=5000)throw std::runtime_error("content-control Job raster submit test deadline");
            Sleep(1);
        }
        need(job.stats().rasterSubmitAttempted && job.result()==NativeOnceResult::Pending &&
            state.actual.fixture.drain() && job.renderer() && job.renderer()->ready()==S_OK,
            "real content-control GPU raster and readback commands complete before inspection");
        state.actual.fixture.markExternalExecutionPossible();evidence.result=job.poll(key,key.deviceEpoch,42);
        need(evidence.result==NativeOnceResult::Submitted || evidence.result==NativeOnceResult::Failed,
            "real content-control Job produces a terminal outcome after completed GPU readbacks");
        const auto stats=job.stats();const auto pixels=static_cast<std::uint64_t>(view.width)*view.height;
        need(stats.gbufferSubmitted && stats.depthInspectAttempted && stats.depthInspectSucceeded &&
            stats.depthInspectHRESULT==S_OK && stats.depth.finite && stats.depth.pixels==pixels,
            "real content-control depth readback succeeded independently of final oracle outcome");
        for(unsigned plane=0;plane<3;++plane)
            need(stats.gbufferInspectAttempted[plane] && stats.gbufferInspectSucceeded[plane] &&
                stats.gbufferInspectHRESULT[plane]==S_OK && stats.gbuffer[plane].finite && stats.gbuffer[plane].pixels==pixels,
                "real content-control MRT maps succeeded with finite full-size pixels");
        if(index==0)
            need(stats.gbuffer[0].nonzeroPixels==0 && stats.gbuffer[2].nonzeroPixels>0 &&
                stats.gbuffer[2].nonzeroPixels<pixels && stats.depth.minimum==.5f && stats.depth.maximum==1.f,
                "visible legal black raster has zero diffuse but actual normal and interior-depth coverage");
        else if(index==1)
        {
            for(const auto& vertex:source.vertices())need(vertex.position[0]>1.f,
                "nonzero-clear negative control geometry is wholly beyond identity clip volume");
            for(unsigned plane=0;plane<3;++plane)need(stats.gbuffer[plane].nonzeroPixels==pixels && stats.gbuffer[plane].minimum>0.f,
                "fully clipped nonzero-clear control contains only finite nonzero clear in every MRT");
            need(stats.depth.nonzeroPixels==pixels && stats.depth.minimum==1.f && stats.depth.maximum==1.f,
                "fully clipped nonzero-clear control leaves the entire depth plane untouched");
        }
        else if(index==2)
            need(stats.depth.minimum==1.f && stats.depth.maximum==1.f && stats.depth.nonzeroPixels==pixels &&
                stats.gbuffer[0].nonzeroPixels>0 && stats.gbuffer[0].nonzeroPixels<pixels,
                "LESS_EQUAL far-plane black raster changes diffuse coverage despite identical depth-clear values");
        else
            need(stats.gbuffer[0].nonzeroPixels==0 && stats.gbuffer[2].nonzeroPixels==pixels &&
                stats.depth.nonzeroPixels==0 && stats.depth.minimum==0.f && stats.depth.maximum==0.f,
                "full-screen legal near-plane black raster covers every pixel despite zero diffuse and zero depth");
        // At 16x16, the fixed two quads cover 2*6*10 single-sample pixel centers.
        const std::uint64_t partialCoverage=120;
        const auto expectedPlane=(index==1 || index==2)?RetainedOncePlane::GBuffer0:RetainedOncePlane::GBuffer2;
        const auto expectedCoverage=index==1?std::uint64_t(0):index==3?pixels:partialCoverage;
        const auto expectedDiffuse=index==1?std::uint64_t(0):index==2?partialCoverage:pixels;
        const auto expectedNormal=index==0?partialCoverage:pixels;
        need(pixels==256 && stats.diffuseZeroAlphaPixels==expectedDiffuse && stats.normalMaterialAlphaPixels==expectedNormal,
            "content-control alpha counts distinguish actual shader markers from matching clear pixels");
        need(stats.rasterCoveragePlane==expectedPlane && stats.rasterCoveragePixels==expectedCoverage &&
            stats.rasterCoveragePixels==(expectedPlane==RetainedOncePlane::GBuffer0?
                stats.diffuseZeroAlphaPixels:stats.normalMaterialAlphaPixels),
            "content-control coverage uses the exact clear-separated witness rather than RGB or depth nonzero");
        if(evidence.result==NativeOnceResult::Failed)
            need(stats.failureRecorded && stats.failurePhase==RetainedOncePhase::RasterValidate &&
                stats.failurePlane==RetainedOncePlane::None && stats.failureHRESULT==E_FAIL,
                "content-control failure is the image oracle rather than a graphics API or setup failure");
        else
            need(stats.phase==RetainedOncePhase::Complete && !stats.failureRecorded && stats.readbacksVerified,
                "content-control success is an actual final verified production Job result");
        evidence.job.beforeClose=stats;
        need(job.closeNonBlocking()==S_OK && !job.created() && job.result()==evidence.result &&
            job.stats().phase==RetainedOncePhase::Closed && job.stats().failureRecorded==stats.failureRecorded &&
            job.stats().failurePhase==stats.failurePhase && job.stats().failureHRESULT==stats.failureHRESULT &&
            job.stats().diffuseZeroAlphaPixels==stats.diffuseZeroAlphaPixels &&
            job.stats().normalMaterialAlphaPixels==stats.normalMaterialAlphaPixels &&
            job.stats().rasterCoveragePixels==stats.rasterCoveragePixels && job.stats().rasterCoveragePlane==stats.rasterCoveragePlane,
            "all content-control Jobs close safely and preserve their original final result and first failure");
        evidence.job.afterClose=job.stats();evidence.job.completed=true;
        ok(state.actual.cache.pump(0,0),"retire completed real content-control texture consumer");
    }
}
void checkRealisticImageContentExpectations()
{
    // Observe and close all four real Jobs before the first expected RED
    // assertion. The JSON retains each actual outcome even if this throws.
    need(retainedContentCases[0].matches(),"legal opaque BLACK must reach verified final Submitted");
    need(retainedContentCases[1].matches(),"all-clipped nonzero CLEAR must fail final image verification");
    need(retainedContentCases[2].matches(),"legal opaque BLACK at exact far plane must retain final success");
    need(retainedContentCases[3].matches(),"legal full-screen near-plane BLACK must reach verified final Submitted");
}
void actualLightingContentCases(RetainedTestState& state)
{
    for(unsigned index=0;index<retainedLightingCases.size();++index)
    {
        auto& evidence=retainedLightingCases[index];evidence.farPlane=index==1;
        evidence.name=evidence.farPlane?"opaque_black_far_plane_default_lighting":"opaque_black_interior_default_lighting";
        const auto texture=opaqueBlackRetainedTexture(state);
        const auto source=retainedMesh(texture,80+index,2,false,false,evidence.farPlane?1.f:.5f);
        auto view=retainedCamera();view.clear.fill(evidence.farPlane?.34f:0.f);
        const auto key=retainedKey(801+index,NativeOnceKind::Simple);TerrainLightingParameters lighting;
        auto owned=std::make_unique<RetainedGrassOnceJob>();auto& job=*owned;state.jobs.push_back(std::move(owned));
        need(lighting.valid() && job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,
            state.actual.inbox,key,40,41,160,2,source,view,&lighting)==S_OK,
            "actual lighting-content Job accepts legal black geometry and unchanged default lighting parameters");
        const auto start=GetTickCount64();
        while(!job.stats().gbufferSubmitted)
        {
            state.actual.fixture.markExternalExecutionPossible();
            need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending,
                "actual lighting-content Job reaches real raster submission before final validation");
            if(GetTickCount64()-start>=5000)throw std::runtime_error("lighting-content Job raster submit test deadline");
            Sleep(1);
        }
        need(state.actual.fixture.drain() && job.renderer() && job.renderer()->ready()==S_OK,
            "actual lighting-content raster and all G-buffer copies complete");
        state.actual.fixture.markExternalExecutionPossible();
        need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending && job.stats().gbufferVerified &&
            job.stats().lightingSubmitAttempted && job.stats().lightingSubmitted && !job.stats().readbacksVerified,
            "actual lighting-content Job submits optional lighting only after verified real raster coverage");
        need(state.actual.fixture.drain(),"actual optional lighting and its readback retire before CPU inspection");
        state.actual.fixture.markExternalExecutionPossible();evidence.result=job.poll(key,key.deviceEpoch,42);
        need(evidence.result==NativeOnceResult::Submitted || evidence.result==NativeOnceResult::Failed,
            "actual lighting-content Job records a terminal result after completed optional lighting");
        const auto stats=job.stats();const auto pixels=static_cast<std::uint64_t>(view.width)*view.height;
        need(stats.gbufferVerified && stats.rasterCoveragePixels==120 &&
            stats.rasterCoveragePlane==(evidence.farPlane?RetainedOncePlane::GBuffer0:RetainedOncePlane::GBuffer2) &&
            stats.diffuseZeroAlphaPixels==(evidence.farPlane?120:pixels) &&
            stats.normalMaterialAlphaPixels==(evidence.farPlane?pixels:120),
            "lighting-content inputs retain independently verified black raster coverage at interior and exact far depth");
        need(stats.depthInspectSucceeded && stats.depthInspectHRESULT==S_OK && stats.depth.finite && stats.depth.pixels==pixels &&
            stats.lightingRequested && stats.lightingSubmitAttempted && stats.lightingSubmitted && stats.lightingInspectAttempted &&
            stats.lightingInspectSucceeded && stats.lightingInspectHRESULT==S_OK && stats.lighting.finite && stats.lighting.pixels==pixels,
            "lighting-content observations prove full finite readbacks and actual lighting submission rather than API failure");
        need(job.readback(3) && job.lightingReadback(),"actual lighting-content Job retains both retired diagnostic readbacks");
        std::vector<float> depths,colors;
        ok(job.readback(3)->copyR32f(depths),"copy actual retired lighting-content depth pixels");
        ok(job.lightingReadback()->copyRgba32f(colors),"copy actual retired lighting-content RGBA pixels");
        need(pixels==256 && depths.size()==pixels && colors.size()==pixels*4,
            "actual lighting-content independent readbacks contain the full fixed viewport");
        bool finiteDepths=true;
        for(std::size_t pixel=0;pixel<depths.size();++pixel)
        {
            const float depth=depths[pixel],alpha=colors[pixel*4+3];
            const bool active=depth<1.f;
            finiteDepths=finiteDepths && std::isfinite(depth) && depth>=0.f && depth<=1.f;
            evidence.observedDepthActivePixels+=active;
            evidence.observedLightingAlphaOnePixels+=alpha==1.f;
            evidence.observedLightingAlphaZeroPixels+=alpha==0.f;
            evidence.observedAlphaDepthMismatches+=alpha!=(active?1.f:0.f);
            bool finite=true,rgbZero=true;
            for(unsigned component=0;component<4;++component)
            {
                const auto value=colors[pixel*4+component];finite=finite && std::isfinite(value);
                if(component<3)rgbZero=rgbZero && value==0.f;
            }
            evidence.observedLightingFinitePixels+=finite;evidence.observedLightingRgbZeroPixels+=rgbZero;
        }
        const std::uint64_t expectedActive=evidence.farPlane?0:120;
        need(finiteDepths && evidence.observedDepthActivePixels==expectedActive && evidence.observedLightingFinitePixels==pixels &&
            evidence.observedLightingAlphaOnePixels==expectedActive && evidence.observedLightingAlphaZeroPixels==pixels-expectedActive &&
            evidence.observedAlphaDepthMismatches==0 && stats.lighting.nonzeroPixels==expectedActive,
            "actual default-lighting alpha matches every active depth pixel independently of black RGB content");
        need(stats.depthActivePixels==evidence.observedDepthActivePixels &&
            stats.lightingOneAlphaPixels==evidence.observedLightingAlphaOnePixels &&
            stats.lightingZeroAlphaPixels==evidence.observedLightingAlphaZeroPixels,
            "production lighting counters match the independently copied full depth and RGBA images");
        if(evidence.farPlane)
            need(stats.depth.minimum==1.f && stats.depth.maximum==1.f && evidence.observedLightingRgbZeroPixels==pixels &&
                stats.lighting.minimum==0.f && stats.lighting.maximum==0.f && stats.lighting.nonzeroPixels==0,
                "legal far-plane raster has verified coverage while its completed lighting image is exactly finite RGBA zero");
        if(evidence.result==NativeOnceResult::Failed)
            need(stats.failureRecorded && stats.failurePhase==RetainedOncePhase::LightingValidate &&
                stats.failurePlane==RetainedOncePlane::None && stats.failureHRESULT==E_FAIL && !stats.lightingVerified,
                "lighting-content failure is the final image predicate rather than submission or inspection failure");
        else
            need(stats.phase==RetainedOncePhase::Complete && !stats.failureRecorded && stats.lightingVerified && stats.readbacksVerified,
                "lighting-content success requires the actual final verified production Job result");
        evidence.job.beforeClose=stats;
        need(job.closeNonBlocking()==S_OK && !job.created() && job.result()==evidence.result &&
            job.stats().phase==RetainedOncePhase::Closed && job.stats().failureRecorded==stats.failureRecorded &&
            job.stats().failurePhase==stats.failurePhase && job.stats().failureHRESULT==stats.failureHRESULT &&
            job.stats().depthActivePixels==stats.depthActivePixels && job.stats().lightingZeroAlphaPixels==stats.lightingZeroAlphaPixels &&
            job.stats().lightingOneAlphaPixels==stats.lightingOneAlphaPixels,
            "both actual lighting-content Jobs close safely without hiding the original result or first failure");
        evidence.job.afterClose=job.stats();evidence.job.completed=true;
        ok(state.actual.cache.pump(0,0),"retire the actual lighting-content Job texture consumer");
    }
}
void checkLightingContentExpectations()
{
    // Both complete Jobs and their pixel observations survive the expected RED failure in the report.
    need(retainedLightingCases[0].matches(),"legal interior BLACK with active lighting alpha must reach verified final Submitted");
    need(retainedLightingCases[1].matches(),"legal far-plane BLACK with completed zero lighting must reach verified final Submitted");
}
void actualJobCancellation(RetainedTestState& state)
{
    for(unsigned reason=0;reason<4;++reason)
    {
        const auto texture=freshRetainedTexture(state,static_cast<std::uint8_t>(161+reason));
        const auto source=retainedMesh(texture,40+reason);const auto key=retainedKey(600+reason);
        auto owned=std::make_unique<RetainedGrassOnceJob>();auto& job=*owned;state.jobs.push_back(std::move(owned));
        need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
            key,50,51,170,2,source,retainedCamera(),nullptr)==S_OK,"accept actual Job for deferred cancellation cleanup");
        if(!reason || reason==3)
        {
            auto gate=gateRetainedGeometry(state,*job.request());
            need(job.poll(key,key.deviceEpoch,52)==NativeOnceResult::Pending && !job.stats().gbufferSubmitted,
                "actual Job cancellation starts with one real pending geometry COPY and no DIRECT Execute");
            if(reason==3)
            {
                state.actual.inbox.remove(texture.resource);
                ok(state.actual.cache.pump(2,2048),"consume actual Remove before production Job freshness guard");
                need(state.actual.inbox.pendingStatus(texture.resource,key.deviceEpoch)!=TextureCopyMiss::Removed,
                    "production Job consumed-Remove oracle cannot rely on queued inbox tombstone");
                need(job.poll(key,key.deviceEpoch,53)==NativeOnceResult::Failed &&
                    job.request()->failureReason()==RetainedOnceFailure::Removed && !job.stats().gbufferSubmitted,
                    "actual production Job rejects consumed logical Remove before any DIRECT Execute");
            }
            need(job.closeNonBlocking()==S_FALSE && job.result()==NativeOnceResult::Failed &&
                state.actual.cache.queue().telemetry().consumerHolds==0 &&
                job.request()->geometry()->telemetry().inFlightCopies==1,
                "actual Job close cancels early texture holds yet retains unresolved geometry COPY");
            ok(gate->Signal(1),"release canceled Job geometry COPY test gate");
        }
        else
        {
            state.actual.fixture.blockConsumer(reason==1?6:7);
            const auto start=GetTickCount64();
            while(!job.stats().gbufferSubmitted)
            {
                state.actual.fixture.markExternalExecutionPossible();
                need(job.poll(key,key.deviceEpoch,52)==NativeOnceResult::Pending,
                    "actual Job queues raster before timeout/reset while DIRECT is held");
                if(GetTickCount64()-start>=5000)throw std::runtime_error("cancellation Job raster submit test deadline");
                Sleep(1);
            }
            if(reason==2)
            {
                state.actual.inbox.configure(false,key.deviceEpoch);state.actual.inbox.configure(true,key.deviceEpoch);
            }
            need(job.poll(key,key.deviceEpoch,reason==1?170:53)==NativeOnceResult::Failed &&
                job.request()->failureReason()==(reason==1?RetainedOnceFailure::Expired:RetainedOnceFailure::Reset),
                "actual Job preserves specific deadline/reset reason after real raster submission");
            need(job.closeNonBlocking()==S_FALSE && !job.request()->geometry()->poisoned() &&
                !state.actual.cache.queue().telemetry().poisoned && job.renderer()!=nullptr,
                "known timeout/reset keeps actual in-flight renderer alive without falsely poisoning valid submitted work");
            state.actual.fixture.releaseConsumer();need(state.actual.fixture.drain(),"retire canceled actual Job DIRECT work");
        }
        const auto start=GetTickCount64();
        for(;;)
        {
            const auto hr=job.closeNonBlocking();if(hr==S_OK)break;
            need(hr==S_FALSE,"actual canceled Job retries close without blocking or losing owners");
            if(GetTickCount64()-start>=5000)throw std::runtime_error("canceled Job test-only close deadline");
            Sleep(1);
        }
        need(!job.created() && job.result()==NativeOnceResult::Failed &&
            state.actual.cache.queue().telemetry().consumerHolds==0,
            "actual canceled Job completes explicit cleanup only after owners are safe and retains failed acknowledgement");
        ok(state.actual.cache.pump(0,0),"consume safe canceled Job reset/retirement events");
    }
}
void actualLightingInFlightClose(RetainedTestState& state)
{
    auto& evidence=retainedLightingClose;
    const auto texture=freshRetainedTexture(state,181);const auto source=retainedMesh(texture,100);
    const auto key=retainedKey(901,NativeOnceKind::Simple);TerrainLightingParameters lighting;
    auto owned=std::make_unique<RetainedGrassOnceJob>();auto& job=*owned;state.jobs.push_back(std::move(owned));
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,
        key,40,41,160,2,source,retainedCamera(),&lighting)==S_OK,
        "accept one actual Job for cancellation while optional lighting is physically blocked");
    const auto start=GetTickCount64();
    while(!job.stats().gbufferSubmitted)
    {
        state.actual.fixture.markExternalExecutionPossible();
        need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending,"lighting-close Job first submits actual raster");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("lighting-close raster test deadline");
        Sleep(1);
    }
    need(state.actual.fixture.drain() && job.created() && job.renderer(),"retire only raster before installing the lighting-close gate");
    evidence.rasterReady=job.renderer()->ready()==S_OK;
    need(evidence.rasterReady,"lighting-close fixture proves raster was already ready before blocking lighting");
    // Existing earlier cases signal at most seven. This new wait holds only
    // commands recorded after the fully retired raster, not a timing delay.
    state.actual.fixture.blockConsumer(8);state.actual.fixture.markExternalExecutionPossible();
    need(job.poll(key,key.deviceEpoch,42)==NativeOnceResult::Pending && job.created() && job.request() && job.renderer() &&
        job.stats().phase==RetainedOncePhase::LightingWait && job.stats().gbufferVerified && job.stats().lightingSubmitted &&
        !job.stats().lightingInspectAttempted && !job.stats().readbacksVerified,
        "real optional lighting is submitted behind an unsignaled DIRECT gate after verified raster");
    evidence.before=job.stats();evidence.beforeResult=job.result();evidence.beforeCreated=job.created();
    auto* const jobIdentity=&job;auto* const request=job.request();
    auto* const geometry=request->geometry();auto* const renderer=job.renderer();const auto* const lightingReadback=job.lightingReadback();
    std::array<const CloudReadback*,4> readbacks{};
    for(unsigned plane=0;plane<readbacks.size();++plane)readbacks[plane]=job.readback(plane);
    need(geometry && geometry->created() && lightingReadback && std::all_of(readbacks.begin(),readbacks.end(),
        [](const CloudReadback* value){return value!=nullptr;}),"lighting-close case owns every exact wrapper before cancellation");
    evidence.geometryCopiesBefore=geometry->telemetry().copySubmissions;
    for(unsigned retry=0;retry<evidence.blockedResults.size();++retry)
    {
        evidence.blockedResults[retry]=job.closeNonBlocking();evidence.blocked=job.stats();
        evidence.blockedResult=job.result();evidence.blockedCreated=job.created();
        need(evidence.blockedResults[retry]==S_FALSE && job.created() && job.result()==NativeOnceResult::Failed &&
            job.stats().phase==RetainedOncePhase::CloseLightingWait,
            "blocked optional lighting makes every nonblocking close retain its State at CloseLightingWait");
        evidence.heldJob=state.jobs.back().get()==jobIdentity;evidence.heldRequest=job.request()==request;
        evidence.heldGeometry=job.request() && job.request()->geometry()==geometry && geometry->created();evidence.heldRenderer=job.renderer()==renderer;
        evidence.heldGbuffer=true;for(unsigned plane=0;plane<3;++plane)evidence.heldGbuffer=evidence.heldGbuffer && job.readback(plane)==readbacks[plane];
        evidence.heldDepth=job.readback(3)==readbacks[3];evidence.heldLighting=job.lightingReadback()==lightingReadback;
        need(evidence.heldJob && evidence.heldRequest && evidence.heldGeometry && evidence.heldRenderer &&
            evidence.heldGbuffer && evidence.heldDepth && evidence.heldLighting,"blocked close preserves the exact Job request geometry renderer and readback owners");
        evidence.poisonedWhileBlocked=geometry->poisoned() || renderer->poisoned() || state.actual.cache.queue().telemetry().poisoned;
        const auto& stats=job.stats();
        need(!evidence.poisonedWhileBlocked && stats.failureRecorded && stats.failure==E_ABORT && stats.failureHRESULT==E_ABORT &&
            stats.failurePhase==RetainedOncePhase::CloseCancel && stats.failurePlane==RetainedOncePlane::None &&
            stats.closeResultHRESULT==S_FALSE && !stats.closeFailureRecorded && stats.gbufferVerified && stats.lightingSubmitted &&
            !stats.lightingInspectAttempted && !stats.lightingInspectSucceeded && !stats.lightingVerified && !stats.readbacksVerified && !stats.passed,
            "known pending lighting records cancellation without poison inspection or fabricated final verification");
        evidence.pendingProven=true;
    }
    const auto beforeLate=job.stats();
    evidence.latePollUnchanged=job.poll(key,key.deviceEpoch,200)==NativeOnceResult::Failed && sameRetainedJobDiagnostics(beforeLate,job.stats());
    need(evidence.latePollUnchanged && job.created() && job.request()==request && job.renderer()==renderer &&
        job.renderer()->ready()==S_OK && job.request()->geometry()==geometry,"late poll preserves cancellation metadata and cannot restart the completed raster");
    evidence.geometryCopiesAfterLate=geometry->telemetry().copySubmissions;
    need(evidence.geometryCopiesBefore==1 && evidence.geometryCopiesAfterLate==1,"canceled lighting poll never recaptures or resubmits geometry");
    state.actual.fixture.releaseConsumer();evidence.gateReleased=true;
    evidence.tailDrained=state.actual.fixture.drain();need(evidence.tailDrained,"retire real queued lighting only after releasing the test gate");
    need(job.created() && job.lightingReadback()==lightingReadback,"retired canceled lighting still owns its readback before final close");
    const auto beforeFixtureInspect=job.stats();evidence.fixtureInspectAttempted=true;
    evidence.fixtureInspectHRESULT=job.lightingReadback()->inspect(evidence.fixturePixels);evidence.fixtureInspectSucceeded=evidence.fixtureInspectHRESULT==S_OK;
    evidence.fixtureInspectMetadataUnchanged=sameRetainedJobDiagnostics(beforeFixtureInspect,job.stats());
    need(evidence.fixtureInspectSucceeded && evidence.fixturePixels.finite && evidence.fixturePixels.pixels==256 &&
        evidence.fixturePixels.nonzeroPixels==120 && evidence.fixtureInspectMetadataUnchanged && !job.stats().lightingInspectAttempted &&
        !job.stats().readbacksVerified,"fixture-only retired pixel inspection proves canceled lighting executed without Job verification");
    evidence.releasedClose=job.closeNonBlocking();evidence.after=job.stats();
    evidence.afterResult=job.result();evidence.afterCreated=job.created();
    evidence.gettersCleared=!job.created() && !job.request() && !job.renderer() && !job.lightingReadback();
    for(unsigned plane=0;plane<readbacks.size();++plane)evidence.gettersCleared=evidence.gettersCleared && !job.readback(plane);
    need(evidence.releasedClose==S_OK && evidence.gettersCleared && job.result()==NativeOnceResult::Failed &&
        job.stats().phase==RetainedOncePhase::Closed && job.stats().failurePhase==RetainedOncePhase::CloseCancel &&
        job.stats().failureHRESULT==E_ABORT && job.stats().failure==E_ABORT && !job.stats().closeFailureRecorded &&
        !job.stats().lightingInspectAttempted && !job.stats().lightingVerified && !job.stats().readbacksVerified,
        "post-retirement close frees every owner but retains canceled result and first failure instead of final Submitted");
    const auto beforeDuplicate=job.stats();evidence.duplicateClose=job.closeNonBlocking();
    evidence.duplicateUnchanged=sameRetainedJobDiagnostics(beforeDuplicate,job.stats());
    need(evidence.duplicateClose==S_OK && evidence.duplicateUnchanged,"closed lighting Job duplicate close is idempotent");
    evidence.closedPollUnchanged=job.poll(key,key.deviceEpoch,200)==NativeOnceResult::Failed && sameRetainedJobDiagnostics(beforeDuplicate,job.stats());
    need(evidence.closedPollUnchanged && !job.created(),"post-close late poll cannot recreate canceled lighting work");
    ok(state.actual.cache.pump(0,0),"observe completed canceled-lighting texture retirement");evidence.completed=true;
}
void adoptedOwnerPoisonRetention(RetainedTestState& state)
{
    const auto texture=freshRetainedTexture(state,149);const auto source=retainedMesh(texture,20);
    const auto key=retainedKey(401,NativeOnceKind::Simple);auto& request=newRetainedRequest(state);
    acceptRetained(state,request,key,source,30,31,150);waitRetained(request,key,32);
    const auto renderer=recordRetainedRenderer(state,*request.source(),*request.view(),TexturedMeshMode::OpaqueSimple,&request);
    need(!request.texturesForAdoption()->created(),"poison oracle starts after early texture bindings moved into actual renderer");
    submitDraw(state.actual,renderer);need(request.markSubmitted(key)==S_OK,"record actual submitted phase before uncertain caller failure");
    need(FAILED(request.fail(key,E_FAIL,true)) && request.failureReason()==RetainedOnceFailure::Poisoned &&
        request.geometry()->poisoned() && state.actual.cache.queue().telemetry().poisoned,
        "uncertain actual Execute poisons geometry AND original texture owner even after early bindings were moved-from");
    need(FAILED(request.closeNonBlocking()),"uncertain retained request never fabricates successful close");
    need(state.actual.fixture.drain(),"independent test tail completes physical poisoned draw");
    need(FAILED(request.closeNonBlocking()) && request.geometry()->telemetry().liveVersions==1 &&
        state.actual.cache.queue().telemetry().liveVersions>=1,
        "real tail completion does not clear poisoned multi-owner evidence");
}
} // namespace

int main(int argc,char** argv)
{
    std::filesystem::path output;bool gbv=false;
    for(int n=1;n<argc;++n)
    {
        const std::string arg=argv[n];
        if(arg=="--output" && n+1<argc)output=std::filesystem::u8path(argv[++n]);
        else if(arg=="--gpu-validation")gbv=true;else return 2;
    }
    if(output.empty()||std::filesystem::exists(output)||!std::filesystem::is_directory(output.parent_path()))return 2;
    std::string adapter,failure,status="FAIL";int code=1;unsigned warnings=0;RetainedDiagnostics diagnostics;
    try
    {
        RetainedTestOwner owner;auto& state=owner.get();
        if(!state.actual.fixture.initialize(gbv,adapter))
        {status="NOT_RUN";code=77;failure="Required hardware/debug/validation unavailable";}
        else
        {
            NativeCopyTextureCacheConfig config;config.slotCount=1;config.uploadBytes=8192;
            config.destinationBytes=16*65536;config.cpuBytes=1024;config.maxEntries=4;config.maxVersions=8;
            need(state.actual.cache.create(state.actual.fixture.device(),state.actual.fixture.direct(),73,
                state.actual.inbox,config)==S_OK,"create actual texture COPY cache for retained Once acceptance");
            state.actual.cacheCreated=true;state.actual.inbox.configure(true,73);
            earlyExactHoldThroughActualDraw(state,NativeOnceKind::Grass,false);
            earlyExactHoldThroughActualDraw(state,NativeOnceKind::Simple,true);
            guardCountsAndFixedDeadline(state);pendingStopCases(state);
            actualProductionJob(state,false);actualProductionJob(state,true);actualSubmittedRasterValidationFailure(state);
            actualJobCancellation(state);actualRealisticImageContentCases(state);actualLightingContentCases(state);actualLightingInFlightClose(state);adoptedOwnerPoisonRetention(state);
            diagnostics=retainedDiagnostics(state.actual.fixture.info());warnings=checkDebug(state.actual.fixture.info());
            need(diagnostics.warnings==warnings,"retained warning histogram accounts for all actual warnings");
            checkRealisticImageContentExpectations();
            checkLightingContentExpectations();
            owner.quarantine();status="PASS";code=0;
        }
    }
    catch(const std::exception& error){failure=error.what();}
    const std::string report="{\"schema\":\"firedodo-f1-retained-once-gpu-v1\",\"status\":"+quote(status)+
        ",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv?"true":"false")+
        ",\"failure\":"+quote(failure)+",\"validation_warnings\":"+std::to_string(warnings)+
        ",\"validation_diagnostics\":"+diagnostics.json()+
        ",\"early_exact_n_survives_n_plus_1\":"+(code==0?"true":"false")+
        ",\"actual_retained_renderer_default_ia\":"+(code==0?"true":"false")+
        ",\"all_mrt_depth_oracles\":"+(code==0?"4":"0")+
        ",\"actual_production_job_raster_and_lighting\":"+(code==0?"true":"false")+
        ",\"job_submitted_only_after_all_readbacks\":"+(code==0?"true":"false")+
        ",\"detailed_job_phase_inspect_and_cleanup_metadata\":"+(code==0?"true":"false")+
        ",\"submitted_raster_can_fail_image_verification\":"+(code==0&&retainedImageFailureEvidence.completed?"true":"false")+
        ",\"synthetic_image_failure\":"+retainedImageFailureEvidence.json()+
        ",\"realistic_image_content_cases\":"+retainedContentCasesJson()+
        ",\"lighting_content_cases\":"+retainedLightingCasesJson()+
        ",\"lighting_in_flight_close\":"+retainedLightingClose.json()+
        ",\"actual_job_cancel_timeout_reset_cleanup\":"+(code==0?"true":"false")+
        ",\"optional_lighting_image_parity\":false"+
        ",\"old_n_differs_from_new_n_plus_1_image\":"+(code==0?"true":"false")+
        ",\"single_capture_single_geometry_submission\":"+(code==0?"true":"false")+
        ",\"owner_kind_epoch_fixed_deadline_guards\":"+(code==0?"true":"false")+
        ",\"selected_source_vs_expanded_native_draws\":"+(code==0?"true":"false")+
        ",\"cancel_timeout_reset_remove_retention\":"+(code==0?"true":"false")+
        ",\"consumed_remove_request_and_job_guards\":"+(code==0?"true":"false")+
        ",\"uncertain_after_adoption_poisons_both_owners\":"+(code==0?"true":"false")+
        ",\"bridge_global_single_owner_gate_executed\":false,\"viewer_executed\":false,\"performance_qualified\":false,"
        "\"scope\":\"Actual retained request and same production Job used by bridge, early exact texture leases, pending DEFAULT geometry, real GrassMask/OpaqueSimple MRT/depth and optional-lighting GPU output; synthetic all-clipped RasterValidate failure after real submission does not identify the manual-scene cause; no viewer/bridge execution, lighting image parity or submit-failure fault injection\"}\n";
    try{writeNew(output,report);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    std::cout<<report;return code;
}
