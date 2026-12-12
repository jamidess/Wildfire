// <FS:Firedodo>
// firedodo_native_impostor_bridge.cpp
// Native D3D12 Avatar Impostor preparation, self-scene capture, world exclusion/observation, and regression suite orchestration.

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge_internal.h"

void FiredodoRenderBridge::cancelNativeRegressionSuite(const char* reason) noexcept
{
    try {
        auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
        if(!test) return;
        test->fail(reason);
        delete test; mNativeRegressionSuite=nullptr;
    } catch(...) { LL_WARNS("Firedodo") << "NativeRegression cancellation exception" << LL_ENDL; }
}
void FiredodoRenderBridge::tickNativeRegressionSuite(bool requested) noexcept
{
    try {
        auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
        const auto stopFailed=[&]() {
            if(!test || test->refused || test->stopped || test->snapshot().result==firedodo_native::NativeRegressionResult::Success) return;
            test->cleaning=true;
            if(test->token.valid()) {
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce",false);
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce",false);
                cancelNativeImpostorSelfSceneRequest("regression-suite-ended");
                cancelNativeTerrainSkyPresentation("regression-suite-ended",false);
            }
            test->cleaning=false; test->stopped=true; test->publish();
        };
        if(test && (test->reportFailed || !test->suite.active())) stopFailed();
        bool automaticRetry=false;
        if(!requested && test && test->stopped && test->retryEligible()) {
            const U64 frame=LLFrameTimer::getFrameCount();
            if(!test->retryAfterFrame) { test->retryAfterFrame=frame+3; test->publish(false); return; }
            if(frame<test->retryAfterFrame) return;
            requested=true; automaticRetry=true;
        }
        if(!requested && test && test->stopped && test->retryAnnounced && !test->notified && !test->retryEligible()) {
            // Expiry during the cooldown still produces a terminal verdict.
            test->publish(); return;
        }
        if(requested && test && test->suite.active() && !test->stopped && !test->reportFailed) {
            LL_WARNS("Firedodo") << "NativeRegression rejected duplicate start; active run preserved" << LL_ENDL;
            requested=false;
        }
        if(requested) {
            std::unique_ptr<FiredodoNativeRegressionRuntime> previous;
            if(automaticRetry) previous.reset(test); else delete test;
            mNativeRegressionSuite=nullptr;
            auto candidate=std::make_unique<FiredodoNativeRegressionRuntime>();
            candidate->label=LLUUID::generateNewID().asString();
            candidate->directory=gDirUtilp?gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
                "firedodo-native-regression-"+candidate->label):std::string();
            if(candidate->directory.empty() || LLFile::mkdir(candidate->directory)!=0) {
                LLSD message; message["MESSAGE"]="Firedodo automatic render tests could not create their report directory.";
                LLNotificationsUtil::add("SystemMessage",message); return;
            }
            const U64 run=++mNativeRegressionRunSerial;
            const U64 frame=LLFrameTimer::getFrameCount();
            if(previous) {
                candidate->attempt=previous->attempt+1; candidate->initialFrame=previous->initialFrame;
                candidate->initialTime=previous->initialTime; candidate->groupLabel=previous->groupLabel;
                candidate->firstDirectory=previous->firstDirectory;
                candidate->previousLabel=previous->label; candidate->previousDirectory=previous->directory;
                candidate->avatar=previous->avatar; candidate->lifetime=previous->lifetime;
                candidate->roots=previous->roots; candidate->sky=previous->sky; candidate->water=previous->water;
                candidate->camera=previous->camera;
                previous->nextLabel=candidate->label; previous->nextDirectory=candidate->directory;
                previous->publish(false);
            } else {
                candidate->initialFrame=frame; candidate->initialTime=GetTickCount64();
                candidate->groupLabel=candidate->label; candidate->firstDirectory=candidate->directory;
            }
            const auto refuse=[&](const char* reason) {
                candidate->refused=true; candidate->refusal.run=run;
                candidate->refusal.result=firedodo_native::NativeRegressionResult::Blocked;
                candidate->refusal.cases[0].result=firedodo_native::NativeRegressionResult::Blocked;
                candidate->refusal.cases[1].kind=firedodo_native::NativeRegressionCase::SelfDepth;
                for(std::size_t i=0;i<candidate->refusal.cases.size();++i) candidate->refusal.cases[i].token={run,i+1};
                const auto length=std::min(std::strlen(reason),candidate->refusal.diagnostic.size()-1);
                std::copy_n(reason,length,candidate->refusal.diagnostic.data());
                std::copy_n(reason,length,candidate->refusal.cases[0].diagnostic.data());
                candidate->publish();
                mNativeRegressionSuite=candidate.release();
            };
            if(previous && previous->reportFailed) { refuse("regression-retry-attempt-report-write-failed"); return; }
            if(!candidate->attemptBudgetAvailable()) { refuse("regression-overall-attempt-budget-exhausted"); return; }
            const std::array<const char*,6> commands{{
                "RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce",
                "RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce",
                "RenderExperimentalD3D12NativeImpostorWorldDepthScenePresentOnce",
                "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",
                "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce",
                "RenderExperimentalD3D12NativeImpostorCaptureOnce"}};
            for(const char* command:commands) if(gSavedSettings.getBOOL(command)) {
                refuse("regression-another-one-shot-command-pending"); return;
            }
            if(mNativeImpostorSelfSceneRequest || mNativeImpostorWorldPreparation || mNativeImpostorWorldDepthDiscoveryFrame ||
               mNativeTerrainSkyPresentationArmed || mNativeTerrainSkyScene || (previous && mNativeTerrainSkyTreeLayers)) {
                refuse("regression-another-render-request-active"); return;
            }
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
            if(auto* prior=static_cast<NativeSkyDxgiPresentationOwner*>(mNativeNGXSkyPresentation); prior && prior->alive()) {
                refuse("regression-close-prior-d3d12-preview-window"); return;
            }
#endif
            if(!isAgentAvatarValid()) { refuse("regression-requires-logged-in-self-avatar"); return; }
            if(!initD3D12Backend()) { refuse("regression-native-backend-unavailable"); return; }
            const char* reason=nullptr;
            if(previous) {
                if(gAgentAvatarp.get()!=candidate->lifetime || gAgentAvatarp->getID()!=candidate->avatar) {
                    refuse("regression-self-avatar-changed"); return;
                }
                if(!nativeImpostorAttachmentsMatch(*gAgentAvatarp,candidate->roots,&reason,false,candidate->roots.mixedFamilies())) {
                    refuse(reason?reason:"regression-retry-attachments-changed"); return;
                }
                if(mNativeImpostorBackendEpoch!=previous->snapshot().expected.backend) {
                    refuse("regression-retry-backend-changed"); return;
                }
            } else {
                candidate->avatar=gAgentAvatarp->getID(); candidate->lifetime=gAgentAvatarp.get();
                if(!firedodoImpostorSimpleAttachmentsPolicy(*gAgentAvatarp,candidate->roots,&reason,false,true)) {
                    refuse(reason?reason:"regression-unsupported-attachment"); return;
                }
            }
#if !LL_WINDOWS
            if(const char* failure=nativeImpostorSourcePolicyFailure()) { refuse(failure); return; }
#else
            refuse("impostor-source-gl-unavailable"); return;
#endif
            const auto sky=LLEnvironment::instance().getCurrentSky();
            const auto water=LLEnvironment::instance().getCurrentWater();
            if(!sky || !water) { refuse("regression-environment-unavailable"); return; }
            if(previous) {
                if(!llsd_equals(sky->getSettings(),candidate->sky) || !llsd_equals(water->getSettings(),candidate->water)) {
                    refuse("regression-environment-changed-between-attempts"); return;
                }
                if(nativeImpostorSelfCamera()!=candidate->camera) { refuse("regression-camera-changed-between-attempts"); return; }
                // Retain the CPU scheduler's last-source generation guard.
                // A new run must collect all four stages again for both cases.
                if(!candidate->suite.inheritStoppedRetryHistory(previous->suite)) {
                    refuse("regression-retry-history-transfer-failed"); return;
                }
            } else {
                candidate->sky=sky->getSettings(); candidate->water=water->getSettings();
                candidate->camera=nativeImpostorSelfCamera();
            }
            firedodo_native::NativeRegressionExpected expected;
            if(previous) expected=previous->snapshot().expected;
            else {
                expected.avatarCookie=reinterpret_cast<std::uintptr_t>(candidate->lifetime);
                expected.backend=mNativeImpostorBackendEpoch; expected.rootCount=candidate->roots.count;
                expected.meshRoots=candidate->roots.meshCount(); expected.rootFaces=candidate->roots.faces;
            }
            if(!candidate->suite.arm(run,frame,GetTickCount64(),expected)) {
                refuse("regression-invalid-suite-arm"); return;
            }
            test=candidate.release(); mNativeRegressionSuite=test;
            test->publish(false);
            LL_INFOS("Firedodo") << "NativeRegression ARMED run=" << test->label
                << " cases=2 attempt=" << test->attempt << " group=" << test->groupLabel
                << " previous=" << test->previousLabel
                << " previews=hidden finalVisual=not-evaluated report=" << test->directory << "/report.json" << LL_ENDL;
        }
        test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
        if(!test) return;
        if(test->reportFailed || !test->suite.active()) { stopFailed(); return; }
        if(!test->attemptBudgetAvailable()) { test->fail("regression-overall-attempt-budget-exhausted"); stopFailed(); return; }
        firedodo_native::NativeRegressionCommand command;
        const bool issue=test->suite.poll(LLFrameTimer::getFrameCount(),GetTickCount64(),command);
        if(!test->suite.active()) { stopFailed(); return; }
        if(!issue) return;
        test->token=command.token; test->glSource={}; test->glIdentity={};
        const auto sky=LLEnvironment::instance().getCurrentSky(); const auto water=LLEnvironment::instance().getCurrentWater();
        const char* reason=nullptr;
        if(!isAgentAvatarValid() || gAgentAvatarp.get()!=test->lifetime || gAgentAvatarp->getID()!=test->avatar)
            reason="regression-self-avatar-changed";
        else if(!nativeImpostorAttachmentsMatch(*gAgentAvatarp,test->roots,&reason,false,test->roots.mixedFamilies())) {}
        else if(!sky || !water || !llsd_equals(sky->getSettings(),test->sky) || !llsd_equals(water->getSettings(),test->water))
            reason="regression-environment-changed-between-cases";
        else if(nativeImpostorSelfCamera()!=test->camera) reason="regression-camera-changed-between-cases";
        else if(mNativeImpostorSelfSceneRequest || mNativeTerrainSkyPresentationArmed || mNativeTerrainSkyScene)
            reason="regression-previous-render-not-released";
        if(reason) { test->fail(reason,true); return; }
        const bool depth=command.kind==firedodo_native::NativeRegressionCase::SelfDepth;
        test->publish(false);
        if(test->reportFailed) { stopFailed(); return; }
        gSavedSettings.setBOOL(depth?"RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce":
            "RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce",true);
        LL_INFOS("Firedodo") << "NativeRegression CASE run=" << test->label << " case=" << command.token.caseNumber
            << " frame=" << command.frame << " preserveDepth=" << depth << LL_ENDL;
    } catch(const std::exception& error) {
        if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite)) test->fail(error.what());
        LL_WARNS("Firedodo") << "NativeRegression exception=" << error.what() << LL_ENDL;
    } catch(...) {
        if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite)) test->fail("regression-runtime-exception");
    }
}

namespace
{
bool nativeContinuousImpostorAvatar(LLVOAvatar& avatar)
{
    if(avatar.isDead() || avatar.isSelf() || avatar.mIsDummy || avatar.isUIAvatar() || avatar.isControlAvatar() ||
       !avatar.isBuilt() || !avatar.isFullyLoaded() || !avatar.isVisible() || !avatar.isImpostor() ||
       avatar.isVisuallyMuted() || avatar.isTooComplex() || avatar.isRlvSilhouette() ||
       avatar.getOverallAppearance()!=LLVOAvatar::AOA_NORMAL ||
       (gSavedSettings.getBOOL("RenderAvatarFriendsOnly") && !avatar.isBuddy())) return false;
    FiredodoImpostorSimpleAttachmentRoots roots;
    if(firedodoImpostorSimpleAttachmentsPolicy(avatar,roots)) return true;
    // A separate owned source packet admits linked/static/rigged SIMPLE and
    // MASK meshes. It grants no diagnostic material or forward-alpha profile.
    FiredodoImpostorMeshAttachmentSet mesh;
    if(firedodoImpostorMeshAttachmentsPolicy(avatar,mesh)) return true;
    FiredodoImpostorMaterialAttachmentSet material;
    return avatar.mImpostor.getNumTextures()==4 && firedodoImpostorMaterialAttachmentsPolicy(avatar,material);
}
}

namespace
{
bool nativeGeometryAvatarAllowed(LLVOAvatar& avatar)
{
    return !avatar.isDead() && !avatar.isSelf() && !avatar.mIsDummy && !avatar.isUIAvatar() &&
        !avatar.isControlAvatar() && avatar.isBuilt() && avatar.isFullyLoaded() && avatar.isVisible() &&
        !avatar.isVisuallyMuted() && !avatar.isRlvSilhouette() && !avatar.isTooComplex() &&
        !avatar.isTooSlowWithoutShadows() && avatar.getOverallAppearance()==LLVOAvatar::AOA_NORMAL &&
        (!gSavedSettings.getBOOL("RenderAvatarFriendsOnly") || avatar.isBuddy());
}
bool nativeGeometryOrdinaryAttachments(LLVOAvatar& avatar)
{
    // Existing ordinary native collectors handle linked, flexible, sculpted,
    // static/rigged mesh and material draws. Scene-manager GLTF assets and
    // animated-object control avatars need their own native collector proof.
    std::array<LLViewerObject*,512> objects{};
    std::size_t count=0;
    for(const auto& point:avatar.mAttachmentPoints) if(point.second)
        for(const auto& attached:point.second->mAttachedObjects) {
            auto* root=attached.get();
            if(!root || root->isDead()) return false;
            if(root->isHUDAttachment()) continue; // world scene never includes HUDs
            if(count==objects.size()) return false;
            objects[count++]=root;
        }
    for(std::size_t at=0;at<count;++at) {
        auto* object=objects[at];
        if(!object || object->isDead() || object->getPCode()!=LL_PCODE_VOLUME ||
           object->mGLTFAsset || object->isAnimatedObject()) return false;
        for(const auto& child:object->getChildren()) {
            if(count==objects.size()) return false;
            objects[count++]=child.get();
        }
    }
    return true;
}
firedodo_native::ImpostorGeometryRouteScope nativeGeometryScope(U64 frame,U64 backend,const void* owner)
{
    firedodo_native::ImpostorGeometryRouteScope scope;
    scope.frame=frame;scope.backend=backend;scope.ownerCookie=reinterpret_cast<std::uintptr_t>(owner);
    scope.mainWorld=!gSnapshot && LLViewerCamera::sCurCameraID==LLViewerCamera::CAMERA_WORLD;
    scope.shadow=!gSnapshot && LLPipeline::sShadowRender;scope.impostorSource=LLPipeline::sImpostorRender;
    scope.reflection=LLPipeline::sReflectionRender || gPipeline.mHeroProbeManager.isMirrorPass() ||
        gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
    scope.cube=gCubeSnapshot;scope.hud=LLPipeline::sRenderingHUDs;
    return scope;
}
}

bool FiredodoRenderBridge::beginNativeImpostorGeometryFrame(U64 frame) noexcept
{
    // Deferred display rewrites its local for_snapshot flag. The preserved
    // global is authoritative; a nested invocation cannot revoke an outer owner.
    if(gSnapshot || (mNativeImpostorGeometryFrame && mNativeImpostorGeometryFrame==frame)) return false;
    mNativeImpostorGeometryFrame=0;
    mNativeImpostorGeometryCandidates={};mNativeImpostorGeometryOwned={};
    if(mNativeImpostorGeometryRoute) mNativeImpostorGeometryRoute->reset();
    try {
        checkpointNativeImpostorSourceEnvironment(*this,mNativeImpostorSelfSceneRequest!=nullptr);
        static LLCachedControl<bool> sky_terrain_tree_grass_water_once(gSavedSettings,
            "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce", false);
        static LLCachedControl<bool> sky_terrain_vegetation_water_once(gSavedSettings,
            "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce", false);
        const bool requested = sky_terrain_tree_grass_water_once || sky_terrain_vegetation_water_once;
        if(!requested) return false;
        const auto* regression=static_cast<const FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
        const auto* warm=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        const bool strictWorld=warm && (warm->request.preserveDepth() || warm->perFacePrimProfile() ||
            warm->indexedSourceBound || warm->planarIndexedCandidate || warm->mixedAttachments());
        static LLCachedControl<bool> capture_once(gSavedSettings, "RenderExperimentalD3D12NativeImpostorCaptureOnce", false);
        static LLCachedControl<bool> self_scene_once(gSavedSettings, "RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce", false);
        static LLCachedControl<bool> self_depth_scene_once(gSavedSettings, "RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce", false);
        static LLCachedControl<bool> world_depth_scene_once(gSavedSettings, "RenderExperimentalD3D12NativeImpostorWorldDepthScenePresentOnce", false);
        const bool diagnosticOwned=mNativeImpostorSelfSceneRequest || strictWorld || mNativeImpostorWorldDepthDiscoveryFrame ||
            (regression && (regression->suite.active() || (regression->stopped && regression->retryEligible()))) ||
            capture_once ||
            self_scene_once ||
            self_depth_scene_once ||
            world_depth_scene_once;
        if(diagnosticOwned || !nativeImpostorWorldViewScope()) return false;
        if(!initD3D12Backend()) return false; // the existing explicit scene request owns initialization
        if(!mNativeImpostorGeometryRoute)
            mNativeImpostorGeometryRoute=std::make_unique<firedodo_native::NativeImpostorGeometryRoute>();
        std::vector<firedodo_native::ImpostorGeometryRouteCandidate> candidates;
        std::vector<LLVOAvatar*> avatars;
        for(auto* character:LLCharacter::sInstances) {
            auto* avatar=dynamic_cast<LLVOAvatar*>(character);
            if(!avatar || avatar->isDead() || !avatar->isImpostor()) continue;
            // An automatic planar warm owner retains its original, separately
            // proved route; other cold/unsupported avatars can still use geometry.
            if(warm && warm->id==avatar->getID() && warm->lifetime==avatar) continue;
            firedodo_native::ImpostorGeometryRouteCandidate c;
            c.uuid=nativeImpostorUuid(avatar->getID());c.lifetimeCookie=reinterpret_cast<std::uintptr_t>(avatar);
            c.visible=avatar->isVisible();c.built=avatar->isBuilt();c.fullyLoaded=avatar->isFullyLoaded();
            c.normalAppearance=avatar->getOverallAppearance()==LLVOAvatar::AOA_NORMAL;
            c.self=avatar->isSelf();c.dummy=avatar->mIsDummy;c.ui=avatar->isUIAvatar();c.control=avatar->isControlAvatar();
            c.muted=avatar->isVisuallyMuted();c.rlv=avatar->isRlvSilhouette();
            c.tooComplex=avatar->isTooComplex();c.tooSlow=avatar->isTooSlowWithoutShadows();
            c.friendsAllowed=!gSavedSettings.getBOOL("RenderAvatarFriendsOnly") || avatar->isBuddy();
            if(nativeGeometryAvatarAllowed(*avatar)) {
                c.sourceSupported=nativeContinuousImpostorAvatar(*avatar);
                firedodo_native::NativeImpostorAtlasImage image;
                // A dirty stock source would invalidate this ticket before main.
                c.cacheReady=!avatar->needsImpostorUpdate() && acquireNativeImpostor(avatar->getID(),avatar,image);
                c.geometrySupported=nativeGeometryOrdinaryAttachments(*avatar);
            }
            candidates.push_back(c);avatars.push_back(avatar);
            if(candidates.size()>firedodo_native::NativeImpostorGeometryRoute::maxCandidates) break;
        }
        const auto scope=nativeGeometryScope(frame,mNativeImpostorBackendEpoch,this);
        const bool admitted=mNativeImpostorGeometryRoute->arm(scope,true,false,candidates.data(),candidates.size());
        const auto stats=mNativeImpostorGeometryRoute->stats();
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorGeometryRoute " << (admitted?"ARMED":"REFUSED")
            << " frame=" << frame << " geometry=" << stats.selected << " cachedBillboards=" << stats.billboards
            << " excluded=" << stats.excluded << " sourceUnsupported=" << stats.sourceUnsupported
            << " cacheMissing=" << stats.cacheMissing << " unsupportedGeometry=" << stats.unsupportedGeometry
            << " reason=" << mNativeImpostorGeometryRoute->reason() << " savedSettingsChanges=0 GLAtlasUploads=0" << LL_ENDL;
        if(!admitted) return false;
        mNativeImpostorGeometryFrame=frame;
        for(auto* avatar:avatars) if(nativeImpostorGeometryOverride(avatar->getID(),avatar))
            avatar->updateLODRiggedAttachments();
        return true;
    } catch(...) {
        if(mNativeImpostorGeometryRoute) mNativeImpostorGeometryRoute->reset();
        mNativeImpostorGeometryFrame=0;
        LL_WARNS("Firedodo") << "NativeImpostorGeometryRoute REFUSED reason=preparation-exception" << LL_ENDL;
    }
    return false;
}

bool FiredodoRenderBridge::nativeImpostorGeometryOverride(const LLUUID& id,const void* lifetime) const noexcept
{
    if(!mNativeImpostorGeometryRoute || !mNativeImpostorGeometryFrame || !lifetime ||
       mNativeImpostorGeometryFrame!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
       mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested) return false;
    const auto scope=nativeGeometryScope(mNativeImpostorGeometryFrame,mNativeImpostorBackendEpoch,this);
    if(!mNativeImpostorGeometryRoute->selected(scope,nativeImpostorUuid(id),reinterpret_cast<std::uintptr_t>(lifetime))) return false;
    auto* object=gObjectList.findObject(id);auto* avatar=object?object->asAvatar():nullptr;
    // No isImpostor() call here: this is queried from its rank-only branch.
    return avatar && avatar==lifetime && nativeGeometryAvatarAllowed(*avatar) && nativeGeometryOrdinaryAttachments(*avatar);
}

bool FiredodoRenderBridge::holdNativeImpostorGeometryCachedGeneration(const LLUUID& id,const void* lifetime) const noexcept
{
    if(!mNativeImpostorGeometryRoute || !mNativeImpostorGeometryFrame || !lifetime ||
       mNativeImpostorGeometryFrame!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
       mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested) return false;
    const auto scope=nativeGeometryScope(mNativeImpostorGeometryFrame,mNativeImpostorBackendEpoch,this);
    if(!mNativeImpostorGeometryRoute->billboard(scope,nativeImpostorUuid(id),reinterpret_cast<std::uintptr_t>(lifetime))) return false;
    auto* object=gObjectList.findObject(id);auto* avatar=object?object->asAvatar():nullptr;
    return avatar && avatar==lifetime && nativeGeometryAvatarAllowed(*avatar);
}

void FiredodoRenderBridge::observeNativeImpostorGeometryOwnedDraw(const LLUUID& id,const void* lifetime,unsigned family) noexcept
{
    if(family<mNativeImpostorGeometryOwned.size() && nativeImpostorGeometryOverride(id,lifetime))
        ++mNativeImpostorGeometryOwned[family];
}

void FiredodoRenderBridge::endNativeImpostorGeometryFrame() noexcept
{
    if(!mNativeImpostorGeometryFrame) return;
    const auto frame=mNativeImpostorGeometryFrame;
    const auto stats=mNativeImpostorGeometryRoute->stats();
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorGeometryRoute END frame=" << frame
        << " geometry=" << stats.selected << " cachedBillboards=" << stats.billboards
        << " rigidCandidates=" << mNativeImpostorGeometryCandidates[0] << " rigidOwned=" << mNativeImpostorGeometryOwned[0]
        << " bodyCandidates=" << mNativeImpostorGeometryCandidates[1] << " bodyOwned=" << mNativeImpostorGeometryOwned[1]
        << " alphaCandidates=" << mNativeImpostorGeometryCandidates[3] << " alphaOwned=" << mNativeImpostorGeometryOwned[3]
        << " savedSettingsChanges=0 GLAtlasUploads=0" << LL_ENDL;
    mNativeImpostorGeometryFrame=0;
    mNativeImpostorGeometryRoute->reset();
}

bool FiredodoRenderBridge::prepareNativeImpostorUpdates(U64 frame,bool enabled,bool diagnosticRequested) noexcept
{
    mNativeImpostorContinuousFrameActive=false;
    mNativeImpostorContinuousFrame=0;
    mNativeImpostorContinuousEligible=mNativeImpostorContinuousReady=mNativeImpostorContinuousUnsupported=0;
    try {
        checkpointNativeImpostorSourceEnvironment(*this,mNativeImpostorSelfSceneRequest!=nullptr);
        if(!enabled) {
            if(mNativeImpostorContinuous) mNativeImpostorContinuous->reset();
            return false;
        }
        if(!mNativeImpostorContinuous)
            mNativeImpostorContinuous=std::make_unique<firedodo_native::NativeImpostorContinuousPolicy>();
        const auto* regression=static_cast<const FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
        const bool regressionBusy=regression && (regression->suite.active() || (regression->stopped && regression->retryEligible()));
        const bool blocked=diagnosticRequested || mNativeImpostorWorldPreparation || mNativeImpostorSelfSceneRequest ||
            regressionBusy || mNativeTerrainSkyPresentationArmed || mNativeImpostorCacheClosing ||
            mNativeImpostorBackendShutdownRequested || !nativeImpostorWorldViewScope() ||
#if !LL_WINDOWS
            nativeImpostorSourcePolicyFailure();
#else
            true;
#endif
        std::vector<firedodo_native::ImpostorContinuousCandidate> candidates;
        if(!blocked) for(auto* character:LLCharacter::sInstances) {
            auto* avatar=dynamic_cast<LLVOAvatar*>(character);
            if(!avatar || avatar->isDead() || !avatar->isVisible() || !avatar->isImpostor()) continue;
            if(!nativeContinuousImpostorAvatar(*avatar)) {
                ++mNativeImpostorContinuousUnsupported;
                if(frame%120==0) {
                    FiredodoImpostorMaterialAttachmentSet materialObservation;
                    const char* materialReason=nullptr;
                    const bool materialAdmitted=firedodoImpostorMaterialAttachmentsPolicy(
                        *avatar,materialObservation,&materialReason);
                    std::size_t worldRoots=0,hudRoots=0;
                    for(const auto& point:avatar->mAttachmentPoints) if(point.second)
                        for(const auto& attached:point.second->mAttachedObjects) if(attached.get()) {
                            if(attached->isHUDAttachment()) ++hudRoots; else ++worldRoots;
                        }
                    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorContinuous UNSUPPORTED frame=" << frame
                        << " avatar=" << avatar->getID() << " colorPlanes=" << avatar->mImpostor.getNumTextures()
                        << " worldRoots=" << worldRoots << " hudRoots=" << hudRoots
                        << " materialAdmitted=" << materialAdmitted
                        << " materialReason=" << (materialReason?materialReason:"none") << LL_ENDL;
                }
                continue;
            }
            ++mNativeImpostorContinuousEligible;
            firedodo_native::NativeImpostorAtlasImage image;
            const bool ready=acquireNativeImpostor(avatar->getID(),avatar,image);
            if(ready) ++mNativeImpostorContinuousReady;
            if(candidates.size()==firedodo_native::NativeImpostorContinuousPolicy::maxCandidates) break;
            firedodo_native::ImpostorContinuousCandidate candidate;
            candidate.uuid=nativeImpostorUuid(avatar->getID());
            candidate.lifetimeCookie=reinterpret_cast<std::uintptr_t>(avatar);
            firedodo_native::ImpostorIdentity identity; firedodo_native::ImpostorCacheReuseStamp stamp;
            const auto* currentCache=static_cast<const firedodo_native::NativeImpostorCache*>(mNativeImpostorCache);
            const bool pendingCurrent=currentCache && nativeImpostorTicket(avatar->getID(),avatar,identity,stamp) &&
                currentCache->pendingSource(identity,stamp);
            candidate.dirty=avatar->needsImpostorUpdate() || (!ready && !pendingCurrent);
            candidates.push_back(candidate);
        }
        if(!blocked && !candidates.empty() && !mD3D12Initialized) {
            if(frame<mNativeImpostorContinuousInitRetry) return false;
            mNativeImpostorContinuousInitRetry=frame+120;
            if(!initD3D12Backend()) return false;
            mNativeImpostorContinuousInitRetry=0;
        }
        if(!mD3D12Initialized) return false;
        const auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(mNativeImpostorCache);
        const std::size_t pending=cache?cache->stats().pendingProducers:0;
        mNativeImpostorContinuousFrame=frame;
        if(!mNativeImpostorContinuous->prepareFrame(frame,mNativeImpostorBackendEpoch,true,blocked,pending,
            candidates.data(),candidates.size(),GetTickCount64())) return false;
        mNativeImpostorContinuousFrameActive=mNativeImpostorContinuous->stats().selected!=0;
        return mNativeImpostorContinuousFrameActive;
    } catch(...) {
        if(mNativeImpostorContinuous) mNativeImpostorContinuous->endFrame();
        return false; // optional capture cannot unwind ordinary viewer rendering
    }
}

bool FiredodoRenderBridge::nativeImpostorContinuousNeedsSource() const noexcept
{
    return mNativeImpostorContinuousFrameActive &&
        mNativeImpostorContinuousFrame==static_cast<U64>(LLFrameTimer::getFrameCount());
}

bool FiredodoRenderBridge::nativeImpostorContinuousWantsUpdate(const LLUUID& id,const void* lifetime) const noexcept
{
    return mNativeImpostorContinuousFrameActive && mNativeImpostorContinuous && lifetime &&
        mNativeImpostorContinuousFrame==static_cast<U64>(LLFrameTimer::getFrameCount()) &&
        mNativeImpostorContinuous->selected(nativeImpostorUuid(id),reinterpret_cast<std::uintptr_t>(lifetime));
}

