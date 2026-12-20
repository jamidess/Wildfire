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
#include "llviewertexture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

// This is a separate source profile. It grants no avatar visibility, privacy,
// complexity or natural-impostor eligibility; the ordinary caller proves those
// before invoking it. In particular it never changes avatar classification.
// These are synchronous borrowed viewer observations, not native resource IDs.
struct FiredodoImpostorMeshAttachmentSet
{
    static constexpr std::size_t maxNodes=128;
    static constexpr std::size_t maxFaces=64;
    struct Node {
        LLViewerObject* object=nullptr;
        LLUUID id;
        LLViewerObject* root=nullptr;
        LLUUID rootId;
        LLViewerObject* parent=nullptr;
        LLUUID parentId;
        LLDrawable* drawable=nullptr;
        const LLVolume* volume=nullptr;
        const LLMeshSkinInfo* skin=nullptr;
        LLUUID asset;
        U8 sculptType=0;
        S32 requestedLOD=-1;
        F32 actualDetail=0.f;
        std::size_t rootIndex=0,faceBegin=0,faceCount=0;
        bool mesh=false,rigged=false;
        bool operator==(const Node& b) const {
            return object==b.object && id==b.id && root==b.root && rootId==b.rootId &&
                parent==b.parent && parentId==b.parentId && drawable==b.drawable &&
                volume==b.volume && skin==b.skin && asset==b.asset && sculptType==b.sculptType &&
                requestedLOD==b.requestedLOD && actualDetail==b.actualDetail && rootIndex==b.rootIndex &&
                faceBegin==b.faceBegin && faceCount==b.faceCount && mesh==b.mesh && rigged==b.rigged;
        }
    };
    struct Face {
        LLFace* face=nullptr;
        LLViewerTexture* texture=nullptr;
        // Baked-on-mesh aliases can resolve to a different actual image. Both
        // identities must remain current; capture imports the actual image.
        LLUUID authoredTexture,textureId;
        std::array<F32,4> color{};
        std::size_t node=0;
        S32 teOffset=-1;
        bool alphaMask=false;
        bool operator==(const Face& b) const {
            return face==b.face && texture==b.texture && authoredTexture==b.authoredTexture &&
                textureId==b.textureId && color==b.color && node==b.node &&
                teOffset==b.teOffset && alphaMask==b.alphaMask;
        }
    };
    LLVOAvatar* avatar=nullptr;
    LLUUID avatarId;
    std::array<Node,maxNodes> nodes{};
    std::array<Face,maxFaces> faces{};
    std::size_t rootCount=0,nodeCount=0,faceCount=0,meshNodeCount=0,riggedNodeCount=0;
    std::size_t ignoredHudRoots=0;
    bool built=false;
};

inline bool sameFiredodoImpostorMeshAttachments(const FiredodoImpostorMeshAttachmentSet& a,
    const FiredodoImpostorMeshAttachmentSet& b)
{
    // HUD contents are deliberately outside the world source census.
    return a.built && b.built && a.nodeCount<=a.nodes.size() && b.nodeCount<=b.nodes.size() &&
        a.faceCount<=a.faces.size() && b.faceCount<=b.faces.size() &&
        a.avatar==b.avatar && a.avatarId==b.avatarId && a.rootCount==b.rootCount &&
        a.nodeCount==b.nodeCount && a.faceCount==b.faceCount && a.meshNodeCount==b.meshNodeCount &&
        a.riggedNodeCount==b.riggedNodeCount && a.nodes==b.nodes && a.faces==b.faces;
}

