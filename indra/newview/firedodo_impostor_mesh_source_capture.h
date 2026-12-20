// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_mesh_source.h"
#include <string>

namespace firedodo_native
{
// CPU ownership only. The viewer supplies one completed physical event and its
// contiguous indexed-texture lowering. No GL handle survives in the packet.
class ImpostorMeshSourceCapture
{
    struct OwnedRun {
        GrassDrawSource source;
        std::vector<GrassVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::size_t texture=0;
    };
    struct OwnedTexture {
        std::uint32_t image=0,sampler=0;
        SkyTextureSnapshot pixels;
    };
    GrassIdentity mIdentity;
    ImpostorDepthCamera mCamera;
    std::vector<ImpostorMeshSourceNode> mNodes;
    std::vector<OwnedRun> mOwned;
    std::vector<ImpostorMeshSourceDraw> mDraws;
    std::vector<ImpostorMeshSourcePhysical> mPhysicalTape;
    std::vector<ImpostorMeshSourceRunSpan> mRunSpans;
    GrassFrameView mView;
    std::vector<OwnedTexture> mTextures;
    std::size_t mVertices=0,mIndices=0,mPhysical=0;
    std::uint64_t mTextureBytes=0;
    bool mActive=false,mFailed=false;
    std::string mDiagnostic;
    bool fail(const char* reason) { mFailed=true; if(mDiagnostic.empty()) mDiagnostic=reason; return false; }
public:
    static constexpr std::uint64_t maxTextureBytes=64ull*1024*1024;
    bool begin(const GrassIdentity& identity,const ImpostorDepthCamera& camera,
        const std::vector<ImpostorMeshSourceNode>& nodes)
    {
        *this=ImpostorMeshSourceCapture{};
        if(!identity.valid() || !camera.enabled || !camera.validFor(identity.frame,camera.extent) ||
           nodes.empty() || nodes.size()>ImpostorMeshSourcePacket::maxNodes)
            return fail("mesh-source-begin-identity-camera-or-node-limit");
        for(std::size_t at=0;at<nodes.size();++at) {
            if(!nodes[at].resource || !nodes[at].revision ||
               (nodes[at].parent!=ImpostorMeshSourceNode::noParent && nodes[at].parent>=at))
                return fail("mesh-source-begin-node-topology");
            for(std::size_t prior=0;prior<at;++prior)
                if(nodes[prior].resource==nodes[at].resource) return fail("mesh-source-begin-duplicate-node");
        }
        mIdentity=identity; mCamera=camera; mNodes=nodes;
        for(auto& node:mNodes) node.physicalDraws=0;
        mView.width=camera.extent.width; mView.height=camera.extent.height;
        mActive=true; return true;
    }
    bool valid() const { return mActive && !mFailed; }
    const std::string& diagnostic() const { return mDiagnostic; }
    void cancel(const char* reason) { fail(reason?reason:"mesh-source-cancelled"); }
    std::uint64_t textureBytes() const { return mTextureBytes; }
    std::size_t vertexCount() const { return mVertices; }
    std::size_t indexCount() const { return mIndices; }
    std::size_t nativeRuns() const { return mOwned.size(); }
    std::size_t physicalDraws() const { return mPhysical; }
    const SkyTextureSnapshot* cachedTexture(std::uint32_t image,std::uint32_t sampler) const {
        for(const auto& texture:mTextures)
            if(texture.image==image && texture.sampler==sampler) return &texture.pixels;
        return nullptr;
    }
    bool cacheTexture(std::uint32_t image,std::uint32_t sampler,const SkyTextureSnapshot& pixels)
    {
        if(!valid() || !image || pixels.validate()!=SkyTextureCheck::Ready ||
           pixels.role!=SkyTextureRole::Environment) return fail("mesh-source-material-ownership");
        if(cachedTexture(image,sampler)) return fail("mesh-source-duplicate-material-cache-key");
        std::uint64_t bytes=0;
        for(const auto& mip:pixels.mips) bytes+=mip.bytes.size();
        if(mTextures.size()>=ImpostorMeshSourcePacket::maxTextures || bytes>maxTextureBytes-mTextureBytes)
            return fail("mesh-source-material-budget");
        mTextures.push_back({image,sampler,pixels}); mTextureBytes+=bytes; return true;
    }
    // Material pixels may come from the frame cache above or from a portable
    // test producer. The temporary input arrays are copied before returning.
    bool appendPhysical(Id serial,std::uint16_t node,ImpostorMeshSourceFamily family,
        const std::vector<GrassDrawSource>& runs,const GrassDrawMatrices& pose,const AvatarDrawState& state)
    {
        if(!valid() || node>=mNodes.size() || runs.empty() ||
           runs.size()>ImpostorMeshSourcePacket::maxDraws-mOwned.size())
            return fail("mesh-source-physical-event");
        try {
            std::vector<std::uint16_t> nodes(runs.size(),node);
            std::vector<ImpostorMeshSourceRunSpan> spans;spans.reserve(runs.size());
            std::uint64_t next=0;
            for(const auto& run:runs) {
                if(run.indexCount>std::numeric_limits<std::uint32_t>::max()-next)
                    return fail("mesh-source-physical-span-overflow");
                spans.push_back({static_cast<std::uint32_t>(next),static_cast<std::uint32_t>(run.indexCount)});
                next+=run.indexCount;
            }
            return appendPhysical(serial,family,runs,nodes,spans,0,static_cast<std::uint32_t>(next),pose,state);
        } catch(...) { return fail("mesh-source-physical-ownership-allocation"); }
    }
    bool appendPhysical(Id serial,ImpostorMeshSourceFamily family,const std::vector<GrassDrawSource>& runs,
        const std::vector<std::uint16_t>& runNodes,const std::vector<ImpostorMeshSourceRunSpan>& runSpans,
        std::uint32_t physicalFirst,std::uint32_t physicalCount,
        const GrassDrawMatrices& pose,const AvatarDrawState& state)
    {
        if(!valid() || serial!=mPhysical+1 || runs.empty() ||
           runNodes.size()!=runs.size() || runSpans.size()!=runs.size() || !physicalCount || physicalCount%3 ||
           runs.size()>ImpostorMeshSourcePacket::maxDraws-mOwned.size() ||
           (family!=ImpostorMeshSourceFamily::Simple && family!=ImpostorMeshSourceFamily::Mask) ||
           !pose.valid() || !state.valid()) return fail("mesh-source-physical-event");
        try {
            const auto firstRun=mOwned.size();
            const auto physicalEnd=std::uint64_t(physicalFirst)+physicalCount;
            if(physicalEnd>std::numeric_limits<std::uint32_t>::max()) return fail("mesh-source-physical-span-overflow");
            std::uint64_t next=physicalFirst;
            std::array<bool,ImpostorMeshSourcePacket::maxNodes> members{};
            std::size_t memberships=0;
            for(std::size_t at=0;at<runs.size();++at) {
                const auto& source=runs[at];const auto node=runNodes[at];const auto& span=runSpans[at];
                if(node>=mNodes.size() || span.firstIndex!=next || !span.indexCount || span.indexCount%3 ||
                   span.indexCount!=source.indexCount || span.indexCount>physicalEnd-next ||
                   source.skinned!=runs.front().skinned || source.textureMatrix!=runs.front().textureMatrix)
                    return fail("mesh-source-physical-owner-or-index-tape");
                next+=span.indexCount;
                if(!members[node]) { members[node]=true;++memberships; }
            }
            if(next!=physicalEnd) return fail("mesh-source-physical-index-partition");
            for(std::size_t at=0;at<runs.size();++at) {
                const auto& source=runs[at];const auto node=runNodes[at];
                if(!source.vertices || !source.indices || !source.texture ||
                   !source.vertexCount || !source.indexCount ||
                   source.vertexCount>GrassSnapshot::maxVertices-mVertices ||
                   source.indexCount>GrassSnapshot::maxIndices-mIndices)
                    return fail("mesh-source-physical-geometry-budget");
                OwnedRun copied; copied.source=source;
                copied.source.vertices=nullptr; copied.source.indices=nullptr; copied.source.texture=nullptr;
                copied.vertices.assign(source.vertices,source.vertices+source.vertexCount);
                copied.indices.assign(source.indices,source.indices+source.indexCount);
                std::size_t texture=0;
                for(;texture<mTextures.size();++texture)
                    if(mTextures[texture].pixels.resource==source.texture->resource &&
                       mTextures[texture].pixels.revision==source.texture->revision) break;
                if(texture==mTextures.size()) {
                    // Portable input has no GL lookup key; identity is already
                    // owned source metadata, never a rendered atlas image.
                    if(!cacheTexture(0xffffffffu-static_cast<std::uint32_t>(texture),
                        0xffffffffu,*source.texture)) return false;
                }
                copied.texture=texture;
                mVertices+=source.vertexCount; mIndices+=source.indexCount;
                mOwned.push_back(std::move(copied));
                mDraws.push_back({state,family,node,serial}); mView.matrices.push_back(pose);
            }
            mPhysicalTape.push_back({serial,physicalFirst,physicalCount,firstRun,runs.size(),memberships});
            mRunSpans.insert(mRunSpans.end(),runSpans.begin(),runSpans.end());
            ++mPhysical;
            for(std::size_t node=0;node<mNodes.size();++node) if(members[node]) ++mNodes[node].physicalDraws;
            return true;
        } catch(...) { return fail("mesh-source-physical-ownership-allocation"); }
    }
    bool finish(ImpostorMeshSourcePacket& output,const AvatarSnapshot* avatar=nullptr,
        const AvatarFrameView* avatarView=nullptr)
    {
        output={};
        if(!valid() || mOwned.empty() || bool(avatar)!=bool(avatarView)) return fail("mesh-source-finish-state");
        try {
            ImpostorMeshSourcePacket candidate;
            std::vector<GrassDrawSource> sources; sources.reserve(mOwned.size());
            for(auto& owned:mOwned) {
                auto source=owned.source; source.vertices=owned.vertices.data(); source.indices=owned.indices.data();
                source.texture=&mTextures[owned.texture].pixels; sources.push_back(source);
            }
            GrassCaptureDiagnostic details;
            if(candidate.geometry.capture(mIdentity,sources.data(),sources.size(),&details,
                ImpostorMeshSourcePacket::maxTextures,maxTextureBytes)!=GrassCheck::Ready)
                return fail("mesh-source-finish-geometry");
            candidate.view=mView; candidate.draws=mDraws; candidate.nodes=mNodes; candidate.depthCamera=mCamera;
            candidate.physical=mPhysicalTape;candidate.runSpans=mRunSpans;
            if(avatar) { candidate.avatar=*avatar; candidate.avatarView=*avatarView; }
            auto& census=candidate.census; census.complete=true; census.physicalDraws=mPhysical;
            census.nativeRuns=mOwned.size(); census.nodeCount=mNodes.size();
            for(const auto& physical:mPhysicalTape) {
                census.physicalNodeMemberships+=physical.nodeCount;
                census.crossNodePhysicalDraws+=physical.nodeCount>1;
            }
            for(const auto& part:mNodes) census.rootCount+=part.parent==ImpostorMeshSourceNode::noParent;
            for(std::size_t at=0;at<sources.size();++at) {
                census.riggedRuns+=sources[at].skinned; census.staticRuns+=!sources[at].skinned;
                census.maskRuns+=mDraws[at].family==ImpostorMeshSourceFamily::Mask;
            }
            if(!candidate.valid()) return fail("mesh-source-finish-complete-packet");
            output=std::move(candidate); mActive=false; return true;
        } catch(...) { return fail("mesh-source-finish-ownership-allocation"); }
    }
};
}