bool FiredodoRenderBridge::beginNativeImpostorSourceCapture(const LLUUID& id,const void* lifetime) noexcept
{
    if(!mNativeImpostorCaptureContinuous) return true; // existing explicit diagnostics
    // A reset or departure may revoke selections while the shared collector is
    // still armed. That cannot convert a continuous arm into a diagnostic arm.
    try {
        if(!nativeImpostorContinuousWantsUpdate(id,lifetime) || !mNativeImpostorRegistry) return false;
        const auto entry=mNativeImpostorRegistry->find(nativeImpostorUuid(id),reinterpret_cast<std::uintptr_t>(lifetime));
        const auto token=mNativeImpostorContinuous->beginSource(*mNativeImpostorRegistry,entry);
        if(!token.valid()) return false;
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        if(!avatar || avatar!=lifetime || !nativeContinuousImpostorAvatar(*avatar)) {
            mNativeImpostorContinuous->finish(token,firedodo_native::ImpostorContinuousOutcome::Rejected);
            return false;
        }
        return true;
    } catch(...) {
        if(mNativeImpostorContinuous) mNativeImpostorContinuous->endFrame();
        return false;
    }
}

bool FiredodoRenderBridge::nativeImpostorContinuousSourceActive(const LLUUID& id,const void* lifetime) const noexcept
{
    if(!mNativeImpostorContinuousFrameActive || !mNativeImpostorContinuous || !lifetime) return false;
    const auto token=mNativeImpostorContinuous->activeToken();
    return token.valid() && token.frame==static_cast<U64>(LLFrameTimer::getFrameCount()) &&
        token.backend==mNativeImpostorBackendEpoch && token.entry.uuid==nativeImpostorUuid(id) &&
        token.entry.lifetimeCookie==reinterpret_cast<std::uintptr_t>(lifetime);
}

void FiredodoRenderBridge::finishNativeImpostorContinuousSource(const LLUUID& id,const void* lifetime,bool submitted) noexcept
{
    if(!nativeImpostorContinuousSourceActive(id,lifetime)) return;
    mNativeImpostorContinuous->finish(mNativeImpostorContinuous->activeToken(),submitted?
        firedodo_native::ImpostorContinuousOutcome::Submitted:firedodo_native::ImpostorContinuousOutcome::Rejected);
}

void FiredodoRenderBridge::endNativeImpostorUpdates() noexcept
{
    if(!mNativeImpostorContinuous || !mNativeImpostorContinuousFrame) return;
    const U64 frame=mNativeImpostorContinuousFrame;
    mNativeImpostorContinuousFrame=0; // disarm/cancel may converge here more than once
    mNativeImpostorContinuous->endFrame();
    const auto stats=mNativeImpostorContinuous->stats();
    mNativeImpostorContinuousAttempts+=stats.attempted;
    mNativeImpostorContinuousSubmitted+=stats.submitted;
    mNativeImpostorContinuousRejected+=stats.rejected+stats.invalidated+stats.abandoned;
    if(frame>=mNativeImpostorContinuousReportFrame && frame-mNativeImpostorContinuousReportFrame>=120) {
        const auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(mNativeImpostorCache);
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorContinuous frame=" << frame
            << " supportedVisible=" << mNativeImpostorContinuousEligible << " readyCurrent=" << mNativeImpostorContinuousReady
            << " unsupported=" << mNativeImpostorContinuousUnsupported << " attempts=" << mNativeImpostorContinuousAttempts
            << " submitted=" << mNativeImpostorContinuousSubmitted << " rejected=" << mNativeImpostorContinuousRejected
            << " pending=" << (cache?cache->stats().pendingProducers:0)
            << " selected=" << stats.selected << " pendingBlocked=" << stats.pendingBlocked
            << " spacingBlocked=" << stats.spacingBlocked << " timeBlocked=" << stats.timeBlocked
            << " exclusiveBlocked=" << stats.exclusiveBlocked
            << " maxSourcesPerFrame=1 minSourceFrames=2 minSourceMilliseconds=100 GPUWaits=0 GLAtlasUploads=0" << LL_ENDL;
        mNativeImpostorContinuousReportFrame=frame;
        mNativeImpostorContinuousAttempts=mNativeImpostorContinuousSubmitted=mNativeImpostorContinuousRejected=0;
    }
    mNativeImpostorContinuousFrameActive=false;
}

bool FiredodoRenderBridge::armNativeImpostorCapture(U64 frame,bool requested)
{
    checkpointNativeImpostorSourceEnvironment(*this,mNativeImpostorSelfSceneRequest!=nullptr);
    mNativeImpostorCaptureContinuous=false;
    if(mNativeImpostorCapture) mNativeImpostorCapture->expire(frame);
    if(!requested) return false;
    if((mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested) &&
        (mD3D12Initialized || mD3D12Device || mD3D12Queue || mNativeImpostorCache))
    {
        LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorCapture ARM_FAIL backend-shutdown-pending" << LL_ENDL;
        return false;
    }
    if(!initD3D12Backend()) return false; // only this explicit request initializes a device
    if(!mNativeImpostorCapture)
        mNativeImpostorCapture.reset(new(std::nothrow) firedodo_native::ImpostorGenerationCapture());
    if(!mNativeImpostorCapture || !mNativeImpostorCapture->arm(frame,mNativeImpostorBackendEpoch)) return false;
    mNativeImpostorCapturePersistent=true;
    mNativeImpostorCaptureContinuous=mNativeImpostorContinuousFrameActive;
    nativeImpostorShadowFrameCapture().clear();
    if(!mNativeImpostorContinuousFrameActive) LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorCapture ARMED frame=" << frame
        << " backend=" << mNativeImpostorBackendEpoch
        << " requestConsumed=0 mainArmDependency=0 maxAttempts=8 GLAtlasUploads=0" << LL_ENDL;
    return true;
}

firedodo_native::ImpostorGenerationCapture* FiredodoRenderBridge::nativeImpostorCaptureContext()
{
    if(!nativeImpostorSourceEnvironmentLifetime().matches(nativeImpostorSourceEnvironmentPolicy()) ||
       !mNativeImpostorCapture || mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested) return nullptr;
    mNativeImpostorCapture->expire(LLFrameTimer::getFrameCount());
    return mNativeImpostorCapture->armed()?mNativeImpostorCapture.get():nullptr;
}

void FiredodoRenderBridge::disarmNativeImpostorCapture()
{
    nativeImpostorShadowFrameCapture().clear();
    // A source-only request has already copied its exact caster bank into
    // the native atlas producer. The controlled self main pass is a later
    // frame with its own bank. Preserve current full-scene one-use inputs.
    static LLCachedControl<bool> sky_terrain_tree_grass_water_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce", false);
    static LLCachedControl<bool> sky_terrain_vegetation_water_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce", false);
    if(!sky_terrain_tree_grass_water_once && !sky_terrain_vegetation_water_once)
        firedodo_directional_shadow_capture::discard(LLFrameTimer::getFrameCount());
    if(!mNativeImpostorCapture) { endNativeImpostorUpdates(); return; }
    if(mNativeImpostorCapture->armed() && !mNativeImpostorContinuousFrameActive)
    {
        const auto stats=mNativeImpostorCapture->stats();
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorCapture DISARM frame=" << mNativeImpostorCapture->frame()
            << " attempts=" << stats.attempts << " materialReadBytes=" << stats.frameTextureBytes
            << " logicalSourceBytes=" << stats.frameSourceBytes
            << " shadowSourceBytes=" << stats.frameShadowSourceBytes << " GPUWaits=0" << LL_ENDL;
    }
    mNativeImpostorCapture->disarm();
    endNativeImpostorUpdates();
    mNativeImpostorCaptureContinuous=false;
}

bool FiredodoRenderBridge::nativeImpostorSourceShadowReady(U64 frame) const noexcept
{
    using namespace firedodo_native;
    const auto* source=firedodo_directional_shadow_capture::peek(frame);
    std::uint64_t mapBytes=0,bankBytes=0;
    const char* reason="missing-same-frame-shadow-caster-bank";
    const auto reject=[&]() noexcept {
        try {
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorShadowAdmission FAIL frame=" << frame
                << " reason=" << reason << " shadowBankBytes=" << bankBytes
                << " shadowBankLimit=" << ImpostorDirectionalShadowBankLease::maxSourceBytes
                << " shadowFrameRemaining=" << (mNativeImpostorCapture?mNativeImpostorCapture->remainingShadowSourceBytes():0)
                << " shadowMapBytes=" << mapBytes << " shadowMapLimit=" << 64ull*1024*1024
                << " glShadowDepthReads=0" << LL_ENDL;
        } catch(...) {}
        return false;
    };
    if(!source || !source->ready() || source->identity().frame!=frame ||
       !source->parameters().valid() || !source->parameters().enabled) return reject();
    reason="source-shadow-map-dimension-or-byte-limit";
    if(!impostorDirectionalShadowMapBytes(*source,mapBytes)) return reject();
    reason="source-shadow-bank-logical-byte-limit";
    if(!impostorDirectionalShadowSourceBytes(*source,bankBytes) ||
       bankBytes>ImpostorDirectionalShadowBankLease::maxSourceBytes || !mNativeImpostorCapture) return reject();
    if(mNativeImpostorCapture->hasSourceShadowBank()) return true;
    reason="source-shadow-frame-byte-limit";
    return bankBytes<=mNativeImpostorCapture->remainingShadowSourceBytes()?true:reject();
}

#if !LL_WINDOWS
// Freeze the actual offscreen camera's completed selection. Main-view UBOs
// are never reused or rebased, and no rendered GL cube is imported here.
static bool captureNativeImpostorCompletedProbeInputs(firedodo_native::Id frame,LLGLSLShader& shader,
    firedodo_native::ImpostorGenerationCapture& capture,NativeLocalProbeUpdateOwner* owner,
    ID3D12Device* device,ID3D12CommandQueue* queue,U64 backendEpoch,const void* provider,
    firedodo_native::TerrainPbrLightingSnapshot& output,firedodo_native::ImpostorModernSourceNativeInputs& native,
    std::string& diagnostic,const std::function<bool(std::uint64_t,std::uint64_t)>& reserve,
    const firedodo_native::ImpostorModernSourceNativeInputs* retained=nullptr,
    const firedodo_native::TerrainPbrLightingSnapshot* retainedPbr=nullptr)
{
    using namespace firedodo_native;
    output={};native={};
    const auto fail=[&](const char* reason){diagnostic=reason;return false;};
    const auto level=LLPipeline::sReflectionProbeLevel;
    if(!gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes") || !owner || owner->invalidated ||
        !owner->registry || owner->device!=device || owner->queue!=queue || !device || !queue || !reserve ||
        owner->scope.backendEpoch!=backendEpoch || capture.backend()!=backendEpoch || !capture.active() ||
        capture.frame()!=frame || !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender ||
        LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs || gCubeSnapshot ||
        !LLPipeline::sReflectionProbesEnabled || level<1 || level>3 ||
        LLGLSLShader::sCurBoundShaderPtr!=&shader || !shader.mProgramObject || !shader.mFeatures.hasReflectionProbes ||
        !gPipeline.mPbrBrdfLut.isComplete() || !gPipeline.mPbrBrdfLut.getNumTextures())
        return fail("impostor-completed-probe-source-scope");
    auto& manager=gPipeline.mReflectionMapManager;
    const auto& data=manager.firedodoProbeData();
    if(owner->scope.source.managerEpoch!=manager.firedodoSourceEpoch() || data.heroProbeCount ||
        gPipeline.mHeroProbeManager.isRenderingPlanarMirror())return fail("impostor-completed-probe-manager-or-hero-scope");
    std::string linked;
    const auto own=shader.mDefines.find("REFMAP_LEVEL");
    if(own!=shader.mDefines.end())linked=own->second;
    else {const auto global=LLGLSLShader::sGlobalDefines.find("REFMAP_LEVEL");
        if(global!=LLGLSLShader::sGlobalDefines.end())linked=global->second;}
    if(linked!=std::to_string(level))return fail("impostor-completed-probe-linked-level");
    if(!glGetTextureLevelParameteriv || !glGetTextureParameteriv || glGetError()!=GL_NO_ERROR)
        return fail("impostor-completed-probe-lookup-budget-entry");
    std::uint64_t material=0;
    if(!retainedPbr)
    {
        const auto lookup=gPipeline.mPbrBrdfLut.getTexture(0);GLint width=0,height=0,base=-1;
        glGetTextureParameteriv(lookup,GL_TEXTURE_BASE_LEVEL,&base);
        glGetTextureLevelParameteriv(lookup,0,GL_TEXTURE_WIDTH,&width);
        glGetTextureLevelParameteriv(lookup,0,GL_TEXTURE_HEIGHT,&height);
        if(glGetError()!=GL_NO_ERROR || base!=0 || width<=0 || height<=0 || width>4096 || height>4096)
            return fail("impostor-completed-probe-lookup-budget-shape");
        for(;;)
        {
            const auto bytes=std::uint64_t(width)*height*16;
            if(bytes>128ull*1024*1024 || material>128ull*1024*1024-bytes)
                return fail("impostor-completed-probe-lookup-budget-limit");
            material+=bytes;if(width==1 && height==1)break;
            width=(std::max)(1,width/2);height=(std::max)(1,height/2);
        }
    }
    // One conservative metadata credit precedes selection/handle cloning as
    // well as the original analytic LUT read. Native cube pixels stay on GPU.
    if(!reserve(material,material+1024ull*1024))return fail("impostor-completed-probe-source-budget");
    std::array<float,16> view{},projection{};
    for(unsigned lane=0;lane<16;++lane)view[lane]=static_cast<float>(gGLModelView[lane]);
    const auto currentProjection=get_current_projection();
    std::copy_n(glm::value_ptr(currentProjection),16,projection.begin());
    const std::array<float,9> environment{{view[0],view[1],view[2],view[4],view[5],view[6],view[8],view[9],view[10]}};
    ProbeOrdinarySelectionObservation selection;std::vector<std::uint8_t> uniformBytes;
    if(!manager.firedodoCaptureOrdinarySelection(frame,static_cast<U32>(level),view,environment,selection,uniformBytes) ||
        selection.rows.size()>9)return fail("impostor-completed-probe-unsettled-source-selection");
    ImpostorSpatialProbeBindingExpected expected;
    if(!makeImpostorSpatialProbeBindingExpected(data,manager.firedodoIrradianceTextureName(),
        manager.firedodoProbeUniformBufferName(),manager.firedodoIrradianceCubeCount(),static_cast<U32>(level),
        environment,expected,diagnostic))return false;
    struct Api {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
        decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformBlockIndex) glGetUniformBlockIndex=::glGetUniformBlockIndex;
        decltype(::glGetActiveUniformBlockiv) glGetActiveUniformBlockiv=::glGetActiveUniformBlockiv;
        decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
        decltype(::glGetInteger64i_v) glGetInteger64i_v=::glGetInteger64i_v;
        decltype(::glGetNamedBufferParameteriv) glGetNamedBufferParameteriv=::glGetNamedBufferParameteriv;
        decltype(::glGetNamedBufferSubData) glGetNamedBufferSubData=::glGetNamedBufferSubData;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    const auto observe=[&](){ImpostorSpatialProbeBindingObservation observed;
        return captureImpostorSpatialProbeBindings(api,shader.mProgramObject,expected,observed,diagnostic);};
    gGL.flush();if(!observe())return false;
    ImpostorModernSourceNativeInputs candidate;
    if(retained)
    {
        const auto* frozen=retained->completedSelection();const auto& resolved=retained->completedResolution();
        const auto* frozenProjection=retained->completedProjectionGL();
        if(!retained->completedSpatial() || !retained->sourceScopeMatches(capture.identity(),capture.sourceEpoch()) ||
            !frozen || !frozenProjection || *frozenProjection!=projection || !resolved || !resolved->ready() ||
            resolved->device.Get()!=device || resolved->queue.Get()!=queue ||
            frozen->frame!=frame || frozen->managerEpoch!=selection.managerEpoch || frozen->view!=selection.view ||
            frozen->rows!=selection.rows || frozen->spatial.probeLevel()!=selection.spatial.probeLevel() ||
            frozen->spatial.environmentTransform()!=environment ||
            frozen->spatial.cubeIndices()!=selection.spatial.cubeIndices() ||
            frozen->spatial.volumeBytes()!=selection.spatial.volumeBytes())
            return fail("impostor-completed-probe-source-selection-or-provider-changed");
        candidate=*retained;
    }
    else
    {
        NativeProbeOrdinaryResolution resolved;
        if(owner->registry->resolveOrdinary(selection,resolved,&diagnostic)!=NativeProbeRegistryCheck::Ready)return false;
        for(const auto& element:resolved.elements)
            if(element.expectedIdentity.provider!=reinterpret_cast<std::uintptr_t>(provider))
                return fail("impostor-completed-probe-provider-changed");
        if(!makeImpostorCompletedProbeInputs(device,queue,resolved,capture.identity(),capture.sourceEpoch(),candidate,&projection))
            return fail("impostor-completed-probe-seal-admission");
    }
    auto defaults=*candidate.gpuInputs();TerrainPbrLightingSnapshot pbr;
    if(retainedPbr)pbr=*retainedPbr;
    else if(!captureNativePbrLighting(frame,pbr,&defaults))return fail("impostor-completed-probe-original-lookup-capture");
    if(!candidate.validFor(frame,pbr) || pbr.inverseProjection!=terrainLightingInverseProjection(projection) ||
        !manager.firedodoOrdinarySelectionCurrent(selection,uniformBytes) || !observe())
        return fail("impostor-completed-probe-source-camera-or-owned-inputs-changed");
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorCompletedProbes FROZEN frame=" << frame
        << " sourceEpoch=" << capture.sourceEpoch() << " rows=" << selection.rows.size()
        << " managerEpoch=" << selection.managerEpoch << " probeLevel=" << level
        << " reusedSeal=" << (retained!=nullptr) << " sourceCamera=actual-offscreen-view"
        << " probeImageImports=0 probeUploads=0 bootstrapRows=0 sourceDomainRelabels=0" << LL_ENDL;
    output=std::move(pbr);native=std::move(candidate);return true;
}

