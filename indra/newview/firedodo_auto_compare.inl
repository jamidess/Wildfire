// Included in the bridge translation unit; called at the end of a frame.
static void updateFiredodoAutoCompare(bool presented, bool liveResources, int width, int height)
{
    using Run=firedodo_compare::Run;
    static Run run;
    static LLVector3 origin, direction, up;
    struct Setting { const char* name; bool value; bool saved=false; };
    static Setting settings[]={
        {"RenderExperimentalD3D12LiveSceneReplacement",false},
        {"RenderExperimentalD3D12LiveScenePerformance",false},
        {"RenderExperimentalD3D12LiveSceneBatch",false},
        {"RenderExperimentalD3D12LiveScenePairBatch",true},
        {"RenderExperimentalD3D12LiveScenePairPresentation",true},
        {"RenderExperimentalD3D12LiveScenePairAcquire",true},
        {"RenderExperimentalD3D12LiveScenePairReturn",true},
        {"RenderExperimentalD3D12LiveSceneStrictErrorBoundary",true},
        {"RenderExperimentalD3D12Interop",false},
        {"RenderExperimentalD3D12LiveSelectedObject",false},
        {"RenderExperimentalD3D12LiveSceneLegacyPreparation",false},
        {"RenderExperimentalD3D12LiveScenePairCombinedInterop",false},
        {"RenderExperimentalD3D12LiveScenePairSplitReady",false},
        {"RenderExperimentalD3D12LiveSceneReleasedOnly",false},
        {"RenderExperimentalD3D12LiveSceneBoundedComposite",false},
        {"RenderExperimentalD3D12LiveSceneSkipReplacementHybrid",false},
        {"RenderExperimentalD3D12LiveScenePreSubmitProbe",false},
        {"RenderExperimentalD3D12LiveSceneReleaseFlushProbe",false},
        {"RenderExperimentalD3D12LiveSceneComposite",false},
        {"RenderExperimentalD3D12LiveSceneScreenComposite",false},
        {"RenderExperimentalD3D12LiveSceneBatchForceRebuild",false}
    };
    static LLCachedControl<bool> requested(gSavedSettings,"RenderExperimentalD3D12LiveSceneAutoCompare",false);
    if(!run.active && !requested()) return;
    const double now=firedodo_perf::milliseconds(firedodo_perf::Clock::now().time_since_epoch());
    const auto* camera=LLViewerCamera::getInstance();
    if(!run.active)
    {
        if(!camera || !gFocusMgr.getAppHasFocus() || width<=0 || height<=0 ||
            gSavedSettings.getBOOL("RenderExperimentalD3D12LiveSceneCaptureOnce"))
        {
            gSavedSettings.setBOOL("RenderExperimentalD3D12LiveSceneAutoCompare",false);
            LL_WARNS("Firedodo")<<"Auto comparison refused: focus, render target or pending capture."<<LL_ENDL;
            return;
        }
        for(auto& setting:settings) setting.saved=gSavedSettings.getBOOL(setting.name);
        settings[0].value=false;
        settings[2].value=false;
        for(const auto& setting:settings) gSavedSettings.setBOOL(setting.name,setting.value);
        run.start(now,width,height);
        origin=camera->getOrigin(); direction=camera->getAtAxis(); up=camera->getUpAxis();
        LL_INFOS("Firedodo")<<"Auto comparison v2 started: OFF/ON/OFF + ON/OFF/ON; each phase 10s warmup + 30s frame-wall measurement. Batch and Replacement toggle together; general interop/selected diagnostic/performance disabled. Keep camera and scene unchanged, foreground, no Nsight."<<LL_ENDL;
        return;
    }
    bool healthy=requested() && camera && gFocusMgr.getAppHasFocus() && width==run.width && height==run.height &&
        !gSavedSettings.getBOOL("RenderExperimentalD3D12LiveSceneCaptureOnce");
    if(camera) healthy=healthy && (camera->getOrigin()-origin).lengthSquared()<1.e-8f &&
        (camera->getAtAxis()-direction).lengthSquared()<1.e-8f && (camera->getUpAxis()-up).lengthSquared()<1.e-8f;
    for(const auto& setting:settings)
        healthy=healthy && gSavedSettings.getBOOL(setting.name)==setting.value;
    // Off must actually have retired the live G-buffer, not just changed a UI
    // flag. Allow teardown/recreation only during the unmeasured warmup.
    if(now-run.started>=Run::warmupMs)
        healthy=healthy && (run.replacement() ? liveResources : !liveResources);
    const auto event=run.tick(now,healthy,presented);
    if(event==Run::Event::None) return;
    if(event==Run::Event::Phase || event==Run::Event::Complete)
    {
        const unsigned finished=static_cast<unsigned>(run.phase-1);
        const auto& result=run.results[finished];
        LL_INFOS("Firedodo")<<"Auto comparison v2 phase="<<finished+1<<", round="<<finished/3+1
            <<", replacement="<<Run::phaseEnabled(finished)<<", batch="<<Run::phaseEnabled(finished)
            <<", frames="<<result.frames.size()<<", frame-wall mean/p50/p95 ms="<<result.mean()<<"/"
            <<result.percentile(.5)<<"/"<<result.percentile(.95)
            <<", measured-ms="<<result.sum<<", frames-with-replacement="<<result.presented<<LL_ENDL;
    }
    if(event==Run::Event::Phase)
    {
        settings[0].value=run.replacement();
        settings[2].value=run.replacement();
        gSavedSettings.setBOOL(settings[2].name,settings[2].value);
        gSavedSettings.setBOOL(settings[0].name,settings[0].value);
        return;
    }
    // Never re-enable replacement after an unexpected disable (including its
    // existing interop failure recovery). Other temporary settings are restored.
    const bool keepDisabled=event==Run::Event::Abort && settings[0].value &&
        !gSavedSettings.getBOOL(settings[0].name);
    for(const auto& setting:settings)
        gSavedSettings.setBOOL(setting.name, &setting==&settings[0] && keepDisabled ? false : setting.saved);
    gSavedSettings.setBOOL("RenderExperimentalD3D12LiveSceneAutoCompare",false);
    const bool valid=event==Run::Event::Complete && run.valid();
    LL_INFOS("Firedodo")<<"Auto comparison v2 "<<(valid?"complete":"invalid/aborted")
        <<"; settings restored; replacement-kept-disabled="<<keepDisabled
        <<". Separate phase results are not proof of a speedup; check coverage and baseline drift."<<LL_ENDL;
    LLSD message;
    message["MESSAGE"]=valid ? "Firedodo comparison complete. Settings restored; results saved in Firestorm.log."
        : "Firedodo comparison invalid/aborted (focus, camera, size, settings, resource state, sampling gaps or replacement coverage below 95%). Settings restored; see Firestorm.log.";
    LLNotificationsUtil::add("SystemMessage",message);
}
