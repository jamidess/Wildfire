// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#define FIREDODO_IMPOSTOR_MATERIAL_LEGACY_VIEWER_MOCKS
#define FIREDODO_IMPOSTOR_MATERIAL_VIEWER_MOCKS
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
    bool isNull() const {return value==0;} LLUUID asUUID() const {return *this;}
    bool operator==(const LLUUID& b) const {return value==b.value;}
    bool operator!=(const LLUUID& b) const {return !(*this==b);}
    bool operator<(const LLUUID& b) const {return value<b.value;}
};
struct LLViewerTexture;
template<class T> struct MaterialFakePointer {
    T* pointer=nullptr;
    T* get() const {return pointer;}
    T* operator->() const {return pointer;}
    bool notNull() const {return pointer!=nullptr;}
};
struct LLGLTFMaterial {
    enum {ALPHA_MODE_OPAQUE,ALPHA_MODE_MASK,ALPHA_MODE_BLEND};
    virtual ~LLGLTFMaterial()=default;
    int mAlphaMode=ALPHA_MODE_OPAQUE;
    float mAlphaCutoff=.5f;
    bool mDoubleSided=false;
};
struct LLFetchedGLTFMaterial:LLGLTFMaterial {
    LLUUID hash{401};
    MaterialFakePointer<LLViewerTexture> mBaseColorTexture,mNormalTexture,mMetallicRoughnessTexture,mEmissiveTexture;
    LLUUID getHash() const {return hash;}
};
class LLMaterial {
public:
    enum {DIFFUSE_ALPHA_MODE_NONE=0,DIFFUSE_ALPHA_MODE_BLEND=1,DIFFUSE_ALPHA_MODE_MASK=2,DIFFUSE_ALPHA_MODE_EMISSIVE=3};
    LLUUID hash{801},normalID,specularID;
    U8 alpha=DIFFUSE_ALPHA_MODE_NONE,environment=0;
    bool empty=false;
    bool isEmpty() const {return empty;}
    LLUUID getHash() const {return hash;}
    const LLUUID& getNormalID() const {return normalID;}
    const LLUUID& getSpecularID() const {return specularID;}
    U8 getDiffuseAlphaMode() const {return alpha;}
    U8 getEnvironmentIntensity() const {return environment;}
};
struct FakeMaterialPointer {bool present=false; bool notNull() const {return present;}};
struct FakeColor {std::array<F32,4> mV{{1,1,1,1}};};
struct LLTextureEntry {
    LLUUID image{81},material;
    FakeColor color;
    MaterialFakePointer<LLMaterial> parameters;
    bool fullbright=false,bump=false,gltf=false,overrideGltf=false,renderGltf=false;U8 shiny=0;
    F32 glow=0.f; LLGLTFMaterial* resolved=nullptr;
    const LLUUID& getID() const {return image;}
    const FakeColor& getColor() const {return color;}
    bool getFullbright() const {return fullbright;}
    F32 getGlow() const {return glow;}
    bool getBumpmap() const {return bump;}
    U8 getShiny() const {return shiny;}
    const LLUUID& getMaterialID() const {return material;}
    const MaterialFakePointer<LLMaterial>& getMaterialParams() const {return parameters;}
    bool getGLTFMaterial() const {return gltf;}
    bool getGLTFMaterialOverride() const {return overrideGltf;}
    LLGLTFMaterial* getGLTFRenderMaterial() const {return resolved;}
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
struct LLViewerTexture {
    enum {MEDIA_TEXTURE=3}; LLUUID id{81};int type=0,discard=0;
    const LLUUID& getID() const {return id;}
    int getType() const {return type;}
    int getDiscardLevel() const {return discard;}
};
struct LLViewerFetchedTexture {
    inline static LLViewerTexture white{{901}},flat{{902}};
    inline static MaterialFakePointer<LLViewerTexture> sWhiteImagep{&white},sFlatNormalImagep{&flat};
};
struct LLDrawPool {
    enum {POOL_SIMPLE=4,POOL_ALPHA_MASK=13,POOL_ALPHA=22,POOL_FULLBRIGHT=5,POOL_AVATAR=15,POOL_GLTF_PBR=25,POOL_MATERIALS=26};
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
    bool maskable=false,media=false; bool hasMedia() const {return media;}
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
    std::vector<LLTextureEntry> materials; LLViewerTexture* normalImage=nullptr;LLViewerTexture* specularImage=nullptr;
    LLViewerTexture* getTENormalMap(U8) const {return normalImage;} LLViewerTexture* getTESpecularMap(U8) const {return specularImage;}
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