// Observe all consumed probe inputs while the actual source-eye program is
// bound. Texture pixels are owned inputs, never a GL avatar atlas/scene image.
static bool captureNativeImpostorProbeInputs(firedodo_native::Id frame,LLGLSLShader& shader,
    firedodo_native::ImpostorGenerationCapture& capture,firedodo_native::TerrainPbrLightingSnapshot& output,
    firedodo_native::AlphaProbeSnapshot& spatialOutput,bool& hasSpatialOutput,std::string& diagnostic,
    firedodo_native::ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr)
{
    using namespace firedodo_native;
    output={}; spatialOutput={}; hasSpatialOutput=false;
    const auto fail=[&](const char* reason) { diagnostic=reason; return false; };
    if(gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes"))
        return fail("native-scene-probes-excludes-impostor-source-cache-lighting");
    if(!LLPipeline::sReflectionProbesEnabled || !gPipeline.mPbrBrdfLut.isComplete() ||
       !gPipeline.mPbrBrdfLut.getNumTextures()) return fail("modern-impostor-probe-or-lut-unavailable");
    const S32 level=LLPipeline::sReflectionProbeLevel;
    if(level<0 || level>3) return fail("modern-impostor-probe-level");
    if(nativeDefaults && level!=0) return fail("modern-impostor-native-default-scope");
    auto& manager=gPipeline.mReflectionMapManager;
    const auto& data=manager.firedodoProbeData();
    ImpostorDefaultProbeBindingExpected expected;
    expected.irradianceTexture=manager.firedodoIrradianceTextureName();
    expected.uniformBuffer=manager.firedodoProbeUniformBufferName();
    expected.uniformBufferBytes=sizeof(data); expected.count=data.refmapCount;
    std::copy_n(data.refSphere[0].mV,4,expected.sphere.begin());
    std::copy_n(data.refParams[0].mV,4,expected.parameters.begin());
    std::copy_n(data.refIndex[0],4,expected.index.begin());
    expected.environmentTransform={{gGLModelView[0],gGLModelView[1],gGLModelView[2],
        gGLModelView[4],gGLModelView[5],gGLModelView[6],gGLModelView[8],gGLModelView[9],gGLModelView[10]}};
    ImpostorSpatialProbeBindingExpected spatialExpected;
    if(level && !makeImpostorSpatialProbeBindingExpected(data,expected.irradianceTexture,expected.uniformBuffer,
        manager.firedodoIrradianceCubeCount(),static_cast<std::uint32_t>(level),expected.environmentTransform,
        spatialExpected,diagnostic)) return false;
    struct Api {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
        decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glGetUniformBlockIndex) glGetUniformBlockIndex=::glGetUniformBlockIndex;
        decltype(::glGetActiveUniformBlockiv) glGetActiveUniformBlockiv=::glGetActiveUniformBlockiv;
        decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
        decltype(::glGetInteger64i_v) glGetInteger64i_v=::glGetInteger64i_v;
        decltype(::glGetNamedBufferParameteriv) glGetNamedBufferParameteriv=::glGetNamedBufferParameteriv;
        decltype(::glGetNamedBufferSubData) glGetNamedBufferSubData=::glGetNamedBufferSubData;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    const auto observe=[&]() {
        if(level) {
            ImpostorSpatialProbeBindingObservation observed;
            return captureImpostorSpatialProbeBindings(api,shader.mProgramObject,spatialExpected,observed,diagnostic);
        }
        ImpostorDefaultProbeBindingObservation observed;
        return captureImpostorDefaultProbeBindings(api,shader.mProgramObject,expected,observed,diagnostic);
    };
    gGL.flush(); if(!observe()) return false;
    // Validate the exact bound metadata and cube closure before any image read.
    // It remains in the executed source eye space; never rebuild/rebase it.
    WaterProbeVolumeSnapshot volume;
    std::vector<std::uint32_t> spatialCubes;
    if(level) {
        if(captureAlphaProbeVolume(data,frame,frame,expected.uniformBuffer,
            manager.firedodoIrradianceCubeCount(),volume,&diagnostic)!=WaterProbeVolumeCheck::Ready) return false;
        spatialCubes=alphaProbeIrradianceCubeIndices(volume);
    }
    // Conservative full RGBA32F default-PBR mip chains, plus the exact unique
    // spatial irradiance LOD0 closure (including its separately owned cube0).
    // One combined reservation precedes both helpers' pixel readbacks.
    if(!glGetTextureLevelParameteriv || !glGetTextureParameteriv || glGetError()!=GL_NO_ERROR)
        return fail("modern-impostor-probe-budget-entry-point-or-gl-error");
    const auto lut=gPipeline.mPbrBrdfLut.getTexture(0);
    GLint width=0,height=0,base=0;
    glGetTextureParameteriv(lut,GL_TEXTURE_BASE_LEVEL,&base);
    if(glGetError()!=GL_NO_ERROR || base!=0) return fail("modern-impostor-lut-base-level-budget");
    glGetTextureLevelParameteriv(lut,0,GL_TEXTURE_WIDTH,&width);
    glGetTextureLevelParameteriv(lut,0,GL_TEXTURE_HEIGHT,&height);
    if(glGetError()!=GL_NO_ERROR || width<=0 || height<=0 || width>4096 || height>4096)
        return fail("modern-impostor-lut-budget-metadata");
    std::uint64_t material=0;
    const auto add=[&](std::uint64_t bytes) {
        if(bytes>128ull*1024*1024 || material>128ull*1024*1024-bytes) return false;
        material+=bytes; return true;
    };
    const auto chain=[&](std::uint32_t w,std::uint32_t h,std::uint32_t faces) {
        if(!w || !h || w>4096 || h>4096 || (faces!=1 && faces!=6)) return false;
        for(unsigned mip=0;mip<13;++mip) {
            if(!add(std::uint64_t(w)*h*faces*16)) return false;
            if(w==1 && h==1) return true;
            w=(std::max)(1u,w/2); h=(std::max)(1u,h/2);
        }
        return false;
    };
    if(!chain(static_cast<std::uint32_t>(width),static_cast<std::uint32_t>(height),1) ||
       (!nativeDefaults && (!chain(manager.firedodoProbeResolution(),manager.firedodoProbeResolution(),6) ||
       !chain(manager.firedodoIrradianceResolution(),manager.firedodoIrradianceResolution(),6))))
        return fail("modern-impostor-probe-budget-metadata-or-overflow");
    if(level) {
        const auto resolution=manager.firedodoIrradianceResolution();
        if(!resolution || resolution>256 || spatialCubes.empty() || spatialCubes.size()>258 ||
           !add(std::uint64_t(resolution)*resolution*6*16*spatialCubes.size()))
            return fail("modern-impostor-spatial-readback-budget-metadata");
    }
    // 1MiB covers bounded copied input/volume/influence/neighbor/mip metadata;
    // preserve the accepted 64KiB default-only accounting when no spatial data.
    const auto metadata=level?1024ull*1024:64ull*1024;
    if(!capture.reservePostInputReadback(material,material+metadata))
        return fail("modern-impostor-probe-readback-budget");
    TerrainPbrLightingSnapshot owned;
    if(!captureNativePbrLighting(frame,owned,nativeDefaults)) return fail("modern-impostor-default-probe-capture");
    const auto nativeMetadata=nativeDefaults?nativeDefaults->metadata():ReflectionProbeSourceInputs{};
    if(!owned.probesEnabled || !owned.validFor(frame,nativeDefaults?&nativeMetadata:nullptr) ||
       owned.environmentTransform!=expected.environmentTransform || owned.irradianceScale!=expected.parameters[0] ||
       !std::equal(owned.defaultProbeCenterEye.begin(),owned.defaultProbeCenterEye.end(),expected.sphere.begin()))
        return fail("modern-impostor-owned-probe-source-metadata-changed");
    AlphaProbeSnapshot spatialOwned;
    if(level && (!captureNativeAlphaProbes(frame,static_cast<std::uint32_t>(level),owned,spatialOwned) ||
       !spatialOwned.validFor(frame) || spatialOwned.probeLevel()!=static_cast<std::uint32_t>(level) ||
       spatialOwned.environmentTransform()!=expected.environmentTransform ||
       spatialOwned.volume().contentHash()!=volume.contentHash() ||
       spatialOwned.irradiance().resource()!=expected.irradianceTexture ||
       spatialOwned.irradiance().arrayCubes()!=manager.firedodoIrradianceCubeCount()))
        return fail("modern-impostor-spatial-owned-source-metadata-changed");
    if(!observe()) return false;
    output=std::move(owned); spatialOutput=std::move(spatialOwned); hasSpatialOutput=level!=0;
    if(level) {
        std::size_t manual=0,boxes=0;
        for(const auto& influence:spatialOutput.volume().influences()) {
            if(influence.index[3]!=0) ++manual;
            if(influence.index[3]<0) ++boxes;
        }
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSpatialProbe PASS frame=" << frame
            << " probeLevel=" << level << " sourceCamera=linked-env-mat boundSpatialUBO=1"
            << " influences=" << spatialOutput.volume().influences().size()
            << " manualInfluences=" << manual << " boxInfluences=" << boxes
            << " neighbors=" << spatialOutput.volume().neighborCount()
            << " irradianceCubes=" << spatialOutput.irradiance().cubes().size()
            << " readbackReservedBytes=" << material << " sceneImageImports=0" << LL_ENDL;
    } else {
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorDefaultProbe PASS frame=" << frame
            << " sourceCamera=linked-env-mat boundDefaultUBO=1 defaultIrradianceOwned=" << !nativeDefaults
            << " nativeDefaults=" << (nativeDefaults!=nullptr)
            << " defaultProbeImageImports=" << (nativeDefaults?0:2)
            << " nativeGeneration=" << (nativeDefaults?nativeMetadata.radiance.info().generation:0)
            << " spatialProbes=0 readbackReservedBytes=" << material << " sceneImageImports=0" << LL_ENDL;
    }
    return true;
}
#endif

bool FiredodoRenderBridge::captureNativeImpostorMaterialAlphaInputs(U64 frame,LLGLSLShader& shader,bool pbr,
    firedodo_native::ImpostorMaterialAlphaLighting& output,std::string& diagnostic,
    const std::function<bool(std::uint64_t,std::uint64_t)>& reserve,
    const firedodo_native::ImpostorMaterialAlphaLighting* reusable)
{
    using namespace firedodo_native;
    output={};diagnostic.clear();
#if !LL_WINDOWS
    auto* capture=nativeImpostorCaptureContext();
    const auto fail=[&](const char* reason){diagnostic=reason;return false;};
    const bool sceneProbes=gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes");
    if(!capture || capture->frame()!=frame || !capture->materialAlphaPassOpen() || !reserve ||
       LLGLSLShader::sCurBoundShaderPtr!=&shader || !shader.mProgramObject || gCubeSnapshot ||
       !LLPipeline::sImpostorRender || !LLPipeline::sShadowRender || LLPipeline::sReflectionRender || LLPipeline::sRenderingHUDs)
        return fail("material-alpha-source-scope");
    if(gSavedSettings.getS32("RenderShadowDetail")!=0 ||
       gSavedSettings.getBOOL("RenderRTXContactShadows") || gSavedSettings.getBOOL("RenderScreenSpaceReflections"))
        return fail("material-alpha-unowned-shadow-contact-or-ssr");
    if(sceneProbes && !LLPipeline::sReflectionProbesEnabled)return fail("material-alpha-completed-probe-provider-unavailable");
    const auto brdf=gPipeline.mPbrBrdfLut.getTexture(0),lightFunc=gPipeline.mLightFunc;
    const auto lutPolicyMatches=[&](const SkyTextureSnapshot& value,bool legacy) {
        if(value.mips.size()!=1 || value.lastMip!=std::optional<std::uint32_t>(0))return false;
        const auto integer=[&](GLenum key){GLint result=0;glGetTextureParameteriv(static_cast<GLuint>(value.resource),key,&result);return result;};
        const auto wrap=[](SkyTextureWrap mode){return mode==SkyTextureWrap::Clamp?GL_CLAMP_TO_EDGE:
            mode==SkyTextureWrap::Repeat?GL_REPEAT:GL_MIRRORED_REPEAT;};
        const GLint filter=value.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR;
        if((value.filter!=SkyTextureFilter::Point && value.filter!=SkyTextureFilter::Linear) ||
           integer(GL_TEXTURE_MIN_FILTER)!=filter || integer(GL_TEXTURE_MAG_FILTER)!=(legacy?GL_LINEAR:filter) ||
           integer(GL_TEXTURE_WRAP_S)!=wrap(value.u) || integer(GL_TEXTURE_WRAP_T)!=wrap(value.v) ||
           integer(GL_TEXTURE_BASE_LEVEL)!=0 || integer(GL_TEXTURE_COMPARE_MODE)!=GL_NONE)return false;
        const std::array<GLenum,4> fields{{GL_TEXTURE_SWIZZLE_R,GL_TEXTURE_SWIZZLE_G,GL_TEXTURE_SWIZZLE_B,GL_TEXTURE_SWIZZLE_A}};
        const std::array<GLint,4> expected{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}};
        for(unsigned lane=0;lane<4;++lane)if(integer(fields[lane])!=expected[lane])return false;
        GLint width=0,height=0;glGetTextureLevelParameteriv(static_cast<GLuint>(value.resource),0,GL_TEXTURE_WIDTH,&width);
        glGetTextureLevelParameteriv(static_cast<GLuint>(value.resource),0,GL_TEXTURE_HEIGHT,&height);
        GLfloat bias=0,minimum=0,maximum=0,anisotropy=1;
        glGetTextureParameterfv(static_cast<GLuint>(value.resource),GL_TEXTURE_LOD_BIAS,&bias);
        glGetTextureParameterfv(static_cast<GLuint>(value.resource),GL_TEXTURE_MIN_LOD,&minimum);
        glGetTextureParameterfv(static_cast<GLuint>(value.resource),GL_TEXTURE_MAX_LOD,&maximum);
        if(gGLManager.mHasAnisotropic)glGetTextureParameterfv(static_cast<GLuint>(value.resource),0x84fe,&anisotropy);
        return glGetError()==GL_NO_ERROR && width==static_cast<GLint>(value.mips[0].width) &&
            height==static_cast<GLint>(value.mips[0].height) && bias==0 && std::isfinite(minimum) &&
            std::isfinite(maximum) && minimum<=0 && maximum>=0 && anisotropy==1;
    };
    struct Api {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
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
        decltype(::glGetUniformIndices) glGetUniformIndices=::glGetUniformIndices;
        decltype(::glGetActiveUniformsiv) glGetActiveUniformsiv=::glGetActiveUniformsiv;
        decltype(::glGetUniformBlockIndex) glGetUniformBlockIndex=::glGetUniformBlockIndex;
        decltype(::glGetActiveUniformBlockiv) glGetActiveUniformBlockiv=::glGetActiveUniformBlockiv;
        decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
        decltype(::glGetInteger64i_v) glGetInteger64i_v=::glGetInteger64i_v;
        decltype(::glGetNamedBufferParameteriv) glGetNamedBufferParameteriv=::glGetNamedBufferParameteriv;
        decltype(::glGetNamedBufferSubData) glGetNamedBufferSubData=::glGetNamedBufferSubData;
    } api;
    if(LLPipeline::sReflectionProbesEnabled)
    {
        if(!gSavedSettings.getBOOL("RenderReflectionsEnabled") ||
           (sceneProbes?(LLPipeline::sReflectionProbeLevel<1 || LLPipeline::sReflectionProbeLevel>3):LLPipeline::sReflectionProbeLevel!=0) ||
           !nativeImpostorModernSource() || shader.mShaderLevel<3 || !shader.mFeatures.hasReflectionProbes ||
           shader.mDefines.count("HAS_SUN_SHADOW") || shader.mDefines.count("SSR") || shader.mDefines.count("FOR_IMPOSTOR"))
            return fail("material-alpha-native-default-program-profile");
        if(const auto* reason=nativeImpostorSourcePolicyFailure())return fail(reason);
        bool knownProgram=false,rigged=false;
        if(pbr) {
            rigged=&shader==gDeferredPBRAlphaProgram.mRiggedVariant;
            knownProgram=&shader==&gDeferredPBRAlphaProgram || rigged;
        } else for(unsigned index=0;index<16;++index) {
            auto& base=gDeferredMaterialProgram[index];
            if(&shader==&base || &shader==base.mRiggedVariant) {
                knownProgram=true;rigged=&shader==base.mRiggedVariant;break;
            }
        }
        if(!knownProgram)return fail("material-alpha-native-default-program-family");
        if(sceneProbes)
        {
            if(reusable && (!reusable->modern() || !reusable->nativeInputs.completedSpatial() || !reusable->validFor(frame)))
                return fail("material-alpha-completed-probe-reuse-mode-or-frame");
            const auto* retained=reusable?&reusable->nativeInputs:capture->firstNativeSourceInputs();
            TerrainPbrLightingSnapshot pbrInputs;ImpostorModernSourceNativeInputs completed;
            if(!captureNativeImpostorCompletedProbeInputs(frame,shader,*capture,
                static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate),static_cast<ID3D12Device*>(mD3D12Device),
                static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch,this,pbrInputs,completed,
                diagnostic,reserve,retained,reusable?&reusable->modernPbr:nullptr))return false;
            auto& manager=gPipeline.mReflectionMapManager;const auto& data=manager.firedodoProbeData();
            ImpostorMaterialSpatialProbeExpected expected;
            auto& material=expected.material;
            material.probe.irradianceTexture=manager.firedodoIrradianceTextureName();
            material.probe.uniformBuffer=manager.firedodoProbeUniformBufferName();material.probe.uniformBufferBytes=sizeof(data);
            material.probe.count=data.refmapCount;
            std::copy_n(data.refSphere[0].mV,4,material.probe.sphere.begin());
            std::copy_n(data.refParams[0].mV,4,material.probe.parameters.begin());
            std::copy_n(data.refIndex[0],4,material.probe.index.begin());
            material.probe.environmentTransform=pbrInputs.environmentTransform;
            material.radianceTexture=manager.firedodoRadianceTextureName();material.radianceResolution=manager.firedodoProbeResolution();
            material.radianceCubeCount=manager.firedodoRadianceCubeCount();material.irradianceResolution=manager.firedodoIrradianceResolution();
            material.irradianceCubeCount=manager.firedodoIrradianceCubeCount();material.lookupTexture=pbr?brdf:lightFunc;
            material.maxProbeLod=pbrInputs.maxProbeLod;material.pbr=pbr;material.rigged=rigged;
            const auto projection=get_current_projection(),inverse=glm::inverse(projection);
            std::copy_n(glm::value_ptr(projection),16,material.projectionGL.begin());
            std::copy_n(glm::value_ptr(inverse),16,material.inverseProjectionGL.begin());
            if(!makeImpostorSpatialProbeBindingExpected(data,material.probe.irradianceTexture,material.probe.uniformBuffer,
                material.irradianceCubeCount,static_cast<U32>(LLPipeline::sReflectionProbeLevel),
                material.probe.environmentTransform,expected.spatial,diagnostic))return false;
            const auto observe=[&](){ImpostorMaterialSpatialProbeObservation observed;
                return captureImpostorMaterialSpatialProbeBindings(api,shader.mProgramObject,expected,observed,diagnostic);};
            if(!observe())return false;
            TerrainLightingParameters inactive;
            if(!captureNativeLightingParameters(inactive))return fail("material-alpha-completed-lighting-baseline");
            ImpostorLightingObservation observed;
            if(!captureImpostorPostLighting(api,shader.mProgramObject,inactive,observed,diagnostic))return false;
            if(observed.lighting.classicMode!=0.f)return fail("material-alpha-completed-classic-mode");
            ImpostorMaterialAlphaLighting candidate;
            if(reusable)candidate=*reusable;
            candidate.enabled=true;candidate.lighting=observed.lighting;candidate.atmosphere=observed.atmosphere;
            candidate.modernPbr=std::move(pbrInputs);candidate.nativeInputs=std::move(completed);
            if(!reusable)
            {
                GLint width=0,height=0;
                if(!lightFunc)return fail("material-alpha-completed-missing-original-legacy-lookup");
                glGetTextureLevelParameteriv(lightFunc,0,GL_TEXTURE_WIDTH,&width);
                glGetTextureLevelParameteriv(lightFunc,0,GL_TEXTURE_HEIGHT,&height);
                if(glGetError()!=GL_NO_ERROR || width<=0 || height<=0 || width>1024 || height>1024)
                    return fail("material-alpha-completed-legacy-lookup-shape");
                const auto bytes=std::uint64_t(width)*height*16;
                if(!reserve(bytes,bytes+sizeof(candidate)) || !captureNativeLegacyLightFunc(candidate.modernPbr.legacyLightFunc))
                    return fail("material-alpha-completed-original-legacy-lookup-capture");
            }
            if(!candidate.validFor(frame) || !lutPolicyMatches(candidate.modernPbr.brdf,false) ||
                !lutPolicyMatches(candidate.modernPbr.legacyLightFunc,true) ||
                candidate.modernPbr.brdf.resource!=brdf || candidate.modernPbr.legacyLightFunc.resource!=lightFunc ||
                (reusable && !sameImpostorMaterialAlphaLighting(candidate,*reusable)) || !observe())
                return fail("material-alpha-completed-owned-inputs-or-source-changed");
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMaterialCompletedProbes PASS frame=" << frame
                << " pbr=" << pbr << " rigged=" << rigged << " rows=" << expected.spatial.influences.size()
                << " sourceEpoch=" << capture->sourceEpoch() << " reusedSeal=" << (retained!=nullptr)
                << " sourceCamera=actual-offscreen-view probeImageImports=0 probeUploads=0 bootstrapRows=0" << LL_ENDL;
            output=std::move(candidate);return true;
        }
        ReflectionProbeGpuSourceInputs nativeDefaults;
        std::shared_ptr<const ReflectionProbePublishedGeneration> publication;
        const auto* retained=reusable?&reusable->nativeInputs:capture->firstNativeSourceInputs();
        if(retained && retained->valid()) {
            nativeDefaults=*retained->gpuInputs();publication=retained->publication();
        } else if(!selectNativeDefaultProbeForOrdinary(static_cast<const NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource),
            mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this,nativeDefaults,publication))
            return fail("material-alpha-native-default-publication-unavailable");
        if(reusable && (!reusable->modern() || !reusable->validFor(frame)))
            return fail("material-alpha-native-default-reuse-provider-or-frame");
        auto& manager=gPipeline.mReflectionMapManager;
        const auto& data=manager.firedodoProbeData();
        ImpostorMaterialDefaultProbeExpected expected;
        expected.probe.irradianceTexture=manager.firedodoIrradianceTextureName();
        expected.probe.uniformBuffer=manager.firedodoProbeUniformBufferName();expected.probe.uniformBufferBytes=sizeof(data);
        expected.probe.count=data.refmapCount;
        std::copy_n(data.refSphere[0].mV,4,expected.probe.sphere.begin());
        std::copy_n(data.refParams[0].mV,4,expected.probe.parameters.begin());
        std::copy_n(data.refIndex[0],4,expected.probe.index.begin());
        expected.probe.environmentTransform={{gGLModelView[0],gGLModelView[1],gGLModelView[2],
            gGLModelView[4],gGLModelView[5],gGLModelView[6],gGLModelView[8],gGLModelView[9],gGLModelView[10]}};
        expected.radianceTexture=manager.firedodoRadianceTextureName();expected.radianceResolution=manager.firedodoProbeResolution();
        expected.radianceCubeCount=manager.firedodoRadianceCubeCount();
        expected.irradianceResolution=manager.firedodoIrradianceResolution();expected.irradianceCubeCount=manager.firedodoIrradianceCubeCount();
        expected.lookupTexture=pbr?brdf:lightFunc;expected.maxProbeLod=manager.firedodoMaxProbeLOD();expected.pbr=pbr;expected.rigged=rigged;
        const glm::mat4 projection=get_current_projection(),inverse=glm::inverse(projection);
        std::memcpy(expected.projectionGL.data(),glm::value_ptr(projection),sizeof(expected.projectionGL));
        std::memcpy(expected.inverseProjectionGL.data(),glm::value_ptr(inverse),sizeof(expected.inverseProjectionGL));
        const auto observe=[&]() {
            ImpostorMaterialDefaultProbeObservation observed;
            return captureImpostorMaterialDefaultProbeBindings(api,shader.mProgramObject,expected,observed,diagnostic);
        };
        gGL.flush();if(!observe())return false;
        TerrainLightingParameters inactive;
        if(!captureNativeLightingParameters(inactive))return fail("material-alpha-native-lighting-baseline");
        ImpostorLightingObservation observed;
        if(!captureImpostorPostLighting(api,shader.mProgramObject,inactive,observed,diagnostic))return false;
        if(observed.lighting.classicMode!=0.f)return fail("material-alpha-native-classic-mode");
        ImpostorMaterialAlphaLighting candidate;
        if(reusable) {
            candidate=*reusable;
            if(candidate.modernPbr.brdf.resource!=brdf || candidate.modernPbr.legacyLightFunc.resource!=lightFunc)
                return fail("material-alpha-native-original-lut-owner-changed");
        } else {
            std::uint64_t payload=0;
            for(unsigned slot=0;slot<2;++slot) {
                const U32 texture=slot?lightFunc:brdf;GLint width=0,height=0;
                if(!texture)return fail("material-alpha-native-missing-lut");
                glGetTextureLevelParameteriv(texture,0,GL_TEXTURE_WIDTH,&width);
                glGetTextureLevelParameteriv(texture,0,GL_TEXTURE_HEIGHT,&height);
                if(glGetError()!=GL_NO_ERROR || width<=0 || height<=0 || width>1024 || height>1024)
                    return fail("material-alpha-native-lut-shape");
                do {
                    payload+=std::uint64_t(width)*height*16;
                    if(slot || (width==1 && height==1))break;
                    width=(std::max)(1,width/2);height=(std::max)(1,height/2);
                } while(true);
            }
            if(!reserve(payload,payload+sizeof(candidate)+sizeof(ReflectionProbeGpuSourceInputs)+64*1024))
                return fail("material-alpha-native-original-lut-credit");
            if(!captureNativePbrLighting(frame,candidate.modernPbr,&nativeDefaults) ||
               !captureNativeLegacyLightFunc(candidate.modernPbr.legacyLightFunc))
                return fail("material-alpha-native-original-lut-capture");
        }
        candidate.enabled=true;candidate.lighting=observed.lighting;candidate.atmosphere=observed.atmosphere;
        auto& packet=candidate.modernPbr;
        packet.frame=frame;packet.environmentTransform=expected.probe.environmentTransform;
        packet.inverseProjection=terrainLightingInverseProjection(expected.projectionGL);packet.maxProbeLod=expected.maxProbeLod;
        packet.irradianceScale=expected.probe.parameters[0];packet.radianceScale=expected.probe.parameters[1];
        std::copy_n(expected.probe.sphere.begin(),3,packet.defaultProbeCenterEye.begin());packet.defaultProbeRadius=4096.f;
        packet.specularOcclusion=gSavedSettings.getBOOL("RenderSpecularOcclusion");
        nativeDefaults.irradianceScale=packet.irradianceScale;nativeDefaults.radianceScale=packet.radianceScale;
        if(!makeImpostorModernSourceNativeInputs(static_cast<ID3D12Device*>(mD3D12Device),nativeDefaults,publication,candidate.nativeInputs) ||
           !candidate.validFor(frame) || !lutPolicyMatches(packet.brdf,false) || !lutPolicyMatches(packet.legacyLightFunc,true))
            return fail("material-alpha-native-owned-inputs-invalid");
        if(reusable && !sameImpostorMaterialAlphaLighting(candidate,*reusable))
            return fail("material-alpha-native-source-inputs-changed");
        if(!observe())return false;
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMaterialDefaultProbe PASS frame=" << frame
            << " pbr=" << pbr << " rigged=" << rigged << " nativeGeneration=" << publication->generation
            << " sourceCamera=linked-env-mat actualSourceUBO=1 defaultProbeImageImports=0 defaultProbeUploads=0"
            << " reusedLookups=" << (reusable!=nullptr) << " maxProbeLod=" << packet.maxProbeLod << LL_ENDL;
        output=std::move(candidate);return true;
    }
    if(gSavedSettings.getBOOL("RenderReflectionsEnabled"))return fail("material-alpha-source-provider-not-settled");
    if(gSky.mVOSkyp.isNull())return fail("material-alpha-no-procedural-sky-owner");
    auto* cube=gSky.mVOSkyp->getCubeMap();
    std::array<LLPointer<LLImageRaw>,6> faces;U32 cubeName=0;U64 revision=0;
    if(!cube || !cube->firedodoRawSkyFaces(faces,cubeName,revision))
        return fail("material-alpha-cpu-sky-not-uploaded-or-rendered");
    ImpostorCpuSkyBinding bound;
    if(!captureImpostorCpuSkyBinding(api,shader.mProgramObject,pbr,cubeName,pbr?brdf:lightFunc,bound,diagnostic,gGLManager.mHasAnisotropic))return false;
    TerrainLightingParameters inactive;
    if(!captureNativeLightingParameters(inactive))return fail("material-alpha-lighting-baseline");
    ImpostorLightingObservation observed;
    if(!captureImpostorPostLighting(api,shader.mProgramObject,inactive,observed,diagnostic))return false;
    ImpostorMaterialAlphaLighting candidate;
    if(reusable) {
        if(!reusable->valid() || reusable->skyFaces[0].resource!=cubeName || reusable->skyFaces[0].revision!=revision ||
           reusable->brdf.resource!=brdf || reusable->legacyLightFunc.resource!=lightFunc ||
           !lutPolicyMatches(reusable->brdf,false) || !lutPolicyMatches(reusable->legacyLightFunc,true))
            return fail("material-alpha-cpu-input-owner-changed");
        candidate=*reusable;
    }
    candidate.enabled=true;candidate.lighting=observed.lighting;candidate.atmosphere=observed.atmosphere;
    candidate.environmentTransform=bound.environmentTransform;candidate.reflectionProbeAmbiance=bound.ambiance;
    if(reusable) {
        if(!sameImpostorMaterialAlphaLighting(candidate,*reusable))return fail("material-alpha-source-lighting-changed");
        output=std::move(candidate);return true;
    }
    // Charge the raw CPU faces and both original analytic LUTs before allocating
    // or copying any image. The collector consumes these existing read credits.
    std::array<std::uint64_t,2> lutBytes{};
    const std::array<U32,2> luts{{brdf,lightFunc}};
    for(unsigned index=0;index<2;++index) {
        GLint width=0,height=0;
        if(!luts[index])return fail("material-alpha-missing-original-lut");
        glGetTextureLevelParameteriv(luts[index],0,GL_TEXTURE_WIDTH,&width);
        glGetTextureLevelParameteriv(luts[index],0,GL_TEXTURE_HEIGHT,&height);
        if(glGetError()!=GL_NO_ERROR || width<=0 || height<=0 || width>1024 || height>1024)
            return fail("material-alpha-original-lut-shape");
        lutBytes[index]=std::uint64_t(width)*height*16;
    }
    const std::uint64_t payload=6ull*64*64*4+lutBytes[0]+lutBytes[1];
    const std::uint64_t logical=payload+sizeof(ImpostorMaterialAlphaLighting)+8*sizeof(SkyTextureMip);
    if(!reserve(payload,logical))return fail("material-alpha-owned-input-credit");
    for(unsigned face=0;face<6;++face) {
        LLImageDataSharedLock lock(faces[face]);
        auto& target=candidate.skyFaces[face];target.resource=cubeName;target.revision=revision;
        target.role=SkyTextureRole::Environment;target.format=SkyTextureFormat::LinearRGBA8;
        target.u=target.v=SkyTextureWrap::Clamp;target.filter=SkyTextureFilter::Linear;target.lastMip=0;
        SkyTextureMip mip;mip.width=mip.height=64;
        const auto* data=faces[face]->getData();if(!data)return fail("material-alpha-cpu-face-lost");
        mip.bytes.assign(data,data+64*64*4);target.mips.push_back(std::move(mip));
    }
    if(captureSkyTexture2D(api,brdf,0,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,brdf,
        candidate.brdf,&diagnostic,nullptr,lutBytes[0])!=SkyTextureCheck::Ready ||
       !captureLegacyLightFunc(lightFunc,candidate.legacyLightFunc))return fail("material-alpha-original-lut-capture");
    if(!candidate.valid() || !lutPolicyMatches(candidate.brdf,false) || !lutPolicyMatches(candidate.legacyLightFunc,true))
        return fail("material-alpha-owned-lit-inputs-invalid");
    output=std::move(candidate);return true;
#else
    (void)frame; (void)shader; (void)pbr; (void)reserve; (void)reusable;
    diagnostic="material-alpha-source-scope";
    return false;
#endif
}

#if !LL_WINDOWS
static bool captureNativeImpostorClass2PostInputs(U64 frame,LLGLSLShader& shader,
    firedodo_native::ImpostorGenerationCapture& capture,bool sunShadow,U32 invocation,
    firedodo_native::TerrainPbrLightingSnapshot& output,std::string& diagnostic)
{
    using namespace firedodo_native;
    output={};diagnostic.clear();
    const auto fail=[&](const char* reason){diagnostic=reason;return false;};
    if(LLPipeline::sReflectionProbesEnabled || gSavedSettings.getBOOL("RenderReflectionsEnabled") ||
       LLGLSLShader::sCurBoundShaderPtr!=&shader || &shader!=&gDeferredAvatarAlphaProgram ||
       gSky.mVOSkyp.isNull())return fail("source-class2-avatar-scope");
    auto* cube=gSky.mVOSkyp->getCubeMap();
    std::array<LLPointer<LLImageRaw>,6> faces;U32 cubeName=0;U64 revision=0;
    if(!cube || !cube->firedodoRawSkyFaces(faces,cubeName,revision))return fail("source-class2-original-cpu-faces");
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
    ImpostorContactDepthProof contact;
    const bool contactProof=currentImpostorContactDepthProof(contact) && sunShadow &&
        contact.frame==frame && contact.program==shader.mProgramObject && contact.pass==invocation;
    WorldCpuSkyBinding observed;
    if(!captureImpostorClass2AvatarBinding(api,shader.mProgramObject,cubeName,brdf,lightFunc,
        sunShadow,contactProof,observed,diagnostic,gGLManager.mHasAnisotropic))return false;
    std::uint64_t material=6ull*64*64*4*sizeof(float);
    for(U32 image:{brdf,lightFunc}) {
        GLint width=0,height=0;
        if(!image)return fail("source-class2-original-lut-owner");
        glGetTextureLevelParameteriv(image,0,GL_TEXTURE_WIDTH,&width);
        glGetTextureLevelParameteriv(image,0,GL_TEXTURE_HEIGHT,&height);
        if(glGetError()!=GL_NO_ERROR || width<=0 || height<=0 || width>4096 || height>4096)
            return fail("source-class2-original-lut-budget-shape");
        material+=std::uint64_t(width)*height*16;
    }
    // As with the existing default-probe source path, charge each retained
    // post bank before copying. No cross-bank alias or uncharged deep copy is
    // hidden behind a main-view bank; all values retain this source eye.
    if(!capture.reservePostInputReadback(material,material+64ull*1024))
        return fail("source-class2-owned-input-budget");
    TerrainPbrLightingSnapshot candidate;candidate.frame=frame;candidate.class2CpuSky=true;
    candidate.probesEnabled=false;candidate.reflectionProbeAmbiance=observed.ambiance;
    if(observed.fields&WorldCpuSkyMatrix)candidate.environmentTransform=observed.environmentTransform;
    if(observed.fields&WorldCpuSkySpecularOcclusion)candidate.specularOcclusion=observed.specularOcclusion;
    else candidate.specularOcclusion=false; // An inactive avatar uniform is not a setting witness.
    const glm::mat4 projection=get_current_projection();std::array<float,16> rawProjection{};
    std::memcpy(rawProjection.data(),glm::value_ptr(projection),sizeof(projection));
    candidate.inverseProjection=terrainLightingInverseProjection(rawProjection);
    WaterProbeMip mip;mip.width=mip.height=64;mip.rgba.resize(6*64*64*4);
    for(unsigned face=0;face<6;++face) {
        LLImageDataSharedLock lock(faces[face]);const auto* bytes=faces[face]->getData();
        if(!bytes)return fail("source-class2-original-cpu-face-lost");
        for(std::size_t at=0;at<64*64*4;++at)mip.rgba[face*64*64*4+at]=float(bytes[at])/255.f;
    }
    std::vector<WaterProbeMip> mips;mips.push_back(std::move(mip));
    if(candidate.radiance.capture(frame,revision,cubeName,1,std::move(mips))!=WaterProbeCheck::Ready ||
       captureSkyTexture2D(api,brdf,0,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,brdf,
            candidate.brdf,&diagnostic)!=SkyTextureCheck::Ready ||
       !captureNativeLegacyLightFunc(candidate.legacyLightFunc) || !candidate.validFor(frame) ||
       !nativeWorldCpuSkyLutPolicy(candidate.brdf,false) || !nativeWorldCpuSkyLutPolicy(candidate.legacyLightFunc,true))
        return fail("source-class2-original-input-freeze");
    WorldCpuSkyBinding repeated;
    if(!captureImpostorClass2AvatarBinding(api,shader.mProgramObject,cubeName,brdf,lightFunc,
        sunShadow,contactProof,repeated,diagnostic,gGLManager.mHasAnisotropic) ||
       repeated.fields!=observed.fields || repeated.environmentTransform!=observed.environmentTransform ||
       repeated.ambiance!=observed.ambiance || repeated.specularOcclusion!=observed.specularOcclusion)
        return fail("source-class2-binding-changed-during-freeze");
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorClass2Source PASS frame=" << frame
        << " invocation=" << invocation << " activeProviderRoles=" << observed.fields
        << " cube=" << cubeName << " revision=" << revision << " ambiance=" << observed.ambiance
        << " sourceCamera=actual-linked-source ownedMaterialBytes=" << material
        << " GLAtlasUploads=0 sceneImageImports=0 probeImageImports=0 depthImageImports=0" << LL_ENDL;
    output=std::move(candidate);return true;
}
#endif

bool FiredodoRenderBridge::captureNativeImpostorPostInputs(U64 frame,LLGLSLShader& shader,
    firedodo_native::ImpostorGenerationPostInputs& output,U32 invocation)
{
    using namespace firedodo_native;
    output={};
    auto* capture=nativeImpostorCaptureContext();
    const char* stage="linked-shader";
    const auto reject=[&]() {
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorPostInputs FAIL frame=" << frame
            << " reason=" << stage << " sceneImageReadbacks=0" << LL_ENDL;
        return false;
    };
#if !LL_WINDOWS
    const bool sceneProbes=gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes");
    if(invocation>1 || !capture || capture->frame()!=frame || !capture->active() ||
        &shader!=&gDeferredAvatarAlphaProgram || LLGLSLShader::sCurBoundShaderPtr!=&shader ||
        shader.mShaderLevel<3 || !shader.mFeatures.hasReflectionProbes) return reject();
    const bool sunShadow=shader.mDefines.find("HAS_SUN_SHADOW")!=shader.mDefines.end();
    ImpostorGenerationPostInputs candidate;
    stage="source-lighting-baseline";
    TerrainLightingParameters inactive;
    if(!captureNativeLightingParameters(inactive)) return reject();
    struct Api {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
        decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
        decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
        decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
        decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
        decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
        decltype(&::glGetTexParameteriv) glGetTexParameteriv=&::glGetTexParameteriv;
        decltype(&::glGetTexParameterfv) glGetTexParameterfv=&::glGetTexParameterfv;
        decltype(&::glGetTexLevelParameteriv) glGetTexLevelParameteriv=&::glGetTexLevelParameteriv;
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    ImpostorLightingObservation observed; std::string diagnostic;
    if(!captureImpostorPostLighting(api,shader.mProgramObject,inactive,observed,diagnostic))
    {
        stage=diagnostic.c_str(); return reject();
    }
    candidate.lighting=observed.lighting; candidate.atmosphere=observed.atmosphere;
    candidate.hasAtmosphere=true;
    stage="source-linked-lighting-mode";
    if(candidate.lighting.classicMode!=inactive.classicMode) return reject();
    if(sceneProbes)
    {
        if(const char* reason=nativeImpostorSourcePolicyFailure()){stage=reason;return reject();}
        if(candidate.lighting.classicMode!=0.f){stage="source-completed-probes-require-modern-lighting";return reject();}
        if(!captureNativeImpostorCompletedProbeInputs(frame,shader,*capture,
            static_cast<NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate),static_cast<ID3D12Device*>(mD3D12Device),
            static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch,this,candidate.pbr,candidate.nativeInputs,
            diagnostic,[&](std::uint64_t images,std::uint64_t logical){return capture->reservePostInputReadback(images,logical);},
            capture->firstNativeSourceInputs())){stage=diagnostic.c_str();return reject();}
        candidate.hasPbr=true;
    }
    else if(!LLPipeline::sReflectionProbesEnabled)
    {
        if(const char* reason=nativeImpostorSourcePolicyFailure()) {stage=reason;return reject();}
        stage="source-owned-class2-cpu-sky-inputs";
        if(!captureNativeImpostorClass2PostInputs(frame,shader,*capture,sunShadow,invocation,candidate.pbr,diagnostic)) {
            stage=diagnostic.c_str();return reject();
        }
        candidate.hasPbr=true;
    }
    else if(candidate.lighting.classicMode==0.f)
    {
        if(const char* reason=nativeImpostorSourcePolicyFailure()) { stage=reason; return reject(); }
        stage="source-owned-probe-inputs";
        ReflectionProbeGpuSourceInputs nativeDefaults;
        std::shared_ptr<const ReflectionProbePublishedGeneration> nativePublication;
        if(const auto* retained=capture->firstNativeSourceInputs()) {
            nativeDefaults=*retained->gpuInputs();nativePublication=retained->publication();
        } else if(invocation==1) {
            // Post0 chose the CPU provider if it retained no native binding.
            // A publication arriving between physical passes waits until the
            // next logical source capture; never mix providers within one atlas.
        } else {
            selectNativeDefaultProbeForOrdinary(static_cast<const NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource),
                mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this,nativeDefaults,nativePublication);
        }
        if(!captureNativeImpostorProbeInputs(frame,shader,*capture,candidate.pbr,
            candidate.spatial,candidate.hasSpatialProbes,diagnostic,nativePublication?&nativeDefaults:nullptr)) {
            stage=diagnostic.c_str(); return reject();
        }
        if(nativePublication && !makeImpostorModernSourceNativeInputs(static_cast<ID3D12Device*>(mD3D12Device),
            nativeDefaults,nativePublication,candidate.nativeInputs)) {
            stage="source-native-default-publication-device-or-generation";return reject();
        }
        candidate.hasPbr=true;
    }
    if(sunShadow)
    {
        stage="same-frame-native-shadow-caster-source";
        if(!nativeImpostorSourceShadowReady(frame)) return reject();
        auto& shadowFrame=nativeImpostorShadowFrameCapture();
        if(shadowFrame.frame!=frame || !shadowFrame.casters)
        {
            const auto* source=firedodo_directional_shadow_capture::peek(frame);
            if(!source) return reject();
            stage="source-shadow-bank-freeze-or-byte-budget";
            std::uint64_t bytes=0;
            if(!impostorDirectionalShadowSourceBytes(*source,bytes) ||
               bytes>capture->remainingShadowSourceBytes() ||
               !ImpostorDirectionalShadowBankLease::freeze(*source,shadowFrame.shadowBankLease)) return reject();
            // One private immutable deep copy is shared by the observer,
            // collector and atlas. The main-scene packet remains available
            // for its own one-use take; no pending GL source alias escapes.
            shadowFrame.casters=shadowFrame.shadowBankLease.sharedSnapshot();
            shadowFrame.frame=frame;
        }
        std::array<std::uint32_t,4> names{};
        for(unsigned cascade=0;cascade<4;++cascade)
        {
            auto* target=gPipeline.getSunShadowTarget(cascade);
            const auto extent=shadowFrame.casters->parameters().cascadeExtent[cascade];
            if(!target || !target->isComplete() || !target->getDepth() ||
               target->getWidth()!=extent.width || target->getHeight()!=extent.height) return reject();
            names[cascade]=target->getDepth();
        }
        ImpostorContactDepthProof contactProof;
        const bool hasContactProof=currentImpostorContactDepthProof(contactProof);
        if(hasContactProof && (contactProof.frame!=frame || contactProof.program!=shader.mProgramObject ||
           contactProof.pass!=invocation)) { stage="source-contact-depth-proof-frame-program-or-invocation"; return reject(); }
        if(!captureImpostorSourceShadowParameters(api,shader.mProgramObject,
            shadowFrame.casters->parameters(),names,candidate.shadowParameters,
            candidate.shadowScreenResolution,diagnostic,gGLManager.mHasAnisotropic,
            &candidate.contact,hasContactProof?&contactProof:nullptr))
        {
            stage=diagnostic.c_str(); return reject();
        }
        candidate.directionalShadowPermutation=true;
        candidate.shadowCasters=shadowFrame.casters;
        candidate.shadowBankLease=shadowFrame.shadowBankLease;
    }
    stage="owned-input-validation";
    if(!candidate.valid(frame)) return reject();
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorPostInputs PASS frame=" << frame
        << " sunShadowPermutation=" << sunShadow
        << " shadowCasterDraws=" << (candidate.shadowCasters?candidate.shadowCasters->draws().size():0)
        << " shadowBankBytes=" << candidate.shadowBankLease.logicalBytes()
        << " shadowBankOwnership=sealed-shared-once shadowBankCopies=1"
        << " classicMode=" << candidate.lighting.classicMode
        << " defaultProbeOwned=" << (candidate.hasPbr && candidate.pbr.probesEnabled) << " spatialProbeOwned=" << candidate.hasSpatialProbes
        << " nativeDefaultProbe=" << candidate.nativeInputs.valid()
        << " defaultProbeImageImports=" << (candidate.nativeInputs.valid()?0:(candidate.pbr.probesEnabled?2:0))
        << " nativeDefaultGeneration=" << (candidate.nativeInputs.valid()?candidate.nativeInputs.publication()->generation:0)
        << " class2CpuSky=" << candidate.pbr.class2CpuSky
        << " sourceProbeLevel=" << (candidate.hasSpatialProbes?candidate.spatial.probeLevel():0)
        << " contactShadows=" << candidate.contact.enabled
        << " contactDepth=" << (candidate.contact.enabled?"native-atlas-per-invocation-copy":"inactive")
        << " contactDepthImageImports=0"
        << " shadowScreen=" << candidate.shadowScreenResolution[0] << 'x' << candidate.shadowScreenResolution[1]
        << " shadowProducer=atlas-same-list glShadowDepthReads=0 shadowProducerWaits=0" << LL_ENDL;
    output=std::move(candidate); return true;
