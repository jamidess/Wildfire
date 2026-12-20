// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_impostor_fullbright_post.h"
#include "firedodo_native_impostor_material_alpha_lighting.h"

namespace firedodo_native
{
enum class ImpostorAlphaPostMode { Ordinary,Fullbright };
struct ImpostorAlphaPostParameters
{
    ImpostorAlphaPostMode mode=ImpostorAlphaPostMode::Ordinary;
    std::array<float,4> waterPlane{};
    float waterSign=1.f;
    std::int32_t classicMode=0;
    float mirrorFlag=0.f;
    bool valid() const {
        if(mode!=ImpostorAlphaPostMode::Ordinary && mode!=ImpostorAlphaPostMode::Fullbright)return false;
        if(!std::isfinite(waterSign) || waterSign==0 || mirrorFlag!=0.f)return false;
        for(float value:waterPlane)if(!std::isfinite(value))return false;
        if(mode==ImpostorAlphaPostMode::Fullbright) {
            if(waterSign!=1.f || classicMode)return false;
            for(float value:waterPlane)if(value!=0.f)return false;
        }
        return true;
    }
};
inline bool sameImpostorAlphaPostParameters(const ImpostorAlphaPostParameters& a,const ImpostorAlphaPostParameters& b)
{
    return a.mode==b.mode && a.waterPlane==b.waterPlane && a.waterSign==b.waterSign &&
        a.classicMode==b.classicMode && a.mirrorFlag==b.mirrorFlag;
}
struct ImpostorAlphaPostDrawSource
{
    FullbrightDrawSource geometry;
    ImpostorAlphaPostParameters parameters;
};
struct ImpostorMaterialAlphaDraw
{
    std::uint16_t node=0;
    Id physicalSerial=0;
    std::uint32_t firstIndex=0,indexCount=0;
    ImpostorAlphaPostParameters parameters;
};
enum class ImpostorMaterialAlphaBank { Simple,Legacy,Pbr };
struct ImpostorMaterialAlphaEvent {ImpostorMaterialAlphaBank bank=ImpostorMaterialAlphaBank::Simple;std::size_t draw=0;};
struct ImpostorMaterialLitAlphaDraw
{
    std::uint16_t node=0;Id physicalSerial=0;std::uint32_t firstIndex=0,indexCount=0;
};
inline bool validImpostorLitAlphaPostState(const AlphaBlendDrawState& value,bool skinned,unsigned sweep,bool skipScreenCopy=false)
{
    return sweep<2 && value.valid() && !value.fullbright && !value.particle && !value.useLitParticles && !value.hasLocalLights &&
        !value.avatarSkin.enabled && value.depthTest && value.depthFunction==0x0203 &&
        value.depthWrite==(skinned || sweep==1 || skipScreenCopy) && value.colorWriteMask==15 && value.blendEnabled &&
        value.blendSource==0x0302 && value.blendDestination==0x0303 && value.alphaBlendSource==0 && value.alphaBlendDestination==0x0303 &&
        value.blendEquationRgb==0x8006 && value.blendEquationAlpha==0x8006;
}
inline bool validImpostorAlphaPostState(const FullbrightDrawState& value,bool skinned,unsigned sweep,bool skipScreenCopy=false)
{
    return sweep<2 && value.valid() && value.alphaMask && value.minimumAlpha==.1f && value.depthTest &&
        value.depthFunction==0x0203 && value.depthWrite==(skinned || sweep==1 || skipScreenCopy) && value.colorWriteMask==15 &&
        value.blendEnabled && value.blendSource==0x0302 && value.blendDestination==0x0303 &&
        value.alphaBlendSource==0 && value.alphaBlendDestination==0x0303 &&
        value.blendEquationRgb==0x8006 && value.blendEquationAlpha==0x8006;
}
struct ImpostorMaterialAlphaPost
{
    FullbrightSnapshot snapshot;
    GrassFrameView view;
    std::vector<ImpostorMaterialAlphaDraw> draws;
    LegacyAlphaSnapshot legacy;GrassFrameView legacyView;std::vector<ImpostorMaterialLitAlphaDraw> legacyDraws;
    PbrAlphaSnapshot pbr;GrassFrameView pbrView;std::vector<ImpostorMaterialLitAlphaDraw> pbrDraws;
    std::vector<ImpostorMaterialAlphaEvent> events;
    ImpostorMaterialAlphaLighting litInputs;
    std::vector<ImpostorMaterialFullbrightPhysical> physical;
    std::array<bool,2> witnessedPhases{};
    bool skipScreenCopy=false;
    std::size_t runCount() const {return draws.size()+legacyDraws.size()+pbrDraws.size();}
    std::size_t textureCount() const {return snapshot.textures().size()+legacy.textures().size()+pbr.textures().size()+litInputs.textureCount();}
    Id frame() const {return snapshot.ready()?snapshot.identity().frame:legacy.ready()?legacy.identity().frame:pbr.ready()?pbr.identity().frame:0;}
    Id epoch() const {return snapshot.ready()?snapshot.identity().epoch:legacy.ready()?legacy.identity().epoch:pbr.ready()?pbr.identity().epoch:0;}
    ImpostorMaterialAlphaEvent event(std::size_t at) const {return events.empty()?ImpostorMaterialAlphaEvent{ImpostorMaterialAlphaBank::Simple,at}:events[at];}
    bool eventSkinned(std::size_t at) const {const auto e=event(at);return e.bank==ImpostorMaterialAlphaBank::Simple?snapshot.draws()[e.draw].skinned:
        e.bank==ImpostorMaterialAlphaBank::Legacy?legacy.draws()[e.draw].skinned:pbr.draws()[e.draw].skinned;}
    const GrassDrawMatrices& eventPose(std::size_t at) const {const auto e=event(at);return e.bank==ImpostorMaterialAlphaBank::Simple?view.matrices[e.draw]:
        e.bank==ImpostorMaterialAlphaBank::Legacy?legacyView.matrices[e.draw]:pbrView.matrices[e.draw];}
    ImpostorMaterialLitAlphaDraw eventProof(std::size_t at) const {const auto e=event(at);if(e.bank==ImpostorMaterialAlphaBank::Simple){const auto& p=draws[e.draw];return {p.node,p.physicalSerial,p.firstIndex,p.indexCount};}
        return e.bank==ImpostorMaterialAlphaBank::Legacy?legacyDraws[e.draw]:pbrDraws[e.draw];}
    std::uint32_t eventIndexCount(std::size_t at) const {const auto e=event(at);return e.bank==ImpostorMaterialAlphaBank::Simple?snapshot.draws()[e.draw].indexCount:
        e.bank==ImpostorMaterialAlphaBank::Legacy?legacy.draws()[e.draw].indexCount:pbr.draws()[e.draw].indexCount;}
    bool neutral() const {
        return !snapshot.ready() && snapshot.captureOrder()==FullbrightCaptureOrder::BaseStaticThenRigged &&
            snapshot.vertices().empty() && snapshot.indices().empty() && snapshot.draws().empty() && snapshot.states().empty() &&
            snapshot.textures().empty() && snapshot.samplerTextureIndices().empty() && !view.width && !view.height &&
            view.matrices.empty() && std::all_of(view.clear.begin(),view.clear.end(),[](float value){return value==0;}) &&
            draws.empty() && physical.empty() && !witnessedPhases[0] && !witnessedPhases[1] && !skipScreenCopy &&
            legacy.vertices().empty() && legacy.indices().empty() && legacy.draws().empty() && legacy.textures().empty() && legacy.samplerTextureIndices().empty() &&
            pbr.vertices().empty() && pbr.indices().empty() && pbr.draws().empty() && pbr.textures().empty() && pbr.samplerTextureIndices().empty() &&
            !legacyView.width && !legacyView.height && legacyView.matrices.empty() && !pbrView.width && !pbrView.height && pbrView.matrices.empty() &&
            std::all_of(legacyView.clear.begin(),legacyView.clear.end(),[](float v){return v==0;}) &&
            std::all_of(pbrView.clear.begin(),pbrView.clear.end(),[](float v){return v==0;}) &&
            legacyDraws.empty() && pbrDraws.empty() && events.empty() && neutralImpostorMaterialAlphaLighting(litInputs);
    }
    bool valid(Id frame,Id epoch,Extent extent,const ImpostorDepthCamera& camera,unsigned sweep,
        const std::vector<ImpostorMeshSourceNode>& nodes,std::array<std::size_t,128>& memberships,
        std::array<std::size_t,2>& phaseRuns,std::size_t& cross,std::size_t& totalMemberships) const
    {
        phaseRuns={};cross=totalMemberships=0;
        if(sweep>=2 || !witnessedPhases[0] || !witnessedPhases[1] || !runCount() || physical.empty() ||
           (!events.empty() && events.size()!=runCount()) || (events.empty() && (!legacyDraws.empty() || !pbrDraws.empty())))return false;
        const bool lit=!legacyDraws.empty() || !pbrDraws.empty();
        if(lit?!litInputs.validFor(frame):!neutralImpostorMaterialAlphaLighting(litInputs))return false;
        const auto emptyView=[](const GrassFrameView& v){return !v.width && !v.height && v.matrices.empty() &&
            std::all_of(v.clear.begin(),v.clear.end(),[](float x){return x==0;});};
        const auto checkBank=[&](const auto& bank,const GrassFrameView& v,std::size_t count) {
            if(!count)return !bank.ready() && bank.vertices().empty() && bank.indices().empty() && bank.draws().empty() &&
                bank.textures().empty() && bank.samplerTextureIndices().empty() && emptyView(v);
            if(!bank.ready() || bank.identity().frame!=frame || bank.identity().epoch!=epoch || bank.draws().size()!=count ||
               !v.valid(count) || v.width!=extent.width || v.height!=extent.height)return false;
            return std::all_of(v.clear.begin(),v.clear.end(),[](float x){return x==0;});
        };
        if(!checkBank(legacy,legacyView,legacyDraws.size()) || !checkBank(pbr,pbrView,pbrDraws.size()))return false;
        if(draws.empty()) {
            if(snapshot.ready() || !snapshot.vertices().empty() || !snapshot.indices().empty() || !snapshot.draws().empty() ||
               !snapshot.states().empty() || !snapshot.textures().empty() || !snapshot.samplerTextureIndices().empty() || !emptyView(view) ||
               snapshot.captureOrder()!=FullbrightCaptureOrder::BaseStaticThenRigged)return false;
        } else if(!snapshot.ready() || snapshot.captureOrder()!=FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic ||
           snapshot.identity().frame!=frame || snapshot.identity().epoch!=epoch || draws.size()!=snapshot.draws().size() ||
           !view.valid(draws.size()) || view.width!=extent.width || view.height!=extent.height)return false;
        for(float value:view.clear)if(value!=0)return false;
        unsigned previous=0;
        for(std::size_t at=0;at<draws.size();++at) {
            const auto& draw=snapshot.draws()[at];const auto& state=snapshot.states()[at];const auto& proof=draws[at];const auto& pose=view.matrices[at];
            const unsigned phase=draw.skinned?0u:1u;
            if(!validImpostorAlphaPostState(state,draw.skinned,sweep,skipScreenCopy) || !proof.parameters.valid() || (at && phase<previous) ||
               proof.node>=nodes.size() || !proof.physicalSerial || !proof.indexCount || proof.indexCount%3 || proof.indexCount!=draw.indexCount ||
               draw.skinned!=!pose.skin.joints.empty() || (draw.skinned && pose.skin.joints.size()!=110) ||
               pose.modelView[12]!=0 || pose.modelView[13]!=0 || pose.modelView[14]!=0 || pose.modelView[15]!=1 ||
               !impostorDepthMatrixMatches(pose.modelViewProjection,draw.skinned?camera.projection:impostorDepthMultiply(camera.projection,pose.modelView)))return false;
            previous=phase;++phaseRuns[phase];
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validImpostorFullbrightVertex(snapshot.vertices()[vertex],pose,draw.skinned))return false;
        }
        const auto litBank=[&](const auto& bank,const GrassFrameView& v) {
            for(std::size_t at=0;at<bank.draws().size();++at) {
                const auto& draw=bank.draws()[at];const auto& pose=v.matrices[at];
                if(!validImpostorLitAlphaPostState(draw.state,draw.skinned,sweep,skipScreenCopy) || !draw.hasLights || !draw.lights.valid() ||
                   draw.skinned!=!pose.skin.joints.empty() || (draw.skinned && pose.skin.joints.size()!=110) ||
                   pose.modelView[12]!=0 || pose.modelView[13]!=0 || pose.modelView[14]!=0 || pose.modelView[15]!=1 ||
                   !impostorDepthMatrixMatches(pose.modelViewProjection,draw.skinned?camera.projection:impostorDepthMultiply(camera.projection,pose.modelView)))return false;
                for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex) {
                    const auto& input=bank.vertices()[vertex];FullbrightVertex scalar;scalar.position=input.position;scalar.weights=input.weights;
                    if(!validImpostorFullbrightVertex(scalar,pose,draw.skinned))return false;
                }
            }return true;
        };
        if(!litBank(legacy,legacyView) || !litBank(pbr,pbrView))return false;
        for(const auto& draw:pbr.draws())if(draw.material.alphaMask || draw.material.normalScale!=1.f)return false;
        std::array<std::size_t,3> next{};previous=0;
        for(std::size_t at=0;at<runCount();++at) {
            const auto e=event(at);const auto which=static_cast<unsigned>(e.bank);
            if(which>=3 || e.draw!=next[which]++ || (e.bank==ImpostorMaterialAlphaBank::Simple?e.draw>=draws.size():
                e.bank==ImpostorMaterialAlphaBank::Legacy?e.draw>=legacyDraws.size():e.draw>=pbrDraws.size()))return false;
            const auto proof=eventProof(at);const unsigned phase=eventSkinned(at)?0u:1u;
            if((at && phase<previous) || proof.node>=nodes.size() || !proof.physicalSerial || !proof.indexCount || proof.indexCount%3 ||
               proof.indexCount!=eventIndexCount(at))return false;
            previous=phase;
        }
        phaseRuns={};for(std::size_t at=0;at<runCount();++at)++phaseRuns[eventSkinned(at)?0:1];
        const auto sameLitState=[](const AlphaBlendDrawState& a,const AlphaBlendDrawState& b) {
            return a.minimumAlpha==b.minimumAlpha && a.waterPlane==b.waterPlane && a.waterSign==b.waterSign && a.depthWrite==b.depthWrite &&
                a.depthTest==b.depthTest && a.depthFunction==b.depthFunction && a.cullMode==b.cullMode && a.colorWriteMask==b.colorWriteMask &&
                a.textureSwizzle==b.textureSwizzle && a.blendEnabled==b.blendEnabled && a.blendSource==b.blendSource && a.blendDestination==b.blendDestination &&
                a.alphaBlendSource==b.alphaBlendSource && a.alphaBlendDestination==b.alphaBlendDestination &&
                a.blendEquationRgb==b.blendEquationRgb && a.blendEquationAlpha==b.blendEquationAlpha;
        };
        const auto sameLights=[](const auto& a,const auto& b){return a.position==b.position && a.direction==b.direction && a.attenuation==b.attenuation && a.diffuse==b.diffuse;};
        const auto sameEvent=[&](std::size_t a,std::size_t b) {
            const auto x=event(a),y=event(b);if(x.bank!=y.bank || eventSkinned(a)!=eventSkinned(b) || !sameImpostorMeshSourcePose(eventPose(a),eventPose(b)))return false;
            if(x.bank==ImpostorMaterialAlphaBank::Simple)return snapshot.draws()[x.draw].textureMatrix==snapshot.draws()[y.draw].textureMatrix &&
                sameImpostorFullbrightPhysicalState(snapshot.states()[x.draw],snapshot.states()[y.draw]) &&
                sameImpostorAlphaPostParameters(draws[x.draw].parameters,draws[y.draw].parameters);
            if(x.bank==ImpostorMaterialAlphaBank::Legacy) {
                const auto& l=legacy.draws()[x.draw];const auto& r=legacy.draws()[y.draw];
                return l.textureMatrix==r.textureMatrix && l.textureIndices==r.textureIndices && sameLitState(l.state,r.state) && sameLights(l.lights,r.lights) &&
                    l.material.textureSwizzles==r.material.textureSwizzles && l.material.specularColor==r.material.specularColor && l.material.envIntensity==r.material.envIntensity &&
                    l.material.emissiveBrightness==r.material.emissiveBrightness && l.material.hasNormalMap==r.material.hasNormalMap && l.material.hasSpecularMap==r.material.hasSpecularMap;
            }
            const auto& l=pbr.draws()[x.draw];const auto& r=pbr.draws()[y.draw];
            return l.textureMatrix==r.textureMatrix && l.textureIndices==r.textureIndices && sameLitState(l.state,r.state) && sameLights(l.lights,r.lights) &&
                l.lights.deferredAttenuation==r.lights.deferredAttenuation && samePbrMeshMaterial(l.material,r.material) &&
                l.material.normalScale==r.material.normalScale && l.material.alphaMask==r.material.alphaMask;
        };
        std::size_t cursor=0;
        for(std::size_t at=0;at<physical.size();++at) {
            const auto& call=physical[at];
            if(call.serial!=at+1 || !call.indexCount || call.indexCount%3 || call.firstDraw!=cursor ||
               !call.drawCount || call.drawCount>runCount()-cursor || !call.nodeCount || call.nodeCount>nodes.size() ||
               call.indexCount>(std::numeric_limits<std::uint32_t>::max)()-call.firstIndex)return false;
            std::array<bool,128> seen{};std::size_t distinct=0;std::uint64_t index=call.firstIndex,end=index+call.indexCount;
            for(std::size_t run=0;run<call.drawCount;++run) {
                const auto current=cursor+run;const auto proof=eventProof(current);
                if(proof.physicalSerial!=call.serial || proof.firstIndex!=index || proof.indexCount>end-index)return false;
                index+=proof.indexCount;
                if(run && !sameEvent(current,cursor))return false;
                if(!seen[proof.node]){seen[proof.node]=true;++distinct;++memberships[proof.node];}
            }
            if(index!=end || distinct!=call.nodeCount)return false;
            cursor+=call.drawCount;cross+=distinct>1;totalMemberships+=distinct;
        }
        return cursor==runCount();
    }
};
}
