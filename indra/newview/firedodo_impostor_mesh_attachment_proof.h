// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_mesh_attachment_viewer_policy.h"
#include "llspatialpartition.h"
#include "llmodel.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace firedodo_impostor_viewer_detail
{
// One source generation owns this proof synchronously. No borrowed face, VBO,
// draw-info, group or cull-result address may escape into an async native job.
// Geometry/images/matrices are copied separately at the actual draw boundary.
struct MeshAttachmentSetProof
{
    static constexpr std::size_t maxDraws=64,maxTextures=32;
    struct Face {
        std::size_t observation=0,node=FiredodoImpostorMeshAttachmentSet::maxNodes;
        U32 first=0,vertices=0,offset=0,indices=0,selector=0;
        std::uint64_t skinHash=0;
    };
    struct Draw {
        LLDrawInfo* info=nullptr;
        LLVertexBuffer* buffer=nullptr;
        LLSpatialGroup* group=nullptr;
        LLViewerTexture* texture=nullptr;
        LLUUID textureId;
        const LLMatrix4* model=nullptr;
        const LLMatrix4* animation=nullptr;
        LLVOAvatar* avatar=nullptr;
        const LLMeshSkinInfo* skin=nullptr;
        std::uint64_t skinHash=0;
        // Compatibility representative: the first face in physical index
        // order. Every face carries its own exact node; never infer sole
        // ownership or another child transform from this representative.
        std::size_t node=FiredodoImpostorMeshAttachmentSet::maxNodes;
        U32 first=0,last=0,count=0,offset=0,pass=0;
        bool rigged=false,alphaMask=false,indexed=false;
        F32 minimumAlpha=0.f;
        std::array<LLViewerTexture*,maxTextures> palette{};
        std::array<LLUUID,maxTextures> paletteIds{};
        std::size_t paletteCount=0;
        std::vector<Face> faces; // Complete, disjoint, original index order.
    };
    FiredodoImpostorMeshAttachmentSet attachments;
    LLCullResult* source=nullptr;
    std::array<LLSpatialBridge*,FiredodoImpostorMeshAttachmentSet::maxNodes> rootBridges{};
    std::vector<Draw> draws;
    bool built=false;

    static bool family(U32 pass,bool& rigged,bool& alphaMask) {
        rigged=false;alphaMask=false;
        if(pass==LLRenderPass::PASS_SIMPLE) return true;
        if(pass==LLRenderPass::PASS_SIMPLE_RIGGED) {rigged=true;return true;}
        if(pass==LLRenderPass::PASS_ALPHA_MASK) {alphaMask=true;return true;}
        if(pass==LLRenderPass::PASS_ALPHA_MASK_RIGGED) {rigged=true;alphaMask=true;return true;}
        return false;
    }
    const Draw* find(const LLDrawInfo* info) const {
        if(!info) return nullptr;
        const auto found=std::find_if(draws.begin(),draws.end(),[&](const Draw& value){return value.info==info;});
        return found==draws.end()?nullptr:&*found;
    }
    bool hasFamily(bool alphaMask) const {return familyDrawCount(alphaMask)!=0;}
    bool requiresFamily(bool alphaMask) const {return hasFamily(alphaMask);}
    std::size_t familyDrawCount(bool alphaMask) const {
        return static_cast<std::size_t>(std::count_if(draws.begin(),draws.end(),
            [alphaMask](const Draw& value){return value.alphaMask==alphaMask;}));
    }
    std::size_t familyDrawCount(bool alphaMask,bool rigged) const {
        return static_cast<std::size_t>(std::count_if(draws.begin(),draws.end(),
            [alphaMask,rigged](const Draw& value){return value.alphaMask==alphaMask&&value.rigged==rigged;}));
    }
    std::size_t memberNodeCount(const Draw& draw) const {
        std::array<bool,FiredodoImpostorMeshAttachmentSet::maxNodes> seen{};
        std::size_t count=0;
        for(const auto& face:draw.faces) {
            if(face.node>=attachments.nodeCount) return 0;
            if(!seen[face.node]) {seen[face.node]=true;++count;}
        }
        return count;
    }
    bool ownsDrawable(const LLDrawable* drawable) const {
        if(!drawable || !built) return false;
        std::size_t count=0;
        for(std::size_t at=0;at<attachments.nodeCount;++at) if(attachments.nodes[at].drawable==drawable) ++count;
        return count==1;
    }
    bool ownsBridge(const LLSpatialBridge* bridge) const {
        if(!bridge || !built) return false;
        return std::count(rootBridges.begin(),rootBridges.end(),bridge)==1;
    }
    LLViewerObject* rootForDraw(const LLDrawInfo* info) const {
        const auto* draw=find(info);
        return draw&&draw->node<attachments.nodeCount?attachments.nodes[draw->node].root:nullptr;
    }
    LLViewerObject* nodeForDraw(const LLDrawInfo* info) const {
        const auto* draw=find(info);
        return draw&&draw->node<attachments.nodeCount?attachments.nodes[draw->node].object:nullptr;
    }

private:
    bool drawMapMembership() const {
        if(!source || draws.size()>maxDraws) return false;
        std::array<bool,maxDraws> seen{};std::size_t count=0;
        for(U32 pass=0;pass<LLRenderPass::NUM_RENDER_TYPES;++pass)
            for(auto it=source->beginRenderMap(pass);it!=source->endRenderMap(pass);++it) {
                // Establish current retained membership before dereferencing a
                // frozen address that may have been replaced or removed.
                const auto* frozen=find(*it);
                if(!frozen || frozen->pass!=pass) return false;
                const auto ordinal=static_cast<std::size_t>(frozen-draws.data());
                if(seen[ordinal]) return false;
                seen[ordinal]=true;++count;
            }
        return count==draws.size();
    }
    bool groupContains(const Draw& draw) const {
        if(draw.node>=attachments.nodeCount || !draw.group || draw.group->isDead() || draw.faces.empty()) return false;
        for(const auto& face:draw.faces)
            if(face.node>=attachments.nodeCount || attachments.nodes[face.node].drawable->getSpatialGroup()!=draw.group)
                return false;
        std::size_t count=0;
        for(const auto& pass:draw.group->mDrawMap) for(const auto& current:pass.second)
            if(current.get()==draw.info) {
                if(pass.first!=draw.pass) return false;
                ++count;
            }
        return count==1;
    }
    bool indexOwnership(const Draw& draw) const {
        const auto* buffer=draw.buffer;
        if(!buffer || draw.last<draw.first || !draw.count || draw.count%3 || draw.faces.empty() ||
            buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=sizeof(U16) ||
            !buffer->getMappedIndices() || draw.first>=buffer->getNumVerts() || draw.last>=buffer->getNumVerts() ||
            draw.offset>buffer->getNumIndices() || draw.count>buffer->getNumIndices()-draw.offset ||
            (std::uint64_t(draw.offset)+draw.count)*sizeof(U16)>buffer->getIndicesSize()) return false;
        if(draw.indexed && (!buffer->hasDataType(LLVertexBuffer::TYPE_VERTEX) ||
            !buffer->hasDataType(LLVertexBuffer::TYPE_TEXTURE_INDEX) ||
            LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]!=4*sizeof(float) ||
            buffer->getOffset(LLVertexBuffer::TYPE_TEXTURE_INDEX)!=buffer->getOffset(LLVertexBuffer::TYPE_VERTEX)+3*sizeof(float) ||
            !buffer->getMappedData() || std::uint64_t(buffer->getOffset(LLVertexBuffer::TYPE_VERTEX))+
                (std::uint64_t(draw.last)+1)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]>buffer->getSize())) return false;
        std::uint64_t next=draw.offset;
        for(const auto& face:draw.faces) {
            if(!face.indices || face.indices%3 || !face.vertices || face.offset!=next ||
                face.first<draw.first || next+face.indices>std::uint64_t(draw.offset)+draw.count ||
                std::uint64_t(face.first)+face.vertices>std::uint64_t(draw.last)+1 ||
                (draw.indexed && face.selector>=draw.paletteCount)) return false;
            for(U32 at=0;at<face.indices;++at) {
                U16 element=0;
                std::memcpy(&element,buffer->getMappedIndices()+(std::size_t(face.offset)+at)*sizeof(U16),sizeof(element));
                if(element<face.first || std::uint64_t(element)>=std::uint64_t(face.first)+face.vertices ||
                    element<draw.first || element>draw.last) return false;
                if(draw.indexed) {
                    U32 selector=0;
                    const auto position=std::size_t(buffer->getOffset(LLVertexBuffer::TYPE_VERTEX))+
                        std::size_t(element)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX];
                    std::memcpy(&selector,buffer->getMappedData()+position+3*sizeof(float),sizeof(selector));
                    if(selector!=face.selector) return false;
                }
            }
            next+=face.indices;
        }
        return next==std::uint64_t(draw.offset)+draw.count;
    }
    bool physicalMatches(const Draw& frozen) const {
        if(frozen.node>=attachments.nodeCount || frozen.faces.empty() || frozen.node!=frozen.faces.front().node ||
            !groupContains(frozen)) return false;
        const auto* info=frozen.info;
        if(!info || !frozen.buffer || !frozen.texture || frozen.textureId.isNull() ||
            info->mVertexBuffer.get()!=frozen.buffer || info->mTexture.get()!=frozen.texture ||
            frozen.texture->getID()!=frozen.textureId || info->mModelMatrix!=frozen.model ||
            info->mTextureMatrix!=frozen.animation || info->mStart!=frozen.first || info->mEnd!=frozen.last ||
            info->mCount!=frozen.count || info->mOffset!=frozen.offset ||
            info->mAvatar.get()!=frozen.avatar || info->mSkinInfo.get()!=frozen.skin ||
            (frozen.rigged?(!frozen.skin || frozen.avatar!=attachments.avatar || frozen.skin->mHash!=frozen.skinHash):
                (frozen.avatar || frozen.skin || frozen.skinHash)) ||
            info->mMaterial.notNull() || info->mGLTFMaterial.notNull() || !info->mMaterialID.isNull() ||
            info->mNormalMap.notNull() || info->mSpecularMap.notNull() || info->mFullbright ||
            info->mHasGlow || info->mBump || info->mShiny ||
            (info->mTextureList.size()>1)!=frozen.indexed ||
            frozen.paletteCount!=(frozen.indexed?info->mTextureList.size():0u)) return false;
        bool rigged=false,masked=false;
        if(!family(frozen.pass,rigged,masked) || rigged!=frozen.rigged || masked!=frozen.alphaMask) return false;
        if(frozen.alphaMask && (!std::isfinite(frozen.minimumAlpha) || frozen.minimumAlpha<0.f || frozen.minimumAlpha>1.f ||
            std::memcmp(&info->mAlphaMaskCutoff,&frozen.minimumAlpha,sizeof(F32))!=0)) return false;
        for(std::size_t at=0;at<frozen.paletteCount;++at)
            if(!frozen.palette[at] || frozen.paletteIds[at].isNull() ||
                info->mTextureList[at].get()!=frozen.palette[at] || frozen.palette[at]->getID()!=frozen.paletteIds[at]) return false;
        for(const auto& owned:frozen.faces) {
            if(owned.observation>=attachments.faceCount || owned.node>=attachments.nodeCount) return false;
            const auto& face=attachments.faces[owned.observation];
            const auto& node=attachments.nodes[owned.node];
            if(face.node!=owned.node || node.rigged!=frozen.rigged || face.alphaMask!=frozen.alphaMask || !face.face ||
                (frozen.rigged?(!node.skin || node.skin->mHash!=owned.skinHash || owned.skinHash!=frozen.skinHash ||
                    face.face->mAvatar!=attachments.avatar || face.face->mSkinInfo.get()!=node.skin):
                    (node.skin || owned.skinHash || face.face->mAvatar || face.face->mSkinInfo.notNull())) ||
                face.face->getVertexBuffer()!=frozen.buffer ||
                face.face->isState(LLFace::RIGGED)!=frozen.rigged ||
                face.face->getGeomIndex()!=owned.first || face.face->getGeomCount()!=owned.vertices ||
                face.face->getIndicesStart()<0 || static_cast<U32>(face.face->getIndicesStart())!=owned.offset ||
                face.face->getIndicesCount()!=owned.indices || face.face->getTextureIndex()!=owned.selector ||
                (frozen.indexed?(owned.selector>=frozen.paletteCount ||
                    frozen.palette[owned.selector]!=face.texture || frozen.paletteIds[owned.selector]!=face.textureId):
                    frozen.texture!=face.texture)) return false;
        }
        return indexOwnership(frozen);
    }

