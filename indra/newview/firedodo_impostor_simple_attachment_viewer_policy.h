// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "llvoavatar.h"
#include "llviewerjointattachment.h"
#include "llviewerobject.h"
#include "llvovolume.h"
#include "lltextureentry.h"
#include "lldrawable.h"
#include "lldrawpool.h"
#include "llface.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>

// The observed linked float must be the exact cutoff submitted for this draw.
// No defaulting, clamping or material-derived substitute is source evidence.
inline bool firedodoImpostorAlphaMaskCutoffMatches(F32 observed,F32 expected)
{
    return std::isfinite(observed) && std::isfinite(expected) && observed>=0.f && observed<=1.f &&
        expected>=0.f && expected<=1.f && std::memcmp(&observed,&expected,sizeof(F32))==0;
}

// Ordinary auto-mask faces retain POOL_ALPHA in LLFace. registerFace routes
// them into PASS_ALPHA_MASK only when this same live mask eligibility holds.
// The source proof separately certifies that actual draw-map membership.
inline bool firedodoImpostorOrdinaryAttachmentFaceFamily(LLFace* face,bool& alphaMask)
{
    alphaMask=false;
    if(!face) return false;
    if(face->getPoolType()==LLDrawPool::POOL_SIMPLE) return true;
    if(face->getPoolType()!=LLDrawPool::POOL_ALPHA || !face->canRenderAsMask()) return false;
    alphaMask=true; return true;
}

// A prim has the entirely neutral stamp. A mesh binds the current authored
// asset and requested/loaded LOD to one borrowed loaded volume observation.
struct FiredodoImpostorSimpleAttachmentMeshStamp
{
    LLUUID asset;
    U8 sculptType=0;
    S32 requestedLOD=-1;
    F32 actualDetail=0.f;
    const LLVolume* volume=nullptr;
    bool operator==(const FiredodoImpostorSimpleAttachmentMeshStamp& b) const {
        return asset==b.asset && sculptType==b.sculptType && requestedLOD==b.requestedLOD &&
            actualDetail==b.actualDetail && volume==b.volume;
    }
    bool operator!=(const FiredodoImpostorSimpleAttachmentMeshStamp& b) const { return !(*this==b); }
};

inline bool firedodoImpostorSimpleAttachmentMeshPolicy(LLViewerObject& root,
    FiredodoImpostorSimpleAttachmentMeshStamp& result,const char** diagnostic=nullptr)
{
    result={};
    if(diagnostic) *diagnostic=nullptr;
    const auto reject=[&](const char* reason) {
        if(diagnostic) *diagnostic=reason;
        return false;
    };
    if(!root.isMesh()) return true;
    if(root.getPCode()!=LL_PCODE_VOLUME) return reject("impostor-attachment-mesh-volume-kind");
    const auto* object=dynamic_cast<const LLVOVolume*>(&root);
    if(!object) return reject("impostor-attachment-mesh-volume-kind");
    if(object->getSkinInfo()) return reject("impostor-attachment-mesh-skin-present");
    if(!object->isSkinInfoUnavaliable()) return reject("impostor-attachment-mesh-skin-pending");
    const auto* authored=root.getSculptParams();
    const auto* volume=root.getVolume();
    if(!authored || authored->getSculptTexture().isNull() ||
       (authored->getSculptType()&LL_SCULPT_TYPE_MASK)!=LL_SCULPT_TYPE_MESH)
        return reject("impostor-attachment-mesh-authored-asset");
    if(!volume || !volume->isMeshAssetLoaded()) return reject("impostor-attachment-mesh-not-loaded");
    const auto& actual=volume->getParams();
    if(!actual.isMeshSculpt() || actual.getSculptID()!=authored->getSculptTexture() ||
       actual.getSculptType()!=authored->getSculptType())
        return reject("impostor-attachment-mesh-volume-asset-mismatch");
    const auto lod=object->getLOD();
    const auto detail=volume->getDetail();
    if(lod<0 || lod>3 || !std::isfinite(detail) || detail<=0.f)
        return reject("impostor-attachment-mesh-lod");
    const auto faces=volume->getNumVolumeFaces();
    if(faces<1 || faces>8 || faces!=root.getNumTEs())
        return reject("impostor-attachment-mesh-volume-faces");
    FiredodoImpostorSimpleAttachmentMeshStamp candidate;
    candidate.asset=authored->getSculptTexture(); candidate.sculptType=authored->getSculptType();
    candidate.requestedLOD=lod; candidate.actualDetail=detail; candidate.volume=volume;
    result=candidate;
    return true;
}

