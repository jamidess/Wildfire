// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual continuous frontend with the opt-in DEFAULT/COPY geometry profile.
// Subject: real NativeContinuousWorldRenderer after enableCopyQueueGeometry.
// Control: a separate legacy UPLOAD renderer given explicitly CPU-assembled
// expected revisions/pose/material. A third subject proves retention after a
// simulated uncertain submission (the list is never executed).
// Explicit readback test mode only; no viewer, bridge, Once or GPU mutants.
#define FIREDODO_CONTINUOUS_GEOMETRY_TEST_HOOKS 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include "../firedodo_native_continuous_world.h"
#include "../firedodo_native_continuous_world_bridge.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <memory>
#include <cstdlib>

namespace
{
using namespace firedodo_native;
template<class T> using Com = Microsoft::WRL::ComPtr<T>;
constexpr Id testEpoch = 74, sharedBuffer = 900, sideBuffer = 950, drawA = 101, drawB = 900, drawC = 102;
constexpr unsigned imageWidth = 32, imageHeight = 32;
constexpr ULONGLONG pendingTimeoutMs = 5000;
unsigned checks = 0;
void need(bool condition,const char* message)
{ ++checks; if (!condition) throw std::runtime_error(message); }
void ok(HRESULT hr,const char* message) { need(SUCCEEDED(hr),message); }
std::string quote(const std::string& value)
{
    std::ostringstream out; out << '"';
    for (const unsigned char c : value)
    {
        if (c == '\\' || c == '"') out << '\\' << c;
        else if (c == '\n') out << "\\n";
        else if (c == '\r') out << "\\r";
        else if (c == '\t') out << "\\t";
        else if (c < 32) { const char* hex = "0123456789abcdef"; out << "\\u00" << hex[c>>4] << hex[c&15]; }
        else out << c;
    }
    out << '"'; return out.str();
}
void writeNew(const std::filesystem::path& path,const std::string& bytes)
{
    if (std::filesystem::exists(path)) throw std::runtime_error("report already exists");
    std::ofstream stream(path,std::ios::binary|std::ios::out); stream.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    if (!stream) throw std::runtime_error("report write failed");
}
std::array<float,16> identity4()
{ return {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}; }
std::vector<NativeSkinJointMatrix> palette(bool shifted)
{
    NativeSkinJointMatrix a{1,0,0,0,0,1,0,0,0,0,1,0};
    if (shifted) a[7] = .125f;
    return {a,a};
}
SkyTextureSnapshot white()
{
    SkyTextureSnapshot result; result.resource = 100; result.revision = 1; result.role = SkyTextureRole::Environment;
    result.format = SkyTextureFormat::LinearRGBA8; result.filter = SkyTextureFilter::Point;
    result.u = result.v = SkyTextureWrap::Clamp; result.lastMip = 0;
    SkyTextureMip mip; mip.width = mip.height = 1; mip.bytes = MipByteBuffer(4,255); result.mips.push_back(std::move(mip)); return result;
}
GrassVertex vertex(std::array<float,3> position)
{
    GrassVertex result{}; result.position = position; result.normal = {0,0,1}; result.uv = {0,0};
    result.color = {255,255,255,255}; result.weights = {.75f,1.25f,0,0}; return result;
}
// Shared buffer: draw A uses [0,3], draw B uses [3,6] (a quad).
NativeVertexBufferContract sharedMesh(std::uint64_t revision,bool changedA)
{
    NativeVertexBufferContract source; source.bufferId = sharedBuffer; source.revision = revision;
    const std::array<std::array<float,3>,7> points{{{{-.22f,-.25f,.4f}},{{.22f,-.25f,.4f}},{{0,.25f,.4f}},
        {{-.22f,-.25f,.4f}},{{.22f,-.25f,.4f}},{{.22f,.25f,.4f}},{{-.22f,.25f,.4f}}}};
    for (std::size_t n = 0; n < points.size(); ++n)
    {
        auto point = points[n]; if (changedA && n < 3) point[0] -= .0625f;
        source.vertices.push_back(vertex(point));
    }
    source.indices = {0,1,2,3,4,5,3,5,6};
    need(source.valid(),"independent CPU shared mesh has seven vertices and bounded R32 triangle indices"); return source;
}
// Side buffer: draw C, a small triangle in the top centre.
NativeVertexBufferContract sideMesh(std::uint64_t revision,bool taller,Id bufferId = sideBuffer)
{
    NativeVertexBufferContract source; source.bufferId = bufferId; source.revision = revision;
    source.vertices = {vertex({-.15f,-.12f,.4f}),vertex({.15f,-.12f,.4f}),vertex({0,taller ? .3f : .12f,.4f})};
    source.indices = {0,1,2};
    need(source.valid(),"independent CPU side mesh is one bounded triangle"); return source;
}
struct Request
{
    std::uint64_t shared = 1, side = 1;
    bool poseB = false, tintC = false, includeC = true;
    Id sideId = sideBuffer;
    std::optional<NativeSceneDrawCommand> customDrawC;
};
NativeSceneProfilePacket packet(Id frame,Id previous,const Request& request)
{
    NativeSceneProfilePacket result; result.profileKind = NativeCameraProfileKind::MainScene;
    auto& base = result.basePacket; base.frame.number = frame; base.frame.previous = previous; base.frame.reset = previous ? Reset::None : Reset::FirstFrame;
    base.epoch = testEpoch; base.camera.frame = frame; base.camera.epoch = testEpoch; base.camera.viewport = {imageWidth,imageHeight};
    base.camera.view = base.camera.projection = identity4();
    base.sceneTarget.targetId = 200; base.sceneTarget.epoch = testEpoch; base.sceneTarget.extent = {imageWidth,imageHeight};
    base.sceneTarget.colorTargetCount = 1; base.sceneTarget.colorFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; base.sceneTarget.depthFormat = DXGI_FORMAT_D32_FLOAT;
    base.uiTarget = base.sceneTarget; base.uiTarget.targetId = 201; base.sceneClearColor = {0,0,0,1};
    const auto add = [&](Id drawId,Id buffer,std::uint64_t revision,std::uint32_t first,std::uint32_t count,float dx,float dy,
        std::array<float,4> color,bool pose,Id materialId,std::uint64_t materialRevision)
    {
        NativeSceneDrawCommand draw; draw.drawId = drawId; draw.vertexBufferId = buffer; draw.vertexBufferRevision = revision;
        draw.firstIndex = first; draw.indexCount = count; draw.modelMatrix = identity4(); draw.modelMatrix[3] = dx; draw.modelMatrix[7] = dy;
        draw.material.materialId = materialId; draw.material.revision = materialRevision;
        draw.material.family = NativeMaterialFamily::SimpleOpaque; draw.material.rigged = true; draw.material.baseColorFactor = color;
        auto& slot = draw.material.slots[0]; slot.assetId = 100; slot.contentRevision = 1; slot.role = SkyTextureRole::Environment;
        slot.sampler.format = SkyTextureFormat::LinearRGBA8; slot.sampler.filter = SkyTextureFilter::Point; slot.sampler.wrapU = slot.sampler.wrapV = SkyTextureWrap::Clamp; slot.sampler.lastMip = 0;
        draw.shader.program = NativeShaderProgramKind::SimpleOpaque; draw.shader.skinned = true; draw.skinJoints = palette(pose);
        draw.isAvatarBody = true; draw.renderState.cullMode = NativeCullMode::None; draw.renderState.blendMode = NativeBlendMode::Opaque;
        draw.renderState.depthEnable = draw.renderState.depthWrite = true; draw.renderState.depthFunc = NativeDepthFunc::LessEqual;
        base.sceneDraws.push_back(std::move(draw));
    };
    add(drawA,sharedBuffer,request.shared,0,3,-.45f,0,{.8f,.2f,.1f,1},false,300,1);
    add(drawB,sharedBuffer,request.shared,3,6,.45f,0,{.1f,.3f,.8f,1},request.poseB,301,1);
    if (request.includeC)
    {
        if (request.customDrawC)
            base.sceneDraws.push_back(*request.customDrawC);
        else
            add(drawC,request.sideId,request.side,0,3,0,.6f,request.tintC ? std::array<float,4>{.9f,.9f,.2f,1} : std::array<float,4>{.1f,.8f,.2f,1},
                false,302,request.tintC ? 2u : 1u);
    }
    need(base.valid() && evaluateSceneProfileAdmission(result).admitted(),"complete packet uses shared/side buffers and distinct draw namespaces"); return result;
}
NativeContinuousGeometryCacheConfig geometryConfig()
{
    NativeContinuousGeometryCacheConfig config;
    config.cache.maxEntries = 8; config.cache.maxPendingJobs = 4; config.cache.cpuBytes = 4ull*1024*1024;
    config.cache.copy.slotCount = 2; config.cache.copy.uploadBytes = 1ull*1024*1024;
    config.cache.copy.destinationBytes = 8ull*1024*1024; config.cache.copy.maxVersions = 16;
    config.maxJobsPerFrame = 1; config.maxPayloadBytesPerFrame = 64ull*1024;
    return config;
}
// Two logical identities only, idle eviction after two frames.
NativeContinuousGeometryCacheConfig capacityConfig()
{
    auto config = geometryConfig(); config.cache.maxEntries = 2; config.cache.maxPendingJobs = 2; config.evictAfterIdleFrames = 2;
    return config;
}
struct World
{
    std::unique_ptr<NativeContinuousWorldRenderer> renderer;
    NativeGlAuditTracker audit;
    Com<ID3D12CommandQueue> queue;
    Com<ID3D12Fence> proof;
    UINT64 proofValue = 0;
    Id lastAccepted = 0;
    bool uncertain = false;
};
struct GeometryState
{
    Com<IDXGIFactory6> factory;
    Com<IDXGIAdapter1> adapter;
    Com<ID3D12Device> device;
    Com<ID3D12InfoQueue> info;
    World actual,control,probe,capacity;
    bool fatal = false,probeTerminal = false;
    unsigned pairs = 0,rasters = 0,pendingAttempts = 0;
    Id nextFrame = 1;
    bool poisoned(const World& world) const noexcept
    {
        return world.renderer && (world.renderer->poisoned() || world.renderer->assetCache().poisoned() ||
            world.renderer->resourceArena().poisoned() || world.renderer->geometryCacheTelemetry().poisoned);
    }
    // The probe is intentionally driven into poison and quarantined; it never makes the subject/control terminal.
    bool knownTerminal() const noexcept { return fatal || poisoned(actual) || poisoned(control) || poisoned(capacity); }
    bool terminal() const noexcept { return knownTerminal() || actual.uncertain || control.uncertain || capacity.uncertain; }
    bool tail(World& world,bool completingKnownSuccessfulSubmission = false) noexcept
    {
        if (knownTerminal() || (!completingKnownSuccessfulSubmission && terminal())) return false;
        if (!world.queue || !world.proof || world.proofValue == invalidCompletion-1) { fatal = true; return false; }
        if (FAILED(world.queue->Signal(world.proof.Get(),++world.proofValue))) { fatal = true; return false; }
        const auto start = GetTickCount64();
        for (;;)
        {
            const auto completed = world.proof->GetCompletedValue(); if (completed == invalidCompletion) { fatal = true; return false; }
            if (completed >= world.proofValue) return true;
            if (GetTickCount64()-start >= 5000) { fatal = true; return false; } Sleep(1);
        }
    }
    bool initialize(bool gbv,std::string& name)
    {
        Com<ID3D12Debug> debug; if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) return false; debug->EnableDebugLayer();
        if (gbv) { Com<ID3D12Debug1> validation; if (FAILED(debug.As(&validation))) return false; validation->SetEnableGPUBasedValidation(TRUE); }
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;
        for (UINT n = 0;; ++n)
        {
            Com<IDXGIAdapter1> candidate; const auto hr = factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&candidate));
            if (hr == DXGI_ERROR_NOT_FOUND) break; if (FAILED(hr)) return false;
            DXGI_ADAPTER_DESC1 desc{}; if (FAILED(candidate->GetDesc1(&desc)) || (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
            if (SUCCEEDED(D3D12CreateDevice(candidate.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))
            { adapter = candidate; char text[256]{}; std::size_t converted = 0; wcstombs_s(&converted,text,sizeof(text),desc.Description,_TRUNCATE); name = text; break; }
        }
        if (!device || FAILED(device.As(&info))) return false;
        for (auto* world : {&actual,&control,&probe,&capacity})
        {
            world->renderer = std::make_unique<NativeContinuousWorldRenderer>();
            NativeContinuousUpdateBudget budget; budget.allowBoundedOldestSlotWait = false; budget.maxAuxiliaryPassesPerTick = 0;
            const auto initialized = world->renderer->initialize(device.Get(),testEpoch,{}, {},budget);
            if (FAILED(initialized)) fatal = true;
            ok(initialized,"create real persistent three-slot continuous renderer");
            world->renderer->setPacingMode(NativeContinuousPacingMode::DiagnosticValidationReadback); world->queue = world->renderer->commandQueue();
            const auto fenced = device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&world->proof));
            if (FAILED(fenced)) fatal = true;
            ok(fenced,"create observation-only owned actual-queue proof fence");
        }
        need(control.renderer->geometrySource() == NativeContinuousGeometrySource::LegacyUploadAssetCache,"legacy UPLOAD geometry stays the default profile");
        for (auto* world : {&actual,&probe,&capacity})
        {
            const auto enabled = world->renderer->enableCopyQueueGeometry(world == &capacity ? capacityConfig() : geometryConfig());
            if (FAILED(enabled)) fatal = true;
            ok(enabled,"explicitly opt into the renderer-owned DEFAULT/COPY geometry profile");
            need(world->renderer->geometrySource() == NativeContinuousGeometrySource::CopyQueueGeometryCache &&
                world->renderer->geometryConsumerTimeline().valid() &&
                world->renderer->geometryConsumerTimeline().kind == QueueKind::Direct,
                "profile registers a real DIRECT consumer timeline");
        }
        need(actual.renderer->enableCopyQueueGeometry(geometryConfig()) == E_UNEXPECTED,"profile cannot be installed twice");
        return true;
    }
    bool drain(World& world) noexcept
    {
        for (unsigned n = 0; n < NativeContinuousWorldRenderer::kMaxInFlightFrames; ++n)
        { if (terminal() || FAILED(world.renderer->waitForSlotRetiredBounded(n,5000))) { fatal = true; return false; } }
        if (terminal() || !tail(world)) { fatal = true; return false; }
        world.renderer->retireCompletedSlotsNonBlocking(); return !terminal();
    }
    bool close() noexcept
    {
        if (probe.renderer)
        {
            // A poisoned/uncertain probe is retained in full: never destroyed, never drained.
            if (probeTerminal || poisoned(probe)) (void)probe.renderer.release();
            else
            {
                if (!drain(probe) || probe.renderer->closeCopyGeometryNonBlocking() != S_OK) { fatal = true; return false; }
                probe.renderer.reset();
            }
        }
        if (terminal()) return false;
        for (auto* world : {&actual,&control,&capacity}) if (world->renderer)
        {
            if (!drain(*world)) return false;
            if (world->renderer->closeCopyGeometryNonBlocking() != S_OK) { fatal = true; return false; }
        }
        actual.renderer.reset(); control.renderer.reset(); capacity.renderer.reset(); return !terminal();
    }
};
class GeometryOwner
{
    std::unique_ptr<GeometryState> m = std::make_unique<GeometryState>();
public:
    GeometryState& get() { return *m; }
    void quarantine() noexcept { (void)m.release(); }
    ~GeometryOwner() { if (m && !m->close()) (void)m.release(); }
};
struct Tick { HRESULT hr = E_FAIL; NativeContinuousTickCheck check = NativeContinuousTickCheck::Ready; NativeContinuousTickReceipt receipt; };
struct Image { std::vector<std::uint8_t> rgba; NativeContinuousTickReceipt receipt; };
bool nothingSubmitted(const World& world,const NativeContinuousWorldTelemetry& before)
{
    const auto& after = world.renderer->telemetry();
    return after.acceptedTicks == before.acceptedTicks && after.perSlotSubmissions == before.perSlotSubmissions &&
        after.lastAcceptedFrameNumber == before.lastAcceptedFrameNumber && after.lastSubmittedGlobalFence == before.lastSubmittedGlobalFence;
}
Tick attempt(GeometryState& state,World& world,Id frame,const Request& request)
{
    need(!state.knownTerminal(),"known terminal state forbids further renderer or device calls");
    Tick result; const auto before = world.renderer->telemetry(); world.uncertain = true;
    result.hr = world.renderer->submitWorldTick(packet(frame,world.lastAccepted,request),{},world.audit,result.receipt,nullptr,&result.check);
    if (result.hr == S_OK && result.check == NativeContinuousTickCheck::Ready && !state.knownTerminal())
    {
        ++state.rasters; need(state.tail(world,true),"actual successful submission retires through an owned queue tail before uncertainty clears");
        world.uncertain = false; world.lastAccepted = frame;
    }
    else if (result.check != NativeContinuousTickCheck::PoisonedUncertainSubmission && nothingSubmitted(world,before) && !state.knownTerminal())
        world.uncertain = false;
    return result;
}
bool pendingCopy(const Tick& tick)
{
    return tick.hr == DXGI_ERROR_WAS_STILL_DRAWING && tick.check == NativeContinuousTickCheck::BackpressureResourceBusy &&
        tick.receipt.geometryCheck == NativeContinuousGeometryCheck::PendingCopy;
}
Tick untilReady(GeometryState& state,const Request& request,unsigned& attempts)
{
    const auto start = GetTickCount64(); attempts = 0;
    for (;;)
    {
        auto tick = attempt(state,state.actual,state.nextFrame++,request); ++attempts; ++state.pendingAttempts;
        if (tick.hr == S_OK && tick.check == NativeContinuousTickCheck::Ready) return tick;
        need(pendingCopy(tick) && !state.actual.uncertain,"only explicit PendingCopy backpressure occurs while exact geometry uploads");
        need(state.actual.renderer->heldGeometryLeaseCount() == 0 && state.actual.renderer->geometryCacheTelemetry().copy.consumerHolds == 0,
            "a pending frame cancels every prepared lease and submits nothing");
        need(GetTickCount64()-start < pendingTimeoutMs,"real COPY completion is observed within the bounded test window");
        Sleep(1);
    }
}
void pollUntil(World& world,Id buffer,std::uint64_t revision)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        ok(world.renderer->pollCopyGeometryNonBlocking(),"poll-only COPY observation succeeds");
        if (world.renderer->publishedGeometryRevision(buffer) == revision) return;
        need(GetTickCount64()-start < pendingTimeoutMs,"published revision observed within the bounded test window");
        Sleep(1);
    }
}
enum class Region { Left, Centre, Right };
bool inRegion(unsigned x,Region region) { return region == Region::Left ? x < 13 : region == Region::Centre ? (x >= 13 && x < 19) : x >= 19; }
void visible(const std::vector<std::uint8_t>& image,bool expectCentre = true)
{
    unsigned left = 0,centre = 0,right = 0,clear = 0;
    for (unsigned y = 0; y < imageHeight; ++y) for (unsigned x = 0; x < imageWidth; ++x)
    {
        const auto at = (y*imageWidth+x)*4; const bool ink = image[at] || image[at+1] || image[at+2];
        if (!ink) ++clear; else if (inRegion(x,Region::Left)) ++left; else if (inRegion(x,Region::Centre)) ++centre; else ++right;
    }
    need(left >= 12 && right >= 12 && (expectCentre ? centre >= 4 : centre == 0) && clear >= 256,
        "every expected independent draw ROI (and only those) plus a clear region is actually visible");
}
unsigned difference(const std::vector<std::uint8_t>& a,const std::vector<std::uint8_t>& b,Region region)
{
    need(a.size() == b.size() && a.size() == imageWidth*imageHeight*4,"ROI comparisons use complete actual color planes"); unsigned changed = 0;
    for (unsigned y = 0; y < imageHeight; ++y) for (unsigned x = 0; x < imageWidth; ++x)
        if (inRegion(x,region)) changed += std::memcmp(a.data()+(y*imageWidth+x)*4,b.data()+(y*imageWidth+x)*4,4) != 0;
    return changed;
}
Image pairWith(GeometryState& state,const Tick& accepted,const Request& expected,std::uint32_t expectedLeases = 2)
{
    need(accepted.hr == S_OK && accepted.check == NativeContinuousTickCheck::Ready && accepted.receipt.geometryCheck == NativeContinuousGeometryCheck::Ready,
        "subject frame was accepted from exact DEFAULT/COPY geometry");
    const auto control = attempt(state,state.control,state.actual.lastAccepted,expected);
    need(control.hr == S_OK && control.check == NativeContinuousTickCheck::Ready && control.receipt.geometryCheck == NativeContinuousGeometryCheck::NotUsed,
        "legacy control renders the same frame identity from explicitly assembled expected state");
    Image result; result.rgba = accepted.receipt.mainSceneReceipt.frameReceipt.rgba8Readback; result.receipt = accepted.receipt;
    need(result.rgba.size() == imageWidth*imageHeight*4 && accepted.receipt.normalTickPerformedReadback,"explicit diagnostic test mode returns the complete subject color image");
    need(result.rgba == control.receipt.mainSceneReceipt.frameReceipt.rgba8Readback,
        "EVERY subject DEFAULT/COPY pixel matches the independent legacy UPLOAD control for the expected revisions/ranges/pose/material");
    need(accepted.receipt.geometryLeases == expectedLeases && accepted.receipt.geometrySealedConsumerValue != 0 &&
        state.actual.renderer->heldGeometryLeaseCount() == 0 && state.actual.renderer->geometryCacheTelemetry().copy.consumerHolds == 0,
        "one lease per exact buffer revision was sealed after Execute; none outlives its seal");
    need(state.actual.renderer->assetCache().queryResidency().liveBufferEntries == 0,"subject never creates UPLOAD asset-cache geometry");
    visible(result.rgba,expected.includeC); ++state.pairs; return result;
}
std::string firstFramePending(GeometryState& state,Image& latest)
{
    auto& subject = *state.actual.renderer;
    state.actual.renderer->seedWorldAssets({white()},{sharedMesh(1,false),sideMesh(1,false)});
    state.control.renderer->seedWorldAssets({white()},{sharedMesh(1,false),sideMesh(1,false)});
    const Request request{};
    const auto first = attempt(state,state.actual,state.nextFrame++,request); ++state.pendingAttempts;
    need(pendingCopy(first) && !state.actual.uncertain,"first exact frame is pending: admitted COPY publishes only after a later observed completion");
    const auto cache = subject.geometryCacheTelemetry(); const auto geometry = subject.geometryTelemetry();
    need(cache.copy.copySubmissions == 1 && cache.copy.actualCopyQueueType && cache.pendingJobs == 1 && geometry.stagedUpdates == 2 &&
        geometry.admissionFrames == 1 && geometry.chargedJobs == 1 && geometry.pendingCopyFrames == 1,
        "one per-frame COPY job is admitted on a real COPY queue; the second staged buffer waits for a later frame quota");
    need(subject.telemetry().acceptedTicks == 0 && subject.telemetry().perSlotSubmissions == std::array<std::uint64_t,3>{0,0,0} &&
        subject.heldGeometryLeaseCount() == 0 && cache.copy.consumerHolds == 0,"pending frame submits no slot and holds no lease");
    unsigned attempts = 0; const auto ready = untilReady(state,request,attempts);
    latest = pairWith(state,ready,request);
    const auto after = subject.geometryCacheTelemetry();
    need(after.copy.copySubmissions == 2 && after.pendingJobs == 0 && subject.publishedGeometryRevision(sharedBuffer) == 1 &&
        subject.publishedGeometryRevision(sideBuffer) == 1 && state.control.renderer->assetCache().queryResidency().liveBufferEntries == 2,
        "both buffers took exactly one real COPY each; control alone used legacy UPLOAD buffers");
    return "{\"name\":\"first_frame_pending_then_exact\",\"completed\":true,\"pairs\":1,\"pixel_pairs\":1024,\"first_attempt_pending\":true,"
        "\"jobs_per_frame\":1,\"copy_submissions\":2,\"leases_per_frame\":2,\"subject_upload_buffers\":0,\"control_upload_buffers\":2,"
        "\"retry_attempts\":"+std::to_string(attempts)+"}";
}
std::string publishedWhileUploading(GeometryState& state,Image& latest)
{
    auto& subject = *state.actual.renderer;
    const auto next = sharedMesh(2,true);
    need(subject.enqueueStreamingBufferUpdate(next,NativeContinuousUpdatePriority::CriticalMainScene,state.nextFrame),"enqueue real shared-buffer content revision 2");
    const auto copiesBefore = subject.geometryCacheTelemetry().copy.copySubmissions;
    const Request request{};
    const auto during = attempt(state,state.actual,state.nextFrame++,request);
    need(during.hr == S_OK && during.check == NativeContinuousTickCheck::Ready && during.receipt.scheduledStreamingJobs == 1,
        "revision 1 keeps rendering in the same tick that applies, stages and admits revision 2");
    need(subject.publishedGeometryRevision(sharedBuffer) == 1 && subject.geometryCacheTelemetry().copy.copySubmissions == copiesBefore+1,
        "revision 2 COPY was really submitted but is not yet published");
    const auto duringImage = pairWith(state,during,request);
    need(duringImage.rgba == latest.rgba,"image during the upload is exactly the published revision-1 image");
    const auto chargedBefore = subject.geometryTelemetry().chargedJobs;
    pollUntil(state.actual,sharedBuffer,2);
    const auto cache = subject.geometryCacheTelemetry();
    need(cache.copy.copySubmissions == copiesBefore+1 && subject.geometryTelemetry().chargedJobs == chargedBefore,
        "poll-only progress admits no COPY work and charges no frame quota");
    need(cache.copy.retiredVersions == 1 && cache.copy.liveVersions == 2,
        "superseded revision 1 is released only once its sealed consumer uses have completed");
    state.control.renderer->seedWorldAssets({white()},{next,sideMesh(1,false)});
    const auto after = attempt(state,state.actual,state.nextFrame++,request);
    Request expected = request; expected.shared = 2;
    const auto image = pairWith(state,after,expected);
    need(difference(latest.rgba,image.rgba,Region::Left) >= 4 && difference(latest.rgba,image.rgba,Region::Right) == 0 &&
        difference(latest.rgba,image.rgba,Region::Centre) == 0,"published revision 2 changes only draw A's sub-range of the shared buffer");
    latest = image;
    return "{\"name\":\"published_n_while_n1_uploads\",\"completed\":true,\"pairs\":2,\"pixel_pairs\":2048,\"same_tick_n_rendered\":true,"
        "\"n1_copy_submitted_before_publish\":true,\"poll_only_charged_jobs\":0,\"retired_versions\":1,\"only_A_changed\":true}";
}
std::string explicitNewRevisionPending(GeometryState& state,Image& latest)
{
    auto& subject = *state.actual.renderer;
    const auto next = sideMesh(2,true);
    need(subject.enqueueStreamingBufferUpdate(next,NativeContinuousUpdatePriority::CriticalMainScene,state.nextFrame),"enqueue real side-buffer content revision 2");
    Request request; request.shared = 2; request.side = 2;
    const auto before = subject.telemetry(); const auto geometryBefore = subject.geometryTelemetry();
    const auto copiesBefore = subject.geometryCacheTelemetry().copy.copySubmissions;
    const auto rejected = attempt(state,state.actual,state.nextFrame++,request); ++state.pendingAttempts;
    need(pendingCopy(rejected) && !state.actual.uncertain,"explicit request for unpublished revision 2 is pending, never replaced by revision 1");
    const auto geometry = subject.geometryTelemetry();
    need(geometry.leasesCancelled == geometryBefore.leasesCancelled+1 && geometry.leasesAcquired == geometryBefore.leasesAcquired+1 &&
        subject.heldGeometryLeaseCount() == 0 && subject.geometryCacheTelemetry().copy.consumerHolds == 0,
        "the already prepared shared-buffer lease is cancelled because its list was never executed");
    need(subject.telemetry().acceptedTicks == before.acceptedTicks && subject.telemetry().perSlotSubmissions == before.perSlotSubmissions &&
        subject.pendingStreamingJobCount() == 1 && rejected.receipt.scheduledStreamingJobs == 0,
        "rejected frame rolls back acceptance, slot submissions and the streaming job");
    need(subject.geometryCacheTelemetry().copy.copySubmissions == copiesBefore+1,"external COPY admission is not rolled back with the CPU checkpoint");
    const auto stagedAfterReject = subject.geometryTelemetry().stagedUpdates;
    need(stagedAfterReject == geometryBefore.stagedUpdates+1,"the rejected tick staged exactly the newly applied side revision");
    unsigned attempts = 0; const auto ready = untilReady(state,request,attempts);
    need(subject.geometryTelemetry().stagedUpdates == stagedAfterReject && subject.pendingStreamingJobCount() == 0,
        "the re-applied job reuses the already staged revision without restaging and is then consumed");
    state.control.renderer->seedWorldAssets({white()},{sharedMesh(2,true),next});
    const auto image = pairWith(state,ready,request);
    need(difference(latest.rgba,image.rgba,Region::Centre) >= 4 && difference(latest.rgba,image.rgba,Region::Left) == 0 &&
        difference(latest.rgba,image.rgba,Region::Right) == 0,"side revision 2 changes only draw C");
    latest = image;
    return "{\"name\":\"explicit_new_revision_pending_cancels_leases\",\"completed\":true,\"pairs\":1,\"pixel_pairs\":1024,\"explicit_pending\":true,"
        "\"cancelled_unsubmitted_leases\":1,\"pending_job_restored\":true,\"external_copy_retained\":true,\"no_restage_on_retry\":true,\"only_C_changed\":true,"
        "\"retry_attempts\":"+std::to_string(attempts)+"}";
}
std::string poseMaterialOnly(GeometryState& state,Image& latest)
{
    auto& subject = *state.actual.renderer;
    const auto copiesBefore = subject.geometryCacheTelemetry().copy.copySubmissions; const auto stagedBefore = subject.geometryTelemetry().stagedUpdates;
    Request request; request.shared = 2; request.side = 2;
    need(subject.enqueueRiggingPaletteUpdate(drawB,2,palette(true),NativeContinuousUpdatePriority::AvatarAndRigging,state.nextFrame),
        "enqueue draw-target palette for B despite its shared-buffer ID collision");
    const auto posed = attempt(state,state.actual,state.nextFrame++,request);
    Request expected = request; expected.poseB = true;
    const auto posedImage = pairWith(state,posed,expected);
    need(difference(latest.rgba,posedImage.rgba,Region::Right) >= 4 && difference(latest.rgba,posedImage.rgba,Region::Left) == 0 &&
        difference(latest.rgba,posedImage.rgba,Region::Centre) == 0,"palette update moves only draw B");
    NativeWaterOpticsContract water;
    need(subject.enqueueDynamicEnvironmentUpdate(drawC,2,water,{1,0,0,0},{0,1,0,0},{.9f,.9f,.2f,1},{0,0,0},
        NativeContinuousUpdatePriority::CriticalMainScene,state.nextFrame),"enqueue per-draw material update for C");
    const auto tinted = attempt(state,state.actual,state.nextFrame++,request);
    expected.tintC = true;
    const auto tintedImage = pairWith(state,tinted,expected);
    need(difference(posedImage.rgba,tintedImage.rgba,Region::Centre) >= 4 && difference(posedImage.rgba,tintedImage.rgba,Region::Left) == 0 &&
        difference(posedImage.rgba,tintedImage.rgba,Region::Right) == 0,"material update recolours only draw C");
    need(subject.geometryCacheTelemetry().copy.copySubmissions == copiesBefore && subject.geometryTelemetry().stagedUpdates == stagedBefore,
        "pose/material-only changes create no geometry copy");
    latest = tintedImage;
    return "{\"name\":\"pose_material_without_geometry_copy\",\"completed\":true,\"pairs\":2,\"pixel_pairs\":2048,\"palette_only_B\":true,"
        "\"material_only_C\":true,\"new_copy_submissions\":0,\"new_staged_updates\":0}";
}
std::string removalRetiresBinding(GeometryState& state,Image& latest)
{
    auto& subject = *state.actual.renderer;
    need(subject.enqueueStreamingBufferRemoval(sideBuffer,3,NativeContinuousUpdatePriority::CriticalMainScene,state.nextFrame),
        "enqueue removal of the side buffer at revision 3");
    need(!subject.enqueueStreamingBufferRemoval(sideBuffer,2,NativeContinuousUpdatePriority::CriticalMainScene,state.nextFrame),
        "a removal not newer than the live/pending revision is rejected");
    Request request; request.shared = 2; request.side = 2; request.includeC = false;
    const auto removed = attempt(state,state.actual,state.nextFrame++,request);
    need(removed.hr == S_OK && removed.check == NativeContinuousTickCheck::Ready && removed.receipt.scheduledStreamingJobs == 1 &&
        removed.receipt.scheduledUploadBytes == 0,"a frame without C commits the removal; no upload bytes are charged");
    state.control.renderer->seedWorldAssets({white()},{sharedMesh(2,true)});
    Request expected = request; expected.poseB = true;
    const auto image = pairWith(state,removed,expected,1);
    need(difference(latest.rgba,image.rgba,Region::Centre) >= 4 && difference(latest.rgba,image.rgba,Region::Left) == 0 &&
        difference(latest.rgba,image.rgba,Region::Right) == 0,"removal takes away only draw C");
    const auto cancelledBefore = subject.geometryTelemetry().leasesCancelled;
    Request stale = request; stale.includeC = true;
    const auto rejected = attempt(state,state.actual,state.nextFrame++,stale);
    need(rejected.hr == E_INVALIDARG && rejected.check == NativeContinuousTickCheck::IncompleteFrameRejected &&
        rejected.receipt.geometryCheck == NativeContinuousGeometryCheck::InvalidRequest && !state.actual.uncertain,
        "a draw of a removed buffer is rejected, never served from retiring cache versions");
    need(subject.geometryTelemetry().removedBindings == 1 && subject.publishedGeometryRevision(sideBuffer) == 0 &&
        subject.geometryTelemetry().leasesCancelled == cancelledBefore+1 && subject.heldGeometryLeaseCount() == 0,
        "the committed removal retired the binding at the next tick; the prepared shared lease was cancelled");
    ok(subject.pollCopyGeometryNonBlocking(),"poll-only observation after removal");
    const auto cache = subject.geometryCacheTelemetry();
    need(cache.entries == 1 && cache.retiringEntries == 0 && cache.copy.liveVersions == 1 && cache.copy.retiredVersions == 3,
        "the removed buffer's versions are released after their completed uses; only the shared revision remains");
    latest = image;
    return "{\"name\":\"removal_retires_binding\",\"completed\":true,\"pairs\":1,\"pixel_pairs\":1024,\"stale_removal_rejected\":true,"
        "\"removal_upload_bytes\":0,\"removed_draw_rejected\":true,\"removed_bindings\":1,\"live_versions_after\":1,\"only_C_removed\":true}";
}
std::string registryObjectLodAndPoseStreaming(GeometryState& state,Image& latest)
{
    auto& subject = *state.actual.renderer;
    auto& control = *state.control.renderer;
    NativeWorldObjectRegistry registry(16u,32u,2000u);
    const WorldObjectRegistryUuid objUuid{0x77,1,2,3,4,5,6,7,8,9,10,11,12,13,14,0x99};
    constexpr std::uintptr_t objCookie = 0x5500u;

    const auto lod0Contract = sideMesh(1,false);
    const auto lod1Contract = sideMesh(1,true);
    WorldGeometryPayloadObservation lod0Obs{};
    lod0Obs.key = {objUuid,0u,0u,false};
    lod0Obs.bufferLifetimeCookie = 0x7001u;
    lod0Obs.viewerMetadataCookie = 0xAAA1u;
    lod0Obs.vertices = lod0Contract.vertices;
    lod0Obs.indices = lod0Contract.indices;
    lod0Obs.firstIndex = 0u;
    lod0Obs.indexCount = 3u;

    WorldGeometryPayloadObservation lod1Obs = lod0Obs;
    lod1Obs.key.lod = 1u;
    lod1Obs.bufferLifetimeCookie = 0x7002u;
    lod1Obs.viewerMetadataCookie = 0xAAA2u;
    lod1Obs.vertices = lod1Contract.vertices;
    lod1Obs.indices = lod1Contract.indices;

    WorldDrawPoseAndStateObservation poseObs{};
    poseObs.modelMatrix = identity4();
    poseObs.modelMatrix[7] = .6f;
    poseObs.skinJoints = palette(false);
    poseObs.dynamicMaterial.enabled = true;
    poseObs.dynamicMaterial.baseColorFactor = {.1f,.8f,.2f,1.f};

    const auto makeDrawTemplate = []()
    {
        NativeSceneDrawCommand draw{};
        draw.material.materialId = 302;
        draw.material.revision = 1;
        draw.material.family = NativeMaterialFamily::SimpleOpaque;
        draw.material.rigged = true;
        draw.material.baseColorFactor = {.1f,.8f,.2f,1.f};
        auto& slot = draw.material.slots[0];
        slot.assetId = 100;
        slot.contentRevision = 1;
        slot.role = SkyTextureRole::Environment;
        slot.sampler.format = SkyTextureFormat::LinearRGBA8;
        slot.sampler.filter = SkyTextureFilter::Point;
        slot.sampler.wrapU = slot.sampler.wrapV = SkyTextureWrap::Clamp;
        slot.sampler.lastMip = 0;
        draw.shader.program = NativeShaderProgramKind::SimpleOpaque;
        draw.shader.skinned = true;
        draw.isAvatarBody = true;
        draw.renderState.cullMode = NativeCullMode::None;
        draw.renderState.blendMode = NativeBlendMode::Opaque;
        draw.renderState.depthEnable = draw.renderState.depthWrite = true;
        draw.renderState.depthFunc = NativeDepthFunc::LessEqual;
        return draw;
    };

    const auto buildReq = [&](World& world,WorldDrawResidencyPolicy policy,WorldResolvedDrawBinding* outRes = nullptr)
    {
        Request req{};
        req.shared = 2;
        req.poseB = true;
        req.includeC = true;
        NativeSceneDrawCommand cmd = makeDrawTemplate();
        need(world.renderer->bindRegisteredObjectDraw(registry,objUuid,objCookie,0u,policy,cmd,outRes),
            "bindRegisteredObjectDraw resolves registered object draw");
        req.customDrawC = std::move(cmd);
        return req;
    };

    // 1. Insert LOD0 and verify drawable rebuild invariance (zero upload on rebuild).
    const auto insLod0 = registry.upsertObjectLodDraw(objUuid,objCookie,0u,lod0Obs,poseObs);
    need(insLod0.status == WorldObjectRegistryStatus::Inserted && insLod0.geometryBufferUpdated,
        "registry inserts LOD0 and flags geometry buffer update");
    auto rebuiltLod0 = lod0Obs;
    rebuiltLod0.bufferLifetimeCookie = 0x7099u;
    const auto rebuilt = registry.upsertObjectLodDraw(objUuid,objCookie,0u,rebuiltLod0,poseObs);
    need(rebuilt.status == WorldObjectRegistryStatus::ObservedUnchanged && !rebuilt.geometryBufferUpdated &&
        registry.telemetry().drawableRebuildPreservedCount == 1,
        "drawable rebuild with identical vertex/index bytes preserves bufferId and contentRevision");

    need(subject.enqueueWorldObjectRegistryMutation(registry,insLod0),
        "enqueue LOD0 registry mutation into subject");
    need(control.enqueueWorldObjectRegistryMutation(registry,insLod0),
        "enqueue LOD0 registry mutation into control");

    unsigned attempts = 0;
    const auto lod0ControlReq = buildReq(state.control,WorldDrawResidencyPolicy::KeepPublishedUntilReady);
    const auto lod0Ready = untilReady(state,buildReq(state.actual,WorldDrawResidencyPolicy::KeepPublishedUntilReady),attempts);
    const auto lod0Image = pairWith(state,lod0Ready,lod0ControlReq);
    need(difference(latest.rgba,lod0Image.rgba,Region::Centre) >= 4 &&
        difference(latest.rgba,lod0Image.rgba,Region::Left) == 0 &&
        difference(latest.rgba,lod0Image.rgba,Region::Right) == 0,
        "registered LOD0 object appears in the centre ROI");

    // 2. Switch LOD0 -> LOD1: KeepPublishedUntilReady keeps rendering published LOD0 while
    // demanding and staging LOD1 on the COPY queue in the very same frame.
    const auto insLod1 = registry.upsertObjectLodDraw(objUuid,objCookie,0u,lod1Obs,poseObs);
    need(insLod1.status == WorldObjectRegistryStatus::ContentUpdated && insLod1.geometryBufferUpdated &&
        insLod1.bufferId != insLod0.bufferId && insLod1.activeLod == 1u,
        "LOD1 creates a distinct bufferId and switches activeLod to 1");
    need(subject.enqueueWorldObjectRegistryMutation(registry,insLod1),
        "enqueue LOD1 registry mutation into subject");
    const auto copiesBeforeLod1 = subject.geometryCacheTelemetry().copy.copySubmissions;

    WorldResolvedDrawBinding fallbackResolved{};
    const auto fallbackReq = buildReq(state.actual,WorldDrawResidencyPolicy::KeepPublishedUntilReady,&fallbackResolved);
    need(fallbackResolved.usingPublishedFallback && fallbackResolved.targetPendingPublication &&
        fallbackResolved.vertexBufferId == insLod0.bufferId && fallbackResolved.resolvedLod == 0u &&
        fallbackResolved.targetBufferId == insLod1.bufferId && fallbackResolved.targetLod == 1u,
        "while LOD1 is unpublished, KeepPublishedUntilReady resolves published LOD0 and demands LOD1 residency");

    const auto duringLod1 = attempt(state,state.actual,state.nextFrame++,fallbackReq);
    need(duringLod1.hr == S_OK && duringLod1.check == NativeContinuousTickCheck::Ready &&
        subject.publishedGeometryRevision(insLod1.bufferId) == 0 &&
        subject.geometryCacheTelemetry().copy.copySubmissions == copiesBeforeLod1+1,
        "fallback frame renders published LOD0 while admitting LOD1 onto the COPY queue");
    const auto duringLod1Image = pairWith(state,duringLod1,lod0ControlReq);
    need(duringLod1Image.rgba == lod0Image.rgba,"fallback frame during LOD1 upload matches LOD0 image");

    // 3. Observe LOD1 published on COPY queue, then render LOD1.
    pollUntil(state.actual,insLod1.bufferId,insLod1.contentRevision);
    need(control.enqueueWorldObjectRegistryMutation(registry,insLod1),
        "enqueue LOD1 registry mutation into control");
    WorldResolvedDrawBinding lod1Resolved{};
    const auto lod1Req = buildReq(state.actual,WorldDrawResidencyPolicy::KeepPublishedUntilReady,&lod1Resolved);
    need(!lod1Resolved.usingPublishedFallback && !lod1Resolved.targetPendingPublication &&
        lod1Resolved.vertexBufferId == insLod1.bufferId && lod1Resolved.resolvedLod == 1u,
        "once published, KeepPublishedUntilReady switches to LOD1");
    const auto afterLod1 = attempt(state,state.actual,state.nextFrame++,lod1Req);
    const auto lod1Image = pairWith(state,afterLod1,buildReq(state.control,WorldDrawResidencyPolicy::KeepPublishedUntilReady));
    need(difference(lod0Image.rgba,lod1Image.rgba,Region::Centre) >= 4 &&
        difference(lod0Image.rgba,lod1Image.rgba,Region::Left) == 0 &&
        difference(lod0Image.rgba,lod1Image.rgba,Region::Right) == 0,
        "published LOD1 changes only the centre object ROI");

    // 4. Switch back LOD1 -> cached LOD0 + dynamic material tint with ZERO new geometry COPY.
    const auto backLod0 = registry.selectObjectDrawCachedLod(objUuid,objCookie,0u,0u);
    need(backLod0.status == WorldObjectRegistryStatus::LodSwitched && !backLod0.geometryBufferUpdated &&
        registry.telemetry().cachedLodSwitchReuses == 1u,
        "switching back to cached LOD0 reuses resident geometry without upload");
    poseObs.dynamicMaterial.baseColorFactor = {.9f,.9f,.2f,1.f};
    const auto matUpd = registry.updateObjectDrawPoseAndState(objUuid,objCookie,0u,poseObs);
    need(matUpd.status == WorldObjectRegistryStatus::PoseOrMaterialUpdated && !matUpd.geometryBufferUpdated &&
        matUpd.dynamicMaterialUpdated,
        "material update on cached LOD0 preserves geometry revision");
    need(subject.enqueueWorldObjectRegistryMutation(registry,matUpd) &&
        control.enqueueWorldObjectRegistryMutation(registry,matUpd),
        "enqueue material-only registry mutation");
    const auto copiesBeforeCached = subject.geometryCacheTelemetry().copy.copySubmissions;
    const auto stagedBeforeCached = subject.geometryTelemetry().stagedUpdates;
    const auto cachedTick = attempt(state,state.actual,state.nextFrame++,buildReq(state.actual,WorldDrawResidencyPolicy::KeepPublishedUntilReady));
    const auto cachedImage = pairWith(state,cachedTick,buildReq(state.control,WorldDrawResidencyPolicy::KeepPublishedUntilReady));
    need(subject.geometryCacheTelemetry().copy.copySubmissions == copiesBeforeCached &&
        subject.geometryTelemetry().stagedUpdates == stagedBeforeCached &&
        difference(lod1Image.rgba,cachedImage.rgba,Region::Centre) >= 4,
        "cached LOD0 switch-back + material tint renders immediately with zero geometry staging or COPY");

    // 5. Erase object and verify both LOD0 and LOD1 bindings are retired from the world and cache.
    const auto erased = registry.eraseObject(objUuid,objCookie);
    need(erased.status == WorldObjectRegistryStatus::Erased && erased.retiredBuffers.size() == 2u,
        "erasing object retires both LOD0 and LOD1 buffers");
    need(subject.enqueueWorldObjectRegistryMutation(registry,erased) &&
        control.enqueueWorldObjectRegistryMutation(registry,erased),
        "enqueue object buffer removals into subject and control");
    Request noObjReq{};
    noObjReq.shared = 2;
    noObjReq.poseB = true;
    noObjReq.includeC = false;
    const auto afterErase = attempt(state,state.actual,state.nextFrame++,noObjReq);
    need(afterErase.hr == S_OK && afterErase.receipt.scheduledStreamingJobs == 2 &&
        afterErase.receipt.scheduledUploadBytes == 0,
        "both LOD buffer removals commit with zero upload bytes");
    const auto erasedImage = pairWith(state,afterErase,noObjReq,1);
    need(difference(cachedImage.rgba,erasedImage.rgba,Region::Centre) >= 4,
        "erasing the registered object clears the centre ROI");

    // Next tick attempt drawing removed LOD0 buffer triggers retireRemovedCopyGeometry and rejects.
    Request staleLod0 = noObjReq;
    staleLod0.includeC = true;
    staleLod0.sideId = insLod0.bufferId;
    staleLod0.side = insLod0.contentRevision;
    const auto staleReject = attempt(state,state.actual,state.nextFrame++,staleLod0);
    need(staleReject.hr == E_INVALIDARG && staleReject.check == NativeContinuousTickCheck::IncompleteFrameRejected &&
        staleReject.receipt.geometryCheck == NativeContinuousGeometryCheck::InvalidRequest,
        "draw of erased object's LOD0 buffer is rejected");
    ok(subject.pollCopyGeometryNonBlocking(),"poll-only observation after object erase");
    const auto cacheAfter = subject.geometryCacheTelemetry();
    need(subject.geometryTelemetry().removedBindings == 3 &&
        subject.publishedGeometryRevision(insLod0.bufferId) == 0 &&
        subject.publishedGeometryRevision(insLod1.bufferId) == 0 &&
        cacheAfter.entries == 1 && cacheAfter.retiringEntries == 0 && cacheAfter.copy.liveVersions == 1,
        "both LOD bindings are retired and reclaimed; only the shared buffer remains");
    latest = erasedImage;
    return "{\"name\":\"registry_object_lod_pose_and_retirement\",\"completed\":true,\"pairs\":5,\"pixel_pairs\":5120,"
        "\"drawable_rebuild_zero_upload\":true,\"fallback_lod0_during_lod1_upload\":true,\"cached_lod0_reuse_zero_copy\":true,"
        "\"removed_lod_bindings\":2}";
}
std::string idleEvictionUnderCapacity(GeometryState& state)
{
    auto& world = state.capacity; auto& subject = *world.renderer;
    constexpr Id thirdBuffer = 960;
    subject.seedWorldAssets({white()},{sharedMesh(1,false),sideMesh(1,false),sideMesh(1,true,thirdBuffer)});
    Id frame = 1;
    const auto readyFor = [&](const Request& request,bool& sawCapacity,unsigned& attempts)
    {
        const auto start = GetTickCount64(); attempts = 0;
        for (;;)
        {
            auto tick = attempt(state,world,frame++,request); ++attempts;
            if (tick.hr == S_OK && tick.check == NativeContinuousTickCheck::Ready) return tick;
            const bool capacity = tick.hr == DXGI_ERROR_WAS_STILL_DRAWING && tick.check == NativeContinuousTickCheck::BackpressureResourceBusy &&
                tick.receipt.geometryCheck == NativeContinuousGeometryCheck::IdentityCapacity;
            need((pendingCopy(tick) || capacity) && !world.uncertain && subject.heldGeometryLeaseCount() == 0,
                "only bounded COPY/identity backpressure while the capacity-two cache converges");
            sawCapacity = sawCapacity || capacity;
            need(GetTickCount64()-start < pendingTimeoutMs,"capacity cache converges within the bounded test window"); Sleep(1);
        }
    };
    const Request first{}; bool firstCapacity = false; unsigned firstAttempts = 0;
    const auto p1 = readyFor(first,firstCapacity,firstAttempts);
    need(!firstCapacity && p1.receipt.geometryLeases == 2 && subject.publishedGeometryRevision(sideBuffer) == 1 &&
        subject.publishedGeometryRevision(thirdBuffer) == 0 && subject.geometryCacheTelemetry().entries == 2,
        "demand-driven residency registers only the two referenced buffers, not the idle third world buffer");
    const auto& firstImage = p1.receipt.mainSceneReceipt.frameReceipt.rgba8Readback; visible(firstImage);
    Request second{}; second.sideId = thirdBuffer;
    bool sawCapacity = false; unsigned attempts = 0;
    const auto p2 = readyFor(second,sawCapacity,attempts);
    const auto geometry = subject.geometryTelemetry();
    need(sawCapacity && attempts >= 2 && geometry.evictedBindings == 1 && geometry.removedBindings == 0 &&
        subject.publishedGeometryRevision(sideBuffer) == 0 && subject.publishedGeometryRevision(thirdBuffer) == 1 &&
        p2.receipt.geometryLeases == 2 && subject.geometryCacheTelemetry().entries == 2,
        "the idle unreferenced binding is evicted only after its grace frames; the new buffer then becomes resident");
    const auto& secondImage = p2.receipt.mainSceneReceipt.frameReceipt.rgba8Readback; visible(secondImage);
    need(difference(firstImage,secondImage,Region::Centre) >= 4 && difference(firstImage,secondImage,Region::Left) == 0 &&
        difference(firstImage,secondImage,Region::Right) == 0 && subject.assetCache().queryResidency().liveBufferEntries == 0,
        "only draw C changes to the newly resident buffer; no UPLOAD geometry is used");
    return "{\"name\":\"idle_eviction_under_identity_capacity\",\"completed\":true,\"max_entries\":2,\"idle_frames\":2,\"identity_capacity_seen\":true,"
        "\"evicted_bindings\":1,\"third_buffer_idle_not_resident\":true,\"capacity_recordings\":2,\"retry_attempts\":"+std::to_string(attempts)+"}";
}
std::string uncertainSubmissionRetention(GeometryState& state)
{
    auto& world = state.probe; auto& probe = *world.renderer;
    probe.seedWorldAssets({white()},{sharedMesh(1,false),sideMesh(1,false)});
    const Request request{}; Id frame = 1;
    need(pendingCopy(attempt(state,world,frame++,request)),"probe first frame admits one COPY and is pending");
    const auto start = GetTickCount64();
    while (!probe.publishedGeometryRevision(sharedBuffer) && !probe.publishedGeometryRevision(sideBuffer))
    {
        ok(probe.pollCopyGeometryNonBlocking(),"probe poll-only observation succeeds");
        need(GetTickCount64()-start < pendingTimeoutMs,"probe first COPY observed in bounded time"); Sleep(1);
    }
    need(pendingCopy(attempt(state,world,frame++,request)),"probe second frame admits the remaining COPY and is pending");
    const Id remaining = probe.publishedGeometryRevision(sharedBuffer) ? sideBuffer : sharedBuffer;
    pollUntil(world,remaining,1);
    need(probe.heldGeometryLeaseCount() == 0,"no probe lease is held before the uncertain frame");
    probe.simulateUncertainSubmitForTesting();
    const auto uncertain = attempt(state,world,frame++,request);
    need(uncertain.hr == E_FAIL && uncertain.check == NativeContinuousTickCheck::PoisonedUncertainSubmission && probe.poisoned(),
        "uncertain submission outcome poisons the renderer");
    const auto cache = probe.geometryCacheTelemetry(); const auto geometry = probe.geometryTelemetry();
    need(probe.heldGeometryLeaseCount() == 2 && cache.poisoned && cache.active && cache.copy.consumerHolds == 2 && geometry.leasesSealed == 0,
        "every acquired lease is retained: neither cancelled nor sealed after an uncertain Execute");
    need(probe.closeCopyGeometryNonBlocking() == DXGI_ERROR_DEVICE_REMOVED && probe.geometryCacheTelemetry().active,
        "the poisoned geometry owner refuses close and stays retained in full");
    const auto later = attempt(state,world,frame++,request);
    need(later.check == NativeContinuousTickCheck::PoisonedUncertainSubmission && later.hr == DXGI_ERROR_DEVICE_REMOVED,"later probe ticks are rejected as poisoned");
    state.probeTerminal = true;
    return "{\"name\":\"uncertain_submission_retains_owner_chain\",\"completed\":true,\"simulated_without_execute\":true,\"retained_leases\":2,"
        "\"sealed\":0,\"cache_poisoned\":true,\"close_refused\":true,\"probe_quarantined\":true}";
}
std::string closeAfterRetirement(GeometryState& state)
{
    auto& subject = *state.actual.renderer;
    need(state.drain(state.actual) && state.drain(state.control),"actual slot fences and owned queue tails drain before close");
    need(subject.closeCopyGeometryNonBlocking() == S_OK && !subject.geometryCacheTelemetry().active &&
        subject.geometrySource() == NativeContinuousGeometrySource::CopyQueueGeometryCache,
        "after real slot and consumer retirement the geometry cache closes non-blockingly");
    Request request; request.shared = 2; request.side = 2;
    const auto closed = attempt(state,state.actual,state.nextFrame++,request);
    need(closed.hr == E_ABORT && closed.check == NativeContinuousTickCheck::IncompleteFrameRejected &&
        closed.receipt.geometryCheck == NativeContinuousGeometryCheck::Closing && !state.actual.uncertain &&
        subject.assetCache().queryResidency().liveBufferEntries == 0,
        "a closed DEFAULT/COPY profile rejects frames instead of falling back to UPLOAD geometry");
    return "{\"name\":\"close_after_actual_retirement\",\"completed\":true,\"close_hresult_i32\":0,\"post_close_rejected\":true,\"upload_fallback\":false}";
}
std::string bridgeContinuousWorldCoordinator(GeometryState& state)
{
    NativeWorldObjectRegistry registry{64u,128u,7000u};
    NativeContinuousWorldBridgeCoordinator coordinator{};
    NativeGlAuditTracker bridgeAudit{};

    const auto meshLod0 = sideMesh(1,false);
    const auto meshLod1 = sideMesh(1,true);
    auto modelC = identity4(); modelC[7] = .6f;
    const auto visibleCentreOnly = [](const std::vector<std::uint8_t>& image)
    {
        need(image.size() == imageWidth*imageHeight*4,"bridge coordinator readback image has exact dimensions");
        unsigned left = 0,centre = 0,right = 0,clear = 0;
        for (unsigned y = 0; y < imageHeight; ++y) for (unsigned x = 0; x < imageWidth; ++x)
        {
            const auto at = (y*imageWidth+x)*4; const bool ink = image[at] || image[at+1] || image[at+2];
            if (!ink) ++clear; else if (inRegion(x,Region::Left)) ++left; else if (inRegion(x,Region::Centre)) ++centre; else ++right;
        }
        need(left == 0 && right == 0 && centre >= 4 && clear >= 256,
            "bridge coordinator renders the single registered object in the centre ROI with clear background");
    };

    ViewerWorldDrawIdentityDescriptor desc1{};
    desc1.domain = ViewerWorldDrawDomain::SimpleOpaque;
    desc1.frame = 10u;
    desc1.backendEpoch = testEpoch;
    desc1.ownerUuid = {
        0x51,0x52,0x53,0x54,0x55,0x56,0x57,0x58,
        0x59,0x5a,0x5b,0x5c,0x5d,0x5e,0x5f,0x60};
    desc1.ownerLifetimeCookie = 0x77001100u;
    desc1.exclusiveOwnerCookie = true;
    desc1.lod = 0u;
    desc1.groupOrdinal = 0u;
    desc1.bucketDrawOrdinal = 0u;
    desc1.textureResourceId = 100u;
    desc1.bufferLifetimeCookie = 0xAA001100u;
    desc1.viewerMetadataCookie = 0x11112222u;

    Id bufLod0 = 0; std::uint64_t revLod0 = 0;
    WorldObjectRegistryMutationReceipt preInitReceipt{};
    need(registry.observeViewerPoolDraw(
            desc1,meshLod0.vertices,meshLod0.indices,modelC,identity4(),nullptr,1.f,false,
            bufLod0,revLod0,&preInitReceipt) &&
        preInitReceipt.accepted() && bufLod0 >= 7000u,
        "pre-init viewer pool draw observation registers LOD0 in NativeWorldObjectRegistry");

    NativeContinuousWorldBridgeConfig cfg{};
    cfg.updateBudget.allowBoundedOldestSlotWait = false;
    cfg.updateBudget.maxAuxiliaryPassesPerTick = 0u;
    cfg.enableCopyQueueGeometry = true;
    cfg.copyGeometry = geometryConfig();
    ok(coordinator.initialize(state.device.Get(),testEpoch,cfg),
        "bridge coordinator initializes persistent 3-slot renderer and CopyQueueGeometryCache");
    coordinator.renderer().setPacingMode(NativeContinuousPacingMode::DiagnosticValidationReadback);
    coordinator.renderer().seedWorldAssets({white()},{});

    const auto templatePkt = packet(1,0,Request{});
    NativeSceneDrawCommand protoDraw = templatePkt.basePacket.sceneDraws.back();
    protoDraw.skinJoints.clear();
    protoDraw.material.rigged = false;
    protoDraw.shader.skinned = false;
    protoDraw.isAvatarBody = false;

    const auto makeEmptyPass = [&](Id frame,Id prev)
    {
        auto p = packet(frame,prev,Request{});
        p.basePacket.sceneDraws.clear();
        return p;
    };

    NativeContinuousTickReceipt r1{}; HRESULT hr1 = S_OK;
    const auto c1 = coordinator.submitRegisteredWorldTick(
        registry,makeEmptyPass(1,0),protoDraw,{},bridgeAudit,r1,&hr1);
    need(c1 == NativeContinuousWorldBridgeCheck::PendingCopy &&
        hr1 == DXGI_ERROR_WAS_STILL_DRAWING &&
        coordinator.telemetry().syncPassesExecuted == 1 &&
        coordinator.telemetry().geometryUpdatesEnqueued == 1 &&
        coordinator.telemetry().registeredDrawsBound == 1,
        "first bridge tick catches up pre-existing registry state and returns PendingCopy while COPY uploads");

    std::uint64_t pumpFrame = 100u;
    const auto pumpUntilPublished = [&](Id bufferId,std::uint64_t rev)
    {
        const auto start = GetTickCount64();
        while (coordinator.renderer().publishedGeometryRevision(bufferId) < rev)
        {
            ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"bridge non-blocking frame pump succeeds");
            need(GetTickCount64()-start < pendingTimeoutMs,"bridge COPY upload publishes within bounded timeout");
            Sleep(1);
        }
    };
    pumpUntilPublished(bufLod0,revLod0);
    need(coordinator.telemetry().nonBlockingFramePumps >= 1 &&
        coordinator.renderer().geometryTelemetry().admissionFrames == 1,
        "bridge non-blocking frame pump publishes DEFAULT buffer without charging extra frame quota");

    NativeContinuousTickReceipt r2{}; HRESULT hr2 = E_FAIL;
    const auto c2 = coordinator.submitRegisteredWorldTick(
        registry,makeEmptyPass(2,0),protoDraw,{},bridgeAudit,r2,&hr2);
    need(c2 == NativeContinuousWorldBridgeCheck::Ready && hr2 == S_OK &&
        r2.geometryLeases == 1 && r2.geometrySealedConsumerValue > 0,
        "second bridge tick acquires lease, renders published LOD0, and seals consumer timeline");
    const auto imgLod0 = r2.mainSceneReceipt.frameReceipt.rgba8Readback;
    visibleCentreOnly(imgLod0);

    // VBO pointer & metadata rebuild with identical geometry: zero new geometry upload
    desc1.frame = 11u;
    desc1.bufferLifetimeCookie = 0xBB002200u;
    desc1.viewerMetadataCookie = 0x33334444u;
    Id bufRebuild = 0; std::uint64_t revRebuild = 0;
    WorldObjectRegistryMutationReceipt rebuildReceipt{};
    need(registry.observeViewerPoolDraw(
            desc1,meshLod0.vertices,meshLod0.indices,modelC,identity4(),nullptr,1.f,false,
            bufRebuild,revRebuild,&rebuildReceipt) &&
        coordinator.observeRegistryMutation(registry,rebuildReceipt,3u) &&
        bufRebuild == bufLod0 && revRebuild == revLod0 &&
        coordinator.telemetry().geometryUpdatesEnqueued == 1,
        "VBO pointer/metadata rebuild with identical geometry enqueues zero new geometry uploads");

    NativeContinuousTickReceipt r3{}; HRESULT hr3 = E_FAIL;
    const auto c3 = coordinator.submitRegisteredWorldTick(
        registry,makeEmptyPass(3,2),protoDraw,{},bridgeAudit,r3,&hr3);
    need(c3 == NativeContinuousWorldBridgeCheck::Ready && hr3 == S_OK &&
        imgLod0 == r3.mainSceneReceipt.frameReceipt.rgba8Readback,
        "bridge tick after VBO rebuild renders immediately with zero PendingCopy stall");

    // LOD switch to LOD1 (taller triangle): KeepPublishedUntilReady draws LOD0 while LOD1 uploads
    desc1.frame = 12u;
    desc1.lod = 1u;
    desc1.bufferLifetimeCookie = 0xCC003300u;
    Id bufLod1 = 0; std::uint64_t revLod1 = 0;
    WorldObjectRegistryMutationReceipt lod1Receipt{};
    need(registry.observeViewerPoolDraw(
            desc1,meshLod1.vertices,meshLod1.indices,modelC,identity4(),nullptr,1.f,false,
            bufLod1,revLod1,&lod1Receipt) &&
        coordinator.observeRegistryMutation(registry,lod1Receipt,4u) &&
        bufLod1 != bufLod0 && coordinator.telemetry().geometryUpdatesEnqueued == 2,
        "LOD switch to LOD1 enqueues new LOD1 geometry upload through bridge coordinator");

    NativeContinuousTickReceipt r4{}; HRESULT hr4 = E_FAIL;
    const auto c4 = coordinator.submitRegisteredWorldTick(
        registry,makeEmptyPass(4,3),protoDraw,{},bridgeAudit,r4,&hr4);
    need(c4 == NativeContinuousWorldBridgeCheck::Ready && hr4 == S_OK &&
        coordinator.telemetry().fallbackDrawsBound == 1 &&
        imgLod0 == r4.mainSceneReceipt.frameReceipt.rgba8Readback,
        "bridge tick during LOD1 upload draws published LOD0 fallback with zero PendingCopy stall");

    pumpUntilPublished(bufLod1,revLod1);

    NativeContinuousTickReceipt r5{}; HRESULT hr5 = E_FAIL;
    const auto c5 = coordinator.submitRegisteredWorldTick(
        registry,makeEmptyPass(5,4),protoDraw,{},bridgeAudit,r5,&hr5);
    const auto imgLod1 = r5.mainSceneReceipt.frameReceipt.rgba8Readback;
    visibleCentreOnly(imgLod1);
    need(c5 == NativeContinuousWorldBridgeCheck::Ready && hr5 == S_OK &&
        coordinator.telemetry().fallbackDrawsBound == 1 &&
        difference(imgLod0,imgLod1,Region::Centre) >= 4,
        "once LOD1 finishes COPY publication, bridge tick switches seamlessly to LOD1");

    // Observe a second temporary object at frame 40, then evict it as stale at frame 45
    ViewerWorldDrawIdentityDescriptor desc2 = desc1;
    desc2.frame = 40u;
    desc2.ownerUuid[0] = 0x99;
    desc2.ownerLifetimeCookie = 0x88002200u;
    desc2.lod = 0u;
    Id bufObj2 = 0; std::uint64_t revObj2 = 0;
    WorldObjectRegistryMutationReceipt obj2Receipt{};
    need(registry.observeViewerPoolDraw(
            desc2,meshLod0.vertices,meshLod0.indices,modelC,identity4(),nullptr,1.f,false,
            bufObj2,revObj2,&obj2Receipt) &&
        coordinator.observeRegistryMutation(registry,obj2Receipt,5u),
        "second temporary object observed and enqueued");

    desc1.frame = 45u;
    need(registry.observeViewerPoolDraw(
            desc1,meshLod1.vertices,meshLod1.indices,modelC,identity4(),nullptr,1.f,false,
            bufLod1,revLod1,nullptr),
        "object 1 re-observed in frame 45");
    need(coordinator.evictStaleObjectsAndRetireBuffers(registry,45u,8u) == 1u &&
        coordinator.telemetry().staleObjectsEvicted == 1 &&
        coordinator.telemetry().bufferRemovalsEnqueued == 1,
        "stale object 2 evicted at frame 45 and its buffer removal enqueued");

    NativeContinuousTickReceipt r6{}; HRESULT hr6 = E_FAIL;
    const auto c6 = coordinator.submitRegisteredWorldTick(
        registry,makeEmptyPass(6,5),protoDraw,{},bridgeAudit,r6,&hr6);
    need(c6 == NativeContinuousWorldBridgeCheck::Ready && hr6 == S_OK &&
        coordinator.telemetry().ticksAccepted == 5,
        "sixth bridge tick applies buffer removal and renders active object 1");

    // Drain coordinator slots and queue before non-blocking close
    for (unsigned n = 0; n < NativeContinuousWorldRenderer::kMaxInFlightFrames; ++n)
        ok(coordinator.renderer().waitForSlotRetiredBounded(n,5000),"drain bridge coordinator slot");
    Com<ID3D12Fence> bridgeFence;
    ok(state.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&bridgeFence)),"create bridge drain fence");
    ok(coordinator.renderer().commandQueue()->Signal(bridgeFence.Get(),1u),"signal bridge drain fence");
    const auto drainStart = GetTickCount64();
    while (bridgeFence->GetCompletedValue() < 1u)
    {
        need(GetTickCount64()-drainStart < pendingTimeoutMs,"bridge queue drains in bounded time");
        Sleep(1);
    }
    ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"final non-blocking pump before close");
    need(coordinator.closeNonBlocking() == S_OK &&
        coordinator.telemetry().closeCompletedCount == 1 &&
        !coordinator.valid(),
        "bridge coordinator closes non-blockingly after slot and COPY retirement");

    NativeContinuousTickReceipt rClosed{}; HRESULT hrClosed = S_OK;
    need(coordinator.submitRegisteredWorldTick(
            registry,makeEmptyPass(7,6),protoDraw,{},bridgeAudit,rClosed,&hrClosed) ==
        NativeContinuousWorldBridgeCheck::Inactive,
        "closed bridge coordinator rejects subsequent ticks as Inactive");

    return "{\"name\":\"bridge_continuous_world_coordinator\",\"completed\":true,\"accepted_ticks\":5,"
        "\"vbo_rebuild_zero_upload\":true,\"lod_fallback_bound\":1,\"stale_objects_evicted\":1,\"close_completed\":true}";
}
std::string f4aBoundedWorldProfileAndDlssTemporalContract(GeometryState& state)
{
    NativeWorldObjectRegistry registry{64u,128u,8000u};
    NativeContinuousWorldBridgeCoordinator coordinator{};
    NativeGlAuditTracker bridgeAudit{};

    NativeContinuousWorldBridgeConfig cfg{};
    cfg.updateBudget.allowBoundedOldestSlotWait = true;
    cfg.updateBudget.maxAuxiliaryPassesPerTick = 2u;
    cfg.enableCopyQueueGeometry = true;
    cfg.copyGeometry = geometryConfig();
    cfg.copyGeometry.cache.copy.slotCount = 4;
    cfg.copyGeometry.maxJobsPerFrame = 4u;
    ok(coordinator.initialize(state.device.Get(),testEpoch,cfg),
        "F4a bridge coordinator initializes persistent 3-slot renderer and CopyQueueGeometryCache");
    coordinator.renderer().setPacingMode(NativeContinuousPacingMode::DiagnosticValidationReadback);
    coordinator.renderer().seedWorldAssets({white()},{});
    coordinator.setF4aWorldProfileEnabled(true);
    need(coordinator.isF4aWorldProfileEnabled(),"F4a bounded world profile is enabled on coordinator");

    // Register 3 distinct objects in NativeWorldObjectRegistry:
    // 1. Opaque simple mesh (left)
    // 2. Alpha-mask vegetation mesh (centre)
    // 3. Skinned/rigged avatar mesh (right)
    const auto meshLeft = sideMesh(1u,false);
    const auto meshCentre = sideMesh(2u,false);
    const auto meshRight = sideMesh(3u,false);
    auto modelLeft = identity4(); modelLeft[3] = -.55f; modelLeft[7] = .6f;
    auto modelCentre = identity4(); modelCentre[7] = .6f;
    auto modelRight = identity4(); modelRight[3] = .55f; modelRight[7] = .6f;

    ViewerWorldDrawIdentityDescriptor desc1{};
    desc1.domain = ViewerWorldDrawDomain::SimpleOpaque;
    desc1.frame = 1u;
    desc1.backendEpoch = testEpoch;
    desc1.ownerUuid = {0x61,0x62,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x6b,0x6c,0x6d,0x6e,0x6f,0x70};
    desc1.ownerLifetimeCookie = 0x91001100u;
    desc1.exclusiveOwnerCookie = true;
    desc1.lod = 0u;
    desc1.textureResourceId = 100u;
    desc1.bufferLifetimeCookie = 0xA1001100u;

    ViewerWorldDrawIdentityDescriptor desc2 = desc1;
    desc2.domain = ViewerWorldDrawDomain::SimpleAlphaMask;
    desc2.ownerUuid[0] = 0x62;
    desc2.ownerLifetimeCookie = 0x92002200u;
    desc2.bufferLifetimeCookie = 0xA2002200u;

    ViewerWorldDrawIdentityDescriptor desc3 = desc1;
    desc3.domain = ViewerWorldDrawDomain::SimpleOpaque;
    desc3.ownerUuid[0] = 0x63;
    desc3.ownerLifetimeCookie = 0x93003300u;
    desc3.bufferLifetimeCookie = 0xA3003300u;

    std::vector<NativeSkinJointMatrix> jointsA(2,NativeSkinJointMatrix{
        1.f,0.f,0.f,0.f,
        0.f,1.f,0.f,0.f,
        0.f,0.f,1.f,0.f});

    Id buf1 = 0,buf2 = 0,buf3 = 0;
    std::uint64_t rev1 = 0,rev2 = 0,rev3 = 0;
    WorldObjectRegistryMutationReceipt rec1{},rec2{},rec3{};
    need(registry.observeViewerPoolDraw(desc1,meshLeft.vertices,meshLeft.indices,modelLeft,identity4(),nullptr,0.5f,false,buf1,rev1,&rec1) &&
         coordinator.observeRegistryMutation(registry,rec1,1u) &&
         registry.observeViewerPoolDraw(desc2,meshCentre.vertices,meshCentre.indices,modelCentre,identity4(),nullptr,0.5f,false,buf2,rev2,&rec2) &&
         coordinator.observeRegistryMutation(registry,rec2,1u) &&
         registry.observeViewerPoolDraw(desc3,meshRight.vertices,meshRight.indices,modelRight,identity4(),&jointsA,0.5f,true,buf3,rev3,&rec3) &&
         coordinator.observeRegistryMutation(registry,rec3,1u),
        "three bounded F4a world objects (opaque, alpha-mask, rigged) observed and enqueued");

    const auto templatePkt = packet(1,0,Request{});
    NativeSceneDrawCommand protoDraw = templatePkt.basePacket.sceneDraws.back();
    protoDraw.skinJoints.clear();
    protoDraw.material.rigged = false;
    protoDraw.shader.skinned = false;
    protoDraw.isAvatarBody = false;

    const auto makeF4aRequest = [&](Id frame,Id prev,Extent renderExt,Extent outputExt)
    {
        NativeF4aExecutionRequest req{};
        req.mainScenePass = packet(frame,prev,Request{});
        req.mainScenePass.basePacket.sceneDraws.clear();
        req.mainScenePass.basePacket.sceneTarget.extent = renderExt;
        req.mainScenePass.basePacket.uiTarget.extent = renderExt;
        req.mainScenePass.basePacket.camera.viewport = renderExt;
        req.prototypeMainDraw = protoDraw;

        req.dependencies.skyAmbientSource = NativeF4aDependencySource::NativeSelfContained;
        req.dependencies.reflectionProbeSource = NativeF4aDependencySource::NativeSelfContained;
        req.dependencies.irradianceProbeSource = NativeF4aDependencySource::NativeSelfContained;
        req.dependencies.directionalShadowSource = NativeF4aDependencySource::NativeSelfContained;
        req.dependencies.projectorShadowSource = NativeF4aDependencySource::NativeSelfContained;

        req.dependencies.outputContract.renderWidth = renderExt.width;
        req.dependencies.outputContract.renderHeight = renderExt.height;
        req.dependencies.outputContract.outputWidth = outputExt.width;
        req.dependencies.outputContract.outputHeight = outputExt.height;
        req.dependencies.outputContract.bytesPerPixel = 4u;

        req.dependencies.toolDepthContract.enabled = true;
        req.dependencies.toolDepthContract.deviceEpoch = testEpoch;
        req.dependencies.toolDepthContract.frameNumber = frame;
        req.dependencies.toolDepthContract.width = renderExt.width;
        req.dependencies.toolDepthContract.height = renderExt.height;
        req.dependencies.toolDepthContract.separateGlToolExceptionPass = true;
        req.dependencies.toolDepthContract.exceptionPassName = "SelectionOutlinePostDlss";
        req.dependencies.toolDepthContract.feedsWorldDlssInput = false;

        NativeF4aShadowPassRequest cascade{};
        cascade.profileKind = NativeCameraProfileKind::ShadowCascade;
        cascade.publishedAssetId = 9101u;
        cascade.shadowExtent = {32u,32u};
        cascade.lightCamera = req.mainScenePass.basePacket.camera;
        cascade.mandatoryEveryFrame = false;

        NativeF4aShadowPassRequest projector{};
        projector.profileKind = NativeCameraProfileKind::ProjectorShadow;
        projector.publishedAssetId = 9102u;
        projector.shadowExtent = {32u,32u};
        projector.lightCamera = req.mainScenePass.basePacket.camera;
        projector.mandatoryEveryFrame = false;

        req.shadowRequests = {cascade,projector};
        req.upscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
        req.dlssQuality = DlssQuality::Quality;
        req.executeGpuTemporalResolve = false;
        return req;
    };

    // 1. Verify hybrid fallback admission gate before any GPU state is touched
    {
        auto reqImportedProbe = makeF4aRequest(1,0,{imageWidth,imageHeight},{imageWidth,imageHeight});
        reqImportedProbe.dependencies.reflectionProbeSource = NativeF4aDependencySource::ImportedFromOpenGL;
        NativeF4aTickReceipt fb1{}; HRESULT hrFb1 = S_OK;
        const auto cFb1 = coordinator.executeF4aWorldProfileTick(registry,reqImportedProbe,bridgeAudit,fb1,&hrFb1);
        need(cFb1 == NativeF4aProfileCheck::HybridFallbackImportedGlDependency &&
             fb1.requiresFullHybridGlPath && hrFb1 == S_FALSE,
            "imported GL reflection probe triggers clean full-frame hybrid fallback before touching GPU");
        coordinator.recordHybridFallbackFrameHandoff(2u,1u);

        auto reqUnmigratedWater = makeF4aRequest(1,0,{imageWidth,imageHeight},{imageWidth,imageHeight});
        reqUnmigratedWater.dependencies.hasUnmigratedWaterOrTransparentPass = true;
        NativeF4aTickReceipt fb2{}; HRESULT hrFb2 = S_OK;
        const auto cFb2 = coordinator.executeF4aWorldProfileTick(registry,reqUnmigratedWater,bridgeAudit,fb2,&hrFb2);
        need(cFb2 == NativeF4aProfileCheck::HybridFallbackUnsupportedPassOrMaterial &&
             fb2.requiresFullHybridGlPath && hrFb2 == S_FALSE,
            "unmigrated F4b water/transparent pass triggers clean full-frame hybrid fallback");

        auto reqGlToolFeedsDlss = makeF4aRequest(1,0,{imageWidth,imageHeight},{imageWidth,imageHeight});
        reqGlToolFeedsDlss.dependencies.toolDepthContract.feedsWorldDlssInput = true;
        NativeF4aTickReceipt fb3{}; HRESULT hrFb3 = S_OK;
        const auto cFb3 = coordinator.executeF4aWorldProfileTick(registry,reqGlToolFeedsDlss,bridgeAudit,fb3,&hrFb3);
        need(cFb3 == NativeF4aProfileCheck::HybridFallbackSeparateGlToolFeedsDlss &&
             fb3.requiresFullHybridGlPath && hrFb3 == S_FALSE,
            "separate GL tool pass feeding world DLSS input is rejected to hybrid fallback");

        const auto& tel = coordinator.f4aTelemetry();
        need(tel.hybridFallbackFrames == 3 && tel.admittedNativeF4aFrames == 0 &&
             tel.glToD3d12InputCopiesOnAdmittedF4a == 0 && tel.glPreDlssSyncCountOnAdmittedF4a == 0 &&
             tel.hybridGlToD3d12InputCopies == 2 && tel.hybridGlPreDlssSyncCount == 1,
            "hybrid fallback handoffs are accounted separately from admitted F4a input/output handoffs");
    }

    // 2. Stage & publish the 3 registered geometry buffers on the COPY queue
    std::uint64_t pumpFrame = 200u;
    {
        auto reqStage = makeF4aRequest(1,0,{imageWidth,imageHeight},{imageWidth,imageHeight});
        NativeF4aTickReceipt pendingRec{}; HRESULT hrPending = S_OK;
        const auto cPending = coordinator.executeF4aWorldProfileTick(registry,reqStage,bridgeAudit,pendingRec,&hrPending);
        need(cPending == NativeF4aProfileCheck::PendingCopy && hrPending == DXGI_ERROR_WAS_STILL_DRAWING,
            "first F4a tick stages demand-driven COPY geometry for all 3 objects and returns PendingCopy");

        const auto start = GetTickCount64();
        while (coordinator.renderer().publishedGeometryRevision(buf1) < rev1 ||
               coordinator.renderer().publishedGeometryRevision(buf2) < rev2 ||
               coordinator.renderer().publishedGeometryRevision(buf3) < rev3)
        {
            ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"F4a non-blocking frame pump succeeds");
            need(GetTickCount64()-start < pendingTimeoutMs,"all 3 F4a buffers publish within bounded timeout");
            Sleep(1);
        }
    }

    NativeF4aTickReceipt tick1{};
    {
        auto req1 = makeF4aRequest(1,0,{imageWidth,imageHeight},{imageWidth,imageHeight});
        HRESULT hr1 = E_FAIL;
        const auto c1 = coordinator.executeF4aWorldProfileTick(registry,req1,bridgeAudit,tick1,&hr1);
        need(c1 == NativeF4aProfileCheck::AdmittedNativeF4a && hr1 == S_OK,
            "frame 1 admitted once all 3 buffers are published on COPY queue");
    }

    need(tick1.check == NativeF4aProfileCheck::AdmittedNativeF4a &&
         !tick1.requiresFullHybridGlPath &&
         tick1.coherentFrameCameraEpochVerified &&
         tick1.effectiveReset == Reset::FirstFrame &&
         tick1.cpuBreakdown.rebuiltShadowCasterPackets == 1 &&
         tick1.cpuBreakdown.reusedShadowCasterPackets == 0 &&
         tick1.cpuBreakdown.executedShadowPasses == 2 &&
         tick1.cpuBreakdown.skippedUnchangedShadowPasses == 0 &&
         tick1.cpuBreakdown.totalCpuPreparationMicroseconds() >= 4 &&
         tick1.temporalResolveReceipt.frameNumber == 1 &&
         tick1.temporalResolveReceipt.resetReason == Reset::FirstFrame &&
         tick1.outputHandoffBytesThisFrame == imageWidth*imageHeight*4u,
        "admitted F4a frame 1 verifies coherent epoch/extent, FirstFrame reset, 2 shadow passes, and CPU breakdown");

    // 3. Frame 2: pan main camera while keeping shadow light cameras and caster revisions unchanged
    {
        auto req2 = makeF4aRequest(2,1,{imageWidth,imageHeight},{imageWidth,imageHeight});
        req2.mainScenePass.basePacket.camera.origin[0] = 0.25f;
        req2.mainScenePass.basePacket.camera.view[3] = -0.25f;
        NativeF4aTickReceipt tick2{}; HRESULT hr2 = E_FAIL;
        const auto c2 = coordinator.executeF4aWorldProfileTick(registry,req2,bridgeAudit,tick2,&hr2);
        need(c2 == NativeF4aProfileCheck::AdmittedNativeF4a && hr2 == S_OK &&
             tick2.coherentFrameCameraEpochVerified &&
             tick2.effectiveReset == Reset::None &&
             tick2.cpuBreakdown.reusedShadowCasterPackets == 1 &&
             tick2.cpuBreakdown.rebuiltShadowCasterPackets == 0 &&
             tick2.cpuBreakdown.skippedUnchangedShadowPasses == 2 &&
             tick2.cpuBreakdown.executedShadowPasses == 0 &&
             tick2.temporalResolveReceipt.frameNumber == 2 &&
             tick2.temporalResolveReceipt.resetReason == Reset::None,
            "F4a frame 2 reuses cached shadow caster packet and skips both unchanged shadow passes");

        const auto& th2 = coordinator.renderer().temporalHistory();
        need(th2.hasMainCameraHistory() &&
             th2.prevUnjitteredViewProj() != th2.currUnjitteredViewProj() &&
             tick2.worldTickReceipt.mainSceneReceipt.frameReceipt.rgba8Readback !=
                 tick1.worldTickReceipt.mainSceneReceipt.frameReceipt.rgba8Readback,
            "F4a frame 2 records unjittered camera motion history and renders updated GPU pixels");
    }

    // 4. Frame 3: move directional shadow cascade light camera while keeping casters and projector shadow unchanged
    {
        auto req3 = makeF4aRequest(3,2,{imageWidth,imageHeight},{imageWidth,imageHeight});
        req3.mainScenePass.basePacket.camera.origin[0] = 0.25f;
        req3.mainScenePass.basePacket.camera.view[3] = -0.25f;
        req3.shadowRequests[0].lightCamera.view[3] = 0.15f;
        NativeF4aTickReceipt tick3{}; HRESULT hr3 = E_FAIL;
        const auto c3 = coordinator.executeF4aWorldProfileTick(registry,req3,bridgeAudit,tick3,&hr3);
        need(c3 == NativeF4aProfileCheck::AdmittedNativeF4a && hr3 == S_OK &&
             tick3.coherentFrameCameraEpochVerified &&
             tick3.effectiveReset == Reset::None &&
             tick3.cpuBreakdown.reusedShadowCasterPackets == 1 &&
             tick3.cpuBreakdown.rebuiltShadowCasterPackets == 0 &&
             tick3.cpuBreakdown.executedShadowPasses == 1 &&
             tick3.cpuBreakdown.skippedUnchangedShadowPasses == 1,
            "F4a frame 3 re-renders only the moved directional shadow cascade while reusing cached caster packet and skipping unchanged projector shadow");
    }

    // 5. Frame 4: update rigged avatar pose AND jump main camera beyond camera-cut threshold
    {
        auto jointsB = jointsA;
        jointsB[0][3] = 0.08f;
        desc3.frame = 4u;
        Id buf3Pose = 0; std::uint64_t rev3Pose = 0;
        WorldObjectRegistryMutationReceipt poseRec{};
        need(registry.observeViewerPoolDraw(desc3,meshRight.vertices,meshRight.indices,modelRight,identity4(),&jointsB,0.5f,true,buf3Pose,rev3Pose,&poseRec) &&
             !poseRec.geometryBufferUpdated && poseRec.riggingPaletteUpdated &&
             coordinator.observeRegistryMutation(registry,poseRec,4u),
            "rigged avatar pose update in frame 4 updates rigging palette with zero geometry upload");

        auto req4 = makeF4aRequest(4,3,{imageWidth,imageHeight},{imageWidth,imageHeight});
        req4.mainScenePass.basePacket.camera.origin[0] = 20.0f;
        req4.mainScenePass.basePacket.camera.view[3] = -20.0f;
        req4.shadowRequests[0].lightCamera.view[3] = 0.15f;
        NativeF4aTickReceipt tick4{}; HRESULT hr4 = E_FAIL;
        const auto c4 = coordinator.executeF4aWorldProfileTick(registry,req4,bridgeAudit,tick4,&hr4);
        need(c4 == NativeF4aProfileCheck::AdmittedNativeF4a && hr4 == S_OK &&
             tick4.coherentFrameCameraEpochVerified &&
             tick4.effectiveReset == Reset::CameraCut &&
             tick4.cpuBreakdown.rebuiltShadowCasterPackets == 1 &&
             tick4.cpuBreakdown.executedShadowPasses == 2 &&
             tick4.temporalResolveReceipt.resetReason == Reset::CameraCut,
            "F4a frame 4 detects CameraCut reset and rebuilds shadow caster packet after rigged avatar pose change");
    }

    // 6. Frame 5: live resolution resize (32x32 -> 48x48 render, 64x64 upscaled output)
    {
        auto req5 = makeF4aRequest(5,4,{48u,48u},{64u,64u});
        req5.mainScenePass.basePacket.camera.origin[0] = 20.0f;
        req5.mainScenePass.basePacket.camera.view[3] = -20.0f;
        req5.shadowRequests[0].lightCamera.view[3] = 0.15f;
        NativeF4aTickReceipt tick5{}; HRESULT hr5 = E_FAIL;
        const auto c5 = coordinator.executeF4aWorldProfileTick(registry,req5,bridgeAudit,tick5,&hr5);
        need(c5 == NativeF4aProfileCheck::AdmittedNativeF4a && hr5 == S_OK &&
             tick5.coherentFrameCameraEpochVerified &&
             tick5.effectiveReset == Reset::Resize &&
             tick5.cpuBreakdown.reusedShadowCasterPackets == 1 &&
             tick5.cpuBreakdown.skippedUnchangedShadowPasses == 2 &&
             tick5.outputHandoffBytesThisFrame == 64u*64u*4u &&
             tick5.temporalResolveReceipt.resetReason == Reset::Resize,
            "F4a frame 5 handles live render/output resize (48x48 -> 64x64) with automatic Resize reset and unchanged shadow skip");
    }

    const auto& finalTel = coordinator.f4aTelemetry();
    need(finalTel.admittedNativeF4aFrames == 5 &&
         finalTel.hybridFallbackFrames == 3 &&
         finalTel.rejectedInvalidFrames == 0 &&
         finalTel.glToD3d12InputCopiesOnAdmittedF4a == 0 &&
         finalTel.glToD3d12InputBytesOnAdmittedF4a == 0 &&
         finalTel.glPreDlssSyncCountOnAdmittedF4a == 0 &&
         finalTel.d3d12ToGlOutputHandoffs == 5 &&
         finalTel.outputHandoffBytes == (4u*imageWidth*imageHeight*4u + 64u*64u*4u) &&
         finalTel.hybridGlToD3d12InputCopies == 2 &&
         finalTel.hybridGlPreDlssSyncCount == 1 &&
         finalTel.temporalHistorySteps == 5 &&
         finalTel.temporalResetsOnFirstFrame == 1 &&
         finalTel.temporalResetsOnCameraCut == 1 &&
         finalTel.temporalResetsOnResize == 1 &&
         finalTel.liveResizesHandled == 1 &&
         finalTel.gpuTemporalResolvesExecuted == 5 &&
         finalTel.auxPassesIsolatedFromTemporalHistory == 5 &&
         finalTel.cumulativeRebuiltShadowCasterPackets == 2 &&
         finalTel.cumulativeReusedShadowCasterPackets == 3 &&
         finalTel.cumulativeSkippedUnchangedShadowPasses == 5,
        "F4a telemetry proves zero GL->D3D12 input copies on admitted frames, separated output handoffs, aux isolation, and shadow reuse");

    // Drain coordinator slots and queue before non-blocking close
    for (unsigned n = 0; n < NativeContinuousWorldRenderer::kMaxInFlightFrames; ++n)
        ok(coordinator.renderer().waitForSlotRetiredBounded(n,5000),"drain F4a coordinator slot");
    Com<ID3D12Fence> f4aFence;
    ok(state.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&f4aFence)),"create F4a drain fence");
    ok(coordinator.renderer().commandQueue()->Signal(f4aFence.Get(),1u),"signal F4a drain fence");
    const auto drainStart = GetTickCount64();
    while (f4aFence->GetCompletedValue() < 1u)
    {
        need(GetTickCount64()-drainStart < pendingTimeoutMs,"F4a queue drains in bounded time");
        Sleep(1);
    }
    ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"final F4a non-blocking pump before close");
    need(coordinator.closeNonBlocking() == S_OK &&
         !coordinator.valid() &&
         coordinator.f4aTemporalExecutor() == nullptr,
        "F4a bridge coordinator and GPU temporal executor close cleanly without leaks");

    return "{\"name\":\"f4a_bounded_world_profile_and_dlss_temporal_contract\",\"completed\":true,"
           "\"admitted_f4a_frames\":5,\"hybrid_fallback_frames\":3,"
           "\"gl_to_d3d12_input_copies_on_admitted_f4a\":0,\"d3d12_to_gl_output_handoffs\":5,"
           "\"skipped_unchanged_shadow_passes\":5,\"reused_shadow_caster_packets\":3,"
           "\"live_resizes_handled\":1,\"close_completed\":true}";
}

