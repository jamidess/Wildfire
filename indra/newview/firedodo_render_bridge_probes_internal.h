// <FS:Firedodo>
// firedodo_render_bridge_probes_internal.h
// Reflection probe source/local update helpers split from firedodo_render_bridge_internal.h (ARCH C7).
// Included via firedodo_render_bridge_internal.h.
#pragma once

// --- Shared block from firedodo_render_bridge.cpp (lines 1057-1566) ---
inline bool nativeProbeSourceUpdatesRequested()
{
    static LLCachedControl<bool> sLocalProbeUpdates(gSavedSettings, "RenderExperimentalD3D12NativeLocalProbeUpdates", false);
    static LLCachedControl<bool> sSceneProbes(gSavedSettings, "RenderExperimentalD3D12NativeSceneProbes", false);
    return sLocalProbeUpdates() || sSceneProbes();
}
// Observe the current process's OS-managed LOCAL adapter budget. This is not
// a global free-VRAM query and it changes no memory reservations or GPU work.
inline std::size_t nativeProbeSourceByteLimit(ID3D12Device* device,
    const firedodo_native::ProbeSourceContext& context,const char* scope)
{
    using namespace firedodo_native;
    DWORD cpuError=ERROR_SUCCESS;HRESULT gpuResult=E_FAIL;
    const char* gpuCheck="device-or-factory-unavailable";
    const auto budget=queryProbeSourceBudget(
        [&](std::uint64_t& available) {
            MEMORYSTATUSEX memory{};memory.dwLength=sizeof(memory);
            if(!GlobalMemoryStatusEx(&memory)){cpuError=GetLastError();return false;}
            available=memory.ullAvailPhys;return true;
        },
        [&](std::uint64_t& processBudget,std::uint64_t& processUsage) {
            if(!device || !pfn_CreateDXGIFactory1)return false;
            Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
            gpuCheck="factory";
            gpuResult=pfn_CreateDXGIFactory1(__uuidof(IDXGIFactory4),
                reinterpret_cast<void**>(factory.GetAddressOf()));
            if(FAILED(gpuResult) || !factory)return false;
            Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
            gpuCheck="device-adapter-luid";
            gpuResult=factory->EnumAdapterByLuid(device->GetAdapterLuid(),
                __uuidof(IDXGIAdapter3),reinterpret_cast<void**>(adapter.GetAddressOf()));
            if(FAILED(gpuResult) || !adapter)return false;
            DXGI_QUERY_VIDEO_MEMORY_INFO memory{};
            gpuCheck="process-local-video-memory";
            gpuResult=adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&memory);
            if(FAILED(gpuResult))return false;
            processBudget=memory.Budget;processUsage=memory.CurrentUsage;
            gpuCheck="ready";return true;
        });
    const auto selected=budget.select();
    const auto headroom=budget.gpuBudgetKnown && budget.gpuUsageKnown &&
        budget.gpuCurrentUsageBytes<=budget.gpuBudgetBytes?
        budget.gpuBudgetBytes-budget.gpuCurrentUsageBytes:0;
    const char* reason=selected?"ready":!budget.cpuAvailableKnown?"cpu-query-failed":
        (!budget.gpuBudgetKnown || !budget.gpuUsageKnown)?"gpu-process-budget-query-failed":
        "insufficient-process-budget-or-physical-memory";
    static bool observed=false;static std::size_t previous=0;static F64 lastLog=-1.;
    const F64 now=LLFrameTimer::getElapsedSeconds();
    if(!observed || selected!=previous || lastLog<0 || now-lastLog>=5.)
    {
        observed=true;previous=selected;lastLog=now;
        LL_INFOS("Firedodo") << "NativeProbeSourceBudget " << (selected?"SELECTED":"REJECT")
            << " scope=" << scope << " serial=" << context.identity.sourceSerial
            << " cube=" << context.identity.cubeIndex << " frame=" << context.frame
            << " face=" << context.face << " bounce=" << (context.phase==ReflectionProbeSourcePhase::Bounce)
            << " cpuAvailableKnown=" << budget.cpuAvailableKnown
            << " cpuAvailablePhysicalBytes=" << budget.availablePhysicalBytes
            << " gpuProcessBudgetKnown=" << budget.gpuBudgetKnown
            << " gpuProcessUsageKnown=" << budget.gpuUsageKnown
            << " gpuProcessBudgetBytes=" << budget.gpuBudgetBytes
            << " gpuProcessUsageBytes=" << budget.gpuCurrentUsageBytes
            << " gpuProcessBudgetHeadroom=" << headroom
            << " selected=" << selected << " hardMax=" << ProbeSourcePayloadLimits::maxFaceBytes
            << " cpuCopyFactor=4 gpuCopyFactor=3 cpuError=" << cpuError
            << " gpuCheck=" << gpuCheck << " gpuHR=" << std::hex << gpuResult << std::dec
            << " sourceImageImports=0 probeImageImports=0 cpuWaits=0 reason=" << reason << LL_ENDL;
    }
    return selected;
}

