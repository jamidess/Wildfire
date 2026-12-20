// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the real preflight mock and execute its complete CPU cases too.
#define main firedodoMeshAttachmentPolicyCpuMain
#include "firedodo_impostor_mesh_attachment_viewer_policy_test.cpp"
#undef main
#define LL_LLSPATIALPARTITION_H
#define LL_LLMODEL_H
#include <cstring>

constexpr unsigned GL_UNSIGNED_SHORT=0x1403;
template<class T> struct MeshFakePointer {
    T* pointer=nullptr;
    T* get() const {return pointer;}
    T* operator->() const {return pointer;}
    bool notNull() const {return pointer!=nullptr;}
};
struct LLMatrix4 {};
struct LLVertexBuffer {
    enum AttributeType {TYPE_VERTEX,TYPE_TEXTURE_INDEX,TYPE_MAX};
    inline static const std::array<U32,TYPE_MAX> sTypeSize{{16,16}};
    unsigned indicesType=GL_UNSIGNED_SHORT,indicesStride=sizeof(U16);
    U32 vertexCount=0,indexCount=0,vertexOffset=0,selectorOffset=12;
    bool vertexStream=true,selectorStream=true,mappedVertices=true,mappedElements=true;
    std::vector<U8> vertexData,indexData;
    unsigned getIndicesType() const {return indicesType;}
    unsigned getIndicesStride() const {return indicesStride;}
    U32 getNumVerts() const {return vertexCount;}
    U32 getNumIndices() const {return indexCount;}
    U32 getSize() const {return static_cast<U32>(vertexData.size());}
    U32 getIndicesSize() const {return static_cast<U32>(indexData.size());}
    U32 getOffset(AttributeType kind) const {return kind==TYPE_VERTEX?vertexOffset:selectorOffset;}
    bool hasDataType(AttributeType kind) const {return kind==TYPE_VERTEX?vertexStream:selectorStream;}
    U8* getMappedData() const {return mappedVertices&&!vertexData.empty()?const_cast<U8*>(vertexData.data()):nullptr;}
    U8* getMappedIndices() const {return mappedElements&&!indexData.empty()?const_cast<U8*>(indexData.data()):nullptr;}
};
struct LLDrawInfo {
    MeshFakePointer<LLVertexBuffer> mVertexBuffer;
    MeshFakePointer<LLViewerTexture> mTexture,mNormalMap,mSpecularMap;
    MeshFakePointer<LLVOAvatar> mAvatar;
    MeshFakePointer<const LLMeshSkinInfo> mSkinInfo;
    FakeMaterialPointer mMaterial,mGLTFMaterial;
    LLUUID mMaterialID;
    std::vector<MeshFakePointer<LLViewerTexture>> mTextureList;
    const LLMatrix4* mModelMatrix=nullptr;
    const LLMatrix4* mTextureMatrix=nullptr;
    U32 mStart=0,mEnd=2,mCount=3,mOffset=0;
    bool mFullbright=false,mHasGlow=false,mBump=false,mShiny=false;
    F32 mAlphaMaskCutoff=.5f;
};
struct LLRenderPass {
    enum {PASS_SIMPLE=1,PASS_SIMPLE_RIGGED=2,PASS_ALPHA_MASK=3,PASS_ALPHA_MASK_RIGGED=4,PASS_FOREIGN=5,NUM_RENDER_TYPES=6};
};
struct LLSpatialBridge {LLDrawable* mDrawable=nullptr;bool dead=false;bool isDead() const {return dead;}};
struct LLSpatialPartition {LLSpatialBridge* bridge=nullptr;LLSpatialBridge* asBridge() {return bridge;}};
struct MeshFakeBridgePointer {
    LLSpatialBridge* pointer=nullptr;
    MeshFakeBridgePointer(LLSpatialBridge* value):pointer(value) {}
    LLSpatialBridge* get() const {return pointer;}
    operator LLSpatialBridge*() const {return pointer;}
};
struct MeshFakeOctreeEntry {
    LLViewerOctreeEntryData* data=nullptr;
    LLViewerOctreeEntryData* getDrawable() const {return data;}
};
struct MeshFakeOctreePointer {
    MeshFakeOctreeEntry entry;
    MeshFakeOctreePointer(LLViewerOctreeEntryData* data):entry{data} {}
    explicit operator bool() const {return entry.data!=nullptr;}
    const MeshFakeOctreeEntry* operator->() const {return &entry;}
};
struct LLSpatialGroup {
    LLSpatialPartition* partition=nullptr;bool dead=false;
    std::vector<MeshFakeBridgePointer> mBridgeList;
    std::vector<MeshFakeOctreePointer> data;
    std::map<U32,std::vector<MeshFakePointer<LLDrawInfo>>> mDrawMap;
    bool isDead() const {return dead;}
    LLSpatialPartition* getSpatialPartition() {return partition;}
    auto getDataBegin() {return data.begin();}
    auto getDataEnd() {return data.end();}
};
struct LLCullResult {
    std::vector<LLSpatialGroup*> visibleGroups,drawableGroups,alphaGroups,riggedAlphaGroups;
    std::vector<LLSpatialBridge*> bridges;
    std::vector<LLDrawable*> visible;
    std::array<std::vector<LLDrawInfo*>,LLRenderPass::NUM_RENDER_TYPES> maps;
    bool occlusion=false;
    auto beginVisibleGroups() {return visibleGroups.begin();}auto endVisibleGroups() {return visibleGroups.end();}
    auto beginDrawableGroups() {return drawableGroups.begin();}auto endDrawableGroups() {return drawableGroups.end();}
    auto beginAlphaGroups() {return alphaGroups.begin();}auto endAlphaGroups() {return alphaGroups.end();}
    auto beginRiggedAlphaGroups() {return riggedAlphaGroups.begin();}auto endRiggedAlphaGroups() {return riggedAlphaGroups.end();}
    auto beginVisibleBridge() {return bridges.begin();}auto endVisibleBridge() {return bridges.end();}
    auto beginVisibleList() {return visible.begin();}auto endVisibleList() {return visible.end();}
    auto beginRenderMap(U32 pass) {return maps.at(pass).begin();}auto endRenderMap(U32 pass) {return maps.at(pass).end();}
    bool hasOcclusionGroups() {return occlusion;}
};
struct LLFacePool:LLDrawPool {
    std::vector<LLFace*> mDrawFace;
    bool isFacePool() override {return true;}
};

