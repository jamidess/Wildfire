// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_mesh_source.h"
#include "firedodo_native_pbr_mesh.h"
#include "firedodo_native_legacy_material.h"
#include "firedodo_native_impostor_fullbright_post.h"
#include "firedodo_native_impostor_alpha_post.h"

namespace firedodo_native
{
enum class ImpostorMaterialSourceBank { Simple,Opaque,Mask,Avatar,Legacy };
struct ImpostorMaterialRasterState
{
    bool depthTest=true,depthWrite=true,blendEnabled=false,cullEnabled=true;
    std::uint32_t depthFunction=0x0203,cullFace=0x0405,frontFace=0x0901;
    std::array<std::uint8_t,4> colorWriteMasks{{15,15,15,15}};
    bool valid() const {
        return depthTest && depthWrite && !blendEnabled && depthFunction==0x0203 &&
            (cullFace==0x0404 || cullFace==0x0405) && (frontFace==0x0900 || frontFace==0x0901) &&
            std::all_of(colorWriteMasks.begin(),colorWriteMasks.end(),[](auto mask){return mask==15;});
    }
};
inline bool sameImpostorMaterialRasterState(const ImpostorMaterialRasterState& a,const ImpostorMaterialRasterState& b)
{
    return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.blendEnabled==b.blendEnabled &&
        a.cullEnabled==b.cullEnabled && a.depthFunction==b.depthFunction && a.cullFace==b.cullFace &&
        a.frontFace==b.frontFace && a.colorWriteMasks==b.colorWriteMasks;
}
struct ImpostorMaterialPbrDraw
{
    ImpostorMaterialRasterState state;
    std::uint16_t node=0;
    Id physicalSerial=0; // bank-local physical serial
    std::uint32_t firstIndex=0,indexCount=0; // original GL index-element interval
};
struct ImpostorMaterialLegacyDraw
{
    ImpostorMaterialRasterState state;
    std::uint16_t node=0;
    Id physicalSerial=0;
    std::uint32_t firstIndex=0,indexCount=0;
    unsigned pass=0; // Actual LLDrawPoolMaterials slot, including its rigged half.
};
struct ImpostorMaterialSourceEvent
{
    ImpostorMaterialSourceBank bank=ImpostorMaterialSourceBank::Simple;
    std::size_t draw=0;
};
struct ImpostorMaterialSourcePhysical
{
    ImpostorMaterialSourceBank bank=ImpostorMaterialSourceBank::Simple;
    Id serial=0,bankSerial=0;
    std::uint32_t firstIndex=0,indexCount=0;
    std::size_t firstEvent=0,eventCount=0,nodeCount=0;
};
struct ImpostorMaterialSourceCensus
{
    bool complete=false;
    std::size_t physicalDraws=0,nativeRuns=0,rootCount=0,nodeCount=0;
    std::size_t staticRuns=0,riggedRuns=0,maskRuns=0,pbrRuns=0,legacyRuns=0;
    std::array<std::size_t,24> legacyPassRuns{};
    std::array<std::size_t,2> fullbrightPhysicalDraws{},fullbrightNativeRuns{},fullbrightCrossNodePhysicalDraws{},fullbrightPhysicalNodeMemberships{};
    std::array<std::array<std::size_t,4>,2> fullbrightPhaseRuns{};
    std::array<std::size_t,2> alphaPhysicalDraws{},alphaNativeRuns{},alphaCrossNodePhysicalDraws{},alphaPhysicalNodeMemberships{};
    std::array<std::array<std::size_t,2>,2> alphaPhaseRuns{};
    std::size_t crossNodePhysicalDraws=0,physicalNodeMemberships=0;
};

// A distinct source profile. The historical Mesh packet still means exactly
// SIMPLE/MASK with three material planes; this profile owns typed material banks
// and a complete physical/event tape over their common D24 raster.
struct ImpostorMaterialSourcePacket
{
    static constexpr std::size_t maxDraws=64,maxTextures=32,maxNodes=128;
    ImpostorMeshSourcePacket simple;
    PbrMeshSnapshot opaque,mask;
    GrassFrameView opaqueView,maskView;
    std::vector<ImpostorMaterialPbrDraw> opaqueDraws,maskDraws;
    LegacyMaterialSnapshot legacy;
    GrassFrameView legacyView;
    std::vector<ImpostorMaterialLegacyDraw> legacyDraws;
    std::array<ImpostorMaterialFullbrightPost,2> fullbrightPost;
    std::array<ImpostorMaterialAlphaPost,2> alphaPost;
    std::vector<ImpostorMeshSourceNode> nodes;
    std::vector<ImpostorMaterialSourceEvent> events;
    std::vector<ImpostorMaterialSourcePhysical> physical;
    AvatarSnapshot avatar;
    AvatarFrameView avatarView;
    ImpostorDepthCamera depthCamera;
    ImpostorMaterialSourceCensus census;

