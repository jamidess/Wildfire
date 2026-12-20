// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_fullbright.h"
#include "firedodo_native_impostor_mesh_source.h"

namespace firedodo_native
{
struct ImpostorMaterialFullbrightDraw
{
    std::uint16_t node=0;
    Id physicalSerial=0;
    std::uint32_t firstIndex=0,indexCount=0;
};
struct ImpostorMaterialFullbrightPhysical
{
    Id serial=0;
    std::uint32_t firstIndex=0,indexCount=0;
    std::size_t firstDraw=0,drawCount=0,nodeCount=0;
};
inline bool sameImpostorFullbrightState(const FullbrightDrawState& a,const FullbrightDrawState& b)
{
    return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.depthFunction==b.depthFunction &&
        a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace && a.frontFace==b.frontFace &&
        a.blendEnabled==b.blendEnabled && a.blendSource==b.blendSource && a.blendDestination==b.blendDestination &&
        a.alphaBlendSource==b.alphaBlendSource && a.alphaBlendDestination==b.alphaBlendDestination &&
        a.blendEquationRgb==b.blendEquationRgb && a.blendEquationAlpha==b.blendEquationAlpha &&
        a.colorWriteMask==b.colorWriteMask && a.textureSwizzle==b.textureSwizzle &&
        a.alphaMask==b.alphaMask && a.minimumAlpha==b.minimumAlpha;
}
inline bool validImpostorFullbrightState(const FullbrightDrawState& value)
{
    return value.valid() && value.depthTest && value.depthFunction==0x0203 && value.colorWriteMask==7 &&
        value.blendEnabled!=value.alphaMask && value.blendSource==0x0302 && value.blendDestination==0x0303 &&
        value.alphaBlendSource==0 && value.alphaBlendDestination==0x0303 &&
        value.blendEquationRgb==0x8006 && value.blendEquationAlpha==0x8006;
}
inline bool sameImpostorFullbrightPhysicalState(const FullbrightDrawState& a,const FullbrightDrawState& b)
{
    // Indexed palette entries retain their own texture-object swizzles. They
    // share one physical raster/blend/cutoff state, while each native lowered
    // run selects its own image and immutable shader swizzle constants.
    auto selected=a;selected.textureSwizzle=b.textureSwizzle;
    return sameImpostorFullbrightState(selected,b);
}
inline bool validImpostorFullbrightVertex(const FullbrightVertex& vertex,const GrassDrawMatrices& pose,bool skinned)
{
    std::array<float,3> position=vertex.position;
    if(skinned) {
        if(!validSkinWeights(vertex.weights,pose.skin.joints.size()))return false;
        float total=0;for(float value:vertex.weights)total+=value-std::floor(value);
        std::array<float,12> skin{};
        for(unsigned influence=0;influence<4;++influence) {
            const float fraction=vertex.weights[influence]-std::floor(vertex.weights[influence]);if(fraction==0)continue;
            const auto raw=std::floor(vertex.weights[influence]);const auto joint=raw<0?0u:raw>=110?109u:static_cast<unsigned>(raw);
            if(joint>=pose.skin.joints.size())return false;
            for(unsigned lane=0;lane<12;++lane)skin[lane]+=pose.skin.joints[joint][lane]*(fraction/total);
        }
        std::array<float,3> local{};
        for(unsigned row=0;row<3;++row) {
            local[row]=skin[row*4+3];for(unsigned lane=0;lane<3;++lane)local[row]+=skin[row*4+lane]*vertex.position[lane];
        }
        for(unsigned row=0;row<3;++row) {
            position[row]=pose.modelView[row*4+3];for(unsigned lane=0;lane<3;++lane)position[row]+=pose.modelView[row*4+lane]*local[lane];
        }
    }
    for(float value:position)if(!std::isfinite(value))return false;
    for(unsigned row=0;row<4;++row) {
        float clip=pose.modelViewProjection[row*4+3];for(unsigned lane=0;lane<3;++lane)clip+=pose.modelViewProjection[row*4+lane]*position[lane];
        if(!std::isfinite(clip))return false;
    }
    return true;
}
struct ImpostorMaterialFullbrightPost
{
    FullbrightSnapshot snapshot;
    GrassFrameView view;
    std::vector<ImpostorMaterialFullbrightDraw> draws;
    std::vector<ImpostorMaterialFullbrightPhysical> physical;
    std::array<bool,4> witnessedPhases{};
    bool neutral() const {
        return !snapshot.ready() && snapshot.captureOrder()==FullbrightCaptureOrder::BaseStaticThenRigged && snapshot.vertices().empty() && snapshot.indices().empty() && snapshot.draws().empty() &&
            snapshot.states().empty() && snapshot.textures().empty() && snapshot.samplerTextureIndices().empty() &&
            !view.width && !view.height && view.matrices.empty() &&
            std::all_of(view.clear.begin(),view.clear.end(),[](float value){return value==0;}) &&
            draws.empty() && physical.empty() &&
            std::none_of(witnessedPhases.begin(),witnessedPhases.end(),[](bool value){return value;});
    }
    bool valid(Id frame,Id epoch,Extent extent,const ImpostorDepthCamera& camera,
        const std::vector<ImpostorMeshSourceNode>& nodes,std::array<std::size_t,128>& memberships,
        std::array<std::size_t,4>& phaseRuns,std::size_t& cross,std::size_t& totalMemberships) const
    {
        phaseRuns={};cross=totalMemberships=0;
        if(!std::all_of(witnessedPhases.begin(),witnessedPhases.end(),[](bool value){return value;}) ||
           !snapshot.ready() || snapshot.captureOrder()!=FullbrightCaptureOrder::BaseStaticThenRigged || snapshot.identity().frame!=frame || snapshot.identity().epoch!=epoch ||
           draws.size()!=snapshot.draws().size() || !view.valid(draws.size()) ||
           view.width!=extent.width || view.height!=extent.height || physical.empty())return false;
        for(float value:view.clear)if(value!=0)return false;
        unsigned previous=0;
        for(std::size_t at=0;at<draws.size();++at) {
            const auto& draw=snapshot.draws()[at];const auto& state=snapshot.states()[at];
            const auto& proof=draws[at];const auto& pose=view.matrices[at];
            const unsigned phase=(state.alphaMask?2u:0u)+(draw.skinned?1u:0u);
            if(!validImpostorFullbrightState(state) || (at && phase<previous) || proof.node>=nodes.size() ||
               !proof.physicalSerial || !proof.indexCount || proof.indexCount%3 || proof.indexCount!=draw.indexCount ||
               draw.skinned!=!pose.skin.joints.empty() || (draw.skinned && pose.skin.joints.size()!=110) ||
               pose.modelView[12]!=0 || pose.modelView[13]!=0 || pose.modelView[14]!=0 || pose.modelView[15]!=1 ||
               !impostorDepthMatrixMatches(pose.modelViewProjection,draw.skinned?camera.projection:impostorDepthMultiply(camera.projection,pose.modelView)))return false;
            previous=phase;++phaseRuns[phase];
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validImpostorFullbrightVertex(snapshot.vertices()[vertex],pose,draw.skinned))return false;
        }
        std::size_t cursorDraw=0;
        for(std::size_t at=0;at<physical.size();++at) {
            const auto& call=physical[at];
            if(call.serial!=at+1 || !call.indexCount || call.indexCount%3 || call.firstDraw!=cursorDraw ||
               !call.drawCount || call.drawCount>draws.size()-cursorDraw || !call.nodeCount || call.nodeCount>nodes.size() ||
               call.indexCount>(std::numeric_limits<std::uint32_t>::max)()-call.firstIndex)return false;
            std::array<bool,128> seen{};std::size_t distinct=0;std::uint64_t index=call.firstIndex;
            const std::uint64_t end=index+call.indexCount;
            for(std::size_t run=0;run<call.drawCount;++run) {
                const auto current=cursorDraw+run;const auto& proof=draws[current];const auto& draw=snapshot.draws()[current];
                if(proof.physicalSerial!=call.serial || proof.firstIndex!=index || proof.indexCount>end-index)return false;
                index+=proof.indexCount;
                if(run && (draw.skinned!=snapshot.draws()[cursorDraw].skinned ||
                   draw.textureMatrix!=snapshot.draws()[cursorDraw].textureMatrix ||
                   !sameImpostorFullbrightPhysicalState(snapshot.states()[current],snapshot.states()[cursorDraw]) ||
                   !sameImpostorMeshSourcePose(view.matrices[current],view.matrices[cursorDraw])))return false;
                if(!seen[proof.node]){seen[proof.node]=true;++distinct;++memberships[proof.node];}
            }
            if(index!=end || distinct!=call.nodeCount)return false;
            cursorDraw+=call.drawCount;cross+=distinct>1;totalMemberships+=distinct;
        }
        return cursorDraw==draws.size();
    }
};
}
