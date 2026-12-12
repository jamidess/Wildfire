// <FS:Firedodo>
// firedodo_render_bridge_impostor_diag_internal.h
// Impostor world/self preparation owners and source-environment policies split from firedodo_render_bridge_internal.h (ARCH C7).
// Included via firedodo_render_bridge_internal.h.
#pragma once

// --- Shared block from firedodo_render_bridge.cpp (lines 7033-8222) ---
inline const char* nativeImpostorSourcePolicyFailure();
inline firedodo_native::ImpostorSourceEnvironmentPolicy nativeImpostorSourceEnvironmentPolicy();
inline firedodo_native::ImpostorSourceEnvironmentLifetime& nativeImpostorSourceEnvironmentLifetime();
inline void checkpointNativeImpostorSourceEnvironment(FiredodoRenderBridge& bridge,bool priorSelfOwner);
inline bool nativeImpostorWorldViewScope()
{
    return LLPipeline::sRenderDeferred && !LLPipeline::sShadowRender && !LLPipeline::sImpostorRender &&
        !LLPipeline::sReflectionRender && !LLPipeline::sRenderingHUDs && !gCubeSnapshot && !gUseWireframe &&
        LLViewerCamera::sCurCameraID==LLViewerCamera::CAMERA_WORLD &&
        !gPipeline.mHeroProbeManager.isMirrorPass() && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
}
inline bool nativeImpostorAttachmentsMatch(LLVOAvatar& avatar,const FiredodoImpostorSimpleAttachmentRoots& expected,
    const char** diagnostic=nullptr,bool allowOtherMixedMeshRoots=false,bool allowExplicitSelfMixedMeshRoots=false,
    bool allowExplicitSelfPerFacePrims=false,bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false)
{
    FiredodoImpostorSimpleAttachmentRoots current;
    if(!firedodoImpostorSimpleAttachmentsPolicy(avatar,current,diagnostic,allowOtherMixedMeshRoots,
        allowExplicitSelfMixedMeshRoots,allowExplicitSelfPerFacePrims,allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims)) return false;
    if(!sameFiredodoImpostorSimpleAttachmentRoots(current,expected)) {
        if(diagnostic) *diagnostic="impostor-attachment-root-set-faces-or-mesh-asset-lod-changed";
        return false;
    }
    return true;
}
inline bool nativeImpostorAttachmentMeshCensusMatches(const FiredodoImpostorSimpleAttachmentRoots& roots,
    const firedodo_native::NativeImpostorAtlasImage& image)
{
    if(!image.valid() || image.simpleAttachmentMeshRootCount()!=roots.meshCount()) return false;
    const auto maskDraws=image.alphaMaskAttachmentDrawCount();
    if(roots.mixedFamilies()) {
        if(!maskDraws || maskDraws>=image.simpleAttachmentDrawCount()) return false;
    }
    else if(roots.hasFamily(true)?maskDraws!=image.simpleAttachmentDrawCount():maskDraws!=0) return false;
    const auto draws=image.simpleAttachmentMeshDrawCount();
    const auto vertices=image.simpleAttachmentMeshVertexCount(),indices=image.simpleAttachmentMeshIndexCount();
    if(!roots.meshCount()) return !draws && !vertices && !indices;
    return draws>=roots.meshCount() && draws<=image.simpleAttachmentDrawCount() &&
        vertices>=3*draws && indices>=3*draws && indices%3==0;
}
inline bool nativeImpostorCurrentAttachmentsMatch(const LLUUID& id,const void* avatarLifetime,
    const FiredodoImpostorSimpleAttachmentRoots& expected,bool allowOtherMixedMeshRoots=false,bool allowExplicitSelfMixedMeshRoots=false,
    bool allowExplicitSelfPerFacePrims=false,bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false)
{
    auto* object=gObjectList.findObject(id); auto* avatar=object?object->asAvatar():nullptr;
    return avatar && avatar==avatarLifetime && nativeImpostorAttachmentsMatch(*avatar,expected,nullptr,
        allowOtherMixedMeshRoots,allowExplicitSelfMixedMeshRoots,allowExplicitSelfPerFacePrims,allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims);
}
inline void nativeWorldMaskReportFields(boost::json::object& value,const firedodo_native::ImpostorWorldObservationKey& key)
{
    if(key.explicitOtherPerFacePrimMaskPlanar) {
        value["explicitOtherPerFacePrimMaskPlanar"]=true; value["sourceRasterMode"]=key.sourceRasterMode;
    }
    if(key.explicitOtherPerFacePrimPlanar) {
        value["explicitOtherPerFacePrimPlanar"]=true; value["sourceRasterMode"]=key.sourceRasterMode;
    }
    if(key.explicitOtherPerFacePrimDepth) {
        value["explicitOtherPerFacePrimDepth"]=true; value["sourceRasterMode"]=key.sourceRasterMode;
    }
    if(key.explicitOtherPerFacePrimMaskDepth) {
        value["explicitOtherPerFacePrimMaskDepth"]=true; value["sourceRasterMode"]=key.sourceRasterMode;
    }
    if(key.planarWorldIndexed) value["planarWorldIndexed"]=true;
    if(key.indexedAttachment) {
        boost::json::array nativeCutoffs; for(const auto cutoff:key.nativeAlphaMaskRunCutoffs) nativeCutoffs.push_back(cutoff);
        value["indexedAttachment"]=true; value["nativeAttachmentRuns"]=static_cast<std::uint64_t>(key.nativeAttachmentRuns);
        value["nativeAlphaMaskRunMask"]=key.nativeAlphaMaskRunMask;
        value["nativeAlphaMaskRunCutoffs"]=std::move(nativeCutoffs);
    }
    if(!key.attachmentAlphaMask && !key.mixedWorldAttachments && !key.indexedAttachment) return;
    boost::json::array cutoffs; for(const auto cutoff:key.alphaMaskAttachmentCutoffs) cutoffs.push_back(cutoff);
    value["attachmentAlphaMask"]=key.attachmentAlphaMask; value["alphaMaskAttachmentDrawMask"]=key.alphaMaskAttachmentDrawMask;
    value["alphaMaskAttachmentDraws"]=static_cast<std::uint64_t>(key.alphaMaskAttachmentDraws);
    value["alphaMaskAttachmentCutoffs"]=std::move(cutoffs);
    if(key.planarWorldMask) value["planarWorldMask"]=true;
    if(key.mixedWorldAttachments) {
        value["mixedWorldAttachments"]=true;
        value["mixedRootAlphaMask"]=boost::json::array{key.mixedRootAlphaMask[0],key.mixedRootAlphaMask[1]};
    }
}
struct NativeImpostorWorldPreparationOwner
{
    firedodo_native::ImpostorWorldWarmRequest request;
    FiredodoImpostorSimpleAttachmentRoots simpleAttachments;
    LLUUID id;
    const void* lifetime=nullptr;
    firedodo_native::NativeImpostorAtlasImage readyImage;
    U64 discoverFrame=0;
    bool deferred=false,mainCaptured=false,modern=false;
    S32 probeLevel=0;
    firedodo_native::ImpostorSourceEnvironmentPolicy sourceEnvironment;
    // Independent source diagnostics only. Never used to render or admit an atlas.
    bool observationEnabled=false,observationSavedGL=false,observationSavedNative=false;
    bool observationCompared=false,observationNotified=false,observationRecordAttempted=false;
    HRESULT observationRecordResult=E_PENDING,observationCopyResult=E_PENDING;
    std::string observationDirectory,observationDiagnostic;
    firedodo_native::ImpostorWorldObservationKey observationKey;
    firedodo_native::ImpostorWorldObservationMain observationMain;
    firedodo_native::ImpostorObservationPixels glObservation;
    firedodo_native::NativeRegressionSourceComparison observationComparison;
    bool shaderDepthSaved=false,shaderDepthCompared=false;
    std::vector<float> shaderGLDepth;
    std::string shaderDepthDiagnostic;
    const char* shaderDepthFailure=nullptr;
    firedodo_native::NativeRegressionSourceComparison shaderDepthComparison;

    firedodo_native::ImpostorWorldExclusionLedger exclusion;
    bool exclusionArmed=false,exclusionNotified=false;
    const char* exclusionFailure=nullptr;
    std::unique_ptr<firedodo_impostor_viewer_detail::SimpleAttachmentSetProof> exclusionSimpleProof;
    std::size_t exclusionSimpleRanges=0,exclusionSimpleFaces=0;
    std::size_t exclusionMaskRanges=0,exclusionMaskFaces=0;
    // New mask-family source binding is independent of diagnostic file I/O.
    // The source hook freezes actual physical order and immutable face slots;
    // no borrowed LLDrawInfo or LLFace survives source generation.
    firedodo_native::ImpostorWorldObservationKey attachmentSourceKey;
    firedodo_native::ImpostorWorldMaskSourceTape attachmentSourceTape;
    bool attachmentSourceRejected=false;
    bool indexedSourceBound=false;
    bool explicitOtherPerFacePrimDepth=false,perFacePrimSourceAccepted=false;
    bool explicitOtherPerFacePrimMaskDepth=false;
    bool explicitOtherPerFacePrimPlanar=false;
    bool explicitOtherPerFacePrimMaskPlanar=false;
    firedodo_native::ImpostorAttachmentMaterialMap ordinaryMaterialMap;
    std::array<U32,8> ordinaryMaterialImages{},ordinarySourceSamplers{};
    std::array<std::uintptr_t,2> ordinaryRootCookies{},ordinaryBridgeCookies{};
    U64 ordinaryBackend=0;
    std::uint32_t ordinarySourceRasterMode=0,ordinarySourceRasterViewport=0;
    bool ordinaryMaterialRejected=false;
    bool planarIndexedCandidate=false;
    std::array<LLViewerTexture*,2> indexedPalette{};
    std::array<LLUUID,2> indexedPaletteIds{};
    std::array<U32,2> indexedTextureNames{};
    bool indexedSourceWitnessSaved=false,indexedRetiredWitnessSaved=false;

