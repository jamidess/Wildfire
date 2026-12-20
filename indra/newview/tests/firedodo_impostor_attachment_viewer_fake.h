// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Supply CPU-only observations to the actual viewer policy and physical proof.
// The narrow fakes replace viewer headers, not production decisions.
#define LL_VOAVATAR_H
#define LL_LLVIEWERJOINTATTACHMENT_H
#define LL_LLVIEWEROBJECT_H
#define LL_LLVOVOLUME_H
#define LL_LLTEXTUREENTRY_H
#define LL_DRAWABLE_H
#define LL_LLDRAWPOOL_H
#define LL_LLFACE_H
#define LL_LLSPATIALPARTITION_H
#define LL_LLVIEWERTEXTURE_H
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using U8=std::uint8_t;
using U16=std::uint16_t;
using U32=std::uint32_t;
using S32=std::int32_t;
using F32=float;
constexpr unsigned GL_UNSIGNED_SHORT=0x1403;
constexpr unsigned LL_PCODE_VOLUME=9;
constexpr U8 LL_SCULPT_TYPE_MESH=5,LL_SCULPT_TYPE_MASK=7;
struct LLUUID {
    unsigned value=0;
    bool isNull() const { return value==0; }
    bool operator==(const LLUUID& b) const { return value==b.value; }
    bool operator!=(const LLUUID& b) const { return !(*this==b); }
    bool operator<(const LLUUID& b) const { return value<b.value; }
};
struct MaterialPointer {
    bool present=false;
    bool notNull() const { return present; }
};
struct Color { std::array<float,4> mV{{1,1,1,1}}; };
struct LLTextureEntry {
    LLUUID image{81},material;
    Color color;
    bool fullbright=false,bump=false,shiny=false,gltf=false,overrideGltf=false,renderGltf=false;
    float glow=0;
    MaterialPointer parameters;
    const LLUUID& getID() const { return image; }
    const Color& getColor() const { return color; }
    bool getFullbright() const { return fullbright; }
    float getGlow() const { return glow; }
    bool getBumpmap() const { return bump; }
    bool getShiny() const { return shiny; }
    const LLUUID& getMaterialID() const { return material; }
    const MaterialPointer& getMaterialParams() const { return parameters; }
    bool getGLTFMaterial() const { return gltf; }
    bool getGLTFMaterialOverride() const { return overrideGltf; }
    bool getGLTFRenderMaterial() const { return renderGltf; }
};
struct LLVOAvatar;
struct LLViewerObject;
struct LLSpatialGroup;
struct LLSpatialBridge;
struct LLViewerTexture {
    LLUUID id{81};
    const LLUUID& getID() const { return id; }
};
struct LLVertexBuffer {
    enum AttributeType { TYPE_VERTEX,TYPE_TEXTURE_INDEX,TYPE_MAX };
    inline static const std::array<U32,TYPE_MAX> sTypeSize{{16,16}};
    unsigned indicesType=GL_UNSIGNED_SHORT,indicesStride=sizeof(U16);
    U32 vertexCount=0,indexCount=0,vertexOffset=0,selectorOffset=12;
    bool vertexStream=true,selectorStream=true,mappedVertices=true,mappedElements=true;
    std::vector<U8> vertexData,indexData;
    unsigned getIndicesType() const { return indicesType; }
    unsigned getIndicesStride() const { return indicesStride; }
    U32 getNumVerts() const { return vertexCount; }
    U32 getNumIndices() const { return indexCount; }
    U32 getSize() const { return static_cast<U32>(vertexData.size()); }
    U32 getIndicesSize() const { return static_cast<U32>(indexData.size()); }
    U32 getOffset(AttributeType kind) const { return kind==TYPE_VERTEX?vertexOffset:selectorOffset; }
    bool hasDataType(AttributeType kind) const { return kind==TYPE_VERTEX?vertexStream:selectorStream; }
    U8* getMappedData() const { return mappedVertices&&!vertexData.empty()?const_cast<U8*>(vertexData.data()):nullptr; }
    U8* getMappedIndices() const { return mappedElements&&!indexData.empty()?const_cast<U8*>(indexData.data()):nullptr; }
};
struct LLDrawPool { enum { POOL_SIMPLE=4,POOL_ALPHA_MASK=13,POOL_ALPHA=22,POOL_FULLBRIGHT=5 }; };
struct LLRenderPass { enum { PASS_SIMPLE=1,PASS_ALPHA_MASK=2 }; };
struct LLFace {
    unsigned pool=LLDrawPool::POOL_SIMPLE;
    bool maskable=false;
    LLViewerObject* owner=nullptr;
    LLVertexBuffer* buffer=nullptr;
    LLViewerTexture* texture=nullptr;
    S32 teOffset=0,offset=0;
    U32 first=0,vertices=3,indices=3,selector=0;
    unsigned getPoolType() const { return pool; }
    bool canRenderAsMask() { return maskable; }
    LLViewerObject* getViewerObject() const { return owner; }
    LLVertexBuffer* getVertexBuffer() const { return buffer; }
    LLViewerTexture* getTexture() const { return texture; }
    S32 getTEOffset() const { return teOffset; }
    U32 getGeomIndex() const { return first; }
    U32 getGeomCount() const { return vertices; }
    S32 getIndicesStart() const { return offset; }
    U32 getIndicesCount() const { return indices; }
    U32 getTextureIndex() const { return selector; }
};
struct LLDrawable {
    std::vector<LLFace> faces=std::vector<LLFace>(6);
    S32 missingFace=-1;
    LLSpatialBridge* bridge=nullptr;
    LLSpatialGroup* group=nullptr;
    S32 getNumFaces() const { return static_cast<S32>(faces.size()); }
    LLFace* getFace(S32 at) const { return at<0 || at==missingFace || static_cast<std::size_t>(at)>=faces.size()?nullptr:const_cast<LLFace*>(&faces[at]); }
    LLDrawable* getDrawable() { return this; }
    LLSpatialBridge* getSpatialBridge() const { return bridge; }
    LLSpatialGroup* getSpatialGroup() const { return group; }
};
struct DrawableObservation {
    LLDrawable value;
    bool present=true;
    operator bool() const { return present; }
    LLDrawable* operator->() { return &value; }
    const LLDrawable* operator->() const { return &value; }
    LLDrawable* get() const { return present?const_cast<LLDrawable*>(&value):nullptr; }
    DrawableObservation& operator=(bool enabled) { present=enabled; return *this; }
};
struct LLSculptParams {
    LLUUID asset{301};
    U8 type=LL_SCULPT_TYPE_MESH;
    const LLUUID& getSculptTexture() const { return asset; }
    U8 getSculptType() const { return type; }
};
struct LLVolumeParams {
    LLUUID asset{301};
    U8 type=LL_SCULPT_TYPE_MESH;
    const LLUUID& getSculptID() const { return asset; }
    U8 getSculptType() const { return type; }
    bool isMeshSculpt() const { return (type&LL_SCULPT_TYPE_MASK)==LL_SCULPT_TYPE_MESH; }
};
struct LLVolume {
    LLVolumeParams params;
    bool loaded=false;
    F32 detail=4.f;
    S32 faces=6;
    const LLVolumeParams& getParams() const { return params; }
    bool isMeshAssetLoaded() const { return loaded; }
    F32 getDetail() const { return detail; }
    S32 getNumVolumeFaces() const { return faces; }
};
struct LLViewerObject {
    virtual ~LLViewerObject()=default;
    LLUUID id{1};
    LLVOAvatar* avatar=nullptr;
    bool dead=false,attachment=true,hud=false,mesh=false,rigged=false,flexible=false,sculpted=false;
    bool animated=false,mGLTFAsset=false,missingTE=false;
    DrawableObservation mDrawable;
    bool authoredAvailable=false;
    LLSculptParams authored;
    LLVolume* volume=nullptr;
    unsigned pcode=LL_PCODE_VOLUME;
    std::vector<LLViewerObject*> children;
    std::vector<LLTextureEntry> materials=std::vector<LLTextureEntry>(6);
    bool isDead() const { return dead; }
    const LLUUID& getID() const { return id; }
    bool isAttachment() const { return attachment; }
    LLVOAvatar* getAvatar() const { return avatar; }
    bool isHUDAttachment() const { return hud; }
    unsigned getPCode() const { return pcode; }
    bool isMesh() const { return mesh; }
    bool isRiggedMesh() const { return rigged; }
    bool isFlexible() const { return flexible; }
    bool isSculpted() const { return sculpted||mesh; }
    bool isAnimatedObject() const { return animated; }
    const std::vector<LLViewerObject*>& getChildren() const { return children; }
    U8 getNumTEs() const { return static_cast<U8>(materials.size()); }
    const LLTextureEntry* getTE(std::size_t face) const { return missingTE?nullptr:&materials.at(face); }
    const LLSculptParams* getSculptParams() const { return authoredAvailable?&authored:nullptr; }
    LLVolume* getVolume() const { return volume; }
    virtual S32 getLOD() const { return 3; }
};
struct LLVOVolume : LLViewerObject {
    LLVolume loadedVolume;
    bool skinPresent=false,skinUnavailable=false;
    S32 requestedLOD=3;
    const void* getSkinInfo() const { return skinPresent?this:nullptr; }
    bool isSkinInfoUnavaliable() const { return skinUnavailable; }
    S32 getLOD() const override { return requestedLOD; }
    void makeMesh(unsigned asset=301) {
        mesh=true; authoredAvailable=true; authored.asset.value=asset;
        loadedVolume.loaded=true; loadedVolume.params.asset.value=asset;
        skinUnavailable=true; volume=&loadedVolume;
    }
};
struct BorrowedObject {
    LLViewerObject* object=nullptr;
    LLViewerObject* get() const { return object; }
};
struct LLViewerJointAttachment { std::vector<BorrowedObject> mAttachedObjects; };
struct LLVOAvatar {
    LLUUID id{7};
    bool self=false,naturalImpostor=false;
    std::map<int,LLViewerJointAttachment*> mAttachmentPoints;
    const LLUUID& getID() const { return id; }
    bool isSelf() const { return self; }
    bool isImpostor() const { return naturalImpostor; }
};
template<class T> struct FakePointer {
    T* pointer=nullptr;
    T* get() const { return pointer; }
    T* operator->() const { return pointer; }
    bool notNull() const { return pointer!=nullptr; }
    explicit operator bool() const { return pointer!=nullptr; }
};
struct LLMatrix4 {};
struct LLDrawInfo {
    FakePointer<LLVertexBuffer> mVertexBuffer;
    FakePointer<LLViewerTexture> mTexture;
    std::vector<FakePointer<LLViewerTexture>> mTextureList;
    const LLMatrix4* mModelMatrix=nullptr;
    const LLMatrix4* mTextureMatrix=nullptr;
    U32 mStart=0,mEnd=2,mCount=3,mOffset=0;
    MaterialPointer mAvatar,mSkinInfo,mMaterial,mGLTFMaterial,mNormalMap,mSpecularMap;
    bool mFullbright=false,mHasGlow=false,mBump=false,mShiny=false;
    F32 mAlphaMaskCutoff=.5f;
};
struct LLSpatialBridge {
    LLDrawable* mDrawable=nullptr;
    bool dead=false;
    bool isDead() const { return dead; }
};
struct LLSpatialPartition {
    LLSpatialBridge* bridge=nullptr;
    LLSpatialBridge* asBridge() const { return bridge; }
};
struct LLSpatialGroup {
    LLSpatialPartition* partition=nullptr;
    bool dead=false;
    std::vector<LLSpatialBridge*> mBridgeList;
    std::map<int,std::vector<FakePointer<LLDrawInfo>>> mDrawMap;
    std::vector<FakePointer<LLDrawable>> data;
    bool isDead() const { return dead; }
    LLSpatialPartition* getSpatialPartition() const { return partition; }
    auto getDataBegin() { return data.begin(); }
    auto getDataEnd() { return data.end(); }
};