std::string f4bFullNativeWorldAndDlssInputPath(GeometryState& state)
{
    NativeWorldObjectRegistry registry{64u,128u,8000u};
    NativeContinuousWorldBridgeCoordinator coordinator{};
    NativeGlAuditTracker bridgeAudit{};

    NativeContinuousWorldBridgeConfig cfg{};
    cfg.assetBudget = {64ull * 1024ull * 1024ull, 32ull * 1024ull * 1024ull, 256u};
    cfg.arenaBudget = {16ull * 1024ull * 1024ull, 4ull * 1024ull * 1024ull, 2048u, 512u};
    cfg.updateBudget.allowBoundedOldestSlotWait = true;
    cfg.updateBudget.maxTextureUploadsPerTick = 8u;
    cfg.updateBudget.maxBufferUploadsPerTick = 16u;
    cfg.updateBudget.maxUploadBytesPerTick = 16ull * 1024ull * 1024ull;
    cfg.updateBudget.maxAuxiliaryPassesPerTick = 4u;
    cfg.updateBudget.maxPendingUpdateQueueDepth = 128u;
    cfg.enableCopyQueueGeometry = true;
    cfg.copyGeometry.maxJobsPerFrame = 16u;
    cfg.copyGeometry.maxPayloadBytesPerFrame = 32ull * 1024ull * 1024ull;
    cfg.copyGeometry.cache.maxEntries = 32;
    cfg.copyGeometry.cache.maxPendingJobs = 16;
    cfg.copyGeometry.cache.copy.slotCount = 16;
    cfg.copyGeometry.cache.copy.maxVersions = 64;
    ok(coordinator.initialize(state.device.Get(),testEpoch,cfg),
        "F4b bridge coordinator initializes persistent 3-slot renderer and CopyQueueGeometryCache");
    coordinator.renderer().setPacingMode(NativeContinuousPacingMode::DiagnosticValidationReadback);
    coordinator.renderer().seedWorldAssets({white()},{});
    coordinator.setF4bFullWorldProfileEnabled(true);
    need(coordinator.isF4bFullWorldProfileEnabled(),"F4b full world profile is enabled on coordinator");

    // 1. Verify native in-world media upload path & rejection of OpenGL-imported or non-monotonic media frames
    const Id mediaTexId = 8801u;
    {
        NativeF4bInWorldMediaFrame badGlMedia{};
        badGlMedia.mediaAssetId = mediaTexId;
        badGlMedia.contentRevision = 1u;
        badGlMedia.width = 4u;
        badGlMedia.height = 4u;
        badGlMedia.sourceRowPitchBytes = 16u;
        badGlMedia.sourceProvenance = NativeF4aDependencySource::ImportedFromOpenGL;
        badGlMedia.pixelBytes.assign(64u,200u);
        need(!coordinator.enqueueInWorldMediaSurfaceUpdate(badGlMedia,1u),
            "in-world media frame imported from OpenGL is rejected by F4b native media upload path");

        NativeF4bInWorldMediaFrame validCefMedia{};
        validCefMedia.mediaAssetId = mediaTexId;
        validCefMedia.contentRevision = 1u;
        validCefMedia.width = 4u;
        validCefMedia.height = 4u;
        validCefMedia.sourceRowPitchBytes = 24u; // pitch-padded row stride
        validCefMedia.format = NativeF4bInWorldMediaFormat::BGRA8_UNORM;
        validCefMedia.flipVertical = true;
        validCefMedia.sourceProvenance = NativeF4aDependencySource::NativeSelfContained;
        validCefMedia.pixelBytes.assign(24u*4u,0u);
        for (std::uint32_t y = 0; y < 4u; ++y)
        {
            for (std::uint32_t x = 0; x < 4u; ++x)
            {
                const std::size_t off = static_cast<std::size_t>(y)*24u + x*4u;
                validCefMedia.pixelBytes[off + 0] = 40u;  // B
                validCefMedia.pixelBytes[off + 1] = 180u; // G
                validCefMedia.pixelBytes[off + 2] = 240u; // R
                validCefMedia.pixelBytes[off + 3] = 255u; // A
            }
        }
        need(coordinator.enqueueInWorldMediaSurfaceUpdate(validCefMedia,1u),
            "pitch-padded BGRA8 CEF in-world media frame is converted and enqueued natively");
        need(!coordinator.enqueueInWorldMediaSurfaceUpdate(validCefMedia,1u),
            "duplicate/non-monotonic in-world media revision is rejected");
        need(coordinator.f4bTelemetry().inWorldMediaUploadsCount == 1 &&
             coordinator.f4bTelemetry().inWorldMediaUploadBytes == 64u &&
             coordinator.f4bTelemetry().rejectedInWorldMediaUploadsCount == 2,
            "F4b in-world media telemetry records native uploads and rejected frames accurately");
    }

    // Register geometry in NativeWorldObjectRegistry
    const auto mesh1 = sideMesh(1u,false);
    const auto mesh2 = sideMesh(2u,false);
    const auto mesh3 = sideMesh(3u,false);
    auto model1 = identity4(); model1[3] = -.5f; model1[7] = .5f;
    auto model2 = identity4(); model2[7] = .5f;
    auto model3 = identity4(); model3[3] = .5f; model3[7] = .5f;

    ViewerWorldDrawIdentityDescriptor desc1{};
    desc1.domain = ViewerWorldDrawDomain::SimpleOpaque;
    desc1.frame = 1u;
    desc1.backendEpoch = testEpoch;
    desc1.ownerUuid = {0x71,0x72,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x7b,0x7c,0x7d,0x7e,0x7f,0x80};
    desc1.ownerLifetimeCookie = 0xB1001100u;
    desc1.exclusiveOwnerCookie = true;
    desc1.lod = 0u;
    desc1.textureResourceId = 100u;
    desc1.bufferLifetimeCookie = 0xC1001100u;

    ViewerWorldDrawIdentityDescriptor desc2 = desc1;
    desc2.ownerUuid[0] = 0x72;
    desc2.ownerLifetimeCookie = 0xB2002200u;
    desc2.bufferLifetimeCookie = 0xC2002200u;

    ViewerWorldDrawIdentityDescriptor desc3 = desc1;
    desc3.ownerUuid[0] = 0x73;
    desc3.ownerLifetimeCookie = 0xB3003300u;
    desc3.bufferLifetimeCookie = 0xC3003300u;

    std::vector<NativeSkinJointMatrix> jointsA(2,NativeSkinJointMatrix{
        1.f,0.f,0.f,0.f,
        0.f,1.f,0.f,0.f,
        0.f,0.f,1.f,0.f});

    Id buf1 = 0,buf2 = 0,buf3 = 0;
    std::uint64_t rev1 = 0,rev2 = 0,rev3 = 0;
    WorldObjectRegistryMutationReceipt rec1{},rec2{},rec3{};
    need(registry.observeViewerPoolDraw(desc1,mesh1.vertices,mesh1.indices,model1,identity4(),nullptr,0.5f,false,buf1,rev1,&rec1) &&
         coordinator.observeRegistryMutation(registry,rec1,1u) &&
         registry.observeViewerPoolDraw(desc2,mesh2.vertices,mesh2.indices,model2,identity4(),nullptr,0.5f,false,buf2,rev2,&rec2) &&
         coordinator.observeRegistryMutation(registry,rec2,1u) &&
         registry.observeViewerPoolDraw(desc3,mesh3.vertices,mesh3.indices,model3,identity4(),&jointsA,0.5f,true,buf3,rev3,&rec3) &&
         coordinator.observeRegistryMutation(registry,rec3,1u),
        "F4b world objects observed in registry and forwarded to coordinator");

    const auto templatePkt = packet(1,0,Request{});
    NativeSceneDrawCommand baseDraw = templatePkt.basePacket.sceneDraws.front();
    baseDraw.skinJoints.clear();
    baseDraw.material.rigged = false;
    baseDraw.shader.skinned = false;
    baseDraw.isAvatarBody = false;

    const auto makeF4bRequest = [&](Id frame,Id prev,bool underwater)
    {
        NativeF4bExecutionRequest req{};
        req.mainScenePacket = packet(frame,prev,Request{});
        req.mainScenePacket.basePacket.sceneDraws.clear();
        req.mainScenePacket.basePacket.camera.origin = {0.0f, underwater ? -0.6f : 0.6f, 0.0f};
        req.mainScenePacket.basePacket.camera.forward = {0.0f, 0.0f, -1.0f};

        // Enable water optics + caustics on MainScene
        req.mainScenePacket.waterOptics.enabled = true;
        req.mainScenePacket.waterOptics.underwaterCamera = underwater;
        req.mainScenePacket.waterOptics.waterPlane = {0.0f, 1.0f, 0.0f, 0.0f};
        req.mainScenePacket.waterOptics.waterFogColor = {0.04f, 0.22f, 0.34f, 1.0f};
        req.mainScenePacket.waterOptics.waterFogDensity = 0.15f;
        req.mainScenePacket.waterOptics.causticsEnabled = true;
        req.mainScenePacket.waterOptics.causticsIntensity = 0.35f;

        // Enable HDRI sky environment (using seeded white texture asset 100)
        req.mainScenePacket.hdriEnvironment.enabled = true;
        req.mainScenePacket.hdriEnvironment.hdriAssetId = 100u;
        req.mainScenePacket.hdriEnvironment.hdriRevision = 1u;
        req.mainScenePacket.hdriEnvironment.intensity = 1.1f;

        // Draw 1: Opaque in-world media screen (binds natively uploaded mediaTexId = 8801u)
        NativeSceneDrawCommand dMedia = baseDraw;
        dMedia.drawId = 501u;
        dMedia.vertexBufferId = buf1;
        dMedia.vertexBufferRevision = rev1;
        dMedia.firstIndex = 0u;
        dMedia.indexCount = 3u;
        dMedia.passStage = NativeScenePassStage::OpaqueWorld;
        dMedia.material.family = NativeMaterialFamily::SimpleOpaque;
        dMedia.material.slots[0].assetId = mediaTexId;
        dMedia.material.slots[0].contentRevision = 1u;
        dMedia.castsShadow = true;

        // Draw 2: Rigged custom/system avatar in OpaqueWorld
        NativeSceneDrawCommand dAvatar = baseDraw;
        dAvatar.drawId = 502u;
        dAvatar.vertexBufferId = buf3;
        dAvatar.vertexBufferRevision = rev3;
        dAvatar.firstIndex = 0u;
        dAvatar.indexCount = 3u;
        dAvatar.passStage = NativeScenePassStage::OpaqueWorld;
        dAvatar.material.family = NativeMaterialFamily::CustomGltfAvatar;
        dAvatar.shader.program = NativeShaderProgramKind::CustomGltfAvatar;
        dAvatar.material.rigged = true;
        dAvatar.shader.skinned = true;
        dAvatar.isAvatarBody = true;
        dAvatar.isCustomGltfOrControlAvatar = true;
        dAvatar.skinJoints = jointsA;
        dAvatar.castsShadow = true;

        // Draw 3 & 4: Ordered alpha pre-water (intentionally submitted near-before-far to verify back-to-front sort)
        NativeSceneDrawCommand dAlphaPreNear = baseDraw;
        dAlphaPreNear.drawId = 503u;
        dAlphaPreNear.vertexBufferId = buf2;
        dAlphaPreNear.vertexBufferRevision = rev2;
        dAlphaPreNear.firstIndex = 0u;
        dAlphaPreNear.indexCount = 3u;
        dAlphaPreNear.passStage = NativeScenePassStage::WorldAlphaBeforeWater;
        dAlphaPreNear.material.family = NativeMaterialFamily::SimpleAlphaBlend;
        dAlphaPreNear.renderState.blendMode = NativeBlendMode::AlphaBlend;
        dAlphaPreNear.renderState.depthWrite = false;
        dAlphaPreNear.castsShadow = false;
        dAlphaPreNear.modelMatrix[14] = -2.0f; // closer along -Z

        NativeSceneDrawCommand dAlphaPreFar = dAlphaPreNear;
        dAlphaPreFar.drawId = 504u;
        dAlphaPreFar.modelMatrix[14] = -6.0f; // farther along -Z

        // Draw 5: Water surface draw
        NativeSceneDrawCommand dWater = baseDraw;
        dWater.drawId = 505u;
        dWater.vertexBufferId = buf1;
        dWater.vertexBufferRevision = rev1;
        dWater.firstIndex = 0u;
        dWater.indexCount = 3u;
        dWater.passStage = NativeScenePassStage::WaterSurfaceAndOptics;
        dWater.material.family = NativeMaterialFamily::WaterSurface;
        dWater.shader.program = NativeShaderProgramKind::WaterSurface;
        dWater.renderState.blendMode = NativeBlendMode::AlphaBlend;
        dWater.renderState.depthWrite = false;
        dWater.castsShadow = false;

        // Draw 6 & 7: Ordered alpha & particles post-water
        NativeSceneDrawCommand dAlphaPost = baseDraw;
        dAlphaPost.drawId = 506u;
        dAlphaPost.vertexBufferId = buf2;
        dAlphaPost.vertexBufferRevision = rev2;
        dAlphaPost.firstIndex = 0u;
        dAlphaPost.indexCount = 3u;
        dAlphaPost.passStage = NativeScenePassStage::WorldAlphaAfterWater;
        dAlphaPost.material.family = NativeMaterialFamily::PbrAlphaBlend;
        dAlphaPost.renderState.blendMode = NativeBlendMode::AlphaBlend;
        dAlphaPost.renderState.depthWrite = false;
        dAlphaPost.castsShadow = false;
        dAlphaPost.modelMatrix[14] = -1.5f;

        NativeSceneDrawCommand dParticle = dAlphaPost;
        dParticle.drawId = 507u;
        dParticle.material.family = NativeMaterialFamily::ParticleAlpha;
        dParticle.shader.program = NativeShaderProgramKind::ParticleLight;
        dParticle.modelMatrix[14] = -4.0f;

        // Submit out-of-order to prove sortF4bFullWorldDrawsDeterministically orders stages and back-to-front alpha
        req.mainScenePacket.basePacket.sceneDraws = {
            dAlphaPost, dParticle, dWater, dAlphaPreNear, dAlphaPreFar, dMedia, dAvatar};

        // 4 auxiliary source passes: ShadowCascade, ReflectionProbeDefaultFace, ReflectionProbeLocalFace, ImpostorAtlas
        NativeSceneDrawCommand auxOpaqueDraw = baseDraw;
        auxOpaqueDraw.drawId = 601u;
        auxOpaqueDraw.vertexBufferId = buf1;
        auxOpaqueDraw.vertexBufferRevision = rev1;
        auxOpaqueDraw.firstIndex = 0u;
        auxOpaqueDraw.indexCount = 3u;
        auxOpaqueDraw.passStage = NativeScenePassStage::OpaqueWorld;
        auxOpaqueDraw.material.family = NativeMaterialFamily::SimpleOpaque;
        auxOpaqueDraw.castsShadow = true;

        NativeSceneDrawCommand auxShadowDraw = auxOpaqueDraw;
        auxShadowDraw.passStage = NativeScenePassStage::ShadowCaster;
        auxShadowDraw.shader.program = NativeShaderProgramKind::ShadowCasterDepth;

        NativeF4bAuxiliarySourceRequest shadowAux{};
        shadowAux.profileKind = NativeCameraProfileKind::ShadowCascade;
        shadowAux.subPassIndex = 0u;
        shadowAux.publishedAssetId = 9201u;
        shadowAux.contentRevision = 1u;
        shadowAux.camera = req.mainScenePacket.basePacket.camera;
        shadowAux.camera.viewport = {imageWidth,imageHeight};
        shadowAux.autoPopulateDrawsFromRegistry = false;
        shadowAux.explicitDraws = {auxShadowDraw};

        NativeF4bAuxiliarySourceRequest defaultProbeAux{};
        defaultProbeAux.profileKind = NativeCameraProfileKind::ReflectionProbeDefaultFace;
        defaultProbeAux.subPassIndex = 0u;
        defaultProbeAux.publishedAssetId = 9202u;
        defaultProbeAux.contentRevision = 1u;
        defaultProbeAux.camera = req.mainScenePacket.basePacket.camera;
        defaultProbeAux.camera.viewport = {imageWidth,imageHeight};
        defaultProbeAux.camera.fovYRadians = 1.5707963f; // 90 deg cube face FOV
        defaultProbeAux.autoPopulateDrawsFromRegistry = false;
        defaultProbeAux.explicitDraws = {auxOpaqueDraw};

        NativeF4bAuxiliarySourceRequest localProbeAux = defaultProbeAux;
        localProbeAux.profileKind = NativeCameraProfileKind::ReflectionProbeLocalFace;
        localProbeAux.publishedAssetId = 9203u;

        NativeF4bAuxiliarySourceRequest impostorAux = defaultProbeAux;
        impostorAux.profileKind = NativeCameraProfileKind::ImpostorAtlas;
        impostorAux.publishedAssetId = 9204u;

        req.auxiliarySourcePasses = {shadowAux, defaultProbeAux, localProbeAux, impostorAux};

        req.dependencies.inWorldMediaSurfaces = NativeF4aDependencySource::NativeSelfContained;
        req.dependencies.activeInWorldMediaAssetIds = {mediaTexId};
        NativeF4bGlToolExceptionContract glToolEx{};
        glToolEx.exceptionId = 1u;
        glToolEx.exceptionName = "GL_FloaterSnapshotOffscreenPreview";
        glToolEx.retiredInF4c = true;
        glToolEx.feedsWorldDlssInput = false;
        glToolEx.modifiesWorldBeforeDlss = false;
        glToolEx.readsVerifiedNativeDepthOrIdContract = true;
        req.dependencies.glToolExceptions = {glToolEx};

        req.outputContract.renderWidth = imageWidth;
        req.outputContract.renderHeight = imageHeight;
        req.outputContract.outputWidth = imageWidth;
        req.outputContract.outputHeight = imageHeight;
        req.outputContract.bytesPerPixel = 4u;

        req.toolDepthContract.enabled = true;
        req.toolDepthContract.deviceEpoch = testEpoch;
        req.toolDepthContract.frameNumber = frame;
        req.toolDepthContract.width = imageWidth;
        req.toolDepthContract.height = imageHeight;
        req.toolDepthContract.separateGlToolExceptionPass = true;
        req.toolDepthContract.exceptionPassName = "GL_FloaterSnapshotOffscreenPreview";
        req.toolDepthContract.feedsWorldDlssInput = false;
        return req;
    };

    // 2. Verify F4b admission rejections before any GPU submission
    {
        auto reqImportedWater = makeF4bRequest(1,0,false);
        reqImportedWater.dependencies.waterSurfaceAndOptics = NativeF4aDependencySource::ImportedFromOpenGL;
        NativeF4bTickReceipt rej1{}; HRESULT hrRej1 = S_OK;
        need(coordinator.executeF4bFullWorldProfileTick(registry,reqImportedWater,bridgeAudit,rej1,&hrRej1) ==
                 NativeF4bProfileCheck::RejectedImportedGlWorldDependency &&
             FAILED(hrRej1),
            "F4b rejects OpenGL-imported water dependency before GPU submission");

        auto reqGlInputCopy = makeF4bRequest(1,0,false);
        reqGlInputCopy.dependencies.glToD3d12InputCopyRequested = true;
        NativeF4bTickReceipt rej2{}; HRESULT hrRej2 = S_OK;
        need(coordinator.executeF4bFullWorldProfileTick(registry,reqGlInputCopy,bridgeAudit,rej2,&hrRej2) ==
                 NativeF4bProfileCheck::RejectedGlWorldProducerOrInputCopy &&
             FAILED(hrRej2),
            "F4b rejects GL->D3D12 InputCopy before DLSS");

        auto reqUnregMedia = makeF4bRequest(1,0,false);
        reqUnregMedia.dependencies.activeInWorldMediaAssetIds = {9999u};
        NativeF4bTickReceipt rej3{}; HRESULT hrRej3 = S_OK;
        need(coordinator.executeF4bFullWorldProfileTick(registry,reqUnregMedia,bridgeAudit,rej3,&hrRej3) ==
                 NativeF4bProfileCheck::RejectedUnregisteredOrInvalidInWorldMedia &&
             FAILED(hrRej3),
            "F4b rejects unregistered in-world media surface");

        auto reqBadToolEx = makeF4bRequest(1,0,false);
        reqBadToolEx.dependencies.glToolExceptions[0].feedsWorldDlssInput = true;
        NativeF4bTickReceipt rej4{}; HRESULT hrRej4 = S_OK;
        need(coordinator.executeF4bFullWorldProfileTick(registry,reqBadToolEx,bridgeAudit,rej4,&hrRej4) ==
                 NativeF4bProfileCheck::RejectedInvalidGlToolException &&
             FAILED(hrRej4),
            "F4b rejects separate GL tool pass that attempts to feed world DLSS input");
    }

    // 3. Stage & publish the 3 geometry buffers on COPY queue
    std::uint64_t pumpFrame = 400u;
    {
        auto reqStage = makeF4bRequest(1,0,false);
        NativeF4bTickReceipt pendingRec{}; HRESULT hrPending = S_OK;
        const auto cPending = coordinator.executeF4bFullWorldProfileTick(registry,reqStage,bridgeAudit,pendingRec,&hrPending);
        need(cPending == NativeF4bProfileCheck::AdmittedFullNativeWorld &&
             pendingRec.continuousTickReceipt.geometryCheck == NativeContinuousGeometryCheck::PendingCopy &&
             hrPending == DXGI_ERROR_WAS_STILL_DRAWING,
            "first F4b tick stages demand-driven COPY geometry for all 3 buffers and returns PendingCopy");

        const auto start = GetTickCount64();
        while (coordinator.renderer().publishedGeometryRevision(buf1) < rev1 ||
               coordinator.renderer().publishedGeometryRevision(buf2) < rev2 ||
               coordinator.renderer().publishedGeometryRevision(buf3) < rev3)
        {
            ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"F4b non-blocking frame pump succeeds");
            need(GetTickCount64()-start < pendingTimeoutMs,"all 3 F4b buffers publish within bounded timeout");
            Sleep(1);
        }
    }

    // 4. Frame 1: Full native world above water (sky/HDRI, water + caustics, ordered alpha pre/post water,
    //    particles, custom/rigged avatar, in-world media, shadow cascade, default/local probes, impostor atlas)
    NativeF4bTickReceipt f4bTick1{};
    {
        auto req1 = makeF4bRequest(1,0,false);
        HRESULT hr1 = E_FAIL;
        const auto c1 = coordinator.executeF4bFullWorldProfileTick(registry,req1,bridgeAudit,f4bTick1,&hr1);
        need(c1 == NativeF4bProfileCheck::AdmittedFullNativeWorld && hr1 == S_OK,
            "F4b frame 1 (above water) executes full native world and 4 auxiliary source passes on GPU");
        need(!f4bTick1.glWorldProducerUsed &&
             f4bTick1.coherentDlssInputs &&
             f4bTick1.auxPassesIsolatedFromTemporalHistory &&
             f4bTick1.continuousTickReceipt.scheduledAuxiliaryPasses == 4 &&
             f4bTick1.handoffTelemetry.admittedF4bTicks == 1 &&
             f4bTick1.handoffTelemetry.glToD3d12WorldInputCopiesOnAdmittedF4b == 0 &&
             f4bTick1.handoffTelemetry.glPreDlssWorldSyncCountOnAdmittedF4b == 0 &&
             f4bTick1.handoffTelemetry.waterFramesAboveSurface == 1 &&
             f4bTick1.handoffTelemetry.waterFramesUnderwater == 0 &&
             f4bTick1.handoffTelemetry.orderedAlphaPreWaterDrawsTotal == 2 &&
             f4bTick1.handoffTelemetry.orderedAlphaPostWaterDrawsTotal == 2 &&
             f4bTick1.handoffTelemetry.particleDrawsTotal == 1,
            "F4b frame 1 verifies zero GL world input copies, 4 executed aux passes, and full water/alpha/particle census");
    }

    // 5. Frame 2: Camera transitions underwater while auxiliary passes are unchanged and skipped/reused
    {
        auto req2 = makeF4bRequest(2,1,true);
        NativeF4bTickReceipt f4bTick2{}; HRESULT hr2 = E_FAIL;
        const auto c2 = coordinator.executeF4bFullWorldProfileTick(registry,req2,bridgeAudit,f4bTick2,&hr2);
        need(c2 == NativeF4bProfileCheck::AdmittedFullNativeWorld && hr2 == S_OK &&
             f4bTick2.coherentDlssInputs &&
             f4bTick2.auxPassesIsolatedFromTemporalHistory &&
             f4bTick2.continuousTickReceipt.scheduledAuxiliaryPasses == 0 &&
             f4bTick2.cpuBreakdown.skippedUnchangedShadowPasses == 4 &&
             f4bTick2.handoffTelemetry.admittedF4bTicks == 2 &&
             f4bTick2.handoffTelemetry.skippedUnchangedAuxPasses == 4 &&
             f4bTick2.handoffTelemetry.waterFramesAboveSurface == 1 &&
             f4bTick2.handoffTelemetry.waterFramesUnderwater == 1 &&
             f4bTick2.handoffTelemetry.glToD3d12WorldInputCopiesOnAdmittedF4b == 0 &&
             f4bTick2.handoffTelemetry.glPreDlssWorldSyncCountOnAdmittedF4b == 0 &&
             f4bTick2.handoffTelemetry.d3d12ToGlOutputHandoffs == 2 &&
             f4bTick2.handoffTelemetry.recordedGlToolExceptionsCount == 2 &&
             f4bTick2.continuousTickReceipt.mainSceneReceipt.frameReceipt.rgba8Readback !=
                 f4bTick1.continuousTickReceipt.mainSceneReceipt.frameReceipt.rgba8Readback,
            "F4b frame 2 transitions underwater, reuses all 4 unchanged aux source passes, and produces distinct underwater GPU output");
    }

    // 6. Verify 9 simultaneous registered world objects (1 anchor + 8 live volumes/terrain/avatar/alpha-mask/fullbright)
    //    plus a streamed 1-mip viewer texture upload and bind without IdentityCapacity backpressure
    {
        SkyTextureSnapshot liveTexSnap{};
        liveTexSnap.resource = 7701u;
        liveTexSnap.revision = 1u;
        liveTexSnap.role = SkyTextureRole::Environment;
        liveTexSnap.format = SkyTextureFormat::LinearRGBA8;
        liveTexSnap.filter = SkyTextureFilter::Linear;
        liveTexSnap.u = SkyTextureWrap::Repeat;
        liveTexSnap.v = SkyTextureWrap::Repeat;
        liveTexSnap.lastMip = 0u;
        SkyTextureMip liveMip{};
        liveMip.width = 1024u;
        liveMip.height = 1024u;
        liveMip.bytes = MipByteBuffer(1024u * 1024u * 4u, 200u);
        liveTexSnap.mips.push_back(std::move(liveMip));
        need(coordinator.renderer().enqueueStreamingTextureUpdate(
                 liveTexSnap,
                 NativeContinuousUpdatePriority::CriticalMainScene,
                 3u),
            "1-mip 1024x1024 (4 MB) viewer SkyTextureSnapshot enqueues into NativeContinuousWorldRenderer");

        std::vector<Id> extraBufs;
        std::vector<std::uint64_t> extraRevs;
        for (std::uint32_t k = 0u; k < 6u; ++k)
        {
            ViewerWorldDrawIdentityDescriptor dExtra = desc1;
            dExtra.frame = 3u;
            dExtra.ownerUuid[0] = static_cast<std::uint8_t>(0x90u + k);
            dExtra.ownerLifetimeCookie = static_cast<std::uintptr_t>(0xD0000000u + k * 0x100u);
            dExtra.bufferLifetimeCookie = static_cast<std::uintptr_t>(0xE0000000u + k * 0x100u);
            const auto meshExtra = sideMesh(static_cast<std::uint32_t>(4u + k),false);
            Id bId = 0;
            std::uint64_t bRev = 0;
            WorldObjectRegistryMutationReceipt recExtra{};
            need(registry.observeViewerPoolDraw(
                     dExtra,meshExtra.vertices,meshExtra.indices,model1,identity4(),nullptr,0.5f,false,bId,bRev,&recExtra) &&
                 coordinator.observeRegistryMutation(registry,recExtra,3u),
                "extra live volume object observed and enqueued in F4b coordinator");
            coordinator.renderer().requestCopyGeometryResidency(bId);
            extraBufs.push_back(bId);
            extraRevs.push_back(bRev);
        }

        // Execute Frame 3 while the 6 new buffers are demanded on COPY queue (already-published 3 draws render immediately)
        auto req3 = makeF4bRequest(3,2,false);
        NativeF4bTickReceipt f4bTick3{}; HRESULT hr3 = E_FAIL;
        const auto c3 = coordinator.executeF4bFullWorldProfileTick(registry,req3,bridgeAudit,f4bTick3,&hr3);
        const bool tex7701Resident = std::any_of(
            coordinator.renderer().worldTextures().begin(),
            coordinator.renderer().worldTextures().end(),
            [](const SkyTextureSnapshot& t) {
                return t.resource == 7701u && t.revision == 1u &&
                       !t.mips.empty() && t.mips[0].bytes.isShared();
            });
        need(c3 == NativeF4bProfileCheck::AdmittedFullNativeWorld && hr3 == S_OK && tex7701Resident,
            "F4b frame 3 renders published draws, commits streamed 4 MB viewer texture 7701 with shared COW mip storage, and stages 6 new live object buffers on COPY queue");

        const auto start = GetTickCount64();
        bool all9Published = false;
        while (!all9Published)
        {
            ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"F4b 9-object non-blocking frame pump succeeds");
            all9Published = true;
            for (std::size_t i = 0; i < extraBufs.size(); ++i)
            {
                if (coordinator.renderer().publishedGeometryRevision(extraBufs[i]) < extraRevs[i])
                    all9Published = false;
            }
            if (!all9Published)
            {
                need(GetTickCount64()-start < pendingTimeoutMs,"all 9 simultaneous F4b world buffers publish within bounded timeout");
                Sleep(1);
            }
        }

        auto req4 = makeF4bRequest(4,3,false);
        const auto stageDraws4 = req4.mainScenePacket.basePacket.sceneDraws;
        std::uint32_t bound9 = 0u;
        need(coordinator.bindAllRegisteredDraws(
                 registry,baseDraw,WorldDrawResidencyPolicy::KeepPublishedUntilReady,req4.mainScenePacket,&bound9) &&
             bound9 == 9u,
            "all 9 simultaneous registered world objects bind into F4b mainScenePacket");

        for (std::size_t idx = 0; idx < req4.mainScenePacket.basePacket.sceneDraws.size(); ++idx)
        {
            auto& d = req4.mainScenePacket.basePacket.sceneDraws[idx];
            d.passStage = NativeScenePassStage::OpaqueWorld;
            d.castsShadow = true;
            d.renderState.cullMode = NativeCullMode::None;
            d.material.revision = std::max<std::uint64_t>(d.material.revision + 1u, 2u);
            if (idx == 0u)
            {
                d.material.family = NativeMaterialFamily::TerrainLegacy;
                d.shader.program = NativeShaderProgramKind::TerrainSurface;
                d.material.baseColorFactor = {0.76f, 0.82f, 0.70f, 1.0f};
            }
            else if (idx == 1u)
            {
                d.material.family = NativeMaterialFamily::SimpleAlphaMask;
                d.shader.program = NativeShaderProgramKind::SimpleAlphaMask;
                d.material.alphaCutoff = 0.45f;
            }
            else if (idx == 2u)
            {
                if (d.skinJoints.empty())
                {
                    d.passStage = NativeScenePassStage::FullbrightAndShiny;
                    d.material.family = NativeMaterialFamily::Fullbright;
                    d.shader.program = NativeShaderProgramKind::Fullbright;
                    d.material.baseColorFactor = {0.90f, 0.80f, 0.40f, 1.0f};
                    d.material.emissiveFactor = {0.585f, 0.52f, 0.26f};
                    d.castsShadow = false;
                }
                else
                {
                    d.material.family = NativeMaterialFamily::SimpleOpaque;
                    d.shader.program = NativeShaderProgramKind::SimpleOpaque;
                    d.material.rigged = true;
                    d.shader.skinned = true;
                    d.isAvatarBody = true;
                }
            }
            else if (idx == 3u && d.skinJoints.empty())
            {
                d.passStage = NativeScenePassStage::WorldAlphaBeforeWater;
                d.material.family = NativeMaterialFamily::SimpleAlphaBlend;
                d.shader.program = NativeShaderProgramKind::SimpleOpaque;
                d.material.baseColorFactor = {0.25f, 0.75f, 0.50f, 0.42f};
                d.renderState.blendMode = NativeBlendMode::AlphaBlend;
                d.renderState.depthWrite = false;
                d.castsShadow = false;
            }
            else if (idx >= 4u)
            {
                auto& slot0 = d.material.slots[0];
                slot0.assetId = 7701u;
                slot0.contentRevision = 1u;
                slot0.role = SkyTextureRole::Environment;
                slot0.sampler.format = SkyTextureFormat::LinearRGBA8;
                slot0.sampler.filter = SkyTextureFilter::Linear;
                slot0.sampler.wrapU = SkyTextureWrap::Repeat;
                slot0.sampler.wrapV = SkyTextureWrap::Repeat;
                slot0.sampler.lastMip = 0u;
            }
        }
        req4.mainScenePacket.basePacket.sceneDraws.insert(
            req4.mainScenePacket.basePacket.sceneDraws.end(),
            stageDraws4.begin(),
            stageDraws4.end());
        std::sort(
            req4.mainScenePacket.basePacket.sceneDraws.begin(),
            req4.mainScenePacket.basePacket.sceneDraws.end(),
            [](const NativeSceneDrawCommand& a, const NativeSceneDrawCommand& b)
            {
                if (a.passStage != b.passStage)
                    return static_cast<std::uint8_t>(a.passStage) < static_cast<std::uint8_t>(b.passStage);
                return a.drawId < b.drawId;
            });

        {
            NativeSceneProfilePacket wiredCheck = req4.mainScenePacket;
            coordinator.renderer().bindLatestWorldStateToScenePacket(wiredCheck);
            bool preservedAlphaBlendColor = false;
            bool preservedTerrainColor = false;
            for (const auto& wd : wiredCheck.basePacket.sceneDraws)
            {
                if (wd.material.family == NativeMaterialFamily::SimpleAlphaBlend &&
                    std::fabs(wd.material.baseColorFactor[3] - 0.42f) < 1e-4f &&
                    std::fabs(wd.material.baseColorFactor[0] - 0.25f) < 1e-4f)
                {
                    preservedAlphaBlendColor = true;
                }
                if (wd.material.family == NativeMaterialFamily::TerrainLegacy &&
                    std::fabs(wd.material.baseColorFactor[0] - 0.76f) < 1e-4f &&
                    std::fabs(wd.material.baseColorFactor[1] - 0.82f) < 1e-4f)
                {
                    preservedTerrainColor = true;
                }
            }
            need(preservedAlphaBlendColor && preservedTerrainColor,
                "bindLatestWorldStateToScenePacket preserves newer explicit draw material baseColorFactor/alpha and does not clobber with older DynamicMaterialOrWater state");
        }

        req4.auxiliarySourcePasses[0].contentRevision = 2u;
        req4.auxiliarySourcePasses[0].explicitDraws = filterDrawsForCameraProfile(
            req4.mainScenePacket.basePacket.sceneDraws,
            NativeCameraProfileKind::ShadowCascade);
        req4.auxiliarySourcePasses[1].contentRevision = 2u;
        req4.auxiliarySourcePasses[1].waterOptics = req4.mainScenePacket.waterOptics;
        req4.auxiliarySourcePasses[1].hdriEnvironment = req4.mainScenePacket.hdriEnvironment;
        req4.auxiliarySourcePasses[1].explicitDraws = filterDrawsForCameraProfile(
            req4.mainScenePacket.basePacket.sceneDraws,
            NativeCameraProfileKind::ReflectionProbeDefaultFace);

        NativeF4bTickReceipt f4bTick4{}; HRESULT hr4 = E_FAIL;
        const auto c4 = coordinator.executeF4bFullWorldProfileTick(registry,req4,bridgeAudit,f4bTick4,&hr4);
        const auto geomTel = coordinator.renderer().geometryTelemetry();
        need(c4 == NativeF4bProfileCheck::AdmittedFullNativeWorld && hr4 == S_OK &&
             f4bTick4.continuousTickReceipt.scheduledAuxiliaryPasses == 2u &&
             geomTel.stageBackpressure == 0u && geomTel.capacityFrames == 0u && geomTel.rejectedStages == 0u,
            "F4b frame 4 executes all 9 simultaneous mixed-category world objects, streamed viewer texture 7701, and filtered aux passes with zero backpressure");
    }

    // Drain coordinator slots and queue before non-blocking close
    for (unsigned n = 0; n < NativeContinuousWorldRenderer::kMaxInFlightFrames; ++n)
        ok(coordinator.renderer().waitForSlotRetiredBounded(n,5000),"drain F4b coordinator slot");
    Com<ID3D12Fence> f4bFence;
    ok(state.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&f4bFence)),"create F4b drain fence");
    ok(coordinator.renderer().commandQueue()->Signal(f4bFence.Get(),1u),"signal F4b drain fence");
    const auto drainStart = GetTickCount64();
    while (f4bFence->GetCompletedValue() < 1u)
    {
        need(GetTickCount64()-drainStart < pendingTimeoutMs,"F4b queue drains in bounded time");
        Sleep(1);
    }
    ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"final F4b non-blocking pump before close");
    need(coordinator.closeNonBlocking() == S_OK && !coordinator.valid(),
        "F4b bridge coordinator closes cleanly after GPU retirement");

    return "{\"name\":\"f4b_full_native_world_and_dlss_input_path\",\"completed\":true,"
           "\"admitted_f4b_ticks\":4,\"rejected_f4b_ticks\":4,"
           "\"simultaneous_registered_objects_verified\":9,"
           "\"gl_to_d3d12_world_input_copies_on_admitted_f4b\":0,\"d3d12_to_gl_output_handoffs\":4,"
           "\"in_world_media_uploads\":1,\"skipped_unchanged_aux_passes\":12,"
           "\"water_above_and_underwater_verified\":true,\"close_completed\":true}";
}

