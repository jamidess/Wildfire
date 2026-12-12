// <FS:Firedodo>
// firedodo_native_world_diagnostics.cpp
// Native D3D12 World Object Registry, Reflection Probe publication/updates, and Continuous World diagnostic validation.

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge_internal.h"

bool FiredodoRenderBridge::nativeImpostorDefaultProbePublication(std::array<std::uint64_t,9>& tokens) const
{
    tokens={};
#if !LL_WINDOWS
    firedodo_native::ReflectionProbeGpuSourceInputs inputs;
    std::shared_ptr<const firedodo_native::ReflectionProbePublishedGeneration> publication;
    if(!selectNativeDefaultProbeForOrdinary(static_cast<const NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource),
        mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this,inputs,publication)) return false;
    const auto& id=publication->identity;
    tokens={{id.backend,id.provider,id.epoch,id.defaultProbe,id.queue,id.fence,
        publication->generation,publication->radiance.info().resource,publication->irradiance.info().resource}};
    return true;
#else
    return false;
#endif
}

bool FiredodoRenderBridge::nativeImpostorSceneProbePolicy(std::array<std::uint64_t,5>& scope,U64& revision) const
{
    scope={};revision=0;
    const auto* owner=static_cast<const NativeLocalProbeUpdateOwner*>(mNativeLocalProbeUpdate);
    if(!gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes") || !owner || owner->invalidated ||
        !owner->registry || !owner->device || owner->device!=mD3D12Device || owner->queue!=mD3D12Queue ||
        owner->scope.backendEpoch!=mNativeImpostorBackendEpoch ||
        owner->scope.source.managerEpoch!=gPipeline.mReflectionMapManager.firedodoSourceEpoch() ||
        !owner->allScheduledSourcesComplete())return false;
    scope={{owner->scope.source.managerEpoch,mNativeImpostorBackendEpoch,
        reinterpret_cast<std::uintptr_t>(mD3D12Device),reinterpret_cast<std::uintptr_t>(mD3D12Queue),
        reinterpret_cast<std::uintptr_t>(this)}};
    revision=owner->registry->completedPolicyRevision();return revision!=0;
}

bool FiredodoRenderBridge::nativeTerrainSkyDefaultProbeInputsAvailable(U64 frame) const
{
    using namespace firedodo_native;
    const auto* owner=static_cast<const NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(owner && owner->nativeSceneProbesRequested)
    {
        const auto metadata=owner->nativeOpaqueInputs.metadata();
        return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyRelightingComplete && !owner->uncertain &&
            owner->frame==frame && nativeSceneProbeScopeCurrent(*owner,static_cast<ID3D12Device*>(mD3D12Device),
                static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch) &&
            owner->nativeOpaquePbrLighting.validFor(frame,&metadata);
    }
#if !LL_WINDOWS
    const auto* source=static_cast<const NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource);
    if(!owner || !source || !mNativeTerrainSkyPresentationArmed || !mNativeTerrainSkyRelightingComplete ||
        owner->uncertain || owner->frame!=frame || !owner->nativeOpaquePublication ||
        !source->producer.created() || source->producer.poisoned() || gCubeSnapshot ||
        !LLPipeline::sReflectionProbesEnabled) return false;
    const auto current=nativeDefaultProbeViewerScope(mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this);
    const auto& inputs=owner->nativeOpaqueInputs;
    const auto metadata=inputs.metadata();
    return reflectionProbeViewerPublicationValid(source->scope,current,source->producer.policy().identity(),
            owner->nativeOpaquePublication) && inputs.matchesDevice(reinterpret_cast<ID3D12Device*>(mD3D12Device)) &&
        inputs.radiance.matches(owner->nativeOpaquePublication->radiance) &&
        inputs.irradiance.matches(owner->nativeOpaquePublication->irradiance) &&
        owner->nativeOpaquePbrLighting.validFor(frame,&metadata);
#else
    return false;
#endif
}

bool FiredodoRenderBridge::nativeTerrainSkySceneProbeInputsAvailable(U64 frame) const
{
    const auto* owner=static_cast<const NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    return owner && owner->nativeSceneProbesRequested && nativeTerrainSkyDefaultProbeInputsAvailable(frame);
}

bool FiredodoRenderBridge::runNativeSkyTerrainWaterDLSSPresentation(
    const firedodo_native::WaterSnapshot& snapshot,
    const firedodo_native::WaterFrameView& view,
    const firedodo_native::WaterSceneInputSnapshot* scene,
    bool optics,
    const firedodo_native::WaterLightingSnapshot* lighting,
    const firedodo_native::WaterProbeSnapshot* probe,
    const firedodo_native::WaterProbeArraySnapshot* localProbes,
    const firedodo_native::WaterProbeVolumeSnapshot* probeVolume,
    bool probeParallax,
    const firedodo_native::WaterIrradianceArraySnapshot* irradiance,
    const firedodo_native::WaterShadowSnapshot* shadow,
    bool contactShadow,const firedodo_native::WaterSceneSampling* nativeSampling)
{
    pollNativeWaterNormalFrameDiagnostic();
    if(mNativeWaterNormalFrameJob) {
        LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce rejected: background normal-frame job still owns the private renderer." << LL_ENDL;
        return stageNativeTerrainSkyWater(nullptr);
    }
    if(!snapshot.ready() || !view.valid(snapshot.draws().size()))
    {
        LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce rejected invalid water snapshot or view." << LL_ENDL;
        return stageNativeTerrainSkyWater(nullptr);
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue)
    {
        LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce rejected unavailable D3D12 backend." << LL_ENDL;
        return stageNativeTerrainSkyWater(nullptr);
    }

    auto* terrainOwner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    const bool underwater=snapshot.parameters().underwater;
    const auto* nativeShadows=terrainOwner && !underwater?terrainOwner->directionalShadows.get():nullptr;
    if(!terrainOwner || !mNativeTerrainSkyPresentationArmed || !mNativeTerrainSkyRelightingComplete ||
       terrainOwner->frame!=snapshot.identity().frame || terrainOwner->uncertain ||
       terrainOwner->directionalShadowSubmitted || (!underwater && (!shadow || !shadow->ready() || shadow->hasDepth())) ||
       scene || !optics || !nativeSampling || !nativeSampling->captured || !nativeSampling->valid() ||
       !terrainOwner->waterHaze || !terrainOwner->waterHaze->ready() || terrainOwner->waterHaze->recorded() ||
       terrainOwner->waterHaze->frame()!=snapshot.identity().frame ||
       terrainOwner->waterHaze->extent().width!=view.width || terrainOwner->waterHaze->extent().height!=view.height ||
       !terrainOwner->waterExclusion || !terrainOwner->waterExclusion->ready() ||
       terrainOwner->waterExclusion->frame()!=snapshot.identity().frame ||
       terrainOwner->waterExclusion->extent().width!=view.width ||
       terrainOwner->waterExclusion->extent().height!=view.height ||
       (!underwater && (!firedodo_native::directionalShadowForwardInputsValid(
            reinterpret_cast<ID3D12Device*>(mD3D12Device),snapshot.identity().frame,nativeShadows) ||
       !nativeShadows)))
    {
        const char* reason="missing-stale-or-invalid-native-water-optical-inputs-or-shadow-generation";
        LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce water rejected frame="
            << snapshot.identity().frame << " reason=" << reason << LL_ENDL;
        cancelNativeTerrainSkyPresentation(reason);
        return false;
    }

    if(!releaseNativeWaterDiagnostic(5000))
    {
        LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce failed to release prior native water diagnostic." << LL_ENDL;
        return stageNativeTerrainSkyWater(nullptr);
    }

    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    firedodo_native::TerrainPipelineConfig config;
    config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
    config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    std::string diagnostics;
    static LLCachedControl<bool> hybridBackground(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterHybridBackground",false);
    if(hybridBackground())
    {
        cancelNativeTerrainSkyPresentation("native-water-optical-inputs-require-native-background");
        return false;
    }
    firedodo_native::NativeWaterSceneInputs inputs;
    HRESULT hr=inputs.capture(device,snapshot.identity().frame,snapshot.identity().revision,
        {view.width,view.height},terrainOwner->waterExclusion->texture(),*nativeSampling);
    auto candidate=std::make_unique<firedodo_native::NativeWaterSceneRecorder>();
    const auto* ordinaryDefaults=!underwater && terrainOwner->nativeOpaquePublication?
        &terrainOwner->nativeOpaqueInputs:nullptr;
    if(ordinaryDefaults && !nativeTerrainSkyDefaultProbeInputsAvailable(snapshot.identity().frame))
    {
        cancelNativeTerrainSkyPresentation("native-water-default-publication-scope-changed");return false;
    }
    std::shared_ptr<firedodo_native::NativeOrdinaryProbeResources> ordinaryProbes;
    if(!underwater && terrainOwner->nativeSceneProbesRequested)
    {
        ordinaryProbes=nativeSceneProbeResources(*terrainOwner,device,static_cast<ID3D12CommandQueue*>(mD3D12Queue),
            mNativeImpostorBackendEpoch,diagnostics,true);
        if(!ordinaryProbes){cancelNativeTerrainSkyPresentation(diagnostics.c_str());return false;}
    }
    if(SUCCEEDED(hr)) hr=candidate->create(device,config,snapshot,view,inputs,&diagnostics,
        lighting,probe,localProbes,probeVolume,probeParallax,irradiance,shadow,contactShadow,
        nativeShadows,terrainOwner->waterExclusion,false,terrainOwner->waterHaze,nullptr,nullptr,
        ordinaryProbes?nullptr:ordinaryDefaults,{},nullptr,ordinaryProbes);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce water staging failed hr=0x"
            << std::hex << hr << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        cancelNativeTerrainSkyPresentation("native-water-optical-recorder-creation-failed");
        return false;
    }
    terrainOwner->nativeWater=std::move(candidate);
    LL_INFOS("Firedodo") << "NativeWaterOpticalInputs STAGED frame=" << snapshot.identity().frame
        << " nativeMaps=" << terrainOwner->nativeWater->nativeDirectionalShadows()
        << " shadowDepthUploads=" << terrainOwner->nativeWater->shadowDepthUploadCount()
        << " sceneImageUploads=" << terrainOwner->nativeWater->sceneUploadCount()
        << " nativeDefaults=" << terrainOwner->nativeWater->nativeDefaultProbes()
        << " defaultProbeUploads=" << terrainOwner->nativeWater->defaultProbeUploadCount()
        << " defaultGeneration=" << (ordinaryDefaults?terrainOwner->nativeOpaquePublication->generation:0)
        << " casterDraws=" << terrainOwner->directionalShadowCasterDraws
        << " avatarCasterDraws=" << terrainOwner->directionalAvatarShadowCasters.draws
        << " underwater=" << underwater << " enabled=" << (nativeShadows && nativeShadows->parameters().enabled)
        << " contactShadows=" << contactShadow
        << " path=" << (underwater?"native-underwater-refraction-fog":"native-pre-water-hdr-depth,native-exclusion-mask,retained-native-four-cascade-maps")
        << LL_ENDL;
    return stageNativeTerrainSkyWater(nullptr);
}

bool FiredodoRenderBridge::completeSkyTerrainDLSSPresentation(void* waterResource)
{
    if(mNativeImpostorWorldDepthDiscoveryFrame) {
        cancelNativeImpostorWorldPreparation("world-depth-no-executed-natural-target",true);
        return false;
    }
    const auto* warm=static_cast<const NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
    if(warm && warm->readyImage.valid() && (!warm->mainCaptured ||
       !warm->request.activeRenderFrame(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(warm->lifetime)))) {
        cancelNativeImpostorWorldPreparation("world-warm-final-avatar-pass-not-complete",true);
        return false;
    }
    if(warm && warm->readyImage.valid() &&
       (!nativeImpostorCurrentAttachmentsMatch(warm->id,warm->lifetime,warm->simpleAttachments,warm->mixedAttachments(),false,false,
            warm->simplePerFacePrimPermission(),warm->maskPerFacePrimPermission()) ||
#if !LL_WINDOWS
        (warm->perFacePrimProfile() && !nativeWorldObservedAttachmentsCurrent(*warm)))) {
#else
        warm->perFacePrimProfile())) {
#endif
        cancelNativeImpostorWorldPreparation("world-warm-final-attachment-root-set-changed",true);
        return false;
    }
    if(warm && warm->readyImage.valid() && !nativeImpostorAttachmentMeshCensusMatches(warm->simpleAttachments,warm->readyImage)) {
        cancelNativeImpostorWorldPreparation("world-warm-final-mesh-source-census-changed",true); return false;
    }
    const bool worldDepthRequired=warm && warm->readyImage.valid() && warm->request.preserveDepth();
    const std::size_t worldMeshRoots=warm && warm->readyImage.valid()?warm->readyImage.simpleAttachmentMeshRootCount():0;
    const std::size_t worldMeshDraws=warm && warm->readyImage.valid()?warm->readyImage.simpleAttachmentMeshDrawCount():0;
    const std::size_t worldMeshVertices=warm && warm->readyImage.valid()?warm->readyImage.simpleAttachmentMeshVertexCount():0;
    const std::size_t worldMeshIndices=warm && warm->readyImage.valid()?warm->readyImage.simpleAttachmentMeshIndexCount():0;
    const auto* selfMeshSource=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    const bool selfMeshSourceReady=selfMeshSource && selfMeshSource->overrideFrame==static_cast<U64>(LLFrameTimer::getFrameCount()) && selfMeshSource->readyImage.valid();
    auto* regression=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite);
    const bool regressionPresentation=regression && regression->token.valid() && selfMeshSourceReady &&
        regression->avatar==selfMeshSource->id && regression->lifetime==selfMeshSource->lifetime;
    firedodo_native::NativeRegressionEvent regressionFinal;
    if(regressionPresentation) regressionFinal=regression->event(firedodo_native::NativeRegressionStage::Final,
        selfMeshSource->readyImage.identity(),selfMeshSource->request.sourceFrame(),selfMeshSource->overrideFrame,
        regression->metadata(selfMeshSource->readyImage));
    const std::size_t selfMeshRoots=selfMeshSourceReady?selfMeshSource->readyImage.simpleAttachmentMeshRootCount():0;
    const std::size_t selfMeshDraws=selfMeshSourceReady?selfMeshSource->readyImage.simpleAttachmentMeshDrawCount():0;
    const std::size_t selfMeshVertices=selfMeshSourceReady?selfMeshSource->readyImage.simpleAttachmentMeshVertexCount():0;
    const std::size_t selfMeshIndices=selfMeshSourceReady?selfMeshSource->readyImage.simpleAttachmentMeshIndexCount():0;
    const U64 worldDepthSourceFrame=worldDepthRequired?warm->request.sourceFrame():0;
    const std::size_t worldSimpleAttachmentRoots=warm && warm->readyImage.valid()?warm->simpleAttachments.count:0;
    const std::size_t worldSimpleAttachmentDraws=warm && warm->readyImage.valid()?warm->readyImage.simpleAttachmentDrawCount():0;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || !mNativeTerrainSkyPresentationArmed) return false;
    if(owner->class2SkyRejected) {
        cancelNativeTerrainSkyPresentation("world-cpu-sky-observation-rejected");return false;
    }

    const bool includeSkyTerrainTreePresent=mNativeTerrainSkyPresentationIncludesTree;
    const bool includeSkyTerrainGrassPresent=mNativeTerrainSkyPresentationIncludesGrass;
    const bool includeSkyTerrainWaterPresent=mNativeTerrainSkyPresentationIncludesWater;
    const bool includeSkyTerrainVegetationPresent=includeSkyTerrainTreePresent ||
        includeSkyTerrainGrassPresent;

    auto* stagedSky=static_cast<firedodo_native::SpecialSceneFrameOwner*>(mNativeTerrainSkyScene);
    auto* stagedTrees=includeSkyTerrainVegetationPresent?
        static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers):nullptr;
    const std::size_t stagedTreeCount=stagedTrees?stagedTrees->owners.size():0;
    const std::size_t stagedGrassCount=stagedTrees?stagedTrees->grassCount():0;
    const std::size_t stagedSimpleCount=stagedTrees?stagedTrees->simpleCount():0;
    const std::size_t stagedAlphaMaskCount=stagedTrees?stagedTrees->alphaMaskCount():0;
    const std::size_t stagedPbrMeshCount=stagedTrees?stagedTrees->pbrMeshCount():0;
    const std::size_t stagedLegacyMaterialCount=stagedTrees?stagedTrees->legacyMaterialCount():0;
    const std::size_t stagedBumpCount=stagedTrees?stagedTrees->bumpCount():0;
    const std::size_t stagedAvatarCount=stagedTrees?stagedTrees->avatarCount():0;
    const std::size_t stagedImpostorCount=stagedTrees?stagedTrees->impostorCount():0;
    const std::size_t stagedImpostorDraws=stagedTrees?stagedTrees->impostorDrawCount():0;
    const std::size_t stagedImpostorDepthDraws=stagedTrees?stagedTrees->impostorDepthDrawCount():0;
    if(worldDepthRequired && stagedImpostorDepthDraws!=1) {
        cancelNativeImpostorWorldPreparation("world-depth-final-target-depth-draw-not-unique",true); return false;
    }
    const bool selfSimpleAttachmentRequired=stagedTrees && stagedTrees->simpleAttachmentMainRequired;
    const auto selfSimpleAttachmentStats=stagedTrees?stagedTrees->simpleAttachmentMainStats:
        firedodo_native::ImpostorSimpleAttachmentMainStats{};
    // Completion releases the layer owner; retain scalar telemetry before it.
    const std::size_t stagedAvatarBodyDraws=stagedTrees?stagedTrees->avatarDrawCount(0):0;
    const std::size_t stagedAvatarRigidDraws=stagedTrees?stagedTrees->avatarDrawCount(1):0;
    const std::size_t stagedAvatarClothDraws=stagedTrees?stagedTrees->avatarDrawCount(2):0;

    const auto fail=[&](const std::string& reason)
    {
        LL_WARNS("Firedodo") << (includeSkyTerrainWaterPresent?
            "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce ":
            (includeSkyTerrainGrassPresent?"NativeSkyTerrainTreeGrassDLSSPresentOnce ":
            (includeSkyTerrainTreePresent?"NativeSkyTerrainTreeDLSSPresentOnce ":
            "NativeSkyTerrainDLSSPresentOnce ")))
            << "FAIL frame=" << owner->frame << " reason=" << reason << LL_ENDL;
        cancelNativeTerrainSkyPresentation(reason.c_str());
        return false;
    };

    if(selfSimpleAttachmentRequired &&
       (stagedTrees->simpleAttachmentMainTicket.mainFrame!=owner->frame ||
        !firedodo_native::validImpostorSimpleAttachmentMainCompletion(stagedTrees->simpleAttachmentMainTicket,selfSimpleAttachmentStats)))
        return fail("self-simple-main-final-exclusion-proof");
    const auto* self=static_cast<const NativeImpostorSelfSceneOwner*>(mNativeImpostorSelfSceneRequest);
    if(self && self->overrideFrame==owner->frame &&
       !nativeImpostorCurrentAttachmentsMatch(self->id,self->lifetime,self->simpleAttachments,false,self->mixedAttachments(),
           self->explicitSelfPerFacePrims))
        return fail("self-simple-main-final-root-set-changed");
    if(self && self->overrideFrame==owner->frame &&
       !nativeImpostorAttachmentMeshCensusMatches(self->simpleAttachments,self->readyImage))
        return fail("self-simple-final-mesh-source-census-changed");
    if(self && self->overrideFrame==owner->frame && self->mixedAttachments()) {
        auto* object=gObjectList.findObject(self->id); auto* avatar=object?object->asAvatar():nullptr;
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        if(!avatar || avatar!=self->lifetime || !proof.build(*avatar,false,true) || !nativeSelfMixedProofCurrent(*self,proof))
            return fail("self-mixed-main-final-source-face-cutoff-binding-changed");
    }
    if(self && self->overrideFrame==owner->frame && self->indexedSourceBound) {
        auto* object=gObjectList.findObject(self->id); auto* avatar=object?object->asAvatar():nullptr;
        firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
        if(!avatar || avatar!=self->lifetime || !proof.build(*avatar,false,false,true) || !nativeSelfIndexedProofCurrent(*self,proof))
            return fail("self-indexed-main-final-original-topology-or-palette-changed");
    }
    if(self && self->overrideFrame==owner->frame && self->simpleAttachments.count &&
       !self->indexedSourceBound && !nativeSelfAttachmentMaterialsCurrent(*self))
        return fail("self-diffuse-main-final-material-face-binding-changed");
    if(self && self->overrideFrame==owner->frame && self->simpleAttachments.count &&
       (!self->mainCaptured || self->simpleAttachmentMainFailed || !selfSimpleAttachmentRequired ||
        !firedodo_native::sameImpostorSimpleAttachmentMainTicket(self->simpleAttachmentMainTicket,stagedTrees->simpleAttachmentMainTicket)))
        return fail("self-simple-main-final-staging-not-complete");

    if(!stagedSky || !stagedSky->valid() || stagedSky->frame().number!=owner->frame ||
       stagedSky->extent().width!=owner->width || stagedSky->extent().height!=owner->height)
        return fail("missing-stale-or-mismatched-captured-sky-scene");

    if(!owner->lighting || !owner->lighting->valid() || !owner->scene || !owner->scene->valid())
        return fail("missing-or-invalid-terrain-relit-scene");

    if(includeSkyTerrainWaterPresent && (!owner->deferredSkyPolicy.valid() ||
       owner->deferredSkyPolicy.frameId!=owner->frame ||
       owner->deferredSkyPolicy.extent.width!=owner->width ||
       owner->deferredSkyPolicy.extent.height!=owner->height))
        return fail("missing-stale-or-mismatched-deferred-sky-color-policy");

    if(includeSkyTerrainWaterPresent && !mNativeTerrainSkyRelightingComplete)
        return fail("geometry-relighting-not-completed");

    if(includeSkyTerrainVegetationPresent && !includeSkyTerrainWaterPresent &&
       (!stagedTrees ||
        (includeSkyTerrainTreePresent && !includeSkyTerrainGrassPresent && stagedTrees->owners.empty()) ||
        (includeSkyTerrainGrassPresent && stagedTrees->grassCount()!=1) ||
        stagedTrees->owners.size()+stagedTrees->grassOwners.size()>
            firedodo_native::LitSceneLayerSet::capacity-1 ||
        stagedTrees->frame!=owner->frame || stagedTrees->width!=owner->width ||
        stagedTrees->height!=owner->height))
        return fail("missing-stale-or-mismatched-lit-classic-vegetation-layer-set");

    if(includeSkyTerrainVegetationPresent && includeSkyTerrainWaterPresent && stagedTrees &&
       (stagedTrees->owners.size()+stagedTrees->grassOwners.size()>
            firedodo_native::LitSceneLayerSet::capacity-1 ||
        stagedTrees->frame!=owner->frame || stagedTrees->width!=owner->width ||
        stagedTrees->height!=owner->height))
        return fail("missing-stale-or-mismatched-lit-classic-vegetation-layer-set");

#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    auto* prior=static_cast<NativeSkyDxgiPresentationOwner*>(mNativeNGXSkyPresentation);
    if(prior)
    {
        prior->pumpMessages();
        if(prior->alive()) return fail("prior-isolated-presentation-window-open");
        delete prior;
        mNativeNGXSkyPresentation=nullptr;
    }
#endif

#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    return fail("dlss-dynamic-dispatch-disabled");
#else
    if(!gSavedSettings.controlExists("RenderDLSSMode") ||
       gSavedSettings.getU32("RenderDLSSMode")!=
           static_cast<U32>(EFiredodoDLSSMode::Disabled))
        return fail("dlss-mode-not-disabled");

    if(!initNativeNGXSession() || !mNativeNGXSession || !mNativeNGXSession->device())
        return fail("ngx-session-unavailable");

    HRESULT terrainDlssHr=mNativeNGXSession->beginEpoch(owner->terrainDlssTimeline);
    if(FAILED(terrainDlssHr)) return fail("begin-epoch-failed");

    const firedodo_native::Extent terrainDlssOutput{
        static_cast<unsigned>((static_cast<std::uint64_t>(owner->width)*3u)/2u),
        static_cast<unsigned>((static_cast<std::uint64_t>(owner->height)*3u)/2u)};
    const firedodo_native::Config dlssConfig{{owner->width,owner->height},terrainDlssOutput};

    firedodo_native::TerrainLitSceneInput terrainInput;
    std::array<firedodo_native::TerrainLitSceneInput,
        firedodo_native::LitSceneLayerSet::capacity> geometryInputs{};
    firedodo_native::LitSceneLayerSet geometry;

    if(!terrainInput.bind(*owner->lighting,*owner->scene))
        return fail("terrain-input-bind-failed");

    if(!bindNativeOrderedGeometry(*owner,stagedTrees,includeSkyTerrainTreePresent,
        includeSkyTerrainGrassPresent,geometryInputs,geometry))
        return fail("ordered-geometry-layer-bind-or-add-failed");

    owner->terrainDlssResolver=std::make_unique<firedodo_native::DlssSceneResolver>();
    owner->terrainDlssQueue=std::make_unique<firedodo_native::ResolvedSceneQueue>();

    terrainDlssHr=owner->terrainDlssResolver->create(
        mNativeNGXSession->dlss(),*owner->terrainDlssTimeline,dlssConfig,
        1000.f/60.f,firedodo_native::DlssQuality::Quality,false,false,
        firedodo_native::SceneColorPreparation::Clamp,1.f);
    if(FAILED(terrainDlssHr)) return fail("dlss-resolver-create-failed");

    terrainDlssHr=owner->terrainDlssQueue->create(mNativeNGXSession->device(),
        *owner->terrainDlssTimeline,*owner->terrainDlssResolver,dlssConfig,1);
    if(FAILED(terrainDlssHr)) return fail("dlss-queue-create-failed");

    const auto skyInput=stagedSky->input(terrainInput.frame());
    if(!skyInput.valid()) return fail("sky-input-invalid");

    auto* waterD3DResource=reinterpret_cast<ID3D12Resource*>(waterResource);
    const bool nativeOpticalWater=includeSkyTerrainWaterPresent && owner->nativeWater!=nullptr;
    if(nativeOpticalWater)
    {
        if(waterResource || !owner->nativeWater->ready() || owner->nativeWater->recorded() ||
           owner->nativeWater->frame()!=owner->frame ||
           owner->nativeWater->extent().width!=owner->width ||
           owner->nativeWater->extent().height!=owner->height)
            return fail("missing-stale-or-recorded-native-water-optical-recorder");
        waterD3DResource=owner->nativeWater->outputColor();
    }
    if(includeSkyTerrainWaterPresent && !waterD3DResource)
        waterD3DResource=owner->stagedWater.Get();
    if(includeSkyTerrainWaterPresent && waterD3DResource && !nativeOpticalWater)
        return fail("combined-water-requires-native-optical-input-recorder");
    const auto* waterOwner=static_cast<const NativeWaterDiagnosticOwner*>(mNativeWaterDiagnostic);
    if(waterD3DResource && !nativeOpticalWater && (!waterOwner ||
       waterOwner->submitted || waterOwner->uncertain || waterOwner->frame!=owner->frame ||
       waterOwner->width!=owner->width || waterOwner->height!=owner->height ||
       waterOwner->renderer.output(0)!=waterD3DResource))
        return fail("missing-stale-or-unretired-resolved-water-owner");
    static LLCachedControl<bool> hybridBackground(gSavedSettings,
        "RenderExperimentalD3D12NativeWaterHybridBackground",false);
    const bool useHybridBackground=!nativeOpticalWater && includeSkyTerrainWaterPresent && waterD3DResource &&
        hybridBackground();
    ID3D12Resource* nativeWaterDepth=nullptr;
    if(waterD3DResource)
    {
        if(nativeOpticalWater)
            nativeWaterDepth=owner->nativeWater->outputDepth();
        else if(useHybridBackground)
        {
            if(!waterOwner->renderer.resolvedCoverage())
                return fail("unexpected-hybrid-water-output-mode");
        }
        else
        {
            if(!waterOwner->renderer.rasterCoverage() || !waterOwner->renderer.depthOutput())
                return fail("missing-native-water-raster-coverage-or-depth");
            nativeWaterDepth=waterOwner->renderer.depthOutput();
        }
    }
    firedodo_native::WaterHybridSceneInput hybridInput;
    if(useHybridBackground)
    {
        hybridInput.frame=waterOwner->frame;
        hybridInput.extent={waterOwner->width,waterOwner->height};
        hybridInput.color=waterOwner->renderer.sceneColorResource();
        hybridInput.depth=waterOwner->renderer.sceneDepthResource();
        hybridInput.waterDepth=waterOwner->renderer.depthOutput();
        if(!hybridInput.matches(terrainInput.frame(),dlssConfig.render))
            return fail("missing-or-invalid-hybrid-pre-water-scene");
    }
    firedodo_native::SdrToneMapConfig toneMap{};
    static LLCachedControl<bool> shouldAutoAdjust(gSavedSettings,
        "RenderSkyAutoAdjustLegacy",false);
    const LLSettingsSky::ptr_t sky=LLEnvironment::instance().getCurrentSky();
    if(!sky) return fail("missing-native-display-environment");
    // Use the same display policy as renderFinalize/tonemap. These are owned
    // CPU controls; no OpenGL luminance, exposure or framebuffer image is read.
    static LLCachedControl<bool> hdrEnabled(gSavedSettings, "RenderHDREnabled", true);
    static LLCachedControl<bool> disablePostProcessing(gSavedSettings, "RenderDisablePostProcessing", false);
    static LLCachedControl<F32> renderExposure(gSavedSettings, "RenderExposure", 1.f);
    static LLCachedControl<U32> renderTonemapType(gSavedSettings, "RenderTonemapType", 0);
    firedodo_native::NativeDisplayPolicyInput displayInput;
    displayInput.hdr=gGLManager.mGLVersion>4.05f && hdrEnabled;
    displayInput.legacy=sky->getReflectionProbeAmbiance(shouldAutoAdjust())==0.f;
    displayInput.noPost=gSnapshotNoPost || displayInput.legacy ||
        (disablePostProcessing && gFloaterTools &&
         gFloaterTools->isAvailable());
    displayInput.gamma=llclamp(sky->getGamma(),.01f,8.f);
    displayInput.manualExposure=renderExposure;
    displayInput.tonemapMix=sky->getTonemapMix(shouldAutoAdjust());
    displayInput.tonemapType=renderTonemapType;
    firedodo_native::NativeDisplayPolicy displayPolicy;
    if(!firedodo_native::selectNativeDisplayPolicy(displayInput,displayPolicy))
        return fail("unsupported-native-display-policy");
    static_assert(static_cast<unsigned>(firedodo_native::SdrTransfer::PbrNeutralSrgb)==0 &&
        static_cast<unsigned>(firedodo_native::SdrTransfer::ViewerLegacyNoPost)==1 &&
        static_cast<unsigned>(firedodo_native::SdrTransfer::AcesHillSrgb)==4 &&
        static_cast<unsigned>(firedodo_native::SdrTransfer::LinearSrgb)==5,
        "Pure display policy indices must match native transfer modes");
    toneMap.transfer=static_cast<firedodo_native::SdrTransfer>(displayPolicy.transfer);
    toneMap.legacyGamma=displayPolicy.gamma;
    toneMap.manualExposure=displayPolicy.manualExposure;
    toneMap.tonemapMix=displayPolicy.tonemapMix;
    const bool useNativeExposure=nativeTerrainSkyPresentationIncludesAlphaBlend() &&
        (toneMap.transfer==firedodo_native::SdrTransfer::PbrNeutralSrgb ||
         toneMap.transfer==firedodo_native::SdrTransfer::AcesHillSrgb);
    LL_INFOS("Firedodo") << "NativeDisplayPolicy frame=" << owner->frame
        << " hdr=" << displayInput.hdr << " noPost=" << displayInput.noPost
        << " legacy=" << displayInput.legacy << " sdrTransfer=" << displayPolicy.transfer
        << " manualExposure=" << toneMap.manualExposure << " tonemapMix=" << toneMap.tonemapMix
        << " gamma=" << toneMap.legacyGamma << " dynamicExposure=" << (useNativeExposure?"native-no-fade":"inactive")
        << " exposureImageImports=0" << LL_ENDL;

    if(nativeTerrainSkyPresentationIncludesAlphaBlend())
    {
        if(useNativeExposure)
        {
            firedodo_native::NativeExposureCaptureInput exposureInput;
            exposureInput.dynamicEnabled=gSavedSettings.getBOOL("RenderDynamicExposureEnabled");
            exposureInput.useSkySettings=gSavedSettings.getBOOL("RenderUseExposureSkySettings");
            exposureInput.coefficient=gSavedSettings.getF32("RenderDynamicExposureCoefficient");
            exposureInput.diffuseLuminanceScale=gSavedSettings.getF32("RenderDiffuseLuminanceScale");
            exposureInput.probeAmbiance=sky->getReflectionProbeAmbiance(shouldAutoAdjust());
            exposureInput.skyGamma=sky->getGamma();
            exposureInput.hdrOffset=sky->getHDROffset(shouldAutoAdjust());
            exposureInput.hdrMin=sky->getHDRMin(shouldAutoAdjust());
            exposureInput.hdrMax=sky->getHDRMax(shouldAutoAdjust());
            firedodo_native::ExposureParameters exposureParameters;
            if(!firedodo_native::captureNativeExposureParameters(exposureInput,exposureParameters))
                return fail("invalid-native-exposure-controls");
            std::array<firedodo_native::ExposureLayerSource,
                firedodo_native::LitSceneLayerSet::capacity> exposureLayers{};
            for(unsigned index=0;index<geometry.count();++index)
            {
                const auto* layer=geometry.layer(index);
                if(!layer) return fail("missing-native-exposure-opaque-layer");
                exposureLayers[index]={layer->normal(),layer->depth()};
            }
            owner->exposure=std::make_shared<firedodo_native::ExposureSceneRecorder>();
            std::string exposureDiagnostics;
            terrainDlssHr=owner->exposure->create(mNativeNGXSession->device(),owner->frame,
                {owner->width,owner->height},exposureParameters,exposureLayers.data(),
                geometry.count(),&exposureDiagnostics);
            if(FAILED(terrainDlssHr))
            {
                LL_WARNS("Firedodo") << "NativeExposureOnce FAIL diagnostics=" << exposureDiagnostics << LL_ENDL;
                return fail("native-exposure-create-failed");
            }
            LL_INFOS("Firedodo") << "NativeExposurePolicy frame=" << owner->frame
                << " dynamicEnabled=" << exposureInput.dynamicEnabled
                << " useSkySettings=" << exposureInput.useSkySettings
                << " coefficient=" << exposureParameters.coefficient
                << " exposureMin=" << exposureParameters.exposureMin
                << " exposureMax=" << exposureParameters.exposureMax
                << " diffuseLuminanceScale=" << exposureParameters.diffuseLuminanceScale
                << " opaqueNormalLayers=" << geometry.count()
                << " luminance=256x256-r16f-mip8 priorGlow=zero-reset-frame history=no-fade"
                << " exposureImageImports=0" << LL_ENDL;
        }
        firedodo_native::BloomParameters bloomParameters;
        bloomParameters.enabled=LLPipeline::sRenderGlow;
        bloomParameters.hdr=gSavedSettings.getBOOL("RenderGlowHDR");
        bloomParameters.noise=LLPipeline::RenderGlowNoise;
        bloomParameters.resolutionPow=LLPipeline::RenderGlowResolutionPow;
        bloomParameters.iterations=LLPipeline::RenderGlowIterations;
        bloomParameters.width=LLPipeline::RenderGlowWidth;
        bloomParameters.strength=LLPipeline::RenderGlowStrength;
        bloomParameters.maxExtractAlpha=LLPipeline::RenderGlowMaxExtractAlpha;
        bloomParameters.warmthAmount=LLPipeline::RenderGlowWarmthAmount;
        for(unsigned component=0;component<3;++component)
        {
            bloomParameters.lumWeights[component]=LLPipeline::RenderGlowLumWeights.mV[component];
            bloomParameters.warmthWeights[component]=LLPipeline::RenderGlowWarmthWeights.mV[component];
        }
        firedodo_native::SkyTextureSnapshot bloomNoise;
#if !LL_WINDOWS
        if(bloomParameters.enabled && bloomParameters.noise)
        {
            struct NoiseApi
            {
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            std::string noiseDiagnostics;
            gGL.flush();
            const auto noiseCheck=firedodo_native::captureSkyTexture2D(api,gPipeline.mTrueNoiseMap,0,
                gGLManager.mHasAnisotropic,firedodo_native::SkyTextureRole::Environment,
                gPipeline.mTrueNoiseMap,bloomNoise,&noiseDiagnostics);
            if(noiseCheck!=firedodo_native::SkyTextureCheck::Ready)
            {
                LL_WARNS("Firedodo") << "NativeBloomNoiseCapture FAIL diagnostics=" << noiseDiagnostics << LL_ENDL;
                return fail("bloom-noise-capture-failed");
            }
        }
#else
        if(bloomParameters.enabled && bloomParameters.noise)
        {
            LL_WARNS("Firedodo") << "NativeBloomNoiseCapture FAIL diagnostics=zerogl-no-gl-noise-texture" << LL_ENDL;
            return fail("bloom-noise-capture-failed");
        }
#endif
        owner->bloom=std::make_unique<firedodo_native::BloomSceneRecorder>();
        std::string bloomDiagnostics;
        terrainDlssHr=owner->bloom->create(mNativeNGXSession->device(),owner->frame,
            {owner->width,owner->height},bloomParameters,toneMap,
            bloomParameters.enabled && bloomParameters.noise?&bloomNoise:nullptr,&bloomDiagnostics,owner->exposure);
        if(FAILED(terrainDlssHr))
        {
            LL_WARNS("Firedodo") << "NativeBloomOnce FAIL diagnostics=" << bloomDiagnostics << LL_ENDL;
            return fail("bloom-create-failed");
        }
    }
    if(includeSkyTerrainWaterPresent && !nativeOpticalWater)
    {
        owner->opaqueWaterHaze=std::make_unique<firedodo_native::NativeWaterOpaqueHazeRecording>();
        terrainDlssHr=owner->opaqueWaterHaze->create(mNativeNGXSession->device(),owner->waterExclusion,owner->waterHaze);
        if(FAILED(terrainDlssHr)) return fail("missing-stale-or-recorded-independent-water-haze");
    }
    firedodo_native::AlphaSceneRecording* postDeferredBump=owner->opaqueFullbrightShiny.get();
    if(owner->opaquePostBump || owner->opaqueFullbright || owner->opaqueFullbrightMask)
    {
        auto sequence=std::make_unique<firedodo_native::PostDeferredBumpSequence>();
        terrainDlssHr=sequence->create(owner->opaqueFullbrightShiny.get(),owner->opaquePostBump.get(),
            owner->opaqueFullbright.get(),owner->opaqueFullbrightMask.get());
        if(FAILED(terrainDlssHr)) return fail("native-post-bump-sequence-create-failed");
        owner->opaqueBumpSequence=std::move(sequence);
        postDeferredBump=owner->opaqueBumpSequence.get();
    }
    terrainDlssHr=owner->terrainDlssQueue->begin(skyInput,geometry,
        owner->terrainDlssSubmission,true,nativeOpticalWater?nullptr:waterD3DResource,
        useHybridBackground?&hybridInput:nullptr,
        owner->preWaterAlpha.get(),owner->postWaterAlpha.get(),owner->bloom.get(),owner->opaqueGlow.get(),
        nativeOpticalWater?nullptr:nativeWaterDepth,owner->nativeWater.get(),
        includeSkyTerrainWaterPresent?&owner->deferredSkyPolicy:nullptr,owner->opaqueWaterHaze.get(),
        postDeferredBump,owner->avatarAlpha.get());
    if(FAILED(terrainDlssHr)) return fail("dlss-queue-begin-failed");

    const std::uint32_t terrainDlssCoverage=owner->terrainDlssSubmission.coverage;
    const std::uint32_t expectedCoverage=skyInput.coverage()|geometry.coverage()|
        (waterD3DResource?firedodo_native::Coverage::Water:0u)|
        ((owner->preWaterAlpha || owner->postWaterAlpha || owner->opaqueGlow || postDeferredBump || owner->avatarAlpha)?firedodo_native::Coverage::Alpha:0u);

    if(terrainDlssCoverage!=expectedCoverage || !owner->terrainDlssSubmission.typed)
        return fail("unexpected-dlss-coverage");

    firedodo_native::ResolvedSceneRecording dlssRecording;
    terrainDlssHr=owner->terrainDlssQueue->recording(
        owner->terrainDlssSubmission,dlssRecording);
    if(FAILED(terrainDlssHr)) return fail("dlss-queue-recording-failed");

    if(owner->ssrRequested)
    {
        owner->ssrCandidate=std::make_unique<NativeSsrHistoryOwner>();
        owner->ssrCandidate->scene=std::make_shared<firedodo_native::SsrSceneHistory>();
        owner->ssrCandidate->modelViewGL=owner->ssrModelViewGL;
        owner->ssrCandidate->projectionGL=owner->ssrProjectionGL;
        owner->ssrCandidate->region=owner->ssrRegion;
        std::string historyDiagnostics;
        terrainDlssHr=owner->ssrCandidate->scene->record(mNativeNGXSession->device(),dlssRecording.commands,
            dlssRecording.sceneColor,dlssRecording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,owner->frame,{owner->width,owner->height},
            terrainInput.frame().preExposure,&historyDiagnostics);
        if(FAILED(terrainDlssHr)) return fail("native-ssr-history-copy: "+historyDiagnostics);
    }

    terrainDlssHr=owner->terrainDlssReadback.create(mNativeNGXSession->device(),
        dlssRecording.finalColor,terrainDlssOutput.width,terrainDlssOutput.height,8192);
    if(FAILED(terrainDlssHr)) return fail("dlss-readback-create-failed");

    terrainDlssHr=owner->terrainDlssReadback.record(dlssRecording.commands,
        dlssRecording.finalColor);
    if(FAILED(terrainDlssHr)) return fail("dlss-readback-record-failed");

    owner->terrainDlssSdr=std::make_unique<firedodo_native::SdrPresentConsumer>();
    owner->terrainDlssPresentation=std::make_unique<NativeSkyDxgiPresentationOwner>();

    const wchar_t* windowTitleInit =
        useHybridBackground?
            L"Hybrid D3D12 | OpenGL scene + Native Water + DLSS | Esc/close: return to Firestorm":
        (waterD3DResource?
            L"Native D3D12 | Sky + Terrain + Tree + Grass + Water DLSS presentation | Esc/close: return to Firestorm":
        (includeSkyTerrainWaterPresent?
            L"Native D3D12 | Sky + Terrain + Tree + Grass (No Water in View) DLSS presentation | Esc/close: return to Firestorm":
        (includeSkyTerrainGrassPresent?
            L"Native D3D12 | Sky + Terrain + Tree + Grass DLSS presentation | Esc/close: return to Firestorm":
        (includeSkyTerrainTreePresent?
            L"Native D3D12 | Sky + Terrain + Tree DLSS presentation | Esc/close: return to Firestorm":
            L"Native D3D12 | Sky + Terrain DLSS presentation | Esc/close: return to Firestorm"))));

    const wchar_t* windowTitleComplete =
        useHybridBackground?
            L"Hybrid D3D12 | OpenGL scene + Native Water + DLSS complete | Esc/close: return to Firestorm":
        (waterD3DResource?
            L"Native D3D12 | Sky + Terrain + Tree + Grass + Water DLSS presentation complete | Esc/close: return to Firestorm":
        (includeSkyTerrainWaterPresent?
            L"Native D3D12 | Sky + Terrain + Tree + Grass (No Water in View) DLSS presentation complete | Esc/close: return to Firestorm":
        (includeSkyTerrainGrassPresent?
            L"Native D3D12 | Sky + Terrain + Tree + Grass DLSS presentation complete | Esc/close: return to Firestorm":
        (includeSkyTerrainTreePresent?
            L"Native D3D12 | Sky + Terrain + Tree DLSS presentation complete | Esc/close: return to Firestorm":
            L"Native D3D12 | Sky + Terrain DLSS presentation complete | Esc/close: return to Firestorm"))));

    terrainDlssHr=owner->terrainDlssPresentation->create(
        reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue),terrainDlssOutput,false,
        windowTitleInit,windowTitleComplete);
    if(FAILED(terrainDlssHr)) return fail("dxgi-presentation-create-failed");

    const firedodo_native::Extent terrainDlssSdrOutput=owner->terrainDlssPresentation->extent;
    terrainDlssHr=owner->terrainDlssSdr->createForPresent(
        mNativeNGXSession->device(),owner->terrainDlssPresentation->backbuffer.Get(),
        terrainDlssSdrOutput,toneMap);
    if(FAILED(terrainDlssHr)) return fail("sdr-create-for-present-failed");

    terrainDlssHr=owner->terrainDlssSdr->record(dlssRecording.finalColor,nullptr,
        owner->bloom?owner->bloom->finalBloom():nullptr,owner->exposure.get(),owner->frame);
    if(FAILED(terrainDlssHr)) return fail("sdr-record-failed");

    terrainDlssHr=mNativeNGXSession->device()->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_PPV_ARGS(&owner->terrainDlssSdrReadAllocator));
    if(FAILED(terrainDlssHr)) return fail("sdr-allocator-create-failed");

    terrainDlssHr=mNativeNGXSession->device()->CreateCommandList(0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,owner->terrainDlssSdrReadAllocator.Get(),
        nullptr,IID_PPV_ARGS(&owner->terrainDlssSdrReadList));
    if(FAILED(terrainDlssHr)) return fail("sdr-read-list-create-failed");

    terrainDlssHr=owner->terrainDlssSdrReadback.create(
        mNativeNGXSession->device(),owner->terrainDlssSdr->target(),
        terrainDlssSdrOutput.width,terrainDlssSdrOutput.height,8192);
    if(FAILED(terrainDlssHr)) return fail("sdr-readback-create-failed");

    D3D12_RESOURCE_BARRIER barrier={};
    barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={owner->terrainDlssSdr->target(),
        D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};
    owner->terrainDlssSdrReadList->ResourceBarrier(1,&barrier);

    terrainDlssHr=owner->terrainDlssSdrReadback.record(
        owner->terrainDlssSdrReadList.Get(),owner->terrainDlssSdr->target());
    if(FAILED(terrainDlssHr)) return fail("sdr-readback-record-failed");

    barrier.Transition={owner->terrainDlssSdr->target(),
        D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
        D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PRESENT};
    owner->terrainDlssSdrReadList->ResourceBarrier(1,&barrier);

    // Read the owned native scalar only for diagnostics after the terminal
    // consumer fence. Rendering consumes the same GPU SRV, never this CPU value.
    if(owner->exposure)
    {
        terrainDlssHr=owner->exposureReadback.create(mNativeNGXSession->device(),
            owner->exposure->exposure(),1,1);
        if(FAILED(terrainDlssHr)) return fail("native-exposure-readback-create-failed");
        const auto exposureReadState=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        barrier.Transition={owner->exposure->exposure(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            exposureReadState,D3D12_RESOURCE_STATE_COPY_SOURCE};
        owner->terrainDlssSdrReadList->ResourceBarrier(1,&barrier);
        terrainDlssHr=owner->exposureReadback.record(owner->terrainDlssSdrReadList.Get(),
            owner->exposure->exposure());
        if(FAILED(terrainDlssHr)) return fail("native-exposure-readback-record-failed");
        barrier.Transition={owner->exposure->exposure(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_SOURCE,exposureReadState};
        owner->terrainDlssSdrReadList->ResourceBarrier(1,&barrier);
    }
    terrainDlssHr=owner->terrainDlssSdrReadList->Close();
    if(FAILED(terrainDlssHr)) return fail("sdr-read-list-close-failed");

    firedodo_native::ResolvedSceneConsumer sdrLease;
    if(stagedTrees) stagedTrees->consumerPending=true;
    terrainDlssHr=owner->terrainDlssQueue->submitForConsumers(
        owner->terrainDlssSubmission,sdrLease);
    if(FAILED(terrainDlssHr)) return fail("submit-for-consumers-failed");

    terrainDlssHr=owner->terrainDlssQueue->appendConsumer(sdrLease,
        owner->terrainDlssSdr->commands());
    if(FAILED(terrainDlssHr)) return fail("append-consumer-sdr-failed");

    terrainDlssHr=owner->terrainDlssQueue->appendConsumer(sdrLease,
        owner->terrainDlssSdrReadList.Get());
    if(FAILED(terrainDlssHr)) return fail("append-consumer-sdr-read-failed");

    terrainDlssHr=owner->terrainDlssQueue->finishConsumers(sdrLease);
    if(FAILED(terrainDlssHr)) return fail("finish-consumers-failed");

    terrainDlssHr=owner->terrainDlssPresentation->present();
    if(FAILED(terrainDlssHr)) return fail("dxgi-present-failed");

    terrainDlssHr=owner->terrainDlssQueue->wait(owner->terrainDlssSubmission,30000);
    if(FAILED(terrainDlssHr)) return fail("dlss-queue-wait-failed");
    if(stagedTrees) stagedTrees->consumerPending=false;

    terrainDlssHr=owner->terrainDlssQueue->release(owner->terrainDlssSubmission);
    if(FAILED(terrainDlssHr)) return fail("dlss-queue-release-failed");

    firedodo_native::CloudReadbackStats terrainDlssStats,terrainDlssSdrStats;
    firedodo_native::CloudSdrReadbackStats terrainDlssSdrParity;
    float nativeExposureValue=1.f;
    if(owner->exposure)
    {
        std::vector<float> exposurePixel;
        terrainDlssHr=owner->exposureReadback.copyRgba32f(exposurePixel);
        if(FAILED(terrainDlssHr) || exposurePixel.size()!=4 ||
           !std::isfinite(exposurePixel[0]) || exposurePixel[0]<0.f)
            return fail("native-exposure-readback-invalid");
        nativeExposureValue=exposurePixel[0];
    }

    terrainDlssHr=owner->terrainDlssReadback.inspect(terrainDlssStats);
    if(FAILED(terrainDlssHr)) return fail("dlss-readback-inspect-failed");

    terrainDlssHr=owner->terrainDlssSdrReadback.inspect(terrainDlssSdrStats);
    if(FAILED(terrainDlssHr)) return fail("sdr-readback-inspect-failed");

    if(!owner->bloom || !owner->bloom->finalBloom())
    {
        terrainDlssHr=firedodo_native::CloudReadback::inspectSdrToneMap(
            owner->terrainDlssReadback,owner->terrainDlssSdrReadback,
            terrainDlssSdrParity,owner->terrainDlssSdr->toneMap(),nativeExposureValue);
        if(FAILED(terrainDlssHr)) return fail("sdr-tonemap-parity-inspect-failed");
    }

    const std::uint64_t dlssExpected=static_cast<std::uint64_t>(
        terrainDlssOutput.width)*terrainDlssOutput.height;
    const std::uint64_t sdrExpected=static_cast<std::uint64_t>(
        terrainDlssSdrOutput.width)*terrainDlssSdrOutput.height;

    const bool sdrPassed=terrainDlssSdrStats.valid() &&
        terrainDlssSdrStats.pixels==sdrExpected;

    bool dlssPassed=terrainDlssStats.valid() && terrainDlssStats.finite &&
        terrainDlssStats.nonzeroPixels && terrainDlssStats.pixels==dlssExpected &&
        sdrPassed;

    if(owner->terrainDlssTimeline)
    {
        terrainDlssHr=owner->terrainDlssTimeline->stopAndDrain(5000);
        if(FAILED(terrainDlssHr)) return fail("dlss-epoch-drain-failed");
    }
    // This is a terminal epoch; releaseRetired rejects stopped timelines.
    terrainDlssHr=mNativeNGXSession->dlss().releaseStopped();
    if(FAILED(terrainDlssHr)) return fail("dlss-history-release-failed");
    if(auto* worldFinal=static_cast<NativeImpostorWorldPreparationOwner*>(mNativeImpostorWorldPreparation);
       worldFinal && worldFinal->observationEnabled) {
        try {
            if(worldFinal->exclusionArmed) {
                const bool unchanged=
#if !LL_WINDOWS
                    nativeWorldObservedAttachmentsCurrent(*worldFinal) &&
#else
                    !worldFinal->hasMaskAttachments() && !worldFinal->indexedSourceBound && !worldFinal->perFacePrimProfile() &&
                    nativeImpostorCurrentAttachmentsMatch(worldFinal->id,worldFinal->lifetime,worldFinal->simpleAttachments,
                        worldFinal->mixedAttachments(),false,false,worldFinal->simplePerFacePrimPermission(),worldFinal->maskPerFacePrimPermission()) &&
#endif
                    nativeImpostorWorldAvatar(worldFinal->id,worldFinal->lifetime,nullptr,worldFinal->simplePerFacePrimPermission(),worldFinal->maskPerFacePrimPermission())!=nullptr &&
                    worldFinal->request.activeRenderFrame(owner->frame,reinterpret_cast<std::uintptr_t>(worldFinal->lifetime));
                worldFinal->exclusion.finishFinal(owner->frame,worldFinal->exclusionKey(),dlssPassed,
                    owner->terrainDlssQueue!=nullptr && SUCCEEDED(terrainDlssHr),unchanged,useHybridBackground);
            }
            worldFinal->publishExclusion(true);
        } catch(...) { worldFinal->publishExclusion(true,"world-exclusion-final-exception"); }
    }
    if(dlssPassed && owner->ssrCandidate)
    {
        delete static_cast<NativeSsrHistoryOwner*>(mNativeSsrHistory);
        mNativeSsrHistory=owner->ssrCandidate.release();
        LL_INFOS("Firedodo") << "NativeSSRHistory PASS frame=" << owner->frame
            << " extent=" << owner->width << 'x' << owner->height
            << " color=owned-native-pre-tonemap-hdr depth=owned-native-final-scene-depth"
            << " historyMode=previous-native-preview authoritativeQueueRetired=1 sceneImageImports=0" << LL_ENDL;
    }
    if(regressionPresentation && regression->activeCase()) {
        std::vector<float> pixels; std::string diagnostic;
        auto& artifact=regression->artifacts[regression->index()];
        const std::string filename=regression->index()?"self-depth-final.bmp":"self-planar-final.bmp";
        const HRESULT copied=owner->terrainDlssSdrReadback.copyRgba32f(pixels,false);
        if(FAILED(copied) || !firedodo_native::writeNativeRegressionBmp(std::filesystem::path(regression->directory)/filename,
            terrainDlssSdrOutput.width,terrainDlssSdrOutput.height,pixels.data(),pixels.size(),&diagnostic)) {
            artifact.diagnostic="native-final-image-save-failed: "+diagnostic;
            regression->fail("regression-final-image-save-failed");
        } else artifact.finalImage=filename;
        regressionFinal.complete=dlssPassed;
        regressionFinal.impostorDraws=stagedImpostorDraws; regressionFinal.depthDraws=stagedImpostorDepthDraws;
        regressionFinal.directAvatarDraws=stagedAvatarBodyDraws+stagedAvatarRigidDraws+stagedAvatarClothDraws+
            (owner->avatarAlpha?owner->avatarAlpha->drawCount():0);
        regressionFinal.excludedRoots=selfSimpleAttachmentStats.excludedRoots;
        regressionFinal.excludedDraws=selfSimpleAttachmentStats.excluded;
        regressionFinal.excludedFaces=selfSimpleAttachmentStats.excludedFaces;
        regressionFinal.excludedRootFaces=selfSimpleAttachmentStats.excludedRootFaces;
        regressionFinal.excludedRootDraws=selfSimpleAttachmentStats.excludedRootDraws;
        regressionFinal.exclusionComplete=selfSimpleAttachmentStats.complete;
        regressionFinal.hybridBackground=useHybridBackground;
    }
    owner->terrainDlssQueue.reset();
    owner->terrainDlssResolver.reset();
    owner->terrainDlssTimeline=nullptr;
    owner->terrainDlssSdr.reset();
    owner->terrainDlssSdrReadAllocator.Reset();
    owner->terrainDlssSdrReadList.Reset();

    if(owner->terrainDlssPresentation)
    {
        auto* completed=owner->terrainDlssPresentation.release();
        completed->gpuRetired=true;
        completed->allowClose();
        if(regressionPresentation) delete completed; // hidden test HWND; authoritative consumer already retired
        else {
            completed->reveal();
            mNativeNGXSkyPresentation=completed;
        }
    }

    if(includeSkyTerrainVegetationPresent && mNativeTerrainSkyTreeLayers)
    {
        releaseNativeTerrainSkyTreeLayers(mNativeTerrainSkyTreeLayers,5000);
    }

    delete stagedSky;
    mNativeTerrainSkyScene=nullptr;
    mNativeTerrainSkyPresentationArmed=false;
    mNativeTerrainSkyPresentationIncludesTree=false;
    mNativeTerrainSkyPresentationIncludesGrass=false;
    mNativeTerrainSkyPresentationIncludesWater=false;
    mNativeTerrainSkyRelightingComplete=false;

    LL_INFOS("Firedodo") << (includeSkyTerrainWaterPresent?
        "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce ":
        (includeSkyTerrainGrassPresent?"NativeSkyTerrainTreeGrassDLSSPresentOnce ":
        (includeSkyTerrainTreePresent?"NativeSkyTerrainTreeDLSSPresentOnce ":
        "NativeSkyTerrainDLSSPresentOnce ")))
        << (dlssPassed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " dlssOutput=" << terrainDlssOutput.width << 'x' << terrainDlssOutput.height
        << " sdrOutput=" << terrainDlssSdrOutput.width << 'x' << terrainDlssSdrOutput.height
        << " treeLayers=" << (includeSkyTerrainTreePresent?stagedTreeCount:0)
        << " simpleLayers=" << stagedSimpleCount
        << " alphaMaskLayers=" << stagedAlphaMaskCount
        << " pbrMeshLayers=" << stagedPbrMeshCount
        << " legacyMaterialLayers=" << (stagedLegacyMaterialCount-stagedBumpCount)
        << " bumpLayers=" << stagedBumpCount
        << " avatarLayers=" << stagedAvatarCount
        << " impostorLayers=" << stagedImpostorCount << " impostorDraws=" << stagedImpostorDraws
        << " impostorDepthDraws=" << stagedImpostorDepthDraws
        << " worldDepthRequired=" << worldDepthRequired << " worldDepthSourceFrame=" << worldDepthSourceFrame
        << " worldSimpleAttachmentRoots=" << worldSimpleAttachmentRoots
        << " worldSimpleAttachmentDraws=" << worldSimpleAttachmentDraws
        << " worldMeshAttachmentRoots=" << worldMeshRoots << " worldMeshAttachmentDraws=" << worldMeshDraws
        << " worldMeshAttachmentVertices=" << worldMeshVertices << " worldMeshAttachmentIndices=" << worldMeshIndices
        << " selfMeshAttachmentRoots=" << selfMeshRoots << " selfMeshAttachmentDraws=" << selfMeshDraws
        << " selfMeshAttachmentVertices=" << selfMeshVertices << " selfMeshAttachmentIndices=" << selfMeshIndices
        << " selfSimpleAttachmentRequired=" << selfSimpleAttachmentRequired
        << " selfSimpleAttachmentExcludedDraws=" << selfSimpleAttachmentStats.excluded
        << " selfSimpleAttachmentExcludedFaces=" << selfSimpleAttachmentStats.excludedFaces
        << " selfSimpleAttachmentExpectedRoots=" << selfSimpleAttachmentStats.expectedRoots
        << " selfSimpleAttachmentExcludedRoots=" << selfSimpleAttachmentStats.excludedRoots
        << " selfSimpleAttachmentExcludedRootFaces=" << selfSimpleAttachmentStats.excludedRootFaces[0] << ',' << selfSimpleAttachmentStats.excludedRootFaces[1]
        << " selfSimpleAttachmentComplete=" << selfSimpleAttachmentStats.complete
        << " avatarBodyDraws=" << stagedAvatarBodyDraws
        << " avatarRigidDraws=" << stagedAvatarRigidDraws
        << " avatarClothDraws=" << stagedAvatarClothDraws
        << " avatarAlphaDraws=" << (owner->avatarAlpha?owner->avatarAlpha->avatarDrawCount():0)
        << " avatarAlphaHairDraws=" << owner->avatarAlphaHairDraws
        << " avatarAlphaLashDraws=" << owner->avatarAlphaLashDraws
        << " avatarAlphaSkirtDraws=" << owner->avatarAlphaSkirtDraws
        << " avatarAlphaDepthOnlyDraws=" << owner->avatarAlphaDepthOnlyDraws
        << " avatarAlphaRgbOnlyDraws=" << owner->avatarAlphaRgbOnlyDraws
        << " opaqueSimpleDiffuseLayers=" << owner->opaqueSimpleDiffuseLayers
        << " opaqueSimpleDiffuseDraws=" << owner->opaqueSimpleDiffuseDraws
        << " opaqueRiggedSimpleDiffuseDraws=" << owner->opaqueRiggedSimpleDiffuseDraws
        << " opaqueSimpleDiffuseMaskDraws=" << owner->opaqueSimpleDiffuseMaskDraws
        << " opaqueSimpleDiffuseSpatialLayers=" << owner->opaqueSimpleDiffuseSpatialLayers
        << " grassLayers=" << (includeSkyTerrainGrassPresent?stagedGrassCount:0)
        << " water=" << (waterD3DResource!=nullptr)
        << " waterResolvedCoverage=" << (waterD3DResource && !nativeOpticalWater && waterOwner->renderer.resolvedCoverage())
        << " waterRasterCoverage=" << (nativeOpticalWater || (waterD3DResource && waterOwner->renderer.rasterCoverage()))
        << " waterDepthNative=" << (nativeWaterDepth!=nullptr)
        << " waterComposition=" << (nativeWaterDepth?"native-raster-lequal-depth-write-rgb-copy":
            waterD3DResource?"resolved-rgb-copy":"none")
        << " waterDirectionalShadowsNative=" << (nativeOpticalWater?owner->nativeWater->nativeDirectionalShadows():
            waterD3DResource && waterOwner->renderer.nativeDirectionalShadows())
        << " waterShadowDepthUploads=" << (nativeOpticalWater?owner->nativeWater->shadowDepthUploadCount():
            waterD3DResource?waterOwner->renderer.shadowDepthUploadCount():0)
        << " waterOpticalInputs=" << (nativeOpticalWater?"native-pre-water-color-depth-exclusion":waterD3DResource?"imported-gl-scene":"none")
        << " waterSceneImageUploads=" << (nativeOpticalWater?owner->nativeWater->sceneUploadCount():waterD3DResource?3:0)
        << " nativeDefaultGeneration=" << (owner->nativeOpaquePublication?owner->nativeOpaquePublication->generation:0)
        << " nativeSceneProbes=" << owner->nativeSceneProbesRequested
        << " nativeSceneProbeRows=" << owner->nativeSceneProbes.selection.rows.size()
        << " nativeSceneProbeBanks=" << owner->nativeSceneProbeProviders
        << " nativeScenePackedBankLogicalBytes=" << owner->nativeSceneProbeBankBytes
        << " nativeScenePackedBankLogicalLimit=" << (256u*1024u*1024u)
        << " nativeDefaultOpaqueConsumers=" << owner->nativeOpaqueProbeConsumers
        << " nativeDefaultAlphaConsumers=" << owner->nativeAlphaProbeConsumers
        << " nativeDefaultWater=" << (nativeOpticalWater && owner->nativeWater->nativeDefaultProbes())
        << " waterDefaultProbeUploads=" << (nativeOpticalWater?owner->nativeWater->defaultProbeUploadCount():0)
        << " waterHazeNative=" << (owner->waterHaze && owner->waterHaze->recorded())
        << " waterHazeEnabled=" << owner->waterHazeEnabled << " waterHazeAboveWater=" << owner->waterHazeAboveWater
        << " waterHazeDraws=" << owner->waterHazeDraws
        << " waterExclusionDraws=" << (owner->waterExclusion?owner->waterExclusion->drawCount():0)
        << " directionalShadowsNative=" << (includeSkyTerrainWaterPresent && owner->directionalShadows!=nullptr)
        << " directionalShadowsEnabled=" << (includeSkyTerrainWaterPresent && owner->directionalShadows &&
            owner->directionalShadows->parameters().enabled)
        << " directionalShadowCasterDraws=" << (includeSkyTerrainWaterPresent?owner->directionalShadowCasterDraws:0)
        << " directionalShadowAvatarCasterDraws=" << owner->directionalAvatarShadowCasters.draws
        << " directionalShadowAvatarBodyDraws=" << owner->directionalAvatarShadowCasters.body
        << " directionalShadowAvatarHairDraws=" << owner->directionalAvatarShadowCasters.hair
        << " directionalShadowAvatarLashDraws=" << owner->directionalAvatarShadowCasters.lashes
        << " directionalShadowAvatarSkirtDraws=" << owner->directionalAvatarShadowCasters.skirt
        << " projectorShadowsNative=" << (includeSkyTerrainWaterPresent && (owner->projectorVisibility[0]!=nullptr || owner->projectorVisibility[1]!=nullptr))
        << " projectorShadowCasterDraws=" << (includeSkyTerrainWaterPresent?owner->projectorShadowCasterDraws:0)
        << " projectorShadowAvatarCasterDraws=" << owner->projectorAvatarShadowCasters.draws
        << " projectorShadowAvatarBodyDraws=" << owner->projectorAvatarShadowCasters.body
        << " projectorShadowAvatarHairDraws=" << owner->projectorAvatarShadowCasters.hair
        << " projectorShadowAvatarLashDraws=" << owner->projectorAvatarShadowCasters.lashes
        << " projectorShadowAvatarSkirtDraws=" << owner->projectorAvatarShadowCasters.skirt
        << " projectorShadowImageImports=" << (includeSkyTerrainWaterPresent?0:1)
        << " projectorsShared=" << (owner->spotProjectors!=nullptr)
        << " projectorLightingConsumers=" << owner->spotProjectorConsumers
        << " projectorUploadGenerations=" << (owner->spotProjectors?1:0)
        << " projectorMipCopies=" << (owner->spotProjectors?owner->spotProjectors->mipCopyCount():0)
        << " projectorUploadBytes=" << (owner->spotProjectors?owner->spotProjectors->uploadBytes():0)
        << " projectorDefaultAllocationBytes=" << (owner->spotProjectors?owner->spotProjectors->defaultAllocationBytes():0)
        << " directionalShadowReceivers=" << (includeSkyTerrainWaterPresent && owner->directionalShadows?
            1+stagedTreeCount+stagedGrassCount+stagedSimpleCount+stagedAlphaMaskCount+
            stagedPbrMeshCount+stagedLegacyMaterialCount+stagedAvatarCount:0)
        << " hybridBackground=" << useHybridBackground
        << " background=" << (useHybridBackground?"captured-pre-water-opengl":"native-layers")
        << " depth=" << (useHybridBackground?"captured-scene-and-visible-water":
            nativeWaterDepth?"native-geometry-and-water":"native-geometry")
        << " preWaterAlphaDraws=" << (owner->preWaterAlpha?owner->preWaterAlpha->drawCount():0)
        << " postWaterAlphaDraws=" << (owner->postWaterAlpha?owner->postWaterAlpha->drawCount():0)
        << " forwardLegacyDirectionalShadowDraws=" << owner->legacyDirectionalShadowDraws
        << " forwardLegacySSRNative=" << (owner->legacySsrDraws>0)
        << " forwardLegacySSRDraws=" << owner->legacySsrDraws
        << " forwardRiggedLegacySSRDraws=" << owner->riggedLegacySsrDraws
        << " forwardLegacySSRPreWaterDraws=" << owner->legacySsrPreWaterDraws
        << " forwardLegacySSRPostWaterDraws=" << owner->legacySsrPostWaterDraws
        << " forwardLegacySSRProbeMode=" << (owner->legacySpatialReflectionDraws?
            "owned-spatial-radiance-and-irradiance":"owned-default-probes")
        << " forwardLegacySpatialReflectionDraws=" << owner->legacySpatialReflectionDraws
        << " forwardRiggedLegacySpatialReflectionDraws=" << owner->riggedLegacySpatialReflectionDraws
        << " forwardLegacySpatialPreWaterDraws=" << owner->legacySpatialPreWaterDraws
        << " forwardLegacySpatialPostWaterDraws=" << owner->legacySpatialPostWaterDraws
        << " opaqueLegacySSRNative=" << (owner->opaqueLegacySsrLayers>0)
        << " opaqueLegacySSRLayers=" << owner->opaqueLegacySsrLayers
        << " opaqueLegacySSRDraws=" << owner->opaqueLegacySsrDraws
        << " opaqueRiggedLegacySSRDraws=" << owner->opaqueLegacySsrRiggedDraws
        << " opaqueLegacySSRProbeMode=" << (owner->opaqueLegacySpatialReflectionLayers?
            "owned-spatial-radiance-and-irradiance":"owned-default-probes")
        << " opaqueLegacySpatialReflectionLayers=" << owner->opaqueLegacySpatialReflectionLayers
        << " opaqueLegacySpatialReflectionDraws=" << owner->opaqueLegacySpatialReflectionDraws
        << " opaqueRiggedLegacySpatialReflectionDraws=" << owner->opaqueRiggedLegacySpatialReflectionDraws
        << " legacySpatialProbeMode=" << (owner->opaqueLegacySpatialReflectionLayers || owner->legacySpatialReflectionDraws?
            "owned-spatial-radiance-and-irradiance":"owned-default-probes")
        << " legacyLocalRadianceCubes=" << ((owner->opaqueLegacySpatialReflectionLayers || owner->legacySpatialReflectionDraws)?
            owner->pbrSpatialProbes.localRadiance().cubes().size():0)
        << " forwardPbrDirectionalShadowDraws=" << owner->pbrDirectionalShadowDraws
        << " forwardPbrSpatialReflectionDraws=" << owner->pbrSpatialReflectionDraws
        << " forwardRiggedPbrSpatialReflectionDraws=" << owner->riggedPbrSpatialReflectionDraws
        << " forwardPbrProbeMode=" << (owner->pbrSpatialReflectionDraws?
            "owned-spatial-radiance-and-irradiance":"owned-default-probes")
        << " forwardPbrSSRNative=" << (owner->pbrSsrDraws>0)
        << " forwardPbrSSRDraws=" << owner->pbrSsrDraws
        << " forwardRiggedPbrSSRDraws=" << owner->riggedPbrSsrDraws
        << " forwardPbrSSRPreWaterDraws=" << owner->pbrSsrPreWaterDraws
        << " forwardPbrSSRPostWaterDraws=" << owner->pbrSsrPostWaterDraws
        << " opaquePbrSpatialReflectionLayers=" << owner->opaquePbrSpatialReflectionLayers
        << " opaquePbrSpatialReflectionDraws=" << owner->opaquePbrSpatialReflectionDraws
        << " opaqueRiggedPbrSpatialReflectionDraws=" << owner->opaqueRiggedPbrSpatialReflectionDraws
        << " opaquePbrProbeMode=" << (owner->opaquePbrSpatialReflectionLayers?
            "owned-spatial-radiance-and-irradiance":"owned-default-probes")
        << " opaquePbrSSRNative=" << (owner->opaqueSsrLayers>0)
        << " opaquePbrSSRLayers=" << owner->opaqueSsrLayers
        << " opaquePbrSSRDraws=" << owner->opaqueSsrDraws
        << " opaqueRiggedPbrSSRDraws=" << owner->opaqueSsrRiggedDraws
        << " terrainPbrSpatialReflection=" << owner->terrainPbrSpatialReflection
        << " terrainPbrSpatialReflectionDraws=" << (owner->terrainPbrSpatialReflection?owner->terrainPbrDrawCount:0)
        << " terrainPbrSpatialReflectionBatches=" << (owner->terrainPbrSpatialReflection?owner->terrainPbrMaterialBatchCount:0)
        << " terrainPbrProbeMode=" << (owner->terrainPbrSpatialReflection?
            "owned-spatial-radiance-and-irradiance":"owned-default-probes")
        << " terrainPbrSSRNative=" << owner->terrainSsr
        << " terrainPbrSSRDraws=" << (owner->terrainSsr?owner->terrainPbrDrawCount:0)
        << " SSRRequested=" << owner->ssrRequested
        << " SSRSourceFrame=" << (owner->ssrInput.history?owner->ssrInput.history->frame():0)
        << " SSRHistoryMode=" << (owner->ssrInput.history?"previous-native-preview":
            owner->ssrRequested?"seed-native-preview":"disabled")
        << " SSRContinuousHistory=0 SSRSceneImageImports=0"
        << " opaqueSimpleShinyLayers=" << owner->opaqueSimpleShinyLayers
        << " opaqueSimpleShinyDraws=" << owner->opaqueSimpleShinyDraws
        << " opaqueRiggedSimpleShinyDraws=" << owner->opaqueRiggedSimpleShinyDraws
        << " opaqueSimpleShinySpatialLayers=" << owner->opaqueSimpleShinySpatialLayers
        << " opaqueSimpleShinySpatialDraws=" << owner->opaqueSimpleShinySpatialDraws
        << " opaqueSimpleShinySSRNative=" << (owner->opaqueSimpleShinySsrLayers>0)
        << " opaqueSimpleShinySSRLayers=" << owner->opaqueSimpleShinySsrLayers
        << " opaqueSimpleShinySSRDraws=" << owner->opaqueSimpleShinySsrDraws
        << " opaqueRiggedSimpleShinySSRDraws=" << owner->opaqueRiggedSimpleShinySsrDraws
        << " opaqueSimpleShinyProbeMode=" << (owner->opaqueSimpleShinySpatialLayers?
            "owned-spatial-radiance-and-irradiance":owner->opaqueSimpleShinyLayers?
            "owned-default-probes":"original-diffuse-path")
        << " opaqueSimpleShinyLocalRadianceCubes=" << (owner->opaqueSimpleShinySpatialLayers?
            owner->pbrSpatialProbes.localRadiance().cubes().size():0)
        << " forwardSimpleDirectionalShadowDraws=" << owner->simpleDirectionalShadowDraws
        << " forwardSimpleLocalLightDraws=" << owner->simpleLocalLightDraws
        << " forwardSimpleSpotLightDraws=" << owner->simpleSpotLightDraws
        << " forwardSimpleActiveLocalLights=" << owner->simpleActiveLocalLights
        << " forwardRiggedSimpleLocalLightDraws=" << owner->riggedSimpleLocalLightDraws
        << " forwardSimpleLocalLightMode=owned-hardware-cone-slots1-7"
        << " forwardSimpleDefaultIrradianceDraws=" << owner->simpleDefaultIrradianceDraws
        << " forwardRiggedSimpleDefaultIrradianceDraws=" << owner->riggedSimpleDefaultIrradianceDraws
        << " forwardSimpleSpatialIrradianceDraws=" << owner->simpleSpatialIrradianceDraws
        << " forwardRiggedSimpleSpatialIrradianceDraws=" << owner->riggedSimpleSpatialIrradianceDraws
        << " forwardSimpleProbeMode=" << (owner->simpleSpatialIrradianceDraws?
            "owned-spatial-irradiance":"owned-default-irradiance")
        << " forwardParticleDirectionalShadowDraws=" << owner->particleDirectionalShadowDraws
        << " fullbrightShinyDraws=" << (owner->opaqueFullbrightShiny?owner->opaqueFullbrightShiny->drawCount():0)
        << " nativeDefaultShiny=" << (owner->opaqueFullbrightShiny && owner->opaqueFullbrightShiny->nativeDefaultProbes())
        << " shinyDefaultProbeUploads=" << (owner->opaqueFullbrightShiny?owner->opaqueFullbrightShiny->defaultProbeUploadCount():0)
        << " fullbrightShinyRiggedDraws=" << (owner->opaqueFullbrightShiny?owner->opaqueFullbrightShiny->riggedCount():0)
        << " fullbrightShinyReflectionDraws=" << (owner->opaqueFullbrightShiny?owner->opaqueFullbrightShiny->reflectionDrawCount():0)
        << " fullbrightShinySpatialDraws=" << (owner->opaqueFullbrightShiny?owner->opaqueFullbrightShiny->spatialReflectionDrawCount():0)
        << " fullbrightShinySsrDraws=0"
        << " postBumpDraws=" << (owner->opaquePostBump?owner->opaquePostBump->drawCount():0)
        << " postBumpRiggedDraws=" << (owner->opaquePostBump?owner->opaquePostBump->riggedCount():0)
        << " postBumpPolygonOffsetDraws=" << (owner->opaquePostBump?owner->opaquePostBump->polygonOffsetDrawCount():0)
        << " opaqueFullbrightDraws=" << (owner->opaqueFullbright?owner->opaqueFullbright->drawCount():0)
        << " opaqueFullbrightRiggedDraws=" << (owner->opaqueFullbright?owner->opaqueFullbright->riggedCount():0)
        << " opaqueFullbrightMaskDraws=" << (owner->opaqueFullbrightMask?owner->opaqueFullbrightMask->drawCount():0)
        << " opaqueFullbrightMaskRiggedDraws=" << (owner->opaqueFullbrightMask?owner->opaqueFullbrightMask->riggedCount():0)
        << " postBumpOrder=fullbright-base,static-shiny,static-emboss,rigged-shiny,rigged-emboss,fullbright-mask"
        << " opaqueGlowDraws=" << (owner->opaqueGlow?owner->opaqueGlow->drawCount():0)
        << " opaqueGlowPbrDraws=" << owner->opaqueGlowPbrDraws
        << " opaqueGlowRiggedDraws=" << owner->opaqueGlowRiggedDraws
        << " motion=zero-single-reset-frame postWaterAlpha=" << (owner->postWaterAlpha!=nullptr)
        << " alphaAnimation=owned-current-frame"
        << " bloomNative=" << (owner->bloom!=nullptr)
        << " bloomEnabled=" << (owner->bloom && owner->bloom->parameters().enabled)
        << " bloomPasses=" << (owner->bloom?owner->bloom->parameters().passCount():0)
        << " bloomNoise=" << (owner->bloom && owner->bloom->parameters().noise)
        << " glowCoverage=" << (owner->opaqueGlow?"opaque-and-post-water-alpha":owner->bloom?"post-water-alpha":"none")
        << " bloomComposition=display-rgb-after-dlss"
        << " displayHDR=" << displayInput.hdr << " displayNoPost=" << displayInput.noPost
        << " sdrTransfer=" << static_cast<unsigned>(toneMap.transfer)
        << " manualExposure=" << toneMap.manualExposure << " tonemapMix=" << toneMap.tonemapMix
        << " dynamicExposure=" << (owner->exposure?"native-no-fade":"inactive")
        << " skyHdrScale=" << (includeSkyTerrainWaterPresent?owner->deferredSkyPolicy.skyHdrScale:1.f)
        << " skyClassicMode=" << (includeSkyTerrainWaterPresent?owner->deferredSkyPolicy.classicMode:0)
        << " skyDeferredScale=" << (includeSkyTerrainWaterPresent?owner->deferredSkyPolicy.scale():1.f)
        << " nativeExposureValue=" << nativeExposureValue
        << " exposureOpaqueNormalLayers=" << (owner->exposure?owner->exposure->layerCount():0)
        << " exposureHistory=no-fade exposurePriorGlow=zero-reset-frame exposureImageImports=0"
        << LL_ENDL;
    if(regressionPresentation && regression->activeCase()) regression->observe(regressionFinal);

    owner->preWaterAlpha.reset(); owner->postWaterAlpha.reset(); owner->opaqueGlow.reset();
    owner->avatarAlpha.reset();
    owner->avatarAlphaHairDraws=owner->avatarAlphaLashDraws=owner->avatarAlphaSkirtDraws=0;
    owner->avatarAlphaDepthOnlyDraws=owner->avatarAlphaRgbOnlyDraws=0;
    owner->opaqueBumpSequence.reset();
    owner->opaqueFullbright.reset();
    owner->opaqueFullbrightMask.reset();
    owner->opaquePostBump.reset();
    owner->opaqueFullbrightShiny.reset();
    owner->ssrInput={}; owner->ssrCandidate.reset(); owner->ssrRequested=false; owner->terrainSsr=false;
    owner->opaqueSsrLayers=owner->opaqueSsrDraws=owner->opaqueSsrRiggedDraws=0;
    owner->simpleLocalLightDraws=0; owner->simpleSpotLightDraws=0;
    owner->simpleActiveLocalLights=0; owner->riggedSimpleLocalLightDraws=0;
    owner->simpleDefaultIrradianceDraws=0; owner->riggedSimpleDefaultIrradianceDraws=0;
    owner->simpleSpatialIrradianceDraws=0; owner->riggedSimpleSpatialIrradianceDraws=0;
    owner->simpleSpatialProbes.clear();
    owner->pbrSpatialProbes.clear();
    owner->pbrSpatialReflectionDraws=0; owner->riggedPbrSpatialReflectionDraws=0;
    owner->pbrSsrDraws=owner->riggedPbrSsrDraws=0;
    owner->pbrSsrPreWaterDraws=owner->pbrSsrPostWaterDraws=0;
    owner->legacySsrDraws=owner->riggedLegacySsrDraws=0;
    owner->legacySsrPreWaterDraws=owner->legacySsrPostWaterDraws=0;
    owner->opaqueLegacySsrLayers=owner->opaqueLegacySsrDraws=owner->opaqueLegacySsrRiggedDraws=0;
    owner->legacySpatialReflectionDraws=owner->riggedLegacySpatialReflectionDraws=0;
    owner->legacySpatialPreWaterDraws=owner->legacySpatialPostWaterDraws=0;
    owner->opaqueLegacySpatialReflectionLayers=owner->opaqueLegacySpatialReflectionDraws=0;
    owner->opaqueRiggedLegacySpatialReflectionDraws=0;
    owner->opaqueSimpleDiffuseLayers=owner->opaqueSimpleDiffuseDraws=owner->opaqueRiggedSimpleDiffuseDraws=0;
    owner->opaqueSimpleDiffuseMaskDraws=owner->opaqueSimpleDiffuseSpatialLayers=0;
    owner->opaqueSimpleShinyLayers=owner->opaqueSimpleShinyDraws=owner->opaqueRiggedSimpleShinyDraws=0;
    owner->opaqueSimpleShinySpatialLayers=owner->opaqueSimpleShinySpatialDraws=0;
    owner->opaqueSimpleShinySsrLayers=owner->opaqueSimpleShinySsrDraws=owner->opaqueRiggedSimpleShinySsrDraws=0;
    owner->opaquePbrSpatialReflectionLayers=0; owner->opaquePbrSpatialReflectionDraws=0;
    owner->opaqueRiggedPbrSpatialReflectionDraws=0;
    owner->terrainPbrSpatialReflection=false;
    owner->legacyDirectionalShadowDraws=0; owner->pbrDirectionalShadowDraws=0;
    owner->simpleDirectionalShadowDraws=0; owner->particleDirectionalShadowDraws=0;
    owner->opaqueGlowPbrDraws=0; owner->opaqueGlowRiggedDraws=0;
    owner->bloom.reset(); owner->exposure.reset(); owner->exposureReadback={}; owner->stagedWater.Reset();
    owner->nativeWater.reset(); owner->opaqueWaterHaze.reset(); owner->waterHaze.reset(); owner->waterExclusion.reset();

    return dlssPassed;
#endif
}

bool FiredodoRenderBridge::armNativeTerrainTreeSceneDiagnostic(U64 frame)
{
    if(!frame || mNativeTerrainTreeSceneArmed || mNativeTerrainTreeSceneDiagnostic)
    {
        LL_WARNS("Firedodo") << "NativeTerrainTreeSceneOnce rejected: prior ownership remains pending."
            << LL_ENDL;
        return false;
    }
    mNativeTerrainTreeSceneArmed=true;
    mNativeTerrainTreeSceneFrame=frame;
    LL_INFOS("Firedodo") << "NativeTerrainTreeSceneOnce armed frame=" << frame
        << " path=same-frame-lit-terrain,lit-classic-tree,ordered-scene-resolve-compose,no-present"
        << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::runNativeTerrainTreeSceneDiagnostic()
{
    if(!mNativeTerrainTreeSceneArmed) return true;
    const U64 requestedFrame=mNativeTerrainTreeSceneFrame;
    mNativeTerrainTreeSceneArmed=false;
    mNativeTerrainTreeSceneFrame=0;

    auto* terrain=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    auto* tree=static_cast<NativeTreeDiagnosticOwner*>(mNativeTreeDiagnostic);
    const bool inputsReady=terrain && tree && terrain->scene && terrain->lighting &&
        tree->scene && tree->lighting && terrain->scene->valid() && terrain->lighting->valid() &&
        tree->scene->valid() && tree->lighting->valid() &&
        terrain->frame==requestedFrame && tree->frame==requestedFrame &&
        terrain->width==tree->width && terrain->height==tree->height &&
        terrain->lighting->coverage()==firedodo_native::Terrain &&
        tree->lighting->coverage()==(firedodo_native::Opaque|firedodo_native::Alpha);
    if(!inputsReady)
    {
        LL_WARNS("Firedodo") << "NativeTerrainTreeSceneOnce FAIL reason=incomplete-same-frame-input"
            << " requestedFrame=" << requestedFrame
            << " terrainFrame=" << (terrain?terrain->frame:0)
            << " treeFrame=" << (tree?tree->frame:0) << LL_ENDL;
        return false;
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);

    firedodo_native::TerrainLitSceneInput terrainInput,treeInput;
    firedodo_native::LitSceneLayerSet layers;
    if(!terrainInput.bind(*terrain->lighting,*terrain->scene) ||
       !treeInput.bind(*tree->lighting,*tree->scene) ||
       !layers.add(terrainInput) || !layers.add(treeInput) || !layers.valid() ||
       layers.coverage()!=(firedodo_native::Terrain|firedodo_native::Opaque|
           firedodo_native::Alpha))
    {
        LL_WARNS("Firedodo") << "NativeTerrainTreeSceneOnce FAIL reason=layer-admission"
            << LL_ENDL;
        return false;
    }

    auto candidate=std::make_unique<NativeTerrainTreeSceneDiagnosticOwner>();
    candidate->frame=requestedFrame; candidate->width=terrain->width;
    candidate->height=terrain->height;
    HRESULT hr=candidate->commands.create(device,queue);
    if(SUCCEEDED(hr))
    {
        candidate->fenceIdentity=reinterpret_cast<firedodo_native::Id>(
            candidate->commands.fence());
        const firedodo_native::Config config{{candidate->width,candidate->height},
            {candidate->width,candidate->height}};
        hr=candidate->scene.create(device,config,1,0x5452454554455252ull,
            candidate->fenceIdentity);
    }
    if(SUCCEEDED(hr)) hr=candidate->commands.begin();
    firedodo_native::CopySceneResolver resolver;
    if(SUCCEEDED(hr)) hr=candidate->scene.recordResolved(0,candidate->commands.list(),layers,
        resolver,candidate->commands.recordingValue(),candidate->ticket);
    if(SUCCEEDED(hr))
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={candidate->scene.depth(candidate->ticket),
            D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE};
        candidate->commands.list()->ResourceBarrier(1,&barrier);
        hr=candidate->colorReadback.create(device,
            candidate->scene.finalColor(candidate->ticket),candidate->width,candidate->height);
    }
    if(SUCCEEDED(hr)) hr=candidate->colorReadback.record(candidate->commands.list(),
        candidate->scene.finalColor(candidate->ticket));
    if(SUCCEEDED(hr)) hr=candidate->depthReadback.create(device,
        candidate->scene.depth(candidate->ticket),candidate->width,candidate->height);
    if(SUCCEEDED(hr)) hr=candidate->depthReadback.record(candidate->commands.list(),
        candidate->scene.depth(candidate->ticket));
    if(SUCCEEDED(hr)) hr=candidate->scene.seal(candidate->ticket,
        candidate->commands.recordingValue());
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeTerrainTreeSceneOnce FAIL reason=record hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }

    auto* owner=candidate.release();
    mNativeTerrainTreeSceneDiagnostic=owner;
    hr=owner->commands.submit();
    if(FAILED(hr))
    {
        owner->uncertain=true;
        LL_WARNS("Firedodo") << "NativeTerrainTreeSceneOnce FAIL reason=submit hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true;
    hr=owner->commands.wait(30000);
    if(FAILED(hr))
    {
        owner->uncertain=true;
        LL_WARNS("Firedodo") << "NativeTerrainTreeSceneOnce FAIL reason=retirement hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;

    std::vector<float> terrainColor,treeColor,combinedColor;
    std::vector<float> terrainDepth,treeDepth,combinedDepth;
    bool exact=SUCCEEDED(terrain->lightingReadback.copyRgba32f(terrainColor)) &&
        SUCCEEDED(tree->lightingReadback.copyRgba32f(treeColor)) &&
        SUCCEEDED(terrain->depthReadback.copyR32f(terrainDepth)) &&
        SUCCEEDED(tree->depthReadback.copyR32f(treeDepth)) &&
        SUCCEEDED(owner->colorReadback.copyRgba32f(combinedColor)) &&
        SUCCEEDED(owner->depthReadback.copyR32f(combinedDepth));
    const std::size_t pixels=std::size_t(owner->width)*owner->height;
    exact=exact && terrainColor.size()==pixels*4 && treeColor.size()==pixels*4 &&
        combinedColor.size()==pixels*4 && terrainDepth.size()==pixels &&
        treeDepth.size()==pixels && combinedDepth.size()==pixels;
    std::uint64_t terrainPixels=0,treePixels=0,overlapPixels=0,clearPixels=0;
    const float clear[4]={0.f,0.f,0.f,1.f};
    for(std::size_t pixel=0;exact && pixel<pixels;++pixel)
    {
        const bool hasTerrain=terrainDepth[pixel]<1.f;
        const bool hasTree=treeDepth[pixel]<1.f;
        terrainPixels+=hasTerrain; treePixels+=hasTree;
        overlapPixels+=hasTerrain && hasTree; clearPixels+=!hasTerrain && !hasTree;
        // Terrain is recorded first; LESS_EQUAL deliberately lets the later
        // classic-tree layer win an exact depth tie.
        const bool treeWins=hasTree && (!hasTerrain || treeDepth[pixel]<=terrainDepth[pixel]);
        const float expectedDepth=treeWins?treeDepth[pixel]:
            (hasTerrain?terrainDepth[pixel]:1.f);
        exact=combinedDepth[pixel]==expectedDepth;
        const auto& source=treeWins?treeColor:terrainColor;
        for(unsigned component=0;exact && component<4;++component)
        {
            const float expected=(treeWins || hasTerrain)?source[pixel*4+component]:
                clear[component];
            exact=combinedColor[pixel*4+component]==expected;
        }
    }
    firedodo_native::CloudReadbackStats colorStats,depthStats;
    const bool inspected=SUCCEEDED(owner->colorReadback.inspect(colorStats)) &&
        SUCCEEDED(owner->depthReadback.inspect(depthStats));
    const HRESULT retired=owner->scene.retire(owner->fenceIdentity,owner->commands.submitted());
    const bool passed=exact && inspected && colorStats.finite && depthStats.finite &&
        terrainPixels && treePixels && SUCCEEDED(retired);
    LL_INFOS("Firedodo") << "NativeTerrainTreeSceneOnce " << (passed?"PASS":"FAIL")
        << " frame=" << requestedFrame << " extent=" << owner->width << 'x' << owner->height
        << " coverage=0x" << std::hex << layers.coverage() << std::dec
        << " terrainPixels=" << terrainPixels << " treePixels=" << treePixels
        << " overlapPixels=" << overlapPixels << " clearPixels=" << clearPixels
        << " colorHash=0x" << std::hex << colorStats.hash
        << " depthHash=0x" << depthStats.hash << std::dec
        << " exactNearest=" << exact
        << " path=same-frame-lit-terrain,lit-classic-tree,ordered-scene-resolve-compose,"
           "less-equal-depth,exact-color-depth-readback,no-replacement,no-present"
        << LL_ENDL;
    delete owner;
    mNativeTerrainTreeSceneDiagnostic=nullptr;
    return passed;
}

bool FiredodoRenderBridge::captureNativeTerrainParityBaseline(
    firedodo_native::TerrainParityReference& reference,std::uint32_t width,std::uint32_t height)
{
    reference={};
#if !LL_WINDOWS
    if(!width || !height) return false;
    gGL.flush();
    GLint drawFbo=0; glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&drawFbo);
    struct Api
    {
        void glBindBuffer(GLenum target,GLuint id) { ::glBindBuffer(target,id); }
        void glBindFramebuffer(GLenum target,GLuint id) { ::glBindFramebuffer(target,id); }
    } api;
    bool captured=drawFbo!=0;
    std::string diagnostic;
    for(unsigned index=0;captured && index<reference.before.size();++index)
    {
        const GLenum attachment=GL_COLOR_ATTACHMENT0+index;
        GLint type=0,name=0,level=0;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,attachment,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,attachment,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name);
        if(type==GL_TEXTURE)
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,attachment,
                GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
        int capturedWidth=static_cast<int>(width),capturedHeight=static_cast<int>(height);
        captured=type==GL_TEXTURE && name>0 && level==0 &&
            firedodo_alpha_capture::readRGBA(api,capturedWidth,capturedHeight,
                static_cast<GLuint>(name),reference.before[index]) &&
            capturedWidth==static_cast<int>(width) && capturedHeight==static_cast<int>(height);
        if(!captured) diagnostic="attachment="+std::to_string(index)+" type="+
            std::to_string(type)+" name="+std::to_string(name)+" level="+std::to_string(level)+
            " extent="+std::to_string(capturedWidth)+"x"+std::to_string(capturedHeight);
    }
    if(captured)
    {
        GLint type=0,name=0,level=0;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name);
        if(type==GL_TEXTURE)
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
        int capturedWidth=static_cast<int>(width),capturedHeight=static_cast<int>(height);
        captured=type==GL_TEXTURE && name>0 && level==0 &&
            firedodo_alpha_capture::readDepth(api,capturedWidth,capturedHeight,
                static_cast<GLuint>(name),reference.depth) &&
            capturedWidth==static_cast<int>(width) && capturedHeight==static_cast<int>(height);
        if(!captured) diagnostic="depth type="+std::to_string(type)+" name="+
            std::to_string(name)+" level="+std::to_string(level)+" extent="+
            std::to_string(capturedWidth)+"x"+std::to_string(capturedHeight);
    }
    if(!captured)
    {
        reference={};
        LL_WARNS("Firedodo") << "NativeTerrainParityOnce OpenGL MRT capture failed fbo="
            << drawFbo << ' ' << diagnostic << LL_ENDL;
        return false;
    }
    reference.width=width; reference.height=height;
    return reference.valid();
#else
    (void)width;
    (void)height;
    return false;
#endif
}

bool FiredodoRenderBridge::runNativeTerrainDiagnostic(
    const firedodo_native::TerrainSnapshot& snapshot,
    const firedodo_native::TerrainFrameView& view,
    const firedodo_native::TerrainParityReference* reference,
    bool transferToScene,
    const firedodo_native::TerrainLightingParameters* lightingParameters,
    bool deferSunShadow,
    bool deferAmbientOcclusion,
    bool deferPointLights,
    bool deferSpotLights,
    bool deferComposition,
    bool deferResolve,
    bool deferDlss,
    bool deferDlssSdr,
    bool deferDlssPresent,
    bool deferSkyTerrainPresent)
{
    const bool lightScene=lightingParameters!=nullptr;
    const bool deferLightMap=deferSunShadow || deferAmbientOcclusion || deferPointLights ||
        deferSpotLights || deferComposition || deferResolve || deferDlss || deferDlssSdr ||
        deferDlssPresent || deferSkyTerrainPresent;
    if(deferLightMap && !lightScene) return false;
    if(lightScene && !lightingParameters->valid())
    {
        LL_WARNS("Firedodo") << "NativeTerrainLightingOnce rejected invalid live lighting packet."
            << LL_ENDL;
        return false;
    }
    transferToScene=transferToScene || lightScene;
    if(!snapshot.ready() || !view.valid(snapshot.draws().size()))
    {
        LL_WARNS("Firedodo") << "NativeTerrainOnce rejected invalid owned input."
            << LL_ENDL;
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
            LL_WARNS("Firedodo") << "NativeTerrainParityOnce rejected invalid OpenGL before/after reference."
                << LL_ENDL;
            return false;
        }
        glReference=std::move(after.before);
        glDepthReference=std::move(after.depth);
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue)
    {
        LL_WARNS("Firedodo") << "NativeTerrainOnce rejected unavailable D3D12 backend."
            << LL_ENDL;
        return false;
    }
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(owner && owner->uncertain) return false;
    if(owner && owner->spotProjectorsSubmitted)
    {
        if(!owner->spotProjectorCommands || !owner->spotProjectors) return false;
        const HRESULT prior=owner->spotProjectors->ready();
        if(prior==E_PENDING) return false;
        if(FAILED(prior)) { owner->uncertain=owner->spotProjectorCommands->poisoned(); return false; }
        owner->spotProjectorsSubmitted=false;
    }
    if(owner && owner->ambientOcclusionSubmitted)
    {
        if(!owner->ambientOcclusionCommands) return false;
        const HRESULT prior=owner->ambientOcclusionCommands->ready();
        if(prior==E_PENDING) return false;
        if(FAILED(prior)) { owner->uncertain=owner->ambientOcclusionCommands->poisoned(); return false; }
        owner->ambientOcclusionSubmitted=false;
    }
    if(owner && owner->projectorShadowSubmitted)
    {
        if(!owner->projectorShadowCommands) return false;
        const HRESULT prior=owner->projectorShadowCommands->ready();
        if(prior==E_PENDING) return false;
        if(FAILED(prior)) { owner->uncertain=owner->projectorShadowCommands->poisoned(); return false; }
        owner->projectorShadowSubmitted=false;
    }
    if(owner && owner->directionalShadowSubmitted)
    {
        if(!owner->directionalShadowCommands) return false;
        const HRESULT prior=owner->directionalShadowCommands->ready();
        if(prior==E_PENDING) return false;
        if(FAILED(prior)) { owner->uncertain=owner->directionalShadowCommands->poisoned(); return false; }
        owner->directionalShadowSubmitted=false;
    }
    if(owner && owner->submitted)
    {
        const HRESULT prior=owner->renderer.ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << "NativeTerrainOnce deferred while the prior submission remains in flight."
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
            LL_WARNS("Firedodo") << "NativeTerrainSceneOnce deferred while the prior scene transfer remains in flight."
                << LL_ENDL;
            return false;
        }
        if(FAILED(prior)) { owner->uncertain=owner->sceneCommands->poisoned(); return false; }
        owner->sceneSubmitted=false;
    }
    if(owner && owner->renderer.emissive()!=snapshot.requiresEmissive())
    {
        delete owner; mNativeTerrainDiagnostic=nullptr; owner=nullptr;
    }
    if(!owner)
    {
        auto candidate=std::make_unique<NativeTerrainDiagnosticOwner>();
        firedodo_native::TerrainPipelineConfig config;
        config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
        config.emissive=snapshot.requiresEmissive();
        std::string diagnostics;
        const HRESULT created=candidate->renderer.create(device,queue,config,snapshot,&diagnostics);
        if(FAILED(created))
        {
            LL_WARNS("Firedodo") << "NativeTerrainOnce creation failed hr=0x" << std::hex
                << created << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        owner=candidate.release(); mNativeTerrainDiagnostic=owner;
    }

    owner->readbacks={}; owner->depthReadback={}; owner->outputSnapshot={};
    owner->sceneOwner.reset(); owner->scene.reset(); owner->lighting.reset();
    owner->directionalAvatarShadowCasters={}; owner->projectorAvatarShadowCasters={};
    owner->ambientOcclusion.reset(); owner->opaqueGeometry.reset();
    owner->ambientOcclusionCommands.reset();
    for(auto& visibility:owner->projectorVisibility) visibility.reset();
    owner->projectorShadows.reset();
    owner->projectorShadowCommands.reset(); owner->projectorShadowCasterDraws=0;
    owner->spotProjectors.reset(); owner->spotProjectorCommands.reset();
    owner->spotProjectorConsumers=0;
    owner->composedTargets.reset(); owner->composer.reset();
    owner->lightingReadback={}; owner->composedColorReadback={};
    owner->composedDepthReadback={}; owner->resolvedColorReadback={};
    owner->terrainDlssReadback={}; owner->terrainDlssSdrReadback={};
    owner->preWaterAlpha.reset(); owner->postWaterAlpha.reset(); owner->opaqueGlow.reset();
    owner->avatarAlpha.reset();
    owner->avatarAlphaHairDraws=owner->avatarAlphaLashDraws=owner->avatarAlphaSkirtDraws=0;
    owner->avatarAlphaDepthOnlyDraws=owner->avatarAlphaRgbOnlyDraws=0;
    owner->opaqueBumpSequence.reset();
    owner->opaqueFullbright.reset();
    owner->opaqueFullbrightMask.reset();
    owner->opaquePostBump.reset();
    owner->opaqueFullbrightShiny.reset();
    owner->ssrInput={}; owner->ssrCandidate.reset(); owner->ssrRequested=false; owner->terrainSsr=false;
    owner->opaqueSsrLayers=owner->opaqueSsrDraws=owner->opaqueSsrRiggedDraws=0;
    owner->simpleLocalLightDraws=0; owner->simpleSpotLightDraws=0;
    owner->simpleActiveLocalLights=0; owner->riggedSimpleLocalLightDraws=0;
    owner->simpleDefaultIrradianceDraws=0; owner->riggedSimpleDefaultIrradianceDraws=0;
    owner->simpleSpatialIrradianceDraws=0; owner->riggedSimpleSpatialIrradianceDraws=0;
    owner->simpleSpatialProbes.clear();
    owner->pbrSpatialProbes.clear();
    owner->pbrSpatialReflectionDraws=0; owner->riggedPbrSpatialReflectionDraws=0;
    owner->pbrSsrDraws=owner->riggedPbrSsrDraws=0;
    owner->pbrSsrPreWaterDraws=owner->pbrSsrPostWaterDraws=0;
    owner->legacySsrDraws=owner->riggedLegacySsrDraws=0;
    owner->legacySsrPreWaterDraws=owner->legacySsrPostWaterDraws=0;
    owner->opaqueLegacySsrLayers=owner->opaqueLegacySsrDraws=owner->opaqueLegacySsrRiggedDraws=0;
    owner->legacySpatialReflectionDraws=owner->riggedLegacySpatialReflectionDraws=0;
    owner->legacySpatialPreWaterDraws=owner->legacySpatialPostWaterDraws=0;
    owner->opaqueLegacySpatialReflectionLayers=owner->opaqueLegacySpatialReflectionDraws=0;
    owner->opaqueRiggedLegacySpatialReflectionDraws=0;
    owner->opaqueSimpleDiffuseLayers=owner->opaqueSimpleDiffuseDraws=owner->opaqueRiggedSimpleDiffuseDraws=0;
    owner->opaqueSimpleDiffuseMaskDraws=owner->opaqueSimpleDiffuseSpatialLayers=0;
    owner->opaqueSimpleShinyLayers=owner->opaqueSimpleShinyDraws=owner->opaqueRiggedSimpleShinyDraws=0;
    owner->opaqueSimpleShinySpatialLayers=owner->opaqueSimpleShinySpatialDraws=0;
    owner->opaqueSimpleShinySsrLayers=owner->opaqueSimpleShinySsrDraws=owner->opaqueRiggedSimpleShinySsrDraws=0;
    owner->opaquePbrSpatialReflectionLayers=0; owner->opaquePbrSpatialReflectionDraws=0;
    owner->opaqueRiggedPbrSpatialReflectionDraws=0;
    owner->terrainPbrSpatialReflection=false;
    owner->legacyDirectionalShadowDraws=0; owner->pbrDirectionalShadowDraws=0;
    owner->simpleDirectionalShadowDraws=0; owner->particleDirectionalShadowDraws=0;
    owner->opaqueGlowPbrDraws=0; owner->opaqueGlowRiggedDraws=0;
    owner->bloom.reset(); owner->exposure.reset(); owner->exposureReadback={}; owner->stagedWater.Reset();
    owner->nativeWater.reset(); owner->opaqueWaterHaze.reset(); owner->waterHaze.reset(); owner->waterExclusion.reset();
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    owner->terrainDlssResolver.reset(); owner->terrainDlssQueue.reset();
    owner->terrainDlssSubmission={}; owner->terrainDlssTimeline=nullptr;
    owner->terrainDlssSdr.reset(); owner->terrainDlssSdrReadAllocator.Reset();
    owner->terrainDlssPresentation.reset();
    owner->terrainDlssSdrReadList.Reset();
#endif
    owner->sceneCommands.reset();
    owner->ssrInput={}; owner->ssrCandidate.reset(); owner->ssrRequested=false;
    owner->terrainSsr=false; owner->opaqueSsrLayers=owner->opaqueSsrDraws=owner->opaqueSsrRiggedDraws=0;
    owner->pbrSsrDraws=owner->riggedPbrSsrDraws=0;
    owner->pbrSsrPreWaterDraws=owner->pbrSsrPostWaterDraws=0;
    owner->legacySsrDraws=owner->riggedLegacySsrDraws=0;
    owner->legacySsrPreWaterDraws=owner->legacySsrPostWaterDraws=0;
    owner->opaqueLegacySsrLayers=owner->opaqueLegacySsrDraws=owner->opaqueLegacySsrRiggedDraws=0;
    owner->legacySpatialReflectionDraws=owner->riggedLegacySpatialReflectionDraws=0;
    owner->legacySpatialPreWaterDraws=owner->legacySpatialPostWaterDraws=0;
    owner->opaqueLegacySpatialReflectionLayers=owner->opaqueLegacySpatialReflectionDraws=0;
    owner->opaqueRiggedLegacySpatialReflectionDraws=0;
    owner->opaqueSimpleDiffuseLayers=owner->opaqueSimpleDiffuseDraws=owner->opaqueRiggedSimpleDiffuseDraws=0;
    owner->opaqueSimpleDiffuseMaskDraws=owner->opaqueSimpleDiffuseSpatialLayers=0;
    owner->opaqueSimpleShinyLayers=owner->opaqueSimpleShinyDraws=owner->opaqueRiggedSimpleShinyDraws=0;
    owner->opaqueSimpleShinySpatialLayers=owner->opaqueSimpleShinySpatialDraws=0;
    owner->opaqueSimpleShinySsrLayers=owner->opaqueSimpleShinySsrDraws=owner->opaqueRiggedSimpleShinySsrDraws=0;
    owner->hasPbr=snapshot.hasPbrMaterials();
    owner->terrainPbrMaterialBatchCount=0;
    for(std::size_t batch=0;batch<snapshot.materialBatchCount();++batch)
        owner->terrainPbrMaterialBatchCount+=
            snapshot.materialAt(batch).mode==firedodo_native::TerrainMode::PbrMaterials;
    owner->terrainPbrDrawCount=static_cast<std::size_t>(std::count_if(
        snapshot.draws().begin(),snapshot.draws().end(),[&snapshot](const auto& draw) {
            return snapshot.materialAt(draw.materialBatch).mode==firedodo_native::TerrainMode::PbrMaterials;
        }));
    owner->emissive=owner->renderer.emissive();
    owner->pbrLighting={};
    owner->nativeOpaquePbrLighting={};owner->nativeOpaqueInputs={};
    owner->nativeOpaquePublication.reset();owner->nativeOpaqueProbeConsumers=0;owner->nativeAlphaProbeConsumers=0;
    owner->nativeSceneProbesRequested=lightScene && deferSkyTerrainPresent &&
        gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes");
    owner->nativeSceneProbesRejected=false;owner->nativeSceneProbes={};owner->nativeSceneProbeUniformBytes.clear();
    owner->nativeSceneProbeBackendEpoch=0;owner->nativeSceneProbeProjection={};owner->nativeSceneProbeProviders=0;
    owner->nativeSceneProbeBankBytes=0;owner->nativeSceneFinalProbes.reset();
    owner->class2SkyObserved=0;owner->class2SkyRejected=false;
    owner->deferredSkyPolicy={};
    owner->waterAbsorption={};
    owner->sunShadowPending=false;
    owner->ambientOcclusionPending=false;
    owner->pointLightsPending=false;
    owner->spotLightsPending=false;
    owner->compositionPending=false;
    owner->resolvePending=false;
    owner->dlssPending=false;
    owner->dlssSdrPending=false;
    owner->dlssPresentPending=false;
    owner->skyTerrainPresentPending=false;
    // This ordinary integration is restricted to the combined main preview.
    // Select before any early CPU probe-bank import, then recheck the scope
    // and capture actual main-view metadata at final deferred relighting.
#if !LL_WINDOWS
    const bool nativeOpaqueCandidate=owner->nativeSceneProbesRequested || (lightScene && deferSkyTerrainPresent &&
        selectNativeDefaultProbeForOrdinary(static_cast<const NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource),
            mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this,
            owner->nativeOpaqueInputs,owner->nativeOpaquePublication));
#else
    const bool nativeOpaqueCandidate=owner->nativeSceneProbesRequested;
#endif
#if !LL_WINDOWS
    if(lightScene && owner->hasPbr && !nativeOpaqueCandidate &&
       !captureNativePbrLighting(snapshot.identity().frame,owner->pbrLighting))
        return false;
#else
    if(lightScene && owner->hasPbr && !nativeOpaqueCandidate)
        return false;
#endif
    HRESULT hr=owner->renderer.record(snapshot,view);
    if(SUCCEEDED(hr) && transferToScene) hr=owner->renderer.snapshot(owner->outputSnapshot);
    for(unsigned index=0;SUCCEEDED(hr) && index<owner->readbacks.size();++index)
    {
        hr=owner->readbacks[index].create(device,owner->renderer.output(index),view.width,view.height);
        if(SUCCEEDED(hr)) hr=owner->readbacks[index].record(
            owner->renderer.readbackCommands(),owner->renderer.output(index));
    }
    if(SUCCEEDED(hr)) hr=owner->depthReadback.create(device,owner->renderer.depthOutput(),
        view.width,view.height);
    if(SUCCEEDED(hr)) hr=owner->depthReadback.record(
        owner->renderer.readbackCommands(),owner->renderer.depthOutput());
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeTerrainOnce recording failed hr=0x" << std::hex
            << hr << std::dec << LL_ENDL;
        delete owner; mNativeTerrainDiagnostic=nullptr; return false;
    }
    owner->frame=snapshot.identity().frame; owner->revision=snapshot.identity().revision;
    owner->width=view.width; owner->height=view.height;
    hr=owner->renderer.submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeTerrainOnce submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true;
    hr=owner->renderer.wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeTerrainOnce did not retire within the bounded wait; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;

    bool scenePassed=!transferToScene;
    if(transferToScene)
    {
        firedodo_native::Frame sceneFrame;
        sceneFrame.number=owner->frame;
        sceneFrame.reset=firedodo_native::Reset::FirstFrame;
        sceneFrame.preExposure=lightScene?lightingParameters->preExposure:1.f;
        const firedodo_native::Extent sceneExtent={owner->width,owner->height};
        firedodo_native::TerrainSceneInput sceneInput;
        owner->sceneOwner=std::make_unique<firedodo_native::TerrainSceneFrameOwner>();
        owner->scene=std::make_unique<firedodo_native::TerrainDeferredSceneFrame>();
        owner->sceneCommands=std::make_unique<firedodo_native::CloudCommandContext>();
        hr=owner->sceneOwner->adopt(std::move(owner->outputSnapshot),sceneFrame,sceneExtent,sceneInput)
            ?S_OK:E_INVALIDARG;
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->create(device,queue);
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->begin();
        if(SUCCEEDED(hr)) hr=owner->scene->record(device,owner->sceneCommands->list(),sceneInput);
        if(SUCCEEDED(hr) && lightScene && !deferLightMap)
        {
            owner->lighting=std::make_unique<firedodo_native::TerrainLightingDiagnosticFrame>();
            std::string diagnostics;
            hr=owner->lighting->record(device,owner->sceneCommands->list(),*owner->scene,
                *lightingParameters,&diagnostics,nullptr,nullptr,nullptr,nullptr,nullptr,
                owner->hasPbr?&owner->pbrLighting:nullptr);
            if(FAILED(hr))
                LL_WARNS("Firedodo") << "NativeTerrainLightingOnce recording failed hr=0x"
                    << std::hex << hr << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            if(SUCCEEDED(hr)) hr=owner->lightingReadback.create(device,owner->lighting->color(),
                owner->width,owner->height);
            if(SUCCEEDED(hr)) hr=owner->lightingReadback.record(owner->sceneCommands->list(),
                owner->lighting->color());
        }
        if(SUCCEEDED(hr) && lightScene && deferLightMap)
        {
            owner->lightingParameters=*lightingParameters;
            owner->sunShadowPending=deferSunShadow;
            owner->ambientOcclusionPending=deferAmbientOcclusion;
            owner->pointLightsPending=deferPointLights;
            owner->spotLightsPending=deferSpotLights;
            owner->compositionPending=deferComposition || deferResolve || deferDlss || deferDlssSdr ||
                deferDlssPresent || deferSkyTerrainPresent;
            owner->resolvePending=deferResolve || deferDlss || deferDlssSdr || deferDlssPresent ||
                deferSkyTerrainPresent;
            owner->dlssPending=deferDlss || deferDlssSdr || deferDlssPresent ||
                deferSkyTerrainPresent;
            owner->dlssSdrPending=deferDlssSdr || deferDlssPresent || deferSkyTerrainPresent;
            owner->dlssPresentPending=deferDlssPresent || deferSkyTerrainPresent;
            owner->skyTerrainPresentPending=deferSkyTerrainPresent;
        }
        if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
        if(SUCCEEDED(hr))
        {
            owner->sceneSubmitted=true;
            hr=owner->sceneCommands->wait(5000);
            if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
        }
        if(FAILED(hr))
        {
            owner->sunShadowPending=false;
            owner->ambientOcclusionPending=false;
            owner->pointLightsPending=false;
            owner->spotLightsPending=false;
            owner->compositionPending=false;
            owner->resolvePending=false;
            owner->dlssPending=false;
            owner->dlssSdrPending=false;
            owner->dlssPresentPending=false;
            owner->skyTerrainPresentPending=false;
            owner->uncertain=owner->sceneCommands->poisoned();
            LL_WARNS("Firedodo") << (lightScene?"NativeTerrainLightingOnce ":"NativeTerrainSceneOnce ")
                << "transfer failed; ownership retained hr=0x"
                << std::hex << hr << std::dec << LL_ENDL;
            return false;
        }
        const DXGI_FORMAT expectedFormats[]={DXGI_FORMAT_R8G8B8A8_UNORM,
            DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R16G16B16A16_UNORM,
            DXGI_FORMAT_R32_TYPELESS};
        scenePassed=owner->scene->valid() && owner->scene->coverage()==firedodo_native::Terrain
            && owner->scene->frame().number==owner->frame
            && owner->scene->extent().width==owner->width
            && owner->scene->extent().height==owner->height
            && owner->scene->srvHeap()!=nullptr;
        for(unsigned index=0;scenePassed && index<4;++index)
        {
            auto* resource=owner->scene->resource(index);
            scenePassed=resource && resource->GetDesc().Format==expectedFormats[index]
                && resource!=sceneInput.diffuse() && resource!=sceneInput.specular()
                && resource!=sceneInput.normal() && resource!=sceneInput.depth();
        }
    }

    std::array<firedodo_native::CloudReadbackStats,3> stats{};
    bool inspected=true;
    for(unsigned index=0;index<stats.size();++index)
        inspected=inspected && SUCCEEDED(owner->readbacks[index].inspect(stats[index]));
    firedodo_native::CloudReadbackStats depthStats;
    inspected=inspected && SUCCEEDED(owner->depthReadback.inspect(depthStats));
    firedodo_native::CloudReadbackStats lightingStats;
    const bool lightingInspected=!lightScene || deferLightMap ||
        SUCCEEDED(owner->lightingReadback.inspect(lightingStats));
    const std::uint64_t expected=static_cast<std::uint64_t>(view.width)*view.height;
    const bool d3dPassed=inspected && stats[0].pixels==expected && stats[0].finite &&
        (deferSkyTerrainPresent || stats[0].nonzeroPixels) &&
        stats[1].pixels==expected && stats[1].finite && (owner->hasPbr || stats[1].nonzeroPixels==0) &&
        stats[2].pixels==expected && stats[2].finite && (deferSkyTerrainPresent || stats[2].nonzeroPixels) &&
        depthStats.pixels==expected && depthStats.finite && (deferSkyTerrainPresent || depthStats.nonzeroPixels) &&
        depthStats.minimum>=0.f && depthStats.maximum<=1.f;
    const bool lightingPassed=!lightScene || deferLightMap || (lightingInspected && owner->lighting &&
        owner->lighting->valid() && owner->lighting->coverage()==firedodo_native::Terrain &&
        owner->lighting->frame().number==owner->frame &&
        owner->lighting->extent().width==owner->width &&
        owner->lighting->extent().height==owner->height &&
        owner->lighting->color()->GetDesc().Format==DXGI_FORMAT_R16G16B16A16_FLOAT &&
        lightingStats.pixels==expected && lightingStats.finite && lightingStats.nonzeroPixels);
    std::array<firedodo_native::TerrainPlaneParity,3> parity{};
    firedodo_native::TerrainPlaneParity depthParity{};
    firedodo_native::TerrainDepthCodeDistribution depthCodes{};
    bool parityPassed=!compareOpenGL;
    if(compareOpenGL && d3dPassed)
    {
        std::vector<float> nativeNormal;
        bool parityValid=SUCCEEDED(owner->readbacks[2].copyRgba32f(nativeNormal,true));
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
                    view.width,view.height,tolerances[index],parity[index]);
                // GL and D3D raster/sample interpolation can differ at a tiny
                // number of triangle-edge samples. Diffuse and encoded normal
                // retain strict independent count/fraction/error budgets;
                // the empty specular plane remains exact at its tolerance.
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
            firedodo_native::terrainDepthCodeDistribution(glDepthReference,nativeDepth,glCoverage,
                view.width,view.height,depthCodes);
        // Independent live captures bound the broad GL-D24/D3D32 interpolation
        // difference to 64 D24 codes. A separate count/fraction/magnitude gate
        // admits only sparse opposite-fragment selections at raster edges.
        allMatches=allMatches && parityValid &&
            depthParity.withinRasterEdgeBudget(1024,.001,.02f);
        parityPassed=parityValid && allMatches;
    }
    const bool passed=d3dPassed && parityPassed && scenePassed && lightingPassed;
    std::size_t textureCount=0;
    for(std::size_t batch=0;batch<snapshot.materialBatchCount();++batch)
        textureCount+=snapshot.texturesAt(batch).size();
    LL_INFOS("Firedodo") << (deferSkyTerrainPresent?"NativeSkyTerrainDLSSPresentStage ":
        (deferDlssPresent?"NativeTerrainDLSSPresentStage ":
        (deferDlssSdr?"NativeTerrainDLSSSdrStage ":
        (deferDlss?"NativeTerrainDLSSStage ":
        (deferResolve?"NativeTerrainResolveStage ":
        (deferComposition?"NativeTerrainComposeStage ":
        (deferSpotLights?"NativeTerrainSpotLightsStage ":
        (deferPointLights?"NativeTerrainPointLightsStage ":
        (deferAmbientOcclusion?"NativeTerrainSSAOStage ":
        (deferSunShadow?"NativeTerrainShadowStage ":
        (lightScene?"NativeTerrainLightingOnce ":
        (compareOpenGL?"NativeTerrainParityOnce ":
        (transferToScene?"NativeTerrainSceneOnce ":"NativeTerrainOnce ")))))))))))))
        << (passed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
        << " indices=" << snapshot.indices().size() << " textures=" << textureCount
        << " materialBatches=" << snapshot.materialBatchCount()
        << " pbr=" << owner->hasPbr << " emissive=" << owner->emissive
        << " diffuse={nonzeroPixels=" << stats[0].nonzeroPixels << ",finite=" << stats[0].finite
        << ",range=" << stats[0].minimum << ',' << stats[0].maximum << ",hash=0x"
        << std::hex << stats[0].hash << std::dec << '}'
        << " specular={nonzeroPixels=" << stats[1].nonzeroPixels << ",finite=" << stats[1].finite
        << ",range=" << stats[1].minimum << ',' << stats[1].maximum << ",hash=0x"
        << std::hex << stats[1].hash << std::dec << '}'
        << " normal={nonzeroPixels=" << stats[2].nonzeroPixels << ",finite=" << stats[2].finite
        << ",range=" << stats[2].minimum << ',' << stats[2].maximum << ",hash=0x"
        << std::hex << stats[2].hash << std::dec << '}'
        << " depth={nonzeroPixels=" << depthStats.nonzeroPixels << ",finite=" << depthStats.finite
        << ",range=" << depthStats.minimum << ',' << depthStats.maximum << ",hash=0x"
        << std::hex << depthStats.hash << std::dec << '}'
        << " resourceBuilds=" << owner->renderer.resourceBuilds()
        << " targetGenerations=" << owner->renderer.targetGenerations()
        << " glParity=" << compareOpenGL
        << " sceneTransfer=" << transferToScene
        << " sceneOwned=" << (transferToScene && owner->sceneOwner && owner->sceneOwner->owned())
        << " sceneValid=" << (transferToScene && owner->scene && owner->scene->valid())
        << " lighting=" << lightScene
        << " lightingValid=" << (lightScene && lightingPassed)
        << " sunShadowPending=" << owner->sunShadowPending
        << " ambientOcclusionPending=" << owner->ambientOcclusionPending;
    LL_CONT << " pointLightsPending=" << owner->pointLightsPending;
    LL_CONT << " spotLightsPending=" << owner->spotLightsPending;
    LL_CONT << " compositionPending=" << owner->compositionPending;
    LL_CONT << " resolvePending=" << owner->resolvePending;
    LL_CONT << " dlssPending=" << owner->dlssPending;
    if(lightScene)
    {
        LL_CONT << " lightingPacket={direction=" << lightingParameters->lightDirection[0]
            << ',' << lightingParameters->lightDirection[1] << ','
            << lightingParameters->lightDirection[2] << ",sunlight="
            << lightingParameters->sunlight[0] << ',' << lightingParameters->sunlight[1]
            << ',' << lightingParameters->sunlight[2] << ",ambient="
            << lightingParameters->ambient[0] << ',' << lightingParameters->ambient[1]
            << ',' << lightingParameters->ambient[2] << ",preExposure="
            << lightingParameters->preExposure << ",classic="
            << lightingParameters->classicMode << ",lightNorm="
            << lightingParameters->lightNorm[0] << ',' << lightingParameters->lightNorm[1]
            << ',' << lightingParameters->lightNorm[2] << ",blueDensity="
            << lightingParameters->blueDensity[0] << ',' << lightingParameters->blueDensity[1]
            << ',' << lightingParameters->blueDensity[2] << ",hazeDensity="
            << lightingParameters->hazeDensity << ",densityMultiplier="
            << lightingParameters->densityMultiplier << ",maxY="
            << lightingParameters->maxY << ",cloudShadow="
            << lightingParameters->cloudShadow << ",skyScales="
            << lightingParameters->skySunlightScale << ','
            << lightingParameters->skyAmbientScale << ",ssao="
            << lightingParameters->ssaoIrradianceScale << ','
            << lightingParameters->ssaoIrradianceMax << ','
            << lightingParameters->ssaoEffectValue << ','
            << lightingParameters->ssaoEffectSaturation << '}'
            << " lightingSource=live-frame-environment";
        LL_CONT << " lightingStats={nonzeroPixels=" << lightingStats.nonzeroPixels
            << ",finite=" << lightingStats.finite << ",range=" << lightingStats.minimum
            << ',' << lightingStats.maximum << ",hash=0x" << std::hex << lightingStats.hash
            << std::dec << '}';
    }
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
            << " depthCodes={mean=" << depthCodes.meanCodes << ",max=" << depthCodes.maximumCodes;
        for(std::size_t index=0;index<depthCodes.thresholds.size();++index)
            LL_CONT << ",gt" << depthCodes.thresholds[index] << '=' << depthCodes.above[index];
        LL_CONT << '}';
    }
    LL_CONT
        << (deferLightMap
            ?(deferSpotLights
              ?" path=owned-live-terrain-input,d3d12-viewer-hdr-mrt,deep-output-snapshot,frame-bound-terrain-scene,scene-owned-shader-readable-gbuffer,awaiting-live-sun-shadow-ssao-point-and-spot-lights,no-probes,no-compose,no-replacement,no-present"
              :(deferPointLights
              ?" path=owned-live-terrain-input,d3d12-viewer-hdr-mrt,deep-output-snapshot,frame-bound-terrain-scene,scene-owned-shader-readable-gbuffer,awaiting-live-sun-shadow-ssao-and-point-lights,no-probes,no-compose,no-replacement,no-present"
              :(deferAmbientOcclusion
              ?" path=owned-live-terrain-input,d3d12-viewer-hdr-mrt,deep-output-snapshot,frame-bound-terrain-scene,scene-owned-shader-readable-gbuffer,awaiting-live-sun-shadow-and-ssao,no-probes,no-local-lights,no-compose,no-replacement,no-present"
              :" path=owned-live-terrain-input,d3d12-viewer-hdr-mrt,deep-output-snapshot,frame-bound-terrain-scene,scene-owned-shader-readable-gbuffer,awaiting-live-sun-shadow,no-ssao,no-probes,no-local-lights,no-compose,no-replacement,no-present")))
            :(lightScene
            ?" path=owned-live-terrain-input,d3d12-viewer-hdr-mrt,deep-output-snapshot,frame-bound-terrain-scene,scene-owned-shader-readable-gbuffer,diagnostic-atmospheric-legacy-lighting,no-shadows,no-probes,no-ssao,no-local-lights,no-compose,no-replacement,no-present"
            :(transferToScene
            ?" path=owned-live-terrain-input,d3d12-viewer-hdr-mrt,deep-output-snapshot,frame-bound-terrain-scene,scene-owned-shader-readable-gbuffer,no-lighting,no-compose,no-replacement,no-present"
            :" path=owned-live-terrain-input,d3d12-viewer-hdr-mrt,private-readback,no-compose,no-replacement,no-present")))
        << LL_ENDL;
    return passed;
}

bool FiredodoRenderBridge::nativeTerrainPointLightsPending() const
{
    const auto* owner=static_cast<const NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    return owner && owner->pointLightsPending;
}

bool FiredodoRenderBridge::nativeTerrainSpotLightsPending() const
{
    const auto* owner=static_cast<const NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    return owner && owner->spotLightsPending;
}

bool FiredodoRenderBridge::runNativeTerrainLightMapDiagnostic(LLRenderTarget* lightTarget,
    const firedodo_native::TerrainPointLightSnapshot* pointLights,
    const firedodo_native::TerrainSpotLightSnapshot* spotLights)
{
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || (!owner->sunShadowPending && !owner->ambientOcclusionPending &&
       !owner->pointLightsPending && !owner->spotLightsPending &&
       !owner->compositionPending && !owner->resolvePending && !owner->dlssPending &&
       !owner->dlssSdrPending && !owner->dlssPresentPending &&
       !owner->skyTerrainPresentPending)) return true;
    const bool includeSunShadow=owner->sunShadowPending;
    const bool includeAmbientOcclusion=owner->ambientOcclusionPending;
    const bool includePointLights=owner->pointLightsPending;
    const bool includeSpotLights=owner->spotLightsPending;
    const bool includeComposition=owner->compositionPending;
    const bool includeResolve=owner->resolvePending;
    const bool includeDlss=owner->dlssPending;
    const bool includeDlssSdr=owner->dlssSdrPending;
    const bool includeDlssPresent=owner->dlssPresentPending;
    const bool includeSkyTerrainPresent=owner->skyTerrainPresentPending;
    const bool includeSkyTerrainTreePresent=includeSkyTerrainPresent &&
        mNativeTerrainSkyPresentationIncludesTree;
    const bool includeSkyTerrainGrassPresent=includeSkyTerrainPresent &&
        mNativeTerrainSkyPresentationIncludesGrass;
    const bool includeSkyTerrainWaterPresent=includeSkyTerrainPresent &&
        mNativeTerrainSkyPresentationIncludesWater;
    const bool useNativeDirectionalShadows=includeSkyTerrainWaterPresent && includeSunShadow;
    const bool includeImportedSunShadow=includeSunShadow && !useNativeDirectionalShadows;
    const bool useNativeAmbientOcclusion=includeSkyTerrainWaterPresent;
    const bool includeImportedAmbientOcclusion=includeAmbientOcclusion && !useNativeAmbientOcclusion;
    const bool includeSkyTerrainVegetationPresent=includeSkyTerrainTreePresent ||
        includeSkyTerrainGrassPresent;
    auto* stagedSky=includeSkyTerrainPresent?
        static_cast<firedodo_native::SpecialSceneFrameOwner*>(mNativeTerrainSkyScene):nullptr;
    auto* stagedTrees=includeSkyTerrainVegetationPresent?
        static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers):nullptr;
    const std::size_t stagedTreeCount=stagedTrees?stagedTrees->owners.size():0;
    const std::size_t stagedGrassCount=stagedTrees?stagedTrees->grassCount():0;
    const std::size_t stagedSimpleCount=stagedTrees?stagedTrees->simpleCount():0;
    const std::size_t stagedAlphaMaskCount=stagedTrees?stagedTrees->alphaMaskCount():0;
    const std::size_t stagedPbrMeshCount=stagedTrees?stagedTrees->pbrMeshCount():0;
    const std::size_t stagedLegacyMaterialCount=stagedTrees?stagedTrees->legacyMaterialCount():0;
    const std::size_t stagedBumpCount=stagedTrees?stagedTrees->bumpCount():0;
    const std::size_t stagedAvatarCount=stagedTrees?stagedTrees->avatarCount():0;
    const std::size_t stagedImpostorCount=stagedTrees?stagedTrees->impostorCount():0;
    const std::size_t stagedImpostorDraws=stagedTrees?stagedTrees->impostorDrawCount():0;
    const std::size_t stagedImpostorDepthDraws=stagedTrees?stagedTrees->impostorDepthDrawCount():0;
    // Completion releases the layer owner; retain scalar telemetry before it.
    const std::size_t stagedAvatarBodyDraws=stagedTrees?stagedTrees->avatarDrawCount(0):0;
    const std::size_t stagedAvatarRigidDraws=stagedTrees?stagedTrees->avatarDrawCount(1):0;
    const std::size_t stagedAvatarClothDraws=stagedTrees?stagedTrees->avatarDrawCount(2):0;
    owner->sunShadowPending=false;
    owner->ambientOcclusionPending=false;
    owner->pointLightsPending=false;
    owner->spotLightsPending=false;
    owner->compositionPending=false;
    owner->resolvePending=false;
    owner->dlssPending=false;
    owner->dlssSdrPending=false;
    owner->dlssPresentPending=false;
    owner->skyTerrainPresentPending=false;
    const auto fail=[&](const std::string& reason)
    {
        LL_WARNS("Firedodo") << (includeSkyTerrainWaterPresent?
            "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce ":
            (includeSkyTerrainGrassPresent?
            "NativeSkyTerrainTreeGrassDLSSPresentOnce ":
            (includeSkyTerrainTreePresent?
            "NativeSkyTerrainTreeDLSSPresentOnce ":
            (includeSkyTerrainPresent?"NativeSkyTerrainDLSSPresentOnce ":
            (includeDlssPresent?"NativeTerrainDLSSPresentOnce ":
            (includeDlssSdr?"NativeTerrainDLSSSdrOnce ":
            (includeDlss?"NativeTerrainDLSSOnce ":
            (includeResolve?"NativeTerrainResolveOnce ":
            (includeComposition?"NativeTerrainComposeOnce ":
            (includeSpotLights?"NativeTerrainSpotLightsOnce ":
            (includePointLights?"NativeTerrainPointLightsOnce ":
            (includeAmbientOcclusion?"NativeTerrainSSAOOnce ":
            "NativeTerrainShadowOnce ")))))))))))) << "FAIL frame=" << owner->frame
            << " reason=" << reason << LL_ENDL;
        if(includeSkyTerrainPresent)
        {
            cancelNativeTerrainSkyPresentation(reason.c_str());
        }
        return false;
    };
    // This final relight executes after the actual main soften observation.
    // Reuse that immutable same-frame class2 bank for every legacy G-buffer,
    // including land and classic vegetation, without regenerating geometry.
    const bool class2World=includeSkyTerrainPresent && !LLPipeline::sReflectionProbesEnabled;
    if(class2World && (owner->class2SkyRejected || !owner->pbrLighting.hasClass2CpuSky() ||
       !owner->pbrLighting.validFor(owner->frame) || !owner->pbrLighting.hasLegacyLightFunc()))
        return fail("missing-complete-main-world-class2-sky-before-relight");
    owner->nativeOpaquePbrLighting={};owner->nativeOpaqueProbeConsumers=0;
    if(owner->nativeSceneProbesRequested)
    {
        if(stagedImpostorCount && (!stagedTrees || !std::all_of(stagedTrees->grassOwners.begin(),stagedTrees->grassOwners.end(),
            [](const auto& staged){return !staged->impostorRenderer || staged->nativeSceneImpostorCompatible;})))
            return fail("native-scene-probes-excludes-unproven-cached-impostor-lighting");
        if(!includeSkyTerrainPresent || class2World || !nativeSceneProbeScopeCurrent(*owner,
            static_cast<ID3D12Device*>(mD3D12Device),
            static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch))
            return fail("native-scene-probes-missing-complete-frozen-main-selection");
    }
#if !LL_WINDOWS
    else if(!owner->nativeOpaquePublication || !includeSkyTerrainPresent || class2World ||
       !selectNativeDefaultProbeForOrdinary(static_cast<const NativeDefaultProbeSourceOwner*>(mNativeDefaultProbeSource),
            mD3D12Device,mD3D12Queue,mNativeImpostorBackendEpoch,this,
            owner->nativeOpaqueInputs,owner->nativeOpaquePublication))
    {
        owner->nativeOpaqueInputs={};owner->nativeOpaquePublication.reset();
    }
#else
    else
    {
        owner->nativeOpaqueInputs={};owner->nativeOpaquePublication.reset();
    }
#endif
    if(includeSkyTerrainWaterPresent &&
       (!owner->waterAbsorption.valid() || owner->waterAbsorption.frame!=owner->frame ||
        owner->waterAbsorption.extent.width!=owner->width ||
        owner->waterAbsorption.extent.height!=owner->height))
        return fail("missing-stale-or-mismatched-opaque-water-absorption");
    const auto* waterAbsorption=includeSkyTerrainWaterPresent?&owner->waterAbsorption:nullptr;
    const auto* aoCapture=useNativeAmbientOcclusion?
        static_cast<const NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture):nullptr;
    if(useNativeAmbientOcclusion && (!aoCapture || !aoCapture->ready() ||
        !aoCapture->matches(owner->frame,owner->width,owner->height)))
        return fail("missing-stale-or-invalid-native-ambient-occlusion-capture: "+
            (aoCapture?aoCapture->diagnostic:std::string("no-main-view-capture")));
    if(aoCapture && aoCapture->enabled &&
        !firedodo_native::waterAbsorptionProjectionMatches(owner->waterAbsorption.inverseProjection,
            aoCapture->parameters.inverseProjection))
        return fail("native-ambient-occlusion-camera-mismatch");
    if(includeSkyTerrainPresent &&
       (!stagedSky || !stagedSky->valid() || stagedSky->frame().number!=owner->frame ||
        stagedSky->extent().width!=owner->width || stagedSky->extent().height!=owner->height))
        return fail("missing-stale-or-mismatched-captured-sky-scene");
    if(includeSkyTerrainVegetationPresent && !includeSkyTerrainWaterPresent &&
       (!stagedTrees ||
        (includeSkyTerrainTreePresent && !includeSkyTerrainGrassPresent &&
         stagedTrees->owners.empty()) ||
        (includeSkyTerrainGrassPresent && stagedTrees->grassCount()!=1) ||
        stagedTrees->owners.size()+stagedTrees->grassOwners.size()>
            firedodo_native::LitSceneLayerSet::capacity-1 ||
        stagedTrees->frame!=owner->frame || stagedTrees->width!=owner->width ||
        stagedTrees->height!=owner->height))
        return fail("missing-stale-or-mismatched-lit-classic-vegetation-layer-set");
    if(includeSkyTerrainVegetationPresent && includeSkyTerrainWaterPresent && stagedTrees &&
       (stagedTrees->owners.size()+stagedTrees->grassOwners.size()>
            firedodo_native::LitSceneLayerSet::capacity-1 ||
        stagedTrees->frame!=owner->frame || stagedTrees->width!=owner->width ||
        stagedTrees->height!=owner->height))
        return fail("missing-stale-or-mismatched-lit-classic-vegetation-layer-set");
    if(includeSkyTerrainTreePresent && stagedTrees)
    {
        for(const auto& tree:stagedTrees->owners)
        {
            if(!tree || !tree->scene || !tree->sceneCommands || !tree->scene->valid() ||
               tree->frame!=owner->frame || tree->width!=owner->width ||
               tree->height!=owner->height || tree->scene->coverage()!=
                   (firedodo_native::Opaque|firedodo_native::Alpha))
                return fail("invalid-classic-tree-scene-layer");
        }
    }
    if(includeSkyTerrainGrassPresent && stagedTrees)
    {
        for(const auto& grass:stagedTrees->grassOwners)
        {
            if(!grass || !grass->scene || !grass->sceneCommands || !grass->scene->valid() ||
               grass->frame!=owner->frame || grass->width!=owner->width ||
               grass->height!=owner->height || grass->scene->coverage()!=grass->coverage())
                return fail("invalid-classic-grass-scene-layer");
        }
    }
    const bool havePointLights=pointLights && pointLights->valid();
    const bool haveSpotLights=spotLights && spotLights->valid();
    // A combined view may legitimately contain no nearby local light of one
    // class.  Preserve the strict standalone diagnostics while treating an
    // empty live list as a valid zero-light input for whole-scene relighting.
    if(includePointLights && !havePointLights && !includeSkyTerrainVegetationPresent)
        return fail("missing-or-invalid-live-point-lights");
    if(includeSpotLights && !haveSpotLights && !includeSkyTerrainVegetationPresent)
        return fail("missing-or-invalid-live-spot-lights");
    const bool applyPointLights=includePointLights && havePointLights;
    const bool applySpotLights=includeSpotLights && haveSpotLights;
    const bool includeSpotShadow=applySpotLights && spotLights->hasShadows();
    const bool useNativeProjectorShadow=includeSkyTerrainWaterPresent && includeSpotShadow;
    const bool includeImportedSpotShadow=includeSpotShadow && !useNativeProjectorShadow;
    if(includeImportedSpotShadow && spotLights->batched())
        return fail("multi-projector-batch-requires-native-shadow-inputs");
    if(includeSpotLights)
        LL_INFOS("Firedodo") << "NativeProjectorShadow ADMISSION frame=" << owner->frame
            << " spotPacketValid=" << haveSpotLights
            << " selectedLightCount=" << (applySpotLights?spotLights->lights.size():0)
            << " projectorAssets=" << (applySpotLights?spotLights->projectorCount():0)
            << " shadowSlots=" << (applySpotLights && spotLights->usesShadowSlot(0)) << ','
            << (applySpotLights && spotLights->usesShadowSlot(1))
            << " shadowChannel=" << (applySpotLights?spotLights->bindingAt(0).shadowChannel:-1)
            << " capturedShadowSlots="
            << (aoCapture && aoCapture->projectorCaptured &&
                aoCapture->projectorParameters.mapActive(0)) << ','
            << (aoCapture && aoCapture->projectorCaptured &&
                aoCapture->projectorParameters.mapActive(1))
            << " nativeRequested=" << useNativeProjectorShadow
            << " reason=" << (!haveSpotLights?"no-valid-spot-packet":
                !includeSpotShadow?"all-lights-unshadowed":
                useNativeProjectorShadow?"native-routed-slots":"standalone-imported-slot")
            << LL_ENDL;
    const bool includeImportedLightMap=includeImportedSunShadow ||
        includeImportedAmbientOcclusion || includeImportedSpotShadow;
    if(includeImportedLightMap && (!lightTarget || !lightTarget->isComplete() ||
        !lightTarget->getTexture() || lightTarget->getWidth()!=owner->width ||
        lightTarget->getHeight()!=owner->height))
        return fail("missing-or-mismatched-live-light-map");
    if(owner->frame!=static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount()) ||
       !owner->scene || !owner->scene->valid() || !owner->sceneCommands)
        return fail("stale-or-missing-terrain-scene");
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    if(includeDlssPresent)
    {
        auto* prior=static_cast<NativeSkyDxgiPresentationOwner*>(mNativeNGXSkyPresentation);
        if(prior)
        {
            prior->pumpMessages();
            if(prior->alive()) return fail("prior-isolated-presentation-window-open");
            delete prior;
            mNativeNGXSkyPresentation=nullptr;
        }
    }
#endif

#if !LL_WINDOWS
    gGL.flush();
    struct Api
    {
        void glBindBuffer(GLenum target,GLuint id) { ::glBindBuffer(target,id); }
        void glBindFramebuffer(GLenum target,GLuint id) { ::glBindFramebuffer(target,id); }
    } api;
    int width=static_cast<int>(owner->width),height=static_cast<int>(owner->height);
    std::vector<float> rgba;
    if(includeImportedLightMap &&
       (!firedodo_alpha_capture::readRGBA(api,width,height,lightTarget->getTexture(),rgba) ||
        width!=static_cast<int>(owner->width) || height!=static_cast<int>(owner->height) ||
        rgba.size()!=std::size_t(owner->width)*owner->height*4))
        return fail("live-light-map-readback");
#else
    std::vector<float> rgba;
    if(includeImportedLightMap) return fail("live-light-map-readback");
    (void)lightTarget;
#endif

    firedodo_native::TerrainSunShadowSnapshot shadow;
    shadow.extent={owner->width,owner->height};
    firedodo_native::TerrainAmbientOcclusionSnapshot ambientOcclusion;
    ambientOcclusion.extent=shadow.extent;
    firedodo_native::TerrainSpotShadowSnapshot spotShadow;
    spotShadow.extent=shadow.extent;
    const std::size_t pixelCount=std::size_t(owner->width)*owner->height;
    if(includeImportedSunShadow) shadow.texels.resize(pixelCount);
    if(includeImportedAmbientOcclusion) ambientOcclusion.texels.resize(pixelCount);
    if(includeImportedSpotShadow) spotShadow.texels.resize(pixelCount);
    float shadowMinimum=1.f,shadowMaximum=0.f,aoMinimum=1.f,aoMaximum=0.f;
    float spotShadowMinimum=1.f,spotShadowMaximum=0.f;
    std::uint64_t shadowHash=1469598103934665603ull;
    std::uint64_t aoHash=1469598103934665603ull;
    std::uint64_t spotShadowHash=1469598103934665603ull;
    const auto hashValue=[](std::uint64_t& hash,float value)
    {
        const auto* bytes=reinterpret_cast<const std::uint8_t*>(&value);
        for(std::size_t index=0;index<sizeof(value);++index)
            { hash^=bytes[index]; hash*=1099511628211ull; }
    };
    if(includeImportedLightMap) for(U32 y=0;y<owner->height;++y) for(U32 x=0;x<owner->width;++x)
    {
        const std::size_t source=(std::size_t(owner->height-1-y)*owner->width+x)*4;
        const std::size_t destination=std::size_t(y)*owner->width+x;
        if(includeImportedSunShadow)
        {
            const float value=llclamp(rgba[source],0.f,1.f);
            if(!std::isfinite(value)) return fail("nonfinite-live-sun-shadow");
            shadow.texels[destination]=value;
            shadowMinimum=std::min(shadowMinimum,value);
            shadowMaximum=std::max(shadowMaximum,value);
            hashValue(shadowHash,value);
        }
        if(includeImportedAmbientOcclusion)
        {
            const float value=llclamp(rgba[source+1],0.f,1.f);
            if(!std::isfinite(value)) return fail("nonfinite-live-ambient-occlusion");
            ambientOcclusion.texels[destination]=value;
            aoMinimum=std::min(aoMinimum,value); aoMaximum=std::max(aoMaximum,value);
            hashValue(aoHash,value);
        }
        if(includeImportedSpotShadow)
        {
            const float value=llclamp(rgba[source+spotLights->shadowChannel],0.f,1.f);
            if(!std::isfinite(value)) return fail("nonfinite-live-projector-shadow");
            spotShadow.texels[destination]=value;
            spotShadowMinimum=std::min(spotShadowMinimum,value);
            spotShadowMaximum=std::max(spotShadowMaximum,value);
            hashValue(spotShadowHash,value);
        }
    }
    if((includeImportedSunShadow && !shadow.validFor(owner->scene->extent())) ||
       (includeImportedAmbientOcclusion && !ambientOcclusion.validFor(owner->scene->extent())) ||
       (includeImportedSpotShadow && !spotShadow.validFor(owner->scene->extent())))
        return fail("invalid-owned-light-map");

    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    if(useNativeAmbientOcclusion)
    {
        const auto ordered=collectNativeOrderedGeometry(*owner,stagedTrees,
            includeSkyTerrainTreePresent,includeSkyTerrainGrassPresent);
        if(ordered.empty()) return fail("invalid-native-opaque-geometry-order");
        std::array<const firedodo_native::TerrainDeferredSceneFrame*,
            firedodo_native::OpaqueGeometryFrame::maxLayers> layers{};
        for(std::size_t index=0;index<ordered.size();++index) layers[index]=ordered[index].scene;
        owner->opaqueGeometry=std::make_unique<firedodo_native::OpaqueGeometryFrame>();
        owner->ambientOcclusion=std::make_unique<firedodo_native::AmbientOcclusionFrame>();
        owner->ambientOcclusionCommands=std::make_unique<firedodo_native::CloudCommandContext>();
        std::string aoDiagnostics;
        HRESULT aoHr=owner->ambientOcclusionCommands->create(device,
            reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue));
        if(SUCCEEDED(aoHr)) aoHr=owner->ambientOcclusionCommands->begin();
        if(SUCCEEDED(aoHr)) aoHr=owner->opaqueGeometry->record(device,
            owner->ambientOcclusionCommands->list(),layers.data(),ordered.size(),&aoDiagnostics);
        if(SUCCEEDED(aoHr)) aoHr=owner->ambientOcclusion->record(device,
            owner->ambientOcclusionCommands->list(),*owner->opaqueGeometry,aoCapture->parameters,
            aoCapture->enabled && !aoCapture->parameters.useGtao?&aoCapture->noise:nullptr,&aoDiagnostics);
        if(SUCCEEDED(aoHr))
        {
            // Execute may succeed before Signal fails; retain every dependency.
            owner->ambientOcclusionSubmitted=true;
            aoHr=owner->ambientOcclusionCommands->submit();
        }
        if(SUCCEEDED(aoHr)) aoHr=owner->ambientOcclusionCommands->wait(5000);
        if(SUCCEEDED(aoHr)) owner->ambientOcclusionSubmitted=false;
        if(FAILED(aoHr))
        {
            owner->uncertain=owner->ambientOcclusionCommands->poisoned();
            std::ostringstream reason;
            reason << "native-ambient-occlusion-record-submit-retire hr=0x" << std::hex
                << static_cast<unsigned>(aoHr) << std::dec << " diagnostics=" << aoDiagnostics;
            return fail(reason.str());
        }
        LL_INFOS("Firedodo") << "NativeAmbientOcclusion PASS frame=" << owner->frame
            << " extent=" << owner->width << 'x' << owner->height
            << " enabled=" << aoCapture->enabled
            << " algorithm=" << (aoCapture->parameters.useGtao?"gtao":"ssao")
            << " opaqueLayers=" << ordered.size() << " tieOrder=final-compose-lequal"
            << " blurPasses=" << (aoCapture->enabled?2:0)
            << " directNativeSrv=1 glAoImageImports=0 nativeAoReadbackUploads=0"
            << " remainingGlProjectorShadowImport=" << includeImportedSpotShadow << LL_ENDL;
    }
    const auto* nativeAmbientOcclusion=useNativeAmbientOcclusion?owner->ambientOcclusion.get():nullptr;
    if(useNativeProjectorShadow)
    {
        if(!aoCapture || !aoCapture->projectorCaptured || !aoCapture->projectorDiagnostic.empty() ||
           !owner->opaqueGeometry || !owner->opaqueGeometry->valid())
            return fail("missing-or-invalid-projector-shadow-metadata:"+
                (aoCapture?aoCapture->projectorDiagnostic:std::string("missing-capture-owner")));
        firedodo_native::ProjectorShadowSnapshot casters;
        std::string projectorDiagnostics;
        if(!firedodo_directional_shadow_capture::takeProjectors(owner->frame,casters,&projectorDiagnostics) ||
           !casters.ready()) return fail("missing-or-invalid-projector-casters:"+projectorDiagnostics);
        auto parameters=aoCapture->projectorParameters;
        parameters.blurEnabled=aoCapture->enabled;
        if(parameters.blurEnabled) parameters.blur=aoCapture->parameters.blur;
        if(!parameters.valid() ||
           !firedodo_native::waterAbsorptionProjectionMatches(parameters.inverseProjection,spotLights->inverseProjection))
            return fail("invalid-projector-shadow-projection");
        for(unsigned slot=0;slot<2;++slot)
            if(spotLights->usesShadowSlot(slot) && !parameters.mapActive(slot))
                return fail("missing-routed-projector-shadow-slot");
        owner->projectorShadows=std::make_unique<firedodo_native::ProjectorShadowRenderer>();
        for(unsigned slot=0;slot<2;++slot)
            if(spotLights->usesShadowSlot(slot))
                owner->projectorVisibility[slot]=std::make_unique<firedodo_native::ProjectorShadowVisibilityFrame>();
        owner->projectorShadowCommands=std::make_unique<firedodo_native::CloudCommandContext>();
        HRESULT projectorHr=owner->projectorShadowCommands->create(device,
            reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue));
        if(SUCCEEDED(projectorHr)) projectorHr=owner->projectorShadows->create(device,casters,&projectorDiagnostics);
        if(SUCCEEDED(projectorHr)) projectorHr=owner->projectorShadowCommands->begin();
        if(SUCCEEDED(projectorHr)) projectorHr=owner->projectorShadows->record(owner->projectorShadowCommands->list());
        for(unsigned slot=0;slot<2 && SUCCEEDED(projectorHr);++slot)
            if(owner->projectorVisibility[slot])
                projectorHr=owner->projectorVisibility[slot]->record(device,
                    owner->projectorShadowCommands->list(),*owner->projectorShadows,*owner->opaqueGeometry,
                    parameters,slot,&projectorDiagnostics);
        if(SUCCEEDED(projectorHr)) {
            owner->projectorShadowSubmitted=true;
            projectorHr=owner->projectorShadowCommands->submit();
        }
        if(SUCCEEDED(projectorHr)) projectorHr=owner->projectorShadowCommands->wait(5000);
        if(SUCCEEDED(projectorHr)) owner->projectorShadowSubmitted=false;
        if(FAILED(projectorHr)) {
            owner->uncertain=owner->projectorShadowCommands->poisoned();
            std::ostringstream reason; reason << "native-projector-record-submit-retire hr=0x"
                << std::hex << static_cast<unsigned>(projectorHr) << std::dec << " diagnostics=" << projectorDiagnostics;
            return fail(reason.str());
        }
        owner->projectorShadowCasterDraws=casters.draws().size();
        owner->projectorAvatarShadowCasters=countNativeSystemAvatarShadowCasters(casters);
        LL_INFOS("Firedodo") << "NativeProjectorShadow PASS frame=" << owner->frame
            << " slots=" << spotLights->usesShadowSlot(0) << ',' << spotLights->usesShadowSlot(1)
            << " lightCount=" << spotLights->lights.size() << " projectorAssets=" << spotLights->projectorCount()
            << " casterDraws=" << owner->projectorShadowCasterDraws
            << " avatarCasterDraws=" << owner->projectorAvatarShadowCasters.draws
            << " avatarBodyDraws=" << owner->projectorAvatarShadowCasters.body
            << " avatarHairDraws=" << owner->projectorAvatarShadowCasters.hair
            << " avatarLashDraws=" << owner->projectorAvatarShadowCasters.lashes
            << " avatarSkirtDraws=" << owner->projectorAvatarShadowCasters.skirt
            << " blurPasses=" << (parameters.blurEnabled?2:0)
            << " directNativeSrv=1 glShadowImageImports=0 nativeShadowReadbackUploads=0" << LL_ENDL;
    }
    firedodo_native::TerrainSpotShadowInputs nativeSpotShadows;
    if(useNativeProjectorShadow)
        for(unsigned slot=0;slot<2;++slot)
            nativeSpotShadows.native[slot]=owner->projectorVisibility[slot].get();
    const auto* batchSpotShadows=useNativeProjectorShadow && spotLights->batched()?&nativeSpotShadows:nullptr;
    const auto* nativeSpotShadow=useNativeProjectorShadow && !spotLights->batched()?
        owner->projectorVisibility[static_cast<unsigned>(spotLights->shadowChannel-2)].get():nullptr;
    if(useNativeDirectionalShadows)
    {
        firedodo_native::DirectionalShadowSnapshot casters;
        std::string shadowDiagnostics;
        if(!firedodo_directional_shadow_capture::take(owner->frame,casters,&shadowDiagnostics) ||
           !casters.ready() || casters.identity().frame!=owner->frame)
            return fail("native-directional-shadow-capture: "+shadowDiagnostics);
        owner->directionalVisibility.reset();
        owner->directionalShadows=
            std::make_unique<firedodo_native::DirectionalShadowRenderer>();
        owner->directionalShadowCommands=
            std::make_unique<firedodo_native::CloudCommandContext>();
        owner->directionalShadowCasterDraws=casters.draws().size();
        owner->directionalAvatarShadowCasters=countNativeSystemAvatarShadowCasters(casters);
        HRESULT shadowHr=owner->directionalShadows->create(device,casters,&shadowDiagnostics);
        if(SUCCEEDED(shadowHr)) shadowHr=owner->directionalShadowCommands->create(device,
            reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue));
        if(SUCCEEDED(shadowHr)) shadowHr=owner->directionalShadowCommands->begin();
        if(SUCCEEDED(shadowHr))
            shadowHr=owner->directionalShadows->record(owner->directionalShadowCommands->list());
        if(SUCCEEDED(shadowHr) && casters.parameters().enabled)
        {
            if(!aoCapture || !aoCapture->directionalContactCaptured ||
               !aoCapture->directionalContactDiagnostic.empty() || !owner->opaqueGeometry ||
               !aoCapture->directionalContact.validFor(owner->frame,{owner->width,owner->height}))
                return fail("missing-stale-or-invalid-main-directional-contact-metadata:"+
                    (aoCapture?aoCapture->directionalContactDiagnostic:std::string("missing-capture-owner")));
            std::array<float,16> glInverse{};
            for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
                glInverse[column*4+row]=aoCapture->directionalContact.inverseProjection[row*4+column];
            const auto nativeInverse=firedodo_native::ambient_occlusion_capture_detail::nativeInverse(glInverse);
            if(!firedodo_native::waterAbsorptionProjectionMatches(nativeInverse,casters.parameters().inverseProjection) ||
               !firedodo_native::waterAbsorptionProjectionMatches(nativeInverse,owner->waterAbsorption.inverseProjection))
                return fail("main-directional-contact-camera-mismatch");
            owner->directionalVisibility=std::make_shared<firedodo_native::DirectionalShadowVisibilityFrame>();
            // The opaque merge is already retired. Maps and one whole-scene
            // PCF/contact visibility plane share this existing producer list,
            // submission and fence; no additional producer wait is introduced.
            shadowHr=owner->directionalVisibility->record(device,owner->directionalShadowCommands->list(),
                *owner->directionalShadows,*owner->opaqueGeometry,&aoCapture->directionalContact,&shadowDiagnostics);
            if(SUCCEEDED(shadowHr))
            {
                firedodo_native::DirectionalShadowFilterParameters filter;
                filter.frame=owner->frame; filter.extent={owner->width,owner->height};
                filter.blurEnabled=aoCapture->enabled; filter.lightMapHdr=aoCapture->lightMapHdr;
                if(filter.blurEnabled) filter.blur=aoCapture->parameters.blur;
                // Reuse both actual blurLight observations, including their
                // independent depth samplers and red (not AO-green) kernels.
                // Raw storage and both filters stay on the map producer list.
                shadowHr=owner->directionalVisibility->recordFilter(device,owner->directionalShadowCommands->list(),
                    *owner->opaqueGeometry,filter,&shadowDiagnostics);
            }
        }
        if(SUCCEEDED(shadowHr))
        {
            // Execute may succeed before Signal fails. Keep all map resources
            // until this context confirms retirement, including that case.
            owner->directionalShadowSubmitted=true;
            shadowHr=owner->directionalShadowCommands->submit();
        }
        if(SUCCEEDED(shadowHr)) shadowHr=owner->directionalShadowCommands->wait(5000);
        if(SUCCEEDED(shadowHr)) owner->directionalShadowSubmitted=false;
        if(FAILED(shadowHr))
        {
            owner->uncertain=owner->directionalShadowCommands->poisoned();
            std::ostringstream reason;
            reason << "native-directional-shadow-record-submit-retire hr=0x" << std::hex
                << static_cast<unsigned>(shadowHr) << std::dec
                << " diagnostics=" << shadowDiagnostics;
            return fail(reason.str());
        }
        LL_INFOS("Firedodo") << "NativeDirectionalShadowOnce PASS frame=" << owner->frame
            << " enabled=" << casters.parameters().enabled
            << " light=" << (casters.parameters().sunUp?"sun":"moon")
            << " cascades=4 casterDraws=" << casters.draws().size()
            << " avatarCasterDraws=" << owner->directionalAvatarShadowCasters.draws
            << " avatarBodyDraws=" << owner->directionalAvatarShadowCasters.body
            << " avatarHairDraws=" << owner->directionalAvatarShadowCasters.hair
            << " avatarLashDraws=" << owner->directionalAvatarShadowCasters.lashes
            << " avatarSkirtDraws=" << owner->directionalAvatarShadowCasters.skirt
            << " vertices=" << casters.vertices().size() << " indices=" << casters.indices().size()
            << " maskTextures=" << casters.textures().size()
            << " importedSunVisibility=0 diagnostics=" << shadowDiagnostics << LL_ENDL;
        if(owner->directionalVisibility)
            LL_INFOS("Firedodo") << "NativeDirectionalContact PASS frame=" << owner->frame
                << " enabled=" << aoCapture->directionalContact.enabled
                << " depthLinear=" << aoCapture->directionalContact.depthLinear
                << " extent=" << owner->width << 'x' << owner->height
                << " receiverDepth=whole-native-opaque-bank crossLayerOccluders=1 visibilityPlanes=1"
                << " sameMapCommandList=1 additionalProducerWaits=0 glDepthImageImports=0" << LL_ENDL;
        if(owner->directionalVisibility)
            LL_INFOS("Firedodo") << "NativeDirectionalShadowFilter PASS frame=" << owner->frame
                << " enabled=" << aoCapture->enabled << " blurPasses=" << (aoCapture->enabled?2:0)
                << " rawFormat=" << (aoCapture->lightMapHdr?"r16f":"r8")
                << " intermediateFormat=r16f finalVisibilityFormat=r32 redKernelColumn=x"
                << " rawStored=" << (owner->directionalVisibility->filterRawResource()!=nullptr)
                << " sameMapCommandList=1 additionalProducerWaits=0 glLightImageImports=0"
                << " glDitherPatternParityClaim=0" << LL_ENDL;
    }
    // Upload the immutable projector packet once, and retire its real producer
    // fence before any lighting layer uses the common shader resources.
    if(includeSkyTerrainWaterPresent && applySpotLights)
    {
        owner->spotProjectors=std::make_shared<firedodo_native::TerrainSpotProjectorResources>();
        owner->spotProjectorCommands=std::make_shared<firedodo_native::CloudCommandContext>();
        std::string uploadDiagnostics;
        HRESULT uploadHr=owner->spotProjectorCommands->create(device,
            reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue));
        if(SUCCEEDED(uploadHr)) uploadHr=owner->spotProjectors->create(device,
            owner->scene->frame(),*spotLights,&uploadDiagnostics);
        if(SUCCEEDED(uploadHr)) uploadHr=owner->spotProjectorCommands->begin();
        if(SUCCEEDED(uploadHr)) uploadHr=owner->spotProjectors->record(
            owner->spotProjectorCommands,&uploadDiagnostics);
        if(SUCCEEDED(uploadHr))
        {
            // ExecuteCommandLists may succeed even if the following Signal fails.
            owner->spotProjectorsSubmitted=true;
            uploadHr=owner->spotProjectorCommands->submit();
        }
        if(SUCCEEDED(uploadHr)) uploadHr=owner->spotProjectorCommands->wait(5000);
        if(SUCCEEDED(uploadHr)) uploadHr=owner->spotProjectors->ready();
        if(SUCCEEDED(uploadHr)) owner->spotProjectorsSubmitted=false;
        if(FAILED(uploadHr))
        {
            owner->uncertain=owner->spotProjectorCommands->poisoned();
            std::ostringstream reason;
            reason << "native-shared-projector-upload-submit-retire hr=0x" << std::hex
                << static_cast<unsigned>(uploadHr) << std::dec
                << " diagnostics=" << uploadDiagnostics;
            return fail(reason.str());
        }
        // Consumers compare this canonical packet by identity; external packets
        // still require a complete immutable payload and routing comparison.
        spotLights=&owner->spotProjectors->snapshot();
        LL_INFOS("Firedodo") << "NativeSpotProjectorUpload PASS frame=" << owner->frame
            << " assetCount=" << owner->spotProjectors->assetCount()
            << " lightCount=" << spotLights->lights.size()
            << " mipCopies=" << owner->spotProjectors->mipCopyCount()
            << " stagingBytes=" << owner->spotProjectors->uploadBytes()
            << " defaultAllocationBytes=" << owner->spotProjectors->defaultAllocationBytes()
            << " uploadGenerations=1 directNativeSrv=1 retired=1" << LL_ENDL;
    }
    const std::shared_ptr<const firedodo_native::TerrainSpotProjectorResources> sharedSpotProjectors=
        includeSkyTerrainWaterPresent && applySpotLights?owner->spotProjectors:nullptr;
    std::vector<firedodo_native::CloudReadbackStats> treeLightingStats;
    if(includeSkyTerrainTreePresent && stagedTrees)
    {
        treeLightingStats.reserve(stagedTrees->owners.size());
        for(std::size_t index=0;index<stagedTrees->owners.size();++index)
        {
            auto& tree=stagedTrees->owners[index];
            tree->lighting.reset();
            tree->directionalVisibility.reset();
            tree->lightingReadback={};
            HRESULT treeHr=tree->sceneCommands->begin();
            std::string treeDiagnostics;
            if(SUCCEEDED(treeHr) && useNativeDirectionalShadows)
            {
                tree->directionalVisibility=owner->directionalVisibility;
                if(!tree->directionalVisibility)
                {
                    tree->directionalVisibility=std::make_shared<firedodo_native::DirectionalShadowVisibilityFrame>();
                    treeHr=tree->directionalVisibility->record(device,tree->sceneCommands->list(),
                        *owner->directionalShadows,*tree->scene,nullptr,&treeDiagnostics);
                }
            }
            if(SUCCEEDED(treeHr))
            {
                tree->lighting=
                    std::make_unique<firedodo_native::TerrainLightingDiagnosticFrame>();
                treeHr=tree->lighting->record(device,tree->sceneCommands->list(),
                    *tree->scene,owner->lightingParameters,&treeDiagnostics,
                    includeImportedSunShadow?&shadow:nullptr,
                    includeImportedAmbientOcclusion?&ambientOcclusion:nullptr,
                    applyPointLights?pointLights:nullptr,
                    applySpotLights?spotLights:nullptr,
                    includeImportedSpotShadow?&spotShadow:nullptr,class2World?&owner->pbrLighting:nullptr,false,
                    tree->directionalVisibility.get(),waterAbsorption,nativeAmbientOcclusion,nativeSpotShadow,batchSpotShadows,sharedSpotProjectors);
            }
            if(SUCCEEDED(treeHr) && sharedSpotProjectors) ++owner->spotProjectorConsumers;
            if(SUCCEEDED(treeHr))
                treeHr=tree->lightingReadback.create(device,tree->lighting->color(),
                    tree->width,tree->height);
            if(SUCCEEDED(treeHr))
                treeHr=tree->lightingReadback.record(tree->sceneCommands->list(),
                    tree->lighting->color());
            if(SUCCEEDED(treeHr)) treeHr=tree->sceneCommands->submit();
            if(SUCCEEDED(treeHr))
            {
                tree->sceneSubmitted=true;
                treeHr=tree->sceneCommands->wait(5000);
                if(SUCCEEDED(treeHr)) tree->sceneSubmitted=false;
            }
            firedodo_native::CloudReadbackStats treeStats;
            const bool treePassed=SUCCEEDED(treeHr) && tree->lighting &&
                tree->lighting->valid() && tree->lighting->frame().number==owner->frame &&
                tree->lighting->extent().width==owner->width &&
                tree->lighting->extent().height==owner->height &&
                tree->lighting->coverage()==
                    (firedodo_native::Opaque|firedodo_native::Alpha) &&
                SUCCEEDED(tree->lightingReadback.inspect(treeStats)) && treeStats.finite &&
                treeStats.pixels==std::uint64_t(owner->width)*owner->height &&
                (includeSkyTerrainPresent || treeStats.nonzeroPixels);
            if(!treePassed)
            {
                tree->uncertain=tree->sceneCommands->poisoned();
                std::ostringstream reason;
                reason << "classic-tree-live-relighting layer=" << index << " hr=0x"
                    << std::hex << static_cast<unsigned>(treeHr) << std::dec
                    << " diagnostics=" << treeDiagnostics;
                return fail(reason.str());
            }
            treeLightingStats.push_back(treeStats);
        }
    }
    // Class-three soften samples legacy irradiance even with zero gloss/env.
    // SIMPLE and its mask producer retain actual MRT flags; mixed shiny layers
    // use the same terminal for their nonshiny pixels. Class2 also supplies its
    // ambiance provider to land and classic vegetation; class3 stays unchanged.
    const bool simpleDiffuseShader=gDeferredSoftenProgram.isComplete() &&
        gDeferredSoftenProgram.mShaderLevel>=3 && gDeferredSoftenProgram.mFeatures.hasReflectionProbes;
    const bool hasOpaqueSimpleDiffuse=simpleDiffuseShader && includeSkyTerrainGrassPresent && stagedTrees &&
        std::any_of(stagedTrees->grassOwners.begin(),stagedTrees->grassOwners.end(),[](const auto& layer) {
            return !layer->systemAvatar() && !layer->pbrMesh() && !layer->legacyMaterial() &&
                (layer->mode==firedodo_native::TexturedMeshMode::OpaqueSimple ||
                 layer->mode==firedodo_native::TexturedMeshMode::AlphaMask);
        });
    // Keep a separate native main-view provider, retained by subsequent alpha
    // and water consumers. The existing CPU provider remains available otherwise.
    auto* opaqueDefaults=owner->nativeOpaquePublication?&owner->nativeOpaqueInputs:nullptr;
    auto& opaquePbrLighting=opaqueDefaults?owner->nativeOpaquePbrLighting:owner->pbrLighting;
    if(opaqueDefaults || owner->hasPbr || stagedPbrMeshCount || stagedLegacyMaterialCount || stagedAvatarCount || hasOpaqueSimpleDiffuse)
    {
#if !LL_WINDOWS
        if(opaqueDefaults)
        {
            if(!captureNativePbrLighting(owner->frame,opaquePbrLighting,opaqueDefaults))
                return fail("native-opaque-default-probe-main-metadata");
            if(owner->nativeSceneProbesRequested &&
                (opaquePbrLighting.environmentTransform!=owner->nativeSceneProbes.selection.spatial.environmentTransform() ||
                 opaquePbrLighting.maxProbeLod!=owner->nativeSceneProbeMaxLod ||
                 opaquePbrLighting.specularOcclusion!=owner->nativeSceneProbeSpecularOcclusion))
                return fail("native-scene-probes-linked-lighting-metadata-changed");
        }
        else if(!opaquePbrLighting.validFor(owner->frame) &&
                !captureNativePbrLighting(owner->frame,opaquePbrLighting))
            return fail("native-mesh-lighting-inputs");
#else
        if(opaqueDefaults || !opaquePbrLighting.validFor(owner->frame))
            return fail(opaqueDefaults ? "native-opaque-default-probe-main-metadata" : "native-mesh-lighting-inputs");
#endif
    }
    const bool opaqueSimpleDiffuse=hasOpaqueSimpleDiffuse && opaquePbrLighting.hasEnvironment();
    // Record the effective linked bounce policy for color comparisons. The
    // native terminal does not yet implement screen-space diffuse bounce.
    GLint linkedSsgi=-1; GLfloat linkedSsgiIntensity=0.f;
#if !LL_WINDOWS
    const auto softenProgram=gDeferredSoftenProgram.mProgramObject;
    if(gDeferredSoftenProgram.isComplete())
    {
        const auto enabledLocation=glGetUniformLocation(softenProgram,"use_ssgi");
        const auto intensityLocation=glGetUniformLocation(softenProgram,"ssgi_intensity");
        if(enabledLocation>=0) glGetUniformiv(softenProgram,enabledLocation,&linkedSsgi);
        if(intensityLocation>=0) glGetUniformfv(softenProgram,intensityLocation,&linkedSsgiIntensity);
    }
#endif
    LL_INFOS("Firedodo") << "NativeOpaqueSimpleDiffusePolicy frame=" << owner->frame
        << " enabled=" << opaqueSimpleDiffuse << " softenLevel=" << gDeferredSoftenProgram.mShaderLevel
        << " linkedProbes=" << gDeferredSoftenProgram.mFeatures.hasReflectionProbes
        << " classic=" << owner->lightingParameters.classicMode
        << " linkedSSGI=" << linkedSsgi << " linkedSSGIIntensity=" << linkedSsgiIntensity
        << " class2CpuSky=" << opaquePbrLighting.class2CpuSky
        << " SSGINative=0 path=" << (opaquePbrLighting.class2CpuSky?
            "class2-cpu-sky-legacy-soften-before-display":"class3-legacy-soften-before-display") << LL_ENDL;
#if !LL_WINDOWS
    if((stagedLegacyMaterialCount || stagedAvatarCount || opaqueSimpleDiffuse) && !opaquePbrLighting.hasLegacyLightFunc() &&
       !captureNativeLegacyLightFunc(opaquePbrLighting.legacyLightFunc))
        return fail("native-legacy-material-light-function-input");
#else
    if((stagedLegacyMaterialCount || stagedAvatarCount || opaqueSimpleDiffuse) && !opaquePbrLighting.hasLegacyLightFunc())
        return fail("native-legacy-material-light-function-input");
#endif
    const auto opaquePbrProbeLevel=static_cast<std::uint32_t>(llclamp(LLPipeline::sReflectionProbeLevel,0,3));
    const bool opaquePbrSpatial=includeSkyTerrainGrassPresent && stagedPbrMeshCount &&
        opaquePbrLighting.probesEnabled && opaquePbrProbeLevel>0;
    const bool terrainPbrSpatial=includeSkyTerrainPresent && owner->hasPbr &&
        opaquePbrLighting.probesEnabled && opaquePbrProbeLevel>0;
    const bool opaqueLegacySpatial=includeSkyTerrainGrassPresent && (stagedLegacyMaterialCount || stagedAvatarCount) &&
        opaquePbrLighting.probesEnabled && opaquePbrProbeLevel>0;
    const bool opaqueSimpleDiffuseSpatial=opaqueSimpleDiffuse && opaquePbrLighting.probesEnabled && opaquePbrProbeLevel>0;
    const bool deferredMaterialSpatial=opaquePbrSpatial || terrainPbrSpatial || opaqueLegacySpatial || opaqueSimpleDiffuseSpatial;
#if !LL_WINDOWS
    if(deferredMaterialSpatial && !owner->nativeSceneProbesRequested &&
       (!owner->simpleSpatialProbes.validFor(owner->frame) || owner->simpleSpatialProbes.probeLevel()!=opaquePbrProbeLevel) &&
       !captureNativeAlphaProbes(owner->frame,opaquePbrProbeLevel,opaquePbrLighting,owner->simpleSpatialProbes))
        return fail("native-deferred-material-spatial-irradiance-inputs");
    if(deferredMaterialSpatial && !owner->nativeSceneProbesRequested &&
       (!owner->pbrSpatialProbes.validFor(owner->frame) || owner->pbrSpatialProbes.ambient().probeLevel()!=opaquePbrProbeLevel) &&
       !captureNativePbrProbes(owner->frame,opaquePbrLighting,owner->simpleSpatialProbes,owner->pbrSpatialProbes))
        return fail("native-deferred-material-spatial-radiance-inputs");
#else
    if(deferredMaterialSpatial && !owner->nativeSceneProbesRequested &&
       (!owner->simpleSpatialProbes.validFor(owner->frame) || owner->simpleSpatialProbes.probeLevel()!=opaquePbrProbeLevel))
        return fail("native-deferred-material-spatial-irradiance-inputs");
    if(deferredMaterialSpatial && !owner->nativeSceneProbesRequested &&
       (!owner->pbrSpatialProbes.validFor(owner->frame) || owner->pbrSpatialProbes.ambient().probeLevel()!=opaquePbrProbeLevel))
        return fail("native-deferred-material-spatial-radiance-inputs");
#endif
    owner->opaqueLegacySpatialReflectionLayers=owner->opaqueLegacySpatialReflectionDraws=0;
    owner->opaqueRiggedLegacySpatialReflectionDraws=0;
    owner->opaqueSimpleDiffuseLayers=owner->opaqueSimpleDiffuseDraws=owner->opaqueRiggedSimpleDiffuseDraws=0;
    owner->opaqueSimpleDiffuseMaskDraws=owner->opaqueSimpleDiffuseSpatialLayers=0;
    owner->opaqueSimpleShinyLayers=owner->opaqueSimpleShinyDraws=owner->opaqueRiggedSimpleShinyDraws=0;
    owner->opaqueSimpleShinySpatialLayers=owner->opaqueSimpleShinySpatialDraws=0;
    owner->opaqueSimpleShinySsrLayers=owner->opaqueSimpleShinySsrDraws=owner->opaqueRiggedSimpleShinySsrDraws=0;
    owner->opaquePbrSpatialReflectionLayers=0;
    owner->opaquePbrSpatialReflectionDraws=0;
    owner->opaqueRiggedPbrSpatialReflectionDraws=0;
    owner->terrainPbrSpatialReflection=false;
#if !LL_WINDOWS
    owner->ssrRequested=includeSkyTerrainPresent && LLPipeline::RenderScreenSpaceReflections &&
        LLPipeline::sReflectionProbesEnabled && !gCubeSnapshot;
    std::string ssrDiagnostics;
    if(includeSkyTerrainPresent && !captureNativeSsrInput(*owner,mNativeSsrHistory,device,ssrDiagnostics))
        return fail("native-ssr-inputs: "+ssrDiagnostics);
#else
    owner->ssrRequested=false;
    owner->ssrInput={};
    owner->terrainSsr=false;
#endif
    const auto* nativeSsr=owner->ssrInput.history?&owner->ssrInput:nullptr;
    std::vector<firedodo_native::CloudReadbackStats> grassLightingStats;
    if(includeSkyTerrainGrassPresent && stagedTrees)
    {
        grassLightingStats.reserve(stagedTrees->grassOwners.size());
        for(std::size_t index=0;index<stagedTrees->grassOwners.size();++index)
        {
            auto& grass=stagedTrees->grassOwners[index];
            grass->lighting.reset();
            grass->directionalVisibility.reset();
            grass->directionalVisibilityReadback={};
            grass->lightingReadback={};
            HRESULT grassHr=grass->sceneCommands->begin();
            std::string grassDiagnostics;
            if(SUCCEEDED(grassHr) && useNativeDirectionalShadows)
            {
                grass->directionalVisibility=owner->directionalVisibility;
                if(!grass->directionalVisibility)
                {
                    grass->directionalVisibility=std::make_shared<firedodo_native::DirectionalShadowVisibilityFrame>();
                    grassHr=grass->directionalVisibility->record(device,grass->sceneCommands->list(),
                        *owner->directionalShadows,*grass->scene,nullptr,&grassDiagnostics);
                }
            }
            const bool simpleDiffuse=opaqueSimpleDiffuse && !grass->systemAvatar() && !grass->pbrMesh() && !grass->legacyMaterial() &&
                (grass->mode==firedodo_native::TexturedMeshMode::OpaqueSimple ||
                 grass->mode==firedodo_native::TexturedMeshMode::AlphaMask);
            const bool simpleShiny=simpleDiffuse && grass->mode==firedodo_native::TexturedMeshMode::OpaqueSimple &&
                grass->simpleShinyDrawCount>0;
            const bool nativeReceiver=opaqueDefaults &&
                (grass->pbrMesh() || grass->legacyMaterial() || grass->systemAvatar() || simpleDiffuse);
            std::shared_ptr<firedodo_native::NativeOrdinaryProbeResources> ordinaryProbes;
            std::shared_ptr<const firedodo_native::NativeSpatialProbeBinding> nativeSpatial;
            if(SUCCEEDED(grassHr) && nativeReceiver && owner->nativeSceneProbesRequested)
            {
                ordinaryProbes=nativeSceneProbeResources(*owner,device,static_cast<ID3D12CommandQueue*>(mD3D12Queue),
                    mNativeImpostorBackendEpoch,grassDiagnostics);
                if(!ordinaryProbes || !ordinaryProbes->ensureRecorded(grass->sceneCommands->list()))grassHr=E_INVALIDARG;
                else nativeSpatial=ordinaryProbes->binding();
                if(!nativeSpatial)grassHr=E_INVALIDARG;
            }
            if(SUCCEEDED(grassHr))
            {
                grass->lighting=
                    std::make_unique<firedodo_native::TerrainLightingDiagnosticFrame>();
                grassHr=grass->lighting->record(device,grass->sceneCommands->list(),
                    *grass->scene,owner->lightingParameters,&grassDiagnostics,
                    includeImportedSunShadow?&shadow:nullptr,
                    includeImportedAmbientOcclusion?&ambientOcclusion:nullptr,
                    applyPointLights?pointLights:nullptr,
                    applySpotLights?spotLights:nullptr,
                    includeImportedSpotShadow?&spotShadow:nullptr,
                    (class2World || grass->pbrMesh() || grass->legacyMaterial() || grass->systemAvatar() || simpleDiffuse)?&opaquePbrLighting:nullptr,
                    (grass->legacyMaterial() || grass->systemAvatar()),grass->directionalVisibility.get(),waterAbsorption,nativeAmbientOcclusion,nativeSpotShadow,batchSpotShadows,sharedSpotProjectors,
                    !nativeSpatial && ((grass->pbrMesh() && opaquePbrSpatial) ||
                     ((grass->legacyMaterial() || grass->systemAvatar()) && opaqueLegacySpatial) ||
                     (simpleDiffuse && opaqueSimpleDiffuseSpatial))?&owner->pbrSpatialProbes:nullptr,
                    (grass->pbrMesh() || grass->legacyMaterial() || simpleShiny)?nativeSsr:nullptr,false,simpleDiffuse,
                    (grass->pbrMesh() || grass->legacyMaterial() || grass->systemAvatar() || simpleDiffuse)?opaqueDefaults:nullptr,false,
                    nativeSpatial);
                if(SUCCEEDED(grassHr) && nativeReceiver)
                {
                    if(!grass->lighting->nativeDefaultProbes())
                    {
                        grassHr=E_UNEXPECTED;grassDiagnostics="ordinary-opaque-native-probe-binding-missing";
                    }
                    else ++owner->nativeOpaqueProbeConsumers;
                }
            }
            if(SUCCEEDED(grassHr) && sharedSpotProjectors) ++owner->spotProjectorConsumers;
            if(SUCCEEDED(grassHr))
                grassHr=grass->lightingReadback.create(device,grass->lighting->color(),
                    grass->width,grass->height);
            if(SUCCEEDED(grassHr))
                grassHr=grass->lightingReadback.record(grass->sceneCommands->list(),
                    grass->lighting->color());
            if(SUCCEEDED(grassHr) && grass->directionalVisibility)
            {
                auto* visibility=grass->directionalVisibility->resource();
                // Keep optional measurement allocation out of the presentation
                // success condition, and preserve the immutable receiver state.
                const HRESULT measured=grass->directionalVisibilityReadback.create(device,visibility,
                    grass->width,grass->height);
                if(SUCCEEDED(measured))
                {
                    constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
                        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    barrier.Transition={visibility,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE};
                    auto* list=grass->sceneCommands->list(); list->ResourceBarrier(1,&barrier);
                    grass->directionalVisibilityReadback.record(list,visibility);
                    std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
                    list->ResourceBarrier(1,&barrier);
                }
            }
            if(SUCCEEDED(grassHr)) grassHr=grass->sceneCommands->submit();
            if(SUCCEEDED(grassHr))
            {
                grass->sceneSubmitted=true;
                grassHr=grass->sceneCommands->wait(5000);
                if(SUCCEEDED(grassHr)) grass->sceneSubmitted=false;
            }
            firedodo_native::CloudReadbackStats grassStats;
            const bool grassPassed=SUCCEEDED(grassHr) && grass->lighting &&
                grass->lighting->valid() && grass->lighting->frame().number==owner->frame &&
                grass->lighting->extent().width==owner->width &&
                grass->lighting->extent().height==owner->height &&
                grass->lighting->coverage()==grass->coverage() &&
                SUCCEEDED(grass->lightingReadback.inspect(grassStats)) && grassStats.finite &&
                grassStats.pixels==std::uint64_t(owner->width)*owner->height &&
                (includeSkyTerrainPresent || grassStats.nonzeroPixels);
            if(!grassPassed)
            {
                grass->uncertain=grass->sceneCommands->poisoned();
                std::ostringstream reason;
                reason << (grass->systemAvatar()?"system-avatar-live-relighting":grass->pbrMesh()?"pbr-mesh-live-relighting":grass->legacyMaterial()?
                    "legacy-material-live-relighting":"classic-grass-live-relighting")
                    << " layer=" << index << " hr=0x"
                    << std::hex << static_cast<unsigned>(grassHr) << std::dec
                    << " diagnostics=" << grassDiagnostics;
                return fail(reason.str());
            }
            grassLightingStats.push_back(grassStats);
            if(grass->pbrMesh())
            {
                const bool spatial=grass->lighting->spatialProbesEnabled();
                if(grass->lighting->ssrEnabled())
                {
                    ++owner->opaqueSsrLayers; owner->opaqueSsrDraws+=grass->pbrDrawCount;
                    owner->opaqueSsrRiggedDraws+=grass->pbrRiggedDrawCount;
                }
                if(spatial)
                {
                    ++owner->opaquePbrSpatialReflectionLayers;
                    owner->opaquePbrSpatialReflectionDraws+=grass->pbrDrawCount;
                    owner->opaqueRiggedPbrSpatialReflectionDraws+=grass->pbrRiggedDrawCount;
                }
                LL_INFOS("Firedodo") << "NativeOpaquePbrSpatialReflection " << (spatial?"PASS":"DEFAULT")
                    << " frame=" << owner->frame << " layer=" << index
                    << " alphaMask=" << (grass->pbrMode==firedodo_native::PbrMeshMode::AlphaMask)
                    << " draws=" << grass->pbrDrawCount << " riggedDraws=" << grass->pbrRiggedDrawCount
                    << " probeLevel=" << grass->lighting->spatialProbeLevel()
                    << " influences=" << grass->lighting->spatialProbeInfluenceCount()
                    << " localRadianceCubes=" << grass->lighting->spatialLocalRadianceCubeCount()
                    << " probeMode=" << (spatial?"owned-spatial-radiance-and-irradiance":"owned-default-probes")
                    << " SSRNative=" << grass->lighting->ssrEnabled()
                    << " SSRSourceFrame=" << grass->lighting->ssrHistoryFrame()
                    << " path=owned-deferred-material-depth" << LL_ENDL;
            }
            if(grass->systemAvatar())
            {
                LL_INFOS("Firedodo") << "NativeAvatarLighting PASS frame=" << owner->frame
                    << " bodyDraws=" << grass->avatarBodyDrawCount << " rigidDraws=" << grass->avatarRigidDrawCount
                    << " clothDraws=" << grass->avatarClothDrawCount
                    << " probeLevel=" << grass->lighting->spatialProbeLevel()
                    << " spatial=" << grass->lighting->spatialProbesEnabled()
                    << " ssr=" << grass->lighting->ssrEnabled()
                    << " path=exact-avatar-mrt,shared-legacy-soften,retired-finite" << LL_ENDL;
            }
            if(grass->bumpRenderer)
            {
                LL_INFOS("Firedodo") << "NativeBumpLighting PASS frame=" << owner->frame
                    << " draws=" << grass->legacyDrawCount << " riggedDraws=" << grass->legacyRiggedDrawCount
                    << " probeLevel=" << grass->lighting->spatialProbeLevel()
                    << " spatial=" << grass->lighting->spatialProbesEnabled()
                    << " ssr=" << grass->lighting->ssrEnabled()
                    << " path=exact-bump-mrt,shared-legacy-soften,retired-finite" << LL_ENDL;
            }
            if(grass->legacyMaterial())
            {
                const bool spatial=grass->lighting->spatialProbesEnabled();
                const bool ssr=grass->lighting->ssrEnabled();
                if(spatial)
                {
                    ++owner->opaqueLegacySpatialReflectionLayers;
                    owner->opaqueLegacySpatialReflectionDraws+=grass->legacyDrawCount;
                    owner->opaqueRiggedLegacySpatialReflectionDraws+=grass->legacyRiggedDrawCount;
                }
                LL_INFOS("Firedodo") << "NativeOpaqueLegacySpatialReflection " << (spatial?"PASS":"DEFAULT")
                    << " frame=" << owner->frame << " layer=" << index
                    << " alphaMask=" << grass->legacyMasked << " draws=" << grass->legacyDrawCount
                    << " riggedDraws=" << grass->legacyRiggedDrawCount
                    << " probeLevel=" << grass->lighting->spatialProbeLevel()
                    << " influences=" << grass->lighting->spatialProbeInfluenceCount()
                    << " irradianceCubes=" << grass->lighting->spatialIrradianceCubeCount()
                    << " localRadianceCubes=" << grass->lighting->spatialLocalRadianceCubeCount()
                    << " ambientSampled=" << (spatial && owner->lightingParameters.classicMode<.5f)
                    << " probeMode=" << (spatial?"owned-spatial-radiance-and-irradiance":"owned-default-probes")
                    << " SSRNative=" << ssr << " SSRSourceFrame=" << grass->lighting->ssrHistoryFrame()
                    << " path=owned-deferred-legacy-material-depth" << LL_ENDL;
                if(ssr)
                {
                    ++owner->opaqueLegacySsrLayers; owner->opaqueLegacySsrDraws+=grass->legacyDrawCount;
                    owner->opaqueLegacySsrRiggedDraws+=grass->legacyRiggedDrawCount;
                }
                LL_INFOS("Firedodo") << "NativeOpaqueLegacySSR " << (ssr?"PASS":"INACTIVE")
                    << " frame=" << owner->frame << " layer=" << index
                    << " alphaMask=" << grass->legacyMasked << " draws=" << grass->legacyDrawCount
                    << " riggedDraws=" << grass->legacyRiggedDrawCount
                    << " SSRNative=" << ssr << " SSRSourceFrame=" << grass->lighting->ssrHistoryFrame()
                    << " probeMode=" << (spatial?"owned-spatial-radiance-and-irradiance":"owned-default-probes")
                    << " spatialProbes=" << spatial
                    << " localLegacyRadianceCubes=" << grass->lighting->spatialLocalRadianceCubeCount()
                    << " path=owned-deferred-legacy-material-depth" << LL_ENDL;
            }
            if(!grass->systemAvatar() && !grass->pbrMesh() && !grass->legacyMaterial() &&
               (grass->mode==firedodo_native::TexturedMeshMode::OpaqueSimple ||
                grass->mode==firedodo_native::TexturedMeshMode::AlphaMask))
            {
                const bool diffuse=grass->lighting->simpleLegacyDiffuseEnabled();
                if(diffuse)
                {
                    ++owner->opaqueSimpleDiffuseLayers;
                    owner->opaqueSimpleDiffuseDraws+=grass->simpleDrawCount;
                    owner->opaqueRiggedSimpleDiffuseDraws+=grass->simpleRiggedDrawCount;
                    if(grass->mode==firedodo_native::TexturedMeshMode::AlphaMask)
                        owner->opaqueSimpleDiffuseMaskDraws+=grass->simpleDrawCount;
                    if(grass->lighting->spatialProbesEnabled()) ++owner->opaqueSimpleDiffuseSpatialLayers;
                }
                LL_INFOS("Firedodo") << "NativeOpaqueSimpleDiffuse " << (diffuse?"PASS":"INACTIVE")
                    << " frame=" << owner->frame << " layer=" << index
                    << " alphaMask=" << (grass->mode==firedodo_native::TexturedMeshMode::AlphaMask)
                    << " draws=" << grass->simpleDrawCount << " riggedDraws=" << grass->simpleRiggedDrawCount
                    << " probeLevel=" << grass->lighting->spatialProbeLevel()
                    << " spatial=" << grass->lighting->spatialProbesEnabled()
                    << " zeroGlossAmbient=" << diffuse
                    << " path=owned-simple-mrt,shared-legacy-soften,retired-finite" << LL_ENDL;
            }
            if(!grass->systemAvatar() && !grass->pbrMesh() && !grass->legacyMaterial() &&
               grass->mode==firedodo_native::TexturedMeshMode::OpaqueSimple)
            {
                const bool active=simpleShiny && grass->lighting->simpleLegacyDiffuseEnabled();
                const bool spatial=active && grass->lighting->spatialProbesEnabled();
                const bool ssr=active && grass->lighting->ssrEnabled();
                if(active)
                {
                    ++owner->opaqueSimpleShinyLayers;
                    owner->opaqueSimpleShinyDraws+=grass->simpleShinyDrawCount;
                    owner->opaqueRiggedSimpleShinyDraws+=grass->simpleShinyRiggedDrawCount;
                }
                if(spatial)
                {
                    ++owner->opaqueSimpleShinySpatialLayers;
                    owner->opaqueSimpleShinySpatialDraws+=grass->simpleShinyDrawCount;
                }
                if(ssr)
                {
                    ++owner->opaqueSimpleShinySsrLayers;
                    owner->opaqueSimpleShinySsrDraws+=grass->simpleShinyDrawCount;
                    owner->opaqueRiggedSimpleShinySsrDraws+=grass->simpleShinyRiggedDrawCount;
                }
                LL_INFOS("Firedodo") << "NativeOpaqueSimpleShiny " << (active?"PASS":"INACTIVE")
                    << " frame=" << owner->frame << " layer=" << index
                    << " draws=" << grass->simpleDrawCount << " riggedDraws=" << grass->simpleRiggedDrawCount
                    << " shinySourceDraws=" << grass->simpleShinyDrawCount
                    << " riggedShinySourceDraws=" << grass->simpleShinyRiggedDrawCount
                    << " admittedShinyDraws=" << (active?grass->simpleShinyDrawCount:0)
                    << " simpleLegacyShiny=" << active << " probeLevel=" << grass->lighting->spatialProbeLevel()
                    << " influences=" << grass->lighting->spatialProbeInfluenceCount()
                    << " localRadianceCubes=" << grass->lighting->spatialLocalRadianceCubeCount()
                    << " probeMode=" << (spatial?"owned-spatial-radiance-and-irradiance":
                        active?"owned-default-probes":"original-diffuse-path")
                    << " SSRNative=" << ssr << " SSRSourceFrame=" << grass->lighting->ssrHistoryFrame()
                    << " coverage=opaque-simple-potential-shiny-source-draws path=owned-diffuse-specular-env-depth"
                    << LL_ENDL;
            }
            if(useNativeDirectionalShadows)
                logNativeDirectionalShadowReceiver(*grass,index,owner->lightingParameters);
        }
    }
    owner->lighting.reset(); owner->lightingReadback={};
    HRESULT hr=owner->sceneCommands->begin();
    std::string diagnostics;
    if(SUCCEEDED(hr) && useNativeDirectionalShadows && !owner->directionalVisibility)
    {
        owner->directionalVisibility=
            std::make_shared<firedodo_native::DirectionalShadowVisibilityFrame>();
        hr=owner->directionalVisibility->record(device,owner->sceneCommands->list(),
            *owner->directionalShadows,*owner->scene,nullptr,&diagnostics);
    }
    if(SUCCEEDED(hr))
    {
        std::shared_ptr<firedodo_native::NativeOrdinaryProbeResources> ordinaryProbes;
        std::shared_ptr<const firedodo_native::NativeSpatialProbeBinding> nativeSpatial;
        if(owner->hasPbr && owner->nativeSceneProbesRequested)
        {
            ordinaryProbes=nativeSceneProbeResources(*owner,device,static_cast<ID3D12CommandQueue*>(mD3D12Queue),
                mNativeImpostorBackendEpoch,diagnostics);
            if(!ordinaryProbes || !ordinaryProbes->ensureRecorded(owner->sceneCommands->list()))hr=E_INVALIDARG;
            else nativeSpatial=ordinaryProbes->binding();
            if(!nativeSpatial)hr=E_INVALIDARG;
        }
        if(FAILED(hr))return fail("native-ordinary-terrain-bank-record: "+diagnostics);
        owner->lighting=std::make_unique<firedodo_native::TerrainLightingDiagnosticFrame>();
        hr=owner->lighting->record(device,owner->sceneCommands->list(),*owner->scene,
            owner->lightingParameters,&diagnostics,includeImportedSunShadow?&shadow:nullptr,
            includeImportedAmbientOcclusion?&ambientOcclusion:nullptr,
            applyPointLights?pointLights:nullptr,
            applySpotLights?spotLights:nullptr,
            includeImportedSpotShadow?&spotShadow:nullptr,
            (owner->hasPbr || class2World)?&opaquePbrLighting:nullptr,false,
            useNativeDirectionalShadows?owner->directionalVisibility.get():nullptr,waterAbsorption,nativeAmbientOcclusion,nativeSpotShadow,batchSpotShadows,sharedSpotProjectors,
            terrainPbrSpatial && !nativeSpatial?&owner->pbrSpatialProbes:nullptr,owner->hasPbr?nativeSsr:nullptr,false,false,
            owner->hasPbr?opaqueDefaults:nullptr,false,nativeSpatial);
        if(SUCCEEDED(hr) && owner->hasPbr && opaqueDefaults)
        {
            if(!owner->lighting->nativeDefaultProbes())
            {
                hr=E_UNEXPECTED;diagnostics="ordinary-terrain-native-probe-binding-missing";
            }
            else ++owner->nativeOpaqueProbeConsumers;
        }
    }
    if(SUCCEEDED(hr) && sharedSpotProjectors) ++owner->spotProjectorConsumers;
    if(SUCCEEDED(hr)) hr=owner->lightingReadback.create(device,owner->lighting->color(),
        owner->width,owner->height);
    if(SUCCEEDED(hr)) hr=owner->lightingReadback.record(owner->sceneCommands->list(),
        owner->lighting->color());
    if(SUCCEEDED(hr) && includeComposition)
    {
        owner->composedTargets=std::make_unique<firedodo_native::Targets>();
        owner->composer=std::make_unique<firedodo_native::TerrainLitSceneComposer>();
        const firedodo_native::Config config{{owner->width,owner->height},
            {owner->width,owner->height}};
        firedodo_native::TerrainLitSceneInput input;
        hr=input.bind(*owner->lighting,*owner->scene)?S_OK:E_INVALIDARG;
        if(SUCCEEDED(hr)) hr=owner->composedTargets->create(device,config);
        if(SUCCEEDED(hr)) hr=owner->composer->create(device);
        const float diagnosticSky[4]={.03125f,.0625f,.125f,1.f};
        if(SUCCEEDED(hr)) hr=owner->composer->record(owner->sceneCommands->list(),input,
            owner->composedTargets->color.Get(),owner->composedTargets->depth.Get(),
            owner->width,owner->height,diagnosticSky);
        const auto transition=[](ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
            D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
        {
            D3D12_RESOURCE_BARRIER barrier={};
            barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
            list->ResourceBarrier(1,&barrier);
        };
        if(SUCCEEDED(hr))
        {
            if(includeResolve)
            {
                transition(owner->sceneCommands->list(),owner->composedTargets->color.Get(),
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                transition(owner->sceneCommands->list(),owner->composedTargets->depth.Get(),
                    D3D12_RESOURCE_STATE_DEPTH_WRITE,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                transition(owner->sceneCommands->list(),owner->composedTargets->motion.Get(),
                    D3D12_RESOURCE_STATE_RENDER_TARGET,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                firedodo_native::CopySceneResolver resolver;
                firedodo_native::Frame frame;
                frame.number=owner->frame; frame.reset=firedodo_native::Reset::FirstFrame;
                frame.preExposure=owner->lightingParameters.preExposure;
                hr=resolver.record(owner->sceneCommands->list(),*owner->composedTargets,
                    config,frame,owner->sceneCommands->recordingValue());
                if(SUCCEEDED(hr))
                {
                    transition(owner->sceneCommands->list(),owner->composedTargets->resolved.Get(),
                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    transition(owner->sceneCommands->list(),owner->composedTargets->resolved.Get(),
                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                        D3D12_RESOURCE_STATE_COPY_SOURCE);
                    transition(owner->sceneCommands->list(),owner->composedTargets->finalColor.Get(),
                        D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);
                    owner->sceneCommands->list()->CopyResource(
                        owner->composedTargets->finalColor.Get(),
                        owner->composedTargets->resolved.Get());
                    transition(owner->sceneCommands->list(),owner->composedTargets->finalColor.Get(),
                        D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
                    hr=owner->resolvedColorReadback.create(device,
                        owner->composedTargets->finalColor.Get(),owner->width,owner->height);
                }
                if(SUCCEEDED(hr)) hr=owner->resolvedColorReadback.record(
                    owner->sceneCommands->list(),owner->composedTargets->finalColor.Get());
                transition(owner->sceneCommands->list(),owner->composedTargets->color.Get(),
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(owner->sceneCommands->list(),owner->composedTargets->depth.Get(),
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_COPY_SOURCE);
            }
            else
            {
                transition(owner->sceneCommands->list(),owner->composedTargets->color.Get(),
                    D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
                transition(owner->sceneCommands->list(),owner->composedTargets->depth.Get(),
                    D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            }
            if(SUCCEEDED(hr)) hr=owner->composedColorReadback.create(device,
                owner->composedTargets->color.Get(),owner->width,owner->height);
        }
        if(SUCCEEDED(hr)) hr=owner->composedColorReadback.record(owner->sceneCommands->list(),
            owner->composedTargets->color.Get());
        if(SUCCEEDED(hr)) hr=owner->composedDepthReadback.create(device,
            owner->composedTargets->depth.Get(),owner->width,owner->height);
        if(SUCCEEDED(hr)) hr=owner->composedDepthReadback.record(owner->sceneCommands->list(),
            owner->composedTargets->depth.Get());
    }
    if(SUCCEEDED(hr)) hr=owner->sceneCommands->submit();
    if(SUCCEEDED(hr))
    {
        owner->sceneSubmitted=true;
        hr=owner->sceneCommands->wait(5000);
        if(SUCCEEDED(hr)) owner->sceneSubmitted=false;
    }
    if(FAILED(hr))
    {
        owner->uncertain=owner->sceneCommands->poisoned();
        std::ostringstream reason;
        reason << "d3d12-record-submit-retire hr=0x" << std::hex
            << static_cast<unsigned>(hr) << std::dec << " diagnostics=" << diagnostics;
        return fail(reason.str());
    }
    firedodo_native::CloudReadbackStats lightingStats;
    bool compositionPassed=!includeComposition;
    bool resolvePassed=!includeResolve;
    std::uint64_t composedForeground=0,composedBackground=0,composedMismatch=0;
    firedodo_native::CloudReadbackStats composedColorStats,composedDepthStats,resolvedColorStats;
    if(includeComposition && owner->composedTargets && owner->composer)
    {
        std::vector<float> lightingPixels,sourceDepth,composedPixels,composedDepth;
        compositionPassed=SUCCEEDED(owner->lightingReadback.copyRgba32f(lightingPixels)) &&
            SUCCEEDED(owner->depthReadback.copyR32f(sourceDepth)) &&
            SUCCEEDED(owner->composedColorReadback.copyRgba32f(composedPixels)) &&
            SUCCEEDED(owner->composedDepthReadback.copyR32f(composedDepth)) &&
            SUCCEEDED(owner->composedColorReadback.inspect(composedColorStats)) &&
            SUCCEEDED(owner->composedDepthReadback.inspect(composedDepthStats)) &&
            sourceDepth.size()==std::size_t(owner->width)*owner->height &&
            lightingPixels.size()==sourceDepth.size()*4 &&
            composedPixels.size()==lightingPixels.size() && composedDepth.size()==sourceDepth.size();
        const float diagnosticSky[4]={.03125f,.0625f,.125f,1.f};
        for(std::size_t pixel=0;compositionPassed && pixel<sourceDepth.size();++pixel)
        {
            if(!std::isfinite(sourceDepth[pixel]) || sourceDepth[pixel]<0.f || sourceDepth[pixel]>1.f ||
               !std::isfinite(composedDepth[pixel]) || composedDepth[pixel]<0.f || composedDepth[pixel]>1.f)
            {
                compositionPassed=false;
                break;
            }
            const bool terrain=sourceDepth[pixel]<1.f;
            terrain?++composedForeground:++composedBackground;
            bool matches=composedDepth[pixel]==(terrain?sourceDepth[pixel]:1.f);
            for(unsigned component=0;matches && component<4;++component)
            {
                const float expected=terrain?lightingPixels[pixel*4+component]:
                    diagnosticSky[component];
                matches=std::abs(composedPixels[pixel*4+component]-expected)<=1e-6f;
            }
            if(!matches) ++composedMismatch;
        }
        compositionPassed=compositionPassed &&
            (includeSkyTerrainPresent || (composedForeground && composedBackground)) &&
            !composedMismatch && composedColorStats.finite && composedDepthStats.finite;
        if(includeResolve)
        {
            std::vector<float> resolvedPixels;
            resolvePassed=SUCCEEDED(owner->resolvedColorReadback.copyRgba32f(resolvedPixels)) &&
                SUCCEEDED(owner->resolvedColorReadback.inspect(resolvedColorStats)) &&
                resolvedColorStats.finite && resolvedPixels==composedPixels;
        }
    }
    bool passed=owner->lighting && owner->lighting->valid() &&
        owner->lighting->frame().number==owner->frame &&
        SUCCEEDED(owner->lightingReadback.inspect(lightingStats)) && lightingStats.finite &&
        lightingStats.pixels==std::uint64_t(owner->width)*owner->height &&
        (includeSkyTerrainPresent || lightingStats.nonzeroPixels) && compositionPassed && resolvePassed;
    if(passed && owner->hasPbr)
    {
        owner->terrainPbrSpatialReflection=owner->lighting->spatialProbesEnabled();
        owner->terrainSsr=owner->lighting->ssrEnabled();
        LL_INFOS("Firedodo") << "NativeTerrainPbrSpatialReflection "
            << (owner->terrainPbrSpatialReflection?"PASS":"DEFAULT")
            << " frame=" << owner->frame << " draws=" << owner->terrainPbrDrawCount
            << " materialBatches=" << owner->terrainPbrMaterialBatchCount
            << " probeLevel=" << owner->lighting->spatialProbeLevel()
            << " influences=" << owner->lighting->spatialProbeInfluenceCount()
            << " irradianceCubes=" << owner->lighting->spatialIrradianceCubeCount()
            << " localRadianceCubes=" << owner->lighting->spatialLocalRadianceCubeCount()
            << " probeMode=" << (owner->terrainPbrSpatialReflection?
                "owned-spatial-radiance-and-irradiance":"owned-default-probes")
            << " SSRNative=" << owner->terrainSsr
            << " SSRSourceFrame=" << owner->lighting->ssrHistoryFrame()
            << " path=owned-terrain-material-depth" << LL_ENDL;
    }
    std::uint64_t treeLightingNonzeroPixels=0;
    bool treeLightingFinite=treeLightingStats.size()==stagedTreeCount;
    for(const auto& stats:treeLightingStats)
    {
        treeLightingNonzeroPixels+=stats.nonzeroPixels;
        treeLightingFinite=treeLightingFinite && stats.finite;
    }
    std::uint64_t grassLightingNonzeroPixels=0;
    bool grassLightingFinite=grassLightingStats.size()==stagedGrassCount+stagedSimpleCount+stagedAlphaMaskCount+stagedPbrMeshCount+stagedLegacyMaterialCount+stagedAvatarCount;
    for(const auto& stats:grassLightingStats)
    {
        grassLightingNonzeroPixels+=stats.nonzeroPixels;
        grassLightingFinite=grassLightingFinite && stats.finite;
    }
    if(includeSkyTerrainWaterPresent && passed)
    {
        if(owner->nativeOpaquePublication)
            LL_INFOS("Firedodo") << "NativeDefaultProbeConsumer "
                << (owner->nativeOpaqueProbeConsumers?"PASS":"INACTIVE")
                << " frame=" << owner->frame << " generation=" << owner->nativeOpaquePublication->generation
                << " nativeConsumers=" << owner->nativeOpaqueProbeConsumers
                << " nativeRadiance=" << owner->nativeOpaqueInputs.radiance.info().resource
                << " nativeIrradiance=" << owner->nativeOpaqueInputs.irradiance.info().resource
                << " scopeChecked=1 defaultPairSameGeneration=1 directNativeSrv=1 opaqueProbeImageImports=0"
                << " mixedNativeDomains=" << owner->nativeSceneProbesRequested
                << " nativeSelectedRows=" << owner->nativeSceneProbes.selection.rows.size()
                << " packedBankLogicalBytes=" << owner->nativeSceneProbeBankBytes
                << " ordinaryOpaque=1 ordinaryAlpha=0 ordinaryWater=0 sourceCube=0" << LL_ENDL;
        mNativeTerrainSkyRelightingComplete=true;
        LL_INFOS("Firedodo")
            << "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce geometry relighting complete, awaiting water pass "
            << "frame=" << owner->frame << " revision=" << owner->revision
            << " extent=" << owner->width << 'x' << owner->height
            << " treeLayers=" << (includeSkyTerrainTreePresent?stagedTreeCount:0)
            << " simpleLayers=" << stagedSimpleCount
            << " alphaMaskLayers=" << stagedAlphaMaskCount
        << " pbrMeshLayers=" << stagedPbrMeshCount
        << " legacyMaterialLayers=" << (stagedLegacyMaterialCount-stagedBumpCount)
        << " bumpLayers=" << stagedBumpCount
        << " avatarLayers=" << stagedAvatarCount
        << " impostorLayers=" << stagedImpostorCount << " impostorDraws=" << stagedImpostorDraws
        << " impostorDepthDraws=" << stagedImpostorDepthDraws
        << " avatarBodyDraws=" << stagedAvatarBodyDraws
        << " avatarRigidDraws=" << stagedAvatarRigidDraws
        << " avatarClothDraws=" << stagedAvatarClothDraws
        << " avatarAlphaDraws=" << (owner->avatarAlpha?owner->avatarAlpha->avatarDrawCount():0)
        << " avatarAlphaHairDraws=" << owner->avatarAlphaHairDraws
        << " avatarAlphaLashDraws=" << owner->avatarAlphaLashDraws
        << " avatarAlphaSkirtDraws=" << owner->avatarAlphaSkirtDraws
        << " avatarAlphaDepthOnlyDraws=" << owner->avatarAlphaDepthOnlyDraws
        << " avatarAlphaRgbOnlyDraws=" << owner->avatarAlphaRgbOnlyDraws
        << " opaqueSimpleDiffuseLayers=" << owner->opaqueSimpleDiffuseLayers
        << " opaqueSimpleDiffuseDraws=" << owner->opaqueSimpleDiffuseDraws
        << " opaqueRiggedSimpleDiffuseDraws=" << owner->opaqueRiggedSimpleDiffuseDraws
        << " opaqueSimpleDiffuseMaskDraws=" << owner->opaqueSimpleDiffuseMaskDraws
        << " opaqueSimpleDiffuseSpatialLayers=" << owner->opaqueSimpleDiffuseSpatialLayers
            << " grassLayers=" << (includeSkyTerrainGrassPresent?stagedGrassCount:0)
            << " directionalShadowsNative=" << (owner->directionalShadows!=nullptr)
            << " directionalShadowCasterDraws=" << owner->directionalShadowCasterDraws
            << " directionalShadowAvatarCasterDraws=" << owner->directionalAvatarShadowCasters.draws
            << " directionalShadowAvatarBodyDraws=" << owner->directionalAvatarShadowCasters.body
            << " directionalShadowAvatarHairDraws=" << owner->directionalAvatarShadowCasters.hair
            << " directionalShadowAvatarLashDraws=" << owner->directionalAvatarShadowCasters.lashes
            << " directionalShadowAvatarSkirtDraws=" << owner->directionalAvatarShadowCasters.skirt
            << " projectorShadowsNative=" << ((owner->projectorVisibility[0]!=nullptr || owner->projectorVisibility[1]!=nullptr))
            << " projectorShadowCasterDraws=" << owner->projectorShadowCasterDraws
            << " projectorShadowAvatarCasterDraws=" << owner->projectorAvatarShadowCasters.draws
            << " projectorShadowAvatarBodyDraws=" << owner->projectorAvatarShadowCasters.body
            << " projectorShadowAvatarHairDraws=" << owner->projectorAvatarShadowCasters.hair
            << " projectorShadowAvatarLashDraws=" << owner->projectorAvatarShadowCasters.lashes
            << " projectorShadowAvatarSkirtDraws=" << owner->projectorAvatarShadowCasters.skirt
            << " projectorShadowImageImports=" << includeImportedSpotShadow
            << " spotLightsPresent=" << applySpotLights
            << " spotLightsCount=" << (applySpotLights?spotLights->lights.size():0)
            << " projectorAssets=" << (applySpotLights?spotLights->projectorCount():0)
            << " projectorsShared=" << (owner->spotProjectors!=nullptr)
            << " projectorLightingConsumers=" << owner->spotProjectorConsumers
            << " projectorUploadGenerations=" << (owner->spotProjectors?1:0)
            << " projectorMipCopies=" << (owner->spotProjectors?owner->spotProjectors->mipCopyCount():0)
            << " projectorUploadBytes=" << (owner->spotProjectors?owner->spotProjectors->uploadBytes():0)
            << " projectorDefaultAllocationBytes=" << (owner->spotProjectors?owner->spotProjectors->defaultAllocationBytes():0)
            << " projectorShadowSlots=" << (applySpotLights && spotLights->usesShadowSlot(0)) << ','
            << (applySpotLights && spotLights->usesShadowSlot(1))
            << " spotShadowChannel=" << (applySpotLights?spotLights->bindingAt(0).shadowChannel:-1)
            << " spotShadowFade=" << (applySpotLights?
                spotLights->lights.front().projectorParameters[3]:-1.f)
            << " importedSunVisibility=" << includeImportedSunShadow
            << LL_ENDL;
        return true;
    }
    if(includeSkyTerrainPresent && passed)
    {
        return completeSkyTerrainDLSSPresentation(nullptr);
    }
    if(includeSkyTerrainPresent && !passed)
    {
        cancelNativeTerrainSkyPresentation("geometry-relighting-failed");
        return false;
    }
    firedodo_native::CloudReadbackStats terrainDlssStats,terrainDlssSdrStats;
    firedodo_native::CloudSdrReadbackStats terrainDlssSdrParity;
    firedodo_native::Extent terrainDlssOutput{},terrainDlssSdrOutput{};
    bool dlssPassed=!includeDlss;
    bool sdrPassed=!includeDlssSdr;
    HRESULT terrainDlssHr=S_OK,terrainDlssPresentHr=S_OK;
    std::uint32_t terrainDlssCoverage=0;
    if(includeDlss && passed)
    {
#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
        terrainDlssHr=E_NOTIMPL;
#else
        if(!gSavedSettings.controlExists("RenderDLSSMode") ||
           gSavedSettings.getU32("RenderDLSSMode")!=
               static_cast<U32>(EFiredodoDLSSMode::Disabled))
            terrainDlssHr=E_INVALIDARG;
        if(SUCCEEDED(terrainDlssHr) &&
           (!initNativeNGXSession() || !mNativeNGXSession ||
            !mNativeNGXSession->device())) terrainDlssHr=E_FAIL;
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=mNativeNGXSession->beginEpoch(owner->terrainDlssTimeline);
        terrainDlssOutput={
            static_cast<unsigned>((static_cast<std::uint64_t>(owner->width)*3u)/2u),
            static_cast<unsigned>((static_cast<std::uint64_t>(owner->height)*3u)/2u)};
        const firedodo_native::Config dlssConfig{{owner->width,owner->height},
            terrainDlssOutput};
        firedodo_native::TerrainLitSceneInput terrainInput;
        std::array<firedodo_native::TerrainLitSceneInput,
            firedodo_native::LitSceneLayerSet::capacity> geometryInputs{};
        firedodo_native::LitSceneLayerSet geometry;
        if(SUCCEEDED(terrainDlssHr) && !terrainInput.bind(*owner->lighting,*owner->scene))
            terrainDlssHr=E_INVALIDARG;
        if(SUCCEEDED(terrainDlssHr) && includeSkyTerrainVegetationPresent)
        {
            if(!bindNativeOrderedGeometry(*owner,stagedTrees,includeSkyTerrainTreePresent,
                includeSkyTerrainGrassPresent,geometryInputs,geometry))
                terrainDlssHr=E_INVALIDARG;
        }
        if(SUCCEEDED(terrainDlssHr))
        {
            owner->terrainDlssResolver=
                std::make_unique<firedodo_native::DlssSceneResolver>();
            owner->terrainDlssQueue=
                std::make_unique<firedodo_native::ResolvedSceneQueue>();
            terrainDlssHr=owner->terrainDlssResolver->create(
                mNativeNGXSession->dlss(),*owner->terrainDlssTimeline,dlssConfig,
                1000.f/60.f,firedodo_native::DlssQuality::Quality,false,false,
                firedodo_native::SceneColorPreparation::Clamp,1.f);
        }
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssQueue->create(mNativeNGXSession->device(),
                *owner->terrainDlssTimeline,*owner->terrainDlssResolver,dlssConfig,1);
        if(SUCCEEDED(terrainDlssHr))
        {
            if(includeSkyTerrainPresent)
            {
                const auto skyInput=stagedSky->input(terrainInput.frame());
                if(!skyInput.valid()) terrainDlssHr=E_INVALIDARG;
                else if(includeSkyTerrainVegetationPresent)
                    terrainDlssHr=owner->terrainDlssQueue->begin(skyInput,geometry,
                        owner->terrainDlssSubmission,true);
                else
                    terrainDlssHr=owner->terrainDlssQueue->begin(skyInput,terrainInput,
                        owner->terrainDlssSubmission,true);
            }
            else
                terrainDlssHr=owner->terrainDlssQueue->begin(terrainInput,
                    owner->terrainDlssSubmission);
        }
        if(SUCCEEDED(terrainDlssHr))
        {
            terrainDlssCoverage=owner->terrainDlssSubmission.coverage;
            const std::uint32_t expectedCoverage=includeSkyTerrainVegetationPresent?
                (firedodo_native::Sky|firedodo_native::Terrain|firedodo_native::Opaque|
                    firedodo_native::Alpha):
                (includeSkyTerrainPresent?(firedodo_native::Sky|firedodo_native::Terrain):
                    firedodo_native::Terrain);
            if(terrainDlssCoverage!=expectedCoverage || !owner->terrainDlssSubmission.typed)
                terrainDlssHr=E_UNEXPECTED;
        }
        firedodo_native::ResolvedSceneRecording dlssRecording;
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssQueue->recording(
                owner->terrainDlssSubmission,dlssRecording);
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssReadback.create(mNativeNGXSession->device(),
                dlssRecording.finalColor,terrainDlssOutput.width,terrainDlssOutput.height,8192);
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssReadback.record(dlssRecording.commands,
                dlssRecording.finalColor);
        if(SUCCEEDED(terrainDlssHr) && includeDlssSdr)
        {
            owner->terrainDlssSdr=std::make_unique<firedodo_native::SdrPresentConsumer>();
            terrainDlssSdrOutput=terrainDlssOutput;
            if(includeDlssPresent)
            {
                owner->terrainDlssPresentation=
                    std::make_unique<NativeSkyDxgiPresentationOwner>();
                terrainDlssHr=owner->terrainDlssPresentation->create(
                    reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue),terrainDlssOutput,false,
                    includeSkyTerrainGrassPresent?
                        L"Native D3D12 | Sky + Terrain + Tree + Grass DLSS presentation | Esc/close: return to Firestorm":
                    (includeSkyTerrainTreePresent?
                        L"Native D3D12 | Sky + Terrain + Tree DLSS presentation | Esc/close: return to Firestorm":
                    (includeSkyTerrainPresent?
                        L"Native D3D12 | Sky + Terrain DLSS presentation | Esc/close: return to Firestorm":
                        L"Native D3D12 | Terrain DLSS presentation | Esc/close: return to Firestorm")),
                    includeSkyTerrainGrassPresent?
                        L"Native D3D12 | Sky + Terrain + Tree + Grass DLSS presentation complete | Esc/close: return to Firestorm":
                    (includeSkyTerrainTreePresent?
                        L"Native D3D12 | Sky + Terrain + Tree DLSS presentation complete | Esc/close: return to Firestorm":
                    (includeSkyTerrainPresent?
                        L"Native D3D12 | Sky + Terrain DLSS presentation complete | Esc/close: return to Firestorm":
                        L"Native D3D12 | Terrain DLSS presentation complete | Esc/close: return to Firestorm")));
                if(SUCCEEDED(terrainDlssHr))
                {
                    terrainDlssSdrOutput=owner->terrainDlssPresentation->extent;
                    terrainDlssHr=owner->terrainDlssSdr->createForPresent(
                        mNativeNGXSession->device(),owner->terrainDlssPresentation->backbuffer.Get(),
                        terrainDlssSdrOutput);
                }
            }
            else
                terrainDlssHr=owner->terrainDlssSdr->create(mNativeNGXSession->device(),
                    terrainDlssSdrOutput);
            if(SUCCEEDED(terrainDlssHr))
                terrainDlssHr=owner->terrainDlssSdr->record(dlssRecording.finalColor);
            if(SUCCEEDED(terrainDlssHr))
                terrainDlssHr=mNativeNGXSession->device()->CreateCommandAllocator(
                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                    IID_PPV_ARGS(&owner->terrainDlssSdrReadAllocator));
            if(SUCCEEDED(terrainDlssHr))
                terrainDlssHr=mNativeNGXSession->device()->CreateCommandList(0,
                    D3D12_COMMAND_LIST_TYPE_DIRECT,owner->terrainDlssSdrReadAllocator.Get(),
                    nullptr,IID_PPV_ARGS(&owner->terrainDlssSdrReadList));
            if(SUCCEEDED(terrainDlssHr))
                terrainDlssHr=owner->terrainDlssSdrReadback.create(
                    mNativeNGXSession->device(),owner->terrainDlssSdr->target(),
                    terrainDlssSdrOutput.width,terrainDlssSdrOutput.height,8192);
            if(SUCCEEDED(terrainDlssHr) && includeDlssPresent)
            {
                D3D12_RESOURCE_BARRIER barrier={};
                barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition={owner->terrainDlssSdr->target(),
                    D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};
                owner->terrainDlssSdrReadList->ResourceBarrier(1,&barrier);
            }
            if(SUCCEEDED(terrainDlssHr))
                terrainDlssHr=owner->terrainDlssSdrReadback.record(
                    owner->terrainDlssSdrReadList.Get(),owner->terrainDlssSdr->target());
            if(SUCCEEDED(terrainDlssHr) && includeDlssPresent)
            {
                D3D12_RESOURCE_BARRIER barrier={};
                barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition={owner->terrainDlssSdr->target(),
                    D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PRESENT};
                owner->terrainDlssSdrReadList->ResourceBarrier(1,&barrier);
            }
            if(SUCCEEDED(terrainDlssHr))
                terrainDlssHr=owner->terrainDlssSdrReadList->Close();
        }
        if(SUCCEEDED(terrainDlssHr) && includeDlssSdr)
        {
            firedodo_native::ResolvedSceneConsumer sdrLease;
            terrainDlssHr=owner->terrainDlssQueue->submitForConsumers(
                owner->terrainDlssSubmission,sdrLease);
            if(SUCCEEDED(terrainDlssHr))
            {
                HRESULT consumerHr=owner->terrainDlssQueue->appendConsumer(sdrLease,
                    owner->terrainDlssSdr->commands());
                if(SUCCEEDED(consumerHr))
                    consumerHr=owner->terrainDlssQueue->appendConsumer(sdrLease,
                        owner->terrainDlssSdrReadList.Get());
                const HRESULT finishHr=owner->terrainDlssQueue->finishConsumers(sdrLease);
                terrainDlssHr=FAILED(consumerHr)?consumerHr:finishHr;
            }
            if(SUCCEEDED(terrainDlssHr) && includeDlssPresent)
            {
                terrainDlssPresentHr=owner->terrainDlssPresentation->present();
                if(FAILED(terrainDlssPresentHr)) terrainDlssHr=terrainDlssPresentHr;
            }
        }
        else if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssQueue->submit(owner->terrainDlssSubmission);
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssQueue->wait(owner->terrainDlssSubmission,30000);
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssQueue->release(owner->terrainDlssSubmission);
        if(SUCCEEDED(terrainDlssHr))
            terrainDlssHr=owner->terrainDlssReadback.inspect(terrainDlssStats);
        HRESULT sdrInspectHr=S_OK,sdrParityHr=S_OK;
        if(SUCCEEDED(terrainDlssHr) && includeDlssSdr)
            sdrInspectHr=owner->terrainDlssSdrReadback.inspect(terrainDlssSdrStats);
        if(SUCCEEDED(terrainDlssHr) && includeDlssSdr && SUCCEEDED(sdrInspectHr))
            sdrParityHr=firedodo_native::CloudReadback::inspectSdrToneMap(
                owner->terrainDlssReadback,owner->terrainDlssSdrReadback,
                terrainDlssSdrParity,owner->terrainDlssSdr->toneMap());
        const std::uint64_t dlssExpected=static_cast<std::uint64_t>(
            terrainDlssOutput.width)*terrainDlssOutput.height;
        const std::uint64_t sdrExpected=static_cast<std::uint64_t>(
            terrainDlssSdrOutput.width)*terrainDlssSdrOutput.height;
        sdrPassed=!includeDlssSdr || (SUCCEEDED(sdrInspectHr) && SUCCEEDED(sdrParityHr) &&
            terrainDlssSdrStats.valid() && terrainDlssSdrStats.pixels==sdrExpected &&
            terrainDlssSdrParity.valid() && terrainDlssSdrParity.pixels==sdrExpected);
        dlssPassed=SUCCEEDED(terrainDlssHr) && terrainDlssStats.valid() &&
            terrainDlssStats.finite && terrainDlssStats.nonzeroPixels &&
            terrainDlssStats.pixels==dlssExpected && sdrPassed;
        if(dlssPassed) terrainDlssHr=mNativeNGXSession->dlss().releaseRetired();
        if(dlssPassed && FAILED(terrainDlssHr)) dlssPassed=false;
        if(dlssPassed)
        {
            owner->terrainDlssQueue.reset(); owner->terrainDlssResolver.reset();
            terrainDlssHr=owner->terrainDlssTimeline->stopAndDrain(30000);
            dlssPassed=SUCCEEDED(terrainDlssHr);
            if(dlssPassed)
            {
                owner->terrainDlssSdr.reset();
                owner->terrainDlssSdrReadAllocator.Reset();
                owner->terrainDlssSdrReadList.Reset();
                if(includeDlssPresent && owner->terrainDlssPresentation)
                {
                    auto* completed=owner->terrainDlssPresentation.release();
                    completed->gpuRetired=true;
                    completed->allowClose();
                    completed->reveal();
                    mNativeNGXSkyPresentation=completed;
                }
            }
        }
        if(!dlssPassed && owner->terrainDlssTimeline)
        {
            const HRESULT drained=owner->terrainDlssTimeline->stopAndDrain(30000);
            HRESULT released=S_OK;
            if(SUCCEEDED(drained) && mNativeNGXSession->dlss().ownsHistory())
                released=mNativeNGXSession->dlss().releaseStopped();
            if(SUCCEEDED(drained) && SUCCEEDED(released))
            {
                owner->terrainDlssQueue.reset(); owner->terrainDlssResolver.reset();
                owner->terrainDlssSdr.reset();
                owner->terrainDlssPresentation.reset();
                owner->terrainDlssSdrReadAllocator.Reset();
                owner->terrainDlssSdrReadList.Reset();
            }
            else owner->uncertain=true;
        }
        if(dlssPassed) owner->terrainDlssTimeline=nullptr;
#endif
    }
    if(includeSkyTerrainPresent && dlssPassed)
    {
        if(includeSkyTerrainVegetationPresent &&
           !releaseNativeTerrainSkyTreeLayers(mNativeTerrainSkyTreeLayers,5000))
        {
            LL_WARNS("Firedodo")
                << "NativeSkyTerrainVegetationDLSSPresentOnce retained uncertain vegetation-layer ownership."
                << LL_ENDL;
            dlssPassed=false;
        }
    }
    if(includeSkyTerrainPresent && dlssPassed)
    {
        delete stagedSky;
        mNativeTerrainSkyScene=nullptr;
        mNativeTerrainSkyPresentationArmed=false;
        mNativeTerrainSkyPresentationIncludesTree=false;
        mNativeTerrainSkyPresentationIncludesGrass=false;
        mNativeTerrainSkyPresentationIncludesWater=false;
    }
    passed=passed && dlssPassed;
    LL_INFOS("Firedodo") << (includeSkyTerrainGrassPresent?
        "NativeSkyTerrainTreeGrassDLSSPresentOnce ":
        (includeSkyTerrainTreePresent?
        "NativeSkyTerrainTreeDLSSPresentOnce ":
        (includeSkyTerrainPresent?"NativeSkyTerrainDLSSPresentOnce ":
        (includeDlssPresent?"NativeTerrainDLSSPresentOnce ":
        (includeDlssSdr?"NativeTerrainDLSSSdrOnce ":
        (includeDlss?"NativeTerrainDLSSOnce ":
        (includeResolve?"NativeTerrainResolveOnce ":
        (includeComposition?"NativeTerrainComposeOnce ":
        (includeSpotLights?"NativeTerrainSpotLightsOnce ":
        (includePointLights?"NativeTerrainPointLightsOnce ":
        (includeAmbientOcclusion?"NativeTerrainSSAOOnce ":
        "NativeTerrainShadowOnce "))))))))))) << (passed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " treeLayers=" << (includeSkyTerrainTreePresent?stagedTreeCount:0)
        << " treeRelighting={layers=" << treeLightingStats.size()
        << ",finite=" << treeLightingFinite << ",nonzeroPixels="
        << treeLightingNonzeroPixels << "}"
        << " simpleLayers=" << stagedSimpleCount
        << " alphaMaskLayers=" << stagedAlphaMaskCount
        << " pbrMeshLayers=" << stagedPbrMeshCount
        << " legacyMaterialLayers=" << (stagedLegacyMaterialCount-stagedBumpCount)
        << " bumpLayers=" << stagedBumpCount
        << " avatarLayers=" << stagedAvatarCount
        << " impostorLayers=" << stagedImpostorCount << " impostorDraws=" << stagedImpostorDraws
        << " impostorDepthDraws=" << stagedImpostorDepthDraws
        << " avatarBodyDraws=" << stagedAvatarBodyDraws
        << " avatarRigidDraws=" << stagedAvatarRigidDraws
        << " avatarClothDraws=" << stagedAvatarClothDraws
        << " avatarAlphaDraws=" << (owner->avatarAlpha?owner->avatarAlpha->avatarDrawCount():0)
        << " avatarAlphaHairDraws=" << owner->avatarAlphaHairDraws
        << " avatarAlphaLashDraws=" << owner->avatarAlphaLashDraws
        << " avatarAlphaSkirtDraws=" << owner->avatarAlphaSkirtDraws
        << " avatarAlphaDepthOnlyDraws=" << owner->avatarAlphaDepthOnlyDraws
        << " avatarAlphaRgbOnlyDraws=" << owner->avatarAlphaRgbOnlyDraws
        << " opaqueSimpleDiffuseLayers=" << owner->opaqueSimpleDiffuseLayers
        << " opaqueSimpleDiffuseDraws=" << owner->opaqueSimpleDiffuseDraws
        << " opaqueRiggedSimpleDiffuseDraws=" << owner->opaqueRiggedSimpleDiffuseDraws
        << " opaqueSimpleDiffuseMaskDraws=" << owner->opaqueSimpleDiffuseMaskDraws
        << " opaqueSimpleDiffuseSpatialLayers=" << owner->opaqueSimpleDiffuseSpatialLayers
        << " grassLayers=" << (includeSkyTerrainGrassPresent?stagedGrassCount:0)
        << " grassRelighting={layers=" << grassLightingStats.size()
        << ",finite=" << grassLightingFinite << ",nonzeroPixels="
        << grassLightingNonzeroPixels << "}"
        << " sunShadow={present=" << includeSunShadow << ",range=" << shadowMinimum << ','
        << shadowMaximum << ",hash=0x" << std::hex << shadowHash << std::dec
        << ",owned=" << includeSunShadow << ",verticalFlip=" << includeSunShadow << "}"
        << " ambientOcclusion={requested=" << includeAmbientOcclusion
        << ",native=" << useNativeAmbientOcclusion << ",imported=" << includeImportedAmbientOcclusion
        << ",importedRange=" << aoMinimum << ',' << aoMaximum
        << ",importedHash=0x" << std::hex << aoHash << std::dec
        << ",verticalFlip=" << includeImportedAmbientOcclusion << "}"
        << " pointLights={requested=" << includePointLights << ",present="
        << applyPointLights << ",count="
        << (applyPointLights?pointLights->lights.size():0) << ",owned="
        << applyPointLights << "}"
        << " spotLights={requested=" << includeSpotLights << ",present="
        << applySpotLights << ",count="
        << (applySpotLights?spotLights->lights.size():0) << ",owned="
        << applySpotLights << ",assetCount=" << (applySpotLights?spotLights->projectorCount():0)
        << ",shadowSlots=" << (applySpotLights && spotLights->usesShadowSlot(0)) << ','
        << (applySpotLights && spotLights->usesShadowSlot(1)) << ",projectorResource="
        << (applySpotLights?spotLights->projectorAt(0).resource:0) << ",projectorRevision="
        << (applySpotLights?spotLights->projectorAt(0).revision:0) << ",projectorMips="
        << (applySpotLights?spotLights->projectorAt(0).mips.size():0)
        << ",shadowChannel=" << (applySpotLights?spotLights->bindingAt(0).shadowChannel:-1)
        << ",shadowFade=" << (applySpotLights?
            spotLights->lights.front().projectorParameters[3]:-1.f) << "}"
        << " projectorShadow={present=" << includeSpotShadow << ",range="
        << spotShadowMinimum << ',' << spotShadowMaximum << ",hash=0x" << std::hex
        << spotShadowHash << std::dec << ",owned=" << includeImportedSpotShadow
        << ",native=" << useNativeProjectorShadow << ",imported=" << includeImportedSpotShadow
        << ",verticalFlip=" << includeImportedSpotShadow << "}"
        << " lightingStats={nonzeroPixels=" << lightingStats.nonzeroPixels
        << ",finite=" << lightingStats.finite << ",range=" << lightingStats.minimum
        << ',' << lightingStats.maximum << ",hash=0x" << std::hex << lightingStats.hash
        << std::dec << "} composition={present=" << includeComposition
        << ",foreground=" << composedForeground << ",background=" << composedBackground
        << ",mismatched=" << composedMismatch << ",colorHash=0x" << std::hex
        << composedColorStats.hash << ",depthHash=0x" << composedDepthStats.hash << std::dec
        << "} resolve={present=" << includeResolve << ",exact=" << resolvePassed
        << ",colorHash=0x" << std::hex << resolvedColorStats.hash << std::dec
        << "} dlss={present=" << includeDlss << ",quality=quality,output="
        << terrainDlssOutput.width << 'x' << terrainDlssOutput.height
        << ",finite=" << terrainDlssStats.finite << ",nonzeroPixels="
        << terrainDlssStats.nonzeroPixels << ",colorHash=0x" << std::hex
        << terrainDlssStats.hash << std::dec << ",hr=0x" << std::hex
        << static_cast<unsigned>(terrainDlssHr) << std::dec
        << ",sceneCoverage=0x" << std::hex << terrainDlssCoverage << std::dec
        << "} sdr={present=" << includeDlssSdr << ",output="
        << terrainDlssSdrOutput.width << 'x' << terrainDlssSdrOutput.height << ",pixels="
        << terrainDlssSdrStats.pixels << ",finite=" << terrainDlssSdrStats.finite
        << ",hash=0x" << std::hex << terrainDlssSdrStats.hash << std::dec
        << ",mismatchedChannels=" << terrainDlssSdrParity.mismatchedChannels
        << ",maxError=" << terrainDlssSdrParity.maximumError
        << ",dxgiPresent=" << includeDlssPresent << ",presentHr=0x" << std::hex
        << static_cast<unsigned>(terrainDlssPresentHr) << std::dec
        << "} path=scene-owned-terrain-gbuffer,owned-live-r32-sun-shadow,"
        << (useNativeAmbientOcclusion?"native-merged-depth-normal-ssao-gtao-two-blur-direct-srv,":
            includeImportedAmbientOcclusion?"owned-live-r32-ssao,":"no-ssao,")
        << (applyPointLights?"owned-live-diffuse-point-lights,":"no-local-lights,")
        << (applySpotLights?(includeSpotShadow?
            "owned-live-sampled-shadowed-projector-light,":
            "owned-live-sampled-projector-light,"):"no-spot-lights,")
        << "diagnostic-atmospheric-legacy-lighting,no-probes,"
        << (includeComposition?"owned-native-terrain-color-depth-compose,":
            "no-compose,")
        << (includeResolve?"reference-scene-resolve,final-color-compose,":"no-resolve,")
        << (includeSkyTerrainGrassPresent?
            "captured-typed-sky-scene,legacy-sky-decode-before-linear-geometry,same-frame-shadow-ssao-local-relit-ordered-terrain-tree-grass-layers,Sky|Terrain|Opaque|Alpha,public-d3d12-dlss-quality,private-final-color,":
            (includeSkyTerrainTreePresent?
            "captured-typed-sky-scene,legacy-sky-decode-before-linear-geometry,same-frame-shadow-ssao-local-relit-ordered-terrain-tree-layers,Sky|Terrain|Opaque|Alpha,public-d3d12-dlss-quality,private-final-color,":
            (includeSkyTerrainPresent?
            "captured-typed-sky-scene,legacy-sky-decode-before-linear-terrain,Sky|Terrain,public-d3d12-dlss-quality,private-final-color,":
            (includeDlss?"terrain-only-scene,public-d3d12-dlss-quality,private-final-color,":
            "no-dlss,"))))
        << (includeDlssSdr?"native-sdr-presentation-consumer,private-rgba8,cpu-tone-map-oracle,":
            "no-sdr,")
        << (includeDlssPresent?"isolated-dxgi-present,":"no-present,")
        << "no-replacement" << LL_ENDL;
    return passed;
}

bool FiredodoRenderBridge::runNativeSkyBodyDiagnostic(
    const firedodo_native::SkyBodyFrameSnapshot& frame,bool paired)
{
    const auto input=frame.drawInput();
    if(!input.valid() || !initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* owners=static_cast<NativeSkyBodyDiagnosticSet*>(mNativeSkyBodyDiagnostic);
    if(!owners)
    {
        owners=new NativeSkyBodyDiagnosticSet();
        mNativeSkyBodyDiagnostic=owners;
    }
    const unsigned slot=static_cast<unsigned>(input.state.kind);
    if(slot>=owners->owners.size()) return false;
    auto* owner=owners->owners[slot].get();
    if(owner && owner->paired && owner->frame!=input.state.identity.frame)
    {
        owner->paired=false;
        owner->snapshot={};
    }
    if(owner && owner->paired) return false;
    if(owner && owner->uncertain) return false;
    if(owner && owner->submitted)
    {
        const HRESULT prior=owner->renderer.ready();
        if(prior==E_PENDING) return false;
        if(FAILED(prior)) { owner->uncertain=owner->renderer.poisoned(); return false; }
        owner->submitted=false;
    }
    if(owner && owner->consumerSubmitted)
    {
        if(!owner->consumer || !owner->scene || !owner->sceneFenceIdentity) return false;
        const HRESULT prior=owner->consumer->ready();
        if(prior==E_PENDING) return false;
        if(FAILED(prior) || FAILED(owner->scene->retire(owner->sceneFenceIdentity,
            owner->consumer->submitted()))) return false;
        owner->consumerSubmitted=false;
    }
    if(!owner)
    {
        auto candidate=std::make_unique<NativeSkyBodyDiagnosticOwner>();
        firedodo_native::SkyBodyPipelineConfig config;
        config.kind=input.state.kind;
        config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
        config.emissive=true; config.blend=true; config.depth=true; config.writeDepth=true;
        config.preserveEmissiveAlpha=true;
        std::string diagnostics;
        const HRESULT created=candidate->renderer.create(device,queue,config,input,&diagnostics);
        if(FAILED(created))
        {
            LL_WARNS("Firedodo") << "NativeSkyBodyDeferredOnce creation failed kind="
                << (input.state.kind==firedodo_native::SkyBodyKind::Sun?"sun":"moon")
                << " hr=0x" << std::hex << created << std::dec
                << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        candidate->kind=input.state.kind;
        owners->owners[slot]=std::move(candidate);
        owner=owners->owners[slot].get();
    }

    owner->snapshot={}; owner->emissiveReadback={}; owner->composedReadback={};
    owner->consumer.reset(); owner->scene.reset(); owner->sceneFenceIdentity=0;
    HRESULT hr=owner->renderer.record(input);
    ID3D12Resource* planes[4]={};
    if(SUCCEEDED(hr))
    {
        for(unsigned n=0;n<4;++n) planes[n]=owner->renderer.output(n);
        hr=owner->snapshot.create(device,planes,4);
    }
    if(SUCCEEDED(hr)) hr=owner->snapshot.record(owner->renderer.readbackCommands(),planes,4);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeSkyBodyDeferredOnce recording failed hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        owners->owners[slot].reset(); return false;
    }
    owner->frame=input.state.identity.frame; owner->revision=input.state.identity.revision;
    owner->width=input.state.viewport.width; owner->height=input.state.viewport.height;
    hr=owner->renderer.submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeSkyBodyDeferredOnce submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true;
    hr=owner->renderer.wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeSkyBodyDeferredOnce producer did not retire; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;

    if(paired)
    {
        owner->paired=true;
        LL_INFOS("Firedodo") << "NativeSkyBodyDeferredOnce READY kind="
            << (owner->kind==firedodo_native::SkyBodyKind::Sun?"sun":"moon")
            << " frame=" << owner->frame << " revision=" << owner->revision
            << " extent=" << owner->width << 'x' << owner->height
            << " path=owned-body-input,d3d12-production-alpha-mrt,owned-output-snapshot,full-sky-pair"
            << LL_ENDL;
        return true;
    }

    owner->consumer=std::make_unique<firedodo_native::CloudCommandContext>();
    owner->scene=std::make_unique<firedodo_native::CloudSceneFrame>();
    hr=owner->consumer->create(device,queue);
    if(SUCCEEDED(hr)) hr=owner->consumer->begin();
    const firedodo_native::Config sceneConfig{{owner->width,owner->height},{owner->width,owner->height}};
    owner->sceneFenceIdentity=reinterpret_cast<firedodo_native::Id>(owner->consumer->fence());
    if(SUCCEEDED(hr)) hr=owner->scene->create(device,sceneConfig,
        reinterpret_cast<firedodo_native::Id>(owner->scene.get()),owner->sceneFenceIdentity);
    const firedodo_native::Frame sceneFrame{owner->frame,0,firedodo_native::Reset::FirstFrame};
    firedodo_native::SpecialSceneInput special(sceneFrame,{owner->width,owner->height});
    const auto sourceKind=owner->kind==firedodo_native::SkyBodyKind::Sun?
        firedodo_native::SpecialSourceKind::SkySun:firedodo_native::SpecialSourceKind::SkyMoon;
    if(SUCCEEDED(hr) && (!special.add(sourceKind,owner->snapshot,owner->frame,
        {owner->width,owner->height}) || !special.valid())) hr=E_INVALIDARG;
    if(SUCCEEDED(hr)) hr=owner->scene->record(owner->consumer->list(),special);
    if(SUCCEEDED(hr)) hr=owner->emissiveReadback.create(device,owner->snapshot.resource(3),
        owner->width,owner->height);
    if(SUCCEEDED(hr)) hr=owner->emissiveReadback.record(owner->consumer->list(),owner->snapshot.resource(3));
    if(SUCCEEDED(hr)) hr=owner->composedReadback.create(device,owner->scene->finalColor(),
        owner->width,owner->height);
    if(SUCCEEDED(hr)) hr=owner->composedReadback.record(owner->consumer->list(),owner->scene->finalColor());
    if(SUCCEEDED(hr)) hr=owner->scene->seal(owner->consumer->recordingValue());
    if(SUCCEEDED(hr)) hr=owner->consumer->submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->consumer && owner->consumer->poisoned();
        LL_WARNS("Firedodo") << "NativeSkyBodyDeferredOnce composition submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->consumerSubmitted=true;
    hr=owner->consumer->wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->consumer->poisoned();
        LL_WARNS("Firedodo") << "NativeSkyBodyDeferredOnce composition did not retire; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    hr=owner->scene->retire(owner->sceneFenceIdentity,owner->consumer->submitted());
    if(FAILED(hr)) return false;
    owner->consumerSubmitted=false;
    firedodo_native::CloudReadbackStats emissiveStats,composedStats;
    const HRESULT emissiveInspected=owner->emissiveReadback.inspect(emissiveStats);
    const HRESULT composedInspected=owner->composedReadback.inspect(composedStats);
    const std::uint64_t expected=static_cast<std::uint64_t>(owner->width)*owner->height;
    const bool passed=SUCCEEDED(emissiveInspected) && SUCCEEDED(composedInspected) &&
        emissiveStats.pixels==expected && emissiveStats.finite && emissiveStats.nonzeroPixels!=0 &&
        composedStats.pixels==emissiveStats.pixels && composedStats.finite &&
        composedStats.nonzeroPixels==emissiveStats.nonzeroPixels &&
        composedStats.minimum==emissiveStats.minimum && composedStats.maximum==emissiveStats.maximum &&
        composedStats.hash==emissiveStats.hash;
    LL_INFOS("Firedodo") << "NativeSkyBodyDeferredOnce " << (passed?"PASS":"FAIL")
        << " kind=" << (owner->kind==firedodo_native::SkyBodyKind::Sun?"sun":"moon")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " currentMips=" << frame.current.mips.size()
        << " nextMips=" << (frame.next?frame.next->mips.size():0)
        << " emissive={pixels=" << emissiveStats.pixels << ",nonzeroPixels=" << emissiveStats.nonzeroPixels
        << ",finite=" << emissiveStats.finite << ",range=" << emissiveStats.minimum << ',' << emissiveStats.maximum
        << ",hash=0x" << std::hex << emissiveStats.hash << std::dec << '}'
        << " hdrScene={pixels=" << composedStats.pixels << ",nonzeroPixels=" << composedStats.nonzeroPixels
        << ",finite=" << composedStats.finite << ",range=" << composedStats.minimum << ',' << composedStats.maximum
        << ",hash=0x" << std::hex << composedStats.hash << std::dec << '}'
        << " textureUploads=" << owner->renderer.textureUploads()
        << " geometryUploads=" << owner->renderer.geometryUploads()
        << " targetGenerations=" << owner->renderer.targetGenerations()
        << " path=owned-body-input,d3d12-production-alpha-mrt,owned-output-snapshot,"
        << "typed-body-input,native-hdr-emissive-compose,scene-resolve-compose,no-present"
        << LL_ENDL;
    return passed;
}

bool FiredodoRenderBridge::runNativeSkyStarDiagnostic(
    const firedodo_native::SkyStarFrameSnapshot& frame,bool deferred,bool paired)
{
    const auto input=frame.drawInput();
    if(!input.valid() || (paired && !deferred) || !initD3D12Backend() ||
        !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* owner=static_cast<NativeSkyStarDiagnosticOwner*>(mNativeSkyStarDiagnostic);
    if(owner && owner->paired)
    {
        LL_WARNS("Firedodo") << "NativeSkyFull rejected while a prior star snapshot remains unconsumed."
            << LL_ENDL;
        return false;
    }
    if(owner && owner->deferred!=deferred)
    {
        if(!releaseNativeSkyStarDiagnostic(5000)) return false;
        owner=nullptr;
    }
    if(owner && owner->uncertain) return false;
    if(owner && owner->submitted)
    {
        const HRESULT prior=owner->renderer.ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << "NativeSkyStarOnce deferred while the prior submission remains in flight."
                << LL_ENDL;
            return false;
        }
        if(FAILED(prior)) { owner->uncertain=owner->renderer.poisoned(); return false; }
        owner->submitted=false;
    }
    if(owner && owner->consumerSubmitted)
    {
        if(!owner->consumer || !owner->scene || !owner->sceneFenceIdentity) return false;
        const HRESULT prior=owner->consumer->ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << "NativeSkyStarDeferredOnce deferred while the prior scene submission remains in flight."
                << LL_ENDL;
            return false;
        }
        if(FAILED(prior) || FAILED(owner->scene->retire(owner->sceneFenceIdentity,
            owner->consumer->submitted()))) return false;
        owner->consumerSubmitted=false;
    }
    if(!owner)
    {
        auto candidate=std::make_unique<NativeSkyStarDiagnosticOwner>();
        firedodo_native::SkyStarPipelineConfig config;
        if(deferred)
        {
            config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
            config.emissive=true; config.blend=true; config.additive=true;
            config.depth=true; config.writeDepth=false;
            config.preserveEmissiveAlpha=true;
        }
        else
        {
            config.layout=firedodo_native::CloudTargetLayout::FloatDiagnostic;
            config.colorOnly=true; config.blend=false; config.depth=false;
        }
        std::string diagnostics;
        const HRESULT created=candidate->renderer.create(device,queue,config,frame.bloom,&diagnostics);
        if(FAILED(created))
        {
            LL_WARNS("Firedodo") << (deferred?"NativeSkyStarDeferredOnce":"NativeSkyStarOnce")
                << " creation failed hr=0x" << std::hex
                << created << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        candidate->deferred=deferred;
        owner=candidate.release(); mNativeSkyStarDiagnostic=owner;
    }

    owner->readback={}; owner->snapshot={}; owner->emissiveReadback={}; owner->composedReadback={};
    owner->consumer.reset(); owner->scene.reset(); owner->sceneFenceIdentity=0;
    HRESULT hr=owner->renderer.record(input);
    if(deferred)
    {
        ID3D12Resource* planes[4]={};
        if(SUCCEEDED(hr))
        {
            for(unsigned n=0;n<4;++n) planes[n]=owner->renderer.output(n);
            hr=owner->snapshot.create(device,planes,4);
        }
        if(SUCCEEDED(hr)) hr=owner->snapshot.record(owner->renderer.readbackCommands(),planes,4);
    }
    else
    {
        if(SUCCEEDED(hr)) hr=owner->readback.create(device,owner->renderer.output(0),
            input.state.viewport.width,input.state.viewport.height);
        if(SUCCEEDED(hr)) hr=owner->readback.record(owner->renderer.readbackCommands(),owner->renderer.output(0));
    }
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << (deferred?"NativeSkyStarDeferredOnce":"NativeSkyStarOnce")
            << " recording failed hr=0x" << std::hex
            << hr << std::dec << LL_ENDL;
        delete owner; mNativeSkyStarDiagnostic=nullptr; return false;
    }
    owner->frame=input.state.identity.frame; owner->revision=input.state.identity.revision;
    owner->width=input.state.viewport.width; owner->height=input.state.viewport.height;
    hr=owner->renderer.submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << (deferred?"NativeSkyStarDeferredOnce":"NativeSkyStarOnce")
            << " submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true;
    hr=owner->renderer.wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << (deferred?"NativeSkyStarDeferredOnce":"NativeSkyStarOnce")
            << " did not retire within the bounded wait; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;
    if(paired)
    {
        owner->paired=true;
        LL_INFOS("Firedodo") << "NativeSkyFull STAR_READY frame=" << owner->frame
            << " revision=" << owner->revision << " extent=" << owner->width << 'x' << owner->height
            << " vertices=" << frame.geometry.vertices().size() << " bloomMips=" << frame.bloom.mips.size()
            << " textureUploads=" << owner->renderer.textureUploads()
            << " geometryUploads=" << owner->renderer.geometryUploads()
            << " targetGenerations=" << owner->renderer.targetGenerations()
            << " path=owned-star-input,d3d12-production-alpha-add-mrt,owned-output-snapshot,"
            << "await-same-frame-cloud,no-present" << LL_ENDL;
        return true;
    }
    if(deferred)
    {
        owner->consumer=std::make_unique<firedodo_native::CloudCommandContext>();
        owner->scene=std::make_unique<firedodo_native::CloudSceneFrame>();
        hr=owner->consumer->create(device,queue);
        if(SUCCEEDED(hr)) hr=owner->consumer->begin();
        const firedodo_native::Config sceneConfig{{owner->width,owner->height},{owner->width,owner->height}};
        owner->sceneFenceIdentity=reinterpret_cast<firedodo_native::Id>(owner->consumer->fence());
        if(SUCCEEDED(hr)) hr=owner->scene->create(device,sceneConfig,
            reinterpret_cast<firedodo_native::Id>(owner->scene.get()),owner->sceneFenceIdentity);
        const firedodo_native::Frame sceneFrame{owner->frame,0,firedodo_native::Reset::FirstFrame};
        firedodo_native::SpecialSceneInput special(sceneFrame,{owner->width,owner->height});
        if(SUCCEEDED(hr) && (!special.add(firedodo_native::SpecialSourceKind::SkyStar,
            owner->snapshot,owner->frame,{owner->width,owner->height}) || !special.valid())) hr=E_INVALIDARG;
        if(SUCCEEDED(hr)) hr=owner->scene->record(owner->consumer->list(),special);
        if(SUCCEEDED(hr)) hr=owner->emissiveReadback.create(device,owner->snapshot.resource(3),
            owner->width,owner->height);
        if(SUCCEEDED(hr)) hr=owner->emissiveReadback.record(owner->consumer->list(),owner->snapshot.resource(3));
        if(SUCCEEDED(hr)) hr=owner->composedReadback.create(device,owner->scene->finalColor(),
            owner->width,owner->height);
        if(SUCCEEDED(hr)) hr=owner->composedReadback.record(owner->consumer->list(),owner->scene->finalColor());
        if(SUCCEEDED(hr)) hr=owner->scene->seal(owner->consumer->recordingValue());
        if(SUCCEEDED(hr)) hr=owner->consumer->submit();
        if(FAILED(hr))
        {
            owner->uncertain=owner->consumer && owner->consumer->poisoned();
            LL_WARNS("Firedodo") << "NativeSkyStarDeferredOnce scene composition submission failed; ownership retained hr=0x"
                << std::hex << hr << std::dec << LL_ENDL;
            return false;
        }
        owner->consumerSubmitted=true;
        hr=owner->consumer->wait(5000);
        if(FAILED(hr))
        {
            owner->uncertain=owner->consumer->poisoned();
            LL_WARNS("Firedodo") << "NativeSkyStarDeferredOnce scene composition did not retire within the bounded wait; ownership retained hr=0x"
                << std::hex << hr << std::dec << LL_ENDL;
            return false;
        }
        hr=owner->scene->retire(owner->sceneFenceIdentity,owner->consumer->submitted());
        if(FAILED(hr))
        {
            LL_WARNS("Firedodo") << "NativeSkyStarDeferredOnce scene retirement failed hr=0x" << std::hex
                << hr << std::dec << LL_ENDL;
            return false;
        }
        owner->consumerSubmitted=false;
        firedodo_native::CloudReadbackStats emissiveStats,composedStats;
        const HRESULT emissiveInspected=owner->emissiveReadback.inspect(emissiveStats);
        const HRESULT composedInspected=owner->composedReadback.inspect(composedStats);
        const std::uint64_t expected=static_cast<std::uint64_t>(owner->width)*owner->height;
        const bool passed=SUCCEEDED(emissiveInspected) && SUCCEEDED(composedInspected) &&
            emissiveStats.pixels==expected && emissiveStats.finite && emissiveStats.nonzeroPixels!=0 &&
            composedStats.pixels==emissiveStats.pixels && composedStats.finite &&
            composedStats.nonzeroPixels==emissiveStats.nonzeroPixels &&
            composedStats.minimum==emissiveStats.minimum && composedStats.maximum==emissiveStats.maximum &&
            composedStats.hash==emissiveStats.hash;
        LL_INFOS("Firedodo") << "NativeSkyStarDeferredOnce " << (passed?"PASS":"FAIL")
            << " frame=" << owner->frame << " revision=" << owner->revision
            << " extent=" << owner->width << 'x' << owner->height
            << " vertices=" << frame.geometry.vertices().size() << " bloomMips=" << frame.bloom.mips.size()
            << " emissive={pixels=" << emissiveStats.pixels << ",nonzeroPixels=" << emissiveStats.nonzeroPixels
            << ",finite=" << emissiveStats.finite << ",range=" << emissiveStats.minimum << ',' << emissiveStats.maximum
            << ",hash=0x" << std::hex << emissiveStats.hash << std::dec << '}'
            << " hdrScene={pixels=" << composedStats.pixels << ",nonzeroPixels=" << composedStats.nonzeroPixels
            << ",finite=" << composedStats.finite << ",range=" << composedStats.minimum << ',' << composedStats.maximum
            << ",hash=0x" << std::hex << composedStats.hash << std::dec << '}'
            << " textureUploads=" << owner->renderer.textureUploads()
            << " geometryUploads=" << owner->renderer.geometryUploads()
            << " targetGenerations=" << owner->renderer.targetGenerations()
            << " path=owned-star-input,d3d12-production-alpha-add-mrt,owned-output-snapshot,"
            << "typed-sky-star-input,native-hdr-emissive-compose,frame-ring-scene-resolve-compose,ordered-submit,no-present"
            << LL_ENDL;
        return passed;
    }
    firedodo_native::CloudReadbackStats stats;
    const HRESULT inspected=owner->readback.inspect(stats);
    const std::uint64_t expected=static_cast<std::uint64_t>(owner->width)*owner->height;
    const bool passed=SUCCEEDED(inspected) && stats.pixels==expected && stats.finite &&
        stats.nonzeroPixels!=0;
    LL_INFOS("Firedodo") << "NativeSkyStarOnce " << (passed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " vertices=" << frame.geometry.vertices().size()
        << " bloomMips=" << frame.bloom.mips.size()
        << " pixels=" << stats.pixels << " nonzeroPixels=" << stats.nonzeroPixels
        << " finite=" << stats.finite << " range=" << stats.minimum << ',' << stats.maximum
        << " hash=0x" << std::hex << stats.hash << std::dec
        << " textureUploads=" << owner->renderer.textureUploads()
        << " geometryUploads=" << owner->renderer.geometryUploads()
        << " targetGenerations=" << owner->renderer.targetGenerations()
        << " path=owned-star-input,d3d12-float-diagnostic,persistent-owner,private-readback,no-present"
        << LL_ENDL;
    return passed;
}

bool FiredodoRenderBridge::runNativeSkyHazeDiagnostic(
    const firedodo_native::SkyHazeFrameSnapshot& frame,bool paired)
{
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* owner=static_cast<NativeSkyHazeDiagnosticOwner*>(mNativeSkyHazeDiagnostic);
    if(owner && owner->uncertain) return false;
    if(owner && owner->paired)
    {
        LL_WARNS("Firedodo") << "NativeSkyCloudPair rejected while a prior haze snapshot remains unconsumed." << LL_ENDL;
        return false;
    }
    if(owner && owner->submitted)
    {
        const HRESULT prior=owner->renderer.ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << "NativeSkyHazeOnce deferred while the prior submission remains in flight." << LL_ENDL;
            return false;
        }
        if(FAILED(prior)) { owner->uncertain=owner->renderer.poisoned(); return false; }
        owner->submitted=false;
    }
    if(owner && owner->consumerSubmitted)
    {
        if(!owner->consumer || !owner->scene || !owner->sceneFenceIdentity) return false;
        const HRESULT prior=owner->consumer->ready();
        if(prior==E_PENDING)
        {
            LL_WARNS("Firedodo") << "NativeSkyHazeOnce deferred while the prior scene submission remains in flight." << LL_ENDL;
            return false;
        }
        if(FAILED(prior) || FAILED(owner->scene->retire(owner->sceneFenceIdentity,
            owner->consumer->submitted()))) return false;
        owner->consumerSubmitted=false;
    }
    if(!owner)
    {
        auto candidate=std::make_unique<NativeSkyHazeDiagnosticOwner>();
        firedodo_native::SkyHazePipelineConfig config;
        config.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
        config.emissive=true; config.depth=true; config.writeDepth=false; config.blend=false;
        config.preserveEmissiveAlpha=true;
        std::string diagnostics;
        const HRESULT created=candidate->renderer.create(device,queue,config,
            frame.rainbow,frame.halo,&diagnostics);
        if(FAILED(created))
        {
            LL_WARNS("Firedodo") << "NativeSkyHazeOnce creation failed hr=0x" << std::hex
                << created << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
            return false;
        }
        owner=candidate.release(); mNativeSkyHazeDiagnostic=owner;
    }
    owner->snapshot={}; owner->emissiveReadback={}; owner->composedReadback={};
    owner->consumer.reset(); owner->scene.reset(); owner->sceneFenceIdentity=0;
    HRESULT hr=owner->renderer.record(frame.view,frame.rainbow,frame.halo,frame.dome,frame.uniforms);
    ID3D12Resource* hazePlanes[4]={};
    if(SUCCEEDED(hr))
    {
        for(unsigned n=0;n<4;++n) hazePlanes[n]=owner->renderer.output(n);
        hr=owner->snapshot.create(device,hazePlanes,4);
    }
    if(SUCCEEDED(hr)) hr=owner->snapshot.record(owner->renderer.readbackCommands(),hazePlanes,4);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeSkyHazeOnce recording failed hr=0x" << std::hex
            << hr << std::dec << LL_ENDL;
        delete owner; mNativeSkyHazeDiagnostic=nullptr; return false;
    }
    owner->frame=frame.frame; owner->revision=frame.geometryRevision;
    owner->width=frame.view.width; owner->height=frame.view.height+frame.view.topPadding;
    hr=owner->renderer.submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeSkyHazeOnce submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=true;
    hr=owner->renderer.wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->renderer.poisoned();
        LL_WARNS("Firedodo") << "NativeSkyHazeOnce did not retire within the bounded wait; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->submitted=false;

    if(paired)
    {
        owner->paired=true;
        LL_INFOS("Firedodo") << "NativeSkyCloudPair HAZE_READY frame=" << owner->frame
            << " revision=" << owner->revision << " extent=" << owner->width << 'x' << owner->height
            << " textureUploads=" << owner->renderer.textureUploads()
            << " geometryUploads=" << owner->renderer.geometryUploads()
            << " targetGenerations=" << owner->renderer.targetGenerations()
            << " path=owned-haze-input,d3d12-production-mrt,owned-output-snapshot,await-same-frame-cloud,no-present"
            << LL_ENDL;
        return true;
    }

    owner->consumer=std::make_unique<firedodo_native::CloudCommandContext>();
    owner->scene=std::make_unique<firedodo_native::CloudSceneFrame>();
    hr=owner->consumer->create(device,queue);
    if(SUCCEEDED(hr)) hr=owner->consumer->begin();
    const firedodo_native::Config sceneConfig{{owner->width,owner->height},{owner->width,owner->height}};
    owner->sceneFenceIdentity=reinterpret_cast<firedodo_native::Id>(owner->consumer->fence());
    if(SUCCEEDED(hr)) hr=owner->scene->create(device,sceneConfig,
        reinterpret_cast<firedodo_native::Id>(owner->scene.get()),owner->sceneFenceIdentity);
    const firedodo_native::Frame sceneFrame{owner->frame,0,firedodo_native::Reset::FirstFrame};
    if(SUCCEEDED(hr)) hr=owner->scene->record(owner->consumer->list(),owner->snapshot,sceneFrame);
    if(SUCCEEDED(hr)) hr=owner->emissiveReadback.create(device,owner->snapshot.resource(3),
        owner->width,owner->height);
    if(SUCCEEDED(hr)) hr=owner->emissiveReadback.record(owner->consumer->list(),owner->snapshot.resource(3));
    if(SUCCEEDED(hr)) hr=owner->composedReadback.create(device,owner->scene->finalColor(),
        owner->width,owner->height);
    if(SUCCEEDED(hr)) hr=owner->composedReadback.record(owner->consumer->list(),owner->scene->finalColor());
    if(SUCCEEDED(hr)) hr=owner->scene->seal(owner->consumer->recordingValue());
    if(SUCCEEDED(hr)) hr=owner->consumer->submit();
    if(FAILED(hr))
    {
        owner->uncertain=owner->consumer && owner->consumer->poisoned();
        LL_WARNS("Firedodo") << "NativeSkyHazeOnce scene composition submission failed; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->consumerSubmitted=true;
    hr=owner->consumer->wait(5000);
    if(FAILED(hr))
    {
        owner->uncertain=owner->consumer->poisoned();
        LL_WARNS("Firedodo") << "NativeSkyHazeOnce scene composition did not retire within the bounded wait; ownership retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    hr=owner->scene->retire(owner->sceneFenceIdentity,owner->consumer->submitted());
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeSkyHazeOnce scene retirement failed hr=0x" << std::hex
            << hr << std::dec << LL_ENDL;
        return false;
    }
    owner->consumerSubmitted=false;
    firedodo_native::CloudReadbackStats emissiveStats,composedStats;
    const HRESULT emissiveInspected=owner->emissiveReadback.inspect(emissiveStats);
    const HRESULT composedInspected=owner->composedReadback.inspect(composedStats);
    const std::uint64_t expected=static_cast<std::uint64_t>(owner->width)*owner->height;
    const bool passed=SUCCEEDED(emissiveInspected) && SUCCEEDED(composedInspected) &&
        emissiveStats.pixels==expected && emissiveStats.finite && emissiveStats.nonzeroPixels!=0 &&
        composedStats.pixels==emissiveStats.pixels && composedStats.finite &&
        composedStats.nonzeroPixels==emissiveStats.nonzeroPixels &&
        composedStats.minimum==emissiveStats.minimum && composedStats.maximum==emissiveStats.maximum &&
        composedStats.hash==emissiveStats.hash;
    LL_INFOS("Firedodo") << "NativeSkyHazeOnce " << (passed?"PASS":"FAIL")
        << " frame=" << owner->frame << " revision=" << owner->revision
        << " extent=" << owner->width << 'x' << owner->height
        << " emissive={pixels=" << emissiveStats.pixels << ",nonzeroPixels=" << emissiveStats.nonzeroPixels
        << ",finite=" << emissiveStats.finite << ",range=" << emissiveStats.minimum << ',' << emissiveStats.maximum
        << ",hash=0x" << std::hex << emissiveStats.hash << std::dec << '}'
        << " hdrScene={pixels=" << composedStats.pixels << ",nonzeroPixels=" << composedStats.nonzeroPixels
        << ",finite=" << composedStats.finite << ",range=" << composedStats.minimum << ',' << composedStats.maximum
        << ",hash=0x" << std::hex << composedStats.hash << std::dec << '}'
        << " textureUploads=" << owner->renderer.textureUploads()
        << " geometryUploads=" << owner->renderer.geometryUploads()
        << " targetGenerations=" << owner->renderer.targetGenerations()
        << " path=owned-haze-input,d3d12-production-mrt,owned-output-snapshot,later-d3d12-consumer,"
        << "native-hdr-emissive-compose,frame-ring-scene-resolve-compose,ordered-submit,no-present" << LL_ENDL;
    return passed;
}

bool FiredodoRenderBridge::releaseNativeCloudDiagnostic(U32 timeoutMs)
{
    auto* owner=static_cast<NativeCloudDiagnosticOwner*>(mNativeCloudDiagnostic);
    if(!owner) return true;
    if(owner->uncertain) return false; // execution/signal outcome was uncertain
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    const ULONGLONG deadline=GetTickCount64()+timeoutMs;
    std::size_t pendingCount=0;
    const auto ordered=orderedNativeCloudPending(*owner,pendingCount);
    for(std::size_t index=0;index<pendingCount;++index)
    {
        auto& pending=*ordered[index];
        if(!pending.producerReleased)
        {
            const ULONGLONG now=GetTickCount64();
            const DWORD remaining=now>=deadline ? 0 : static_cast<DWORD>(deadline-now);
            if(FAILED(owner->scheduler.wait(pending.ticket,remaining)) ||
               FAILED(owner->scheduler.release(pending.ticket))) return false;
            pending.producerReleased=true;
        }
        if(pending.snapshotReady && !pending.consumerSubmitted)
        {
            const HRESULT submitted=submitNativeCloudConsumer(*owner,pending,device,queue);
            if(FAILED(submitted))
            {
                if(pending.consumer && pending.consumer->poisoned()) { owner->uncertain=true; return false; }
                if(pending.scene && pending.scene->poisoned()) { owner->uncertain=true; return false; }
                if(owner->sceneQueue && owner->sceneQueue->poisoned()) { owner->uncertain=true; return false; }
                logNativeCloudCompletion(*owner,pending); pending={}; continue;
            }
        }
        if(pending.consumerSubmitted)
        {
            const ULONGLONG now=GetTickCount64();
            const DWORD remaining=now>=deadline ? 0 : static_cast<DWORD>(deadline-now);
            const HRESULT consumed=pending.sceneQueued ?
                owner->sceneQueue->wait(pending.sceneSubmission,remaining) : pending.consumer->wait(remaining);
            if(FAILED(consumed)) return false;
        }
        logNativeCloudCompletion(*owner,pending); pending={};
    }
    delete owner; mNativeCloudDiagnostic=nullptr; return true;
}

void FiredodoRenderBridge::pollNativeCloudDiagnostic()
{
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    auto* presentation=static_cast<NativeSkyDxgiPresentationOwner*>(
        mNativeNGXSkyPresentation);
    if(presentation)
    {
        presentation->pumpMessages();
        if(!presentation->alive())
        {
            delete presentation;
            mNativeNGXSkyPresentation=nullptr;
        }
    }
#endif
    auto* owner=static_cast<NativeCloudDiagnosticOwner*>(mNativeCloudDiagnostic);
    if(!owner || owner->uncertain) return;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    std::size_t pendingCount=0;
    const auto ordered=orderedNativeCloudPending(*owner,pendingCount);
    for(std::size_t index=0;index<pendingCount;++index)
    {
        auto& pending=*ordered[index];
        if(!pending.producerReleased)
        {
            const HRESULT ready=owner->scheduler.ready(pending.ticket);
            if(ready==E_PENDING) continue;
            if(FAILED(ready) || FAILED(owner->scheduler.release(pending.ticket)))
            {
                owner->uncertain=true;
                LL_WARNS("Firedodo") << "NativeCloud diagnostic retirement failed; ownership retained." << LL_ENDL;
                return;
            }
            pending.producerReleased=true;
        }
        if(pending.snapshotReady && !pending.consumerSubmitted)
        {
            const HRESULT submitted=submitNativeCloudConsumer(*owner,pending,device,queue);
            if(submitted==E_PENDING) continue;
            if(FAILED(submitted))
            {
                if(pending.consumer && pending.consumer->poisoned())
                {
                    owner->uncertain=true;
                    LL_WARNS("Firedodo") << "NativeCloud later consumer submission failed; ownership retained hr=0x"
                        << std::hex << submitted << std::dec << LL_ENDL;
                    return;
                }
                if(pending.scene && pending.scene->poisoned())
                {
                    owner->uncertain=true;
                    LL_WARNS("Firedodo") << "NativeCloud scene recording failed closed; ownership retained hr=0x"
                        << std::hex << submitted << std::dec << LL_ENDL;
                    return;
                }
                if(owner->sceneQueue && owner->sceneQueue->poisoned())
                {
                    owner->uncertain=true;
                    LL_WARNS("Firedodo") << "NativeCloud scene queue failed closed; ownership retained hr=0x"
                        << std::hex << submitted << std::dec << LL_ENDL;
                    return;
                }
                logNativeCloudCompletion(*owner,pending); pending={};
            }
            continue;
        }
        if(!pending.consumerSubmitted) { logNativeCloudCompletion(*owner,pending); pending={}; continue; }
        const HRESULT ready=pending.sceneQueued ? owner->sceneQueue->ready(pending.sceneSubmission) :
            pending.consumer->ready();
        if(ready==E_PENDING) continue;
        if(FAILED(ready))
        {
            owner->uncertain=true;
            LL_WARNS("Firedodo") << "NativeCloud later consumer retirement failed; ownership retained." << LL_ENDL;
            return;
        }
        logNativeCloudCompletion(*owner,pending); pending={};
    }
}

bool FiredodoRenderBridge::armNativeTerrainSkyPresentation(bool includeTree,bool includeGrass,bool includeWater)
{
    if(mNativeTerrainSkyTreeLayers &&
       !releaseNativeTerrainSkyTreeLayers(mNativeTerrainSkyTreeLayers,5000))
    {
        LL_WARNS("Firedodo")
            << "NativeSkyTerrainVegetationDLSSPresentOnce rejected: prior vegetation-layer ownership remains uncertain."
            << LL_ENDL;
        return false;
    }
    if(mNativeTerrainSkyPresentationArmed || mNativeTerrainSkyScene)
    {
        LL_WARNS("Firedodo")
            << "NativeSkyTerrainDLSSPresentOnce rejected: prior coordinated ownership remains pending."
            << LL_ENDL;
        return false;
    }
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    // A new coordinated capture replaces a frozen, GPU-retired preview before
    // scene work. Other publishers must establish retirement explicitly;
    // active or uncertain capture ownership remains guarded above.
    auto* prior=static_cast<NativeSkyDxgiPresentationOwner*>(mNativeNGXSkyPresentation);
    if(prior)
    {
        prior->pumpMessages();
        if(!prior->gpuRetired)
        {
            LL_WARNS("Firedodo")
                << "NativeSkyTerrainDLSSPresentOnce rejected: prior preview GPU retirement is not confirmed."
                << LL_ENDL;
            return false;
        }
        delete prior;
        mNativeNGXSkyPresentation=nullptr;
        LL_INFOS("Firedodo")
            << "NativeSkyTerrainDLSSPresentOnce retired prior preview for a new capture."
            << LL_ENDL;
    }
#endif
    mNativeImpostorMainCapture.reset();
    mNativeImpostorMainCaptureFinishedFrame=0;
    mNativeTerrainSkyPresentationArmed=true;
    mNativeTerrainSkyCancellationNotified=false;
    mNativeTerrainSkyPresentationIncludesTree=includeTree;
    mNativeTerrainSkyPresentationIncludesGrass=includeGrass;
    mNativeTerrainSkyPresentationIncludesWater=includeWater;
    mNativeTerrainSkyRelightingComplete=false;
    LL_INFOS("Firedodo")
        << (includeWater?"NativeSkyTerrainTreeGrassWaterDLSSPresentOnce ":
            (includeGrass?"NativeSkyTerrainTreeGrassDLSSPresentOnce ":
            (includeTree?"NativeSkyTerrainTreeDLSSPresentOnce ":
            "NativeSkyTerrainDLSSPresentOnce ")))
        << "armed path=same-frame-full-sky,lit-terrain,"
        << (includeTree?"lit-classic-tree,ordered-geometry-layers,":"")
        << (includeGrass?"lit-classic-grass,ordered-geometry-layers,":"")
        << (includeWater?"lit-static-rigged-simple,lit-static-rigged-alpha-mask,lit-static-rigged-pbr-mesh,lit-static-rigged-legacy-materials,lit-native-water,ordered-geometry-layers,":"")
        << "legacy-sky-decode-before-linear-geometry,isolated-dxgi-present"
        << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationPending() const
{
    return mNativeTerrainSkyPresentationArmed;
}

bool FiredodoRenderBridge::isD3D12NativePoolCollectionNeeded() const
{
    static U32 sBurstFramesRemaining = 0;
    static LLCachedControl<bool> native_ngx_session_once(gSavedSettings,
        "RenderExperimentalD3D12NativeNGXSessionOnce", false);
    static LLCachedControl<bool> native_dlss_once(gSavedSettings,
        "RenderExperimentalD3D12NativeDLSSOnce", false);
    static LLCachedControl<bool> native_dlss_burst_once(gSavedSettings,
        "RenderExperimentalD3D12NativeDLSSBurstOnce", false);
    static LLCachedControl<bool> native_inventory_once(gSavedSettings,
        "RenderExperimentalD3D12NativeInventoryOnce", false);
    static LLCachedControl<bool> native_cloud_once(gSavedSettings,
        "RenderExperimentalD3D12NativeCloudOnce", false);
    static LLCachedControl<bool> native_cloud_burst_once(gSavedSettings,
        "RenderExperimentalD3D12NativeCloudBurstOnce", false);
    static LLCachedControl<bool> native_cloud_deferred_once(gSavedSettings,
        "RenderExperimentalD3D12NativeCloudDeferredOnce", false);
    static LLCachedControl<bool> native_cloud_scene_burst_once(gSavedSettings,
        "RenderExperimentalD3D12NativeCloudSceneBurstOnce", false);
    static LLCachedControl<bool> native_sky_haze_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyHazeOnce", false);
    static LLCachedControl<bool> native_sky_star_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyStarOnce", false);
    static LLCachedControl<bool> native_sky_star_deferred_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyStarDeferredOnce", false);
    static LLCachedControl<bool> native_sky_full_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyFullOnce", false);
    static LLCachedControl<bool> native_sky_dlss_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyDLSSOnce", false);
    static LLCachedControl<bool> native_sky_dlss_burst_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyDLSSBurstOnce", false);
    static LLCachedControl<bool> native_sky_dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyDLSSPresentOnce", false);
    static LLCachedControl<bool> native_sky_reference_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyReferencePresentOnce", false);
    static LLCachedControl<bool> sky_gl_oracle_capture_once(gSavedSettings,
        "RenderExperimentalD3D12SkyGLOracleCaptureOnce", false);
    static LLCachedControl<bool> native_sky_dlss_present_burst_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyDLSSPresentBurstOnce", false);
    static LLCachedControl<bool> native_sky_dlss_present_sequence_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyDLSSPresentSequenceOnce", false);
    static LLCachedControl<bool> native_sky_terrain_dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainDLSSPresentOnce", false);
    static LLCachedControl<bool> native_sky_terrain_tree_dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainTreeDLSSPresentOnce", false);
    static LLCachedControl<bool> native_sky_terrain_tree_grass_dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainTreeGrassDLSSPresentOnce", false);
    static LLCachedControl<bool> native_sky_terrain_tree_grass_water_dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce", false);
    static LLCachedControl<bool> native_sky_terrain_vegetation_water_dlss_present_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyTerrainVegetationWaterDLSSPresentOnce", false);
    static LLCachedControl<bool> native_terrain_tree_scene_once(gSavedSettings,
        "RenderExperimentalD3D12NativeTerrainTreeSceneOnce", false);
    static LLCachedControl<bool> native_sky_body_capture_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyBodyCaptureOnce", false);
    static LLCachedControl<bool> native_sky_body_deferred_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyBodyDeferredOnce", false);
    static LLCachedControl<bool> native_sky_cloud_pair_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyCloudPairOnce", false);
    static LLCachedControl<bool> native_sky_cloud_pair_burst_once(gSavedSettings,
        "RenderExperimentalD3D12NativeSkyCloudPairBurstOnce", false);

    if (native_ngx_session_once || native_dlss_once || native_dlss_burst_once ||
        native_inventory_once || native_cloud_once || native_cloud_burst_once ||
        native_cloud_deferred_once || native_cloud_scene_burst_once ||
        native_sky_haze_once || native_sky_star_once || native_sky_star_deferred_once ||
        native_sky_full_once || native_sky_dlss_once || native_sky_dlss_burst_once ||
        native_sky_dlss_present_once || native_sky_reference_present_once ||
        sky_gl_oracle_capture_once || native_sky_dlss_present_burst_once ||
        native_sky_dlss_present_sequence_once || native_sky_terrain_dlss_present_once ||
        native_sky_terrain_tree_dlss_present_once || native_sky_terrain_tree_grass_dlss_present_once ||
        native_sky_terrain_tree_grass_water_dlss_present_once ||
        native_sky_terrain_vegetation_water_dlss_present_once ||
        native_terrain_tree_scene_once || native_sky_body_capture_once ||
        native_sky_body_deferred_once || native_sky_cloud_pair_once ||
        native_sky_cloud_pair_burst_once)
    {
        sBurstFramesRemaining = 64;
        return true;
    }
    if (sBurstFramesRemaining > 0)
    {
        --sBurstFramesRemaining;
        return true;
    }
    return mNativeTerrainSkyPresentationArmed || mNativeTerrainTreeSceneArmed ||
           mNativeCloudDiagnostic != nullptr || mNativeRegressionSuite != nullptr ||
           mNativeImpostorSelfSceneRequest != nullptr || mNativeImpostorWorldPreparation != nullptr ||
           mLiveSceneReplacementActive || mLiveGBuffer != nullptr;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesTree() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesTree;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesGrass() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesGrass;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesAvatar() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesWater;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesSimple() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesWater;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesAlphaMask() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesWater;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesAlphaBlend() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesWater;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesFullbrightShiny() const
{
    return nativeTerrainSkyPresentationIncludesAlphaBlend();
}

bool FiredodoRenderBridge::stageNativeFullbrightShinyDiagnostic(
    const firedodo_native::FullbrightShinySnapshot& snapshot,
    const firedodo_native::GrassFrameView& view)
{
    using namespace firedodo_native;
    if(!nativeTerrainSkyPresentationIncludesFullbrightShiny() || !snapshot.ready() ||
       !view.valid(snapshot.geometry().draws().size()))
        return false;
    bool weighted=false;
    for(const auto& draw:snapshot.geometry().draws())
    {
        if(weighted && !draw.skinned) return false;
        weighted=weighted || draw.skinned;
    }
    const auto frame=snapshot.identity().frame;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || owner->uncertain || owner->opaqueFullbrightShiny || owner->frame!=frame ||
       owner->width!=view.width || owner->height!=view.height ||
       !nativeTerrainSkyPresentationMatches(frame,view.width,view.height)) return false;
    // Reuse only same-frame owned ordinary probe inputs. No SSR is evaluated by
    // the stock gloss=0, tc=0 fullbright-shiny branch; hero/mirror is excluded.
    const auto* nativeDefaults=owner->nativeOpaquePublication?&owner->nativeOpaqueInputs:nullptr;
    if(nativeDefaults && !nativeTerrainSkyDefaultProbeInputsAvailable(frame)) return false;
    auto& pbrLighting=nativeDefaults?owner->nativeOpaquePbrLighting:owner->pbrLighting;
#if !LL_WINDOWS
    if(!nativeDefaults && !pbrLighting.validFor(frame) && !captureNativePbrLighting(frame,pbrLighting)) return false;
#else
    if(!nativeDefaults && !pbrLighting.validFor(frame)) return false;
#endif
    const auto probeLevel=static_cast<std::uint32_t>(llclamp(LLPipeline::sReflectionProbeLevel,0,3));
#if !LL_WINDOWS
    if(pbrLighting.probesEnabled && probeLevel>0 && !owner->nativeSceneProbesRequested &&
       (!owner->simpleSpatialProbes.validFor(frame) || owner->simpleSpatialProbes.probeLevel()!=probeLevel) &&
       !captureNativeAlphaProbes(frame,probeLevel,pbrLighting,owner->simpleSpatialProbes)) return false;
    if(pbrLighting.probesEnabled && probeLevel>0 && !owner->nativeSceneProbesRequested &&
       (!owner->pbrSpatialProbes.validFor(frame) || owner->pbrSpatialProbes.ambient().probeLevel()!=probeLevel) &&
       !captureNativePbrProbes(frame,pbrLighting,owner->simpleSpatialProbes,owner->pbrSpatialProbes)) return false;
#else
    if(pbrLighting.probesEnabled && probeLevel>0 && !owner->nativeSceneProbesRequested &&
       (!owner->simpleSpatialProbes.validFor(frame) || owner->simpleSpatialProbes.probeLevel()!=probeLevel ||
        !owner->pbrSpatialProbes.validFor(frame) || owner->pbrSpatialProbes.ambient().probeLevel()!=probeLevel)) return false;
#endif
    auto recorder=std::make_unique<FullbrightShinySceneRecorder>();
    std::string diagnostics;
    std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes;
    if(owner->nativeSceneProbesRequested)
    {
        ordinaryProbes=nativeSceneProbeResources(*owner,static_cast<ID3D12Device*>(mD3D12Device),
            static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch,diagnostics,true);
        if(!ordinaryProbes)return false;
    }
    const HRESULT created=recorder->create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
        snapshot,view,&diagnostics,&pbrLighting,
        pbrLighting.probesEnabled && probeLevel>0 && !ordinaryProbes?&owner->pbrSpatialProbes:nullptr,
        ordinaryProbes?nullptr:nativeDefaults,{},nullptr,ordinaryProbes);
    if(SUCCEEDED(created) && nativeDefaults && (!recorder->nativeDefaultProbes() || recorder->defaultProbeUploadCount()!=0))
        return false;
    if(FAILED(created))
    {
        LL_WARNS("Firedodo") << "NativeFullbrightShinyOnce FAIL frame=" << frame
            << " hr=0x" << std::hex << created << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    LL_INFOS("Firedodo") << "NativeFullbrightShinyOnce STAGED frame=" << frame
        << " extent=" << view.width << 'x' << view.height << " draws=" << recorder->drawCount()
        << " riggedDraws=" << recorder->riggedCount() << " reflectionDraws=" << recorder->reflectionDrawCount()
        << " spatialDraws=" << recorder->spatialReflectionDrawCount() << " probeLevel=" << probeLevel
        << " influences=" << recorder->spatialProbeInfluenceCount()
        << " localRadianceCubes=" << recorder->spatialLocalRadianceCubeCount()
        << " class2CpuSky=" << pbrLighting.class2CpuSky
        << " nativeDefaults=" << recorder->nativeDefaultProbes() << " defaultProbeUploads=" << recorder->defaultProbeUploadCount()
        << " ssrDraws=0 path=owned-forward-opaque,mip0-env,before-glow-haze-water" << LL_ENDL;
    owner->opaqueFullbrightShiny=std::move(recorder);
    return true;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesPostBump() const
{
    return nativeTerrainSkyPresentationIncludesAlphaBlend();
}

bool FiredodoRenderBridge::stageNativePostBumpDiagnostic(
    const firedodo_native::PostBumpSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view)
{
    using namespace firedodo_native;
    if(!nativeTerrainSkyPresentationIncludesPostBump() || !snapshot.ready() ||
       !view.valid(snapshot.draws().size())) return false;
    const auto frame=snapshot.identity().frame;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || owner->uncertain || owner->opaquePostBump || owner->frame!=frame ||
       owner->width!=view.width || owner->height!=view.height ||
       !nativeTerrainSkyPresentationMatches(frame,view.width,view.height)) return false;
    bool weighted=false;
    for(const auto& draw:snapshot.draws())
    {
        if(weighted && !draw.skinned) return false;
        weighted=weighted || draw.skinned;
    }
    auto recorder=std::make_unique<PostBumpSceneRecorder>();
    std::string diagnostics;
    const HRESULT created=recorder->create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
        snapshot,view,&diagnostics);
    if(FAILED(created))
    {
        LL_WARNS("Firedodo") << "NativePostBumpOnce FAIL frame=" << frame
            << " hr=0x" << std::hex << created << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    LL_INFOS("Firedodo") << "NativePostBumpOnce STAGED frame=" << frame
        << " extent=" << view.width << 'x' << view.height << " draws=" << recorder->drawCount()
        << " riggedDraws=" << recorder->riggedCount()
        << " polygonOffsetDraws=" << recorder->polygonOffsetDrawCount()
        << " path=owned-forward-emboss,dual-uv-alpha,multiply-destination,d24-calibrated-bias"
        << " order=static-shiny,static-emboss,rigged-shiny,rigged-emboss" << LL_ENDL;
    owner->opaquePostBump=std::move(recorder);
    return true;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesFullbright() const
{
    return nativeTerrainSkyPresentationIncludesAlphaBlend();
}

bool FiredodoRenderBridge::stageNativeFullbrightDiagnostic(
    const firedodo_native::FullbrightSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view,bool alphaMask)
{
    using namespace firedodo_native;
    if(!nativeTerrainSkyPresentationIncludesFullbright() || !snapshot.ready() ||
       !view.valid(snapshot.draws().size())) return false;
    const auto frame=snapshot.identity().frame;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || owner->uncertain || owner->frame!=frame ||
       owner->width!=view.width || owner->height!=view.height ||
       !nativeTerrainSkyPresentationMatches(frame,view.width,view.height)) return false;
    auto& destination=alphaMask?owner->opaqueFullbrightMask:owner->opaqueFullbright;
    if(destination) return false;
    bool weighted=false;
    for(std::size_t at=0;at<snapshot.draws().size();++at)
    {
        const auto& draw=snapshot.draws()[at];
        if(snapshot.states()[at].alphaMask!=alphaMask || (weighted && !draw.skinned)) return false;
        weighted=weighted || draw.skinned;
    }
    auto recorder=std::make_unique<FullbrightSceneRecorder>();
    std::string diagnostics;
    const HRESULT created=recorder->create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
        snapshot,view,&diagnostics);
    if(FAILED(created))
    {
        LL_WARNS("Firedodo") << "NativeFullbrightOnce FAIL frame=" << frame
            << " alphaMask=" << alphaMask << " hr=0x" << std::hex << created << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    LL_INFOS("Firedodo") << "NativeFullbrightOnce STAGED frame=" << frame
        << " alphaMask=" << alphaMask << " extent=" << view.width << 'x' << view.height
        << " draws=" << recorder->drawCount() << " riggedDraws=" << recorder->riggedCount()
        << " maskDraws=" << recorder->maskCount()
        << " path=owned-forward-fullbright,raw-alpha-tint-srgb,no-probes,no-lighting"
        << " order=" << (alphaMask?"after-bump-before-glow":"before-bump") << LL_ENDL;
    destination=std::move(recorder);
    return true;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesAvatarAlpha() const
{
    return nativeTerrainSkyPresentationIncludesAvatar();
}

bool FiredodoRenderBridge::stageNativeAvatarAlphaDiagnostic(
    const firedodo_native::AlphaBlendSnapshot& snapshot,const firedodo_native::GrassFrameView& view,
    const firedodo_native::TerrainLightingParameters* lighting,
    const firedodo_native::AlphaBlendAtmosphereParameters* atmosphere,
    std::size_t hairDraws,std::size_t lashDraws,std::size_t skirtDraws)
{
    using namespace firedodo_native;
    if(!nativeTerrainSkyPresentationIncludesAvatarAlpha() || !snapshot.ready() ||
       !view.valid(snapshot.states().size()) || !lighting || !lighting->valid() || !atmosphere || !atmosphere->valid()) return false;
    const auto frame=snapshot.identity().frame;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || owner->uncertain || owner->avatarAlpha || owner->frame!=frame ||
       owner->width!=view.width || owner->height!=view.height || !mNativeTerrainSkyRelightingComplete ||
       !nativeTerrainSkyPresentationMatches(frame,view.width,view.height) ||
       hairDraws>snapshot.states().size() || lashDraws>snapshot.states().size()-hairDraws ||
       skirtDraws!=snapshot.states().size()-hairDraws-lashDraws) return false;
    for(const auto& state:snapshot.states()) if(!state.avatarSkin.enabled || !state.hasLocalLights) return false;
    const auto* nativeDefaults=owner->nativeOpaquePublication?&owner->nativeOpaqueInputs:nullptr;
    if(nativeDefaults && !nativeTerrainSkyDefaultProbeInputsAvailable(frame)) return false;
    auto& pbrLighting=nativeDefaults?owner->nativeOpaquePbrLighting:owner->pbrLighting;
#if !LL_WINDOWS
    if(!nativeDefaults && !pbrLighting.validFor(frame) && !captureNativePbrLighting(frame,pbrLighting)) return false;
#else
    if(!nativeDefaults && !pbrLighting.validFor(frame)) return false;
#endif
    const auto level=static_cast<std::uint32_t>(llclamp(LLPipeline::sReflectionProbeLevel,0,3));
    const bool spatial=lighting->classicMode<.5f && pbrLighting.probesEnabled && level>0;
#if !LL_WINDOWS
    if(spatial && !owner->nativeSceneProbesRequested && (!owner->simpleSpatialProbes.validFor(frame) || owner->simpleSpatialProbes.probeLevel()!=level) &&
       !captureNativeAlphaProbes(frame,level,pbrLighting,owner->simpleSpatialProbes)) return false;
#else
    if(spatial && !owner->nativeSceneProbesRequested && (!owner->simpleSpatialProbes.validFor(frame) || owner->simpleSpatialProbes.probeLevel()!=level))
        return false;
#endif
    auto recorder=std::make_unique<AlphaBlendSceneRecorder>(); std::string diagnostic;
    std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes;
    if(owner->nativeSceneProbesRequested)
    {
        ordinaryProbes=nativeSceneProbeResources(*owner,static_cast<ID3D12Device*>(mD3D12Device),
            static_cast<ID3D12CommandQueue*>(mD3D12Queue),mNativeImpostorBackendEpoch,diagnostic,true);
        if(!ordinaryProbes)return false;
    }
    const HRESULT hr=recorder->create(reinterpret_cast<ID3D12Device*>(mD3D12Device),snapshot,view,*lighting,
        &diagnostic,atmosphere,&pbrLighting,owner->directionalShadows.get(),spatial && !ordinaryProbes?&owner->simpleSpatialProbes:nullptr,
        AlphaBlendTargetScope::MainScene,false,nullptr,nullptr,nullptr,false,ordinaryProbes?nullptr:nativeDefaults,nullptr,ordinaryProbes);
    if(FAILED(hr)) {
        LL_WARNS("Firedodo") << "NativeAvatarAlphaOnce FAIL frame=" << frame << " hr=0x" << std::hex << hr << std::dec
            << " diagnostics=" << diagnostic << LL_ENDL; return false;
    }
    if(recorder->avatarDrawCount()!=snapshot.states().size() ||
        (nativeDefaults && (!recorder->nativeDefaultProbes() || recorder->defaultProbeUploadCount()))) return false;
    if(recorder->nativeDefaultProbes())++owner->nativeAlphaProbeConsumers;
    owner->avatarAlphaHairDraws=hairDraws; owner->avatarAlphaLashDraws=lashDraws; owner->avatarAlphaSkirtDraws=skirtDraws;
    for(const auto& state:snapshot.states()) {
        owner->avatarAlphaDepthOnlyDraws+=state.colorWriteMask==0;
        owner->avatarAlphaRgbOnlyDraws+=state.colorWriteMask==7;
    }
    LL_INFOS("Firedodo") << "NativeAvatarAlphaOnce STAGED frame=" << frame << " draws=" << recorder->avatarDrawCount()
        << " hairDraws=" << hairDraws << " lashDraws=" << lashDraws << " skirtDraws=" << skirtDraws
        << " depthOnlyDraws=" << owner->avatarAlphaDepthOnlyDraws << " rgbOnlyDraws=" << owner->avatarAlphaRgbOnlyDraws
        << " spatial=" << (recorder->simpleSpatialIrradianceDrawCount()>0) << " directionalShadows=" << recorder->directionalShadowsEnabled()
        << " nativeDefaults=" << recorder->nativeDefaultProbes() << " defaultProbeUploads=" << recorder->defaultProbeUploadCount()
        << " path=owned-scalar45-gpu,raw-alpha,no-tint,no-cloth,no-water-clip"
        << " order=after-fullbright-mask,before-glow-and-water-haze" << LL_ENDL;
    owner->avatarAlpha=std::move(recorder); return true;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesOpaqueGlow() const
{
    return nativeTerrainSkyPresentationIncludesAlphaBlend() && LLPipeline::sRenderGlow;
}

bool FiredodoRenderBridge::runNativeOpaqueGlowSceneDiagnostic(
    const firedodo_native::GlowSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view,bool pbrPool)
{
    using namespace firedodo_native;
    if(!nativeTerrainSkyPresentationIncludesOpaqueGlow() || !snapshot.ready() ||
       !view.valid(snapshot.draws().size())) return false;
    const auto frame=snapshot.identity().frame;
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || owner->uncertain || owner->frame!=frame ||
       owner->width!=view.width || owner->height!=view.height ||
       !nativeTerrainSkyPresentationMatches(frame,view.width,view.height)) return false;
    for(const auto& state:snapshot.states()) if(state.pbr!=pbrPool) return false;
    auto recorder=std::make_unique<GlowSceneRecorder>();
    std::string diagnostics;
    const HRESULT created=recorder->create(reinterpret_cast<ID3D12Device*>(mD3D12Device),
        snapshot,view,&diagnostics);
    if(FAILED(created))
    {
        LL_WARNS("Firedodo") << "NativeOpaqueGlowOnce FAIL frame=" << frame
            << " pbrPool=" << pbrPool << " hr=0x" << std::hex << created << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    const auto count=recorder->drawCount(),rigged=recorder->riggedCount(),pbr=recorder->pbrCount();
    const std::vector<AlphaSceneRun> runs{{AlphaShaderFamily::Glow,0,count}};
    if(!owner->opaqueGlow) owner->opaqueGlow=std::make_unique<OrderedAlphaSceneRecording>();
    if(!owner->opaqueGlow->append(nullptr,nullptr,runs,nullptr,std::move(recorder))) return false;
    owner->opaqueGlowPbrDraws+=pbr; owner->opaqueGlowRiggedDraws+=rigged;
    LL_INFOS("Firedodo") << "NativeOpaqueGlowOnce STAGED frame=" << frame
        << " extent=" << view.width << 'x' << view.height << " pbrPool=" << pbrPool
        << " draws=" << count << " riggedDraws=" << rigged
        << " path=owned-static-rigged-glow,before-pre-water-alpha,actual-mask-blend-depth" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::runNativeAlphaBlendDiagnostic(
    const firedodo_native::AlphaBlendSnapshot& snapshot,
    const firedodo_native::GrassFrameView& view,
    const firedodo_native::TerrainLightingParameters* lighting,bool preWater,
    const firedodo_native::AlphaBlendAtmosphereParameters* atmosphere)
{
    firedodo_native::LegacyAlphaSnapshot legacy;
    std::vector<firedodo_native::AlphaSceneRun> runs;
    if(snapshot.ready()) runs.push_back({firedodo_native::AlphaShaderFamily::Simple,0,snapshot.geometry().draws().size()});
    return runNativeAlphaSceneDiagnostic(snapshot,view,legacy,view,runs,lighting,preWater,atmosphere,nullptr);
}

bool FiredodoRenderBridge::runNativeAlphaSceneDiagnostic(
    const firedodo_native::AlphaBlendSnapshot& simple,
    const firedodo_native::GrassFrameView& simpleView,
    const firedodo_native::LegacyAlphaSnapshot& legacy,
    const firedodo_native::GrassFrameView& legacyView,
    const std::vector<firedodo_native::AlphaSceneRun>& runs,
    const firedodo_native::TerrainLightingParameters* lighting,bool preWater,
    const firedodo_native::AlphaBlendAtmosphereParameters* atmosphere,
    const firedodo_native::LegacyAlphaLights* localLights,
    const firedodo_native::PbrAlphaSnapshot* pbr,
    const firedodo_native::GrassFrameView* pbrView,
    const firedodo_native::GlowSnapshot* glow,
    const firedodo_native::GrassFrameView* glowView)
{
    using namespace firedodo_native;
    if(!nativeTerrainSkyPresentationIncludesAlphaBlend()) return false;
    const bool hasPbr=pbr && pbr->ready();
    const bool hasGlow=glow && glow->ready();
    const bool hasSimpleLighting=simple.ready() && std::any_of(simple.states().begin(),simple.states().end(),
        [](const auto& state) { return !state.fullbright; });
    if(runs.empty()) return !simple.ready() && !legacy.ready() && !hasPbr && !hasGlow;
    if(hasPbr && !pbrView) return false;
    if(hasGlow && (!glowView || preWater)) return false;
    if(!simple.ready() && !legacy.ready() && !hasPbr && !hasGlow) return false;
    const auto frame=simple.ready()?simple.identity().frame:(legacy.ready()?legacy.identity().frame:
        (hasPbr?pbr->identity().frame:glow->identity().frame));
    const auto& view=simple.ready()?simpleView:(legacy.ready()?legacyView:(hasPbr?*pbrView:*glowView));
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || owner->uncertain || owner->frame!=frame ||
       owner->width!=view.width || owner->height!=view.height ||
       !mNativeTerrainSkyRelightingComplete ||
       !nativeTerrainSkyPresentationMatches(frame,view.width,view.height) ||
       !lighting || !lighting->valid()) return false;
    if((simple.ready() && (simple.identity().frame!=frame || simpleView.width!=view.width || simpleView.height!=view.height)) ||
       (legacy.ready() && (legacy.identity().frame!=frame || legacyView.width!=view.width || legacyView.height!=view.height)) ||
       (hasPbr && (pbr->identity().frame!=frame || pbrView->width!=view.width || pbrView->height!=view.height)) ||
       (hasGlow && (glow->identity().frame!=frame || glowView->width!=view.width || glowView->height!=view.height))) return false;
    auto& destination=preWater?owner->preWaterAlpha:owner->postWaterAlpha;
    std::unique_ptr<AlphaBlendSceneRecorder> simpleRecorder;
    std::unique_ptr<LegacyAlphaSceneRecorder> legacyRecorder;
    std::unique_ptr<PbrAlphaSceneRecorder> pbrRecorder;
    std::unique_ptr<GlowSceneRecorder> glowRecorder;
    std::string diagnostics; HRESULT created=S_OK;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    const auto* nativeDefaults=owner->nativeOpaquePublication?&owner->nativeOpaqueInputs:nullptr;
    if(nativeDefaults && !nativeTerrainSkyDefaultProbeInputsAvailable(frame)) return false;
    auto& pbrLighting=nativeDefaults?owner->nativeOpaquePbrLighting:owner->pbrLighting;
#if !LL_WINDOWS
    if((legacy.ready() || hasPbr || hasSimpleLighting) && !nativeDefaults && !pbrLighting.validFor(frame) &&
        !captureNativePbrLighting(frame,pbrLighting)) return false;
#else
    if((legacy.ready() || hasPbr || hasSimpleLighting) && !nativeDefaults && !pbrLighting.validFor(frame)) return false;
#endif
    const auto probeLevel=static_cast<std::uint32_t>(llclamp(LLPipeline::sReflectionProbeLevel,0,3));
    const bool needsSimpleSpatial=hasSimpleLighting && lighting->classicMode<.5f &&
        pbrLighting.probesEnabled && probeLevel>0 &&
        std::any_of(simple.states().begin(),simple.states().end(),
            [](const auto& state) { return !state.fullbright && !state.particle; });
    // PBR and legacy radiance use local probes in both classic and modern modes.
    const bool needsPbrSpatial=hasPbr && pbrLighting.probesEnabled && probeLevel>0;
    const bool needsLegacySpatial=legacy.ready() && pbrLighting.probesEnabled && probeLevel>0;
#if !LL_WINDOWS
    if((needsSimpleSpatial || needsPbrSpatial || needsLegacySpatial) && !owner->nativeSceneProbesRequested &&
       (!owner->simpleSpatialProbes.validFor(frame) || owner->simpleSpatialProbes.probeLevel()!=probeLevel) &&
       !captureNativeAlphaProbes(frame,probeLevel,pbrLighting,owner->simpleSpatialProbes)) return false;
    if((needsPbrSpatial || needsLegacySpatial) && !owner->nativeSceneProbesRequested &&
       (!owner->pbrSpatialProbes.validFor(frame) || owner->pbrSpatialProbes.ambient().probeLevel()!=probeLevel) &&
       !captureNativePbrProbes(frame,pbrLighting,owner->simpleSpatialProbes,owner->pbrSpatialProbes)) return false;
#else
    if((needsSimpleSpatial || needsPbrSpatial || needsLegacySpatial) && !owner->nativeSceneProbesRequested &&
       (!owner->simpleSpatialProbes.validFor(frame) || owner->simpleSpatialProbes.probeLevel()!=probeLevel)) return false;
    if((needsPbrSpatial || needsLegacySpatial) && !owner->nativeSceneProbesRequested &&
       (!owner->pbrSpatialProbes.validFor(frame) || owner->pbrSpatialProbes.ambient().probeLevel()!=probeLevel)) return false;
#endif
    if(simple.ready())
    {
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes;
        if(hasSimpleLighting && owner->nativeSceneProbesRequested)
        {
            ordinaryProbes=nativeSceneProbeResources(*owner,device,static_cast<ID3D12CommandQueue*>(mD3D12Queue),
                mNativeImpostorBackendEpoch,diagnostics,true);
            if(!ordinaryProbes)return false;
        }
        simpleRecorder=std::make_unique<AlphaBlendSceneRecorder>();
        created=simpleRecorder->create(device,simple,simpleView,*lighting,&diagnostics,atmosphere,
            hasSimpleLighting?&pbrLighting:nullptr,owner->directionalShadows.get(),
            needsSimpleSpatial && !ordinaryProbes?&owner->simpleSpatialProbes:nullptr,
            AlphaBlendTargetScope::MainScene,false,nullptr,nullptr,nullptr,false,
            hasSimpleLighting && !ordinaryProbes?nativeDefaults:nullptr,nullptr,ordinaryProbes);
    }
    if(SUCCEEDED(created) && legacy.ready())
    {
#if !LL_WINDOWS
        if(!pbrLighting.hasLegacyLightFunc() &&
           !captureNativeLegacyLightFunc(pbrLighting.legacyLightFunc)) return false;
#else
        if(!pbrLighting.hasLegacyLightFunc()) return false;
#endif
        legacyRecorder=std::make_unique<LegacyAlphaSceneRecorder>();
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes;
        if(owner->nativeSceneProbesRequested)
        {
            ordinaryProbes=nativeSceneProbeResources(*owner,device,static_cast<ID3D12CommandQueue*>(mD3D12Queue),
                mNativeImpostorBackendEpoch,diagnostics,true);
            if(!ordinaryProbes)return false;
        }
        created=legacyRecorder->create(device,legacy,legacyView,*lighting,&diagnostics,atmosphere,
            &pbrLighting,localLights,owner->directionalShadows.get(),
            owner->ssrInput.history?&owner->ssrInput:nullptr,
            needsLegacySpatial && !ordinaryProbes?&owner->pbrSpatialProbes:nullptr,
            ordinaryProbes?nullptr:nativeDefaults,ordinaryProbes);
    }
    if(SUCCEEDED(created) && hasPbr)
    {
        pbrRecorder=std::make_unique<PbrAlphaSceneRecorder>();
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes;
        if(owner->nativeSceneProbesRequested)
        {
            ordinaryProbes=nativeSceneProbeResources(*owner,device,static_cast<ID3D12CommandQueue*>(mD3D12Queue),
                mNativeImpostorBackendEpoch,diagnostics,true);
            if(!ordinaryProbes)return false;
        }
        created=pbrRecorder->create(device,*pbr,*pbrView,*lighting,&diagnostics,atmosphere,
            &pbrLighting,nullptr,owner->directionalShadows.get(),
            needsPbrSpatial && !ordinaryProbes?&owner->pbrSpatialProbes:nullptr,
            owner->ssrInput.history?&owner->ssrInput:nullptr,ordinaryProbes?nullptr:nativeDefaults,ordinaryProbes);
    }
    if(SUCCEEDED(created) && hasGlow)
    {
        glowRecorder=std::make_unique<GlowSceneRecorder>();
        created=glowRecorder->create(device,*glow,*glowView,&diagnostics);
    }
    if(FAILED(created))
    {
        LL_WARNS("Firedodo") << "NativeAlphaBlendOnce FAIL frame=" << frame
            << " preWater=" << preWater << " hr=0x" << std::hex << created << std::dec
            << " diagnostics=" << diagnostics << LL_ENDL;
        return false;
    }
    if(nativeDefaults)
    {
        if((simpleRecorder && simpleRecorder->defaultProbeUploadCount()) ||
            (legacyRecorder && legacyRecorder->defaultProbeUploadCount()) ||
            (pbrRecorder && pbrRecorder->defaultProbeUploadCount())) return false;
        owner->nativeAlphaProbeConsumers+=(simpleRecorder && simpleRecorder->nativeDefaultProbes())+
            (legacyRecorder && legacyRecorder->nativeDefaultProbes())+(pbrRecorder && pbrRecorder->nativeDefaultProbes());
    }
    LL_INFOS("Firedodo") << "NativeAlphaBlendOnce STAGED frame=" << frame
        << " preWater=" << preWater << " extent=" << view.width << 'x' << view.height
        << " simpleDraws=" << (simpleRecorder?simpleRecorder->drawCount():0)
        << " simpleRiggedDraws=" << (simpleRecorder?simpleRecorder->riggedCount():0)
        << " simpleLocalLightDraws=" << (simpleRecorder?simpleRecorder->simpleLocalLightDrawCount():0)
        << " simpleSpotLightDraws=" << (simpleRecorder?simpleRecorder->simpleSpotLightDrawCount():0)
        << " simpleActiveLocalLights=" << (simpleRecorder?simpleRecorder->simpleActiveLocalLightCount():0)
        << " riggedSimpleLocalLightDraws=" << (simpleRecorder?simpleRecorder->simpleRiggedLocalLightDrawCount():0)
        << " simpleDefaultIrradianceDraws=" << (simpleRecorder?simpleRecorder->simpleDefaultIrradianceDrawCount():0)
        << " riggedSimpleDefaultIrradianceDraws=" << (simpleRecorder?simpleRecorder->riggedSimpleDefaultIrradianceDrawCount():0)
        << " simpleSpatialIrradianceDraws=" << (simpleRecorder?simpleRecorder->simpleSpatialIrradianceDrawCount():0)
        << " riggedSimpleSpatialIrradianceDraws=" << (simpleRecorder?simpleRecorder->riggedSimpleSpatialIrradianceDrawCount():0)
        << " simpleDirectionalShadows=" << (simpleRecorder && simpleRecorder->directionalShadowsEnabled())
        << " simpleDirectionalShadowReceivers=" << (simpleRecorder?
            simpleRecorder->directionalShadowReceiverCount()-simpleRecorder->directionalShadowParticleCount():0)
        << " particleDirectionalShadowReceivers=" << (simpleRecorder?
            simpleRecorder->directionalShadowParticleCount():0)
        << " legacyDraws=" << (legacyRecorder?legacyRecorder->drawCount():0)
        << " legacyDirectionalShadows=" << (legacyRecorder && legacyRecorder->directionalShadowsEnabled())
        << " legacySSRNative=" << (legacyRecorder && legacyRecorder->ssrEnabled())
        << " legacySSRSourceFrame=" << (legacyRecorder?legacyRecorder->ssrHistoryFrame():0)
        << " legacySSRDraws=" << (legacyRecorder?legacyRecorder->ssrDrawCount():0)
        << " riggedLegacySSRDraws=" << (legacyRecorder?legacyRecorder->riggedSsrDrawCount():0)
        << " legacySpatialReflectionDraws=" << (legacyRecorder?legacyRecorder->spatialReflectionDrawCount():0)
        << " riggedLegacySpatialReflectionDraws=" << (legacyRecorder?legacyRecorder->riggedSpatialReflectionDrawCount():0)
        << " legacyProbeLevel=" << (legacyRecorder?legacyRecorder->spatialProbeLevel():0)
        << " legacyProbeInfluences=" << (legacyRecorder?legacyRecorder->spatialProbeInfluenceCount():0)
        << " legacyLocalRadianceCubes=" << (legacyRecorder?legacyRecorder->spatialLocalRadianceCubeCount():0)
        << " nativeSimpleDefaults=" << (simpleRecorder && simpleRecorder->nativeDefaultProbes())
        << " nativeLegacyDefaults=" << (legacyRecorder && legacyRecorder->nativeDefaultProbes())
        << " nativePbrDefaults=" << (pbrRecorder && pbrRecorder->nativeDefaultProbes())
        << " defaultProbeUploads=" << ((simpleRecorder?simpleRecorder->defaultProbeUploadCount():0)+
            (legacyRecorder?legacyRecorder->defaultProbeUploadCount():0)+(pbrRecorder?pbrRecorder->defaultProbeUploadCount():0))
        << " legacyProbeMode=" << (pbrLighting.class2CpuSky?"original-cpu-sky":
            (legacyRecorder && legacyRecorder->spatialProbesEnabled()?
            "owned-spatial-radiance-and-irradiance":"owned-default-probes"))
        << " pbrDraws=" << (pbrRecorder?pbrRecorder->drawCount():0)
        << " pbrSpatialReflectionDraws=" << (pbrRecorder?pbrRecorder->spatialReflectionDrawCount():0)
        << " riggedPbrSpatialReflectionDraws=" << (pbrRecorder?pbrRecorder->riggedSpatialReflectionDrawCount():0)
        << " pbrSSRNative=" << (pbrRecorder && pbrRecorder->ssrEnabled())
        << " pbrSSRSourceFrame=" << (pbrRecorder?pbrRecorder->ssrHistoryFrame():0)
        << " pbrSSRDraws=" << (pbrRecorder?pbrRecorder->ssrDrawCount():0)
        << " riggedPbrSSRDraws=" << (pbrRecorder?pbrRecorder->riggedSsrDrawCount():0)
        << " pbrDirectionalShadows=" << (pbrRecorder && pbrRecorder->directionalShadowsEnabled())
        << " glowDraws=" << (glowRecorder?glowRecorder->drawCount():0)
        << " sortedRuns=" << runs.size() << " fog=" << (atmosphere!=nullptr)
        << " path=owned-static-rigged-alpha,original-family-order,animated-uv,native-depth" << LL_ENDL;
    if(!destination) destination=std::make_unique<OrderedAlphaSceneRecording>();
    if(legacyRecorder && legacyRecorder->directionalShadowsEnabled())
        owner->legacyDirectionalShadowDraws+=legacyRecorder->drawCount();
    if(pbrRecorder && pbrRecorder->directionalShadowsEnabled())
        owner->pbrDirectionalShadowDraws+=pbrRecorder->drawCount();
    if(simpleRecorder && simpleRecorder->directionalShadowsEnabled())
    {
        const auto particles=simpleRecorder->directionalShadowParticleCount();
        owner->simpleDirectionalShadowDraws+=simpleRecorder->directionalShadowReceiverCount()-particles;
        owner->particleDirectionalShadowDraws+=particles;
    }
    const auto localDraws=simpleRecorder?simpleRecorder->simpleLocalLightDrawCount():0;
    const auto spotDraws=simpleRecorder?simpleRecorder->simpleSpotLightDrawCount():0;
    const auto activeLights=simpleRecorder?simpleRecorder->simpleActiveLocalLightCount():0;
    const auto riggedLocalDraws=simpleRecorder?simpleRecorder->simpleRiggedLocalLightDrawCount():0;
    const auto defaultIrradianceDraws=simpleRecorder?simpleRecorder->simpleDefaultIrradianceDrawCount():0;
    const auto riggedDefaultIrradianceDraws=simpleRecorder?simpleRecorder->riggedSimpleDefaultIrradianceDrawCount():0;
    const auto spatialIrradianceDraws=simpleRecorder?simpleRecorder->simpleSpatialIrradianceDrawCount():0;
    const auto riggedSpatialIrradianceDraws=simpleRecorder?simpleRecorder->riggedSimpleSpatialIrradianceDrawCount():0;
    const auto spatialPbrDraws=pbrRecorder?pbrRecorder->spatialReflectionDrawCount():0;
    const auto riggedSpatialPbrDraws=pbrRecorder?pbrRecorder->riggedSpatialReflectionDrawCount():0;
    const auto spatialLegacyDraws=legacyRecorder?legacyRecorder->spatialReflectionDrawCount():0;
    const auto riggedSpatialLegacyDraws=legacyRecorder?legacyRecorder->riggedSpatialReflectionDrawCount():0;
    const auto ssrLegacyDraws=legacyRecorder?legacyRecorder->ssrDrawCount():0;
    const auto riggedSsrLegacyDraws=legacyRecorder?legacyRecorder->riggedSsrDrawCount():0;
    const auto ssrPbrDraws=pbrRecorder?pbrRecorder->ssrDrawCount():0;
    const auto riggedSsrPbrDraws=pbrRecorder?pbrRecorder->riggedSsrDrawCount():0;
    if(!destination->append(std::move(simpleRecorder),std::move(legacyRecorder),runs,
        std::move(pbrRecorder),std::move(glowRecorder))) return false;
    owner->simpleLocalLightDraws+=localDraws; owner->simpleSpotLightDraws+=spotDraws;
    owner->simpleActiveLocalLights+=activeLights; owner->riggedSimpleLocalLightDraws+=riggedLocalDraws;
    owner->simpleDefaultIrradianceDraws+=defaultIrradianceDraws;
    owner->riggedSimpleDefaultIrradianceDraws+=riggedDefaultIrradianceDraws;
    owner->simpleSpatialIrradianceDraws+=spatialIrradianceDraws;
    owner->riggedSimpleSpatialIrradianceDraws+=riggedSpatialIrradianceDraws;
    owner->pbrSpatialReflectionDraws+=spatialPbrDraws;
    owner->riggedPbrSpatialReflectionDraws+=riggedSpatialPbrDraws;
    owner->pbrSsrDraws+=ssrPbrDraws; owner->riggedPbrSsrDraws+=riggedSsrPbrDraws;
    (preWater?owner->pbrSsrPreWaterDraws:owner->pbrSsrPostWaterDraws)+=ssrPbrDraws;
    owner->legacySpatialReflectionDraws+=spatialLegacyDraws;
    owner->riggedLegacySpatialReflectionDraws+=riggedSpatialLegacyDraws;
    (preWater?owner->legacySpatialPreWaterDraws:owner->legacySpatialPostWaterDraws)+=spatialLegacyDraws;
    owner->legacySsrDraws+=ssrLegacyDraws; owner->riggedLegacySsrDraws+=riggedSsrLegacyDraws;
    (preWater?owner->legacySsrPreWaterDraws:owner->legacySsrPostWaterDraws)+=ssrLegacyDraws;
    return true;
}

bool FiredodoRenderBridge::stageNativeTerrainSkyWater(void* waterResource)
{
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || !nativeTerrainSkyPresentationIncludesWater() ||
       !nativeTerrainSkyPresentationMatches(owner->frame,owner->width,owner->height)) return false;
    owner->stagedWater=reinterpret_cast<ID3D12Resource*>(waterResource);
    // Presentation follows the post-water alpha pool and all post-deferred work.
    return true;
}

bool FiredodoRenderBridge::stageNativeTerrainSkyWaterExclusion(
    const firedodo_native::WaterExclusionSnapshot& snapshot)
{
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || !nativeTerrainSkyPresentationIncludesWater() || !snapshot.ready() ||
       snapshot.identity().frame!=owner->frame ||
       !nativeTerrainSkyPresentationMatches(owner->frame,snapshot.extent().width,snapshot.extent().height) ||
       owner->waterExclusion || owner->uncertain || !initD3D12Backend())
    {
        cancelNativeTerrainSkyPresentation("missing-stale-or-duplicate-native-water-exclusion-tape");
        return false;
    }
    auto candidate=std::make_shared<firedodo_native::WaterExclusionRenderer>();
    std::string diagnostics;
    const HRESULT hr=candidate->create(reinterpret_cast<ID3D12Device*>(mD3D12Device),snapshot,&diagnostics);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeWaterExclusion STAGE_FAIL hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        cancelNativeTerrainSkyPresentation("native-water-exclusion-creation-failed");
        return false;
    }
    owner->waterExclusion=std::move(candidate);
    LL_INFOS("Firedodo") << "NativeWaterExclusion STAGED frame=" << owner->frame
        << " draws=" << snapshot.draws().size() << " source=owned-water-plane-and-invisible-draw-tape"
        << " sceneImageReadbacks=0" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::stageNativeTerrainSkyWaterHaze(
    const firedodo_native::WaterHazeSnapshot& snapshot)
{
    auto* owner=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    if(!owner || !nativeTerrainSkyPresentationIncludesWater() || !snapshot.ready() ||
       snapshot.identity().frame!=owner->frame ||
       !nativeTerrainSkyPresentationMatches(owner->frame,snapshot.extent().width,snapshot.extent().height) ||
       !owner->waterExclusion || !owner->waterExclusion->ready() || owner->waterExclusion->recorded() ||
       owner->waterHaze || owner->uncertain || !initD3D12Backend())
    {
        cancelNativeTerrainSkyPresentation("missing-stale-or-duplicate-native-water-haze-tape");
        return false;
    }
    auto candidate=std::make_shared<firedodo_native::WaterHazeRenderer>();
    std::string diagnostics;
    const HRESULT hr=candidate->create(reinterpret_cast<ID3D12Device*>(mD3D12Device),snapshot,&diagnostics);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeWaterHaze STAGE_FAIL hr=0x" << std::hex << hr
            << std::dec << " diagnostics=" << diagnostics << LL_ENDL;
        cancelNativeTerrainSkyPresentation("native-water-haze-creation-failed");
        return false;
    }
    owner->waterHaze=std::move(candidate);
    owner->waterHazeEnabled=snapshot.parameters().enabled;
    owner->waterHazeAboveWater=snapshot.parameters().aboveWater;
    owner->waterHazeDraws=snapshot.draws().size();
    LL_INFOS("Firedodo") << "NativeWaterHaze STAGED frame=" << owner->frame
        << " enabled=" << owner->waterHazeEnabled << " aboveWater=" << owner->waterHazeAboveWater
        << " draws=" << owner->waterHazeDraws << " source=owned-raw-water-haze-draw-tape"
        << " sceneImageReadbacks=0 order=opaque-glow,haze,pre-water-alpha" << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesPbrMesh() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesWater;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesLegacyMaterial() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesWater;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationIncludesWater() const
{
    return mNativeTerrainSkyPresentationArmed && mNativeTerrainSkyPresentationIncludesWater;
}

void FiredodoRenderBridge::cancelNativeTerrainSkyPresentation(const char* reason,bool notify)
{
    if(auto* test=static_cast<FiredodoNativeRegressionRuntime*>(mNativeRegressionSuite); test && test->activeCase()) {
        test->fail(reason?reason:"regression-native-presentation-cancelled"); notify=false;
    }
    if(mNativeImpostorWorldDepthDiscoveryFrame) {
        LL_WARNS("Firedodo") << "#Firedodo# NativeImpostorWorldDepthScene FAIL stage=discover reason="
            << (reason?reason:"world-depth-scene-cancelled") << LL_ENDL;
        mNativeImpostorWorldDepthDiscoveryFrame=0;
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSkyTerrainTreeGrassWaterDLSSPresentOnce",false);
    }
    if(mNativeImpostorMainCapture) mNativeImpostorMainCapture->cancel(reason);
    delete static_cast<NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture);
    mNativeAmbientOcclusionCapture=nullptr;
    if(!mNativeTerrainSkyPresentationArmed && !mNativeTerrainSkyScene &&
       !mNativeTerrainSkyTreeLayers) return;
    LL_WARNS("Firedodo")
        << (mNativeTerrainSkyPresentationIncludesWater?
            "NativeSkyTerrainTreeGrassWaterDLSSPresentOnce ":
            (mNativeTerrainSkyPresentationIncludesGrass?
            "NativeSkyTerrainTreeGrassDLSSPresentOnce ":
            (mNativeTerrainSkyPresentationIncludesTree?
            "NativeSkyTerrainTreeDLSSPresentOnce ":"NativeSkyTerrainDLSSPresentOnce ")))
        << "CANCEL reason=" << (reason?reason:"unspecified") << LL_ENDL;
    if(notify && mNativeTerrainSkyPresentationArmed && !mNativeTerrainSkyCancellationNotified)
    {
        // A consumed one-shot trigger must report why no window appeared.
        // Notify once even if uncertain GPU ownership delays cancellation.
        mNativeTerrainSkyCancellationNotified=true;
        LLSD message;
        message["MESSAGE"]="Firedodo D3D12 presentation could not be created. "
            "Diagnostic details are saved in Firestorm.log.";
        LLNotificationsUtil::add("SystemMessage",message);
    }
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    // Cancellation can follow ExecuteCommandLists even when its Signal or
    // consumer wait failed. Keep every borrowed scene generation until the
    // authoritative queue drain succeeds, including the sky and PBR meshes.
    auto* terrain=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic);
    auto* layers=static_cast<NativeTerrainSkyTreeLayerSet*>(mNativeTerrainSkyTreeLayers);
    if(terrain && terrain->terrainDlssTimeline)
    {
        HRESULT retired=terrain->terrainDlssTimeline->stopAndDrain(5000);
        if(SUCCEEDED(retired) && mNativeNGXSession && mNativeNGXSession->dlss().ownsHistory())
            retired=mNativeNGXSession->dlss().releaseStopped();
        if(FAILED(retired))
        {
            terrain->uncertain=true;
            if(layers) layers->consumerPending=true;
            LL_WARNS("Firedodo") << "NativeSkyTerrainDLSS cancellation retained all scene ownership"
                << " pending consumer retirement hr=0x" << std::hex << retired << std::dec << LL_ENDL;
            return;
        }
        terrain->terrainDlssQueue.reset(); terrain->terrainDlssResolver.reset();
        terrain->terrainDlssSdr.reset(); terrain->terrainDlssPresentation.reset();
        terrain->terrainDlssSdrReadAllocator.Reset(); terrain->terrainDlssSdrReadList.Reset();
        terrain->terrainDlssTimeline=nullptr; terrain->terrainDlssSubmission={};
        if(layers) layers->consumerPending=false;
    }
#endif
    if(auto* terrain=static_cast<NativeTerrainDiagnosticOwner*>(mNativeTerrainDiagnostic))
    {
        terrain->preWaterAlpha.reset(); terrain->postWaterAlpha.reset(); terrain->opaqueGlow.reset();
        terrain->avatarAlpha.reset();
        terrain->avatarAlphaHairDraws=terrain->avatarAlphaLashDraws=terrain->avatarAlphaSkirtDraws=0;
        terrain->avatarAlphaDepthOnlyDraws=terrain->avatarAlphaRgbOnlyDraws=0;
        terrain->opaqueBumpSequence.reset();
        terrain->opaqueFullbright.reset();
        terrain->opaqueFullbrightMask.reset();
        terrain->opaquePostBump.reset();
        terrain->opaqueFullbrightShiny.reset();
        // This cleanup is after the cancellation drain; uncertain epochs
        // return above while retaining both source and candidate SSR owners.
        terrain->ssrInput={}; terrain->ssrCandidate.reset(); terrain->ssrRequested=false;
        terrain->terrainSsr=false;
        terrain->opaqueSsrLayers=terrain->opaqueSsrDraws=terrain->opaqueSsrRiggedDraws=0;
        terrain->simpleLocalLightDraws=0; terrain->simpleSpotLightDraws=0;
        terrain->simpleActiveLocalLights=0; terrain->riggedSimpleLocalLightDraws=0;
        terrain->simpleDefaultIrradianceDraws=0; terrain->riggedSimpleDefaultIrradianceDraws=0;
        terrain->simpleSpatialIrradianceDraws=0; terrain->riggedSimpleSpatialIrradianceDraws=0;
        terrain->simpleSpatialProbes.clear();
        terrain->pbrSpatialProbes.clear();
        terrain->pbrSpatialReflectionDraws=0; terrain->riggedPbrSpatialReflectionDraws=0;
        terrain->pbrSsrDraws=terrain->riggedPbrSsrDraws=0;
        terrain->pbrSsrPreWaterDraws=terrain->pbrSsrPostWaterDraws=0;
        terrain->legacySsrDraws=terrain->riggedLegacySsrDraws=0;
        terrain->legacySsrPreWaterDraws=terrain->legacySsrPostWaterDraws=0;
        terrain->opaqueLegacySsrLayers=terrain->opaqueLegacySsrDraws=terrain->opaqueLegacySsrRiggedDraws=0;
        terrain->legacySpatialReflectionDraws=terrain->riggedLegacySpatialReflectionDraws=0;
        terrain->legacySpatialPreWaterDraws=terrain->legacySpatialPostWaterDraws=0;
        terrain->opaqueLegacySpatialReflectionLayers=terrain->opaqueLegacySpatialReflectionDraws=0;
        terrain->opaqueRiggedLegacySpatialReflectionDraws=0;
        terrain->opaqueSimpleDiffuseLayers=terrain->opaqueSimpleDiffuseDraws=terrain->opaqueRiggedSimpleDiffuseDraws=0;
        terrain->opaqueSimpleDiffuseMaskDraws=terrain->opaqueSimpleDiffuseSpatialLayers=0;
        terrain->opaqueSimpleShinyLayers=terrain->opaqueSimpleShinyDraws=terrain->opaqueRiggedSimpleShinyDraws=0;
        terrain->opaqueSimpleShinySpatialLayers=terrain->opaqueSimpleShinySpatialDraws=0;
        terrain->opaqueSimpleShinySsrLayers=terrain->opaqueSimpleShinySsrDraws=terrain->opaqueRiggedSimpleShinySsrDraws=0;
        terrain->opaquePbrSpatialReflectionLayers=0; terrain->opaquePbrSpatialReflectionDraws=0;
        terrain->opaqueRiggedPbrSpatialReflectionDraws=0;
        terrain->terrainPbrSpatialReflection=false;
        terrain->legacyDirectionalShadowDraws=0; terrain->pbrDirectionalShadowDraws=0;
        terrain->simpleDirectionalShadowDraws=0; terrain->particleDirectionalShadowDraws=0;
        terrain->opaqueGlowPbrDraws=0; terrain->opaqueGlowRiggedDraws=0;
        terrain->bloom.reset(); terrain->exposure.reset(); terrain->exposureReadback={}; terrain->stagedWater.Reset();
        terrain->nativeWater.reset(); terrain->opaqueWaterHaze.reset(); terrain->waterHaze.reset(); terrain->waterExclusion.reset();
    }
    if(!releaseNativeTerrainSkyTreeLayers(mNativeTerrainSkyTreeLayers,5000))
    {
        LL_WARNS("Firedodo")
            << "NativeSkyTerrainTreeDLSSPresentOnce cancellation retained uncertain tree-layer ownership."
            << LL_ENDL;
        return;
    }
    delete static_cast<firedodo_native::SpecialSceneFrameOwner*>(mNativeTerrainSkyScene);
    mNativeTerrainSkyScene=nullptr;
    mNativeTerrainSkyPresentationArmed=false;
    mNativeTerrainSkyPresentationIncludesTree=false;
    mNativeTerrainSkyPresentationIncludesGrass=false;
    mNativeTerrainSkyPresentationIncludesWater=false;
    mNativeTerrainSkyRelightingComplete=false;
}

bool FiredodoRenderBridge::nativeTerrainSkyPresentationMatches(
    U64 frame,U32 width,U32 height) const
{
    const auto* scene=static_cast<const firedodo_native::SpecialSceneFrameOwner*>(
        mNativeTerrainSkyScene);
    return mNativeTerrainSkyPresentationArmed && scene && scene->valid() &&
        scene->frame().number==frame && scene->extent().width==width &&
        scene->extent().height==height;
}

bool FiredodoRenderBridge::runNativeCloudDiagnostic(const firedodo_native::CloudFrameSnapshot& frame,
                                                     bool asynchronous,
                                                     bool deferred,
                                                     bool paired,
                                                     bool fullSky,
                                                     bool nativeDlss,
                                                     bool nativeDlssBurst,
                                                     bool nativeDlssPresent,
                                                     bool nativeDlssSequence)
{
    pollNativeCloudDiagnostic();
    const bool stageTerrainSky=mNativeTerrainSkyPresentationArmed && fullSky && paired &&
        deferred && !asynchronous;
    const char* nativeDlssLabel=nativeDlssSequence?"NativeSkyDLSSPresentSequenceOnce":
        (nativeDlssPresent?(nativeDlssBurst?"NativeSkyDLSSPresentBurstOnce":
            "NativeSkyDLSSPresentOnce"):
        (nativeDlssBurst?"NativeSkyDLSSBurstOnce":"NativeSkyDLSSOnce"));
    if((nativeDlss || nativeDlssBurst || nativeDlssPresent) &&
       (!nativeDlss || !fullSky || !paired || asynchronous || !deferred))
    {
        LL_WARNS("Firedodo") << nativeDlssLabel
            << " rejected: captured DLSS requires synchronous deferred full-sky paired ownership."
            << LL_ENDL;
        return false;
    }
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;
    auto* device=reinterpret_cast<ID3D12Device*>(mD3D12Device);
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* owner=static_cast<NativeCloudDiagnosticOwner*>(mNativeCloudDiagnostic);
    auto* hazeOwner=static_cast<NativeSkyHazeDiagnosticOwner*>(mNativeSkyHazeDiagnostic);
    auto* starOwner=static_cast<NativeSkyStarDiagnosticOwner*>(mNativeSkyStarDiagnostic);
    NativeSkyStarDiagnosticOwner* pairedStar=nullptr;
    if(fullSky && starOwner && starOwner->paired && starOwner->frame==frame.frame &&
       starOwner->width==frame.view.width && starOwner->height==frame.view.height &&
       starOwner->snapshot.count()==4)
        pairedStar=starOwner;
    auto* bodyOwners=static_cast<NativeSkyBodyDiagnosticSet*>(mNativeSkyBodyDiagnostic);
    std::array<NativeSkyBodyDiagnosticOwner*,2> pairedBodies{};
    if(fullSky && bodyOwners)
        for(unsigned n=0;n<pairedBodies.size();++n)
        {
            auto* candidate=bodyOwners->owners[n].get();
            if(candidate && candidate->paired && candidate->frame==frame.frame &&
               candidate->width==frame.view.width && candidate->height==frame.view.height &&
               candidate->snapshot.count()==4)
                pairedBodies[n]=candidate;
        }
    if(fullSky && !paired)
    {
        LL_WARNS("Firedodo") << "NativeSkyFull rejected: full-sky composition requires paired ownership."
            << LL_ENDL;
        return false;
    }
    if(paired && (asynchronous || !deferred || !hazeOwner || !hazeOwner->paired ||
        hazeOwner->frame!=frame.frame || hazeOwner->width!=frame.view.width ||
        hazeOwner->height!=frame.view.height || hazeOwner->snapshot.count()!=4))
    {
        LL_WARNS("Firedodo") << "NativeSkyCloudPair rejected: matching retired same-frame haze snapshot is unavailable."
            << LL_ENDL;
        return false;
    }
    firedodo_native::CloudPipelineConfig requested;
    if(deferred)
    {
        requested.layout=firedodo_native::CloudTargetLayout::ViewerHDR;
        requested.emissive=true; requested.blend=false;
        requested.depth=true; requested.writeDepth=true; requested.colorOnly=false;
        requested.preserveEmissiveAlpha=true;
    }
    else
    {
        requested.layout=firedodo_native::CloudTargetLayout::FloatDiagnostic;
        requested.colorOnly=true; requested.depth=false; requested.blend=false;
    }
    if(owner && (owner->config.layout!=requested.layout || owner->config.emissive!=requested.emissive ||
                 owner->config.blend!=requested.blend || owner->config.depth!=requested.depth ||
                 owner->config.writeDepth!=requested.writeDepth || owner->config.colorOnly!=requested.colorOnly ||
                 owner->config.preserveEmissiveAlpha!=requested.preserveEmissiveAlpha))
    {
        const bool active=std::any_of(owner->pending.begin(),owner->pending.end(),
            [](const NativeCloudDiagnosticOwner::Pending& pending) { return pending.active; });
        if(active)
        {
            LL_WARNS("Firedodo") << "NativeCloud diagnostic layout change deferred while work remains in flight." << LL_ENDL;
            return false;
        }
        delete owner; mNativeCloudDiagnostic=nullptr; owner=nullptr;
    }
    if(!owner)
    {
        auto candidate=std::make_unique<NativeCloudDiagnosticOwner>();
        candidate->config=requested;
        const HRESULT created=candidate->scheduler.create(device,queue,
            firedodo_native::CloudRendererRing::capacity,requested,frame.current,frame.next);
        if(FAILED(created))
        {
            LL_WARNS("Firedodo") << "NativeCloud diagnostic creation failed hr=0x" << std::hex
                << created << std::dec << LL_ENDL;
            return false;
        }
        owner=candidate.release(); mNativeCloudDiagnostic=owner;
    }
    if(owner->uncertain) return false;
    NativeCloudDiagnosticOwner::Pending* pending=nullptr;
    for(auto& candidate:owner->pending) if(!candidate.active) { pending=&candidate; break; }
    if(!pending)
    {
        LL_WARNS("Firedodo") << "NativeCloud diagnostic deferred: all three slots remain in flight." << LL_ENDL;
        return false;
    }
    firedodo_native::CloudFrameTicket ticket;
    HRESULT hr=owner->scheduler.begin(frame,ticket);
    if(FAILED(hr))
    {
        LL_WARNS("Firedodo") << "NativeCloud diagnostic preparation failed hr=0x" << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    *pending={}; pending->ticket=ticket; pending->frame=frame.frame;
    pending->revision=frame.geometryRevision; pending->width=frame.view.width;
    pending->height=frame.view.height; pending->planes=owner->config.targets();
    pending->asynchronous=asynchronous; pending->deferred=deferred;
    pending->paired=paired; pending->fullSky=fullSky; pending->active=true;
    for(unsigned n=0;n<pending->bodyPresent.size();++n)
        pending->bodyPresent[n]=pairedBodies[n]!=nullptr;
    pending->starPresent=pairedStar!=nullptr;
    pending->specialSources=paired ? 2u : 1u;
    for(bool present:pending->bodyPresent) pending->specialSources+=present?1u:0u;
    pending->specialSources+=pending->starPresent?1u:0u;
    auto* commands=owner->scheduler.consumerCommands(ticket);
    std::array<ID3D12Resource*,4> sources{};
    for(unsigned n=0;n<pending->planes;++n) sources[n]=owner->scheduler.output(ticket,n);
    HRESULT snapshotRecorded=pending->snapshot.create(device,sources.data(),pending->planes);
    if(SUCCEEDED(snapshotRecorded))
        snapshotRecorded=pending->snapshot.record(commands,sources.data(),pending->planes);
    pending->snapshotReady=SUCCEEDED(snapshotRecorded);
    if(FAILED(snapshotRecorded))
        LL_WARNS("Firedodo") << "NativeCloud diagnostic snapshot setup failed hr=0x" << std::hex
            << snapshotRecorded << std::dec << "; producer submission retained." << LL_ENDL;
    hr=owner->scheduler.submit(ticket);
    if(FAILED(hr))
    {
        owner->uncertain=true; // retain uncertain command ownership until device teardown
        LL_WARNS("Firedodo") << "NativeCloud diagnostic submission failed and remains retained hr=0x"
            << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    if(asynchronous)
    {
        LL_INFOS("Firedodo") << (deferred ? "NativeCloudSceneBurst" : "NativeCloudBurst")
            << " SUBMIT frame=" << frame.frame
            << " slot=" << ticket.slot << " generation=" << ticket.generation << LL_ENDL;
        return true;
    }
    const HRESULT waited=owner->scheduler.wait(ticket,30000);
    if(FAILED(waited))
    {
        LL_WARNS("Firedodo") << "NativeCloudOnce did not retire within the bounded wait; ownership retained." << LL_ENDL;
        return false;
    }
    if(FAILED(owner->scheduler.release(ticket)))
    {
        owner->uncertain=true;
        LL_WARNS("Firedodo") << "NativeCloudOnce release failed; ownership retained." << LL_ENDL;
        return false;
    }
    pending->producerReleased=true;
    if(pending->snapshotReady)
    {
        bool nativeDlssPassed=true;
        if(nativeDlss || stageTerrainSky)
        {
            const firedodo_native::Frame dlssFrame{
                pending->frame,0,firedodo_native::Reset::FirstFrame};
            const firedodo_native::Extent sourceExtent{pending->width,pending->height};
            firedodo_native::SpecialSceneInput sourceView(dlssFrame,sourceExtent);
            nativeDlssPassed=buildNativeSkyInput(sourceView,*pending,&hazeOwner->snapshot,
                pairedBodies[0]?&pairedBodies[0]->snapshot:nullptr,
                pairedBodies[1]?&pairedBodies[1]->snapshot:nullptr,
                pairedStar?&pairedStar->snapshot:nullptr);
            if(nativeDlssPassed)
            {
                auto transferred=std::make_unique<firedodo_native::SpecialSceneFrameOwner>(
                    dlssFrame,sourceExtent);
                bool adopted=transferred->adopt(firedodo_native::SpecialSourceKind::SkyHaze,
                    std::move(hazeOwner->snapshot),pending->frame,sourceExtent);
                if(adopted && pairedBodies[0])
                    adopted=transferred->adopt(firedodo_native::SpecialSourceKind::SkySun,
                        std::move(pairedBodies[0]->snapshot),pending->frame,sourceExtent);
                if(adopted && pairedBodies[1])
                    adopted=transferred->adopt(firedodo_native::SpecialSourceKind::SkyMoon,
                        std::move(pairedBodies[1]->snapshot),pending->frame,sourceExtent);
                if(adopted && pairedStar)
                    adopted=transferred->adopt(firedodo_native::SpecialSourceKind::SkyStar,
                        std::move(pairedStar->snapshot),pending->frame,sourceExtent);
                if(adopted)
                    adopted=transferred->adopt(firedodo_native::SpecialSourceKind::SkyCloud,
                        std::move(pending->snapshot),pending->frame,sourceExtent);
                pending->specialScene=std::move(transferred);
                if(!adopted || !pending->specialScene->valid())
                {
                    owner->uncertain=true;
                    LL_WARNS("Firedodo") << nativeDlssLabel
                        << " failed to transfer the retired special-scene snapshots; moved ownership remains retained fail-closed."
                        << LL_ENDL;
                    return false;
                }
                if(nativeDlss)
                {
                    auto input=pending->specialScene->input();
                    nativeDlssPassed=input.valid() && runNativeNGXSkyDiagnostic(input,
                        nativeDlssBurst,nativeDlssPresent,nativeDlssSequence);
                }
            }
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
            if(!nativeDlssPassed && mNativeNGXSkyDiagnostic)
            {
                LL_WARNS("Firedodo") << nativeDlssLabel
                    << " has uncertain submitted work; captured source ownership remains retained before the compatibility copy consumer."
                    << LL_ENDL;
                return false;
            }
#endif
            if(!nativeDlssPassed)
                LL_WARNS("Firedodo") << nativeDlssLabel
                    << " failed cleanly; completing the compatibility copy consumer and paired-source retirement."
                    << LL_ENDL;
        }
        const HRESULT submitted=pending->specialScene ?
            submitNativeCloudConsumer(*owner,*pending,device,queue) :
            submitNativeCloudConsumer(*owner,*pending,device,queue,
                paired?&hazeOwner->snapshot:nullptr,
                pairedBodies[0]?&pairedBodies[0]->snapshot:nullptr,
                pairedBodies[1]?&pairedBodies[1]->snapshot:nullptr,
                pairedStar?&pairedStar->snapshot:nullptr);
        if(FAILED(submitted))
        {
            if(pending->consumer && pending->consumer->poisoned()) owner->uncertain=true;
            if(owner->sceneQueue && owner->sceneQueue->poisoned()) owner->uncertain=true;
            LL_WARNS("Firedodo") << "NativeCloudOnce later consumer submission failed hr=0x"
                << std::hex << submitted << std::dec << LL_ENDL;
            return false;
        }
        const HRESULT consumed=pending->sceneQueued ?
            owner->sceneQueue->wait(pending->sceneSubmission,30000) : pending->consumer->wait(30000);
        if(FAILED(consumed))
        {
            owner->uncertain=true;
            LL_WARNS("Firedodo") << "NativeCloudOnce later consumer did not retire; ownership retained." << LL_ENDL;
            return false;
        }
        if(stageTerrainSky)
        {
            if(!pending->specialScene || !pending->specialScene->valid() ||
               mNativeTerrainSkyScene)
            {
                owner->uncertain=true;
                LL_WARNS("Firedodo")
                    << "NativeSkyTerrainDLSSPresentOnce failed to stage unique retired sky ownership."
                    << LL_ENDL;
                return false;
            }
            mNativeTerrainSkyScene=pending->specialScene.release();
            LL_INFOS("Firedodo") << "NativeSkyTerrainDLSSPresentOnce SKY_READY frame="
                << frame.frame << " extent=" << frame.view.width << 'x' << frame.view.height
                << " sources=" << pending->specialSources << LL_ENDL;
        }
    }
    const bool passed=logNativeCloudCompletion(*owner,*pending); *pending={};
    // A coordinated presentation has already transferred the source snapshots
    // and waited for their consumer above. Pixel diagnostics (for example an
    // off-screen sun/moon) must not leave those now-empty owners marked paired.
    const bool pairedSourcesConsumed=passed || (stageTerrainSky && mNativeTerrainSkyScene);
    if(paired && pairedSourcesConsumed)
    {
        hazeOwner->paired=false;
        hazeOwner->snapshot={};
        hazeOwner->emissiveReadback={};
        hazeOwner->composedReadback={};
    }
    if(fullSky && pairedSourcesConsumed)
    {
        if(pairedStar)
        {
            pairedStar->paired=false;
            pairedStar->snapshot={};
            pairedStar->emissiveReadback={};
            pairedStar->composedReadback={};
        }
        for(auto* body:pairedBodies)
            if(body)
            {
                body->paired=false;
                body->snapshot={};
                body->emissiveReadback={};
                body->composedReadback={};
            }
    }
    return passed;
}

// </FS:Firedodo>
