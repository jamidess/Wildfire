// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include "firedodo_native_simple.h"
#include <array>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct ImpostorIndexedAttachmentFace
{
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0,textureSlot=0;
};
struct ImpostorIndexedAttachmentRun
{
    // Offsets refer to the original physical index stream, never a regrouped
    // texture bucket. Native firstIndex is this same cumulative triangle prefix.
    std::uint32_t firstIndex=0,indexCount=0,textureSlot=0;
};
struct ImpostorIndexedAttachmentBatchInput
{
    Id resource=0,revision=0;
    const GrassVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    const std::uint32_t* selectors=nullptr;
    const ImpostorIndexedAttachmentFace* faces=nullptr;
    std::size_t faceCount=0;
    std::array<const SkyTextureSnapshot*,2> palette{};
    std::array<float,16> textureMatrix{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    bool alphaMask=false;
    float alphaCutoff=0.f;
};

// A single physical indexed mesh draw, privately owned by value. There is no
// borrowed alias and no caller-authored native-run table. Every validation
// derives the contiguous runs again from the retained original index stream.
class ImpostorIndexedAttachmentBatch
{
    bool mEnabled=false,mAlphaMask=false;
    Id mResource=0,mRevision=0;
    float mCutoff=0.f;
    std::vector<GrassVertex> mVertices;
    std::vector<std::uint32_t> mIndices,mSelectors;
    std::vector<ImpostorIndexedAttachmentFace> mFaces;
    std::array<SkyTextureSnapshot,2> mPalette;
    std::vector<ImpostorIndexedAttachmentRun> mRuns;
    GrassDrawMatrices mPose;
    AvatarDrawState mState;
    std::array<float,16> mTextureMatrix{};

