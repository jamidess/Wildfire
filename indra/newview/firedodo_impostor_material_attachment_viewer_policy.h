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
#ifndef FIREDODO_IMPOSTOR_MATERIAL_VIEWER_MOCKS
#include "llfetchedgltfmaterial.h"
#include "llmaterial.h"
#endif
#if !defined(FIREDODO_IMPOSTOR_MATERIAL_VIEWER_MOCKS) || defined(FIREDODO_IMPOSTOR_MATERIAL_LEGACY_VIEWER_MOCKS)
#define FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES 1
#endif
class LLMaterial;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

// This is a separate source profile. It grants no avatar visibility, privacy,
// complexity or natural-impostor eligibility; the ordinary caller proves those
// before invoking it. In particular it never changes avatar classification.
// These are synchronous borrowed viewer observations, not native resource IDs.
struct FiredodoImpostorMaterialAttachmentSet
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
        bool alphaMask=false,pbr=false,legacy=false,fullbright=false,alphaBlend=false,alphaFullbright=false;
        const LLMaterial* legacyMaterial=nullptr;
        LLUUID legacyHash,legacyMaterialId;
        unsigned legacyPass=0;
        bool legacyFullbright=false;
        U8 legacyShiny=0,legacyEnvironment=0;
        LLFetchedGLTFMaterial* renderMaterial=nullptr;
        LLUUID renderHash;
        std::array<LLViewerTexture*,4> roleImages{};
        std::array<LLUUID,4> roleIds{};
        bool operator==(const Face& b) const {
            return face==b.face && texture==b.texture && authoredTexture==b.authoredTexture &&
                textureId==b.textureId && color==b.color && node==b.node &&
                teOffset==b.teOffset && alphaMask==b.alphaMask && pbr==b.pbr && legacy==b.legacy && fullbright==b.fullbright &&
                alphaBlend==b.alphaBlend && alphaFullbright==b.alphaFullbright &&
                legacyMaterial==b.legacyMaterial && legacyHash==b.legacyHash && legacyMaterialId==b.legacyMaterialId && legacyPass==b.legacyPass &&
                legacyFullbright==b.legacyFullbright && legacyShiny==b.legacyShiny && legacyEnvironment==b.legacyEnvironment &&
                renderMaterial==b.renderMaterial && renderHash==b.renderHash &&
                roleImages==b.roleImages && roleIds==b.roleIds;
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

inline bool sameFiredodoImpostorMaterialAttachments(const FiredodoImpostorMaterialAttachmentSet& a,
    const FiredodoImpostorMaterialAttachmentSet& b)
{
    // HUD contents are deliberately outside the world source census.
    return a.built && b.built && a.nodeCount<=a.nodes.size() && b.nodeCount<=b.nodes.size() &&
        a.faceCount<=a.faces.size() && b.faceCount<=b.faces.size() &&
        a.avatar==b.avatar && a.avatarId==b.avatarId && a.rootCount==b.rootCount &&
        a.nodeCount==b.nodeCount && a.faceCount==b.faceCount && a.meshNodeCount==b.meshNodeCount &&
        a.riggedNodeCount==b.riggedNodeCount && a.nodes==b.nodes && a.faces==b.faces;
}

inline std::array<LLViewerTexture*,4> firedodoImpostorMaterialRoleImages(
    const LLFetchedGLTFMaterial& material,LLViewerTexture* media)
{
    auto* white=LLViewerFetchedTexture::sWhiteImagep.get();
    auto* flat=LLViewerFetchedTexture::sFlatNormalImagep.get();
    return {{media?media:(material.mBaseColorTexture.notNull()?material.mBaseColorTexture.get():white),
        material.mNormalTexture.notNull() && material.mNormalTexture->getDiscardLevel()<=4?
            material.mNormalTexture.get():flat,
        material.mMetallicRoughnessTexture.notNull()?material.mMetallicRoughnessTexture.get():white,
        media?media:(material.mEmissiveTexture.notNull()?material.mEmissiveTexture.get():white)}};
}

inline bool firedodoImpostorMaterialAttachmentsPolicy(LLVOAvatar& avatar,
    FiredodoImpostorMaterialAttachmentSet& output,const char** diagnostic=nullptr)
{
    output={};
    if(diagnostic) *diagnostic=nullptr;
    const auto reject=[&](const char* reason) {
        if(diagnostic) *diagnostic=reason;
        return false;
    };
    if(avatar.getID().isNull()) return reject("mesh-attachment-avatar-identity");
    FiredodoImpostorMaterialAttachmentSet candidate;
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
        std::array<bool,FiredodoImpostorMaterialAttachmentSet::maxFaces> seen{};
        for(S32 faceAt=0;faceAt<node.drawable->getNumFaces();++faceAt) {
            auto* face=node.drawable->getFace(faceAt);
            if(!face || face->getViewerObject()!=node.object || face->getDrawable()!=node.drawable)
                return reject("mesh-attachment-face-owner");
            const S32 teOffset=face->getTEOffset();
            if(teOffset<0 || static_cast<std::size_t>(teOffset)>=count || seen[teOffset])
                return reject("mesh-attachment-face-te-ownership");
            seen[teOffset]=true;
            const auto* material=object.getTE(static_cast<U8>(teOffset));
            if(!material) return reject("material-source-material-missing");
            auto& observed=candidate.faces[node.faceBegin+static_cast<std::size_t>(teOffset)];
            observed.face=face;observed.node=at;observed.teOffset=teOffset;
            auto* pbr=dynamic_cast<LLFetchedGLTFMaterial*>(material->getGLTFRenderMaterial());
            if(pbr) {
                const bool blend=pbr->mAlphaMode==LLGLTFMaterial::ALPHA_MODE_BLEND;
                if(pbr->mAlphaMode!=LLGLTFMaterial::ALPHA_MODE_OPAQUE &&
                   pbr->mAlphaMode!=LLGLTFMaterial::ALPHA_MODE_MASK && !blend)
                    return reject("material-source-pbr-alpha-mode");
                // LLFace's coarse pool can predate the current resolved PBR
                // material or its geometry rebuild. LLVOVolume selects the
                // physical PBR pass from this alpha mode, independently of
                // that cached pool. This is preflight only: the source proof
                // must still certify the exact opaque/mask/alpha pass, face
                // ranges, material roles and ordered alpha-group membership.
                if(material->getGlow()!=0.f) return reject("material-source-pbr-extra-glow");
                observed.pbr=true;observed.renderMaterial=pbr;observed.renderHash=pbr->getHash();
                if(observed.renderHash.isNull()) return reject("material-source-pbr-material-identity");
                observed.alphaMask=pbr->mAlphaMode==LLGLTFMaterial::ALPHA_MODE_MASK;observed.alphaBlend=blend;
                auto* media=face->getTexture();
                if(!face->hasMedia() || !media || media->getType()!=LLViewerTexture::MEDIA_TEXTURE) media=nullptr;
                observed.texture=media;observed.textureId=media?media->getID():LLUUID();
                observed.roleImages=firedodoImpostorMaterialRoleImages(*pbr,media);
                for(std::size_t role=0;role<4;++role) {
                    auto* image=observed.roleImages[role];
                    if(!image || image->getID().isNull()) return reject("material-source-pbr-role-owner");
                    observed.roleIds[role]=image->getID();
                }
            } else {
                if(material->getGLTFMaterial() || material->getGLTFMaterialOverride() || material->getGLTFRenderMaterial())
                    return reject("material-source-pbr-not-resolved");
                if(material->getID().isNull()) return reject("material-source-diffuse-missing");
                if(material->getGlow()!=0.f || material->getBumpmap())
                    return reject("material-source-unsupported-simple-material");
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
                const auto* legacy=material->getMaterialParams().get();
                const bool postLegacy=legacy && material->getFullbright() &&
                    (legacy->getDiffuseAlphaMode()==LLMaterial::DIFFUSE_ALPHA_MODE_MASK ||
                     ((legacy->getDiffuseAlphaMode()==LLMaterial::DIFFUSE_ALPHA_MODE_NONE ||
                       legacy->getDiffuseAlphaMode()==LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE) &&
                      !legacy->getEnvironmentIntensity() && !material->getShiny()));
                if(!legacy && material->getMaterialID().asUUID().isNull() && face->getPoolType()==LLDrawPool::POOL_ALPHA && !face->canRenderAsMask()) {
                    if(material->getShiny() || !std::isfinite(material->getColor().mV[3]) ||
                       material->getColor().mV[3]<=0.f || material->getColor().mV[3]>1.f)
                        return reject("material-source-alpha-shiny-or-invalid-coverage");
                    observed.alphaBlend=true;observed.alphaFullbright=material->getFullbright();
                    observed.texture=face->getTexture();observed.authoredTexture=material->getID();
                    if(!observed.texture || observed.texture->getID().isNull())return reject("material-source-alpha-diffuse-owner");
                    observed.textureId=observed.texture->getID();observed.roleImages[0]=observed.texture;observed.roleIds[0]=observed.textureId;
                } else if(legacy && face->getPoolType()==LLDrawPool::POOL_ALPHA && !face->canRenderAsMask()) {
                    if(!std::isfinite(material->getColor().mV[3]) || material->getColor().mV[3]<=0.f || material->getColor().mV[3]>1.f)
                        return reject("material-source-legacy-blend-coverage");
                    observed.alphaBlend=observed.legacy=true;observed.legacyMaterial=legacy;
                    observed.legacyHash=legacy->getHash();observed.legacyMaterialId=material->getMaterialID().asUUID();
                    observed.legacyFullbright=material->getFullbright();observed.legacyShiny=material->getShiny();
                    observed.legacyEnvironment=legacy->getEnvironmentIntensity();
                    if(observed.legacyHash.isNull() || legacy->isEmpty())return reject("material-source-legacy-blend-material-identity");
                    observed.legacyPass=1u+(legacy->getNormalID().isNull()?0u:8u)+(legacy->getSpecularID().isNull()?0u:4u)+(node.rigged?16u:0u);
                    observed.texture=face->getTexture();observed.authoredTexture=material->getID();
                    if(!observed.texture || observed.texture->getID().isNull())return reject("material-source-legacy-blend-diffuse-owner");
                    observed.textureId=observed.texture->getID();observed.roleImages={{observed.texture,object.getTENormalMap(U8(teOffset)),object.getTESpecularMap(U8(teOffset)),nullptr}};
                    if(legacy->getNormalID().isNull())observed.roleImages[1]=nullptr;
                    if(legacy->getSpecularID().isNull())observed.roleImages[2]=nullptr;
                    for(unsigned role=0;role<3;++role)if(observed.roleImages[role])observed.roleIds[role]=observed.roleImages[role]->getID();
                    if((!legacy->getNormalID().isNull() && !observed.roleImages[1]) || (!legacy->getSpecularID().isNull() && !observed.roleImages[2]))
                        return reject("material-source-legacy-blend-map-owner");
                } else if(material->getFullbright() && (!legacy || postLegacy)) {
                    if(material->getShiny() || material->getColor().mV[3]!=1.f)
                        return reject("material-source-fullbright-shiny-or-blend");
                    observed.fullbright=true;observed.legacyFullbright=true;
                    observed.legacyShiny=material->getShiny();
                    observed.alphaMask=legacy?legacy->getDiffuseAlphaMode()==LLMaterial::DIFFUSE_ALPHA_MODE_MASK:
                        face->getPoolType()==LLDrawPool::POOL_ALPHA;
                    if(legacy) {
                        if(face->getPoolType()!=LLDrawPool::POOL_MATERIALS)
                            return reject("material-source-fullbright-legacy-pool");
                        observed.legacyMaterial=legacy;observed.legacyHash=legacy->getHash();
                        observed.legacyMaterialId=material->getMaterialID().asUUID();
                        observed.legacyEnvironment=legacy->getEnvironmentIntensity();
                        if(observed.legacyHash.isNull())return reject("material-source-fullbright-legacy-hash");
                    } else if(!material->getMaterialID().asUUID().isNull() ||
                        (observed.alphaMask && !face->canRenderAsMask()) ||
                        (!observed.alphaMask && face->getPoolType()!=LLDrawPool::POOL_SIMPLE))
                        return reject("material-source-fullbright-family");
                    observed.texture=face->getTexture();observed.authoredTexture=material->getID();
                    if(!observed.texture || observed.texture->getID().isNull())
                        return reject("material-source-fullbright-diffuse-owner");
                    observed.textureId=observed.texture->getID();observed.roleImages[0]=observed.texture;
                    observed.roleIds[0]=observed.textureId;
                } else
                if(legacy) {
                    const auto alpha=legacy->getDiffuseAlphaMode();
                    if((alpha!=LLMaterial::DIFFUSE_ALPHA_MODE_NONE && alpha!=LLMaterial::DIFFUSE_ALPHA_MODE_MASK &&
                        alpha!=LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE) ||
                       face->getPoolType()!=LLDrawPool::POOL_MATERIALS || material->getColor().mV[3]!=1.f)
                        return reject("material-source-legacy-alpha-or-pool");
                    observed.legacyFullbright=material->getFullbright()!=0;
                    observed.legacyShiny=material->getShiny();
                    observed.legacyEnvironment=legacy->getEnvironmentIntensity();
                    // Stock fullbright MASK and unreflective fullbright faces
                    // are post families, even if the coarse face pool is MATERIALS.
                    if(observed.legacyFullbright && (alpha==LLMaterial::DIFFUSE_ALPHA_MODE_MASK ||
                       (!observed.legacyShiny && !observed.legacyEnvironment)))
                        return reject("material-source-legacy-fullbright-post-route");
                    observed.legacy=true;observed.legacyMaterial=legacy;observed.legacyHash=legacy->getHash();
                    observed.legacyMaterialId=material->getMaterialID().asUUID();
                    if(observed.legacyHash.isNull())return reject("material-source-legacy-hash");
                    observed.alphaMask=alpha==LLMaterial::DIFFUSE_ALPHA_MODE_MASK;
                    const bool normal=!legacy->getNormalID().isNull(),specular=!legacy->getSpecularID().isNull();
                    observed.legacyPass=(node.rigged?12u:0u)+(normal?6u:0u)+(specular?3u:0u)+
                        (observed.alphaMask?1u:alpha==LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE?2u:0u);
                    observed.roleImages={{face->getTexture(),normal?object.getTENormalMap(U8(teOffset)):nullptr,
                        specular?object.getTESpecularMap(U8(teOffset)):nullptr,nullptr}};
                    for(unsigned role=0;role<3;++role) {
                        auto* image=observed.roleImages[role];
                        if((role==0 || (role==1 && normal) || (role==2 && specular)) && (!image || image->getID().isNull()))
                            return reject("material-source-legacy-role-owner");
                        if(image)observed.roleIds[role]=image->getID();
                    }
                    observed.texture=observed.roleImages[0];observed.textureId=observed.roleIds[0];observed.authoredTexture=material->getID();
                } else
#endif
                {
                if(material->getFullbright() || material->getShiny())return reject("material-source-unsupported-simple-material");
                if(!material->getMaterialID().isNull() || material->getMaterialParams().notNull())
                    return reject("material-source-legacy-material");
                if(material->getColor().mV[3]!=1.f) return reject("material-source-simple-blend");
                if(face->getPoolType()==LLDrawPool::POOL_ALPHA) {
                    if(!face->canRenderAsMask()) return reject("material-source-simple-blend");
                    observed.alphaMask=true;
                } else if(face->getPoolType()!=LLDrawPool::POOL_SIMPLE)
                    return reject("material-source-simple-family");
                auto* texture=face->getTexture();
                if(!texture || texture->getID().isNull()) return reject("material-source-diffuse-image-owner");
                observed.texture=texture;observed.authoredTexture=material->getID();observed.textureId=texture->getID();
                }
            }
            for(std::size_t channel=0;channel<observed.color.size();++channel) {
                const F32 value=material->getColor().mV[channel];
                if(!std::isfinite(value) || value<0.f || value>1.f) return reject("mesh-attachment-invalid-color");
                observed.color[channel]=value;
            }
        }
        candidate.faceCount+=count;
    }
    if(std::none_of(candidate.faces.begin(),candidate.faces.begin()+candidate.faceCount,
        [](const auto& face){return face.pbr || face.legacy || face.fullbright || face.alphaBlend;})) return reject("material-source-requires-material-bank");
    candidate.built=true; output=candidate;
    return true;
}

inline bool firedodoImpostorMaterialAttachmentsCurrent(LLVOAvatar& avatar,
    const FiredodoImpostorMaterialAttachmentSet& observed,const char** diagnostic=nullptr)
{
    if(diagnostic) *diagnostic=nullptr;
    if(!observed.built || observed.avatar!=&avatar || observed.avatarId!=avatar.getID()) {
        if(diagnostic) *diagnostic="mesh-attachment-avatar-lifetime";
        return false;
    }
    FiredodoImpostorMaterialAttachmentSet current;
    if(!firedodoImpostorMaterialAttachmentsPolicy(avatar,current,diagnostic)) return false;
    if(sameFiredodoImpostorMaterialAttachments(observed,current)) return true;
    if(diagnostic) *diagnostic="mesh-attachment-observation-changed";
    return false;
}