    bool twoSimpleDepthPrims() const noexcept { return explicitOtherPerFacePrimDepth && simpleAttachments.count==2; }
    std::size_t ordinaryRootDrawCount(std::size_t root) const noexcept {
        std::size_t count=0;
        const auto& records=ordinaryMaterialMap.records();
        for(std::size_t at=0;at<ordinaryMaterialMap.drawCount();++at) if(records[at].root==root) ++count;
        return count;
    }
    bool perFacePrimDepth() const noexcept { return explicitOtherPerFacePrimDepth || explicitOtherPerFacePrimMaskDepth; }
    bool perFacePrimPlanar() const noexcept { return explicitOtherPerFacePrimPlanar || explicitOtherPerFacePrimMaskPlanar; }
    bool perFacePrimProfile() const noexcept { return perFacePrimDepth() || perFacePrimPlanar(); }
    bool simplePerFacePrimPermission() const noexcept { return explicitOtherPerFacePrimDepth || explicitOtherPerFacePrimPlanar; }
    bool maskPerFacePrimPermission() const noexcept { return explicitOtherPerFacePrimMaskDepth || explicitOtherPerFacePrimMaskPlanar; }
    bool perFacePrimRequestMatches() const noexcept {
        return (static_cast<unsigned>(explicitOtherPerFacePrimDepth)+static_cast<unsigned>(explicitOtherPerFacePrimMaskDepth)+
            static_cast<unsigned>(explicitOtherPerFacePrimPlanar)+static_cast<unsigned>(explicitOtherPerFacePrimMaskPlanar))==1u &&
            request.preserveDepth()==perFacePrimDepth() &&
            firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootsAllowed(
                explicitOtherPerFacePrimDepth,request.preserveDepth(),simpleAttachments.count);
    }
    bool mixedAttachments() const noexcept { return simpleAttachments.mixedFamilies(); }
    bool hasMaskAttachments() const noexcept { return simpleAttachments.hasFamily(true); }
    bool alphaMaskAttachments() const noexcept { return hasMaskAttachments() && !mixedAttachments(); }
    bool twoMaskRoots() const noexcept { return alphaMaskAttachments() && simpleAttachments.count==2; }
    bool planarMask() const noexcept { return alphaMaskAttachments() && !request.preserveDepth() && !indexedSourceBound && !perFacePrimProfile(); }
    bool indexedAllowed() const noexcept {
        return !perFacePrimProfile() && (request.preserveDepth() || planarIndexedCandidate) &&
            simpleAttachments.count==1 && simpleAttachments.meshCount()==1 && !mixedAttachments();
    }
    bool bindMaskSource(const firedodo_native::ImpostorGenerationSource& source) noexcept {
        if(!hasMaskAttachments()) return true;
        const auto count=source.simpleAttachment.draws().size();
        if(attachmentSourceRejected || attachmentSourceKey.valid() ||
           source.avatar.identity().frame!=request.sourceFrame() || !simpleAttachments.count || simpleAttachments.count>2 ||
           simpleAttachments.meshCount()!=simpleAttachments.count ||
           !count || count>8 || !attachmentSourceTape.complete() || count!=attachmentSourceTape.drawCount() ||
           source.simpleAttachmentStates.size()!=count || source.census.simpleAttachmentDraws!=count ||
           source.census.alphaMaskAttachmentDraws!=attachmentSourceTape.maskDrawCount() ||
           source.simpleAttachmentAlphaMaskDrawMask!=attachmentSourceTape.drawAlphaMaskBits()) return false;
        if((simpleAttachments.count==2 || planarMask()) &&
           (source.census.simpleAttachmentMeshRoots!=simpleAttachments.count ||
           source.simpleAttachmentMeshDrawMask!=(std::uint32_t(1)<<count)-1u ||
           source.census.simpleAttachmentMeshDraws!=count ||
           source.census.simpleAttachmentMeshVertices!=source.simpleAttachment.vertices().size() ||
           source.census.simpleAttachmentMeshIndices!=source.simpleAttachment.indices().size())) return false;
        if((planarMask() || mixedAttachments()) && !source.depthCamera.enabled) return false;
        firedodo_native::ImpostorWorldObservationKey key;
        key.identity={source.identity.avatar,source.identity.resource,source.identity.generation,source.identity.backend};
        key.sourceFrame=source.avatar.identity().frame; key.avatarCookie=reinterpret_cast<std::uintptr_t>(lifetime);
        key.width=source.view.width; key.height=source.view.height; key.preserveDepth=request.preserveDepth();
        key.planarWorldMask=planarMask();
        key.mixedWorldAttachments=mixedAttachments();
        if(key.mixedWorldAttachments) key.mixedRootAlphaMask=simpleAttachments.alphaMask;
        key.metadata.rootCount=simpleAttachments.count; key.metadata.rootFaces=simpleAttachments.faces;
        key.metadata.meshRoots=source.census.simpleAttachmentMeshRoots;
        key.metadata.geometry={count,source.simpleAttachment.vertices().size(),source.simpleAttachment.indices().size(),
            source.census.simpleAttachmentMeshDraws,source.census.simpleAttachmentMeshVertices,source.census.simpleAttachmentMeshIndices};
        key.attachmentAlphaMask=alphaMaskAttachments(); key.alphaMaskAttachmentDrawMask=source.simpleAttachmentAlphaMaskDrawMask;
        key.alphaMaskAttachmentDraws=source.census.alphaMaskAttachmentDraws;
        for(std::size_t at=0;at<count;++at) {
            const float cutoff=source.simpleAttachmentStates[at].minimumAlpha;
            if(!firedodoImpostorAlphaMaskCutoffMatches(cutoff,source.simpleAttachment.draws()[at].alphaCutoff)) return false;
            key.alphaMaskAttachmentCutoffs[at]=cutoff;
        }
        if(!key.valid() || !attachmentSourceTape.matchesDrawCutoffs(key.alphaMaskAttachmentCutoffs,count)) return false;
        attachmentSourceKey=key;
        return true;
    }
    void maskRootReportFields(boost::json::object& value) const {
        if(!twoMaskRoots() && !planarMask() && !mixedAttachments() && !indexedSourceBound && !twoSimpleDepthPrims()) return;
        boost::json::array roots;
        for(std::size_t root=0;root<simpleAttachments.count;++root) {
            boost::json::object entry{{"id",simpleAttachments.ids[root].asString()},
                {"faces",static_cast<std::uint64_t>(simpleAttachments.faces[root])},
                {"draws",static_cast<std::uint64_t>(twoSimpleDepthPrims()?ordinaryRootDrawCount(root):indexedSourceBound?1:attachmentSourceTape.rootDraws()[root])}};
            if(mixedAttachments() || indexedSourceBound) entry["alphaMask"]=simpleAttachments.alphaMask[root];
            roots.push_back(std::move(entry));
        }
        value["attachmentRoots"]=std::move(roots);
    }