std::string f4cFullNativeUiToolsAndSwapchainSession(GeometryState& state)
{
    NativeWorldObjectRegistry registry{64u,128u,8000u};
    NativeContinuousWorldBridgeCoordinator coordinator{};
    NativeGlAuditTracker bridgeAudit{};

    NativeContinuousWorldBridgeConfig cfg{};
    cfg.updateBudget.allowBoundedOldestSlotWait = true;
    cfg.updateBudget.maxAuxiliaryPassesPerTick = 4u;
    cfg.enableCopyQueueGeometry = true;
    cfg.copyGeometry = geometryConfig();
    cfg.copyGeometry.cache.copy.slotCount = 4;
    cfg.copyGeometry.maxJobsPerFrame = 4u;
    ok(coordinator.initialize(state.device.Get(),testEpoch,cfg),
        "F4c bridge coordinator initializes persistent 3-slot renderer and CopyQueueGeometryCache");
    coordinator.renderer().setPacingMode(NativeContinuousPacingMode::DiagnosticValidationReadback);
    coordinator.renderer().seedWorldAssets({white()},{});
    coordinator.setF4bFullWorldProfileEnabled(false);
    coordinator.setF4cNativeSessionProfileEnabled(true);
    need(coordinator.isF4cNativeSessionProfileEnabled() && !coordinator.isF4bFullWorldProfileEnabled(),
        "F4c full native session profile is enabled standalone on coordinator");

    const Extent f4cRenderExt{imageWidth,imageHeight};
    const Extent f4cOutputExt{128u,72u};

    const auto makeBaseF4cRequest = [&](Id frame,NativeF4cSessionPhase phase)
    {
        NativeF4cExecutionRequest req{};
        req.frameNumber = frame;
        req.deviceEpoch = testEpoch;
        req.renderExtent = f4cRenderExt;
        req.outputExtent = f4cOutputExt;
        req.dpiScale = 1.0f;
        req.upscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
        req.dlssQuality = DlssQuality::Quality;
        req.swapChainOutputMode = NativeSwapChainOutputMode::SdrRgba8UnormG22P709;
        req.syncInterval = 0u;
        req.enablePresentedBackbufferReadback = true;
        req.sessionDependencies.sessionPhase = phase;
        req.sessionDependencies.activePresenter = Presenter::Native;
        req.sessionDependencies.legacyGlSwapBuffersSuppressed = true;
        req.sessionDependencies.dxgiSwapChainBound = true;
        return req;
    };

    // 1. Verify F4c pre-admission rejections before touching GPU state
    {
        auto reqUnretiredEx = makeBaseF4cRequest(1u,NativeF4cSessionPhase::ActiveWorldSession);
        NativeF4bGlToolExceptionContract unretiredEx{};
        unretiredEx.exceptionId = 1u;
        unretiredEx.exceptionName = "GL_FloaterSnapshotOffscreenPreview";
        reqUnretiredEx.sessionDependencies.unretiredF4bGlToolExceptions = {unretiredEx};
        NativeF4cTickReceipt rej1{}; HRESULT hrRej1 = S_OK;
        need(coordinator.executeF4cNativeSessionTick(registry,reqUnretiredEx,bridgeAudit,rej1,&hrRej1) ==
                 NativeF4cProfileCheck::RejectedUnretiredF4bGlToolException &&
             FAILED(hrRej1),
            "F4c rejects unretired F4b GL tool exception before GPU submission");

        auto reqGlHandoff = makeBaseF4cRequest(1u,NativeF4cSessionPhase::ActiveWorldSession);
        reqGlHandoff.sessionDependencies.d3d12ToGlOutputHandoffRequested = true;
        NativeF4cTickReceipt rej2{}; HRESULT hrRej2 = S_OK;
        need(coordinator.executeF4cNativeSessionTick(registry,reqGlHandoff,bridgeAudit,rej2,&hrRej2) ==
                 NativeF4cProfileCheck::RejectedGlProducerOrInteropHandoff &&
             FAILED(hrRej2),
            "F4c rejects D3D12->GL output handoff before GPU submission");

        auto reqDualPresent = makeBaseF4cRequest(1u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqDualPresent.sessionDependencies.legacyGlSwapBuffersSuppressed = false;
        NativeF4cTickReceipt rej3{}; HRESULT hrRej3 = S_OK;
        need(coordinator.executeF4cNativeSessionTick(registry,reqDualPresent,bridgeAudit,rej3,&hrRej3) ==
                 NativeF4cProfileCheck::RejectedDualOrInvalidPresenterOwnership &&
             FAILED(hrRej3),
            "F4c rejects unsuppressed legacy GL swapBuffers ownership");

        auto reqDarkUi = makeBaseF4cRequest(1u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqDarkUi.sessionDependencies.uiColorContract.autoSanitizeDegenerateDarkUiColors = false;
        NativeUiWidgetContract darkWidget{};
        darkWidget.widgetId = 9001u;
        darkWidget.kind = NativeUiWidgetKind::FloaterWindow;
        darkWidget.useNineSlice = true;
        darkWidget.nineSlice.interiorFillColor = {0.01f,0.01f,0.01f,1.0f};
        reqDarkUi.uiAndToolsPacket.uiWidgets = {darkWidget};
        NativeF4cTickReceipt rej4{}; HRESULT hrRej4 = S_OK;
        need(coordinator.executeF4cNativeSessionTick(registry,reqDarkUi,bridgeAudit,rej4,&hrRej4) ==
                 NativeF4cProfileCheck::RejectedUiColorSpaceOrDarkSurfaceContract &&
             FAILED(hrRej4),
            "F4c rejects degenerate dark-gray/black UI widget fill when auto-sanitization is disabled");
    }

    // 2. Upload native UI Web/CEF media surface via enqueueF4cUiWebMediaFrame before SwapChain binding
    const Id uiCefAssetId = 7750u;
    {
        NativeWebMediaFramePacket uiCef{};
        uiCef.mediaAssetId = uiCefAssetId;
        uiCef.frameRevision = 1u;
        uiCef.width = 8u;
        uiCef.height = 8u;
        uiCef.sourceRowPitchBytes = 48u; // pitch-padded
        uiCef.format = NativeCefMediaFormat::BGRA8_UNORM;
        uiCef.flipVertical = true;
        uiCef.pixelBytes.assign(48u*8u,0u);
        for (std::uint32_t y = 0; y < 8u; ++y)
        {
            for (std::uint32_t x = 0; x < 8u; ++x)
            {
                const std::size_t off = static_cast<std::size_t>(y)*48u + x*4u;
                uiCef.pixelBytes[off + 0] = 50u;  // B
                uiCef.pixelBytes[off + 1] = 200u; // G
                uiCef.pixelBytes[off + 2] = 240u; // R
                uiCef.pixelBytes[off + 3] = 255u; // A
            }
        }
        need(coordinator.enqueueF4cUiWebMediaFrame(uiCef),
            "F4c UI Web/CEF media frame is uploaded natively into F4c asset cache");
        need(!coordinator.enqueueF4cUiWebMediaFrame(uiCef),
            "non-monotonic duplicate F4c UI Web/CEF media frame revision is rejected");
        need(coordinator.f4cUiExecutor() != nullptr && coordinator.f4cPresenter() == nullptr,
            "enqueueF4cUiWebMediaFrame initializes UI asset cache without prematurely binding a SwapChain presenter");
    }

    // 3. Phase 1: StartupAndLoginScreen with null registry, High-DPI 1.5x scale, dark-UI auto-sanitization, and DXGI SwapChain Present
    {
        auto reqLogin = makeBaseF4cRequest(1u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqLogin.dpiScale = 1.5f;
        reqLogin.sessionDependencies.uiColorContract.autoSanitizeDegenerateDarkUiColors = true;
        reqLogin.uiAndToolsPacket.loginAndRecovery.loginScreenActive = true;
        reqLogin.uiAndToolsPacket.loginAndRecovery.worldActive = false;
        reqLogin.uiAndToolsPacket.loginAndRecovery.progressFraction = 0.65f;
        reqLogin.uiAndToolsPacket.loginAndRecovery.loginTitle = "FIREDODO NATIVE F4C LOGIN";

        // Include a degenerate dark-gray UI panel that auto-sanitizes to bright UI contract colors
        NativeUiWidgetContract loginPanel{};
        loginPanel.widgetId = 9002u;
        loginPanel.kind = NativeUiWidgetKind::FloaterWindow;
        loginPanel.useNineSlice = true;
        loginPanel.logicalX = 8.0f;
        loginPanel.logicalY = 8.0f;
        loginPanel.logicalWidth = 52.0f;
        loginPanel.logicalHeight = 24.0f;
        loginPanel.nineSlice.interiorFillColor = {0.01f,0.01f,0.01f,1.0f};
        loginPanel.nineSlice.borderColor = {0.01f,0.01f,0.01f,1.0f};
        loginPanel.labelText = "LOGIN READY";
        reqLogin.uiAndToolsPacket.uiWidgets.push_back(loginPanel);

        const NativeF4cTickReceipt loginRec = coordinator.executeF4cNativeSessionTick(
            static_cast<NativeWorldObjectRegistry*>(nullptr),reqLogin);
        need(loginRec.profileCheck == NativeF4cProfileCheck::AdmittedFullNativeSession,
            "F4c StartupAndLoginScreen admitted with null registry pointer");
        need(loginRec.sanitizedDarkUiColorCount >= 2u,"F4c StartupAndLoginScreen sanitized dark UI colors");
        need(std::abs(loginRec.presentReceipt.m6Receipt.dpiScale - 1.5f) < 1e-4f,
            "F4c StartupAndLoginScreen propagates High-DPI 1.5x scale into M6/M7 presentation");
        need(loginRec.legacyGlSwapBuffersSuppressed && coordinator.shouldSuppressLegacyGlSwapBuffers(),
            "F4c StartupAndLoginScreen suppresses legacy GL swapBuffers");
        need(loginRec.dxgiSwapChainPresentExecuted,"F4c StartupAndLoginScreen executes DXGI SwapChain Present");
        need(loginRec.consumerRetiredStrictlyAfterPresent,"F4c StartupAndLoginScreen retires consumer strictly after Present");
        need(loginRec.uiDarkSurfaceContractVerified && loginRec.maxPresentedUiChannelValue >= 140u,
            "F4c StartupAndLoginScreen presents bright UI on DXGI swapchain");
        need(loginRec.coherentFullSessionFrameVerified,"F4c StartupAndLoginScreen coherent full session frame verified");
    }

    const auto mesh1 = sideMesh(1u,false);
    const auto mesh2 = sideMesh(2u,false);
    auto model1 = identity4(); model1[3] = -.4f; model1[7] = .4f;
    auto model2 = identity4(); model2[3] = .4f;  model2[7] = .4f;

    ViewerWorldDrawIdentityDescriptor desc1{};
    desc1.domain = ViewerWorldDrawDomain::SimpleOpaque;
    desc1.frame = 2u;
    desc1.backendEpoch = testEpoch;
    desc1.ownerUuid = {0x91,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0x9b,0x9c,0x9d,0x9e,0x9f,0xa0};
    desc1.ownerLifetimeCookie = 0xD1001100u;
    desc1.exclusiveOwnerCookie = true;
    desc1.lod = 0u;
    desc1.textureResourceId = 100u;
    desc1.bufferLifetimeCookie = 0xE1001100u;

    ViewerWorldDrawIdentityDescriptor desc2 = desc1;
    desc2.ownerUuid[0] = 0x92;
    desc2.ownerLifetimeCookie = 0xD2002200u;
    desc2.bufferLifetimeCookie = 0xE2002200u;

    Id buf1 = 0,buf2 = 0;
    std::uint64_t rev1 = 0,rev2 = 0;
    WorldObjectRegistryMutationReceipt rec1{},rec2{};
    need(registry.observeViewerPoolDraw(desc1,mesh1.vertices,mesh1.indices,model1,identity4(),nullptr,0.5f,false,buf1,rev1,&rec1) &&
         coordinator.observeRegistryMutation(registry,rec1,2u) &&
         registry.observeViewerPoolDraw(desc2,mesh2.vertices,mesh2.indices,model2,identity4(),nullptr,0.5f,false,buf2,rev2,&rec2) &&
         coordinator.observeRegistryMutation(registry,rec2,2u),
        "F4c world objects observed in registry and forwarded to coordinator");

    const auto templatePkt = packet(2,1,Request{});
    NativeSceneDrawCommand baseDraw = templatePkt.basePacket.sceneDraws.front();
    baseDraw.skinJoints.clear();
    baseDraw.material.rigged = false;
    baseDraw.shader.skinned = false;
    baseDraw.isAvatarBody = false;

    const auto makeF4cWorldSessionRequest = [&](Id frame,Id prev,NativeF4cSessionPhase phase)
    {
        auto req = makeBaseF4cRequest(frame,phase);
        req.worldRequest.mainScenePacket = packet(frame,prev,Request{});
        req.worldRequest.mainScenePacket.basePacket.sceneDraws.clear();
        req.worldRequest.mainScenePacket.basePacket.camera.origin = {0.0f,0.5f,0.0f};
        req.worldRequest.mainScenePacket.basePacket.camera.forward = {0.0f,0.0f,-1.0f};

        NativeSceneDrawCommand dOpaque = baseDraw;
        dOpaque.drawId = 701u;
        dOpaque.vertexBufferId = buf1;
        dOpaque.vertexBufferRevision = rev1;
        dOpaque.firstIndex = 0u;
        dOpaque.indexCount = 3u;
        dOpaque.passStage = NativeScenePassStage::OpaqueWorld;
        dOpaque.material.family = NativeMaterialFamily::SimpleOpaque;
        dOpaque.castsShadow = true;

        NativeSceneDrawCommand dAlpha = baseDraw;
        dAlpha.drawId = 702u;
        dAlpha.vertexBufferId = buf2;
        dAlpha.vertexBufferRevision = rev2;
        dAlpha.firstIndex = 0u;
        dAlpha.indexCount = 3u;
        dAlpha.passStage = NativeScenePassStage::WorldAlphaAfterWater;
        dAlpha.material.family = NativeMaterialFamily::SimpleAlphaBlend;
        dAlpha.renderState.blendMode = NativeBlendMode::AlphaBlend;
        dAlpha.renderState.depthWrite = false;
        dAlpha.castsShadow = false;
        req.worldRequest.mainScenePacket.basePacket.sceneDraws = {dOpaque, dAlpha};

        NativeSceneDrawCommand auxShadowDraw = dOpaque;
        auxShadowDraw.passStage = NativeScenePassStage::ShadowCaster;
        auxShadowDraw.shader.program = NativeShaderProgramKind::ShadowCasterDepth;

        NativeF4bAuxiliarySourceRequest shadowAux{};
        shadowAux.profileKind = NativeCameraProfileKind::ShadowCascade;
        shadowAux.subPassIndex = 0u;
        shadowAux.publishedAssetId = 9401u;
        shadowAux.contentRevision = 1u;
        shadowAux.camera = req.worldRequest.mainScenePacket.basePacket.camera;
        shadowAux.camera.viewport = f4cRenderExt;
        shadowAux.autoPopulateDrawsFromRegistry = false;
        shadowAux.explicitDraws = {auxShadowDraw};
        req.worldRequest.auxiliarySourcePasses = {shadowAux};

        // Populate M6 UI/HUD/Tools packet with RTT preview, 3D gizmo, depth-tested name tag,
        // HUD attachment, minimap, 9-slice floater, CEF media quad, push button, picking queries & 3-mode snapshots
        NativeTemporalMotionDrawCommand worldQuad{};
        worldQuad.entityId = 301u;
        worldQuad.worldMatrix = makeIdentityMatrix4();
        worldQuad.velocityPolicy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming;
        worldQuad.baseHdrColor = {0.65f,0.35f,0.20f,1.0f};
        NativeTemporalMotionVertex v0{},v1{},v2{},v3{};
        v0.position[0] = -1.5f; v0.position[1] = -1.0f; v0.position[2] = 0.5f; v0.normal[2] = -1.0f; v0.color[0] = v0.color[1] = v0.color[2] = v0.color[3] = 1.0f;
        v1.position[0] =  1.5f; v1.position[1] = -1.0f; v1.position[2] = 0.5f; v1.normal[2] = -1.0f; v1.color[0] = v1.color[1] = v1.color[2] = v1.color[3] = 1.0f;
        v2.position[0] =  1.5f; v2.position[1] =  1.0f; v2.position[2] = 0.5f; v2.normal[2] = -1.0f; v2.color[0] = v2.color[1] = v2.color[2] = v2.color[3] = 1.0f;
        v3.position[0] = -1.5f; v3.position[1] =  1.0f; v3.position[2] = 0.5f; v3.normal[2] = -1.0f; v3.color[0] = v3.color[1] = v3.color[2] = v3.color[3] = 1.0f;
        worldQuad.vertices = {v0,v1,v2,v3};
        worldQuad.indices = {0,1,2,0,2,3};
        req.uiAndToolsPacket.worldDraws = {worldQuad};

        NativeRttPreviewPassContract rtt{};
        rtt.kind = NativeRttPreviewKind::AvatarPreview;
        rtt.publishedAssetId = 9501u;
        rtt.publishedRevision = 1u;
        rtt.extent = {32u,32u};
        rtt.clearColor = {0.12f,0.28f,0.75f,1.0f};
        rtt.previewDraws = {worldQuad};
        req.uiAndToolsPacket.rttPreviews = {rtt};

        NativeWorldOverlayDrawContract gizmo{};
        gizmo.objectId = 301u;
        gizmo.gizmoAxisOrSubPartId = 1u;
        gizmo.kind = NativeWorldOverlayPrimitiveKind::TranslateGizmoAxisX;
        gizmo.color = {1.0f,0.85f,0.15f,1.0f};
        gizmo.depthTestAgainstWorld = false;
        gizmo.pickable = true;
        gizmo.vertices = worldQuad.vertices;
        gizmo.indices = worldQuad.indices;
        req.uiAndToolsPacket.worldOverlays = {gizmo};

        NativeWorldNameTagContract tag{};
        tag.entityId = 301u;
        tag.widgetId = 302u;
        tag.worldAnchorPos = {0.0f,0.2f,0.4f};
        tag.logicalWidth = 28.0f;
        tag.logicalHeight = 10.0f;
        tag.nameText = "Avatar";
        tag.badgeColor = {0.15f,0.55f,0.95f,0.90f};
        tag.textColor = {1.0f,1.0f,1.0f,1.0f};
        req.uiAndToolsPacket.worldNameTags = {tag};

        NativeHudAttachmentDraw hud{};
        hud.attachmentId = 601u;
        hud.logicalX = 8.0f;
        hud.logicalY = 48.0f;
        hud.logicalWidth = 24.0f;
        hud.logicalHeight = 16.0f;
        hud.color = {0.18f,0.86f,0.54f,1.0f};
        hud.labelText = "HUD";
        hud.pickable = true;
        req.uiAndToolsPacket.hudAttachments = {hud};

        req.uiAndToolsPacket.minimap.enabled = true;
        req.uiAndToolsPacket.minimap.widgetId = 6601u;
        req.uiAndToolsPacket.minimap.logicalX = 4.0f;
        req.uiAndToolsPacket.minimap.logicalY = 4.0f;
        req.uiAndToolsPacket.minimap.logicalSize = 20.0f;
        req.uiAndToolsPacket.minimap.avatarMarkers.push_back({{6.0f,-4.0f},{0.25f,1.0f,0.35f,1.0f}});

        NativeUiWidgetContract mediaQuad{};
        mediaQuad.widgetId = 4001u;
        mediaQuad.kind = NativeUiWidgetKind::MediaSurfaceQuad;
        mediaQuad.useNineSlice = false;
        mediaQuad.blendMode = NativeUiBlendMode::Opaque;
        mediaQuad.logicalX = 44.0f;
        mediaQuad.logicalY = 8.0f;
        mediaQuad.logicalWidth = 24.0f;
        mediaQuad.logicalHeight = 20.0f;
        mediaQuad.textureAssetId = uiCefAssetId;
        mediaQuad.textureRevision = 1u;
        mediaQuad.pickable = true;

        NativeUiWidgetContract uiBtn{};
        uiBtn.widgetId = 401u;
        uiBtn.subWidgetId = 7u;
        uiBtn.kind = NativeUiWidgetKind::PushButton;
        uiBtn.logicalX = 92.0f;
        uiBtn.logicalY = 48.0f;
        uiBtn.logicalWidth = 28.0f;
        uiBtn.logicalHeight = 16.0f;
        uiBtn.labelText = "OK";
        uiBtn.pickable = true;
        req.uiAndToolsPacket.uiWidgets = {mediaQuad, uiBtn};

        req.uiAndToolsPacket.pickingQueries = {
            {64u, 36u},  // 3D gizmo/world center
            {20u, 56u},  // HUD attachment (601)
            {14u, 14u},  // Minimap (6601)
            {106u, 56u}  // 2D UI PushButton (401 / subWidget 7)
        };

        if (phase == NativeF4cSessionPhase::ActiveWorldSession)
        {
            req.uiAndToolsPacket.requestedSnapshots = {
                NativeSnapshotCaptureMode::WorldOnlyNoUi,
                NativeSnapshotCaptureMode::WorldPlusWorldOverlaysAndHud,
                NativeSnapshotCaptureMode::FullCompositeWithUi
            };
        }
        return req;
    };

    // Stage & publish the 2 F4c world geometry buffers on COPY queue
    std::uint64_t pumpFrame = 600u;
    {
        auto reqStage = makeF4cWorldSessionRequest(2u,1u,NativeF4cSessionPhase::ActiveWorldSession);
        NativeF4cTickReceipt pendingRec{}; HRESULT hrPending = S_OK;
        const auto cPending = coordinator.executeF4cNativeSessionTick(
            registry,reqStage,bridgeAudit,pendingRec,&hrPending);
        need(cPending == NativeF4cProfileCheck::AdmittedFullNativeSession &&
             pendingRec.worldReceipt.continuousTickReceipt.geometryCheck ==
                 NativeContinuousGeometryCheck::PendingCopy &&
             hrPending == DXGI_ERROR_WAS_STILL_DRAWING,
            "first F4c world session tick stages demand-driven COPY geometry and returns PendingCopy");

        const auto start = GetTickCount64();
        while (coordinator.renderer().publishedGeometryRevision(buf1) < rev1 ||
               coordinator.renderer().publishedGeometryRevision(buf2) < rev2)
        {
            ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"F4c non-blocking frame pump succeeds");
            need(GetTickCount64()-start < pendingTimeoutMs,"both F4c world buffers publish within bounded timeout");
            Sleep(1);
        }
    }

    // Create an explicit external Win32 target HWND to verify dynamic DXGI SwapChain rebinding from dummy HWND
    WNDCLASSEXW f4cWc{};
    f4cWc.cbSize = sizeof(WNDCLASSEXW);
    f4cWc.lpfnWndProc = DefWindowProcW;
    f4cWc.hInstance = GetModuleHandleW(nullptr);
    f4cWc.lpszClassName = L"FiredodoF4cTestTargetWindowClass";
    (void)RegisterClassExW(&f4cWc);
    HWND customHwnd = CreateWindowExW(
        0, f4cWc.lpszClassName, L"Firedodo F4c Test Target Window",
        WS_POPUP, 0, 0,
        static_cast<int>(f4cOutputExt.width), static_cast<int>(f4cOutputExt.height),
        nullptr, nullptr, f4cWc.hInstance, nullptr);
    need(customHwnd != nullptr && IsWindow(customHwnd), "create explicit F4c target HWND");

    // 4. Phase 2: ActiveWorldSession (full world + aux + RTT + gizmos + name tags + HUD + UI + media + picking + 3-mode snapshots + SwapChain Present on customHwnd)
    {
        auto reqActive = makeF4cWorldSessionRequest(2u,1u,NativeF4cSessionPhase::ActiveWorldSession);
        reqActive.targetHwnd = customHwnd;
        NativeF4cTickReceipt activeRec{}; HRESULT hrActive = E_FAIL;
        const auto cActive = coordinator.executeF4cNativeSessionTick(
            registry,reqActive,bridgeAudit,activeRec,&hrActive);
        need(cActive == NativeF4cProfileCheck::AdmittedFullNativeSession,"F4c ActiveWorldSession admitted");
        need(hrActive == S_OK,"F4c ActiveWorldSession HRESULT S_OK");
        need(coordinator.f4cPresenter() != nullptr && coordinator.f4cPresenter()->boundHwnd() == customHwnd,
            "F4c ActiveWorldSession dynamically rebinds DXGI SwapChain from dummy HWND to caller targetHwnd");
        need(!activeRec.glWorldOrUiProducerUsed &&
             !activeRec.glToD3d12InputCopyUsed &&
             !activeRec.d3d12ToGlOutputHandoffUsed &&
             activeRec.f4bGlToolExceptionsRetired,
            "F4c ActiveWorldSession retires GL tool exceptions and D3D12->GL output handoffs");
        need(activeRec.legacyGlSwapBuffersSuppressed &&
             activeRec.dxgiSwapChainPresentExecuted &&
             activeRec.consumerRetiredStrictlyAfterPresent,
            "F4c ActiveWorldSession executes exclusive DXGI SwapChain Present and retires consumer strictly after Present");
        need(activeRec.uiDarkSurfaceContractVerified &&
             activeRec.maxPresentedUiChannelValue >= 140u &&
             activeRec.coherentFullSessionFrameVerified,
            "F4c ActiveWorldSession verifies UI color contract and whole-session frame coherence");

        const auto& m6Rec = activeRec.presentReceipt.m6Receipt;
        need(m6Rec.rttPreviewsRendered == 1u &&
             m6Rec.worldOverlayDrawsRecorded == 1u &&
             m6Rec.worldNameTagsRecorded == 1u &&
             m6Rec.hudDrawsRecorded >= 2u &&
             m6Rec.uiDrawsRecorded >= 2u &&
             m6Rec.capturedSnapshots.size() == 3u,
            "F4c ActiveWorldSession verifies native RTT preview, gizmo, name tag, HUD, UI, and 3-mode snapshots");
        need(m6Rec.pickingResults.size() == 4u &&
             m6Rec.pickingResults[0].domain == NativePickedDomain::WorldGizmoOrOverlay &&
             m6Rec.pickingResults[0].primaryId == 301u &&
             m6Rec.pickingResults[1].domain == NativePickedDomain::HudAttachment &&
             m6Rec.pickingResults[1].primaryId == 601u &&
             m6Rec.pickingResults[2].domain == NativePickedDomain::HudAttachment &&
             m6Rec.pickingResults[2].primaryId == 6601u &&
             m6Rec.pickingResults[3].domain == NativePickedDomain::UiWidget &&
             m6Rec.pickingResults[3].primaryId == 401u &&
             m6Rec.pickingResults[3].subPartId == 7u,
            "F4c ActiveWorldSession verifies 1x1 GPU picking across gizmo, HUD, minimap, and 2D UI");
    }

    // 5. Phase 3: RegionCrossingInWorld (CameraCut temporal reset + skipped unchanged shadow aux pass + RTT slot recreation + HDR10 R10G10B10A2_UNORM SwapChain Present & readback)
    {
        auto reqCross = makeF4cWorldSessionRequest(3u,2u,NativeF4cSessionPhase::RegionCrossingInWorld);
        reqCross.targetHwnd = customHwnd;
        reqCross.swapChainOutputMode = NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020;
        reqCross.uiAndToolsPacket.rttPreviews[0].publishedRevision = 2u;
        reqCross.uiAndToolsPacket.rttPreviews[0].clearColor = {0.22f,0.38f,0.65f,1.0f};
        NativeF4cTickReceipt crossRec{}; HRESULT hrCross = E_FAIL;
        const auto cCross = coordinator.executeF4cNativeSessionTick(
            registry,reqCross,bridgeAudit,crossRec,&hrCross);
        need(cCross == NativeF4cProfileCheck::AdmittedFullNativeSession && hrCross == S_OK &&
             crossRec.worldReceipt.temporalResolveReceipt.resetReason == Reset::CameraCut &&
             crossRec.worldReceipt.cpuBreakdown.skippedUnchangedShadowPasses == 1u &&
             crossRec.presentReceipt.backBufferFormat == DXGI_FORMAT_R10G10B10A2_UNORM &&
             crossRec.dxgiSwapChainPresentExecuted &&
             crossRec.legacyGlSwapBuffersSuppressed &&
             crossRec.consumerRetiredStrictlyAfterPresent &&
             crossRec.uiDarkSurfaceContractVerified &&
             crossRec.maxPresentedUiChannelValue >= 140u &&
             crossRec.coherentFullSessionFrameVerified,
            "F4c RegionCrossingInWorld applies CameraCut temporal reset, reuses unchanged shadow pass, recreates RTT slot, and presents/verifies HDR10 R10G10B10A2_UNORM on DXGI SwapChain");
    }

    // 6. Phase 4: SessionShutdownDrain & clean non-blocking coordinator close
    {
        auto reqDrain = makeBaseF4cRequest(4u,NativeF4cSessionPhase::SessionShutdownDrain);
        NativeF4cTickReceipt drainRec{}; HRESULT hrDrain = E_FAIL;
        const auto cDrain = coordinator.executeF4cNativeSessionTick(
            registry,reqDrain,bridgeAudit,drainRec,&hrDrain);
        need(cDrain == NativeF4cProfileCheck::AdmittedFullNativeSession && hrDrain == S_OK &&
             coordinator.f4cPresenter() == nullptr &&
             coordinator.f4cUiExecutor() == nullptr &&
             drainRec.sessionTelemetry.admittedF4cFrames == 4u &&
             drainRec.sessionTelemetry.rejectedF4cFrames == 4u &&
             drainRec.sessionTelemetry.glToD3d12InputCopiesOnAdmittedF4c == 0u &&
             drainRec.sessionTelemetry.d3d12ToGlOutputHandoffsOnAdmittedF4c == 0u &&
             drainRec.sessionTelemetry.activeF4bGlToolExceptionsOnAdmittedF4c == 0u &&
             drainRec.sessionTelemetry.dxgiSwapChainPresentsExecuted == 3u &&
             drainRec.sessionTelemetry.shutdownDrainOperationsCompleted == 1u,
            "F4c SessionShutdownDrain drains presenter and releases UI/SwapChain executors cleanly");
    }
    if (customHwnd)
    {
        DestroyWindow(customHwnd);
        customHwnd = nullptr;
    }

    for (unsigned n = 0; n < NativeContinuousWorldRenderer::kMaxInFlightFrames; ++n)
        ok(coordinator.renderer().waitForSlotRetiredBounded(n,5000),"drain F4c coordinator slot");
    Com<ID3D12Fence> f4cFence;
    ok(state.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&f4cFence)),"create F4c drain fence");
    ok(coordinator.renderer().commandQueue()->Signal(f4cFence.Get(),1u),"signal F4c drain fence");
    const auto drainStart = GetTickCount64();
    while (f4cFence->GetCompletedValue() < 1u)
    {
        need(GetTickCount64()-drainStart < pendingTimeoutMs,"F4c queue drains in bounded time");
        Sleep(1);
    }
    ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"final F4c non-blocking pump before close");
    need(coordinator.closeNonBlocking() == S_OK && !coordinator.valid(),
        "F4c bridge coordinator closes cleanly after GPU retirement");

    return "{\"name\":\"f4c_full_native_ui_tools_and_swapchain_session\",\"completed\":true,"
           "\"admitted_f4c_frames\":4,\"rejected_f4c_frames\":4,"
           "\"gl_to_d3d12_input_copies_on_admitted_f4c\":0,"
           "\"d3d12_to_gl_output_handoffs_on_admitted_f4c\":0,"
           "\"active_f4b_gl_tool_exceptions_on_admitted_f4c\":0,"
           "\"dxgi_swapchain_presents_executed\":3,"
           "\"ui_web_media_frames_uploaded\":1,"
           "\"gpu_picking_queries_verified\":4,"
           "\"snapshots_captured\":3,"
           "\"ui_dark_surface_contract_verified\":true,\"close_completed\":true}";
}

