// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_impostor_attachment_viewer_fake.h"
#include "../firedodo_impostor_source_attachment_scope.h"
#include "../firedodo_impostor_other_prim_depth_policy.h"
#include "../firedodo_impostor_other_prim_planar_policy.h"

// Fake observations feed the same scoped builder used by source preflight,
// bounds and capture. The production proof retains all geometry decisions.
namespace source_scope_test
{
using firedodo_impostor_viewer_detail::SimpleAttachmentSetProof;
using firedodo_impostor_viewer_detail::buildImpostorSourceAttachmentProof;
unsigned checks=0;
void check(bool condition,const char* message)
{
    ++checks;
    if(!condition) throw std::runtime_error(message);
}
struct Root
{
    LLVOVolume object;
    LLViewerJointAttachment point;
    LLVertexBuffer buffer;
    LLMatrix4 model;
    std::array<LLViewerTexture,3> textures;
    std::array<LLDrawInfo,3> infos;
    LLSpatialBridge bridge;
    LLSpatialPartition partition;
    LLSpatialGroup group;
    void configure(LLVOAvatar& avatar,unsigned identity,bool masked,bool indexed)
    {
        object.id.value=identity; object.avatar=&avatar; object.makeMesh(1000+identity);
        object.materials.resize(3); object.loadedVolume.faces=3;
        object.mDrawable->faces.resize(3); object.mDrawable->bridge=&bridge; object.mDrawable->group=&group;
        bridge.mDrawable=object.mDrawable.get(); partition.bridge=&bridge; group.partition=&partition;
        group.data.push_back({object.mDrawable.get()});
        const auto pass=masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE;
        for(unsigned at=0;at<3;++at) {
            textures[at].id.value=2000+100*identity+at;
            auto& face=object.mDrawable->faces[at];
            face.owner=&object; face.buffer=&buffer; face.texture=&textures[at];
            face.teOffset=static_cast<S32>(at); face.first=at*3; face.offset=static_cast<S32>(at*3);
            if(masked) { face.pool=LLDrawPool::POOL_ALPHA; face.maskable=true; }
            object.materials[at].image=textures[at].id;
            auto& info=infos[at];
            info.mVertexBuffer={&buffer}; info.mTexture={&textures[at]}; info.mTextureList.push_back({&textures[at]});
            info.mModelMatrix=&model; info.mStart=at*3; info.mEnd=at*3+2; info.mOffset=at*3;
            info.mAlphaMaskCutoff=.5f; group.mDrawMap[pass].push_back({&info});
        }
        if(indexed) {
            auto& draw=infos[0]; draw.mTextureList.push_back({&textures[1]});
            draw.mStart=5; draw.mEnd=13; draw.mOffset=4; draw.mCount=9;
            group.mDrawMap[pass].resize(1);
            buffer.vertexCount=14; buffer.indexCount=13; buffer.vertexOffset=32; buffer.selectorOffset=44;
            buffer.vertexData.assign(32+14*16,0); buffer.indexData.assign(13*sizeof(U16),0);
            for(U32 at=0;at<3;++at) {
                auto& face=object.mDrawable->faces[at];
                face.first=5+at*3; face.offset=static_cast<S32>(4+at*3); face.selector=at==1?1u:0u;
                face.texture=&textures[face.selector]; object.materials[at].image=face.texture->id;
                for(U32 corner=0;corner<3;++corner) {
                    const auto vertex=face.first+corner;
                    selector(vertex,face.selector);
                    const auto index=static_cast<U16>(vertex);
                    std::memcpy(buffer.indexData.data()+std::size_t(4+at*3+corner)*sizeof(U16),&index,sizeof(index));
                }
            }
        }
        point.mAttachedObjects.push_back({&object});
    }
    void selector(U32 vertex,U32 value)
    {
        std::memcpy(buffer.vertexData.data()+buffer.vertexOffset+std::size_t(vertex)*16+12,&value,sizeof(value));
    }
};
struct Fixture
{
    LLVOAvatar avatar;
    std::array<Root,2> roots;
    Fixture(bool self,bool masked,bool indexed,bool mixed=false)
    {
        avatar.self=self; avatar.naturalImpostor=!self;
        roots[0].configure(avatar,30,masked,indexed);
        avatar.mAttachmentPoints.emplace(0,&roots[0].point);
        if(mixed) {
            roots[1].configure(avatar,20,!masked,false);
            avatar.mAttachmentPoints.emplace(1,&roots[1].point);
        }
    }
};
struct Bridge
{
    LLUUID expectedId;
    const void* expectedLifetime=nullptr;
    LLVOAvatar* sourceAvatar=nullptr;
    std::uint64_t frame=9,sourceFrame=9;
    bool active=true,needsSource=false,worldMixed=false,selfMixed=false,selfIndexed=false,worldIndexed=false,selfPerFacePrim=false,worldPerFacePrim=false,worldMaskPerFacePrim=false,worldPlanarPerFacePrim=false,worldMaskPlanarPerFacePrim=false,preserveDepth=true;
    std::array<unsigned,6> calls{};
    unsigned maskCalls=0;
    explicit Bridge(LLVOAvatar& avatar):expectedId(avatar.getID()),expectedLifetime(&avatar),sourceAvatar(&avatar) {}
    bool current(const LLUUID& id,const void* lifetime) const
    { return active&&!needsSource&&frame==sourceFrame&&id==expectedId&&lifetime==expectedLifetime; }
    bool nativeImpostorWorldMixedSourceAllowed(const LLUUID& id,const void* lifetime)
    { ++calls[0]; return current(id,lifetime)&&worldMixed; }
    bool nativeImpostorSelfMixedSourceAllowed(const LLUUID& id,const void* lifetime)
    { ++calls[1]; return current(id,lifetime)&&selfMixed; }
    bool nativeImpostorSelfSceneSourceActive(const LLUUID& id,const void* lifetime)
    { ++calls[2]; return current(id,lifetime)&&selfIndexed; }
    bool nativeImpostorWorldIndexedSourceAllowed(const LLUUID& id,const void* lifetime)
    { ++calls[3]; return current(id,lifetime)&&worldIndexed; }
    bool nativeImpostorSelfPerFacePrimSourceAllowed(const LLUUID& id,const void* lifetime)
    { ++calls[4]; return current(id,lifetime)&&selfPerFacePrim; }
    bool nativeImpostorWorldPerFacePrimSourceAllowed(const LLUUID& id,const void* lifetime)
    { ++calls[5];std::size_t rootCount=0;
        // Model the claimed role and current root count only. The unchanged
        // source builder proves geometry policy and rejects conflicting roles.
        for(const auto& point:sourceAvatar->mAttachmentPoints) if(point.second)
            rootCount+=point.second->mAttachedObjects.size();
        return current(id,lifetime)&&worldPerFacePrim!=worldPlanarPerFacePrim&&
        ((worldPerFacePrim&&preserveDepth)||(worldPlanarPerFacePrim&&!preserveDepth))&&
        firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootsAllowed(worldPerFacePrim,preserveDepth,rootCount); }
    bool nativeImpostorWorldMaskPerFacePrimSourceAllowed(const LLUUID& id,const void* lifetime)
    { ++maskCalls; return current(id,lifetime)&&worldMaskPerFacePrim!=worldMaskPlanarPerFacePrim&&
        ((worldMaskPerFacePrim&&preserveDepth)||(worldMaskPlanarPerFacePrim&&!preserveDepth)); }
};
bool empty(const SimpleAttachmentSetProof& proof)
{ return !proof.roots.count&&proof.draws.empty()&&!proof.indexedAllowed&&!proof.otherIndexedAllowed&&
    !proof.explicitSelfPerFacePrims&&!proof.explicitOtherPerFacePrims&&!proof.explicitOtherMaskPerFacePrims; }
void indexed()
{
    for(bool self:{false,true}) for(bool masked:{false,true}) {
        Fixture data(self,masked,true); Bridge bridge(data.avatar); SimpleAttachmentSetProof proof;
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
            "unscoped indexed source stays closed for both avatar roles and ordinary families");
        bridge.selfIndexed=self; bridge.worldIndexed=!self; bridge.calls={};
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.owner(data.avatar)&&
            proof.draws.size()==1&&proof.draws[0].indexed&&proof.matches(proof.draws[0])&&
            proof.indexedAllowed==self&&proof.otherIndexedAllowed==!self,
            "one role-specific live request admits the existing exact physical indexed proof");
        check(bridge.calls==std::array<unsigned,6>{{1,1,self?1u:0u,self?0u:1u,self?1u:0u,self?0u:1u}},
            "both mixed policies and only the actual avatar role indexed and prim policies are queried once");
        for(unsigned mutation=0;mutation<5;++mutation) {
            check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&!empty(proof),
                "same output holds a valid proof before each authorization expires");
            switch(mutation) {
            case 0: ++bridge.expectedId.value; break;
            case 1: bridge.expectedLifetime=&bridge; break;
            case 2: ++bridge.frame; break;
            case 3: bridge.active=false; break;
            default: bridge.needsSource=true; break;
            }
            check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
                "wrong source identity, lifetime, frame, inactive or unclaimed request clears an earlier populated proof");
            bridge.expectedId=data.avatar.getID(); bridge.expectedLifetime=&data.avatar;
            bridge.frame=bridge.sourceFrame; bridge.active=true; bridge.needsSource=false;
        }
        bridge.selfIndexed=!self; bridge.worldIndexed=self;
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
            "a permission for the opposite avatar role cannot admit the physical indexed source");
        bridge.selfIndexed=bridge.worldIndexed=true;
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&
            proof.indexedAllowed==self&&proof.otherIndexedAllowed==!self,
            "simultaneous bridge requests still expose exactly one explicit indexed role to the production proof");
        data.roots[0].selector(9,0);
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
            "authorization never replaces original non-first corner selector ownership");
        data.roots[0].selector(9,1);
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof),"restored original selector owns the entire source again");
        if(!self) {
            data.avatar.naturalImpostor=false;
            check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
                "explicit OTHER authorization never forces a natural impostor classification");
        }
    }
}
void legacyAndMixed()
{
    for(bool self:{false,true}) for(bool masked:{false,true}) {
        Fixture data(self,masked,false); Bridge bridge(data.avatar); SimpleAttachmentSetProof proof;
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.draws.size()==3&&
            !proof.draws[0].indexed&&!proof.indexedAllowed&&!proof.otherIndexedAllowed,
            "existing single-texture physical draws need no indexed source permission");
        Fixture pair(self,masked,false,true); Bridge mixed(pair.avatar);
        check(!buildImpostorSourceAttachmentProof(pair.avatar,mixed,proof)&&empty(proof),
            "default source preflight preserves rejection of the mixed family pair");
        mixed.worldMixed=!self; mixed.selfMixed=self;
        check(buildImpostorSourceAttachmentProof(pair.avatar,mixed,proof)&&proof.owner(pair.avatar)&&
            proof.roots.count==2&&proof.roots.mixedFamilies()&&proof.draws.size()==6,
            "source helper forwards the current exact mixed role opt-in to the unchanged proof");
        mixed.worldMixed=mixed.selfMixed=true;
        check(!buildImpostorSourceAttachmentProof(pair.avatar,mixed,proof)&&empty(proof),
            "ambiguous mixed role flags cannot preserve a previously accepted source proof");
        mixed.worldMixed=self; mixed.selfMixed=!self;
        check(!buildImpostorSourceAttachmentProof(pair.avatar,mixed,proof)&&empty(proof),
            "opposite mixed role never grants the two-root family route");
    }
}
void scopedPerFacePrims()
{
    using firedodo_impostor_viewer_detail::impostorExplicitSelfPerFacePrimRasterAllowed;
    for(bool perFace:{false,true})for(bool capability:{false,true})for(bool self:{false,true})for(bool claim:{false,true})
        for(std::uint32_t mode:{0u,1u,2u,3u,0xffffffffu})
            check(impostorExplicitSelfPerFacePrimRasterAllowed(perFace,capability,self,claim,mode)==
                (!perFace||(capability&&self&&claim&&(mode==1u||mode==3u))),
                "actual modes1/3 require the same fresh SELF capability while modes0/2/unknown and unclaimed new sources refuse");
    for(bool masked:{false,true}) {
        Fixture data(true,masked,false);data.roots[0].object.mesh=false;
        Bridge bridge(data.avatar);SimpleAttachmentSetProof proof;
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
            "missing explicit SELF per-face capability preserves the old prim admission failure");
        bridge.selfPerFacePrim=true;
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.owner(data.avatar)&&proof.roots.meshCount()==0&&
            proof.roots.hasPerFacePrimTextures()&&proof.draws.size()==3&&
            std::none_of(proof.draws.begin(),proof.draws.end(),[](const auto& draw){return draw.indexed;}),
            "the current explicit SELF claim forwards its per-face prim permission without changing physical draw ownership");
        for(unsigned mutation=0;mutation<6;++mutation) {
            check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof),"fresh valid prim source precedes each authorization mutation");
            switch(mutation) {
            case 0:++bridge.expectedId.value;break;case 1:bridge.expectedLifetime=&bridge;break;case 2:++bridge.frame;break;
            case 3:bridge.active=false;break;case 4:bridge.needsSource=true;break;default:bridge.selfPerFacePrim=false;break;
            }
            check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
                "identity, lifetime, current frame, active claim and capability cannot reuse an earlier per-face prim proof");
            bridge.expectedId=data.avatar.getID();bridge.expectedLifetime=&data.avatar;bridge.frame=bridge.sourceFrame;
            bridge.active=true;bridge.needsSource=false;bridge.selfPerFacePrim=true;
        }
        data.roots[0].object.materials[2].image.value=999;
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
            "a non-first current TE edit cannot be hidden behind the explicit request capability");
        Fixture indexed(true,masked,true);indexed.roots[0].object.mesh=false;Bridge indexedBridge(indexed.avatar);
        indexedBridge.selfPerFacePrim=indexedBridge.selfIndexed=true;
        check(!buildImpostorSourceAttachmentProof(indexed.avatar,indexedBridge,proof)&&empty(proof),
            "a fresh SELF claim with both permissions still refuses indexed prim source geometry");
        Fixture other(false,masked,false);other.roots[0].object.mesh=false;Bridge otherBridge(other.avatar);
        otherBridge.selfPerFacePrim=true;otherBridge.worldIndexed=true;
        check(!buildImpostorSourceAttachmentProof(other.avatar,otherBridge,proof)&&empty(proof)&&otherBridge.calls[4]==0,
            "OTHER and natural source preparation never query or borrow the explicit SELF prim capability");
    }
}
void scopedOtherPerFacePrims()
{
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRasterAllowed;
    for(bool perFace:{false,true})for(bool capability:{false,true})for(bool self:{false,true})for(bool natural:{false,true})
        for(bool claim:{false,true})for(bool depth:{false,true})for(std::uint32_t mode:{0u,1u,2u,3u,0xffffffffu})
            check(impostorExplicitOtherPerFacePrimDepthRasterAllowed(perFace,capability,self,natural,claim,depth,mode)==
                (!perFace||(capability&&!self&&natural&&claim&&depth&&(mode==1u||mode==3u))),
                "actual mode1 or mode3 and a fresh natural OTHER depth capability admit the SIMPLE per-face source");
    Fixture data(false,false,false);data.roots[0].object.mesh=false;Bridge bridge(data.avatar);SimpleAttachmentSetProof proof;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"default OTHER still refuses independently textured primitive faces");
    bridge.worldPerFacePrim=true;bridge.calls={};
    check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.owner(data.avatar)&&proof.explicitOtherPerFacePrims&&
        proof.roots.count==1&&proof.roots.meshCount()==0&&proof.draws.size()==3&&bridge.calls[4]==0&&bridge.calls[5]==1,
        "source builder asks only OTHER capability and forwards the same current one-root SIMPLE physical proof");
    for(unsigned mutation=0;mutation<8;++mutation) {
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof),"fresh complete OTHER source precedes each capability mutation");
        switch(mutation) {
        case 0:++bridge.expectedId.value;break;case 1:bridge.expectedLifetime=&bridge;break;case 2:++bridge.frame;break;
        case 3:bridge.active=false;break;case 4:bridge.needsSource=true;break;case 5:bridge.worldPerFacePrim=false;break;
        case 6:bridge.preserveDepth=false;break;default:data.avatar.naturalImpostor=false;break;
        }
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
            "expired identity lifetime frame claim depth capability or natural classification clears the previous OTHER proof");
        bridge.expectedId=data.avatar.getID();bridge.expectedLifetime=&data.avatar;bridge.frame=bridge.sourceFrame;
        bridge.active=true;bridge.needsSource=false;bridge.worldPerFacePrim=true;bridge.preserveDepth=true;data.avatar.naturalImpostor=true;
    }
    data.roots[0].object.materials[2].image.value=999;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"OTHER capability cannot hide a non-first current TE mutation");
    Fixture self(true,false,false);self.roots[0].object.mesh=false;Bridge selfBridge(self.avatar);selfBridge.worldPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(self.avatar,selfBridge,proof)&&empty(proof)&&selfBridge.calls[5]==0,
        "SELF source never queries or borrows OTHER primitive authorization");
    Fixture masked(false,true,false);masked.roots[0].object.mesh=false;Bridge maskedBridge(masked.avatar);maskedBridge.worldPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(masked.avatar,maskedBridge,proof)&&empty(proof),"new OTHER source remains SIMPLE only");
    Fixture indexed(false,false,true);indexed.roots[0].object.mesh=false;Bridge indexedBridge(indexed.avatar);
    indexedBridge.worldPerFacePrim=indexedBridge.worldIndexed=true;
    check(!buildImpostorSourceAttachmentProof(indexed.avatar,indexedBridge,proof)&&empty(proof),"merged indexed primitive source remains unsupported");
}
void scopedOtherTwoSimplePerFacePrims()
{
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootsAllowed;
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRootRasterAllowed;
    for(bool simpleDepth:{false,true})for(bool depth:{false,true})for(std::size_t roots:{0u,1u,2u,3u}) {
        check(impostorExplicitOtherPerFacePrimDepthRootsAllowed(simpleDepth,depth,roots)==(roots==1u||(roots==2u&&simpleDepth&&depth)),
            "second per-face prim root belongs only to the existing explicit SIMPLE depth request");
        for(std::uint32_t mode:{0u,1u,2u,3u,0xffffffffu})for(std::uint32_t viewport:{0u,16400u,0xffffffffu})
            check(impostorExplicitOtherPerFacePrimDepthRootRasterAllowed(simpleDepth,depth,roots,mode,viewport)==
                (roots==1u||(roots==2u&&simpleDepth&&depth&&mode==3u&&!viewport)),
                "two-root SIMPLE packet retains actual typed source3 viewport0 without changing existing one-root raster gates");
    }
    Fixture data(false,false,false);data.roots[0].object.mesh=false;
    data.roots[1].configure(data.avatar,20,false,false);data.roots[1].object.mesh=false;data.avatar.mAttachmentPoints.emplace(1,&data.roots[1].point);
    Bridge bridge(data.avatar);SimpleAttachmentSetProof proof;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"default natural OTHER source cannot borrow two-root SIMPLE authority");
    bridge.worldPerFacePrim=true;
    check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.owner(data.avatar)&&proof.explicitOtherPerFacePrims&&
        proof.roots.count==2&&proof.roots.meshCount()==0&&proof.draws.size()==6,
        "same current explicit depth capability owns all six actual physical draws across both canonical SIMPLE roots");
    bridge.worldPerFacePrim=false;bridge.worldPlanarPerFacePrim=true;bridge.preserveDepth=false;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"existing planar capability cannot admit a second SIMPLE prim root");
    bridge.worldPerFacePrim=true;bridge.worldPlanarPerFacePrim=false;bridge.preserveDepth=true;
    for(unsigned mutation=0;mutation<9;++mutation){
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof),"fresh complete two-root source precedes each identity or claim expiry");
        switch(mutation){case 0:++bridge.expectedId.value;break;case 1:bridge.expectedLifetime=&bridge;break;case 2:++bridge.frame;break;
        case 3:bridge.active=false;break;case 4:bridge.needsSource=true;break;case 5:bridge.worldPerFacePrim=false;break;
        case 6:bridge.preserveDepth=false;break;case 7:data.avatar.naturalImpostor=false;break;default:data.avatar.self=true;break;}
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"expired two-root capability cannot reuse an earlier source proof");
        bridge.expectedId=data.avatar.getID();bridge.expectedLifetime=&data.avatar;bridge.frame=bridge.sourceFrame;bridge.active=true;
        bridge.needsSource=false;bridge.worldPerFacePrim=true;bridge.preserveDepth=true;data.avatar.naturalImpostor=true;data.avatar.self=false;
    }
    data.roots[1].object.materials[2].image.value=999;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"two-root source permission cannot hide a non-first texture mismatch on the other root");
}
void exactOtherPerFaceSourceSelection()
{
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimDepthRasterSelectionAllowed;
    for(bool masked:{false,true})for(std::uint32_t mode:{0u,1u,2u,3u,0xffffffffu})
        for(std::uint32_t width:{0u,1u,16u,512u,513u})for(std::uint32_t height:{0u,1u,32u,512u,513u})
            for(std::uint32_t viewport:{0u,16400u,32784u,524800u,0xffffffffu}) {
                const bool extent=width&&width<=512&&height&&height<=512;
                const bool expected=extent&&((mode==3u&&!viewport)||
                    (mode==1u&&viewport==(width|(height<<10))));
                check(impostorExplicitOtherPerFacePrimDepthRasterSelectionAllowed(masked,mode,viewport,width,height)==expected,
                    "each separately authorized family binds actual mode and bounded asymmetric packed extent without inferring geometry eligibility");
            }
}
void scopedOtherPlanarPerFacePrims()
{
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarRasterAllowed;
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimPlanarFreshRequestAllowed;
    const std::array<std::array<std::uint32_t,2>,8> extents{{{{16,16}},{{16,32}},{{16,17}},{{0,16}},{{513,16}},{{512,512}},{{16,513}},{{16,0}}}};
    for(bool perFace:{false,true})for(bool capability:{false,true})for(bool self:{false,true})for(bool natural:{false,true})
        for(bool claim:{false,true})for(bool depth:{false,true})for(std::uint32_t mode:{0u,1u,2u,3u,0xffffffffu})
            for(std::uint32_t viewport:{0u,16400u,32784u,524800u,0xffffffffu})for(const auto& extent:extents) {
                const auto width=extent[0],height=extent[1];
                const bool bounded=width&&width<=512u&&height&&height<=512u;
                const bool selector=(mode==1u&&!(height&1u)&&viewport==(width|(height<<10u))) || (mode==3u&&viewport==0u);
                check(impostorExplicitOtherPerFacePrimPlanarRasterAllowed(perFace,capability,self,natural,claim,depth,mode,viewport,width,height)==
                    (!perFace||(capability&&!self&&natural&&claim&&!depth&&bounded&&selector)),
                    "only a separate fresh natural OTHER planar capability admits exact mode1 even-height packed or mode3 zero-viewport source words");
            }
    for(bool planar:{false,true})for(bool depth:{false,true})for(bool pending:{false,true})
        for(std::uint64_t source:{0ull,1ull,801ull,0xffffffffffffffffull})
            check(impostorExplicitOtherPerFacePrimPlanarFreshRequestAllowed(planar,depth,pending,source)==
                (!planar||(!depth&&!pending&&!source)),"explicit planar per-face ownership rejects borrowed pending source without changing generic warm behavior");
    Fixture data(false,false,false);data.roots[0].object.mesh=false;Bridge bridge(data.avatar);bridge.preserveDepth=false;SimpleAttachmentSetProof proof;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"an unclaimed planar scene never borrows the explicit depth prim permission");
    bridge.worldPlanarPerFacePrim=true;
    check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.owner(data.avatar)&&proof.explicitOtherPerFacePrims&&
        proof.roots.count==1&&proof.roots.meshCount()==0&&proof.draws.size()==3,"separate current planar capability forwards the same exact SIMPLE physical root proof");
    for(unsigned mutation=0;mutation<8;++mutation) {
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof),"current planar proof precedes each identity or capability expiry");
        switch(mutation){case 0:++bridge.expectedId.value;break;case 1:bridge.expectedLifetime=&bridge;break;case 2:++bridge.frame;break;
        case 3:bridge.active=false;break;case 4:bridge.needsSource=true;break;case 5:bridge.worldPlanarPerFacePrim=false;break;
        case 6:bridge.preserveDepth=true;break;default:data.avatar.naturalImpostor=false;break;}
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"expired planar scope cannot retain an earlier populated physical source proof");
        bridge.expectedId=data.avatar.getID();bridge.expectedLifetime=&data.avatar;bridge.frame=bridge.sourceFrame;bridge.active=true;
        bridge.needsSource=false;bridge.worldPlanarPerFacePrim=true;bridge.preserveDepth=false;data.avatar.naturalImpostor=true;
    }
    bridge.worldPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"ambiguous planar and depth capabilities never authorize a physical source");
    Fixture masked(false,true,false);masked.roots[0].object.mesh=false;Bridge maskedBridge(masked.avatar);
    maskedBridge.preserveDepth=false;maskedBridge.worldPlanarPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(masked.avatar,maskedBridge,proof)&&empty(proof),"new planar permission cannot authorize MASK primitive faces");
    Fixture indexed(false,false,true);indexed.roots[0].object.mesh=false;Bridge indexedBridge(indexed.avatar);
    indexedBridge.preserveDepth=false;indexedBridge.worldPlanarPerFacePrim=true;indexedBridge.worldIndexed=true;
    check(!buildImpostorSourceAttachmentProof(indexed.avatar,indexedBridge,proof)&&empty(proof),"new planar permission cannot authorize indexed primitive geometry");
    Fixture self(true,false,false);self.roots[0].object.mesh=false;Bridge selfBridge(self.avatar);
    selfBridge.preserveDepth=false;selfBridge.worldPlanarPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(self.avatar,selfBridge,proof)&&empty(proof)&&selfBridge.calls[5]==0,"SELF source never queries or borrows OTHER planar capability");
}
void scopedOtherMaskPlanarPerFacePrims()
{
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimMaskPlanarRasterAllowed;
    const std::array<std::array<std::uint32_t,2>,8> extents{{{{16,16}},{{16,32}},{{16,17}},{{0,16}},{{513,16}},{{512,512}},{{16,513}},{{16,0}}}};
    for(bool perFace:{false,true})for(bool capability:{false,true})for(bool self:{false,true})for(bool natural:{false,true})
        for(bool claim:{false,true})for(bool depth:{false,true})for(std::uint32_t mode:{0u,1u,2u,3u,0xffffffffu})
            for(std::uint32_t viewport:{0u,16400u,32784u,17424u,524800u,0xffffffffu})for(const auto& extent:extents) {
                const auto width=extent[0],height=extent[1];
                const bool bounded=width&&width<=512u&&height&&height<=512u;
                const bool selector=(mode==1u&&viewport==(width|(height<<10u))) || (mode==3u&&viewport==0u);
                check(impostorExplicitOtherPerFacePrimMaskPlanarRasterAllowed(perFace,capability,self,natural,claim,depth,mode,viewport,width,height)==
                    (!perFace||(capability&&!self&&natural&&claim&&!depth&&bounded&&selector)),
                    "separate fresh natural OTHER MASK planar capability admits only actual mode1 bounded packed or mode3 zero-viewport extent, including canonical odd heights");
            }
    Fixture data(false,true,false);data.roots[0].object.mesh=false;Bridge bridge(data.avatar);bridge.preserveDepth=false;SimpleAttachmentSetProof proof;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"unclaimed planar MASK source cannot borrow the explicit depth permission");
    bridge.worldMaskPlanarPerFacePrim=true;bridge.calls={};bridge.maskCalls=0;
    check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.owner(data.avatar)&&proof.explicitOtherMaskPerFacePrims&&
        !proof.explicitOtherPerFacePrims&&proof.roots.count==1&&proof.roots.meshCount()==0&&proof.draws.size()==3&&
        bridge.calls[4]==0&&bridge.maskCalls==1,
        "separate current MASK planar capability forwards the existing exact physical MASK per-face root proof");
    for(unsigned mutation=0;mutation<8;++mutation) {
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof),"fresh complete MASK planar source precedes each identity or capability expiry");
        switch(mutation){case 0:++bridge.expectedId.value;break;case 1:bridge.expectedLifetime=&bridge;break;case 2:++bridge.frame;break;
        case 3:bridge.active=false;break;case 4:bridge.needsSource=true;break;case 5:bridge.worldMaskPlanarPerFacePrim=false;break;
        case 6:bridge.preserveDepth=true;break;default:data.avatar.naturalImpostor=false;break;}
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"expired MASK planar scope clears an earlier populated physical source proof");
        bridge.expectedId=data.avatar.getID();bridge.expectedLifetime=&data.avatar;bridge.frame=bridge.sourceFrame;bridge.active=true;
        bridge.needsSource=false;bridge.worldMaskPlanarPerFacePrim=true;bridge.preserveDepth=false;data.avatar.naturalImpostor=true;
    }
    bridge.worldMaskPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"simultaneous MASK planar and depth capabilities refuse the physical source");
    bridge.worldMaskPerFacePrim=false;bridge.worldPlanarPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"simultaneous SIMPLE and MASK planar capabilities never alias source families");
    bridge.worldPlanarPerFacePrim=false;data.roots[0].object.materials[2].image.value=999;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"MASK planar capability cannot hide a non-first current texture mutation");
    Fixture simple(false,false,false);simple.roots[0].object.mesh=false;Bridge simpleBridge(simple.avatar);
    simpleBridge.preserveDepth=false;simpleBridge.worldMaskPlanarPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(simple.avatar,simpleBridge,proof)&&empty(proof),"new MASK planar permission cannot authorize SIMPLE primitive faces");
    Fixture indexed(false,true,true);indexed.roots[0].object.mesh=false;Bridge indexedBridge(indexed.avatar);
    indexedBridge.preserveDepth=false;indexedBridge.worldMaskPlanarPerFacePrim=true;indexedBridge.worldIndexed=true;
    check(!buildImpostorSourceAttachmentProof(indexed.avatar,indexedBridge,proof)&&empty(proof),"new MASK planar permission cannot authorize indexed primitive geometry");
    Fixture self(true,true,false);self.roots[0].object.mesh=false;Bridge selfBridge(self.avatar);
    selfBridge.preserveDepth=false;selfBridge.worldMaskPlanarPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(self.avatar,selfBridge,proof)&&empty(proof)&&selfBridge.maskCalls==0,"SELF source never queries or borrows OTHER MASK planar permission");
    Fixture multi(false,true,false);multi.roots[0].object.mesh=false;multi.roots[1].configure(multi.avatar,20,true,false);
    multi.roots[1].object.mesh=false;multi.avatar.mAttachmentPoints.emplace(1,&multi.roots[1].point);Bridge multiBridge(multi.avatar);
    multiBridge.preserveDepth=false;multiBridge.worldMaskPlanarPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(multi.avatar,multiBridge,proof)&&empty(proof),"new MASK planar permission cannot authorize multiple prim roots");
}
void scopedOtherMaskPerFacePrims()
{
    using firedodo_impostor_viewer_detail::impostorExplicitOtherPerFacePrimMaskDepthRasterAllowed;
    for(bool perFace:{false,true})for(bool capability:{false,true})for(bool self:{false,true})for(bool natural:{false,true})
        for(bool claim:{false,true})for(bool depth:{false,true})for(std::uint32_t mode:{0u,1u,2u,3u,0xffffffffu})
            check(impostorExplicitOtherPerFacePrimMaskDepthRasterAllowed(perFace,capability,self,natural,claim,depth,mode)==
                (!perFace||(capability&&!self&&natural&&claim&&depth&&(mode==1u||mode==3u))),
                "actual mode1 or mode3 and a fresh natural OTHER depth capability admit the MASK per-face source");
    Fixture data(false,true,false);data.roots[0].object.mesh=false;Bridge bridge(data.avatar);SimpleAttachmentSetProof proof;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"default OTHER still refuses independently textured primitive faces");
    bridge.worldMaskPerFacePrim=true;bridge.calls={};bridge.maskCalls=0;
    check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&proof.owner(data.avatar)&&proof.explicitOtherMaskPerFacePrims&&
        proof.roots.count==1&&proof.roots.meshCount()==0&&proof.draws.size()==3&&bridge.calls[4]==0&&bridge.maskCalls==1,
        "source builder asks only OTHER capability and forwards the same current one-root MASK physical proof");
    for(unsigned mutation=0;mutation<8;++mutation) {
        check(buildImpostorSourceAttachmentProof(data.avatar,bridge,proof),"fresh complete OTHER MASK source precedes each capability mutation");
        switch(mutation) {
        case 0:++bridge.expectedId.value;break;case 1:bridge.expectedLifetime=&bridge;break;case 2:++bridge.frame;break;
        case 3:bridge.active=false;break;case 4:bridge.needsSource=true;break;case 5:bridge.worldMaskPerFacePrim=false;break;
        case 6:bridge.preserveDepth=false;break;default:data.avatar.naturalImpostor=false;break;
        }
        check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),
            "expired identity lifetime frame claim depth capability or natural classification clears the previous OTHER proof");
        bridge.expectedId=data.avatar.getID();bridge.expectedLifetime=&data.avatar;bridge.frame=bridge.sourceFrame;
        bridge.active=true;bridge.needsSource=false;bridge.worldMaskPerFacePrim=true;bridge.preserveDepth=true;data.avatar.naturalImpostor=true;
    }
    bridge.worldPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"simultaneous SIMPLE and MASK source permissions refuse rather than alias the family");
    bridge.worldPerFacePrim=false;
    data.roots[0].object.materials[2].image.value=999;
    check(!buildImpostorSourceAttachmentProof(data.avatar,bridge,proof)&&empty(proof),"OTHER capability cannot hide a non-first current TE mutation");
    Fixture self(true,true,false);self.roots[0].object.mesh=false;Bridge selfBridge(self.avatar);selfBridge.worldMaskPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(self.avatar,selfBridge,proof)&&empty(proof)&&selfBridge.maskCalls==0,
        "SELF source never queries or borrows OTHER primitive authorization");
    Fixture masked(false,false,false);masked.roots[0].object.mesh=false;Bridge maskedBridge(masked.avatar);maskedBridge.worldMaskPerFacePrim=true;
    check(!buildImpostorSourceAttachmentProof(masked.avatar,maskedBridge,proof)&&empty(proof),"new OTHER MASK source never borrows the SIMPLE family");
    Fixture indexed(false,true,true);indexed.roots[0].object.mesh=false;Bridge indexedBridge(indexed.avatar);
    indexedBridge.worldMaskPerFacePrim=indexedBridge.worldIndexed=true;
    check(!buildImpostorSourceAttachmentProof(indexed.avatar,indexedBridge,proof)&&empty(proof),"merged indexed primitive source remains unsupported");
}
}
int main()
{
    try {
        source_scope_test::indexed(); source_scope_test::legacyAndMixed(); source_scope_test::scopedPerFacePrims();source_scope_test::scopedOtherPerFacePrims();source_scope_test::scopedOtherMaskPerFacePrims();source_scope_test::exactOtherPerFaceSourceSelection();source_scope_test::scopedOtherPlanarPerFacePrims();source_scope_test::scopedOtherMaskPlanarPerFacePrims();source_scope_test::scopedOtherTwoSimplePerFacePrims();
        std::cout<<"PASS: source attachment scope CPU="<<source_scope_test::checks<<" devices=0 GLContexts=0\n";
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL: "<<error.what()<<'\n'; return 1;
    }
}
