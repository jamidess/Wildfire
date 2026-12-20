// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_material_attachment_viewer_policy.h"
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
struct MaterialAttachmentSetProof
{
    static constexpr std::size_t maxDraws=64,maxTextures=32;
    struct Face {
        std::size_t observation=0,node=FiredodoImpostorMaterialAttachmentSet::maxNodes;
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
        std::size_t node=FiredodoImpostorMaterialAttachmentSet::maxNodes;
        U32 first=0,last=0,count=0,offset=0,pass=0;
        bool rigged=false,alphaMask=false,indexed=false,pbr=false,legacy=false,fullbright=false,alphaBlend=false,alphaFullbright=false;
        U32 alphaBlendSource=0,alphaBlendDestination=0;
        const LLMaterial* legacyMaterial=nullptr;
        LLUUID legacyHash;
        unsigned legacyPass=0;
        bool legacyFullbright=false;
        U8 legacyShiny=0;
        LLFetchedGLTFMaterial* renderMaterial=nullptr;
        LLUUID renderHash;
        std::array<LLViewerTexture*,4> roleImages{};
        std::array<LLUUID,4> roleIds{};
        F32 minimumAlpha=0.f;
        std::array<LLViewerTexture*,maxTextures> palette{};
        std::array<LLUUID,maxTextures> paletteIds{};
        std::size_t paletteCount=0;
        std::vector<Face> faces; // Complete, disjoint, original index order.
    };
    FiredodoImpostorMaterialAttachmentSet attachments;
    LLCullResult* source=nullptr;
    std::array<LLSpatialBridge*,FiredodoImpostorMaterialAttachmentSet::maxNodes> rootBridges{};
    std::vector<Draw> draws;
    std::array<std::vector<LLSpatialGroup*>,2> alphaGroups;
    std::array<std::vector<LLDrawInfo*>,2> alphaOrder; // Rigged, then static; actual source iteration order.
    bool built=false;