std::string f8WindowsBackendSelectionCompatibilityAndReleaseProfile(GeometryState& state)
{
    static constexpr Extent f8RenderExt{imageWidth,imageHeight};
    static constexpr Extent f8OutputExt{128u,72u};

    // 1. Pre-GPU Startup Override Priority: CLI flag > FIREDODO_RENDER_BACKEND env var > saved preference
    {
        const auto noOverride = parseNativeF8PreGpuStartupOverride(
            {}, "", NativeF8BackendModePreference::D3D12);
        need(!noOverride.hasOverride &&
             noOverride.source == NativeF8StartupOverrideSource::None &&
             noOverride.effectivePreference == NativeF8BackendModePreference::D3D12,
            "parseNativeF8PreGpuStartupOverride preserves saved user preference when no CLI or env override is present");

        const auto envOverride = parseNativeF8PreGpuStartupOverride(
            {"--unrelated-arg"}, "opengl", NativeF8BackendModePreference::D3D12);
        need(envOverride.hasOverride &&
             envOverride.source == NativeF8StartupOverrideSource::EnvironmentVariable &&
             envOverride.effectivePreference == NativeF8BackendModePreference::OpenGL,
            "FIREDODO_RENDER_BACKEND=opengl overrides saved D3D12 preference");

        const auto cliOverridesEnv = parseNativeF8PreGpuStartupOverride(
            {"--firedodo-backend=d3d12"}, "opengl", NativeF8BackendModePreference::OpenGL);
        need(cliOverridesEnv.hasOverride &&
             cliOverridesEnv.source == NativeF8StartupOverrideSource::CommandLineFlag &&
             cliOverridesEnv.effectivePreference == NativeF8BackendModePreference::D3D12,
            "--firedodo-backend=d3d12 CLI flag overrides FIREDODO_RENDER_BACKEND=opengl and saved OpenGL preference");

        const auto safeModeFlag = parseNativeF8PreGpuStartupOverride(
            {"--firedodo-backend", "d3d12", "--safe-mode-opengl"}, "d3d12",
            NativeF8BackendModePreference::D3D12);
        need(safeModeFlag.hasOverride &&
             safeModeFlag.source == NativeF8StartupOverrideSource::CommandLineFlag &&
             safeModeFlag.effectivePreference == NativeF8BackendModePreference::OpenGL,
            "--safe-mode-opengl CLI flag forces OpenGL compatibility mode before GPU initialization");

        const auto quotedCliOverride = parseNativeF8PreGpuStartupOverride(
            {"--firedodo-backend=\"opengl\""}, "'d3d12'",
            NativeF8BackendModePreference::D3D12);
        need(quotedCliOverride.hasOverride &&
             quotedCliOverride.source == NativeF8StartupOverrideSource::CommandLineFlag &&
             quotedCliOverride.effectivePreference == NativeF8BackendModePreference::OpenGL,
            "parseNativeF8PreGpuStartupOverride strips surrounding quotes from CLI flag and env override tokens");
    }

    // 2. Vendor-agnostic Modern D3D12 Base Adapter predicate & Windows Support Tiers (NVIDIA, AMD 0x1002, Intel 0x8086, Legacy/WARP)
    {
        const AdapterIdentity luidA{0x11112222u, 3};
        const AdapterIdentity luidB{0x33334444u, -5};
        need(eligibleAdapter(nvidiaVendorId,false,luidA) &&
             !eligibleAdapter(amdVendorId,false,luidA) &&
             !eligibleAdapter(intelVendorId,false,luidA),
            "eligibleAdapter remains strictly NVIDIA-only for NGX transport");
        need(eligibleModernD3d12BaseAdapter(nvidiaVendorId,false,luidA) &&
             eligibleModernD3d12BaseAdapter(amdVendorId,false,luidA) &&
             eligibleModernD3d12BaseAdapter(intelVendorId,false,luidA) &&
             !eligibleModernD3d12BaseAdapter(nvidiaVendorId,true,luidA) &&
             !eligibleModernD3d12BaseAdapter(microsoftBasicRenderDriverVendorId,false,luidA) &&
             !eligibleModernD3d12BaseAdapter(0u,false,luidA) &&
             eligibleModernD3d12BaseAdapter(amdVendorId,false,luidA,&luidA) &&
             !eligibleModernD3d12BaseAdapter(amdVendorId,false,luidA,&luidB),
            "eligibleModernD3d12BaseAdapter accepts NVIDIA, AMD (0x1002), and Intel (0x8086) hardware adapters and rejects software/WARP or mismatched LUIDs");

        NativeF8HardwareCapabilityInput nvCap{};
        nvCap.vendorId = nvidiaVendorId;
        nvCap.adapterDescription = "NVIDIA GeForce RTX 4080";
        nvCap.ngxDlssSupportedAndVerified = true;
        nvCap.dlssEnabledByUser = true;
        need(classifyNativeF8WindowsSupportTier(nvCap) == NativeF8WindowsSupportTier::ExtendedD3D12WithDlss,
            "NVIDIA RTX with verified NGX DLSS classifies as ExtendedD3D12WithDlss");

        NativeF8HardwareCapabilityInput amdCap{};
        amdCap.vendorId = amdVendorId;
        amdCap.adapterDescription = "AMD Radeon RX 7900 XTX";
        amdCap.ngxDlssSupportedAndVerified = false;
        amdCap.dlssEnabledByUser = false;
        need(classifyNativeF8WindowsSupportTier(amdCap) == NativeF8WindowsSupportTier::ModernBaseD3D12,
            "AMD Radeon D3D12 hardware classifies as ModernBaseD3D12 without requiring vendor-specific upscaling");

        NativeF8HardwareCapabilityInput intelCap{};
        intelCap.vendorId = intelVendorId;
        intelCap.adapterDescription = "Intel Arc / Iris Xe Graphics";
        intelCap.dedicatedVramBytes = 512ull * 1024ull * 1024ull;
        intelCap.sharedSystemMemoryBytes = 8192ull * 1024ull * 1024ull;
        intelCap.integratedUmaAdapter = true;
        intelCap.ngxDlssSupportedAndVerified = false;
        intelCap.dlssEnabledByUser = false;
        need(classifyNativeF8WindowsSupportTier(intelCap) == NativeF8WindowsSupportTier::ModernBaseD3D12,
            "Intel UMA D3D12 hardware with sufficient shared memory classifies as ModernBaseD3D12");

        NativeF8HardwareCapabilityInput overflowUmaCap = intelCap;
        overflowUmaCap.dedicatedVramBytes = 256ull * 1024ull * 1024ull;
        overflowUmaCap.sharedSystemMemoryBytes = ~0ull - (128ull * 1024ull * 1024ull);
        need(overflowUmaCap.meetsModernBaseD3d12Requirements() &&
             classifyNativeF8WindowsSupportTier(overflowUmaCap) == NativeF8WindowsSupportTier::ModernBaseD3D12,
            "UMA memory requirement check in meetsModernBaseD3d12Requirements is overflow-safe");

        NativeF8HardwareCapabilityInput legacyGlCap{};
        legacyGlCap.vendorId = intelVendorId;
        legacyGlCap.d3dFeatureLevel = 0xA000u; // Below 11_0
        legacyGlCap.shaderModelMajor = 4u;
        legacyGlCap.openGlMinimumSupported = true;
        need(classifyNativeF8WindowsSupportTier(legacyGlCap) == NativeF8WindowsSupportTier::CompatibilityOpenGL,
            "Hardware below Modern Base D3D12 with valid OpenGL support classifies as CompatibilityOpenGL");

        NativeF8HardwareCapabilityInput unsupportedCap = legacyGlCap;
        unsupportedCap.openGlMinimumSupported = false;
        need(classifyNativeF8WindowsSupportTier(unsupportedCap) == NativeF8WindowsSupportTier::UnsupportedHardware,
            "Hardware meeting neither Modern Base D3D12 nor minimum OpenGL classifies as UnsupportedHardware");
    }

    // 3. Automatic Mode Before vs. After Release Criteria Certification & Startup Crash Sentinel Discipline
    {
        NativeF8HardwareCapabilityInput amdCap{};
        amdCap.vendorId = amdVendorId;
        amdCap.adapterDescription = "AMD Radeon RX 7900 XTX";
        amdCap.ngxDlssSupportedAndVerified = false;
        amdCap.dlssEnabledByUser = false;
        NativeF8StartupCrashSentinel cleanSentinel{};

        const auto stage1Auto = evaluateNativeF8BackendResolution(
            NativeF8BackendModePreference::Automatic, {}, "", amdCap, cleanSentinel,
            false /* releaseCriteriaCertified == false */);
        need(stage1Auto.resolvedBackend == NativeF8ResolvedBackend::CompatibilityOpenGL &&
             stage1Auto.selectionReason == NativeF8SelectionReason::AutomaticHoldbackControlledOptInToOpenGL &&
             !stage1Auto.legacyGlSwapBuffersSuppressed,
            "Automatic mode selects CompatibilityOpenGL before Windows release criteria certification (Stage 1 controlled opt-in)");

        const auto stage1ExplicitD3d12 = evaluateNativeF8BackendResolution(
            NativeF8BackendModePreference::D3D12, {}, "", amdCap, cleanSentinel,
            false /* releaseCriteriaCertified == false */);
        need(stage1ExplicitD3d12.resolvedBackend == NativeF8ResolvedBackend::NativeD3D12 &&
             stage1ExplicitD3d12.selectionReason == NativeF8SelectionReason::ExplicitUserSelectedD3D12 &&
             stage1ExplicitD3d12.effectiveUpscaleMode == NativeUpscaleMode::NativeTemporalUpscale &&
             stage1ExplicitD3d12.legacyGlSwapBuffersSuppressed,
            "Explicit D3D12 preference activates NativeD3D12 even during Stage 1 controlled opt-in");

        const auto stage2AutoAmd = evaluateNativeF8BackendResolution(
            NativeF8BackendModePreference::Automatic, {}, "", amdCap, cleanSentinel,
            true /* releaseCriteriaCertified == true */);
        need(stage2AutoAmd.resolvedBackend == NativeF8ResolvedBackend::NativeD3D12 &&
             stage2AutoAmd.selectionReason == NativeF8SelectionReason::AutomaticSelectedDefaultD3D12 &&
             stage2AutoAmd.supportTier == NativeF8WindowsSupportTier::ModernBaseD3D12 &&
             stage2AutoAmd.effectiveUpscaleMode == NativeUpscaleMode::NativeTemporalUpscale &&
             stage2AutoAmd.legacyGlSwapBuffersSuppressed,
            "Automatic mode selects NativeD3D12 with NativeTemporalUpscale on AMD ModernBaseD3D12 once release criteria are certified");

        // Single unclean exit (1 crash) must NEVER trigger safe mode or downgrade saved preference
        NativeF8StartupCrashSentinel crashSentinel{};
        crashSentinel.recordD3d12StartupBegin();
        crashSentinel.recordSimulatedUncleanD3d12Exit();
        need(crashSentinel.consecutiveUncleanD3d12Startups == 1u &&
             !crashSentinel.shouldTriggerCompatibilitySafeMode() &&
             !crashSentinel.safeModeOfferTriggered &&
             !crashSentinel.permanentPreferenceDowngraded,
            "single unclean D3D12 exit (1 crash) does not trigger compatibility safe mode or permanently downgrade preference");

        const auto afterOneCrash = evaluateNativeF8BackendResolution(
            NativeF8BackendModePreference::Automatic, {}, "", amdCap, crashSentinel, true);
        need(afterOneCrash.resolvedBackend == NativeF8ResolvedBackend::NativeD3D12 &&
             afterOneCrash.savedUserPreference == NativeF8BackendModePreference::Automatic,
            "after a single crash, Automatic still resolves to NativeD3D12 and preserves saved preference");

        // Second consecutive startup crash (>= 2) triggers CompatibilityOpenGL safe mode while preserving saved preference
        crashSentinel.recordD3d12StartupBegin();
        crashSentinel.recordSimulatedUncleanD3d12Exit();
        need(crashSentinel.consecutiveUncleanD3d12Startups == 2u &&
             crashSentinel.shouldTriggerCompatibilitySafeMode() &&
             crashSentinel.safeModeOfferTriggered &&
             !crashSentinel.permanentPreferenceDowngraded,
            "two consecutive startup crashes trigger CompatibilityOpenGL safe mode without permanently downgrading user preference");

        const auto afterTwoCrashes = evaluateNativeF8BackendResolution(
            NativeF8BackendModePreference::D3D12, {}, "", amdCap, crashSentinel, true);
        need(afterTwoCrashes.resolvedBackend == NativeF8ResolvedBackend::CompatibilityOpenGL &&
             afterTwoCrashes.selectionReason == NativeF8SelectionReason::RepeatedStartupCrashSafeModeOpenGL &&
             afterTwoCrashes.overrideSource == NativeF8StartupOverrideSource::CrashSentinelSafeMode &&
             afterTwoCrashes.savedUserPreference == NativeF8BackendModePreference::D3D12,
            "repeated startup crashes select CompatibilityOpenGL safe mode while keeping saved D3D12 preference intact");

        const auto afterTwoCrashesWithAutoCli = evaluateNativeF8BackendResolution(
            NativeF8BackendModePreference::Automatic, {"--firedodo-backend=auto"}, "", amdCap, crashSentinel, true);
        need(afterTwoCrashesWithAutoCli.resolvedBackend == NativeF8ResolvedBackend::CompatibilityOpenGL &&
             afterTwoCrashesWithAutoCli.selectionReason == NativeF8SelectionReason::RepeatedStartupCrashSafeModeOpenGL &&
             afterTwoCrashesWithAutoCli.overrideSource == NativeF8StartupOverrideSource::CrashSentinelSafeMode,
            "--firedodo-backend=auto does not bypass crash sentinel safe mode when >= 2 consecutive startup crashes occurred");

        const auto afterTwoCrashesWithForcedD3d12Cli = evaluateNativeF8BackendResolution(
            NativeF8BackendModePreference::Automatic, {"--firedodo-backend=d3d12"}, "", amdCap, crashSentinel, true);
        need(afterTwoCrashesWithForcedD3d12Cli.resolvedBackend == NativeF8ResolvedBackend::NativeD3D12 &&
             afterTwoCrashesWithForcedD3d12Cli.selectionReason == NativeF8SelectionReason::StartupOverrideForcedD3D12 &&
             afterTwoCrashesWithForcedD3d12Cli.overrideSource == NativeF8StartupOverrideSource::CommandLineFlag,
            "explicit --firedodo-backend=d3d12 CLI override intentionally bypasses crash sentinel safe mode for diagnostics");

        crashSentinel.recordD3d12CleanShutdown();
        need(crashSentinel.consecutiveUncleanD3d12Startups == 0u &&
             !crashSentinel.shouldTriggerCompatibilitySafeMode() &&
             crashSentinel.totalCleanD3d12Shutdowns == 1u,
            "clean D3D12 shutdown resets consecutive startup crash counter");
    }

    // 4. Upgrade Settings Migration & Release Hygiene Policy
    std::uint32_t scrubbedOneShotFlags = 0u;
    std::uint32_t invalidatedStalePsos = 0u;
    {
        NativeF8UpgradeMigrationState migState{};
        migState.persistedUserBackendPreference = NativeF8BackendModePreference::D3D12;
        migState.previousHeaderAbi = 700111222333ull;
        migState.currentHeaderAbi = 808264536486794744ull;
        migState.currentDriverVersionHash = 0x55AA1234u;
        migState.diagnosticOneShotFlags = {
            {"RenderExperimentalD3D12SimpleOnce", true},
            {"RenderExperimentalD3D12GrassOnce", true},
            {"RenderExperimentalD3D12CloudOnce", false}
        };
        migState.cachedPsoEntries = {
            {"SimpleOpaquePso", 700111222333ull, 0x55AA1234u}, // Stale HeaderABI
            {"PbrOpaquePso", 808264536486794744ull, 0x11111111u}, // Stale driver hash
            {"WaterSurfacePso", 808264536486794744ull, 0x55AA1234u} // Valid
        };

        const NativeF8UpgradeMigrationReceipt migRec =
            applyNativeF8UpgradeSettingsMigration(migState);
        scrubbedOneShotFlags = migRec.scrubbedDiagnosticOneShotFlags;
        invalidatedStalePsos = migRec.invalidatedStalePsoEntries;
        need(migRec.migrationClean &&
             migRec.explicitUserPreferencePreserved &&
             migRec.preservedBackendPreference == NativeF8BackendModePreference::D3D12 &&
             migState.persistedUserBackendPreference == NativeF8BackendModePreference::D3D12 &&
             migRec.scrubbedDiagnosticOneShotFlags == 2u &&
             migRec.remainingArmedDiagnosticFlags == 0u &&
             migRec.invalidatedStalePsoEntries == 2u &&
             migRec.retainedValidPsoEntries == 1u &&
             migState.cachedPsoEntries.size() == 1u &&
             migState.cachedPsoEntries[0].pipelineKey == "WaterSurfacePso",
            "applyNativeF8UpgradeSettingsMigration preserves explicit user backend choice, scrubs armed *Once flags, and invalidates stale HeaderABI/driver PSO cache entries");
    }

    // 5. End-to-End GPU Execution of F8 Normal Session, Hygiene Rejections, Startup Fallback, Fenced Runtime Switch & Round-Trip
    NativeWorldObjectRegistry registry{64u,128u,8000u};
    NativeContinuousWorldBridgeCoordinator coordinator{};
    NativeContinuousWorldBridgeConfig cfg{};
    cfg.updateBudget.allowBoundedOldestSlotWait = true;
    cfg.updateBudget.maxAuxiliaryPassesPerTick = 4u;
    cfg.enableCopyQueueGeometry = true;
    cfg.copyGeometry = geometryConfig();
    cfg.copyGeometry.cache.copy.slotCount = 4;
    cfg.copyGeometry.maxJobsPerFrame = 4u;
    cfg.residencyPolicy = WorldDrawResidencyPolicy::KeepPublishedUntilReady;
    ok(coordinator.initialize(state.device.Get(),testEpoch,cfg),"initialize F8 bridge coordinator");
    coordinator.renderer().setPacingMode(NativeContinuousPacingMode::DiagnosticValidationReadback);
    coordinator.renderer().seedWorldAssets({white()},{});

    // Disable F4a/F4b/F4c initially to verify F8 normal session automatically activates them when resolving to NativeD3D12
    coordinator.setF4aWorldProfileEnabled(false);
    coordinator.setF4bFullWorldProfileEnabled(false);
    coordinator.setF4cNativeSessionProfileEnabled(false);
    need(coordinator.isF8WindowsReleaseProfileEnabled(),"F8 Windows release profile enabled by default");

    const auto mesh1 = sideMesh(1u,false);
    auto model1 = identity4(); model1[3] = -.35f; model1[7] = .35f;
    ViewerWorldDrawIdentityDescriptor desc1{};
    desc1.domain = ViewerWorldDrawDomain::SimpleOpaque;
    desc1.frame = 1u;
    desc1.backendEpoch = testEpoch;
    desc1.ownerUuid = {0xa1,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0xac,0xad,0xae,0xaf,0xb0};
    desc1.ownerLifetimeCookie = 0xF8001100u;
    desc1.exclusiveOwnerCookie = true;
    desc1.lod = 0u;
    desc1.textureResourceId = 100u;
    desc1.bufferLifetimeCookie = 0xF8002200u;

    Id buf1 = 0;
    std::uint64_t rev1 = 0;
    WorldObjectRegistryMutationReceipt rec1{};
    need(registry.observeViewerPoolDraw(desc1,mesh1.vertices,mesh1.indices,model1,identity4(),nullptr,0.5f,false,buf1,rev1,&rec1) &&
         coordinator.observeRegistryMutation(registry,rec1,1u),
        "F8 world object observed in registry and forwarded to coordinator");

    const auto templatePkt = packet(1,0,Request{});
    NativeSceneDrawCommand baseDraw = templatePkt.basePacket.sceneDraws.front();
    baseDraw.skinJoints.clear();
    baseDraw.material.rigged = false;
    baseDraw.shader.skinned = false;
    baseDraw.isAvatarBody = false;

    const auto makeF8Request = [&](Id frame,Id prev,NativeF4cSessionPhase phase)
    {
        NativeF8ExecutionRequest req{};
        req.frameNumber = frame;
        req.deviceEpoch = testEpoch;
        req.preference = NativeF8BackendModePreference::Automatic;
        req.releaseCriteriaCertified = true;
        req.hardwareCapability.vendorId = nvidiaVendorId;
        req.hardwareCapability.adapterDescription = "NVIDIA GeForce RTX 4080";
        req.hardwareCapability.ngxDlssSupportedAndVerified = true;
        req.hardwareCapability.dlssEnabledByUser = true;

        req.f4cRequest.frameNumber = frame;
        req.f4cRequest.deviceEpoch = testEpoch;
        req.f4cRequest.renderExtent = f8RenderExt;
        req.f4cRequest.outputExtent = f8OutputExt;
        req.f4cRequest.dpiScale = 1.0f;
        req.f4cRequest.enablePresentedBackbufferReadback = true;
        req.f4cRequest.sessionDependencies.sessionPhase = phase;
        req.f4cRequest.sessionDependencies.activePresenter = Presenter::Native;
        req.f4cRequest.sessionDependencies.legacyGlSwapBuffersSuppressed = true;
        req.f4cRequest.sessionDependencies.dxgiSwapChainBound = true;

        NativeUiWidgetContract panel{};
        panel.widgetId = 9801u;
        panel.kind = NativeUiWidgetKind::FloaterWindow;
        panel.useNineSlice = true;
        panel.logicalX = 10.0f;
        panel.logicalY = 10.0f;
        panel.logicalWidth = 48.0f;
        panel.logicalHeight = 24.0f;
        panel.labelText = "F8 NATIVE";
        req.f4cRequest.uiAndToolsPacket.uiWidgets = {panel};

        if (phase == NativeF4cSessionPhase::ActiveWorldSession ||
            phase == NativeF4cSessionPhase::RegionCrossingInWorld)
        {
            req.f4cRequest.worldRequest.mainScenePacket = packet(frame,prev,Request{});
            req.f4cRequest.worldRequest.mainScenePacket.basePacket.sceneDraws.clear();
            req.f4cRequest.worldRequest.mainScenePacket.basePacket.camera.origin = {0.0f,0.5f,0.0f};
            req.f4cRequest.worldRequest.mainScenePacket.basePacket.camera.forward = {0.0f,0.0f,-1.0f};

            NativeSceneDrawCommand dOpaque = baseDraw;
            dOpaque.drawId = 801u;
            dOpaque.vertexBufferId = buf1;
            dOpaque.vertexBufferRevision = rev1;
            dOpaque.firstIndex = 0u;
            dOpaque.indexCount = 3u;
            dOpaque.passStage = NativeScenePassStage::OpaqueWorld;
            dOpaque.material.family = NativeMaterialFamily::SimpleOpaque;
            dOpaque.castsShadow = true;
            req.f4cRequest.worldRequest.mainScenePacket.basePacket.sceneDraws = {dOpaque};
        }
        return req;
    };

    NativeGlAuditTracker bridgeAudit;

    // 5a. Reject normal-mode ticks when diagnostic *Once flags or heavy validation layers are active
    {
        auto reqOneShot = makeF8Request(1u,0u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqOneShot.hygieneContract.armedDiagnosticOneShotCount = 1u;
        NativeF8TickReceipt recOneShot{};
        const auto cOneShot = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqOneShot,bridgeAudit,recOneShot);
        need(cOneShot == NativeF8ProfileCheck::RejectedDiagnosticOneShotOrHeavyValidationInNormalMode &&
             !recOneShot.hygieneVerifiedClean,
            "F8 rejects normal-mode tick when diagnostic *Once flag is armed");

        auto reqHeavyVal = makeF8Request(1u,0u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqHeavyVal.hygieneContract.heavyValidationLayerActiveInPerfMode = true;
        NativeF8TickReceipt recHeavyVal{};
        const auto cHeavyVal = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqHeavyVal,bridgeAudit,recHeavyVal);
        need(cHeavyVal == NativeF8ProfileCheck::RejectedDiagnosticOneShotOrHeavyValidationInNormalMode,
            "F8 rejects normal-mode tick when heavy validation layer is active in perf measurement mode");
    }

    // 5b. Stage 1 Controlled Opt-In, Coordinator Preference Propagation, Startup D3D12 Init Failure Fallback & Crash Sentinel Safe Mode
    {
        auto reqStage1 = makeF8Request(1u,0u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqStage1.releaseCriteriaCertified = false;
        NativeF8TickReceipt recStage1{};
        const auto cStage1 = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqStage1,bridgeAudit,recStage1);
        need(cStage1 == NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession &&
             recStage1.resolution.selectionReason == NativeF8SelectionReason::AutomaticHoldbackControlledOptInToOpenGL &&
             recStage1.openGlCompatibilityActive &&
             !recStage1.legacyGlSwapBuffersSuppressed &&
             !coordinator.shouldSuppressLegacyGlSwapBuffers() &&
             recStage1.zeroLeakedNativeResourcesOnOpenGlFallback &&
             recStage1.coherentNormalSessionVerified,
            "F8 Stage 1 Automatic holdback admits CompatibilityOpenGL with legacy GL swapBuffers permitted");

        coordinator.setF8BackendModePreference(NativeF8BackendModePreference::OpenGL);
        auto reqSavedOpenGl = makeF8Request(1u,0u,NativeF4cSessionPhase::StartupAndLoginScreen);
        NativeF8TickReceipt recSavedOpenGl{};
        const auto cSavedOpenGl = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqSavedOpenGl,bridgeAudit,recSavedOpenGl);
        coordinator.setF8BackendModePreference(NativeF8BackendModePreference::Automatic);
        need(cSavedOpenGl == NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession &&
             recSavedOpenGl.resolution.selectionReason == NativeF8SelectionReason::ExplicitUserSelectedOpenGL &&
             recSavedOpenGl.resolution.savedUserPreference == NativeF8BackendModePreference::OpenGL &&
             !recSavedOpenGl.legacyGlSwapBuffersSuppressed &&
             recSavedOpenGl.zeroLeakedNativeResourcesOnOpenGlFallback,
            "coordinator.setF8BackendModePreference(OpenGL) governs executeF8WindowsReleaseSessionTick when request preference is Automatic");

        coordinator.setF8BackendModePreference(NativeF8BackendModePreference::D3D12);
        auto reqInitFail = makeF8Request(1u,0u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqInitFail.simulateStartupD3d12InitFailure = true;
        NativeF8TickReceipt recInitFail{};
        const auto cInitFail = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqInitFail,bridgeAudit,recInitFail);
        coordinator.setF8BackendModePreference(NativeF8BackendModePreference::Automatic);
        need(cInitFail == NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession &&
             recInitFail.resolution.selectionReason == NativeF8SelectionReason::StartupD3D12InitFailedFallbackToOpenGL &&
             recInitFail.resolution.explicitD3d12RequestFailedWithActionableGuidance &&
             !recInitFail.legacyGlSwapBuffersSuppressed &&
             !coordinator.shouldSuppressLegacyGlSwapBuffers() &&
             recInitFail.zeroLeakedNativeResourcesOnOpenGlFallback,
            "F8 startup D3D12 init failure cleanly falls back to CompatibilityOpenGL with actionable guidance and zero leaked resources");

        auto reqCrashSafe = makeF8Request(1u,0u,NativeF4cSessionPhase::StartupAndLoginScreen);
        reqCrashSafe.crashSentinel.recordD3d12StartupBegin();
        reqCrashSafe.crashSentinel.recordSimulatedUncleanD3d12Exit();
        reqCrashSafe.crashSentinel.recordD3d12StartupBegin();
        reqCrashSafe.crashSentinel.recordSimulatedUncleanD3d12Exit();
        NativeF8TickReceipt recCrashSafe{};
        const auto cCrashSafe = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqCrashSafe,bridgeAudit,recCrashSafe);
        need(cCrashSafe == NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession &&
             recCrashSafe.resolution.selectionReason == NativeF8SelectionReason::RepeatedStartupCrashSafeModeOpenGL &&
             recCrashSafe.resolution.overrideSource == NativeF8StartupOverrideSource::CrashSentinelSafeMode &&
             recCrashSafe.resolution.savedUserPreference == NativeF8BackendModePreference::Automatic &&
             !recCrashSafe.legacyGlSwapBuffersSuppressed &&
             recCrashSafe.zeroLeakedNativeResourcesOnOpenGlFallback,
            "F8 repeated startup crash sentinel activates CompatibilityOpenGL safe mode while preserving saved preference");
    }

    // 5c. AdmittedD3D12NormalSession Tick 1: NVIDIA ExtendedD3D12WithDlss on StartupAndLoginScreen
    {
        auto reqNvLogin = makeF8Request(1u,0u,NativeF4cSessionPhase::StartupAndLoginScreen);
        const NativeF8TickReceipt recNvLogin = coordinator.executeF8WindowsReleaseSessionTick(
            static_cast<NativeWorldObjectRegistry*>(nullptr),reqNvLogin);
        need(recNvLogin.profileCheck == NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
             recNvLogin.resolution.resolvedBackend == NativeF8ResolvedBackend::NativeD3D12 &&
             recNvLogin.resolution.supportTier == NativeF8WindowsSupportTier::ExtendedD3D12WithDlss &&
             recNvLogin.resolution.selectionReason == NativeF8SelectionReason::AutomaticSelectedDefaultD3D12 &&
             recNvLogin.resolution.effectiveUpscaleMode == NativeUpscaleMode::DlssSuperResolution &&
             recNvLogin.dxgiSwapChainPresentExecuted &&
             recNvLogin.legacyGlSwapBuffersSuppressed &&
             coordinator.shouldSuppressLegacyGlSwapBuffers() &&
             recNvLogin.coherentNormalSessionVerified,
            "F8 NVIDIA ExtendedD3D12WithDlss StartupAndLoginScreen presents on DXGI SwapChain and suppresses GL swapBuffers");
    }

    // 5d. Stage & publish world geometry, then execute AdmittedD3D12NormalSession Tick 2 on simulated AMD (0x1002) ModernBaseD3D12 with NativeTemporalUpscale
    std::uint64_t pumpFrame = 800u;
    {
        auto reqAmdWorld = makeF8Request(2u,1u,NativeF4cSessionPhase::ActiveWorldSession);
        reqAmdWorld.hardwareCapability.vendorId = amdVendorId;
        reqAmdWorld.hardwareCapability.adapterDescription = "AMD Radeon RX 7900 XTX";
        reqAmdWorld.hardwareCapability.ngxDlssSupportedAndVerified = false;
        reqAmdWorld.hardwareCapability.dlssEnabledByUser = false;

        NativeF8TickReceipt recPending{}; HRESULT hrPending = S_OK;
        const auto cPending = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqAmdWorld,bridgeAudit,recPending,&hrPending);
        need(cPending == NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
             hrPending == DXGI_ERROR_WAS_STILL_DRAWING,
            "first F8 ActiveWorldSession tick stages demand-driven COPY geometry");

        const auto start = GetTickCount64();
        while (coordinator.renderer().publishedGeometryRevision(buf1) < rev1)
        {
            ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"F8 non-blocking frame pump succeeds");
            need(GetTickCount64()-start < pendingTimeoutMs,"F8 world buffer publishes within bounded timeout");
            Sleep(1);
        }

        NativeF8TickReceipt recAmdActive{}; HRESULT hrAmd = E_FAIL;
        const auto cAmd = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqAmdWorld,bridgeAudit,recAmdActive,&hrAmd);
        need(cAmd == NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
             hrAmd == S_OK &&
             recAmdActive.resolution.supportTier == NativeF8WindowsSupportTier::ModernBaseD3D12 &&
             recAmdActive.resolution.effectiveUpscaleMode == NativeUpscaleMode::NativeTemporalUpscale &&
             recAmdActive.dxgiSwapChainPresentExecuted &&
             recAmdActive.legacyGlSwapBuffersSuppressed &&
             coordinator.shouldSuppressLegacyGlSwapBuffers() &&
             recAmdActive.f4cReceipt.maxPresentedUiChannelValue >= 140u &&
             recAmdActive.coherentNormalSessionVerified,
            "F8 AMD (0x1002) ModernBaseD3D12 ActiveWorldSession executes full world + UI with NativeTemporalUpscale and presents on DXGI SwapChain");
    }

    // 5e. Runtime fallback to CompatibilityOpenGL: blocked while fence in flight, then fenced drain & clean switch, then PendingCopy-safe round-trip back to NativeD3D12 & Intel (0x8086) UMA ModernBaseD3D12 tick
    {
        auto reqUnfencedSwitch = makeF8Request(3u,2u,NativeF4cSessionPhase::ActiveWorldSession);
        reqUnfencedSwitch.requestRuntimeFallbackToOpenGl = true;
        reqUnfencedSwitch.simulatedInFlightFenceHold = 2u;
        NativeF8TickReceipt recBlocked{};
        const auto cBlocked = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqUnfencedSwitch,bridgeAudit,recBlocked);
        need(cBlocked == NativeF8ProfileCheck::RejectedUnfencedRuntimeBackendSwitch &&
             coordinator.f4cPresenter() != nullptr &&
             coordinator.shouldSuppressLegacyGlSwapBuffers(),
            "F8 blocks mid-frame runtime switch to OpenGL while GPU fence work is still in flight");

        auto reqFencedSwitch = makeF8Request(3u,2u,NativeF4cSessionPhase::ActiveWorldSession);
        reqFencedSwitch.requestRuntimeFallbackToOpenGl = true;
        reqFencedSwitch.simulatedInFlightFenceHold = 0u;
        NativeF8TickReceipt recSwitched{}; HRESULT hrSwitched = E_FAIL;
        const auto cSwitched = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqFencedSwitch,bridgeAudit,recSwitched,&hrSwitched);
        need(cSwitched == NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession &&
             hrSwitched == S_OK &&
             recSwitched.resolution.selectionReason == NativeF8SelectionReason::RuntimeExplicitSwitchToOpenGLAfterFencedDrain &&
             recSwitched.openGlCompatibilityActive &&
             recSwitched.zeroLeakedNativeResourcesOnOpenGlFallback &&
             !recSwitched.legacyGlSwapBuffersSuppressed &&
             coordinator.f4cPresenter() == nullptr &&
             coordinator.f4cUiExecutor() == nullptr &&
             !coordinator.shouldSuppressLegacyGlSwapBuffers() &&
             recSwitched.coherentNormalSessionVerified,
            "F8 runtime switch to CompatibilityOpenGL drains presenter fences, releases native swapchain/UI resources, and re-enables legacy GL swapBuffers");

        // Stage a brand-new world geometry buffer while in CompatibilityOpenGL, then return to NativeD3D12.
        // The first D3D12 tick returns DXGI_ERROR_WAS_STILL_DRAWING (PendingCopy) and must NOT lose Reset::ModeChange!
        ViewerWorldDrawIdentityDescriptor desc2 = desc1;
        desc2.frame = 3u;
        desc2.ownerUuid[15] = 0xb1;
        desc2.ownerLifetimeCookie = 0xF8003300u;
        desc2.bufferLifetimeCookie = 0xF8004400u;
        Id buf2 = 0;
        std::uint64_t rev2 = 0;
        WorldObjectRegistryMutationReceipt rec2{};
        const auto mesh2 = sideMesh(2u,false);
        need(registry.observeViewerPoolDraw(desc2,mesh2.vertices,mesh2.indices,model1,identity4(),nullptr,0.5f,false,buf2,rev2,&rec2) &&
             coordinator.observeRegistryMutation(registry,rec2,3u),
            "second F8 world object observed during CompatibilityOpenGL before returning to NativeD3D12");

        // Round-trip back to NativeD3D12 (Tick 3): first attempt is PendingCopy, second attempt after COPY pump must still apply Reset::ModeChange
        auto reqRoundTripD3d12 = makeF8Request(3u,2u,NativeF4cSessionPhase::ActiveWorldSession);
        reqRoundTripD3d12.f4cRequest.worldRequest.mainScenePacket.basePacket.sceneDraws[0].vertexBufferId = buf2;
        reqRoundTripD3d12.f4cRequest.worldRequest.mainScenePacket.basePacket.sceneDraws[0].vertexBufferRevision = rev2;
        NativeF8TickReceipt recRoundTripPending{}; HRESULT hrRoundTripPending = S_OK;
        const auto cRoundTripPending = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqRoundTripD3d12,bridgeAudit,recRoundTripPending,&hrRoundTripPending);
        need(cRoundTripPending == NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
             hrRoundTripPending == DXGI_ERROR_WAS_STILL_DRAWING,
            "first D3D12 tick after returning from CompatibilityOpenGL stages new COPY buffer and returns DXGI_ERROR_WAS_STILL_DRAWING");

        const auto rtStart = GetTickCount64();
        while (coordinator.renderer().publishedGeometryRevision(buf2) < rev2)
        {
            ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"F8 round-trip non-blocking frame pump succeeds");
            need(GetTickCount64()-rtStart < pendingTimeoutMs,"F8 round-trip world buffer publishes within bounded timeout");
            Sleep(1);
        }

        NativeF8TickReceipt recRoundTrip{}; HRESULT hrRoundTrip = E_FAIL;
        const auto cRoundTrip = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqRoundTripD3d12,bridgeAudit,recRoundTrip,&hrRoundTrip);
        need(cRoundTrip == NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
             hrRoundTrip == S_OK &&
             recRoundTrip.resolution.resolvedBackend == NativeF8ResolvedBackend::NativeD3D12 &&
             recRoundTrip.f4cReceipt.worldReceipt.temporalResolveReceipt.resetReason == Reset::ModeChange &&
             recRoundTrip.dxgiSwapChainPresentExecuted &&
             recRoundTrip.legacyGlSwapBuffersSuppressed &&
             coordinator.f4cPresenter() != nullptr &&
             coordinator.shouldSuppressLegacyGlSwapBuffers() &&
             recRoundTrip.coherentNormalSessionVerified,
            "F8 round-trips cleanly from CompatibilityOpenGL back to NativeD3D12 and preserves Reset::ModeChange across PendingCopy ticks");

        // Tick 4: Simulated Intel (0x8086) UMA ModernBaseD3D12 ActiveWorldSession tick
        auto reqIntelWorld = makeF8Request(4u,3u,NativeF4cSessionPhase::ActiveWorldSession);
        reqIntelWorld.hardwareCapability.vendorId = intelVendorId;
        reqIntelWorld.hardwareCapability.adapterDescription = "Intel Arc / Iris Xe Graphics";
        reqIntelWorld.hardwareCapability.dedicatedVramBytes = 512ull * 1024ull * 1024ull;
        reqIntelWorld.hardwareCapability.sharedSystemMemoryBytes = 8192ull * 1024ull * 1024ull;
        reqIntelWorld.hardwareCapability.integratedUmaAdapter = true;
        reqIntelWorld.hardwareCapability.ngxDlssSupportedAndVerified = false;
        reqIntelWorld.hardwareCapability.dlssEnabledByUser = false;
        NativeF8TickReceipt recIntelActive{}; HRESULT hrIntel = E_FAIL;
        const auto cIntel = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqIntelWorld,bridgeAudit,recIntelActive,&hrIntel);
        need(cIntel == NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
             hrIntel == S_OK &&
             recIntelActive.resolution.supportTier == NativeF8WindowsSupportTier::ModernBaseD3D12 &&
             recIntelActive.resolution.effectiveUpscaleMode == NativeUpscaleMode::NativeTemporalUpscale &&
             recIntelActive.dxgiSwapChainPresentExecuted &&
             recIntelActive.legacyGlSwapBuffersSuppressed &&
             recIntelActive.coherentNormalSessionVerified,
            "F8 Intel (0x8086) UMA ModernBaseD3D12 ActiveWorldSession executes full world + UI with NativeTemporalUpscale");

        // Clean shutdown drain (Tick 5)
        auto reqDrain = makeF8Request(5u,4u,NativeF4cSessionPhase::SessionShutdownDrain);
        NativeF8TickReceipt recDrain{}; HRESULT hrDrain = E_FAIL;
        const auto cDrain = coordinator.executeF8WindowsReleaseSessionTick(
            registry,reqDrain,bridgeAudit,recDrain,&hrDrain);
        need(cDrain == NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
             hrDrain == S_OK &&
             coordinator.f4cPresenter() == nullptr &&
             coordinator.f4cUiExecutor() == nullptr &&
             coordinator.f8CrashSentinel().totalCleanD3d12Shutdowns == 1u &&
             recDrain.telemetry.d3d12NormalSessionTicksAdmitted == 5u &&
             recDrain.telemetry.openGlCompatibilitySessionTicksAdmitted == 5u &&
             recDrain.telemetry.rejectedTicksTotal == 3u &&
             recDrain.telemetry.rejectedHygieneViolations == 2u &&
             recDrain.telemetry.rejectedUnfencedRuntimeSwitches == 1u &&
             recDrain.telemetry.extendedD3d12DlssFrames == 2u &&
             recDrain.telemetry.modernBaseD3d12TemporalFrames == 2u &&
             recDrain.telemetry.startupFallbacksToOpenGl == 2u &&
             recDrain.telemetry.runtimeFencedSwitchesToOpenGl == 1u &&
             recDrain.telemetry.crashSentinelSafeModeActivations == 1u,
            "F8 SessionShutdownDrain completes cleanly with exact telemetry across D3D12 normal, OpenGL compatibility, and rejected ticks");
    }

    for (unsigned n = 0; n < NativeContinuousWorldRenderer::kMaxInFlightFrames; ++n)
        ok(coordinator.renderer().waitForSlotRetiredBounded(n,5000),"drain F8 coordinator slot");
    Com<ID3D12Fence> f8Fence;
    ok(state.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&f8Fence)),"create F8 drain fence");
    ok(coordinator.renderer().commandQueue()->Signal(f8Fence.Get(),1u),"signal F8 drain fence");
    const auto drainStart = GetTickCount64();
    while (f8Fence->GetCompletedValue() < 1u)
    {
        need(GetTickCount64()-drainStart < pendingTimeoutMs,"F8 queue drains in bounded time");
        Sleep(1);
    }
    ok(coordinator.pumpFrameNonBlocking(pumpFrame++),"final F8 non-blocking pump before close");
    need(coordinator.closeNonBlocking() == S_OK && !coordinator.valid(),
        "F8 bridge coordinator closes cleanly after GPU retirement");

    return "{\"name\":\"f8_windows_backend_selection_compatibility_and_release_profile\",\"completed\":true,"
           "\"admitted_d3d12_normal_ticks\":5,\"admitted_opengl_compatibility_ticks\":5,"
           "\"rejected_f8_ticks\":3,"
           "\"extended_d3d12_dlss_frames\":2,\"modern_base_d3d12_temporal_frames\":2,"
           "\"startup_fallbacks_to_opengl\":2,\"runtime_fenced_switches_to_opengl\":1,"
           "\"crash_sentinel_safe_mode_activations\":1,"
           "\"scrubbed_diagnostic_one_shot_flags\":" + std::to_string(scrubbedOneShotFlags) + ","
           "\"invalidated_stale_pso_entries\":" + std::to_string(invalidatedStalePsos) + ","
           "\"single_crash_preserves_preference\":true,"
           "\"round_trip_d3d12_opengl_d3d12_verified\":true,\"close_completed\":true}";
}