public:
    bool owner(LLVOAvatar& avatar) const {
        if(!built || !firedodoImpostorMeshAttachmentsCurrent(avatar,attachments) || !drawMapMembership()) return false;
        for(std::size_t at=0;at<attachments.nodeCount;++at) {
            const auto& node=attachments.nodes[at];
            if(node.object!=node.root) continue;
            auto* bridge=node.drawable->getSpatialBridge();
            if(!bridge || bridge!=rootBridges[at] || bridge->isDead() || bridge->mDrawable!=node.drawable) return false;
        }
        for(const auto& draw:draws) if(!physicalMatches(draw)) return false;
        return true;
    }
    bool current(LLVOAvatar& avatar) const {return owner(avatar);}
    bool matches(const Draw& draw) const {
        const auto* owned=find(draw.info);
        return built && owned==&draw && attachments.avatar &&
            firedodoImpostorMeshAttachmentsCurrent(*attachments.avatar,attachments) &&
            drawMapMembership() && physicalMatches(draw);
    }
    bool group(LLSpatialGroup* group) const {
        if(!built || !group || group->isDead() || !group->getSpatialPartition()) return false;
        auto* bridge=group->getSpatialPartition()->asBridge();
        if(bridge && !ownsBridge(bridge)) return false;
        for(const auto& childBridge:group->mBridgeList) if(!ownsBridge(childBridge.get())) return false;
        for(auto it=group->getDataBegin();it!=group->getDataEnd();++it) {
            if(!*it) return false;
            // Octree entries expose their base data type, not an LLDrawable.
            // Compare it to certified drawable identities by implicit upcast;
            // never downcast or dereference an unowned entry as a drawable.
            const auto* entry=(*it)->getDrawable();
            std::size_t owned=0;
            for(std::size_t at=0;at<attachments.nodeCount;++at)
                if(entry==attachments.nodes[at].drawable) ++owned;
            if(owned!=1) return false;
        }
        std::array<bool,maxDraws> seen{};
        for(const auto& pass:group->mDrawMap) for(const auto& item:pass.second) {
            const auto* draw=find(item.get());
            if(!draw || draw->group!=group || draw->pass!=pass.first) return false;
            const auto ordinal=static_cast<std::size_t>(draw-draws.data());
            if(seen[ordinal]) return false;
            seen[ordinal]=true;
        }
        for(std::size_t at=0;at<draws.size();++at) if(draws[at].group==group && !seen[at]) return false;
        return true;
    }
    bool build(LLVOAvatar& avatar,const FiredodoImpostorMeshAttachmentSet& observed,
        LLCullResult& result,const char** diagnostic=nullptr) {
        *this={};if(diagnostic) *diagnostic=nullptr;
        const auto reject=[&](const char* reason) {if(diagnostic) *diagnostic=reason;return false;};
        if(!firedodoImpostorMeshAttachmentsCurrent(avatar,observed,diagnostic)) return false;
        MeshAttachmentSetProof candidate;candidate.attachments=observed;candidate.source=&result;
        candidate.draws.reserve(maxDraws);
        for(std::size_t at=0;at<observed.nodeCount;++at) if(observed.nodes[at].object==observed.nodes[at].root) {
            auto* bridge=observed.nodes[at].drawable->getSpatialBridge();
            if(!bridge || bridge->isDead() || bridge->mDrawable!=observed.nodes[at].drawable ||
                std::find(candidate.rootBridges.begin(),candidate.rootBridges.end(),bridge)!=candidate.rootBridges.end())
                return reject("mesh-source-root-bridge-ownership");
            candidate.rootBridges[at]=bridge;
        }
        for(U32 pass=0;pass<LLRenderPass::NUM_RENDER_TYPES;++pass)
            for(auto it=result.beginRenderMap(pass);it!=result.endRenderMap(pass);++it) {
                bool rigged=false,masked=false;
                if(!family(pass,rigged,masked)) return reject("mesh-source-unsupported-physical-family");
                auto* info=*it;
                if(!info || candidate.find(info) || candidate.draws.size()==maxDraws)
                    return reject("mesh-source-physical-draw-census");
                Draw draw;draw.info=info;draw.buffer=info->mVertexBuffer.get();draw.texture=info->mTexture.get();
                if(!draw.buffer || !draw.texture || draw.texture->getID().isNull()) return reject("mesh-source-physical-resource-missing");
                draw.textureId=draw.texture->getID();draw.model=info->mModelMatrix;draw.animation=info->mTextureMatrix;
                draw.avatar=info->mAvatar.get();draw.skin=info->mSkinInfo.get();
                draw.skinHash=draw.skin?draw.skin->mHash:0;
                draw.first=info->mStart;draw.last=info->mEnd;draw.count=info->mCount;draw.offset=info->mOffset;
                draw.pass=pass;draw.rigged=rigged;draw.alphaMask=masked;
                draw.minimumAlpha=masked?info->mAlphaMaskCutoff:0.f;
                // Stock pushBatch binds mTexture for both zero and one list
                // entries. The single list slot is not a sampled palette and
                // must not authorize a different bound diffuse image.
                draw.indexed=info->mTextureList.size()>1;
                draw.paletteCount=draw.indexed?info->mTextureList.size():0u;
                if(draw.paletteCount>maxTextures) return reject("mesh-source-physical-palette-budget");
                for(std::size_t slot=0;slot<draw.paletteCount;++slot) {
                    auto* texture=info->mTextureList[slot].get();
                    if(!texture || texture->getID().isNull()) return reject("mesh-source-physical-palette-image");
                    draw.palette[slot]=texture;draw.paletteIds[slot]=texture->getID();
                }
                candidate.draws.push_back(std::move(draw));
            }
        for(std::size_t at=0;at<observed.faceCount;++at) {
            const auto& face=observed.faces[at];auto* actual=face.face;
            if(!actual || !actual->getGeomCount() || !actual->getIndicesCount() || actual->getIndicesStart()<0)
                return reject("mesh-source-face-range-missing");
            Draw* selected=nullptr;
            for(auto& draw:candidate.draws) if(draw.buffer==actual->getVertexBuffer() &&
                static_cast<U32>(actual->getIndicesStart())>=draw.offset &&
                std::uint64_t(actual->getIndicesStart())+actual->getIndicesCount()<=std::uint64_t(draw.offset)+draw.count &&
                actual->getGeomIndex()>=draw.first &&
                std::uint64_t(actual->getGeomIndex())+actual->getGeomCount()<=std::uint64_t(draw.last)+1) {
                if(selected) return reject("mesh-source-ambiguous-face-range");
                selected=&draw;
            }
            if(!selected) return reject("mesh-source-unrepresented-face");
            if(selected->rigged!=observed.nodes[face.node].rigged || selected->alphaMask!=face.alphaMask)
                return reject("mesh-source-physical-face-family");
            auto* group=observed.nodes[face.node].drawable->getSpatialGroup();
            if(!group || (selected->group && selected->group!=group)) return reject("mesh-source-cross-node-group");
            selected->group=group;
            const U32 selector=actual->getTextureIndex();
            if(selected->indexed?(selector>=selected->paletteCount || selected->palette[selector]!=face.texture):
                selected->texture!=face.texture) return reject("mesh-source-physical-image-ownership");
            const auto* skin=observed.nodes[face.node].skin;
            selected->faces.push_back({at,face.node,actual->getGeomIndex(),actual->getGeomCount(),
                static_cast<U32>(actual->getIndicesStart()),actual->getIndicesCount(),selector,skin?skin->mHash:0});
        }
        for(auto& draw:candidate.draws) {
            if(draw.faces.empty()) return reject("mesh-source-unowned-physical-draw");
            std::sort(draw.faces.begin(),draw.faces.end(),[](const Face& a,const Face& b){return a.offset<b.offset;});
            draw.node=draw.faces.front().node;
            if(!candidate.physicalMatches(draw)) return reject("mesh-source-physical-range-or-skin-proof");
        }
        candidate.built=true;
        if(!candidate.owner(avatar)) return reject("mesh-source-observation-changed-during-bind");
        *this=std::move(candidate);return true;
    }
    template<class Pools>
    bool isolated(LLCullResult& result,LLVOAvatar& avatar,const Pools& pools,
        bool customGltfDispatchEmpty,const char** diagnostic=nullptr) const {
        if(diagnostic) *diagnostic=nullptr;
        const auto reject=[&](const char* reason) {if(diagnostic) *diagnostic=reason;return false;};
        if(&result!=source || !customGltfDispatchEmpty || !owner(avatar)) return reject("mesh-source-cull-owner-or-custom-dispatch");
        if(result.beginAlphaGroups()!=result.endAlphaGroups() || result.beginRiggedAlphaGroups()!=result.endRiggedAlphaGroups() ||
            result.hasOcclusionGroups()) return reject("mesh-source-cull-alpha-or-occlusion");
        for(auto it=result.beginVisibleGroups();it!=result.endVisibleGroups();++it)
            if(!group(*it)) return reject("mesh-source-cull-visible-group");
        for(auto it=result.beginDrawableGroups();it!=result.endDrawableGroups();++it)
            if(!group(*it)) return reject("mesh-source-cull-drawable-group");
        std::array<LLSpatialBridge*,FiredodoImpostorMeshAttachmentSet::maxNodes> bridges{};
        std::size_t bridgeCount=0;
        for(auto it=result.beginVisibleBridge();it!=result.endVisibleBridge();++it) {
            if(!ownsBridge(*it) || bridgeCount==attachments.rootCount ||
                std::find(bridges.begin(),bridges.begin()+bridgeCount,*it)!=bridges.begin()+bridgeCount)
                return reject("mesh-source-cull-bridge-census");
            bridges[bridgeCount++]=*it;
        }
        if(bridgeCount!=attachments.rootCount) return reject("mesh-source-cull-root-bridge-missing");
        std::array<LLDrawable*,FiredodoImpostorMeshAttachmentSet::maxNodes> visible{};
        std::size_t visibleCount=0,avatarCount=0;
        for(auto it=result.beginVisibleList();it!=result.endVisibleList();++it) {
            if(*it==avatar.mDrawable.get()) {if(++avatarCount!=1) return reject("mesh-source-cull-avatar-duplicate");continue;}
            if(!ownsDrawable(*it) || visibleCount==visible.size() ||
                std::find(visible.begin(),visible.begin()+visibleCount,*it)!=visible.begin()+visibleCount)
                return reject("mesh-source-cull-foreign-or-duplicate-drawable");
            visible[visibleCount++]=*it;
        }
        if(avatarCount!=1) return reject("mesh-source-cull-avatar-missing");
        bool bodyPool=false;
        for(auto* pool:pools) {
            if(!pool) return reject("mesh-source-cull-null-pool");
            if(!pool->isFacePool()) continue;
            auto* facePool=dynamic_cast<LLFacePool*>(pool);
            if(!facePool) return reject("mesh-source-cull-face-pool-kind");
            if(facePool->mDrawFace.empty()) continue;
            if(pool->getType()!=LLDrawPool::POOL_AVATAR || pool->getSkipRenderFlag())
                return reject("mesh-source-cull-unsupported-face-pool");
            for(const auto* face:facePool->mDrawFace)
                if(!face || face->getViewerObject()!=&avatar) return reject("mesh-source-cull-other-avatar-face");
            bodyPool=true;
        }
        return bodyPool || !draws.empty() || reject("mesh-source-cull-empty-source");
    }
};
}
