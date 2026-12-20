// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only viewer observations. Production policy decisions are included below.
#define LL_VOAVATAR_H
#define LL_LLVIEWERJOINTATTACHMENT_H
#define LL_LLVIEWEROBJECT_H
#define LL_LLVOVOLUME_H
#define LL_LLTEXTUREENTRY_H
#define LL_DRAWABLE_H
#define LL_LLDRAWPOOL_H
#define LL_LLFACE_H
#define LL_LLVIEWERTEXTURE_H
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using U8=std::uint8_t;
using U16=std::uint16_t;
using U32=std::uint32_t;
using S32=std::int32_t;
using F32=float;
constexpr unsigned LL_PCODE_VOLUME=9;
constexpr U8 LL_SCULPT_TYPE_MESH=5,LL_SCULPT_TYPE_MASK=7;
struct LLUUID {
    unsigned value=0;
    bool isNull() const {return value==0;}
    bool operator==(const LLUUID& b) const {return value==b.value;}
    bool operator!=(const LLUUID& b) const {return !(*this==b);}
    bool operator<(const LLUUID& b) const {return value<b.value;}
};
struct FakeMaterialPointer {bool present=false; bool notNull() const {return present;}};
struct FakeColor {std::array<F32,4> mV{{1,1,1,1}};};
struct LLTextureEntry {
    LLUUID image{81},material;
    FakeColor color;
    FakeMaterialPointer parameters;
    bool fullbright=false,bump=false,shiny=false,gltf=false,overrideGltf=false,renderGltf=false;
    F32 glow=0.f;
    const LLUUID& getID() const {return image;}
    const FakeColor& getColor() const {return color;}
    bool getFullbright() const {return fullbright;}
    F32 getGlow() const {return glow;}
    bool getBumpmap() const {return bump;}
    bool getShiny() const {return shiny;}
    const LLUUID& getMaterialID() const {return material;}
    const FakeMaterialPointer& getMaterialParams() const {return parameters;}
    bool getGLTFMaterial() const {return gltf;}
    bool getGLTFMaterialOverride() const {return overrideGltf;}
    bool getGLTFRenderMaterial() const {return renderGltf;}
};
struct LLVOAvatar;
struct LLViewerObject;
struct LLMeshSkinInfo;
struct FakeFaceSkinPointer {
    const LLMeshSkinInfo* pointer=nullptr;
    const LLMeshSkinInfo* get() const {return pointer;}
    bool notNull() const {return pointer!=nullptr;}
};
// Match the real child_list_t value category (LLPointer<LLViewerObject>),
// rather than letting raw-pointer fakes hide invalid auto* range loops.
struct FakeChildPointer {
    LLViewerObject* object=nullptr;
    FakeChildPointer()=default;
    FakeChildPointer(LLViewerObject* value):object(value) {}
    LLViewerObject* get() const {return object;}
    operator LLViewerObject*() const {return object;}
};
struct LLDrawable;
struct LLSpatialGroup;
struct LLSpatialBridge;
struct LLVertexBuffer;
struct LLViewerTexture {LLUUID id{81}; const LLUUID& getID() const {return id;}};
struct LLDrawPool {
    enum {POOL_SIMPLE=4,POOL_ALPHA_MASK=13,POOL_ALPHA=22,POOL_FULLBRIGHT=5,POOL_AVATAR=15};
    virtual ~LLDrawPool()=default;
    unsigned type=POOL_SIMPLE;bool skip=false;
    virtual bool isFacePool() {return false;}
    unsigned getType() const {return type;}
    bool getSkipRenderFlag() const {return skip;}
};
struct LLFace {
    enum {RIGGED=1};
    LLViewerObject* owner=nullptr;
    LLDrawable* drawable=nullptr;
    LLViewerTexture* texture=nullptr;
    unsigned pool=LLDrawPool::POOL_SIMPLE;
    S32 teOffset=0;
    bool maskable=false;
    LLVertexBuffer* buffer=nullptr;
    U32 first=0,vertices=3,indices=3,selector=0;
    S32 offset=0;
    bool rigged=false;
    LLVOAvatar* mAvatar=nullptr;
    FakeFaceSkinPointer mSkinInfo;
    LLViewerObject* getViewerObject() const {return owner;}
    LLDrawable* getDrawable() const {return drawable;}
    LLViewerTexture* getTexture() const {return texture;}
    unsigned getPoolType() const {return pool;}
    bool canRenderAsMask() {return maskable;}
    S32 getTEOffset() const {return teOffset;}
    LLVertexBuffer* getVertexBuffer() const {return buffer;}
    U32 getGeomIndex() const {return first;}
    U32 getGeomCount() const {return vertices;}
    S32 getIndicesStart() const {return offset;}
    U32 getIndicesCount() const {return indices;}
    U32 getTextureIndex() const {return selector;}
    bool isState(U32 state) const {return state==RIGGED&&rigged;}
};
struct LLViewerOctreeEntryData {};
struct LLDrawable:LLViewerOctreeEntryData {
    std::vector<LLFace> faces;
    S32 missingFace=-1;
    LLSpatialGroup* group=nullptr;
    LLSpatialBridge* bridge=nullptr;
    S32 getNumFaces() const {return static_cast<S32>(faces.size());}
    LLFace* getFace(S32 at) {return at==missingFace?nullptr:&faces.at(static_cast<std::size_t>(at));}
    LLViewerOctreeEntryData* getDrawable() {return this;}
    LLSpatialGroup* getSpatialGroup() {return group;}
    LLSpatialBridge* getSpatialBridge() {return bridge;}
};
struct FakeDrawable {
    LLDrawable value;
    bool present=true;
    explicit operator bool() const {return present;}
    LLDrawable* operator->() {return &value;}
    LLDrawable* get() {return present?&value:nullptr;}
};
struct LLSculptParams {
    LLUUID asset{301}; U8 type=LL_SCULPT_TYPE_MESH;
    const LLUUID& getSculptTexture() const {return asset;}
    U8 getSculptType() const {return type;}
};
struct LLVolumeParams {
    LLUUID asset{301}; U8 type=LL_SCULPT_TYPE_MESH;
    const LLUUID& getSculptID() const {return asset;}
    U8 getSculptType() const {return type;}
    bool isMeshSculpt() const {return (type&LL_SCULPT_TYPE_MASK)==LL_SCULPT_TYPE_MESH;}
};
struct LLVolume {
    LLVolumeParams params;
    bool loaded=true;
    F32 detail=4.f;
    S32 faces=1;
    const LLVolumeParams& getParams() const {return params;}
    bool isMeshAssetLoaded() const {return loaded;}
    F32 getDetail() const {return detail;}
    S32 getNumVolumeFaces() const {return faces;}
};
struct LLMeshSkinInfo {std::uint64_t mHash=1234;};
struct LLViewerObject {
    virtual ~LLViewerObject()=default;
    LLUUID id{1};
    LLVOAvatar* avatar=nullptr;
    LLViewerObject* parent=nullptr;
    bool dead=false,attachment=true,hud=false,mesh=false,rigged=false,flexible=false,sculpted=false;
    bool animated=false,mGLTFAsset=false,missingTE=false,authoredAvailable=true;
    mutable unsigned recursiveHelperCalls=0;
    unsigned pcode=LL_PCODE_VOLUME;
    FakeDrawable mDrawable;
    LLSculptParams authored;
    LLVolume* volume=nullptr;
    std::vector<FakeChildPointer> children;
    std::vector<LLTextureEntry> materials;
    bool isDead() const {return dead;}
    const LLUUID& getID() const {return id;}
    LLViewerObject* getParent() const {return parent;}
    bool isAttachment() const {return attachment;}
    LLVOAvatar* getAvatar() const {++recursiveHelperCalls; return avatar;}
    bool isHUDAttachment() const {return hud;}
    unsigned getPCode() const {return pcode;}
    bool isMesh() const {return mesh;}
    bool isRiggedMesh() const {return rigged;}
    bool isFlexible() const {return flexible;}
    bool isSculpted() const {return sculpted||mesh;}
    bool isAnimatedObject() const {++recursiveHelperCalls; return animated;}
    const std::vector<FakeChildPointer>& getChildren() const {return children;}
    U8 getNumTEs() const {return static_cast<U8>(materials.size());}
    const LLTextureEntry* getTE(U8 at) const {return missingTE?nullptr:&materials.at(at);}
    const LLSculptParams* getSculptParams() const {return authoredAvailable?&authored:nullptr;}
    LLVolume* getVolume() const {return volume;}
};
struct LLVOVolume:LLViewerObject {
    LLVolume loadedVolume;
    LLMeshSkinInfo skin;
    bool skinPresent=false,skinUnavailable=true;
    S32 lod=3;
    const LLMeshSkinInfo* getSkinInfo() const {return skinPresent?&skin:nullptr;}
    bool isSkinInfoUnavaliable() const {return skinUnavailable;}
    S32 getLOD() const {return lod;}
    std::vector<LLViewerTexture> textures;
    void faces(std::size_t count) {
        materials.resize(count); textures.resize(count); mDrawable->faces.resize(count);
        loadedVolume.faces=static_cast<S32>(count); volume=&loadedVolume;
        for(std::size_t at=0;at<count;++at) {
            auto& face=mDrawable->faces[at]; face.owner=this; face.drawable=mDrawable.get();
            face.teOffset=static_cast<S32>(at); face.texture=&textures[at];
            materials[at].image.value=200+static_cast<unsigned>(at);
            textures[at].id=materials[at].image;
        }
    }
    void makeMesh(bool skinned=false) {mesh=true;rigged=skinned;skinPresent=skinned;}
};
struct FakeBorrowedObject {LLViewerObject* object=nullptr; LLViewerObject* get() const {return object;}};
struct LLViewerJointAttachment {std::vector<FakeBorrowedObject> mAttachedObjects;};
struct LLVOAvatar:LLViewerObject {
    bool self=false,naturalImpostor=false;
    std::map<int,LLViewerJointAttachment*> mAttachmentPoints;
};

