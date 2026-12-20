// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_impostor_material_legacy_viewer_mock.h"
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
    enum AttributeType {TYPE_VERTEX,TYPE_TEXTURE_INDEX,TYPE_EMISSIVE,TYPE_MAX};
    inline static const std::array<U32,TYPE_MAX> sTypeSize{{16,16,4}};
    unsigned indicesType=GL_UNSIGNED_SHORT,indicesStride=sizeof(U16);
    U32 vertexCount=0,indexCount=0,vertexOffset=0,selectorOffset=12;
    bool vertexStream=true,selectorStream=true,emissiveStream=false,mappedVertices=true,mappedElements=true;
    std::vector<U8> vertexData,indexData;
    unsigned getIndicesType() const {return indicesType;}
    unsigned getIndicesStride() const {return indicesStride;}
    U32 getNumVerts() const {return vertexCount;}
    U32 getNumIndices() const {return indexCount;}
    U32 getSize() const {return static_cast<U32>(vertexData.size());}
    U32 getIndicesSize() const {return static_cast<U32>(indexData.size());}
    U32 getOffset(AttributeType kind) const {return kind==TYPE_VERTEX?vertexOffset:selectorOffset;}
    bool hasDataType(AttributeType kind) const {return kind==TYPE_VERTEX?vertexStream:kind==TYPE_TEXTURE_INDEX?selectorStream:emissiveStream;}
    U8* getMappedData() const {return mappedVertices&&!vertexData.empty()?const_cast<U8*>(vertexData.data()):nullptr;}
    U8* getMappedIndices() const {return mappedElements&&!indexData.empty()?const_cast<U8*>(indexData.data()):nullptr;}
};
struct LLDrawInfo {
    MeshFakePointer<LLVertexBuffer> mVertexBuffer;
    MeshFakePointer<LLViewerTexture> mTexture,mNormalMap,mSpecularMap;
    MeshFakePointer<LLVOAvatar> mAvatar;
    MeshFakePointer<const LLMeshSkinInfo> mSkinInfo;
    MaterialFakePointer<LLMaterial> mMaterial; MaterialFakePointer<LLFetchedGLTFMaterial> mGLTFMaterial;
    LLUUID mMaterialID;
    std::vector<MeshFakePointer<LLViewerTexture>> mTextureList;
    const LLMatrix4* mModelMatrix=nullptr;
    const LLMatrix4* mTextureMatrix=nullptr;
    U32 mStart=0,mEnd=2,mCount=3,mOffset=0;
    bool mFullbright=false,mHasGlow=false;U8 mBump=0,mShiny=0;
    U32 mBlendFuncSrc=2,mBlendFuncDst=3;
    F32 mAlphaMaskCutoff=.5f; U8 mDiffuseAlphaMode=0,mShaderMask=0;
};
struct LLRenderPass {
    enum {PASS_SIMPLE=1,PASS_SIMPLE_RIGGED=2,PASS_ALPHA_MASK=3,PASS_ALPHA_MASK_RIGGED=4,PASS_GLTF_PBR=5,PASS_GLTF_PBR_RIGGED=6,PASS_GLTF_PBR_ALPHA_MASK=7,PASS_GLTF_PBR_ALPHA_MASK_RIGGED=8,PASS_MATERIAL=20,PASS_MATERIAL_RIGGED=21,PASS_MATERIAL_ALPHA_MASK=22,PASS_MATERIAL_ALPHA_MASK_RIGGED=23,
        PASS_MATERIAL_ALPHA_EMISSIVE=24,PASS_MATERIAL_ALPHA_EMISSIVE_RIGGED=25,
        PASS_SPECMAP=26,PASS_SPECMAP_RIGGED=27,PASS_SPECMAP_MASK=28,PASS_SPECMAP_MASK_RIGGED=29,
        PASS_SPECMAP_EMISSIVE=30,PASS_SPECMAP_EMISSIVE_RIGGED=31,
        PASS_NORMMAP=32,PASS_NORMMAP_RIGGED=33,PASS_NORMMAP_MASK=34,PASS_NORMMAP_MASK_RIGGED=35,
        PASS_NORMMAP_EMISSIVE=36,PASS_NORMMAP_EMISSIVE_RIGGED=37,
        PASS_NORMSPEC=38,PASS_NORMSPEC_RIGGED=39,PASS_NORMSPEC_MASK=40,PASS_NORMSPEC_MASK_RIGGED=41,
        PASS_NORMSPEC_EMISSIVE=42,PASS_NORMSPEC_EMISSIVE_RIGGED=43,
        PASS_FULLBRIGHT=44,PASS_FULLBRIGHT_RIGGED=45,PASS_FULLBRIGHT_ALPHA_MASK=46,PASS_FULLBRIGHT_ALPHA_MASK_RIGGED=47,
        PASS_ALPHA=48,PASS_ALPHA_RIGGED=49,PASS_FOREIGN=50,NUM_RENDER_TYPES=51};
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
    LLMaterial material;
    LLFetchedGLTFMaterial pbr;
    std::array<LLViewerTexture,4> images;
    LLCullResult cull;
    LLFace body;LLFacePool bodyPool;std::vector<LLDrawPool*> pools;
    unsigned legacyPass=0;
    explicit Fixture(unsigned pass=0,bool mixed=true):legacyPass(pass){
        avatar.id.value=700;avatar.mAttachmentPoints.emplace(1,&attachment);attachment.mAttachedObjects.push_back({&objects[0]});
        material.alpha=static_cast<U8>(pass%3==1?LLMaterial::DIFFUSE_ALPHA_MODE_MASK:pass%3==2?LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE:LLMaterial::DIFFUSE_ALPHA_MODE_NONE);
        if(pass%12>=6)material.normalID.value=501;if(pass%6>=3)material.specularID.value=502;
        const std::array<U32,12> map{{LLRenderPass::PASS_MATERIAL,LLRenderPass::PASS_MATERIAL_ALPHA_MASK,LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
            LLRenderPass::PASS_SPECMAP,LLRenderPass::PASS_SPECMAP_MASK,LLRenderPass::PASS_SPECMAP_EMISSIVE,
            LLRenderPass::PASS_NORMMAP,LLRenderPass::PASS_NORMMAP_MASK,LLRenderPass::PASS_NORMMAP_EMISSIVE,
            LLRenderPass::PASS_NORMSPEC,LLRenderPass::PASS_NORMSPEC_MASK,LLRenderPass::PASS_NORMSPEC_EMISSIVE}};
        for(unsigned role=0;role<4;++role)images[role].id.value=500+role;
        for(unsigned at=0;at<(mixed?3u:1u);++at){auto& object=objects[at];object.id.value=50-at*10;object.avatar=&avatar;
            object.parent=at?static_cast<LLViewerObject*>(&objects[0]):static_cast<LLViewerObject*>(&avatar);object.attachment=at==0;
            object.faces(1);object.makeMesh(at==0&&pass>=12);if(at)objects[0].children.push_back(&object);
            auto& face=object.mDrawable->faces[0];auto& info=infos[at];auto& buffer=buffers[at];face.buffer=&buffer;
            buffer.vertexCount=buffer.indexCount=3;buffer.vertexData.resize(48);buffer.indexData.resize(6);
            for(U16 index=0;index<3;++index)std::memcpy(buffer.indexData.data()+index*sizeof(U16),&index,sizeof(index));
            info.mVertexBuffer.pointer=&buffer;info.mTexture.pointer=&object.textures[0];U32 physical=LLRenderPass::PASS_SIMPLE;
            if(at==0){object.materials[0].parameters.pointer=&material;object.materials[0].material.value=901;
                object.normalImage=&images[1];object.specularImage=&images[2];face.pool=LLDrawPool::POOL_MATERIALS;
                info.mMaterial.pointer=&material;info.mMaterialID=material.hash;info.mDiffuseAlphaMode=material.alpha;
                info.mNormalMap.pointer=&images[1];info.mSpecularMap.pointer=&images[2];physical=map[pass%12]+(pass>=12?1u:0u);
                if(pass>=12){info.mAvatar.pointer=&avatar;info.mSkinInfo.pointer=&object.skin;face.rigged=true;
                    face.mAvatar=&avatar;face.mSkinInfo.pointer=&object.skin;}
            }else if(at==1){object.materials[0].resolved=&pbr;face.pool=LLDrawPool::POOL_GLTF_PBR;
                pbr.mBaseColorTexture.pointer=&images[0];pbr.mNormalTexture.pointer=&images[1];
                pbr.mMetallicRoughnessTexture.pointer=&images[2];pbr.mEmissiveTexture.pointer=&images[3];
                info.mGLTFMaterial.pointer=&pbr;info.mMaterialID=pbr.hash;info.mTexture.pointer=nullptr;physical=LLRenderPass::PASS_GLTF_PBR;}
            auto& group=groups[at];object.mDrawable->group=&group;group.data.push_back(object.mDrawable.get());group.partition=&partitions[at];
            partitions[at].bridge=&bridge;group.mDrawMap[physical].push_back({&info});cull.maps[physical].push_back(&info);cull.visibleGroups.push_back(&group);
        }
        bridge.mDrawable=objects[0].mDrawable.get();objects[0].mDrawable->bridge=&bridge;cull.bridges.push_back(&bridge);
        cull.visible.push_back(avatar.mDrawable.get());body.owner=&avatar;bodyPool.type=LLDrawPool::POOL_AVATAR;bodyPool.mDrawFace.push_back(&body);pools.push_back(&bodyPool);
    }
    bool build(Proof& proof,const char** reason=nullptr){FiredodoImpostorMaterialAttachmentSet set;
        return firedodoImpostorMaterialAttachmentsPolicy(avatar,set,reason)&&proof.build(avatar,set,cull,reason);}
};
void success(){for(unsigned pass=0;pass<24;++pass)if(pass%3!=2){Fixture data(pass);Proof proof;const char* reason=nullptr;
    check(data.build(proof,&reason)&&!reason&&proof.owner(data.avatar),"all sixteen deferred legacy variants combine atomically with PBR and SIMPLE");
    const auto* draw=proof.find(&data.infos[0]);check(draw&&draw->legacy&&!draw->pbr&&draw->legacyPass==pass&&draw->legacyMaterial==&data.material&&
        draw->legacyHash==data.material.hash&&draw->alphaMask==(pass%3==1)&&draw->rigged==(pass>=12),"actual legacy pointer/hash/pass/permutation are distinct ownership evidence");
    check(draw->roleImages[0]==&data.objects[0].textures[0]&&draw->roleImages[1]==(pass%12>=6?&data.images[1]:nullptr)&&
        draw->roleImages[2]==(pass%6>=3?&data.images[2]:nullptr)&&!draw->roleImages[3],"only active diffuse/normal/specular owners enter the source proof");
    check(proof.legacyDrawCount(pass)==1&&proof.hasLegacyFamily()&&proof.familyDrawCount(false)==1&&proof.hasPbrFamily(false)&&
        proof.isolated(data.cull,data.avatar,data.pools,true),"legacy slot census and whole-cull isolation preserve the neighboring bank families");
    Fixture pure(pass,false);Proof pureProof;check(pure.build(pureProof)&&pureProof.hasLegacyFamily()&&!pureProof.hasPbrFamily(false),
        "legacy-only viewer source is allowed without widening the historical Mesh profile");
}}
void failures(){for(unsigned mutation=0;mutation<14;++mutation){Fixture data(22);Proof proof;
    switch(mutation){case 0:data.material.alpha=LLMaterial::DIFFUSE_ALPHA_MODE_BLEND;break;
    case 1:data.material.alpha=LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE;break;case 2:data.objects[0].materials[0].fullbright=true;break;
    case 3:data.objects[0].materials[0].glow=.1f;break;case 4:data.objects[0].materials[0].bump=true;break;
    case 5:data.infos[0].mFullbright=true;break;case 6:data.infos[0].mHasGlow=true;break;case 7:data.infos[0].mBump=true;break;
    case 8:data.infos[0].mMaterialID.value++;break;case 9:data.infos[0].mNormalMap.pointer=nullptr;break;
    case 10:data.infos[0].mSpecularMap.pointer=&data.images[3];break;case 11:data.infos[0].mDiffuseAlphaMode=0;break;
    case 12:data.cull.maps[LLRenderPass::PASS_FOREIGN].push_back(&data.infos[0]);break;
    case 13:data.objects[0].materials[0].color.mV[3]=.5f;break;}
    check(!data.build(proof),"transparent/emissive/fullbright/glow/BUMP or incomplete material roles refuse the whole source");
    }
    for(unsigned pass=2;pass<24;pass+=3){Fixture data(pass,false);Proof proof;check(data.build(proof)&&proof.legacyDrawCount(pass)==1,
        "all eight emissive physical families now retain their exact deferred source slot");}
}
void current(){for(unsigned mutation=0;mutation<8;++mutation){Fixture data(22);Proof proof;check(data.build(proof),"current legacy ownership fixture is initially valid");
    switch(mutation){case 0:data.material.hash.value++;break;case 1:data.objects[0].materials[0].material.value++;break;
    case 2:data.images[1].id.value++;break;case 3:data.objects[0].normalImage=&data.images[3];break;
    case 4:data.infos[0].mSpecularMap.pointer=nullptr;break;case 5:data.objects[0].skin.mHash++;break;
    case 6:data.infos[0].mCount=0;break;case 7:data.cull.maps[LLRenderPass::PASS_NORMSPEC_MASK_RIGGED].clear();break;}
    check(!proof.owner(data.avatar),"authored material UUID/hash, actual maps, skin and physical membership remain current until publication");
}}
}
int main(){try{success();failures();current();std::cout<<"PASS material legacy attachment proof "<<checks<<" checks\n";return 0;}
    catch(const std::exception& error){std::cerr<<"FAIL material legacy attachment proof: "<<error.what()<<'\n';return 1;}}


