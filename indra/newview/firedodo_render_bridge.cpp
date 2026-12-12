/**
 * @file firedodo_render_bridge.cpp
 * @brief Implementation of Firedodo 3D-Guided Neural Rendering & DLSS Bridge
 *
 * <FS:Firedodo> Architecture for NVIDIA DLSS and 3D-Guided Neural Rendering
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge_internal.h"


bool FiredodoRenderBridge::ownsLiveSceneReplacementObject(const LLUUID&) const
{
    return false;
}

bool FiredodoRenderBridge::getLiveSceneReplacementDrawIdentity(const LLUUID&,
                                                                S32,
                                                                U64& faceMask) const
{
    faceMask = 0;
    return false;
}

bool FiredodoRenderBridge::suppressLiveSceneReplacementAlpha(const LLUUID&, U64)
{
    return false;
}

void FiredodoRenderBridge::noteLiveSceneReplacementAlphaDrawSkipped()
{
}


// <FS:Firedodo> MSVC 17.10/17.13 STL ABI compatibility for prebuilt libraries
#if defined(_MSC_VER)
extern "C" size_t __cdecl __std_find_first_of_trivial_pos_1(
    const char* _First1, size_t _Count1,
    const char* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}

extern "C" size_t __cdecl __std_find_first_of_trivial_pos_2(
    const wchar_t* _First1, size_t _Count1,
    const wchar_t* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}

extern "C" size_t __cdecl __std_find_first_of_trivial_pos_4(
    const uint32_t* _First1, size_t _Count1,
    const uint32_t* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}

extern "C" size_t __cdecl __std_find_first_of_trivial_pos_8(
    const uint64_t* _First1, size_t _Count1,
    const uint64_t* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}
#endif
// </FS:Firedodo>

namespace { FiredodoRenderBridge* sExistingFiredodoBridge=nullptr; }

FiredodoRenderBridge* FiredodoRenderBridge::getExistingInstance()
{
    return sExistingFiredodoBridge;
}

FiredodoRenderBridge& FiredodoRenderBridge::getInstance()
{
    static FiredodoRenderBridge sInstance;
    return sInstance;
}


FiredodoRenderBridge::FiredodoRenderBridge()
{
    sExistingFiredodoBridge=this;
    m3DGuidedNeuralRendering=false;
    mReflexMode=0;
}

FiredodoRenderBridge::~FiredodoRenderBridge()
{
    sExistingFiredodoBridge=nullptr; // late global avatar cleanup must not resurrect/access this owner
    delete static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    mNativeWorldObjectRegistry=nullptr;
    // LLAppViewer::cleanup owns runtime shutdown while GL and viewer state are alive.
    // Cached controls and thread-local captures may already be destroyed at CRT exit.
    // A failed close retains these GPU owners; keep them quarantined until process exit.
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    (void)mNativeNGXDiagnosticCommands.release();
    (void)mNativeNGXSession.release();
#endif
}

void FiredodoRenderBridge::beginNativeDefaultProbeSource(U64 probe,U32 face,bool bounce,U32 resolution,
    F32 resetFade,F32 baseDefaultAmbiance)
{
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive()) return;
    beginNativeSameLevelDefaultProbeSource();
    using namespace firedodo_native;
    auto& sink=reflectionProbeViewerCapture();
    auto* owner=static_cast<NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource);
    if(owner && !owner->failed && !owner->reported && !owner->scope.matches(
        nativeDefaultProbeViewerScope(mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this)))
        owner->fail("source-provider-or-coordinate-scope-changed");
    if(sink.queue.complete())return; // keep the twelve-frame generation while native GPU work drains
    const bool requested=gSavedSettings.getBOOL("RenderExperimentalD3D12NativeDefaultProbeCaptureOnce");
    if(!sink.queue.armed())
    {
        // The six direct observations must start at the actual default face0.
        // Waiting for the stock fade to settle preserves one immutable native
        // phase scale without changing a viewer setting or inventing a weight.
        if(!requested || bounce || face || resetFade!=1.f)return;
        ReflectionProbeUpdateConfig config;config.resolution=resolution;
        const S32 probeLevel=gSavedSettings.getS32("RenderReflectionProbeLevel");
        const bool validProbeLevel=probeLevel>=0 && probeLevel<=3;
        if(validProbeLevel)config.probeLevel=static_cast<U32>(probeLevel);
        config.shadows=LLPipeline::RenderShadowDetail>0;
        if(!validProbeLevel || !probe || !config.valid() || config.probeLevel!=0 ||
            !std::isfinite(baseDefaultAmbiance) || baseDefaultAmbiance<0 || baseDefaultAmbiance>64 ||
            mNativeDefaultProbeGeneration>=invalidCompletion-1 || mNativeDefaultProbeEpoch>=invalidCompletion-1 ||
            !initD3D12Backend())
        {
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeDefaultProbeCaptureOnce",false);
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource REJECT requires actual default, settled fade, "
                << "class3 REFMAP_LEVEL=0, resolution64..512 and a native backend; no settings changed." << LL_ENDL;
            return;
        }
        const auto scope=nativeDefaultProbeViewerScope(mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this);
        if(!scope.valid() || scope.defaultProbe!=probe || !(scope.config==config)) {
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeDefaultProbeCaptureOnce",false);
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource REJECT unsupported actual provider scope or radiance format" << LL_ENDL;
            return;
        }
        const bool hdr=scope.hdr;
        if(owner && (owner->failed || !owner->scope.matches(scope)))
        {
            owner->producer.cancel();owner->producer.poll();
            if(!owner->safeToRelease()) {
                LL_WARNS("Firedodo") << "NativeDefaultProbeSource BUSY previous GPU work retained; request still pending; no CPU wait." << LL_ENDL;
                return;
            }
            delete owner;mNativeDefaultProbeSource=nullptr;owner=nullptr;
        }
        if(!owner)
        {
            auto next=std::make_unique<NativeDefaultProbeSourceOwner>();
            ReflectionProbeUpdateIdentity identity;
            identity.backend=reinterpret_cast<std::uintptr_t>(mD3D12Device);
            identity.provider=reinterpret_cast<std::uintptr_t>(this);
            identity.epoch=++mNativeDefaultProbeEpoch;identity.defaultProbe=probe;
            const HRESULT hr=next->producer.create(static_cast<ID3D12Device*>(mD3D12Device),
                static_cast<ID3D12CommandQueue*>(mD3D12Queue),identity,config,hdr);
            if(FAILED(hr)) {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeDefaultProbeCaptureOnce",false);
                // Even an uncertain bootstrap submission retains all owners.
                if(!next->safeToRelease()){next->failed=true;mNativeDefaultProbeSource=next.release();}
                LL_WARNS("Firedodo") << "NativeDefaultProbeSource CREATE_FAIL hr=" << std::hex << hr << std::dec << LL_ENDL;
                return;
            }
            next->probe=probe;next->config=config;next->hdr=hdr;next->scope=scope;
            mNativeDefaultProbeSource=next.release();owner=static_cast<NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource);
        }
        if(!owner->producer.retired()) {
            // Bootstrap is intentionally asynchronous. The CPU can collect
            // these original assets before the native phase becomes ready.
            owner->producer.poll();
        }
        if(sink.queue.reset(owner->producer.policy().identity(),config)!=ReflectionProbeSourceCheck::Ready) {
            owner->fail("source-queue-reset");return;
        }
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeDefaultProbeCaptureOnce",false);
        owner->generation=++mNativeDefaultProbeGeneration;owner->startedFrame=LLFrameTimer::getFrameCount();
        owner->beginPending=true;owner->reported=false;owner->failed=false;
        LL_INFOS("Firedodo") << "NativeDefaultProbeSource ARMED generation=" << owner->generation
            << " resolution=" << resolution << " source=" << config.sourceExtent().width
            << " boundedCpuFaces=12 gpuSourceInFlightBound=1 sourceImageImports=0 probeImageImports=0" << LL_ENDL;
    }
    if(!owner || owner->failed || owner->context)return;
    owner->probe=probe;owner->face=face;owner->bounce=bounce;owner->resetFade=resetFade;
    owner->baseDefaultAmbiance=baseDefaultAmbiance;owner->context=true;
#else
    (void)probe; (void)face; (void)bounce; (void)resolution; (void)resetFade; (void)baseDefaultAmbiance;
#endif
}

void FiredodoRenderBridge::beginNativeSameLevelDefaultProbeSource()
{
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive()) return;
    using namespace firedodo_native;
    if(!nativeProbeSourceUpdatesRequested())return;
    auto& manager=gPipeline.mReflectionMapManager;const auto& context=manager.firedodoCurrentSource();
    const auto level=gSavedSettings.getS32("RenderReflectionProbeLevel");
    if(level<1 || level>3 || !context.valid() || !context.defaultEnvironment || context.identity.cubeIndex!=0 || context.resetFade!=1.f)return;
    const F64 now=LLFrameTimer::getElapsedSeconds();auto& throttle=nativeLocalProbeUpdateThrottle();
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
    if(!nativeProbeSourceArmReady(owner,context,static_cast<U32>(level)))return;
    try
    {
        if(!owner)
        {
            if(context.phase!=ReflectionProbeSourcePhase::Direct || context.face || !throttle.allows(context.frame,now))return;
            throttle.lastAction=now;if(!initD3D12Backend())return;
            const auto common=nativeLocalProbeUpdateScope(context.identity,mNativeImpostorBackendEpoch);
            if(!nativeProbeBankScopeValid(common))return;
            auto next=std::make_unique<NativeLocalProbeUpdateOwner>();next->device=mD3D12Device;
            next->queue=mD3D12Queue;next->scope=common;next->defaultSource=context.identity;
            next->registry=std::make_shared<NativeProbePublicationRegistry>();std::string diagnostic;
            next->slots.reserve(NativeLocalProbeSchedule::maxSources);
            if(!next->schedule.retainDefault(context.identity) || next->registry->reset(
                static_cast<ID3D12Device*>(mD3D12Device),static_cast<ID3D12CommandQueue*>(mD3D12Queue),
                reinterpret_cast<std::uintptr_t>(mD3D12Device),reinterpret_cast<std::uintptr_t>(this),
                context.identity.managerEpoch,&diagnostic)!=NativeProbeRegistryCheck::Ready)return;
            mNativeLocalProbeUpdate=next.release();owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
            owner->report("ARMED","actual same-level default camera starts native source bank; ordinary consumers unchanged");
        }
        const auto scope=nativeSameLevelDefaultProbeScope(context.identity,mNativeImpostorBackendEpoch);
        if(owner->invalidated || owner->device!=mD3D12Device || owner->queue!=mD3D12Queue || !scope.valid() ||
            owner->scope.source.managerEpoch!=scope.source.managerEpoch || owner->scope.backendEpoch!=scope.backendEpoch ||
            !reflectionProbeSourceStorageCompatible(owner->scope.config,scope.config) || owner->scope.hdr!=scope.hdr)return;
        if(owner->defaultSource.valid() && owner->defaultSource!=context.identity)
            {owner->invalidate("actual-default-source-version-changed");return;}
        owner->defaultSource=context.identity;
        if(!owner->schedule.retainDefault(context.identity)){owner->invalidate("default-scheduler-source-alias");return;}
        owner->updateScheduleSelection(now);
        auto* slot=owner->defaultSlot.get();
        if(slot && owner->defaultPublishedComplete() && !slot->coordinator.cycleActive() &&
            slot->matchesPublishedSource(context))return;
        if(!owner->schedule.selected(context.identity))
        {if(!owner->defaultPublishedComplete())owner->wait("different-selected-source",&context);return;}
        if(slot && (!slot->coordinator.scope().matches(scope) || !slot->coordinator.wants(context)))
        {owner->wait("default-wanted-face-phase-or-retirement",&context);return;}
        if(!throttle.allows(context.frame,now) ||
            !owner->schedule.captureAllowed(context.identity,context.frame,now,owner->queuedFaces(),owner->nativeFlights()))
        {owner->wait("default-global-queued-face-fence-or-capture-throttle",&context);return;}
        if(!slot)
        {
            if(context.phase!=ReflectionProbeSourcePhase::Direct || context.face)return;
            owner->defaultSlot=std::make_unique<NativeSameLevelDefaultProbeUpdateSlot>();slot=owner->defaultSlot.get();
            ReflectionProbeUpdateIdentity identity;identity.backend=reinterpret_cast<std::uintptr_t>(mD3D12Device);
            identity.provider=reinterpret_cast<std::uintptr_t>(this);identity.epoch=nextProbeSourceVersion();
            identity.defaultProbe=context.identity.sourceSerial;std::string diagnostic;
            owner->schedule.action(now);throttle.lastAction=now;
            const HRESULT hr=slot->coordinator.create(static_cast<ID3D12Device*>(mD3D12Device),
                static_cast<ID3D12CommandQueue*>(mD3D12Queue),scope,identity,owner->registry,&diagnostic);
            if(FAILED(hr)){owner->invalidate(diagnostic.empty()?"default-coordinator-create":diagnostic.c_str());return;}
            slot->report("ARMED","real native clear must retire before first original source capture");return;
        }
        auto& sink=sameLevelDefaultProbeViewerCapture();
        const auto byteLimit=nativeProbeSourceByteLimit(static_cast<ID3D12Device*>(mD3D12Device),context,"same-level-default");
        if(!byteLimit){owner->wait("default-source-memory-budget-unavailable",&context);return;}
        syncNativeProbeTextureCacheInvalidations();
        if(!sink.beginSameLevelDefault(context,scope.config,slot->coordinator.identity(),slot->coordinator.wantedGeneration(),byteLimit))
            {slot->report("CAPTURE_REJECTED",sink.diagnostic);sink.cancelSameLevelDefault();owner->onCaptureRejected(context.identity,context.frame,now);return;}
        slot->sourceCaptureActive=true;owner->schedule.captured(context.frame,now);
        throttle.capturedFrame=context.frame;throttle.lastAction=now;
        manager.firedodoEnableSourceSelectionObservation(true);
    }
    catch(const std::exception& error){if(owner)owner->invalidate(error.what());}
#endif
}

void FiredodoRenderBridge::captureNativeSameLevelDefaultProbeSourceCamera()
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    auto& sink=sameLevelDefaultProbeViewerCapture();if(!sink.sameLevelMode)return;
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
    auto& manager=gPipeline.mReflectionMapManager;const auto& context=manager.firedodoCurrentSource();
    if(!owner || owner->invalidated || !owner->defaultSlot || !owner->defaultSlot->sourceCaptureActive ||
        !sink.sameLevelDefault || !(context==sink.sameLevelDefault->source) ||
        !manager.firedodoSourceIdentityCurrent(context.identity))
        {sink.fail("same-level-default-camera-source-scope");return;}
    ReflectionProbeFaceObservation observed;auto* camera=LLViewerCamera::getInstance();
    observed.frame=LLFrameTimer::getFrameCount();observed.camera=reinterpret_cast<std::uintptr_t>(camera);
    observed.face=context.face;observed.phase=context.phase;
    observed.profile=reflectionProbeSourceProfile(sink.sameLevelDefault->config,context.phase);
    GLint viewport[4]{};glGetIntegerv(GL_VIEWPORT,viewport);gGL.syncMatrices();
    observed.extent={viewport[2]>0?static_cast<U32>(viewport[2]):0,viewport[3]>0?static_cast<U32>(viewport[3]):0};
    const auto projection=get_current_projection();
    for(unsigned i=0;i<16;++i){observed.view[i]=static_cast<float>(gGLModelView[i]);observed.projection[i]=glm::value_ptr(projection)[i];}
    for(unsigned i=0;i<3;++i)observed.origin[i]=camera->getOrigin().mV[i];
    observed.nearClip=camera->getNear();observed.farClip=camera->getFar();
    if(!gCubeSnapshot || LLPipeline::sReflectionRender || LLPipeline::sShadowRender || LLPipeline::sRenderingHUDs ||
        LLPipeline::sImpostorRender || viewport[0] || viewport[1] || glGetError()!=GL_NO_ERROR ||
        !sink.cameraSameLevelDefault(observed))sink.fail("same-level-default-effective-camera");
#endif
}

void FiredodoRenderBridge::finishNativeSameLevelDefaultProbeSourceFace(bool rendered)
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    auto& sink=sameLevelDefaultProbeViewerCapture();if(!sink.sameLevelMode)return;
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
    auto* slot=owner?owner->defaultSlot.get():nullptr;
    auto& manager=gPipeline.mReflectionMapManager;
    const ProbeSourceIdentity attemptedSource=sink.sameLevelDefault?
        sink.sameLevelDefault->source.identity:(owner?owner->defaultSource:ProbeSourceIdentity{});
    const Id attemptedFrame=sink.sameLevelDefault?
        sink.sameLevelDefault->source.frame:static_cast<Id>(LLFrameTimer::getFrameCount());
    bool captureQueued=false,captureRejected=false;
    try
    {
        if(!slot || !slot->sourceCaptureActive || !rendered || !gCubeSnapshot || sink.failed || !sink.sameLevelDefault ||
            sink.terrainPool || !(manager.firedodoCurrentSource()==sink.sameLevelDefault->source) ||
            !manager.firedodoSourceSelectionCurrent(sink.sameLevelDefault->selection))
            sink.fail("same-level-default-incomplete-source-render");
        if(!sink.failed)
        {
            auto& face=*sink.sameLevelDefault;
            for(auto pass:{ReflectionProbeSourcePass::Sun,ReflectionProbeSourcePass::Moon,ReflectionProbeSourcePass::Clouds,
                ReflectionProbeSourcePass::Terrain,ReflectionProbeSourcePass::Water})
                if(!face.scene.census.pass(pass).observed)sink.complete(pass,true);
            for(auto& batch:face.scene.terrain)batch.lighting=face.scene.lighting;
            std::size_t bytes=0;std::string diagnostic;
            if(!probeDefaultCapturedFacePayload(face,bytes,face.payloadByteLimit)){sink.fail("same-level-default-final-payload-limit");}
            else
            {
                face.payloadBytes=bytes;
                if(!validateProbeDefaultCapturedFace(face,&diagnostic))sink.fail(diagnostic.c_str());
                else
                {
                    for(const auto& selected:face.selection.rows)
                    {
                        auto found=std::find_if(slot->selectedSources.begin(),slot->selectedSources.end(),[&](const auto& old){
                            return old.sourceSerial==selected.sourceSerial || old.cubeIndex==selected.cubeIndex;});
                        if(found!=slot->selectedSources.end()){if(*found!=selected){sink.fail("default-selected-source-version");break;}}
                        else {if(slot->selectedSources.size()>=258){sink.fail("default-selected-source-limit");break;}
                            slot->selectedSources.push_back(selected);}
                        if(selected.cubeIndex>0 && owner->schedule.localSize()<NativeLocalProbeSchedule::maxSources &&
                            !owner->schedule.retain(selected)){sink.fail("default-selected-neighbor-alias");break;}
                    }
                    if(!sink.failed)
                    {
                        std::shared_ptr<const ProbeDefaultCapturedFace> captured(std::move(sink.sameLevelDefault));
                        const auto scope=nativeSameLevelDefaultProbeScope(captured->source.identity,mNativeImpostorBackendEpoch);
                        const auto offered=slot->coordinator.offer(captured,scope,&diagnostic);
                        captureQueued=offered==NativeLocalProbeUpdateCheck::Accepted;
                        captureRejected=!captureQueued;
                        if(captureQueued && captured->source.phase==ReflectionProbeSourcePhase::Direct && !captured->source.face)
                            slot->activeCycleSource=captured->source;
                        slot->report(captureQueued?"CAPTURE_QUEUED":"CAPTURE_REJECTED",diagnostic);
                    }
                }
            }
        }
        if(sink.failed && slot){captureRejected=true;slot->report("CAPTURE_REJECTED",sink.diagnostic);}
    }
    catch(const std::exception& error){if(owner)owner->invalidate(error.what());}
    if(slot)slot->sourceCaptureActive=false;
    if(owner && !owner->invalidated && attemptedSource.valid())
    {
        if(captureRejected)owner->onCaptureRejected(attemptedSource,attemptedFrame,LLFrameTimer::getElapsedSeconds());
    }
    manager.firedodoEnableSourceSelectionObservation(false);sink.cancelSameLevelDefault();
#else
    (void)rendered;
#endif
}

firedodo_native::NativeProbeSourceRefreshRequest FiredodoRenderBridge::nativeLocalProbeRefreshRequest()
{
    using namespace firedodo_native;
    NativeProbeSourceRefreshRequest request;
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
    if(!nativeProbeSourceUpdatesRequested() || !owner || owner->invalidated)return request;
    const F64 now=LLFrameTimer::getElapsedSeconds();
    owner->updateScheduleSelection(now);
    const auto* source=owner->schedule.next();
    if(!source || owner->sourcePublishedComplete(*source) || !owner->schedule.cooldownExpired(*source,now))return request;
    request.source=*source;request.resolution=owner->scope.config.resolution;
    request.probeLevel=owner->scope.config.probeLevel;request.sourceExtent=owner->scope.config.sourceExtent();
    if(source->cubeIndex==0 && owner->defaultSlot)
    {request.phase=owner->defaultSlot->coordinator.wantedPhase();request.face=owner->defaultSlot->coordinator.wantedFace();}
    else if(auto* slot=owner->selected())
    {request.phase=slot->coordinator.wantedPhase();request.face=slot->coordinator.wantedFace();}
    // Keep requesting real stock revisits through native clear/filter/fence
    // waits and capture throttles. Requiring a ready capture here would keep
    // missing Direct0 and strand an otherwise valid source indefinitely.
    return request;
}

void FiredodoRenderBridge::observeNativeLocalProbeRefresh(
    const firedodo_native::NativeProbeSourceRefreshRequest& request,
    firedodo_native::NativeProbeSourceRefreshCheck check,bool preferred)
{
    using namespace firedodo_native;
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
    if(!owner || owner->invalidated || !owner->schedule.selected(request.source))return;
    switch(check)
    {
    case NativeProbeSourceRefreshCheck::Ready:
        if(preferred)owner->report("REFRESH_SELECTED","requested source selected for next whole stock cycle; original face and phase cursor retained");
        if(owner->queuedFaces())owner->wait("queued-source-face");
        else if(owner->nativeFlights())owner->wait("native-source-or-filter-fence");
        else if(!preferred)owner->wait("ordinary-local-fairness-turn");
        return;
    case NativeProbeSourceRefreshCheck::ActiveStockCycle:
    case NativeProbeSourceRefreshCheck::DefaultPriority:
    case NativeProbeSourceRefreshCheck::Paused:
        owner->wait(nativeProbeSourceRefreshReason(check));return;
    default:
        owner->invalidate(nativeProbeSourceRefreshReason(check));return;
    }
}

void FiredodoRenderBridge::beginNativeLocalProbeSource()
{
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive()) return;
    using namespace firedodo_native;
    const bool explicitCapture=gSavedSettings.getBOOL("RenderExperimentalD3D12NativeLocalPbrCaptureOnce");
    const bool continuous=nativeProbeSourceUpdatesRequested();
    if(!explicitCapture && !continuous)return;
    auto& manager=gPipeline.mReflectionMapManager;
    const auto& context=manager.firedodoCurrentSource();
    const S32 level=gSavedSettings.getS32("RenderReflectionProbeLevel");
    if(!context.valid()||context.defaultEnvironment||level<1||level>3||context.resetFade!=1.f)return;
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
    NativeLocalProbeUpdateSlot* slot=nullptr;
    if(!explicitCapture && !nativeProbeSourceArmReady(owner,context,static_cast<U32>(level)))return;
    if(explicitCapture)
    {
        if(owner)if(auto* prior=owner->capturing())prior->sourceCaptureActive=false;
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeLocalPbrCaptureOnce",false);
    }
    else
    {
        const F64 now=LLFrameTimer::getElapsedSeconds();auto& throttle=nativeLocalProbeUpdateThrottle();
        if(!throttle.allows(context.frame,now))
        {reportNativeProbeSourceGate(owner,context,"capture-quarter-second-throttle");return;}
        try
        {
            if(!owner)
            {
                // An incomplete stock cycle is never relabelled as face zero.
                if(context.phase!=ReflectionProbeSourcePhase::Direct || context.face)return;
                throttle.lastAction=now;
                if(!initD3D12Backend())return;
                const auto scope=nativeLocalProbeUpdateScope(context.identity,mNativeImpostorBackendEpoch);
                if(!scope.valid())return;
                auto next=std::make_unique<NativeLocalProbeUpdateOwner>();
                next->device=mD3D12Device;next->queue=mD3D12Queue;next->scope=scope;
                next->registry=std::make_shared<NativeProbePublicationRegistry>();std::string diagnostic;
                next->slots.reserve(NativeLocalProbeSchedule::maxSources);
                if(!next->schedule.retain(context.identity) ||
                    next->registry->reset(static_cast<ID3D12Device*>(mD3D12Device),
                        static_cast<ID3D12CommandQueue*>(mD3D12Queue),reinterpret_cast<std::uintptr_t>(mD3D12Device),
                        reinterpret_cast<std::uintptr_t>(this),context.identity.managerEpoch,&diagnostic)!=NativeProbeRegistryCheck::Ready)
                    return;
                mNativeLocalProbeUpdate=next.release();owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
                owner->report("ARMED","bounded source round robin; exact selected rows receive typed neutral native bootstrap only");
            }
            const auto scope=nativeLocalProbeUpdateScope(context.identity,mNativeImpostorBackendEpoch);
            if(owner->invalidated || owner->device!=mD3D12Device || owner->queue!=mD3D12Queue || !scope.valid() ||
                owner->scope.source.managerEpoch!=scope.source.managerEpoch || owner->scope.backendEpoch!=scope.backendEpoch ||
                !(owner->scope.config==scope.config) || owner->scope.hdr!=scope.hdr)
            {owner->wait("local-source-scope-not-current",&context);return;}
            owner->updateScheduleSelection(now);
            slot=owner->find(context.identity);
            if(slot && owner->sourcePublishedComplete(context.identity) && !slot->coordinator.cycleActive() &&
                slot->matchesPublishedSource(context))return;
            if(!owner->schedule.selected(context.identity))
            {if(!owner->sourcePublishedComplete(context.identity))owner->wait("different-selected-source",&context);return;}
            // wants() also observes changed frozen EEP context while a packet
            // or source fence is held. Admission budgets must not hide that
            // cancellation observation behind an otherwise-busy queue.
            if(slot && (slot->invalidated || !slot->coordinator.scope().matches(scope) || !slot->coordinator.wants(context)))
            {owner->wait("coordinator-wanted-face-phase-or-retirement",&context);return;}
            if(!owner->schedule.captureAllowed(context.identity,context.frame,now,owner->queuedFaces(),owner->nativeFlights()))
            {owner->wait("global-queued-face-fence-or-capture-throttle",&context);return;}
            if(!slot)
            {
                if(context.phase!=ReflectionProbeSourcePhase::Direct || context.face ||
                    owner->slots.size()>=NativeLocalProbeSchedule::maxSources)return;
                // Install ownership before create: its internal native clear is
                // a real job and an uncertain submit must survive exceptions.
                owner->slots.push_back(std::make_unique<NativeLocalProbeUpdateSlot>());slot=owner->slots.back().get();
                ReflectionProbeUpdateIdentity identity;identity.backend=reinterpret_cast<std::uintptr_t>(mD3D12Device);
                identity.provider=reinterpret_cast<std::uintptr_t>(this);identity.epoch=nextProbeSourceVersion();
                identity.defaultProbe=context.identity.sourceSerial;std::string diagnostic;
                owner->schedule.action(now);throttle.lastAction=now;
                const HRESULT hr=slot->coordinator.create(static_cast<ID3D12Device*>(mD3D12Device),
                    static_cast<ID3D12CommandQueue*>(mD3D12Queue),scope,identity,owner->registry,&diagnostic);
                if(FAILED(hr))
                {
                    owner->invalidate("coordinator-create-failed");
                    LL_WARNS("Firedodo") << "NativeLocalProbeUpdate CREATE_FAIL hr=" << std::hex << hr << std::dec
                        << " reason=" << diagnostic << " ordinaryConsumerSwitch=0" << LL_ENDL;return;
                }
                slot->report("ARMED","stable source owner; native bootstrap clear retires before any capture");return;
            }
        }
        catch(const std::exception& error){if(owner)owner->invalidate(error.what());return;}
    }
    auto& sink=probePbrViewerCapture();
    // The explicit CPU source trigger may precede any continuous native owner.
    // Initialize only the existing standard backend for this named request.
    if(explicitCapture && !initD3D12Backend())
    {
        LL_WARNS("Firedodo") << "NativeLocalPbrSource REJECT reason=source-memory-budget-backend-unavailable" << LL_ENDL;return;
    }
    const auto byteLimit=nativeProbeSourceByteLimit(static_cast<ID3D12Device*>(mD3D12Device),context,
        explicitCapture?"explicit-local":"continuous-local");
    if(!byteLimit)
    {
        if(owner && !explicitCapture)owner->wait("local-source-memory-budget-unavailable",&context);
        else LL_WARNS("Firedodo") << "NativeLocalPbrSource REJECT reason=source-memory-budget-unavailable" << LL_ENDL;
        return;
    }
    syncNativeProbeTextureCacheInvalidations();
    if(!sink.begin(context,static_cast<U32>(level),ReflectionProbeSourceDomain::BoundedEnvironmentGeometry,byteLimit)) {
        LL_WARNS("Firedodo") << "NativeLocalPbrSource REJECT reason=source-context-or-payload-busy" << LL_ENDL;return;
    }
    if(!explicitCapture)
    {
        slot->sourceCaptureActive=true;const F64 now=LLFrameTimer::getElapsedSeconds();owner->schedule.captured(context.frame,now);
        auto& throttle=nativeLocalProbeUpdateThrottle();throttle.capturedFrame=context.frame;throttle.lastAction=now;
    }
    localProbeEnvironmentCapture().cancelLocalEnvironment();
    manager.firedodoEnableSourceSelectionObservation(true);
#endif
}

void FiredodoRenderBridge::captureNativeLocalProbeSourceCamera()
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    auto& sink=probePbrViewerCapture();if(!sink.pending())return;
    auto& manager=gPipeline.mReflectionMapManager;
    const auto& context=manager.firedodoCurrentSource();
    ReflectionProbeFaceObservation observed;auto* camera=LLViewerCamera::getInstance();
    observed.frame=LLFrameTimer::getFrameCount();observed.camera=reinterpret_cast<std::uintptr_t>(camera);
    observed.face=context.face;observed.phase=context.phase;
    observed.profile=reflectionProbeSourceProfile(sink.current()->config,context.phase);
    GLint viewport[4]{};glGetIntegerv(GL_VIEWPORT,viewport);gGL.syncMatrices();
    observed.extent={viewport[2]>0?static_cast<U32>(viewport[2]):0,viewport[3]>0?static_cast<U32>(viewport[3]):0};
    const auto projection=get_current_projection();
    for(unsigned i=0;i<16;++i){observed.view[i]=static_cast<float>(gGLModelView[i]);observed.projection[i]=glm::value_ptr(projection)[i];}
    for(unsigned i=0;i<3;++i)observed.origin[i]=camera->getOrigin().mV[i];
    observed.nearClip=camera->getNear();observed.farClip=camera->getFar();
    if(!gCubeSnapshot||LLPipeline::sReflectionRender||LLPipeline::sShadowRender||LLPipeline::sRenderingHUDs||
        LLPipeline::sImpostorRender||viewport[0]||viewport[1]||glGetError()!=GL_NO_ERROR||
        !manager.firedodoSourceIdentityCurrent(context.identity)||!sink.camera(context,observed))
        sink.fail(PbrMeshMode::Opaque,"local-pbr-effective-camera");
    if(sink.active() && sink.capturesEnvironment() &&
        !localProbeEnvironmentCapture().beginLocalEnvironment(observed))
        sink.fail(PbrMeshMode::Opaque,"local-environment-effective-camera");
#endif
}

void FiredodoRenderBridge::finishNativeLocalProbeSource()
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    auto& sink=probePbrViewerCapture();if(!sink.pending())return;
    auto& manager=gPipeline.mReflectionMapManager;
    // The outer manager call is cancellation/cleanup only if cubeSnapshot
    // returned without the in-camera seal. Its cull maps are no longer valid.
    if(!gCubeSnapshot)
    {
        sink.fail(PbrMeshMode::Opaque,"local-pbr-source-returned-without-camera-seal");
        sink.cancelCurrent();manager.firedodoEnableSourceSelectionObservation(false);
        localProbeEnvironmentCapture().cancelLocalEnvironment();
        if(auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate))
            if(auto* slot=owner->capturing())
            {
                slot->sourceCaptureActive=false;
                slot->report("CAPTURE_REJECTED",sink.diagnostic());
                if(!owner->invalidated)
                    owner->onCaptureRejected(slot->coordinator.scope().source,
                        static_cast<Id>(LLFrameTimer::getFrameCount()),LLFrameTimer::getElapsedSeconds());
            }
        LL_WARNS("Firedodo") << "NativeLocalPbrSource FAIL reason=" << sink.diagnostic()
            << " fullSceneComplete=0 nativeReplayReady=0" << LL_ENDL;
        return;
    }
    // A pool with no submitted map is an explicitly observed empty bounded
    // contribution. This says nothing about GLTFSceneManager or other pools.
    const U32 types[]{LLRenderPass::PASS_GLTF_PBR,LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK};
    for(unsigned mode=0;mode<2&&sink.active();++mode)
        if(!sink.current()->batches[mode].observed&&
            gPipeline.beginRenderMap(types[mode])==gPipeline.endRenderMap(types[mode])&&
            gPipeline.beginRenderMap(types[mode]+1)==gPipeline.endRenderMap(types[mode]+1))
            sink.empty(mode?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque,0);
    if(sink.capturesSimple())
    {
        const U32 simpleTypes[]{LLRenderPass::PASS_SIMPLE,LLRenderPass::PASS_ALPHA_MASK};
        const U32 riggedTypes[]{LLRenderPass::PASS_SIMPLE_RIGGED,LLRenderPass::PASS_ALPHA_MASK_RIGGED};
        for(unsigned mode=0;mode<2&&sink.active();++mode)
            if(!sink.current()->simpleBatches[mode].observed&&
                gPipeline.beginRenderMap(simpleTypes[mode])==gPipeline.endRenderMap(simpleTypes[mode])&&
                gPipeline.beginRenderMap(riggedTypes[mode])==gPipeline.endRenderMap(riggedTypes[mode]))
                sink.emptySimple(mode?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple,0);
    }
    if(sink.active() && sink.capturesLegacy() && !sink.current()->legacyBatch.observed)
    {
        // Match LLDrawPoolMaterials' 12 static and 12 rigged deferred maps.
        // Blend maps belong to the alpha pool and are not part of this census.
        const U32 materialTypes[]{LLRenderPass::PASS_MATERIAL,LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
            LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,LLRenderPass::PASS_SPECMAP,
            LLRenderPass::PASS_SPECMAP_MASK,LLRenderPass::PASS_SPECMAP_EMISSIVE,
            LLRenderPass::PASS_NORMMAP,LLRenderPass::PASS_NORMMAP_MASK,LLRenderPass::PASS_NORMMAP_EMISSIVE,
            LLRenderPass::PASS_NORMSPEC,LLRenderPass::PASS_NORMSPEC_MASK,LLRenderPass::PASS_NORMSPEC_EMISSIVE};
        bool empty=true;
        for(const auto type:materialTypes)
            if(gPipeline.beginRenderMap(type)!=gPipeline.endRenderMap(type) ||
                gPipeline.beginRenderMap(type+1)!=gPipeline.endRenderMap(type+1))
                {empty=false;break;}
        if(empty)sink.emptyLegacy(0);
    }
    if(sink.capturesFullbright())
    {
        // Only the ordinary fullbright pools are covered. Fullbright-shiny
        // and GLTF unlit remain separate contributions, even with empty maps.
        const U32 fullbrightTypes[]{LLRenderPass::PASS_FULLBRIGHT,LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK};
        const U32 riggedTypes[]{LLRenderPass::PASS_FULLBRIGHT_RIGGED,LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED};
        for(unsigned mode=0;mode<2 && sink.active();++mode)
            if(!sink.current()->fullbrightBatches[mode].observed &&
                gPipeline.beginRenderMap(fullbrightTypes[mode])==gPipeline.endRenderMap(fullbrightTypes[mode]) &&
                gPipeline.beginRenderMap(riggedTypes[mode])==gPipeline.endRenderMap(riggedTypes[mode]))
                sink.emptyFullbright(mode!=0,3u);
    }
    if(sink.active() && sink.capturesShiny() && !sink.current()->shinyBatch.observed &&
        gPipeline.beginRenderMap(LLRenderPass::PASS_FULLBRIGHT_SHINY)==gPipeline.endRenderMap(LLRenderPass::PASS_FULLBRIGHT_SHINY) &&
        gPipeline.beginRenderMap(LLRenderPass::PASS_FULLBRIGHT_SHINY_RIGGED)==gPipeline.endRenderMap(LLRenderPass::PASS_FULLBRIGHT_SHINY_RIGGED))
        sink.emptyShiny(3u);
    if(sink.active() && sink.capturesBump() && !sink.current()->bumpBatch.observed &&
        gPipeline.beginRenderMap(LLRenderPass::PASS_BUMP)==gPipeline.endRenderMap(LLRenderPass::PASS_BUMP) &&
        gPipeline.beginRenderMap(LLRenderPass::PASS_BUMP_RIGGED)==gPipeline.endRenderMap(LLRenderPass::PASS_BUMP_RIGGED))
        sink.emptyBump(3u);
    if(sink.active() && sink.capturesPostBump() && !sink.current()->postBumpBatch.observed &&
        gPipeline.beginRenderMap(LLRenderPass::PASS_POST_BUMP)==gPipeline.endRenderMap(LLRenderPass::PASS_POST_BUMP) &&
        gPipeline.beginRenderMap(LLRenderPass::PASS_POST_BUMP_RIGGED)==gPipeline.endRenderMap(LLRenderPass::PASS_POST_BUMP_RIGGED))
        sink.emptyPostBump(3u);
    if(sink.active() && sink.capturesEnvironment())
    {
        auto& environment=localProbeEnvironmentCapture();
        if(environment.scene())for(auto& batch:environment.scene()->terrain)batch.lighting=sink.current()->lighting;
        if(!environment.finishLocalEnvironment())sink.fail(PbrMeshMode::Opaque,"local-environment-incomplete");
    }
    const auto context=manager.firedodoCurrentSource();
    const auto& selection=manager.firedodoSourceSelection();
    const bool current=manager.firedodoSourceSelectionCurrent(selection);
    if(!current)sink.fail(PbrMeshMode::Opaque,"local-pbr-source-selection-changed");
    const bool captured=sink.finish(context,selection);
    localProbeEnvironmentCapture().cancelLocalEnvironment();
    manager.firedodoEnableSourceSelectionObservation(false);
    const auto face=sink.sealed();
    LL_INFOS("Firedodo") << "NativeLocalPbrSource " << (captured?"CAPTURED":"FAIL")
        << " serial=" << context.identity.sourceSerial << " slotRevision=" << context.identity.slotRevision
        << " propertyRevision=" << context.identity.propertyRevision << " cube=" << context.identity.cubeIndex
        << " face=" << context.face << " bounce=" << (context.phase==ReflectionProbeSourcePhase::Bounce)
        << " opaqueDraws=" << (captured?face->batches[0].drawn:0)
        << " maskDraws=" << (captured?face->batches[1].drawn:0)
        << " simpleDraws=" << (captured?face->simpleBatches[0].drawn:0)
        << " simpleMaskDraws=" << (captured?face->simpleBatches[1].drawn:0)
        << " legacyDraws=" << (captured?face->legacyBatch.drawn:0)
        << " legacySeenPasses=" << (captured?face->legacyBatch.seenPasses:0)
        << " fullbrightDraws=" << (captured?face->fullbrightBatches[0].drawn:0)
        << " fullbrightMaskDraws=" << (captured?face->fullbrightBatches[1].drawn:0)
        << " fullbrightPhysicalDraws=" << (captured?face->fullbrightBatches[0].physicalDraws:0)
        << " fullbrightMaskPhysicalDraws=" << (captured?face->fullbrightBatches[1].physicalDraws:0)
        << " shinyDraws=" << (captured?face->shinyBatch.drawn:0)
        << " shinyPhysicalDraws=" << (captured?face->shinyBatch.physicalDraws:0)
        << " bumpDraws=" << (captured?face->bumpBatch.drawn:0)
        << " postBumpDraws=" << (captured?face->postBumpBatch.drawn:0)
        << " environmentDraws=" << (captured?probeEnvironmentDrawCount(face->environment):0)
        << " bytes=" << (captured?face->payloadBytes:0)
        << " fullSceneComplete=0 nativeReplayReady=0 sourceImageImports=0 probeImageImports=0 reason="
        << sink.diagnostic() << LL_ENDL;
    if(auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate))
        if(auto* slot=owner->capturing())
        {
            slot->sourceCaptureActive=false;
            if(captured && face)
            {
                try
                {
                    std::string diagnostic;const auto scope=nativeLocalProbeUpdateScope(context.identity,mNativeImpostorBackendEpoch);
                    if(owner->invalidated || !slot->retainSelection(*face))owner->invalidate("captured-selection-version-changed");
                    else
                    {
                        const auto offered=slot->coordinator.offer(face,scope,&diagnostic);
                        if(offered==NativeLocalProbeUpdateCheck::Accepted)
                        {
                            if(context.phase==ReflectionProbeSourcePhase::Direct && !context.face)
                                slot->activeCycleSource=context;
                            // Candidate identities come only from this sealed
                            // actual source-eye selector. Default is a separate
                            // scheduled role; rows beyond the eight-local cap
                            // remain neutral source-only dependencies.
                            for(const auto& source:face->selection.rows)
                                if(source.cubeIndex==0)
                                {
                                    if(owner->defaultSource.valid() && owner->defaultSource!=source)
                                    {owner->invalidate("captured-default-source-version-changed");break;}
                                    owner->defaultSource=source;
                                    if(!owner->schedule.retainDefault(source))
                                    {owner->invalidate("captured-default-scheduler-alias");break;}
                                }
                                else if(owner->schedule.localSize()<NativeLocalProbeSchedule::maxSources)
                                    if(!owner->schedule.retain(source))
                                    {owner->invalidate("captured-neighbor-source-alias");break;}
                        }
                        slot->report(offered==NativeLocalProbeUpdateCheck::Accepted?"CAPTURE_QUEUED":"CAPTURE_REJECTED",diagnostic);
                        if(offered!=NativeLocalProbeUpdateCheck::Accepted && !owner->invalidated)
                            owner->onCaptureRejected(context.identity,context.frame,LLFrameTimer::getElapsedSeconds());
                    }
                }
                catch(const std::exception& error){owner->invalidate(error.what());}
                // Only this continuous packet is handed off; an explicit
                // one-shot keeps its existing sealed diagnostic ownership.
                sink.takeSealed(face->ticket);
            }
            else
            {
                slot->report("CAPTURE_REJECTED",sink.diagnostic());
                if(!owner->invalidated)
                    owner->onCaptureRejected(slot->coordinator.scope().source,context.frame,LLFrameTimer::getElapsedSeconds());
            }
        }
#endif
}

bool firedodoIsNativeProbeCaptureActiveOrRequested() noexcept
{
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive())
    {
        return false;
    }
    using namespace firedodo_native;
    static LLCachedControl<bool> sNativeDefaultProbeCaptureOnce(gSavedSettings, "RenderExperimentalD3D12NativeDefaultProbeCaptureOnce", false);
    static LLCachedControl<bool> sNativeLocalPbrCaptureOnce(gSavedSettings, "RenderExperimentalD3D12NativeLocalPbrCaptureOnce", false);
    static LLCachedControl<bool> sNativeLocalProbeUpdates(gSavedSettings, "RenderExperimentalD3D12NativeLocalProbeUpdates", false);
    static LLCachedControl<bool> sNativeSceneProbes(gSavedSettings, "RenderExperimentalD3D12NativeSceneProbes", false);
    if (sNativeDefaultProbeCaptureOnce()
        || sNativeLocalPbrCaptureOnce()
        || sNativeLocalProbeUpdates()
        || sNativeSceneProbes())
    {
        return true;
    }
    const auto& defaultQueue = reflectionProbeViewerCapture().queue;
    if (defaultQueue.armed() && !defaultQueue.complete())
    {
        return true;
    }
    if (sameLevelDefaultProbeViewerCapture().sameLevelMode)
    {
        return true;
    }
    if (probePbrViewerCapture().pending())
    {
        return true;
    }
    if (FiredodoRenderBridge::getInstance().nativeLocalProbeRefreshRequest().valid())
    {
        return true;
    }
    return false;
}

void FiredodoRenderBridge::pollNativeLocalProbeUpdates()
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);if(!owner)return;
    if(!nativeProbeSourceUpdatesRequested())
    {releaseNativeLocalProbeUpdates();return;}
    try
    {
        auto& manager=gPipeline.mReflectionMapManager;
        const auto current=nativeLocalProbeUpdateScope(owner->scope.source,mNativeImpostorBackendEpoch);
        if(!owner->invalidated)
        {
            if(owner->device!=mD3D12Device || owner->queue!=mD3D12Queue || !nativeProbeBankScopeMatches(owner->scope,current))
                owner->invalidate("backend-provider-manager-or-source-scope-changed");
            else
            {
                if(owner->defaultSource.valid() && !manager.firedodoSourceIdentityCurrent(owner->defaultSource))
                    owner->invalidate("retained-default-source-version-changed");
                for(std::size_t index=0;index<owner->schedule.size();++index)
                    if(!manager.firedodoSourceIdentityCurrent(*owner->schedule.at(index)))
                    {owner->invalidate("scheduled-source-version-changed");break;}
                for(const auto& slot:owner->slots)
                    for(const auto& source:slot->selectedSources)
                        if(!manager.firedodoSourceIdentityCurrent(source))
                        {owner->invalidate("retained-selection-source-version-changed");break;}
                if(owner->defaultSlot)for(const auto& source:owner->defaultSlot->selectedSources)
                    if(!manager.firedodoSourceIdentityCurrent(source))
                    {owner->invalidate("retained-default-selection-source-version-changed");break;}
            }
        }
        if(owner->invalidated)
        {
            releaseNativeLocalProbeUpdates();
            return;
        }
        const auto queued=owner->queuedFaces(),flights=owner->nativeFlights();
        if(queued>NativeLocalProbeSchedule::maxQueuedFaces || flights>NativeLocalProbeSchedule::maxNativeFlights)
        {owner->invalidate("global-source-packet-or-native-job-limit");return;}
        std::string diagnostic;
        if(owner->bootstrapAttempted && !owner->bootstrap.bootstrap().valid())
        {
            const HRESULT hr=owner->bootstrap.poll();
            if(FAILED(hr) && hr!=E_PENDING){owner->invalidate("neutral-bootstrap-clear-failed");return;}
            if(!owner->bootstrap.bootstrap().valid())return;
            owner->report("BOOTSTRAP_READY","real same-profile native zero RAD+IR clear fence retired; source feedback only, no complete scene");
        }
        if(queued && !owner->bootstrapAttempted)
        {
            // The first actual sealed selector supplies exact manager rows.
            // Its one retained CPU packet may wait for this single native
            // clear; no second capture or source/filter job is admitted.
            const F64 now=LLFrameTimer::getElapsedSeconds();auto& throttle=nativeLocalProbeUpdateThrottle();
            const Id frame=LLFrameTimer::getFrameCount();
            if(!NativeLocalProbeSchedule::sourceWorkAllowed(queued,owner->nativeFlights()) ||
                !owner->schedule.actionAllowed(frame,now) || !throttle.allows(frame,now))return;
            ReflectionProbeUpdateIdentity identity;identity.backend=reinterpret_cast<std::uintptr_t>(mD3D12Device);
            identity.provider=reinterpret_cast<std::uintptr_t>(this);identity.epoch=nextProbeSourceVersion();
            identity.defaultProbe=nextProbeSourceVersion();
            owner->bootstrapAttempted=true;owner->schedule.action(now);throttle.lastAction=now;
            const HRESULT hr=owner->bootstrap.create(static_cast<ID3D12Device*>(mD3D12Device),
                static_cast<ID3D12CommandQueue*>(mD3D12Queue),identity,owner->scope.source.managerEpoch,
                owner->scope.config,owner->scope.hdr);
            if(FAILED(hr)){owner->invalidate("neutral-bootstrap-create-failed");return;}
            owner->report("BOOTSTRAP_CLEAR_PENDING","one actual shared native clear job; retained original source packet unchanged");return;
        }
        if(nativeLocalProbeUpdateThrottle().capturedFrame==LLFrameTimer::getFrameCount())return;
        owner->updateScheduleSelection(LLFrameTimer::getElapsedSeconds());
        const auto* selectedSource=owner->schedule.next();
        if(selectedSource && selectedSource->cubeIndex==0)
        {
            auto* slot=owner->defaultSlot.get();
            if(!slot){owner->report("WAIT_ACTUAL_DEFAULT_SOURCE","next cycle requires actual default Direct0 source camera");return;}
            for(const auto& other:owner->slots)if(!other->coordinator.safeToRelease())
                {owner->invalidate("local-owner-in-flight-during-default-slot");return;}
            if(slot->coordinator.queuedFaces())
            {
                const auto check=slot->coordinator.ensureBootstrapForQueued(owner->bootstrap.bootstrap(),&diagnostic);
                if(check!=NativeProbeRegistryCheck::Ready)
                    {owner->invalidate(diagnostic.empty()?"default-selected-bootstrap-admission":diagnostic.c_str());return;}
            }
            const auto scope=nativeSameLevelDefaultProbeScope(slot->coordinator.scope().source,mNativeImpostorBackendEpoch);
            const HRESULT hr=slot->coordinator.poll(scope,&diagnostic);
            if(FAILED(hr) && hr!=E_PENDING)
                {owner->invalidate(diagnostic.empty()?"native-default-source-poll":diagnostic.c_str());return;}
            if(slot->coordinator.waitingForNativeDependencies())slot->report("WAIT_NATIVE_DEPENDENCIES",diagnostic);
            const auto publication=slot->coordinator.published();
            if(publication.valid() && publication.witness->generation!=slot->reportedGeneration)
            {
                slot->reportedGeneration=publication.witness->generation;slot->selectedSources.clear();
                slot->publishedSource=slot->activeCycleSource;
                slot->report("PUBLISHED","actual same-level default sky/terrain/water and observed post passes; native filters retired");
                if(!owner->schedule.completedCycle(slot->coordinator.scope().source))
                    {owner->invalidate("round-robin-completed-default-mismatch");return;}
                owner->updateScheduleSelection(LLFrameTimer::getElapsedSeconds());
                owner->report(owner->allScheduledSourcesComplete()?"ALL_SCHEDULED_SOURCES_COMPLETE":"ROUND_ROBIN_ADVANCED",
                    "real default row promoted to Complete; ordinary consumption remains disabled");
            }
            return;
        }
        if(owner->defaultSlot && !owner->defaultSlot->coordinator.safeToRelease())
            {owner->invalidate("default-owner-in-flight-during-local-slot");return;}
        auto* slot=owner->selected();
        if(!slot)
        {owner->report("WAIT_ACTUAL_SOURCE","round robin waits for the next retained neighbor's actual Direct0 invocation");return;}
        // Only the selected coordinator may poll an active cycle. Its producer
        // retires its old owner before submitting its next source/filter job;
        // no other coordinator or shared-clear producer is polled to submit.
        for(const auto& other:owner->slots)if(other.get()!=slot && !other->coordinator.safeToRelease())
        {owner->invalidate("nonselected-native-owner-still-in-flight");return;}
        if(slot->coordinator.queuedFaces())
        {
            const auto check=slot->coordinator.ensureBootstrapForQueued(owner->bootstrap.bootstrap(),&diagnostic);
            if(check!=NativeProbeRegistryCheck::Ready)
            {owner->invalidate(diagnostic.empty()?"exact-selected-bootstrap-admission":diagnostic.c_str());return;}
        }
        const auto scope=nativeLocalProbeUpdateScope(slot->coordinator.scope().source,mNativeImpostorBackendEpoch);
        const HRESULT hr=slot->coordinator.poll(scope,&diagnostic);
        if(FAILED(hr) && hr!=E_PENDING){owner->invalidate(diagnostic.empty()?"native-source-poll":diagnostic.c_str());return;}
        if(slot->coordinator.waitingForNativeDependencies())slot->report("WAIT_NATIVE_DEPENDENCIES",diagnostic);
        const auto publication=slot->coordinator.published();
        if(publication.valid() && publication.witness->generation!=slot->reportedGeneration)
        {
            slot->reportedGeneration=publication.witness->generation;slot->selectedSources.clear();
            slot->publishedSource=slot->activeCycleSource;
            slot->report("PUBLISHED","twelve real bounded source faces and both native filters retired; exact row promoted from bootstrap");
            if(!owner->schedule.completedCycle(slot->coordinator.scope().source))
            {owner->invalidate("round-robin-completed-source-mismatch");return;}
            owner->updateScheduleSelection(LLFrameTimer::getElapsedSeconds());
            owner->report(owner->allScheduledSourcesComplete()?"ALL_SCHEDULED_SOURCES_COMPLETE":"ROUND_ROBIN_ADVANCED",
                "complete publications retained; unrendered rows remain source-only bootstrap");
        }
    }
    catch(const std::exception& error){owner->invalidate(error.what());}
#endif
}

bool FiredodoRenderBridge::publishNativeLocalProbeDependency(const firedodo_native::ProbeSourceIdentity& source,
    const firedodo_native::ReflectionProbeUpdateIdentity& producer,const firedodo_native::ReflectionProbeUpdateConfig& config,
    const firedodo_native::ReflectionProbeNativeGeneration& publication,std::string* diagnostic)
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    const auto reject=[&](const char* reason){if(diagnostic)*diagnostic=reason;return false;};
    try
    {
        auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
        if(!owner || owner->invalidated || !nativeProbeSourceUpdatesRequested() ||
            owner->device!=mD3D12Device || owner->queue!=mD3D12Queue ||
            producer.backend!=reinterpret_cast<std::uintptr_t>(mD3D12Device) ||
            producer.provider!=reinterpret_cast<std::uintptr_t>(this) || producer.defaultProbe!=source.sourceSerial ||
            !gPipeline.mReflectionMapManager.firedodoSourceIdentityCurrent(source) ||
            !nativeProbeBankScopeMatches(owner->scope,nativeLocalProbeUpdateScope(owner->scope.source,mNativeImpostorBackendEpoch)) ||
            !reflectionProbeSourceStorageCompatible(owner->scope.config,config))
            return reject("local-update-dependency-current-native-scope");
        for(std::size_t index=0;index<owner->schedule.size();++index)
            if(owner->schedule.at(index)->sourceSerial==source.sourceSerial || owner->schedule.at(index)->cubeIndex==source.cubeIndex)
                return reject("local-update-dependency-owned-source");
        // The registry validates device, queue, exact complete witness and
        // compatible storage. Its original source domain is never relabelled.
        return owner->registry->publish(source,producer,config,publication,diagnostic)==NativeProbeRegistryCheck::Ready;
    }
    catch(...){return reject("local-update-dependency-ownership");}
#else
    (void)source; (void)producer; (void)config; (void)publication;
    if (diagnostic) *diagnostic = "local-probe-gl-unavailable";
    return false;
#endif
}

bool FiredodoRenderBridge::releaseNativeLocalProbeUpdates()
{
    auto* owner=static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);if(!owner)return true;
    owner->invalidate("disabled-or-backend-closing");
    try
    {
        if(owner->bootstrapAttempted && !owner->bootstrap.safeToRelease() && !owner->bootstrap.poisoned())owner->bootstrap.poll();
        for(const auto& slot:owner->slots)
            if(!slot->coordinator.safeToRelease() && !slot->coordinator.producer().poisoned())
            {std::string diagnostic;slot->coordinator.poll(slot->coordinator.scope(),&diagnostic);}
        if(owner->defaultSlot && !owner->defaultSlot->coordinator.safeToRelease() &&
            !owner->defaultSlot->coordinator.producer().poisoned())
            {std::string diagnostic;owner->defaultSlot->coordinator.poll(owner->defaultSlot->coordinator.scope(),&diagnostic);}
    }
    catch(...){return false;}
    if(!owner->safeToRelease())return false;
    firedodo_native::probePbrViewerCapture().clearTextureCache();
    delete owner;mNativeLocalProbeUpdate=nullptr;return true;
}

void FiredodoRenderBridge::captureNativeDefaultProbeSourceCamera()
{
#if !LL_WINDOWS
    captureNativeSameLevelDefaultProbeSourceCamera();
    using namespace firedodo_native;
    auto* owner=static_cast<NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource);
    if(!owner || !owner->context || owner->failed)return;
    if(!owner->scope.matches(nativeDefaultProbeViewerScope(mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this))) {
        owner->fail("source-camera-provider-scope-changed");return;
    }
    auto& sink=reflectionProbeViewerCapture();
    ReflectionProbeFaceObservation observed;
    auto* camera=LLViewerCamera::getInstance();
    observed.frame=LLFrameTimer::getFrameCount();observed.camera=reinterpret_cast<std::uintptr_t>(camera);
    observed.face=owner->face;observed.phase=owner->bounce?ReflectionProbeSourcePhase::Bounce:ReflectionProbeSourcePhase::Direct;
    observed.profile=reflectionProbeSourceProfile(owner->config,observed.phase);
    GLint viewport[4]={};glGetIntegerv(GL_VIEWPORT,viewport);gGL.syncMatrices();
    observed.extent={viewport[2]>0?static_cast<U32>(viewport[2]):0,viewport[3]>0?static_cast<U32>(viewport[3]):0};
    const glm::mat4 projection=get_current_projection();
    for(unsigned i=0;i<16;++i) {observed.view[i]=static_cast<float>(gGLModelView[i]);observed.projection[i]=glm::value_ptr(projection)[i];}
    for(unsigned i=0;i<3;++i)observed.origin[i]=camera->getOrigin().mV[i];
    observed.nearClip=camera->getNear();observed.farClip=camera->getFar();
    if(!gCubeSnapshot || viewport[0] || viewport[1] || owner->resetFade!=1.f || glGetError()!=GL_NO_ERROR) {
        owner->fail("source-camera-domain-or-effective-viewport");return;
    }
    ReflectionProbeSourceTicket ticket;
    const auto check=sink.queue.armed()?sink.queue.beginFace(owner->probe,observed,ticket):
        sink.queue.arm(owner->generation,owner->probe,observed,ticket);
    if(check!=ReflectionProbeSourceCheck::Ready || !sink.setTicket(ticket)) {
        owner->fail("source-camera-sequence-or-extent");return;
    }
    auto* source=sink.scene();source->baseDefaultAmbiance=owner->baseDefaultAmbiance;source->resetFade=owner->resetFade;
#endif
}

void FiredodoRenderBridge::finishNativeDefaultProbeSourceFace(bool rendered)
{
#if !LL_WINDOWS
    finishNativeSameLevelDefaultProbeSourceFace(rendered);
    using namespace firedodo_native;
    auto* owner=static_cast<NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource);
    if(!owner || !owner->context)return;
    owner->context=false;
    if(!owner->scope.matches(nativeDefaultProbeViewerScope(mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this))) {
        owner->fail("source-seal-provider-scope-changed");return;
    }
    auto& sink=reflectionProbeViewerCapture();auto* source=sink.scene();
    if(!rendered || sink.failed || !source || sink.terrainPool) {
        owner->fail(sink.diagnostic.empty()?"source-render-incomplete":sink.diagnostic.c_str());return;
    }
    // We reached the end of the actual default-mask render. An uninvoked
    // optional pool is a completed empty category, never missing draw data.
    for(auto pass:{ReflectionProbeSourcePass::Sun,ReflectionProbeSourcePass::Moon,
        ReflectionProbeSourcePass::Clouds,ReflectionProbeSourcePass::Terrain,ReflectionProbeSourcePass::Water})
        if(!source->census.pass(pass).observed)sink.complete(pass,true);
    const auto result=sink.queue.seal(sink.ticket);
    if(result!=ReflectionProbeSourceCheck::Ready) {
        LL_WARNS("Firedodo") << "NativeDefaultProbeSource SEAL_FAIL check=" << static_cast<unsigned>(result)
            << " face=" << owner->face << " bounce=" << owner->bounce
            << " skyDomes=" << source->skyDomes.size() << " skyBodies=" << source->skyBodies.size()
            << " terrainBatches=" << source->terrain.size() << " waterBatches=" << source->water.size()
            << " waterSamplingCaptured=" << source->waterSampling.captured
            << " waterSamplingValid=" << source->waterSampling.valid()
            << " waterDepthUnused=" << source->waterSampling.depthUnused
            << " copySamplingCaptured=" << source->waterCopySampling.captured
            << " copySamplingValid=" << source->waterCopySampling.valid()
            << " copyDepthUnused=" << source->waterCopySampling.depthUnused
            << " checkpointFormats=" << source->waterCheckpointColorFormat << ',' << source->waterCheckpointDepthFormat
            << " checkpointExtent=" << source->waterCheckpointExtent.width << ',' << source->waterCheckpointExtent.height
            << " lightingValid=" << source->lighting.valid() << " preExposure=" << source->lighting.preExposure
            << " skyPolicyValid=" << source->skyPolicy.valid()
            << " classicModes=" << source->skyPolicy.classicMode << ',' << source->lighting.classicMode
            << " pbrEnabled=" << source->pbrLighting.probesEnabled
            << " maxLod=" << source->pbrLighting.maxProbeLod << ',' << owner->config.radianceMipLevels()-1
            << " defaultRadius=" << source->pbrLighting.defaultProbeRadius
            << " influenceIndex=" << source->defaultProbeInfluence.index[0] << ',' << source->defaultProbeInfluence.index[1]
            << ',' << source->defaultProbeInfluence.index[2] << ',' << source->defaultProbeInfluence.index[3]
            << " exclusionReady=" << source->exclusion.ready()
            << " exclusionExtent=" << source->exclusionExtent.width << ',' << source->exclusionExtent.height << LL_ENDL;
        const auto finiteValues=[](const auto& values) {
            for(const auto value:values)if(!std::isfinite(value))return false;return true;
        };
        const auto& pbr=source->pbrLighting;
        const auto& influence=source->defaultProbeInfluence;
        LL_WARNS("Firedodo") << "NativeDefaultProbeSource SEAL_VALUES frame=" << source->observation.frame
            << " skyPolicyFrame=" << source->skyPolicy.frameId
            << " skyPolicyExtent=" << source->skyPolicy.extent.width << ',' << source->skyPolicy.extent.height
            << " baseAmbiance=" << source->baseDefaultAmbiance << " resetFade=" << source->resetFade
            << " pbrFrame=" << pbr.frame << " class2=" << pbr.class2CpuSky
            << " cpuRadiance=" << pbr.radiance.ready() << ',' << pbr.radiance.valueCount()
            << " cpuIrradiance=" << pbr.irradiance.ready() << ',' << pbr.irradiance.valueCount()
            << " scales=" << pbr.irradianceScale << ',' << pbr.radianceScale
            << " inverseFinite=" << finiteValues(pbr.inverseProjection)
            << " environmentFinite=" << finiteValues(pbr.environmentTransform)
            << " centerFinite=" << finiteValues(pbr.defaultProbeCenterEye)
            << " sphere=" << influence.sphere[0] << ',' << influence.sphere[1] << ','
            << influence.sphere[2] << ',' << influence.sphere[3]
            << " center=" << pbr.defaultProbeCenterEye[0] << ',' << pbr.defaultProbeCenterEye[1] << ','
            << pbr.defaultProbeCenterEye[2] << " sphereFinite=" << finiteValues(influence.sphere)
            << " influenceParameters=" << influence.parameters[0] << ',' << influence.parameters[1] << ','
            << influence.parameters[2] << ',' << influence.parameters[3]
            << " parametersFinite=" << finiteValues(influence.parameters) << " neighbors=" << influence.neighbors.size()
            << " brdfCheck=" << static_cast<unsigned>(pbr.brdf.validate())
            << " exclusionFrame=" << source->exclusion.identity().frame
            << " exclusionOwnExtent=" << source->exclusion.extent().width << ',' << source->exclusion.extent().height
            << " absorptionPresent=" << source->waterAbsorption.has_value() << LL_ENDL;
        if(source->waterAbsorption) {
            const auto& absorption=*source->waterAbsorption;
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource SEAL_ABSORPTION valid=" << absorption.valid()
                << " frame=" << absorption.frame << " extent=" << absorption.extent.width << ',' << absorption.extent.height << LL_ENDL;
        }
        for(unsigned index=0;index<source->skyDomes.size() && index<2;++index) {
            const auto& dome=source->skyDomes[index];const auto& sample=dome.sample;
            const bool cloud=sample.parameters.pass==SkyDomePass::Clouds;
            SkyHazeConstants haze;CloudConstants clouds;
            const bool packed=sample.effectiveUniforms && (cloud?
                packCloudConstants(*sample.effectiveUniforms,clouds):packSkyHazeConstants(*sample.effectiveUniforms,haze));
            unsigned invalidGeometry=0;for(const auto& geometry:dome.geometry)
                invalidGeometry+=geometry.kind!=SkyGeometryKind::DomeStrip || geometry.validate()!=SkyGeometryResult::Ready;
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource SEAL_DOME index=" << index
                << " pass=" << static_cast<unsigned>(sample.parameters.pass)
                << " frame=" << sample.frame << " revision=" << sample.geometryRevision
                << " finite=" << sample.finite() << " uniforms=" << sample.effectiveUniforms.has_value()
                << " encodingValid=" << (sample.effectiveUniforms && sample.effectiveUniforms->validEncoding())
                << " constantsPacked=" << packed << " modelViewValid=" << reflectionProbeSourceMatrixValid(sample.modelView)
                << " projectionInvertible=" << reflectionProbeSourceMatrixValid(sample.projection)
                << " sourceSkyProjectionValid=" << reflectionProbeSourceSkyProjectionValid(sample.projection,source->observation.projection)
                << " geometryCount=" << dome.geometry.size() << " invalidGeometry=" << invalidGeometry << LL_ENDL;
            for(unsigned role=cloud?3u:1u;role<=(cloud?4u:2u);++role) {
                const auto& texture=sample.textures[role];
                LL_WARNS("Firedodo") << "NativeDefaultProbeSource SEAL_DOME_TEXTURE index=" << index
                    << " role=" << role << " present=" << texture.has_value()
                    << " actualRole=" << (texture?static_cast<unsigned>(texture->role):~0u)
                    << " check=" << (texture?static_cast<unsigned>(texture->validate()):~0u)
                    << " mips=" << (texture?texture->mips.size():0) << LL_ENDL;
            }
        }
        for(unsigned index=0;index<source->terrain.size() && index<64;++index) {
            const auto& batch=source->terrain[index];
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource SEAL_TERRAIN index=" << index
                << " ready=" << batch.snapshot.ready() << " frame=" << batch.snapshot.identity().frame
                << " viewValid=" << batch.view.valid(batch.snapshot.draws().size())
                << " lightingValid=" << batch.lighting.valid() << " extent=" << batch.view.width << ',' << batch.view.height << LL_ENDL;
        }
        for(unsigned index=0;index<source->water.size() && index<32;++index) {
            const auto& batch=source->water[index];
            unsigned cameraDrawMismatches=0;
            if(!batch.snapshot.parameters().underwater)for(const auto& matrices:batch.view.matrices)
                cameraDrawMismatches+=!matrices.glClipCaptured ||
                    !batch.camera.matchesDraw(matrices.modelView,matrices.glModelViewProjection);
            LL_WARNS("Firedodo") << "NativeDefaultProbeSource SEAL_WATER index=" << index
                << " ready=" << batch.snapshot.ready() << " frame=" << batch.snapshot.identity().frame
                << " expectedFrame=" << source->observation.frame << " underwater=" << batch.snapshot.parameters().underwater
                << " productionOptics=" << batch.snapshot.parameters().productionOptics
                << " viewValid=" << batch.view.valid(batch.snapshot.draws().size())
                << " extent=" << batch.view.width << ',' << batch.view.height
                << " lightingReady=" << batch.lighting.ready() << " lightingFrame=" << batch.lighting.frame()
                << " cameraEmpty=" << batch.camera.empty()
                << " cameraIdentity=" << batch.camera.matches(batch.snapshot.identity().frame,batch.snapshot.identity().revision)
                << " cameraProjection=" << batch.camera.matchesProjectionGL(source->observation.projection)
                << " cameraDrawMismatches=" << cameraDrawMismatches << LL_ENDL;
        }
        owner->fail("source-owned-packet-validation");return;
    }
    LL_INFOS("Firedodo") << "NativeDefaultProbeSource CAPTURE generation=" << owner->generation
        << " face=" << owner->face << " bounce=" << owner->bounce << " captured=" << sink.queue.captured()
        << " queued=" << sink.queue.queued() << " sourceImageImports=0 probeImageImports=0" << LL_ENDL;
#else
    (void)rendered;
#endif
}

void FiredodoRenderBridge::pollNativeDefaultProbeSource()
{
#if !LL_WINDOWS
    using namespace firedodo_native;
    auto* owner=static_cast<NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource);
    if(!owner)return;
    try {
        if(!owner->failed && !owner->reported && !owner->scope.matches(
            nativeDefaultProbeViewerScope(mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this)))
            owner->fail("source-publication-provider-scope-changed");
        std::string diagnostic;HRESULT hr=owner->producer.poll(&diagnostic);
        if(FAILED(hr) && hr!=E_PENDING) {owner->fail(diagnostic.empty()?"source-gpu-poll":diagnostic.c_str());return;}
        if(owner->failed || !owner->generation || owner->reported)return;
        auto& sink=reflectionProbeViewerCapture();
        if(LLFrameTimer::getFrameCount()-owner->startedFrame>1800) {owner->fail("source-generation-frame-bound");return;}
        if(owner->beginPending) {
            if(!owner->producer.retired())return;
            hr=owner->producer.begin(owner->generation,owner->resetFade);
            if(hr==E_PENDING)return;
            if(FAILED(hr)){owner->fail("source-native-begin");return;}
            owner->beginPending=false;
        }
        // A retired-source gate bounds heavy main-sized water checkpoints to
        // one GPU source submission, even if all twelve CPU packets are ready.
        if(owner->producer.retired())if(auto source=sink.queue.peekFor(owner->producer.policy())) {
            auto draw=std::make_shared<DefaultProbeSourceDraw>();
            hr=draw->create(static_cast<ID3D12Device*>(mD3D12Device),source,&diagnostic,
                std::make_shared<DefaultProbeSourceWater>());
            if(SUCCEEDED(hr))hr=owner->producer.recordFace(source->observation,draw);
            if(FAILED(hr) || !sink.queue.consume(source)) {
                owner->fail(diagnostic.empty()?"source-native-draw":diagnostic.c_str());return;
            }
        }
        const auto published=owner->producer.published();
        if(published.valid() && published.witness->generation==owner->generation) {
            if(!sink.queue.finish(owner->generation)){owner->fail("source-publication-census");return;}
            owner->reported=true;
            LL_INFOS("Firedodo") << "NativeDefaultProbeSource PASS generation=" << owner->generation
                << " faces=12 nativeIrradiance=" << published.irradiance.info().resource
                << " nativeRadiance=" << published.radiance.info().resource
                << " sourceImageImports=0 probeImageImports=0 cpuWaits=0 ordinaryConsumerSwitch=0" << LL_ENDL;
        }
    }catch(const std::exception& error){owner->fail(error.what());}
#endif
}

bool FiredodoRenderBridge::releaseNativeDefaultProbeSource()
{
    auto* owner=static_cast<NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource);
    if(!owner)return true;
    owner->producer.cancel();firedodo_native::reflectionProbeViewerCapture().queue.cancel();
    owner->producer.poll();
    if(!owner->safeToRelease())return false;
    delete owner;mNativeDefaultProbeSource=nullptr;return true;
}

const char* FiredodoRenderBridge::getSuperResolutionTechName() const
{
    const bool requested = gSavedSettings.controlExists("RenderFSAAType") &&
        gSavedSettings.getU32("RenderFSAAType") == 3u && getDLSSMode() != EFiredodoDLSSMode::Disabled;
    return firedodo_rtx::nativeUpscalerName(getNativeUpscalerStatus(requested));
}

bool FiredodoRenderBridge::init()
{
    if (mInitialized)
    {
        return true;
    }

    LL_INFOS("Firedodo") << "Initializing Firedodo 3D-Guided Neural Rendering Bridge..." << LL_ENDL;

    // 1. Detect GPU via DXGI adapter enumeration (hardware vendor-agnostic on Windows)
    HMODULE dxgiMod = LoadLibraryW(L"dxgi.dll");
    if (dxgiMod)
    {
        auto pfnCreateDXGIFactory1 = reinterpret_cast<PFN_CreateDXGIFactory1>(GetProcAddress(dxgiMod, "CreateDXGIFactory1"));
        if (pfnCreateDXGIFactory1)
        {
            IDXGIFactory2* factory = nullptr;
            if (SUCCEEDED(pfnCreateDXGIFactory1(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory))) && factory)
            {
                for (UINT i = 0; ; ++i)
                {
                    IDXGIAdapter1* cand = nullptr;
                    if (factory->EnumAdapters1(i, &cand) == DXGI_ERROR_NOT_FOUND) break;
                    DXGI_ADAPTER_DESC1 desc = {};
                    cand->GetDesc1(&desc);
                    if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
                    {
                        char nameBuf[256] = {0};
                        WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nameBuf, sizeof(nameBuf) - 1, nullptr, nullptr);

                        if (desc.DedicatedVideoMemory > mDedicatedVRAMBytes)
                        {
                            mDedicatedVRAMBytes = static_cast<U64>(desc.DedicatedVideoMemory);
                            mGPUModelName = nameBuf;
                            if (desc.VendorId == 0x10DE)
                            {
                                mGPUVendor = EFiredodoGPUVendor::NVIDIA;
                                mIsNvidia = true;
                                mIsAmd = false;
                                mIsIntel = false;
                            }
                            else if (desc.VendorId == 0x1002 || desc.VendorId == 0x1022)
                            {
                                mGPUVendor = EFiredodoGPUVendor::AMD;
                                mIsAmd = true;
                                mIsNvidia = false;
                                mIsIntel = false;
                            }
                            else if (desc.VendorId == 0x8086)
                            {
                                mGPUVendor = EFiredodoGPUVendor::Intel;
                                mIsIntel = true;
                                mIsNvidia = false;
                                mIsAmd = false;
                            }
                        }
                    }
                    cand->Release();
                }
                factory->Release();
            }
        }
        FreeLibrary(dxgiMod);
    }

    if ((mGPUModelName.empty() || mGPUModelName == "Unknown GPU") && !gGLManager.mGLRenderer.empty())
    {
        mGPUModelName = gGLManager.mGLRenderer;
    }
    if (mDedicatedVRAMBytes == 0 && gGLManager.mVRAM > 0)
    {
        mDedicatedVRAMBytes = static_cast<U64>(gGLManager.mVRAM) * 1024ULL * 1024ULL;
    }

    if (mIsNvidia)
    {
        LL_INFOS("Firedodo") << "NVIDIA GPU Detected: " << mGPUModelName
                             << " (" << (mDedicatedVRAMBytes >> 20) << " MB VRAM)" << LL_ENDL;

        std::string lowerModel = mGPUModelName;
        std::transform(lowerModel.begin(), lowerModel.end(), lowerModel.begin(), ::tolower);
        const bool isLegacyNonTensorNvidia =
            (lowerModel.find("gtx") != std::string::npos) ||
            (lowerModel.find("gt ") != std::string::npos) ||
            (lowerModel.find("geforce mx") != std::string::npos) ||
            (lowerModel.find("nvs ") != std::string::npos) ||
            (lowerModel.find("quadro k") != std::string::npos) ||
            (lowerModel.find("quadro m") != std::string::npos) ||
            (lowerModel.find("quadro p") != std::string::npos);
        const bool isLikelyTensorNvidia =
            (lowerModel.find("rtx") != std::string::npos) ||
            (lowerModel.find("titan") != std::string::npos) ||
            (lowerModel.find("ada") != std::string::npos) ||
            (lowerModel.find("blackwell") != std::string::npos) ||
            (lowerModel.find(" l40") != std::string::npos) ||
            (lowerModel.find(" l4") != std::string::npos) ||
            (lowerModel.find(" a40") != std::string::npos) ||
            (lowerModel.find(" a10") != std::string::npos) ||
            (lowerModel.find(" a6000") != std::string::npos) ||
            (lowerModel.find(" a5000") != std::string::npos) ||
            (lowerModel.find(" a4000") != std::string::npos) ||
            (lowerModel.find(" a2000") != std::string::npos) ||
            (!isLegacyNonTensorNvidia && !lowerModel.empty());
        // R83 (C14): Preliminary Tensor/DLSS eligibility; initNGX() performs the authoritative
        // NGX SuperSampling.Available / SuperSamplingDenoising.Available capability query.
        if (isLikelyTensorNvidia)
        {
            mDLSSSupported = true;
            mTensorRTSupported = true;
            mDLSSRRSupported = true;
            mMeshShaderSupported = false;
            mMeshShaderTier = 0;
            mRTXVSRSupported = false;
            LL_INFOS("Firedodo") << "Tensor-capable NVIDIA adapter detected (" << mGPUModelName
                                 << "); authoritative DLSS capability verified via NGX runtime." << LL_ENDL;
        }
    }
    else if (mIsAmd)
    {
        mDLSSSupported = false;
        mFrameGenSupported = false;
        LL_INFOS("Firedodo") << "AMD Radeon GPU Verified: " << mGPUModelName
                             << " (" << (mDedicatedVRAMBytes >> 20) << " MB VRAM)."
                             << LL_ENDL;
    }
    else
    {
        mDLSSSupported = false;
        mFrameGenSupported = false;
        LL_INFOS("Firedodo") << "GPU Verified: " << mGPUModelName
                             << " (" << (mDedicatedVRAMBytes >> 20) << " MB VRAM)."
                             << LL_ENDL;
    }

    // Load Firedodo settings from saved settings
    if (gSavedSettings.controlExists("RenderDLSSMode"))
    {
        mDLSSMode = static_cast<EFiredodoDLSSMode>(gSavedSettings.getU32("RenderDLSSMode"));
        LL_INFOS("Firedodo") << "Configured Super Resolution Mode: " << static_cast<U32>(mDLSSMode) << LL_ENDL;
    }
    if (gSavedSettings.controlExists("RenderDLSSFrameGen"))
    {
        const bool requested = gSavedSettings.getBOOL("RenderDLSSFrameGen");
        mFrameGenEnabled = requested && mFrameGenSupported;
        LL_INFOS("Firedodo") << "Frame Generation requested: " << (requested ? "On" : "Off") << LL_ENDL;
    }
    if (gSavedSettings.controlExists("Render3DGuidedNeuralRendering"))
    {
        m3DGuidedNeuralRendering = gSavedSettings.getBOOL("Render3DGuidedNeuralRendering");
        LL_INFOS("Firedodo") << "Configured 3D-Guided Neural Rendering: " << (m3DGuidedNeuralRendering ? "Enabled" : "Disabled") << LL_ENDL;
    }

    const bool hdrRequested = gSavedSettings.controlExists("RenderDirectXHDR") &&
                              gSavedSettings.getBOOL("RenderDirectXHDR");
    if (gViewerWindow && gViewerWindow->getPlatformWindow())
    {
        const S32 winW = gViewerWindow->getWindowWidthRaw();
        const S32 winH = gViewerWindow->getWindowHeightRaw();
        if (winW > 0 && winH > 0)
        {
            (void)initD3D12SwapChain(gViewerWindow->getPlatformWindow(),
                                     static_cast<U32>(winW),
                                     static_cast<U32>(winH));
        }
    }
    LL_INFOS("Firedodo") << "Runtime profile: adapter='" << (mD3D12Initialized ? mD3D12StatusName : mGPUModelName)
                          << "', backend='Direct3D 12 (Native Full Cutover / Zero-GL)'"
                          << ", DLSS mode=" << static_cast<U32>(mDLSSMode)
                          << ", upscaler='" << getSuperResolutionTechName() << "'"
                          << ", neural materials=" << (m3DGuidedNeuralRendering ? "on" : "off")
                          << ", swapchain=" << (mD3D12SwapChainActive && !mMainWindowNativePresenterQuarantined
                                ? firedodo_rtx::nativeSwapChainModel : "deferred until window ready")
                          << ", presentation mode=" << firedodo_rtx::presentationModeLabel(firedodo_rtx::nativePresentationMode)
                          << ", HDR=" << (hdrRequested ? (mHDRActive ? "active" : "requested") : "off") << LL_ENDL;

    if (is3DGuidedNeuralRenderingEnabled())
    {
        auto& neuralMaterials = FiredodoNeuralMaterials::getInstance();
        neuralMaterials.init();
        if (neuralMaterials.isHardwareAccelerated())
        {
            mTensorRTSupported = true;
        }
    }
    else
    {
        LL_INFOS("Firedodo") << "Neural material initialization deferred while 3D-Guided Neural Rendering is disabled." << LL_ENDL;
    }

    if (mIsNvidia)
    {
        if (gSavedSettings.controlExists("RenderFiredodoSelfTest") &&
            gSavedSettings.getBOOL("RenderFiredodoSelfTest"))
        {
            runAllPreflights();
            gSavedSettings.setBOOL("RenderFiredodoSelfTest", false);
        }
        initReflex();
        LL_INFOS("Firedodo") << "Native DirectX 12 pipeline initialized (Pre-Tonemap HDR DLSS SR, SM 6.6 Bindless & ExecuteIndirect ready)." << LL_ENDL;
    }

    mInitialized = true;
    return true;
}

void FiredodoRenderBridge::shutdown()
{
    firedodo_native::ViewerTextureInbox::instance().configure(false,mNativeImpostorBackendEpoch);
    cancelNativeRegressionSuite("regression-viewer-shutdown");
    cancelNativeImpostorSelfSceneRequest("impostor-self-backend-shutdown");
    cancelNativeImpostorWorldPreparation("world-warm-backend-shutdown");
    resetNativeWorldObjectRegistry();
    mNativeImpostorMainCapture.reset();
    mNativeImpostorBackendShutdownRequested=true;
    disarmNativeImpostorCapture();
    // Join while the bridge/logging infrastructure is still alive. Ordinary
    // backend changes only request cancellation and zero-wait poll the job.
    finishNativeWaterNormalFrameDiagnostic();
    if (!mInitialized)
    {
        // An explicitly armed capture may own a backend independently of init().
        if(mD3D12Device || mD3D12Queue || mNativeImpostorCache) shutdownD3D12Backend();
        return;
    }

    invalidateGpuBudgetSnapshot();
    if (!releaseD3D12SwapChain()) return;

    shutdownMeshShaders();
    shutdownRTXVSR();
    shutdownRTXDI();
    shutdownDLSSRR();
    shutdownVRS();
    shutdownDXR();
    shutdownReflex();
    shutdownFrameGeneration();
    if (!releasePresentResources()) return;
    shutdownD3D12Backend();
    FiredodoNeuralMaterials::getInstance().shutdown();
    LL_INFOS("Firedodo") << "Shutting down Firedodo Neural Rendering Bridge." << LL_ENDL;
    mInitialized = false;
}

bool FiredodoRenderBridge::runAllPreflights()
{
    LL_INFOS("Firedodo") << "Firedodo native D3D12 full-cutover active; legacy GL-D3D12 interop preflights retired." << LL_ENDL;
    return mD3D12Initialized || initD3D12Backend();
}

bool FiredodoRenderBridge::initD3D12()
{
    return initD3D12Backend();
}

void FiredodoRenderBridge::shutdownD3D12()
{
    cancelNativeRegressionSuite("regression-viewer-shutdown");
    cancelNativeImpostorSelfSceneRequest("impostor-self-backend-shutdown");
    cancelNativeImpostorWorldPreparation("world-warm-backend-shutdown");
    resetNativeWorldObjectRegistry();
    mNativeImpostorMainCapture.reset();
    mNativeImpostorBackendShutdownRequested=true;
    disarmNativeImpostorCapture();
    shutdownD3D12Backend();
}

bool FiredodoRenderBridge::runNativeNGXSessionDiagnostic()
{
    if (!gSavedSettings.controlExists("RenderDLSSMode") ||
        gSavedSettings.getU32("RenderDLSSMode") !=
            static_cast<U32>(EFiredodoDLSSMode::Disabled))
    {
        LL_WARNS("Firedodo")
            << "NativeNGXSessionOnce rejected: RenderDLSSMode must be 0. "
               "The native ownership handoff is intentionally one-way for this viewer session."
            << LL_ENDL;
        return false;
    }

#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    LL_WARNS("Firedodo")
        << "NativeNGXSessionOnce unavailable: the CRT-isolated D3D12 NGX shim was not built."
        << LL_ENDL;
    return false;
#else
    const bool opened=initNativeNGXSession();
    if (opened)
    {
        LL_INFOS("Firedodo")
            << "NativeNGXSessionOnce PASS: isolated D3D12 NGX Project-ID session is open; "
               "no DLSS feature was created or evaluated. The session will be retired at viewer shutdown, "
               "and legacy D3D11 DLSS remains unavailable until restart."
            << LL_ENDL;
    }
    else
    {
        LL_WARNS("Firedodo")
            << "NativeNGXSessionOnce FAIL: no native D3D12 NGX session was retained."
            << LL_ENDL;
    }
    return opened;
#endif
}

bool FiredodoRenderBridge::runNativeNGXEvaluationDiagnostic()
{
    if (!gSavedSettings.controlExists("RenderDLSSMode") ||
        gSavedSettings.getU32("RenderDLSSMode") !=
            static_cast<U32>(EFiredodoDLSSMode::Disabled))
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSOnce rejected: RenderDLSSMode must be 0."
            << LL_ENDL;
        return false;
    }

#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    LL_WARNS("Firedodo")
        << "NativeDLSSOnce unavailable: the CRT-isolated D3D12 NGX shim was not built."
        << LL_ENDL;
    return false;
#else
    if (!initNativeNGXSession() || !mNativeNGXSession ||
        !mNativeNGXSession->device() || mNativeNGXDiagnosticCommands)
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSOnce FAIL: native session unavailable or a prior diagnostic remains retained."
            << LL_ENDL;
        return false;
    }

    firedodo_native::Submission* timeline=nullptr;
    HRESULT hr=mNativeNGXSession->beginEpoch(timeline);
    if (FAILED(hr) || !timeline)
    {
        LL_WARNS("Firedodo") << "NativeDLSSOnce FAIL stage=begin-epoch hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }

    auto commands=std::make_unique<firedodo_native::FrameCommands>();
    const firedodo_native::Config config{{320,180},{640,360}};
    hr=commands->create(mNativeNGXSession->device(),config,nullptr);
    if (FAILED(hr))
    {
        timeline->stopAndDrain(5000);
        LL_WARNS("Firedodo") << "NativeDLSSOnce FAIL stage=create-private-targets hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }

    // Initialize every NGX input deterministically. These CPU-only descriptor
    // heaps are needed only while recording the clear commands; the texture
    // owners are retained through retirement below.
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap,dsvHeap;
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={};
    rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors=2;
    hr=mNativeNGXSession->device()->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtvHeap));
    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc={};
    dsvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvDesc.NumDescriptors=1;
    if (SUCCEEDED(hr))
        hr=mNativeNGXSession->device()->CreateDescriptorHeap(&dsvDesc,IID_PPV_ARGS(&dsvHeap));
    if (FAILED(hr))
    {
        timeline->stopAndDrain(5000);
        LL_WARNS("Firedodo") << "NativeDLSSOnce FAIL stage=create-clear-descriptors hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    if (rtvHeap) (void)rtvHeap->SetName(L"Firedodo_NgxDiagRtvHeap");
    if (dsvHeap) (void)dsvHeap->SetName(L"Firedodo_NgxDiagDsvHeap");

    const UINT rtvStride=mNativeNGXSession->device()->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    auto colorRtv=rtvHeap->GetCPUDescriptorHandleForHeapStart();
    auto motionRtv=colorRtv;
    motionRtv.ptr+=rtvStride;
    const auto depthDsv=dsvHeap->GetCPUDescriptorHandleForHeapStart();
    mNativeNGXSession->device()->CreateRenderTargetView(
        commands->targets.color.Get(),nullptr,colorRtv);
    mNativeNGXSession->device()->CreateRenderTargetView(
        commands->targets.motion.Get(),nullptr,motionRtv);
    D3D12_DEPTH_STENCIL_VIEW_DESC depthView={};
    depthView.Format=DXGI_FORMAT_D32_FLOAT;
    depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    mNativeNGXSession->device()->CreateDepthStencilView(
        commands->targets.depth.Get(),&depthView,depthDsv);
    const float black[4]={0.f,0.f,0.f,1.f};
    const float zeroMotion[4]={0.f,0.f,0.f,0.f};
    commands->list->ClearRenderTargetView(colorRtv,black,0,nullptr);
    commands->list->ClearRenderTargetView(motionRtv,zeroMotion,0,nullptr);
    commands->list->ClearDepthStencilView(depthDsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);

    ID3D12Resource* inputs[]={commands->targets.color.Get(),commands->targets.depth.Get(),
        commands->targets.motion.Get()};
    const D3D12_RESOURCE_STATES before[]={D3D12_RESOURCE_STATE_RENDER_TARGET,
        D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_RENDER_TARGET};
    D3D12_RESOURCE_BARRIER barriers[3]={};
    for (unsigned index=0;index<3;++index)
    {
        barriers[index].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[index].Transition={inputs[index],D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            before[index],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
    }
    commands->list->ResourceBarrier(3,barriers);

    auto discardUnsubmitted=[&](const char* stage,HRESULT failure)
    {
        commands->list->Close();
        const HRESULT drained=timeline->stopAndDrain(5000);
        HRESULT released=S_OK;
        if (SUCCEEDED(drained) && mNativeNGXSession->dlss().ownsHistory())
            released=mNativeNGXSession->dlss().releaseStopped();
        LL_WARNS("Firedodo") << "NativeDLSSOnce FAIL stage=" << stage
            << " hr=0x" << std::hex << failure << " drain=0x" << drained
            << " release=0x" << released << " ngx=0x"
            << mNativeNGXSession->dlss().lastNgxResult() << std::dec << LL_ENDL;
        return false;
    };

    constexpr firedodo_native::Id reservation=1;
    hr=mNativeNGXSession->dlss().begin(commands->list.Get(),config,*timeline,reservation,
        firedodo_native::DlssQuality::Performance);
    if (FAILED(hr)) return discardUnsubmitted("create-feature",hr);
    hr=mNativeNGXSession->dlss().evaluate(commands->list.Get(),commands->targets,
        reservation,true,0.f,0.f,1.f,16.6667f);
    if (FAILED(hr)) return discardUnsubmitted("evaluate-feature",hr);
    hr=commands->list->Close();
    if (FAILED(hr)) return discardUnsubmitted("close-command-list",hr);

    mNativeNGXDiagnosticCommands=std::move(commands);
    hr=mNativeNGXDiagnosticCommands->submit(*timeline,reservation);
    if (SUCCEEDED(hr)) hr=timeline->finishConsumers(reservation);
    if (SUCCEEDED(hr)) hr=timeline->waitRetired(reservation,5000);
    if (FAILED(hr))
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSOnce FAIL stage=submit-or-retire hr=0x" << std::hex << hr
            << std::dec << "; retaining session and private resources fail-closed."
            << LL_ENDL;
        return false;
    }
    hr=mNativeNGXSession->dlss().releaseRetired();
    if (SUCCEEDED(hr)) hr=timeline->stopAndDrain(5000);
    if (FAILED(hr))
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSOnce FAIL stage=release-or-drain hr=0x" << std::hex << hr
            << " ngx=0x" << mNativeNGXSession->dlss().lastNgxResult() << std::dec
            << "; retaining session and private resources fail-closed."
            << LL_ENDL;
        return false;
    }
    mNativeNGXDiagnosticCommands.reset();
    LL_INFOS("Firedodo")
        << "NativeDLSSOnce PASS: public D3D12 SuperSampling feature created, one private "
           "320x180-to-640x360 frame evaluated and retired, feature released; no GL resource, "
           "viewer target or presentation was touched."
        << LL_ENDL;
    return true;
#endif
}


bool FiredodoRenderBridge::runNativeNGXBurstDiagnostic()
{
    if (!gSavedSettings.controlExists("RenderDLSSMode") ||
        gSavedSettings.getU32("RenderDLSSMode") !=
            static_cast<U32>(EFiredodoDLSSMode::Disabled))
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSBurstOnce rejected: RenderDLSSMode must be 0."
            << LL_ENDL;
        return false;
    }

#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    LL_WARNS("Firedodo")
        << "NativeDLSSBurstOnce unavailable: the CRT-isolated D3D12 NGX shim was not built."
        << LL_ENDL;
    return false;
#else
    if (!initNativeNGXSession() || !mNativeNGXSession ||
        !mNativeNGXSession->device() || mNativeNGXDiagnosticCommands ||
        mNativeNGXBurstDiagnostic)
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSBurstOnce FAIL: native session unavailable or a prior diagnostic remains retained."
            << LL_ENDL;
        return false;
    }

    firedodo_native::Submission* timeline=nullptr;
    HRESULT hr=mNativeNGXSession->beginEpoch(timeline);
    if (FAILED(hr) || !timeline)
    {
        LL_WARNS("Firedodo") << "NativeDLSSBurstOnce FAIL stage=begin-epoch hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }

    auto owner=std::make_unique<NativeNGXBurstDiagnosticOwner>();
    const firedodo_native::Config config{{320,180},{640,360}};
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap,dsvHeap;
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={};
    rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors=6;
    hr=mNativeNGXSession->device()->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtvHeap));
    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc={};
    dsvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvDesc.NumDescriptors=3;
    if (SUCCEEDED(hr))
        hr=mNativeNGXSession->device()->CreateDescriptorHeap(&dsvDesc,IID_PPV_ARGS(&dsvHeap));
    if (FAILED(hr))
    {
        timeline->stopAndDrain(5000);
        LL_WARNS("Firedodo") << "NativeDLSSBurstOnce FAIL stage=create-clear-descriptors hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    if (rtvHeap) (void)rtvHeap->SetName(L"Firedodo_NgxBurstDiagRtvHeap");
    if (dsvHeap) (void)dsvHeap->SetName(L"Firedodo_NgxBurstDiagDsvHeap");

    const UINT rtvStride=mNativeNGXSession->device()->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const UINT dsvStride=mNativeNGXSession->device()->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    const float jitter[3][2]={{0.f,0.f},{-.25f,1.f/6.f},{.25f,-5.f/18.f}};

    auto discardUnsubmitted=[&](std::unique_ptr<firedodo_native::FrameCommands>& current,
                                const char* stage,HRESULT failure)
    {
        if (current && current->list) current->list->Close();
        const HRESULT drained=timeline->stopAndDrain(5000);
        HRESULT released=S_OK;
        if (SUCCEEDED(drained) && mNativeNGXSession->dlss().ownsHistory())
            released=mNativeNGXSession->dlss().releaseStopped();
        LL_WARNS("Firedodo") << "NativeDLSSBurstOnce FAIL stage=" << stage
            << " hr=0x" << std::hex << failure << " drain=0x" << drained
            << " release=0x" << released << " ngx=0x"
            << mNativeNGXSession->dlss().lastNgxResult() << std::dec << LL_ENDL;
        return false;
    };

    for (unsigned index=0;index<owner->commands.size();++index)
    {
        auto commands=std::make_unique<firedodo_native::FrameCommands>();
        hr=commands->create(mNativeNGXSession->device(),config,nullptr);
        if (FAILED(hr)) return discardUnsubmitted(commands,"create-private-targets",hr);

        auto colorRtv=rtvHeap->GetCPUDescriptorHandleForHeapStart();
        colorRtv.ptr+=std::size_t(index*2)*rtvStride;
        auto motionRtv=colorRtv;
        motionRtv.ptr+=rtvStride;
        auto depthDsv=dsvHeap->GetCPUDescriptorHandleForHeapStart();
        depthDsv.ptr+=std::size_t(index)*dsvStride;
        mNativeNGXSession->device()->CreateRenderTargetView(
            commands->targets.color.Get(),nullptr,colorRtv);
        mNativeNGXSession->device()->CreateRenderTargetView(
            commands->targets.motion.Get(),nullptr,motionRtv);
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView={};
        depthView.Format=DXGI_FORMAT_D32_FLOAT;
        depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        mNativeNGXSession->device()->CreateDepthStencilView(
            commands->targets.depth.Get(),&depthView,depthDsv);
        const float color[4]={.0625f*index,.125f,.25f,1.f};
        const float zeroMotion[4]={0.f,0.f,0.f,0.f};
        commands->list->ClearRenderTargetView(colorRtv,color,0,nullptr);
        commands->list->ClearRenderTargetView(motionRtv,zeroMotion,0,nullptr);
        commands->list->ClearDepthStencilView(
            depthDsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);

        ID3D12Resource* inputs[]={commands->targets.color.Get(),commands->targets.depth.Get(),
            commands->targets.motion.Get()};
        const D3D12_RESOURCE_STATES before[]={D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_RENDER_TARGET};
        D3D12_RESOURCE_BARRIER barriers[3]={};
        for (unsigned resource=0;resource<3;++resource)
        {
            barriers[resource].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barriers[resource].Transition={inputs[resource],D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                before[resource],D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
        }
        commands->list->ResourceBarrier(3,barriers);

        const firedodo_native::Id reservation=index+1;
        if (!index)
        {
            hr=mNativeNGXSession->dlss().begin(commands->list.Get(),config,*timeline,
                reservation,firedodo_native::DlssQuality::Performance);
            if (FAILED(hr)) return discardUnsubmitted(commands,"create-feature",hr);
        }
        hr=mNativeNGXSession->dlss().evaluate(commands->list.Get(),commands->targets,
            reservation,index==0,jitter[index][0],jitter[index][1],1.f,16.6667f);
        if (FAILED(hr)) return discardUnsubmitted(commands,"evaluate-feature",hr);
        hr=commands->list->Close();
        if (FAILED(hr)) return discardUnsubmitted(commands,"close-command-list",hr);
        owner->commands[index]=std::move(commands);
    }

    mNativeNGXBurstDiagnostic=owner.release();
    auto* retained=static_cast<NativeNGXBurstDiagnosticOwner*>(mNativeNGXBurstDiagnostic);
    for (unsigned index=0;index<retained->commands.size() && SUCCEEDED(hr);++index)
    {
        const firedodo_native::Id reservation=index+1;
        hr=retained->commands[index]->submit(*timeline,reservation);
        if (SUCCEEDED(hr)) hr=timeline->finishConsumers(reservation);
    }
    if (SUCCEEDED(hr)) hr=timeline->waitRetired(retained->commands.size(),5000);
    if (FAILED(hr))
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSBurstOnce FAIL stage=submit-or-retire hr=0x" << std::hex << hr
            << std::dec << "; retaining session and all private frame resources fail-closed."
            << LL_ENDL;
        return false;
    }
    hr=mNativeNGXSession->dlss().releaseRetired();
    if (SUCCEEDED(hr)) hr=timeline->stopAndDrain(5000);
    if (FAILED(hr))
    {
        LL_WARNS("Firedodo")
            << "NativeDLSSBurstOnce FAIL stage=release-or-drain hr=0x" << std::hex << hr
            << " ngx=0x" << mNativeNGXSession->dlss().lastNgxResult() << std::dec
            << "; retaining session and all private frame resources fail-closed."
            << LL_ENDL;
        return false;
    }
    delete retained;
    mNativeNGXBurstDiagnostic=nullptr;
    LL_INFOS("Firedodo")
        << "NativeDLSSBurstOnce PASS: one public D3D12 SuperSampling history evaluated and "
           "retired three ordered private 320x180-to-640x360 frames; feature released; no GL "
           "resource, viewer target or presentation was touched."
        << LL_ENDL;
    return true;
#endif
}

bool FiredodoRenderBridge::runNativeNGXSkyDiagnostic(
    const firedodo_native::SpecialSceneInput& input,bool burst,bool visiblePresentation,
    bool liveSequence)
{
    const bool reference=gSavedSettings.controlExists(
        "RenderExperimentalD3D12NativeSkyReferencePresentOnce") &&
        gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSkyReferencePresentOnce");
    if(reference)
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyReferencePresentOnce",false);
    const char* label=reference?"NativeSkyReferencePresentOnce":liveSequence?
        "NativeSkyDLSSPresentSequenceOnce":visiblePresentation?
        (burst?"NativeSkyDLSSPresentBurstOnce":"NativeSkyDLSSPresentOnce"):
        (burst?"NativeSkyDLSSBurstOnce":"NativeSkyDLSSOnce");
    if (!gSavedSettings.controlExists("RenderDLSSMode") ||
        gSavedSettings.getU32("RenderDLSSMode") !=
            static_cast<U32>(EFiredodoDLSSMode::Disabled))
    {
        LL_WARNS("Firedodo") << label << " rejected: RenderDLSSMode must be 0."
            << LL_ENDL;
        return false;
    }
#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    LL_WARNS("Firedodo") << label
        << " rejected: native NGX dynamic dispatch is unavailable."
        << LL_ENDL;
    return false;
#else
    if(reference && (!visiblePresentation || burst || liveSequence))
    {
        LL_WARNS("Firedodo") << label
            << " rejected: the 1:1 reference requires one visible non-temporal frame."
            << LL_ENDL;
        return false;
    }
    if(liveSequence && (!visiblePresentation || !burst))
    {
        LL_WARNS("Firedodo") << label
            << " rejected: a visible sequence requires temporal burst ownership."
            << LL_ENDL;
        return false;
    }
    auto* priorPresentation=static_cast<NativeSkyDxgiPresentationOwner*>(
        mNativeNGXSkyPresentation);
    if(visiblePresentation && priorPresentation)
    {
        if(priorPresentation->alive())
        {
            LL_WARNS("Firedodo") << label
                << " rejected: the prior isolated presentation window remains open."
                << LL_ENDL;
            return false;
        }
        delete priorPresentation;
        mNativeNGXSkyPresentation=nullptr;
    }
    if (!input.valid())
    {
        LL_WARNS("Firedodo") << label << " FAIL: invalid captured scene input."
            << LL_ENDL;
        return false;
    }

    const auto render=input.extent();
    const firedodo_native::Extent output=reference?render:firedodo_native::Extent{
        static_cast<unsigned>((static_cast<std::uint64_t>(render.width)*3u)/2u),
        static_cast<unsigned>((static_cast<std::uint64_t>(render.height)*3u)/2u)};
    const firedodo_native::Config config{render,output};
    constexpr unsigned skyReadbackLimit=8192;
    if (!config.valid() || output.width>skyReadbackLimit || output.height>skyReadbackLimit)
    {
        LL_WARNS("Firedodo") << label << " rejected: Quality output " << output.width << 'x'
            << output.height << " exceeds the private readback contract."
            << LL_ENDL;
        return false;
    }

    auto* retained=static_cast<NativeNGXSkyDiagnosticOwner*>(mNativeNGXSkyDiagnostic);
    if (retained && (retained->uncertain || !burst || !retained->burst ||
        retained->accepted>=retained->target))
    {
        LL_WARNS("Firedodo") << label
            << " FAIL: a prior captured-sky diagnostic remains retained."
            << LL_ENDL;
        return false;
    }

    HRESULT hr=S_OK;
    if (!retained)
    {
        if (!initNativeNGXSession() || !mNativeNGXSession || !mNativeNGXSession->device())
        {
            LL_WARNS("Firedodo") << label << " FAIL: native session unavailable."
                << LL_ENDL;
            return false;
        }
        firedodo_native::Submission* timeline=nullptr;
        hr=mNativeNGXSession->beginEpoch(timeline);
        if (FAILED(hr) || !timeline)
        {
            LL_WARNS("Firedodo") << label << " FAIL stage=begin-epoch hr=0x"
                << std::hex << hr << std::dec << LL_ENDL;
            return false;
        }
        auto owner=std::make_unique<NativeNGXSkyDiagnosticOwner>();
        owner->timeline=timeline;
        owner->render=render;
        owner->output=output;
        owner->burst=burst;
        owner->visiblePresentation=visiblePresentation;
        owner->liveSequence=liveSequence;
        owner->reference=reference;
        owner->dumpOracle=reference && gSavedSettings.controlExists(
            "RenderExperimentalD3D12SkyGLOracleCaptureOnce") &&
            gSavedSettings.getBOOL("RenderExperimentalD3D12SkyGLOracleCaptureOnce");
        if(owner->dumpOracle)
        {
            owner->oracleDirectory=gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
                "firedodo-native-sky-oracle-"+LLUUID::generateNewID().asString());
            if(LLFile::mkdir(owner->oracleDirectory)!=0)
            {
                LL_WARNS("Firedodo") << label
                    << " native oracle directory creation failed: "
                    << owner->oracleDirectory << LL_ENDL;
                owner->oracleDirectory.clear();
                owner->dumpOracle=false;
            }
        }
        owner->target=liveSequence?NativeNGXSkyDiagnosticOwner::maximumFrames:(burst?3u:1u);
        static LLCachedControl<bool> shouldAutoAdjust(gSavedSettings,
            "RenderSkyAutoAdjustLegacy",false);
        const LLSettingsSky::ptr_t sky=LLEnvironment::instance().getCurrentSky();
        if(sky && sky->getReflectionProbeAmbiance(shouldAutoAdjust())==0.f)
        {
            // The deferred sky attachment is sRGB G-buffer data, not the
            // linear scene consumed by the final post pass.  Match
            // softenLightF.glsl: decode after the sky/cloud blend, then match
            // the no-post legacy output transfer at presentation.
            owner->toneMap.transfer=firedodo_native::SdrTransfer::ViewerLegacyNoPost;
            owner->toneMap.legacyGamma=llclamp(sky->getGamma(),.01f,8.f);
            owner->preClamp=true;
            owner->legacySkyDecode=true;
            // This path supplies an explicitly decoded legacy sky. Keep NGX
            // exposure fixed rather than measuring the saturated sun again.
            owner->autoExposure=false;
        }
        if(reference)
            owner->resolver=std::make_unique<firedodo_native::CopySceneResolver>();
        else
            owner->resolver=std::make_unique<firedodo_native::DlssSceneResolver>();
        owner->queue=std::make_unique<firedodo_native::ResolvedSceneQueue>();
        if(reference && owner->legacySkyDecode)
            hr=static_cast<firedodo_native::CopySceneResolver*>(owner->resolver.get())->
                createPreprocessor(mNativeNGXSession->device(),render,
                    firedodo_native::SceneColorPreparation::LegacySkyGBuffer,1.f);
        else if(!reference)
            hr=static_cast<firedodo_native::DlssSceneResolver*>(owner->resolver.get())->create(
                mNativeNGXSession->dlss(),*timeline,config,1000.f/60.f,
                firedodo_native::DlssQuality::Quality,owner->preClamp,owner->autoExposure,
                owner->legacySkyDecode ?
                    firedodo_native::SceneColorPreparation::LegacySkyGBuffer :
                    firedodo_native::SceneColorPreparation::Clamp,1.f);
        if (SUCCEEDED(hr)) hr=owner->queue->create(mNativeNGXSession->device(),*timeline,
            *owner->resolver,config,burst?3:1);
        if (FAILED(hr))
        {
            owner->queue.reset();
            owner->resolver.reset();
            const HRESULT drained=timeline->stopAndDrain(5000);
            LL_WARNS("Firedodo") << label << " FAIL stage=create-owner hr=0x"
                << std::hex << hr << " drain=0x" << drained << std::dec << LL_ENDL;
            if (FAILED(drained))
            {
                owner->uncertain=true;
                mNativeNGXSkyDiagnostic=owner.release();
            }
            return false;
        }
        mNativeNGXSkyDiagnostic=owner.release();
        retained=static_cast<NativeNGXSkyDiagnosticOwner*>(mNativeNGXSkyDiagnostic);
    }

    auto discardUnsubmitted=[&](const char* stage,HRESULT failure) {
        retained->queue.reset();
        retained->resolver.reset();
        const HRESULT drained=retained->timeline->stopAndDrain(5000);
        HRESULT released=S_OK;
        if (mNativeNGXSession->dlss().ownsHistory() && SUCCEEDED(drained))
            released=mNativeNGXSession->dlss().releaseStopped();
        const bool uncertain=FAILED(drained) || FAILED(released);
        retained->uncertain=uncertain;
        LL_WARNS("Firedodo") << label << " FAIL stage=" << stage
            << " hr=0x" << std::hex << failure << " drain=0x" << drained
            << " release=0x" << released << " ngx=0x"
            << mNativeNGXSession->dlss().lastNgxResult() << std::dec
            << (uncertain ? "; ownership retained fail-closed." :
                "; diagnostic stopped and unsubmitted recording discarded.")
            << LL_ENDL;
        if (!uncertain)
        {
            delete retained;
            mNativeNGXSkyDiagnostic=nullptr;
        }
        return false;
    };

    if (retained->visiblePresentation!=visiblePresentation || retained->reference!=reference ||
        retained->liveSequence!=liveSequence ||
        retained->render.width!=render.width || retained->render.height!=render.height ||
        retained->output.width!=output.width || retained->output.height!=output.height)
        return discardUnsubmitted("extent-changed",E_INVALIDARG);
    if(retained->dxgiPresentation) retained->dxgiPresentation->pumpMessages();
    if(liveSequence && retained->accepted &&
        (!retained->dxgiPresentation || !retained->dxgiPresentation->alive()))
        return discardUnsubmitted("presentation-window-closed",HRESULT_FROM_WIN32(ERROR_CANCELLED));

    const bool validateFrame=!liveSequence || retained->accepted==0 ||
        retained->accepted+1==retained->target;

    const firedodo_native::Frame temporalFrame{input.frame().number,retained->lastFrame,
        retained->accepted?firedodo_native::Reset::None:firedodo_native::Reset::FirstFrame,
        input.frame().jitterX,input.frame().jitterY,input.frame().preExposure};
    firedodo_native::SpecialSceneInput temporalInput(temporalFrame,render);
    for (unsigned n=0;n<input.count();++n)
    {
        const auto& layer=input.layer(n);
        if (!layer.snapshot || !temporalInput.add(layer.kind,*layer.snapshot,
            input.frame().number,render))
            return discardUnsubmitted("rebuild-temporal-input",E_INVALIDARG);
    }

    retained->submission={};
    hr=retained->queue->begin(temporalInput,retained->submission);
    if (FAILED(hr)) return discardUnsubmitted("record-scene-resolve",hr);
    firedodo_native::ResolvedSceneRecording recording;
    hr=retained->queue->recording(retained->submission,recording);
    if (SUCCEEDED(hr) && validateFrame && retained->dumpOracle)
    {
        retained->oracleLayerCount=input.count();
        for(unsigned n=0;SUCCEEDED(hr) && n<retained->oracleLayerCount;++n)
        {
            const auto& layer=input.layer(n);
            retained->oracleLayerKinds[n]=layer.kind;
            auto* emissive=layer.snapshot?layer.snapshot->resource(3):nullptr;
            hr=retained->oracleLayerReadbacks[n].create(mNativeNGXSession->device(),
                emissive,render.width,render.height,skyReadbackLimit);
            if(SUCCEEDED(hr))
                hr=retained->oracleLayerReadbacks[n].record(recording.commands,emissive);
        }
    }
    if (SUCCEEDED(hr) && validateFrame && retained->dumpOracle)
    {
        hr=retained->rawSceneReadback.create(mNativeNGXSession->device(),
            recording.sceneColor,render.width,render.height,skyReadbackLimit);
        if(SUCCEEDED(hr))
        {
            D3D12_RESOURCE_BARRIER barrier={};
            barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={recording.sceneColor,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
            recording.commands->ResourceBarrier(1,&barrier);
            hr=retained->rawSceneReadback.record(recording.commands,recording.sceneColor);
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
            recording.commands->ResourceBarrier(1,&barrier);
        }
    }
    if (SUCCEEDED(hr) && validateFrame) hr=retained->readback.create(mNativeNGXSession->device(),
        recording.finalColor,output.width,output.height,skyReadbackLimit);
    if (SUCCEEDED(hr) && validateFrame)
        hr=retained->readback.record(recording.commands,recording.finalColor);
    retained->presentationReadAllocator.Reset();
    retained->presentationReadList.Reset();
    retained->presentationReadback={};
    if(visiblePresentation)
    {
        const bool reusePresentation=retained->presentation!=nullptr;
        if(!retained->dxgiPresentation)
        {
            retained->dxgiPresentation=std::make_unique<NativeSkyDxgiPresentationOwner>();
            if(SUCCEEDED(hr)) hr=retained->dxgiPresentation->create(
                reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue),output,liveSequence);
        }
        else
        {
            if(SUCCEEDED(hr) && reusePresentation)
                hr=retained->presentation->releasePresentTarget();
            if(SUCCEEDED(hr)) hr=retained->dxgiPresentation->prepareForFrame();
        }
        if(SUCCEEDED(hr) && !reusePresentation)
        {
            retained->presentation=std::make_unique<firedodo_native::SdrPresentConsumer>();
            hr=retained->presentation->createForPresent(mNativeNGXSession->device(),
                retained->dxgiPresentation->backbuffer.Get(),retained->dxgiPresentation->extent,
                retained->toneMap);
        }
        else if(SUCCEEDED(hr))
        {
            hr=retained->presentation->resetForPresent(mNativeNGXSession->device(),
                retained->dxgiPresentation->backbuffer.Get(),retained->dxgiPresentation->extent);
            if(SUCCEEDED(hr)) ++retained->presentationRebinds;
        }
    }
    else if (SUCCEEDED(hr))
    {
        retained->presentation=std::make_unique<firedodo_native::SdrPresentConsumer>();
        hr=retained->presentation->create(mNativeNGXSession->device(),output,
            retained->toneMap);
    }
    if (SUCCEEDED(hr)) hr=retained->presentation->record(recording.finalColor);
    if (SUCCEEDED(hr) && validateFrame) hr=mNativeNGXSession->device()->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&retained->presentationReadAllocator));
    if (SUCCEEDED(hr) && validateFrame) hr=mNativeNGXSession->device()->CreateCommandList(0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,retained->presentationReadAllocator.Get(),nullptr,
        IID_PPV_ARGS(&retained->presentationReadList));
    if (SUCCEEDED(hr) && validateFrame) hr=retained->presentationReadback.create(
        mNativeNGXSession->device(),retained->presentation->target(),
        retained->presentation->extent().width,retained->presentation->extent().height,
        skyReadbackLimit);
    if (SUCCEEDED(hr) && validateFrame) hr=retained->presentationReadback.record(
        retained->presentationReadList.Get(),retained->presentation->target());
    if (SUCCEEDED(hr) && validateFrame) hr=retained->presentationReadList->Close();
    if (FAILED(hr)) return discardUnsubmitted("append-hdr-sdr-presentation-readbacks",hr);

    firedodo_native::ResolvedSceneConsumer presentationLease;
    hr=retained->queue->submitForConsumers(retained->submission,presentationLease);
    if (SUCCEEDED(hr)) hr=retained->queue->appendConsumer(presentationLease,
        retained->presentation->commands());
    if (SUCCEEDED(hr) && validateFrame) hr=retained->queue->appendConsumer(presentationLease,
        retained->presentationReadList.Get());
    if (SUCCEEDED(hr)) hr=retained->queue->finishConsumers(presentationLease);
    HRESULT presented=S_OK;
    if(SUCCEEDED(hr) && visiblePresentation)
        presented=retained->dxgiPresentation->present();
    if (SUCCEEDED(hr)) hr=retained->queue->wait(retained->submission,30000);
    if (SUCCEEDED(hr)) hr=retained->queue->release(retained->submission);
    if (FAILED(hr))
    {
        retained->uncertain=true;
        LL_WARNS("Firedodo") << label << " FAIL stage=submit-or-retire hr=0x"
            << std::hex << hr << " ngx=0x"
            << mNativeNGXSession->dlss().lastNgxResult() << std::dec
            << "; scene, readback, session and source snapshots remain retained fail-closed."
            << LL_ENDL;
        return false;
    }
    if(FAILED(presented)) return discardUnsubmitted("isolated-dxgi-present",presented);

    auto& stats=retained->stats[retained->accepted];
    const HRESULT inspected=validateFrame?retained->readback.inspect(stats):S_OK;
    const HRESULT inspectedRaw=validateFrame && retained->dumpOracle?
        retained->rawSceneReadback.inspect(retained->rawSceneStats):S_OK;
    bool layersPassed=true;
    if(validateFrame && retained->dumpOracle)
        for(unsigned n=0;n<retained->oracleLayerCount;++n)
        {
            const HRESULT layerInspected=retained->oracleLayerReadbacks[n].inspect(
                retained->oracleLayerStats[n]);
            layersPassed=layersPassed && SUCCEEDED(layerInspected) &&
                retained->oracleLayerStats[n].pixels==
                    static_cast<std::uint64_t>(render.width)*render.height &&
                retained->oracleLayerStats[n].finite;
        }
    auto& sdrStats=retained->presentationStats[retained->accepted];
    auto& sdrParity=retained->presentationParity[retained->accepted];
    const HRESULT inspectedSdr=validateFrame?retained->presentationReadback.inspect(sdrStats):S_OK;
    const HRESULT inspectedParity=validateFrame?
        firedodo_native::CloudReadback::inspectSdrToneMap(
            retained->readback,retained->presentationReadback,sdrParity,
            retained->toneMap):S_OK;
    const auto sdrExtent=retained->presentation->extent();
    const std::uint64_t hdrExpected=static_cast<std::uint64_t>(output.width)*output.height;
    const std::uint64_t sdrExpected=static_cast<std::uint64_t>(sdrExtent.width)*sdrExtent.height;
    const bool rawPassed=!retained->dumpOracle || (layersPassed && SUCCEEDED(inspectedRaw) &&
        retained->rawSceneStats.pixels==static_cast<std::uint64_t>(render.width)*render.height &&
        retained->rawSceneStats.finite && retained->rawSceneStats.nonzeroPixels!=0);
    const bool passed=!validateFrame || (rawPassed && SUCCEEDED(inspected) && stats.pixels==hdrExpected &&
        stats.finite && stats.nonzeroPixels!=0 && SUCCEEDED(inspectedSdr) &&
        sdrStats.pixels==sdrExpected && sdrStats.valid() && SUCCEEDED(inspectedParity) &&
        sdrParity.valid());
    if (!passed)
    {
        LL_WARNS("Firedodo") << label << " readback mismatch: rawInspect=0x" << std::hex
            << inspectedRaw << " hdrInspect=0x" << inspected << " sdrInspect=0x"
            << inspectedSdr << " parityInspect=0x"
            << inspectedParity << std::dec << " hdrPixels=" << stats.pixels << '/'
            << hdrExpected << " hdrFinite=" << stats.finite << " hdrNonzero="
            << stats.nonzeroPixels << " sdrPixels=" << sdrStats.pixels << '/'
            << sdrExpected << " sdrFinite=" << sdrStats.finite << " sdrNonzero="
            << sdrStats.nonzeroPixels << " parityPixels=" << sdrParity.pixels
            << " parityMismatchedChannels=" << sdrParity.mismatchedChannels
            << " parityMaxError=" << sdrParity.maximumError << LL_ENDL;
        return discardUnsubmitted("inspect-private-readback",FAILED(inspected)?inspected:E_FAIL);
    }
    if(validateFrame && retained->dumpOracle)
    {
        const auto save=[&](const char* name,const firedodo_native::CloudReadback& readback,
                            firedodo_native::Extent extent,const char* stage)
        {
            std::vector<float> pixels;
            const HRESULT copied=readback.copyRgba32f(pixels,true);
            const std::string prefix=retained->oracleDirectory+"/"+name;
            const bool imageSaved=SUCCEEDED(copied) && firedodo_alpha_capture::write(
                prefix+".rgba32f",pixels.data(),pixels.size()*sizeof(float));
            std::ostringstream metadata;
            metadata << "width=" << extent.width << "\nheight=" << extent.height
                << "\nformat=little-endian float32 RGBA, tightly packed, bottom row first"
                << "\nframe=" << input.frame().number << "\nfile_written=" << imageSaved
                << "\nstage=" << stage << "\n";
            const std::string text=metadata.str();
            const bool metadataSaved=firedodo_alpha_capture::write(
                prefix+".txt",text.data(),text.size());
            return imageSaved && metadataSaved;
        };
        const bool rawSaved=save("01-native-raw-scene",retained->rawSceneReadback,render,
            "native composed sRGB sky scene before legacy preparation");
        const bool hdrSaved=save("02-native-prepared-hdr",retained->readback,output,
            "native scene after legacy sRGB decode and pre-resolve preparation");
        const bool sdrSaved=save("03-native-presented-sdr",retained->presentationReadback,
            sdrExtent,"native isolated presentation target after SDR transfer");
        bool layersSaved=true;
        for(unsigned n=0;n<retained->oracleLayerCount;++n)
        {
            const auto kind=retained->oracleLayerKinds[n];
            const char* kindName=kind==firedodo_native::SpecialSourceKind::SkyHaze?"haze":
                kind==firedodo_native::SpecialSourceKind::SkySun?"sun":
                kind==firedodo_native::SpecialSourceKind::SkyMoon?"moon":
                kind==firedodo_native::SpecialSourceKind::SkyStar?"star":"cloud";
            const std::string name="00-native-layer-"+std::to_string(n)+"-"+kindName;
            const std::string stage="native isolated "+std::string(kindName)+
                " emissive layer before scene composition";
            layersSaved=save(name.c_str(),retained->oracleLayerReadbacks[n],render,
                stage.c_str()) && layersSaved;
        }
        LL_INFOS("Firedodo") << label << " native oracle capture "
            << (layersSaved && rawSaved && hdrSaved && sdrSaved?"complete: ":"incomplete: ")
            << retained->oracleDirectory << " frame=" << input.frame().number << LL_ENDL;
    }
    retained->lastFrame=input.frame().number;
    ++retained->accepted;
    const unsigned target=retained->target;
    if (retained->accepted<target)
    {
        if(liveSequence && retained->accepted==1 && retained->dxgiPresentation)
            retained->dxgiPresentation->reveal();
        LL_INFOS("Firedodo") << label << " FRAME_PASS index=" << retained->accepted
            << '/' << target << " frame=" << input.frame().number
            << " sources=" << input.count() << " validated=" << (validateFrame?1:0);
        if(validateFrame) LL_CONT << " hash=0x" << std::hex << stats.hash
            << " sdrHash=0x" << sdrStats.hash << std::dec
            << " sdrMaxError=" << sdrParity.maximumError;
        LL_CONT
            << " path=retired-before-source-release,history-retained,native-sdr-consumer,"
            << (visiblePresentation?"isolated-dxgi-present":"no-present")
            << LL_ENDL;
        return true;
    }

    hr=retained->reference?S_OK:mNativeNGXSession->dlss().releaseRetired();
    retained->queue.reset();
    retained->resolver.reset();
    if (SUCCEEDED(hr)) hr=retained->timeline->stopAndDrain(5000);
    if (FAILED(hr))
    {
        retained->uncertain=true;
        LL_WARNS("Firedodo") << label << " FAIL stage=release-or-drain hr=0x"
            << std::hex << hr << " ngx=0x"
            << mNativeNGXSession->dlss().lastNgxResult() << std::dec
            << "; session and readback ownership remain retained fail-closed."
            << LL_ENDL;
        return false;
    }
    auto completed=retained->stats;
    auto completedSdr=retained->presentationStats;
    auto completedParity=retained->presentationParity;
    const auto completedToneMap=retained->toneMap;
    const bool completedPreClamp=retained->preClamp;
    const bool completedAutoExposure=retained->autoExposure;
    const bool completedReference=retained->reference;
    const bool completedLegacySkyDecode=retained->legacySkyDecode;
    const unsigned completedCount=retained->accepted;
    const unsigned completedRebinds=retained->presentationRebinds;
    NativeSkyDxgiPresentationOwner* completedPresentation=
        retained->dxgiPresentation.release();
    delete retained;
    mNativeNGXSkyDiagnostic=nullptr;
    if(completedPresentation)
    {
        completedPresentation->gpuRetired=true;
        completedPresentation->allowClose();
        completedPresentation->reveal();
        mNativeNGXSkyPresentation=completedPresentation;
    }
    const auto& finalStats=completed[completedCount-1];
    LL_INFOS("Firedodo") << label << " PASS frames=" << completedCount
        << " sources=" << input.count() << " coverage=0x" << std::hex
        << input.coverage() << std::dec << " frame=" << input.frame().number
        << " render=" << render.width << 'x' << render.height
        << " output=" << output.width << 'x' << output.height
        << " pixels=" << finalStats.pixels << " nonzeroPixels=" << finalStats.nonzeroPixels
        << " finite=" << finalStats.finite << " range=" << finalStats.minimum << ',' << finalStats.maximum
        << " validatedFrames=" << (liveSequence?2u:completedCount)
        << " hashes=0x" << std::hex << completed[0].hash;
    if(liveSequence) LL_CONT << ",0x" << completed[completedCount-1].hash;
    else for (unsigned n=1;n<completedCount;++n) LL_CONT << ",0x" << completed[n].hash;
    LL_CONT << " sdrHashes=0x" << completedSdr[0].hash;
    if(liveSequence) LL_CONT << ",0x" << completedSdr[completedCount-1].hash;
    else for (unsigned n=1;n<completedCount;++n) LL_CONT << ",0x" << completedSdr[n].hash;
    LL_CONT << std::dec << " sdrMaxError=" << completedParity[completedCount-1].maximumError
        << " presentationResizes=" << (completedPresentation?completedPresentation->resizeCount:0)
        << " presentationRebinds=" << completedRebinds
        << " preClamp=" << completedPreClamp
        << " autoExposure=" << completedAutoExposure
        << " reference=" << completedReference
        << " legacySkyDecode=" << completedLegacySkyDecode
        << " sdrTransfer=" << static_cast<unsigned>(completedToneMap.transfer)
        << " legacyGamma=" << completedToneMap.legacyGamma
        << " presentation=" << (completedPresentation?"isolated-visible-dxgi":"offscreen")
        << " path=captured-typed-sky-scene,"
        << (completedReference?"exact-d3d12-copy-1x":"public-d3d12-dlss-quality")
        << ",private-readback,"
           "native-sdr-presentation-consumer,ordered-history,bounded-retirement,"
        << (completedPresentation?
            "no-gl-resource,no-viewer-target,isolated-dxgi-present" :
            "no-gl-resource,no-viewer-target,no-present")
        << LL_ENDL;
    return true;
#endif
}


bool FiredodoRenderBridge::releaseNativeSkyHazeDiagnostic(U32 timeoutMs)
{
    auto* owner=static_cast<NativeSkyHazeDiagnosticOwner*>(mNativeSkyHazeDiagnostic);
    if(!owner) return true;
    if(owner->uncertain) return false;
    if(owner->submitted)
    {
        const HRESULT retired=owner->renderer.wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->submitted=false;
    }
    if(owner->consumerSubmitted)
    {
        if(!owner->consumer || !owner->scene || !owner->sceneFenceIdentity) return false;
        const HRESULT retired=owner->consumer->wait(timeoutMs);
        if(FAILED(retired) || FAILED(owner->scene->retire(owner->sceneFenceIdentity,
            owner->consumer->submitted()))) return false;
        owner->consumerSubmitted=false;
    }
    delete owner; mNativeSkyHazeDiagnostic=nullptr; return true;
}

bool FiredodoRenderBridge::releaseNativeSkyStarDiagnostic(U32 timeoutMs)
{
    auto* owner=static_cast<NativeSkyStarDiagnosticOwner*>(mNativeSkyStarDiagnostic);
    if(!owner) return true;
    if(owner->uncertain) return false;
    if(owner->submitted)
    {
        const HRESULT retired=owner->renderer.wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->submitted=false;
    }
    if(owner->consumerSubmitted)
    {
        if(!owner->consumer || !owner->scene || !owner->sceneFenceIdentity) return false;
        const HRESULT retired=owner->consumer->wait(timeoutMs);
        if(FAILED(retired) || FAILED(owner->scene->retire(owner->sceneFenceIdentity,
            owner->consumer->submitted()))) return false;
        owner->consumerSubmitted=false;
    }
    delete owner; mNativeSkyStarDiagnostic=nullptr; return true;
}

bool FiredodoRenderBridge::releaseNativeSkyBodyDiagnostic(U32 timeoutMs)
{
    auto* owners=static_cast<NativeSkyBodyDiagnosticSet*>(mNativeSkyBodyDiagnostic);
    if(!owners) return true;
    for(auto& storage:owners->owners)
    {
        auto* owner=storage.get();
        if(!owner) continue;
        if(owner->uncertain) return false;
        if(owner->submitted)
        {
            const HRESULT retired=owner->renderer.wait(timeoutMs);
            if(FAILED(retired)) return false;
            owner->submitted=false;
        }
        if(owner->consumerSubmitted)
        {
            if(!owner->consumer || !owner->scene || !owner->sceneFenceIdentity) return false;
            const HRESULT retired=owner->consumer->wait(timeoutMs);
            if(FAILED(retired) || FAILED(owner->scene->retire(owner->sceneFenceIdentity,
                owner->consumer->submitted()))) return false;
            owner->consumerSubmitted=false;
        }
    }
    delete owners; mNativeSkyBodyDiagnostic=nullptr; return true;
}

bool FiredodoRenderBridge::releaseNativeTerrainDiagnostic(U32 timeoutMs)
{
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner) return true;
    if(owner->uncertain) return false;
    if(owner->spotProjectorsSubmitted)
    {
        if(!owner->spotProjectorCommands || !owner->spotProjectors) return false;
        const HRESULT retired=owner->spotProjectorCommands->wait(timeoutMs);
        if(FAILED(retired) || FAILED(owner->spotProjectors->ready())) return false;
        owner->spotProjectorsSubmitted=false;
    }
    if(owner->ambientOcclusionSubmitted)
    {
        if(!owner->ambientOcclusionCommands) return false;
        const HRESULT retired=owner->ambientOcclusionCommands->wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->ambientOcclusionSubmitted=false;
    }
    if(owner->projectorShadowSubmitted)
    {
        if(!owner->projectorShadowCommands) return false;
        const HRESULT retired=owner->projectorShadowCommands->wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->projectorShadowSubmitted=false;
    }
    if(owner->directionalShadowSubmitted)
    {
        if(!owner->directionalShadowCommands) return false;
        const HRESULT retired=owner->directionalShadowCommands->wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->directionalShadowSubmitted=false;
    }
    if(owner->submitted)
    {
        const HRESULT retired=owner->renderer.wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->submitted=false;
    }
    if(owner->sceneSubmitted)
    {
        if(!owner->sceneCommands) return false;
        const HRESULT retired=owner->sceneCommands->wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->sceneSubmitted=false;
    }
    delete owner; mNativeTerrainDiagnostic=nullptr; return true;
}

bool FiredodoRenderBridge::releaseNativeTreeDiagnostic(U32 timeoutMs)
{
    auto* owner=static_cast<NativeTreeDiagnosticOwner*>(mNativeTreeDiagnostic);
    if(owner && !releaseNativeTreeOwner(owner,timeoutMs)) return false;
    delete owner;
    mNativeTreeDiagnostic=nullptr;
    return releaseNativeTerrainSkyTreeLayers(mNativeTerrainSkyTreeLayers,timeoutMs);
}

bool FiredodoRenderBridge::releaseNativeGrassDiagnostic(U32 timeoutMs)
{
    auto* owner=static_cast<NativeGrassDiagnosticOwner*>(mNativeGrassDiagnostic);
    if(!owner) return true;
    if(owner->uncertain) return false;
    if(owner->submitted)
    {
        const HRESULT retired=owner->renderer.wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->submitted=false;
    }
    if(owner->sceneSubmitted)
    {
        if(!owner->sceneCommands) return false;
        const HRESULT retired=owner->sceneCommands->wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->sceneSubmitted=false;
    }
    delete owner; mNativeGrassDiagnostic=nullptr; return true;
}

bool FiredodoRenderBridge::releaseNativeWaterDiagnostic(U32 timeoutMs)
{
    pollNativeWaterNormalFrameDiagnostic();
    if(mNativeWaterNormalFrameJob)return false; // no re-use of worker-owned resources
    auto* owner=static_cast<NativeWaterDiagnosticOwner*>(mNativeWaterDiagnostic);
    if(!owner) return true;
    if(owner->uncertain) return false;
    if(owner->submitted)
    {
        const HRESULT retired=owner->renderer.wait(timeoutMs);
        if(FAILED(retired)) return false;
        owner->submitted=false;
    }
    delete owner; mNativeWaterDiagnostic=nullptr; return true;
}

void FiredodoRenderBridge::beginNativeAmbientOcclusionCapture(
    U64 frame,U32 width,U32 height,bool enabled,U32 lightMapFormat,U32 blurFormat)
{
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive()) return;
    if(!nativeTerrainSkyPresentationIncludesAlphaBlend()) return;
    auto capture=std::make_unique<NativeAmbientOcclusionCaptureOwner>();
    delete static_cast<NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture);
    mNativeAmbientOcclusionCapture=nullptr;
    capture->frame=frame; capture->extent={width,height}; capture->enabled=enabled;
    capture->lightMapHdr=lightMapFormat==GL_RGBA16F;
    if((lightMapFormat!=GL_RGBA16F && lightMapFormat!=GL_RGBA8 && lightMapFormat!=GL_RGBA) ||
       (enabled && blurFormat!=GL_RGBA16F)) capture->projectorDiagnostic="unsupported-projector-shadow-target-format";
    if(enabled && ((lightMapFormat!=GL_RGBA16F && lightMapFormat!=GL_RGBA8 &&
        lightMapFormat!=GL_RGBA) || blurFormat!=GL_RGBA16F))
        capture->diagnostic="unsupported-ambient-occlusion-target-format";
    if(!enabled)
    {
        NativeAmbientOcclusionCaptureApi api;
        firedodo_native::AmbientOcclusionNoiseBinding noise;
        capture->rawCaptured=firedodo_native::captureAmbientOcclusionParameters(api,0,frame,
            capture->extent,false,capture->lightMapHdr,capture->parameters,noise,capture->diagnostic);
    }
    mNativeAmbientOcclusionCapture=capture.release();
#else
    (void)frame; (void)width; (void)height; (void)enabled; (void)lightMapFormat; (void)blurFormat;
#endif
}
void FiredodoRenderBridge::captureNativeAmbientOcclusion(
    U64 frame,U32 program,U32 width,U32 height)
{
#if !LL_WINDOWS
    if(!nativeTerrainSkyPresentationIncludesAlphaBlend()) return;
    auto* capture=static_cast<NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture);
    if(!capture || !capture->matches(frame,width,height) || !capture->enabled ||
        !capture->diagnostic.empty()) return;
    if(capture->rawCaptured) { capture->diagnostic="duplicate-ambient-occlusion-draw"; return; }
    NativeAmbientOcclusionCaptureApi api;
    firedodo_native::AmbientOcclusionParameters parameters;
    firedodo_native::AmbientOcclusionNoiseBinding noise;
    if(!firedodo_native::captureAmbientOcclusionParameters(api,program,frame,{width,height},
        true,capture->lightMapHdr,parameters,noise,capture->diagnostic,
        gGLManager.mGLVersion>=4.5f,gGLManager.mHasAnisotropic))
    {
        LL_WARNS("Firedodo") << "NativeAmbientOcclusion CAPTURE_FAIL frame=" << frame
            << " diagnostics=" << capture->diagnostic << LL_ENDL;
        return;
    }
    if(!parameters.useGtao)
    {
        const auto check=firedodo_native::captureSkyTexture2D(api,noise.texture,noise.sampler,
            gGLManager.mHasAnisotropic,firedodo_native::SkyTextureRole::Environment,
            noise.texture,capture->noise,&capture->diagnostic);
        if(check!=firedodo_native::SkyTextureCheck::Ready) return;
        capture->diagnostic.clear();
    }
    capture->parameters=parameters; capture->rawCaptured=true;
    LL_INFOS("Firedodo") << "NativeAmbientOcclusion CAPTURE frame=" << frame
        << " algorithm=" << (parameters.useGtao?"gtao":"ssao")
        << " lightMapHdr=" << parameters.lightMapHdr
        << " metadataOnly=1 sceneImageImports=0 authoredNoise=" << !parameters.useGtao << LL_ENDL;
#else
    (void)frame; (void)program; (void)width; (void)height;
#endif
}
void FiredodoRenderBridge::captureNativeDirectionalContactShadow(
    U64 frame,U32 program,U32 width,U32 height,U32 expectedDepthTexture)
{
#if !LL_WINDOWS
    if(!nativeTerrainSkyPresentationIncludesAlphaBlend()) return;
    auto* capture=static_cast<NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture);
    if(!capture || !capture->matches(frame,width,height) ||
       !capture->directionalContactDiagnostic.empty()) return;
    if(capture->directionalContactCaptured)
    { capture->directionalContactDiagnostic="duplicate-main-directional-contact-draw"; return; }
    const auto& pending=firedodo_directional_shadow_capture::pending();
    if(pending.frame!=frame || !pending.snapshot.ready())
    { capture->directionalContactDiagnostic="missing-same-frame-directional-casters"; return; }
    // With directional shadows disabled the main program need not contain
    // shadowUtil's uniforms. Its existing neutral PCF path remains sufficient.
    if(!pending.snapshot.parameters().enabled) return;
    NativeAmbientOcclusionCaptureApi api;
    firedodo_native::DirectionalContactShadowParameters parameters;
    if(!firedodo_native::captureMainContactShadowParameters(api,program,frame,{width,height},
        expectedDepthTexture,parameters,capture->directionalContactDiagnostic,
        gGLManager.mGLVersion>=4.5f,gGLManager.mHasAnisotropic))
    {
        LL_WARNS("Firedodo") << "NativeDirectionalContact CAPTURE_FAIL frame=" << frame
            << " diagnostics=" << capture->directionalContactDiagnostic << LL_ENDL;
        return;
    }
    capture->directionalContact=parameters; capture->directionalContactCaptured=true;
    LL_INFOS("Firedodo") << "NativeDirectionalContact CAPTURE frame=" << frame
        << " enabled=" << parameters.enabled << " depthLinear=" << parameters.depthLinear
        << " extent=" << width << 'x' << height
        << " screen=" << parameters.screenResolution[0] << 'x' << parameters.screenResolution[1]
        << " metadataOnly=1 glDepthImageImports=0" << LL_ENDL;
#else
    (void)frame; (void)program; (void)width; (void)height; (void)expectedDepthTexture;
#endif
}
void FiredodoRenderBridge::captureNativeProjectorShadow(U64 frame,U32 program,U32 width,U32 height)
{
#if !LL_WINDOWS
    if(!nativeTerrainSkyPresentationIncludesAlphaBlend()) return;
    auto* capture=static_cast<NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture);
    if(!capture || !capture->matches(frame,width,height) || !capture->projectorDiagnostic.empty()) return;
    if(capture->projectorCaptured) { capture->projectorDiagnostic="duplicate-projector-shadow-draw"; return; }
    const auto& pending=firedodo_directional_shadow_capture::pending();
    if(pending.frame!=frame || !pending.projectors.ready())
    { capture->projectorDiagnostic="missing-same-frame-projector-casters:"+pending.projectorDiagnostic; return; }
    const auto& sources=pending.projectors.parameters();
    NativeAmbientOcclusionCaptureApi api;
    firedodo_native::ProjectorShadowParameters parameters;
    if(!firedodo_native::captureProjectorShadowParameters(api,program,sources.identity,{width,height},
        sources.activeSlots,capture->lightMapHdr,parameters,capture->projectorDiagnostic,
        gGLManager.mGLVersion>=4.5f,gGLManager.mHasAnisotropic))
    {
        LL_WARNS("Firedodo") << "NativeProjectorShadow CAPTURE_FAIL frame=" << frame
            << " diagnostics=" << capture->projectorDiagnostic << LL_ENDL;
        return;
    }
    capture->projectorParameters=parameters; capture->projectorCaptured=true;
    LL_INFOS("Firedodo") << "NativeProjectorShadow CAPTURE frame=" << frame
        << " activeSlots=" << parameters.activeSlots[0] << ',' << parameters.activeSlots[1]
        << " metadataOnly=1 glShadowImageImports=0" << LL_ENDL;
#else
    (void)frame; (void)program; (void)width; (void)height;
#endif
}

void FiredodoRenderBridge::captureNativeAmbientOcclusionBlur(
    U64 frame,U32 program,U32 width,U32 height,U32 pass)
{
#if !LL_WINDOWS
    if(!nativeTerrainSkyPresentationIncludesAlphaBlend()) return;
    auto* capture=static_cast<NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture);
    if(!capture || !capture->matches(frame,width,height) || !capture->enabled ||
        !capture->diagnostic.empty()) return;
    if(pass>=2 || !capture->rawCaptured || capture->blurCaptured[pass] ||
        (pass==1 && !capture->blurCaptured[0]))
    { capture->diagnostic="missing-duplicate-or-unordered-ambient-occlusion-blur"; return; }
    NativeAmbientOcclusionCaptureApi api;
    firedodo_native::AmbientOcclusionBlurParameters parameters;
    if(!firedodo_native::captureAmbientOcclusionBlur(api,program,frame,{width,height},pass,
        parameters,capture->diagnostic,gGLManager.mGLVersion>=4.5f,gGLManager.mHasAnisotropic))
    {
        LL_WARNS("Firedodo") << "NativeAmbientOcclusion BLUR_CAPTURE_FAIL frame=" << frame
            << " pass=" << pass << " diagnostics=" << capture->diagnostic << LL_ENDL;
        return;
    }
    capture->parameters.blur[pass]=parameters; capture->blurCaptured[pass]=true;
#else
    (void)frame; (void)program; (void)width; (void)height; (void)pass;
#endif
}

void FiredodoRenderBridge::captureNativeDeferredSkyColorPolicy(
    U64 frame,U32 program,U32 width,U32 height)
{
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive()) return;
    if(!nativeTerrainSkyPresentationIncludesAlphaBlend()) return;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner) return;
    if(owner->frame!=frame || owner->width!=width || owner->height!=height)
    {
        LL_WARNS("Firedodo") << "NativeDeferredSkyColorPolicy REJECT frame=" << frame
            << " ownerFrame=" << owner->frame << " extent=" << width << 'x' << height
            << " ownerExtent=" << owner->width << 'x' << owner->height
            << " reason=frame-or-extent-mismatch" << LL_ENDL;
        return;
    }
    if(owner->nativeSceneProbesRequested && !captureNativeSceneProbeSelection(*owner,
        static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate),static_cast<ID3D12Device*>(mD3D12Device),
        static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch,this,frame,program))
    {
        cancelNativeTerrainSkyPresentation("native-scene-probes-require-complete-settled-selected-bank");return;
    }
    if(!LLPipeline::sReflectionProbesEnabled) {
        std::string skyDiagnostic;
        const U32 required=firedodo_native::WorldCpuSkyCube|firedodo_native::WorldCpuSkyMatrix|
            firedodo_native::WorldCpuSkyAmbiance|firedodo_native::WorldCpuSkyBrdf|
            firedodo_native::WorldCpuSkyLightFunc|firedodo_native::WorldCpuSkySpecularOcclusion;
        if(program!=gDeferredSoftenProgram.mProgramObject ||
           !captureNativeWorldCpuSkyBinding(frame,gDeferredSoftenProgram,skyDiagnostic,required)) {
            LL_WARNS("Firedodo") << "NativeWorldCpuSky DEFERRED_REJECT frame=" << frame
                << " reason=" << skyDiagnostic << LL_ENDL;
            return;
        }
    }
    if(owner->deferredSkyPolicy.valid() && owner->waterAbsorption.valid()) return;
    // Query the actual matched main-view soften draw. These entry points do
    // not change GL bindings or import an image into the native render path.
    struct Api
    {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
        decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    std::string diagnostic;
    firedodo_native::DeferredSkyColorPolicy skyPolicy;
    firedodo_native::WaterAbsorptionSnapshot waterAbsorption;
    if(!firedodo_native::captureDeferredSkyColorPolicy(api,program,frame,{width,height},
        skyPolicy,diagnostic) ||
       !firedodo_native::captureWaterAbsorption(api,program,frame,{width,height},
        waterAbsorption,diagnostic))
    {
        LL_WARNS("Firedodo") << "NativeDeferredSkyColorPolicy FAIL frame=" << frame
            << " diagnostics=" << diagnostic << LL_ENDL;
        return;
    }
    owner->deferredSkyPolicy=skyPolicy;
    owner->waterAbsorption=waterAbsorption;
    LL_INFOS("Firedodo") << "NativeOpaqueWaterAbsorption CAPTURE frame=" << frame
        << " plane=" << waterAbsorption.waterPlane[0] << ',' << waterAbsorption.waterPlane[1]
        << ',' << waterAbsorption.waterPlane[2] << ',' << waterAbsorption.waterPlane[3]
        << " inverseProjection=actual-linked-soften metadataOnly=1 sceneImageImports=0" << LL_ENDL;
    LL_INFOS("Firedodo") << "NativeDeferredSkyColorPolicy frame=" << frame
        << " skyHdrScale=" << owner->deferredSkyPolicy.skyHdrScale
        << " classicMode=" << owner->deferredSkyPolicy.classicMode
        << " combinedScale=" << owner->deferredSkyPolicy.scale()
        << " metadataOnly=1 sceneImageImports=0" << LL_ENDL;
#else
    (void)frame; (void)program; (void)width; (void)height;
#endif
}

bool FiredodoRenderBridge::captureNativeLightingParameters(
    firedodo_native::TerrainLightingParameters& parameters) const
{
    parameters={};
    LLEnvironment& environment=LLEnvironment::instance();
    const bool sunUp=environment.getIsSunUp();
    const bool moonUp=environment.getIsMoonUp();
    const LLSettingsSky::ptr_t sky=environment.getCurrentSky();
    if(!sky) { parameters.preExposure=0.f; return false; }

    LLVector3 worldDirection=sunUp?environment.getSunDirection():environment.getMoonDirection();
    LLColor3 direct=sunUp?sky->getSunlightColor():sky->getMoonlightColor();
    if(!sunUp && !moonUp)
    {
        worldDirection.setVec(0.f,1.f,0.f);
        direct.setVec(0.f,0.f,0.f);
    }
    // A material capture can run after applyModelMatrix for the final mesh.
    // Sun/moon directions belong to the camera view, independently of that
    // object's rotation or scale (the same view used by the probe capture).
    const glm::mat4 cameraView(glm::make_mat4(gGLModelView));
    glm::vec4 eyeDirection=cameraView*glm::vec4(
        worldDirection.mV[0],worldDirection.mV[1],worldDirection.mV[2],0.f);
    const float length=glm::length(glm::vec3(eyeDirection));
    if(length<=0.f || !std::isfinite(length)) { parameters.preExposure=0.f; return false; }
    eyeDirection/=length;
    parameters.lightDirection={{eyeDirection.x,eyeDirection.y,eyeDirection.z}};

    F32 maximum=llmax(direct.mV[0],direct.mV[1],direct.mV[2]);
    if(maximum>1.f) direct*=1.f/maximum;
    for(F32& component:direct.mV) component=llclamp(component,0.f,1.f);
    static LLCachedControl<bool> autoAdjust(gSavedSettings,"RenderSkyAutoAdjustLegacy",false);
    static LLCachedControl<F32> sunScale(gSavedSettings,"RenderSkyAutoAdjustSunColorScale",1.f);
    if(sunUp && autoAdjust && sky->canAutoAdjust()) direct*=sunScale;
    LLColor4 ambient=sky->getTotalAmbient();
    static LLCachedControl<F32> ambientAdjust(gSavedSettings,"RenderSkyAutoAdjustAmbientScale",.75f);
    if(autoAdjust && sky->canAutoAdjust() && sky->getReflectionProbeAmbiance()==0.f)
        ambient*=ambientAdjust;
    LLColor3 blueDensity=sky->getBlueDensity();
    static LLCachedControl<F32> blueDensityAdjust(gSavedSettings,
        "RenderSkyAutoAdjustBlueDensityScale",1.f);
    if(autoAdjust && sky->canAutoAdjust()) blueDensity*=blueDensityAdjust;
    const LLVector4 lightNorm=environment.getClampedLightNorm();
    static LLCachedControl<bool> hdr(gSavedSettings,"RenderHDREnabled",false);
    static LLCachedControl<F32> sunlightScale(gSavedSettings,"RenderSkySunlightScale",1.5f);
    static LLCachedControl<F32> sunlightHdrScale(gSavedSettings,"RenderHDRSkySunlightScale",1.5f);
    static LLCachedControl<F32> ambientScale(gSavedSettings,"RenderSkyAmbientScale",1.5f);
    parameters.sunlight={{direct.mV[0],direct.mV[1],direct.mV[2]}};
    parameters.ambient={{ambient.mV[0],ambient.mV[1],ambient.mV[2]}};
    parameters.lightNorm={{lightNorm.mV[0],lightNorm.mV[1],lightNorm.mV[2]}};
    parameters.blueDensity={{blueDensity.mV[0],blueDensity.mV[1],blueDensity.mV[2]}};
    parameters.classicMode=sky->canAutoAdjust() && !autoAdjust?1.f:0.f;
    parameters.skyAmbientScale=ambientScale;
    parameters.skySunlightScale=hdr?sunlightHdrScale:sunlightScale;
    parameters.cloudShadow=sky->getCloudShadow();
    parameters.hazeDensity=sky->getHazeDensity();
    parameters.densityMultiplier=sky->getDensityMultiplier();
    parameters.maxY=sky->getMaxY();
    parameters.preExposure=1.f;
    parameters.ssaoIrradianceScale=gSavedSettings.getF32("RenderSSAOIrradianceScale");
    parameters.ssaoIrradianceMax=gSavedSettings.getF32("RenderSSAOIrradianceMax");
    const LLVector3 ssaoEffect=gSavedSettings.getVector3("RenderSSAOEffect");
    parameters.ssaoEffectValue=ssaoEffect.mV[0];
    parameters.ssaoEffectSaturation=ssaoEffect.mV[1];
    return parameters.valid();
}


bool FiredodoRenderBridge::captureNativeWorldCpuSkyBinding(U64 frame,LLGLSLShader& shader,
    std::string& diagnostic,U32 requiredFields)
{
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    if (firedodoIsNativeD3D12ZeroGlModeActive()) return true;
    using namespace firedodo_native;
    diagnostic.clear();
    // Source generations retain their own independent admission/capture policy.
    if(LLPipeline::sReflectionProbesEnabled || LLPipeline::sImpostorRender ||
       LLPipeline::sShadowRender || LLPipeline::sRenderingHUDs || gCubeSnapshot ||
       gPipeline.mHeroProbeManager.isRenderingPlanarMirror() ||
       !nativeTerrainSkyPresentationIncludesAlphaBlend()) return true;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner) return true;
    const auto fail=[&](const std::string& reason) {
        diagnostic=reason;owner->class2SkyRejected=true;
        owner->pbrLighting={};return false;
    };
    if(owner->frame!=frame || owner->class2SkyRejected ||
       LLGLSLShader::sCurBoundShaderPtr!=&shader || !shader.isComplete())
        return fail("world-cpu-sky-frame-program-or-prior-rejection");
    if(!requiredFields) {
        const auto matches=[&](const LLGLSLShader& base) {
            return &shader==&base || &shader==base.mRiggedVariant;
        };
        if(matches(gDeferredSoftenProgram))requiredFields=63;
        else if(matches(gDeferredPBRAlphaProgram))requiredFields=WorldCpuSkyCube|WorldCpuSkyMatrix|
            WorldCpuSkyAmbiance|WorldCpuSkyBrdf;
        else if(matches(gDeferredAlphaProgram) || matches(gDeferredAvatarAlphaProgram) ||
                matches(gFiredodoLitAlphaProgram) || matches(gFiredodoNormalAlphaProgram))
            requiredFields=WorldCpuSkyAmbiance;
        else if(matches(gDeferredFullbrightShinyProgram))requiredFields=WorldCpuSkyCube|WorldCpuSkyMatrix;
        else for(S32 index=0;index<LLMaterial::SHADER_COUNT*2;++index) {
            if(!matches(gDeferredMaterialProgram[index]))continue;
            const auto alpha=shader.mDefines.find("DIFFUSE_ALPHA_MODE");
            if(alpha!=shader.mDefines.end() && alpha->second=="1")
                requiredFields=WorldCpuSkyCube|WorldCpuSkyMatrix|WorldCpuSkyAmbiance|WorldCpuSkyLightFunc;
            break;
        }
    }
    if(!requiredFields && glGetUniformLocation(shader.mProgramObject,"environmentMap")<0 &&
       glGetUniformLocation(shader.mProgramObject,"reflection_probe_ambiance")<0) {
        // Harmless unlit programs need no CPU sky owner. A stale class3
        // program must not masquerade as one merely by lacking class2 names.
        if(glGetUniformBlockIndex(shader.mProgramObject,"ReflectionProbes")!=GL_INVALID_INDEX)
            return fail("world-cpu-sky-unexpected-class3-block");
        for(const char* name:{"reflectionProbes","irradianceProbes","heroProbes","refmapCount"})
            if(glGetUniformLocation(shader.mProgramObject,name)>=0)
                return fail("world-cpu-sky-unexpected-class3-field");
        if(glGetError()!=GL_NO_ERROR)return fail("world-cpu-sky-inactive-provider-reflection");
        return true;
    }
    try {
    if(gSky.mVOSkyp.isNull()) return fail("world-cpu-sky-missing-procedural-owner");
    auto* cube=gSky.mVOSkyp->getCubeMap();
    std::array<LLPointer<LLImageRaw>,6> faces;U32 cubeName=0;U64 revision=0;
    if(!cube || !cube->firedodoRawSkyFaces(faces,cubeName,revision))
        return fail("world-cpu-sky-unpublished-original-faces");
    const U32 brdf=gPipeline.mPbrBrdfLut.getTexture(0),lightFunc=gPipeline.mLightFunc;
    struct Api {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
        decltype(::glGetUniformBlockIndex) glGetUniformBlockIndex=::glGetUniformBlockIndex;
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
        decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
        decltype(&::glGetTexParameteriv) glGetTexParameteriv=&::glGetTexParameteriv;
        decltype(&::glGetTexParameterfv) glGetTexParameterfv=&::glGetTexParameterfv;
        decltype(&::glGetTexLevelParameteriv) glGetTexLevelParameteriv=&::glGetTexLevelParameteriv;
        decltype(&::glGetError) glGetError=&::glGetError;
        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
    } api;
    WorldCpuSkyBinding observed;
    if(!captureWorldCpuSkyBinding(api,shader.mProgramObject,cubeName,brdf,lightFunc,
        requiredFields,observed,diagnostic,gGLManager.mHasAnisotropic)) return fail(diagnostic);
    if(!observed.fields) return true; // This linked draw does not consume the provider.
    auto& lighting=owner->pbrLighting;
    if(lighting.class2CpuSky) {
        // The immutable image payload was validated when frozen. Re-witness
        // active bindings/policy here without rescanning 98,304 CPU values per draw.
        if(lighting.frame!=frame || lighting.probesEnabled || lighting.radiance.resource()!=cubeName ||
           lighting.radiance.revision()!=revision || lighting.brdf.resource!=brdf ||
           lighting.legacyLightFunc.resource!=lightFunc ||
           ((observed.fields&WorldCpuSkyMatrix) && observed.environmentTransform!=lighting.environmentTransform) ||
           ((observed.fields&WorldCpuSkyAmbiance) && observed.ambiance!=lighting.reflectionProbeAmbiance) ||
           ((observed.fields&WorldCpuSkySpecularOcclusion) && observed.specularOcclusion!=lighting.specularOcclusion))
            return fail("world-cpu-sky-frozen-input-changed");
    } else {
        // The main soften draw is the first complete environment witness.
        // A later optimized forward draw may only re-witness its active roles.
        constexpr std::uint32_t complete=WorldCpuSkyCube|WorldCpuSkyMatrix|WorldCpuSkyAmbiance|
            WorldCpuSkyBrdf|WorldCpuSkyLightFunc|WorldCpuSkySpecularOcclusion;
        if(&shader!=&gDeferredSoftenProgram || (observed.fields&complete)!=complete)
            return fail("world-cpu-sky-no-complete-deferred-frame-witness");
        TerrainPbrLightingSnapshot candidate;candidate.frame=frame;
        candidate.probesEnabled=false;candidate.class2CpuSky=true;
        candidate.environmentTransform=observed.environmentTransform;
        candidate.reflectionProbeAmbiance=observed.ambiance;
        candidate.specularOcclusion=(observed.fields&WorldCpuSkySpecularOcclusion)?
            observed.specularOcclusion:gSavedSettings.getBOOL("RenderSpecularOcclusion");
        std::array<float,16> projection{};const glm::mat4 current=get_current_projection();
        std::memcpy(projection.data(),glm::value_ptr(current),sizeof(projection));
        candidate.inverseProjection=terrainLightingInverseProjection(projection);
        WaterProbeMip mip;mip.width=mip.height=64;mip.rgba.resize(6*64*64*4);
        for(unsigned face=0;face<6;++face) {
            LLImageDataSharedLock lock(faces[face]);const auto* bytes=faces[face]->getData();
            if(!bytes) return fail("world-cpu-sky-original-face-lost");
            for(std::size_t at=0;at<64*64*4;++at)
                mip.rgba[face*64*64*4+at]=static_cast<float>(bytes[at])/255.f;
        }
        if(candidate.radiance.capture(frame,revision,cubeName,1,{std::move(mip)})!=WaterProbeCheck::Ready ||
           captureSkyTexture2D(api,brdf,0,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,brdf,
                candidate.brdf,&diagnostic)!=SkyTextureCheck::Ready ||
           !captureNativeLegacyLightFunc(candidate.legacyLightFunc) || !candidate.validFor(frame))
            return fail("world-cpu-sky-original-input-freeze:"+diagnostic);
        lighting=std::move(candidate);
        LL_INFOS("Firedodo") << "NativeWorldCpuSky FREEZE frame=" << frame
            << " cube=" << cubeName << " revision=" << revision << " faces=6 extent=64 mipCount=1"
            << " ambiance=" << lighting.reflectionProbeAmbiance
            << " sceneImageImports=0 probeImageImports=0 skyImageReadbacks=0" << LL_ENDL;
    }
    if(((observed.fields&WorldCpuSkyBrdf) && !nativeWorldCpuSkyLutPolicy(lighting.brdf,false)) ||
       ((observed.fields&WorldCpuSkyLightFunc) && !nativeWorldCpuSkyLutPolicy(lighting.legacyLightFunc,true)))
        return fail("world-cpu-sky-frozen-lut-policy-changed");
    owner->class2SkyObserved|=observed.fields;
    return true;
    } catch(const std::exception& error) { return fail(std::string("world-cpu-sky-freeze-exception:")+error.what()); }
#else
    (void)frame; (void)shader; (void)requiredFields;
    diagnostic.clear();
    return true;
#endif
}

bool FiredodoRenderBridge::captureNativeWorldCpuSkyWater(U64 frame,LLGLSLShader& shader,
    firedodo_native::WaterProbeSnapshot& cube,std::array<float,9>& environment,
    float& ambiance,std::string& diagnostic)
{
    using namespace firedodo_native;
    cube.clear();environment={};ambiance=0;
#if !LL_WINDOWS
    if(!captureNativeWorldCpuSkyBinding(frame,shader,diagnostic,WorldCpuSkyCube|WorldCpuSkyMatrix)) return false;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || owner->class2SkyRejected || !owner->pbrLighting.hasClass2CpuSky() ||
       !owner->pbrLighting.validFor(frame)) { diagnostic="water-cpu-sky-missing-owned-frame";return false; }
    cube=owner->pbrLighting.radiance;environment=owner->pbrLighting.environmentTransform;
    ambiance=glGetUniformLocation(shader.mProgramObject,"reflection_probe_ambiance")<0?
        0.f:owner->pbrLighting.reflectionProbeAmbiance;return true;
#else
    (void)frame; (void)shader;
    diagnostic="water-cpu-sky-missing-owned-frame";
    return false;
#endif
}


bool FiredodoRenderBridge::runNativeTreeDiagnostic(
    const firedodo_native::TreeSnapshot& snapshot,
    const firedodo_native::TreeFrameView& view,
    const firedodo_native::TerrainLightingParameters* lightingParameters,
    const firedodo_native::TerrainParityReference* reference,
    bool composeScene)
{
    const bool lightScene=lightingParameters!=nullptr;
    if(!snapshot.ready() || !view.valid(snapshot.draws().size()) ||
       (lightScene && !lightingParameters->valid()) || (composeScene && !lightScene))
    {
        LL_WARNS("Firedodo") << "NativeTreeOnce rejected invalid owned input." << LL_ENDL;
        return false;
    }
    const bool compareOpenGL=reference!=nullptr;
    std::array<std::vector<float>,3> glReference{};
    std::vector<float> glDepthReference;
    std::vector<float> glCoverage;
    if(compareOpenGL)
    {
        firedodo_native::TerrainParityReference after;
        if(!reference->valid() || reference->width!=view.width || reference->height!=view.height ||
            !captureNativeTerrainParityBaseline(after,view.width,view.height) ||
            !firedodo_native::buildTerrainChangeMask(reference->before,after.before,
                view.width,view.height,glCoverage))
        {
            LL_WARNS("Firedodo") << "NativeTreeParityOnce rejected invalid OpenGL before/after reference."
                << LL_ENDL;
            return false;
        }
        glReference=std::move(after.before);
        glDepthReference=std::move(after.depth);
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue)
    {
        LL_WARNS("Firedodo") << "NativeTreeOnce rejected unavailable D3D12 backend." << LL_ENDL;
        return false;
    }
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    const bool collectPresentationLayer=lightScene && !compareOpenGL && !composeScene &&
        nativeTerrainSkyPresentationIncludesTree();
    auto* collectedLayers=collectPresentationLayer?
        static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers):nullptr;
    if(collectPresentationLayer)
    {
        if(!collectedLayers)
        {
            collectedLayers=new NativeTerrainSkyTreeLayerSet();
            collectedLayers->frame=snapshot.identity().frame;
            collectedLayers->width=view.width;
            collectedLayers->height=view.height;
            mNativeTerrainSkyTreeLayers=collectedLayers;
        }
        const std::size_t maximumTrees=firedodo_native::LitSceneLayerSet::capacity-1-
            (nativeTerrainSkyPresentationIncludesGrass()?1u:0u)-
            (nativeTerrainSkyPresentationIncludesSimple()?1u:0u)-
            (nativeTerrainSkyPresentationIncludesAlphaMask()?1u:0u)-
            (nativeTerrainSkyPresentationIncludesPbrMesh()?2u:0u)-
            (nativeTerrainSkyPresentationIncludesLegacyMaterial()?1u:0u)-
            (nativeTerrainSkyPresentationIncludesAvatar()?1u:0u);
        if(collectedLayers->frame!=snapshot.identity().frame ||
           collectedLayers->width!=view.width || collectedLayers->height!=view.height ||
           collectedLayers->owners.size()>=maximumTrees)
        {
            LL_WARNS("Firedodo")
                << "NativeSkyTerrainVegetationDLSSPresentOnce rejected mismatched or excessive tree pool."
                << LL_ENDL;
            return false;
        }
    }
    auto* owner=collectPresentationLayer?nullptr:
        static_cast<NativeTreeDiagnosticOwner*>(mNativeTreeDiagnostic);
    if(owner && owner->uncertain) return false;
    if(owner && owner->submitted)
    {
        const HRESULT prior=owner->renderer.ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << "NativeTreeOnce deferred while the prior submission remains in flight."
                << LL_ENDL;
            return false;
        }
        if(FAILED(prior)) { owner->uncertain=owner->renderer.poisoned(); return false; }
        owner->submitted=false;
    }
    if(owner && owner->sceneSubmitted)
    {
        if(!owner->sceneCommands) return false;
        const HRESULT prior=owner->sceneCommands->ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << "NativeTreeLightingOnce deferred while the prior scene submission remains in flight."
                << LL_ENDL;
            return false;
        }
        if(FAILED(prior)) { owner->uncertain=owner->sceneCommands->poisoned(); return false; }
        owner->sceneSubmitted=false;
    }
    if(!owner)
    {
        auto candidate=std::make_unique<NativeTreeDiagnosticOwner>();
        firedodo_native::TerrainPipelineConfig config;
        config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
        std::string diagnostics;
        const HRESULT created=candidate->renderer.create(device,queue,config,snapshot,&diagnostics);
        if(FAILED(created))
        {
            LL_WARNS("Firedodo") << "NativeTreeOnce creation failed hr=0x" << std::hex
                << created << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        owner=candidate.release();
        if(collectPresentationLayer)
            collectedLayers->owners.emplace_back(owner);
        else
            mNativeTreeDiagnostic=owner;
    }
    owner->readbacks={}; owner->depthReadback={}; owner->outputSnapshot={};
    owner->sceneOwner.reset(); owner->scene.reset(); owner->lighting.reset();
    owner->composedTargets.reset(); owner->composer.reset();
    owner->sceneCommands.reset(); owner->lightingReadback={};
    owner->composedColorReadback={}; owner->composedDepthReadback={};
    HRESULT hr=owner->renderer.record(snapshot,view);
    if(SUCCEEDED(hr) && lightScene) hr=owner->renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<owner->readbacks.size();++index)
    {
        hr=owner->readbacks[index].create(device,owner->renderer.output(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=owner->readbacks[index].record(owner->renderer.readbackCommands(),
            owner->renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,owner->renderer.depthOutput(),
        view.width,view.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(owner->renderer.readbackCommands(),
        owner->renderer.depthOutput());
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeTreeOnce recording failed hr=0x" << std::hex
            << hr << std::dec << LL_ENDL;
        if(collectPresentationLayer)
            collectedLayers->owners.pop_back();
        else
        {
            delete owner;
            mNativeTreeDiagnostic=nullptr;
        }
        return false;
    }
    owner->frame=snapshot.identity().frame; owner->revision=snapshot.identity().revision;
    owner->width=view.width; owner->height=view.height;
    hr=owner->renderer.submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeTreeOnce submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true; hr=owner->renderer.wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeTreeOnce did not retire within the bounded wait; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;

    bool lightingPassed=!lightScene;
    firedodo_native::CloudReadbackStats lightingStats;
    if(lightScene)
    {
        firedodo_native::Frame sceneFrame;
        sceneFrame.number=owner->frame;
        sceneFrame.reset=firedodo_native::Reset::FirstFrame;
        sceneFrame.preExposure=lightingParameters->preExposure;
        const firedodo_native::Extent sceneExtent={owner->width,owner->height};
        firedodo_native::TerrainSceneInput sceneInput;
        owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
        owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
        owner->lighting=std::make_unique<firedodo_native::TerrainLightingDiagnosticFrame>();
        owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
        hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),sceneFrame,sceneExtent,
            sceneInput,firedodo_native::Opaque|firedodo_native::Alpha)?S_OK:E_INVALIDARG;
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
        if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
        std::string diagnostics;
        if(SUCCEEDED(hr)) hr=owner->lighting->record(device,owner->sceneCommands->list(),
            *owner->scene,*lightingParameters,&diagnostics);
        firedodo_native::TerrainLitSceneInput litInput;
        if(SUCCEEDED(hr) && composeScene)
            hr=litInput.bind(*owner->lighting,*owner->scene)?S_OK:E_INVALIDARG;
        if(SUCCEEDED(hr) && composeScene)
        {
            owner->composedTargets=std::make_unique<firedodo_native::Targets>();
            owner->composer=std::make_unique<firedodo_native::TerrainLitSceneComposer>();
            const firedodo_native::Config config{{owner->width,owner->height},
                {owner->width,owner->height}};
            hr=owner->composedTargets->create(device,config);
            if(SUCCEEDED(hr)) hr=owner->composer->create(device);
            const float clear[4]={0.f,0.f,0.f,0.f};
            if(SUCCEEDED(hr)) hr=owner->composer->record(owner->sceneCommands->list(),litInput,
                owner->composedTargets->color.Get(),owner->composedTargets->depth.Get(),
                owner->width,owner->height,clear);
            const auto transition=[](ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
                D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
                D3D12_RESOURCE_BARRIER barrier={};
                barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
                list->ResourceBarrier(1,&barrier);
            };
            if(SUCCEEDED(hr))
            {
                transition(owner->sceneCommands->list(),owner->composedTargets->color.Get(),
                    D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(owner->sceneCommands->list(),owner->composedTargets->depth.Get(),
                    D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
                hr=owner->composedColorReadback.create(device,
                    owner->composedTargets->color.Get(),owner->width,owner->height);
            }
            if(SUCCEEDED(hr)) hr=owner->composedColorReadback.record(owner->sceneCommands->list(),
                owner->composedTargets->color.Get());
            if(SUCCEEDED(hr)) hr=owner->composedDepthReadback.create(device,
                owner->composedTargets->depth.Get(),owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=owner->composedDepthReadback.record(owner->sceneCommands->list(),
                owner->composedTargets->depth.Get());
        }
        if(SUCCEEDED(hr)) hr=owner->lightingReadback.create(device,owner->lighting->color(),
            owner->width,owner->height);
        if(SUCCEEDED(hr)) hr=owner->lightingReadback.record(owner->sceneCommands->list(),
            owner->lighting->color());
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
        if(SUCCEEDED(hr))
        {
            owner->sceneSubmitted=true;
            hr=owner->sceneCommands->wait(5000);
            if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
        }
        if(FAILED(hr))
        {
            owner->uncertain=owner->sceneCommands && owner->sceneCommands->poisoned();
            LL_WARNS("Firedodo") << "NativeTreeLightingOnce failed hr=0x" << std::hex
                << hr << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        lightingPassed=SUCCEEDED(owner->lightingReadback.inspect(lightingStats)) &&
            owner->lighting->valid() && owner->lighting->frame().number==owner->frame &&
            owner->lighting->extent().width==owner->width &&
            owner->lighting->extent().height==owner->height && lightingStats.finite &&
            lightingStats.nonzeroPixels>0;
        if(lightingPassed && composeScene)
        {
            firedodo_native::CloudReadbackStats composedStats,composedDepthStats;
            std::vector<float> lightingPixels,composedPixels,sourceDepth,composedDepth;
            lightingPassed=owner->scene->coverage()==
                    (firedodo_native::Opaque|firedodo_native::Alpha) &&
                owner->lighting->coverage()==(firedodo_native::Opaque|firedodo_native::Alpha) &&
                SUCCEEDED(owner->composedColorReadback.inspect(composedStats)) &&
                SUCCEEDED(owner->composedDepthReadback.inspect(composedDepthStats)) &&
                SUCCEEDED(owner->lightingReadback.copyRgba32f(lightingPixels)) &&
                SUCCEEDED(owner->composedColorReadback.copyRgba32f(composedPixels)) &&
                SUCCEEDED(owner->depthReadback.copyR32f(sourceDepth)) &&
                SUCCEEDED(owner->composedDepthReadback.copyR32f(composedDepth)) &&
                composedStats.finite && composedDepthStats.finite &&
                lightingPixels==composedPixels && sourceDepth==composedDepth;
        }
    }
    std::array<firedodo_native::CloudReadbackStats,3> stats{};
    firedodo_native::CloudReadbackStats depthStats;
    bool inspected=true;
    for(unsigned index=0;index<stats.size();++index)
        inspected=inspected && SUCCEEDED(owner->readbacks[index].inspect(stats[index]));
    inspected=inspected && SUCCEEDED(owner->depthReadback.inspect(depthStats));
    const std::uint64_t pixels=static_cast<std::uint64_t>(view.width)*view.height;
    const bool d3dPassed=inspected && stats[0].pixels==pixels && stats[0].finite &&
        stats[0].nonzeroPixels>0 && stats[1].pixels==pixels && stats[1].finite &&
        stats[1].nonzeroPixels==0 && stats[2].pixels==pixels && stats[2].finite &&
        stats[2].nonzeroPixels>0 && depthStats.pixels==pixels && depthStats.finite &&
        depthStats.nonzeroPixels>0;
    std::array<firedodo_native::TerrainPlaneParity,3> parity{};
    std::array<firedodo_native::TerrainPlaneParity,3> interiorParity{};
    firedodo_native::TerrainPlaneParity depthParity{};
    firedodo_native::TerrainPlaneParity interiorDepthParity{};
    firedodo_native::TerrainDepthCodeDistribution depthCodes{};
    bool parityPassed=!compareOpenGL;
    if(compareOpenGL && d3dPassed)
    {
        std::vector<float> nativeNormal;
        std::vector<float> interiorCoverage;
        bool parityValid=firedodo_native::erodeTerrainCoverageMask(glCoverage,view.width,view.height,
            interiorCoverage) && SUCCEEDED(owner->readbacks[2].copyRgba32f(nativeNormal,true));
        bool allMatches=true;
        const std::array<float,3> tolerances={{2.f/255.f,2.f/255.f,4.f/65535.f}};
        for(unsigned index=0;parityValid && index<parity.size();++index)
        {
            std::vector<float> nativePlane;
            const std::vector<float>* actual=&nativeNormal;
            if(index!=2)
            {
                parityValid=SUCCEEDED(owner->readbacks[index].copyRgba32f(nativePlane,true));
                actual=&nativePlane;
            }
            if(parityValid)
            {
                parityValid=firedodo_native::compareTerrainPlane(glReference[index],*actual,glCoverage,
                    view.width,view.height,tolerances[index],parity[index]) &&
                    firedodo_native::compareTerrainPlane(glReference[index],*actual,interiorCoverage,
                    view.width,view.height,tolerances[index],interiorParity[index]);
                // Dense classic trees contain many intersecting and nearly
                // coplanar branch/leaf triangles. GL D24 and D3D12 D32 plus
                // their raster rules can select a different fragment at a
                // sparse set of those overlaps even away from the union-mask
                // silhouette. Two independent correct-winding live captures
                // bound that stable population; the wrong-winding control is
                // orders of magnitude outside every independent gate.
                bool matches=parity[index].matches();
                if(index==0)
                    matches=parity[index].withinRasterEdgeBudget(2048,.002,.65f);
                else if(index==2)
                    matches=parity[index].withinRasterEdgeBudget(4096,.004,.90f);
                allMatches=allMatches && matches;
            }
        }
        std::vector<float> nativeDepth;
        parityValid=parityValid && SUCCEEDED(owner->depthReadback.copyR32f(nativeDepth,true)) &&
            firedodo_native::compareTerrainDepth(glDepthReference,nativeDepth,glCoverage,
                view.width,view.height,64.f/16777215.f,depthParity) &&
            firedodo_native::compareTerrainDepth(glDepthReference,nativeDepth,interiorCoverage,
                view.width,view.height,64.f/16777215.f,interiorDepthParity) &&
            firedodo_native::terrainDepthCodeDistribution(glDepthReference,nativeDepth,glCoverage,
                view.width,view.height,depthCodes);
        allMatches=allMatches && parityValid &&
            depthParity.withinRasterEdgeBudget(1024,.001,.02f);
        parityPassed=parityValid && allMatches;
    }
    const bool passed=d3dPassed && lightingPassed && parityPassed;
    LL_INFOS("Firedodo") << (compareOpenGL?"NativeTreeParityOnce ":
        (composeScene?"NativeTreeSceneOnce ":
        (lightScene?"NativeTreeLightingOnce ":"NativeTreeOnce "))) << (passed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
        << " indices=" << snapshot.indices().size()
        << " diffuseNonzero=" << stats[0].nonzeroPixels
        << " specularNonzero=" << stats[1].nonzeroPixels
        << " normalNonzero=" << stats[2].nonzeroPixels
        << " diffuseHash=0x" << std::hex << stats[0].hash
        << " normalHash=0x" << stats[2].hash << " depthHash=0x" << depthStats.hash
        << std::dec << " resourceBuilds=" << owner->renderer.resourceBuilds()
        << " targetGenerations=" << owner->renderer.targetGenerations()
        << " glParity=" << compareOpenGL
        << " lighting=" << lightScene << " composition=" << composeScene
        << " coverage=0x" << std::hex << (lightScene?owner->lighting->coverage():0) << std::dec
        << " lightingNonzero=" << lightingStats.nonzeroPixels
        << " lightingHash=0x" << std::hex << lightingStats.hash << std::dec
        << (compareOpenGL
            ?" path=owned-tree-texture,indexed-d3d12,opengl-deferred-mrt-pixel-parity,no-replacement,no-present"
            :(composeScene
            ?" path=owned-tree-texture,indexed-d3d12,scene-owned-gbuffer,diagnostic-atmospheric-legacy-lighting,opaque-alpha-sparse-compose,exact-depth-readback,no-replacement,no-present"
            :(lightScene
            ?" path=owned-tree-texture,indexed-d3d12,scene-owned-gbuffer,diagnostic-atmospheric-legacy-lighting,no-shadows,no-probes,no-ssao,no-local-lights,no-compose,no-replacement,no-present"
            :" path=owned-tree-texture,indexed-d3d12,offscreen-mrt,no-replacement,no-present")));
    if(compareOpenGL)
    {
        LL_CONT << " parityDiffuse={covered=" << parity[0].coveredPixels
            << ",mismatched=" << parity[0].mismatchedPixels << ",mean=" << parity[0].meanAbsoluteError
            << ",max=" << parity[0].maximumError << '}'
            << " paritySpecular={covered=" << parity[1].coveredPixels
            << ",mismatched=" << parity[1].mismatchedPixels << ",mean=" << parity[1].meanAbsoluteError
            << ",max=" << parity[1].maximumError << '}'
            << " parityNormal={covered=" << parity[2].coveredPixels
            << ",mismatched=" << parity[2].mismatchedPixels << ",mean=" << parity[2].meanAbsoluteError
            << ",max=" << parity[2].maximumError << '}'
            << " parityDepth={covered=" << depthParity.coveredPixels
            << ",mismatched=" << depthParity.mismatchedPixels << ",mean=" << depthParity.meanAbsoluteError
            << ",max=" << depthParity.maximumError << '}'
            << " interiorDiffuse={covered=" << interiorParity[0].coveredPixels
            << ",mismatched=" << interiorParity[0].mismatchedPixels << ",mean=" << interiorParity[0].meanAbsoluteError
            << ",max=" << interiorParity[0].maximumError << '}'
            << " interiorSpecular={covered=" << interiorParity[1].coveredPixels
            << ",mismatched=" << interiorParity[1].mismatchedPixels << ",mean=" << interiorParity[1].meanAbsoluteError
            << ",max=" << interiorParity[1].maximumError << '}'
            << " interiorNormal={covered=" << interiorParity[2].coveredPixels
            << ",mismatched=" << interiorParity[2].mismatchedPixels << ",mean=" << interiorParity[2].meanAbsoluteError
            << ",max=" << interiorParity[2].maximumError << '}'
            << " interiorDepth={covered=" << interiorDepthParity.coveredPixels
            << ",mismatched=" << interiorDepthParity.mismatchedPixels << ",mean=" << interiorDepthParity.meanAbsoluteError
            << ",max=" << interiorDepthParity.maximumError << '}'
            << " depthCodes={mean=" << depthCodes.meanCodes << ",max=" << depthCodes.maximumCodes;
        for(std::size_t index=0;index<depthCodes.thresholds.size();++index)
            LL_CONT << ",gt" << depthCodes.thresholds[index] << '=' << depthCodes.above[index];
        LL_CONT << '}';
    }
    LL_CONT
        << LL_ENDL;
    return passed;
}

bool FiredodoRenderBridge::runNativeGrassDiagnostic(
    const firedodo_native::GrassSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view,
    const firedodo_native::TerrainLightingParameters* lightingParameters,bool opaqueSimple,bool alphaMask,bool diagnosticPacket)
{
    const bool lightScene=lightingParameters!=nullptr;
    const auto mode=alphaMask?firedodo_native::TexturedMeshMode::AlphaMask:
        (opaqueSimple?firedodo_native::TexturedMeshMode::OpaqueSimple:firedodo_native::TexturedMeshMode::GrassMask);
    const char* diagnosticPrefix=alphaMask?"NativeAlphaMaskOnce ":
        (opaqueSimple?"NativeSimpleOnce ":"NativeGrassOnce ");
    const char* lightingPrefix=alphaMask?"NativeAlphaMaskLightingOnce ":
        (opaqueSimple?"NativeSimpleLightingOnce ":"NativeGrassLightingOnce ");
    if((opaqueSimple && alphaMask) || !snapshot.ready() || !view.valid(snapshot.draws().size()) ||
       (lightScene && !lightingParameters->valid()))
    {
        LL_WARNS("Firedodo") << diagnosticPrefix << "rejected invalid owned input." << LL_ENDL;
        return false;
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue)
    {
        LL_WARNS("Firedodo") << diagnosticPrefix << "rejected unavailable D3D12 backend." << LL_ENDL;
        return false;
    }
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    const bool collectPresentationLayer=lightScene &&
        (alphaMask?nativeTerrainSkyPresentationIncludesAlphaMask():
            (opaqueSimple?nativeTerrainSkyPresentationIncludesSimple():nativeTerrainSkyPresentationIncludesGrass()));
    if(diagnosticPacket && (alphaMask?nativeTerrainSkyPresentationIncludesAlphaMask():
        (opaqueSimple?nativeTerrainSkyPresentationIncludesSimple():nativeTerrainSkyPresentationIncludesGrass())))
    {
        LL_WARNS("Firedodo") << diagnosticPrefix << "rejected diagnostic packet in full presentation." << LL_ENDL;
        return false;
    }
    auto* collectedLayers=collectPresentationLayer?
        static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers):nullptr;
    if(collectPresentationLayer)
    {
        if(!collectedLayers)
        {
            collectedLayers=new NativeTerrainSkyTreeLayerSet();
            collectedLayers->frame=snapshot.identity().frame;
            collectedLayers->width=view.width;
            collectedLayers->height=view.height;
            mNativeTerrainSkyTreeLayers=collectedLayers;
        }
        const std::size_t geometryLayers=collectedLayers->owners.size()+
            collectedLayers->grassOwners.size();
        if(collectedLayers->frame!=snapshot.identity().frame ||
           collectedLayers->width!=view.width || collectedLayers->height!=view.height ||
           collectedLayers->texturedCount(mode)!=0 ||
           geometryLayers>=firedodo_native::LitSceneLayerSet::capacity-1)
        {
            LL_WARNS("Firedodo")
                << "NativeSkyTerrainTreeGrassDLSSPresentOnce rejected mismatched, duplicate or excessive textured mesh pool."
                << LL_ENDL;
            return false;
        }
    }
    auto* owner=collectPresentationLayer?nullptr:
        static_cast<NativeGrassDiagnosticOwner*>(mNativeGrassDiagnostic);
    if(owner && owner->uncertain) return false;
    if(owner && owner->submitted)
    {
        const HRESULT prior=owner->renderer.ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << diagnosticPrefix << "deferred while prior work remains in flight."
                << LL_ENDL;
            return false;
        }
        if(FAILED(prior)) { owner->uncertain=owner->renderer.poisoned(); return false; }
        owner->submitted=false;
    }
    if(owner && owner->sceneSubmitted)
    {
        if(!owner->sceneCommands) return false;
        const HRESULT prior=owner->sceneCommands->ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << lightingPrefix << "deferred while prior lighting remains in flight."
                << LL_ENDL;
            return false;
        }
        if(FAILED(prior)) { owner->uncertain=owner->sceneCommands->poisoned(); return false; }
        owner->sceneSubmitted=false;
    }
    auto* copyCache=nativeTextureStreamingRequested() && !mNativeCopyTextureClosing?
        static_cast<firedodo_native::NativeCopyTextureCache*>(mNativeCopyTextureCache):nullptr;
    if(nativeTextureStreamingRequested() && !copyCache) return false;
    if(owner && (owner->mode!=mode || owner->renderer.copyCache()!=copyCache))
    {
        delete owner; owner=nullptr; mNativeGrassDiagnostic=nullptr;
    }
    if(!owner)
    {
        auto candidate=std::make_unique<NativeGrassDiagnosticOwner>();
        candidate->mode=mode;
        firedodo_native::TerrainPipelineConfig config;
        config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
        std::string diagnostics;
        const HRESULT created=candidate->renderer.create(device,queue,config,snapshot,&diagnostics,
            mode,copyCache);
        if(FAILED(created))
        {
            LL_WARNS("Firedodo") << diagnosticPrefix << "creation failed hr=0x" << std::hex
                << created << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        owner=candidate.release();
        if(collectPresentationLayer)
            collectedLayers->grassOwners.emplace_back(owner);
        else
            mNativeGrassDiagnostic=owner;
    }
    owner->readbacks={}; owner->depthReadback={}; owner->outputSnapshot={};
    owner->sceneOwner.reset(); owner->scene.reset(); owner->lighting.reset();
    owner->sceneCommands.reset(); owner->lightingReadback={};
    owner->simpleDrawCount=owner->simpleRiggedDrawCount=0;
    owner->simpleShinyDrawCount=owner->simpleShinyRiggedDrawCount=0;
    if(mode==firedodo_native::TexturedMeshMode::OpaqueSimple || mode==firedodo_native::TexturedMeshMode::AlphaMask)
    {
        owner->simpleDrawCount=snapshot.draws().size();
        // GrassSnapshot's index tape already contains global vertex offsets.
        // This counts potentially reflective source draws, not visible pixels.
        for(const auto& draw:snapshot.draws())
        {
            owner->simpleRiggedDrawCount+=draw.skinned?1u:0u;
            bool shiny=false;
            for(std::size_t at=0;mode==firedodo_native::TexturedMeshMode::OpaqueSimple && at<draw.indexCount && !shiny;++at)
                shiny=snapshot.vertices()[snapshot.indices()[draw.firstIndex+at]].color[3]!=0;
            if(shiny)
            {
                ++owner->simpleShinyDrawCount;
                owner->simpleShinyRiggedDrawCount+=draw.skinned?1u:0u;
            }
        }
    }
    HRESULT hr=owner->renderer.record(snapshot,view);
    if(SUCCEEDED(hr) && lightScene) hr=owner->renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<owner->readbacks.size();++index)
    {
        hr=owner->readbacks[index].create(device,owner->renderer.output(index),
            view.width,view.height);
        if(SUCCEEDED(hr)) hr=owner->readbacks[index].record(owner->renderer.readbackCommands(),
            owner->renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,owner->renderer.depthOutput(),
        view.width,view.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(owner->renderer.readbackCommands(),
        owner->renderer.depthOutput());
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << diagnosticPrefix << "recording failed hr=0x" << std::hex
            << hr << std::dec << LL_ENDL;
        if(collectPresentationLayer)
            collectedLayers->grassOwners.pop_back();
        else
        {
            delete owner;
            mNativeGrassDiagnostic=nullptr;
        }
        return false;
    }
    owner->frame=snapshot.identity().frame; owner->revision=snapshot.identity().revision;
    owner->width=view.width; owner->height=view.height;
    hr=owner->renderer.submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << diagnosticPrefix << "submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true; hr=owner->renderer.wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << diagnosticPrefix << "did not retire within bounded wait; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;
    bool lightingPassed=!lightScene;
    firedodo_native::CloudReadbackStats lightingStats;
    if(lightScene)
    {
        firedodo_native::Frame sceneFrame;
        sceneFrame.number=owner->frame; sceneFrame.reset=firedodo_native::Reset::FirstFrame;
        sceneFrame.preExposure=lightingParameters->preExposure;
        const firedodo_native::Extent sceneExtent={owner->width,owner->height};
        firedodo_native::TerrainSceneInput sceneInput;
        owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
        owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
        owner->lighting=std::make_unique<firedodo_native::TerrainLightingDiagnosticFrame>();
        owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
        hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),sceneFrame,sceneExtent,
            sceneInput,owner->coverage())?S_OK:E_INVALIDARG;
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
        if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
        std::string diagnostics;
        if(SUCCEEDED(hr)) hr=owner->lighting->record(device,owner->sceneCommands->list(),
            *owner->scene,*lightingParameters,&diagnostics);
        if(SUCCEEDED(hr)) hr=owner->lightingReadback.create(device,owner->lighting->color(),
            owner->width,owner->height);
        if(SUCCEEDED(hr)) hr=owner->lightingReadback.record(owner->sceneCommands->list(),
            owner->lighting->color());
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
        if(SUCCEEDED(hr))
        {
            owner->sceneSubmitted=true; hr=owner->sceneCommands->wait(5000);
            if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
        }
        if(FAILED(hr))
        {
            owner->uncertain=owner->sceneCommands && owner->sceneCommands->poisoned();
            LL_WARNS("Firedodo") << lightingPrefix << "failed hr=0x" << std::hex
                << hr << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        lightingPassed=SUCCEEDED(owner->lightingReadback.inspect(lightingStats)) &&
            owner->lighting->valid() && owner->lighting->frame().number==owner->frame &&
            owner->lighting->coverage()==owner->coverage() &&
            lightingStats.pixels==std::uint64_t(view.width)*view.height &&
            lightingStats.finite && (collectPresentationLayer || lightingStats.nonzeroPixels>0);
    }
    std::array<firedodo_native::CloudReadbackStats,3> stats{};
    firedodo_native::CloudReadbackStats depthStats;
    bool inspected=true;
    for(unsigned index=0;index<stats.size();++index)
        inspected=inspected && SUCCEEDED(owner->readbacks[index].inspect(stats[index]));
    inspected=inspected && SUCCEEDED(owner->depthReadback.inspect(depthStats));
    const std::uint64_t pixels=static_cast<std::uint64_t>(view.width)*view.height;
    // A coordinated scene can contain a black or wholly clipped geometry layer.
    // Standalone diagnostics still require a visible result, while scene staging
    // validates the owned attachments independently of their numeric content.
    const bool passed=inspected && lightingPassed && stats[0].pixels==pixels && stats[0].finite &&
        (collectPresentationLayer || stats[0].nonzeroPixels>0) && stats[1].pixels==pixels && stats[1].finite &&
        (opaqueSimple || stats[1].nonzeroPixels==0) && stats[2].pixels==pixels && stats[2].finite &&
        (collectPresentationLayer || stats[2].nonzeroPixels>0) && depthStats.pixels==pixels && depthStats.finite &&
        (collectPresentationLayer || depthStats.nonzeroPixels>0) &&
        depthStats.minimum>=0.f && depthStats.maximum<=1.f;
    LL_INFOS("Firedodo") << (lightScene?lightingPrefix:diagnosticPrefix)
        << (passed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
        << " indices=" << snapshot.indices().size() << " textures=" << snapshot.textures().size()
        << " opaqueSimple=" << opaqueSimple << " alphaMask=" << alphaMask
        << " diagnosticPacket=" << diagnosticPacket << " fullSceneComplete=0 coverage=" << owner->coverage()
        << " shinySourceDraws=" << owner->simpleShinyDrawCount
        << " riggedShinySourceDraws=" << owner->simpleShinyRiggedDrawCount
        << " riggedDraws=" << std::count_if(view.matrices.begin(),view.matrices.end(),
            [](const auto& matrices) { return !matrices.skin.joints.empty(); })
        << " diffuseNonzero=" << stats[0].nonzeroPixels
        << " specularNonzero=" << stats[1].nonzeroPixels
        << " normalNonzero=" << stats[2].nonzeroPixels
        << " diffuseHash=0x" << std::hex << stats[0].hash
        << " normalHash=0x" << stats[2].hash << " depthHash=0x" << depthStats.hash
        << std::dec << " resourceBuilds=" << owner->renderer.resourceBuilds()
        << " targetGenerations=" << owner->renderer.targetGenerations()
        << " lighting=" << lightScene << " lightingNonzero=" << lightingStats.nonzeroPixels
        << " lightingHash=0x" << std::hex << lightingStats.hash << std::dec
        << (alphaMask?" path=owned-mask-textures,owned-indexed-geometry,native-gpu-skinning,per-draw-alpha-cutoff,masked-gbuffer,native-lighting":
            (opaqueSimple?" path=owned-simple-textures,owned-indexed-geometry,native-gpu-skinning,opaque-gbuffer,native-lighting":(lightScene
            ?" path=owned-grass-textures,owned-vertex-color,indexed-d3d12,scene-owned-gbuffer,diagnostic-atmospheric-legacy-lighting,no-shadows,no-probes,no-ssao,no-local-lights,no-compose,no-replacement,no-present"
            :" path=owned-grass-textures,owned-vertex-color,indexed-d3d12,offscreen-mrt,no-replacement,no-present")))
        << LL_ENDL;
    return passed;
}


// </FS:Firedodo>