#else
    (void)shader; (void)capture; (void)invocation;
    return reject();
#endif
}

void FiredodoRenderBridge::noteNativeImpostorGeneration(const LLUUID& id,const void* lifetime)
{
    if(id.isNull() || !lifetime) return;
    if(!mNativeImpostorRegistry)
    {
        mNativeImpostorRegistry.reset(new(std::nothrow) firedodo_native::NativeImpostorRegistry());
        if(!mNativeImpostorRegistry) return; // ordinary GL generation continues on allocation failure
    }
    const auto uuid=nativeImpostorUuid(id);
    const auto cookie=reinterpret_cast<std::uintptr_t>(lifetime);
    auto observed=mNativeImpostorRegistry->observe(uuid,cookie);
    if(observed.status==firedodo_native::ImpostorRegistryStatus::Observed)
        observed=mNativeImpostorRegistry->dirty(uuid,cookie);
    if(!observed.accepted())
    {
        // Exhaustion/capacity failure cannot leave an older publication usable.
        resetNativeImpostors();
        return;
    }
    if(observed.hasRetired)
        revokeNativeImpostor(mNativeImpostorCache,observed.retired,nativeImpostorStamp(observed.current));
}

void FiredodoRenderBridge::forgetNativeImpostor(const LLUUID& id,const void* lifetime)
{
    if(mNativeImpostorContinuous)
        mNativeImpostorContinuous->forget(nativeImpostorUuid(id),reinterpret_cast<std::uintptr_t>(lifetime));
    if(mNativeImpostorGeometryRoute)
        mNativeImpostorGeometryRoute->forget(nativeImpostorUuid(id),reinterpret_cast<std::uintptr_t>(lifetime));
    const auto* warm=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    if(warm && warm->id==id && warm->lifetime==lifetime)
        cancelNativeImpostorWorldPreparation("world-warm-avatar-removed",true);
    if(!mNativeImpostorRegistry || !lifetime) return;
    const auto removed=mNativeImpostorRegistry->erase(nativeImpostorUuid(id),
        reinterpret_cast<std::uintptr_t>(lifetime));
    if(removed.hasRetired)
        revokeNativeImpostor(mNativeImpostorCache,removed.retired,nativeImpostorStamp(removed.retired));
}

void FiredodoRenderBridge::resetNativeImpostors()
{
    if(mNativeImpostorGeometryRoute) mNativeImpostorGeometryRoute->reset();
    mNativeImpostorGeometryFrame=0;
    if(mNativeImpostorContinuous) mNativeImpostorContinuous->reset();
    mNativeImpostorContinuousFrameActive=false;
    mNativeImpostorContinuousFrame=0;
    cancelNativeImpostorWorldPreparation("world-warm-registry-reset",true);
    if(!mNativeImpostorRegistry) return;
    const auto removed=mNativeImpostorRegistry->reset();
    for(std::size_t i=0;i<removed.count;++i)
        revokeNativeImpostor(mNativeImpostorCache,removed.retired[i],nativeImpostorStamp(removed.retired[i]));
}

bool FiredodoRenderBridge::nativeImpostorTicket(const LLUUID& id,const void* lifetime,
    firedodo_native::ImpostorIdentity& identity,firedodo_native::ImpostorCacheReuseStamp& stamp) const
{
    identity={}; stamp={};
    if(!nativeImpostorSourceEnvironmentLifetime().matches(nativeImpostorSourceEnvironmentPolicy()) ||
        !mNativeImpostorRegistry || !lifetime || mNativeImpostorCacheClosing ||
        !mD3D12Initialized || !mD3D12Device || !mD3D12Queue) return false;
    const auto entry=mNativeImpostorRegistry->find(nativeImpostorUuid(id),
        reinterpret_cast<std::uintptr_t>(lifetime));
    if(!entry.valid()) return false;
    identity={entry.avatar,entry.resource,entry.generation,mNativeImpostorBackendEpoch};
    stamp=nativeImpostorStamp(entry);
    return identity.valid() && stamp.valid();
}

bool FiredodoRenderBridge::submitNativeImpostor(const LLUUID& id,const void* lifetime,
    const firedodo_native::ImpostorGenerationSource& source,
    const firedodo_native::ImpostorCacheReuseStamp& stamp)
{
    firedodo_native::ImpostorIdentity expected;
    firedodo_native::ImpostorCacheReuseStamp desired;
    if(!source.valid() || !nativeImpostorTicket(id,lifetime,expected,desired) ||
        !firedodo_native::sameImpostorIdentity(expected,source.identity) || stamp!=desired) return false;
    if(source.variant==firedodo_native::ImpostorSourceVariant::Mesh) {
        auto* object=gObjectList.findObject(id);auto* avatar=object?object->asAvatar():nullptr;
        FiredodoImpostorMeshAttachmentSet attachments;
        if(!avatar || avatar!=lifetime || !nativeContinuousImpostorAvatar(*avatar) ||
           !nativeImpostorContinuousSourceActive(id,lifetime) ||
           source.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
           !firedodoImpostorMeshAttachmentsPolicy(*avatar,attachments) ||
           source.meshSource.census.nodeCount!=attachments.nodeCount ||
           source.meshSource.census.rootCount!=attachments.rootCount) return false;
    }
    if(source.variant==firedodo_native::ImpostorSourceVariant::Material) {
        auto* object=gObjectList.findObject(id);auto* avatar=object?object->asAvatar():nullptr;
        FiredodoImpostorMaterialAttachmentSet attachments;
        if(!avatar || avatar!=lifetime || !nativeContinuousImpostorAvatar(*avatar) ||
           !nativeImpostorContinuousSourceActive(id,lifetime) || avatar->mImpostor.getNumTextures()!=4 ||
           source.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
           !firedodoImpostorMaterialAttachmentsPolicy(*avatar,attachments) ||
           source.materialSource.census.nodeCount!=attachments.nodeCount ||
           source.materialSource.census.rootCount!=attachments.rootCount) return false;
    }
    auto* world=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    const bool otherPerFacePrim=world && world->id==id && world->lifetime==lifetime && world->perFacePrimProfile();
    if(otherPerFacePrim) {
        auto* object=gObjectList.findObject(id);auto* avatar=object?object->asAvatar():nullptr;
        const auto raster=firedodo_native::selectImpostorAvatarSourceRaster(source.avatar,source.view);
        if(source.indexedAttachment.enabled() ||
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootRasterAllowed(
               world->explicitOtherPerFacePrimDepth,world->request.preserveDepth(),world->simpleAttachments.count,
               static_cast<std::uint32_t>(raster.mode),raster.viewport) ||
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthBackendAllowed(
               world->ordinaryBackend,mNativeImpostorBackendEpoch,source.identity.backend) ||
           !(world->explicitOtherPerFacePrimMaskPlanar?
               firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimMaskPlanarRasterAllowed(true,
                   nativeImpostorWorldMaskPerFacePrimSourceAllowed(id,lifetime),avatar && avatar->isSelf(),
                   avatar && avatar==lifetime && avatar->isImpostor(),
                   world->request.active() && !world->request.needsSource() &&
                       world->request.sourceFrame()==source.avatar.identity().frame,
                   world->request.preserveDepth(),static_cast<std::uint32_t>(raster.mode),raster.viewport,source.view.width,source.view.height):
               world->explicitOtherPerFacePrimPlanar?
               firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarRasterAllowed(true,
                   nativeImpostorWorldPerFacePrimSourceAllowed(id,lifetime),avatar && avatar->isSelf(),
                   avatar && avatar==lifetime && avatar->isImpostor(),
                   world->request.active() && !world->request.needsSource() &&
                       world->request.sourceFrame()==source.avatar.identity().frame,
                   world->request.preserveDepth(),static_cast<std::uint32_t>(raster.mode),raster.viewport,source.view.width,source.view.height):
               world->explicitOtherPerFacePrimMaskDepth?
               firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimMaskDepthRasterAllowed(true,
                   nativeImpostorWorldMaskPerFacePrimSourceAllowed(id,lifetime),avatar && avatar->isSelf(),
                   avatar && avatar==lifetime && avatar->isImpostor(),
                   world->request.active() && !world->request.needsSource() &&
                       world->request.sourceFrame()==source.avatar.identity().frame,
                   world->request.preserveDepth(),static_cast<std::uint32_t>(raster.mode)):
               firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRasterAllowed(true,
                   nativeImpostorWorldPerFacePrimSourceAllowed(id,lifetime),avatar && avatar->isSelf(),
                   avatar && avatar==lifetime && avatar->isImpostor(),
                   world->request.active() && !world->request.needsSource() &&
                       world->request.sourceFrame()==source.avatar.identity().frame,
                   world->request.preserveDepth(),static_cast<std::uint32_t>(raster.mode))) ||
           !(world->maskPerFacePrimPermission()?nativeBindWorldMaskPrimSource(*world,source):nativeBindWorldPrimSource(*world,source))) {
            world->ordinaryMaterialRejected=true;world->request.cancel("world-per-face-prim-depth-source-binding");
            LL_WARNS("Firedodo") << "NativeImpostorWorldPreparation REJECT reason=world-per-face-prim-depth-source-binding" << LL_ENDL;
            return false;
        }
    }
    if(world && world->id==id && world->lifetime==lifetime && world->planarIndexedCandidate && !source.indexedAttachment.enabled()) return false;
    if(world && world->id==id && world->lifetime==lifetime && world->hasMaskAttachments() && !world->maskPerFacePrimPermission() && !source.indexedAttachment.enabled() &&
       (!world->request.active() || world->request.needsSource() ||
        world->request.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
        !nativeImpostorCurrentAttachmentsMatch(id,lifetime,world->simpleAttachments,world->mixedAttachments()) || !world->bindMaskSource(source))) {
        LL_WARNS("Firedodo") << "NativeImpostorWorldPreparation REJECT reason=world-mask-actual-source-binding" << LL_ENDL;
        return false;
    }
    auto* self=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    const bool perFacePrim=self && self->id==id && self->lifetime==lifetime &&
        self->simpleAttachments.hasPerFacePrimTextures();
    if(perFacePrim) {
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        const auto raster=firedodo_native::selectImpostorAvatarSourceRaster(source.avatar,source.view);
        // Filtered per-face prim evidence covers the viewport-snapped and
        // mirrored depth-only ordinary sources. The same current SELF claim
        // still cannot authorize an indexed packet or a different raster.
        if(source.indexedAttachment.enabled() ||
           source.avatar.identity().frame!=self->request.sourceFrame() ||
           !firedodo_impostor_viewer_detail::impostorExplicitSelfPerFacePrimRasterAllowed(true,
               nativeImpostorSelfPerFacePrimSourceAllowed(id,lifetime),
               avatar && avatar==lifetime && avatar->isSelf(),
               nativeImpostorSelfSceneSourceActive(id,lifetime),static_cast<std::uint32_t>(raster.mode))) {
            self->ordinaryMaterialRejected=true;
            self->request.cancel("self-per-face-prim-requires-current-mode1-or-mode3-ordinary-source");
            LL_WARNS("Firedodo") << "NativeImpostorSelfScene REJECT reason=self-per-face-prim-requires-current-mode1-or-mode3-ordinary-source" << LL_ENDL;
            return false;
        }
    }
    if(source.indexedAttachment.enabled() && world && world->id==id && world->lifetime==lifetime &&
       nativeImpostorWorldIndexedSourceAllowed(id,lifetime)) {
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        if(!avatar || avatar!=lifetime || !nativeBindWorldIndexedSource(*world,*avatar,source)) return false;
    }
    else if(source.indexedAttachment.enabled()) {
        // An indexed source requires its matching explicit SELF or depth-world
        // owner. Unscoped natural cache generation retains its older gate.
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        firedodo_native::ImpostorIndexedAttachmentStream stream;
        if(!self || self->id!=id || self->lifetime!=lifetime || self->indexedSourceBound ||
           !nativeImpostorSelfSceneSourceActive(id,lifetime) || !avatar || avatar!=lifetime || !avatar->isSelf() ||
           source.avatar.identity().frame!=self->request.sourceFrame() ||
           self->mixedAttachments() || self->simpleAttachments.count!=1 || self->simpleAttachments.meshCount()!=1 ||
           !proof.build(*avatar,false,false,true) || !proof.owner(*avatar) || proof.draws.size()!=1 ||
           !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,self->simpleAttachments) ||
           !proof.draws[0].indexed || !proof.matches(proof.draws[0]) ||
           proof.draws[0].alphaMask!=source.indexedAttachment.alphaMask() ||
           !firedodoImpostorAlphaMaskCutoffMatches(proof.draws[0].minimumAlpha,source.indexedAttachment.alphaCutoff()) ||
           !firedodo_impostor_viewer_detail::captureSimpleIndexedAttachmentStream(proof.draws[0],stream) ||
           !firedodo_native::impostorIndexedAttachmentStreamMatchesSource(stream,source.indexedAttachment)) return false;
        self->indexedIdentity=source.identity; self->indexedSourceFrame=source.avatar.identity().frame;
        self->indexedNativeRuns=source.simpleAttachmentNativeRunCount();
        self->indexedPalette=proof.draws[0].palette; self->indexedPaletteIds=proof.draws[0].paletteIds;
        for(unsigned slot=0;slot<2;++slot) self->indexedTextureNames[slot]=self->indexedPalette[slot]->getTexName();
        self->indexedSourceBound=true;
    }
    if(self && self->id==id && self->lifetime==lifetime && self->mixedAttachments() &&
       (!nativeImpostorSelfMixedSourceAllowed(id,lifetime) || !self->bindMixedSource(source))) {
        LL_WARNS("Firedodo") << "NativeImpostorSelfScene REJECT reason=self-mixed-actual-source-binding" << LL_ENDL;
        return false;
    }
    if(self && self->id==id && self->lifetime==lifetime && self->simpleAttachments.count && !source.indexedAttachment.enabled()) {
        std::array<std::uint64_t,8> ids{};
        if(self->ordinaryMaterialRejected || !nativeImpostorSelfSceneSourceActive(id,lifetime) ||
           source.avatar.identity().frame!=self->request.sourceFrame() ||
           source.census.simpleAttachmentDraws!=source.simpleAttachment.draws().size() ||
           !nativeAttachmentMaterialIds(source.simpleAttachment,ids) ||
           !self->ordinaryMaterialMap.bindSourceMaterials(ids,source.census.simpleAttachmentDraws,source.simpleAttachmentAlphaMaskDrawMask)) {
            LL_WARNS("Firedodo") << "NativeImpostorSelfScene REJECT reason=self-diffuse-actual-material-face-binding" << LL_ENDL;
            return false;
        }
    }
    if(!mNativeImpostorCache)
    {
        std::unique_ptr<firedodo_native::NativeImpostorCache> cache(
            new(std::nothrow) firedodo_native::NativeImpostorCache());
        if(!cache) return false;
        if(FAILED(cache->create(static_cast<ID3D12Device*>(mD3D12Device),
            static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch))) return false;
        mNativeImpostorCache=cache.release();
    }
    auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(mNativeImpostorCache);
    // No older image is declared compatible with a new regeneration.
    std::string requestDiagnostic;
    const HRESULT requested=cache->request(source,desired,nullptr,nullptr,&requestDiagnostic);
    if(FAILED(requested)) {
        std::uint64_t avatarBytes=0,shadowBytes=0;
        firedodo_native::impostorCacheSourceBytes(source,avatarBytes);
        firedodo_native::impostorCacheShadowSourceBytes(source,shadowBytes);
        const auto stats=cache->stats();
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorCache REQUEST_FAIL frame=" << source.sourceFrame()
            << " hr=0x" << std::hex << static_cast<unsigned>(requested) << std::dec
            << " avatarSourceReservation=" << avatarBytes << " shadowSourceReservation=" << shadowBytes
            << " pendingShadowProducers=" << stats.pendingShadowProducers
            << " pendingShadowReservation=" << stats.pendingShadowSourceBytes
            << " reason=" << requestDiagnostic << LL_ENDL;
    }
    if(SUCCEEDED(requested)) {
        if(perFacePrim) self->perFacePrimSourceAccepted=true;
        if(otherPerFacePrim) world->perFacePrimSourceAccepted=true;
        mNativeImpostorLastSubmitted={{source.identity.avatar,source.identity.resource,
            source.identity.generation,source.identity.backend}};
        if(world && world->id==id && world->lifetime==lifetime && world->indexedSourceBound && world->observationEnabled) {
            std::string diagnostic;
            world->indexedSourceWitnessSaved=firedodo_native::writeImpostorIndexedAttachmentWitness(
                world->observationDirectory,"source",source,&diagnostic);
            if(!world->indexedSourceWitnessSaved) world->observationDiagnostic="indexed-source-witness: "+diagnostic;
        }
        if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
           test && test->matches(id,lifetime) && nativeImpostorSelfSceneSourceActive(id,lifetime)) {
            firedodo_native::NativeRegressionMetadata metadata;
            metadata.rootCount=test->roots.count; metadata.meshRoots=source.census.simpleAttachmentMeshRoots;
            metadata.rootFaces=test->roots.faces;
            metadata.geometry={source.census.simpleAttachmentDraws,source.simpleAttachment.vertices().size(),
                source.simpleAttachment.indices().size(),source.census.simpleAttachmentMeshDraws,
                source.census.simpleAttachmentMeshVertices,source.census.simpleAttachmentMeshIndices};
            auto event=test->event(firedodo_native::NativeRegressionStage::Source,source.identity,source.avatar.identity().frame,0,metadata);
            const auto& c=source.census;
            event.physical=c.opaqueBodyDraws+c.rigidEyeDraws+c.transparentBodyDraws+c.simpleAttachmentDraws+
                c.postDeferredEyeDraws+c.postDeferredRepeatEyeDraws;
            event.owned=source.avatar.draws().size()+source.census.simpleAttachmentDraws+
                source.avatarPost[0].avatar.states().size()+source.avatarPost[1].avatar.states().size();
            event.complete=source.valid(); event.unsupported=c.unsupportedDraws+c.transparentDraws+c.attachmentDraws;
            event.nativeDepthReady=source.depthCamera.enabled;
            test->observe(event);
        }
        if(!nativeImpostorContinuousSourceActive(id,lifetime))
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorDepthSource SUBMIT frame=" << source.avatar.identity().frame
            << " generation=" << source.identity.generation << " cameraMetadata=" << source.depthCamera.enabled
            << " extent=" << source.view.width << 'x' << source.view.height
            << " nativeGeneration=1 glDepthImageImports=0" << LL_ENDL;
    }
    return SUCCEEDED(requested);
}

bool FiredodoRenderBridge::acquireNativeImpostor(const LLUUID& id,const void* lifetime,
    firedodo_native::NativeImpostorAtlasImage& image)
{
    image={};
    if(!nativeImpostorSourceEnvironmentLifetime().matches(nativeImpostorSourceEnvironmentPolicy()) ||
        !mNativeImpostorRegistry || !mNativeImpostorCache || !lifetime ||
        !mD3D12Initialized || mNativeImpostorCacheClosing) return false;
    const auto entry=mNativeImpostorRegistry->find(nativeImpostorUuid(id),
        reinterpret_cast<std::uintptr_t>(lifetime));
    if(!entry.valid()) return false;
    const auto* warm=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    const firedodo_native::ImpostorIdentity current{entry.avatar,entry.resource,entry.generation,mNativeImpostorBackendEpoch};
    const bool ownedPerFace=warm && warm->id==id && warm->lifetime==lifetime && warm->perFacePrimProfile();
    const auto perFaceImageMatches=[&](const firedodo_native::NativeImpostorAtlasImage& candidate) {
        return ownedPerFace && warm->request.activeRenderFrame(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime)) &&
            warm->perFacePrimRequestMatches() &&
            warm->ordinaryBackend==mNativeImpostorBackendEpoch &&
            firedodo_native::sameImpostorIdentity(current,warm->request.identity()) &&
            firedodo_native::sameImpostorIdentity(current,candidate.identity()) &&
            candidate.sourceFrame()==warm->request.sourceFrame() && warm->ordinaryRasterMatches(candidate) &&
            nativeOrdinaryAttachmentMaterialsCurrent(*warm,candidate) &&
            firedodo_native::sameImpostorWorldObservationKey(warm->attachmentSourceKey,warm->exclusionKey(candidate)) &&
            nativeImpostorCurrentAttachmentsMatch(id,lifetime,warm->simpleAttachments,false,false,false,
                warm->simplePerFacePrimPermission(),warm->maskPerFacePrimPermission());
    };
    if(warm && warm->id==id && warm->lifetime==lifetime &&
       warm->request.activeRenderFrame(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime)) &&
       warm->readyImage.valid() && firedodo_native::sameImpostorIdentity(current,warm->request.identity())) {
#if !LL_WINDOWS
        if(ownedPerFace && (!perFaceImageMatches(warm->readyImage) || !nativeWorldObservedAttachmentsCurrent(*warm)))
            return false;
#else
        if(ownedPerFace)
            return false;
#endif
        image=warm->readyImage; return true;
    }
    auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(mNativeImpostorCache);
    if(cache->acquire(entry.avatar,entry.resource,nativeImpostorStamp(entry),image)!=S_OK) return false;
    // Mesh-zero alone also describes older shared-texture prims. Scope only
    // an owned target or current strict per-face eligibility; do not change
    // those older default sources or the existing SELF request path.
    auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
    FiredodoImpostorSimpleAttachmentRoots perFaceRoots;
    const bool currentPerFace=avatar && avatar==lifetime && !avatar->isSelf() && avatar->isImpostor() &&
        (firedodoImpostorSimpleAttachmentsPolicy(*avatar,perFaceRoots,nullptr,false,false,false,true) ||
         firedodoImpostorSimpleAttachmentsPolicy(*avatar,perFaceRoots,nullptr,false,false,false,false,true));
    if(!image.isMeshSource() && !image.preservesPbrMaterials() && (ownedPerFace || currentPerFace) && !perFaceImageMatches(image)) { image={}; return false; }
    if(image.indexedAttachment().enabled()) {
        const auto* self=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        const auto& actual=image.identity();
        const bool scopedWorld=warm && warm->id==id && warm->lifetime==lifetime && warm->indexedSourceBound &&
            warm->request.active() && warm->indexedAllowed() && warm->attachmentSourceKey.valid() &&
            warm->attachmentSourceKey.preserveDepth==warm->request.preserveDepth() &&
            warm->attachmentSourceKey.planarWorldIndexed==!warm->request.preserveDepth() && warm->attachmentSourceKey.identity==
                firedodo_native::NativeRegressionIdentity{actual.avatar,actual.resource,actual.generation,actual.backend} &&
            warm->attachmentSourceKey.sourceFrame==image.sourceFrame();
        const bool scopedSelf=self && self->id==id && self->lifetime==lifetime && self->indexedSourceBound &&
            self->request.active() && self->indexedImageMatches(image);
        if(!scopedWorld && !scopedSelf) { image={}; return false; }
    }
    return true;
}