#include "../firedodo_impostor_mesh_attachment_viewer_policy.h"

namespace {
unsigned checks=0;
void check(bool condition,const char* message) {
    ++checks; if(!condition) throw std::runtime_error(message);
}
struct Fixture {
    LLVOAvatar avatar,other;
    std::array<LLVOVolume,5> objects;
    std::array<LLViewerJointAttachment,5> points;
    Fixture() {
        avatar.id.value=700;other.id.value=701;
        for(std::size_t at=0;at<objects.size();++at) {
            objects[at].id.value=50-static_cast<unsigned>(at)*10;
            objects[at].avatar=&avatar;objects[at].faces(1);
        }
    }
    void root(std::size_t at) {
        objects[at].parent=&avatar;objects[at].attachment=true;
        points[at].mAttachedObjects.push_back({&objects[at]});
        avatar.mAttachmentPoints.emplace(static_cast<int>(at),&points[at]);
    }
    void child(std::size_t parent,std::size_t child) {
        objects[parent].children.push_back(&objects[child]);
        objects[child].parent=&objects[parent];objects[child].attachment=false;
    }
};
bool cleared(const FiredodoImpostorMeshAttachmentSet& set) {
    if(set.built || set.avatar || !set.avatarId.isNull() || set.rootCount || set.nodeCount ||
        set.faceCount || set.meshNodeCount || set.riggedNodeCount || set.ignoredHudRoots) return false;
    for(const auto& node:set.nodes) if(node.object || !node.id.isNull() || node.drawable || node.faceCount) return false;
    for(const auto& face:set.faces) if(face.face || face.texture || !face.authoredTexture.isNull()) return false;
    return true;
}
void mixedWorldTree() {
    Fixture data;data.root(0);data.root(4);data.child(0,1);data.child(1,2);
    data.objects[0].faces(2);data.objects[1].faces(3);
    data.objects[1].makeMesh(true);data.objects[4].makeMesh(false);
    data.objects[0].mDrawable->faces[1].pool=LLDrawPool::POOL_ALPHA;
    data.objects[0].mDrawable->faces[1].maskable=true;
    data.objects[1].mDrawable->faces[1].pool=LLDrawPool::POOL_ALPHA;
    data.objects[1].mDrawable->faces[1].maskable=true;
    data.objects[1].textures[2].id.value=909; // Resolved baked-on-mesh image.
    FiredodoImpostorMeshAttachmentSet set;const char* reason="stale";
    check(firedodoImpostorMeshAttachmentsPolicy(data.avatar,set,&reason)&&!reason&&set.built,
        "mixed static/rigged, linked roots and per-face textures are one admitted source profile");
    check(set.rootCount==2&&set.nodeCount==4&&set.faceCount==7&&set.meshNodeCount==2&&set.riggedNodeCount==1,
        "census counts the whole linked world attachment tree");
    check(set.nodes[0].object==&data.objects[4]&&set.nodes[3].object==&data.objects[0],
        "nodes have canonical UUID order rather than attachment-point order");
    bool sawAlias=false,sawChild=false;std::size_t masks=0;
    for(std::size_t at=0;at<set.faceCount;++at) {
        const auto& face=set.faces[at];masks+=face.alphaMask?1u:0u;
        if(face.textureId.value==909) sawAlias=face.authoredTexture.value==202;
        check(face.face->getViewerObject()==set.nodes[face.node].object&&face.teOffset>=0,
            "every output face retains exact node and authored TE ownership");
    }
    for(std::size_t at=0;at<set.nodeCount;++at) {
        const auto& node=set.nodes[at];
        check(node.rootIndex<set.nodeCount&&set.nodes[node.rootIndex].object==node.root,
            "every flat node identifies its canonical attachment root");
        if(node.object==&data.objects[2]) sawChild=node.parent==&data.objects[1]&&node.root==&data.objects[0];
    }
    check(sawAlias&&sawChild&&masks==2,"BOM aliases, deep children and mixed face families retain distinct records");
    const auto frozen=set;
    data.avatar.mAttachmentPoints.clear();
    data.avatar.mAttachmentPoints.emplace(30,&data.points[4]);
    data.avatar.mAttachmentPoints.emplace(10,&data.points[0]);
    check(firedodoImpostorMeshAttachmentsPolicy(data.avatar,set)&&sameFiredodoImpostorMeshAttachments(set,frozen),
        "attachment-point traversal ordering does not alter the same owned source");
    check(firedodoImpostorMeshAttachmentsCurrent(data.avatar,frozen),"unchanged graph remains current");
    std::swap(data.objects[1].mDrawable->faces[0],data.objects[1].mDrawable->faces[2]);
    check(firedodoImpostorMeshAttachmentsPolicy(data.avatar,set)&&!sameFiredodoImpostorMeshAttachments(set,frozen),
        "drawable face replacement retains canonical TE order but invalidates borrowed face lifetimes");
    std::swap(data.objects[1].mDrawable->faces[0],data.objects[1].mDrawable->faces[2]);
    data.avatar.self=true;data.avatar.naturalImpostor=false;
    check(firedodoImpostorMeshAttachmentsCurrent(data.avatar,frozen),
        "preflight does not grant or alter the separate caller's privacy/natural eligibility decisions");
}
void excludedHudAndEmpty() {
    Fixture data;FiredodoImpostorMeshAttachmentSet set;const char* reason=nullptr;
    check(firedodoImpostorMeshAttachmentsPolicy(data.avatar,set,&reason)&&set.built&&!set.nodeCount&&!set.faceCount,
        "an empty world attachment tree has an explicit successful census");
    const auto empty=set;data.root(0);data.objects[0].hud=true;
    data.objects[0].mGLTFAsset=true;data.objects[0].materials[0].gltf=true;
    data.objects[0].children.push_back(&data.objects[0]);
    check(firedodoImpostorMeshAttachmentsPolicy(data.avatar,set)&&set.ignoredHudRoots==1&&
        !set.nodeCount&&!set.faceCount&&sameFiredodoImpostorMeshAttachments(empty,set),
        "HUD roots and their unsupported or cyclic contents never enter world source census");
    check(data.objects[0].recursiveHelperCalls==0,"ignored HUD never invokes recursive ownership helpers");
    data.avatar.id.value=0;set=empty;
    check(!firedodoImpostorMeshAttachmentsPolicy(data.avatar,set,&reason)&&cleared(set)&&reason,
        "invalid avatar identity refuses atomically even for an empty tree");
}
void unsupportedFamilies() {
    for(unsigned field=0;field<24;++field) {
        Fixture data;data.root(0);data.child(0,1);data.objects[1].makeMesh(true);
        auto& object=data.objects[1];auto& material=object.materials[0];auto& face=object.mDrawable->faces[0];
        switch(field) {
        case 0:material.fullbright=true;break;case 1:material.glow=.1f;break;
        case 2:material.bump=true;break;case 3:material.shiny=true;break;
        case 4:material.material.value=9;break;case 5:material.parameters.present=true;break;
        case 6:material.gltf=true;break;case 7:material.overrideGltf=true;break;case 8:material.renderGltf=true;break;
        case 9:material.color.mV[3]=.5f;break;
        case 10:face.pool=LLDrawPool::POOL_ALPHA;face.maskable=false;break;
        case 11:face.pool=LLDrawPool::POOL_ALPHA_MASK;break;
        case 12:face.pool=LLDrawPool::POOL_FULLBRIGHT;break;
        case 13:object.flexible=true;break;case 14:object.mesh=false;object.sculpted=true;break;
        case 15:object.mGLTFAsset=true;break;case 16:object.animated=true;break;
        case 17:object.mesh=false;break;
        case 18:object.rigged=false;break;
        case 19:object.skinPresent=false;break;
        case 20:material.color.mV[0]=std::numeric_limits<F32>::quiet_NaN();break;
        case 21:material.color.mV[1]=std::numeric_limits<F32>::infinity();break;
        case 22:material.color.mV[2]=-1.f;break;
        default:material.color.mV[0]=2.f;break;
        }
        FiredodoImpostorMeshAttachmentSet set;set.built=true;set.nodeCount=99;const char* reason=nullptr;
        check(!firedodoImpostorMeshAttachmentsPolicy(data.avatar,set,&reason)&&cleared(set)&&reason,
            "one unsupported descendant refuses the complete source without partial body promotion");
    }
}
void ownershipAndInvalidFaces() {
    for(unsigned field=0;field<28;++field) {
        Fixture data;data.root(0);data.child(0,1);
        auto& root=data.objects[0];auto& child=data.objects[1];auto& face=child.mDrawable->faces[0];
        switch(field) {
        case 0:data.points[0].mAttachedObjects[0].object=nullptr;break;
        case 1:root.dead=true;break;case 2:root.id.value=0;break;case 3:root.attachment=false;break;
        case 4:root.parent=&data.other;break;case 5:root.avatar=&data.other;break;
        case 6:child.parent=&data.other;break;case 7:root.children.push_back(nullptr);break;
        case 8:root.children.push_back(&child);break;case 9:child.children.push_back(&root);break;
        case 10:data.points[0].mAttachedObjects.push_back({&root});break;
        case 11:child.id=root.id;break;case 12:child.dead=true;break;
        case 13:child.pcode=99;break;case 14:child.hud=true;break;
        case 15:child.mDrawable.present=false;break;case 16:child.volume=nullptr;break;
        case 17:child.loadedVolume.faces=2;break;case 18:child.mDrawable->faces.clear();break;
        case 19:child.mDrawable->missingFace=0;break;
        case 20:face.owner=&root;break;case 21:face.drawable=root.mDrawable.get();break;
        case 22:face.teOffset=-1;break;case 23:face.teOffset=1;break;
        case 24:child.missingTE=true;break;case 25:child.materials[0].image.value=0;break;
        case 26:face.texture=nullptr;break;default:child.textures[0].id.value=0;break;
        }
        FiredodoImpostorMeshAttachmentSet set;set.built=true;const char* reason=nullptr;
        check(!firedodoImpostorMeshAttachmentsPolicy(data.avatar,set,&reason)&&cleared(set)&&reason,
            "invalid structure, identity, lifetime or face ownership refuses atomically");
        if(field==4||field==6||field==7||field==8||field==9||field==10||field==11)
            check(root.recursiveHelperCalls==0&&child.recursiveHelperCalls==0,
                "corrupt parent/cycle/duplicate graphs are rejected before recursive viewer helpers");
    }
    Fixture duplicate;duplicate.root(0);duplicate.objects[0].faces(2);
    duplicate.objects[0].mDrawable->faces[1].teOffset=0;
    FiredodoImpostorMeshAttachmentSet set;const char* reason=nullptr;
    check(!firedodoImpostorMeshAttachmentsPolicy(duplicate.avatar,set,&reason)&&cleared(set),
        "duplicate TE ownership cannot hide a missing authored face");
    Fixture shared;shared.root(0);shared.root(1);shared.child(0,2);
    shared.objects[1].children.push_back(&shared.objects[2]);
    check(!firedodoImpostorMeshAttachmentsPolicy(shared.avatar,set,&reason)&&cleared(set),
        "one descendant cannot be claimed by two source roots");
}
void meshAssets() {
    for(unsigned field=0;field<11;++field) {
        Fixture data;data.root(0);auto& object=data.objects[0];object.makeMesh();
        switch(field) {
        case 0:object.authoredAvailable=false;break;case 1:object.authored.asset.value=0;break;
        case 2:object.authored.type=1;break;case 3:object.loadedVolume.loaded=false;break;
        case 4:object.loadedVolume.params.asset.value=999;break;
        case 5:object.loadedVolume.params.type=1;break;
        case 6:object.skinUnavailable=false;break;
        case 7:object.lod=-1;break;case 8:object.lod=4;break;
        case 9:object.loadedVolume.detail=0;break;
        default:object.loadedVolume.detail=std::numeric_limits<F32>::quiet_NaN();break;
        }
        FiredodoImpostorMeshAttachmentSet set;const char* reason=nullptr;
        check(!firedodoImpostorMeshAttachmentsPolicy(data.avatar,set,&reason)&&cleared(set)&&reason,
            "authored asset, loaded LOD and static/rigged mesh skin state are exact source requirements");
    }
    Fixture pending;pending.root(0);pending.objects[0].makeMesh(true);pending.objects[0].skinUnavailable=false;
    FiredodoImpostorMeshAttachmentSet set;
    check(firedodoImpostorMeshAttachmentsPolicy(pending.avatar,set)&&set.riggedNodeCount==1,
        "a present loaded skin is accepted without requiring the static-mesh no-skin flag");
}
void bounds() {
    for(std::size_t count:{64u,65u,128u,129u}) {
        LLVOAvatar avatar;avatar.id.value=700;LLViewerJointAttachment point;
        std::vector<std::unique_ptr<LLVOVolume>> objects;
        for(std::size_t at=0;at<count;++at) {
            auto node=std::make_unique<LLVOVolume>();node->id.value=100+static_cast<unsigned>(at);
            node->avatar=&avatar;node->faces(1);objects.push_back(std::move(node));
        }
        objects[0]->parent=&avatar;point.mAttachedObjects.push_back({objects[0].get()});
        avatar.mAttachmentPoints.emplace(1,&point);
        for(std::size_t at=1;at<count;++at) {
            objects[0]->children.push_back(objects[at].get());objects[at]->parent=objects[0].get();
            objects[at]->attachment=false;
        }
        FiredodoImpostorMeshAttachmentSet set;const char* reason=nullptr;
        const bool accepted=firedodoImpostorMeshAttachmentsPolicy(avatar,set,&reason);
        check(accepted==(count==64),"the complete source admits exactly the bounded face maximum");
        if(count==64) check(set.nodeCount==64&&set.faceCount==64,"no admitted linked node or face was truncated");
        else check(cleared(set)&&reason&&std::string(reason)==(count==129?"mesh-attachment-node-budget":"mesh-attachment-face-budget"),
            "node and face overflows report distinct atomic budget refusals");
    }
    Fixture data;data.root(0);data.objects[0].faces(64);FiredodoImpostorMeshAttachmentSet set;
    check(firedodoImpostorMeshAttachmentsPolicy(data.avatar,set)&&set.faceCount==64,
        "64 distinct faces on one loaded node retain authored TE identities");
    data.objects[0].faces(65);
    check(!firedodoImpostorMeshAttachmentsPolicy(data.avatar,set)&&cleared(set),
        "a single node cannot exceed the shared 64-face source budget");
}
void currentObservation() {
    Fixture data;data.root(0);data.child(0,1);data.objects[1].makeMesh(true);
    FiredodoImpostorMeshAttachmentSet frozen;const char* reason=nullptr;
    check(firedodoImpostorMeshAttachmentsPolicy(data.avatar,frozen),"freeze a complete current source");
    for(unsigned field=0;field<11;++field) {
        Fixture changed;changed.root(0);changed.child(0,1);changed.objects[1].makeMesh(true);
        FiredodoImpostorMeshAttachmentSet before;
        check(firedodoImpostorMeshAttachmentsPolicy(changed.avatar,before),"freeze independent source before a mutation");
        switch(field) {
        case 0:changed.objects[1].id.value=998;break;
        case 1:changed.objects[1].materials[0].image.value=997;break;
        case 2:changed.objects[1].textures[0].id.value=996;break;
        case 3:changed.objects[1].materials[0].color.mV[0]=.25f;break;
        case 4:changed.objects[1].mDrawable->faces[0].pool=LLDrawPool::POOL_ALPHA;
            changed.objects[1].mDrawable->faces[0].maskable=true;break;
        case 5:changed.objects[1].lod=2;break;
        case 6:changed.objects[1].loadedVolume.detail=3.f;break;
        case 7:changed.objects[1].rigged=false;changed.objects[1].skinPresent=false;break;
        case 8:changed.objects[1].authored.asset.value=900;changed.objects[1].loadedVolume.params.asset.value=900;break;
        case 9:changed.objects[0].children.clear();break;
        default:changed.objects[2].id=changed.objects[1].id;changed.child(0,2);
            changed.objects[0].children.erase(changed.objects[0].children.begin());break;
        }
        check(!firedodoImpostorMeshAttachmentsCurrent(changed.avatar,before,&reason)&&reason,
            "UUID/lifetime, topology, image, family, tint, mesh asset, skin and LOD changes invalidate the source");
    }
    check(!firedodoImpostorMeshAttachmentsCurrent(data.other,frozen,&reason)&&reason&&
        std::string(reason)=="mesh-attachment-avatar-lifetime","a different avatar cannot consume borrowed source evidence");
    const auto identity=data.avatar.id;data.avatar.id.value=999;
    check(!firedodoImpostorMeshAttachmentsCurrent(data.avatar,frozen,&reason),"same address with a different UUID is not the same avatar lifetime");
    data.avatar.id=identity;auto malformed=frozen;malformed.nodeCount=129;
    check(!sameFiredodoImpostorMeshAttachments(frozen,malformed),"malformed census is never current source evidence");
    malformed=frozen;malformed.faceCount=65;
    check(!sameFiredodoImpostorMeshAttachments(frozen,malformed),"malformed face count is rejected before array comparisons");
    malformed={};check(!firedodoImpostorMeshAttachmentsCurrent(data.avatar,malformed),"an unbuilt observation grants nothing");
}
}

int main() {
    try {
        mixedWorldTree();excludedHudAndEmpty();unsupportedFamilies();ownershipAndInvalidFaces();
        meshAssets();bounds();currentObservation();
        std::cout<<"PASS native mesh attachment viewer policy "<<checks<<" checks\n";return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL native mesh attachment viewer policy: "<<error.what()<<"\n";return 1;
    }
}