struct Diagnostics
{
    std::uint64_t warnings = 0,errors = 0,corruptions = 0,discarded = 0; std::vector<std::string> messages;
    std::string json() const
    {
        std::ostringstream out; out << "{\"warnings\":" << warnings << ",\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"discarded\":" << discarded << ",\"messages\":[";
        for (std::size_t n = 0; n < messages.size(); ++n) { if (n) out << ','; out << messages[n]; } out << "]}"; return out.str();
    }
};
void diagnostics(ID3D12InfoQueue* info,Diagnostics& result)
{
    const auto count = info->GetNumStoredMessages(); result.discarded = info->GetNumMessagesDiscardedByMessageCountLimit(); need(count <= 8192 && !result.discarded,"all bounded postcleanup diagnostic messages retained without clearing or discarding");
    for (UINT64 n = 0; n < count; ++n)
    {
        SIZE_T size = 0; if (FAILED(info->GetMessage(n,nullptr,&size)) || size < sizeof(D3D12_MESSAGE) || size > 65536) throw std::runtime_error("diagnostic size invalid");
        std::vector<std::uint8_t> memory(size); auto* message = reinterpret_cast<D3D12_MESSAGE*>(memory.data()); if (FAILED(info->GetMessage(n,message,&size))) throw std::runtime_error("diagnostic message read failed");
        std::ostringstream row; row << "{\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity) << ",\"category\":" << static_cast<unsigned>(message->Category) << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}'; result.messages.push_back(row.str());
        result.warnings += message->Severity == D3D12_MESSAGE_SEVERITY_WARNING; result.errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; result.corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
    }
    need(!result.warnings && !result.errors && !result.corruptions,"actual COPY/DIRECT geometry pipeline allows zero warning/error/corruption diagnostics");
}
std::string slots(const std::array<std::uint64_t,3>& values)
{ return '['+std::to_string(values[0])+','+std::to_string(values[1])+','+std::to_string(values[2])+']'; }
}
int main(int argc,char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string status = "FAIL",failure,adapter; int code = 1; bool cleanup = false,terminalSkipped = false,probeQuarantined = false;
    unsigned pairs = 0,rasters = 0,pendingAttempts = 0;
    std::array<std::uint64_t,3> actualSlots{},controlSlots{}; std::uint64_t actualReuse = 0,controlReuse = 0; std::vector<std::string> families; Diagnostics debug;
    NativeContinuousGeometryTelemetry geometry{};
    try
    {
        GeometryOwner owner; auto& state = owner.get();
        if (!state.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            bool diagnosticAttempted = false;
            try
            {
                Image latest;
                families.push_back(firstFramePending(state,latest));
                families.push_back(publishedWhileUploading(state,latest));
                families.push_back(explicitNewRevisionPending(state,latest));
                families.push_back(poseMaterialOnly(state,latest));
                families.push_back(removalRetiresBinding(state,latest));
                families.push_back(registryObjectLodAndPoseStreaming(state,latest));
                families.push_back(idleEvictionUnderCapacity(state));
                families.push_back(uncertainSubmissionRetention(state));
                const auto a = state.actual.renderer->telemetry(),b = state.control.renderer->telemetry(); actualSlots = a.perSlotSubmissions; controlSlots = b.perSlotSubmissions; actualReuse = a.slotReuseCount; controlReuse = b.slotReuseCount;
                geometry = state.actual.renderer->geometryTelemetry();
                need(a.acceptedTicks == 12 && b.acceptedTicks == 12 && actualSlots == std::array<std::uint64_t,3>{4,4,4} && controlSlots == actualSlots && actualReuse == 9 && controlReuse == 9,
                    "both actual persistent three-slot renderers cycle and reuse every slot across twelve image pairs");
                need(geometry.leasesSealed == 22 && geometry.leasesAcquired == geometry.leasesSealed+geometry.leasesCancelled && geometry.rejectedStages == 0,
                    "every acquired subject lease was either sealed after Execute or cancelled before it");
                families.push_back(closeAfterRetirement(state));
                families.push_back(bridgeContinuousWorldCoordinator(state));
                families.push_back(f4aBoundedWorldProfileAndDlssTemporalContract(state));
                families.push_back(f4bFullNativeWorldAndDlssInputPath(state));
                families.push_back(f4cFullNativeUiToolsAndSwapchainSession(state));
                families.push_back(f8WindowsBackendSelectionCompatibilityAndReleaseProfile(state));
                pairs = state.pairs; rasters = state.rasters; pendingAttempts = state.pendingAttempts; probeQuarantined = state.probeTerminal;
                need(pairs == 12 && rasters == 26,"actual inventory is twelve image pairs and twenty-six accepted continuous recordings");
                cleanup = state.close(); need(cleanup && !state.terminal(),"slot fences and owned queue tails drain; the poisoned probe is retained, not destroyed");
                diagnosticAttempted = true; diagnostics(state.info.Get(),debug); status = "PASS"; code = 0;
            }
            catch (...)
            {
                pairs = state.pairs; rasters = state.rasters; pendingAttempts = state.pendingAttempts; probeQuarantined = state.probeTerminal;
                const bool before = state.terminal(); cleanup = !before && state.close(); const bool terminal = before || !cleanup || state.terminal(); terminalSkipped = terminal;
                if (terminal) owner.quarantine(); else if (!diagnosticAttempted) { try { diagnostics(state.info.Get(),debug); } catch (...) {} } throw;
            }
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    std::ostringstream rows; for (std::size_t n = 0; n < families.size(); ++n) { if (n) rows << ','; rows << families[n]; }
    const auto report = "{\"schema\":\"firedodo-native-continuous-copy-geometry-gpu-v2\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv ? "true" : "false")+
        ",\"failure\":"+quote(failure)+",\"process_id\":"+std::to_string(GetCurrentProcessId())+",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"native_geometry_cache_adopted\":true,\"legacy_profile_default\":true,\"upload_fallback\":false,\"pacing_mode\":\"DiagnosticValidationReadback\",\"expected_warnings\":0,\"completed_families\":"+std::to_string(families.size())+
        ",\"positive_image_pairs\":"+std::to_string(pairs)+",\"whole_image_pixel_pairs\":"+std::to_string(pairs*imageWidth*imageHeight)+",\"actual_scene_recordings\":"+std::to_string(rasters)+",\"pending_attempts\":"+std::to_string(pendingAttempts)+
        ",\"leases_acquired\":"+std::to_string(geometry.leasesAcquired)+",\"leases_sealed\":"+std::to_string(geometry.leasesSealed)+",\"leases_cancelled\":"+std::to_string(geometry.leasesCancelled)+
        ",\"actual_slots\":"+slots(actualSlots)+",\"control_slots\":"+slots(controlSlots)+",\"actual_slot_reuse\":"+std::to_string(actualReuse)+",\"control_slot_reuse\":"+std::to_string(controlReuse)+
        ",\"probe_quarantined\":"+(probeQuarantined ? "true" : "false")+",\"cleanup_complete\":"+(cleanup ? "true" : "false")+",\"terminal_failure_diagnostics_skipped\":"+(terminalSkipped ? "true" : "false")+",\"families\":["+rows.str()+"],\"debug\":"+debug.json()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
