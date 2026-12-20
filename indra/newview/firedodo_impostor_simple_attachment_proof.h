// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_simple_attachment_viewer_policy.h"
#include "llspatialpartition.h"
#include "llviewertexture.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>
namespace firedodo_impostor_viewer_detail
{
// Certify the complete static root from its actual faces, not an alpha-only drawinfo
// owner hint. Exact nonoverlapping index intervals exclude a foreign face that
// happened to share the same VBO/material batch. These are borrowed observations
// valid only during this synchronous stock source render.
struct SimpleAttachmentProof
{
    struct Face {
        LLFace* face=nullptr;
        U32 first=0,vertices=0,offset=0,indices=0;
        S32 teOffset=-1;
        LLViewerTexture* texture=nullptr;
        LLUUID textureId;
        U32 selector=0;
    };
    struct Draw {
        LLDrawInfo* info=nullptr;
        LLVertexBuffer* buffer=nullptr;
        LLViewerTexture* texture=nullptr;
        const LLMatrix4* model=nullptr;
        const LLMatrix4* animation=nullptr;
        U32 first=0,last=0,count=0,offset=0;
        bool alphaMask=false;
        F32 minimumAlpha=0.f;
        bool indexed=false;
        std::array<LLViewerTexture*,2> palette{};
        std::array<LLUUID,2> paletteIds{};
        std::vector<Face> faces;
    };
    LLViewerObject* root=nullptr;
    LLUUID id;
    LLDrawable* drawable=nullptr;
    LLSpatialBridge* bridge=nullptr;
    LLSpatialGroup* spatialGroup=nullptr;
    bool alphaMask=false;
    bool indexedAllowed=false;
    bool otherIndexedAllowed=false;
    bool explicitSelfPerFacePrims=false;
    bool explicitOtherPerFacePrims=false;
    bool explicitOtherMaskPerFacePrims=false;
    std::array<LLUUID,8> faceTextures{};
    // Only the aggregate may certify a part of an exact two-root OTHER set.
    // A direct singular proof never acquires this context from live membership.
    FiredodoImpostorSimpleAttachmentRoots otherPerFaceRootSet;
    std::vector<Draw> draws;

    bool indexedRoleCurrent(LLVOAvatar& avatar) const {
        return indexedAllowed!=otherIndexedAllowed &&
            (indexedAllowed?avatar.isSelf():!avatar.isSelf()&&avatar.isImpostor());
    }

    bool indexedRootCurrent() const {
        auto* avatar=root?root->getAvatar():nullptr;
        LLViewerObject* selected=nullptr;
        if(!avatar||!indexedRoleCurrent(*avatar)||!root->isMesh()||draws.size()!=1||
           !firedodoImpostorSimpleAttachmentPolicy(*avatar,selected)||selected!=root||
           !spatialGroup||spatialGroup->isDead()) return false;
        std::size_t count=0;
        for(const auto& pass:spatialGroup->mDrawMap) for(const auto& info:pass.second) {
            if(pass.first!=(alphaMask?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE)) return false;
            if(info.get()!=draws[0].info) return false;
            ++count;
        }
        return count==1;
    }