// The order is stable across attachment-point traversal changes. UUIDs and
// lifetimes remain borrowed observations; native resources never use them as IDs.
struct FiredodoImpostorSimpleAttachmentRoots
{
    std::array<LLViewerObject*,2> roots{};
    std::array<LLUUID,2> ids{};
    std::array<std::size_t,2> faces{};
    std::array<FiredodoImpostorSimpleAttachmentMeshStamp,2> mesh{};
    std::array<bool,2> alphaMask{};
    // Authored TE order, including neutral unused slots, follows each root
    // through canonicalization and every later source/current ownership check.
    std::array<std::array<LLUUID,8>,2> faceTextures{};
    bool mixedFamilies() const { return count==2 && alphaMask[0]!=alphaMask[1]; }
    bool hasFamily(bool masked) const {
        if(!count || count>roots.size()) return false;
        for(std::size_t at=0;at<count;++at) if(alphaMask[at]==masked) return true;
        return false;
    }
    bool hasPerFacePrimTextures() const {
        for(std::size_t at=0;at<count && at<roots.size();++at) if(mesh[at].asset.isNull())
            for(std::size_t face=1;face<faces[at] && face<faceTextures[at].size();++face)
                if(faceTextures[at][face]!=faceTextures[at][0]) return true;
        return false;
    }
    std::size_t count=0;
    std::size_t meshCount() const {
        if(count>roots.size()) return 0;
        std::size_t total=0;
        for(std::size_t at=0;at<count;++at) if(!mesh[at].asset.isNull()) ++total;
        return total;
    }
};
inline bool sameFiredodoImpostorSimpleAttachmentRoots(
    const FiredodoImpostorSimpleAttachmentRoots& a,const FiredodoImpostorSimpleAttachmentRoots& b)
{
    return a.count<=a.roots.size() && b.count<=b.roots.size() && a.count==b.count &&
        a.roots==b.roots && a.ids==b.ids && a.faces==b.faces && a.mesh==b.mesh && a.alphaMask==b.alphaMask &&
        a.faceTextures==b.faceTextures;
}

