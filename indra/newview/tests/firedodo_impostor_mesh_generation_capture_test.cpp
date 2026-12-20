// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_generation_capture.h"
#include "../firedodo_impostor_mesh_source_capture.h"
#include "../firedodo_native_impostor_registry.h"
#include <iostream>
#include <stdexcept>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool condition,const char* message) { ++checks;if(!condition) throw std::runtime_error(message); }
constexpr Id frame=801,backend=1703;
constexpr Extent extent{16,16};
constexpr std::uintptr_t cookie=91;
constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
constexpr std::array<float,16> sourceProjectionGL{{1.3f,0,0,0,0,1.2f,0,0,0,0,-1.02f,-1,0,0,-.202f,0}};
constexpr std::uint64_t logicalBytes=32768;
using Pass=ImpostorGenerationCapturePass;
struct Ticket
{
    NativeImpostorRegistry registry;
    ImpostorRegistryUuid uuid{};
    ImpostorIdentity identity;
    ImpostorCacheStamp stamp{1,1,1};
    Ticket() {
        uuid[0]=17;const auto issued=registry.observe(uuid,cookie);
        check(issued.accepted(),"test uses a real external registry-issued avatar/lifetime ticket");
        identity={issued.current.avatar,issued.current.resource,issued.current.generation,backend};
    }
    void next() {
        const auto issued=registry.dirty(uuid,cookie);
        check(issued.status==ImpostorRegistryStatus::Dirtied,"retry obtains a newer external generation ticket");
        identity={issued.current.avatar,issued.current.resource,issued.current.generation,backend};++stamp.content;
    }
};
ImpostorDepthCamera camera(Id sourceFrame=frame,Extent size=extent)
{
    ImpostorDepthCamera result;
    check(makeImpostorDepthCameraFromOpenGL(sourceFrame,size,sourceProjectionGL,identity,{},{},result),
        "mesh generation fixture owns actual converted source camera metadata");return result;
}
SkyTextureSnapshot texture(Id resource=2101)
{
    SkyTextureSnapshot result;result.resource=resource;result.revision=1;result.filter=SkyTextureFilter::Point;
    result.mips.push_back({1,1,{29,79,157,255}});return result;
}
enum class Families { All,Simple,Mask };
ImpostorGenerationCaptureFlags flags(Families families=Families::All)
{
    ImpostorGenerationCaptureFlags result;result.meshProfile=true;result.attachmentDraws=2;
    result.meshSimple=families!=Families::Mask;result.meshMask=families!=Families::Simple;return result;
}
std::size_t physicalCount(Families families) { return families==Families::All?4u:2u; }
ImpostorMeshSourcePacket packet(const Ticket& ticket,Id epoch,Families families=Families::All,
    Id sourceFrame=frame,Extent size=extent,bool crossNode=false)
{
    const auto depth=camera(sourceFrame,size);
    ImpostorMeshSourceCapture owner;
    check(owner.begin({sourceFrame,epoch,ticket.identity.resource,ticket.identity.generation},depth,
        {{4101,7,ImpostorMeshSourceNode::noParent,0},{4102,8,0,0}}),"mesh packet begins with distinct linked node ownership");
    auto image=texture();std::array<GrassVertex,3> vertices{};
    vertices[0].position={{-.1f,-.1f,0}};vertices[1].position={{.1f,-.1f,0}};vertices[2].position={{0,.1f,0}};
    for(auto& vertex:vertices) {
        vertex.normal={{0,0,1}};vertex.uv={{.3f,.7f}};vertex.color={{31,93,211,129}};vertex.weights={{109.5f,0,0,0}};
    }
    const std::array<std::uint32_t,3> indices{{0,1,2}};
    Id serial=1;
    for(unsigned family=0;family<2;++family) {
        if((family==0 && families==Families::Mask) || (family==1 && families==Families::Simple)) continue;
        for(unsigned rigged=0;rigged<2;++rigged) {
            GrassDrawMatrices pose;pose.modelView=identity;pose.modelView[11]=-2;
            pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
            pose.modelViewProjection=rigged?depth.projection:impostorDepthMultiply(depth.projection,pose.modelView);
            if(rigged) pose.skin.joints.assign(110,{{1,0,0,0,0,1,0,0,0,0,1,0}});
            AvatarDrawState state;state.scope=AvatarDrawScope::ImpostorGeneration;state.minimumAlpha=family?.37f:0.f;
            GrassDrawSource draw;draw.resource=4201+serial;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=vertices.size();
            draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&image;draw.skinned=rigged!=0;draw.alphaCutoff=state.minimumAlpha;
            const auto kind=family?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple;
            if(crossNode) {
                auto child=draw;child.resource+=100;
                check(owner.appendPhysical(serial++,kind,{draw,child},{0,1},{{13,3},{16,3}},13,6,pose,state),
                    "two linked nodes share one physical source event with original index intervals");
            } else check(owner.appendPhysical(serial++,static_cast<std::uint16_t>(rigged),kind,{draw},pose,state),
                "owned mesh event retains physical static/rigged and SIMPLE/MASK source order");
        }
    }
    ImpostorMeshSourcePacket result;check(owner.finish(result) && result.valid(),"fixture is an actual valid deeply owned native mesh source packet");return result;
}
struct Body
{
    std::array<AvatarVertex,3> vertices{};
    std::array<std::uint32_t,3> indices{{0,1,2}};
    SkyTextureSnapshot image=texture(2201);
    AvatarDrawState state;
    AvatarDrawMatrices pose;
    Body() {
        vertices[0].position={{-.1f,-.1f,0}};vertices[1].position={{.1f,-.1f,0}};vertices[2].position={{0,.1f,0}};
        for(auto& vertex:vertices) {vertex.normal={{0,0,1}};vertex.uv={{.2f,.8f}};vertex.weight=.5f;}
        state.scope=AvatarDrawScope::ImpostorGeneration;state.minimumAlpha=.1f;
        pose.body=true;pose.modelViewProjection=camera().projection;pose.hasSourceProjectionGLZ=true;pose.sourceRasterSubpixelBits=8;
        for(unsigned lane=0;lane<4;++lane) pose.sourceProjectionGLZ[lane]=sourceProjectionGL[lane*4+2];
        for(unsigned joint=0;joint<15;++joint) {
            pose.palette[joint]={{1,0,0,0}};pose.palette[joint+15]={{0,1,0,0}};pose.palette[joint+30]={{0,0,1,-2}};
        }
        check(validImpostorAvatarRasterProjection(pose),"optional classic body retains exact original GL-Z and subpixel source proof");
    }
    AvatarDrawSource source() const {
        AvatarDrawSource result;result.resource=2301;result.revision=1;result.vertices=vertices.data();result.vertexCount=vertices.size();
        result.indices=indices.data();result.indexCount=indices.size();result.texture=&image;result.state=state;result.body=true;return result;
    }
};
void prefix(ImpostorGenerationCapture& capture,Families families=Families::All,std::size_t omitLast=0,bool crossNode=false)
{
    for(unsigned family=0;family<2;++family) {
        if((family==0 && families==Families::Mask) || (family==1 && families==Families::Simple)) continue;
        check(capture.beginPass(family?Pass::DeferredAlphaMask:Pass::DeferredSimple),"source family prefix opens before system-avatar phases");
        const auto count=family==1?2-omitLast:2;
        for(std::size_t draw=0;draw<count;++draw) {
            const auto bytes=capture.nextPhysicalSerial()==1?4u:0u;
            check(capture.reserveReadback(bytes,logicalBytes),"GPU material/CPU source ownership is reserved before recording its physical event");
            check(capture.meshPhysicalDraw(cookie,capture.nextPhysicalSerial(),crossNode?6u:3u,crossNode?6u:3u,bytes,logicalBytes),
                "shared generation context charges exactly one physical mesh event");
        }
        check(capture.endPass(count),"mesh family closes with complete executed physical census");
    }
}
ImpostorGenerationCensus finishPhases(ImpostorGenerationCapture& capture,bool withBody=false)
{
    check(capture.beginPass(Pass::DeferredRigid) && capture.endPass(0),"mesh source witnesses the actual empty rigid phase");
    check(capture.beginPass(Pass::DeferredBody),"system body phase opens after all mesh prefixes");
    if(withBody) {
        Body body;const auto source=body.source();
        check(capture.deferredDraw(cookie,capture.nextPhysicalSerial(),source,body.pose),"optional classic body is observed through existing owned avatar collector");
        body.vertices[0].position[0]=91;body.image.mips[0].bytes[0]=0;
    }
    check(capture.endPass(withBody?1u:0u),"empty or populated classic-body phase has exact census");
    check(capture.beginPass(Pass::DeferredNoop) && capture.endPass(0),"shader-free deferred source phase is explicitly witnessed");
    check(capture.beginPass(Pass::Post0,nullptr,true) && capture.endPass(0),"first corrected source post invocation is witnessed empty");
    check(capture.beginPass(Pass::Post1,nullptr,true) && capture.endPass(0),"repeated corrected source post invocation is independently witnessed empty");
    ImpostorGenerationCensus result;result.complete=true;result.opaqueBodyDraws=withBody?1u:0u;return result;
}
void acceptedSource(bool withBody,Families families)
{
    Ticket ticket;ImpostorGenerationCapture capture(71);const auto depth=camera();
    check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(families),&depth),
        "distinct mesh-profile transaction begins with a real ticket and owned source camera");
    const auto epoch=capture.sourceEpoch();check(epoch==71,"source epoch is independent of frame/resource and native backend");
    auto mesh=packet(ticket,epoch,families);prefix(capture,families);
    const auto before=capture.stats();const auto expected=physicalCount(families);
    check(before.physicalDraws==expected && before.vertices==expected*3 && before.indices==expected*3 &&
        before.textureBytes==4 && before.frameTextureBytes==4 && before.simpleAttachmentDraws==0 &&
        before.frameSourceBytes==expected*logicalBytes,"shared source stats count real mesh events without legacy attachment permission or double reservation charges");
    const auto census=finishPhases(capture,withBody);
    check(capture.finish(ticket.identity,cookie,census,&mesh) && capture.ready(),"complete mesh transaction publishes actual SourceVariant::Mesh");
    mesh={};ImpostorGenerationSource source;ImpostorCacheStamp stamp;
    check(capture.take(source,stamp) && source.valid() && source.variant==ImpostorSourceVariant::Mesh &&
        source.meshSource.geometry.identity().epoch==epoch && source.meshSource.geometry.identity().resource==ticket.identity.resource &&
        source.meshSource.geometry.identity().revision==ticket.identity.generation && source.sourceFrame()==frame &&
        source.sourceExtent().width==extent.width && source.sourceGeometryMetadata() && source.avatar.draws().empty() &&
        source.meshSource.hasAvatar()==withBody && stamp==ticket.stamp,
        "taken source keeps exact epoch/ticket/frame, native D24 geometry metadata and separate optional classic-body ownership");
    if(withBody) check(source.meshSource.avatar.vertices()[0].position[0]!=91 &&
        source.meshSource.avatar.textures()[0].mips[0].bytes[0]==29 && source.census.opaqueBodyDraws==1,
        "aggregation moves the existing deeply owned classic body into mesh profile once");
    auto crossed=source;crossed.variant=ImpostorSourceVariant::Legacy;
    check(!crossed.valid(),"native mesh packet cannot be reinterpreted as the original legacy source variant");
    crossed=source;crossed.simpleAttachmentMeshDrawMask=1;
    check(!crossed.valid(),"mesh variant cannot publish hidden legacy attachment payload labels");
    check(!capture.take(source) && !capture.ready(),"native source is consumable once");
}
void crossNodeTransactions()
{
    for(bool withBody:{false,true}) for(const auto family:{Families::All,Families::Simple,Families::Mask}) {
        Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();
        check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(family),&depth),
            "cross-node generation uses one existing ticket and source context");
        auto mesh=packet(ticket,capture.sourceEpoch(),family,frame,extent,true);
        const auto expected=physicalCount(family);
        check(mesh.census.physicalDraws==expected && mesh.census.nativeRuns==expected*2 &&
            mesh.census.crossNodePhysicalDraws==expected && mesh.census.physicalNodeMemberships==expected*2 &&
            mesh.nodes[0].physicalDraws==expected && mesh.nodes[1].physicalDraws==expected,
            "physical calls, lowered runs and unique physical/node membership stay distinct");
        prefix(capture,family,0,true);const auto before=capture.stats();
        check(before.physicalDraws==expected && before.vertices==expected*6 && before.indices==expected*6,
            "shared frame quotas count the real physical invocation once and all selected geometry");
        const auto census=finishPhases(capture,withBody);
        check(capture.finish(ticket.identity,cookie,census,&mesh),"cross-node packet and optional body complete the existing generation transaction");
        mesh={};ImpostorGenerationSource source;
        check(capture.take(source) && source.valid() && source.meshSource.hasAvatar()==withBody &&
            source.meshSource.physical.size()==expected && source.meshSource.runSpans.size()==expected*2,
            "published source owns complete physical provenance after caller packet expiry");
        auto without=source;without.meshSource.physical.clear();without.meshSource.runSpans.clear();
        std::uint64_t owned=0,stripped=0;
        check(impostorCacheSourceBytes(source,owned) && impostorCacheSourceBytes(without,stripped) && owned>=stripped &&
            owned-stripped==2*(source.meshSource.physical.size()*sizeof(ImpostorMeshSourcePhysical)+
                source.meshSource.runSpans.size()*sizeof(ImpostorMeshSourceRunSpan)),
            "cache reservations charge both deep provenance copies exactly, even for unused malformed optional payloads");
    }
    Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();auto declared=flags();declared.attachmentDraws=1;
    check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,declared,&depth),
        "separate complete-node declaration mismatch starts without granting extra nodes");
    auto mesh=packet(ticket,capture.sourceEpoch(),Families::All,frame,extent,true);
    prefix(capture,Families::All,0,true);const auto census=finishPhases(capture);
    check(mesh.valid() && !capture.finish(ticket.identity,cookie,census,&mesh),
        "independently valid cross-node packet cannot exceed this source attempt's certified node census");
}
void flagsAndCrossProfile()
{
    check(ImpostorGenerationCaptureFlags{}.valid(),"empty legacy flags retain their original system-avatar admission");
    auto legacy=ImpostorGenerationCaptureFlags{};legacy.attachmentDraws=2;legacy.approvedSimpleAttachmentCookies={{19,23}};
    legacy.approvedSimpleAttachmentMeshRoots={{false,true}};legacy.approvedSimpleAttachmentAlphaMaskRoots={{false,true}};
    check(legacy.valid(),"original max-two mixed legacy attachment flags stay valid");
    auto invalidLegacy=legacy;invalidLegacy.approvedSimpleAttachmentCookies[0]=0;
    check(!invalidLegacy.valid(),"legacy root-prefix hole remains invalid despite new mesh source support");
    auto mixed=flags();mixed.approvedSimpleAttachmentCookies[0]=19;check(!mixed.valid(),"mesh profile cannot inherit legacy certified roots");
    mixed=flags();mixed.approvedSimpleAttachmentMeshRoots[0]=true;check(!mixed.valid(),"mesh source flags cannot manufacture legacy mesh-root permissions");
    mixed=flags();mixed.approvedSimpleAttachmentAlphaMaskRoots[0]=true;check(!mixed.valid(),"mesh source flags cannot manufacture legacy MASK-root permissions");
    mixed=flags();mixed.meshProfile=false;check(!mixed.valid(),"mesh-family labels require separate explicit mesh profile");
    for(unsigned kind=0;kind<7;++kind) {
        auto denied=flags();
        if(kind==0) denied.previewAvatar=true;else if(kind==1) denied.forProfile=true;else if(kind==2) denied.specificAttachment=true;
        else if(kind==3) denied.muted=true;else if(kind==4) denied.tooComplex=true;else if(kind==5) denied.rlvSilhouette=true;else denied.unsupportedDraws=1;
        check(!denied.valid(),"mesh profile retains all original privacy/source isolation refusals");
    }
    mixed=flags();mixed.attachmentDraws=129;check(!mixed.valid(),"mesh attachment topology keeps bounded preflight count");
    mixed=flags();mixed.attachmentDraws=0;check(!mixed.valid(),"empty mesh attachment declaration cannot bypass explicit source admission");
    mixed=flags();mixed.meshSimple=mixed.meshMask=false;check(!mixed.valid(),"mesh profile must explicitly declare an observed source family");
    Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();
    check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,legacy,&depth) &&
        capture.beginPass(Pass::DeferredSimple),"legacy attachment scope remains separately armable");
    check(!capture.meshPhysicalDraw(cookie,1,3,3,4,logicalBytes),"mesh physical ownership cannot append to original legacy source profile");capture.cancel();
    ticket.next();check(capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(),&depth) &&
        capture.beginPass(Pass::DeferredSimple),"newer ticket independently opens mesh source prefix");
    const Body body;const auto source=body.source();GrassDrawSource simple;
    std::array<GrassVertex,3> vertices{};for(auto& vertex:vertices) {vertex.normal={{0,0,1}};vertex.color={{255,255,255,255}};}
    simple.resource=1;simple.revision=1;simple.vertices=vertices.data();simple.vertexCount=3;simple.indices=body.indices.data();simple.indexCount=3;simple.texture=&body.image;
    GrassDrawMatrices pose;pose.modelView=identity;pose.modelViewProjection=depth.projection;pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    check(!capture.simpleAttachmentDraw(cookie,1,19,simple,pose,source.state),"legacy simple-attachment append cannot substitute for mesh physical registration");
}
void bindingsAndCompleteness()
{
    // Each refusal starts from an otherwise complete independent native source.
    for(unsigned mismatch=0;mismatch<8;++mismatch) {
        Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();
        check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(),&depth),"negative binding fixture starts valid mesh transaction");
        const auto epoch=capture.sourceEpoch();auto mesh=packet(ticket,epoch);
        prefix(capture,Families::All,mismatch==6?1u:0u);const auto census=finishPhases(capture);
        auto current=ticket.identity;std::uintptr_t currentCookie=cookie;
        if(mismatch==0) mesh=packet(ticket,epoch+1);
        else if(mismatch==1) {++ticket.identity.resource;mesh=packet(ticket,epoch);ticket.identity=current;}
        else if(mismatch==2) {++ticket.identity.generation;mesh=packet(ticket,epoch);--ticket.identity.generation;}
        else if(mismatch==3) mesh=packet(ticket,epoch,Families::All,frame+1);
        else if(mismatch==4) ++current.generation;
        else if(mismatch==5) ++currentCookie;
        const auto* input=mismatch==7?nullptr:&mesh;
        check(!capture.finish(current,currentCookie,census,input) && !capture.ready(),
            "wrong epoch/resource/revision/frame/ticket/lifetime, missing physical event or absent mesh packet refuses whole native source");
        ImpostorGenerationSource output;check(!capture.take(output),"rejected source exposes no successful supported subset");
    }
    {
        Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();
        check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(),&depth),"extent mismatch fixture begins");
        auto mesh=packet(ticket,capture.sourceEpoch(),Families::All,frame,{32,16});prefix(capture);const auto census=finishPhases(capture);
        check(!capture.finish(ticket.identity,cookie,census,&mesh),"packet extent must match exact generation target, even when frame/ticket match and no system body is visible");
    }
    {
        Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();
        check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(Families::Simple),&depth),"family mismatch fixture begins SIMPLE-only source");
        auto mesh=packet(ticket,capture.sourceEpoch(),Families::Mask);prefix(capture,Families::Simple);const auto census=finishPhases(capture);
        check(!capture.finish(ticket.identity,cookie,census,&mesh),"MASK packet cannot borrow a completed SIMPLE-only physical phase");
    }
    {
        Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();
        check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(),&depth),"all-phases completeness fixture begins");
        auto mesh=packet(ticket,capture.sourceEpoch());prefix(capture);ImpostorGenerationCensus census;census.complete=true;
        check(!capture.finish(ticket.identity,cookie,census,&mesh),"complete mesh geometry does not imply witnessed body/noop/post source phases");
    }
    for(unsigned changed=0;changed<3;++changed) {
        Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();
        check(capture.arm(frame,backend) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(),&depth),"exact source camera binding fixture begins");
        auto mesh=packet(ticket,capture.sourceEpoch());
        if(changed==0) mesh.depthCamera.coordinateOrigin[0]+=1;
        else if(changed==1) mesh.depthCamera.anchor[1]+=1;
        else mesh.depthCamera.view[3]+=1;
        check(mesh.valid(),"changed but independently valid packet cannot rely on validity alone to match source camera");
        prefix(capture);const auto census=finishPhases(capture);
        check(!capture.finish(ticket.identity,cookie,census,&mesh),"source coordinate origin, anchor and installed view bind exactly to this generation attempt");
    }
}
void quotasAndCancellation()
{
    Ticket ticket;ImpostorGenerationCapture capture;const auto depth=camera();ImpostorGenerationCaptureLimits limits;
    limits.maxTextureBytes=16;limits.maxOwnedSourceBytes=1024*1024;limits.maxVertices=6;limits.maxIndices=6;
    check(capture.arm(frame,backend,limits) && capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(Families::Simple),&depth) &&
        capture.beginPass(Pass::DeferredSimple),"bounded shared source fixture begins");
    const auto epoch=capture.sourceEpoch();
    check(capture.reserveReadback(4,300) && capture.meshPhysicalDraw(cookie,1,3,3,4,300),"reservation credits are consumed once by real mesh physical event");
    auto stats=capture.stats();check(stats.frameTextureBytes==4 && stats.frameSourceBytes==300 && stats.vertices==3 && stats.indices==3 &&
        stats.textureBytes==4 && stats.ownedSourceBytes==300,"shared quota accounting distinguishes frame readback and owned payload without duplicate charge");
    capture.cancel("intentional-test-cancel");stats=capture.stats();
    check(!capture.active() && !capture.ready() && stats.frameTextureBytes==4 && stats.frameSourceBytes==300,
        "cancellation drops work while retaining irreversible frame readback/source charges");
    ticket.next();check(capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(Families::Simple),&depth) &&
        capture.sourceEpoch()>epoch && capture.beginPass(Pass::DeferredSimple),"retry has new ticket and monotonic epoch without a refunded frame budget");
    check(capture.reserveReadback(2,200),"new source read is reserved before oversized attempted geometry");
    check(!capture.meshPhysicalDraw(cookie,1,7,3,2,200),"too-large selected geometry rejects without allocating or owning it");
    stats=capture.stats();check(stats.physicalDraws==1 && stats.vertices==0 && stats.indices==0 &&
        stats.frameTextureBytes==6 && stats.frameSourceBytes==500,"rejected physical geometry spends its event and prior reservations but no accepted vertex ownership");
    capture.cancel();ticket.next();check(capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(Families::Simple),&depth) &&
        capture.beginPass(Pass::DeferredSimple),"third attempt inherits cumulative frame quotas");
    check(!capture.reserveReadback(11,1) && capture.stats().frameTextureBytes==6,
        "cancelled or failed sources cannot reuse material capacity beyond the remaining frame allowance");
    capture.cancel();check(capture.expire(frame+1) && !capture.armed(),"new viewer frame expires all unsubmitted source ownership");
    ticket.next();check(capture.arm(frame+1,backend,limits) && capture.stats().frameTextureBytes==0 && capture.stats().frameSourceBytes==0,
        "only a genuinely newer arm resets frame budgets");
    const auto nextDepth=camera(frame+1);
    check(capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(Families::Simple),&nextDepth) &&
        capture.beginPass(Pass::DeferredSimple),"new frame opens independently with exact new camera binding");
    check(!capture.meshPhysicalDraw(cookie+1,1,3,3,0,300),"foreign avatar lifetime cannot charge an accepted mesh event");
    capture.cancel();ticket.next();
    check(capture.begin(ticket.identity,cookie,ticket.stamp,extent,flags(Families::Simple),&nextDepth) &&
        capture.beginPass(Pass::DeferredSimple),"oversized logical reservation starts from a fresh source transaction");
    check(!capture.reserveReadback(0,limits.maxOwnedSourceBytes+1) && capture.stats().frameSourceBytes==0,
        "too-large logical source reservation rejects before readback and cannot overflow the frame ledger");
}
}
int main()
{
    try {
        acceptedSource(false,Families::All);acceptedSource(true,Families::All);
        acceptedSource(false,Families::Simple);acceptedSource(false,Families::Mask);
        crossNodeTransactions();flagsAndCrossProfile();bindingsAndCompleteness();quotasAndCancellation();
        std::cout<<"PASS "<<checks<<" mesh generation capture checks\n";return 0;
    } catch(const std::exception& error) {std::cerr<<"FAIL "<<error.what()<<" after "<<checks<<" checks\n";return 1;}
}