bool FiredodoRenderBridge::beginNativeImpostorWorldDepthSceneRequest() noexcept
{
    try {
        const auto reject=[&](const char* reason) {
            LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorWorldDepthScene FAIL stage=arm reason=" << reason << LL_ENDL;
            LLSD message;
            message["MESSAGE"]="Firedodo native world-depth preview could not be armed. Diagnostic details are saved in Firestorm.log.";
            LLNotificationsUtil::add("SystemMessage",message);
            return false;
        };
        if(mNativeImpostorWorldDepthDiscoveryFrame || mNativeImpostorWorldPreparation ||
           mNativeImpostorSelfSceneRequest || mNativeTerrainSkyPresentationArmed || mNativeTerrainSkyScene)
            return reject("world-depth-prior-request-or-scene-pending");
        if(gSavedSettings.getBOOL("RenderExperimentalD3D12NativeImpostorSelfScenePresentOnce") ||
           gSavedSettings.getBOOL("RenderExperimentalD3D12NativeImpostorSelfDepthScenePresentOnce"))
            return reject("world-depth-conflicting-self-command");
        if(!initD3D12Backend()) return reject("world-depth-backend-unavailable");
        mNativeImpostorWorldDepthDiscoveryFrame=LLFrameTimer::getFrameCount();
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",true);
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorWorldDepthScene ARMED frame="
            << mNativeImpostorWorldDepthDiscoveryFrame
            << " maxTargets=1 freshSourceRequired=1 classificationOverride=0 GLAtlasUploads=0" << LL_ENDL;
        return true;
    }
    catch(...) { cancelNativeImpostorWorldPreparation("world-depth-arm-exception",true); return false; }
}
bool FiredodoRenderBridge::nativeImpostorWorldDepthSceneWantsTarget() const noexcept
{
    return mNativeImpostorWorldDepthDiscoveryFrame &&
        mNativeImpostorWorldDepthDiscoveryFrame==static_cast<U64>(LLFrameTimer::getFrameCount()) &&
        mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesTree &&
        mNativeTerrainSkyPresentationIncludesGrass && mNativeTerrainSkyPresentationIncludesWater;
}
bool FiredodoRenderBridge::nativeImpostorWorldPlanarPrimSceneWantsTarget(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        if(mNativeImpostorWorldDepthDiscoveryFrame || mNativeImpostorWorldPreparation || mNativeImpostorSelfSceneRequest ||
           !nativeImpostorWorldViewScope() || !mNativeTerrainSkyPresentationArmed ||
           !mNativeTerrainSkyPresentationIncludesTree || !mNativeTerrainSkyPresentationIncludesGrass ||
           !mNativeTerrainSkyPresentationIncludesWater || !mNativeImpostorMainCapture ||
           mNativeImpostorMainCapture->stats().unsupported) return false;
        // This remains an executed-draw preview choice. Natural source
        // generation has no permission, and a warm image cannot skip it.
        auto* avatar=nativeImpostorWorldAvatar(id,lifetime,nullptr,true);
        FiredodoImpostorSimpleAttachmentRoots roots;
        return avatar && firedodoImpostorSimpleAttachmentsPolicy(*avatar,roots,nullptr,false,false,false,true) && roots.count==1;
    } catch(...) { return false; }
}
bool FiredodoRenderBridge::nativeImpostorWorldSceneDepthOverride(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner || owner->id!=id || owner->lifetime!=lifetime || !owner->readyImage.valid() ||
           !owner->readyImage.depth() || !owner->readyImage.depthCamera().enabled) return false;
        firedodo_native::ImpostorIdentity current; firedodo_native::ImpostorCacheReuseStamp stamp;
        return nativeImpostorTicket(id,lifetime,current,stamp) &&
            owner->request.depthRenderFrame(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime),current) &&
            firedodo_native::sameImpostorIdentity(current,owner->readyImage.identity()) &&
            owner->readyImage.sourceFrame()==owner->request.sourceFrame();
    }
    catch(...) { return false; }
}
bool FiredodoRenderBridge::requestNativeImpostorWorldPreparation(const LLUUID& id,const void* lifetime) noexcept
{
    try {
        // Admission is part of an explicit executed-draw diagnostic only.
        // Preserve a named refusal rather than reporting every policy as a
        // missing cache: hidden attachments and modern lighting need different
        // test setup, while ownership/scope failures require a code fix.
        const auto reject=[&](const char* reason) {
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorWorldPreparation REJECT frame="
                << LLFrameTimer::getFrameCount() << " reason=" << reason << LL_ENDL;
            return false;
        };
        if(mNativeImpostorWorldPreparation) return reject("world-warm-request-already-owned");
        if(mNativeImpostorSelfSceneRequest) return reject("world-warm-self-request-pending");
        if(!nativeImpostorWorldViewScope()) return reject("world-warm-not-main-world-scope");
        if(!mNativeTerrainSkyPresentationArmed || !mNativeTerrainSkyPresentationIncludesTree ||
           !mNativeTerrainSkyPresentationIncludesGrass || !mNativeTerrainSkyPresentationIncludesWater)
            return reject("world-warm-not-complete-scene-request");
        if(!mNativeImpostorMainCapture || mNativeImpostorMainCapture->stats().unsupported)
            return reject("world-warm-main-census-not-eligible");
        if(!mD3D12Initialized || mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested)
            return reject("world-warm-backend-not-available");
        const bool preserveDepth=nativeImpostorWorldDepthSceneWantsTarget();
        const char* avatarReason=nullptr;
        auto* preparedAvatar=nativeImpostorWorldAvatar(id,lifetime,&avatarReason);
        bool explicitOtherPerFacePrimDepth=false,explicitOtherPerFacePrimMaskDepth=false,explicitOtherPerFacePrimPlanar=false,
            explicitOtherPerFacePrimMaskPlanar=false;
        if(!preparedAvatar && preserveDepth) {
            preparedAvatar=nativeImpostorWorldAvatar(id,lifetime,&avatarReason,true);
            explicitOtherPerFacePrimDepth=preparedAvatar!=nullptr;
            if(!preparedAvatar) {
                preparedAvatar=nativeImpostorWorldAvatar(id,lifetime,&avatarReason,false,true);
                explicitOtherPerFacePrimMaskDepth=preparedAvatar!=nullptr;
            }
        }
        if(!preparedAvatar && !preserveDepth) {
            preparedAvatar=nativeImpostorWorldAvatar(id,lifetime,&avatarReason,true);
            explicitOtherPerFacePrimPlanar=preparedAvatar!=nullptr;
            if(!preparedAvatar) {
                preparedAvatar=nativeImpostorWorldAvatar(id,lifetime,&avatarReason,false,true);
                explicitOtherPerFacePrimMaskPlanar=preparedAvatar!=nullptr;
            }
        }
        if(!preparedAvatar) return reject(avatarReason);
        const auto sky=LLEnvironment::instance().getCurrentSky();
        if(!sky) return reject("world-warm-sky-unavailable");
#if !LL_WINDOWS
        if(const char* reason=nativeImpostorSourcePolicyFailure()) return reject(reason);
#else
        return reject("impostor-source-gl-unavailable");
#endif
        const auto frame=static_cast<U64>(LLFrameTimer::getFrameCount());
        firedodo_native::ImpostorIdentity identity;
        firedodo_native::ImpostorCacheReuseStamp stamp;
        firedodo_native::Id sourceFrame=0;
        const bool ticket=nativeImpostorTicket(id,lifetime,identity,stamp);
        const auto* cache=static_cast<const firedodo_native::NativeImpostorCache*>(mNativeImpostorCache);
        // A pending generation has no viewer-side mesh asset/LOD stamp. Mesh
        // roots therefore require a fresh source after freezing the current
        // stamp, as explicit depth requests already do for their source camera.
        auto owner=std::make_unique<NativeImpostorWorldPreparationOwner>();
        owner->explicitOtherPerFacePrimDepth=explicitOtherPerFacePrimDepth;
        owner->explicitOtherPerFacePrimMaskDepth=explicitOtherPerFacePrimMaskDepth;
        owner->explicitOtherPerFacePrimPlanar=explicitOtherPerFacePrimPlanar;
        owner->explicitOtherPerFacePrimMaskPlanar=explicitOtherPerFacePrimMaskPlanar;
        owner->ordinaryBackend=owner->perFacePrimProfile()?mNativeImpostorBackendEpoch:0;
        if(!firedodoImpostorSimpleAttachmentsPolicy(*preparedAvatar,owner->simpleAttachments,&avatarReason,
            !owner->perFacePrimProfile(),false,false,owner->simplePerFacePrimPermission(),owner->maskPerFacePrimPermission())) return reject(avatarReason);
        if(owner->perFacePrimProfile() &&
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootsAllowed(
               owner->explicitOtherPerFacePrimDepth,preserveDepth,owner->simpleAttachments.count))
            return reject("world-per-face-prim-root-count-requires-depth-owner");
        if(owner->perFacePrimProfile() && !owner->ordinaryMaterialMap.configure(
            owner->simpleAttachments.count,owner->simpleAttachments.faces,owner->simpleAttachments.alphaMask))
            return reject("world-per-face-prim-material-map-configuration");
        if(!preserveDepth && owner->simpleAttachments.count==1 && owner->simpleAttachments.meshCount()==1 && !owner->mixedAttachments()) {
            firedodo_impostor_viewer_detail::SimpleAttachmentSetProof indexedProof;
            owner->planarIndexedCandidate=indexedProof.build(*preparedAvatar,false,false,false,true) &&
                indexedProof.owner(*preparedAvatar) && indexedProof.draws.size()==1 && indexedProof.draws[0].indexed &&
                sameFiredodoImpostorSimpleAttachmentRoots(indexedProof.roots,owner->simpleAttachments);
        }
        if(owner->hasMaskAttachments()) {
            const bool configured=owner->mixedAttachments()?
                owner->attachmentSourceTape.configureMixed(owner->simpleAttachments.faces,owner->simpleAttachments.alphaMask):
                owner->attachmentSourceTape.configure(owner->simpleAttachments.count,owner->simpleAttachments.faces);
            if(!configured) return reject("world-warm-alpha-mask-source-ownership-configuration");
        }
        const bool freshSourceRequired=preserveDepth || owner->simpleAttachments.meshCount()!=0 || owner->perFacePrimProfile();
        const bool pending=!freshSourceRequired && ticket && cache && cache->pendingSource(identity,stamp,&sourceFrame);
        if(!firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarFreshRequestAllowed(
            owner->perFacePrimPlanar(),preserveDepth,pending,sourceFrame)) return reject("world-planar-prim-requires-fresh-source");
        owner->id=id; owner->lifetime=lifetime; owner->discoverFrame=frame; owner->modern=nativeImpostorModernSource();
        owner->sourceEnvironment=nativeImpostorSourceEnvironmentPolicy();
        owner->probeLevel=owner->modern?owner->sourceEnvironment.probeLevel:0;
        if(!owner->request.arm(frame,mNativeImpostorBackendEpoch,reinterpret_cast<std::uintptr_t>(lifetime),
            GetTickCount64(),pending?identity:firedodo_native::ImpostorIdentity{},pending?sourceFrame:0,preserveDepth))
            return reject(owner->request.diagnostic());
        if(owner->perFacePrimProfile() && (!owner->perFacePrimRequestMatches() ||
           (owner->perFacePrimPlanar() && (!freshSourceRequired || pending || !owner->request.needsSource()))))
            return reject("world-per-face-prim-request-profile-or-freshness");
        // Bounded diagnostics apply to the fresh depth target or an admitted
        // planar mask/indexed profile. Legacy opaque planar rendering is unchanged.
        // Normal world rendering and other attachment configurations are unchanged.
        try {
        if((preserveDepth || owner->hasMaskAttachments() || owner->planarIndexedCandidate || owner->perFacePrimProfile()) &&
           ((owner->simpleAttachments.count==1 && owner->simpleAttachments.meshCount()==1) || owner->perFacePrimProfile() ||
           owner->twoMaskRoots() || owner->mixedAttachments()) && gDirUtilp) {
            owner->observationDirectory=gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
                "firedodo-world-source-observation-"+LLUUID::generateNewID().asString());
            owner->observationEnabled=LLFile::mkdir(owner->observationDirectory)==0;
            if(owner->observationEnabled) owner->publishObservation();
            else LL_WARNS("Firedodo") << "NativeImpostorWorldSourceObservation unavailable stage=directory" << LL_ENDL;
        }
        } catch(...) {
            owner->observationEnabled=false;
            LL_WARNS("Firedodo") << "NativeImpostorWorldSourceObservation unavailable stage=setup-exception" << LL_ENDL;
        }
        mNativeImpostorWorldPreparation=owner.release();
        mNativeImpostorWorldDepthDiscoveryFrame=0;
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorWorldPreparation ARMED frame=" << frame
            << " adoptedPending=" << pending << " sourceFrame=" << sourceFrame
            << " preserveDepth=" << preserveDepth << " freshSourceRequired=" << freshSourceRequired
            << " simpleAttachmentRoots=" << static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation)->simpleAttachments.count
            << " simpleAttachmentMeshRoots=" << static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation)->simpleAttachments.meshCount()
            << " maxTargets=1 maxSourceAttempts=1 maxSceneRetries=1 maxFrames=120 maxMilliseconds=10000"
            << " GLAtlasUploads=0 atlasProducerWaits=0" << LL_ENDL;
        return true;
    }
    catch(...) { cancelNativeImpostorWorldPreparation("world-warm-arm-exception"); return false; }
}
bool FiredodoRenderBridge::nativeImpostorWorldPreparationNeedsSource() const noexcept
{
    const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    return owner && owner->deferred && owner->request.needsSource();
}
bool FiredodoRenderBridge::holdNativeImpostorWorldPreparationGeneration(const LLUUID& id,const void* lifetime) const noexcept
{
    const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    return owner && owner->id==id && owner->lifetime==lifetime && owner->request.active() &&
        !owner->request.needsSource() && !owner->mainCaptured;
}
void FiredodoRenderBridge::captureNativeImpostorWorldPreparationSource() noexcept
{
    try {
        auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner || !owner->deferred || !owner->request.needsSource()) return;
        const char* avatarReason=nullptr;
        auto* avatar=nativeImpostorWorldAvatar(owner->id,owner->lifetime,&avatarReason,owner->simplePerFacePrimPermission(),owner->maskPerFacePrimPermission());
        if(!avatar) { cancelNativeImpostorWorldPreparation(avatarReason,true); return; }
        if(!nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,&avatarReason,owner->mixedAttachments(),false,false,
            owner->simplePerFacePrimPermission(),owner->maskPerFacePrimPermission())) {
            cancelNativeImpostorWorldPreparation(avatarReason,true); return;
        }
        if(!nativeImpostorWorldViewScope()) {
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorWorldPreparation SOURCE_SCOPE_REJECT frame="
                << LLFrameTimer::getFrameCount() << " cameraID=" << LLViewerCamera::sCurCameraID
                << " shadow=" << LLPipeline::sShadowRender << " impostor=" << LLPipeline::sImpostorRender
                << " reflection=" << LLPipeline::sReflectionRender << LL_ENDL;
            cancelNativeImpostorWorldPreparation("world-warm-source-not-main-world-scope",true); return;
        }
        if(!nativeImpostorCaptureContext()) {
            cancelNativeImpostorWorldPreparation("world-warm-source-collector-not-armed",true); return;
        }
        const auto frame=static_cast<U64>(LLFrameTimer::getFrameCount());
        if(!owner->request.claimSource(frame,GetTickCount64())) {
            cancelNativeImpostorWorldPreparation(owner->request.diagnostic(),true); return;
        }
        mNativeImpostorLastSubmitted={};
        gPipeline.generateImpostor(avatar); // exactly the existing ordinary source route
        // Registry exhaustion/reset during generation may cancel this owner.
        if(mNativeImpostorWorldPreparation!=owner) return;
        firedodo_native::ImpostorIdentity identity;
        firedodo_native::ImpostorCacheReuseStamp stamp;
        const bool submitted=nativeImpostorTicket(owner->id,owner->lifetime,identity,stamp) &&
            mNativeImpostorLastSubmitted==std::array<U64,4>{{identity.avatar,identity.resource,identity.generation,identity.backend}};
        if(!owner->request.submitted(frame,reinterpret_cast<std::uintptr_t>(avatar),identity,submitted)) {
            cancelNativeImpostorWorldPreparation(owner->request.diagnostic(),true); return;
        }
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorWorldPreparation WAIT sourceFrame=" << frame
            << " generation=" << identity.generation << " preserveDepth=" << owner->request.preserveDepth()
            << " sourceAttempts=1 atlasProducerWaits=0" << LL_ENDL;
    }
    catch(...) { cancelNativeImpostorWorldPreparation("world-warm-source-exception",true); }
}
void FiredodoRenderBridge::pollNativeImpostorWorldPreparation() noexcept
{
    try {
        auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner) {
            if(mNativeImpostorWorldDepthDiscoveryFrame &&
               mNativeImpostorWorldDepthDiscoveryFrame!=static_cast<U64>(LLFrameTimer::getFrameCount()))
                cancelNativeImpostorWorldPreparation("world-depth-no-executed-natural-target",true);
            return;
        }
        if(owner->mainCaptured) {
            if(!owner->observationNotified) owner->publishObservation(true,"world-depth-source-observation-incomplete");
            owner->request.consumed(); delete owner; mNativeImpostorWorldPreparation=nullptr; return;
        }
        auto* avatar=nativeImpostorWorldAvatar(owner->id,owner->lifetime,nullptr,owner->simplePerFacePrimPermission(),owner->maskPerFacePrimPermission());
        if(!owner->deferred || !avatar) {
            cancelNativeImpostorWorldPreparation("world-warm-avatar-or-initial-census-changed",true); return;
        }
        const char* attachmentReason=nullptr;
        if(!nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,&attachmentReason,owner->mixedAttachments(),false,false,
            owner->simplePerFacePrimPermission(),owner->maskPerFacePrimPermission())) {
            cancelNativeImpostorWorldPreparation(attachmentReason,true); return;
        }
        const auto sky=LLEnvironment::instance().getCurrentSky();
        if(!sky || nativeImpostorModernSource()!=owner->modern) {
            cancelNativeImpostorWorldPreparation("world-warm-lighting-mode-changed",true); return;
        }
        if(owner->sourceEnvironment!=nativeImpostorSourceEnvironmentPolicy()) {
            cancelNativeImpostorWorldPreparation("world-warm-source-provider-changed",true);return;
        }
#if !LL_WINDOWS
        if(const char* reason=nativeImpostorSourcePolicyFailure()) {
            cancelNativeImpostorWorldPreparation(reason,true); return;
        }
#else
        cancelNativeImpostorWorldPreparation("impostor-source-gl-unavailable",true); return;
#endif
        if(owner->sourceEnvironment.probesEnabled && owner->modern && LLPipeline::sReflectionProbeLevel!=owner->probeLevel) {
            cancelNativeImpostorWorldPreparation("world-warm-source-probe-level-changed",true); return;
        }
        firedodo_native::ImpostorIdentity identity;
        firedodo_native::ImpostorCacheReuseStamp stamp;
        nativeImpostorTicket(owner->id,owner->lifetime,identity,stamp);
        firedodo_native::NativeImpostorAtlasImage image;
        // Producer retirement precedes READY. Main-facing acquisition
        // requires that exact READY frame and cannot consume this waiting lease.
        auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(mNativeImpostorCache);
        const bool acquired=owner->perFacePrimProfile() && !owner->readyImage.valid()?
            (cache && identity.valid() && cache->acquire(identity.avatar,identity.resource,stamp,image)==S_OK):
            acquireNativeImpostor(owner->id,owner->lifetime,image);
        const bool ready=acquired &&
            firedodo_native::sameImpostorIdentity(image.identity(),identity) &&
            image.sourceFrame()==owner->request.sourceFrame();
        if(owner->perFacePrimProfile() && (owner->ordinaryMaterialRejected ||
           owner->ordinaryBackend!=mNativeImpostorBackendEpoch ||
           (ready && (!owner->ordinaryRasterMatches(image) || !nativeOrdinaryAttachmentMaterialsCurrent(*owner,image))))) {
            cancelNativeImpostorWorldPreparation("world-per-face-prim-retired-material-binding",true);return;
        }
        if(ready && image.indexedAttachment().enabled()!=owner->indexedSourceBound) {
            cancelNativeImpostorWorldPreparation("world-indexed-source-profile-retirement-mismatch",true); return;
        }
        const auto outcome=owner->request.poll(LLFrameTimer::getFrameCount(),mNativeImpostorBackendEpoch,
            reinterpret_cast<std::uintptr_t>(owner->lifetime),identity,ready,GetTickCount64());
        if(outcome==firedodo_native::ImpostorWorldWarmPoll::Failed) {
            cancelNativeImpostorWorldPreparation(owner->request.diagnostic(),true); return;
        }
        if(outcome!=firedodo_native::ImpostorWorldWarmPoll::Ready) return;
        if(mNativeTerrainSkyPresentationArmed || mNativeTerrainSkyScene || mNativeImpostorSelfSceneRequest) {
            cancelNativeImpostorWorldPreparation("world-warm-retry-scene-busy",true); return;
        }
        if((owner->request.preserveDepth() || owner->hasMaskAttachments() || owner->indexedSourceBound || owner->perFacePrimProfile()) &&
           (!image.depth() || !image.depthCamera().enabled)) {
            cancelNativeImpostorWorldPreparation("world-depth-native-source-depth-or-camera-unavailable",true); return;
        }
        if(!nativeImpostorAttachmentMeshCensusMatches(owner->simpleAttachments,image)) {
            cancelNativeImpostorWorldPreparation("world-warm-source-mesh-census-mismatch",true); return;
        }
        const auto attachmentDraws=image.simpleAttachmentDrawCount();
        if((!owner->simpleAttachments.count && attachmentDraws) ||
           (owner->simpleAttachments.count && (attachmentDraws<owner->simpleAttachments.count || attachmentDraws>8))) {
            cancelNativeImpostorWorldPreparation("world-warm-source-attachment-census",true); return;
        }
        owner->readyImage=std::move(image);
        if((owner->hasMaskAttachments() || owner->indexedSourceBound || owner->perFacePrimProfile()) &&
           !firedodo_native::sameImpostorWorldObservationKey(owner->attachmentSourceKey,owner->exclusionKey())) {
            cancelNativeImpostorWorldPreparation("world-warm-mask-retired-source-binding-mismatch",true); return;
        }
        if(owner->indexedSourceBound && owner->observationEnabled && !owner->indexedRetiredWitnessSaved) {
            const auto* packet=owner->readyImage.indexedSourcePacket(); std::string diagnostic;
            const auto retired=owner->readyImage.retiredSourceWitness();
            owner->indexedRetiredWitnessSaved=packet && firedodo_native::writeImpostorIndexedAttachmentWitness(
                owner->observationDirectory,"retired",*packet,&diagnostic,&retired);
            if(!owner->indexedRetiredWitnessSaved) owner->observationDiagnostic="indexed-retired-witness: "+diagnostic;
        }
        owner->armExclusion();
#if !LL_WINDOWS
        if(owner->perFacePrimProfile() && !nativeWorldObservedAttachmentsCurrent(*owner)) {
            cancelNativeImpostorWorldPreparation("world-per-face-prim-ready-current-material-binding",true);return;
        }
#else
        if(owner->perFacePrimProfile()) {
            cancelNativeImpostorWorldPreparation("world-per-face-prim-ready-current-material-binding",true);return;
        }
#endif
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",true);
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorWorldPreparation READY frame=" << owner->request.readyFrame()
            << " sourceFrame=" << owner->request.sourceFrame() << " generation=" << identity.generation
            << " simpleAttachmentRoots=" << owner->simpleAttachments.count
            << " simpleAttachmentDraws=" << attachmentDraws
            << " simpleAttachmentMeshRoots=" << owner->readyImage.simpleAttachmentMeshRootCount()
            << " simpleAttachmentMeshDraws=" << owner->readyImage.simpleAttachmentMeshDrawCount()
            << " simpleAttachmentMeshVertices=" << owner->readyImage.simpleAttachmentMeshVertexCount()
            << " simpleAttachmentMeshIndices=" << owner->readyImage.simpleAttachmentMeshIndexCount()
            << " planar=" << !owner->request.preserveDepth() << " preserveDepth=" << owner->request.preserveDepth()
            << " nativeDepthReady=" << (owner->readyImage.depth()!=nullptr)
            << " nativeDefaultProbePostPasses=" << owner->readyImage.nativeDefaultProbePostPasses()
            << " nativeDefaultProbeMaterialPipelines=" << owner->readyImage.nativeDefaultProbeMaterialPipelineCount()
            << " nativeDefaultProbeGeneration0=" << owner->readyImage.nativeDefaultProbeRevision(0).generation
            << " nativeDefaultProbeGeneration1=" << owner->readyImage.nativeDefaultProbeRevision(1).generation
            << " classificationOverride=0 GLAtlasUploads=0 atlasProducerWaits=0" << LL_ENDL;
    }
    catch(...) { cancelNativeImpostorWorldPreparation("world-warm-poll-exception",true); }
}
void FiredodoRenderBridge::cancelNativeImpostorWorldPreparation(const char* reason,bool notify) noexcept
{
    try {
        const bool discovering=mNativeImpostorWorldDepthDiscoveryFrame!=0;
        mNativeImpostorWorldDepthDiscoveryFrame=0;
        auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner && !discovering) return;
        std::array<char,128> diagnostic{};
        const auto* value=reason?reason:"world-warm-cancelled";
        for(std::size_t at=0;at+1<diagnostic.size() && value[at];++at) diagnostic[at]=value[at];
        const bool issued=owner && owner->readyImage.valid(); // coordinator failure may clear readyFrame
        if(owner) {
            owner->request.cancel(diagnostic.data());
            owner->publishObservation(true,diagnostic.data());
            if(!owner->exclusionNotified) owner->publishExclusion(true,diagnostic.data());
        }
        delete owner; mNativeImpostorWorldPreparation=nullptr;
        if(issued || discovering) {
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",false);
            cancelNativeTerrainSkyPresentation(diagnostic.data(),false);
        }
        LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorWorldPreparation FAIL reason=" << diagnostic.data()
            << " atlasProducerWaits=0" << LL_ENDL;
        if(notify) {
            LLSD message;
            message["MESSAGE"]="Firedodo native avatar preparation failed. Diagnostic details are saved in Firestorm.log.";
            LLNotificationsUtil::add("SystemMessage",message);
        }
    }
    catch(...) {}
}