    template<class T> static bool bits(const T& a,const T& b) {
        return std::memcmp(&a,&b,sizeof(T))==0;
    }
    static bool vertexEqual(const GrassVertex& a,const GrassVertex& b) {
        return bits(a.position,b.position)&&bits(a.normal,b.normal)&&bits(a.uv,b.uv)&&
            a.color==b.color&&bits(a.weights,b.weights);
    }
    static bool textureEqual(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b) {
        if(a.resource!=b.resource||a.revision!=b.revision||a.role!=b.role||a.format!=b.format||
           a.u!=b.u||a.v!=b.v||a.filter!=b.filter||a.lastMip!=b.lastMip||a.mips.size()!=b.mips.size()) return false;
        for(std::size_t at=0;at<a.mips.size();++at)
            if(a.mips[at].width!=b.mips[at].width||a.mips[at].height!=b.mips[at].height||a.mips[at].bytes!=b.mips[at].bytes) return false;
        return true;
    }
    static bool poseEqual(const GrassDrawMatrices& a,const GrassDrawMatrices& b) {
        return a.skin.joints.empty()&&b.skin.joints.empty()&&bits(a.modelViewProjection,b.modelViewProjection)&&
            bits(a.modelView,b.modelView)&&bits(a.normalTransform,b.normalTransform);
    }
    static bool stateEqual(const AvatarDrawState& a,const AvatarDrawState& b) {
        return a.depthTest==b.depthTest&&a.depthWrite==b.depthWrite&&a.cullEnabled==b.cullEnabled&&
            a.blendEnabled==b.blendEnabled&&a.scope==b.scope&&a.transparentBody==b.transparentBody&&
            a.blends==b.blends&&bits(a.blendConstant,b.blendConstant)&&a.depthFunction==b.depthFunction&&
            a.cullFace==b.cullFace&&a.frontFace==b.frontFace&&a.colorWriteMasks==b.colorWriteMasks&&
            a.textureSwizzle==b.textureSwizzle&&bits(a.minimumAlpha,b.minimumAlpha);
    }
    bool derive(std::vector<SimpleTextureBatch>& batches) const {
        batches.clear();
        if(!mEnabled||!mResource||!mRevision||mVertices.empty()||mVertices.size()>GrassSnapshot::maxVertices||
           mIndices.empty()||mIndices.size()>GrassSnapshot::maxIndices||mIndices.size()%3||
           mSelectors.size()!=mVertices.size()||mFaces.empty()||mFaces.size()>8||
           !mPose.valid()||!mPose.skin.joints.empty()||!mState.valid()||
           mState.scope!=AvatarDrawScope::ImpostorGeneration||mState.transparentBody||
           !mState.depthTest||!mState.depthWrite||mState.depthFunction!=0x0203||mState.blendEnabled||
           !std::isfinite(mCutoff)||mCutoff<0.f||mCutoff>1.f||!bits(mCutoff,mState.minimumAlpha)||
           (!mAlphaMask&&(mCutoff!=0.f||std::signbit(mCutoff)))) return false;
        for(unsigned plane=0;plane<3;++plane) if(mState.colorWriteMasks[plane]!=15) return false;
        if(mState.textureSwizzle!=std::array<std::uint32_t,4>{{6403,6404,6405,6406}}) return false;
        for(float value:mTextureMatrix) if(!std::isfinite(value)) return false;
        for(const auto& texture:mPalette)
            if(texture.role!=SkyTextureRole::Environment||texture.validate()!=SkyTextureCheck::Ready) return false;
        if(mPalette[0].resource==mPalette[1].resource) return false;
        for(const auto& vertex:mVertices) {
            for(float value:vertex.position) if(!std::isfinite(value)) return false;
            for(float value:vertex.normal) if(!std::isfinite(value)) return false;
            for(float value:vertex.uv) if(!std::isfinite(value)) return false;
            for(float value:vertex.weights) if(!std::isfinite(value)) return false;
            std::array<float,3> normal{};
            for(unsigned row=0;row<3;++row) {
                for(unsigned lane=0;lane<3;++lane)
                    normal[row]+=mPose.normalTransform[row*4+lane]*vertex.normal[lane];
                if(!std::isfinite(mPose.modelView[row*4]*vertex.position[0]+mPose.modelView[row*4+1]*vertex.position[1]+
                    mPose.modelView[row*4+2]*vertex.position[2]+mPose.modelView[row*4+3])) return false;
            }
            if(!normalizeAvatarVector(normal)) return false;
            for(unsigned row=0;row<4;++row)
                if(!std::isfinite(mPose.modelViewProjection[row*4]*vertex.position[0]+mPose.modelViewProjection[row*4+1]*vertex.position[1]+
                    mPose.modelViewProjection[row*4+2]*vertex.position[2]+mPose.modelViewProjection[row*4+3])) return false;
            for(unsigned row=0;row<2;++row)
                if(!std::isfinite(mTextureMatrix[row*4]*vertex.uv[0]+mTextureMatrix[row*4+1]*vertex.uv[1]+mTextureMatrix[row*4+3])) return false;
        }
        std::uint64_t next=0; std::array<bool,2> used{};
        for(const auto& face:mFaces) {
            if(!face.vertexCount||!face.indexCount||face.indexCount%3||face.firstIndex!=next||face.textureSlot>=2||
               std::uint64_t(face.firstVertex)+face.vertexCount>mVertices.size()||
               std::uint64_t(face.firstIndex)+face.indexCount>mIndices.size()) return false;
            for(std::size_t at=face.firstIndex;at<std::size_t(face.firstIndex)+face.indexCount;++at) {
                const auto index=mIndices[at];
                if(index<face.firstVertex||std::uint64_t(index)>=std::uint64_t(face.firstVertex)+face.vertexCount||
                   mSelectors[index]!=face.textureSlot) return false;
            }
            used[face.textureSlot]=true; next+=face.indexCount;
        }
        if(next!=mIndices.size()||!used[0]||!used[1]) return false;
        // The existing splitter requires all three corners to carry the same
        // selector and preserves A/B/A as three runs, never the A/A/B bucket.
        return splitSimpleTextureBatch(mVertices,mIndices,mSelectors,2,batches)==GrassCheck::Ready&&
            batches.size()>=2&&batches.size()<=8;
    }
    bool runsMatch(const std::vector<SimpleTextureBatch>& batches) const {
        if(batches.size()!=mRuns.size()) return false;
        std::uint32_t next=0;
        for(std::size_t at=0;at<batches.size();++at) {
            const auto& run=mRuns[at];
            if(run.firstIndex!=next||run.indexCount!=batches[at].indices.size()||run.textureSlot!=batches[at].textureIndex) return false;
            next+=run.indexCount;
        }
        return next==mIndices.size();
    }
public:
    // Conservative cumulative charge before any original/image ownership or
    // run compaction. Referenced vertex copies cannot exceed the index count.
    // Palette snapshots and every independently owned run image are charged.
    static bool reservation(const ImpostorIndexedAttachmentBatchInput& input,std::uint64_t& pixels,
        std::uint64_t& bytes,std::size_t& vertices,std::size_t& indices) {
        pixels=bytes=0; vertices=indices=0;
        if(!input.vertices||!input.indices||!input.selectors||!input.faces||!input.palette[0]||!input.palette[1]||
           !input.vertexCount||input.vertexCount>GrassSnapshot::maxVertices||!input.indexCount||
           input.indexCount>GrassSnapshot::maxIndices||input.indexCount%3||!input.faceCount||input.faceCount>8||
           input.palette[0]->resource==input.palette[1]->resource) return false;
        const auto add=[&](std::uint64_t count,std::uint64_t stride=1) {
            const auto max=(std::numeric_limits<std::uint64_t>::max)();
            if(stride&&count>max/stride) return false;
            const auto added=count*stride; if(added>max-bytes) return false; bytes+=added; return true;
        };
        std::array<std::uint64_t,2> imageBytes{},mipBytes{};
        for(unsigned slot=0;slot<2;++slot) {
            const auto& image=*input.palette[slot];
            if(image.role!=SkyTextureRole::Environment||image.validate()!=SkyTextureCheck::Ready) return false;
            mipBytes[slot]=image.mips.size()*sizeof(SkyTextureMip);
            for(const auto& mip:image.mips) imageBytes[slot]+=mip.bytes.size();
            pixels+=imageBytes[slot];
            if(!add(imageBytes[slot]+mipBytes[slot])) return false;
        }
        std::uint32_t previous=2; std::size_t runs=0;
        for(std::size_t at=0;at<input.indexCount;at+=3) {
            for(unsigned corner=0;corner<3;++corner) if(input.indices[at+corner]>=input.vertexCount) return false;
            const auto slot=input.selectors[input.indices[at]];
            if(slot>=2||input.selectors[input.indices[at+1]]!=slot||input.selectors[input.indices[at+2]]!=slot) return false;
            if(slot!=previous) {
                if(++runs>8) return false;
                pixels+=imageBytes[slot];
                if(!add(imageBytes[slot]+mipBytes[slot])) return false;
                previous=slot;
            }
        }
        if(runs<2) return false;
        vertices=input.vertexCount+input.indexCount; indices=2*input.indexCount;
        return add(sizeof(ImpostorIndexedAttachmentBatch))&&add(input.vertexCount,sizeof(GrassVertex))&&
            add(input.vertexCount,sizeof(std::uint32_t))&&add(input.indexCount,sizeof(std::uint32_t))&&
            add(input.faceCount,sizeof(ImpostorIndexedAttachmentFace))&&add(runs,sizeof(ImpostorIndexedAttachmentRun))&&
            add(input.indexCount,sizeof(GrassVertex)+sizeof(std::uint32_t))&&
            add(runs,sizeof(GrassSnapshot)+sizeof(GrassDraw)+sizeof(GrassDrawMatrices)+sizeof(AvatarDrawState)+sizeof(SkyTextureSnapshot));
    }
    bool capture(const ImpostorIndexedAttachmentBatchInput& input,const GrassDrawMatrices& pose,
        const AvatarDrawState& state) {
        *this={};
        if(!input.vertices||!input.indices||!input.selectors||!input.faces||!input.palette[0]||!input.palette[1]||
           !input.vertexCount||input.vertexCount>GrassSnapshot::maxVertices||!input.indexCount||
           input.indexCount>GrassSnapshot::maxIndices||!input.faceCount||input.faceCount>8) return false;
        try {
            ImpostorIndexedAttachmentBatch candidate; candidate.mEnabled=true;
            candidate.mResource=input.resource; candidate.mRevision=input.revision; candidate.mAlphaMask=input.alphaMask;
            candidate.mCutoff=input.alphaCutoff; candidate.mPose=pose; candidate.mState=state;
            candidate.mTextureMatrix=input.textureMatrix;
            candidate.mVertices.assign(input.vertices,input.vertices+input.vertexCount);
            candidate.mIndices.assign(input.indices,input.indices+input.indexCount);
            candidate.mSelectors.assign(input.selectors,input.selectors+input.vertexCount);
            candidate.mFaces.assign(input.faces,input.faces+input.faceCount);
            for(unsigned at=0;at<2;++at) candidate.mPalette[at]=*input.palette[at];
            std::vector<SimpleTextureBatch> batches;
            if(!candidate.derive(batches)) return false;
            std::uint32_t next=0;
            for(const auto& batch:batches) {
                candidate.mRuns.push_back({next,static_cast<std::uint32_t>(batch.indices.size()),batch.textureIndex});
                next+=static_cast<std::uint32_t>(batch.indices.size());
            }
            *this=std::move(candidate); return true;
        } catch(...) { return false; }
    }
    bool enabled() const { return mEnabled; }
    bool neutral() const { return !mEnabled; }
    bool valid() const {
        try {
        std::vector<SimpleTextureBatch> batches;
        return derive(batches)&&runsMatch(batches);
        } catch(...) { return false; }
    }
    bool nativeSources(std::vector<SimpleTextureBatch>& batches,std::vector<GrassDrawSource>& sources) const {
        sources.clear(); batches.clear();
        try {
        if(!derive(batches)||!runsMatch(batches)) return false;
        for(const auto& batch:batches) {
            GrassDrawSource source; source.resource=mResource; source.revision=mRevision;
            source.vertices=batch.vertices.data(); source.vertexCount=batch.vertices.size();
            source.indices=batch.indices.data(); source.indexCount=batch.indices.size();
            source.texture=&mPalette[batch.textureIndex]; source.textureMatrix=mTextureMatrix; source.alphaCutoff=mCutoff;
            sources.push_back(source);
        }
        return true;
        } catch(...) { sources.clear(); batches.clear(); return false; }
    }
    bool matches(const GrassSnapshot& geometry,const GrassFrameView& view,const std::vector<AvatarDrawState>& states) const {
        try {
        std::vector<SimpleTextureBatch> batches;
        if(!derive(batches)||!runsMatch(batches)||!geometry.ready()||geometry.draws().size()!=batches.size()||
           geometry.textures().size()!=2||view.matrices.size()!=batches.size()||states.size()!=batches.size()) return false;
        const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        std::size_t firstVertex=0,firstIndex=0;
        for(std::size_t at=0;at<batches.size();++at) {
            const auto& batch=batches[at]; const auto& draw=geometry.draws()[at];
            if(draw.resource!=mResource||draw.revision!=mRevision||draw.skinned||!bits(draw.model,identity)||
               !bits(draw.textureMatrix,mTextureMatrix)||!bits(draw.alphaCutoff,mCutoff)||
               draw.firstVertex!=firstVertex||draw.vertexCount!=batch.vertices.size()||
               draw.firstIndex!=firstIndex||draw.indexCount!=batch.indices.size()||
               draw.textureIndex>=geometry.textures().size()||
               draw.textureIndex!=(batch.textureIndex==batches[0].textureIndex?0u:1u)||
               !textureEqual(geometry.textures()[draw.textureIndex],mPalette[batch.textureIndex])||
               !poseEqual(view.matrices[at],mPose)||!stateEqual(states[at],mState)||
               firstVertex+batch.vertices.size()>geometry.vertices().size()||
               firstIndex+batch.indices.size()>geometry.indices().size()) return false;
            for(std::size_t vertex=0;vertex<batch.vertices.size();++vertex)
                if(!vertexEqual(geometry.vertices()[firstVertex+vertex],batch.vertices[vertex])) return false;
            for(std::size_t index=0;index<batch.indices.size();++index)
                if(geometry.indices()[firstIndex+index]!=firstVertex+batch.indices[index]) return false;
            firstVertex+=batch.vertices.size(); firstIndex+=batch.indices.size();
        }
        return firstVertex==geometry.vertices().size()&&firstIndex==geometry.indices().size();
        } catch(...) { return false; }
    }
    bool dynamicBytes(std::uint64_t& output) const {
        output=0;
        const auto add=[&](std::uint64_t count,std::uint64_t stride) {
            const auto max=(std::numeric_limits<std::uint64_t>::max)();
            if(stride&&count>max/stride) return false;
            const auto bytes=count*stride; if(bytes>max-output) return false; output+=bytes; return true;
        };
        if(!add(mVertices.size(),sizeof(GrassVertex))||!add(mIndices.size(),sizeof(std::uint32_t))||
           !add(mSelectors.size(),sizeof(std::uint32_t))||!add(mFaces.size(),sizeof(ImpostorIndexedAttachmentFace))||
           !add(mRuns.size(),sizeof(ImpostorIndexedAttachmentRun))) return false;
        for(const auto& texture:mPalette) {
            if(!add(texture.mips.size(),sizeof(SkyTextureMip))) return false;
            for(const auto& mip:texture.mips) if(!add(mip.bytes.size(),1)) return false;
        }
        return true;
    }
    Id resource() const { return mResource; }
    Id revision() const { return mRevision; }
    bool alphaMask() const { return mAlphaMask; }
    float alphaCutoff() const { return mCutoff; }
    const std::vector<GrassVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<std::uint32_t>& selectors() const { return mSelectors; }
    const std::vector<ImpostorIndexedAttachmentFace>& faces() const { return mFaces; }
    const std::array<SkyTextureSnapshot,2>& palette() const { return mPalette; }
    const std::vector<ImpostorIndexedAttachmentRun>& runs() const { return mRuns; }
    const GrassDrawMatrices& pose() const { return mPose; }
    const AvatarDrawState& state() const { return mState; }
    const std::array<float,16>& textureMatrix() const { return mTextureMatrix; }
};
}