inline bool firedodoImpostorSimpleAttachmentRootPolicy(LLVOAvatar& avatar,
    LLViewerObject* root,const char** diagnostic=nullptr,
    FiredodoImpostorSimpleAttachmentMeshStamp* meshStamp=nullptr,bool* alphaMask=nullptr,
    std::array<LLUUID,8>* faceTextures=nullptr,bool allowExplicitSelfPerFacePrims=false,
    bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false)
{
    if(diagnostic) *diagnostic=nullptr;
    if(meshStamp) *meshStamp={};
    if(alphaMask) *alphaMask=false;
    if(faceTextures) *faceTextures={};
    const auto reject=[&](const char* reason) {
        if(diagnostic) *diagnostic=reason;
        return false;
    };
    if((allowExplicitOtherMaskPerFacePrims && (allowExplicitSelfPerFacePrims || allowExplicitOtherPerFacePrims)) ||
       (allowExplicitSelfPerFacePrims && allowExplicitOtherPerFacePrims) ||
       (allowExplicitSelfPerFacePrims && !avatar.isSelf()))
        return reject("impostor-attachment-per-face-prim-requires-explicit-self");
    if((allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) && (avatar.isSelf() || !avatar.isImpostor()))
        return reject("impostor-attachment-per-face-prim-requires-explicit-natural-other");
    if(!root || root->isDead() || root->getID().isNull() ||
       !root->isAttachment() || root->getAvatar()!=&avatar || root->isHUDAttachment())
        return reject("impostor-attachment-owner-or-kind");
    if(root->getPCode()!=LL_PCODE_VOLUME || root->isRiggedMesh() ||
       root->isFlexible() || (root->isSculpted() && !root->isMesh()) || root->mGLTFAsset ||
       root->isAnimatedObject() || !root->getChildren().empty())
        return reject("impostor-attachment-requires-static-unlinked-simple-root");
    if(!root->mDrawable || root->getNumTEs()==0 || root->getNumTEs()>8)
        return reject("impostor-attachment-drawable-or-face-count");
    if((allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) && (root->isMesh() || root->getNumTEs()<2))
        return reject("impostor-attachment-other-per-face-prim-requires-one-simple-prim");
    FiredodoImpostorSimpleAttachmentMeshStamp observedMesh;
    if(!firedodoImpostorSimpleAttachmentMeshPolicy(*root,observedMesh,diagnostic)) return false;
    std::array<LLUUID,8> observedTextures{};
    for(U8 face=0;face<root->getNumTEs();++face) {
        const auto* material=root->getTE(face);
        if(!material || material->getID().isNull()) return reject("impostor-attachment-missing-material");
        if(face && !root->isMesh() && material->getID()!=observedTextures[0] &&
           !allowExplicitSelfPerFacePrims && !allowExplicitOtherPerFacePrims && !allowExplicitOtherMaskPerFacePrims)
            return reject("impostor-attachment-requires-plain-diffuse-shared-texture");
        if(material->getColor().mV[3]!=1.f ||
           material->getFullbright() || material->getGlow()!=0.f || material->getBumpmap() ||
           material->getShiny() || !material->getMaterialID().isNull() || material->getMaterialParams().notNull() ||
           material->getGLTFMaterial() || material->getGLTFMaterialOverride() || material->getGLTFRenderMaterial())
            return reject("impostor-attachment-requires-plain-diffuse-textures");
        observedTextures[face]=material->getID();
    }
    // The actual face route distinguishes ordinary diffuse cutout from opaque
    // SIMPLE. Material names or texture alpha alone never authorize a family.
    if(root->mDrawable->getNumFaces()!=root->getNumTEs())
        return reject("impostor-attachment-drawable-face-census");
    bool observedMask=false;
    for(S32 at=0;at<root->mDrawable->getNumFaces();++at) {
        auto* face=root->mDrawable->getFace(at); bool masked=false;
        if(!firedodoImpostorOrdinaryAttachmentFaceFamily(face,masked))
            return reject("impostor-attachment-requires-ordinary-diffuse-face-family");
        if(at && masked!=observedMask) return reject("impostor-attachment-mixed-face-families");
        observedMask=masked;
    }
    if(allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) {
        bool distinct=false;
        for(U8 at=1;at<root->getNumTEs();++at) distinct|=observedTextures[at]!=observedTextures[0];
        if(observedMask!=allowExplicitOtherMaskPerFacePrims || !distinct)
            return reject(allowExplicitOtherMaskPerFacePrims?"impostor-attachment-other-per-face-prim-requires-distinct-mask-textures":
                "impostor-attachment-other-per-face-prim-requires-distinct-simple-textures");
    }
    if(meshStamp) *meshStamp=observedMesh;
    if(alphaMask) *alphaMask=observedMask;
    if(faceTextures) *faceTextures=observedTextures;
    return true;
}

// Borrowed viewer lifetime observation only. The native source owns geometry,
// matrices and authored images separately; this pointer is never a native ID.
// Keep object admission independent of populated cull maps so it can be used
// before the ordinary source render as well as at its actual draw boundary.
inline bool firedodoImpostorSimpleAttachmentPolicy(LLVOAvatar& avatar,
    LLViewerObject*& root,const char** diagnostic=nullptr,bool allowExplicitSelfPerFacePrims=false,
    bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false)
{
    root=nullptr;
    if(diagnostic) *diagnostic=nullptr;
    const auto reject=[&](const char* reason) {
        root=nullptr;
        if(diagnostic) *diagnostic=reason;
        return false;
    };
    if((allowExplicitOtherMaskPerFacePrims && (allowExplicitSelfPerFacePrims || allowExplicitOtherPerFacePrims)) ||
       (allowExplicitSelfPerFacePrims && allowExplicitOtherPerFacePrims) ||
       (allowExplicitSelfPerFacePrims && !avatar.isSelf()))
        return reject("impostor-attachment-per-face-prim-requires-explicit-self");
    if((allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) && (avatar.isSelf() || !avatar.isImpostor()))
        return reject("impostor-attachment-per-face-prim-requires-explicit-natural-other");
    std::size_t count=0;
    for(const auto& point:avatar.mAttachmentPoints) if(point.second)
        for(const auto& object:point.second->mAttachedObjects) {
            if(++count>1) return reject("impostor-attachment-requires-one-root");
            root=object.get();
            if(!root) return reject("impostor-attachment-missing-root");
        }
    if(!count) return !allowExplicitOtherPerFacePrims && !allowExplicitOtherMaskPerFacePrims;
    if(!firedodoImpostorSimpleAttachmentRootPolicy(avatar,root,diagnostic,nullptr,nullptr,nullptr,
        allowExplicitSelfPerFacePrims,allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims)) {
        root=nullptr;
        return false;
    }
    return true;
}