    bool ordinaryRasterMatches(const firedodo_native::NativeImpostorAtlasImage& image) const noexcept {
        using namespace firedodo_native;
        if(!perFacePrimProfile() || !perFacePrimSourceAccepted || !image.valid() || !attachmentSourceKey.valid() ||
           !perFacePrimRequestMatches() || !image.depth() || !image.depthCamera().enabled ||
           attachmentSourceKey.explicitOtherPerFacePrimDepth!=explicitOtherPerFacePrimDepth ||
           attachmentSourceKey.explicitOtherPerFacePrimMaskDepth!=explicitOtherPerFacePrimMaskDepth ||
           attachmentSourceKey.explicitOtherPerFacePrimPlanar!=explicitOtherPerFacePrimPlanar ||
           attachmentSourceKey.explicitOtherPerFacePrimMaskPlanar!=explicitOtherPerFacePrimMaskPlanar ||
           attachmentSourceKey.sourceRasterMode!=ordinarySourceRasterMode ||
           attachmentSourceKey.metadata.rootCount!=simpleAttachments.count ||
           attachmentSourceKey.metadata.rootFaces!=simpleAttachments.faces ||
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootRasterAllowed(
               explicitOtherPerFacePrimDepth,request.preserveDepth(),simpleAttachments.count,ordinarySourceRasterMode,ordinarySourceRasterViewport) ||
           image.sourceFrame()!=attachmentSourceKey.sourceFrame || image.extent().width!=attachmentSourceKey.width ||
           image.extent().height!=attachmentSourceKey.height ||
           static_cast<std::uint32_t>(image.sourceRasterMode())!=ordinarySourceRasterMode ||
           image.sourceRasterViewport()!=static_cast<float>(ordinarySourceRasterViewport) ||
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRasterSelectionAllowed(
               maskPerFacePrimPermission(),ordinarySourceRasterMode,ordinarySourceRasterViewport,
               image.extent().width,image.extent().height)) return false;
        if(explicitOtherPerFacePrimPlanar &&
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarRasterAllowed(true,true,false,true,true,
               request.preserveDepth(),ordinarySourceRasterMode,ordinarySourceRasterViewport,image.extent().width,image.extent().height))
            return false;
        if(explicitOtherPerFacePrimMaskPlanar &&
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimMaskPlanarRasterAllowed(true,true,false,true,true,
               request.preserveDepth(),ordinarySourceRasterMode,ordinarySourceRasterViewport,image.extent().width,image.extent().height))
            return false;
        const auto& retired=image.identity();
        if(attachmentSourceKey.identity!=NativeRegressionIdentity{retired.avatar,retired.resource,retired.generation,retired.backend})
            return false;
        // The actual retired selector must match the submitted source words;
        // mirror/sampling metadata is an additional check, never its origin.
        // MASK also mirrors mode1, so only SIMPLE mode1 uses quad-row sampling.
        return ordinarySourceRasterMode==1u && !maskPerFacePrimPermission()?
            (!image.sourceYMirrored() && image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1):
            (image.sourceYMirrored() && image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference);
    }
    firedodo_native::ImpostorWorldObservationKey exclusionKey(const firedodo_native::NativeImpostorAtlasImage& image) const noexcept {
        firedodo_native::ImpostorWorldObservationKey key;
        if(!image.valid() || (perFacePrimProfile() && !ordinaryRasterMatches(image))) return key;
        const auto& identity=image.identity();
        key.identity={identity.avatar,identity.resource,identity.generation,identity.backend};
        key.sourceFrame=image.sourceFrame(); key.avatarCookie=reinterpret_cast<std::uintptr_t>(lifetime);
        key.width=image.extent().width; key.height=image.extent().height; key.preserveDepth=request.preserveDepth();
        key.explicitOtherPerFacePrimDepth=explicitOtherPerFacePrimDepth;
        key.explicitOtherPerFacePrimMaskDepth=explicitOtherPerFacePrimMaskDepth;
        key.explicitOtherPerFacePrimPlanar=explicitOtherPerFacePrimPlanar;
        key.explicitOtherPerFacePrimMaskPlanar=explicitOtherPerFacePrimMaskPlanar;
        // Both SIMPLE and MASK retain the actual submitted source selector.
        key.sourceRasterMode=perFacePrimProfile()?ordinarySourceRasterMode:0u;
        key.planarWorldMask=planarMask();
        key.mixedWorldAttachments=mixedAttachments();
        if(key.mixedWorldAttachments) key.mixedRootAlphaMask=simpleAttachments.alphaMask;
        key.metadata.rootCount=simpleAttachments.count; key.metadata.rootFaces=simpleAttachments.faces;
        key.metadata.meshRoots=image.simpleAttachmentMeshRootCount();
        key.metadata.geometry={image.simpleAttachmentDrawCount(),image.simpleAttachmentVertexCount(),image.simpleAttachmentIndexCount(),
            image.simpleAttachmentMeshDrawCount(),image.simpleAttachmentMeshVertexCount(),image.simpleAttachmentMeshIndexCount()};
        key.attachmentAlphaMask=alphaMaskAttachments();
        key.alphaMaskAttachmentDrawMask=image.alphaMaskAttachmentDrawMask();
        key.alphaMaskAttachmentDraws=image.alphaMaskAttachmentDrawCount();
        key.alphaMaskAttachmentCutoffs=image.alphaMaskAttachmentCutoffs();
        if(indexedSourceBound) {
            const auto& batch=image.indexedAttachment();
            if(!indexedAllowed() || !batch.valid()) return {};
            key.planarWorldMask=false; key.planarWorldIndexed=!request.preserveDepth();
            key.indexedAttachment=true; key.nativeAttachmentRuns=image.simpleAttachmentNativeRunCount();
            key.nativeAlphaMaskRunMask=image.alphaMaskAttachmentDrawMask();
            key.nativeAlphaMaskRunCutoffs=image.alphaMaskAttachmentCutoffs();
            key.alphaMaskAttachmentDrawMask=batch.alphaMask()?1u:0u;
            key.alphaMaskAttachmentCutoffs={};
            if(batch.alphaMask()) key.alphaMaskAttachmentCutoffs[0]=batch.alphaCutoff();
        }
        return key;
    }
    firedodo_native::ImpostorWorldObservationKey exclusionKey() const noexcept { return exclusionKey(readyImage); }
    void armExclusion() noexcept {
        if(!observationEnabled) return;
        try {
            std::array<std::uintptr_t,2> roots{},bridges{};
            for(std::size_t at=0;at<simpleAttachments.count;++at) {
                auto* root=simpleAttachments.roots[at];
                roots[at]=reinterpret_cast<std::uintptr_t>(root);
                bridges[at]=reinterpret_cast<std::uintptr_t>(root && root->mDrawable?root->mDrawable->getSpatialBridge():nullptr);
            }
            // Only lifetime/source cookies survive updateGeom. Actual draw/face
            // proof is built later, after stateSort, inside the simple pass.
            exclusionArmed=exclusion.arm(exclusionKey(),request.readyFrame(),roots,bridges);
            if(!exclusionArmed) exclusionFailure="world-exclusion-arm-unavailable";
        } catch(...) { exclusionFailure="world-exclusion-arm-exception"; }
    }
    bool publishExclusion(bool finished=false,const char* failure=nullptr) noexcept {
        try {
            if(!observationEnabled || observationDirectory.empty()) return false;
            if(failure && !exclusionFailure) exclusionFailure=failure;
            const auto& s=exclusion.snapshot();
            using Result=firedodo_native::ImpostorWorldExclusionResult;
            const bool accepted=exclusionArmed && !exclusionFailure && s.result==Result::Pass &&
                (!indexedSourceBound || (indexedSourceWitnessSaved && indexedRetiredWitnessSaved));
            const char* status=s.result==Result::Fail?"fail":accepted?"pass":
                (finished || exclusionFailure || s.result==Result::Unavailable)?"unavailable":"pending";
            namespace report=firedodo_native::native_regression_report_detail;
            const auto array=[](const auto& values) { boost::json::array out; for(const auto value:values) out.push_back(value); return out; };
            boost::json::array roots;
            for(std::size_t at=0;at<simpleAttachments.count;++at) {
                const auto& mesh=simpleAttachments.mesh[at];
                boost::json::object rootValue{{"id",simpleAttachments.ids[at].asString()},
                    {"rootCookie",static_cast<std::uint64_t>(s.rootCookies[at])},
                    {"bridgeCookie",static_cast<std::uint64_t>(s.bridgeCookies[at])},
                    {"faces",static_cast<std::uint64_t>(simpleAttachments.faces[at])},
                    {"meshAsset",mesh.asset.asString()},{"sculptType",mesh.sculptType},{"requestedLOD",mesh.requestedLOD},
                    {"actualDetail",mesh.actualDetail},{"volumeCookie",static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(mesh.volume))}};
                if(hasMaskAttachments() || indexedSourceBound) rootValue["alphaMask"]=simpleAttachments.alphaMask[at];
                if(twoMaskRoots() || planarMask() || mixedAttachments() || indexedSourceBound || twoSimpleDepthPrims())
                    rootValue["draws"]=static_cast<std::uint64_t>(twoSimpleDepthPrims()?ordinaryRootDrawCount(at):indexedSourceBound?1:attachmentSourceTape.rootDraws()[at]);
                roots.push_back(std::move(rootValue));
            }
            const auto& key=s.source;
            boost::json::object sourceValue{{"identity",report::identity(key.identity)},
                {"sourceFrame",key.sourceFrame},{"avatarCookie",static_cast<std::uint64_t>(key.avatarCookie)},
                {"width",key.width},{"height",key.height},{"preserveDepth",key.preserveDepth},{"metadata",report::metadata(key.metadata)}};
            nativeWorldMaskReportFields(sourceValue,key);
            maskRootReportFields(sourceValue);
            boost::json::object value{{"schema",twoSimpleDepthPrims()?"firedodo-world-other-two-prim-depth-mode3-exclusion-v1":
                explicitOtherPerFacePrimMaskPlanar?(key.sourceRasterMode==3u?
                "firedodo-world-other-prim-mask-planar-mode3-exclusion-v1":"firedodo-world-other-prim-mask-planar-mode1-exclusion-v1"):
                explicitOtherPerFacePrimPlanar?(key.sourceRasterMode==3u?"firedodo-world-other-prim-planar-mode3-exclusion-v1":"firedodo-world-other-prim-planar-mode1-exclusion-v1"):
                explicitOtherPerFacePrimMaskDepth?(key.sourceRasterMode==1u?"firedodo-world-other-prim-mask-depth-mode1-exclusion-v1":"firedodo-world-other-prim-mask-depth-exclusion-v1"):
                explicitOtherPerFacePrimDepth?(key.sourceRasterMode==1u?"firedodo-world-other-prim-depth-mode1-exclusion-v1":"firedodo-world-other-prim-depth-exclusion-v1"):
                    indexedSourceBound?(request.preserveDepth()?"firedodo-world-indexed-impostor-exclusion-v1":"firedodo-world-planar-indexed-impostor-exclusion-v1"):mixedAttachments()?"firedodo-world-mixed-impostor-exclusion-v1":
                    planarMask()?"firedodo-world-planar-impostor-exclusion-v1":
                    twoMaskRoots()?"firedodo-world-impostor-exclusion-v3":
                    alphaMaskAttachments()?"firedodo-world-impostor-exclusion-v2":"firedodo-world-impostor-exclusion-v1"},
                {"status",status},{"targetExclusionAccepted",accepted},{"target",id.asString()},
                {"source",std::move(sourceValue)},
                {"mainFrame",s.mainFrame},{"roots",roots},{"collectorBegins",array(s.collectorBegins)},
                {"collectorEnds",array(s.collectorEnds)},{"collectorCompletions",array(s.collectorCompletions)},
                {"collectorOpen",array(s.collectorOpen)},{"targetRouteVisits",array(s.targetRouteVisits)},
                {"targetRouteMask",s.targetRouteMask},{"targetAvatarCandidates",array(s.targetAvatarCandidates)},
                {"foreignAvatarCandidates",array(s.foreignAvatarCandidates)},{"rootCullVisits",array(s.rootCullVisits)},
                {"rootCullMask",s.rootCullMask},{"foreignAttachmentCullVisits",s.foreignAttachmentCullVisits},
                {"targetSimpleCandidates",s.targetSimpleCandidates},{"foreignSimpleCandidates",s.foreignSimpleCandidates},
                {"simpleProofRanges",static_cast<std::uint64_t>(exclusionSimpleRanges)},
                {"simpleProofFaces",static_cast<std::uint64_t>(exclusionSimpleFaces)},
                {"targetBillboards",static_cast<std::uint64_t>(s.targetBillboards)},
                {"targetDepthBillboards",static_cast<std::uint64_t>(s.targetDepthBillboards)},
                {"sourceRetired",s.sourceRetired},{"consumerRetired",s.consumerRetired},{"mainSealed",s.mainSealed},
                {"mainAttachmentsUnchanged",s.mainAttachmentsUnchanged},{"finalObserved",s.finalObserved},
                {"finalComplete",s.finalComplete},{"finalRetired",s.finalRetired},
                {"finalAttachmentsUnchanged",s.finalAttachmentsUnchanged},{"hybridBackground",s.hybrid},
                {"diagnostic",s.diagnostic[0]?s.diagnostic.data():exclusionFailure?exclusionFailure:""},
                {"scope",twoSimpleDepthPrims()?
                    "One natural other system avatar with two supported static ordinary SIMPLE per-face prim roots; actual mode3 depth native candidate exclusion only":
                    explicitOtherPerFacePrimMaskPlanar?(key.sourceRasterMode==3u?
                    "One natural other system avatar with one supported static ordinary MASK per-face prim root; actual mode3 planar native candidate exclusion only":
                    "One natural other system avatar with one supported static ordinary MASK per-face prim root; actual mode1 planar native candidate exclusion only"):
                    explicitOtherPerFacePrimPlanar?(key.sourceRasterMode==3u?
                    "One natural other system avatar with one supported static ordinary SIMPLE per-face prim root; actual mode3 planar native candidate exclusion only":
                    "One natural other system avatar with one supported static ordinary SIMPLE per-face prim root; actual mode1 planar native candidate exclusion only"):
                    explicitOtherPerFacePrimMaskDepth?(key.sourceRasterMode==1u?
                    "One natural other system avatar with one supported static ordinary MASK per-face prim root; actual mode1 depth native candidate exclusion only":
                    "One natural other system avatar with one supported static ordinary MASK per-face prim root; depth native candidate exclusion only"):
                    explicitOtherPerFacePrimDepth?(key.sourceRasterMode==1u?
                        "One natural other system avatar with one supported static ordinary SIMPLE per-face prim root; actual mode1 depth native candidate exclusion only":
                        "One natural other system avatar with one supported static ordinary SIMPLE per-face prim root; depth native candidate exclusion only"):
                    mixedAttachments()?"One natural other system avatar with two supported static mesh roots, one plain diffuse SIMPLE and one ordinary alpha-mask; native candidate exclusion only":
                    planarMask()?"One natural other system avatar with one or two supported static ordinary alpha-mask mesh roots; planar native candidate exclusion only":
                    twoMaskRoots()?"One natural other system avatar with two supported static ordinary alpha-mask mesh roots; native candidate exclusion only":
                    alphaMaskAttachments()?"One natural other system avatar with one supported static ordinary alpha-mask mesh root; native candidate exclusion only":
                    "One natural other system avatar with one supported static opaque mesh root; native candidate exclusion only"},
                {"fullSceneParityStatus","not-measured"},{"visualStatus","not-evaluated"},
                {"renderedImageInputs",0},{"classificationOverride",false},{"renderingChanged",false}};
            if(indexedSourceBound) {
                value["indexedWitness"]=boost::json::object{{"source","indexed-source-inputs-manifest.json"},{"retired","indexed-retired-inputs-manifest.json"}};
                value["indexedSourceWitnessSaved"]=indexedSourceWitnessSaved;
                value["indexedRetiredWitnessSaved"]=indexedRetiredWitnessSaved;
                value["scope"]=request.preserveDepth()?
                    "One natural other system avatar with one supported static indexed SIMPLE or ordinary alpha-mask mesh root; depth native candidate exclusion only":
                    "One natural other system avatar with one supported static indexed SIMPLE or ordinary alpha-mask mesh root; planar native candidate exclusion only";
            }
            if(hasMaskAttachments()) {
                value["maskCollectorBegins"]=s.maskCollectorBegins; value["maskCollectorEnds"]=s.maskCollectorEnds;
                value["maskCollectorCompletions"]=s.maskCollectorCompletions; value["maskCollectorOpen"]=s.maskCollectorOpen;
                value["targetMaskCandidates"]=s.targetMaskCandidates; value["foreignMaskCandidates"]=s.foreignMaskCandidates;
                value["maskProofRanges"]=static_cast<std::uint64_t>(exclusionMaskRanges);
                value["maskProofFaces"]=static_cast<std::uint64_t>(exclusionMaskFaces);
            }
            std::string reason;
            const bool written=report::file(std::filesystem::path(observationDirectory)/"world-exclusion-report.json",
                boost::json::serialize(value)+"\n",&reason);
            if(finished) {
                LL_INFOS("Firedodo") << "NativeImpostorWorldExclusion COMPLETE status=" << status
                    << " sourceFrame=" << key.sourceFrame << " mainFrame=" << s.mainFrame
                    << " targetAvatarCandidates=" << s.targetAvatarCandidates[0]+s.targetAvatarCandidates[1]+s.targetAvatarCandidates[2]+s.targetAvatarCandidates[3]
                    << " targetSimpleCandidates=" << s.targetSimpleCandidates << " targetBillboards=" << s.targetBillboards
                    << " finalRetired=" << s.finalRetired << " reportSaved=" << written
                    << " directory=" << observationDirectory << " fullSceneParity=not-measured" << LL_ENDL;
                if(!exclusionNotified) {
                    exclusionNotified=true;
                    LLSD notice; notice["MESSAGE"]=std::string("Firedodo other-avatar duplicate geometry check: ")+
                        (!written?"UNAVAILABLE (report write failed)":accepted?"PASS":s.result==Result::Fail?"FAIL":"UNAVAILABLE")+
                        ". Report: "+observationDirectory+"/world-exclusion-report.json";
                    LLNotificationsUtil::add("SystemMessage",notice);
                }
            }
            return written;
        } catch(...) {
            LL_WARNS("Firedodo") << "NativeImpostorWorldExclusion unavailable stage=report-exception" << LL_ENDL;
            return false;
        }
    }

    bool publishObservation(bool finished=false,const char* failure=nullptr) noexcept {
        try {
        if(!observationEnabled || observationDirectory.empty()) return false;
        if(failure) observationDiagnostic=failure;
        const bool witness=!indexedSourceBound || (indexedSourceWitnessSaved && indexedRetiredWitnessSaved);
        const bool measured=witness && observationSavedGL && observationSavedNative && observationCompared &&
            observationComparison.valid && firedodo_native::validImpostorWorldObservationMain(observationKey,observationMain);
        const auto legacyStatus=firedodo_native::impostorWorldObservationParity(measured,observationComparison);
        const char* parity=firedodo_native::impostorWorldObservationParityName(legacyStatus);
        const bool shaderMeasured=witness && !shaderDepthFailure && shaderDepthSaved && observationSavedNative && shaderDepthCompared &&
            shaderDepthComparison.valid && firedodo_native::validImpostorWorldObservationMain(observationKey,observationMain);
        const auto shaderStatus=firedodo_native::impostorWorldObservationParity(shaderMeasured,shaderDepthComparison);
        const char* shaderParity=firedodo_native::impostorWorldObservationParityName(shaderStatus);
        namespace report=firedodo_native::native_regression_report_detail;
        boost::json::object key{{"identity",report::identity(observationKey.identity)},
            {"avatarCookie",static_cast<std::uint64_t>(observationKey.avatarCookie)},
            {"sourceFrame",observationKey.sourceFrame},{"width",observationKey.width},{"height",observationKey.height},
            {"preserveDepth",observationKey.preserveDepth},{"metadata",report::metadata(observationKey.metadata)}};
        nativeWorldMaskReportFields(key,observationKey);
        maskRootReportFields(key);
        boost::json::object value{{"schema",twoSimpleDepthPrims()?"firedodo-world-other-two-prim-depth-mode3-source-observation-v1":
            explicitOtherPerFacePrimMaskPlanar?(observationKey.sourceRasterMode==3u?
            "firedodo-world-other-prim-mask-planar-mode3-source-observation-v1":"firedodo-world-other-prim-mask-planar-mode1-source-observation-v1"):
            explicitOtherPerFacePrimPlanar?(observationKey.sourceRasterMode==3u?"firedodo-world-other-prim-planar-mode3-source-observation-v1":"firedodo-world-other-prim-planar-mode1-source-observation-v1"):
            explicitOtherPerFacePrimMaskDepth?(observationKey.sourceRasterMode==1u?"firedodo-world-other-prim-mask-depth-mode1-source-observation-v1":"firedodo-world-other-prim-mask-depth-source-observation-v1"):
            explicitOtherPerFacePrimDepth?(observationKey.sourceRasterMode==1u?"firedodo-world-other-prim-depth-mode1-source-observation-v1":"firedodo-world-other-prim-depth-source-observation-v1"):
                indexedSourceBound?(request.preserveDepth()?"firedodo-world-indexed-source-observation-v1":"firedodo-world-planar-indexed-source-observation-v1"):mixedAttachments()?"firedodo-world-mixed-source-observation-v1":
                planarMask()?"firedodo-world-planar-source-observation-v1":
                twoMaskRoots()?"firedodo-world-depth-source-observation-v3":
                alphaMaskAttachments()?"firedodo-world-depth-source-observation-v2":"firedodo-world-depth-source-observation-v1"},
            {"target",id.asString()},{"source",key},
            {"technicalStatus",measured?"observation-complete":finished?"unavailable":"pending"},
            {"sourceParityStatus",parity},{"fullSceneParityStatus","not-measured"},{"visualStatus","not-evaluated"},
            {"primarySourceReference","actual-GL-shader-depth"},{"primarySourceParityStatus",shaderParity},
            {"legacySourceParityDiagnostic",true},
            {"scope",twoSimpleDepthPrims()?
                "Exact same-source-identity atlas only, including the admitted explicit OTHER plain diffuse two-prim root set with actual mode3 source and depth consumer; no full-scene, target exclusion or attachment-geometry-witness acceptance":
                explicitOtherPerFacePrimMaskPlanar?(observationKey.sourceRasterMode==3u?
                "Exact same-source-identity atlas only, including the admitted explicit OTHER ordinary alpha-mask per-face prim with actual mode3 source and planar consumer; no full-scene, target exclusion or attachment-geometry-witness acceptance":
                "Exact same-source-identity atlas only, including the admitted explicit OTHER ordinary alpha-mask per-face prim with actual mode1 source and planar consumer; no full-scene, target exclusion or attachment-geometry-witness acceptance"):
                explicitOtherPerFacePrimPlanar?(observationKey.sourceRasterMode==3u?
                "Exact same-source-identity atlas only, including the admitted explicit OTHER plain diffuse prim with actual mode3 source and planar consumer; no full-scene, target exclusion or attachment-geometry-witness acceptance":
                "Exact same-source-identity atlas only, including the admitted explicit OTHER plain diffuse prim with actual mode1 source and planar consumer; no full-scene, target exclusion or attachment-geometry-witness acceptance"):
                explicitOtherPerFacePrimMaskDepth?(observationKey.sourceRasterMode==1u?
                "Exact same-source-identity atlas only, including the admitted explicit OTHER ordinary alpha-mask per-face prim with actual mode1 source; no full-scene, target exclusion or attachment-geometry-witness acceptance":
                "Exact same-source-identity atlas only, including the admitted explicit OTHER ordinary alpha-mask per-face prim; no full-scene, target exclusion or attachment-geometry-witness acceptance"):
                explicitOtherPerFacePrimDepth?(observationKey.sourceRasterMode==1u?
                "Exact same-source-identity atlas only, including the admitted explicit OTHER plain diffuse prim with actual mode1 source; no full-scene, target exclusion or attachment-geometry-witness acceptance":
                "Exact same-source-identity atlas only, including the admitted explicit OTHER plain diffuse prim; no full-scene, target exclusion or attachment-geometry-witness acceptance"):
                "Exact same-source-identity atlas only, including the admitted mesh; no full-scene, target exclusion or attachment-geometry-witness acceptance"},
            {"readyFrame",observationMain.readyFrame},{"mainFrame",observationMain.mainFrame},
            {"targetDraws",static_cast<std::uint64_t>(observationMain.targetDraws)},
            {"naturalImpostor",observationMain.naturalImpostor},{"attachmentsUnchanged",observationMain.attachmentsUnchanged},
            {"sourceLeaseRetired",observationMain.sourceLeaseRetired},{"consumerRetired",observationMain.consumerRetired},
            {"depthCamera",observationMain.depthCamera},{"glSourceSaved",observationSavedGL},
            {"nativeRecordAttempted",observationRecordAttempted},
            {"nativeRecordHRESULT",static_cast<std::int64_t>(observationRecordResult)},
            {"nativeCopyHRESULT",static_cast<std::int64_t>(observationCopyResult)},
            {"nativeSourceSaved",observationSavedNative},{"sourceCompared",measured},
            {"sourceComparison",report::comparison(observationComparison)},
            {"legacyDepthTransfer","GL_DEPTH_COMPONENT/GL_FLOAT texture readback; original files and comparison retained"},
            {"shaderDepthTransfer","GL texelFetch into private R32F, then GL_RED/GL_FLOAT"},
            {"shaderDepthReferencePrefix","gl-texelfetch-source"},
            {"shaderDepthSourceSaved",shaderDepthSaved},{"shaderDepthSourceCompared",shaderMeasured},
            {"shaderDepthSourceParityStatus",shaderParity},
            {"shaderDepthSourceComparison",report::comparison(shaderDepthComparison)},
            {"shaderDepthDiagnostic",shaderDepthFailure?shaderDepthFailure:shaderDepthDiagnostic.c_str()},
            {"sourceComparisonBounds",boost::json::object{{"color",boost::json::array{.0041f,.0041f,.00006f}},
                {"colorMismatchOperator",">="},{"depthD24Steps",2},{"depthMismatchOperator",">"}}},
            {"diagnostic",observationDiagnostic},{"renderedImageInputs",0},{"classificationOverride",false},
            {"sourceDirectory",observationDirectory}};
        if(indexedSourceBound) {
            value["indexedWitness"]=boost::json::object{{"source","indexed-source-inputs-manifest.json"},{"retired","indexed-retired-inputs-manifest.json"}};
            value["indexedSourceWitnessSaved"]=indexedSourceWitnessSaved;
            value["indexedRetiredWitnessSaved"]=indexedRetiredWitnessSaved;
        }
        std::string reason;
        const bool written=report::file(std::filesystem::path(observationDirectory)/"world-source-report.json",
            boost::json::serialize(value)+"\n",&reason);
        if(!written) LL_WARNS("Firedodo") << "NativeImpostorWorldSourceObservation REPORT_FAIL reason=" << reason << LL_ENDL;
        if(finished) {
            LL_INFOS("Firedodo") << "NativeImpostorWorldSourceObservation COMPLETE sourceFrame=" << observationKey.sourceFrame
                << " mainFrame=" << observationMain.mainFrame << " primarySourceParity=" << shaderParity
                << " sourceReference=actual-GL-shader-depth legacySourceParityDiagnostic=" << parity << " sourceParity=" << parity
                << " shaderDepthSourceParity=" << shaderParity << " reportSaved=" << written
                << " diagnostic=" << observationDiagnostic << " directory=" << observationDirectory
                << " fullSceneParity=not-measured renderedImageInputs=0" << LL_ENDL;
            if(!observationNotified) {
                observationNotified=true;
                LLSD message; message["MESSAGE"]=firedodo_native::impostorWorldObservationNotice(written,shaderStatus,legacyStatus)+
                    " Report: "+observationDirectory+"/world-source-report.json";
                LLNotificationsUtil::add("SystemMessage",message);
            }
        }
        return written;
        } catch(...) {
            LL_WARNS("Firedodo") << "NativeImpostorWorldSourceObservation unavailable stage=report-exception" << LL_ENDL;
            return false;
        }
    }
};
inline bool nativeWorldExclusionActive(const NativeImpostorWorldPreparationOwner* owner)
{
    return owner && owner->exclusionArmed && nativeImpostorWorldViewScope() &&
        owner->request.activeRenderFrame(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(owner->lifetime));
}
inline bool nativeWorldMaskDrawOwnership(const firedodo_impostor_viewer_detail::SimpleAttachmentSetProof& proof,
    const firedodo_impostor_viewer_detail::SimpleAttachmentProof::Draw& draw,std::size_t& root,std::uint32_t& faceMask)
{
    root=0; faceMask=0;
    const auto* selected=proof.rootForDraw(draw.info);
    if(!selected || !proof.roots.count || proof.roots.count>2) return false;
    for(;root<proof.roots.count;++root) if(proof.roots.roots[root]==selected) break;
    if(root>=proof.roots.count || !proof.roots.faces[root] || proof.roots.faces[root]>8 ||
       !proof.proofs[root].drawable || proof.proofs[root].root!=selected) return false;
    const auto* drawable=proof.proofs[root].drawable;
    for(const auto& face:draw.faces) {
        std::size_t at=0;
        for(;at<proof.roots.faces[root];++at) if(drawable->getFace(static_cast<S32>(at))==face.face) break;
        if(at>=proof.roots.faces[root]) return false;
        const auto bit=std::uint32_t(1)<<at;
        if(faceMask&bit) return false;
        faceMask|=bit;
    }
    return faceMask!=0;
}
inline bool nativeAttachmentMaterialOwnership(const firedodo_impostor_viewer_detail::SimpleAttachmentSetProof& proof,
    const firedodo_impostor_viewer_detail::SimpleAttachmentProof::Draw& draw,std::size_t& root,std::uint32_t& faceMask)
{
    root=0; faceMask=0;
    const auto* selected=proof.rootForDraw(draw.info);
    if(!selected || !proof.roots.count || proof.roots.count>2 || draw.indexed) return false;
    for(;root<proof.roots.count;++root) if(proof.roots.roots[root]==selected) break;
    if(root>=proof.roots.count || !proof.roots.faces[root] || proof.roots.faces[root]>8) return false;
    // Authoring TE indices remain stable even if drawable face traversal changes.
    for(const auto& face:draw.faces) {
        if(!face.face || face.teOffset<0 || static_cast<std::size_t>(face.teOffset)>=proof.roots.faces[root] ||
           face.face->getTEOffset()!=face.teOffset || face.face->getViewerObject()!=selected) return false;
        const auto bit=std::uint32_t(1)<<face.teOffset;
        if(faceMask&bit) return false;
        faceMask|=bit;
    }
    return faceMask!=0;
}
inline bool nativeAttachmentMaterialIds(const firedodo_native::GrassSnapshot& snapshot,std::array<std::uint64_t,8>& ids)
{
    ids={};
    const auto& draws=snapshot.draws(); const auto& images=snapshot.textures();
    if(draws.empty() || draws.size()>ids.size()) return false;
    for(std::size_t at=0;at<draws.size();++at) {
        if(draws[at].textureIndex>=images.size()) return false;
        ids[at]=images[draws[at].textureIndex].resource;
        if(!ids[at]) return false;
    }
    return true;
}
template<class Owner>
inline bool nativeOrdinaryAttachmentMaterialsCurrent(const Owner& owner,const firedodo_native::NativeImpostorAtlasImage& image)
{
    if(owner.ordinaryMaterialRejected || !image.valid() || image.indexedAttachment().enabled() ||
       !owner.ordinaryMaterialMap.bound() || image.simpleAttachmentDrawCount()!=image.simpleAttachmentNativeRunCount()) return false;
    std::array<std::uint64_t,8> ids{};
    const auto count=image.simpleAttachmentDrawCount();
    if(!count || count>ids.size()) return false;
    for(std::size_t at=0;at<count;++at) {
        const auto* material=image.simpleAttachmentMaterial(at);
        if(!material || !owner.ordinaryMaterialImages[at]) return false;
        ids[at]=material->resource;
    }
    return owner.ordinaryMaterialMap.matchesSourceMaterials(ids,count,image.alphaMaskAttachmentDrawMask());
}
inline bool nativeWorldPrimMaterialsCurrent(const NativeImpostorWorldPreparationOwner& owner,
    const firedodo_impostor_viewer_detail::SimpleAttachmentSetProof& proof);
