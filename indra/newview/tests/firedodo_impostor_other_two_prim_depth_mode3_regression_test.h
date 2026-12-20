// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace other_two_prim_depth_mode3_test
{
namespace faces=face_textures_test;
namespace prim=prim_faces_test;
namespace mask=mask_attachment_test;
namespace base=impostor_test;
namespace post=impostor_post_test;
namespace source=impostor_simple_attachment_test;
namespace mesh=impostor_mesh_attachment_test;
namespace two=impostor_two_attachment_test;
namespace common=orientation_test;
namespace shared=indexed_sampler_test;
namespace material=material_replay;
namespace raster=raster_replay;
namespace vertex=vertex_replay;
namespace helpers=impostor_raster_gpu_test;
namespace json=boost::json;
using namespace firedodo_native;
using mask::require;
using Writer=impostor_vertex_witness_detail::Writer;
constexpr Id armFrame=800,sourceFrame=801,mainFrame=901;
constexpr std::array<std::uintptr_t,2> rootCookies{{908101,908102}},bridgeCookies{{908201,908202}};
constexpr std::array<const char*,8> controlNames{{"swapWithinRoot0","swapWithinRoot1","swapAcrossRoots","repeatTexture0","omit0","omit1","omit2","omit3"}};
inline const char* name(){return "simple-point-other-two-prim-depth-mode3";}
inline mask::Case authored()
{
    auto result=faces::authored(false,3);
    const auto original=result.draws;result.draws.clear();
    for(unsigned at=0;at<4;++at){auto draw=original[at%2];
        draw.mesh.cookie=rootCookies[at/2];draw.mesh.resource=908111+at;
        for(auto& value:draw.mesh.vertices)value.position[1]=value.position[1]*.45f+(at/2?.38f:-.38f);
        // The new roots retain the original point texture recipe. The second
        // root permutes only RGB; all original texel alpha words stay intact.
        if(at>=2)for(std::size_t offset=0;offset<draw.mesh.image.mips[0].bytes.size();offset+=sizeof(base::Pixel)){
            base::Pixel pixel;std::memcpy(pixel.data(),draw.mesh.image.mips[0].bytes.data()+offset,sizeof(pixel));
            pixel={{pixel[2],pixel[0],pixel[1],pixel[3]}};
            std::memcpy(draw.mesh.image.mips[0].bytes.data()+offset,pixel.data(),sizeof(pixel));}
        draw.mesh.image.resource=908121+at;draw.mesh.image.revision=skyTextureContentRevision(draw.mesh.image);
        result.draws.push_back(std::move(draw));
    }
    return result;
}
inline ImpostorGenerationSource collect(const mask::Case& selected,bool meshRoots=false,json::array* actualCalls=nullptr)
{
    require(selected.draws.size()==4,"new fixture owns exactly four physical draws");
    ImpostorGenerationCaptureFlags flags;
    flags.approvedSimpleAttachmentCookies=rootCookies;
    flags.approvedSimpleAttachmentMeshRoots={meshRoots,meshRoots};
    flags.attachmentDraws=2;
    ImpostorGenerationCapture collector;const ImpostorIdentity captureIdentity{2701,2702,1,faces::backend};
    const ImpostorCacheStamp stamp{1,1,1};const auto sourceCameraMetadata=source::camera(sourceFrame);
    require(collector.arm(sourceFrame,faces::backend)&&collector.begin(captureIdentity,faces::avatarCookie,stamp,{base::side,base::side},flags,&sourceCameraMetadata),
        "actual source collector admits both canonical roots before any physical source callback");
    ImpostorGenerationCensus census;census.complete=true;Id serial=0;
    require(collector.beginPass(ImpostorGenerationCapturePass::DeferredSimple),"complete homogeneous SIMPLE physical phase starts");
    for(unsigned at=0;at<4;++at){const auto& draw=selected.draws[at];const auto root=at/2;
        require(!draw.masked&&draw.mesh.cookie==rootCookies[root]&&draw.mesh.image.resource==908121+at,
            "each actual physical callback belongs to its exact canonical root and owned material");
        const auto physical=draw.source();
        require(collector.simpleAttachmentDraw(faces::avatarCookie,++serial,draw.mesh.cookie,physical,draw.mesh.pose,draw.mesh.state),
            "actual collector deep-owns each physical stream under its independently supplied root cookie");
        if(actualCalls)actualCalls->push_back(json::object{{"root",root},{"rootCookie",draw.mesh.cookie},{"faceMask",1u<<(at%2)},
            {"sourceOrdinal",at},{"drawResource",draw.mesh.resource},{"materialId",draw.mesh.image.resource},{"alphaMask",false}});
        ++census.simpleAttachmentDraws;
        if(meshRoots){++census.simpleAttachmentMeshDraws;census.simpleAttachmentMeshVertices+=draw.mesh.vertices.size();
            census.simpleAttachmentMeshIndices+=draw.mesh.indices.size();}
    }
    census.simpleAttachmentMeshRoots=meshRoots?2u:0u;
    require(collector.endPass(4),"physical source census is four draws from two roots");
    Id avatarOrdinal=0;
    for(const auto pass:{ImpostorGenerationCapturePass::DeferredRigid,ImpostorGenerationCapturePass::DeferredBody}){
        require(collector.beginPass(pass),"original rigid/body phase begins");std::size_t count=0;
        for(const auto& draw:selected.avatar)if(draw.pose.body==(pass==ImpostorGenerationCapturePass::DeferredBody)){
            const auto physical=draw.draw(908303+avatarOrdinal++);
            require(collector.deferredDraw(faces::avatarCookie,++serial,physical,draw.pose),"unchanged point mode3 avatar is deep-owned");
            ++count;census.opaqueBodyDraws+=draw.pose.body;census.rigidEyeDraws+=!draw.pose.body;}
        require(collector.endPass(count),"original rigid/body census remains exact");}
    require(collector.beginPass(ImpostorGenerationCapturePass::DeferredNoop)&&collector.endPass(0),"source noop witnessed");
    for(const auto pass:{ImpostorGenerationCapturePass::Post0,ImpostorGenerationCapturePass::Post1})
        require(collector.beginPass(pass,nullptr,true)&&collector.endPass(0),"both original empty post phases witnessed");
    require(collector.finish(captureIdentity,faces::avatarCookie,census),"complete two-root source transaction finishes atomically");
    ImpostorGenerationSource packet;require(collector.take(packet)&&packet.valid(),"actual complete two-root source packet is immutable");
    return packet;
}
inline bool meshCensus(const ImpostorGenerationSource& packet,bool meshRoots)
{
    return packet.valid()&&!packet.census.attachmentDraws&&packet.census.simpleAttachmentDraws==4&&
        packet.simpleAttachment.draws().size()==4&&packet.simpleAttachment.textures().size()==4&&
        packet.simpleAttachment.vertices().size()==24&&packet.simpleAttachment.indices().size()==96&&
        packet.census.simpleAttachmentMeshRoots==(meshRoots?2u:0u)&&packet.census.simpleAttachmentMeshDraws==(meshRoots?4u:0u)&&
        packet.census.simpleAttachmentMeshVertices==(meshRoots?24u:0u)&&packet.census.simpleAttachmentMeshIndices==(meshRoots?96u:0u)&&
        packet.simpleAttachmentMeshDrawMask==(meshRoots?15u:0u)&&!packet.simpleAttachmentAlphaMaskDrawMask&&
        !packet.census.alphaMaskAttachmentDraws&&!packet.indexedAttachment.enabled();
}
inline std::vector<std::uint8_t> attachmentPayload(const ImpostorGenerationSource& packet)
{
    const auto& geometry=packet.simpleAttachment;const auto& view=packet.simpleAttachmentView;
    require(packet.valid()&&geometry.draws().size()==4&&view.matrices.size()==4&&packet.simpleAttachmentStates.size()==4,
        "only a complete four-physical-draw source can produce the prim renderer-input witness");
    Writer out;out.word(0x50465049u);out.word(2);
    impostor_vertex_witness_detail::identity(out,geometry.identity());
    out.word(view.width);out.word(view.height);out.floats(view.clear);
    out.word(geometry.draws().size());out.word(geometry.vertices().size());out.word(geometry.indices().size());
    for(const auto& value:geometry.vertices()) {
        out.floats(value.position);out.floats(value.normal);out.floats(value.uv);
        for(auto lane:value.color)out.word(lane,1);out.floats(value.weights);
    }
    for(auto value:geometry.indices())out.word(value);
    for(unsigned at=0;at<geometry.draws().size();++at) {
        const auto& draw=geometry.draws()[at];const auto& pose=view.matrices[at];
        out.word(draw.resource,8);out.word(draw.revision,8);
        for(auto value:{draw.firstVertex,draw.vertexCount,draw.firstIndex,draw.indexCount,draw.textureIndex})out.word(value);
        out.word(draw.skinned);out.floats(draw.model);out.floats(draw.textureMatrix);out.scalar(draw.alphaCutoff);
        out.floats(pose.modelViewProjection);out.floats(pose.modelView);out.floats(pose.normalTransform);
        require(pose.skin.joints.empty(),"prim source has no hidden skin palette");out.word(pose.skin.joints.size());
        impostor_vertex_witness_detail::state(out,packet.simpleAttachmentStates[at]);
    }
    return out.bytes;
}
inline bool censusOnlyDelta(const ImpostorGenerationSource& packet,const ImpostorGenerationSource& reference)
{
    if(!meshCensus(packet,false)||!meshCensus(reference,true)||attachmentPayload(packet)!=attachmentPayload(reference)||
        prim::avatarPayload(packet)!=prim::avatarPayload(reference))return false;
    auto normalized=packet.census;normalized.simpleAttachmentMeshRoots=2;normalized.simpleAttachmentMeshDraws=4;
    normalized.simpleAttachmentMeshVertices=24;normalized.simpleAttachmentMeshIndices=96;
    if(prim::census(normalized)!=prim::census(reference.census))return false;
    for(unsigned at=0;at<4;++at)if(!shared::textureEqual(packet.simpleAttachment.textures()[at],reference.simpleAttachment.textures()[at]))return false;
    return packet.depthCamera.enabled&&reference.depthCamera.enabled&&packet.depthCamera.frame==reference.depthCamera.frame&&
        packet.depthCamera.projection==reference.depthCamera.projection&&packet.depthCamera.view==reference.depthCamera.view&&
        packet.depthCamera.coordinateOrigin==reference.depthCamera.coordinateOrigin&&packet.depthCamera.anchor==reference.depthCamera.anchor;
}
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
        {"explicitOtherPerFacePrimMaskDepth",value.explicitOtherPerFacePrimMaskDepth},{"explicitOtherPerFacePrimMaskPlanar",value.explicitOtherPerFacePrimMaskPlanar},{"sourceRasterMode",value.sourceRasterMode},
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
    require(meshCensus(packet,false)&&packet.depthCamera.enabled&&packet.depthCamera.frame==sourceFrame,"actual four-draw packet retains source camera metadata");
    const auto selection=selectImpostorAvatarSourceRaster(packet.avatar,packet.view);
    require(selection.mode==ImpostorAvatarRasterMode::DepthOnlyMirrored&&selection.viewport==0u,"actual avatar selects mode3 with canonical zero source viewport");
    ImpostorWorldObservationKey result;result.identity={packet.identity.avatar,packet.identity.resource,packet.identity.generation,packet.identity.backend};
    result.sourceFrame=packet.avatar.identity().frame;result.avatarCookie=faces::avatarCookie;
    result.width=packet.view.width;result.height=packet.view.height;result.preserveDepth=true;
    result.metadata.rootCount=2;result.metadata.rootFaces={2,2};result.metadata.meshRoots=0;
    result.metadata.geometry={4,24,96,0,0,0};result.explicitOtherPerFacePrimDepth=true;result.sourceRasterMode=static_cast<std::uint32_t>(selection.mode);
    require(result.valid(),"actual ordinary source binds the separately scoped two-root depth mode3 key");return result;
}
inline ImpostorWorldObservationKey retiredKey(const NativeImpostorAtlasImage& image)
{
    require(image.valid()&&static_cast<std::uint32_t>(image.sourceRasterMode())==3u&&image.sourceRasterViewport()==0.f&&
        image.sourceYMirrored()&&image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference&&
        image.simpleAttachmentDrawCount()==4&&image.simpleAttachmentVertexCount()==24&&image.simpleAttachmentIndexCount()==96&&
        !image.simpleAttachmentMeshRootCount()&&!image.simpleAttachmentMeshDrawCount()&&!image.simpleAttachmentMeshVertexCount()&&!image.simpleAttachmentMeshIndexCount()&&
        !image.alphaMaskAttachmentDrawMask()&&!image.alphaMaskAttachmentDrawCount()&&image.alphaMaskAttachmentCutoffs()==std::array<float,8>{}&&
        !image.indexedAttachment().enabled()&&image.depthCamera().enabled&&image.depthCamera().frame==sourceFrame,
        "actual retired lease independently retains typed mode3/zero source selector, four physical draws and neutral SIMPLE cutoffs");
    ImpostorWorldObservationKey result;const auto& value=image.identity();result.identity={value.avatar,value.resource,value.generation,value.backend};
    result.sourceFrame=image.sourceFrame();result.avatarCookie=faces::avatarCookie;const auto leaseExtent=image.extent();
    result.width=leaseExtent.width;result.height=leaseExtent.height;result.preserveDepth=true;
    result.metadata.rootCount=2;result.metadata.rootFaces={2,2};result.metadata.meshRoots=0;
    result.metadata.geometry={image.simpleAttachmentDrawCount(),image.simpleAttachmentVertexCount(),image.simpleAttachmentIndexCount(),0,0,0};
    result.explicitOtherPerFacePrimDepth=true;result.sourceRasterMode=static_cast<std::uint32_t>(image.sourceRasterMode());
    require(result.valid(),"actual retired lease binds a valid two-root depth mode3 key");return result;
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
inline ImpostorAttachmentMaterialMap materialMap(const ImpostorGenerationSource& packet,const json::array& calls)
{
    ImpostorAttachmentMaterialMap result;const auto ids=materials(packet);
    require(calls.size()==4&&result.configure(2,{2,2},{false,false}),"authored canonical roots configure the real source association map");
    for(unsigned at=0;at<4;++at){const auto& call=calls[at].as_object();const auto root=static_cast<std::size_t>(raster::integer(call.at("root")));
        const auto face=static_cast<std::uint32_t>(raster::integer(call.at("faceMask")));
        require(root==at/2&&raster::integer(call.at("sourceOrdinal"))==at&&raster::integer(call.at("rootCookie"))==rootCookies[root]&&
            raster::integer(call.at("materialId"))==ids[at]&&result.record(root,face,false,at,ids[at]),
            "actual collector callback order binds every owned source material to its exact canonical root and TE face");}
    require(result.bindSourceMaterials(ids,4,0),"actual complete physical material order binds the two-root map");return result;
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
inline json::object packetReport(raster::Files& files,const ImpostorGenerationSource& packet,bool meshRoots,const json::array& calls)
{
    require(meshCensus(packet,meshRoots),"new raw packet census binds exactly four draws and two roots");
    json::array textureIndices,owned;
    for(const auto& draw:packet.simpleAttachment.draws())textureIndices.push_back(draw.textureIndex);
    for(unsigned at=0;at<4;++at)owned.push_back(shared::snapshot(files,"owned-texture"+std::to_string(at),packet.simpleAttachment.textures()[at]));
    const auto payload=attachmentPayload(packet);
    return {{"schema","firedodo-impostor-other-two-prim-depth-mode3-source-packet-v1"},{"meshRoots",meshRoots},
        {"collectorFlags",json::object{{"approvedRootCookies",shared::array(rootCookies)},{"approvedMeshRoots",json::array{meshRoots,meshRoots}},
            {"approvedAlphaMaskRoots",json::array{false,false}},{"attachmentDraws",2}}},
        {"collectorCalls",calls},{"census",prim::census(packet.census)},{"simpleMeshDrawMask",packet.simpleAttachmentMeshDrawMask},
        {"alphaMaskDrawMask",packet.simpleAttachmentAlphaMaskDrawMask},{"physicalDraws",4},{"textureIndices",textureIndices},
        {"sourceInputs",common::sourceInputs(files,packet)},{"attachmentPayload",common::raw(files,"attachment-payload.bin",payload.data(),payload.size())},
        {"materials",owned},{"sourceRasterMode",static_cast<unsigned>(selectImpostorAvatarSourceRaster(packet.avatar,packet.view).mode)},
        {"sourceRasterViewport",selectImpostorAvatarSourceRaster(packet.avatar,packet.view).viewport},
        {"width",packet.view.width},{"height",packet.view.height},{"depthCameraEnabled",packet.depthCamera.enabled}};
}
inline json::array attachmentInputs(raster::Files& files,const mask::Case& selected)
{
    auto result=faces::attachmentInputs(files,selected);
    for(unsigned at=0;at<4;++at){auto& draw=result[at].as_object();draw["rootIndex"]=at/2;draw["rootCookie"]=rootCookies[at/2];draw["faceMask"]=1u<<(at%2);}
    return result;
}
inline json::object geometryComparison(const std::array<base::Pixel,base::side*base::side>& actual,const mask::MaskGeometryOracle& oracle)
{
    std::array<std::uint64_t,4> coverage{},gradient{};std::uint64_t mismatches=0;float maximum=0;
    for(unsigned at=0;at<base::side*base::side;++at){const auto& a=actual[at];const auto& b=oracle.owners[at];bool failed=a[2]!=b[2]||a[3]!=b[3];
        for(unsigned lane=0;lane<4;++lane)failed|=!std::isfinite(a[lane])||!std::isfinite(b[lane]);
        if(b[3]==0)failed|=a!=base::Pixel{}||b!=base::Pixel{};
        else if(b[3]==1&&b[2]>=1&&b[2]<=32&&b[2]==std::floor(b[2])){const auto draw=static_cast<unsigned>(b[2]-1)/8;
            ++coverage[draw];gradient[draw]+=std::abs(b[0])>=.00002f||std::abs(b[1])>=.00002f;}
        else failed=true;
        for(unsigned lane=0;lane<2;++lane){const auto error=std::abs(a[lane]-b[lane]);maximum=std::max(maximum,error);failed|=error>=.00002f;}
        mismatches+=failed;}
    return {{"pixels",base::side*base::side},{"mismatchPixels",mismatches},{"gradientBound",.00002f},{"gradientMaxError",maximum},
        {"rootCoverage",json::array{coverage[0]+coverage[1],coverage[2]+coverage[3]}},
        {"rootNonzeroGradient",json::array{gradient[0]+gradient[1],gradient[2]+gradient[3]}},
        {"drawCoverage",shared::array(coverage)},{"drawNonzeroGradient",shared::array(gradient)},{"primitiveOwner","physical-draw"}};
}
inline mask::Case alteredCase(unsigned which)
{
    require(which<controlNames.size(),"bounded named four-draw physical control");auto result=authored();
    if(which==0)std::swap(result.draws[0].mesh.image,result.draws[1].mesh.image);
    else if(which==1)std::swap(result.draws[2].mesh.image,result.draws[3].mesh.image);
    else if(which==2)std::swap(result.draws[0].mesh.image,result.draws[2].mesh.image);
    else if(which==3)for(unsigned at=1;at<4;++at)result.draws[at].mesh.image=result.draws[0].mesh.image;
    else result.draws.erase(result.draws.begin()+(which-4));return result;
}
class Lifecycle
{
    ImpostorWorldWarmRequest warm;ImpostorWorldExclusionLedger ledger;ImpostorAttachmentMaterialMap map;
    ImpostorWorldObservationKey submittedKey,leaseKey;std::uint32_t submittedViewport=0,retiredViewport=0;
    std::vector<std::uint8_t> submittedPayload;std::array<std::uint64_t,8> sourceIds{},leaseIds{};
    bool sourceObserved=false,requestObserved=false,retiredObserved=false,depthObserved=false,consumersReturned=false;
    json::array events,ledgerEvents,retiredMaterials,mainResolutions,sourceCalls;
    json::object sourceCamera,retiredCamera,actualDepthConsumer;
    HRESULT requestResult=E_PENDING,pollResult=E_PENDING,acquireResult=S_FALSE;std::size_t published=0,discarded=0;
    void event(const char* phase,Id frame,std::uint64_t time)
    {
        events.push_back(json::object{{"phase",phase},{"frame",frame},{"time",time},{"backend",faces::backend},{"cookie",faces::avatarCookie},
            {"sourceFrame",warm.sourceFrame()},{"readyFrame",warm.readyFrame()},{"identity",identity(warm.identity())},
            {"preserveDepth",warm.preserveDepth()},{"needsSource",warm.needsSource()},{"active",warm.active()},
            {"activeRenderFrame",warm.activeRenderFrame(mainFrame,faces::avatarCookie)},
            {"depthRenderFrame",warm.depthRenderFrame(mainFrame,faces::avatarCookie,warm.identity())},
            {"actualSuccessfulRequestObserved",requestObserved},{"actualRetiredLeaseObserved",retiredObserved},{"actualConsumersReturned",consumersReturned}});
    }
    void trace(const char* phase,bool result)
    {ledgerEvents.push_back(json::object{{"phase",phase},{"frame",mainFrame},{"result",result}});require(result,"authored two-root ledger follows production state-machine transitions");}
public:
    void source(const ImpostorGenerationSource& packet,const json::array& calls)
    {
        require(!sourceObserved&&warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,true),"depth request arms fresh without a borrowed pending producer");
        event("arm",armFrame,100);require(warm.claimSource(sourceFrame,101),"fresh depth request claims exactly this source frame");
        event("claim-source",sourceFrame,101);submittedKey=sourceKey(packet);submittedViewport=selectImpostorAvatarSourceRaster(packet.avatar,packet.view).viewport;submittedPayload=attachmentPayload(packet);
        sourceCamera=camera(packet.depthCamera);sourceIds=materials(packet);sourceCalls=calls;map=materialMap(packet,calls);sourceObserved=true;
    }
    void requested(const ImpostorGenerationSource& packet,HRESULT result)
    {
        require(sourceObserved&&!requestObserved&&result==S_OK&&sameImpostorWorldObservationKey(submittedKey,sourceKey(packet))&&
            submittedPayload==attachmentPayload(packet)&&
            firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthBackendAllowed(faces::backend,faces::backend,packet.identity.backend)&&
            warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true),"actual successful cache request binds exactly the fresh claimed source");
        requestResult=result;requestObserved=true;event("request-success",sourceFrame,102);
    }
    void retired(raster::Files& files,const NativeImpostorAtlasImage& image,HRESULT poll,HRESULT acquire,std::size_t publishedCount,std::size_t discardedCount)
    {
        require(requestObserved&&!retiredObserved&&poll==S_OK&&acquire==S_OK&&publishedCount==1&&!discardedCount,
            "actual cache retirement publishes exactly one requested generation");
        leaseKey=retiredKey(image);retiredViewport=static_cast<std::uint32_t>(image.sourceRasterViewport());require(sameImpostorWorldObservationKey(submittedKey,leaseKey),"complete actual source and retired lease keys match");
        for(unsigned at=0;at<4;++at){const auto* value=image.simpleAttachmentMaterial(at);require(value!=nullptr,"every retired physical material is owned");
            leaseIds[at]=value->resource;retiredMaterials.push_back(shared::snapshot(files,"lifecycle-retired-material"+std::to_string(at),*value));}
        require(map.matchesSourceMaterials(leaseIds,4,0)&&sourceIds==leaseIds&&!image.simpleAttachmentMaterial(4),"all four actual lease materials retain exact source root/face ownership");
        require(warm.poll(mainFrame,faces::backend,faces::avatarCookie,image.identity(),image.valid(),103)==ImpostorWorldWarmPoll::Ready,
            "actual retired generation becomes ready only on its exact later consumer frame");
        retiredCamera=camera(image.depthCamera());require(retiredCamera==sourceCamera,"full enabled source camera metadata survives actual cache retirement");
        pollResult=poll;acquireResult=acquire;published=publishedCount;discarded=discardedCount;retiredObserved=true;event("retired-ready",mainFrame,103);
        trace("arm",ledger.arm(leaseKey,mainFrame,rootCookies,bridgeCookies));
    }
    void depthConsumed(const ImpostorBillboardDraw& draw)
    {
        require(retiredObserved&&!depthObserved&&warm.depthRenderFrame(mainFrame,faces::avatarCookie,draw.identity)&&
            sameImpostorIdentity(draw.identity,warm.identity())&&draw.image.valid()&&sameImpostorIdentity(draw.identity,draw.image.identity())&&
            draw.image.sourceFrame()==sourceFrame&&draw.depthCamera.enabled&&camera(draw.depthCamera)==camera(source::camera(mainFrame))&&
            camera(draw.image.depthCamera())==retiredCamera&&static_cast<std::uint32_t>(draw.image.sourceRasterMode())==3u&&
            draw.image.sourceRasterViewport()==0.f&&draw.image.sourceYMirrored()&&
            draw.image.sourceSamplingPolicy()==ImpostorSourceSamplingPolicy::CanonicalReference,
            "actual depth consumer returns with enabled main camera901 and the exact enabled source camera801 metadata");
        std::array<std::uint64_t,8> drawIds{};
        for(unsigned at=0;at<4;++at){const auto* value=draw.image.simpleAttachmentMaterial(at);require(value!=nullptr,"actual returned consumer retains all physical source materials");drawIds[at]=value->resource;}
        require(map.matchesSourceMaterials(drawIds,draw.image.simpleAttachmentDrawCount(),draw.image.alphaMaskAttachmentDrawMask())&&drawIds==leaseIds,
            "actual returned depth consumer retains the complete source-bound four-material map");
        const auto imageExtent=draw.image.extent();
        actualDepthConsumer={{"afterReturn",true},{"identity",identity(draw.identity)},{"leaseIdentity",identity(draw.image.identity())},
            {"sourceFrame",draw.image.sourceFrame()},{"drawDepthCamera",camera(draw.depthCamera)},{"sourceDepthCamera",camera(draw.image.depthCamera())},
            {"sourceRasterMode",static_cast<std::uint32_t>(draw.image.sourceRasterMode())},{"sourceRasterViewport",static_cast<std::uint32_t>(draw.image.sourceRasterViewport())},
            {"sourceYMirrored",draw.image.sourceYMirrored()},{"sourceSamplingPolicy",impostorSourceSamplingPolicyName(draw.image.sourceSamplingPolicy())},
            {"width",imageExtent.width},{"height",imageExtent.height},{"materialIds",shared::array(drawIds)}};depthObserved=true;
    }
    json::object finish()
    {
        require(depthObserved&&warm.depthRenderFrame(mainFrame,faces::avatarCookie,warm.identity()),"actual returned depth consumer remains in its exact ready frame");
        consumersReturned=true;event("consumers-retired",mainFrame,104);
        // Current main faces execute in reverse root order and reverse face
        // order. Resolve the exact source association instead of reusing ordinals.
        for(unsigned order=0;order<4;++order){const auto ordinal=3u-order;const auto root=ordinal/2,face=1u<<(ordinal%2);ImpostorAttachmentMaterialMap::Record record;
            require(map.resolve(root,face,false,record)&&record.sourceOrdinal==ordinal&&record.materialId==leaseIds[ordinal],"reversed main root/face order resolves only its own immutable source material");
            mainResolutions.push_back(json::object{{"root",record.root},{"rootCookie",rootCookies[record.root]},{"faceMask",record.faceMask},
                {"alphaMask",record.alphaMask},{"sourceOrdinal",record.sourceOrdinal},{"materialId",record.materialId}});}
        // Authored state-machine evidence, not executed live viewer collectors.
        trace("simple-begin",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Simple,true));
        trace("foreign-simple-candidate",ledger.noteSimpleCandidate(mainFrame,false));
        trace("simple-end",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Simple,false));
        trace("target-root0-cull",ledger.noteAttachmentCull(mainFrame,faces::avatarCookie,rootCookies[0],bridgeCookies[0],true));
        trace("target-root1-cull",ledger.noteAttachmentCull(mainFrame,faces::avatarCookie,rootCookies[1],bridgeCookies[1],true));
        trace("main-seal",ledger.sealMain(mainFrame,leaseKey,1,1,retiredObserved,consumersReturned,true));
        trace("body-begin",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Body,true));
        trace("target-rigid-route",ledger.noteBodyRoute(mainFrame,faces::avatarCookie,ImpostorWorldExclusionRoute::Rigid,true));
        trace("target-body-route",ledger.noteBodyRoute(mainFrame,faces::avatarCookie,ImpostorWorldExclusionRoute::Body,true));
        trace("body-end",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Body,false));
        trace("alpha-begin",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Alpha,true));
        trace("target-alpha-route",ledger.noteBodyRoute(mainFrame,faces::avatarCookie,ImpostorWorldExclusionRoute::Alpha,true));
        trace("alpha-end",ledger.observeCollector(mainFrame,ImpostorWorldExclusionCollector::Alpha,false));
        trace("final",ledger.finishFinal(mainFrame,leaseKey,true,consumersReturned,true,false));
        require(ledger.snapshot().result==ImpostorWorldExclusionResult::Pass&&!ledger.snapshot().fullSceneParityAccepted&&warm.consumed(),
            "authored route ledger completes without granting live target exclusion or full-scene parity");event("consumed",mainFrame,105);
        return {{"schema","firedodo-impostor-other-two-prim-depth-mode3-lifecycle-v1"},{"sourceKey",key(submittedKey)},{"retiredKey",key(leaseKey)},
            {"sourceCollectorCalls",sourceCalls},{"rootCookies",shared::array(rootCookies)},{"bridgeCookies",shared::array(bridgeCookies)},
            {"warmEvents",events},{"requestHRESULT",requestResult},{"retirementPollHRESULT",pollResult},{"retirementAcquireHRESULT",acquireResult},
            {"published",published},{"discarded",discarded},{"cacheStamp",json::array{1,1,1}},
            {"sourceDepthCamera",sourceCamera},{"retiredDepthCamera",retiredCamera},{"sourceMaterialIds",shared::array(sourceIds)},
            {"retiredMaterialIds",shared::array(leaseIds)},{"retiredMaterials",retiredMaterials},{"mainMaterialResolutions",mainResolutions},
            {"sourceRasterMode",submittedKey.sourceRasterMode},{"sourceRasterViewport",submittedViewport},
            {"retiredSourceRasterMode",leaseKey.sourceRasterMode},{"retiredSourceRasterViewport",retiredViewport},
            {"retiredYMirrored",true},{"retiredSamplingPolicy","canonical-reference"},
            {"actualSuccessfulRequestObserved",requestObserved},{"actualRetiredLeaseObserved",retiredObserved},{"actualConsumersReturned",consumersReturned},
            {"actualDepthConsumerObserved",depthObserved},{"actualDepthConsumer",actualDepthConsumer},
            {"rootFaceAssociationAuthored",true},{"liveViewerAdmissionMeasured",false},
            {"authoredExclusionTrace",json::object{{"authored",true},{"viewerExecuted",false},{"liveClassificationObserved",false},
                {"targetExclusionAccepted",false},{"fullSceneParityStatus","not-measured"},{"events",ledgerEvents},{"snapshot",snapshot(ledger.snapshot())}}}};
    }
};
inline void cpu()
{
    unsigned checks=0;const auto check=[&](bool value,const char* label){require(value,label);++checks;};
    auto caller=authored();json::array calls,referenceCalls;
    const auto packet=collect(caller,false,&calls),reference=collect(caller,true,&referenceCalls);caller={};
    check(meshCensus(packet,false)&&meshCensus(reference,true)&&censusOnlyDelta(packet,reference),"actual two-root packets preserve four physical renderer streams with only mesh-census classification different");
    check(calls==referenceCalls&&calls.size()==4,"actual callbacks bind every canonical root and physical face in both independent source collectors");
    const auto original=authored();const auto ids=materials(packet);
    for(unsigned at=0;at<4;++at){check(ids[at]==908121+at&&shared::textureEqual(packet.simpleAttachment.textures()[packet.simpleAttachment.draws()[at].textureIndex],original.draws[at].mesh.image),
        "all four actual immutable source materials survive destruction of the caller");
        for(unsigned other=0;other<at;++other)check(packet.simpleAttachment.textures()[at].mips[0].bytes!=packet.simpleAttachment.textures()[other].mips[0].bytes,
            "each physical root face has distinct pixel bytes as well as a distinct resource ID");}
    {
        const auto legacyAvatarPayload=prim::avatarPayload(faces::collect(faces::authored(false,3),false));
        ImpostorVertexWitness legacyAvatarWitness;
        ImpostorMaterialWitness legacyAvatarMaterials;
        std::string avatarComparisonDiagnostic;
        require(decodeImpostorVertexWitness(legacyAvatarPayload[0],legacyAvatarWitness,&avatarComparisonDiagnostic)&&
            legacyAvatarWitness.census.simpleAttachmentDraws==2&&packet.census.simpleAttachmentDraws==4,
            "comparison-only witness contexts independently retain two and four attachment draws");
        require(decodeImpostorMaterialWitness(legacyAvatarPayload[1],legacyAvatarPayload[0],legacyAvatarMaterials,&avatarComparisonDiagnostic),
            "original avatar material witness retains its exact original vertex binding");
        // Comparison-only re-encoding accounts for the new attachment census.
        // Actual source packets and exported witnesses remain unchanged.
        legacyAvatarWitness.census.simpleAttachmentDraws=4;
        std::array<std::vector<std::uint8_t>,2> contextualAvatarPayload;
        require(encodeImpostorVertexWitness(legacyAvatarWitness,contextualAvatarPayload[0],&avatarComparisonDiagnostic),
            "only the original witness attachment-count context is rebased");
        legacyAvatarMaterials.vertexWitnessBytes=contextualAvatarPayload[0].size();
        legacyAvatarMaterials.vertexWitnessFNV64=impostor_vertex_witness_detail::hash(contextualAvatarPayload[0],contextualAvatarPayload[0].size());
        require(encodeImpostorMaterialWitness(legacyAvatarMaterials,contextualAvatarPayload[0],contextualAvatarPayload[1],&avatarComparisonDiagnostic),
            "unchanged avatar materials rebind only to that comparison vertex context");
        check(prim::avatarPayload(packet)==contextualAvatarPayload,
            "all original avatar vertex and material bytes match after the explicit two-to-four attachment context change");
    }
    const auto observed=sourceKey(packet);
    check(observed.valid()&&observed.metadata.rootCount==2&&observed.metadata.rootFaces==std::array<std::size_t,2>{{2,2}}&&observed.preserveDepth&&observed.sourceRasterMode==3,
        "new explicitly bounded source key owns exactly two SIMPLE prim roots and a depth mode3 consumer");
    for(unsigned mutation=0;mutation<18;++mutation){auto wrong=observed;
        switch(mutation){case 0:wrong.explicitOtherPerFacePrimDepth=false;break;case 1:wrong.sourceRasterMode=1;break;case 2:wrong.sourceRasterMode=0;break;
        case 3:wrong.sourceRasterMode=2;break;case 4:wrong.preserveDepth=false;break;case 5:wrong.metadata.meshRoots=1;break;
        case 6:wrong.metadata.geometry.meshDraws=1;break;case 7:wrong.metadata.geometry.meshVertices=6;break;case 8:wrong.metadata.geometry.meshIndices=24;break;
        case 9:wrong.metadata.rootFaces[0]=1;break;case 10:wrong.metadata.rootFaces[1]=1;break;case 11:wrong.metadata.rootCount=3;break;
        case 12:wrong.attachmentAlphaMask=true;break;case 13:wrong.explicitOtherPerFacePrimMaskDepth=true;break;
        case 14:wrong.explicitOtherPerFacePrimPlanar=true;break;case 15:wrong.explicitOtherPerFacePrimMaskPlanar=true;break;
        case 16:wrong.indexedAttachment=true;break;default:wrong.mixedWorldAttachments=true;break;}
        check(!wrong.valid()&&!sameImpostorWorldObservationKey(observed,wrong),"two-root depth3 cannot alias a different family raster consumer or mesh-root scope");}
    for(unsigned mutation=0;mutation<8;++mutation){auto wrong=observed;
        switch(mutation){case 0:++wrong.identity.avatar;break;case 1:++wrong.identity.resource;break;case 2:++wrong.identity.generation;break;case 3:++wrong.identity.backend;break;
        case 4:++wrong.sourceFrame;break;case 5:++wrong.avatarCookie;break;case 6:++wrong.width;break;default:++wrong.height;break;}
        check(!sameImpostorWorldObservationKey(observed,wrong),"identity frame extent and incarnation cannot borrow source ownership");}
    const auto map=materialMap(packet,calls);check(map.matchesSourceMaterials(ids,4,0),"actual complete four-material map is bound");
    for(unsigned order=0;order<4;++order){const auto ordinal=3u-order;ImpostorAttachmentMaterialMap::Record record;
        check(map.resolve(ordinal/2,1u<<(ordinal%2),false,record)&&record.sourceOrdinal==ordinal&&record.materialId==ids[ordinal],"reverse root and face callbacks resolve exact physical source identity");}
    for(unsigned mutation=0;mutation<6;++mutation){auto wrong=ids;
        if(mutation<4)++wrong[mutation];else if(mutation==4)std::swap(wrong[0],wrong[2]);else wrong[7]=ids[0];
        check(!map.matchesSourceMaterials(wrong,4,0),"any physical material mutation cross-root swap or nonneutral tail rejects the exact source binding");}
    for(unsigned mutation=0;mutation<4;++mutation){ImpostorAttachmentMaterialMap::Record record;
        check(!map.resolve(mutation==0?2u:0u,mutation==1?3u:mutation==2?4u:1u,mutation==3,record),"unowned root combined face foreign face and family fail resolution");}
    const auto rejects=[&](const std::function<void()>& action,const char* label){bool rejected=false;try{action();}catch(const std::exception&){rejected=true;}check(rejected,label);};
    for(unsigned at=0;at<4;++at)for(unsigned mutation=0;mutation<5;++mutation){auto wrong=calls;auto& call=wrong[at].as_object();
        const char* field=mutation==0?"root":mutation==1?"rootCookie":mutation==2?"faceMask":mutation==3?"sourceOrdinal":"materialId";
        call[field]=raster::integer(call.at(field))+1;
        rejects([&]{(void)materialMap(packet,wrong);},"malformed physical source root cookie face ordinal or material cannot bind a complete source map");}
    for(unsigned at=0;at<4;++at)for(unsigned mutation=0;mutation<3;++mutation){auto wrong=authored();
        if(mutation==0)++wrong.draws[at].mesh.cookie;else if(mutation==1)wrong.draws[at].masked=true;else ++wrong.draws[at].mesh.image.resource;
        rejects([&]{(void)other_two_prim_depth_mode3_test::collect(wrong);},"actual collector refuses a foreign canonical root family or physical material identity");}
    const auto max=(std::numeric_limits<std::uint64_t>::max)();
    for(const auto arm:{Id(0),faces::backend,max})for(const auto current:{Id(0),faces::backend,faces::backend+1,max})
        for(const auto identityBackend:{Id(0),faces::backend,faces::backend+1,max})
            check(firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthBackendAllowed(arm,current,identityBackend)==
                (arm==faces::backend&&current==faces::backend&&identityBackend==faces::backend),"all three backend epoch observations bind exactly one current owner");
    {ImpostorWorldWarmRequest warm;check(!warm.arm(armFrame,faces::backend,faces::avatarCookie,100,packet.identity,sourceFrame,true),"depth intent cannot adopt a pending producer");}
    {ImpostorWorldWarmRequest warm;check(warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,true)&&!warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true),"source success without the fresh claim cannot become active");}
    for(unsigned mutation=0;mutation<5;++mutation){ImpostorWorldWarmRequest warm;
        check(warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,true)&&warm.claimSource(sourceFrame,101)&&!warm.claimSource(sourceFrame,101)&&
            warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true),"two-root depth owner claims the exact source only once");
        auto current=packet.identity;if(mutation==0)++current.generation;
        check(warm.poll(mutation==3?sourceFrame-1:mainFrame,mutation==1?faces::backend+1:faces::backend,mutation==2?faces::avatarCookie+1:faces::avatarCookie,
            current,true,mutation==4?10100u:103u)==ImpostorWorldWarmPoll::Failed,"changed ticket backend incarnation frame and timeout fail retired generation binding");}
    {ImpostorWorldWarmRequest warm;check(warm.arm(armFrame,faces::backend,faces::avatarCookie,100,{},0,true)&&warm.claimSource(sourceFrame,101)&&
        warm.submitted(sourceFrame,faces::avatarCookie,packet.identity,true)&&warm.poll(mainFrame,faces::backend,faces::avatarCookie,packet.identity,false,102)==ImpostorWorldWarmPoll::Waiting&&
        warm.poll(mainFrame,faces::backend,faces::avatarCookie,packet.identity,true,103)==ImpostorWorldWarmPoll::Ready&&
        warm.depthRenderFrame(mainFrame,faces::avatarCookie,packet.identity)&&warm.consumed()&&!warm.active(),"fresh two-root depth owner consumes only the actual ready main frame");}
    std::cout<<"PASS OTHER two prim depth mode3 CPU "<<checks<<" checks cases=1 devices=0 GLContexts=0\n";
}
inline json::object run(raster::Files& files,base::Oracle& stock,mask::StockPrograms& programs,post::PostOracle& forward,
    material::GLMaterial& observer,raster::NativeRaster& native,Lifecycle& lifecycle)
{
    const bool masked=false,meshRoot=false;const unsigned mode=3;
    auto selected=authored();auto caller=selected;json::array calls,referenceCalls;
    auto packet=collect(caller,false,&calls);caller={};const auto reference=collect(selected,true,&referenceCalls);
    require(censusOnlyDelta(packet,reference)&&calls==referenceCalls,"actual primitive source differs from the reference only in mesh admission census");
    lifecycle.source(packet,calls);
    for(bool meshReference:{false,true}){raster::Files packetFiles(files.directory/(meshReference?"packet-mesh-reference":"packet-source"));packetFiles.complete=true;
        const auto record=packetReport(packetFiles,meshReference?reference:packet,meshReference,meshReference?referenceCalls:calls);const auto text=json::serialize(record);
        packetFiles.write("report.json",text.data(),text.size());}
    const auto      inputs = common::sourceInputs(files, packet);
    const auto attachmentRecords=attachmentInputs(files,selected);
    base::GlTargets atlas(stock, true), indexedTarget(stock, true);
    const auto      original = mask::render(stock, programs, forward, atlas, selected, false);
    const auto      glImage  = mask::reference(observer, atlas, original);
    const auto indexed   = mask::reference(observer, indexedTarget, mask::render(stock, programs, forward, indexedTarget, selected, true));
    const auto selectors = material::compare(glImage, indexed);
    auto       cache     = std::make_unique<NativeImpostorCache>();
    ImpostorCacheBudget budget;
    budget.maxEntries = budget.maxPending = 1;
    require(cache->create(native.device.Get(), native.queue.Get(), faces::backend, budget) == S_OK,
            "actual one-entry native cache owns all four physical textures under the authored two-root scope");
    const auto requestedIdentity=packet.identity;
    const ImpostorCacheStamp stamp{ 1, 1, 1 };
    two::QueueGate           gate(native.device.Get(), native.queue.Get());
    const auto               submitted = cache->request(packet, stamp);
    if (FAILED(submitted))
        ExitProcess(2);
    require(submitted==S_OK,"actual fresh four-draw request returned success");lifecycle.requested(packet,submitted);
    NativeImpostorAtlasImage image;
    const bool               pending =
        cache->poll() == E_PENDING && cache->acquire(requestedIdentity.avatar, requestedIdentity.resource, stamp, image) == S_FALSE && !image.valid();
    packet = {};
    if (FAILED(gate.fence->Signal(1)))
        ExitProcess(2);
    gate.released = true;
    CloudCommandContext drain;
    if (FAILED(drain.create(native.device.Get(), native.queue.Get())) || FAILED(drain.begin()) || FAILED(drain.submit()) ||
        FAILED(drain.wait(30000)))
        ExitProcess(2);
    std::size_t published = 0, discarded = 0;
    HRESULT retiredPoll=E_PENDING,retiredAcquire=S_FALSE;
    require(submitted == S_OK && pending && (retiredPoll=cache->poll(&published, &discarded)) == S_OK && published == 1 && !discarded &&
                (retiredAcquire=cache->acquire(requestedIdentity.avatar, requestedIdentity.resource, stamp, image)) == S_OK && image.valid() && image.geometry() &&
                image.simpleAttachmentMeshRootCount() == (meshRoot?2u:0u) && image.simpleAttachmentMeshDrawCount() == (meshRoot?4u:0u) &&
                image.simpleAttachmentMeshVertexCount() == (meshRoot?24u:0u) && image.simpleAttachmentMeshIndexCount() == (meshRoot?96u:0u),
            "retired actual cache lease has zero mesh admission counters while retaining every authored physical stream");
    require(image.simpleAttachmentDrawCount()==4&&image.simpleAttachmentVertexCount()==24&&image.simpleAttachmentIndexCount()==96,
        "actual immutable lease owns every new physical stream and topology word");
    lifecycle.retired(files,image,retiredPoll,retiredAcquire,published,discarded);json::array retiredMaterials;
    require(!image.simpleAttachmentMaterial(4)&&!image.simpleAttachmentMaterial((std::numeric_limits<std::size_t>::max)()),"actual retired material accessor refuses absent physical slots");
    for(unsigned at=0;at<4;++at){const auto* owned=image.simpleAttachmentMaterial(at);require(owned!=nullptr&&shared::textureEqual(*owned,selected.draws[at].mesh.image),
        "actual native lease preserves every immutable original point texture byte and sampler word");
        retiredMaterials.push_back(shared::snapshot(files,"retired-material"+std::to_string(at),*owned));}
    std::array<float, 8> cutoffs{};
    if (masked)
    {
        cutoffs[0] = .375f;
        cutoffs[1] = .75f;
    }
    const auto actualCutoffs    = image.alphaMaskAttachmentCutoffs();
    const bool expectedMirrored = masked || mode == 3;
    // Actual mode3 selection is independent of materials; this mirrored
    // source retains canonical sampling while both roots share one atlas.
    const auto expectedSampling =
        !masked && mode == 1 ? ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1 : ImpostorSourceSamplingPolicy::CanonicalReference;
    const bool metadataMatches = image.alphaMaskAttachmentDrawMask() == (masked ? 3u : 0u) &&
                                 image.alphaMaskAttachmentDrawCount() == (masked ? 2u : 0u) &&
                                 std::memcmp(cutoffs.data(), actualCutoffs.data(), sizeof(cutoffs)) == 0 &&
                                 image.sourceYMirrored() == expectedMirrored && image.sourceSamplingPolicy() == expectedSampling;
    if (!metadataMatches)
    {
        json::array actualCutoffValues, expectedCutoffValues, actualCutoffBits, expectedCutoffBits;
        for (unsigned at = 0; at < cutoffs.size(); ++at)
        {
            std::uint32_t actualBits = 0, expectedBits = 0;
            std::memcpy(&actualBits, &actualCutoffs[at], sizeof(actualBits));
            std::memcpy(&expectedBits, &cutoffs[at], sizeof(expectedBits));
            actualCutoffValues.push_back(actualCutoffs[at]);
            expectedCutoffValues.push_back(cutoffs[at]);
            actualCutoffBits.push_back(actualBits);
            expectedCutoffBits.push_back(expectedBits);
        }
        const json::object diagnostic{ { "schema", "firedodo-impostor-face-textures-lease-metadata-failure-v1" },
                                       { "family", masked ? "MASK" : "SIMPLE" },
                                       { "rasterMode", mode },
                                       { "width", image.extent().width },
                                       { "height", image.extent().height },
                                       { "sourceFrame", image.sourceFrame() },
                                       { "actualDrawMask", image.alphaMaskAttachmentDrawMask() },
                                       { "expectedDrawMask", masked ? 3 : 0 },
                                       { "actualMaskDraws", image.alphaMaskAttachmentDrawCount() },
                                       { "expectedMaskDraws", masked ? 2 : 0 },
                                       { "actualCutoffs", actualCutoffValues },
                                       { "expectedCutoffs", expectedCutoffValues },
                                       { "actualCutoffBits", actualCutoffBits },
                                       { "expectedCutoffBits", expectedCutoffBits },
                                       { "actualSourceYMirrored", image.sourceYMirrored() },
                                       { "expectedSourceYMirrored", expectedMirrored },
                                       { "actualSourceSamplingPolicy", impostorSourceSamplingPolicyName(image.sourceSamplingPolicy()) },
                                       { "expectedSourceSamplingPolicy", impostorSourceSamplingPolicyName(expectedSampling) },
                                       { "samplingRequest", "auto" },
                                       { "meshRoots", image.simpleAttachmentMeshRootCount() },
                                       { "meshDraws", image.simpleAttachmentMeshDrawCount() },
                                       { "meshVertices", image.simpleAttachmentMeshVertexCount() },
                                       { "meshIndices", image.simpleAttachmentMeshIndexCount() } };
        const auto         diagnosticText = json::serialize(diagnostic);
        files.write("lease-metadata-failure.json", diagnosticText.data(), diagnosticText.size());
        std::cerr << "OBSERVE lease metadata " << diagnosticText << '\n';
    }
    require(metadataMatches, "actual lease keeps physical MASK bits/cutoffs or canonical SIMPLE zeros independent from root grouping");
    const auto               actual     = common::image(two::readSource(native.device.Get(), native.queue.Get(), image));
    const auto               comparison = material::compare(glImage, actual);
    mask::MaskGeometryOracle geometry(programs, atlas, selected.draws);
    const auto               nativeGeometry = mesh::readGeometry(native.device.Get(), native.queue.Get(), image);
    const auto geometryMetrics=geometryComparison(nativeGeometry,geometry);
    auto                     planar         = base::billboard(image);
    planar.state.cullEnabled                = false;
    base::GlTargets target(stock, false);
    target.bind();
    stock.terminalDraw(planar, atlas);
    const auto planarGL       = target.read();
    const auto planarNative   = base::consume(native.device.Get(), native.queue.Get(), faces::frame({ planar }));
    auto       depth          = planar;
    depth.depthCamera         = source::camera(901);
    depth.modelViewProjection = source::multiply(depth.depthCamera.projection, depth.depthCamera.view);
    source::DepthOracle depthOracle(stock, geometry.texture);
    target.bind();
    depthOracle.draw(depth, atlas, source::camera(801));
    const auto  depthGL = target.read();
    json::array controls;
    bool        controlsPass = true;
    for (unsigned which = 0; which < 8; ++which)
    {
        auto wrong=alteredCase(which);const char* controlName=controlNames[which];
        base::GlTargets alteredAtlas(stock, true), alteredTarget(stock, false);
        const auto altered = mask::reference(observer, alteredAtlas, mask::render(stock, programs, forward, alteredAtlas, wrong, true));
        mask::MaskGeometryOracle alteredGeometry(programs, alteredAtlas, wrong.draws);
        alteredTarget.bind();
        stock.terminalDraw(planar, alteredAtlas);
        const auto          alteredPlanar = alteredTarget.read();
        source::DepthOracle alteredDepthOracle(stock, alteredGeometry.texture);
        alteredTarget.bind();
        alteredDepthOracle.draw(depth, alteredAtlas, source::camera(801));
        const auto alteredDepth     = alteredTarget.read();
        const auto sourceDifference = mask::different(glImage, altered), planarDifference = faces::terminalDifferent(planarGL, alteredPlanar),
                   depthDifference = faces::terminalDifferent(depthGL, alteredDepth);
        controlsPass &= sourceDifference > 0 && planarDifference > 0 && depthDifference > 0;
        controls.push_back(json::object{
            { "name", controlName },
            { "GL", material::save(files, std::string("control-") + controlName, altered) },
            { "differencePixels", sourceDifference },
            { "GLGeometry", common::raw(files, std::string("control-") + controlName + "-geometry.f32", alteredGeometry.owners.data(),
                                        sizeof(alteredGeometry.owners)) },
            { "planar",
              json::object{ { "GL", material::save(files, std::string("control-") + controlName + "-planar", common::image(alteredPlanar)) },
                            { "GLEmissive", common::raw(files, std::string("control-") + controlName + "-planar-emissive.f32",
                                                        alteredPlanar.planes[3].data(), sizeof(alteredPlanar.planes[3])) },
                            { "differencePixels", planarDifference } } },
            { "depthConsumer",
              json::object{ { "GL", material::save(files, std::string("control-") + controlName + "-depth", common::image(alteredDepth)) },
                            { "GLEmissive", common::raw(files, std::string("control-") + controlName + "-depth-emissive.f32",
                                                        alteredDepth.planes[3].data(), sizeof(alteredDepth.planes[3])) },
                            { "differencePixels", depthDifference } } } });
    }
    json::array cutoffValues;
    for (float value : actualCutoffs)
        cutoffValues.push_back(value);
    const auto& coverage   = geometryMetrics.at("drawCoverage").as_array();
    const auto& gradient   = geometryMetrics.at("drawNonzeroGradient").as_array();
    const bool  sourcePass = depth_only_test::passed(comparison) && depth_only_test::passed(selectors) &&
                            raster::integer(geometryMetrics.at("mismatchPixels")) == 0 && raster::integer(coverage[0]) &&
                            raster::integer(coverage[1]) && raster::integer(coverage[2]) && raster::integer(coverage[3]) &&
                            raster::integer(gradient[0]) && raster::integer(gradient[1]) && raster::integer(gradient[2]) && raster::integer(gradient[3]) && controlsPass;
    json::object measured{ { "schema", "firedodo-impostor-other-two-prim-depth-mode3-case-v1" },
                           { "family", masked ? "MASK" : "SIMPLE" },
                           { "rasterMode", mode },
                           { "width", base::side },
                           { "height", base::side },
                           { "technicalStatus", sourcePass ? "pass" : "fail" },
                           { "rootCount", 2 },
                           { "rootCookies", shared::array(rootCookies) },
                           { "rootFaces", json::array{2,2} },
                           { "physicalDrawCount", 4 },
                           { "capturedTextureCount", 4 },
                           { "meshRoots", meshRoot?2:0 },
                           { "meshDraws", meshRoot?4:0 },
                           { "meshVertices", meshRoot?24:0 },
                           { "meshIndices", meshRoot?96:0 },
                           { "indexedBatchSupport", false },
                           { "physicalTextureSelector", 0 },
                           { "simpleVertexAlphaSemantics", "new fixture explicitly chooses zero specular/environment alpha" },
                           { "sourceInputs", inputs },
                           { "attachmentInputs", attachmentRecords },
                           { "sourceAlphaMaskDrawMask", masked ? 3 : 0 },
                           { "sourceAlphaMaskDraws", masked ? 2 : 0 },
                           { "sourceYMirrored", image.sourceYMirrored() },
                           { "sourceSamplingPolicy", impostorSourceSamplingPolicyName(image.sourceSamplingPolicy()) },
                           { "retiredAttachmentMask",
                             json::object{ { "drawMask", image.alphaMaskAttachmentDrawMask() }, { "cutoffs", cutoffValues } } },
                           { "GLNonIndexed", material::save(files, "gl-nonindexed", glImage) },
                           { "GLIndexed", material::save(files, "gl-indexed", indexed) },
                           { "native", material::save(files, "native", actual) },
                           { "comparison", comparison },
                           { "selectorComparison", selectors },
                           { "GLGeometry", common::raw(files, "gl-geometry.f32", geometry.owners.data(), sizeof(geometry.owners)) },
                           { "nativeGeometry", common::raw(files, "native-geometry.f32", nativeGeometry.data(), sizeof(nativeGeometry)) },
                           { "geometryComparison", geometryMetrics },
                           { "primitiveOwner", "physical-draw" },
                           { "controls", controls },
                           { "pendingBlocked", pending },
                           { "callerSourceExpiredBeforeRetirement", true },
                           { "sourceFixtureCallerDestroyedBeforeRequest", true },
                           { "cacheClosedBeforeFinalConsumer", false },
                           { "retiredMeshRoots", image.simpleAttachmentMeshRootCount() },
                           { "retiredMeshDraws", image.simpleAttachmentMeshDrawCount() },
                           { "retiredMeshVertices", image.simpleAttachmentMeshVertexCount() },
                           { "retiredMeshIndices", image.simpleAttachmentMeshIndexCount() } };
    const auto   stage = json::serialize(measured);
    files.write("source-stage.json", stage.data(), stage.size());
    measured["sourceStage"] =
        material::proof("source-stage.json", vertex::read(files.directory / L"source-stage.json", 2u * 1024u * 1024u));
    auto finalFrame = faces::frame({ depth });
    image           = {};
    planar.image    = {};
    depth.image     = {};
    require(cache->close() == S_OK, "cache closes with sole final depth consumer lease outstanding");
    cache.reset();
    const auto depthNative                     = base::consume(native.device.Get(), native.queue.Get(), finalFrame, true);
    lifecycle.depthConsumed(finalFrame.draws[0]);
    measured["cacheClosedBeforeFinalConsumer"] = true;
    measured["planar"]                         = mask::terminal(files, "planar", planarGL, planarNative);
    measured["depthConsumer"]                  = mask::terminal(files, "depth", depthGL, depthNative);
    const auto consumers                       = json::serialize(measured);
    files.write("consumers-stage.json", consumers.data(), consumers.size());
    measured["consumersStage"] =
        material::proof("consumers-stage.json", vertex::read(files.directory / L"consumers-stage.json", 2u * 1024u * 1024u));
    bool terminalPass = true;
    for (const char* field : { "planar", "depthConsumer" })
    {
        auto& consumer     = measured[field].as_object();
        consumer["status"] = consumer["comparison"].as_object()["status"];
        terminalPass &= consumer["status"].as_string() == "pass";
    }
    measured["technicalStatus"] = sourcePass && terminalPass ? "pass" : "fail";
    measured["sourcePacket"]=material::proof("packet-source/report.json",vertex::read(files.directory/"packet-source/report.json",2u*1024u*1024u));
    measured["meshReferencePacket"]=material::proof("packet-mesh-reference/report.json",vertex::read(files.directory/"packet-mesh-reference/report.json",2u*1024u*1024u));
    measured["retiredMaterials"]=retiredMaterials;measured["sourceCollectorCalls"]=calls;measured["censusOnlyDelta"]=true;
    return measured;
}
inline void gpu(const std::filesystem::path& output)
{
    raster::Files files(output);files.complete=true;
    auto artifacts=shared::sourceClosure(files,"indra/newview/tests/firedodo_native_impostor_other_two_prim_depth_mode3_test.cpp",
        "scripts/test_native_impostor_other_two_prim_depth_mode3.ps1");
    raster::Files stockFiles(output/"stock-source-closure");stockFiles.complete=true;auto stockArtifacts=faces::sourceClosure(stockFiles);
    for(auto& entry:stockArtifacts){auto& value=entry.value().as_object();const auto path=value.at("path").as_string();value["path"]="stock-source-closure/"+std::string(path.data(),path.size());}
    vertex::GLContext context;vertex::GLReplay adapter;
    vertex::entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(helpers::observeGL,nullptr);glEnable(GL_DEBUG_OUTPUT);glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    base::Oracle stock;mask::StockPrograms programs(stock);post::PostOracle forward;material::GLMaterial observer(stock);
    raster::NativeRaster native(adapter.luid);helpers::retainedDebug=native.info;material::status(native.info->SetMessageCountLimit(100000),"retain all four-draw two-root unfiltered diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=native.info.Get();
    mesh_spatial_test::diagnosticDevice=native.device.Get();mesh_spatial_test::diagnosticQueue=native.queue.Get();
    raster::Files current(output/name());current.complete=true;Lifecycle lifecycle;auto measured=run(current,stock,programs,forward,observer,native,lifecycle);
    const auto life=lifecycle.finish();const auto lifeText=json::serialize(life);current.write("lifecycle.json",lifeText.data(),lifeText.size());
    measured["lifecycle"]=material::proof("lifecycle.json",vertex::read(current.directory/"lifecycle.json",2u*1024u*1024u));
    const auto childText=json::serialize(measured);current.write("report.json",childText.data(),childText.size());
    const auto messages=helpers::debugMessages();json::array errors;
    for(unsigned at=0;at<64;++at){const auto error=glGetError();if(error==GL_NO_ERROR)break;errors.push_back(error);if(at==63)helpers::glRetentionFailure=true;}
    const bool numerical=measured.at("technicalStatus").as_string()=="pass";
    const bool passed=numerical&&messages.empty()&&!helpers::glCorrectnessIssues&&!helpers::glRetentionFailure&&errors.empty();
    const json::object report{{"schema","firedodo-impostor-other-two-prim-depth-mode3-gpu-v1"},{"technicalStatus",passed?"pass":"fail"},
        {"caseCount",1},{"cases",json::array{json::object{{"name",name()},{"report",material::proof(std::string(name())+"/report.json",vertex::read(current.directory/"report.json",2u*1024u*1024u))}}}},
        {"numericalFailures",numerical?0:1},{"sourceArtifacts",artifacts},{"stockSourceArtifacts",stockArtifacts},
        {"sourceRasterModes",json::array{3}},{"sourceMode3Measured",true},{"freshDepthLifecycleMeasured",true},{"actualDepthConsumerMeasured",true},
        {"authoredExclusionTraceOnly",true},{"indexedBatchSupport",false},{"indexedBatchCoverageMeasured",false},
        {"rootCount",2},{"physicalDrawCount",4},{"physicalControls",8},{"physicalDrawTextureLimit",1},{"rootTextureCount",4},
        {"samplingProfile","point"},{"sourceParityAccepted",false},{"liveCapture",false},{"fullSceneParityStatus","not-measured"},
        {"productionIntegration",true},{"productionAdmissionGateExercised",false},{"liveViewerParityMeasured",false},{"liveTargetExclusionMeasured",false},
        {"GLImageImports",0},{"renderedImageInputs",0},{"allOriginalPixelsCompared",true},{"originalTolerancesRetained",true},{"croppedPixels",0},{"excludedPixels",0},
        {"samePhysicalAdapterByLuid",true},{"adapterLuidLow",adapter.luid.LowPart},{"adapterLuidHigh",adapter.luid.HighPart},{"GLRenderer",adapter.renderer},
        {"unfilteredD3D12Messages",messages},{"unfilteredGLMessages",helpers::glMessages()},{"GLGetErrors",errors},{"GLCorrectnessIssues",helpers::glCorrectnessIssues},
        {"GLDriverPerformanceObservations",helpers::glDriverPerformance},{"GLNotifications",helpers::glOtherNotifications},{"GLRetentionFailure",helpers::glRetentionFailure},
        {"GLClassification","error/undefined/high/other-nonnotification-warning fail; low-or-medium performance observations retained"}};
    const auto text=json::serialize(report);files.write("report.json",text.data(),text.size());helpers::retainedDebug.Reset();
    require(passed,"actual two-root depth generation and all four physical inputs preserve every original full-pixel numerical bound");
    std::cout<<"PASS OTHER two prim depth mode3 GPU cases=1 actualCacheGenerations=1 consumerPairs=2 physicalControls=8 GLImageImports=0\n";
}
}
