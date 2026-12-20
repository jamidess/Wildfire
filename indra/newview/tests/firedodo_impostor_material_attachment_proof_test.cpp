// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_impostor_material_viewer_mock.h"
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
    FakeMaterialPointer mMaterial; MaterialFakePointer<LLFetchedGLTFMaterial> mGLTFMaterial;
    LLUUID mMaterialID;
    std::vector<MeshFakePointer<LLViewerTexture>> mTextureList;
    const LLMatrix4* mModelMatrix=nullptr;
    const LLMatrix4* mTextureMatrix=nullptr;
    U32 mStart=0,mEnd=2,mCount=3,mOffset=0;
    bool mFullbright=false,mHasGlow=false,mBump=false,mShiny=false;
    F32 mAlphaMaskCutoff=.5f;
};
struct LLRenderPass {
    enum {PASS_SIMPLE=1,PASS_SIMPLE_RIGGED=2,PASS_ALPHA_MASK=3,PASS_ALPHA_MASK_RIGGED=4,PASS_GLTF_PBR=5,PASS_GLTF_PBR_RIGGED=6,PASS_GLTF_PBR_ALPHA_MASK=7,PASS_GLTF_PBR_ALPHA_MASK_RIGGED=8,PASS_FOREIGN=9,NUM_RENDER_TYPES=10};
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


#include "../firedodo_impostor_material_attachment_proof.h"

namespace {
unsigned checks=0;
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
using Proof=firedodo_impostor_viewer_detail::MaterialAttachmentSetProof;
struct Fixture {
    LLVOAvatar avatar;
    std::array<LLVOVolume,3> objects;
    LLViewerJointAttachment attachment;
    std::array<LLVertexBuffer,3> buffers;
    std::array<LLDrawInfo,3> infos;
    std::array<LLSpatialGroup,3> groups;
    LLSpatialBridge bridge;
    std::array<LLSpatialPartition,3> partitions;
    std::array<LLFetchedGLTFMaterial,2> materials;
    std::array<LLViewerTexture,4> images;
    LLCullResult cull;
    LLFace body;
    LLFacePool bodyPool;
    std::vector<LLDrawPool*> pools;
    Fixture(){
        avatar.id.value=700;avatar.mAttachmentPoints.emplace(1,&attachment);
        attachment.mAttachedObjects.push_back({&objects[0]});
        for(unsigned role=0;role<4;++role)images[role].id.value=500+role;
        for(unsigned at=0;at<3;++at){auto& object=objects[at];object.id.value=50-at*10;object.avatar=&avatar;
            object.parent=at?static_cast<LLViewerObject*>(&objects[0]):static_cast<LLViewerObject*>(&avatar);
            object.attachment=at==0;object.faces(1);object.makeMesh(at==1);
            if(at)objects[0].children.push_back(&object);
            auto& face=object.mDrawable->faces[0];auto& info=infos[at];auto& buffer=buffers[at];
            face.buffer=&buffer;buffer.vertexCount=buffer.indexCount=3;buffer.vertexData.resize(48);buffer.indexData.resize(6);
            for(U16 index=0;index<3;++index)std::memcpy(buffer.indexData.data()+index*sizeof(U16),&index,sizeof(index));
            info.mVertexBuffer.pointer=&buffer;
            U32 pass=LLRenderPass::PASS_SIMPLE;
            if(at<2){auto& material=materials[at];material.hash.value=400+at;
                material.mAlphaMode=at?LLGLTFMaterial::ALPHA_MODE_MASK:LLGLTFMaterial::ALPHA_MODE_OPAQUE;
                material.mBaseColorTexture.pointer=&images[0];material.mNormalTexture.pointer=&images[1];
                material.mMetallicRoughnessTexture.pointer=&images[2];material.mEmissiveTexture.pointer=&images[3];
                object.materials[0].resolved=&material;face.pool=LLDrawPool::POOL_GLTF_PBR;
                info.mGLTFMaterial.pointer=&material;info.mMaterialID=material.hash;
                pass=at?LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED:LLRenderPass::PASS_GLTF_PBR;
            }else info.mTexture.pointer=&object.textures[0];
            if(at==1){info.mAvatar.pointer=&avatar;info.mSkinInfo.pointer=&object.skin;face.rigged=true;
                face.mAvatar=&avatar;face.mSkinInfo.pointer=&object.skin;}
            auto& group=groups[at];object.mDrawable->group=&group;group.data.push_back(object.mDrawable.get());
            group.partition=&partitions[at];partitions[at].bridge=&bridge;
            group.mDrawMap[pass].push_back({&info});cull.maps[pass].push_back(&info);cull.visibleGroups.push_back(&group);
        }
        bridge.mDrawable=objects[0].mDrawable.get();objects[0].mDrawable->bridge=&bridge;cull.bridges.push_back(&bridge);
        cull.visible.push_back(avatar.mDrawable.get());body.owner=&avatar;bodyPool.type=LLDrawPool::POOL_AVATAR;
        bodyPool.mDrawFace.push_back(&body);pools.push_back(&bodyPool);
    }
    bool build(Proof& proof,const char** reason=nullptr){FiredodoImpostorMaterialAttachmentSet set;
        return firedodoImpostorMaterialAttachmentsPolicy(avatar,set,reason)&&proof.build(avatar,set,cull,reason);}
};
void success(){Fixture data;Proof proof;const char* reason=nullptr;
    check(data.build(proof,&reason)&&!reason&&proof.owner(data.avatar),"mixed source owns every SIMPLE/PBR opaque/PBR mask face and physical call");
    check(proof.draws.size()==3&&proof.hasFamily(false)&&proof.hasPbrFamily(false)&&proof.hasPbrFamily(true)&&
        !proof.hasFamily(true),"new material families remain separate from historical SIMPLE/MASK permissions");
    check(proof.isolated(data.cull,data.avatar,data.pools,true,&reason),"whole-source cull excludes foreign work");
    const auto* pbr=proof.find(&data.infos[0]);check(pbr&&pbr->pbr&&!pbr->texture&&pbr->roleImages[3]==&data.images[3],
        "null mTexture is legal only with four actual resolved PBR role owners");
    data.images[1].discard=5;check(!proof.owner(data.avatar),"normal fallback transitions invalidate the frozen ownership bundle");
    data.images[1].discard=0;check(proof.owner(data.avatar),"unchanged role ownership can be reproved");
    data.infos[1].mSkinInfo.pointer=nullptr;check(!proof.matches(*proof.find(&data.infos[1])),"rigged source requires actual skin owner");
}
void failures(){for(unsigned mutation=0;mutation<17;++mutation){Fixture data;Proof proof;
    switch(mutation){
    case 0:data.materials[0].mAlphaMode=LLGLTFMaterial::ALPHA_MODE_BLEND;break;
    case 1:data.objects[0].materials[0].glow=.1f;break;
    case 2:data.materials[0].hash.value=0;break;
    case 3:data.infos[0].mMaterialID.value++;break;
    case 4:data.infos[0].mGLTFMaterial.pointer=&data.materials[1];break;
    case 5:data.infos[0].mTexture.pointer=&data.images[0];break;
    case 6:data.objects[2].materials[0].fullbright=true;break;
    case 7:data.infos[2].mFullbright=true;break;
    case 8:data.infos[1].mSkinInfo.pointer=nullptr;break;
    case 9:data.infos[1].mAvatar.pointer=nullptr;break;
    case 10:data.infos[0].mCount=6;break;
    case 11:data.cull.maps[LLRenderPass::PASS_GLTF_PBR].push_back(&data.infos[0]);break;
    case 12:data.cull.maps[LLRenderPass::PASS_FOREIGN].push_back(&data.infos[0]);break;
    case 13:data.objects[0].mGLTFAsset=true;break;
    case 14:data.objects[1].loadedVolume.loaded=false;break;
    case 15:data.objects[2].materials[0].color.mV[3]=.5f;break;
    case 16:data.materials[0].mBaseColorTexture.pointer=&data.images[3];data.images[3].id.value=0;break;
    }
    check(!data.build(proof),"unsupported or physically incomplete mixed source refuses as a whole");
}}
void current(){for(unsigned mutation=0;mutation<8;++mutation){Fixture data;Proof proof;
    check(data.build(proof),"current-source mutation fixture is initially certified");
    switch(mutation){case 0:data.materials[0].hash.value++;break;case 1:data.images[2].id.value++;break;
    case 2:data.materials[0].mEmissiveTexture.pointer=&data.images[1];break;case 3:data.objects[1].skin.mHash++;break;
    case 4:data.objects[0].materials[0].glow=.1f;break;case 5:data.cull.maps[LLRenderPass::PASS_GLTF_PBR].clear();break;
    case 6:data.infos[0].mOffset=1;break;case 7:data.objects[1].materials[0].resolved=&data.materials[0];break;}
    check(!proof.owner(data.avatar),"every frozen material/skin/physical ownership edge is revalidated before publication");
}}
void fallbacks(){Fixture data;
    auto& material=data.materials[0];material.mBaseColorTexture.pointer=nullptr;material.mNormalTexture.pointer=nullptr;
    material.mMetallicRoughnessTexture.pointer=nullptr;material.mEmissiveTexture.pointer=nullptr;
    auto roles=firedodoImpostorMaterialRoleImages(material,nullptr);
    check(roles==std::array<LLViewerTexture*,4>{{&LLViewerFetchedTexture::white,&LLViewerFetchedTexture::flat,
        &LLViewerFetchedTexture::white,&LLViewerFetchedTexture::white}},"missing authored roles select binder white/flat owners independently");
    data.objects[0].textures[0].type=LLViewerTexture::MEDIA_TEXTURE;data.objects[0].mDrawable->faces[0].media=true;
    data.infos[0].mTexture.pointer=&data.objects[0].textures[0];Proof proof;
    check(data.build(proof)&&proof.find(&data.infos[0])->roleImages[0]==&data.objects[0].textures[0]&&
        proof.find(&data.infos[0])->roleImages[3]==&data.objects[0].textures[0],"actual media selection owns base and emissive without changing normal/ORM");
}
}
int main(){try{success();failures();current();fallbacks();std::cout<<"PASS material attachment proof "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL material attachment proof: "<<error.what()<<'\n';return 1;}}