    bool ownerRoot(LLVOAvatar& avatar) const {
        if((indexedAllowed&&otherIndexedAllowed) || (explicitSelfPerFacePrims && !avatar.isSelf()) ||
           ((explicitOtherPerFacePrims || explicitOtherMaskPerFacePrims) &&
            ((explicitOtherPerFacePrims && explicitOtherMaskPerFacePrims) || explicitSelfPerFacePrims ||
             indexedAllowed || otherIndexedAllowed || !root || avatar.isSelf() || !avatar.isImpostor()))) return false;
        if(otherPerFaceRootSet.count) {
            FiredodoImpostorSimpleAttachmentRoots current;
            if(!explicitOtherPerFacePrims || explicitOtherMaskPerFacePrims || otherPerFaceRootSet.count!=2 ||
               !firedodoImpostorSimpleAttachmentsPolicy(avatar,current,nullptr,false,false,false,true) ||
               !sameFiredodoImpostorSimpleAttachmentRoots(current,otherPerFaceRootSet) ||
               std::count(current.roots.begin(),current.roots.begin()+current.count,root)!=1) return false;
        } else if(explicitOtherPerFacePrims || explicitOtherMaskPerFacePrims) {
            LLViewerObject* current=nullptr;
            if(!firedodoImpostorSimpleAttachmentPolicy(avatar,current,nullptr,false,explicitOtherPerFacePrims,explicitOtherMaskPerFacePrims) || current!=root) return false;
        }
        bool currentMask=false;
        std::array<LLUUID,8> currentTextures{};
        return !root || (firedodoImpostorSimpleAttachmentRootPolicy(avatar,root,nullptr,nullptr,&currentMask,&currentTextures,
             explicitSelfPerFacePrims,explicitOtherPerFacePrims,explicitOtherMaskPerFacePrims) &&
             currentMask==alphaMask && currentTextures==faceTextures &&
             root->getID()==id && root->mDrawable.get()==drawable && drawable &&
             drawable->getSpatialBridge()==bridge && bridge && !bridge->isDead() && bridge->mDrawable==drawable &&
             (!spatialGroup || drawable->getSpatialGroup()==spatialGroup) &&
             (std::none_of(draws.begin(),draws.end(),[](const Draw& draw){return draw.indexed;})||indexedRootCurrent()));
    }
    bool owner(LLVOAvatar& avatar) const {
        LLViewerObject* current=nullptr;
        return firedodoImpostorSimpleAttachmentPolicy(avatar,current,nullptr,explicitSelfPerFacePrims,
            explicitOtherPerFacePrims,explicitOtherMaskPerFacePrims) && current==root && ownerRoot(avatar);
    }
    // The physical range remains one complete LLDrawInfo. Re-read the original
    // integer selector words on every proof use, including the later main pass.
    // Each whole triangle belongs to exactly one of the certified face ranges.
    bool indexedOwnership(const Draw& draw) const {
        const auto* buffer=draw.buffer;
        if(!draw.indexed||!buffer||draw.last<draw.first||!draw.count||draw.count%3||
           buffer->getIndicesType()!=GL_UNSIGNED_SHORT||buffer->getIndicesStride()!=sizeof(U16)||
           !buffer->hasDataType(LLVertexBuffer::TYPE_VERTEX)||!buffer->hasDataType(LLVertexBuffer::TYPE_TEXTURE_INDEX)||
           LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]!=4*sizeof(float)||
           buffer->getOffset(LLVertexBuffer::TYPE_TEXTURE_INDEX)!=buffer->getOffset(LLVertexBuffer::TYPE_VERTEX)+3*sizeof(float)||
           !buffer->getMappedData()||!buffer->getMappedIndices()||draw.first>=buffer->getNumVerts()||
           draw.last>=buffer->getNumVerts()||draw.offset>buffer->getNumIndices()||draw.count>buffer->getNumIndices()-draw.offset||
           (std::uint64_t(draw.offset)+draw.count)*sizeof(U16)>buffer->getIndicesSize()||
           std::uint64_t(buffer->getOffset(LLVertexBuffer::TYPE_VERTEX))+
                (std::uint64_t(draw.last)+1)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]>buffer->getSize()) return false;
        std::array<bool,2> used{}; std::uint64_t next=draw.offset;
        for(const auto& face:draw.faces) {
            if(!face.indices||face.indices%3||face.offset!=next||face.selector>=2||!face.vertices||face.first<draw.first||
               next+face.indices>std::uint64_t(draw.offset)+draw.count||
               std::uint64_t(face.first)+face.vertices>std::uint64_t(draw.last)+1) return false;
            for(U32 at=0;at<face.indices;++at) {
                U16 element=0; U32 selector=2;
                std::memcpy(&element,buffer->getMappedIndices()+(std::size_t(face.offset)+at)*sizeof(U16),sizeof(element));
                if(element<face.first||std::uint64_t(element)>=std::uint64_t(face.first)+face.vertices||
                   element<draw.first||element>draw.last) return false;
                const auto position=std::size_t(buffer->getOffset(LLVertexBuffer::TYPE_VERTEX))+
                    std::size_t(element)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX];
                std::memcpy(&selector,buffer->getMappedData()+position+3*sizeof(float),sizeof(selector));
                if(selector!=face.selector) return false;
            }
            used[face.selector]=true; next+=face.indices;
        }
        return next==std::uint64_t(draw.offset)+draw.count&&used[0]&&used[1];
    }
    bool matches(const Draw& frozen) const {
        const auto* info=frozen.info;
        if(explicitSelfPerFacePrims && (!root || !root->getAvatar() || !root->getAvatar()->isSelf())) return false;
        if((explicitOtherPerFacePrims || explicitOtherMaskPerFacePrims) &&
           ((explicitOtherPerFacePrims && explicitOtherMaskPerFacePrims) || explicitSelfPerFacePrims || !root || !root->getAvatar() ||
           root->getAvatar()->isSelf() || !root->getAvatar()->isImpostor() || frozen.indexed ||
           !ownerRoot(*root->getAvatar()))) return false;
        if((indexedAllowed&&otherIndexedAllowed)||!info || !frozen.buffer || frozen.buffer->getIndicesType()!=GL_UNSIGNED_SHORT ||
           frozen.buffer->getIndicesStride()!=sizeof(U16) ||
           info->mVertexBuffer.get()!=frozen.buffer || info->mTexture.get()!=frozen.texture ||
           info->mModelMatrix!=frozen.model || info->mTextureMatrix!=frozen.animation ||
           info->mStart!=frozen.first || info->mEnd!=frozen.last || info->mCount!=frozen.count || info->mOffset!=frozen.offset ||
           info->mAvatar.notNull() || info->mSkinInfo.notNull() ||
           info->mMaterial.notNull() || info->mGLTFMaterial.notNull() || info->mNormalMap.notNull() ||
           info->mSpecularMap.notNull() || info->mFullbright || info->mHasGlow || info->mBump || info->mShiny ||
           frozen.alphaMask!=alphaMask ||
           (alphaMask && !firedodoImpostorAlphaMaskCutoffMatches(info->mAlphaMaskCutoff,frozen.minimumAlpha))) return false;
        if(frozen.indexed) {
            if(!indexedRootCurrent()||info->mTextureList.size()!=2||!frozen.palette[0]||!frozen.palette[1]||
               frozen.palette[0]==frozen.palette[1]||frozen.paletteIds[0].isNull()||frozen.paletteIds[1].isNull()||
               frozen.paletteIds[0]==frozen.paletteIds[1]||
               (frozen.texture!=frozen.palette[0]&&frozen.texture!=frozen.palette[1])) return false;
            for(std::size_t slot=0;slot<2;++slot)
                if(info->mTextureList[slot].get()!=frozen.palette[slot]||frozen.palette[slot]->getID()!=frozen.paletteIds[slot]) return false;
        } else if(info->mTextureList.size()>1||
            (!info->mTextureList.empty()&&info->mTextureList[0].get()!=frozen.texture)||
            frozen.palette!=std::array<LLViewerTexture*,2>{}||frozen.paletteIds!=std::array<LLUUID,2>{}) return false;
        for(const auto& face:frozen.faces) {
            bool currentMask=false;
            const auto* material=face.teOffset>=0 && root && face.teOffset<root->getNumTEs()?
                root->getTE(static_cast<U8>(face.teOffset)):nullptr;
            if(!face.face || face.face->getViewerObject()!=root ||
               !material || face.textureId.isNull() || material->getID()!=face.textureId ||
               face.face->getTEOffset()!=face.teOffset || !face.texture ||
               (frozen.indexed?(face.selector>=2||face.texture!=frozen.palette[face.selector]||
                    face.textureId!=frozen.paletteIds[face.selector]):face.texture!=frozen.texture) ||
               face.face->getTexture()!=face.texture || face.texture->getID()!=face.textureId ||
               face.face->getVertexBuffer()!=frozen.buffer ||
               !firedodoImpostorOrdinaryAttachmentFaceFamily(face.face,currentMask) || currentMask!=alphaMask ||
               face.face->getGeomIndex()!=face.first || face.face->getGeomCount()!=face.vertices ||
               face.face->getIndicesStart()<0 || static_cast<U32>(face.face->getIndicesStart())!=face.offset ||
               face.face->getIndicesCount()!=face.indices || face.face->getTextureIndex()!=face.selector ||
               (!frozen.indexed&&face.selector!=0)) return false;
        }
        return !frozen.indexed||indexedOwnership(frozen);
    }
    bool build(LLVOAvatar& avatar,bool allowIndexed=false,bool allowOtherIndexed=false,bool allowExplicitSelfPerFacePrims=false,
        bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false) {
        LLViewerObject* selected=nullptr;
        *this={};
        if(allowIndexed&&allowOtherIndexed) return false;
        if(!firedodoImpostorSimpleAttachmentPolicy(avatar,selected,nullptr,allowExplicitSelfPerFacePrims,
            allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims)) return false;
        return buildRoot(avatar,selected,allowIndexed,allowOtherIndexed,allowExplicitSelfPerFacePrims,allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims);
    }
    // The aggregate supplies membership in a separately frozen complete set.
    // Keep build()/owner() above strict for the singular explicit-self gate.
    bool buildRoot(LLVOAvatar& avatar,LLViewerObject* selectedRoot,bool allowIndexed=false,bool allowOtherIndexed=false,
        bool allowExplicitSelfPerFacePrims=false,bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false,
        const FiredodoImpostorSimpleAttachmentRoots* frozenOtherSet=nullptr) {
        *this={};
        if((allowIndexed&&allowOtherIndexed) || (allowExplicitSelfPerFacePrims && (!avatar.isSelf() || allowOtherIndexed))) return false;
        if((allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) &&
           ((allowExplicitOtherPerFacePrims && allowExplicitOtherMaskPerFacePrims) || allowExplicitSelfPerFacePrims ||
           avatar.isSelf() || !avatar.isImpostor() || allowIndexed || allowOtherIndexed)) return false;
        if(frozenOtherSet) {
            FiredodoImpostorSimpleAttachmentRoots current;
            if(!allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims || frozenOtherSet->count!=2 ||
               !firedodoImpostorSimpleAttachmentsPolicy(avatar,current,nullptr,false,false,false,true) ||
               !sameFiredodoImpostorSimpleAttachmentRoots(current,*frozenOtherSet) ||
               std::count(current.roots.begin(),current.roots.begin()+current.count,selectedRoot)!=1) return false;
            otherPerFaceRootSet=*frozenOtherSet;
        } else if(allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) {
            LLViewerObject* current=nullptr;
            if(!firedodoImpostorSimpleAttachmentPolicy(avatar,current,nullptr,false,allowExplicitOtherPerFacePrims,allowExplicitOtherMaskPerFacePrims) || current!=selectedRoot) return false;
        }
        root=selectedRoot; indexedAllowed=allowIndexed; otherIndexedAllowed=allowOtherIndexed;
        explicitSelfPerFacePrims=allowExplicitSelfPerFacePrims;
        explicitOtherPerFacePrims=allowExplicitOtherPerFacePrims;
        explicitOtherMaskPerFacePrims=allowExplicitOtherMaskPerFacePrims;
        if(!root) return true;
        if(!firedodoImpostorSimpleAttachmentRootPolicy(avatar,root,nullptr,nullptr,&alphaMask,&faceTextures,
            explicitSelfPerFacePrims,explicitOtherPerFacePrims,explicitOtherMaskPerFacePrims)) return false;
        id=root->getID(); drawable=root->mDrawable.get(); bridge=drawable?drawable->getSpatialBridge():nullptr;
        if(!ownerRoot(avatar) || drawable->getNumFaces()<=0 || drawable->getNumFaces()>8 ||
           drawable->getNumFaces()!=root->getNumTEs()) return false;
        spatialGroup=drawable->getSpatialGroup();
        if(!spatialGroup || spatialGroup->isDead() || !spatialGroup->getSpatialPartition() ||
           spatialGroup->getSpatialPartition()->asBridge()!=bridge || !spatialGroup->mBridgeList.empty()) return false;
        for(auto it=spatialGroup->getDataBegin();it!=spatialGroup->getDataEnd();++it)
            if(!*it || (*it)->getDrawable()!=drawable) return false;
        for(const auto& pass:spatialGroup->mDrawMap) {
            if(pass.first!=(alphaMask?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE) && !pass.second.empty()) return false;
            for(const auto& candidate:pass.second) {
                auto* info=candidate.get();
                if(!info || draws.size()>=8 || find(info)) return false;
                Draw value; value.info=info; value.buffer=info->mVertexBuffer.get(); value.texture=info->mTexture.get();
                value.model=info->mModelMatrix; value.animation=info->mTextureMatrix;
                value.first=info->mStart; value.last=info->mEnd; value.count=info->mCount; value.offset=info->mOffset;
                value.alphaMask=alphaMask; value.minimumAlpha=alphaMask?info->mAlphaMaskCutoff:0.f;
                value.indexed=info->mTextureList.size()>1;
                if(value.indexed) {
                    if(!indexedRoleCurrent(avatar)||!root->isMesh()||info->mTextureList.size()!=2) return false;
                    for(std::size_t slot=0;slot<2;++slot) {
                        value.palette[slot]=info->mTextureList[slot].get();
                        if(!value.palette[slot]) return false;
                        value.paletteIds[slot]=value.palette[slot]->getID();
                    }
                }
                draws.push_back(std::move(value));
            }
        }
        std::array<bool,8> seenTE{};
        for(S32 index=0;index<drawable->getNumFaces();++index) {
            auto* face=drawable->getFace(index);
            if(!face || !face->getGeomCount() || !face->getIndicesCount() || face->getIndicesStart()<0)
                return false;
            const auto teOffset=face->getTEOffset();
            if(teOffset<0 || teOffset>=root->getNumTEs() || seenTE[static_cast<std::size_t>(teOffset)] ||
               !face->getTexture() || face->getTexture()->getID()!=faceTextures[static_cast<std::size_t>(teOffset)]) return false;
            seenTE[static_cast<std::size_t>(teOffset)]=true;
            // registerFace updates mDrawInfo only on the first face of a
            // merged batch. Certify the complete actual interval instead.
            Draw* selected=nullptr;
            for(auto& value:draws) if(value.buffer==face->getVertexBuffer() &&
               static_cast<U32>(face->getIndicesStart())>=value.offset &&
               std::uint64_t(face->getIndicesStart())+face->getIndicesCount()<=std::uint64_t(value.offset)+value.count &&
               face->getGeomIndex()>=value.first &&
               std::uint64_t(face->getGeomIndex())+face->getGeomCount()<=std::uint64_t(value.last)+1) {
                if(selected) return false;
                selected=&value;
            }
            if(!selected) return false;
            const auto selector=static_cast<U32>(face->getTextureIndex());
            if(selected->indexed?(selector>=2||selected->palette[selector]!=face->getTexture()):
                (selector!=0||selected->texture!=face->getTexture())) return false;
            selected->faces.push_back({face,face->getGeomIndex(),face->getGeomCount(),
                static_cast<U32>(face->getIndicesStart()),face->getIndicesCount(),teOffset,face->getTexture(),
                faceTextures[static_cast<std::size_t>(teOffset)],selector});
        }
        for(auto& draw:draws) {
            if(!draw.buffer || !draw.texture || draw.faces.empty() || draw.last<draw.first || !draw.count || draw.count%3) return false;
            std::sort(draw.faces.begin(),draw.faces.end(),[](const Face& a,const Face& b){return a.offset<b.offset;});
            std::uint64_t next=draw.offset;
            for(const auto& face:draw.faces) {
                if(face.offset!=next || face.first<draw.first ||
                   std::uint64_t(face.first)+face.vertices>std::uint64_t(draw.last)+1) return false;
                next+=face.indices;
            }
            if(next!=std::uint64_t(draw.offset)+draw.count) return false;
            if(!matches(draw)) return false;
        }
        return !draws.empty()&&ownerRoot(avatar);
    }
    const Draw* find(const LLDrawInfo* info) const {
        const auto found=std::find_if(draws.begin(),draws.end(),[&](const Draw& value){return value.info==info;});
        return found==draws.end()?nullptr:&*found;
    }
    bool group(LLSpatialGroup* group) const {
        if((explicitOtherPerFacePrims || explicitOtherMaskPerFacePrims) && (!root || !root->getAvatar() || !ownerRoot(*root->getAvatar()))) return false;
        if(!root || !group || group->isDead() || !group->getSpatialPartition() ||
           group->getSpatialPartition()->asBridge()!=bridge || !group->mBridgeList.empty() ||
           draws.empty() || draws.size()>8) return false;
        for(auto it=group->getDataBegin();it!=group->getDataEnd();++it)
            if(!*it || (*it)->getDrawable()!=drawable) return false;
        // The bridge already checks complete current pool membership before
        // using borrowed ranges. Keep this standalone group proof complete too.
        std::array<bool,8> seen{};std::size_t count=0;
        for(const auto& pass:group->mDrawMap) {
            if(pass.first!=(alphaMask?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE) && !pass.second.empty()) return false;
            for(const auto& info:pass.second) {
                // Compare current LLPointer membership with saved addresses only.
                // Never dereference a removed or replaced borrowed LLDrawInfo.
                const auto* frozen=find(info.get());
                if(!frozen) return false;
                const auto ordinal=static_cast<std::size_t>(frozen-draws.data());
                if(seen[ordinal]) return false;
                seen[ordinal]=true;++count;
            }
        }
        return count==draws.size();
    }
};