#include "../firedodo_impostor_mesh_attachment_proof.h"

namespace {
using MeshProof=firedodo_impostor_viewer_detail::MeshAttachmentSetProof;
struct ProofFixture {
    Fixture viewer;
    std::array<LLVertexBuffer,5> buffers;
    std::array<LLDrawInfo,5> infos;
    std::array<LLSpatialGroup,5> groups;
    std::array<LLSpatialBridge,5> bridges;
    std::array<LLSpatialPartition,5> partitions;
    LLFace body;
    LLFacePool pool;
    std::vector<LLDrawPool*> pools;
    LLCullResult result;
    FiredodoImpostorMeshAttachmentSet set;
    ProofFixture() {pool.type=LLDrawPool::POOL_AVATAR;body.owner=&viewer.avatar;pool.mDrawFace.push_back(&body);pools.push_back(&pool);}
    void node(std::size_t index,bool rigged=false,bool masked=false) {
        auto& object=viewer.objects[index];object.makeMesh(rigged);
        auto& face=object.mDrawable->faces[0];face.buffer=&buffers[index];face.rigged=rigged;
        if(masked) {face.pool=LLDrawPool::POOL_ALPHA;face.maskable=true;}
        auto& buffer=buffers[index];buffer.vertexCount=3;buffer.indexCount=3;
        buffer.vertexData.resize(48);buffer.indexData.resize(6);
        for(U16 at=0;at<3;++at) std::memcpy(buffer.indexData.data()+at*sizeof(U16),&at,sizeof(at));
        auto& info=infos[index];info.mVertexBuffer.pointer=&buffer;info.mTexture.pointer=&object.textures[0];
        if(rigged) {
            info.mAvatar.pointer=&viewer.avatar;info.mSkinInfo.pointer=&object.skin;
            face.mAvatar=&viewer.avatar;face.mSkinInfo.pointer=&object.skin;
        }
        auto& group=groups[index];object.mDrawable->group=&group;group.data.push_back(object.mDrawable.get());
        group.partition=&partitions[index];partitions[index].bridge=&bridges[0];
        const U32 pass=rigged?(masked?LLRenderPass::PASS_ALPHA_MASK_RIGGED:LLRenderPass::PASS_SIMPLE_RIGGED):
            (masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE);
        group.mDrawMap[pass].push_back({&info});result.maps[pass].push_back(&info);result.visibleGroups.push_back(&group);
    }
    void finish() {
        for(std::size_t at=0;at<viewer.objects.size();++at) if(viewer.objects[at].parent==&viewer.avatar) {
            auto& object=viewer.objects[at];bridges[at].mDrawable=object.mDrawable.get();object.mDrawable->bridge=&bridges[at];
            result.bridges.push_back(&bridges[at]);
        }
        result.visible.push_back(viewer.avatar.mDrawable.get());
        check(firedodoImpostorMeshAttachmentsPolicy(viewer.avatar,set),"prepare current attachment census for physical proof");
    }
    void indexedPair() {
        auto& object=viewer.objects[0];object.faces(2);object.makeMesh();auto& buffer=buffers[0];
        buffer.vertexCount=6;buffer.indexCount=6;buffer.vertexData.assign(96,0);buffer.indexData.assign(12,0);
        for(U16 at=0;at<6;++at) {
            std::memcpy(buffer.indexData.data()+at*sizeof(U16),&at,sizeof(at));
            const U32 selector=at<3?0u:1u;std::memcpy(buffer.vertexData.data()+at*16+12,&selector,sizeof(selector));
        }
        for(std::size_t at=0;at<2;++at) {
            auto& face=object.mDrawable->faces[at];face.buffer=&buffer;face.first=static_cast<U32>(at*3);
            face.offset=static_cast<S32>(at*3);face.selector=static_cast<U32>(at);
        }
        auto& info=infos[0];info.mEnd=5;info.mCount=6;info.mTexture.pointer=&object.textures[0];
        info.mTextureList={{&object.textures[0]},{&object.textures[1]}};
    }
    void crossNode(bool rigged,bool masked,bool indexed=false,bool repeatRoot=false) {
        viewer.root(0);viewer.child(0,1);
        if(repeatRoot) viewer.objects[0].faces(2);
        node(0,rigged,masked);node(1,rigged,masked);
        auto& root=viewer.objects[0];auto& child=viewer.objects[1];
        auto& buffer=buffers[0];const U32 total=repeatRoot?9u:6u;
        buffer.vertexCount=buffer.indexCount=total;
        buffer.vertexData.assign(total*16,0);buffer.indexData.assign(total*sizeof(U16),0);
        for(U16 at=0;at<total;++at) {
            std::memcpy(buffer.indexData.data()+at*sizeof(U16),&at,sizeof(at));
            const U32 selector=indexed&&at>=3&&at<6?1u:0u;
            std::memcpy(buffer.vertexData.data()+at*16+12,&selector,sizeof(selector));
        }
        auto& second=child.mDrawable->faces[0];second.buffer=&buffer;second.first=3;second.offset=3;
        second.selector=indexed?1u:0u;
        if(indexed) {child.materials[0].image.value=501;child.textures[0].id.value=501;}
        else second.texture=&root.textures[0];
        if(repeatRoot) {
            auto& third=root.mDrawable->faces[1];third.buffer=&buffer;third.first=6;third.offset=6;
            third.texture=&root.textures[0];root.materials[1].image=root.materials[0].image;
            third.rigged=rigged;third.pool=root.mDrawable->faces[0].pool;third.maskable=masked;
            if(rigged) {third.mAvatar=&viewer.avatar;third.mSkinInfo.pointer=&root.skin;}
        }
        auto& info=infos[0];info.mEnd=total-1;info.mCount=total;
        if(indexed) info.mTextureList={{&root.textures[0]},{&child.textures[0]}};
        const U32 pass=rigged?(masked?LLRenderPass::PASS_ALPHA_MASK_RIGGED:LLRenderPass::PASS_SIMPLE_RIGGED):
            (masked?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE);
        auto& map=result.maps[pass];map.erase(std::remove(map.begin(),map.end(),&infos[1]),map.end());
        groups[1].mDrawMap.clear();groups[0].data.push_back(child.mDrawable.get());child.mDrawable->group=&groups[0];
        result.visibleGroups.erase(std::remove(result.visibleGroups.begin(),result.visibleGroups.end(),&groups[1]),result.visibleGroups.end());
        finish();
    }
};
void physicalSuccess() {
    ProofFixture data;data.viewer.root(0);data.viewer.child(0,1);data.viewer.child(1,2);
    data.node(0);data.node(1,true);data.node(2,true,true);data.finish();
    MeshProof proof;const char* reason=nullptr;
    check(proof.build(data.viewer.avatar,data.set,data.result,&reason)&&!reason&&proof.owner(data.viewer.avatar),
        "static and rigged linked SIMPLE/MASK draws bind as one complete mesh source");
    check(proof.draws.size()==3&&proof.familyDrawCount(false)==2&&proof.familyDrawCount(true)==1&&
        proof.familyDrawCount(false,true)==1&&proof.hasFamily(true),"physical family census keeps static and rigged routes distinct");
    for(auto& info:data.infos) if(const auto* draw=proof.find(&info)) {
        check(proof.matches(*draw)&&proof.nodeForDraw(&info)==data.set.nodes[draw->node].object,
            "collector lookup returns exact bound node and current physical draw");
    }
    check(proof.isolated(data.result,data.viewer.avatar,data.pools,true,&reason)&&!reason,
        "isolated source cull excludes unrelated avatar and scene work");
    data.groups[0].mBridgeList.push_back(&data.bridges[0]);
    check(proof.group(&data.groups[0]),"an owned bridge is read through the real LLPointer-like list value category");
    LLViewerOctreeEntryData foreignBase;
    data.groups[0].data.push_back(&foreignBase);
    check(!proof.group(&data.groups[0]),"a foreign octree base entry is refused without treating it as a drawable");
    data.groups[0].data.pop_back();
    data.groups[0].mBridgeList.push_back(nullptr);
    check(!proof.group(&data.groups[0]),"a null LLPointer-like child bridge cannot enter the source");
    data.groups[0].mBridgeList.pop_back();
    auto duplicate=proof;duplicate.attachments.nodes[0].drawable=data.viewer.objects[0].mDrawable.get();
    check(!duplicate.group(&data.groups[0]),"an octree base identity must match exactly one certified node drawable");
    data.pool.mDrawFace.clear();
    check(proof.isolated(data.result,data.viewer.avatar,data.pools,true),"a fully hidden classic body can have zero body draws and real mesh attachments");
    data.result.maps[LLRenderPass::PASS_SIMPLE_RIGGED].clear();
    check(!proof.owner(data.viewer.avatar)&&!proof.matches(*proof.find(&data.infos[1])),
        "removed current membership invalidates a borrowed info before its address can be dereferenced");
}
void indexedSuccessAndFailures() {
    ProofFixture data;data.viewer.root(0);data.node(0);data.indexedPair();data.finish();MeshProof proof;
    check(proof.build(data.viewer.avatar,data.set,data.result)&&proof.draws.size()==1&&proof.draws[0].indexed&&
        proof.draws[0].faces.size()==2&&proof.draws[0].paletteCount==2&&proof.owner(data.viewer.avatar),
        "one complete physical draw owns independently textured faces through actual integer selectors");
    for(unsigned mutation=0;mutation<13;++mutation) {
        ProofFixture bad;bad.viewer.root(0);bad.node(0);bad.indexedPair();bad.finish();
        auto& buffer=bad.buffers[0];auto& info=bad.infos[0];auto& object=bad.viewer.objects[0];
        switch(mutation) {
        case 0: {const U32 selector=1;std::memcpy(buffer.vertexData.data()+12,&selector,sizeof(selector));break;}
        case 1: {const U16 foreign=5;std::memcpy(buffer.indexData.data(),&foreign,sizeof(foreign));break;}
        case 2:object.mDrawable->faces[1].offset=2;break;
        case 3:object.mDrawable->faces[1].first=0;break;
        case 4:info.mTextureList[1].pointer=nullptr;break;
        case 5:info.mTextureList[1].pointer=&object.textures[0];break;
        case 6:buffer.selectorOffset=8;break;
        case 7:buffer.mappedVertices=false;break;
        case 8:buffer.selectorStream=false;break;
        case 9:buffer.indexData.resize(10);break;
        case 10:buffer.vertexData.resize(80);break;
        case 11:info.mTextureList.resize(33,{&object.textures[0]});break;
        default:object.mDrawable->faces[1].selector=2;break;
        }
        proof.built=true;const char* reason=nullptr;
        check(!proof.build(bad.viewer.avatar,bad.set,bad.result,&reason)&&!proof.built&&proof.draws.empty()&&reason,
            "selector, face interval, palette, referenced vertex and byte-range corruption refuses the complete source");
    }
}
void singleEntryTextureBinding() {
    ProofFixture data;data.viewer.root(0);data.viewer.child(0,1);
    data.node(0);data.node(1,true,true);
    // Stock does not bind either single-entry list. Its actual mTexture is
    // authoritative for both the static root and the linked rigged child.
    data.infos[0].mTextureList={{nullptr}};
    data.infos[1].mTextureList={{&data.viewer.objects[4].textures[0]}};
    data.viewer.objects[0].mDrawable->faces[0].selector=255;
    data.viewer.objects[1].mDrawable->faces[0].selector=255;
    data.finish();MeshProof proof;
    check(proof.build(data.viewer.avatar,data.set,data.result)&&proof.owner(data.viewer.avatar),
        "zero-or-one-entry stock binding uses mTexture for linked static and rigged source nodes");
    const auto* root=proof.find(&data.infos[0]);const auto* child=proof.find(&data.infos[1]);
    check(root&&child&&!root->indexed&&!child->indexed&&!root->paletteCount&&!child->paletteCount&&
        child->rigged&&child->alphaMask&&child->texture==&data.viewer.objects[1].textures[0],
        "single-entry lists retain no indexed palette and certify the actual rigged MASK bound image");
    data.infos[1].mTextureList[0].pointer=nullptr;
    check(proof.owner(data.viewer.avatar)&&proof.matches(*child),
        "changing an unused single-entry list slot cannot replace the actual bound image");
    data.infos[0].mTextureList.clear();data.infos[1].mTextureList.clear();
    check(proof.owner(data.viewer.avatar),"empty and one-entry texture lists have identical physical binding semantics");
    data.infos[1].mTexture.pointer=&data.viewer.objects[4].textures[0];
    check(!proof.owner(data.viewer.avatar)&&!proof.matches(*child),
        "a different actually bound texture invalidates the current linked rigged draw even with the same image UUID");
    data.infos[1].mTexture.pointer=&data.viewer.objects[1].textures[0];
    data.infos[1].mTextureList={{&data.viewer.objects[1].textures[0]},{&data.viewer.objects[4].textures[0]}};
    check(!proof.owner(data.viewer.avatar),"growing an unused list into a real indexed palette changes the physical route");

    ProofFixture wrong;wrong.viewer.root(0);wrong.viewer.child(0,1);
    wrong.node(0);wrong.node(1,true);wrong.finish();
    wrong.infos[1].mTextureList={{&wrong.viewer.objects[1].textures[0]}};
    wrong.infos[1].mTexture.pointer=&wrong.viewer.objects[4].textures[0];
    const char* reason=nullptr;MeshProof refused;
    check(!refused.build(wrong.viewer.avatar,wrong.set,wrong.result,&reason)&&!refused.built&&reason&&
        std::string(reason)=="mesh-source-physical-image-ownership",
        "a matching unused list image cannot authorize a foreign actual mTexture during binding");
}
void physicalRefusals() {
    for(unsigned mutation=0;mutation<22;++mutation) {
        ProofFixture data;data.viewer.root(0);data.node(0);data.finish();
        auto& info=data.infos[0];auto& object=data.viewer.objects[0];
        switch(mutation) {
        case 0:data.result.maps[LLRenderPass::PASS_SIMPLE].push_back(&info);break;
        case 1:data.result.maps[LLRenderPass::PASS_SIMPLE].clear();break;
        case 2:data.result.maps[LLRenderPass::PASS_SIMPLE].push_back(&data.infos[4]);break;
        case 3:data.result.maps[LLRenderPass::PASS_FOREIGN].push_back(&info);break;
        case 4:info.mAvatar.pointer=&data.viewer.avatar;break;
        case 5:info.mSkinInfo.pointer=&object.skin;break;
        case 6:info.mFullbright=true;break;case 7:info.mHasGlow=true;break;
        case 8:info.mBump=true;break;case 9:info.mShiny=true;break;
        case 10:info.mMaterial.present=true;break;case 11:info.mGLTFMaterial.present=true;break;
        case 12:info.mMaterialID.value=901;break;
        case 13:info.mNormalMap.pointer=&object.textures[0];break;
        case 14:info.mSpecularMap.pointer=&object.textures[0];break;
        case 15:info.mCount=6;break;case 16:info.mEnd=1;break;
        case 17:object.mDrawable->faces[0].rigged=true;break;
        case 18:data.groups[0].mDrawMap.clear();break;
        case 19:data.groups[0].dead=true;break;
        case 20:data.bridges[0].dead=true;break;
        default:data.bridges[0].mDrawable=data.viewer.objects[1].mDrawable.get();break;
        }
        MeshProof proof;const char* reason=nullptr;
        check(!proof.build(data.viewer.avatar,data.set,data.result,&reason)&&!proof.built&&proof.draws.empty()&&reason,
            "physical draw census, unsupported material, range, rigging and current spatial ownership fail closed");
    }
    for(unsigned mutation=0;mutation<3;++mutation) {
        ProofFixture data;data.viewer.root(0);data.node(0,true,true);data.finish();
        if(mutation==0)data.infos[0].mAvatar.pointer=&data.viewer.other;
        else if(mutation==1) {
            data.viewer.objects[1].skin.mHash=1235;
            data.infos[0].mSkinInfo.pointer=&data.viewer.objects[1].skin;
        }
        else data.infos[0].mAlphaMaskCutoff=std::numeric_limits<F32>::quiet_NaN();
        MeshProof proof;
        check(!proof.build(data.viewer.avatar,data.set,data.result),"rigged avatar/skin and MASK cutoff must be current exact observations");
    }
}
void cullRefusals() {
    for(unsigned mutation=0;mutation<16;++mutation) {
        ProofFixture data;data.viewer.root(0);data.node(0);data.finish();MeshProof proof;
        check(proof.build(data.viewer.avatar,data.set,data.result),"bind a valid source before cull isolation mutation");
        bool noCustom=true;LLSpatialGroup foreign;LLSpatialPartition partition;foreign.partition=&partition;
        LLFace foreignFace;foreignFace.owner=&data.viewer.other;LLFacePool extraPool;
        switch(mutation) {
        case 0:data.result.alphaGroups.push_back(&foreign);break;
        case 1:data.result.riggedAlphaGroups.push_back(&foreign);break;
        case 2:data.result.occlusion=true;break;
        case 3:data.result.visibleGroups.push_back(&foreign);foreign.data.push_back(data.viewer.other.mDrawable.get());break;
        case 4:data.result.drawableGroups.push_back(&foreign);foreign.mDrawMap[LLRenderPass::PASS_SIMPLE].push_back({&data.infos[4]});break;
        case 5:data.result.bridges.push_back(&data.bridges[0]);break;
        case 6:data.result.bridges.clear();break;
        case 7:data.result.visible.push_back(data.viewer.other.mDrawable.get());break;
        case 8:data.result.visible.push_back(data.viewer.avatar.mDrawable.get());break;
        case 9:data.result.visible.clear();break;
        case 10:data.pool.mDrawFace.push_back(&foreignFace);break;
        case 11:data.pool.skip=true;break;
        case 12:extraPool.type=LLDrawPool::POOL_SIMPLE;extraPool.mDrawFace.push_back(&foreignFace);data.pools.push_back(&extraPool);break;
        case 13:noCustom=false;break;
        case 14:data.groups[0].data.push_back(data.viewer.other.mDrawable.get());break;
        default:data.groups[0].mBridgeList.push_back(&data.bridges[4]);break;
        }
        const char* reason=nullptr;
        check(!proof.isolated(data.result,data.viewer.avatar,data.pools,noCustom,&reason)&&reason,
            "global cull, face pools and custom GLTF dispatch cannot introduce an unrepresented avatar or draw route");
    }
}
void crossNodePhysicalDraw() {
    for(bool rigged:{false,true}) for(bool masked:{false,true}) for(bool indexed:{false,true}) {
        ProofFixture data;data.crossNode(rigged,masked,indexed,true);MeshProof proof;
        LLMatrix4 model,animation;data.infos[0].mModelMatrix=rigged?nullptr:&model;data.infos[0].mTextureMatrix=&animation;
        check(proof.build(data.viewer.avatar,data.set,data.result)&&proof.draws.size()==1&&proof.owner(data.viewer.avatar),
            "one actual linked static/rigged SIMPLE/MASK invocation can own several certified nodes");
        const auto& draw=proof.draws[0];
        check(draw.faces.size()==3&&proof.memberNodeCount(draw)==2&&draw.node==draw.faces[0].node&&
            draw.faces[0].node==draw.faces[2].node&&draw.faces[0].node!=draw.faces[1].node&&
            draw.faces[0].offset==0&&draw.faces[1].offset==3&&draw.faces[2].offset==6&&
            data.set.nodes[draw.node].object==&data.viewer.objects[0],
            "A-B-A membership preserves original physical index order instead of canonical UUID or node order");
        check(draw.model==(rigged?nullptr:&model)&&draw.animation==&animation&&draw.rigged==rigged&&draw.alphaMask==masked&&
            draw.skin==(rigged?&data.viewer.objects[0].skin:nullptr)&&
            (!rigged||data.viewer.objects[0].getSkinInfo()!=data.viewer.objects[1].getSkinInfo()),
            "all member faces retain one actual model/animation and compatible distinct skin-pointer hashes");
        check(proof.matches(draw)&&proof.isolated(data.result,data.viewer.avatar,data.pools,true),
            "complete multi-node physical ownership remains current and source-cull isolated");
        auto reordered=proof;std::swap(reordered.draws[0].faces[0],reordered.draws[0].faces[1]);
        check(!reordered.matches(reordered.draws[0]),"reordering certified faces cannot manufacture another physical invocation");
        auto duplicate=proof;duplicate.draws[0].faces.push_back(duplicate.draws[0].faces[0]);
        check(!duplicate.matches(duplicate.draws[0]),"duplicate face membership cannot survive exact physical partition validation");
    }
}
void crossNodeRefusalsAndCurrent() {
    for(unsigned mutation=0;mutation<14;++mutation) {
        ProofFixture data;data.crossNode(true,true,true);
        auto& face=data.viewer.objects[1].mDrawable->faces[0];
        switch(mutation) {
        case 0:data.viewer.objects[1].mDrawable->group=&data.groups[1];break;
        case 1:data.infos[0].mAvatar.pointer=&data.viewer.other;break;
        case 2:face.mAvatar=&data.viewer.other;break;
        case 3:++data.viewer.objects[1].skin.mHash;break;
        case 4:face.mSkinInfo.pointer=&data.viewer.objects[0].skin;break;
        case 5:face.offset=2;break;
        case 6:face.offset=0;face.first=0;break;
        case 7: {const U16 foreign=0;std::memcpy(data.buffers[0].indexData.data()+3*sizeof(U16),&foreign,sizeof(foreign));break;}
        case 8: {const U32 selector=0;std::memcpy(data.buffers[0].vertexData.data()+3*16+12,&selector,sizeof(selector));break;}
        case 9:face.pool=LLDrawPool::POOL_SIMPLE;break;
        case 10:face.rigged=false;break;
        case 11:data.viewer.objects[0].avatar=&data.viewer.other;break;
        case 12:data.infos[0].mSkinInfo.pointer=&data.viewer.objects[4].skin;
            ++data.viewer.objects[4].skin.mHash;break;
        default:
            face.offset=6;data.infos[0].mCount=9;data.buffers[0].indexCount=9;
            data.buffers[0].indexData.resize(18);
            for(U16 at=0;at<3;++at) {const U16 value=static_cast<U16>(at+3);std::memcpy(data.buffers[0].indexData.data()+(at+6)*sizeof(U16),&value,sizeof(value));}
            break;
        }
        MeshProof proof;const char* reason=nullptr;
        check(!proof.build(data.viewer.avatar,data.set,data.result,&reason)&&!proof.built&&proof.draws.empty()&&reason,
            "multi-node batches atomically reject foreign avatar/group/skin, changed family and gaps/overlaps/foreign indices/selectors");
    }
    for(unsigned mutation=0;mutation<7;++mutation) {
        ProofFixture data;data.crossNode(true,false);MeshProof proof;
        check(proof.build(data.viewer.avatar,data.set,data.result),"freeze valid cross-node ownership before current-state mutation");
        switch(mutation) {
        case 0:data.infos[0].mSkinInfo.pointer=&data.viewer.objects[4].skin;break;
        case 1:++data.viewer.objects[0].skin.mHash;++data.viewer.objects[1].skin.mHash;break;
        case 2:++data.viewer.objects[1].skin.mHash;break;
        case 3:data.viewer.objects[1].mDrawable->group=&data.groups[1];break;
        case 4:data.viewer.objects[1].mDrawable->faces[0].mSkinInfo.pointer=&data.viewer.objects[0].skin;break;
        case 5:data.viewer.objects[1].mDrawable->faces[0].offset=0;break;
        default:data.groups[0].mDrawMap.clear();break;
        }
        check(!proof.owner(data.viewer.avatar)&&!proof.matches(proof.draws[0]),
            "current checks revalidate actual frozen skin pointer/hash and every member face/group/range");
    }
}
}

int main() {
    if(firedodoMeshAttachmentPolicyCpuMain()!=0)return 1;
    try {
        physicalSuccess();indexedSuccessAndFailures();singleEntryTextureBinding();physicalRefusals();cullRefusals();
        crossNodePhysicalDraw();crossNodeRefusalsAndCurrent();
        std::cout<<"PASS native mesh attachment physical/cull proof "<<checks<<" cumulative checks\n";return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAIL native mesh attachment physical/cull proof: "<<error.what()<<"\n";return 1;
    }
}