inline bool firedodoImpostorMeshAttachmentsPolicy(LLVOAvatar& avatar,
    FiredodoImpostorMeshAttachmentSet& output,const char** diagnostic=nullptr)
{
    output={};
    if(diagnostic) *diagnostic=nullptr;
    const auto reject=[&](const char* reason) {
        if(diagnostic) *diagnostic=reason;
        return false;
    };
    if(avatar.getID().isNull()) return reject("mesh-attachment-avatar-identity");
    FiredodoImpostorMeshAttachmentSet candidate;
    candidate.avatar=&avatar; candidate.avatarId=avatar.getID();
    const auto append=[&](LLViewerObject* object,LLViewerObject* root,LLViewerObject* parent) {
        if(!object || object->isDead() || object->getID().isNull())
            return reject("mesh-attachment-node-identity");
        if(object==&avatar || object->getParent()!=parent)
            return reject("mesh-attachment-parent-ownership");
        for(std::size_t at=0;at<candidate.nodeCount;++at)
            if(candidate.nodes[at].object==object || candidate.nodes[at].id==object->getID())
                return reject("mesh-attachment-cycle-or-duplicate");
        if(candidate.nodeCount==candidate.nodes.size()) return reject("mesh-attachment-node-budget");
        auto& node=candidate.nodes[candidate.nodeCount++];
        node.object=object; node.id=object->getID(); node.root=root;
        node.rootId=root->getID(); node.parent=parent; node.parentId=parent->getID();
        return true;
    };
    for(const auto& point:avatar.mAttachmentPoints) if(point.second)
        for(const auto& attached:point.second->mAttachedObjects) {
            auto* root=attached.get();
            if(!root) return reject("mesh-attachment-null-root");
            if(root->isHUDAttachment()) {++candidate.ignoredHudRoots; continue;}
            if(!root->isAttachment()) return reject("mesh-attachment-root-kind");
            if(!append(root,root,&avatar)) return false;
            ++candidate.rootCount;
        }
    // Prove the bounded parent graph before getAvatar()/isAnimatedObject(),
    // which may themselves walk parent chains in the real viewer.
    for(std::size_t at=0;at<candidate.nodeCount;++at) {
        const auto& node=candidate.nodes[at];
        for(const auto& child:node.object->getChildren())
            if(!append(child.get(),node.root,node.object)) return false;
    }
    std::sort(candidate.nodes.begin(),candidate.nodes.begin()+candidate.nodeCount,
        [](const auto& a,const auto& b) {return a.id<b.id;});
    for(std::size_t at=0;at<candidate.nodeCount;++at) {
        auto& node=candidate.nodes[at]; auto& object=*node.object;
        std::size_t rootIndex=0;
        while(rootIndex<candidate.nodeCount && candidate.nodes[rootIndex].object!=node.root) ++rootIndex;
        if(rootIndex==candidate.nodeCount || node.root->getAvatar()!=&avatar)
            return reject("mesh-attachment-avatar-ownership");
        node.rootIndex=rootIndex;
        if(object.getPCode()!=LL_PCODE_VOLUME || object.isHUDAttachment())
            return reject("mesh-attachment-requires-world-volume");
        auto* volumeObject=dynamic_cast<LLVOVolume*>(&object);
        if(!volumeObject) return reject("mesh-attachment-volume-kind");
        if(object.isFlexible()) return reject("mesh-attachment-flexible");
        if(object.isSculpted() && !object.isMesh()) return reject("mesh-attachment-sculpted");
        if(object.mGLTFAsset) return reject("mesh-attachment-custom-gltf");
        if(object.isAnimatedObject()) return reject("mesh-attachment-animesh");
        if(!object.mDrawable) return reject("mesh-attachment-drawable-missing");
        node.drawable=object.mDrawable.get(); node.volume=object.getVolume();
        node.mesh=object.isMesh(); node.rigged=object.isRiggedMesh(); node.skin=volumeObject->getSkinInfo();
        const std::size_t count=object.getNumTEs();
        if(!count || count>candidate.faces.size() || count>candidate.faces.size()-candidate.faceCount)
            return reject("mesh-attachment-face-budget");
        if(!node.volume || node.volume->getNumVolumeFaces()!=static_cast<S32>(count) ||
            node.drawable->getNumFaces()!=static_cast<S32>(count))
            return reject("mesh-attachment-face-census");
        if(node.rigged!=(node.skin!=nullptr) || (!node.mesh && node.skin))
            return reject("mesh-attachment-skin-kind");
        if(node.mesh) {
            const auto* authored=object.getSculptParams();
            if(!authored || authored->getSculptTexture().isNull() ||
                (authored->getSculptType()&LL_SCULPT_TYPE_MASK)!=LL_SCULPT_TYPE_MESH)
                return reject("mesh-attachment-authored-asset");
            if(!node.volume->isMeshAssetLoaded()) return reject("mesh-attachment-mesh-not-loaded");
            const auto& actual=node.volume->getParams();
            if(!actual.isMeshSculpt() || actual.getSculptID()!=authored->getSculptTexture() ||
                actual.getSculptType()!=authored->getSculptType())
                return reject("mesh-attachment-volume-asset-mismatch");
            if(!node.skin && !volumeObject->isSkinInfoUnavaliable())
                return reject("mesh-attachment-skin-pending");
            node.asset=authored->getSculptTexture(); node.sculptType=authored->getSculptType();
            node.requestedLOD=volumeObject->getLOD(); node.actualDetail=node.volume->getDetail();
            if(node.requestedLOD<0 || node.requestedLOD>3 || !std::isfinite(node.actualDetail) || node.actualDetail<=0.f)
                return reject("mesh-attachment-lod");
            ++candidate.meshNodeCount;
            if(node.rigged) ++candidate.riggedNodeCount;
        }
        node.faceBegin=candidate.faceCount; node.faceCount=count;
        std::array<bool,FiredodoImpostorMeshAttachmentSet::maxFaces> seen{};
        for(S32 faceAt=0;faceAt<node.drawable->getNumFaces();++faceAt) {
            auto* face=node.drawable->getFace(faceAt);
            if(!face || face->getViewerObject()!=node.object || face->getDrawable()!=node.drawable)
                return reject("mesh-attachment-face-owner");
            const S32 teOffset=face->getTEOffset();
            if(teOffset<0 || static_cast<std::size_t>(teOffset)>=count || seen[teOffset])
                return reject("mesh-attachment-face-te-ownership");
            seen[teOffset]=true;
            const auto* material=object.getTE(static_cast<U8>(teOffset));
            if(!material || material->getID().isNull()) return reject("mesh-attachment-material-missing");
            if(material->getFullbright()) return reject("mesh-attachment-fullbright");
            if(material->getGlow()!=0.f) return reject("mesh-attachment-glow");
            if(material->getBumpmap() || material->getShiny()) return reject("mesh-attachment-bump-or-shiny");
            if(!material->getMaterialID().isNull() || material->getMaterialParams().notNull())
                return reject("mesh-attachment-legacy-material");
            if(material->getGLTFMaterial() || material->getGLTFMaterialOverride() || material->getGLTFRenderMaterial())
                return reject("mesh-attachment-pbr-material");
            if(material->getColor().mV[3]!=1.f) return reject("mesh-attachment-alpha-blend");
            bool alphaMask=false;
            if(face->getPoolType()==LLDrawPool::POOL_ALPHA) {
                if(!face->canRenderAsMask()) return reject("mesh-attachment-alpha-blend");
                alphaMask=true;
            } else if(face->getPoolType()!=LLDrawPool::POOL_SIMPLE)
                return reject("mesh-attachment-face-family");
            auto* texture=face->getTexture();
            if(!texture || texture->getID().isNull()) return reject("mesh-attachment-diffuse-image-missing");
            auto& observed=candidate.faces[node.faceBegin+static_cast<std::size_t>(teOffset)];
            observed.face=face; observed.texture=texture; observed.authoredTexture=material->getID();
            observed.textureId=texture->getID(); observed.node=at; observed.teOffset=teOffset;
            observed.alphaMask=alphaMask;
            for(std::size_t channel=0;channel<observed.color.size();++channel) {
                const F32 value=material->getColor().mV[channel];
                if(!std::isfinite(value) || value<0.f || value>1.f) return reject("mesh-attachment-invalid-color");
                observed.color[channel]=value;
            }
        }
        candidate.faceCount+=count;
    }
    candidate.built=true; output=candidate;
    return true;
}

inline bool firedodoImpostorMeshAttachmentsCurrent(LLVOAvatar& avatar,
    const FiredodoImpostorMeshAttachmentSet& observed,const char** diagnostic=nullptr)
{
    if(diagnostic) *diagnostic=nullptr;
    if(!observed.built || observed.avatar!=&avatar || observed.avatarId!=avatar.getID()) {
        if(diagnostic) *diagnostic="mesh-attachment-avatar-lifetime";
        return false;
    }
    FiredodoImpostorMeshAttachmentSet current;
    if(!firedodoImpostorMeshAttachmentsPolicy(avatar,current,diagnostic)) return false;
    if(sameFiredodoImpostorMeshAttachments(observed,current)) return true;
    if(diagnostic) *diagnostic="mesh-attachment-observation-changed";
    return false;
}