firedodo_native::ImpostorMainCapture* FiredodoRenderBridge::nativeImpostorMainCaptureContext() noexcept
{
#if !LL_WINDOWS
    try
    {
    if(!nativeImpostorWorldViewScope() || !nativeTerrainSkyPresentationIncludesAvatar() || !mD3D12Initialized || !mNativeImpostorBackendEpoch ||
       mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested) return nullptr;
    const U64 frame=LLFrameTimer::getFrameCount();
    if(mNativeImpostorMainCaptureFinishedFrame) return nullptr; // one consumer capture per coordinated request
    if(mNativeImpostorMainCapture)
        return mNativeImpostorMainCapture->frame()==frame && mNativeImpostorMainCapture->active()?mNativeImpostorMainCapture.get():nullptr;
    GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
    if(glGetError()!=GL_NO_ERROR || viewport[0] || viewport[1] || viewport[2]<=0 || viewport[3]<=0 ||
       viewport[2]>4096 || viewport[3]>4096) { cancelNativeTerrainSkyPresentation("impostor-main-viewport"); return nullptr; }
    auto capture=std::make_unique<firedodo_native::ImpostorMainCapture>();
    if(!capture->arm(frame,mNativeImpostorBackendEpoch,viewport[2],viewport[3])) return nullptr;
    mNativeImpostorMainCapture=std::move(capture); return mNativeImpostorMainCapture.get();

    }
    catch(...) { try { cancelNativeTerrainSkyPresentation("impostor-main-context-exception"); } catch(...) {} return nullptr; }
#else
    return nullptr;
#endif
}
void FiredodoRenderBridge::finishNativeImpostorMainCapture() noexcept
{
    try
    {
        if(!nativeImpostorWorldViewScope() || !mNativeImpostorMainCapture) return;
        auto capture=std::move(mNativeImpostorMainCapture);
        const auto frameNumber=capture->frame();
        mNativeImpostorMainCaptureFinishedFrame=frameNumber;
        bool passed=capture->finish(capture->stats().physical),staged=false;
        firedodo_native::ImpostorBillboardFrame frame;
        firedodo_native::TerrainLightingParameters lighting;
        if(passed) passed=capture->take(frame);
        auto* warm=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        const auto& census=capture->stats();
        const bool deferred=!passed && warm && !warm->deferred && warm->discoverFrame==frameNumber &&
            census.missing==1 && !census.unsupported && census.physical==census.owned+1 &&
            capture->diagnostic()=="impostor-main-native-cache-preparing";
        if(deferred) warm->deferred=true;
        if(passed && warm && warm->request.activeRenderFrame(frameNumber,reinterpret_cast<std::uintptr_t>(warm->lifetime)) &&
           (!nativeImpostorCurrentAttachmentsMatch(warm->id,warm->lifetime,warm->simpleAttachments,warm->mixedAttachments(),
                false,false,warm->simplePerFacePrimPermission(),warm->maskPerFacePrimPermission()) ||
#if !LL_WINDOWS
            (warm->perFacePrimProfile() && !nativeWorldObservedAttachmentsCurrent(*warm)))) {
#else
            warm->perFacePrimProfile())) {
#endif
            capture->cancel("world-warm-attachment-changed-before-staging"); passed=false;
        }
        if(passed && warm && warm->request.activeRenderFrame(frameNumber,reinterpret_cast<std::uintptr_t>(warm->lifetime))) {
            const auto requested=std::count_if(frame.draws.begin(),frame.draws.end(),[&](const auto& draw) {
                return firedodo_native::sameImpostorIdentity(draw.identity,warm->request.identity()) &&
                    draw.image.sourceFrame()==warm->request.sourceFrame() &&
                    draw.depthCamera.enabled==warm->request.preserveDepth();
            });
            if(requested!=1) { capture->cancel("world-warm-intended-billboard-not-unique"); passed=false; }
        }
        auto* self=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        if(passed && self && self->overrideFrame==frameNumber &&
           !nativeImpostorCurrentAttachmentsMatch(self->id,self->lifetime,self->simpleAttachments,false,self->mixedAttachments(),
               self->explicitSelfPerFacePrims)) {
            capture->cancel("self-scene-attachment-changed-before-staging"); passed=false;
        }
        if(passed && self && self->overrideFrame==frameNumber && self->simpleAttachments.count &&
           (!self->simpleAttachmentMainReported || self->simpleAttachmentMainFailed ||
            !firedodo_native::validImpostorSimpleAttachmentMainCompletion(self->simpleAttachmentMainTicket,self->simpleAttachmentMainStats) ||
            self->simpleAttachmentMainTicket.mainFrame!=frameNumber ||
            self->simpleAttachmentMainStats.excluded!=self->readyImage.simpleAttachmentDrawCount())) {
            capture->cancel("self-simple-main-exclusion-not-complete"); passed=false;
        }
        if(passed && self && self->overrideFrame==frameNumber)
        {
            const auto requested=std::count_if(frame.draws.begin(),frame.draws.end(),[&](const auto& draw) {
                return firedodo_native::sameImpostorBillboardIdentity(draw.identity,self->request.identity()) &&
                    draw.image.sourceFrame()==self->request.sourceFrame() &&
                    draw.depthCamera.enabled==self->preserveDepth;
            });
            if(requested!=1) { capture->cancel("self-scene-intended-billboard-not-unique"); passed=false; }
        }
        if(passed && !frame.draws.empty())
        {
            passed=captureNativeLightingParameters(lighting) && runNativeImpostorDiagnostic(frame,&lighting);
            staged=passed;
            if(passed && self && self->overrideFrame==frameNumber && self->simpleAttachments.count) {
                auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
                if(!layers || layers->frame!=frameNumber) { passed=false; staged=false; }
                else {
                    layers->simpleAttachmentMainRequired=true;
                    layers->simpleAttachmentMainTicket=self->simpleAttachmentMainTicket;
                    layers->simpleAttachmentMainStats=self->simpleAttachmentMainStats;
                }
            }
        }
        const auto stats=capture->stats();
        if(warm && warm->request.activeRenderFrame(frameNumber,reinterpret_cast<std::uintptr_t>(warm->lifetime))) {
            if(!staged) passed=false;
            warm->mainCaptured=passed && staged;
            if(warm->mainCaptured) LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorWorldPreparation CONSUMED frame="
                << frameNumber << " sourceFrame=" << warm->request.sourceFrame()
                << " simpleAttachmentRoots=" << warm->simpleAttachments.count
                << " simpleAttachmentDraws=" << warm->readyImage.simpleAttachmentDrawCount()
                << " simpleAttachmentMeshRoots=" << warm->readyImage.simpleAttachmentMeshRootCount()
                << " simpleAttachmentMeshDraws=" << warm->readyImage.simpleAttachmentMeshDrawCount()
                << " planar=" << !warm->request.preserveDepth() << " preserveDepth=" << warm->request.preserveDepth() << LL_ENDL;
        }
        if(self && self->overrideFrame==frameNumber)
        {
            if(!staged) passed=false;
            self->mainCaptured=passed && staged;
            if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite); test && test->matches(self->id,self->lifetime)) {
                auto event=test->event(firedodo_native::NativeRegressionStage::Main,self->readyImage.identity(),
                    self->request.sourceFrame(),frameNumber,test->metadata(self->readyImage));
                event.complete=passed && staged && stats.complete; event.physical=stats.physical; event.owned=stats.owned;
                if(!event.complete) {
                    const auto& capturedReason=capture->diagnostic();
                    firedodo_native::setNativeRegressionEventDiagnostic(event,!capturedReason.empty()?capturedReason.c_str():
                        !stats.complete?"impostor-main-capture-incomplete":"impostor-main-staging-incomplete");
                }
                event.missing=stats.missing; event.unsupported=stats.unsupported; event.impostorDraws=frame.draws.size();
                event.depthDraws=std::count_if(frame.draws.begin(),frame.draws.end(),[](const auto& draw){return draw.depthCamera.enabled;});
                const auto* actualLayers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
                if(actualLayers) event.directAvatarDraws=actualLayers->avatarDrawCount(0)+actualLayers->avatarDrawCount(1)+actualLayers->avatarDrawCount(2);
                test->observe(event);
            }
        }
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMainCapture " << (passed?"PASS":(deferred?"DEFER":"FAIL"))
            << " frame=" << frameNumber << " physical=" << stats.physical << " owned=" << stats.owned
            << " missing=" << stats.missing << " unsupported=" << stats.unsupported << " complete=" << stats.complete
            << " staged=" << staged << " selfOverride=" << (self && self->overrideFrame==frameNumber)
            << " preserveDepth=" << ((self && self->preserveDepth) || (warm && warm->request.preserveDepth()))
            << " worldDepth=" << (warm && warm->request.preserveDepth())
            << " GLAtlasUploads=0 atlasProducerWaits=0 reason=" << capture->diagnostic() << LL_ENDL;
        if(!passed) {
            if(!deferred) cancelNativeImpostorWorldPreparation("world-warm-main-capture-or-stage-failed");
            const auto* retry=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
            const bool retryPending=retry && retry->retryEligible();
            cancelNativeTerrainSkyPresentation(deferred?"native-impostor-cache-preparing":"native-impostor-main-capture-or-stage-failed",!deferred && !retryPending);
        }
    }
    catch(...) { try { cancelNativeTerrainSkyPresentation("native-impostor-main-finalization-exception"); } catch(...) {} }
}
void FiredodoRenderBridge::observeNativeImpostorWorldExclusionCollector(unsigned domain,bool begin,bool complete) noexcept
{
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    try {
        if(!nativeWorldExclusionActive(owner)) return;
        owner->exclusion.observeCollector(LLFrameTimer::getFrameCount(),
            static_cast<firedodo_native::ImpostorWorldExclusionCollector>(domain),begin,complete);
    } catch(...) { if(owner && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-collector-exception"; }
}
void FiredodoRenderBridge::observeNativeImpostorWorldAvatarRoute(const LLUUID& id,const void* lifetime,unsigned family,bool natural) noexcept
{
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    try {
        if(!nativeWorldExclusionActive(owner)) return;
        if(id==owner->id && lifetime!=owner->lifetime) { owner->exclusionFailure="world-exclusion-avatar-incarnation-changed"; return; }
        owner->exclusion.noteBodyRoute(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime),
            static_cast<firedodo_native::ImpostorWorldExclusionRoute>(family),natural);
    } catch(...) { if(owner && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-route-exception"; }
}
void FiredodoRenderBridge::observeNativeImpostorWorldAvatarCandidate(const LLUUID& id,const void* lifetime,unsigned family) noexcept
{
    if(family<mNativeImpostorGeometryCandidates.size() && nativeImpostorGeometryOverride(id,lifetime))
        ++mNativeImpostorGeometryCandidates[family];
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    try {
        if(!nativeWorldExclusionActive(owner)) return;
        if(id==owner->id && lifetime!=owner->lifetime) { owner->exclusionFailure="world-exclusion-avatar-incarnation-changed"; return; }
        owner->exclusion.noteNativeAvatarCandidate(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime),
            static_cast<firedodo_native::ImpostorWorldExclusionFamily>(family));
    } catch(...) { if(owner && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-avatar-candidate-exception"; }
}
void FiredodoRenderBridge::observeNativeImpostorWorldAttachmentCull(const LLUUID& id,const void* lifetime,
    const LLViewerObject* root,const void* bridge,bool naturalSuppressed) noexcept
{
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    try {
        if(!nativeWorldExclusionActive(owner)) return;
        if(id==owner->id && lifetime!=owner->lifetime) { owner->exclusionFailure="world-exclusion-cull-avatar-incarnation-changed"; return; }
        owner->exclusion.noteAttachmentCull(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime),
            reinterpret_cast<std::uintptr_t>(root),reinterpret_cast<std::uintptr_t>(bridge),naturalSuppressed);
    } catch(...) { if(owner && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-cull-exception"; }
}
void FiredodoRenderBridge::observeNativeImpostorWorldAttachmentSourceDraw(const LLUUID& id,const void* lifetime,
    const LLDrawInfo& draw,bool alphaMask,float minimumAlpha) noexcept
{
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    if(!owner || owner->id!=id || owner->lifetime!=lifetime || !owner->hasMaskAttachments()) return;
    try {
        const auto reject=[&]() { owner->attachmentSourceRejected=true; };
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        if(owner->attachmentSourceRejected || !owner->request.active() || owner->request.needsSource() ||
           owner->request.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
           owner->attachmentSourceTape.drawCount()>=8 ||
           (owner->maskPerFacePrimPermission() && !nativeImpostorWorldMaskPerFacePrimSourceAllowed(id,lifetime)) ||
           !avatar || avatar!=lifetime || !proof.build(*avatar,owner->mixedAttachments(),false,false,false,false,
               owner->simplePerFacePrimPermission(),owner->maskPerFacePrimPermission()) || !proof.requiresFamily(alphaMask) ||
           !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,owner->simpleAttachments)) { reject(); return; }
        const auto* frozen=proof.find(&draw);
        if(!frozen || !proof.matches(*frozen) ||
           !firedodoImpostorAlphaMaskCutoffMatches(minimumAlpha,frozen->minimumAlpha)) { reject(); return; }
        std::size_t root=0; std::uint32_t faceMask=0;
        if(!nativeWorldMaskDrawOwnership(proof,*frozen,root,faceMask) ||
           !owner->attachmentSourceTape.record(root,faceMask,minimumAlpha,alphaMask)) reject();
    } catch(...) { owner->attachmentSourceRejected=true; }
}
void FiredodoRenderBridge::beginNativeImpostorWorldSimpleAudit(bool alphaMask) noexcept
{
#if !LL_WINDOWS
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    try {
        if(!nativeWorldExclusionActive(owner) || (alphaMask && !owner->hasMaskAttachments())) return;
        const auto domain=alphaMask?firedodo_native::ImpostorWorldExclusionCollector::AlphaMask:
            firedodo_native::ImpostorWorldExclusionCollector::Simple;
        owner->exclusion.observeCollector(LLFrameTimer::getFrameCount(),domain,true);
        auto* object=gObjectList.findObject(owner->id); auto* avatar=object?object->asAvatar():nullptr;
        auto proof=std::make_unique<firedodo_impostor_viewer_detail::SimpleAttachmentSetProof>();
        if(!avatar || avatar!=owner->lifetime || !proof->build(*avatar,owner->mixedAttachments(),false,false,
            owner->indexedSourceBound,false,owner->simplePerFacePrimPermission(),owner->maskPerFacePrimPermission()) || !nativeWorldSimpleProofCurrent(*owner,*proof) ||
           proof->draws.size()!=owner->readyImage.simpleAttachmentDrawCount()) {
            owner->exclusionFailure="world-exclusion-current-simple-root-ranges-unavailable"; return;
        }
        std::size_t faces=0;
        for(const auto& draw:proof->draws) faces+=draw.faces.size();
        if(faces!=owner->exclusion.snapshot().source.metadata.faceCount()) {
            owner->exclusionFailure="world-exclusion-current-simple-face-census-mismatch"; return;
        }
        std::size_t reportedDraws=proof->draws.size(),reportedFaces=faces;
        if(owner->mixedAttachments()) {
            reportedDraws=proof->familyDrawCount(alphaMask); reportedFaces=0;
            for(const auto& draw:proof->draws) if(draw.alphaMask==alphaMask) reportedFaces+=draw.faces.size();
            if(!reportedDraws || !reportedFaces) { owner->exclusionFailure="world-exclusion-mixed-family-proof-empty"; return; }
        }
        if(alphaMask) { owner->exclusionMaskRanges=reportedDraws; owner->exclusionMaskFaces=reportedFaces; }
        else { owner->exclusionSimpleRanges=reportedDraws; owner->exclusionSimpleFaces=reportedFaces; }
        owner->exclusionSimpleProof=std::move(proof);
    } catch(...) { if(owner && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-simple-begin-exception"; }
#else
    (void)alphaMask;
#endif
}
void FiredodoRenderBridge::observeNativeImpostorWorldSimpleCandidate(const LLDrawInfo& draw,bool rigged,bool alphaMask) noexcept
{
#if !LL_WINDOWS
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    try {
        if(!nativeWorldExclusionActive(owner) || (alphaMask && !owner->hasMaskAttachments()) || !owner->exclusionSimpleProof) return;
        if(!nativeWorldSimpleProofCurrent(*owner,*owner->exclusionSimpleProof)) {
            owner->exclusionFailure="world-exclusion-simple-current-ranges-changed"; return;
        }
        bool target=rigged && draw.mAvatar.get()==owner->lifetime;
        for(const auto& expected:owner->exclusionSimpleProof->draws) {
            target|=expected.info==&draw;
            if(expected.buffer==draw.mVertexBuffer.get()) {
                target|=(std::uint64_t(expected.offset)<std::uint64_t(draw.mOffset)+draw.mCount &&
                         std::uint64_t(draw.mOffset)<std::uint64_t(expected.offset)+expected.count) ||
                        (expected.first<=draw.mEnd && draw.mStart<=expected.last);
            }
        }
        if(alphaMask) owner->exclusion.noteMaskCandidate(LLFrameTimer::getFrameCount(),target);
        else owner->exclusion.noteSimpleCandidate(LLFrameTimer::getFrameCount(),target);
    } catch(...) { if(owner && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-simple-candidate-exception"; }
#else
    (void)draw; (void)rigged; (void)alphaMask;
#endif
}
void FiredodoRenderBridge::finishNativeImpostorWorldSimpleAudit(bool complete,bool alphaMask) noexcept
{
#if !LL_WINDOWS
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    try {
        if(!nativeWorldExclusionActive(owner) || (alphaMask && !owner->hasMaskAttachments())) return;
        const bool current=owner->exclusionSimpleProof && nativeWorldSimpleProofCurrent(*owner,*owner->exclusionSimpleProof);
        if(!current && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-simple-completion-unavailable";
        const auto domain=alphaMask?firedodo_native::ImpostorWorldExclusionCollector::AlphaMask:
            firedodo_native::ImpostorWorldExclusionCollector::Simple;
        owner->exclusion.observeCollector(LLFrameTimer::getFrameCount(),domain,
            false,complete && current);
        owner->exclusionSimpleProof.reset();
    } catch(...) { if(owner && !owner->exclusionFailure) owner->exclusionFailure="world-exclusion-simple-finish-exception"; }
#else
    (void)complete; (void)alphaMask;
#endif
}
bool FiredodoRenderBridge::beginNativeImpostorSelfSceneRequest(const LLUUID& id,const void* lifetime,bool preserveDepth) noexcept
{
    const auto rejectRegression=[&](const char* reason) {
        if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite)) test->fail(reason?reason:"regression-self-arm-rejected",true);
        return false;
    };
    try
    {
    checkpointNativeImpostorSourceEnvironment(*this,mNativeImpostorSelfSceneRequest!=nullptr);
    cancelNativeImpostorWorldPreparation("world-warm-superseded-by-self-request");
    if(mNativeImpostorSelfSceneRequest || !lifetime || mNativeTerrainSkyPresentationArmed || mNativeTerrainSkyScene)
    {
        LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorSelfScene FAIL stage=arm reason=prior-request-or-scene-pending" << LL_ENDL;
        return rejectRegression("regression-self-arm-rejected");
    }
    if(!initD3D12Backend()) return rejectRegression("regression-self-arm-rejected");
    auto candidate=std::make_unique<NativeImpostorSelfSceneOwner>(); candidate->id=id; candidate->lifetime=lifetime;
    auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
    if(!avatar || avatar!=lifetime || !avatar->isSelf()) return rejectRegression("regression-self-arm-rejected");
    candidate->explicitSelfPerFacePrims=true;
    const char* attachmentReason=nullptr;
    if(!firedodoImpostorSimpleAttachmentsPolicy(*avatar,candidate->simpleAttachments,&attachmentReason,false,true,
        candidate->explicitSelfPerFacePrims)) {
        LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorSelfScene FAIL stage=arm reason=" << attachmentReason << LL_ENDL;
        return rejectRegression(attachmentReason);
    }
    if(candidate->mixedAttachments() &&
       !candidate->mixedSourceTape.configureMixed(candidate->simpleAttachments.faces,candidate->simpleAttachments.alphaMask))
        return rejectRegression("self-mixed-source-ownership-configuration");
    if(candidate->simpleAttachments.count && !candidate->ordinaryMaterialMap.configure(
        candidate->simpleAttachments.count,candidate->simpleAttachments.faces,candidate->simpleAttachments.alphaMask))
        return rejectRegression("self-diffuse-material-ownership-configuration");
    const auto sky=LLEnvironment::instance().getCurrentSky(); const auto water=LLEnvironment::instance().getCurrentWater();
    if(!sky || !water) return rejectRegression("regression-self-arm-rejected");
    candidate->sky=sky->getSettings(); candidate->water=water->getSettings(); candidate->camera=nativeImpostorSelfCamera();
    candidate->sunShadowPermutation=gDeferredAvatarAlphaProgram.mDefines.find("HAS_SUN_SHADOW")!=gDeferredAvatarAlphaProgram.mDefines.end();
    candidate->contactShadows=candidate->sunShadowPermutation && LLPipeline::RenderRTXContactShadows;
    candidate->preserveDepth=preserveDepth; candidate->modern=nativeImpostorModernSource();
    candidate->sourceEnvironment=nativeImpostorSourceEnvironmentPolicy();
    candidate->probeLevel=candidate->modern?candidate->sourceEnvironment.probeLevel:0;
#if !LL_WINDOWS
    if(const char* reason=nativeImpostorSelfPolicyFailure(*candidate))
    {
        LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorSelfScene FAIL stage=arm reason=" << reason << LL_ENDL;
        return rejectRegression(reason);
    }
#else
    return rejectRegression("impostor-source-gl-unavailable");
#endif
    if(!candidate->request.arm(LLFrameTimer::getFrameCount(),mNativeImpostorBackendEpoch,
        reinterpret_cast<std::uintptr_t>(lifetime),GetTickCount64())) return rejectRegression("regression-self-arm-rejected");
    const bool sunShadow=candidate->sunShadowPermutation;
    const bool contactShadows=candidate->contactShadows;
    const S32 sourceProbeLevel=candidate->modern?candidate->probeLevel:0;
    const auto sourceAttachmentRoots=candidate->simpleAttachments.count;
    const auto sourceMeshRoots=candidate->simpleAttachments.meshCount();
    mNativeImpostorSelfSceneRequest=candidate.release();
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSelfScene ARMED maxSourceAttempts=1 maxFrames=120 maxMilliseconds=10000 GLAtlasUploads=0 sunShadowPermutation="
        << sunShadow << " contactShadows=" << contactShadows << " preserveDepth=" << preserveDepth
        << " sourceProbeLevel=" << sourceProbeLevel << " simpleAttachmentRoots=" << sourceAttachmentRoots
        << " simpleAttachmentMeshRoots=" << sourceMeshRoots << LL_ENDL;
    return true;

    }
    catch(...) { cancelNativeImpostorSelfSceneRequest("self-scene-arm-exception"); return rejectRegression("regression-self-arm-rejected"); }
}
bool FiredodoRenderBridge::nativeImpostorSelfSceneWantsSource() noexcept
{
    try
    {
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    const bool claimed=owner && owner->request.wantsSource(LLFrameTimer::getFrameCount(),GetTickCount64());
    if(claimed) mNativeImpostorLastSubmitted={}; // prior successful source cannot certify this new attempt
    return claimed;

    }
    catch(...) { cancelNativeImpostorSelfSceneRequest("self-scene-source-claim-exception"); return false; }
}
bool FiredodoRenderBridge::nativeImpostorSelfSceneSourceActive(const LLUUID& id,const void* lifetime) const noexcept
{
    const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    return owner && owner->id==id && owner->lifetime==lifetime && owner->request.sourceRequested() &&
        owner->request.sourceFrame()==static_cast<U64>(LLFrameTimer::getFrameCount());
}
bool FiredodoRenderBridge::nativeImpostorSelfPerFacePrimSourceAllowed(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        if(!owner || !owner->explicitSelfPerFacePrims || owner->ordinaryMaterialRejected || !owner->request.active() ||
           !nativeImpostorSelfSceneSourceActive(id,lifetime)) return false;
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        return avatar && avatar==lifetime && avatar->isSelf() &&
            nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,nullptr,false,owner->mixedAttachments(),
                owner->explicitSelfPerFacePrims);
    } catch(...) { return false; }
}
bool FiredodoRenderBridge::nativeImpostorSelfMixedSourceAllowed(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        if(!owner || !owner->mixedAttachments() || !nativeImpostorSelfSceneSourceActive(id,lifetime)) return false;
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        return avatar && avatar==lifetime && avatar->isSelf() &&
            nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,nullptr,false,true);
    } catch(...) { return false; }
}
void FiredodoRenderBridge::observeNativeImpostorSelfAttachmentMaterialSourceDraw(const LLUUID& id,const void* lifetime,
    const LLDrawInfo& draw,bool alphaMask,std::size_t sourceOrdinal,U64 materialId,U32 image) noexcept
{
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    if(!owner || owner->id!=id || owner->lifetime!=lifetime) return;
    try {
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        if(owner->ordinaryMaterialRejected || !nativeImpostorSelfSceneSourceActive(id,lifetime) ||
           !avatar || avatar!=lifetime || !avatar->isSelf() || !image || sourceOrdinal>=owner->ordinaryMaterialImages.size() ||
           owner->ordinaryMaterialImages[sourceOrdinal] || !proof.build(*avatar,false,owner->mixedAttachments(),false,false,
               owner->explicitSelfPerFacePrims) ||
           !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,owner->simpleAttachments)) {
            owner->ordinaryMaterialRejected=true; return;
        }
        const auto* frozen=proof.find(&draw);
        std::size_t root=0; std::uint32_t faces=0;
        if(!frozen || frozen->indexed || frozen->alphaMask!=alphaMask || !proof.matches(*frozen) ||
           !frozen->texture || frozen->texture->getTexName()!=image ||
           !nativeAttachmentMaterialOwnership(proof,*frozen,root,faces) ||
           !owner->ordinaryMaterialMap.record(root,faces,alphaMask,sourceOrdinal,materialId)) {
            owner->ordinaryMaterialRejected=true; return;
        }
        owner->ordinaryMaterialImages[sourceOrdinal]=image;
    } catch(...) { owner->ordinaryMaterialRejected=true; }
}
void FiredodoRenderBridge::observeNativeImpostorSelfAttachmentSourceDraw(const LLUUID& id,const void* lifetime,
    const LLDrawInfo& draw,bool alphaMask,float minimumAlpha) noexcept
{
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    if(!owner || owner->id!=id || owner->lifetime!=lifetime || !owner->mixedAttachments()) return;
    try {
        const auto reject=[&]() { owner->mixedSourceRejected=true; };
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        if(owner->mixedSourceRejected || !nativeImpostorSelfMixedSourceAllowed(id,lifetime) ||
           owner->mixedSourceTape.drawCount()>=8 || !avatar || avatar!=lifetime || !proof.build(*avatar,false,true) ||
           !proof.requiresFamily(alphaMask) || !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,owner->simpleAttachments)) {
            reject(); return;
        }
        const auto* frozen=proof.find(&draw);
        if(!frozen || frozen->alphaMask!=alphaMask || !proof.matches(*frozen) ||
           !firedodoImpostorAlphaMaskCutoffMatches(minimumAlpha,frozen->minimumAlpha)) { reject(); return; }
        std::size_t root=0; std::uint32_t faces=0;
        if(!nativeWorldMaskDrawOwnership(proof,*frozen,root,faces) ||
           !owner->mixedSourceTape.record(root,faces,minimumAlpha,alphaMask)) reject();
    } catch(...) { owner->mixedSourceRejected=true; }
}
bool FiredodoRenderBridge::nativeImpostorWorldObservationSourceActive(const LLUUID& id,const void* lifetime) const noexcept
{
    const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    return owner && owner->observationEnabled && owner->id==id && owner->lifetime==lifetime &&
        owner->request.active() && (owner->request.preserveDepth() || owner->hasMaskAttachments() || owner->planarIndexedCandidate || owner->perFacePrimProfile()) && !owner->request.needsSource() &&
        owner->request.sourceFrame()==static_cast<U64>(LLFrameTimer::getFrameCount()) &&
        ((owner->simpleAttachments.count==1 && owner->simpleAttachments.meshCount()==1) || owner->twoMaskRoots() ||
         owner->mixedAttachments() || owner->perFacePrimProfile());
}
bool FiredodoRenderBridge::nativeImpostorWorldPerFacePrimSourceAllowed(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner || !owner->simplePerFacePrimPermission() || !owner->perFacePrimRequestMatches() || owner->maskPerFacePrimPermission() || owner->ordinaryMaterialRejected ||
           owner->perFacePrimSourceAccepted || owner->ordinaryMaterialMap.bound() ||
           owner->id!=id || owner->lifetime!=lifetime || !owner->request.active() || owner->request.needsSource() ||
           owner->request.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
           !owner->ordinaryBackend || owner->ordinaryBackend!=mNativeImpostorBackendEpoch ||
           mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested) return false;
        auto* avatar=nativeImpostorWorldAvatar(id,lifetime,nullptr,true);
        return avatar && nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,
            nullptr,false,false,false,true);
    } catch(...) { return false; }
}
bool FiredodoRenderBridge::nativeImpostorWorldMaskPerFacePrimSourceAllowed(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner || !owner->maskPerFacePrimPermission() || !owner->perFacePrimRequestMatches() || owner->simplePerFacePrimPermission() ||
           owner->ordinaryMaterialRejected || owner->attachmentSourceRejected ||
           owner->perFacePrimSourceAccepted || owner->ordinaryMaterialMap.bound() ||
           owner->id!=id || owner->lifetime!=lifetime || !owner->request.active() || owner->request.needsSource() ||
           owner->request.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount()) ||
           !owner->ordinaryBackend || owner->ordinaryBackend!=mNativeImpostorBackendEpoch ||
           mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested) return false;
        auto* avatar=nativeImpostorWorldAvatar(id,lifetime,nullptr,false,true);
        return avatar && nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,
            nullptr,false,false,false,false,true);
    } catch(...) { return false; }
}
void FiredodoRenderBridge::observeNativeImpostorWorldAttachmentMaterialSourceDraw(const LLUUID& id,const void* lifetime,
    const LLDrawInfo& draw,bool alphaMask,std::size_t sourceOrdinal,U64 materialId,U32 image,U32 sampler) noexcept
{
    auto* owner=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    if(!owner || owner->id!=id || owner->lifetime!=lifetime || !owner->perFacePrimProfile()) return;
    try {
        const bool masked=owner->maskPerFacePrimPermission();
        auto* avatar=nativeImpostorWorldAvatar(id,lifetime,nullptr,owner->simplePerFacePrimPermission(),masked);
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        const bool allowed=masked?nativeImpostorWorldMaskPerFacePrimSourceAllowed(id,lifetime):nativeImpostorWorldPerFacePrimSourceAllowed(id,lifetime);
        if(!allowed || !avatar || alphaMask!=masked || !image ||
           sourceOrdinal>=owner->ordinaryMaterialImages.size() || owner->ordinaryMaterialImages[sourceOrdinal] ||
           !proof.build(*avatar,false,false,false,false,false,owner->simplePerFacePrimPermission(),masked) || !proof.owner(*avatar) ||
           !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,owner->simpleAttachments)) {
            owner->ordinaryMaterialRejected=true;return;
        }
        const auto* frozen=proof.find(&draw);
        std::size_t root=0;std::uint32_t faces=0;
        if(!frozen || frozen->indexed || frozen->alphaMask!=masked || !proof.matches(*frozen) || !frozen->texture ||
           frozen->texture->getTexName()!=image ||
           !nativeAttachmentMaterialOwnership(proof,*frozen,root,faces) || root>=owner->ordinaryRootCookies.size()) {
            owner->ordinaryMaterialRejected=true;return;
        }
        const auto rootCookie=reinterpret_cast<std::uintptr_t>(proof.proofs[root].root);
        const auto bridgeCookie=reinterpret_cast<std::uintptr_t>(proof.proofs[root].bridge);
        if(!rootCookie || !bridgeCookie ||
           (owner->ordinaryRootCookies[root] && (owner->ordinaryRootCookies[root]!=rootCookie || owner->ordinaryBridgeCookies[root]!=bridgeCookie)) ||
           !owner->ordinaryMaterialMap.record(root,faces,masked,sourceOrdinal,materialId)) {
            owner->ordinaryMaterialRejected=true;return;
        }
        owner->ordinaryRootCookies[root]=rootCookie;owner->ordinaryBridgeCookies[root]=bridgeCookie;
        owner->ordinaryMaterialImages[sourceOrdinal]=image;owner->ordinarySourceSamplers[sourceOrdinal]=sampler;
    } catch(...) { owner->ordinaryMaterialRejected=true; }
}
bool FiredodoRenderBridge::nativeImpostorWorldIndexedSourceAllowed(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner || owner->id!=id || owner->lifetime!=lifetime || !owner->indexedAllowed() ||
           !owner->request.active() || owner->request.needsSource() ||
           owner->request.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount())) return false;
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        return avatar && avatar==lifetime && !avatar->isSelf() && avatar->isImpostor() &&
            nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments);
    } catch(...) { return false; }
}
bool FiredodoRenderBridge::nativeImpostorWorldMixedSourceAllowed(const LLUUID& id,const void* lifetime) const noexcept
{
    try {
        const auto* owner=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
        if(!owner || owner->id!=id || owner->lifetime!=lifetime || !owner->mixedAttachments() ||
           !owner->request.active() || owner->request.needsSource() ||
           owner->request.sourceFrame()!=static_cast<U64>(LLFrameTimer::getFrameCount())) return false;
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        return avatar && avatar==lifetime && !avatar->isSelf() && avatar->isImpostor() &&
            nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,nullptr,true);
    } catch(...) { return false; }
}
bool FiredodoRenderBridge::nativeImpostorSelfSceneSourceAttachments(const LLUUID& id,const void* lifetime,
    FiredodoImpostorSimpleAttachmentRoots& roots) const noexcept
{
    roots={};
    try {
        if(!nativeImpostorSelfSceneSourceActive(id,lifetime)) return false;
        const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        if(!owner || !avatar || avatar!=lifetime ||
           !nativeImpostorAttachmentsMatch(*avatar,owner->simpleAttachments,nullptr,false,owner->mixedAttachments(),
               owner->explicitSelfPerFacePrims)) return false;
        roots=owner->simpleAttachments;
        return true;
    } catch(...) { roots={}; return false; }
}
void FiredodoRenderBridge::observeNativeImpostorSourceGL(const LLUUID& id,const void* lifetime,
    const firedodo_native::ImpostorIdentity& identity,const firedodo_native::ImpostorGenerationSource& source,
    const std::vector<std::array<float,16>>& vertexProjectionGL,
    const std::vector<firedodo_native::ImpostorMaterialRasterObservation>& materialObservations,U32 width,U32 height,
    const std::array<U32,3>& colors,U32 depth) noexcept
{
    // Observe a submitted explicit-self or pinned world-depth source only.
    // These pixels go to diagnostic files, never to native rendering inputs.
    try {
        const bool selfSource=nativeImpostorSelfSceneSourceActive(id,lifetime);
        const bool worldSource=nativeImpostorWorldObservationSourceActive(id,lifetime);
        if((!selfSource && !worldSource) || !identity.valid() ||
           !firedodo_native::sameImpostorIdentity(identity,source.identity) ||
           source.avatar.identity().frame!=LLFrameTimer::getFrameCount() ||
           source.view.width!=width || source.view.height!=height ||
           mNativeImpostorLastSubmitted!=std::array<U64,4>{{identity.avatar,identity.resource,identity.generation,identity.backend}}) return;
        auto* owner=selfSource?static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest):nullptr;
        auto* world=worldSource?static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation):nullptr;
        if((!owner && !world) || (owner && !owner->observationDirectory.empty()) ||
           (world && world->observationKey.valid()) || !gDirUtilp) return;
        const auto directory=world?world->observationDirectory:gDirUtilp->getExpandedFilename(LL_PATH_LOGS,
            "firedodo-impostor-observation-"+LLUUID::generateNewID().asString());
        if(!world && LLFile::mkdir(directory)!=0) {
            LL_WARNS("Firedodo") << "NativeImpostorObservation GL unavailable stage=directory" << LL_ENDL;
            return;
        }
        if(owner) { owner->observationDirectory=directory; owner->observationIdentity=identity; }
        if(world) {
            auto& key=world->observationKey;
            if(world->indexedSourceBound || world->perFacePrimProfile()) key=world->attachmentSourceKey;
            else {
            key.identity={identity.avatar,identity.resource,identity.generation,identity.backend};
            key.avatarCookie=reinterpret_cast<std::uintptr_t>(lifetime); key.sourceFrame=source.avatar.identity().frame;
            key.width=width; key.height=height; key.preserveDepth=world->request.preserveDepth();
            key.planarWorldMask=world->planarMask();
            key.mixedWorldAttachments=world->mixedAttachments();
            if(key.mixedWorldAttachments) key.mixedRootAlphaMask=world->simpleAttachments.alphaMask;
            key.metadata.rootCount=world->simpleAttachments.count; key.metadata.rootFaces=world->simpleAttachments.faces;
            key.metadata.meshRoots=source.census.simpleAttachmentMeshRoots;
            key.metadata.geometry={source.simpleAttachment.draws().size(),source.simpleAttachment.vertices().size(),
                source.simpleAttachment.indices().size(),source.census.simpleAttachmentMeshDraws,
                source.census.simpleAttachmentMeshVertices,source.census.simpleAttachmentMeshIndices};
            if(world->hasMaskAttachments()) {
                // Submission already froze the actual source packet and its
                // physical draw order; the GL observer cannot infer a family.
                key.attachmentAlphaMask=world->alphaMaskAttachments(); key.alphaMaskAttachmentDrawMask=source.simpleAttachmentAlphaMaskDrawMask;
                key.alphaMaskAttachmentDraws=source.census.alphaMaskAttachmentDraws;
                if(source.simpleAttachmentStates.size()>key.alphaMaskAttachmentCutoffs.size()) {
                    world->publishObservation(true,"world-mask-source-cutoff-census-invalid"); return;
                }
                for(std::size_t at=0;at<source.simpleAttachmentStates.size();++at)
                    key.alphaMaskAttachmentCutoffs[at]=source.simpleAttachmentStates[at].minimumAlpha;
                if(!firedodo_native::sameImpostorWorldObservationKey(key,world->attachmentSourceKey)) {
                    world->publishObservation(true,"world-mask-observed-source-binding-changed"); return;
                }
            }
            }
            if(!key.valid()) { world->publishObservation(true,"world-depth-source-observation-key-invalid"); return; }
        }
