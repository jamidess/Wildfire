// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include "firedodo_native_grass.h"
#include "firedodo_native_impostor_depth.h"
#include "firedodo_native_impostor_raster.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace firedodo_native
{
// An independent source profile. None of the original max8 SIMPLE, explicit
// per-face or indexed source contracts acquire permission from this packet.
enum class ImpostorMeshSourceFamily { Simple,Mask };
struct ImpostorMeshSourceNode
{
    static constexpr std::uint16_t noParent=65535;
    Id resource=0,revision=0;
    std::uint16_t parent=noParent;
    std::size_t physicalDraws=0;
};
struct ImpostorMeshSourceDraw
{
    AvatarDrawState state;
    ImpostorMeshSourceFamily family=ImpostorMeshSourceFamily::Simple;
    std::uint16_t node=0;
    // One physical indexed invocation may lower to several consecutive native
    // texture runs. It still consumes exactly one source census event.
    Id physicalSerial=0;
};
// Original GL index-element intervals, before native texture-run compaction.
// This is a complete provenance tape rather than a permission to merge nodes:
// every physical invocation and every lowered native run must be represented.
struct ImpostorMeshSourceRunSpan
{
    std::uint32_t firstIndex=0,indexCount=0;
};
struct ImpostorMeshSourcePhysical
{
    Id serial=0;
    std::uint32_t firstIndex=0,indexCount=0;
    std::size_t firstRun=0,runCount=0,nodeCount=0;
};
struct ImpostorMeshSourceCensus
{
    bool complete=false;
    std::size_t physicalDraws=0,nativeRuns=0,rootCount=0,nodeCount=0;
    std::size_t staticRuns=0,riggedRuns=0,maskRuns=0;
    std::size_t crossNodePhysicalDraws=0,physicalNodeMemberships=0;
};

inline bool validImpostorMeshSourceState(const AvatarDrawState& state)
{
    if(!state.valid() || state.scope!=AvatarDrawScope::ImpostorGeneration ||
       !state.depthTest || !state.depthWrite || state.depthFunction!=0x0203 ||
       state.blendEnabled || state.transparentBody ||
       state.textureSwizzle!=std::array<std::uint32_t,4>{{6403,6404,6405,6406}}) return false;
    for(unsigned plane=0;plane<3;++plane) if(state.colorWriteMasks[plane]!=15) return false;
    return true;
}
inline bool sameImpostorMeshSourcePose(const GrassDrawMatrices& a,const GrassDrawMatrices& b)
{
    return a.modelViewProjection==b.modelViewProjection && a.modelView==b.modelView &&
        a.normalTransform==b.normalTransform && a.skin.joints==b.skin.joints;
}
inline bool validImpostorMeshSourceVertex(const GrassVertex& vertex,const GrassDrawMatrices& pose,bool skinned)
{
    std::array<float,3> position=vertex.position,normal{};
    if(skinned) {
        if(!validSkinWeights(vertex.weights,pose.skin.joints.size())) return false;
        float sum=0;for(float packed:vertex.weights) sum+=packed-std::floor(packed);
        std::array<float,12> skin{};
        for(unsigned influence=0;influence<4;++influence) {
            const auto fraction=vertex.weights[influence]-std::floor(vertex.weights[influence]);
            if(fraction==0) continue;
            const auto raw=std::floor(vertex.weights[influence]);
            const auto joint=raw<0?0u:(raw>=110?109u:static_cast<unsigned>(raw));
            if(joint>=pose.skin.joints.size()) return false;
            const auto weight=fraction/sum;
            for(unsigned lane=0;lane<12;++lane) skin[lane]+=pose.skin.joints[joint][lane]*weight;
        }
        std::array<float,3> local{},endpoint{};
        for(unsigned row=0;row<3;++row) {
            local[row]=endpoint[row]=skin[row*4+3];
            for(unsigned lane=0;lane<3;++lane) {
                local[row]+=skin[row*4+lane]*vertex.position[lane];
                endpoint[row]+=skin[row*4+lane]*(vertex.position[lane]+vertex.normal[lane]);
            }
        }
        for(unsigned row=0;row<3;++row) {
            position[row]=pose.modelView[row*4+3];float transformedEndpoint=position[row];
            for(unsigned lane=0;lane<3;++lane) {
                position[row]+=pose.modelView[row*4+lane]*local[lane];
                transformedEndpoint+=pose.modelView[row*4+lane]*endpoint[lane];
            }
            normal[row]=transformedEndpoint-position[row];
        }
    } else for(unsigned row=0;row<3;++row)
        for(unsigned lane=0;lane<3;++lane) normal[row]+=pose.normalTransform[row*4+lane]*vertex.normal[lane];
    if(!normalizeAvatarVector(normal)) return false;
    for(float value:position) if(!std::isfinite(value)) return false;
    for(unsigned row=0;row<4;++row) {
        float clip=pose.modelViewProjection[row*4+3];
        for(unsigned lane=0;lane<3;++lane) clip+=pose.modelViewProjection[row*4+lane]*position[lane];
        if(!std::isfinite(clip)) return false;
    }
    return true;
}

struct ImpostorMeshSourcePacket
{
    static constexpr std::size_t maxDraws=64,maxTextures=32,maxNodes=128;
    GrassSnapshot geometry;
    GrassFrameView view;
    std::vector<ImpostorMeshSourceDraw> draws;
    std::vector<ImpostorMeshSourceNode> nodes;
    std::vector<ImpostorMeshSourcePhysical> physical;
    std::vector<ImpostorMeshSourceRunSpan> runSpans;
    // A fully mesh-covered avatar can have no system geometry. When present,
    // the original body/rigid/transparent order and source raster proof remain
    // owned. Forward eye invocations remain in the outer atlas source packet.
    AvatarSnapshot avatar;
    AvatarFrameView avatarView;
    ImpostorDepthCamera depthCamera;
    ImpostorMeshSourceCensus census;

    bool hasAvatar() const { return avatar.ready(); }
    Extent extent() const { return {view.width,view.height}; }
    Id frame() const { return geometry.identity().frame; }
    bool neutral() const {
        const auto zero=[](const auto& values) {for(auto value:values) if(value!=0) return false;return true;};
        return !geometry.ready() && geometry.draws().empty() && geometry.vertices().empty() &&
            geometry.indices().empty() && geometry.textures().empty() && !view.width && !view.height &&
            view.matrices.empty() && zero(view.clear) && draws.empty() && nodes.empty() && physical.empty() && runSpans.empty() &&
            !avatar.ready() && avatar.draws().empty() && avatar.vertices().empty() && avatar.indices().empty() &&
            avatar.textures().empty() && avatar.states().empty() && avatar.samplerTextureIndices().empty() &&
            !avatarView.width && !avatarView.height && avatarView.matrices.empty() && zero(avatarView.clear) &&
            !depthCamera.enabled && !depthCamera.frame && !depthCamera.extent.width && !depthCamera.extent.height &&
            zero(depthCamera.projection) && zero(depthCamera.view) && zero(depthCamera.coordinateOrigin) && zero(depthCamera.anchor) &&
            !census.complete && !census.physicalDraws && !census.nativeRuns && !census.rootCount && !census.nodeCount &&
            !census.staticRuns && !census.riggedRuns && !census.maskRuns &&
            !census.crossNodePhysicalDraws && !census.physicalNodeMemberships;
    }
    ImpostorAvatarRasterSelection rasterSelection() const {
        // This profile always uses one late source reflection and normalization,
        // without viewport snapping. Report the actual mode consistently even
        // when optional system geometry could also admit the older snap mode.
        return {ImpostorAvatarRasterMode::DepthOnlyMirrored,0};
    }
    bool valid() const {
        if(!census.complete || !geometry.ready() || draws.empty() || draws.size()>maxDraws ||
           draws.size()!=geometry.draws().size() || geometry.textures().size()>maxTextures ||
           nodes.empty() || nodes.size()>maxNodes || !view.valid(draws.size()) ||
           view.width>512 || view.height>512 || !depthCamera.enabled || !depthCamera.validFor(frame(),extent()) ||
           census.nativeRuns!=draws.size() || census.nodeCount!=nodes.size()) return false;
        for(float value:view.clear) if(value!=0.f) return false;
        std::size_t roots=0;
        for(std::size_t at=0;at<nodes.size();++at) {
            const auto& node=nodes[at];if(!node.resource || node.resource==invalidCompletion || !node.revision || node.revision==invalidCompletion) return false;
            if(node.parent==ImpostorMeshSourceNode::noParent) ++roots;
            else if(node.parent>=at) return false;
            for(std::size_t before=0;before<at;++before) if(nodes[before].resource==node.resource) return false;
        }
        if(!roots || roots!=census.rootCount) return false;
        std::array<std::size_t,maxNodes> physicalByNode{};
        const bool fullTape=!physical.empty() || !runSpans.empty() ||
            census.crossNodePhysicalDraws || census.physicalNodeMemberships;
        if(fullTape) {
            if(physical.empty() || physical.size()>draws.size() || physical.size()!=census.physicalDraws ||
               runSpans.size()!=draws.size()) return false;
            std::size_t nextRun=0,crossNode=0,memberships=0;
            for(std::size_t at=0;at<physical.size();++at) {
                const auto& event=physical[at];
                if(event.serial!=at+1 || !event.indexCount || event.indexCount%3 || !event.runCount ||
                   event.firstRun!=nextRun || event.runCount>draws.size()-nextRun ||
                   !event.nodeCount || event.nodeCount>nodes.size() ||
                   event.indexCount>(std::numeric_limits<std::uint32_t>::max)()-event.firstIndex) return false;
                std::array<bool,maxNodes> seen{};std::size_t uniqueNodes=0;
                std::uint32_t cursor=event.firstIndex;
                const auto end=event.firstIndex+event.indexCount;
                for(std::size_t run=nextRun;run<nextRun+event.runCount;++run) {
                    const auto& span=runSpans[run];const auto& input=draws[run];
                    if(input.physicalSerial!=event.serial || input.node>=nodes.size() || !span.indexCount ||
                       span.indexCount%3 || span.firstIndex!=cursor || span.indexCount>end-cursor ||
                       geometry.draws()[run].indexCount!=span.indexCount) return false;
                    cursor+=span.indexCount;
                    if(!seen[input.node]) {seen[input.node]=true;++uniqueNodes;++physicalByNode[input.node];}
                }
                if(cursor!=end || uniqueNodes!=event.nodeCount) return false;
                nextRun+=event.runCount;memberships+=uniqueNodes;crossNode+=uniqueNodes>1;
            }
            if(nextRun!=draws.size() || crossNode!=census.crossNodePhysicalDraws ||
               memberships!=census.physicalNodeMemberships) return false;
        }
        Id last=0;std::size_t staticCount=0,riggedCount=0,maskCount=0;unsigned priorPhase=0;
        for(std::size_t at=0;at<draws.size();++at) {
            const auto& input=draws[at];const auto& draw=geometry.draws()[at];const auto& pose=view.matrices[at];
            const bool mask=input.family==ImpostorMeshSourceFamily::Mask;
            if((!mask && input.family!=ImpostorMeshSourceFamily::Simple) || input.node>=nodes.size() ||
               !validImpostorMeshSourceState(input.state) || draw.skinned!=!pose.skin.joints.empty() ||
               pose.modelView[12]!=0 || pose.modelView[13]!=0 || pose.modelView[14]!=0 || pose.modelView[15]!=1) return false;
            const unsigned phase=(mask?2u:0u)+(draw.skinned?1u:0u);
            if(at && phase<priorPhase) return false;priorPhase=phase;
            if(input.physicalSerial==last) {
                if(!at || (!fullTape && input.node!=draws[at-1].node) || input.family!=draws[at-1].family ||
                   !sameAvatarDrawState(input.state,draws[at-1].state) ||
                   !sameImpostorMeshSourcePose(pose,view.matrices[at-1]) ||
                   draw.skinned!=geometry.draws()[at-1].skinned ||
                   draw.textureMatrix!=geometry.draws()[at-1].textureMatrix) return false;
            } else {
                if(input.physicalSerial!=last+1) return false;
                last=input.physicalSerial;if(!fullTape) ++physicalByNode[input.node];
            }
            if(mask && draw.alphaCutoff!=input.state.minimumAlpha) return false;
            if(!impostorDepthMatrixMatches(pose.modelViewProjection,draw.skinned?depthCamera.projection:
                impostorDepthMultiply(depthCamera.projection,pose.modelView))) return false;
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex) {
                const auto& value=geometry.vertices()[vertex];
                if(!validImpostorMeshSourceVertex(value,pose,draw.skinned)) return false;
                for(unsigned row=0;row<2;++row) {
                    const auto offset=row*4;
                    if(!std::isfinite(draw.textureMatrix[offset]*value.uv[0]+draw.textureMatrix[offset+1]*value.uv[1]+draw.textureMatrix[offset+3])) return false;
                }
            }
            staticCount+=!draw.skinned;riggedCount+=draw.skinned;maskCount+=mask;
        }
        if(last!=census.physicalDraws || staticCount!=census.staticRuns || riggedCount!=census.riggedRuns || maskCount!=census.maskRuns) return false;
        for(std::size_t at=0;at<nodes.size();++at) if(physicalByNode[at]!=nodes[at].physicalDraws) return false;
        if(!hasAvatar()) {
            if(!avatar.draws().empty() || !avatar.vertices().empty() || !avatar.indices().empty() || !avatar.textures().empty() ||
               !avatar.states().empty() || !avatar.samplerTextureIndices().empty() || avatarView.width || avatarView.height ||
               !avatarView.matrices.empty()) return false;
            for(float value:avatarView.clear) if(value!=0.f) return false;
        } else {
            if(avatar.identity().frame!=frame() || avatar.identity().epoch!=geometry.identity().epoch ||
               !avatarView.valid(avatar.draws().size()) || avatarView.width!=view.width || avatarView.height!=view.height ||
               selectImpostorAvatarSourceRaster(avatar,avatarView).mode==ImpostorAvatarRasterMode::Disabled) return false;
            for(float value:avatarView.clear) if(value!=0.f) return false;
            bool body=false,transparent=false;
            for(std::size_t at=0;at<avatar.draws().size();++at) {
                const auto& draw=avatar.draws()[at];const auto& state=avatar.states()[at];const auto& pose=avatarView.matrices[at];
                if(draw.body!=pose.body || (body&&!draw.body) || (transparent&&draw.body&&!state.transparentBody) ||
                   !state.valid() || state.scope!=AvatarDrawScope::ImpostorGeneration ||
                   !state.depthTest || !state.depthWrite || state.depthFunction!=0x0203 ||
                   (!draw.body&&(state.blendEnabled||state.transparentBody)) ||
                   (draw.body&&state.blendEnabled&&!state.transparentBody) || !validImpostorAvatarRasterProjection(pose)) return false;
                body|=draw.body;transparent|=state.transparentBody;
                if(draw.body&&!impostorDepthMatrixMatches(pose.modelViewProjection,depthCamera.projection)) return false;
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                    if(!validAvatarTransformedVertex(avatar.vertices()[vertex],pose)) return false;
            }
        }
        return true;
    }
};
}