inline bool nativeWorldSimpleProofCurrent(const NativeImpostorWorldPreparationOwner& owner,
    const firedodo_impostor_viewer_detail::SimpleAttachmentSetProof& proof)
{
    if(!nativeImpostorCurrentAttachmentsMatch(owner.id,owner.lifetime,owner.simpleAttachments,owner.mixedAttachments(),false,false,
        owner.simplePerFacePrimPermission(),owner.maskPerFacePrimPermission()) ||
       !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,owner.simpleAttachments)) return false;
    auto* object=gObjectList.findObject(owner.id); auto* avatar=object?object->asAvatar():nullptr;
    if(!avatar || avatar!=owner.lifetime || !avatar->isImpostor() || !proof.owner(*avatar)) return false;
    if(owner.indexedSourceBound) {
        const auto& batch=owner.readyImage.indexedAttachment();
        const auto& armed=owner.exclusion.snapshot();
        const auto& current=proof.proofs[0];
        if(!owner.indexedAllowed() || !batch.valid() || proof.draws.size()!=1 ||
           reinterpret_cast<std::uintptr_t>(current.root)!=armed.rootCookies[0] ||
           reinterpret_cast<std::uintptr_t>(current.bridge)!=armed.bridgeCookies[0] ||
           !firedodo_native::sameImpostorWorldObservationKey(owner.attachmentSourceKey,owner.exclusionKey())) return false;
        const auto& draw=proof.draws[0];
        if(!draw.indexed || !proof.matches(draw) || draw.palette!=owner.indexedPalette || draw.paletteIds!=owner.indexedPaletteIds ||
           draw.alphaMask!=batch.alphaMask() || !firedodoImpostorAlphaMaskCutoffMatches(draw.minimumAlpha,batch.alphaCutoff())) return false;
        for(unsigned slot=0;slot<2;++slot)
            if(!draw.palette[slot] || draw.palette[slot]->getTexName()!=owner.indexedTextureNames[slot]) return false;
        firedodo_native::ImpostorIndexedAttachmentStream stream;
        return firedodo_impostor_viewer_detail::captureSimpleIndexedAttachmentStream(draw,stream) &&
            firedodo_native::impostorIndexedAttachmentStreamMatchesTopology(stream,batch);
    }
    for(std::size_t root=0;root<proof.roots.count;++root) {
        const auto& part=proof.proofs[root];
        const auto& armed=owner.exclusion.snapshot();
        if(owner.perFacePrimProfile() ?
            (reinterpret_cast<std::uintptr_t>(part.root)!=owner.ordinaryRootCookies[root] ||
             reinterpret_cast<std::uintptr_t>(part.bridge)!=owner.ordinaryBridgeCookies[root]) :
            (reinterpret_cast<std::uintptr_t>(part.root)!=armed.rootCookies[root] ||
             reinterpret_cast<std::uintptr_t>(part.bridge)!=armed.bridgeCookies[root])) return false;
        if(!part.group(part.spatialGroup) || !part.drawable || part.drawable->getNumFaces()!=static_cast<S32>(proof.roots.faces[root]))
            return false;
        std::size_t draws=0;
        for(const auto& pass:part.spatialGroup->mDrawMap) draws+=pass.second.size();
        if(draws!=part.draws.size()) return false;
        for(const auto& draw:part.draws) {
            // Establish current LLPointer/face membership before dereferencing
            // any borrowed range saved at this same synchronous pass boundary.
            bool present=false;
            for(const auto& pass:part.spatialGroup->mDrawMap)
                for(const auto& current:pass.second) present|=current.get()==draw.info;
            if(!present) return false;
            if(draw.info->mVertexBuffer.get()!=draw.buffer) return false;
            for(const auto& face:draw.faces) {
                bool current=false;
                for(S32 at=0;at<part.drawable->getNumFaces();++at) current|=part.drawable->getFace(at)==face.face;
                if(!current) return false;
            }
            if(!part.matches(draw)) return false;
        }
    }
    if(owner.perFacePrimProfile() && (!owner.perFacePrimSourceAccepted ||
       !nativeWorldPrimMaterialsCurrent(owner,proof))) return false;
    if(owner.hasMaskAttachments()) {
        if(!owner.attachmentSourceKey.valid() || proof.draws.size()!=owner.attachmentSourceKey.metadata.geometry.draws ||
           !firedodo_native::sameImpostorWorldObservationKey(owner.attachmentSourceKey,owner.exclusionKey())) return false;
        firedodo_native::ImpostorWorldMaskSourceTape current;
        const bool configured=owner.mixedAttachments()?current.configureMixed(proof.roots.faces,proof.roots.alphaMask):
            current.configure(proof.roots.count,proof.roots.faces);
        if(!configured) return false;
        // Revalidate current face ownership in family order. This is not a
        // reconstruction of the source's historical physical draw sequence.
        for(const bool masked:{false,true}) for(const auto& draw:proof.draws) if(draw.alphaMask==masked) {
            std::size_t root=0; std::uint32_t faceMask=0;
            if(!nativeWorldMaskDrawOwnership(proof,draw,root,faceMask) ||
               !current.record(root,faceMask,draw.minimumAlpha,draw.alphaMask)) return false;
        }
        if(!owner.attachmentSourceTape.sameFaceOwnership(current)) return false;
    }
    return true;
}
inline bool nativeWorldObservedAttachmentsCurrent(const NativeImpostorWorldPreparationOwner& owner)
{
    if(!nativeImpostorCurrentAttachmentsMatch(owner.id,owner.lifetime,owner.simpleAttachments,owner.mixedAttachments(),false,false,
        owner.simplePerFacePrimPermission(),owner.maskPerFacePrimPermission())) return false;
    if(!owner.hasMaskAttachments() && !owner.indexedSourceBound && !owner.perFacePrimProfile()) return true;
    auto* object=gObjectList.findObject(owner.id); auto* avatar=object?object->asAvatar():nullptr;
    firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
    return (owner.perFacePrimProfile() || owner.exclusionArmed) && avatar && avatar==owner.lifetime &&
        proof.build(*avatar,owner.mixedAttachments(),false,false,owner.indexedSourceBound,false,owner.simplePerFacePrimPermission(),owner.maskPerFacePrimPermission()) &&
        nativeWorldSimpleProofCurrent(owner,proof);
}
inline bool nativeBindWorldPrimSource(NativeImpostorWorldPreparationOwner& owner,
    const firedodo_native::ImpostorGenerationSource& source)
{
    using namespace firedodo_native;
    const auto count=source.simpleAttachment.draws().size();
    const auto raster=selectImpostorAvatarSourceRaster(source.avatar,source.view);
    std::array<std::uint64_t,8> ids{};
    if(!owner.simplePerFacePrimPermission() || !owner.perFacePrimRequestMatches() || owner.maskPerFacePrimPermission() || owner.ordinaryMaterialRejected || owner.attachmentSourceKey.valid() ||
       owner.ordinarySourceRasterMode || owner.ordinarySourceRasterViewport ||
       source.indexedAttachment.enabled() || !source.depthCamera.enabled ||
       !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootRasterAllowed(
           owner.explicitOtherPerFacePrimDepth,owner.request.preserveDepth(),owner.simpleAttachments.count,
           static_cast<std::uint32_t>(raster.mode),raster.viewport) ||
       owner.simpleAttachments.meshCount() || owner.hasMaskAttachments() ||
       !owner.simpleAttachments.hasPerFacePrimTextures() || count<2*owner.simpleAttachments.count ||
       count>8 || count>owner.simpleAttachments.faces[0]+owner.simpleAttachments.faces[1] ||
       source.avatar.identity().frame!=owner.request.sourceFrame() || source.census.simpleAttachmentDraws!=count ||
       source.census.simpleAttachmentMeshRoots || source.census.simpleAttachmentMeshDraws ||
       source.census.simpleAttachmentMeshVertices || source.census.simpleAttachmentMeshIndices ||
       source.simpleAttachmentMeshDrawMask || source.census.alphaMaskAttachmentDraws || source.simpleAttachmentAlphaMaskDrawMask ||
       source.simpleAttachmentStates.size()!=count ||
       !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRasterSelectionAllowed(false,
           static_cast<std::uint32_t>(raster.mode),raster.viewport,source.view.width,source.view.height) ||
       (owner.explicitOtherPerFacePrimPlanar &&
           !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarRasterAllowed(true,true,false,true,true,
               owner.request.preserveDepth(),static_cast<std::uint32_t>(raster.mode),raster.viewport,source.view.width,source.view.height)) ||
       (raster.mode==ImpostorAvatarRasterMode::ViewportSnap &&
           selectImpostorSourceSamplingPolicy(ImpostorSourceSamplingPolicy::Auto,true,static_cast<float>(raster.viewport),false)!=
               ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1) ||
       !nativeAttachmentMaterialIds(source.simpleAttachment,ids)) return false;
    for(std::size_t at=0;at<count;++at) {
        const auto cutoff=source.simpleAttachmentStates[at].minimumAlpha;
        if(cutoff!=0.f || std::signbit(cutoff) || !owner.ordinaryMaterialImages[at]) return false;
    }
    for(std::size_t root=0;root<owner.ordinaryRootCookies.size();++root)
        if(root<owner.simpleAttachments.count?(!owner.ordinaryRootCookies[root] || !owner.ordinaryBridgeCookies[root]):
           (owner.ordinaryRootCookies[root] || owner.ordinaryBridgeCookies[root])) return false;
    if(!owner.ordinaryMaterialMap.bindSourceMaterials(ids,count,0)) return false;
    ImpostorWorldObservationKey key;
    key.identity={source.identity.avatar,source.identity.resource,source.identity.generation,source.identity.backend};
    key.sourceFrame=source.avatar.identity().frame; key.avatarCookie=reinterpret_cast<std::uintptr_t>(owner.lifetime);
    key.width=source.view.width; key.height=source.view.height; key.preserveDepth=owner.request.preserveDepth();
    key.explicitOtherPerFacePrimDepth=owner.explicitOtherPerFacePrimDepth;
    key.explicitOtherPerFacePrimPlanar=owner.explicitOtherPerFacePrimPlanar;
    key.sourceRasterMode=static_cast<std::uint32_t>(raster.mode);
    key.metadata.rootCount=owner.simpleAttachments.count; key.metadata.rootFaces=owner.simpleAttachments.faces;
    key.metadata.geometry={count,source.simpleAttachment.vertices().size(),source.simpleAttachment.indices().size(),0,0,0};
    if(!key.valid()) return false;
    owner.attachmentSourceKey=key;
    owner.ordinarySourceRasterMode=static_cast<std::uint32_t>(raster.mode);
    owner.ordinarySourceRasterViewport=raster.viewport;
    return true;
}
inline bool nativeBindWorldMaskPrimSource(NativeImpostorWorldPreparationOwner& owner,
    const firedodo_native::ImpostorGenerationSource& source)
{
    using namespace firedodo_native;
    const auto count=source.simpleAttachment.draws().size();
    const auto raster=selectImpostorAvatarSourceRaster(source.avatar,source.view);
    std::array<std::uint64_t,8> ids{};
    if(!owner.maskPerFacePrimPermission() || !owner.perFacePrimRequestMatches() || owner.simplePerFacePrimPermission() ||
       owner.ordinaryMaterialRejected || owner.attachmentSourceRejected || owner.attachmentSourceKey.valid() ||
       owner.ordinarySourceRasterMode || owner.ordinarySourceRasterViewport ||
       source.indexedAttachment.enabled() || !source.depthCamera.enabled ||
       owner.simpleAttachments.count!=1 || owner.simpleAttachments.meshCount() || !owner.alphaMaskAttachments() ||
       !owner.simpleAttachments.hasPerFacePrimTextures() || count<2 || count>owner.simpleAttachments.faces[0] ||
       source.avatar.identity().frame!=owner.request.sourceFrame() || source.census.simpleAttachmentDraws!=count ||
       source.census.simpleAttachmentMeshRoots || source.census.simpleAttachmentMeshDraws ||
       source.census.simpleAttachmentMeshVertices || source.census.simpleAttachmentMeshIndices || source.simpleAttachmentMeshDrawMask ||
       !owner.attachmentSourceTape.complete() || owner.attachmentSourceTape.drawCount()!=count ||
       owner.attachmentSourceTape.maskDrawCount()!=count || source.census.alphaMaskAttachmentDraws!=count ||
       source.simpleAttachmentAlphaMaskDrawMask!=((1u<<static_cast<unsigned>(count))-1u) ||
       source.simpleAttachmentAlphaMaskDrawMask!=owner.attachmentSourceTape.drawAlphaMaskBits() ||
       source.simpleAttachmentStates.size()!=count ||
       !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRasterSelectionAllowed(true,
           static_cast<std::uint32_t>(raster.mode),raster.viewport,source.view.width,source.view.height) ||
       (owner.explicitOtherPerFacePrimMaskPlanar &&
        !firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimMaskPlanarRasterAllowed(true,true,false,true,true,
            owner.request.preserveDepth(),static_cast<std::uint32_t>(raster.mode),raster.viewport,source.view.width,source.view.height)) ||
       !nativeAttachmentMaterialIds(source.simpleAttachment,ids)) return false;
    ImpostorWorldObservationKey key;
    key.identity={source.identity.avatar,source.identity.resource,source.identity.generation,source.identity.backend};
    key.sourceFrame=source.avatar.identity().frame; key.avatarCookie=reinterpret_cast<std::uintptr_t>(owner.lifetime);
    key.width=source.view.width; key.height=source.view.height; key.preserveDepth=owner.request.preserveDepth();
    key.explicitOtherPerFacePrimMaskDepth=owner.explicitOtherPerFacePrimMaskDepth;
    key.explicitOtherPerFacePrimMaskPlanar=owner.explicitOtherPerFacePrimMaskPlanar;
    key.sourceRasterMode=static_cast<std::uint32_t>(raster.mode);
    key.metadata.rootCount=1; key.metadata.rootFaces=owner.simpleAttachments.faces;
    key.metadata.geometry={count,source.simpleAttachment.vertices().size(),source.simpleAttachment.indices().size(),0,0,0};
    key.attachmentAlphaMask=true; key.alphaMaskAttachmentDraws=count;
    key.alphaMaskAttachmentDrawMask=source.simpleAttachmentAlphaMaskDrawMask;
    for(std::size_t at=0;at<count;++at) {
        const auto cutoff=source.simpleAttachmentStates[at].minimumAlpha;
        if(std::signbit(cutoff) || !owner.ordinaryMaterialImages[at] ||
           !firedodoImpostorAlphaMaskCutoffMatches(cutoff,source.simpleAttachment.draws()[at].alphaCutoff)) return false;
        key.alphaMaskAttachmentCutoffs[at]=cutoff;
    }
    if(!key.valid() || !owner.attachmentSourceTape.matchesDrawCutoffs(key.alphaMaskAttachmentCutoffs,count) ||
       !owner.ordinaryMaterialMap.bindSourceMaterials(ids,count,key.alphaMaskAttachmentDrawMask)) return false;
    owner.attachmentSourceKey=key;
    owner.ordinarySourceRasterMode=static_cast<std::uint32_t>(raster.mode);
    owner.ordinarySourceRasterViewport=raster.viewport;
    return true;
}
inline bool nativeBindWorldIndexedSource(NativeImpostorWorldPreparationOwner& owner,LLVOAvatar& avatar,
    const firedodo_native::ImpostorGenerationSource& source)
{
    using namespace firedodo_native;
    firedodo_impostor_viewer_detail::SimpleAttachmentSetProof proof;
    ImpostorIndexedAttachmentStream stream;
    if(owner.indexedSourceBound || !owner.indexedAllowed() || !avatar.isImpostor() || avatar.isSelf() ||
       !source.valid() || !source.indexedAttachment.enabled() || !source.depthCamera.enabled ||
       source.avatar.identity().frame!=owner.request.sourceFrame() ||
       !proof.build(avatar,false,false,false,true) || !proof.owner(avatar) || proof.draws.size()!=1 ||
       !sameFiredodoImpostorSimpleAttachmentRoots(proof.roots,owner.simpleAttachments)) return false;
    const auto& draw=proof.draws[0]; const auto& batch=source.indexedAttachment;
    if(!draw.indexed || !proof.matches(draw) || draw.alphaMask!=batch.alphaMask() ||
       !firedodoImpostorAlphaMaskCutoffMatches(draw.minimumAlpha,batch.alphaCutoff()) ||
       !firedodo_impostor_viewer_detail::captureSimpleIndexedAttachmentStream(draw,stream) ||
       !impostorIndexedAttachmentStreamMatchesSource(stream,batch)) return false;
    ImpostorWorldObservationKey key;
    key.identity={source.identity.avatar,source.identity.resource,source.identity.generation,source.identity.backend};
    key.sourceFrame=source.avatar.identity().frame; key.avatarCookie=reinterpret_cast<std::uintptr_t>(owner.lifetime);
    key.width=source.view.width; key.height=source.view.height; key.preserveDepth=owner.request.preserveDepth();
    key.indexedAttachment=true; key.planarWorldIndexed=!key.preserveDepth;
    key.metadata.rootCount=key.metadata.meshRoots=1; key.metadata.rootFaces=owner.simpleAttachments.faces;
    key.metadata.geometry={source.census.simpleAttachmentDraws,source.simpleAttachment.vertices().size(),
        source.simpleAttachment.indices().size(),source.census.simpleAttachmentMeshDraws,
        source.census.simpleAttachmentMeshVertices,source.census.simpleAttachmentMeshIndices};
    key.attachmentAlphaMask=batch.alphaMask(); key.alphaMaskAttachmentDrawMask=batch.alphaMask()?1u:0u;
    key.alphaMaskAttachmentDraws=source.census.alphaMaskAttachmentDraws;
    if(batch.alphaMask()) key.alphaMaskAttachmentCutoffs[0]=batch.alphaCutoff();
    key.nativeAttachmentRuns=source.simpleAttachmentNativeRunCount(); key.nativeAlphaMaskRunMask=source.simpleAttachmentAlphaMaskDrawMask;
    if(source.simpleAttachmentStates.size()>key.nativeAlphaMaskRunCutoffs.size()) return false;
    if(batch.alphaMask()) for(std::size_t at=0;at<source.simpleAttachmentStates.size();++at)
        key.nativeAlphaMaskRunCutoffs[at]=source.simpleAttachmentStates[at].minimumAlpha;
    if(!key.valid()) return false;
    owner.indexedPalette=draw.palette; owner.indexedPaletteIds=draw.paletteIds;
    for(unsigned slot=0;slot<2;++slot) owner.indexedTextureNames[slot]=draw.palette[slot]->getTexName();
    owner.attachmentSourceKey=key; owner.indexedSourceBound=true;
    return true;
}
inline LLVOAvatar* nativeImpostorWorldAvatar(const LLUUID& id,const void* lifetime,const char** diagnostic=nullptr,
    bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false)
{
    if(diagnostic) *diagnostic=nullptr;
    const auto reject=[&](const char* reason)->LLVOAvatar* { if(diagnostic) *diagnostic=reason; return nullptr; };
    auto* object=gObjectList.findObject(id);
    auto* avatar=object?object->asAvatar():nullptr;
    if(!avatar || avatar!=lifetime) return reject("world-warm-avatar-lookup-or-lifetime");
    if(avatar->isDead() || avatar->isSelf() || avatar->mIsDummy || avatar->isUIAvatar() || avatar->isControlAvatar())
        return reject("world-warm-avatar-kind-or-lifetime");
    if(!avatar->isBuilt() || !avatar->isFullyLoaded()) return reject("world-warm-avatar-not-loaded");
    if(!avatar->isImpostor()) return reject("world-warm-avatar-not-natural-impostor");
    if(avatar->isVisuallyMuted() || avatar->isTooComplex() || avatar->isRlvSilhouette() ||
       avatar->getOverallAppearance()!=LLVOAvatar::AOA_NORMAL) return reject("world-warm-avatar-appearance");
    FiredodoImpostorSimpleAttachmentRoots roots; const char* attachmentReason=nullptr;
    if(!firedodoImpostorSimpleAttachmentsPolicy(*avatar,roots,&attachmentReason,!(allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims),
        false,false,allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims)) return reject(attachmentReason);
    // The new family is restricted to at most two ordinary static mesh roots. Existing
    // opaque routes retain their earlier policy and evidence contract.
    if(roots.hasFamily(true) && !allowExplicitOtherMaskPerFacePrims && (roots.count>2 || roots.meshCount()!=roots.count))
        return reject("world-warm-alpha-mask-requires-one-or-two-plain-diffuse-mesh-roots");
    return avatar;
}
struct NativeImpostorSelfSceneOwner
{
    firedodo_native::ImpostorSelfSceneRequest request;
    bool simpleAttachmentMainReported=false,simpleAttachmentMainFailed=false;
    firedodo_native::ImpostorSimpleAttachmentMainTicket simpleAttachmentMainTicket;
    firedodo_native::ImpostorSimpleAttachmentMainStats simpleAttachmentMainStats;
    firedodo_native::ImpostorSimpleAttachmentMainCapture mixedMainCapture;
    firedodo_native::ImpostorWorldMaskSourceTape mixedSourceTape;
    firedodo_native::ImpostorSimpleAttachmentMainTicket mixedSourceTicket;
    bool mixedMainArmed=false,mixedSourceRejected=false;
    bool indexedSourceBound=false;
    firedodo_native::ImpostorAttachmentMaterialMap ordinaryMaterialMap;
    std::array<U32,8> ordinaryMaterialImages{};
    bool ordinaryMaterialRejected=false;
    bool explicitSelfPerFacePrims=false,perFacePrimSourceAccepted=false;
    firedodo_native::ImpostorIdentity indexedIdentity;
    firedodo_native::Id indexedSourceFrame=0;
    std::size_t indexedNativeRuns=0;
    std::array<LLViewerTexture*,2> indexedPalette{};
    std::array<LLUUID,2> indexedPaletteIds{};
    std::array<U32,2> indexedTextureNames{};
    FiredodoImpostorSimpleAttachmentRoots simpleAttachments;
    LLUUID id;
    const void* lifetime=nullptr;
    LLSD sky,water;
    std::array<float,10> camera{};
    firedodo_native::NativeImpostorAtlasImage readyImage;
    firedodo_native::ImpostorIdentity observationIdentity;
    std::string observationDirectory;
    U64 overrideFrame=0;
    bool mainCaptured=false,sunShadowPermutation=false,contactShadows=false,preserveDepth=false,modern=false;
    S32 probeLevel=0;
    firedodo_native::ImpostorSourceEnvironmentPolicy sourceEnvironment;
    bool mixedAttachments() const noexcept { return simpleAttachments.mixedFamilies(); }
    bool indexedImageMatches(const firedodo_native::NativeImpostorAtlasImage& image) const {
        if(!image.valid()) return false;
        const auto& batch=image.indexedAttachment();
        if(!indexedSourceBound) return !batch.enabled();
        return batch.valid() && simpleAttachments.count==1 && simpleAttachments.meshCount()==1 && !mixedAttachments() &&
            firedodo_native::sameImpostorIdentity(indexedIdentity,image.identity()) && image.sourceFrame()==indexedSourceFrame &&
            image.simpleAttachmentDrawCount()==1 && image.simpleAttachmentMeshDrawCount()==1 &&
            image.simpleAttachmentNativeRunCount()==indexedNativeRuns && indexedNativeRuns==batch.runs().size() &&
            image.alphaMaskAttachmentDrawCount()==(batch.alphaMask()?1u:0u) && batch.alphaMask()==simpleAttachments.alphaMask[0];
    }
    firedodo_native::ImpostorSimpleAttachmentMainTicket mixedTicket(firedodo_native::Id mainFrame,
        firedodo_native::Id sourceFrame,const firedodo_native::ImpostorIdentity& identity,std::size_t draws,
        std::uint32_t mask,const std::array<float,8>& cutoffs) const {
        firedodo_native::ImpostorSimpleAttachmentMainTicket ticket;
        if(!mixedAttachments()) return ticket;
        ticket.mainFrame=mainFrame; ticket.sourceFrame=sourceFrame; ticket.identity=identity;
        ticket.avatarCookie=reinterpret_cast<std::uintptr_t>(lifetime); ticket.mixedFamilies=true;
        ticket.preserveDepth=preserveDepth; ticket.rootAlphaMask=simpleAttachments.alphaMask;
        ticket.sourceDraws=draws; ticket.sourceRootDraws=mixedSourceTape.rootDraws();
        ticket.sourceAlphaMaskDrawMask=mask; ticket.sourceAlphaMaskCutoffs=cutoffs;
        for(std::size_t root=0;root<simpleAttachments.count;++root) {
            ticket.attachmentCookies[root]=reinterpret_cast<std::uintptr_t>(simpleAttachments.roots[root]);
            ticket.rootFaces[root]=simpleAttachments.faces[root]; ticket.expectedFaces+=simpleAttachments.faces[root];
        }
        return ticket;
    }
    bool bindMixedSource(const firedodo_native::ImpostorGenerationSource& source) {
        if(!mixedAttachments()) return true;
        const auto draws=source.simpleAttachment.draws().size();
        if(mixedSourceRejected || mixedSourceTicket.valid() || !mixedSourceTape.complete() ||
           draws!=mixedSourceTape.drawCount() || !draws || draws>8 || source.simpleAttachmentStates.size()!=draws ||
           source.avatar.identity().frame!=request.sourceFrame() || !source.depthCamera.enabled ||
           source.census.simpleAttachmentDraws!=draws || source.census.simpleAttachmentMeshRoots!=2 ||
           source.simpleAttachmentMeshDrawMask!=(std::uint32_t(1)<<draws)-1u ||
           source.census.simpleAttachmentMeshDraws!=draws || source.census.simpleAttachmentMeshVertices!=source.simpleAttachment.vertices().size() ||
           source.census.simpleAttachmentMeshIndices!=source.simpleAttachment.indices().size() ||
           source.simpleAttachmentAlphaMaskDrawMask!=mixedSourceTape.drawAlphaMaskBits() ||
           source.census.alphaMaskAttachmentDraws!=mixedSourceTape.maskDrawCount()) return false;
        std::array<float,8> cutoffs{};
        for(std::size_t at=0;at<draws;++at) {
            cutoffs[at]=source.simpleAttachmentStates[at].minimumAlpha;
            if(!firedodoImpostorAlphaMaskCutoffMatches(cutoffs[at],source.simpleAttachment.draws()[at].alphaCutoff)) return false;
        }
        const auto ticket=mixedTicket(source.avatar.identity().frame,source.avatar.identity().frame,source.identity,
            draws,source.simpleAttachmentAlphaMaskDrawMask,cutoffs);
        if(!ticket.valid() || !mixedSourceTape.matchesDrawCutoffs(cutoffs,draws)) return false;
        mixedSourceTicket=ticket;
        return true;
    }
    bool mixedImageMatches(const firedodo_native::NativeImpostorAtlasImage& image) const {
        if(!mixedAttachments()) return true;
        if(!mixedSourceTicket.valid() || !image.valid() || !image.depth() || !image.depthCamera().enabled ||
           !nativeImpostorAttachmentMeshCensusMatches(simpleAttachments,image)) return false;
        const auto ticket=mixedTicket(mixedSourceTicket.mainFrame,image.sourceFrame(),image.identity(),
            image.simpleAttachmentDrawCount(),image.alphaMaskAttachmentDrawMask(),image.alphaMaskAttachmentCutoffs());
        return firedodo_native::sameImpostorSimpleAttachmentMainTicket(ticket,mixedSourceTicket);
    }
};
inline bool nativeSelfAttachmentMaterialsCurrent(const NativeImpostorSelfSceneOwner& owner)
{
    return nativeOrdinaryAttachmentMaterialsCurrent(owner,owner.readyImage);
}
struct NativeImpostorAttachmentSamplingApi
{
    decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
    decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
    decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
    decltype(::glGetSamplerParameteriv) glGetSamplerParameteriv=::glGetSamplerParameteriv;
    decltype(::glGetSamplerParameterfv) glGetSamplerParameterfv=::glGetSamplerParameterfv;
    decltype(&::glGetError) glGetError=&::glGetError;
};
inline bool nativeWorldPrimMaterialsCurrent(const NativeImpostorWorldPreparationOwner& owner,
    const firedodo_impostor_viewer_detail::SimpleAttachmentSetProof& proof)
{
    firedodo_native::ImpostorIdentity current;firedodo_native::ImpostorCacheReuseStamp stamp;
    if(!owner.perFacePrimProfile() || !owner.perFacePrimRequestMatches() ||
       !owner.request.active() ||
       !owner.request.activeRenderFrame(LLFrameTimer::getFrameCount(),reinterpret_cast<std::uintptr_t>(owner.lifetime)) ||
       !FiredodoRenderBridge::getInstance().nativeImpostorTicket(owner.id,owner.lifetime,current,stamp) ||
       current.backend!=owner.ordinaryBackend || !firedodo_native::sameImpostorIdentity(current,owner.readyImage.identity()) ||
       !firedodo_native::sameImpostorIdentity(current,owner.request.identity()) ||
       !nativeOrdinaryAttachmentMaterialsCurrent(owner,owner.readyImage) ||
       !firedodo_native::sameImpostorWorldObservationKey(owner.attachmentSourceKey,owner.exclusionKey()) ||
       proof.explicitOtherPerFacePrims!=owner.simplePerFacePrimPermission() ||
       proof.explicitOtherMaskPerFacePrims!=owner.maskPerFacePrimPermission() ||
       proof.draws.size()!=owner.readyImage.simpleAttachmentDrawCount()) return false;
    std::array<bool,8> seen{};
    NativeImpostorAttachmentSamplingApi api;
    for(const auto& draw:proof.draws) {
        std::size_t root=0;std::uint32_t faces=0;
        firedodo_native::ImpostorAttachmentMaterialMap::Record record;
        if(draw.indexed || draw.alphaMask!=owner.maskPerFacePrimPermission() || !proof.matches(draw) || !draw.texture ||
           !nativeAttachmentMaterialOwnership(proof,draw,root,faces) ||
           !owner.ordinaryMaterialMap.resolve(root,faces,draw.alphaMask,record) || record.sourceOrdinal>=seen.size() ||
           seen[record.sourceOrdinal] || draw.texture->getTexName()!=owner.ordinaryMaterialImages[record.sourceOrdinal]) return false;
        const auto* material=owner.readyImage.simpleAttachmentMaterial(record.sourceOrdinal);
        if(!material || material->resource!=record.materialId ||
           (owner.maskPerFacePrimPermission() &&
            (!firedodoImpostorAlphaMaskCutoffMatches(draw.minimumAlpha,owner.attachmentSourceKey.alphaMaskAttachmentCutoffs[record.sourceOrdinal]) ||
             !firedodoImpostorAlphaMaskCutoffMatches(draw.minimumAlpha,owner.readyImage.alphaMaskAttachmentCutoffs()[record.sourceOrdinal])))) return false;
        // Named source texture/sampler metadata only. The natural target has
        // no executed main attachment draw; no image pixels are queried here.
        if(!firedodo_native::impostorIndexedTextureSamplingMatches(api,owner.ordinaryMaterialImages[record.sourceOrdinal],
            owner.ordinarySourceSamplers[record.sourceOrdinal],gGLManager.mHasAnisotropic,*material)) return false;
        seen[record.sourceOrdinal]=true;
    }
    return true;
}
inline bool nativeSelfIndexedProofCurrent(const NativeImpostorSelfSceneOwner& owner,
    const firedodo_impostor_viewer_detail::SimpleAttachmentSetProof& proof)
{
    using namespace firedodo_native;
    if(!owner.indexedSourceBound || !owner.indexedImageMatches(owner.readyImage) ||
       !sameFiredodoImpostorSimpleAttachmentRoots(owner.simpleAttachments,proof.roots) ||
       proof.roots.count!=1 || proof.roots.meshCount()!=1 || proof.draws.size()!=1) return false;
    auto* object=gObjectList.findObject(owner.id); auto* avatar=object?object->asAvatar():nullptr;
    const auto& draw=proof.draws[0];
    if(!avatar || avatar!=owner.lifetime || !avatar->isSelf() || !proof.owner(*avatar) ||
       !draw.indexed || !proof.matches(draw) || draw.palette!=owner.indexedPalette || draw.paletteIds!=owner.indexedPaletteIds ||
       !firedodoImpostorAlphaMaskCutoffMatches(draw.minimumAlpha,owner.readyImage.indexedAttachment().alphaCutoff())) return false;
    for(unsigned slot=0;slot<2;++slot)
        if(!draw.palette[slot] || draw.palette[slot]->getTexName()!=owner.indexedTextureNames[slot]) return false;
    ImpostorIndexedAttachmentStream stream;
    return firedodo_impostor_viewer_detail::captureSimpleIndexedAttachmentStream(draw,stream) &&
        impostorIndexedAttachmentStreamMatchesTopology(stream,owner.readyImage.indexedAttachment());
}
inline bool nativeSelfMixedProofCurrent(const NativeImpostorSelfSceneOwner& owner,
    const firedodo_impostor_viewer_detail::SimpleAttachmentSetProof& proof)
{
    if(!owner.mixedAttachments() || !owner.mixedImageMatches(owner.readyImage) ||
       !sameFiredodoImpostorSimpleAttachmentRoots(owner.simpleAttachments,proof.roots)) return false;
    auto* object=gObjectList.findObject(owner.id); auto* avatar=object?object->asAvatar():nullptr;
    if(!avatar || avatar!=owner.lifetime || !avatar->isSelf() || !proof.owner(*avatar)) return false;
    firedodo_native::ImpostorWorldMaskSourceTape current;
    if(!current.configureMixed(proof.roots.faces,proof.roots.alphaMask)) return false;
    // Family grouping proves current ownership only. The source tape above
    // retains the actual historical SIMPLE-then-MASK sequence independently.
    for(const bool masked:{false,true}) for(const auto& draw:proof.draws) if(draw.alphaMask==masked) {
        std::size_t root=0; std::uint32_t faces=0;
        if(!proof.matches(draw) || !nativeWorldMaskDrawOwnership(proof,draw,root,faces) ||
           !current.record(root,faces,draw.minimumAlpha,draw.alphaMask)) return false;
    }
    return owner.mixedSourceTape.sameFaceOwnership(current);
}
struct NativeImpostorShadowFrameCapture
{
    firedodo_native::Id frame=0;
    std::shared_ptr<const firedodo_native::DirectionalShadowSnapshot> casters;
    firedodo_native::ImpostorDirectionalShadowBankLease shadowBankLease;
    void clear() { frame=0; casters.reset(); shadowBankLease={}; }
};
inline NativeImpostorShadowFrameCapture& nativeImpostorShadowFrameCapture()
{
    static thread_local NativeImpostorShadowFrameCapture value;
    return value;
}
inline std::array<float,10> nativeImpostorSelfCamera()
{
    const auto* camera=LLViewerCamera::getInstance();
    const auto& origin=camera->getOrigin(); const auto& up=camera->getUpAxis(); const auto& at=camera->getAtAxis();
    return {{origin.mV[0],origin.mV[1],origin.mV[2],up.mV[0],up.mV[1],up.mV[2],at.mV[0],at.mV[1],at.mV[2],camera->getView()}};
}
inline bool nativeImpostorModernSource()
{
    static LLCachedControl<bool> sSkyAutoAdjustLegacy(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);
    const auto sky=LLEnvironment::instance().getCurrentSky();
    return sky && (!sky->canAutoAdjust() || sSkyAutoAdjustLegacy());
}
inline firedodo_native::ImpostorSourceEnvironmentPolicy nativeImpostorSourceEnvironmentPolicy()
{
    static LLCachedControl<bool> sReflectionsEnabled(gSavedSettings, "RenderReflectionsEnabled", false);
    static LLCachedControl<bool> sSceneProbes(gSavedSettings, "RenderExperimentalD3D12NativeSceneProbes", false);
    firedodo_native::ImpostorSourceEnvironmentPolicy policy;
    policy.modern=nativeImpostorModernSource();
    policy.probesEnabled=LLPipeline::sReflectionProbesEnabled;
    policy.reflectionsEnabled=sReflectionsEnabled();
    policy.cpuSky=!policy.probesEnabled && !policy.reflectionsEnabled;
    policy.probeLevel=policy.probesEnabled?LLPipeline::sReflectionProbeLevel:0;
    policy.sunShadow=gDeferredAvatarAlphaProgram.mDefines.find("HAS_SUN_SHADOW")!=gDeferredAvatarAlphaProgram.mDefines.end();
    policy.contactShadows=policy.sunShadow && LLPipeline::RenderRTXContactShadows;
    policy.programs={{gDeferredAvatarAlphaProgram.mProgramObject,gDeferredAvatarProgram.mProgramObject,
        gDeferredAlphaImpostorProgram.mProgramObject,gDeferredAlphaImpostorProgram.mRiggedVariant?
            gDeferredAlphaImpostorProgram.mRiggedVariant->mProgramObject:0u,
        gDeferredPBRAlphaProgram.mProgramObject,gDeferredPBRAlphaProgram.mRiggedVariant?
            gDeferredPBRAlphaProgram.mRiggedVariant->mProgramObject:0u}};
    static_assert(LLMaterial::SHADER_COUNT*2==32,"track every base and rigged legacy material source program");
    for(std::size_t i=0;i<policy.legacyMaterialPrograms.size();++i)
        policy.legacyMaterialPrograms[i]=gDeferredMaterialProgram[i].mProgramObject;
    const auto& version=LLViewerShaderMgr::instance()->mShaderCacheVersion;
    std::copy(std::begin(version.mData),std::end(version.mData),policy.shaderCacheVersion.begin());
    policy.sceneProbes=sSceneProbes();
    if(policy.sceneProbes)
    {
        if(const auto* bridge=FiredodoRenderBridge::getExistingInstance())
            bridge->nativeImpostorSceneProbePolicy(policy.nativeSceneProbeScope,policy.completedSceneProbeRevision);
    }
    else if(policy.modern && policy.probesEnabled && policy.probeLevel==0)
        if(const auto* bridge=FiredodoRenderBridge::getExistingInstance())
            bridge->nativeImpostorDefaultProbePublication(policy.nativeDefaultPublication);
    return policy;
}
inline firedodo_native::ImpostorSourceEnvironmentLifetime& nativeImpostorSourceEnvironmentLifetime()
{
    static thread_local firedodo_native::ImpostorSourceEnvironmentLifetime lifetime;return lifetime;
}
inline void checkpointNativeImpostorSourceEnvironment(FiredodoRenderBridge& bridge,bool priorSelfOwner)
{
    // Called before selecting source jobs or arming a capture, never on each
    // varying GL draw bind. A provider/permutation hot switch cannot publish
    // an atlas produced under the previous source contract.
    if(!nativeImpostorSourceEnvironmentLifetime().observe(nativeImpostorSourceEnvironmentPolicy()))return;
    // Explicit cancellation also reports failure to a regression runtime even
    // without a self owner. Preserve that API contract, but do not fail a new
    // regression run merely because it initialized after a provider switch.
    if(priorSelfOwner)bridge.cancelNativeImpostorSelfSceneRequest("self-scene-source-provider-changed");
    bridge.cancelNativeImpostorWorldPreparation("world-warm-source-provider-changed",true);
    bridge.resetNativeImpostors();
    LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSourceProvider REVOKE settingsChanges=0 GPUWaits=0" << LL_ENDL;
}
inline const char* nativeImpostorSourcePolicyFailure()
{
    static LLCachedControl<bool> sReflectionsEnabled(gSavedSettings, "RenderReflectionsEnabled", false);
    static LLCachedControl<bool> sSceneProbes(gSavedSettings, "RenderExperimentalD3D12NativeSceneProbes", false);
    if(!LLEnvironment::instance().getCurrentSky()) return "impostor-source-sky-unavailable";
    if(!LLPipeline::sReflectionProbesEnabled) {
        if(sReflectionsEnabled())return "impostor-source-provider-not-settled";
        // This is admission preflight only. Source-eye uniform values, active
        // roles and original CPU ownership are witnessed at the actual draw.
        const auto program=gDeferredAvatarAlphaProgram.mProgramObject;
        if(!program || !glGetUniformBlockIndex || !glGetUniformLocation ||
           glGetUniformBlockIndex(program,"ReflectionProbes")!=GL_INVALID_INDEX ||
           glGetUniformLocation(program,"reflection_probe_ambiance")<0 || glGetError()!=GL_NO_ERROR)
            return "impostor-source-class2-program-not-settled";
        return nullptr;
    }
    if(!nativeImpostorModernSource()) return nullptr;
    const S32 level=LLPipeline::sReflectionProbeLevel;
    const auto compiled=LLGLSLShader::sGlobalDefines.find("REFMAP_LEVEL");
    const auto samples=LLGLSLShader::sGlobalDefines.find("REF_SAMPLE_COUNT");
    if(level<0 || level>3 || gSavedSettings.getS32("RenderReflectionProbeLevel")!=level ||
       compiled==LLGLSLShader::sGlobalDefines.end() || compiled->second!=std::to_string(level) ||
       samples==LLGLSLShader::sGlobalDefines.end() || samples->second!="32")
        return "modern-impostor-requires-settled-probe-level-and-sample-count";
    if(sSceneProbes()) {
        std::array<std::uint64_t,5> scope{}; U64 revision=0;
        const auto* bridge=FiredodoRenderBridge::getExistingInstance();
        if(level<1 || level>3 || !bridge || !bridge->nativeImpostorSceneProbePolicy(scope,revision))
            return "impostor-source-scene-probes-not-ready";
    }
    return nullptr;
}
inline const char* nativeImpostorSelfPolicyFailure(const NativeImpostorSelfSceneOwner& owner)
{
    const auto sky=LLEnvironment::instance().getCurrentSky();
    const auto water=LLEnvironment::instance().getCurrentWater();
    if(!sky || !water) return "self-scene-environment-unavailable";
    auto* object=gObjectList.findObject(owner.id); auto* avatar=object?object->asAvatar():nullptr;
    if(!avatar || avatar!=owner.lifetime) return "self-scene-avatar-lifetime-changed";
    const char* attachmentReason=nullptr;
    if(!nativeImpostorAttachmentsMatch(*avatar,owner.simpleAttachments,&attachmentReason,false,owner.mixedAttachments(),
        owner.explicitSelfPerFacePrims))
        return attachmentReason;
    if(nativeImpostorModernSource()!=owner.modern) return "self-scene-lighting-mode-changed";
    if(owner.sourceEnvironment!=nativeImpostorSourceEnvironmentPolicy()) return "self-scene-source-provider-changed";
    if(const char* reason=nativeImpostorSourcePolicyFailure()) return reason;
    if(owner.sourceEnvironment.probesEnabled && owner.modern && LLPipeline::sReflectionProbeLevel!=owner.probeLevel)
        return "self-scene-source-probe-level-changed";
    if((gDeferredAvatarAlphaProgram.mDefines.find("HAS_SUN_SHADOW")!=gDeferredAvatarAlphaProgram.mDefines.end())!=owner.sunShadowPermutation)
        return "self-scene-sun-shadow-permutation-changed";
    if((owner.sunShadowPermutation && LLPipeline::RenderRTXContactShadows)!=owner.contactShadows)
        return "self-scene-contact-shadow-policy-changed";
    if(!llsd_equals(sky->getSettings(),owner.sky)) return "self-scene-sky-changed";
    if(!llsd_equals(water->getSettings(),owner.water)) return "self-scene-water-changed";
    // The depth consumer proves the executed source/main P*View, origins and
    // physical root before allocation. Unlike a planar proxy, it permits a
    // different orientation/FOV at the same origin; do not reject that here.
    if(!owner.preserveDepth && nativeImpostorSelfCamera()!=owner.camera)
        return "self-scene-planar-camera-changed";
    return nullptr;
}
inline firedodo_native::ImpostorRegistryUuid nativeImpostorUuid(const LLUUID& id)
{
    firedodo_native::ImpostorRegistryUuid uuid{};
    std::copy(std::begin(id.mData),std::end(id.mData),uuid.begin());
    return uuid;
}
inline firedodo_native::ImpostorCacheReuseStamp nativeImpostorStamp(
    const firedodo_native::ImpostorRegistryEntry& entry)
{
    // Conservatively revoke all input families on every actual regeneration.
    // No compatibility claim is inferred from the old GL cache's dirty flag.
    return {entry.generation,entry.generation,entry.generation};
}
inline void revokeNativeImpostor(void* owner,const firedodo_native::ImpostorRegistryEntry& retired,
    const firedodo_native::ImpostorCacheReuseStamp& desired)
{
    if(auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(owner))
    {
        const HRESULT revoked=cache->invalidate(retired.avatar,retired.resource,desired);
        if(FAILED(revoked))
            LL_WARNS_ONCE("Firedodo") << "#Firedodo# NativeImpostorCache INVALIDATE_FAIL hr=0x"
                << std::hex << revoked << std::dec << "; registry no longer admits old tickets." << LL_ENDL;
    }
}
// </FS:Firedodo>
