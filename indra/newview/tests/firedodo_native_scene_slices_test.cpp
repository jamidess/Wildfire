// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual continuous frontend shared-buffer slices and draw-target namespaces.
// Explicit readback test mode; no Once, viewer, geometry-COPY adoption or GPU mutants.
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
constexpr Id testEpoch = 73, sharedBuffer = 900, firstDraw = 101, targetDraw = 900;
constexpr unsigned imageWidth = 32, imageHeight = 32;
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
NativeVertexBufferContract mesh(std::uint64_t revision,bool changed,bool shrunk)
{
    NativeVertexBufferContract source; source.bufferId = sharedBuffer; source.revision = revision;
    const std::array<std::array<float,3>,7> points{{{{-.22f,-.25f,.4f}},{{.22f,-.25f,.4f}},{{0,.25f,.4f}},
        {{-.22f,-.25f,.4f}},{{.22f,-.25f,.4f}},{{.22f,.25f,.4f}},{{-.22f,.25f,.4f}}}};
    for (std::size_t n = 0; n < points.size(); ++n)
    {
        GrassVertex vertex{}; vertex.position = points[n]; if (changed && n < 3) vertex.position[0] -= .0625f;
        vertex.normal = {0,0,1}; vertex.uv = {0,0}; vertex.color = {255,255,255,255}; vertex.weights = {.75f,1.25f,0,0}; source.vertices.push_back(vertex);
    }
    source.indices = {0,1,2,3,4,5,3,5,6}; if (shrunk) source.indices.resize(6);
    need(source.valid(),"independent CPU mesh has seven vertices and bounded R32 triangle indices"); return source;
}
NativeSceneProfilePacket packet(Id frame,std::uint64_t revision,unsigned secondCount,bool explicitPose,bool explicitMaterial)
{
    NativeSceneProfilePacket result; result.profileKind = NativeCameraProfileKind::MainScene;
    auto& base = result.basePacket; base.frame.number = frame; base.frame.previous = frame-1; base.frame.reset = frame == 1 ? Reset::FirstFrame : Reset::None;
    base.epoch = testEpoch; base.camera.frame = frame; base.camera.epoch = testEpoch; base.camera.viewport = {imageWidth,imageHeight};
    base.camera.view = base.camera.projection = identity4();
    base.sceneTarget.targetId = 200; base.sceneTarget.epoch = testEpoch; base.sceneTarget.extent = {imageWidth,imageHeight};
    base.sceneTarget.colorTargetCount = 1; base.sceneTarget.colorFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM; base.sceneTarget.depthFormat = DXGI_FORMAT_D32_FLOAT;
    base.uiTarget = base.sceneTarget; base.uiTarget.targetId = 201; base.sceneClearColor = {0,0,0,1};
    for (unsigned n = 0; n < 2; ++n)
    {
        NativeSceneDrawCommand draw; draw.drawId = n ? targetDraw : firstDraw; draw.vertexBufferId = sharedBuffer; draw.vertexBufferRevision = revision;
        draw.firstIndex = n ? 3u : 0u; draw.indexCount = n ? secondCount : 3u; draw.modelMatrix = identity4(); draw.modelMatrix[3] = n ? .45f : -.45f;
        draw.material.materialId = 300+n; draw.material.revision = n && explicitMaterial ? 2u : 1u;
        draw.material.family = NativeMaterialFamily::SimpleOpaque; draw.material.rigged = true;
        draw.material.baseColorFactor = n ? std::array<float,4>{.1f,.3f,.8f,1} : std::array<float,4>{.8f,.2f,.1f,1};
        if (n && explicitMaterial) draw.material.baseColorFactor = {.2f,.9f,.4f,1};
        auto& slot = draw.material.slots[0]; slot.assetId = 100; slot.contentRevision = 1; slot.role = SkyTextureRole::Environment;
        slot.sampler.format = SkyTextureFormat::LinearRGBA8; slot.sampler.filter = SkyTextureFilter::Point; slot.sampler.wrapU = slot.sampler.wrapV = SkyTextureWrap::Clamp; slot.sampler.lastMip = 0;
        draw.shader.program = NativeShaderProgramKind::SimpleOpaque; draw.shader.skinned = true; draw.skinJoints = palette(n && explicitPose);
        draw.isAvatarBody = true; draw.renderState.cullMode = NativeCullMode::None; draw.renderState.blendMode = NativeBlendMode::Opaque;
        draw.renderState.depthEnable = draw.renderState.depthWrite = true; draw.renderState.depthFunc = NativeDepthFunc::LessEqual;
        base.sceneDraws.push_back(std::move(draw));
    }
    need(base.valid() && evaluateSceneProfileAdmission(result).admitted(),"complete two-subdraw continuous packet uses separate draw and shared-buffer namespaces"); return result;
}
struct World
{
    std::unique_ptr<NativeContinuousWorldRenderer> renderer;
    NativeGlAuditTracker audit;
    Com<ID3D12CommandQueue> queue;
    Com<ID3D12Fence> proof;
    UINT64 proofValue = 0;
    bool uncertain = false;
};
struct SliceState
{
    Com<IDXGIFactory6> factory;
    Com<IDXGIAdapter1> adapter;
    Com<ID3D12Device> device;
    Com<ID3D12InfoQueue> info;
    World actual,control;
    bool fatal = false;
    unsigned pairs = 0,rasters = 0;
    std::array<std::uint64_t,3> actualSlots{},controlSlots{};
    std::uint64_t actualReuse = 0,controlReuse = 0;
    bool knownTerminal() const noexcept
    {
        if (fatal) return true;
        for (const auto* world : {&actual,&control}) if (world->renderer &&
            (world->renderer->poisoned() || world->renderer->assetCache().poisoned() || world->renderer->resourceArena().poisoned())) return true;
        return false;
    }
    bool terminal() const noexcept { return knownTerminal() || actual.uncertain || control.uncertain; }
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
        for (auto* world : {&actual,&control})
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
        return true;
    }
    bool close() noexcept
    {
        if (terminal()) return false;
        for (auto* world : {&actual,&control}) if (world->renderer)
        {
            for (unsigned n = 0; n < NativeContinuousWorldRenderer::kMaxInFlightFrames; ++n)
            { if (terminal() || FAILED(world->renderer->waitForSlotRetiredBounded(n,5000))) { fatal = true; return false; } }
            if (terminal() || !tail(*world)) { fatal = true; return false; }
            world->renderer->retireCompletedSlotsNonBlocking(); if (terminal()) return false;
        }
        actual.renderer.reset(); control.renderer.reset(); return !terminal();
    }
};
class SliceOwner
{
    std::unique_ptr<SliceState> m = std::make_unique<SliceState>();
public:
    SliceState& get() { return *m; }
    void quarantine() noexcept { (void)m.release(); }
    ~SliceOwner() { if (m && !m->close()) (void)m.release(); }
};
struct Image { std::vector<std::uint8_t> rgba; NativeContinuousTickReceipt receipt; };
bool ordinaryRejected(SliceState& state,World& world,const NativeContinuousWorldTelemetry& before,
    HRESULT hr,NativeContinuousTickCheck check)
{
    if (hr != E_INVALIDARG || check != NativeContinuousTickCheck::IncompleteFrameRejected || state.knownTerminal()) return false;
    const auto& after = world.renderer->telemetry();
    return after.acceptedTicks == before.acceptedTicks && after.perSlotSubmissions == before.perSlotSubmissions &&
        after.lastAcceptedFrameNumber == before.lastAcceptedFrameNumber && after.lastSubmittedGlobalFence == before.lastSubmittedGlobalFence;
}
Image render(SliceState& state,World& world,const NativeSceneProfilePacket& source)
{
    need(!state.terminal(),"known terminal state forbids further renderer or device calls"); Image result; NativeContinuousTickCheck check;
    const auto before = world.renderer->telemetry(); world.uncertain = true;
    const auto hr = world.renderer->submitWorldTick(source,{},world.audit,result.receipt,nullptr,&check);
    if (hr == S_OK && check == NativeContinuousTickCheck::Ready && !state.knownTerminal())
    {
        ++state.rasters; need(state.tail(world,true),"actual successful opaque submission retires through an owned queue tail before uncertainty clears"); world.uncertain = false;
    }
    else if (ordinaryRejected(state,world,before,hr,check)) world.uncertain = false;
    need(hr == S_OK && check == NativeContinuousTickCheck::Ready,"actual complete scene packet submits successfully");
    result.rgba = result.receipt.mainSceneReceipt.frameReceipt.rgba8Readback;
    need(result.rgba.size() == imageWidth*imageHeight*4 && result.receipt.normalTickPerformedReadback && result.receipt.normalTickPerformedBlockingDrain,
        "explicit diagnostic test mode returns the complete actual color image"); return result;
}
void visible(const std::vector<std::uint8_t>& image)
{
    unsigned left = 0,right = 0,clear = 0;
    for (unsigned y = 0; y < imageHeight; ++y) for (unsigned x = 0; x < imageWidth; ++x)
    {
        const auto at = (y*imageWidth+x)*4; const bool ink = image[at] || image[at+1] || image[at+2];
        if (ink) { if (x < imageWidth/2) ++left; else ++right; } else ++clear;
    }
    need(left >= 12 && right >= 12 && clear >= 256,"both independent subdraw ROIs and a clear region are actually visible");
}
unsigned difference(const std::vector<std::uint8_t>& a,const std::vector<std::uint8_t>& b,bool right)
{
    need(a.size() == b.size() && a.size() == imageWidth*imageHeight*4,"ROI comparisons use complete actual color planes"); unsigned changed = 0;
    for (unsigned y = 0; y < imageHeight; ++y) for (unsigned x = right ? imageWidth/2 : 0; x < (right ? imageWidth : imageWidth/2); ++x)
        changed += std::memcmp(a.data()+(y*imageWidth+x)*4,b.data()+(y*imageWidth+x)*4,4) != 0;
    return changed;
}
Image pair(SliceState& state,Id frame,std::uint64_t requestedRevision,std::uint64_t expectedRevision,unsigned secondCount,bool shifted,bool tinted)
{
    auto actual = render(state,state.actual,packet(frame,requestedRevision,secondCount,false,false));
    auto control = render(state,state.control,packet(frame,expectedRevision,secondCount,shifted,tinted));
    need(actual.rgba == control.rgba,"EVERY actual color pixel matches independently CPU-assembled per-draw expected revision/ranges/pose/material");
    visible(actual.rgba); ++state.pairs; return actual;
}
std::string sharedSlices(SliceState& state,Image& latest)
{
    const auto initial = mesh(1,false,false); const auto next = mesh(2,true,false);
    state.actual.renderer->seedWorldAssets({white()},{initial}); state.control.renderer->seedWorldAssets({white()},{initial});
    auto first = pair(state,1,1,1,6,false,false);
    need(state.actual.renderer->enqueueStreamingBufferUpdate(next,NativeContinuousUpdatePriority::CriticalMainScene,2),"enqueue real shared-buffer content revisionN2");
    state.control.renderer->seedWorldAssets({white()},{next}); latest = pair(state,2,1,2,6,false,false);
    need(difference(first.rgba,latest.rgba,false) >= 4 && difference(first.rgba,latest.rgba,true) == 0,"N2 modifies only first submesh bytes and leaves second subdraw ROI exact");
    need(latest.receipt.scheduledStreamingJobs == 1 && latest.receipt.scheduledUploadBytes == next.byteSize(),"real continuous update schedules exactly the accepted shared-buffer payload");
    return "{\"name\":\"shared_buffer_content_preserves_slices\",\"completed\":true,\"pairs\":2,\"pixel_pairs\":2048,\"shared_buffer\":900,\"draw_ids\":[101,900],\"ranges\":[[0,3],[3,6]],\"revisions\":[1,2],\"buffer_update_jobs\":1,\"only_A_bytes_changed\":true,\"B_roi_unchanged\":true}";
}
std::string isolatedTargets(SliceState& state,Image& latest)
{
    need(state.actual.renderer->enqueueRiggingPaletteUpdate(targetDraw,2,palette(true),NativeContinuousUpdatePriority::AvatarAndRigging,3),"enqueue actual draw-target palette despite shared-buffer ID collision");
    auto rigged = pair(state,3,2,2,6,true,false);
    need(difference(latest.rgba,rigged.rgba,false) == 0 && difference(latest.rgba,rigged.rgba,true) >= 4,"palette update affects target B only while A shares the same buffer");
    NativeWaterOpticsContract water;
    need(state.actual.renderer->enqueueDynamicEnvironmentUpdate(targetDraw,2,water,{1,0,0,0},{0,1,0,0},{.2f,.9f,.4f,1},{0,0,0},NativeContinuousUpdatePriority::CriticalMainScene,4),"enqueue actual per-draw material update in independent target namespace");
    latest = pair(state,4,2,2,6,true,true);
    need(difference(rigged.rgba,latest.rgba,false) == 0 && difference(rigged.rgba,latest.rgba,true) >= 4,"material update affects target B only and keeps A exact");
    need(rigged.receipt.mainSceneReceipt.frameReceipt.assetBufferMissesDelta == 0 && latest.receipt.mainSceneReceipt.frameReceipt.assetBufferMissesDelta == 0,
        "pose/material changes reuse the existing legacy frontend buffer without a geometry rebuild");
    return "{\"name\":\"draw_target_namespace_isolates_pose_and_material\",\"completed\":true,\"pairs\":2,\"pixel_pairs\":2048,\"target_draw\":900,\"colliding_buffer_id\":900,\"palette_only_B\":true,\"material_only_B\":true,\"A_roi_unchanged\":true,\"buffer_misses\":0,\"global_water_behavior_qualified\":false}";
}
std::string explicitRangesAndRollback(SliceState& state,Image& latest)
{
    auto restricted = pair(state,5,2,2,3,true,true);
    need(difference(latest.rgba,restricted.rgba,false) == 0 && difference(latest.rgba,restricted.rgba,true) >= 4,"new frame packet explicitly changes B range while A remains exact");
    const auto shrunk = mesh(3,true,true);
    need(state.actual.renderer->enqueueStreamingBufferUpdate(shrunk,NativeContinuousUpdatePriority::CriticalMainScene,6),"enqueue real shrinking buffer revisionN3");
    const auto before = state.actual.renderer->telemetry(); const auto pending = state.actual.renderer->pendingStreamingJobCount();
    need(state.tail(state.actual),"actual pre-rejection queue tail completes on its own owned fence"); const auto beforeProof = state.actual.proofValue;
    NativeContinuousTickReceipt rejected; NativeContinuousTickCheck check; const auto bad = packet(6,2,6,false,false);
    state.actual.uncertain = true;
    const auto hr = state.actual.renderer->submitWorldTick(bad,{},state.actual.audit,rejected,nullptr,&check);
    if (ordinaryRejected(state,state.actual,before,hr,check)) state.actual.uncertain = false;
    need(hr == E_INVALIDARG && check == NativeContinuousTickCheck::IncompleteFrameRejected && !state.terminal(),"ordinary shrinking source rejects the invalid later draw before submitting that frame");
    need(state.tail(state.actual) && state.actual.proofValue == beforeProof+1,"actual post-rejection queue tail completes; no fabricated slot or asset-cache completion value");
    const auto after = state.actual.renderer->telemetry();
    need(after.acceptedTicks == before.acceptedTicks && after.perSlotSubmissions == before.perSlotSubmissions &&
        after.lastAcceptedFrameNumber == before.lastAcceptedFrameNumber && after.lastSubmittedGlobalFence == before.lastSubmittedGlobalFence &&
        after.appliedStreamingJobs == before.appliedStreamingJobs && state.actual.renderer->pendingStreamingJobCount() == pending &&
        state.actual.renderer->assetCache().hasResidentVertexBuffer(sharedBuffer,2) && !state.actual.renderer->assetCache().hasResidentVertexBuffer(sharedBuffer,3) &&
        state.actual.renderer->activeConsumerLeaseCount() == 0,
        "rejected unsubmitted frame rolls back streaming state, acceptance and actual slot submission counters");
    need(rejected.scheduledStreamingJobs == 0 && rejected.scheduledUploadBytes == 0,"rejected frame receipt does not claim committed streaming work");
    state.control.renderer->seedWorldAssets({white()},{shrunk}); latest = pair(state,6,2,3,3,true,true);
    need(latest.rgba == restricted.rgba && latest.receipt.scheduledStreamingJobs == 1,"corrected same-frame ranges commit pending shrink and recover without poisoning or image drift");
    need(state.actual.renderer->pendingStreamingJobCount() == 0,"successful retry consumes exactly the retained shrinking update");
    return "{\"name\":\"explicit_ranges_and_shrink_rollback\",\"completed\":true,\"pairs\":2,\"pixel_pairs\":2048,\"new_B_range\":[3,3],\"shrink_hresult_i32\":-2147024809,\"rejected_frame_submissions\":0,\"accepted_before_reject\":5,\"accepted_after_reject\":5,\"actual_queue_tail_observed\":true,\"pending_update_retained\":true,\"same_frame_recovered\":true,\"corrected_image_unchanged\":true,\"gpu_overflow_executed\":false}";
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
    need(!result.warnings && !result.errors && !result.corruptions,"actual continuous color/depth pipeline allows zero warning/error/corruption diagnostics");
}
std::string slots(const std::array<std::uint64_t,3>& values)
{ return '['+std::to_string(values[0])+','+std::to_string(values[1])+','+std::to_string(values[2])+']'; }
}
int main(int argc,char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string status = "FAIL",failure,adapter; int code = 1; bool cleanup = false,terminalSkipped = false; unsigned pairs = 0,rasters = 0;
    std::array<std::uint64_t,3> actualSlots{},controlSlots{}; std::uint64_t actualReuse = 0,controlReuse = 0; std::vector<std::string> families; Diagnostics debug;
    try
    {
        SliceOwner owner; auto& state = owner.get();
        if (!state.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; }
        else
        {
            bool diagnosticAttempted = false;
            try
            {
                Image latest; families.push_back(sharedSlices(state,latest)); families.push_back(isolatedTargets(state,latest)); families.push_back(explicitRangesAndRollback(state,latest));
                const auto a = state.actual.renderer->telemetry(),b = state.control.renderer->telemetry(); actualSlots = a.perSlotSubmissions; controlSlots = b.perSlotSubmissions; actualReuse = a.slotReuseCount; controlReuse = b.slotReuseCount;
                need(a.acceptedTicks == 6 && b.acceptedTicks == 6 && actualSlots == std::array<std::uint64_t,3>{2,2,2} && controlSlots == actualSlots && actualReuse == 3 && controlReuse == 3,
                    "both actual persistent three-slot renderers cycle and reuse every slot across six independent image pairs");
                need(a.diagnosticReadbackTicks == 6 && b.diagnosticReadbackTicks == 6 && !a.normalProductionTicks && !b.normalProductionTicks &&
                    !a.normalTickFullFrameReadbacks && !b.normalTickFullFrameReadbacks,"all readbacks belong to the explicitly selected test pacing mode");
                pairs = state.pairs; rasters = state.rasters; need(pairs == 6 && rasters == 12,"actual inventory is six complete image pairs and twelve continuous scene recordings");
                cleanup = state.close(); need(cleanup && !state.terminal(),"actual slot fences and owned queue tails drain before destroying both world owners");
                diagnosticAttempted = true; diagnostics(state.info.Get(),debug); status = "PASS"; code = 0;
            }
            catch (...)
            {
                pairs = state.pairs; rasters = state.rasters; const bool before = state.terminal(); cleanup = !before && state.close(); const bool terminal = before || !cleanup || state.terminal(); terminalSkipped = terminal;
                if (terminal) owner.quarantine(); else if (!diagnosticAttempted) { try { diagnostics(state.info.Get(),debug); } catch (...) {} } throw;
            }
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    std::ostringstream rows; for (std::size_t n = 0; n < families.size(); ++n) { if (n) rows << ','; rows << families[n]; }
    const auto report = "{\"schema\":\"firedodo-native-scene-slices-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv ? "true" : "false")+
        ",\"failure\":"+quote(failure)+",\"process_id\":"+std::to_string(GetCurrentProcessId())+",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"native_geometry_cache_adopted\":false,\"gpu_overflow_executed\":false,\"pacing_mode\":\"DiagnosticValidationReadback\",\"expected_warnings\":0,\"completed_families\":"+std::to_string(families.size())+
        ",\"positive_image_pairs\":"+std::to_string(pairs)+",\"whole_image_pixel_pairs\":"+std::to_string(pairs*imageWidth*imageHeight)+",\"actual_scene_recordings\":"+std::to_string(rasters)+",\"actual_slots\":"+slots(actualSlots)+",\"control_slots\":"+slots(controlSlots)+",\"actual_slot_reuse\":"+std::to_string(actualReuse)+",\"control_slot_reuse\":"+std::to_string(controlReuse)+
        ",\"cleanup_complete\":"+(cleanup ? "true" : "false")+",\"terminal_failure_diagnostics_skipped\":"+(terminalSkipped ? "true" : "false")+",\"families\":["+rows.str()+"],\"debug\":"+debug.json()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