    bool hasAvatar() const {return avatar.ready();}
    bool hasFullbrightPost() const {return !fullbrightPost[0].neutral() || !fullbrightPost[1].neutral();}
    bool hasAlphaPost() const {return !alphaPost[0].neutral() || !alphaPost[1].neutral();}
    std::size_t postPhysicalDraws() const {return fullbrightPost[0].physical.size()+fullbrightPost[1].physical.size()+alphaPost[0].physical.size()+alphaPost[1].physical.size();}
    std::size_t postRunCount() const {return fullbrightPost[0].draws.size()+fullbrightPost[1].draws.size()+alphaPost[0].runCount()+alphaPost[1].runCount();}
    std::size_t allPhysicalDraws() const {return physical.size()+postPhysicalDraws();}
    std::size_t allRunCount() const {return simple.draws.size()+opaque.draws().size()+mask.draws().size()+legacy.draws().size()+postRunCount();}
    Id frame() const {return simple.geometry.ready()?simple.frame():legacy.ready()?legacy.identity().frame:opaque.ready()?opaque.identity().frame:mask.ready()?mask.identity().frame:fullbrightPost[0].snapshot.ready()?fullbrightPost[0].snapshot.identity().frame:alphaPost[0].frame();}
    Extent extent() const {return depthCamera.extent;}
    ImpostorAvatarRasterSelection rasterSelection() const {return {ImpostorAvatarRasterMode::DepthOnlyMirrored,0};}
    static bool emptyPbr(const PbrMeshSnapshot& bank) {
        return !bank.ready() && bank.vertices().empty() && bank.indices().empty() && bank.draws().empty() && bank.textures().empty();
    }
    static bool emptyLegacy(const LegacyMaterialSnapshot& bank) {
        return !bank.ready() && bank.vertices().empty() && bank.indices().empty() && bank.draws().empty() &&
            bank.textures().empty() && bank.samplerTextureIndices().empty();
    }
    static bool emptyView(const GrassFrameView& view) {
        return !view.width && !view.height && view.matrices.empty() &&
            std::all_of(view.clear.begin(),view.clear.end(),[](float value){return value==0;});
    }
    static bool emptyAvatar(const AvatarSnapshot& bank,const AvatarFrameView& view) {
        return !bank.ready() && bank.vertices().empty() && bank.indices().empty() && bank.draws().empty() &&
            bank.states().empty() && bank.textures().empty() && bank.samplerTextureIndices().empty() &&
            !view.width && !view.height && view.matrices.empty() &&
            std::all_of(view.clear.begin(),view.clear.end(),[](float value){return value==0;});
    }
    bool neutral() const {
        const auto zero=[](const auto& values){for(auto value:values)if(value!=0)return false;return true;};
        return simple.neutral() && emptyPbr(opaque) && emptyPbr(mask) && emptyView(opaqueView) && emptyView(maskView) &&
            emptyLegacy(legacy) && emptyView(legacyView) && legacyDraws.empty() && fullbrightPost[0].neutral() && fullbrightPost[1].neutral() && alphaPost[0].neutral() && alphaPost[1].neutral() &&
            opaqueDraws.empty() && maskDraws.empty() && nodes.empty() && events.empty() && physical.empty() &&
            emptyAvatar(avatar,avatarView) && !depthCamera.enabled && !depthCamera.frame && !depthCamera.extent.width &&
            !depthCamera.extent.height && zero(depthCamera.projection) && zero(depthCamera.view) &&
            zero(depthCamera.coordinateOrigin) && zero(depthCamera.anchor) && !census.complete &&
            !census.physicalDraws && !census.nativeRuns && !census.rootCount && !census.nodeCount &&
            !census.staticRuns && !census.riggedRuns && !census.maskRuns && !census.pbrRuns && !census.legacyRuns && zero(census.legacyPassRuns) &&
            !census.crossNodePhysicalDraws && !census.physicalNodeMemberships && zero(census.fullbrightPhysicalDraws) &&
            zero(census.fullbrightNativeRuns) && zero(census.fullbrightCrossNodePhysicalDraws) && zero(census.fullbrightPhysicalNodeMemberships) &&
            zero(census.fullbrightPhaseRuns[0]) && zero(census.fullbrightPhaseRuns[1]) && zero(census.alphaPhysicalDraws) &&
            zero(census.alphaNativeRuns) && zero(census.alphaCrossNodePhysicalDraws) && zero(census.alphaPhysicalNodeMemberships) &&
            zero(census.alphaPhaseRuns[0]) && zero(census.alphaPhaseRuns[1]);
    }
    bool valid() const {
        const auto size=extent();
        const bool hasSimple=simple.geometry.ready();
        if(!census.complete || !frame() || !depthCamera.enabled || !depthCamera.validFor(frame(),size) ||
           !size.width || !size.height || size.width>512 || size.height>512 ||
           (!opaque.ready() && !mask.ready() && !legacy.ready() && !hasFullbrightPost() && !hasAlphaPost()) || nodes.empty() || nodes.size()>maxNodes ||
           census.nodeCount!=nodes.size() || (!hasFullbrightPost() && !hasAlphaPost() && physical.empty()) || allPhysicalDraws()>maxDraws ||
           census.physicalDraws!=physical.size()) return false;
        const auto runs=simple.draws.size()+opaque.draws().size()+mask.draws().size()+legacy.draws().size();
        if(!allRunCount() || allRunCount()>maxDraws || census.nativeRuns!=runs || events.size()!=runs+avatar.draws().size() ||
           simple.geometry.textures().size()+opaque.textures().size()+mask.textures().size()+legacy.textures().size()+
               fullbrightPost[0].snapshot.textures().size()+fullbrightPost[1].snapshot.textures().size()+
               alphaPost[0].textureCount()+alphaPost[1].textureCount()>maxTextures) return false;
        std::size_t roots=0;
        for(std::size_t at=0;at<nodes.size();++at) {
            const auto& node=nodes[at];
            if(!node.resource || node.resource==invalidCompletion || !node.revision || node.revision==invalidCompletion) return false;
            if(node.parent==ImpostorMeshSourceNode::noParent)++roots;else if(node.parent>=at)return false;
            for(std::size_t before=0;before<at;++before)if(nodes[before].resource==node.resource)return false;
        }
        if(!roots || roots!=census.rootCount) return false;
        if(hasSimple) {
            if(!simple.valid() || simple.hasAvatar() || simple.frame()!=frame() || simple.extent().width!=size.width ||
               simple.extent().height!=size.height || simple.nodes.size()!=nodes.size() ||
               simple.depthCamera.projection!=depthCamera.projection || simple.depthCamera.view!=depthCamera.view ||
               simple.depthCamera.coordinateOrigin!=depthCamera.coordinateOrigin || simple.depthCamera.anchor!=depthCamera.anchor) return false;
            for(std::size_t at=0;at<nodes.size();++at)if(simple.nodes[at].resource!=nodes[at].resource ||
                simple.nodes[at].revision!=nodes[at].revision || simple.nodes[at].parent!=nodes[at].parent)return false;
        } else if(!simple.neutral())return false;
        const Id epoch=hasSimple?simple.geometry.identity().epoch:legacy.ready()?legacy.identity().epoch:opaque.ready()?opaque.identity().epoch:mask.ready()?mask.identity().epoch:fullbrightPost[0].snapshot.ready()?fullbrightPost[0].snapshot.identity().epoch:alphaPost[0].epoch();
        if(legacy.ready()) {
            if(legacy.identity().frame!=frame() || legacy.identity().epoch!=epoch ||
               !legacyView.valid(legacy.draws().size()) || legacyView.width!=size.width || legacyView.height!=size.height ||
               legacyDraws.size()!=legacy.draws().size())return false;
            for(float value:legacyView.clear)if(value!=0)return false;
            unsigned previous=0;
            for(std::size_t at=0;at<legacy.draws().size();++at) {
                const auto& draw=legacy.draws()[at];const auto& pose=legacyView.matrices[at];const auto& proof=legacyDraws[at];
                const auto& material=draw.material;const bool masked=material.alphaMode==LegacyMaterialAlphaMode::AlphaMask;
                const bool emissive=material.alphaMode==LegacyMaterialAlphaMode::Emissive;
                const unsigned pass=(draw.skinned?12u:0u)+(material.hasNormalMap?6u:0u)+(material.hasSpecularMap?3u:0u)+(masked?1u:emissive?2u:0u);
                if((material.alphaMode!=LegacyMaterialAlphaMode::Opaque && !masked && !emissive) ||
                   (material.emissiveBrightness!=0.f && material.emissiveBrightness!=1.f) ||
                   (masked && material.emissiveBrightness!=0.f) ||
                   (masked && !(material.minimumAlpha>=0.f && material.minimumAlpha<=1.f)) ||
                   proof.pass>=24 || proof.pass!=pass || (at && proof.pass<previous) ||
                   !proof.state.valid() || proof.node>=nodes.size() || !proof.physicalSerial || !proof.indexCount ||
                   proof.indexCount%3 || proof.indexCount!=draw.indexCount || draw.skinned!=!pose.skin.joints.empty() ||
                   pose.modelView[12]!=0 || pose.modelView[13]!=0 || pose.modelView[14]!=0 || pose.modelView[15]!=1 ||
                   !impostorDepthMatrixMatches(pose.modelViewProjection,draw.skinned?depthCamera.projection:impostorDepthMultiply(depthCamera.projection,pose.modelView)))return false;
                previous=proof.pass;
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex) {
                    const auto& input=legacy.vertices()[vertex];GrassVertex value;value.position=input.position;value.normal=input.normal;value.weights=input.weights;
                    if(!validImpostorMeshSourceVertex(value,pose,draw.skinned))return false;
                    if(material.hasNormalMap) {
                        value.normal={{input.tangent[0],input.tangent[1],input.tangent[2]}};
                        if(!validImpostorMeshSourceVertex(value,pose,draw.skinned))return false;
                    }
                }
            }
        } else if(!emptyLegacy(legacy) || !emptyView(legacyView) || !legacyDraws.empty())return false;
        const auto checkPbr=[&](const PbrMeshSnapshot& bank,const GrassFrameView& view,
            const std::vector<ImpostorMaterialPbrDraw>& draws,PbrMeshMode mode) {
            if(!bank.ready())return emptyPbr(bank) && emptyView(view) && draws.empty();
            if(bank.mode()!=mode || bank.identity().frame!=frame() || bank.identity().epoch!=epoch ||
               !view.valid(bank.draws().size()) || view.width!=size.width || view.height!=size.height || draws.size()!=bank.draws().size())return false;
            for(float value:view.clear)if(value!=0)return false;
            bool rigged=false;
            for(std::size_t at=0;at<draws.size();++at) {
                const auto& draw=bank.draws()[at];const auto& pose=view.matrices[at];const auto& proof=draws[at];
                if(!proof.state.valid() || proof.node>=nodes.size() || !proof.physicalSerial || !proof.indexCount ||
                   proof.indexCount%3 || proof.indexCount!=draw.indexCount || draw.skinned!=!pose.skin.joints.empty() ||
                   (rigged&&!draw.skinned) || pose.modelView[12]!=0 || pose.modelView[13]!=0 || pose.modelView[14]!=0 || pose.modelView[15]!=1 ||
                   !impostorDepthMatrixMatches(pose.modelViewProjection,draw.skinned?depthCamera.projection:impostorDepthMultiply(depthCamera.projection,pose.modelView)))return false;
                rigged|=draw.skinned;
                if(mode==PbrMeshMode::Opaque?draw.material.minimumAlpha!=-1.f:
                   !(draw.material.minimumAlpha>=0 && draw.material.minimumAlpha<=1))return false;
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex) {
                    const auto& input=bank.vertices()[vertex];GrassVertex value;value.position=input.position;value.normal=input.normal;value.weights=input.weights;
                    if(!validImpostorMeshSourceVertex(value,pose,draw.skinned))return false;
                    value.normal={{input.tangent[0],input.tangent[1],input.tangent[2]}};
                    if(!validImpostorMeshSourceVertex(value,pose,draw.skinned))return false;
                }
            }return true;
        };
        if(!checkPbr(opaque,opaqueView,opaqueDraws,PbrMeshMode::Opaque) || !checkPbr(mask,maskView,maskDraws,PbrMeshMode::AlphaMask))return false;
        if(hasAvatar()) {
            if(avatar.identity().frame!=frame() || avatar.identity().epoch!=epoch ||
               !avatarView.valid(avatar.draws().size()) || avatarView.width!=size.width || avatarView.height!=size.height ||
               selectImpostorAvatarSourceRaster(avatar,avatarView).mode==ImpostorAvatarRasterMode::Disabled)return false;
            for(float value:avatarView.clear)if(value!=0)return false;
            bool body=false,transparent=false;
            for(std::size_t at=0;at<avatar.draws().size();++at) {
                const auto& draw=avatar.draws()[at];const auto& state=avatar.states()[at];const auto& pose=avatarView.matrices[at];
                if(draw.body!=pose.body || (body&&!draw.body) || (transparent&&draw.body&&!state.transparentBody) ||
                   !state.valid() || state.scope!=AvatarDrawScope::ImpostorGeneration || !state.depthTest || !state.depthWrite ||
                   state.depthFunction!=0x0203 || (!draw.body&&(state.blendEnabled||state.transparentBody)) ||
                   (draw.body&&state.blendEnabled&&!state.transparentBody) || !validImpostorAvatarRasterProjection(pose))return false;
                body|=draw.body;transparent|=state.transparentBody;
                if(draw.body&&!impostorDepthMatrixMatches(pose.modelViewProjection,depthCamera.projection))return false;
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                    if(!validAvatarTransformedVertex(avatar.vertices()[vertex],pose))return false;
            }
        } else if(!emptyAvatar(avatar,avatarView))return false;
        std::array<std::size_t,5> next{};std::size_t staticRuns=0,riggedRuns=0,maskRuns=0,pbrRuns=0,legacyRuns=0;unsigned priorPhase=0;
        std::array<std::size_t,24> legacyPassRuns{};
        for(std::size_t at=0;at<events.size();++at) {
            const auto& event=events[at];const auto bank=static_cast<unsigned>(event.bank);if(bank>=5 || event.draw!=next[bank]++)return false;
            unsigned phase=0;bool skinned=false;
            if(event.bank==ImpostorMaterialSourceBank::Simple) {
                if(event.draw>=simple.draws.size())return false;skinned=simple.geometry.draws()[event.draw].skinned;
                const bool masked=simple.draws[event.draw].family==ImpostorMeshSourceFamily::Mask;phase=(masked?30u:0u)+(skinned?1u:0u);maskRuns+=masked;
            } else if(event.bank==ImpostorMaterialSourceBank::Legacy) {
                if(event.draw>=legacy.draws().size())return false;const auto& draw=legacy.draws()[event.draw];
                const auto pass=legacyDraws[event.draw].pass;skinned=draw.skinned;phase=2u+pass;
                maskRuns+=draw.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask;++legacyRuns;++legacyPassRuns[pass];
            } else if(event.bank==ImpostorMaterialSourceBank::Avatar) {
                if(event.draw>=avatar.draws().size())return false;const auto& draw=avatar.draws()[event.draw];
                phase=32u+(draw.body?1u:0u)+(avatar.states()[event.draw].transparentBody?1u:0u);
            } else {
                const bool masked=event.bank==ImpostorMaterialSourceBank::Mask;const auto& bankData=masked?mask:opaque;
                if(event.draw>=bankData.draws().size())return false;skinned=bankData.draws()[event.draw].skinned;phase=(masked?28u:26u)+(skinned?1u:0u);maskRuns+=masked;++pbrRuns;
            }
            if(at&&phase<priorPhase)return false;priorPhase=phase;
            if(event.bank!=ImpostorMaterialSourceBank::Avatar){staticRuns+=!skinned;riggedRuns+=skinned;}
        }
        if(next[0]!=simple.draws.size() || next[1]!=opaque.draws().size() || next[2]!=mask.draws().size() || next[3]!=avatar.draws().size() || next[4]!=legacy.draws().size() ||
           staticRuns!=census.staticRuns || riggedRuns!=census.riggedRuns || maskRuns!=census.maskRuns || pbrRuns!=census.pbrRuns ||
           legacyRuns!=census.legacyRuns || legacyPassRuns!=census.legacyPassRuns)return false;
        std::array<std::size_t,maxNodes> memberships{};std::array<Id,5> serials{};std::size_t nextEvent=0,cross=0,totalMemberships=0;
        for(std::size_t at=0;at<physical.size();++at) {
            const auto& call=physical[at];const auto bank=static_cast<unsigned>(call.bank);
            if(bank>=5 || call.bank==ImpostorMaterialSourceBank::Avatar || call.serial!=at+1 || call.bankSerial!=++serials[bank] || !call.indexCount || call.indexCount%3 ||
               call.firstEvent!=nextEvent || !call.eventCount || call.eventCount>runs-nextEvent ||
               !call.nodeCount || call.nodeCount>nodes.size() || call.indexCount>(std::numeric_limits<std::uint32_t>::max)()-call.firstIndex)return false;
            std::array<bool,maxNodes> seen{};std::size_t distinct=0;auto cursor=call.firstIndex;const auto end=cursor+call.indexCount;
            for(std::size_t run=0;run<call.eventCount;++run) {
                const auto& event=events[nextEvent+run];if(event.bank!=call.bank)return false;
                std::uint16_t node=0;std::uint32_t first=0,count=0;
                if(call.bank==ImpostorMaterialSourceBank::Simple) {
                    if(simple.physical.empty() || call.bankSerial>simple.physical.size())return false;
                    const auto& original=simple.physical[static_cast<std::size_t>(call.bankSerial-1)];
                    if(original.firstIndex!=call.firstIndex || original.indexCount!=call.indexCount || original.runCount!=call.eventCount ||
                       original.firstRun+run!=event.draw || original.nodeCount!=call.nodeCount)return false;
                    const auto& proof=simple.draws[event.draw];const auto& span=simple.runSpans[event.draw];
                    if(proof.physicalSerial!=call.bankSerial)return false;node=proof.node;first=span.firstIndex;count=span.indexCount;
                } else if(call.bank==ImpostorMaterialSourceBank::Legacy) {
                    const auto& part=legacyDraws[event.draw];
                    if(part.physicalSerial!=call.bankSerial)return false;node=part.node;first=part.firstIndex;count=part.indexCount;
                    const auto head=events[nextEvent].draw;
                    if(run && (part.pass!=legacyDraws[head].pass ||
                       !sameImpostorMaterialRasterState(part.state,legacyDraws[head].state) ||
                       !sameImpostorMeshSourcePose(legacyView.matrices[event.draw],legacyView.matrices[head]) ||
                       legacy.draws()[event.draw].skinned!=legacy.draws()[head].skinned ||
                       legacy.draws()[event.draw].textureMatrix!=legacy.draws()[head].textureMatrix ||
                       !sameLegacyMaterialMaterial(legacy.draws()[event.draw].material,legacy.draws()[head].material) ||
                       legacy.draws()[event.draw].textureIndices!=legacy.draws()[head].textureIndices))return false;
                } else {
                    const bool masked=call.bank==ImpostorMaterialSourceBank::Mask;const auto& proof=masked?maskDraws:opaqueDraws;
                    const auto& views=masked?maskView:opaqueView;const auto& data=masked?mask:opaque;const auto& part=proof[event.draw];
                    if(part.physicalSerial!=call.bankSerial)return false;node=part.node;first=part.firstIndex;count=part.indexCount;
                    const auto head=events[nextEvent].draw;
                    if(run && (!sameImpostorMaterialRasterState(part.state,proof[head].state) ||
                       !sameImpostorMeshSourcePose(views.matrices[event.draw],views.matrices[head]) ||
                       data.draws()[event.draw].skinned!=data.draws()[head].skinned ||
                       data.draws()[event.draw].textureMatrix!=data.draws()[head].textureMatrix ||
                       !samePbrMeshMaterial(data.draws()[event.draw].material,data.draws()[head].material) ||
                       data.draws()[event.draw].textureIndices!=data.draws()[head].textureIndices))return false;
                }
                if(node>=nodes.size() || first!=cursor || count>end-cursor)return false;cursor+=count;
                if(!seen[node]){seen[node]=true;++distinct;++memberships[node];}
            }
            if(cursor!=end || distinct!=call.nodeCount)return false;
            nextEvent+=call.eventCount;cross+=distinct>1;totalMemberships+=distinct;
        }
        if(nextEvent!=runs || cross!=census.crossNodePhysicalDraws || totalMemberships!=census.physicalNodeMemberships)return false;
        if(hasFullbrightPost()) {
            if(fullbrightPost[0].neutral() || fullbrightPost[1].neutral())return false;
            for(unsigned sweep=0;sweep<2;++sweep) {
                std::array<std::size_t,4> phases{};std::size_t postCross=0,postMemberships=0;
                const auto& post=fullbrightPost[sweep];
                if(!post.valid(frame(),epoch,size,depthCamera,nodes,memberships,phases,postCross,postMemberships) ||
                   census.fullbrightPhysicalDraws[sweep]!=post.physical.size() || census.fullbrightNativeRuns[sweep]!=post.draws.size() ||
                   census.fullbrightPhaseRuns[sweep]!=phases || census.fullbrightCrossNodePhysicalDraws[sweep]!=postCross ||
                   census.fullbrightPhysicalNodeMemberships[sweep]!=postMemberships)return false;
            }
        } else {
            for(unsigned sweep=0;sweep<2;++sweep) {
                if(census.fullbrightPhysicalDraws[sweep] || census.fullbrightNativeRuns[sweep] ||
                   census.fullbrightCrossNodePhysicalDraws[sweep] || census.fullbrightPhysicalNodeMemberships[sweep])return false;
                for(auto value:census.fullbrightPhaseRuns[sweep])if(value)return false;
            }
        }
        if(hasAlphaPost()) {
            if(alphaPost[0].neutral() || alphaPost[1].neutral())return false;
            if(alphaPost[0].litInputs.enabled && alphaPost[1].litInputs.enabled &&
               !alphaPost[0].litInputs.nativeInputs.samePublication(alphaPost[1].litInputs.nativeInputs))return false;
            for(unsigned sweep=0;sweep<2;++sweep) {
                std::array<std::size_t,2> phases{};std::size_t postCross=0,postMemberships=0;
                const auto& post=alphaPost[sweep];
                if(!post.valid(frame(),epoch,size,depthCamera,sweep,nodes,memberships,phases,postCross,postMemberships) ||
                   census.alphaPhysicalDraws[sweep]!=post.physical.size() || census.alphaNativeRuns[sweep]!=post.runCount() ||
                   census.alphaPhaseRuns[sweep]!=phases || census.alphaCrossNodePhysicalDraws[sweep]!=postCross ||
                   census.alphaPhysicalNodeMemberships[sweep]!=postMemberships)return false;
            }
        } else {
            for(unsigned sweep=0;sweep<2;++sweep) {
                if(census.alphaPhysicalDraws[sweep] || census.alphaNativeRuns[sweep] ||
                   census.alphaCrossNodePhysicalDraws[sweep] || census.alphaPhysicalNodeMemberships[sweep])return false;
                for(auto value:census.alphaPhaseRuns[sweep])if(value)return false;
            }
        }
        for(std::size_t at=0;at<nodes.size();++at)if(nodes[at].physicalDraws!=memberships[at])return false;
        return true;
    }
    std::uint32_t triangleBase(std::size_t eventIndex) const {
        std::uint64_t first=1;
        for(std::size_t at=0;at<events.size();++at) {
            if(at==eventIndex)return first<=16777216?static_cast<std::uint32_t>(first):0;
            const auto& event=events[at];
            if(event.bank==ImpostorMaterialSourceBank::Simple)first+=simple.geometry.draws()[event.draw].indexCount/3;
            else if(event.bank==ImpostorMaterialSourceBank::Opaque)first+=opaque.draws()[event.draw].indexCount/3;
            else if(event.bank==ImpostorMaterialSourceBank::Mask)first+=mask.draws()[event.draw].indexCount/3;
            else if(event.bank==ImpostorMaterialSourceBank::Legacy)first+=legacy.draws()[event.draw].indexCount/3;
        }return 0;
    }
    std::uint32_t fullbrightTriangleBase(unsigned sweep,std::size_t drawIndex) const {
        if(sweep>=2 || drawIndex>=fullbrightPost[sweep].draws.size())return 0;
        std::uint64_t first=1;
        for(const auto& draw:simple.geometry.draws())first+=draw.indexCount/3;
        for(const auto& draw:opaque.draws())first+=draw.indexCount/3;
        for(const auto& draw:mask.draws())first+=draw.indexCount/3;
        for(const auto& draw:legacy.draws())first+=draw.indexCount/3;
        for(unsigned pass=0;pass<=sweep;++pass) {
            for(std::size_t at=0;at<fullbrightPost[pass].snapshot.draws().size();++at) {
                if(pass==sweep && at==drawIndex)return first<=16777216?static_cast<std::uint32_t>(first):0;
                first+=fullbrightPost[pass].snapshot.draws()[at].indexCount/3;
            }
            for(std::size_t at=0;at<alphaPost[pass].runCount();++at)first+=alphaPost[pass].eventIndexCount(at)/3;
        }
        return 0;
    }
    std::uint32_t alphaTriangleBase(unsigned sweep,std::size_t drawIndex) const {
        if(sweep>=2 || drawIndex>=alphaPost[sweep].draws.size())return 0;
        for(std::size_t at=0;at<alphaPost[sweep].runCount();++at){const auto e=alphaPost[sweep].event(at);
            if(e.bank==ImpostorMaterialAlphaBank::Simple && e.draw==drawIndex)return alphaEventTriangleBase(sweep,at);}
        return 0;
    }
    std::uint32_t alphaEventTriangleBase(unsigned sweep,std::size_t eventIndex) const {
        if(sweep>=2 || eventIndex>=alphaPost[sweep].runCount())return 0;
        std::uint64_t first=1;
        for(const auto& draw:simple.geometry.draws())first+=draw.indexCount/3;
        for(const auto& draw:opaque.draws())first+=draw.indexCount/3;
        for(const auto& draw:mask.draws())first+=draw.indexCount/3;
        for(const auto& draw:legacy.draws())first+=draw.indexCount/3;
        // Primitive ownership follows actual FB0/Alpha0/FB1/Alpha1 order.
        // Existing packets without alpha retain their original fullbright IDs.
        for(unsigned pass=0;pass<=sweep;++pass) {
            for(const auto& draw:fullbrightPost[pass].snapshot.draws())first+=draw.indexCount/3;
            for(std::size_t at=0;at<alphaPost[pass].runCount();++at) {
                if(pass==sweep && at==eventIndex)return first<=16777216?static_cast<std::uint32_t>(first):0;
                first+=alphaPost[pass].eventIndexCount(at)/3;
            }
        }
        return 0;
    }
    bool dynamicBytes(std::uint64_t& bytes) const {
        bytes=0;const auto add=[&](std::uint64_t count,std::uint64_t unit=1) {
            if(unit&&count>((std::numeric_limits<std::uint64_t>::max)()-bytes)/unit)return false;bytes+=count*unit;return true;};
        const auto textures=[&](const auto& values){for(const auto& texture:values){if(!add(texture.mips.size(),sizeof(SkyTextureMip)))return false;for(const auto& mip:texture.mips)if(!add(mip.bytes.size()))return false;}return true;};
        const auto poses=[&](const GrassFrameView& view){if(!add(view.matrices.size(),sizeof(GrassDrawMatrices)))return false;for(const auto& pose:view.matrices)if(!add(pose.skin.joints.size(),sizeof(std::array<float,12>)))return false;return true;};
        const auto pbr=[&](const PbrMeshSnapshot& bank,const GrassFrameView& view,const auto& draws){return add(bank.vertices().size(),sizeof(PbrMeshVertex)) &&
            add(bank.indices().size(),sizeof(std::uint32_t)) && add(bank.draws().size(),sizeof(PbrMeshDraw)) &&
            add(bank.textures().size(),sizeof(SkyTextureSnapshot)) && textures(bank.textures()) && poses(view) && add(draws.size(),sizeof(ImpostorMaterialPbrDraw));};
        if(!add(simple.geometry.vertices().size(),sizeof(GrassVertex)) || !add(simple.geometry.indices().size(),sizeof(std::uint32_t)) ||
           !add(simple.geometry.draws().size(),sizeof(GrassDraw)) || !add(simple.geometry.textures().size(),sizeof(SkyTextureSnapshot)) ||
           !textures(simple.geometry.textures()) || !poses(simple.view) || !add(simple.draws.size(),sizeof(ImpostorMeshSourceDraw)) ||
           !add(simple.nodes.size(),sizeof(ImpostorMeshSourceNode)) || !add(simple.physical.size(),sizeof(ImpostorMeshSourcePhysical)) ||
           !add(simple.runSpans.size(),sizeof(ImpostorMeshSourceRunSpan)) ||
           !pbr(opaque,opaqueView,opaqueDraws) || !pbr(mask,maskView,maskDraws) ||
           !add(legacy.vertices().size(),sizeof(LegacyMaterialVertex)) || !add(legacy.indices().size(),sizeof(std::uint32_t)) ||
           !add(legacy.draws().size(),sizeof(LegacyMaterialDraw)) || !add(legacy.textures().size(),sizeof(SkyTextureSnapshot)) ||
           !textures(legacy.textures()) || !add(legacy.samplerTextureIndices().size(),sizeof(std::uint32_t)) ||
           !poses(legacyView) || !add(legacyDraws.size(),sizeof(ImpostorMaterialLegacyDraw)) || !add(nodes.size(),sizeof(ImpostorMeshSourceNode)) ||
           !add(events.size(),sizeof(ImpostorMaterialSourceEvent)) || !add(physical.size(),sizeof(ImpostorMaterialSourcePhysical)) ||
           !add(avatar.vertices().size(),sizeof(AvatarVertex)) || !add(avatar.indices().size(),sizeof(std::uint32_t)) ||
           !add(avatar.draws().size(),sizeof(AvatarDraw)) || !add(avatar.states().size(),sizeof(AvatarDrawState)) ||
           !add(avatar.textures().size(),sizeof(SkyTextureSnapshot)) || !textures(avatar.textures()) ||
           !add(avatar.samplerTextureIndices().size(),sizeof(std::uint32_t)) || !add(avatarView.matrices.size(),sizeof(AvatarDrawMatrices)))return false;
        for(const auto& post:fullbrightPost) {
            if(!add(post.snapshot.vertices().size(),sizeof(FullbrightVertex)) || !add(post.snapshot.indices().size(),sizeof(std::uint32_t)) ||
               !add(post.snapshot.draws().size(),sizeof(FullbrightDraw)) || !add(post.snapshot.states().size(),sizeof(FullbrightDrawState)) ||
               !add(post.snapshot.textures().size(),sizeof(SkyTextureSnapshot)) || !textures(post.snapshot.textures()) ||
               !add(post.snapshot.samplerTextureIndices().size(),sizeof(std::uint32_t)) || !poses(post.view) ||
               !add(post.draws.size(),sizeof(ImpostorMaterialFullbrightDraw)) || !add(post.physical.size(),sizeof(ImpostorMaterialFullbrightPhysical)))return false;
        }
        for(const auto& post:alphaPost) {
            if(!add(post.snapshot.vertices().size(),sizeof(FullbrightVertex)) || !add(post.snapshot.indices().size(),sizeof(std::uint32_t)) ||
               !add(post.snapshot.draws().size(),sizeof(FullbrightDraw)) || !add(post.snapshot.states().size(),sizeof(FullbrightDrawState)) ||
               !add(post.snapshot.textures().size(),sizeof(SkyTextureSnapshot)) || !textures(post.snapshot.textures()) ||
               !add(post.snapshot.samplerTextureIndices().size(),sizeof(std::uint32_t)) || !poses(post.view) ||
               !add(post.draws.size(),sizeof(ImpostorMaterialAlphaDraw)) || !add(post.physical.size(),sizeof(ImpostorMaterialFullbrightPhysical)))return false;
            const auto litBank=[&](const auto& bank,const GrassFrameView& view,const auto& proofs,std::size_t vertexSize,std::size_t drawSize) {
                return add(bank.vertices().size(),vertexSize) && add(bank.indices().size(),sizeof(std::uint32_t)) && add(bank.draws().size(),drawSize) &&
                    add(bank.textures().size(),sizeof(SkyTextureSnapshot)) && textures(bank.textures()) &&
                    add(bank.samplerTextureIndices().size(),sizeof(std::uint32_t)) && poses(view) && add(proofs.size(),sizeof(ImpostorMaterialLitAlphaDraw));
            };
            if(!litBank(post.legacy,post.legacyView,post.legacyDraws,sizeof(LegacyMaterialVertex),sizeof(LegacyAlphaDraw)) ||
               !litBank(post.pbr,post.pbrView,post.pbrDraws,sizeof(PbrMeshVertex),sizeof(PbrAlphaDraw)) ||
               !add(post.events.size(),sizeof(ImpostorMaterialAlphaEvent)) || !textures(post.litInputs.skyFaces) ||
               !textures(std::array<SkyTextureSnapshot,2>{{post.litInputs.brdf,post.litInputs.legacyLightFunc}}) ||
               !textures(std::array<SkyTextureSnapshot,2>{{post.litInputs.modernPbr.brdf,post.litInputs.modernPbr.legacyLightFunc}}) ||
               !add(post.litInputs.nativeInputs.retainedCpuBytes(),1))return false;
        }
        // Count hidden malformed legacy bank payloads too: admission callers may
        // charge a packet before its final valid() result is known.
        if(!add(simple.avatar.vertices().size(),sizeof(AvatarVertex)) || !add(simple.avatar.indices().size(),sizeof(std::uint32_t)) ||
           !add(simple.avatar.draws().size(),sizeof(AvatarDraw)) || !add(simple.avatar.states().size(),sizeof(AvatarDrawState)) ||
           !add(simple.avatar.textures().size(),sizeof(SkyTextureSnapshot)) || !textures(simple.avatar.textures()) ||
           !add(simple.avatar.samplerTextureIndices().size(),sizeof(std::uint32_t)) || !add(simple.avatarView.matrices.size(),sizeof(AvatarDrawMatrices)))return false;
        return true;
    }
};
}
