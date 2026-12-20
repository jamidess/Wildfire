// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace other_prim_planar_mode3_test
{
namespace mode3=prim_faces_mode3_test;
namespace filtered=filtered_sampling_test;
namespace prim=prim_faces_test;
namespace faces=face_textures_test;
namespace shared=indexed_sampler_test;
namespace mask=mask_attachment_test;
namespace base=impostor_test;
namespace post=impostor_post_test;
namespace material=material_replay;
namespace raster=raster_replay;
namespace vertex=vertex_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask::require;
constexpr unsigned profile=5;
constexpr Id armFrame=800,sourceFrame=801,mainFrame=901;
constexpr std::uintptr_t bridgeCookie=908201;
inline const char* name(){return "simple-srgb-trilinear-other-prim-planar-mode3";}
inline mask::Case authored(){return mode3::authored(false,profile);}
template<class Identity> inline json::object identity(const Identity& value)
{return {{"avatar",value.avatar},{"resource",value.resource},{"generation",value.generation},{"backend",value.backend}};}
inline json::object metadata(const NativeRegressionMetadata& value)
{
    const auto& g=value.geometry;
    return {{"rootCount",value.rootCount},{"meshRoots",value.meshRoots},{"rootFaces",shared::array(value.rootFaces)},
        {"geometry",json::object{{"draws",g.draws},{"vertices",g.vertices},{"indices",g.indices},
            {"meshDraws",g.meshDraws},{"meshVertices",g.meshVertices},{"meshIndices",g.meshIndices}}}};
}
inline json::object key(const ImpostorWorldObservationKey& value)
{
    return {{"identity",identity(value.identity)},{"sourceFrame",value.sourceFrame},{"avatarCookie",value.avatarCookie},
        {"metadata",metadata(value.metadata)},{"width",value.width},{"height",value.height},{"preserveDepth",value.preserveDepth},
        {"explicitOtherPerFacePrimDepth",value.explicitOtherPerFacePrimDepth},{"explicitOtherPerFacePrimPlanar",value.explicitOtherPerFacePrimPlanar},
        {"explicitOtherPerFacePrimMaskDepth",value.explicitOtherPerFacePrimMaskDepth},{"sourceRasterMode",value.sourceRasterMode},
        {"planarWorldMask",value.planarWorldMask},{"mixedWorldAttachments",value.mixedWorldAttachments},
        {"mixedRootAlphaMask",shared::array(value.mixedRootAlphaMask)},{"attachmentAlphaMask",value.attachmentAlphaMask},
        {"alphaMaskAttachmentDrawMask",value.alphaMaskAttachmentDrawMask},{"alphaMaskAttachmentDraws",value.alphaMaskAttachmentDraws},
        {"alphaMaskAttachmentCutoffs",shared::array(value.alphaMaskAttachmentCutoffs)},
        {"indexedAttachment",value.indexedAttachment},{"planarWorldIndexed",value.planarWorldIndexed},
        {"nativeAttachmentRuns",value.nativeAttachmentRuns},{"nativeAlphaMaskRunMask",value.nativeAlphaMaskRunMask},
        {"nativeAlphaMaskRunCutoffs",shared::array(value.nativeAlphaMaskRunCutoffs)}};
}
inline ImpostorWorldObservationKey sourceKey(const ImpostorGenerationSource& packet)
{
    require(packet.valid()&&prim::meshCensus(packet,false)&&!packet.simpleAttachmentAlphaMaskDrawMask&&
        !packet.indexedAttachment.enabled()&&packet.depthCamera.enabled,"actual ordinary source packet retains metadata camera for one separately scoped SIMPLE planar profile");
    ImpostorWorldObservationKey result;
    result.identity={packet.identity.avatar,packet.identity.resource,packet.identity.generation,packet.identity.backend};
    result.sourceFrame=packet.avatar.identity().frame;result.avatarCookie=faces::avatarCookie;
    result.width=packet.view.width;result.height=packet.view.height;result.preserveDepth=false;
    // Root/face ownership is authored collector admission, not inferred live TE state.
    result.metadata.rootCount=1;result.metadata.rootFaces={2,0};
    result.metadata.meshRoots=packet.census.simpleAttachmentMeshRoots;
    result.metadata.geometry={packet.census.simpleAttachmentDraws,packet.simpleAttachment.vertices().size(),packet.simpleAttachment.indices().size(),
        packet.census.simpleAttachmentMeshDraws,packet.census.simpleAttachmentMeshVertices,packet.census.simpleAttachmentMeshIndices};
    result.explicitOtherPerFacePrimPlanar=true;
    result.sourceRasterMode=static_cast<std::uint32_t>(selectImpostorAvatarSourceRaster(packet.avatar,packet.view).mode);
    const auto selection=selectImpostorAvatarSourceRaster(packet.avatar,packet.view);
    require(result.valid()&&selection.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored&&selection.viewport==0u&&
        firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarRasterAllowed(true,true,false,true,true,false,
            result.sourceRasterMode,selection.viewport,result.width,result.height),
        "actual source packet binds only the exact accepted mode3 zero source viewport and explicit planar key");return result;
}
inline ImpostorWorldObservationKey retiredKey(const NativeImpostorAtlasImage& image,
    std::uint32_t actualSubmittedSourceMode,std::uint32_t actualSubmittedSourceViewport)
{
    require(image.valid()&&actualSubmittedSourceMode==3u&&actualSubmittedSourceViewport==0u&&
        static_cast<std::uint32_t>(image.sourceRasterMode())==actualSubmittedSourceMode&&
        image.sourceRasterViewport()==static_cast<float>(actualSubmittedSourceViewport)&&image.sourceYMirrored()&&
        !image.alphaMaskAttachmentDrawMask()&&!image.indexedAttachment().enabled()&&image.depthCamera().enabled&&
        image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference,
        "actual SIMPLE retired lease retains the independently measured mode3 selection and canonical mirrored policy");
    ImpostorWorldObservationKey result;
    const auto& id=image.identity();result.identity={id.avatar,id.resource,id.generation,id.backend};
    result.sourceFrame=image.sourceFrame();result.avatarCookie=faces::avatarCookie;
    const auto leaseExtent=image.extent();result.width=leaseExtent.width;result.height=leaseExtent.height;result.preserveDepth=false;
    result.metadata.rootCount=1;result.metadata.rootFaces={2,0};result.metadata.meshRoots=image.simpleAttachmentMeshRootCount();
    result.metadata.geometry={image.simpleAttachmentDrawCount(),image.simpleAttachmentVertexCount(),image.simpleAttachmentIndexCount(),
        image.simpleAttachmentMeshDrawCount(),image.simpleAttachmentMeshVertexCount(),image.simpleAttachmentMeshIndexCount()};
    result.explicitOtherPerFacePrimPlanar=true;
    // The actual lease accessor is checked against the independently retained
    // submitted selection. Mirrored output alone cannot establish mode3.
    result.sourceRasterMode=static_cast<std::uint32_t>(image.sourceRasterMode());
    require(result.valid()&&firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarRasterAllowed(true,true,false,true,true,false,
        result.sourceRasterMode,actualSubmittedSourceViewport,result.width,result.height),
        "actual retired lease binds a valid exact mode3 OTHER planar key");return result;
}
inline json::object camera(const ImpostorDepthCamera& value)
{
    return {{"enabled",value.enabled},{"frame",value.frame},{"width",value.extent.width},{"height",value.extent.height},
        {"projection",shared::array(value.projection)},{"view",shared::array(value.view)},
        {"coordinateOrigin",shared::array(value.coordinateOrigin)},{"anchor",shared::array(value.anchor)}};
}
inline std::array<std::uint64_t,8> materials(const ImpostorGenerationSource& packet)
{
    std::array<std::uint64_t,8> result{};
    for(std::size_t at=0;at<packet.simpleAttachment.draws().size();++at)
        result[at]=packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[at].textureIndex].resource;
    return result;
}
inline ImpostorAttachmentMaterialMap materialMap(const ImpostorGenerationSource& packet)
{
    ImpostorAttachmentMaterialMap result;const auto ids=materials(packet);
    require(result.configure(1,{2,0},{false,false})&&result.record(0,1,false,0,ids[0])&&result.record(0,2,false,1,ids[1])&&
        result.bindSourceMaterials(ids,2,0),"actual ordered source materials bind the authored root/face map");return result;
}
inline json::object snapshot(const ImpostorWorldExclusionSnapshot& value)
{
    json::object result{{"source",key(value.source)},{"mainFrame",value.mainFrame},{"result",impostorWorldExclusionResultName(value.result)},
        {"diagnostic",value.diagnostic.data()}};
#define FIREDODO_OTHER_ARRAY(field) result[#field]=shared::array(value.field)
    FIREDODO_OTHER_ARRAY(rootCookies);FIREDODO_OTHER_ARRAY(bridgeCookies);FIREDODO_OTHER_ARRAY(collectorBegins);
    FIREDODO_OTHER_ARRAY(collectorEnds);FIREDODO_OTHER_ARRAY(collectorCompletions);FIREDODO_OTHER_ARRAY(collectorOpen);
    FIREDODO_OTHER_ARRAY(targetRouteVisits);FIREDODO_OTHER_ARRAY(targetAvatarCandidates);FIREDODO_OTHER_ARRAY(foreignAvatarCandidates);
    FIREDODO_OTHER_ARRAY(rootCullVisits);
#undef FIREDODO_OTHER_ARRAY
#define FIREDODO_OTHER_VALUE(field) result[#field]=value.field
    FIREDODO_OTHER_VALUE(foreignRouteVisits);FIREDODO_OTHER_VALUE(foreignAttachmentCullVisits);
    FIREDODO_OTHER_VALUE(targetSimpleCandidates);FIREDODO_OTHER_VALUE(foreignSimpleCandidates);
    FIREDODO_OTHER_VALUE(maskCollectorBegins);FIREDODO_OTHER_VALUE(maskCollectorEnds);FIREDODO_OTHER_VALUE(maskCollectorCompletions);
    FIREDODO_OTHER_VALUE(targetMaskCandidates);FIREDODO_OTHER_VALUE(foreignMaskCandidates);FIREDODO_OTHER_VALUE(maskCollectorOpen);
    FIREDODO_OTHER_VALUE(targetBillboards);FIREDODO_OTHER_VALUE(targetDepthBillboards);FIREDODO_OTHER_VALUE(targetRouteMask);FIREDODO_OTHER_VALUE(rootCullMask);
    FIREDODO_OTHER_VALUE(armAttempted);FIREDODO_OTHER_VALUE(armed);FIREDODO_OTHER_VALUE(mainSealed);FIREDODO_OTHER_VALUE(finalObserved);
    FIREDODO_OTHER_VALUE(sourceRetired);FIREDODO_OTHER_VALUE(consumerRetired);FIREDODO_OTHER_VALUE(mainAttachmentsUnchanged);
    FIREDODO_OTHER_VALUE(finalComplete);FIREDODO_OTHER_VALUE(finalRetired);FIREDODO_OTHER_VALUE(finalAttachmentsUnchanged);
    FIREDODO_OTHER_VALUE(hybrid);FIREDODO_OTHER_VALUE(fullSceneParityAccepted);
#undef FIREDODO_OTHER_VALUE
    return result;
}
class Lifecycle
{
    ImpostorWorldWarmRequest warm;
    ImpostorWorldExclusionLedger ledger;
    ImpostorAttachmentMaterialMap map;
    ImpostorWorldObservationKey submittedKey,leaseKey;
    std::uint32_t submittedViewport=0,retiredMode=0,retiredViewport=0;
    std::vector<std::uint8_t> submittedPayload;
    std::array<std::uint64_t,8> sourceIds{},leaseIds{};
    bool sourceObserved=false,requestObserved=false,retiredObserved=false,planarObserved=false,consumersReturned=false;
    json::array events,ledgerEvents,retiredMaterials,mainResolutions;
    json::object sourceCamera,retiredCamera,actualPlanarConsumer;
    HRESULT requestResult=E_PENDING,pollResult=E_PENDING,acquireResult=S_FALSE;
    std::size_t published=0,discarded=0;
    void event(const char* phase,Id frame,std::uint64_t time)
    {
        events.push_back(json::object{{"phase",phase},{"frame",frame},{"time",time},{"backend",faces::backend},
            {"cookie",faces::avatarCookie},{"sourceFrame",warm.sourceFrame()},{"readyFrame",warm.readyFrame()},
            {"identity",identity(warm.identity())},{"preserveDepth",warm.preserveDepth()},{"needsSource",warm.needsSource()},
            {"active",warm.active()},{"activeRenderFrame",warm.activeRenderFrame(mainFrame,faces::avatarCookie)},
            {"depthRenderFrame",warm.depthRenderFrame(mainFrame,faces::avatarCookie,warm.identity())},
            {"actualSuccessfulRequestObserved",requestObserved},{"actualRetiredLeaseObserved",retiredObserved},
            {"actualConsumersReturned",consumersReturned}});
    }
    void trace(const char* phase,bool result)
    {ledgerEvents.push_back(json::object{{"phase",phase},{"frame",mainFrame},{"result",result}});require(result,"authored ledger event obeys the exact production state machine");}
public:
    void source(const ImpostorGenerationSource& packet)
    {
        require(!sourceObserved&&firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarFreshRequestAllowed(true,false,false,0)&&
            warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,false),"separate explicit planar request requires a fresh source instead of adopting a prior producer");
        event("arm",armFrame,100);require(warm.claimSource(sourceFrame,101),"fresh request claims this exact source frame once");
        event("claim-source",sourceFrame,101);submittedKey=sourceKey(packet);submittedPayload=prim::attachmentPayload(packet);
        submittedViewport=selectImpostorAvatarSourceRaster(packet.avatar,packet.view).viewport;
        sourceCamera=camera(packet.depthCamera);sourceIds=materials(packet);map=materialMap(packet);sourceObserved=true;
    }
    void requested(const ImpostorGenerationSource& packet,HRESULT actualResult)
    {
        require(sourceObserved&&!requestObserved&&actualResult==S_OK&&sameImpostorWorldObservationKey(submittedKey,sourceKey(packet))&&
            submittedPayload==prim::attachmentPayload(packet),"actual successful cache request is the exact observed owned source packet");
        require(firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthBackendAllowed(faces::backend,faces::backend,packet.identity.backend)&&
            warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true),"actual successful request submits the claimed fresh warm source");
        requestResult=actualResult;requestObserved=true;event("request-success",sourceFrame,102);
    }
    void retired(raster::Files& files,const NativeImpostorAtlasImage& image,HRESULT actualPoll,HRESULT actualAcquire,
        std::size_t actualPublished,std::size_t actualDiscarded)
    {
        require(requestObserved&&!retiredObserved&&actualPoll==S_OK&&actualAcquire==S_OK&&actualPublished==1&&!actualDiscarded,
            "authoritative cache retirement publishes exactly the requested generation");
        require(image.sourceRasterViewport()==0.f,"actual retired viewport remains the exact canonical zero source viewport");
        retiredMode=static_cast<std::uint32_t>(image.sourceRasterMode());retiredViewport=static_cast<std::uint32_t>(image.sourceRasterViewport());
        leaseKey=retiredKey(image,submittedKey.sourceRasterMode,submittedViewport);require(sameImpostorWorldObservationKey(submittedKey,leaseKey),"actual lease key exactly matches the actual source key");
        for(unsigned slot=0;slot<2;++slot){const auto* imageMaterial=image.simpleAttachmentMaterial(slot);require(imageMaterial!=nullptr,"actual retired material exists");
            leaseIds[slot]=imageMaterial->resource;retiredMaterials.push_back(shared::snapshot(files,"lifecycle-retired-material"+std::to_string(slot),*imageMaterial));}
        require(map.matchesSourceMaterials(leaseIds,image.simpleAttachmentDrawCount(),image.alphaMaskAttachmentDrawMask()),
            "actual retired physical material IDs match the source-bound root/face association");
        require(warm.poll(mainFrame,faces::backend,faces::avatarCookie,image.identity(),image.valid(),103)==ImpostorWorldWarmPoll::Ready,
            "actual retired image makes the warm planar request ready at the actual consumer frame");
        retiredCamera=camera(image.depthCamera());pollResult=actualPoll;acquireResult=actualAcquire;published=actualPublished;discarded=actualDiscarded;
        retiredObserved=true;event("retired-ready",mainFrame,103);
        trace("arm",ledger.arm(leaseKey,mainFrame,{faces::rootCookie,0},{bridgeCookie,0}));
    }
    void planarConsumed(const ImpostorBillboardDraw& draw)
    {
        require(retiredObserved&&!planarObserved&&warm.activeRenderFrame(mainFrame,faces::avatarCookie)&&
            !warm.depthRenderFrame(mainFrame,faces::avatarCookie,draw.identity)&&
            sameImpostorIdentity(draw.identity,warm.identity())&&draw.image.valid()&&
            sameImpostorIdentity(draw.identity,draw.image.identity())&&draw.image.sourceFrame()==sourceFrame&&
            !draw.depthCamera.enabled&&draw.image.depthCamera().enabled&&camera(draw.image.depthCamera())==retiredCamera&&
            static_cast<std::uint32_t>(draw.image.sourceRasterMode())==3u&&draw.image.sourceRasterViewport()==0.f&&
            draw.image.sourceYMirrored()&&draw.image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference,
            "actual planar consume returned with its exact native lease, disabled draw camera and enabled metadata-only source camera");
        const auto imageExtent=draw.image.extent();
        actualPlanarConsumer={{"afterReturn",true},{"identity",identity(draw.identity)},{"leaseIdentity",identity(draw.image.identity())},
            {"sourceFrame",draw.image.sourceFrame()},{"drawDepthCamera",camera(draw.depthCamera)},
            {"sourceDepthCamera",camera(draw.image.depthCamera())},{"sourceRasterMode",static_cast<std::uint32_t>(draw.image.sourceRasterMode())},
            {"sourceRasterViewport",static_cast<std::uint32_t>(draw.image.sourceRasterViewport())},{"sourceYMirrored",draw.image.sourceYMirrored()},
            {"sourceSamplingPolicy",impostorSourceSamplingPolicyName(draw.image.sourceSamplingPolicy())},{"width",imageExtent.width},{"height",imageExtent.height}};
        planarObserved=true;
    }
    json::object finish()
    {
        require(retiredObserved&&planarObserved&&warm.activeRenderFrame(mainFrame,faces::avatarCookie)&&
            !warm.depthRenderFrame(mainFrame,faces::avatarCookie,warm.identity()),
            "actual planar consumer return remains in the exact ready frame without granting depth routing");
        consumersReturned=true;event("consumers-retired",mainFrame,104);
        for(const auto face:{2u,1u}){ImpostorAttachmentMaterialMap::Record record;
            require(map.resolve(0,face,false,record)&&record.materialId==leaseIds[record.sourceOrdinal],"reverse authored main order resolves only its exact retired source material");
            mainResolutions.push_back(json::object{{"root",record.root},{"faceMask",record.faceMask},{"alphaMask",record.alphaMask},
                {"sourceOrdinal",record.sourceOrdinal},{"materialId",record.materialId}});}
        // The following route calls are authored CPU state-machine evidence.
        // Native viewer classification/cull callbacks are not executed here.
        trace("simple-begin",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Simple,true));
        trace("foreign-simple-candidate",ledger.noteSimpleCandidate(mainFrame,false));
        trace("simple-end",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Simple,false));
        trace("target-root-cull",ledger.noteAttachmentCull(mainFrame,faces::avatarCookie,faces::rootCookie,bridgeCookie,true));
        trace("main-seal",ledger.sealMain(mainFrame,leaseKey,1,0,retiredObserved,consumersReturned,true));
        trace("body-begin",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Body,true));
        trace("target-rigid-route",ledger.noteBodyRoute(mainFrame,faces::avatarCookie,ImpostorWorldExclusionRoute::Rigid,true));
        trace("target-body-route",ledger.noteBodyRoute(mainFrame,faces::avatarCookie,ImpostorWorldExclusionRoute::Body,true));
        trace("body-end",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Body,false));
        trace("alpha-begin",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Alpha,true));
        trace("target-alpha-route",ledger.noteBodyRoute(mainFrame,faces::avatarCookie,ImpostorWorldExclusionRoute::Alpha,true));
        trace("alpha-end",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Alpha,false));
        trace("final",ledger.finishFinal(mainFrame,leaseKey,true,consumersReturned,true,false));
        require(ledger.snapshot().result==ImpostorWorldExclusionResult::Pass&&!ledger.snapshot().fullSceneParityAccepted&&warm.consumed(),
            "authored ledger completes without granting live exclusion or full-scene parity");event("consumed",mainFrame,105);
        return {{"schema","firedodo-impostor-other-prim-planar-mode3-lifecycle-v1"},{"sourceKey",key(submittedKey)},{"retiredKey",key(leaseKey)},
            {"warmEvents",events},{"requestHRESULT",requestResult},{"retirementPollHRESULT",pollResult},{"retirementAcquireHRESULT",acquireResult},
            {"published",published},{"discarded",discarded},{"cacheStamp",json::array{1,1,1}},
            {"sourceDepthCamera",sourceCamera},{"retiredDepthCamera",retiredCamera},{"sourceMaterialIds",shared::array(sourceIds)},
            {"retiredMaterialIds",shared::array(leaseIds)},{"retiredMaterials",retiredMaterials},{"mainMaterialResolutions",mainResolutions},
            {"sourceRasterMode",submittedKey.sourceRasterMode},{"sourceRasterViewport",submittedViewport},
            {"retiredSourceRasterMode",retiredMode},{"retiredSourceRasterViewport",retiredViewport},
            {"retiredYMirrored",true},{"retiredSamplingPolicy","canonical-reference"},
            {"retiredRasterModeDerivation","actual submitted SIMPLE mode3 and canonical viewport retained independently; mirrored lease is not source mode proof"},
            {"actualSuccessfulRequestObserved",requestObserved},{"actualRetiredLeaseObserved",retiredObserved},{"actualConsumersReturned",consumersReturned},
            {"actualPlanarConsumerObserved",planarObserved},{"actualPlanarConsumer",actualPlanarConsumer},
            {"sourceCameraMetadataDoesNotSelectConsumerMode",true},{"diagnosticDepthConsumerOnly",true},
            {"rootFaceAssociationAuthored",true},{"liveViewerAdmissionMeasured",false},
            {"authoredExclusionTrace",json::object{{"authored",true},{"viewerExecuted",false},{"liveClassificationObserved",false},
                {"targetExclusionAccepted",false},{"fullSceneParityStatus","not-measured"},{"events",ledgerEvents},{"snapshot",snapshot(ledger.snapshot())}}}};
    }
};
inline void cpu()
{
    unsigned checks=0;const auto check=[&](bool value,const char* label){require(value,label);++checks;};
    auto caller=authored();const auto packet=faces::collect(caller,false),reference=faces::collect(caller);caller={};
    const auto observed=sourceKey(packet);
    const auto selection=selectImpostorAvatarSourceRaster(packet.avatar,packet.view);
    check(observed.valid()&&observed.sourceRasterMode==3&&!observed.preserveDepth&&packet.depthCamera.enabled&&
        selection.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored&&selection.viewport==0u&&prim::censusOnlyDelta(packet,reference),
        "one authored primitive source retains exact accepted mode3 payload and fresh depth metadata");
    const auto originalMaterialPacket=faces::collect(mode3::materialCase(false,profile),false);
    check(prim::attachmentPayload(packet)==prim::attachmentPayload(originalMaterialPacket)&&prim::attachmentPayload(packet).size()==1996u,
        "every original accepted filtered attachment renderer input byte remains unchanged");
    check(prim::avatarPayload(packet)!=prim::avatarPayload(originalMaterialPacket),"actual source avatar guard independently selects mode3 instead of relabeling the material recipe");
    for(unsigned slot=0;slot<2;++slot)check(shared::textureEqual(packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[slot].textureIndex],
        mode3::authoredImage(false,profile,slot)),"actual owned materials retain every accepted sRGB/trilinear mip and sampler word");
    for(unsigned mutation=0;mutation<16;++mutation){auto wrong=observed;
        switch(mutation){case 0:wrong.explicitOtherPerFacePrimPlanar=false;break;case 1:wrong.sourceRasterMode=0;break;
        case 2:wrong.sourceRasterMode=0xffffffffu;break;case 3:wrong.sourceRasterMode=2;break;case 4:wrong.preserveDepth=true;break;
        case 5:wrong.metadata.rootCount=2;break;case 6:wrong.metadata.meshRoots=1;break;case 7:wrong.metadata.geometry.meshDraws=1;break;
        case 8:wrong.metadata.geometry.meshVertices=3;break;case 9:wrong.metadata.geometry.meshIndices=3;break;
        case 10:wrong.attachmentAlphaMask=true;break;case 11:wrong.indexedAttachment=true;break;case 12:wrong.planarWorldMask=true;break;
        case 13:wrong.mixedWorldAttachments=true;break;case 14:wrong.metadata.rootFaces[0]=1;break;default:wrong.metadata.geometry.draws=3;break;}
        check(!wrong.valid()&&!sameImpostorWorldObservationKey(observed,wrong),"profile/census/mode mutations cannot migrate into valid OTHER planar ownership");}
    {auto distinct=observed;distinct.explicitOtherPerFacePrimPlanar=false;distinct.explicitOtherPerFacePrimDepth=true;
        distinct.preserveDepth=true;distinct.sourceRasterMode=3;check(distinct.valid()&&!sameImpostorWorldObservationKey(observed,distinct),
        "previous depth mode3 remains valid without aliasing the separate new planar mode3 key");}
    {auto ambiguous=observed;ambiguous.explicitOtherPerFacePrimDepth=true;check(!ambiguous.valid(),"planar and depth profiles cannot share one ownership key");}
    {auto wrongMode=observed;wrongMode.sourceRasterMode=1;check(wrongMode.valid()&&!sameImpostorWorldObservationKey(observed,wrongMode),"previous planar mode1 remains distinct from the exact mode3 source key");}
    for(unsigned mutation=0;mutation<8;++mutation){auto wrong=observed;
        switch(mutation){case 0:++wrong.identity.avatar;break;case 1:++wrong.identity.resource;break;case 2:++wrong.identity.generation;break;
        case 3:++wrong.identity.backend;break;case 4:++wrong.sourceFrame;break;case 5:++wrong.avatarCookie;break;
        case 6:++wrong.width;break;default:wrong.height+=2;break;}
        check(wrong.valid()&&!sameImpostorWorldObservationKey(observed,wrong),"distinct identity frame incarnation and extent never borrow the exact source ownership");}
    for(unsigned mutation=0;mutation<7;++mutation){auto wrong=observed;
        switch(mutation){case 0:wrong.explicitOtherPerFacePrimMaskDepth=true;break;case 1:wrong.alphaMaskAttachmentDrawMask=1;break;
        case 2:wrong.alphaMaskAttachmentDraws=1;break;case 3:wrong.alphaMaskAttachmentCutoffs[0]=.5f;break;
        case 4:wrong.alphaMaskAttachmentCutoffs[7]=-0.f;break;case 5:wrong.nativeAttachmentRuns=1;break;
        default:wrong.mixedRootAlphaMask[0]=true;break;}
        check(!wrong.valid()&&!sameImpostorWorldObservationKey(observed,wrong),"ordinary mode3 cannot borrow MASK mixed indexed or non-neutral material-tail fields");}
    const auto max=(std::numeric_limits<std::uint64_t>::max)();
    for(const auto arm:{Id(0),faces::backend,max})for(const auto current:{Id(0),faces::backend,faces::backend+1,max})
        for(const auto source:{Id(0),faces::backend,faces::backend+1,max})check(
            firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthBackendAllowed(arm,current,source)==
                (arm==faces::backend&&current==faces::backend&&source==faces::backend),"all three backend observations bind the same valid arm epoch");
    const auto map=materialMap(packet);const auto ids=materials(packet);
    check(map.matchesSourceMaterials(ids,2,0),"actual source material binding is complete");
    for(unsigned mutation=0;mutation<4;++mutation){auto wrong=ids;if(mutation==0)std::swap(wrong[0],wrong[1]);
        else if(mutation==1)++wrong[0];else if(mutation==2)wrong[2]=ids[0];
        check(!map.matchesSourceMaterials(wrong,mutation==3?1u:2u,0),"material ID order trailing and count mutations revoke the bound association");}
    for(unsigned face:{2u,1u}){ImpostorAttachmentMaterialMap::Record value;
        check(map.resolve(0,face,false,value)&&value.sourceOrdinal==(face==2?1u:0u)&&value.materialId==ids[value.sourceOrdinal],"reverse main order resolves exact source ordinal");}
    for(unsigned mutation=0;mutation<3;++mutation){ImpostorAttachmentMaterialMap::Record value;
        check(!map.resolve(mutation==0?1u:0u,mutation==1?3u:1u,mutation==2,value),"root face and family mutations cannot resolve a foreign material");}
    {ImpostorWorldWarmRequest warm;check(warm.arm(mainFrame,faces::backend,faces::avatarCookie,100,packet.identity,sourceFrame,false)&&
        !warm.needsSource(),"generic planar warm behavior still permits an exact pending producer");
        check(!firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarFreshRequestAllowed(true,false,true,sourceFrame),
            "the new explicit per-face planar profile independently refuses the same borrowed producer");}
    {ImpostorWorldWarmRequest warm;check(warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,false)&&
        !warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true),"unclaimed source success cannot activate a warm request");}
    for(unsigned mutation=0;mutation<5;++mutation){ImpostorWorldWarmRequest warm;
        check(warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,false)&&warm.claimSource(sourceFrame,101)&&
            !warm.claimSource(sourceFrame,101)&&warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true),"fresh explicit planar source is claimed and submitted once");
        auto current=packet.identity;if(mutation==0)++current.generation;
        const auto result=warm.poll(mutation==3?sourceFrame-1:mainFrame,mutation==1?faces::backend+1:faces::backend,
            mutation==2?faces::avatarCookie+1:faces::avatarCookie,current,true,mutation==4?10100u:103u);
        check(result==ImpostorWorldWarmPoll::Failed,"ticket backend lifetime frame and time mutations fail warm retirement binding");}
    {ImpostorWorldWarmRequest warm;check(warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,false)&&warm.claimSource(sourceFrame,101)&&
        warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true)&&warm.poll(mainFrame,faces::backend,faces::avatarCookie,packet.identity,false,102)==ImpostorWorldWarmPoll::Waiting&&
        warm.poll(mainFrame,faces::backend,faces::avatarCookie,packet.identity,true,103)==ImpostorWorldWarmPoll::Ready&&
        warm.activeRenderFrame(mainFrame,faces::avatarCookie)&&!warm.depthRenderFrame(mainFrame,faces::avatarCookie,packet.identity)&&warm.consumed()&&!warm.active(),"fresh planar request waits for exact retired image without depth routing and consumes only its actual main frame");}
    std::cout<<"PASS OTHER prim planar mode3 CPU "<<checks<<" checks cases=1 devices=0 GLContexts=0\n";
}
inline void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;
    auto artifacts=shared::sourceClosure(files,"indra/newview/tests/firedodo_native_impostor_other_prim_planar_mode3_test.cpp",
        "scripts/test_native_impostor_other_prim_planar_mode3.ps1");
    raster::Files stockFiles(output/"stock-source-closure");stockFiles.complete=true;auto stockArtifacts=faces::sourceClosure(stockFiles);
    for(auto& entry:stockArtifacts){auto& value=entry.value().as_object();const auto path=value.at("path").as_string();
        value["path"]="stock-source-closure/"+std::string(path.data(),path.size());}
    vertex::GLContext context;vertex::GLReplay adapter;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);
    glEnable(GL_DEBUG_OUTPUT);glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock;mask::StockPrograms programs(stock);programs.separateSamplerObjects=true;programs.extendedAttachmentSampling=true;
    post::PostOracle forward;material::GLMaterial observer(stock);raster::NativeRaster native(adapter.luid);helpers::retainedDebug=native.info;
    material::status(native.info->SetMessageCountLimit(100000),"retain every unfiltered OTHER primitive planar mode3 diagnostic");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get();mesh_spatial_test::diagnosticQueue=native.queue.Get();
    raster::Files current(output/name());current.complete=true;
    const auto selected=authored();const auto reference=faces::collect(selected);
    raster::Files referenceFiles(current.directory/"packet-mesh-reference");referenceFiles.complete=true;
    const auto referenceRecord=prim::packetReport(referenceFiles,reference,true,false);const auto referenceText=json::serialize(referenceRecord);
    referenceFiles.write("report.json",referenceText.data(),referenceText.size());
    Lifecycle lifecycle;bool sourceObserved=false,sourceMaterialsObserved=false,retiredObserved=false;
    json::array retiredMaterials,samplerDraws;json::object captured;
    const auto observedSource=[&](const ImpostorGenerationSource& packet){
        require(!sourceObserved&&prim::censusOnlyDelta(packet,reference),"actual OTHER primitive source differs only in mesh admission census");
        lifecycle.source(packet);
        raster::Files sourceFiles(current.directory/"packet-source");sourceFiles.complete=true;
        const auto record=prim::packetReport(sourceFiles,packet,false,false);const auto text=json::serialize(record);
        sourceFiles.write("report.json",text.data(),text.size());sourceObserved=true;};
    programs.samplerObjectObserver=[&](const mask::StockPrograms::SamplerObjectObservation& value){samplerDraws.push_back(filtered::samplerObservation(value));};
    auto measured=faces::run(current,stock,programs,forward,observer,native,false,3,
        [&](bool,unsigned,std::array<SkyTextureSnapshot,2>& images){captured=mode3::capture(current,programs,false,profile,images);return true;},
        [&](bool,unsigned,const char* stage,const std::array<SkyTextureSnapshot,2>& images){
            for(unsigned slot=0;slot<2;++slot){require(shared::textureEqual(images[slot],mode3::authoredImage(false,profile,slot)),
                "actual source and retired materials retain the accepted sRGB/trilinear bytes");
                captured.at("textures").as_array()[slot].as_object()[stage]=shared::snapshot(current,"slot"+std::to_string(slot)+"-"+stage,images[slot]);}
            if(std::strcmp(stage,"source")==0){require(!sourceMaterialsObserved,"actual source materials are observed once");sourceMaterialsObserved=true;}
            else {require(std::strcmp(stage,"retired")==0&&!retiredObserved,"actual retired materials are observed once");retiredObserved=true;
                for(unsigned slot=0;slot<2;++slot)retiredMaterials.push_back(shared::snapshot(current,"retired-material"+std::to_string(slot),images[slot]));}
        },&selected,false,observedSource,
        [&](const ImpostorGenerationSource& packet,HRESULT result){lifecycle.requested(packet,result);},
        [&](const NativeImpostorAtlasImage& image,HRESULT poll,HRESULT acquire,std::size_t published,std::size_t discarded){
            lifecycle.retired(current,image,poll,acquire,published,discarded);},
        [&](const ImpostorBillboardDraw& draw){lifecycle.planarConsumed(draw);});
    // The unchanged observer records the actual returned planar world endpoint.
    // The original depth endpoint remains an independent numerical diagnostic,
    // retiring after cache destruction without granting world depth routing.
    const auto lifecycleRecord=lifecycle.finish();const auto lifecycleText=json::serialize(lifecycleRecord);
    current.write("lifecycle.json",lifecycleText.data(),lifecycleText.size());
    programs.samplerObjectObserver={};
    require(sourceObserved&&sourceMaterialsObserved&&retiredObserved&&samplerDraws.size()==10,
        "actual source, all physical sampler draws and actual retired ownership were observed");
    require(measured.at("sourceYMirrored").as_bool()&&measured.at("sourceSamplingPolicy").as_string()=="canonical-reference",
        "actual retired mode3 uses mirrored canonical sampling");
    const auto capturedText=json::serialize(captured);current.write("capture.json",capturedText.data(),capturedText.size());
    measured["sourcePacket"]=material::proof("packet-source/report.json",vertex::read(current.directory/"packet-source/report.json",2u*1024u*1024u));
    measured["meshReferencePacket"]=material::proof("packet-mesh-reference/report.json",vertex::read(referenceFiles.directory/"report.json",2u*1024u*1024u));
    measured["censusOnlyDelta"]=true;measured["retiredMaterials"]=retiredMaterials;measured["samplingProfile"]=filtered::profiles[profile];
    measured["samplingWitness"]=material::proof("capture.json",vertex::read(current.directory/"capture.json",2u*1024u*1024u));
    measured["sourceSamplerDraws"]=samplerDraws;measured["materialRecipe"]="filtered-v1";
    measured["originalMaterialCaseIdentity"]=filtered::name(false,profile);measured["alphaMutation"]=nullptr;
    measured["alphaMutationScope"]="material bytes only; mode3 avatar separately declared";measured["noClipWitnesses"]=json::array{};
    measured["lifecycle"]=material::proof("lifecycle.json",vertex::read(current.directory/"lifecycle.json",2u*1024u*1024u));
    base::GlTargets baselineTarget(stock,true);
    const auto baseline=mask::reference(observer,baselineTarget,mask::render(stock,programs,forward,baselineTarget,selected,false));json::array samplingControls;
    const auto control=[&](const char* label,mask::Case wrong,bool positive=true){
        base::GlTargets target(stock,true);const auto actual=mask::reference(observer,target,mask::render(stock,programs,forward,target,wrong,false));
        const auto difference=mask::different(baseline,actual);
        samplingControls.push_back(json::object{{"name",label},{"GL",material::save(current,std::string("sampling-control-")+label,actual)},{"differencePixels",difference}});
        require(positive?difference>0:difference==0,"unchanged full-source sampler controls and physical mip rebase invariance");};
    auto wrong=selected;for(auto& draw:wrong.draws){draw.mesh.image.filter=SkyTextureFilter::Point;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
    control("wrong-filter",wrong);
    programs.extendedAttachmentBaseOverride=0;control("wrong-base",selected,false);programs.extendedAttachmentBaseOverride=-1;
    programs.extendedAttachmentMaxOverride=2;control("wrong-max-mip",selected);programs.extendedAttachmentMaxOverride=-1;
    wrong=selected;for(auto& draw:wrong.draws){draw.mesh.image.format=SkyTextureFormat::LinearRGBA8;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);}
    control("wrong-srgb-decode",wrong);measured["samplingControls"]=samplingControls;
    const auto measuredText=json::serialize(measured);current.write("report.json",measuredText.data(),measuredText.size());
    const auto messages=helpers::debugMessages();json::array errors;
    for(unsigned at=0;at<64;++at){const auto error=glGetError();if(error==GL_NO_ERROR)break;errors.push_back(error);if(at==63)helpers::glRetentionFailure=true;}
    const bool numerical=measured.at("technicalStatus").as_string()=="pass";
    const bool passed=numerical&&messages.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-other-prim-planar-mode3-gpu-v1"},{"technicalStatus",passed?"pass":"fail"},
        {"caseCount",1},{"cases",json::array{json::object{{"name",name()},{"report",material::proof(std::string(name())+"/report.json",vertex::read(current.directory/"report.json",2u*1024u*1024u))}}}},
        {"numericalFailures",numerical?0:1},{"sourceArtifacts",artifacts},{"stockSourceArtifacts",stockArtifacts},
        {"samplingProfiles",json::array{"srgb-trilinear"}},{"sourceRasterModes",json::array{3}},{"sourceMode3Measured",true},
        {"freshPlanarLifecycleMeasured",true},{"actualPlanarConsumerMeasured",true},
        {"diagnosticDepthConsumerOnly",true},{"sourceCameraMetadataDoesNotSelectConsumerMode",true},{"authoredExclusionTraceOnly",true},{"indexedBatchSupport",false},{"indexedBatchCoverageMeasured",false},
        {"physicalDrawTextureLimit",1},{"rootTextureCount",2},{"sourceParityAccepted",false},{"liveCapture",false},
        {"fullSceneParityStatus","not-measured"},{"productionIntegration",true},{"productionAdmissionGateExercised",false},
        {"liveViewerParityMeasured",false},{"liveTargetExclusionMeasured",false},{"GLImageImports",0},{"renderedImageInputs",0},
        {"allOriginalPixelsCompared",true},{"originalTolerancesRetained",true},{"croppedPixels",0},{"excludedPixels",0},
        {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",adapter.luid.LowPart},{"adapterLuidHigh",adapter.luid.HighPart},{"GLRenderer",adapter.renderer},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},
        {"GLCorrectnessIssues",helpers::glCorrectnessIssues},{"GLDriverPerformanceObservations",helpers::glDriverPerformance},
        {"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());helpers::retainedDebug.Reset();
    require(passed,"actual OTHER fresh planar mode3 lifecycle preserves exact ownership and every original full-pixel gate");
    std::cout<<"PASS OTHER prim planar mode3 GPU cases=1 actualCacheGenerations=1 consumerPairs=2 physicalControls=4 samplingControls=4 GLImageImports=0\n";
}
}