// The source whitelist is the union of independently owned roots. This flat
// list is only an expected membership census: the observer still appends each
// draw in the actual physical pool order, never this canonical root order.
struct SimpleAttachmentSetProof
{
    using Draw=SimpleAttachmentProof::Draw;
    FiredodoImpostorSimpleAttachmentRoots roots;
    std::array<SimpleAttachmentProof,2> proofs;
    std::vector<Draw> draws;
    bool otherMixedMeshRoots=false;
    bool explicitSelfMixedMeshRoots=false;
    bool indexedAllowed=false;
    bool otherIndexedAllowed=false;
    bool explicitSelfPerFacePrims=false;
    bool explicitOtherPerFacePrims=false;
    bool explicitOtherMaskPerFacePrims=false;

    bool build(LLVOAvatar& avatar,bool allowOtherMixedMeshRoots=false,bool allowExplicitSelfMixedMeshRoots=false,
        bool allowIndexed=false,bool allowOtherIndexed=false,bool allowExplicitSelfPerFacePrims=false,
        bool allowExplicitOtherPerFacePrims=false,bool allowExplicitOtherMaskPerFacePrims=false) {
        *this={};
        if((allowIndexed&&allowOtherIndexed) ||
           (allowExplicitSelfPerFacePrims && (!avatar.isSelf() || allowOtherMixedMeshRoots || allowOtherIndexed))) return false;
        if((allowExplicitOtherPerFacePrims || allowExplicitOtherMaskPerFacePrims) &&
           ((allowExplicitOtherPerFacePrims && allowExplicitOtherMaskPerFacePrims) || allowExplicitSelfPerFacePrims || avatar.isSelf() ||
           !avatar.isImpostor() || allowOtherMixedMeshRoots || allowExplicitSelfMixedMeshRoots || allowIndexed || allowOtherIndexed)) return false;
        otherMixedMeshRoots=allowOtherMixedMeshRoots;
        explicitSelfMixedMeshRoots=allowExplicitSelfMixedMeshRoots;
        indexedAllowed=allowIndexed;
        otherIndexedAllowed=allowOtherIndexed;
        explicitSelfPerFacePrims=allowExplicitSelfPerFacePrims;
        explicitOtherPerFacePrims=allowExplicitOtherPerFacePrims;
        explicitOtherMaskPerFacePrims=allowExplicitOtherMaskPerFacePrims;
        if(!firedodoImpostorSimpleAttachmentsPolicy(avatar,roots,nullptr,otherMixedMeshRoots,explicitSelfMixedMeshRoots,
            explicitSelfPerFacePrims,explicitOtherPerFacePrims,explicitOtherMaskPerFacePrims)) return false;
        for(std::size_t at=0;at<roots.count;++at) {
            auto& proof=proofs[at];
            if(!proof.buildRoot(avatar,roots.roots[at],indexedAllowed,otherIndexedAllowed,explicitSelfPerFacePrims,explicitOtherPerFacePrims,explicitOtherMaskPerFacePrims,
                explicitOtherPerFacePrims && roots.count==2?&roots:nullptr) ||
               proof.draws.empty() || proof.alphaMask!=roots.alphaMask[at]) return false;
            for(std::size_t prior=0;prior<at;++prior)
                if(proof.drawable==proofs[prior].drawable || proof.bridge==proofs[prior].bridge ||
                   proof.spatialGroup==proofs[prior].spatialGroup) return false;
            for(const auto& draw:proof.draws) {
                if(draws.size()>=8 || find(draw.info)) return false;
                draws.push_back(draw);
            }
        }
        return owner(avatar);
    }
    bool owner(LLVOAvatar& avatar) const {
        if((indexedAllowed&&otherIndexedAllowed) || (explicitSelfPerFacePrims && !avatar.isSelf()) ||
           ((explicitOtherPerFacePrims || explicitOtherMaskPerFacePrims) &&
            ((explicitOtherPerFacePrims && explicitOtherMaskPerFacePrims) || explicitSelfPerFacePrims || indexedAllowed || otherIndexedAllowed ||
            otherMixedMeshRoots || explicitSelfMixedMeshRoots || avatar.isSelf() || !avatar.isImpostor()))) return false;
        FiredodoImpostorSimpleAttachmentRoots current;
        if(!firedodoImpostorSimpleAttachmentsPolicy(avatar,current,nullptr,otherMixedMeshRoots,explicitSelfMixedMeshRoots,
            explicitSelfPerFacePrims,explicitOtherPerFacePrims,explicitOtherMaskPerFacePrims) ||
           !sameFiredodoImpostorSimpleAttachmentRoots(current,roots)) return false;
        for(std::size_t at=0;at<roots.count;++at)
            if(proofs[at].root!=roots.roots[at] || proofs[at].indexedAllowed!=indexedAllowed ||
               proofs[at].otherIndexedAllowed!=otherIndexedAllowed || proofs[at].explicitSelfPerFacePrims!=explicitSelfPerFacePrims ||
               proofs[at].explicitOtherPerFacePrims!=explicitOtherPerFacePrims ||
               proofs[at].explicitOtherMaskPerFacePrims!=explicitOtherMaskPerFacePrims ||
               !proofs[at].ownerRoot(avatar)) return false;
        return true;
    }
    bool requiresFamily(bool alphaMask) const {
        return roots.hasFamily(alphaMask);
    }
    std::size_t familyDrawCount(bool alphaMask) const {
        return static_cast<std::size_t>(std::count_if(draws.begin(),draws.end(),
            [alphaMask](const Draw& draw){return draw.alphaMask==alphaMask;}));
    }
    const Draw* find(const LLDrawInfo* info) const {
        const auto found=std::find_if(draws.begin(),draws.end(),[&](const Draw& value){return value.info==info;});
        return found==draws.end()?nullptr:&*found;
    }
    LLViewerObject* rootForDraw(const LLDrawInfo* info) const {
        LLViewerObject* result=nullptr;
        for(std::size_t at=0;at<roots.count;++at) if(proofs[at].find(info)) {
            if(result) return nullptr;
            result=roots.roots[at];
        }
        return result;
    }
    bool matches(const Draw& draw) const {
        if(indexedAllowed&&otherIndexedAllowed) return false;
        const auto* root=rootForDraw(draw.info);
        if(!root || !find(draw.info)) return false;
        for(std::size_t at=0;at<roots.count;++at)
            if(roots.roots[at]==root) return proofs[at].indexedAllowed==indexedAllowed &&
                proofs[at].otherIndexedAllowed==otherIndexedAllowed && proofs[at].explicitSelfPerFacePrims==explicitSelfPerFacePrims &&
                proofs[at].explicitOtherPerFacePrims==explicitOtherPerFacePrims &&
                proofs[at].explicitOtherMaskPerFacePrims==explicitOtherMaskPerFacePrims &&
                proofs[at].matches(draw);
        return false;
    }
    bool group(LLSpatialGroup* group) const {
        std::size_t owned=0;
        for(std::size_t at=0;at<roots.count;++at)
            if(proofs[at].explicitSelfPerFacePrims==explicitSelfPerFacePrims &&
               proofs[at].explicitOtherPerFacePrims==explicitOtherPerFacePrims &&
                proofs[at].explicitOtherMaskPerFacePrims==explicitOtherMaskPerFacePrims && proofs[at].group(group)) ++owned;
        return owned==1;
    }
    bool ownsBridge(const LLSpatialBridge* bridge) const {
        std::size_t owned=0;
        for(std::size_t at=0;at<roots.count;++at) if(proofs[at].bridge==bridge) ++owned;
        return bridge && owned==1;
    }
    bool ownsDrawable(const LLDrawable* drawable) const {
        std::size_t owned=0;
        for(std::size_t at=0;at<roots.count;++at) if(proofs[at].drawable==drawable) ++owned;
        return drawable && owned==1;
    }
};

}