#if !LL_WINDOWS
        struct Api {
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
            decltype(&::glPixelStorei) glPixelStorei=&::glPixelStorei;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        firedodo_native::ImpostorObservationPixels pixels; std::string diagnostic;
        const bool captured=firedodo_native::captureImpostorObservation(api,colors,depth,{width,height},pixels,diagnostic);
        const bool saved=captured && firedodo_native::writeImpostorObservation(directory,"gl-source",pixels,&diagnostic);
        if(world) {
            world->observationSavedGL=saved;
            if(saved) world->glObservation=pixels;
            else world->observationDiagnostic="independent-gl-source-observation-unavailable: "+diagnostic;
            // Keep the original GL_FLOAT depth and its verdict unchanged.
            // This separate reference observes the exact depth seen by GL shaders.
            // No inferred integer reconstruction or fixed ULP correction is used.
            if(saved) {
                try {
                    struct ShaderDepthApi {
#define FIREDODO_IMPOSTOR_SHADER_DEPTH_ENTRY(type,name) decltype(::name) name=::name;
                        FIREDODO_WATER_REPLAY_GL(FIREDODO_IMPOSTOR_SHADER_DEPTH_ENTRY)
                        FIREDODO_SHADER_DEPTH_EXTRA_GL(FIREDODO_IMPOSTOR_SHADER_DEPTH_ENTRY)
#undef FIREDODO_IMPOSTOR_SHADER_DEPTH_ENTRY
                    } shaderDepthApi;
                    int shaderWidth=0,shaderHeight=0; std::vector<float> shaderDepth;
                    const bool transferred=firedodo_alpha_capture::readShaderDepth(shaderDepthApi,
                        shaderWidth,shaderHeight,depth,shaderDepth);
                    if(transferred && shaderWidth==static_cast<int>(width) && shaderHeight==static_cast<int>(height)) {
                        auto shaderPixels=pixels; shaderPixels.depth=std::move(shaderDepth);
                        world->shaderDepthSaved=firedodo_native::writeImpostorObservation(directory,
                            "gl-texelfetch-source",shaderPixels,&world->shaderDepthDiagnostic);
                        if(world->shaderDepthSaved) world->shaderGLDepth=std::move(shaderPixels.depth);
                    } else world->shaderDepthDiagnostic="gl-shader-depth-transfer-unavailable-or-extent-mismatch";
                } catch(...) { world->shaderDepthFailure="gl-shader-depth-transfer-exception"; }
            }
            world->publishObservation();
        }
#else
        (void)colors; (void)depth;
        firedodo_native::ImpostorObservationPixels pixels; std::string diagnostic="gl-observation-disabled-in-zerogl";
        const bool captured=false;
        const bool saved=false;
        if(world) {
            world->observationSavedGL=false;
            world->observationDiagnostic="independent-gl-source-observation-unavailable: "+diagnostic;
            world->publishObservation();
        }
#endif
        if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite); test && test->matches(id,lifetime)) {
            auto& artifacts=test->artifacts[test->index()]; artifacts.sourceDirectory=directory;
            if(captured) {
                test->glSource=pixels; test->glIdentity=identity;
                test->saveSourceImage("gl-source",pixels,artifacts.glSourceImage);
            } else artifacts.diagnostic="independent-gl-source-observation-unavailable: "+diagnostic;
            test->publish(false);
        }
        // Vertex-stage evidence is independent of the rendered-image observer.
        // Its failure never changes source admission, queue work or preview.
        std::string vertexDiagnostic;
        const bool vertexSaved=firedodo_native::writeImpostorVertexWitness(directory,source,vertexProjectionGL,&vertexDiagnostic);
        LL_INFOS("Firedodo") << "NativeImpostorVertexWitness sourceFrame=" << source.avatar.identity().frame
            << " avatar=" << identity.avatar << " resource=" << identity.resource
            << " generation=" << identity.generation << " backend=" << identity.backend
            << " saved=" << vertexSaved << " draws=" << source.avatar.draws().size()
            << " vertices=" << source.avatar.vertices().size() << " indices=" << source.avatar.indices().size()
            << " rawGLProjections=" << vertexProjectionGL.size() << " diagnostic=" << vertexDiagnostic
            << " directory=" << directory << " scope=deferred-avatar-vertex-stage-only"
            << " renderedImageInputs=0 finalD24OrAlphaReplay=0" << LL_ENDL;
        // Diagnostic material inputs are already owned by the admitted native
        // source. No new GL texture readback, renderer input or source gate.
        std::string materialDiagnostic; std::vector<std::uint8_t> vertexBytes;
        if(!vertexSaved) materialDiagnostic="bound-vertex-witness-unavailable";
        const bool materialSaved=vertexSaved &&
            firedodo_native::encodeImpostorVertexWitness(source,vertexProjectionGL,vertexBytes,&materialDiagnostic) &&
            firedodo_native::writeImpostorMaterialWitness(directory,source,vertexBytes,materialObservations,&materialDiagnostic);
        LL_INFOS("Firedodo") << "NativeImpostorMaterialWitness sourceFrame=" << source.avatar.identity().frame
            << " avatar=" << identity.avatar << " resource=" << identity.resource
            << " generation=" << identity.generation << " backend=" << identity.backend
            << " saved=" << materialSaved << " textures=" << source.avatar.textures().size()
            << " textureBytes=" << source.avatar.textureBytes() << " samplers=" << source.avatar.samplerTextureIndices().size()
            << " observations=" << materialObservations.size() << " diagnostic=" << materialDiagnostic
            << " directory=" << directory << " source=owned-native-texture-mips-sampler-draw-bindings"
            << " renderedImageInputs=0 attachmentGeometry=0 sourceAdmissionChanged=0" << LL_ENDL;
        std::ofstream manifest(directory+"/source-key.txt",std::ios::out|std::ios::trunc);
        manifest << "sourceFrame=" << LLFrameTimer::getFrameCount() << " avatar=" << identity.avatar
            << " resource=" << identity.resource << " generation=" << identity.generation << " backend=" << identity.backend
            << " extent=" << width << 'x' << height << " rowOrder=bottom-first GLObservationOnly=1 GLImageInputs=0";
        if(world && world->observationKey.explicitOtherPerFacePrimMaskPlanar)
            manifest << " explicitOtherPerFacePrimMaskPlanar=1 sourceRasterMode=" << world->observationKey.sourceRasterMode << " preserveDepth=0";
        if(world && world->observationKey.explicitOtherPerFacePrimMaskDepth)
            manifest << " explicitOtherPerFacePrimMaskDepth=1 sourceRasterMode=" << world->observationKey.sourceRasterMode << " preserveDepth=1";
        if(world && (world->observationKey.attachmentAlphaMask || world->observationKey.mixedWorldAttachments || world->observationKey.indexedAttachment)) {
            const auto& key=world->observationKey;
            if(key.indexedAttachment) {
                if(key.planarWorldIndexed) manifest << " planarWorldIndexed=1";
                manifest << " indexedAttachment=1 nativeAttachmentRuns=" << key.nativeAttachmentRuns
                    << " nativeAlphaMaskRunMask=" << key.nativeAlphaMaskRunMask << " nativeAlphaMaskRunCutoffBits=";
                for(std::size_t at=0;at<key.nativeAlphaMaskRunCutoffs.size();++at) {
                    std::uint32_t bits=0; std::memcpy(&bits,&key.nativeAlphaMaskRunCutoffs[at],sizeof(bits));
                    if(at) manifest << ',';
                    manifest << std::hex << std::setw(8) << std::setfill('0') << bits;
                }
                manifest << std::dec << std::setfill(' ') << " preserveDepth=" << (key.preserveDepth?1:0);
            }
            if(key.mixedWorldAttachments) manifest << " mixedWorldAttachments=1 preserveDepth=" << (key.preserveDepth?1:0);
            manifest << " attachmentAlphaMask=" << (key.attachmentAlphaMask?1:0) << " alphaMaskAttachmentDrawMask=" << key.alphaMaskAttachmentDrawMask
                << " alphaMaskAttachmentDraws=" << key.alphaMaskAttachmentDraws << " alphaMaskAttachmentCutoffBits=";
            for(std::size_t at=0;at<key.alphaMaskAttachmentCutoffs.size();++at) {
                std::uint32_t bits=0; std::memcpy(&bits,&key.alphaMaskAttachmentCutoffs[at],sizeof(bits));
                if(at) manifest << ',';
                manifest << std::hex << std::setw(8) << std::setfill('0') << bits;
            }
            manifest << std::dec << std::setfill(' ');
            if(world->planarMask()) manifest << " planarWorldMask=1 preserveDepth=0";
            if(world->twoMaskRoots() || world->planarMask() || world->mixedAttachments() || key.indexedAttachment) {
                manifest << " attachmentRootCount=" << world->simpleAttachments.count;
                for(std::size_t root=0;root<world->simpleAttachments.count;++root) {
                    manifest << " attachmentRoot" << root << "Id=" << world->simpleAttachments.ids[root].asString()
                        << " attachmentRoot" << root << "Faces=" << world->simpleAttachments.faces[root]
                        << " attachmentRoot" << root << "Draws=" << (key.indexedAttachment?1:world->attachmentSourceTape.rootDraws()[root]);
                    if(key.mixedWorldAttachments || key.indexedAttachment) manifest << " attachmentRoot" << root << "AlphaMask=" << (world->simpleAttachments.alphaMask[root]?1:0);
                }
            }
        }
        if(world && world->observationKey.explicitOtherPerFacePrimDepth)
            manifest << " explicitOtherPerFacePrimDepth=1 sourceRasterMode=" << world->observationKey.sourceRasterMode << " preserveDepth=1";
        if(world && world->twoSimpleDepthPrims()) {
            manifest << " attachmentRootCount=" << world->simpleAttachments.count;
            for(std::size_t root=0;root<world->simpleAttachments.count;++root)
                manifest << " attachmentRoot" << root << "Id=" << world->simpleAttachments.ids[root].asString()
                    << " attachmentRoot" << root << "Faces=" << world->simpleAttachments.faces[root]
                    << " attachmentRoot" << root << "Draws=" << world->ordinaryRootDrawCount(root);
        }
        if(world && world->observationKey.explicitOtherPerFacePrimPlanar)
            manifest << " explicitOtherPerFacePrimPlanar=1 sourceRasterMode=" << world->observationKey.sourceRasterMode << " preserveDepth=0";
        manifest << '\n';
        manifest.close();
        LL_INFOS("Firedodo") << "NativeImpostorObservation GL sourceFrame=" << LLFrameTimer::getFrameCount()
            << " generation=" << identity.generation << " saved=" << saved << " diagnostic=" << diagnostic
            << " directory=" << directory << " renderedImageInputs=0" << LL_ENDL;
    } catch(const std::exception& error) {
        LL_WARNS("Firedodo") << "NativeImpostorObservation GL unavailable exception=" << error.what() << LL_ENDL;
    } catch(...) { LL_WARNS("Firedodo") << "NativeImpostorObservation GL unavailable exception" << LL_ENDL; }
}

void FiredodoRenderBridge::completeNativeImpostorSelfSceneSource(const LLUUID& id,const void* lifetime) noexcept
{
    try
    {
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest); if(!owner) return;
    firedodo_native::ImpostorIdentity identity; firedodo_native::ImpostorCacheReuseStamp stamp;
    const bool ticket=id==owner->id && lifetime==owner->lifetime && nativeImpostorTicket(id,lifetime,identity,stamp);
    const bool submitted=ticket && mNativeImpostorLastSubmitted==std::array<U64,4>{{identity.avatar,identity.resource,identity.generation,identity.backend}};
    if(!owner->request.submitted(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime),identity,submitted))
        cancelNativeImpostorSelfSceneRequest(owner->request.diagnostic());
    else LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSelfScene WAIT sourceFrame=" << owner->request.sourceFrame()
        << " generation=" << identity.generation << " atlasProducerWaits=0" << LL_ENDL;

    }
    catch(...) { cancelNativeImpostorSelfSceneRequest("self-scene-source-result-exception");  }
}
void FiredodoRenderBridge::pollNativeImpostorSelfSceneRequest() noexcept
{
    try
    {
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest); if(!owner) return;
    if(owner->simpleAttachmentMainFailed) {
        cancelNativeImpostorSelfSceneRequest("self-simple-main-exclusion-failed"); return;
    }
    if(owner->mainCaptured) { owner->request.consumed(); delete owner; mNativeImpostorSelfSceneRequest=nullptr; return; }
    if(!isAgentAvatarValid() || gAgentAvatarp.get()!=owner->lifetime || gAgentAvatarp->getID()!=owner->id)
    { cancelNativeImpostorSelfSceneRequest("self-scene-avatar-lifetime-changed"); return; }
#if !LL_WINDOWS
    if(const char* reason=nativeImpostorSelfPolicyFailure(*owner))
    { cancelNativeImpostorSelfSceneRequest(reason); return; }
#else
    { cancelNativeImpostorSelfSceneRequest("impostor-source-gl-unavailable"); return; }
#endif
    firedodo_native::ImpostorIdentity current; firedodo_native::ImpostorCacheReuseStamp stamp;
    nativeImpostorTicket(owner->id,owner->lifetime,current,stamp);
    firedodo_native::NativeImpostorAtlasImage image;
    const bool ready=acquireNativeImpostor(owner->id,owner->lifetime,image) &&
        firedodo_native::sameImpostorBillboardIdentity(image.identity(),current);
    if(ready && owner->preserveDepth && (!image.depth() || !image.depthCamera().enabled))
    { cancelNativeImpostorSelfSceneRequest("self-depth-source-camera-or-native-depth-missing"); return; }
    if(ready && !owner->mixedImageMatches(image))
    { cancelNativeImpostorSelfSceneRequest("self-mixed-retired-source-binding-mismatch"); return; }
    if(ready && !owner->indexedImageMatches(image))
    { cancelNativeImpostorSelfSceneRequest("self-indexed-retired-source-binding-mismatch"); return; }
    if(ready && owner->simpleAttachments.hasPerFacePrimTextures() &&
       (!owner->explicitSelfPerFacePrims || !owner->perFacePrimSourceAccepted))
    { cancelNativeImpostorSelfSceneRequest("self-per-face-prim-ready-source-not-admitted"); return; }
    const auto poll=owner->request.poll(LLFrameTimer::getFrameCount(),mNativeImpostorBackendEpoch,
        reinterpret_cast<std::uintptr_t>(owner->lifetime),current,ready,GetTickCount64());
    if(poll==firedodo_native::ImpostorSelfScenePoll::Failed) { cancelNativeImpostorSelfSceneRequest(owner->request.diagnostic()); return; }
    if(poll!=firedodo_native::ImpostorSelfScenePoll::Ready) return;
    if(!nativeImpostorAttachmentMeshCensusMatches(owner->simpleAttachments,image)) {
        cancelNativeImpostorSelfSceneRequest("self-scene-source-mesh-census-mismatch"); return;
    }
    const auto sourceAttachmentDraws=image.simpleAttachmentDrawCount();
    if((!owner->simpleAttachments.count && sourceAttachmentDraws) ||
       (owner->simpleAttachments.count && (sourceAttachmentDraws<owner->simpleAttachments.count || sourceAttachmentDraws>8)))
    { cancelNativeImpostorSelfSceneRequest("self-scene-source-attachment-census"); return; }
    owner->readyImage=std::move(image);
    if(owner->simpleAttachments.count && !owner->indexedSourceBound && !nativeSelfAttachmentMaterialsCurrent(*owner)) {
        cancelNativeImpostorSelfSceneRequest("self-diffuse-ready-material-face-binding-changed"); return;
    }
    owner->overrideFrame=LLFrameTimer::getFrameCount();
    if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite); test && test->matches(owner->id,owner->lifetime)) {
        auto event=test->event(firedodo_native::NativeRegressionStage::Ready,current,owner->request.sourceFrame(),
            owner->overrideFrame,test->metadata(owner->readyImage));
        event.complete=owner->readyImage.valid(); event.nativeDepthReady=owner->readyImage.depth()!=nullptr;
        test->observe(event);
        if(!test->activeCase()) { cancelNativeImpostorSelfSceneRequest("regression-ready-evidence-or-report-failed"); return; }
    }
    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",true);
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSelfScene READY frame=" << owner->overrideFrame
        << " sourceFrame=" << owner->request.sourceFrame() << " generation=" << current.generation
        << " preserveDepth=" << owner->preserveDepth << " nativeDepthReady=" << (owner->readyImage.depth()!=nullptr)
        << " nativeDefaultProbePostPasses=" << owner->readyImage.nativeDefaultProbePostPasses()
        << " nativeDefaultProbeMaterialPipelines=" << owner->readyImage.nativeDefaultProbeMaterialPipelineCount()
        << " nativeDefaultProbeGeneration0=" << owner->readyImage.nativeDefaultProbeRevision(0).generation
        << " nativeDefaultProbeGeneration1=" << owner->readyImage.nativeDefaultProbeRevision(1).generation
        << " simpleAttachmentRoots=" << owner->simpleAttachments.count << " simpleAttachmentDraws=" << sourceAttachmentDraws
        << " indexedAttachment=" << owner->indexedSourceBound << " simpleAttachmentNativeRuns=" << owner->readyImage.simpleAttachmentNativeRunCount()
        << " simpleAttachmentMeshRoots=" << owner->readyImage.simpleAttachmentMeshRootCount()
        << " simpleAttachmentMeshDraws=" << owner->readyImage.simpleAttachmentMeshDrawCount()
        << " simpleAttachmentMeshVertices=" << owner->readyImage.simpleAttachmentMeshVertexCount()
        << " simpleAttachmentMeshIndices=" << owner->readyImage.simpleAttachmentMeshIndexCount()
        << " policyAdmission=after-main-camera-environment-update cameraPolicy="
        << (owner->preserveDepth?"executed-depth-packet":"exact-planar-camera")
        << " route=one-frame-world-deferred-native-billboard GLAtlasUploads=0 atlasProducerWaits=0" << LL_ENDL;

    }
    catch(...) { cancelNativeImpostorSelfSceneRequest("self-scene-poll-exception");  }
}
bool FiredodoRenderBridge::nativeImpostorSelfSceneOverride(const LLUUID& id,const void* lifetime) noexcept
{
    try
    {
    const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    if(!owner || owner->overrideFrame!=LLFrameTimer::getFrameCount() || lifetime!=owner->lifetime || id!=owner->id ||
       !nativeImpostorWorldViewScope() ||
       !owner->request.activeRenderFrame(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(lifetime))) return false;
    firedodo_native::ImpostorIdentity current; firedodo_native::ImpostorCacheReuseStamp stamp;
    // READY is admitted once after this frame's world camera/environment update.
    // Keep its route consistent through all body passes; broad live LLSD/camera
    // rechecks here can silently switch back to real geometry after pass 0.
    // The depth observer still proves the actual executed matrices and origins.
    return nativeImpostorTicket(id,lifetime,current,stamp) &&
        firedodo_native::sameImpostorBillboardIdentity(current,owner->request.identity()) &&
        owner->readyImage.valid();

    }
    catch(...) { try { cancelNativeTerrainSkyPresentation("self-scene-override-exception"); } catch(...) {} return false; }
}
bool FiredodoRenderBridge::nativeImpostorSelfIndexedMaterialMatches(const LLUUID& id,const void* lifetime,
    const std::array<U32,2>& images,const std::array<U32,2>& samplers) const noexcept
{
#if !LL_WINDOWS
    try {
        const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        const auto frame=LLFrameTimer::getFrameCount();
        if(!owner || !owner->indexedSourceBound || owner->id!=id || owner->lifetime!=lifetime || owner->overrideFrame!=frame ||
           owner->simpleAttachmentMainFailed || !nativeImpostorWorldViewScope() ||
           !owner->request.activeRenderFrame(frame,reinterpret_cast<std::uintptr_t>(lifetime)) ||
           !owner->indexedImageMatches(owner->readyImage) || images!=owner->indexedTextureNames ||
           !firedodo_native::sameImpostorIdentity(owner->request.identity(),owner->readyImage.identity()) ||
           owner->request.sourceFrame()!=owner->readyImage.sourceFrame()) return false;
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        if(!avatar || avatar!=lifetime || !avatar->isSelf()) return false;
        NativeImpostorAttachmentSamplingApi api;
        // The GL draw has already executed. Compare its effective sampling
        // semantics to the owned source palette without reading image pixels.
        const auto& palette=owner->readyImage.indexedAttachment().palette();
        for(unsigned slot=0;slot<2;++slot)
            if(!firedodo_native::impostorIndexedTextureSamplingMatches(api,images[slot],samplers[slot],
                gGLManager.mHasAnisotropic,palette[slot])) return false;
        return true;
    } catch(...) { return false; }
#else
    (void)id; (void)lifetime; (void)images; (void)samplers;
    return false;
#endif
}
bool FiredodoRenderBridge::nativeImpostorSelfAttachmentMaterialMatches(const LLUUID& id,const void* lifetime,
    const LLDrawInfo& draw,bool alphaMask,U32 image,U32 sampler) const noexcept
{
#if !LL_WINDOWS
    try {
        const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        const auto frame=LLFrameTimer::getFrameCount();
        if(!owner || owner->id!=id || owner->lifetime!=lifetime || owner->overrideFrame!=frame ||
           owner->simpleAttachmentMainFailed || !nativeImpostorWorldViewScope() ||
           !owner->request.activeRenderFrame(frame,reinterpret_cast<std::uintptr_t>(lifetime)) ||
           !firedodo_native::sameImpostorIdentity(owner->request.identity(),owner->readyImage.identity()) ||
           owner->request.sourceFrame()!=owner->readyImage.sourceFrame() || !nativeSelfAttachmentMaterialsCurrent(*owner)) return false;
        auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        if(!avatar || avatar!=lifetime || !avatar->isSelf() || !proof.build(*avatar,false,owner->mixedAttachments(),false,false,
            owner->explicitSelfPerFacePrims) ||
           !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,owner->simpleAttachments)) return false;
        const auto* frozen=proof.find(&draw);
        std::size_t root=0; std::uint32_t faces=0;
        firedodo_native::ImpostorAttachmentMaterialMap::Record record;
        if(!frozen || frozen->indexed || frozen->alphaMask!=alphaMask || !proof.matches(*frozen) ||
           !nativeAttachmentMaterialOwnership(proof,*frozen,root,faces) ||
           !owner->ordinaryMaterialMap.resolve(root,faces,alphaMask,record) ||
           record.sourceOrdinal>=owner->ordinaryMaterialImages.size() || image!=owner->ordinaryMaterialImages[record.sourceOrdinal] ||
           !frozen->texture || image!=frozen->texture->getTexName()) return false;
        const auto* material=owner->readyImage.simpleAttachmentMaterial(record.sourceOrdinal);
        const auto cutoffs=owner->readyImage.alphaMaskAttachmentCutoffs();
        if(!material || material->resource!=record.materialId ||
           !firedodoImpostorAlphaMaskCutoffMatches(frozen->minimumAlpha,cutoffs[record.sourceOrdinal])) return false;
        NativeImpostorAttachmentSamplingApi api;
        return firedodo_native::impostorIndexedTextureSamplingMatches(api,image,sampler,gGLManager.mHasAnisotropic,*material);
    } catch(...) { return false; }
#else
    (void)id; (void)lifetime; (void)draw; (void)alphaMask; (void)image; (void)sampler;
    return false;