inline void syncNativeProbeTextureCacheInvalidations() noexcept
{
    auto& cache=firedodo_native::probePbrViewerCapture().rawTextureCache();
    const bool wasTracking=LLImageGL::isMutationTrackingActive();
    static thread_local std::vector<U32> mutated;
    if(LLImageGL::consumeMutatedTextures(mutated) || !wasTracking)
    {
        cache.clear();
        return;
    }
    for(const U32 tex:mutated)
        cache.invalidate(tex);
}

inline firedodo_native::ReflectionProbeViewerScope nativeDefaultProbeViewerScope(
    void* device,void* queue,U64 backendEpoch,const void* provider)
{
    firedodo_native::ReflectionProbeViewerScope scope;
    auto& manager=gPipeline.mReflectionMapManager;
    scope.backend=reinterpret_cast<std::uintptr_t>(device);
    scope.queue=reinterpret_cast<std::uintptr_t>(queue);
    scope.provider=reinterpret_cast<std::uintptr_t>(provider);
    scope.backendEpoch=backendEpoch;scope.managerEpoch=manager.firedodoSourceEpoch();
    scope.defaultProbe=reinterpret_cast<std::uintptr_t>(manager.firedodoDefaultProbe());
    scope.config.resolution=manager.firedodoProbeResolution();
    const S32 probeLevel=gSavedSettings.getS32("RenderReflectionProbeLevel");
    if(probeLevel<0 || probeLevel>3)return {};
    scope.config.probeLevel=static_cast<U32>(probeLevel);
    scope.config.shadows=LLPipeline::RenderShadowDetail>0;
    GLint format=0;
    const GLuint texture=manager.firedodoRadianceTextureName();
    if(texture)glGetTextureLevelParameteriv(texture,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
    if(!texture || glGetError()!=GL_NO_ERROR || (format!=GL_R11F_G11F_B10F && format!=GL_RGB8))scope.backend=0;
    scope.hdr=format==GL_R11F_G11F_B10F;
    return scope;
}

struct NativeDefaultProbeSourceOwner
{
    firedodo_native::ReflectionProbeGpuProducer producer;
    firedodo_native::ReflectionProbeUpdateConfig config;
    firedodo_native::ReflectionProbeViewerScope scope;
    firedodo_native::Id generation=0,startedFrame=0;
    U64 probe=0;
    U32 face=0;
    bool bounce=false,context=false,beginPending=false,failed=false,reported=false;
    bool hdr=true;
    F32 resetFade=1.f,baseDefaultAmbiance=0.f;
    bool safeToRelease() const {
        return firedodo_native::reflectionProbeViewerSafeToRelease(
            producer.created(),producer.poisoned(),producer.submitted(),producer.retired());
    }
    void fail(const char* reason)
    {
        if(!failed)LL_WARNS("Firedodo") << "NativeDefaultProbeSource FAIL generation=" << generation
            << " reason=" << reason << " sourceImageImports=0 probeImageImports=0 publicationKept=1" << LL_ENDL;
        failed=true;context=beginPending=false;
        producer.cancel();firedodo_native::reflectionProbeViewerCapture().queue.cancel();
    }
};

inline firedodo_native::NativeLocalProbeUpdateScope nativeLocalProbeUpdateScope(
    const firedodo_native::ProbeSourceIdentity& source,U64 backendEpoch)
{
    using namespace firedodo_native;
    auto& manager=gPipeline.mReflectionMapManager;
    NativeLocalProbeUpdateScope scope;scope.source=source;scope.backendEpoch=backendEpoch;
    scope.config.resolution=manager.firedodoProbeResolution();
    scope.config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
    const S32 level=gSavedSettings.getS32("RenderReflectionProbeLevel");
    if(level<1 || level>3 || !LLPipeline::sReflectionProbesEnabled ||
        !manager.firedodoSourceIdentityCurrent(source))return {};
    scope.config.probeLevel=static_cast<U32>(level);
    const GLuint texture=manager.firedodoRadianceTextureName();GLint format=0;
    if(texture)glGetTextureLevelParameteriv(texture,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
    if(!texture || glGetError()!=GL_NO_ERROR || (format!=GL_R11F_G11F_B10F && format!=GL_RGB8))return {};
    scope.hdr=format==GL_R11F_G11F_B10F;return scope;
}

struct NativeLocalProbeUpdateSlot
{
    firedodo_native::NativeLocalProbeUpdateCoordinator coordinator;
    std::vector<firedodo_native::ProbeSourceIdentity> selectedSources;
    firedodo_native::ProbeSourceContext activeCycleSource,publishedSource;
    firedodo_native::Id reportedGeneration=0;
    F64 lastLog=-1.;std::string lastStatus;
    bool sourceCaptureActive=false,invalidated=false;
    bool matchesPublishedSource(const firedodo_native::ProbeSourceContext& context) const
    {
        return publishedSource.valid() &&
            context.identity==publishedSource.identity &&
            context.origin==publishedSource.origin &&
            context.nearClip==publishedSource.nearClip &&
            context.resolution==publishedSource.resolution &&
            firedodo_native::reflectionProbeSourceSameExtent(context.sourceExtent,publishedSource.sourceExtent) &&
            context.resetFade==publishedSource.resetFade &&
            context.baseAmbiance==publishedSource.baseAmbiance;
    }
    void report(const char* status,const std::string& reason={})
    {
        const F64 now=LLFrameTimer::getElapsedSeconds();
        if(lastStatus==status && lastLog>=0 && now-lastLog<5.)return;
        lastStatus=status;lastLog=now;
        LL_INFOS("Firedodo") << "NativeLocalProbeUpdate " << status
            << " serial=" << coordinator.scope().source.sourceSerial
            << " generation=" << coordinator.generation()
            << " pendingFaces=" << coordinator.queuedFaces() << " pendingLogicalBytes=" << coordinator.queuedBytes()
            << " sourceImageImports=0 probeImageImports=0 cpuWaits=0 ordinaryConsumerSwitch=0"
            << " fullSceneComplete=0 nativeReplayReady=0 reason=" << reason << LL_ENDL;
    }
    void invalidate(const char* reason)
    {
        if(invalidated)return;
        invalidated=true;sourceCaptureActive=false;coordinator.invalidate();report("CANCELLED",reason);
    }
    bool retainSelection(const firedodo_native::ProbePbrCapturedFace& face)
    {
        for(const auto& source:face.selection.rows)
        {
            auto found=std::find_if(selectedSources.begin(),selectedSources.end(),[&](const auto& prior) {
                return prior.sourceSerial==source.sourceSerial || prior.cubeIndex==source.cubeIndex;
            });
            if(found!=selectedSources.end()){if(*found!=source)return false;continue;}
            if(selectedSources.size()>=258)return false;
            selectedSources.push_back(source);
        }
        return true;
    }
};

struct NativeSameLevelDefaultProbeUpdateSlot
{
    firedodo_native::NativeDefaultProbeUpdateCoordinator coordinator;
    std::vector<firedodo_native::ProbeSourceIdentity> selectedSources;
    firedodo_native::ProbeSourceContext activeCycleSource,publishedSource;
    firedodo_native::Id reportedGeneration=0;
    bool sourceCaptureActive=false;
    F64 lastLog=-1.;std::string lastStatus;
    bool matchesPublishedSource(const firedodo_native::ProbeSourceContext& context) const
    {
        return publishedSource.valid() &&
            context.identity==publishedSource.identity &&
            context.origin==publishedSource.origin &&
            context.nearClip==publishedSource.nearClip &&
            context.resolution==publishedSource.resolution &&
            firedodo_native::reflectionProbeSourceSameExtent(context.sourceExtent,publishedSource.sourceExtent) &&
            context.resetFade==publishedSource.resetFade &&
            context.baseAmbiance==publishedSource.baseAmbiance;
    }
    void report(const char* status,const std::string& reason={})
    {
        const F64 now=LLFrameTimer::getElapsedSeconds();
        if(lastStatus==status && lastLog>=0 && now-lastLog<5.)return;
        lastStatus=status;lastLog=now;
        LL_INFOS("Firedodo") << "NativeSameLevelDefaultProbeUpdate " << status
            << " serial=" << coordinator.scope().source.sourceSerial
            << " generation=" << coordinator.wantedGeneration() << " pendingFaces=" << coordinator.queuedFaces()
            << " pendingLogicalBytes=" << coordinator.queuedBytes() << " sourceImageImports=0 probeImageImports=0"
            << " cpuWaits=0 ordinaryConsumerSwitch=0 fullSceneComplete=0 nativeReplayReady=0 reason=" << reason << LL_ENDL;
    }
};

inline bool nativeProbeBankScopeValid(const firedodo_native::NativeLocalProbeUpdateScope& scope)
{
    return scope.source.valid() && scope.backendEpoch && scope.backendEpoch!=firedodo_native::invalidCompletion &&
        scope.config.valid() && scope.config.probeLevel>0 &&
        scope.config.sourceDomain==firedodo_native::ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
}
inline bool nativeProbeBankScopeMatches(const firedodo_native::NativeLocalProbeUpdateScope& a,
    const firedodo_native::NativeLocalProbeUpdateScope& b)
{
    return nativeProbeBankScopeValid(a) && nativeProbeBankScopeValid(b) && a.source==b.source &&
        a.backendEpoch==b.backendEpoch && a.config==b.config && a.hdr==b.hdr;
}
inline firedodo_native::NativeDefaultProbeUpdateScope nativeSameLevelDefaultProbeScope(
    const firedodo_native::ProbeSourceIdentity& source,U64 backendEpoch)
{
    const auto common=nativeLocalProbeUpdateScope(source,backendEpoch);
    firedodo_native::NativeDefaultProbeUpdateScope value;
    if(!nativeProbeBankScopeValid(common) || source.cubeIndex!=0)return value;
    value.source=source;value.backendEpoch=backendEpoch;value.config=common.config;value.hdr=common.hdr;
    value.config.sourceDomain=firedodo_native::ReflectionProbeSourceDomain::DefaultEnvironment;
    return value;
}

struct NativeLocalProbeUpdateOwner
{
    using Schedule=firedodo_native::NativeLocalProbeSchedule;
    void* device=nullptr;void* queue=nullptr;
    firedodo_native::NativeLocalProbeUpdateScope scope;
    firedodo_native::ProbeSourceIdentity defaultSource;
    std::shared_ptr<firedodo_native::NativeProbePublicationRegistry> registry;
    firedodo_native::ReflectionProbeSourceBootstrapProducer bootstrap;
    Schedule schedule;
    std::vector<std::unique_ptr<NativeLocalProbeUpdateSlot>> slots;
    std::unique_ptr<NativeSameLevelDefaultProbeUpdateSlot> defaultSlot;
    bool bootstrapAttempted=false,invalidated=false;
    F64 lastLog=-1.,lastWaitLog=-1.;std::string lastStatus;
    NativeLocalProbeUpdateSlot* find(const firedodo_native::ProbeSourceIdentity& source) const
    {
        for(const auto& slot:slots)if(slot->coordinator.scope().source==source)return slot.get();
        return nullptr;
    }
    NativeLocalProbeUpdateSlot* selected() const
    {const auto* source=schedule.next();return source?find(*source):nullptr;}
    NativeLocalProbeUpdateSlot* capturing() const
    {for(const auto& slot:slots)if(slot->sourceCaptureActive)return slot.get();return nullptr;}
    std::size_t queuedFaces() const
    {std::size_t value=defaultSlot?defaultSlot->coordinator.queuedFaces():0;
        for(const auto& slot:slots)value+=slot->coordinator.queuedFaces();return value;}
    std::size_t nativeFlights() const
    {
        std::size_t value=bootstrapAttempted&&!bootstrap.safeToRelease()?1u:0u;
        for(const auto& slot:slots)if(!slot->coordinator.safeToRelease())++value;
        if(defaultSlot && !defaultSlot->coordinator.safeToRelease())++value;
        return value;
    }
    bool safeToRelease() const {return nativeFlights()==0;}
    bool anyCapturing() const
    {
        if(defaultSlot && defaultSlot->sourceCaptureActive)return true;
        for(const auto& slot:slots)if(slot->sourceCaptureActive)return true;
        return false;
    }
    bool anyAwaitingFilterSubmission() const
    {
        using Stage=firedodo_native::ReflectionProbeUpdateStage;
        const auto awaiting=[](const firedodo_native::ReflectionProbeGpuProducer& producer,bool cycle){
            if(!cycle)return false;
            const auto stage=producer.policy().stage();
            return stage==Stage::AwaitIrradiance || stage==Stage::AwaitRadiance || stage==Stage::AwaitPublication;
        };
        if(defaultSlot && awaiting(defaultSlot->coordinator.producer(),defaultSlot->coordinator.cycleActive()))return true;
        for(const auto& slot:slots)
            if(awaiting(slot->coordinator.producer(),slot->coordinator.cycleActive()))return true;
        return false;
    }
    bool canSwitchIdle() const
    {return !anyCapturing() && queuedFaces()==0 && nativeFlights()==0 && !anyAwaitingFilterSubmission();}
    bool selectedCycleActive() const
    {
        const auto* next=schedule.next();if(!next)return false;
        if(next->cubeIndex==0)return defaultSlot && defaultSlot->coordinator.cycleActive();
        const auto* slot=find(*next);return slot && slot->coordinator.cycleActive();
    }
    bool sourcePublishedComplete(const firedodo_native::ProbeSourceIdentity& source) const
    {
        return registry && source.valid() &&
            registry->dependencyState(source)==firedodo_native::NativeProbeDependencyState::Complete;
    }
    bool defaultPublishedComplete() const
    {
        return sourcePublishedComplete(defaultSource);
    }
    bool allScheduledSourcesComplete() const
    {
        if(!schedule.size() || !registry || registry->bootstrapSize()>0)return false;
        for(std::size_t index=0;index<schedule.size();++index)
            if(!sourcePublishedComplete(*schedule.at(index)))return false;
        return true;
    }
    void cancelIdlePartialCycle(const firedodo_native::ProbeSourceIdentity& source)
    {
        if(source.cubeIndex==0)
        {
            if(defaultSlot && defaultSlot->coordinator.cycleActive() && defaultSlot->coordinator.safeToRelease())
                {defaultSlot->coordinator.cancel();defaultSlot->selectedSources.clear();}
            return;
        }
        if(auto* slot=find(source); slot && slot->coordinator.cycleActive() && slot->coordinator.safeToRelease())
            {slot->coordinator.cancel();slot->selectedSources.clear();}
    }
    void updateScheduleSelection(F64 now)
    {
        if(!canSwitchIdle())return;
        if(!selectedCycleActive())
        {
            if(defaultSource.valid() && !defaultPublishedComplete() &&
                schedule.cooldownExpired(defaultSource,now))
            {
                schedule.preferDefault();
                return;
            }
            const auto* current=schedule.next();
            if(!current || sourcePublishedComplete(*current) || !schedule.cooldownExpired(*current,now))
            {
                if(schedule.preferWhere(now,[this](const firedodo_native::ProbeSourceIdentity& candidate){
                    return !sourcePublishedComplete(candidate);
                }))return;
            }
        }
        if(const auto* current=schedule.next(); current && !schedule.cooldownExpired(*current,now))
        {
            const auto outgoing=*current;
            if(schedule.preferWhere(now,[this](const firedodo_native::ProbeSourceIdentity& candidate){
                return !sourcePublishedComplete(candidate);
            }) && !schedule.selected(outgoing))
                cancelIdlePartialCycle(outgoing);
        }
    }
    void onCaptureRejected(const firedodo_native::ProbeSourceIdentity& source,firedodo_native::Id frame,F64 now)
    {
        const bool canRotate=canSwitchIdle();
        schedule.rejectedAttempt(source,frame,now,canRotate);
        if(canRotate && !schedule.selected(source))
            cancelIdlePartialCycle(source);
        updateScheduleSelection(now);
    }
    void report(const char* status,const std::string& reason={})
    {
        const F64 now=LLFrameTimer::getElapsedSeconds();
        if(lastStatus==status && lastLog>=0 && now-lastLog<5.)return;
        lastStatus=status;lastLog=now;
        using State=firedodo_native::NativeProbeDependencyState;
        const auto dependency=registry&&defaultSource.valid()?registry->dependencyState(defaultSource):State::Missing;
        const char* defaultState=dependency==State::Bootstrap?"Bootstrap":dependency==State::Complete?"Complete":
            dependency==State::Stale?"Stale":"Missing";
        LL_INFOS("Firedodo") << "NativeLocalProbeUpdateBank " << status
            << " localSources=" << schedule.localSize() << " scheduledSources=" << schedule.size()
            << " retainedCoordinators=" << slots.size()+(defaultSlot?1u:0u)
            << " nextSerial=" << (schedule.next()?schedule.next()->sourceSerial:0)
            << " nextCube=" << (schedule.next()?schedule.next()->cubeIndex:-1)
            << " pendingFaces=" << queuedFaces() << " nativeFlights=" << nativeFlights()
            << " bootstrapRows=" << (registry?registry->bootstrapSize():0)
            << " completeRows=" << (registry?registry->completeSize():0)
            << " rejectedCaptures=" << schedule.rejectedCount()
            << " defaultSourceState=" << defaultState << " sameLevelDefaultSceneImplemented=1 sourceImageImports=0 probeImageImports=0"
            << " cpuWaits=0 ordinaryConsumerSwitch=0 fullSceneComplete=0 nativeReplayReady=0 reason=" << reason << LL_ENDL;
    }
    void wait(const char* reason,const firedodo_native::ProbeSourceContext* observed=nullptr)
    {
        // One WAIT across every reason, not one limiter per changing gate.
        const F64 now=LLFrameTimer::getElapsedSeconds();
        if(lastWaitLog>=0 && now-lastWaitLog<5.)return;
        lastWaitLog=now;std::string detail=reason;
        const firedodo_native::ReflectionProbeGpuProducer* producer=nullptr;
        unsigned face=0;auto phase=firedodo_native::ReflectionProbeSourcePhase::Direct;
        const auto* next=schedule.next();
        if(next && next->cubeIndex==0 && defaultSlot)
        {producer=&defaultSlot->coordinator.producer();face=defaultSlot->coordinator.wantedFace();phase=defaultSlot->coordinator.wantedPhase();}
        else if(auto* slot=selected())
        {producer=&slot->coordinator.producer();face=slot->coordinator.wantedFace();phase=slot->coordinator.wantedPhase();}
        detail+=" wantedFace="+std::to_string(face)+" wantedBounce="+
            std::to_string(phase==firedodo_native::ReflectionProbeSourcePhase::Bounce);
        if(producer)detail+=" producerStage="+std::to_string(static_cast<unsigned>(producer->policy().stage()))+
            " submittedFence="+std::to_string(producer->submitted())+
            " completedFence="+std::to_string(producer->policy().completedFence())+
            " producerRetired="+std::to_string(producer->retired());
        if(observed)detail+=" observedSerial="+std::to_string(observed->identity.sourceSerial)+
            " observedCube="+std::to_string(observed->identity.cubeIndex)+
            " observedFace="+std::to_string(observed->face)+
            " observedBounce="+std::to_string(observed->phase==firedodo_native::ReflectionProbeSourcePhase::Bounce);
        report("WAIT",detail);
    }
    void invalidate(const char* reason)
    {
        if(invalidated)return;
        invalidated=true;
        for(const auto& slot:slots)slot->invalidate(reason);
        if(defaultSlot){defaultSlot->sourceCaptureActive=false;defaultSlot->coordinator.invalidate();defaultSlot->report("CANCELLED",reason);}
        if(registry)registry->clear();
        report("CANCELLED",reason);
    }
};

inline void reportNativeProbeSourceGate(NativeLocalProbeUpdateOwner* owner,
    const firedodo_native::ProbeSourceContext& context,const char* reason)
{
    if(owner){owner->wait(reason,&context);return;}
    static F64 last=-1.;const F64 now=LLFrameTimer::getElapsedSeconds();
    if(last>=0 && now-last<5.)return;
    last=now;
    LL_INFOS("Firedodo") << "NativeProbeSourceGate WAIT reason=" << reason
        << " serial=" << context.identity.sourceSerial << " cube=" << context.identity.cubeIndex
        << " face=" << context.face << " bounce=" << (context.phase==firedodo_native::ReflectionProbeSourcePhase::Bounce)
        << " defaultEnvironment=" << context.defaultEnvironment << " resolution=" << context.resolution
        << " sourceWidth=" << context.sourceExtent.width << " sourceHeight=" << context.sourceExtent.height
        << " sourceImageImports=0 probeImageImports=0" << LL_ENDL;
}
inline bool nativeProbeSourceArmReady(NativeLocalProbeUpdateOwner* owner,
    const firedodo_native::ProbeSourceContext& context,U32 level)
{
    using namespace firedodo_native;
    if(context.sourceExtent.width!=context.resolution*4 || context.sourceExtent.height!=context.resolution*4)
    {reportNativeProbeSourceGate(owner,context,"noncanonical-source-extent");return false;}
    NativeProbeSourceRefreshRequest request;request.source=context.identity;request.resolution=context.resolution;
    request.probeLevel=level;request.sourceExtent=context.sourceExtent;request.phase=context.phase;request.face=context.face;
    const auto check=gPipeline.mReflectionMapManager.firedodoNativeSourceRefreshCheck(request);
    if(check!=NativeProbeSourceRefreshCheck::Ready)
    {reportNativeProbeSourceGate(owner,context,nativeProbeSourceRefreshReason(check));return false;}
    return true;
}

struct NativeLocalProbeUpdateThrottle
{
    firedodo_native::Id capturedFrame=0;
    F64 lastAction=-1.;
    bool allows(firedodo_native::Id frame,F64 now) const
    {return frame!=capturedFrame && (lastAction<0 || now-lastAction>=.25);}
};
inline NativeLocalProbeUpdateThrottle& nativeLocalProbeUpdateThrottle()
{static NativeLocalProbeUpdateThrottle value;return value;}

// Ordinary receivers may only select a completed, coherent publication. Source
// feedback accepts other generation pairs and is deliberately not used here.
inline bool selectNativeDefaultProbeForOrdinary(const NativeDefaultProbeSourceOwner* owner,
    void* device,void* queue,U64 backendEpoch,const void* provider,
    firedodo_native::ReflectionProbeGpuSourceInputs& inputs,
    std::shared_ptr<const firedodo_native::ReflectionProbePublishedGeneration>& witness)
{
    using namespace firedodo_native;
    inputs={};witness.reset();
    if(!owner || !owner->producer.created() || owner->producer.poisoned() || gCubeSnapshot ||
        !LLPipeline::sReflectionProbesEnabled || !gDeferredSoftenProgram.isComplete() ||
        gDeferredSoftenProgram.mShaderLevel<3 || !gDeferredSoftenProgram.mFeatures.hasReflectionProbes)
        return false;
    const auto current=nativeDefaultProbeViewerScope(device,queue,backendEpoch,provider);
    if(current.config.probeLevel!=0)return false;
    const auto publication=owner->producer.published();
    if(!reflectionProbeViewerPublicationValid(owner->scope,current,owner->producer.policy().identity(),publication.witness) ||
        !publication.radiance.matches(publication.witness->radiance) ||
        !publication.irradiance.matches(publication.witness->irradiance))return false;
    ReflectionProbeGpuSourceInputs candidate;
    candidate.radiance=publication.radiance;candidate.irradiance=publication.irradiance;
    if(!candidate.matchesDevice(static_cast<ID3D12Device*>(device)))return false;
    inputs=std::move(candidate);witness=publication.witness;return true;
}

struct NativeBridgeWorldObjectRegistryOwner
{
    U64 backendEpoch=0;
    bool epochInitialized=false;
    firedodo_native::NativeWorldObjectRegistry registry{4096u,8192u,1u};
};
// </FS:Firedodo>