    static bool family(U32 pass,bool& rigged,bool& alphaMask,bool& pbr) {
        rigged=false;alphaMask=false;pbr=false;
        if(pass==LLRenderPass::PASS_SIMPLE) return true;
        if(pass==LLRenderPass::PASS_SIMPLE_RIGGED) {rigged=true;return true;}
        if(pass==LLRenderPass::PASS_ALPHA_MASK) {alphaMask=true;return true;}
        if(pass==LLRenderPass::PASS_ALPHA_MASK_RIGGED) {rigged=true;alphaMask=true;return true;}
        if(pass==LLRenderPass::PASS_GLTF_PBR) {pbr=true;return true;}
        if(pass==LLRenderPass::PASS_GLTF_PBR_RIGGED) {pbr=true;rigged=true;return true;}
        if(pass==LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK) {pbr=true;alphaMask=true;return true;}
        if(pass==LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED) {pbr=true;alphaMask=true;rigged=true;return true;}
        return false;
    }
    static bool legacyFamily(U32 pass,unsigned& fullPass) {
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
        const std::array<U32,12> passes{{LLRenderPass::PASS_MATERIAL,LLRenderPass::PASS_MATERIAL_ALPHA_MASK,LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
            LLRenderPass::PASS_SPECMAP,LLRenderPass::PASS_SPECMAP_MASK,LLRenderPass::PASS_SPECMAP_EMISSIVE,
            LLRenderPass::PASS_NORMMAP,LLRenderPass::PASS_NORMMAP_MASK,LLRenderPass::PASS_NORMMAP_EMISSIVE,
            LLRenderPass::PASS_NORMSPEC,LLRenderPass::PASS_NORMSPEC_MASK,LLRenderPass::PASS_NORMSPEC_EMISSIVE}};
        for(unsigned at=0;at<passes.size();++at) {
            if(pass==passes[at]){fullPass=at;return true;}
            if(pass==passes[at]+1){fullPass=at+12;return true;}
        }
#else
        (void)pass;
#endif
        fullPass=0;return false;
    }
    static bool fullbrightFamily(U32 pass,bool& rigged,bool& mask) {
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
        rigged=false;mask=false;
        if(pass==LLRenderPass::PASS_FULLBRIGHT)return true;
        if(pass==LLRenderPass::PASS_FULLBRIGHT_RIGGED){rigged=true;return true;}
        if(pass==LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK){mask=true;return true;}
        if(pass==LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED){rigged=mask=true;return true;}
#else
        (void)pass;(void)rigged;(void)mask;
#endif
        return false;
    }
    static bool alphaFamily(U32 pass,bool& rigged) {
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
        if(pass==LLRenderPass::PASS_ALPHA){rigged=false;return true;}
        if(pass==LLRenderPass::PASS_ALPHA_RIGGED){rigged=true;return true;}
        return false;
#else
        (void)pass;(void)rigged;return false;
#endif
    }
    const Draw* find(const LLDrawInfo* info) const {
        if(!info) return nullptr;
        const auto found=std::find_if(draws.begin(),draws.end(),[&](const Draw& value){return value.info==info;});
        return found==draws.end()?nullptr:&*found;
    }
    bool hasFamily(bool alphaMask) const {return familyDrawCount(alphaMask,false)!=0;}
    bool hasPbrFamily(bool alphaMask) const {return familyDrawCount(alphaMask,true)!=0;}
    bool hasLegacyFamily() const {return std::any_of(draws.begin(),draws.end(),[](const Draw& value){return value.legacy && !value.alphaBlend;});}
    bool hasFullbrightFamily() const {return std::any_of(draws.begin(),draws.end(),[](const Draw& value){return value.fullbright;});}
    bool hasAlphaFamily() const {return std::any_of(draws.begin(),draws.end(),[](const Draw& value){return value.alphaBlend;});}
    bool hasLitAlphaFamily() const {return std::any_of(draws.begin(),draws.end(),[](const Draw& value){return value.alphaBlend && (value.legacy || value.pbr);});}
    std::size_t alphaDrawCount(bool rigged) const{return alphaOrder[rigged?0:1].size();}
    std::size_t fullbrightDrawCount(bool mask,bool rigged) const {return std::size_t(std::count_if(draws.begin(),draws.end(),
        [=](const Draw& value){return value.fullbright && value.alphaMask==mask && value.rigged==rigged;}));}
    std::size_t legacyDrawCount(unsigned pass) const {return std::size_t(std::count_if(draws.begin(),draws.end(),
        [pass](const Draw& value){return value.legacy && !value.alphaBlend && value.legacyPass==pass;}));}
    std::size_t familyDrawCount(bool alphaMask,bool pbr=false) const {
        return static_cast<std::size_t>(std::count_if(draws.begin(),draws.end(),
            [alphaMask,pbr](const Draw& value){return !value.legacy && !value.fullbright && !value.alphaBlend && value.alphaMask==alphaMask && value.pbr==pbr;}));
    }
    std::size_t memberNodeCount(const Draw& draw) const {
        std::array<bool,FiredodoImpostorMaterialAttachmentSet::maxNodes> seen{};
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
    bool alphaMembership() const {
        if(!source)return false;
        std::array<bool,maxDraws> seen{};std::size_t total=0;
        for(unsigned phase=0;phase<2;++phase) {
            auto begin=phase==0?source->beginRiggedAlphaGroups():source->beginAlphaGroups();
            const auto end=phase==0?source->endRiggedAlphaGroups():source->endAlphaGroups();
            std::size_t groupAt=0,drawAt=0;
            for(auto it=begin;it!=end;++it,++groupAt) {
                auto* current=*it;
                if(!current || groupAt>=alphaGroups[phase].size() || current!=alphaGroups[phase][groupAt] || !group(current))return false;
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
                const auto found=current->mDrawMap.find(phase==0?LLRenderPass::PASS_ALPHA_RIGGED:LLRenderPass::PASS_ALPHA);
                if(found==current->mDrawMap.end() || found->second.empty())return false;
                for(const auto& item:found->second) {
                    auto* info=item.get();const auto* draw=find(info);
                    if(!draw || !draw->alphaBlend || draw->rigged!=(phase==0) || draw->group!=current ||
                       drawAt>=alphaOrder[phase].size() || alphaOrder[phase][drawAt++]!=info)return false;
                    const auto ordinal=static_cast<std::size_t>(draw-draws.data());if(seen[ordinal])return false;
                    seen[ordinal]=true;++total;
                }
#endif
            }
            if(groupAt!=alphaGroups[phase].size() || drawAt!=alphaOrder[phase].size())return false;
        }
        return total==std::size_t(std::count_if(draws.begin(),draws.end(),[](const Draw& draw){return draw.alphaBlend;}));
    }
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
                if(draw.indexed && ((!draw.fullbright && !draw.alphaBlend) || at%3==2)) {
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
        if(!info || !frozen.buffer || (!frozen.pbr && (!frozen.texture || frozen.textureId.isNull())) ||
            ((frozen.pbr || frozen.legacy) && info->mTextureList.size()>1) ||
            info->mVertexBuffer.get()!=frozen.buffer || info->mTexture.get()!=frozen.texture ||
            (frozen.texture && frozen.texture->getID()!=frozen.textureId) || info->mModelMatrix!=frozen.model ||
            info->mTextureMatrix!=frozen.animation || info->mStart!=frozen.first || info->mEnd!=frozen.last ||
            info->mCount!=frozen.count || info->mOffset!=frozen.offset ||
            info->mAvatar.get()!=frozen.avatar || info->mSkinInfo.get()!=frozen.skin ||
            (frozen.rigged?(!frozen.skin || frozen.avatar!=attachments.avatar || frozen.skin->mHash!=frozen.skinHash):
                (frozen.avatar || frozen.skin || frozen.skinHash)) ||
            (!frozen.pbr && !frozen.legacy && ((info->mTextureList.size()>1)!=frozen.indexed ||
                frozen.paletteCount!=(frozen.indexed?info->mTextureList.size():0u)))) return false;
        bool rigged=false,masked=false,pbr=false;
        unsigned legacyPass=0;bool legacy=legacyFamily(frozen.pass,legacyPass);
        if(legacy){rigged=legacyPass>=12;masked=legacyPass%3==1;}
        const bool alpha=alphaFamily(frozen.pass,rigged);
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
        if(alpha){pbr=info->mGLTFMaterial.notNull();legacy=!pbr && info->mMaterial.notNull();legacyPass=legacy?info->mShaderMask:0u;}
#endif
        const bool fullbright=!legacy && !alpha && fullbrightFamily(frozen.pass,rigged,masked);
        if((!legacy && !fullbright && !alpha && !family(frozen.pass,rigged,masked,pbr)) || legacy!=frozen.legacy || fullbright!=frozen.fullbright || alpha!=frozen.alphaBlend ||
           rigged!=frozen.rigged || masked!=frozen.alphaMask || pbr!=frozen.pbr) return false;
        if(pbr) {
            if(!frozen.renderMaterial || frozen.renderHash.isNull() || frozen.indexed || frozen.paletteCount ||
               info->mGLTFMaterial.get()!=frozen.renderMaterial || info->mMaterialID!=frozen.renderHash ||
               frozen.renderMaterial->getHash()!=frozen.renderHash ||
               firedodoImpostorMaterialRoleImages(*frozen.renderMaterial,frozen.texture)!=frozen.roleImages ||
               frozen.renderMaterial->mAlphaMode!=(alpha?LLGLTFMaterial::ALPHA_MODE_BLEND:masked?LLGLTFMaterial::ALPHA_MODE_MASK:LLGLTFMaterial::ALPHA_MODE_OPAQUE)) return false;
            for(std::size_t role=0;role<4;++role)
                if(!frozen.roleImages[role] || frozen.roleImages[role]->getID()!=frozen.roleIds[role]) return false;
        }
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
        else if(alpha) {
            if(legacy) {
                if(!frozen.legacyMaterial || frozen.legacyHash.isNull() || info->mMaterial.get()!=frozen.legacyMaterial ||
                   info->mMaterialID!=frozen.legacyHash || frozen.legacyMaterial->getHash()!=frozen.legacyHash ||
                   info->mShaderMask!=frozen.legacyPass || (info->mShaderMask&3u)!=1u || (info->mShaderMask>=16)!=rigged ||
                   info->mDiffuseAlphaMode!=frozen.legacyMaterial->getDiffuseAlphaMode() ||
                   info->mFullbright!=frozen.legacyFullbright || info->mShiny!=frozen.legacyShiny ||
                   info->mGLTFMaterial.notNull() || frozen.indexed || frozen.paletteCount ||
                   ((info->mShaderMask&8u) && info->mNormalMap.get()!=frozen.roleImages[1]) ||
                   ((info->mShaderMask&4u) && info->mSpecularMap.get()!=frozen.roleImages[2]))return false;
                for(unsigned role=0;role<3;++role)if(frozen.roleImages[role] && frozen.roleImages[role]->getID()!=frozen.roleIds[role])return false;
            } else if(info->mMaterial.notNull() || info->mGLTFMaterial.notNull() || !info->mMaterialID.isNull() ||
               info->mNormalMap.notNull() || info->mSpecularMap.notNull() || info->mShiny || info->mFullbright!=frozen.alphaFullbright)return false;
        }
        else if(fullbright) {
            if(!info->mFullbright || info->mHasGlow || info->mBump || info->mShiny || info->mGLTFMaterial.notNull() ||
               info->mMaterial.get()!=frozen.legacyMaterial || info->mMaterialID!=frozen.legacyHash ||
               (frozen.legacyMaterial && (frozen.legacyMaterial->getHash()!=frozen.legacyHash ||
                info->mDiffuseAlphaMode!=frozen.legacyMaterial->getDiffuseAlphaMode())))return false;
        }
        else if(legacy) {
            if(!frozen.legacyMaterial || frozen.legacyHash.isNull() || legacyPass!=frozen.legacyPass || frozen.indexed || frozen.paletteCount ||
               info->mMaterial.get()!=frozen.legacyMaterial || info->mMaterialID!=frozen.legacyHash ||
               frozen.legacyMaterial->getHash()!=frozen.legacyHash || info->mGLTFMaterial.notNull() ||
               info->mFullbright!=frozen.legacyFullbright || info->mShiny!=frozen.legacyShiny ||
               (masked && frozen.legacyFullbright) || info->mHasGlow || info->mBump ||
               info->mDiffuseAlphaMode!=(masked?LLMaterial::DIFFUSE_ALPHA_MODE_MASK:
                   legacyPass%3==2?LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE:LLMaterial::DIFFUSE_ALPHA_MODE_NONE) ||
               ((legacyPass%12)>=6 && (info->mNormalMap.get()!=frozen.roleImages[1] || !frozen.roleImages[1])) ||
               ((legacyPass%6)>=3 && (info->mSpecularMap.get()!=frozen.roleImages[2] || !frozen.roleImages[2])))return false;
            for(unsigned role=0;role<3;++role)if(frozen.roleImages[role] && frozen.roleImages[role]->getID()!=frozen.roleIds[role])return false;
        }
#endif
        else if(info->mMaterial.notNull() || info->mGLTFMaterial.notNull() || !info->mMaterialID.isNull() ||
            info->mNormalMap.notNull() || info->mSpecularMap.notNull() || info->mFullbright ||
            info->mHasGlow || info->mBump || info->mShiny) return false;
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
        if(alpha && (info->mHasGlow || info->mBump || info->mBlendFuncSrc!=frozen.alphaBlendSource ||
           info->mBlendFuncDst!=frozen.alphaBlendDestination || frozen.buffer->hasDataType(LLVertexBuffer::TYPE_EMISSIVE)))return false;
#endif
        if(frozen.alphaMask && !frozen.pbr && (!std::isfinite(frozen.minimumAlpha) || frozen.minimumAlpha<0.f || frozen.minimumAlpha>1.f ||
            std::memcmp(&info->mAlphaMaskCutoff,&frozen.minimumAlpha,sizeof(F32))!=0)) return false;
        for(std::size_t at=0;at<frozen.paletteCount;++at)
            if(!frozen.palette[at] || frozen.paletteIds[at].isNull() ||
                info->mTextureList[at].get()!=frozen.palette[at] || frozen.palette[at]->getID()!=frozen.paletteIds[at]) return false;
        for(const auto& owned:frozen.faces) {
            if(owned.observation>=attachments.faceCount || owned.node>=attachments.nodeCount) return false;
            const auto& face=attachments.faces[owned.observation];
            const auto& node=attachments.nodes[owned.node];
            if(face.node!=owned.node || node.rigged!=frozen.rigged || face.alphaMask!=frozen.alphaMask || face.pbr!=frozen.pbr || face.legacy!=frozen.legacy || face.fullbright!=frozen.fullbright ||
                face.alphaBlend!=frozen.alphaBlend || face.alphaFullbright!=frozen.alphaFullbright || !face.face ||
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
            if(frozen.pbr && (face.renderHash!=frozen.renderHash || face.roleImages!=frozen.roleImages ||
                face.roleIds!=frozen.roleIds || !face.renderMaterial || face.renderMaterial->getHash()!=face.renderHash)) return false;
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
            if(frozen.fullbright && (face.legacyMaterial!=frozen.legacyMaterial || face.legacyHash!=frozen.legacyHash ||
               !face.legacyFullbright || face.legacyShiny))return false;
            if(frozen.legacy && (face.legacyHash!=frozen.legacyHash || face.legacyPass!=frozen.legacyPass ||
               face.legacyFullbright!=frozen.legacyFullbright || face.legacyShiny!=frozen.legacyShiny ||
               face.roleImages!=frozen.roleImages || face.roleIds!=frozen.roleIds || !face.legacyMaterial ||
               face.legacyMaterial->getHash()!=face.legacyHash))return false;
#endif
        }
        return indexOwnership(frozen);
    }

public:
    bool owner(LLVOAvatar& avatar) const {
        if(!built || !firedodoImpostorMaterialAttachmentsCurrent(avatar,attachments) || !drawMapMembership() || !alphaMembership()) return false;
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
            firedodoImpostorMaterialAttachmentsCurrent(*attachments.avatar,attachments) &&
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
    bool build(LLVOAvatar& avatar,const FiredodoImpostorMaterialAttachmentSet& observed,
        LLCullResult& result,const char** diagnostic=nullptr) {
        *this={};if(diagnostic) *diagnostic=nullptr;
        const auto reject=[&](const char* reason) {if(diagnostic) *diagnostic=reason;return false;};
        if(!firedodoImpostorMaterialAttachmentsCurrent(avatar,observed,diagnostic)) return false;
        MaterialAttachmentSetProof candidate;candidate.attachments=observed;candidate.source=&result;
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
                bool rigged=false,masked=false,pbr=false;
                unsigned legacyPass=0;bool legacy=legacyFamily(pass,legacyPass);
                if(legacy){rigged=legacyPass>=12;masked=legacyPass%3==1;}
                const bool alpha=alphaFamily(pass,rigged);
                const bool fullbright=!legacy && !alpha && fullbrightFamily(pass,rigged,masked);
                if(!legacy && !fullbright && !alpha && !family(pass,rigged,masked,pbr)) return reject("mesh-source-unsupported-physical-family");
                auto* info=*it;
                if(!info || candidate.find(info) || candidate.draws.size()==maxDraws)
                    return reject("mesh-source-physical-draw-census");
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
                if(alpha){pbr=info->mGLTFMaterial.notNull();legacy=!pbr && info->mMaterial.notNull();legacyPass=legacy?info->mShaderMask:0u;}
#endif
                Draw draw;draw.info=info;draw.buffer=info->mVertexBuffer.get();draw.texture=info->mTexture.get();
                if(!draw.buffer || (!pbr && (!draw.texture || draw.texture->getID().isNull()))) return reject("mesh-source-physical-resource-missing");
                draw.textureId=draw.texture?draw.texture->getID():LLUUID();draw.model=info->mModelMatrix;draw.animation=info->mTextureMatrix;
                draw.avatar=info->mAvatar.get();draw.skin=info->mSkinInfo.get();
                draw.skinHash=draw.skin?draw.skin->mHash:0;
                draw.first=info->mStart;draw.last=info->mEnd;draw.count=info->mCount;draw.offset=info->mOffset;
                draw.pass=pass;draw.rigged=rigged;draw.alphaMask=masked;draw.pbr=pbr;draw.legacy=legacy;draw.legacyPass=legacyPass;draw.fullbright=fullbright;
                draw.alphaBlend=alpha;draw.alphaFullbright=alpha && !pbr && !legacy && info->mFullbright;
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
                if(alpha){draw.alphaBlendSource=info->mBlendFuncSrc;draw.alphaBlendDestination=info->mBlendFuncDst;}
#endif
                if(pbr) {
                    draw.renderMaterial=info->mGLTFMaterial.get();draw.renderHash=info->mMaterialID;
                    if(!draw.renderMaterial || draw.renderHash.isNull() || draw.renderMaterial->getHash()!=draw.renderHash)
                        return reject("material-source-physical-pbr-owner");
                    draw.roleImages=firedodoImpostorMaterialRoleImages(*draw.renderMaterial,draw.texture);
                    for(std::size_t role=0;role<4;++role) {
                        if(!draw.roleImages[role]) return reject("material-source-physical-pbr-role");
                        draw.roleIds[role]=draw.roleImages[role]->getID();
                    }
                }
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
                if(fullbright) {
                    draw.legacyMaterial=info->mMaterial.get();draw.legacyHash=info->mMaterialID;
                    if(draw.legacyMaterial?(draw.legacyHash.isNull() || draw.legacyMaterial->getHash()!=draw.legacyHash):!draw.legacyHash.isNull())
                        return reject("material-source-fullbright-material-owner");
                }
                if(legacy) {
                    draw.legacyMaterial=info->mMaterial.get();draw.legacyHash=info->mMaterialID;
                    draw.legacyFullbright=info->mFullbright;draw.legacyShiny=info->mShiny;
                    if(!draw.legacyMaterial || draw.legacyHash.isNull() || draw.legacyMaterial->getHash()!=draw.legacyHash)
                        return reject("material-source-physical-legacy-owner");
                    draw.roleImages={{draw.texture,(alpha?(legacyPass&8u)!=0:(legacyPass%12)>=6)?info->mNormalMap.get():nullptr,
                        (alpha?(legacyPass&4u)!=0:(legacyPass%6)>=3)?info->mSpecularMap.get():nullptr,nullptr}};
                    for(unsigned role=0;role<3;++role)if(draw.roleImages[role])draw.roleIds[role]=draw.roleImages[role]->getID();
                }
#endif
                draw.minimumAlpha=masked?info->mAlphaMaskCutoff:0.f;
                // Stock pushBatch binds mTexture for both zero and one list
                // entries. The single list slot is not a sampled palette and
                // must not authorize a different bound diffuse image.
                draw.indexed=!pbr && !legacy && info->mTextureList.size()>1;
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
            if(selected->rigged!=observed.nodes[face.node].rigged || selected->alphaMask!=face.alphaMask || selected->pbr!=face.pbr || selected->legacy!=face.legacy || selected->fullbright!=face.fullbright ||
               selected->alphaBlend!=face.alphaBlend || selected->alphaFullbright!=face.alphaFullbright)
                return reject("mesh-source-physical-face-family");
            auto* group=observed.nodes[face.node].drawable->getSpatialGroup();
            if(!group || (selected->group && selected->group!=group)) return reject("mesh-source-cross-node-group");
            selected->group=group;
            const U32 selector=actual->getTextureIndex();
            if(selected->indexed?(selector>=selected->paletteCount || selected->palette[selector]!=face.texture):
                selected->texture!=face.texture) return reject("mesh-source-physical-image-ownership");
            if(selected->pbr && (face.renderHash!=selected->renderHash || face.roleImages!=selected->roleImages ||
                face.roleIds!=selected->roleIds)) return reject("material-source-physical-pbr-role-ownership");
            if(selected->legacy && (face.legacyHash!=selected->legacyHash || face.legacyPass!=selected->legacyPass ||
                face.legacyFullbright!=selected->legacyFullbright || face.legacyShiny!=selected->legacyShiny ||
                face.roleImages!=selected->roleImages || face.roleIds!=selected->roleIds))return reject("material-source-physical-legacy-role-ownership");
            if(selected->fullbright && (face.legacyMaterial!=selected->legacyMaterial || face.legacyHash!=selected->legacyHash ||
               !face.legacyFullbright || face.legacyShiny))return reject("material-source-physical-fullbright-owner");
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
        for(unsigned phase=0;phase<2;++phase) {
            auto begin=phase==0?result.beginRiggedAlphaGroups():result.beginAlphaGroups();
            const auto end=phase==0?result.endRiggedAlphaGroups():result.endAlphaGroups();
            for(auto it=begin;it!=end;++it) {
                auto* group=*it;if(!group || std::find(candidate.alphaGroups[phase].begin(),candidate.alphaGroups[phase].end(),group)!=candidate.alphaGroups[phase].end())
                    return reject("material-source-alpha-group-duplicate-or-null");
                candidate.alphaGroups[phase].push_back(group);
#ifdef FIREDODO_IMPOSTOR_MATERIAL_HAS_LEGACY_TYPES
                const auto found=group->mDrawMap.find(phase==0?LLRenderPass::PASS_ALPHA_RIGGED:LLRenderPass::PASS_ALPHA);
                if(found==group->mDrawMap.end() || found->second.empty())return reject("material-source-alpha-group-without-physical-draws");
                for(const auto& item:found->second)candidate.alphaOrder[phase].push_back(item.get());
#endif
            }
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
        if(!alphaMembership() || result.hasOcclusionGroups()) return reject("mesh-source-cull-alpha-or-occlusion");
        for(auto it=result.beginVisibleGroups();it!=result.endVisibleGroups();++it)
            if(!group(*it)) return reject("mesh-source-cull-visible-group");
        for(auto it=result.beginDrawableGroups();it!=result.endDrawableGroups();++it)
            if(!group(*it)) return reject("mesh-source-cull-drawable-group");
        std::array<LLSpatialBridge*,FiredodoImpostorMaterialAttachmentSet::maxNodes> bridges{};
        std::size_t bridgeCount=0;
        for(auto it=result.beginVisibleBridge();it!=result.endVisibleBridge();++it) {
            if(!ownsBridge(*it) || bridgeCount==attachments.rootCount ||
                std::find(bridges.begin(),bridges.begin()+bridgeCount,*it)!=bridges.begin()+bridgeCount)
                return reject("mesh-source-cull-bridge-census");
            bridges[bridgeCount++]=*it;
        }
        if(bridgeCount!=attachments.rootCount) return reject("mesh-source-cull-root-bridge-missing");
        std::array<LLDrawable*,FiredodoImpostorMaterialAttachmentSet::maxNodes> visible{};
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