#endif
}
firedodo_native::ImpostorSimpleAttachmentMainStatus FiredodoRenderBridge::nativeImpostorSelfSimpleAttachmentMainTarget(
    LLVOAvatar*& avatar,FiredodoImpostorSimpleAttachmentRoots& roots,firedodo_native::ImpostorSimpleAttachmentMainTicket& ticket,
    std::size_t& sourceDraws,bool* allowExplicitSelfPerFacePrims) noexcept
{
    using namespace firedodo_native;
    avatar=nullptr; roots={}; ticket={}; sourceDraws=0;
    if(allowExplicitSelfPerFacePrims) *allowExplicitSelfPerFacePrims=false;
    try {
        auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        const auto frame=LLFrameTimer::getFrameCount();
        if(!owner || owner->overrideFrame!=frame || !nativeImpostorWorldViewScope())
            return ImpostorSimpleAttachmentMainStatus::Inactive;
        const auto reject=[&](const char* reason) {
            owner->simpleAttachmentMainFailed=true;
            LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorSimpleAttachmentMain FAIL stage=target frame="
                << frame << " reason=" << reason << LL_ENDL;
            // Keep the issued self route stable through the remaining GL avatar
            // passes. The next frame poll retires this failed request.
            cancelNativeTerrainSkyPresentation(reason);
            return ImpostorSimpleAttachmentMainStatus::Rejected;
        };
        if(owner->simpleAttachmentMainFailed) return ImpostorSimpleAttachmentMainStatus::Rejected;
        if(!nativeImpostorCurrentAttachmentsMatch(owner->id,owner->lifetime,owner->simpleAttachments,false,owner->mixedAttachments(),
            owner->explicitSelfPerFacePrims))
            return reject("self-simple-main-attachment-stamp-changed");
        if(owner->simpleAttachments.hasPerFacePrimTextures() &&
           (!owner->explicitSelfPerFacePrims || !owner->perFacePrimSourceAccepted))
            return reject("self-per-face-prim-main-source-not-admitted");
        if(!owner->simpleAttachments.count) {
            if(owner->readyImage.simpleAttachmentDrawCount()) return reject("self-simple-main-unexpected-source-attachment");
            return ImpostorSimpleAttachmentMainStatus::Inactive;
        }
        const bool route=owner->mixedAttachments()?
            nativeTerrainSkyPresentationIncludesAlphaMask() && nativeTerrainSkyPresentationIncludesSimple():
            owner->simpleAttachments.alphaMask[0]?nativeTerrainSkyPresentationIncludesAlphaMask():nativeTerrainSkyPresentationIncludesSimple();
        if(!route || !nativeImpostorSelfSceneOverride(owner->id,owner->lifetime))
            return reject("self-simple-main-route-unavailable");
        auto* object=gObjectList.findObject(owner->id); avatar=object?object->asAvatar():nullptr;
        if(!avatar || avatar!=owner->lifetime || !avatar->isSelf() ||
           !firedodoImpostorSimpleAttachmentsPolicy(*avatar,roots,nullptr,false,owner->mixedAttachments(),
               owner->explicitSelfPerFacePrims) || !roots.count ||
           !sameFiredodoImpostorSimpleAttachmentRoots(roots,owner->simpleAttachments))
            return reject("self-simple-main-current-root-set-or-faces");
        sourceDraws=owner->readyImage.simpleAttachmentDrawCount();
        if(!owner->indexedSourceBound && !nativeSelfAttachmentMaterialsCurrent(*owner))
            return reject("self-diffuse-main-immutable-material-face-binding-changed");
        if(owner->mixedAttachments()) {
            firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
            if(!proof.build(*avatar,false,true) || !nativeSelfMixedProofCurrent(*owner,proof))
                return reject("self-mixed-main-source-face-cutoff-binding-changed");
            ticket=owner->mixedTicket(frame,owner->readyImage.sourceFrame(),owner->readyImage.identity(),sourceDraws,
                owner->readyImage.alphaMaskAttachmentDrawMask(),owner->readyImage.alphaMaskAttachmentCutoffs());
            auto frozen=owner->mixedSourceTicket; frozen.mainFrame=frame;
            if(!ticket.valid() || !sameImpostorSimpleAttachmentMainTicket(ticket,frozen) ||
               ticket.sourceFrame!=owner->request.sourceFrame() || !sameImpostorIdentity(ticket.identity,owner->request.identity()))
                return reject("self-mixed-main-retired-ticket-source-binding-changed");
            if(allowExplicitSelfPerFacePrims) *allowExplicitSelfPerFacePrims=owner->explicitSelfPerFacePrims;
            return ImpostorSimpleAttachmentMainStatus::Active;
        }
        ticket.mainFrame=frame; ticket.sourceFrame=owner->readyImage.sourceFrame(); ticket.identity=owner->readyImage.identity();
        ticket.avatarCookie=reinterpret_cast<std::uintptr_t>(avatar);
        ticket.alphaMask=roots.alphaMask[0];
        if(owner->indexedSourceBound) {
            firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
            if(!proof.build(*avatar,false,false,true) || !nativeSelfIndexedProofCurrent(*owner,proof))
                return reject("self-indexed-main-original-topology-or-palette-changed");
            ticket.indexedAttachment=true; ticket.nativeAttachmentRuns=owner->indexedNativeRuns;
            ticket.preserveDepth=owner->preserveDepth;
        }
        if(ticket.alphaMask ? owner->readyImage.alphaMaskAttachmentDrawCount()!=sourceDraws:
            owner->readyImage.alphaMaskAttachmentDrawCount()!=0)
            return reject("self-diffuse-main-source-family-census");
        for(std::size_t at=0;at<roots.count;++at) {
            ticket.attachmentCookies[at]=reinterpret_cast<std::uintptr_t>(roots.roots[at]);
            ticket.rootFaces[at]=roots.faces[at]; ticket.expectedFaces+=roots.faces[at];
        }
        if(!ticket.valid() || sourceDraws<roots.count || sourceDraws>8 || ticket.sourceFrame!=owner->request.sourceFrame() ||
           !sameImpostorIdentity(ticket.identity,owner->request.identity()))
            return reject("self-simple-main-native-source-census");
        if(allowExplicitSelfPerFacePrims) *allowExplicitSelfPerFacePrims=owner->explicitSelfPerFacePrims;
        return ImpostorSimpleAttachmentMainStatus::Active;
    }
    catch(...) {
        auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        if(owner) owner->simpleAttachmentMainFailed=true;
        try { cancelNativeTerrainSkyPresentation("self-simple-main-target-exception"); } catch(...) {}
        return ImpostorSimpleAttachmentMainStatus::Rejected;
    }
}
bool FiredodoRenderBridge::beginNativeImpostorSelfMixedAttachmentMain(
    const firedodo_native::ImpostorSimpleAttachmentMainTicket& ticket,
    const firedodo_native::ImpostorSimpleAttachmentMainRange* ranges,std::size_t count,bool alphaMask) noexcept
{
    using namespace firedodo_native;
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    const auto reject=[&]() {
        if(owner) owner->simpleAttachmentMainFailed=true;
        try { cancelNativeTerrainSkyPresentation("self-mixed-main-begin-or-range-set-changed"); } catch(...) {}
        return false;
    };
    try {
        LLVOAvatar* avatar=nullptr; FiredodoImpostorSimpleAttachmentRoots roots;
        ImpostorSimpleAttachmentMainTicket current; std::size_t sourceDraws=0;
        if(nativeImpostorSelfSimpleAttachmentMainTarget(avatar,roots,current,sourceDraws)!=ImpostorSimpleAttachmentMainStatus::Active ||
           !owner || !owner->mixedAttachments() || !ticket.mixedFamilies || owner->simpleAttachmentMainFailed ||
           !sameImpostorSimpleAttachmentMainTicket(ticket,current) || count!=sourceDraws) return reject();
        if(!owner->mixedMainArmed) {
            if(alphaMask || !owner->mixedMainCapture.arm(current,ranges,count)) return reject();
            owner->mixedMainArmed=true; owner->simpleAttachmentMainTicket=current;
        }
        else if(!owner->mixedMainCapture.matchesRanges(current,ranges,count)) return reject();
        if(!owner->mixedMainCapture.beginFamily(current,alphaMask)) return reject();
        return true;
    } catch(...) { return reject(); }
}
firedodo_native::ImpostorSimpleAttachmentMainRoute FiredodoRenderBridge::observeNativeImpostorSelfMixedAttachmentMain(
    const firedodo_native::ImpostorSimpleAttachmentMainTicket& ticket,
    const firedodo_native::ImpostorSimpleAttachmentMainRange& range) noexcept
{
    using namespace firedodo_native;
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    try {
        // The local observer proves current roots/faces/indices after the real
        // GL draw. Keep this per-draw bridge boundary scalar and allocation-free.
        if(owner && owner->mixedAttachments() && owner->mixedMainArmed && !owner->simpleAttachmentMainFailed &&
           owner->overrideFrame==LLFrameTimer::getFrameCount() && ticket.mainFrame==owner->overrideFrame &&
           sameImpostorSimpleAttachmentMainTicket(ticket,owner->simpleAttachmentMainTicket)) {
            const auto route=owner->mixedMainCapture.observe(ticket,range,true);
            if(route!=ImpostorSimpleAttachmentMainRoute::Reject) return route;
        }
    } catch(...) {}
    if(owner) owner->simpleAttachmentMainFailed=true;
    try { cancelNativeTerrainSkyPresentation("self-mixed-main-physical-observation-rejected"); } catch(...) {}
    return ImpostorSimpleAttachmentMainRoute::Reject;
}
firedodo_native::ImpostorSimpleAttachmentMainProgress FiredodoRenderBridge::finishNativeImpostorSelfMixedAttachmentMain(
    const firedodo_native::ImpostorSimpleAttachmentMainTicket& ticket,bool alphaMask,bool localProofComplete,
    firedodo_native::ImpostorSimpleAttachmentMainStats& stats) noexcept
{
    using namespace firedodo_native;
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    auto progress=ImpostorSimpleAttachmentMainProgress::Rejected;
    try {
        LLVOAvatar* avatar=nullptr; FiredodoImpostorSimpleAttachmentRoots roots;
        ImpostorSimpleAttachmentMainTicket current; std::size_t sourceDraws=0;
        if(localProofComplete && nativeImpostorSelfSimpleAttachmentMainTarget(avatar,roots,current,sourceDraws)==ImpostorSimpleAttachmentMainStatus::Active &&
           owner && owner->mixedAttachments() && owner->mixedMainArmed && !owner->simpleAttachmentMainFailed &&
           sameImpostorSimpleAttachmentMainTicket(current,ticket)) {
            progress=owner->mixedMainCapture.finishFamily(current,alphaMask);
            stats=owner->mixedMainCapture.stats();
            if(progress==ImpostorSimpleAttachmentMainProgress::Complete &&
               (!validImpostorSimpleAttachmentMainCompletion(current,stats) || stats.expected!=sourceDraws))
                progress=ImpostorSimpleAttachmentMainProgress::Rejected;
            owner->simpleAttachmentMainTicket=current; owner->simpleAttachmentMainStats=stats;
            owner->simpleAttachmentMainReported=progress==ImpostorSimpleAttachmentMainProgress::Complete;
        }
    } catch(...) { progress=ImpostorSimpleAttachmentMainProgress::Rejected; }
    if(owner && progress==ImpostorSimpleAttachmentMainProgress::Rejected) owner->simpleAttachmentMainFailed=true;
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMixedAttachmentMain "
        << (progress==ImpostorSimpleAttachmentMainProgress::Complete?"PASS":
            progress==ImpostorSimpleAttachmentMainProgress::Pending?"PENDING":"FAIL")
        << " frame=" << ticket.mainFrame << " sourceFrame=" << ticket.sourceFrame << " alphaMask=" << alphaMask
        << " excluded=" << stats.excluded << " expected=" << stats.expected << " excludedFaces=" << stats.excludedFaces
        << " expectedFaces=" << stats.expectedFaces << " familyCompletions=" << stats.familyCompletions[0] << ',' << stats.familyCompletions[1]
        << " complete=" << (progress==ImpostorSimpleAttachmentMainProgress::Complete && stats.complete)
        << " GLDrawsUnchanged=1" << LL_ENDL;
    if(progress==ImpostorSimpleAttachmentMainProgress::Rejected)
        try { cancelNativeTerrainSkyPresentation("self-mixed-main-family-or-union-incomplete"); } catch(...) {}
    return progress;
}
void FiredodoRenderBridge::completeNativeImpostorSelfSimpleAttachmentMain(
    const firedodo_native::ImpostorSimpleAttachmentMainTicket& ticket,
    const firedodo_native::ImpostorSimpleAttachmentMainStats& stats,const char* reason) noexcept
{
    using namespace firedodo_native;
    try {
        LLVOAvatar* avatar=nullptr; FiredodoImpostorSimpleAttachmentRoots roots;
        ImpostorSimpleAttachmentMainTicket current; std::size_t sourceDraws=0;
        const auto status=nativeImpostorSelfSimpleAttachmentMainTarget(avatar,roots,current,sourceDraws);
        auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        const bool passed=!ticket.mixedFamilies && status==ImpostorSimpleAttachmentMainStatus::Active && owner &&
            !owner->simpleAttachmentMainReported && sameImpostorSimpleAttachmentMainTicket(current,ticket) &&
            validImpostorSimpleAttachmentMainCompletion(current,stats) && stats.expected==sourceDraws;
        if(owner) {
            owner->simpleAttachmentMainReported=true; owner->simpleAttachmentMainFailed=!passed;
            owner->simpleAttachmentMainTicket=ticket; owner->simpleAttachmentMainStats=stats;
        }
        LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSimpleAttachmentMain " << (passed?"PASS":"FAIL")
            << " frame=" << ticket.mainFrame << " sourceFrame=" << ticket.sourceFrame << " generation=" << ticket.identity.generation
            << " examined=" << stats.examined << " expected=" << stats.expected << " excluded=" << stats.excluded
            << " unrelated=" << stats.unrelated << " expectedFaces=" << stats.expectedFaces << " excludedFaces=" << stats.excludedFaces
            << " alphaMask=" << ticket.alphaMask
            << " expectedRoots=" << stats.expectedRoots << " excludedRoots=" << stats.excludedRoots
            << " excludedRootFaces=" << stats.excludedRootFaces[0] << ',' << stats.excludedRootFaces[1]
            << " missing=" << stats.missing << " unsupported=" << stats.unsupported << " complete=" << (passed && stats.complete)
            << " GLDrawsUnchanged=1 duplicateNativeAttachmentDraws=" << (passed?0:-1)
            << " reason=" << (reason?reason:"") << LL_ENDL;
        if(!passed) cancelNativeTerrainSkyPresentation(reason && *reason?reason:"self-simple-main-exclusion-incomplete");
    }
    catch(...) {
        auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
        if(owner) owner->simpleAttachmentMainFailed=true;
        try { cancelNativeTerrainSkyPresentation("self-simple-main-completion-exception"); } catch(...) {}
    }
}
bool FiredodoRenderBridge::nativeImpostorSelfSceneDepthOverride(const LLUUID& id,const void* lifetime) noexcept
{
    const auto* owner=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    return owner && owner->preserveDepth && nativeImpostorSelfSceneOverride(id,lifetime);
}
void FiredodoRenderBridge::cancelNativeImpostorSelfSceneRequest(const char* reason) noexcept
{
    if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite)) test->fail(reason?reason:"regression-self-request-cancelled");
    try
    {
    auto* owner=static_cast<NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest); if(!owner) return;
    // Fixed copy preserves diagnostics passed from the owner without allocating.
    std::array<char,128> diagnostic{};
    const char* value=reason?reason:"self-scene-cancelled";
    for(std::size_t at=0;at+1<diagnostic.size() && value[at];++at) diagnostic[at]=value[at];
    const bool issued=owner->overrideFrame!=0;
    owner->request.cancel(diagnostic.data());
    delete owner; mNativeImpostorSelfSceneRequest=nullptr;
    if(issued) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",false);
    LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorSelfScene FAIL reason=" << diagnostic.data() << " atlasProducerWaits=0" << LL_ENDL;

    }
    catch(...) {   }
}

bool FiredodoRenderBridge::runNativeAvatarDiagnostic(
    const firedodo_native::AvatarSnapshot& snapshot,
    const firedodo_native::AvatarFrameView& view,
    const firedodo_native::TerrainLightingParameters* lightingParameters)
{
    // All rigid eyes and opaque body draws are staged once and lit at the same late-lighting
    // boundary as the terrain and other meshes, before native water and DLSS.
    if(!nativeTerrainSkyPresentationIncludesAvatar() || !snapshot.ready() ||
       !view.valid(snapshot.draws().size()) || !lightingParameters || !lightingParameters->valid() ||
       !nativeTerrainSkyPresentationMatches(snapshot.identity().frame,view.width,view.height))
        return false;
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
    if(!layers)
    {
        layers=new NativeTerrainSkyTreeLayerSet();
        layers->frame=snapshot.identity().frame; layers->width=view.width; layers->height=view.height;
        mNativeTerrainSkyTreeLayers=layers;
    }
    if(layers->frame!=snapshot.identity().frame || layers->width!=view.width ||
       layers->height!=view.height || layers->avatarBodyLayerCount()!=0 ||
       layers->owners.size()+layers->grassOwners.size()>=firedodo_native::LitSceneLayerSet::capacity-1)
    {
        LL_WARNS("Firedodo") << "NativeAvatarOnce rejected stale, duplicate or excessive geometry layer." << LL_ENDL;
        return false;
    }
    auto candidate=std::make_unique<NativeGrassDiagnosticOwner>();
    for(std::size_t index=0;index<snapshot.draws().size();++index)
    {
        if(snapshot.draws()[index].body) ++candidate->avatarBodyDrawCount;
        else ++candidate->avatarRigidDrawCount;
        candidate->avatarClothDrawCount+=view.matrices[index].cloth?1u:0u;
    }
    candidate->avatarRenderer=std::make_unique<firedodo_native::AvatarRenderer>();
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR; config.emissive=true;
    std::string diagnostics;
    HRESULT hr=candidate->avatarRenderer->create(device,queue,config,snapshot,&diagnostics);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeAvatarOnce creation failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    auto* owner=candidate.get();
    layers->grassOwners.push_back(std::move(candidate));
    owner->frame=snapshot.identity().frame; owner->revision=snapshot.identity().revision;
    owner->width=view.width; owner->height=view.height;
    auto& renderer=*owner->avatarRenderer;
    const auto fail=[&](const char* stage)
    {
        LL_WARNS("Firedodo") << "NativeAvatarOnce FAIL frame=" << owner->frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    };
    hr=renderer.record(snapshot,view);
    if(SUCCEEDED(hr)) hr=renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.create(device,renderer.output(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=readback.record(renderer.readbackCommands(),renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,renderer.depthOutput(),view.width,view.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(renderer.readbackCommands(),renderer.depthOutput());
    if(FAILED(hr)) return fail("material-record");
    hr=renderer.submit();
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-submit"); }
    owner->submitted=true; hr=renderer.wait(5000);
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-retire"); }
    owner->submitted=false;
    std::array<firedodo_native::CloudReadbackStats,4> materialStats{};
    firedodo_native::CloudReadbackStats depthStats;
    const std::uint64_t pixels=std::uint64_t(view.width)*view.height;
    for(unsigned index=0;index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.inspect(materialStats[index]);
        if(FAILED(hr) || !materialStats[index].finite || materialStats[index].pixels!=pixels)
            return fail("material-inspect");
    }
    hr=owner->depthReadback.inspect(depthStats);
    if(FAILED(hr) || !depthStats.finite || depthStats.pixels!=pixels ||
       depthStats.minimum<0.f || depthStats.maximum>1.f) return fail("depth-inspect");
    firedodo_native::Frame frame;
    frame.number=owner->frame; frame.reset=firedodo_native::Reset::FirstFrame;
    frame.preExposure=lightingParameters->preExposure;
    firedodo_native::TerrainSceneInput sceneInput;
    owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
    owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
    owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
    hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),frame,{view.width,view.height},
        sceneInput,owner->coverage())?S_OK:E_INVALIDARG;
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
    if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
    if(SUCCEEDED(hr))
    {
        owner->sceneSubmitted=true; hr=owner->sceneCommands->wait(5000);
        if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
    }
    if(FAILED(hr))
    {
        owner->uncertain=owner->sceneCommands->poisoned(); return fail("scene-transfer");
    }
    LL_INFOS("Firedodo") << "NativeAvatarOnce PASS frame=" << owner->frame
        << " extent=" << view.width << 'x' << view.height << " draws=" << snapshot.draws().size()
        << " vertices=" << snapshot.vertices().size() << " indices=" << snapshot.indices().size()
        << " textures=" << snapshot.textures().size() << " coverage=" << owner->coverage()
        << " bodyDraws=" << owner->avatarBodyDrawCount << " rigidDraws=" << owner->avatarRigidDrawCount
        << " clothDraws=" << owner->avatarClothDrawCount
        << " emissiveNonzero=" << materialStats[3].nonzeroPixels
        << " path=owned-system-avatar,native-adjacent-palette45-skinning,linked-cloth,raw-alpha-cutoff,four-material-mrt,scene-owned-depth,late-native-lighting" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::runNativeImpostorDiagnostic(
    const firedodo_native::ImpostorBillboardFrame& snapshot,
    const firedodo_native::TerrainLightingParameters* lightingParameters)
{
    // Retired native cache leases remain in this consumer through the shared
    // scene fence. No GL cache pixels or producer waits are used.
    if(!nativeTerrainSkyPresentationIncludesAvatar() || !snapshot.valid() || !lightingParameters || !lightingParameters->valid() ||
       !nativeTerrainSkyPresentationMatches(snapshot.frame,snapshot.width,snapshot.height))
        return false;
    const bool nativeSceneProbes=gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes");
    if(nativeSceneProbes && !std::all_of(snapshot.draws.begin(),snapshot.draws.end(),
        [](const auto& draw){return draw.image.nativeSceneProbeCompatible();}))
    {
        const char* reason="native-scene-probes-excludes-unproven-cached-impostor-lighting";
        LL_WARNS("Firedodo") << "NativeSceneProbes REJECT frame=" << snapshot.frame << " reason=" << reason
            << " probeImageImports=0" << LL_ENDL;
        cancelNativeTerrainSkyPresentation(reason);return false;
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
    if(!layers)
    {
        layers=new NativeTerrainSkyTreeLayerSet();
        layers->frame=snapshot.frame; layers->width=snapshot.width; layers->height=snapshot.height;
        mNativeTerrainSkyTreeLayers=layers;
    }
    if(layers->frame!=snapshot.frame || layers->width!=snapshot.width ||
       layers->height!=snapshot.height || layers->impostorCount()!=0 ||
       layers->owners.size()+layers->grassOwners.size()>=firedodo_native::LitSceneLayerSet::capacity-1)
    {
        LL_WARNS("Firedodo") << "NativeImpostorOnce rejected stale, duplicate or excessive geometry layer." << LL_ENDL;
        return false;
    }
    auto candidate=std::make_unique<NativeGrassDiagnosticOwner>();
    candidate->impostorDrawCount=snapshot.draws.size();
    candidate->nativeSceneImpostorCompatible=nativeSceneProbes;
    candidate->impostorDepthDrawCount=static_cast<std::size_t>(std::count_if(snapshot.draws.begin(),snapshot.draws.end(),
        [](const auto& draw) { return draw.depthCamera.enabled; }));
    candidate->impostorRenderer=std::make_unique<firedodo_native::NativeImpostorBillboardFrame>();
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR; config.emissive=true;
    std::string diagnostics;
    HRESULT hr=candidate->impostorRenderer->create(device,queue,config,snapshot,&diagnostics);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeImpostorOnce creation failed hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    const auto* self=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    auto* world=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    if(world && world->indexedSourceBound) {
        const auto target=std::find_if(snapshot.draws.begin(),snapshot.draws.end(),[&](const auto& draw) {
            return firedodo_native::sameImpostorIdentity(draw.image.identity(),world->readyImage.identity()) &&
                draw.image.sourceFrame()==world->readyImage.sourceFrame();
        });
        if(target==snapshot.draws.end() || !target->image.indexedSourcePacket() ||
           target->image.indexedSourcePacket()!=world->readyImage.indexedSourcePacket()) {
            LL_WARNS("Firedodo") << "NativeImpostorOnce rejected indexed world consumer lease substitution." << LL_ENDL;
            return false;
        }
    }
    const auto worldDraw=world && world->observationEnabled?std::find_if(snapshot.draws.begin(),snapshot.draws.end(),
        [&](const auto& draw) {
            const auto& key=world->observationKey; const auto& id=draw.image.identity();
            return key.valid() && key.identity==firedodo_native::NativeRegressionIdentity{id.avatar,id.resource,id.generation,id.backend} &&
                draw.image.sourceFrame()==key.sourceFrame;
        }):snapshot.draws.end();
    if(self && !self->observationDirectory.empty() && snapshot.draws.size()==1 &&
       firedodo_native::sameImpostorIdentity(self->observationIdentity,snapshot.draws[0].image.identity())) {
        auto observation=std::make_unique<firedodo_native::NativeImpostorSourceObservation>();
        std::string reason;
        const auto observed=observation->create(device,snapshot.draws[0].image,&reason);
        if(SUCCEEDED(observed)) {
            candidate->impostorObservation=std::move(observation);
            candidate->impostorObservationDirectory=self->observationDirectory;
        } else LL_WARNS("Firedodo") << "NativeImpostorObservation native unavailable stage=create diagnostic=" << reason << LL_ENDL;
    }
    if(world && worldDraw!=snapshot.draws.end()) {
        try {
        auto observation=std::make_unique<firedodo_native::NativeImpostorSourceObservation>();
        std::string reason;
        const auto observed=observation->create(device,worldDraw->image,&reason);
        if(SUCCEEDED(observed)) {
            candidate->impostorObservation=std::move(observation);
            candidate->impostorObservationDirectory=world->observationDirectory;
        } else world->publishObservation(true,("native-source-observation-create-failed: "+reason).c_str());
        } catch(...) { world->publishObservation(true,"native-source-observation-create-exception"); }
    }
    auto* owner=candidate.get();
    layers->grassOwners.push_back(std::move(candidate));
    owner->frame=snapshot.frame; owner->revision=snapshot.frame;
    owner->width=snapshot.width; owner->height=snapshot.height;
    auto& renderer=*owner->impostorRenderer;
    const auto fail=[&](const char* stage)
    {
        LL_WARNS("Firedodo") << "NativeImpostorOnce FAIL frame=" << owner->frame
            << " stage=" << stage << " hr=0x" << std::hex << hr << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    };
    hr=renderer.record();
    if(SUCCEEDED(hr)) hr=renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.create(device,renderer.output(index),snapshot.width,snapshot.height);
        if(SUCCEEDED(hr)) hr=readback.record(renderer.readbackCommands(),renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,renderer.depthOutput(),snapshot.width,snapshot.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(renderer.readbackCommands(),renderer.depthOutput());
    if(FAILED(hr)) return fail("material-record");
    if(owner->impostorObservation) {
        const auto observed=owner->impostorObservation->record(renderer.readbackCommands());
        if(world && worldDraw!=snapshot.draws.end()) {
            world->observationRecordAttempted=true; world->observationRecordResult=observed;
            if(FAILED(observed)) world->publishObservation(false,"native-source-observation-record-failed");
        }
        if(FAILED(observed)) LL_WARNS("Firedodo") << "NativeImpostorObservation native unavailable stage=record hr=0x"
            << std::hex << observed << std::dec << LL_ENDL;
    }
    owner->submitted=true; hr=renderer.submit();
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-submit"); }
    hr=renderer.wait(5000);
    if(FAILED(hr)) { owner->uncertain=renderer.poisoned(); return fail("material-retire"); }
    owner->submitted=false;
    if(world && world->exclusionArmed) {
        try {
            const auto key=worldDraw!=snapshot.draws.end()?world->exclusionKey(worldDraw->image):firedodo_native::ImpostorWorldObservationKey{};
            std::size_t target=0,depth=0;
            for(const auto& draw:snapshot.draws) {
                const auto& id=draw.image.identity();
                if(key.identity==firedodo_native::NativeRegressionIdentity{id.avatar,id.resource,id.generation,id.backend} &&
                   firedodo_native::sameImpostorIdentity(draw.identity,id) && draw.image.sourceFrame()==key.sourceFrame) {
                    ++target; depth+=draw.depthCamera.enabled?1u:0u;
                }
            }
            world->exclusion.sealMain(snapshot.frame,key,target,depth,world->readyImage.valid(),
                !owner->submitted && !owner->uncertain,
#if !LL_WINDOWS
                nativeWorldObservedAttachmentsCurrent(*world));
#else
                !world->hasMaskAttachments() && !world->indexedSourceBound && !world->perFacePrimProfile() &&
                nativeImpostorCurrentAttachmentsMatch(world->id,world->lifetime,world->simpleAttachments,
                    world->mixedAttachments(),false,false,world->simplePerFacePrimPermission(),world->maskPerFacePrimPermission()));
#endif
        } catch(...) { if(!world->exclusionFailure) world->exclusionFailure="world-exclusion-main-consumer-exception"; }
    }
    if(owner->impostorObservation) {
        firedodo_native::ImpostorObservationPixels observed; std::string reason;
        const auto copied=owner->impostorObservation->copy(observed,true,&reason);
        const bool saved=SUCCEEDED(copied) && firedodo_native::writeImpostorObservation(
            owner->impostorObservationDirectory,"native-source",observed,&reason);
        if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
           test && self && test->matches(self->id,self->lifetime) &&
           firedodo_native::sameImpostorIdentity(test->glIdentity,snapshot.draws[0].image.identity())) {
            auto& artifact=test->artifacts[test->index()];
            if(SUCCEEDED(copied) && test->glSource.valid()) {
                artifact.comparison=firedodo_native::compareNativeRegressionSource(test->glSource,observed);
                artifact.sourceCompared=true;
                test->saveSourceImage("native-source",observed,artifact.nativeSourceImage);
            } else artifact.diagnostic="native-source-observation-unavailable: "+reason;
            test->glSource={}; test->publish(false);
        }
        if(world && worldDraw!=snapshot.draws.end()) {
            try {
            auto& main=world->observationMain;
            const auto& image=worldDraw->image; const auto& id=image.identity();
            main.source.identity={id.avatar,id.resource,id.generation,id.backend};
            main.source.sourceFrame=image.sourceFrame(); main.source.avatarCookie=reinterpret_cast<std::uintptr_t>(world->lifetime);
            main.source.width=image.extent().width; main.source.height=image.extent().height;
            main.source.preserveDepth=world->request.preserveDepth();
            main.source.planarWorldMask=world->planarMask();
            main.source.mixedWorldAttachments=world->mixedAttachments();
            if(main.source.mixedWorldAttachments) main.source.mixedRootAlphaMask=world->simpleAttachments.alphaMask;
            main.source.metadata.rootCount=world->simpleAttachments.count; main.source.metadata.rootFaces=world->simpleAttachments.faces;
            main.source.metadata.meshRoots=image.simpleAttachmentMeshRootCount();
            main.source.metadata.geometry={image.simpleAttachmentDrawCount(),image.simpleAttachmentVertexCount(),image.simpleAttachmentIndexCount(),
                image.simpleAttachmentMeshDrawCount(),image.simpleAttachmentMeshVertexCount(),image.simpleAttachmentMeshIndexCount()};
            main.source.attachmentAlphaMask=world->alphaMaskAttachments();
            main.source.alphaMaskAttachmentDrawMask=image.alphaMaskAttachmentDrawMask();
            main.source.alphaMaskAttachmentDraws=image.alphaMaskAttachmentDrawCount();
            main.source.alphaMaskAttachmentCutoffs=image.alphaMaskAttachmentCutoffs();
            if(world->indexedSourceBound || world->perFacePrimProfile()) main.source=world->exclusionKey(image);
            main.readyFrame=world->request.readyFrame(); main.mainFrame=snapshot.frame;
            main.targetDraws=static_cast<std::size_t>(std::count_if(snapshot.draws.begin(),snapshot.draws.end(),[&](const auto& draw) {
                return firedodo_native::sameImpostorIdentity(draw.identity,image.identity()) && draw.image.sourceFrame()==image.sourceFrame();
            }));
            main.naturalImpostor=nativeImpostorWorldAvatar(world->id,world->lifetime,nullptr,world->simplePerFacePrimPermission(),world->maskPerFacePrimPermission())!=nullptr &&
                world->request.activeRenderFrame(snapshot.frame,reinterpret_cast<std::uintptr_t>(world->lifetime));
#if !LL_WINDOWS
            main.attachmentsUnchanged=nativeWorldObservedAttachmentsCurrent(*world);
#else
            main.attachmentsUnchanged=!world->hasMaskAttachments() && !world->indexedSourceBound && !world->perFacePrimProfile() &&
                nativeImpostorCurrentAttachmentsMatch(world->id,world->lifetime,world->simpleAttachments,
                    world->mixedAttachments(),false,false,world->simplePerFacePrimPermission(),world->maskPerFacePrimPermission());
#endif
            main.sourceLeaseRetired=image.valid(); main.consumerRetired=!owner->submitted && !owner->uncertain;
            main.depthCamera=!world->request.preserveDepth()?worldDraw->depthCamera.enabled:
                worldDraw->depthCamera.enabled && image.depth() && image.depthCamera().enabled;
            world->observationSavedNative=saved; world->observationCopyResult=copied;
            if(saved && world->observationSavedGL) {
                world->observationComparison=firedodo_native::compareImpostorWorldObservationSource(
                    world->observationKey,main,world->glObservation,observed);
                world->observationCompared=true;
                world->observationDiagnostic=world->observationComparison.diagnostic;
            } else if(world->observationDiagnostic.empty())
                world->observationDiagnostic="source-observation-files-unavailable: "+reason;
            if(saved && world->shaderDepthSaved && world->observationSavedGL) {
                try {
                auto shaderPixels=world->glObservation; shaderPixels.depth=std::move(world->shaderGLDepth);
                world->shaderDepthComparison=firedodo_native::compareImpostorWorldObservationSource(
                    world->observationKey,main,shaderPixels,observed);
                world->shaderDepthCompared=true; world->shaderDepthDiagnostic=world->shaderDepthComparison.diagnostic;
                } catch(...) {
                    world->shaderDepthCompared=false; world->shaderDepthFailure="native-shader-depth-comparison-exception";
                }
            }
            world->glObservation={}; world->shaderGLDepth={}; world->publishObservation(true);
            } catch(...) { world->glObservation={}; world->shaderGLDepth={};
                world->publishObservation(true,"native-source-observation-compare-exception"); }
        }
        const auto& observedDraw=world && worldDraw!=snapshot.draws.end()?*worldDraw:snapshot.draws[0];
        LL_INFOS("Firedodo") << "NativeImpostorObservation native mainFrame=" << snapshot.frame
            << " sourceFrame=" << observedDraw.image.sourceFrame()
            << " generation=" << observedDraw.image.identity().generation << " saved=" << saved
            << " diagnostic=" << reason << " directory=" << owner->impostorObservationDirectory
            << " sourceLeaseRetired=1 terminalFenceRetired=1 extraGpuSubmissions=0 renderedImageInputs=0" << LL_ENDL;
    }
    std::array<firedodo_native::CloudReadbackStats,4> materialStats{};
    firedodo_native::CloudReadbackStats depthStats;
    const std::uint64_t pixels=std::uint64_t(snapshot.width)*snapshot.height;
    for(unsigned index=0;index<4;++index)
    {
        auto& readback=index==3?owner->emissiveReadback:owner->readbacks[index];
        hr=readback.inspect(materialStats[index]);
        if(FAILED(hr) || !materialStats[index].finite || materialStats[index].pixels!=pixels)
            return fail("material-inspect");
    }
    hr=owner->depthReadback.inspect(depthStats);
    if(FAILED(hr) || !depthStats.finite || depthStats.pixels!=pixels ||
       depthStats.minimum<0.f || depthStats.maximum>1.f) return fail("depth-inspect");
    firedodo_native::Frame frame;
    frame.number=owner->frame; frame.reset=firedodo_native::Reset::FirstFrame;
    frame.preExposure=lightingParameters->preExposure;
    firedodo_native::TerrainSceneInput sceneInput;
    owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
    owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
    owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
    hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),frame,{snapshot.width,snapshot.height},
        sceneInput,owner->coverage())?S_OK:E_INVALIDARG;
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
    if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
    if(SUCCEEDED(hr)) { owner->sceneSubmitted=true; hr=owner->sceneCommands->submit(); }
    if(SUCCEEDED(hr))
    {
        owner->sceneSubmitted=true; hr=owner->sceneCommands->wait(5000);
        if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
    }
    if(FAILED(hr))
    {
        owner->uncertain=owner->sceneCommands->poisoned(); return fail("scene-transfer");
    }
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorOnce PASS frame=" << owner->frame
        << " extent=" << snapshot.width << 'x' << snapshot.height << " draws=" << snapshot.draws.size()
        << " coverage=" << owner->coverage() << " emissiveNonzero=" << materialStats[3].nonzeroPixels
        << " depthPreservingDraws=" << owner->impostorDepthDrawCount
        << " GLAtlasUploads=0 GLDepthUploads=0 atlasProducerWaits=0"
        << " path=retired-native-cache,typed-planar-or-source-ray-depth,shared-gbuffer-depth,late-native-lighting"
        << LL_ENDL;
    return true;
}

// </FS:Firedodo>