// Source and explicit-self main capture may own at most two independently
// certified roots. Legacy singular callers retain the separate policy above.
inline bool firedodoImpostorSimpleAttachmentsPolicy(LLVOAvatar& avatar,
    FiredodoImpostorSimpleAttachmentRoots& result,const char** diagnostic=nullptr,
    bool allowOtherMixedMeshRoots=false,bool allowExplicitSelfMixedMeshRoots=false,bool allowExplicitSelfPerFacePrims=false,
    bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false)
{
    result={};
    if(diagnostic) *diagnostic=nullptr;
    const auto reject=[&](const char* reason) {
        result={};
        if(diagnostic) *diagnostic=reason;
        return false;
    };
    if(allowExplicitSelfPerFacePrims && (!avatar.isSelf() || allowOtherMixedMeshRoots))
        return reject("impostor-attachment-per-face-prim-requires-explicit-self");
    if((allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) &&
       ((allowExplicitOtherPerFacePrims && allowExplicitOtherMaskPerFacePrims) || allowExplicitSelfPerFacePrims ||
       avatar.isSelf() || !avatar.isImpostor() || allowOtherMixedMeshRoots || allowExplicitSelfMixedMeshRoots))
        return reject("impostor-attachment-per-face-prim-requires-explicit-natural-other");
    FiredodoImpostorSimpleAttachmentRoots candidate;
    for(const auto& point:avatar.mAttachmentPoints) if(point.second)
        for(const auto& object:point.second->mAttachedObjects) {
            if(candidate.count==candidate.roots.size())
                return reject("impostor-attachment-requires-at-most-two-roots");
            auto* root=object.get();
            if(!root) return reject("impostor-attachment-missing-root");
            const char* reason=nullptr;
            FiredodoImpostorSimpleAttachmentMeshStamp meshStamp;
            bool alphaMask=false;
            std::array<LLUUID,8> faceTextures{};
            if(!firedodoImpostorSimpleAttachmentRootPolicy(avatar,root,&reason,&meshStamp,&alphaMask,&faceTextures,
                allowExplicitSelfPerFacePrims,allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims)) return reject(reason);
            if(candidate.count && alphaMask!=candidate.alphaMask[0] && !allowOtherMixedMeshRoots && !allowExplicitSelfMixedMeshRoots)
                return reject("impostor-attachment-mixed-root-families");
            for(std::size_t prior=0;prior<candidate.count;++prior)
                if(candidate.roots[prior]==root || candidate.ids[prior]==root->getID())
                    return reject("impostor-attachment-duplicate-root-or-identity");
            const auto at=candidate.count++;
            candidate.roots[at]=root; candidate.ids[at]=root->getID(); candidate.faces[at]=root->getNumTEs();
            candidate.mesh[at]=meshStamp;
            candidate.alphaMask[at]=alphaMask;
            candidate.faceTextures[at]=faceTextures;
        }
    if((allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) &&
       ((!candidate.count || candidate.count>(allowExplicitOtherPerFacePrims?2u:1u)) || candidate.meshCount() ||
       candidate.hasFamily(!allowExplicitOtherMaskPerFacePrims) || !candidate.hasPerFacePrimTextures()))
        return reject(allowExplicitOtherMaskPerFacePrims?"impostor-attachment-other-per-face-prim-requires-one-mask-prim":
            "impostor-attachment-other-per-face-prim-requires-one-simple-prim");
    if(candidate.mixedFamilies()) {
        const bool other=allowOtherMixedMeshRoots && !allowExplicitSelfMixedMeshRoots && !avatar.isSelf() && avatar.isImpostor();
        const bool self=allowExplicitSelfMixedMeshRoots && !allowOtherMixedMeshRoots && avatar.isSelf();
        if((!other && !self) || candidate.meshCount()!=2)
            return reject("impostor-attachment-mixed-roots-require-explicit-two-mesh-role-opt-in");
    }
    if(candidate.count==2 && candidate.ids[1]<candidate.ids[0]) {
        std::swap(candidate.roots[0],candidate.roots[1]);
        std::swap(candidate.ids[0],candidate.ids[1]);
        std::swap(candidate.faces[0],candidate.faces[1]);
        std::swap(candidate.mesh[0],candidate.mesh[1]);
        std::swap(candidate.alphaMask[0],candidate.alphaMask[1]);
        std::swap(candidate.faceTextures[0],candidate.faceTextures[1]);
    }
    result=candidate;
    return true;
}
