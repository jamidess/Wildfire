// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_mesh_source_capture.h"
#include "firedodo_native_impostor_material_source.h"

namespace firedodo_native
{
// One bounded synchronous collector for all material families. A physical GL
// call remains one event while its exact face/node intervals become owned runs.
class ImpostorMaterialSourceCapture
{
    struct Texture {std::uint32_t image=0,sampler=0;SkyTextureSnapshot pixels;};
    struct PbrRun {
        PbrMeshDrawSource source;
        std::vector<PbrMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,4> textures{};
        GrassDrawMatrices pose;
        ImpostorMaterialPbrDraw proof;
    };
    struct LegacyRun {
        LegacyMaterialDrawSource source;
        std::vector<LegacyMaterialVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,3> textures{};
        GrassDrawMatrices pose;
        ImpostorMaterialLegacyDraw proof;
    };
    struct FullbrightRun {
        FullbrightDrawSource source;
        std::vector<FullbrightVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::size_t texture=0;
        GrassDrawMatrices pose;
        ImpostorMaterialFullbrightDraw proof;
    };
    struct AlphaRun {
        ImpostorAlphaPostDrawSource source;
        std::vector<FullbrightVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::size_t texture=0;
        GrassDrawMatrices pose;
        ImpostorMaterialAlphaDraw proof;
    };
    template<class Source,class Vertex> struct LitAlphaRun {
        Source source;
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,4> textures{};
        GrassDrawMatrices pose;
        ImpostorMaterialLitAlphaDraw proof;
    };
    GrassIdentity mIdentity;
    ImpostorDepthCamera mCamera;
    ImpostorMeshSourceCapture mSimple;
    std::vector<ImpostorMeshSourceNode> mNodes;
    std::vector<PbrRun> mOpaque,mMask;
    std::vector<LegacyRun> mLegacy;
    std::array<std::vector<FullbrightRun>,2> mFullbright;
    std::array<std::vector<ImpostorMaterialFullbrightPhysical>,2> mFullbrightPhysical;
    std::array<std::array<bool,4>,2> mFullbrightWitnesses{};
    std::array<std::vector<AlphaRun>,2> mAlpha;
    std::array<std::vector<LitAlphaRun<LegacyAlphaDrawSource,LegacyMaterialVertex>>,2> mLegacyAlpha;
    std::array<std::vector<LitAlphaRun<PbrAlphaDrawSource,PbrMeshVertex>>,2> mPbrAlpha;
    std::array<std::vector<ImpostorMaterialAlphaEvent>,2> mAlphaEvents;
    std::array<ImpostorMaterialAlphaLighting,2> mAlphaLitInputs;
    std::array<std::vector<ImpostorMaterialFullbrightPhysical>,2> mAlphaPhysical;
    std::array<std::array<bool,2>,2> mAlphaWitnesses{};
    std::array<bool,2> mAlphaSkipScreenCopy{},mAlphaSkipWitnessed{};
    std::vector<Texture> mTextures;
    std::vector<ImpostorMaterialSourceEvent> mEvents;
    std::vector<ImpostorMaterialSourcePhysical> mPhysical;
    std::array<Id,5> mSerials{};
    std::uint64_t mPbrTextureBytes=0,mLitTextureBytes=0;
    std::size_t mPbrVertices=0,mPbrIndices=0;
    bool mActive=false,mFailed=false;
    std::string mDiagnostic;
    bool fail(const char* reason) {mFailed=true;if(mDiagnostic.empty())mDiagnostic=reason;return false;}
    bool physical(ImpostorMaterialSourceBank bank,Id local,std::uint32_t first,std::uint32_t count,
        std::size_t firstDraw,const std::vector<std::uint16_t>& nodes,
        const std::vector<ImpostorMeshSourceRunSpan>& spans)
    {
        const auto kind=static_cast<unsigned>(bank);
        if(!valid() || kind>=mSerials.size() || bank==ImpostorMaterialSourceBank::Avatar ||
           local!=mSerials[kind]+1 || nodes.empty() || nodes.size()!=spans.size() ||
           globalPhysicalDraws()>=ImpostorMaterialSourcePacket::maxDraws || !count || count%3 ||
           std::uint64_t(first)+count>(std::numeric_limits<std::uint32_t>::max)())return fail("material-source-physical-tape");
        std::uint64_t cursor=first;std::array<bool,ImpostorMaterialSourcePacket::maxNodes> seen{};std::size_t members=0;
        for(std::size_t at=0;at<nodes.size();++at) {
            if(nodes[at]>=mNodes.size() || spans[at].firstIndex!=cursor || !spans[at].indexCount ||
               spans[at].indexCount%3 || spans[at].indexCount>std::uint64_t(first)+count-cursor)
                return fail("material-source-exact-physical-partition");
            cursor+=spans[at].indexCount;if(!seen[nodes[at]]){seen[nodes[at]]=true;++members;}
        }
        if(cursor!=std::uint64_t(first)+count)return fail("material-source-incomplete-physical-partition");
        mPhysical.push_back({bank,Id(mPhysical.size())+1,local,first,count,mEvents.size(),nodes.size(),members});
        for(std::size_t at=0;at<nodes.size();++at)mEvents.push_back({bank,firstDraw+at});
        for(std::size_t at=0;at<mNodes.size();++at)if(seen[at])++mNodes[at].physicalDraws;
        ++mSerials[kind];return true;
    }
public:
    static constexpr std::uint64_t maxTextureBytes=ImpostorMeshSourceCapture::maxTextureBytes;
    bool begin(const GrassIdentity& identity,const ImpostorDepthCamera& camera,const std::vector<ImpostorMeshSourceNode>& nodes) {
        *this=ImpostorMaterialSourceCapture{};
        if(!mSimple.begin(identity,camera,nodes))return fail("material-source-node-camera-identity");
        mIdentity=identity;mCamera=camera;mNodes=nodes;for(auto& node:mNodes)node.physicalDraws=0;mActive=true;return true;
    }
    bool valid() const {return mActive&&!mFailed;}
    void cancel(const char* reason){fail(reason?reason:"material-source-cancelled");}
    const std::string& diagnostic() const{return mDiagnostic;}
    std::size_t alphaNativeRuns(unsigned sweep) const{return sweep<2?mAlpha[sweep].size()+mLegacyAlpha[sweep].size()+mPbrAlpha[sweep].size():0;}
    std::size_t nativeRuns() const{return mSimple.nativeRuns()+mOpaque.size()+mMask.size()+mLegacy.size()+mFullbright[0].size()+mFullbright[1].size()+alphaNativeRuns(0)+alphaNativeRuns(1);}
    std::size_t physicalDraws() const{return static_cast<std::size_t>(mSerials[0]);}
    std::size_t globalPhysicalDraws() const{return mPhysical.size()+mFullbrightPhysical[0].size()+mFullbrightPhysical[1].size()+mAlphaPhysical[0].size()+mAlphaPhysical[1].size();}
    std::size_t fullbrightPhysicalDraws(unsigned sweep) const{return sweep<2?mFullbrightPhysical[sweep].size():0;}
    std::size_t alphaPhysicalDraws(unsigned sweep) const{return sweep<2?mAlphaPhysical[sweep].size():0;}
    bool alphaSkipScreenCopy(unsigned sweep) const{return sweep<2 && mAlphaSkipScreenCopy[sweep];}
    bool witnessAlphaSkipScreenCopy(unsigned sweep,bool value) {
        if(!valid() || sweep>=2 || (mAlphaSkipWitnessed[sweep] && mAlphaSkipScreenCopy[sweep]!=value))return fail("material-source-alpha-depth-policy-changed");
        mAlphaSkipScreenCopy[sweep]=value;mAlphaSkipWitnessed[sweep]=true;return true;
    }
    std::size_t pbrPhysicalDraws(bool mask) const{return static_cast<std::size_t>(mSerials[mask?2:1]);}
    std::size_t legacyPhysicalDraws() const{return static_cast<std::size_t>(mSerials[4]);}
    std::size_t vertexCount() const{return mSimple.vertexCount()+mPbrVertices;}
    std::size_t indexCount() const{return mSimple.indexCount()+mPbrIndices;}
    std::uint64_t textureBytes() const{return mSimple.textureBytes()+mPbrTextureBytes+mLitTextureBytes;}
    const ImpostorMaterialAlphaLighting* alphaLitInputs(unsigned sweep) const{return sweep<2 && mAlphaLitInputs[sweep].enabled?&mAlphaLitInputs[sweep]:nullptr;}
    bool witnessAlphaLitInputs(unsigned sweep,const ImpostorMaterialAlphaLighting& value) {
        if(!valid() || sweep>=2 || !value.enabled || !value.validFor(mIdentity.frame))return fail("material-source-lit-alpha-inputs");
        if(mAlphaLitInputs[sweep].enabled)return sameImpostorMaterialAlphaLighting(mAlphaLitInputs[sweep],value)||fail("material-source-lit-alpha-inputs-changed");
        if(mAlphaLitInputs[1-sweep].enabled &&
           !mAlphaLitInputs[1-sweep].nativeInputs.samePublication(value.nativeInputs))
            return fail("material-source-lit-alpha-provider-or-publication-changed");
        std::uint64_t bytes=0;
        const auto add=[&](const SkyTextureSnapshot& image){for(const auto& mip:image.mips)bytes+=mip.bytes.size();};
        for(const auto& image:value.skyFaces)add(image);add(value.brdf);add(value.legacyLightFunc);
        add(value.modernPbr.brdf);add(value.modernPbr.legacyLightFunc);
        if(bytes>maxTextureBytes-(std::min)(textureBytes(),maxTextureBytes))return fail("material-source-lit-alpha-input-budget");
        try {mAlphaLitInputs[sweep]=value;mLitTextureBytes+=bytes;return true;}catch(...){return fail("material-source-lit-alpha-input-allocation");}
    }
    const SkyTextureSnapshot* cachedTexture(std::uint32_t image,std::uint32_t sampler) const{return mSimple.cachedTexture(image,sampler);}
    bool cacheTexture(std::uint32_t image,std::uint32_t sampler,const SkyTextureSnapshot& pixels) {
        std::uint64_t bytes=0;for(const auto& mip:pixels.mips)bytes+=mip.bytes.size();
        if(bytes>maxTextureBytes-(std::min)(textureBytes(),maxTextureBytes))return fail("material-source-global-image-budget");
        return mSimple.cacheTexture(image,sampler,pixels)||fail(mSimple.diagnostic().c_str());
    }
    const SkyTextureSnapshot* cachedPbrTexture(std::uint32_t image,std::uint32_t sampler) const {
        for(const auto& texture:mTextures)if(texture.image==image&&texture.sampler==sampler)return &texture.pixels;
        return nullptr;
    }
    bool ownsFullbrightTexture(unsigned sweep,std::uint32_t image,std::uint32_t sampler) const {
        if(sweep>=2)return false;
        for(const auto& run:mFullbright[sweep])if(run.texture<mTextures.size() && mTextures[run.texture].image==image &&
            mTextures[run.texture].sampler==sampler)return true;
        return false;
    }
    bool ownsAlphaTexture(unsigned sweep,std::uint32_t image,std::uint32_t sampler,ImpostorMaterialAlphaBank family=ImpostorMaterialAlphaBank::Simple) const {
        if(sweep>=2)return false;
        if(family==ImpostorMaterialAlphaBank::Simple)for(const auto& run:mAlpha[sweep])if(run.texture<mTextures.size() && mTextures[run.texture].image==image &&
            mTextures[run.texture].sampler==sampler)return true;
        const auto owns=[&](const auto& bank,unsigned roles){for(const auto& run:bank)for(unsigned role=0;role<roles;++role){const auto selected=run.textures[role];
            if(selected<mTextures.size() && mTextures[selected].image==image && mTextures[selected].sampler==sampler)return true;}return false;};
        if((family==ImpostorMaterialAlphaBank::Legacy && owns(mLegacyAlpha[sweep],3)) || (family==ImpostorMaterialAlphaBank::Pbr && owns(mPbrAlpha[sweep],4)))return true;
        return false;
    }
    const SkyTextureSnapshot* cachedLegacyNeutralTexture() const {
        for(const auto& texture:mTextures)if(!texture.image && !texture.sampler)return &texture.pixels;
        return nullptr;
    }
    bool ensureLegacyNeutralTexture() {
        if(cachedLegacyNeutralTexture())return true;
        if(!valid() || mTextures.size()>=ImpostorMaterialSourcePacket::maxTextures ||
           4>maxTextureBytes-(std::min)(textureBytes(),maxTextureBytes))return fail("material-source-legacy-neutral-budget");
        SkyTextureSnapshot pixels;pixels.resource=0x2000000;pixels.revision=1;pixels.role=SkyTextureRole::Environment;
        pixels.mips.push_back({1,1,{255,255,255,255}});mTextures.push_back({0,0,std::move(pixels)});mPbrTextureBytes+=4;return true;
    }
    bool cachePbrTexture(std::uint32_t image,std::uint32_t sampler,const SkyTextureSnapshot& pixels) {
        if(!valid() || !image || cachedPbrTexture(image,sampler) || pixels.validate()!=SkyTextureCheck::Ready ||
           pixels.role!=SkyTextureRole::Environment || mTextures.size()>=ImpostorMaterialSourcePacket::maxTextures)
            return fail("material-source-pbr-image-ownership");
        std::uint64_t bytes=0;for(const auto& mip:pixels.mips)bytes+=mip.bytes.size();
        if(bytes>maxTextureBytes-(std::min)(textureBytes(),maxTextureBytes))return fail("material-source-pbr-image-budget");
        mTextures.push_back({image,sampler,pixels});mPbrTextureBytes+=bytes;return true;
    }
    bool appendPhysical(Id serial,ImpostorMeshSourceFamily family,const std::vector<GrassDrawSource>& runs,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose,const AvatarDrawState& state)
    {
        if(runs.size()>ImpostorMaterialSourcePacket::maxDraws-nativeRuns())return fail("material-source-global-run-budget");
        const auto firstDraw=mSimple.nativeRuns();
        if(!mSimple.appendPhysical(serial,family,runs,nodes,spans,first,count,pose,state))return fail(mSimple.diagnostic().c_str());
        return physical(ImpostorMaterialSourceBank::Simple,serial,first,count,firstDraw,nodes,spans);
    }
    bool appendPbrPhysical(Id serial,bool masked,const std::vector<PbrMeshDrawSource>& sources,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose,const ImpostorMaterialRasterState& state)
    {
        if(!valid() || sources.empty() || sources.size()!=nodes.size() || sources.size()!=spans.size() ||
           sources.size()>ImpostorMaterialSourcePacket::maxDraws-nativeRuns() || !pose.valid() || !state.valid())
            return fail("material-source-pbr-physical-input");
        auto& bank=masked?mMask:mOpaque;const auto firstDraw=bank.size();
        try {
            for(std::size_t at=0;at<sources.size();++at) {
                const auto& input=sources[at];
                if(!input.vertices || !input.indices || !input.vertexCount || !input.indexCount || input.indexCount!=spans[at].indexCount ||
                   input.vertexCount>PbrMeshSnapshot::maxVertices-vertexCount() || input.indexCount>PbrMeshSnapshot::maxIndices-indexCount())
                    return fail("material-source-pbr-owned-geometry");
                PbrRun run;run.source=input;run.source.vertices=nullptr;run.source.indices=nullptr;run.source.textures={};
                run.vertices.assign(input.vertices,input.vertices+input.vertexCount);run.indices.assign(input.indices,input.indices+input.indexCount);
                run.pose=pose;run.proof={state,nodes[at],serial,spans[at].firstIndex,spans[at].indexCount};
                for(std::size_t role=0;role<4;++role) {
                    if(!input.textures[role])return fail("material-source-pbr-missing-material-role");
                    std::size_t selected=0;
                    for(;selected<mTextures.size();++selected)if(samePbrMeshTexture(mTextures[selected].pixels,*input.textures[role]))break;
                    if(selected==mTextures.size()) {
                        const auto image=0xffffff00u-static_cast<std::uint32_t>(selected);
                        if(!cachePbrTexture(image,0xffffffffu,*input.textures[role]))return false;
                    }
                    run.textures[role]=selected;
                }
                mPbrVertices+=input.vertexCount;mPbrIndices+=input.indexCount;bank.push_back(std::move(run));
            }
            return physical(masked?ImpostorMaterialSourceBank::Mask:ImpostorMaterialSourceBank::Opaque,
                serial,first,count,firstDraw,nodes,spans);
        }catch(...){return fail("material-source-pbr-owned-allocation");}
    }
    bool appendLegacyPhysical(Id serial,unsigned pass,const std::vector<LegacyMaterialDrawSource>& sources,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose,const ImpostorMaterialRasterState& state)
    {
        if(!valid() || pass>=24 || sources.empty() || sources.size()!=nodes.size() || sources.size()!=spans.size() ||
           sources.size()>ImpostorMaterialSourcePacket::maxDraws-nativeRuns() || !pose.valid() || !state.valid())
            return fail("material-source-legacy-physical-input");
        const auto firstDraw=mLegacy.size();
        try {
            for(std::size_t at=0;at<sources.size();++at) {
                const auto& input=sources[at];
                const auto observed=(input.skinned?12u:0u)+(input.material.hasNormalMap?6u:0u)+
                    (input.material.hasSpecularMap?3u:0u)+(input.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask?1u:
                        input.material.alphaMode==LegacyMaterialAlphaMode::Emissive?2u:0u);
                if(observed!=pass || (input.material.emissiveBrightness!=0.f && input.material.emissiveBrightness!=1.f) ||
                   (input.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask && input.material.emissiveBrightness!=0.f) ||
                   (input.material.alphaMode!=LegacyMaterialAlphaMode::Opaque && input.material.alphaMode!=LegacyMaterialAlphaMode::AlphaMask &&
                    input.material.alphaMode!=LegacyMaterialAlphaMode::Emissive) ||
                   !input.vertices || !input.indices || !input.vertexCount || !input.indexCount || input.indexCount!=spans[at].indexCount ||
                   input.vertexCount>PbrMeshSnapshot::maxVertices-vertexCount() || input.indexCount>PbrMeshSnapshot::maxIndices-indexCount())
                    return fail("material-source-legacy-pass-or-owned-geometry");
                LegacyRun run;run.source=input;run.source.vertices=nullptr;run.source.indices=nullptr;run.source.textures={};
                run.vertices.assign(input.vertices,input.vertices+input.vertexCount);run.indices.assign(input.indices,input.indices+input.indexCount);
                run.pose=pose;run.proof={state,nodes[at],serial,spans[at].firstIndex,spans[at].indexCount,pass};
                for(std::size_t role=0;role<3;++role) {
                    if(!input.textures[role])return fail("material-source-legacy-missing-role");
                    std::size_t selected=0;
                    for(;selected<mTextures.size();++selected)if(sameLegacyMaterialTexture(mTextures[selected].pixels,*input.textures[role]))break;
                    if(selected==mTextures.size()) {
                        const auto image=0xffffff00u-static_cast<std::uint32_t>(selected);
                        if(!cachePbrTexture(image,0xffffffffu,*input.textures[role]))return false;
                    }
                    run.textures[role]=selected;
                }
                mPbrVertices+=input.vertexCount;mPbrIndices+=input.indexCount;mLegacy.push_back(std::move(run));
            }
            return physical(ImpostorMaterialSourceBank::Legacy,serial,first,count,firstDraw,nodes,spans);
        }catch(...){return fail("material-source-legacy-owned-allocation");}
    }
    bool witnessFullbrightPhase(unsigned sweep,unsigned phase) {
        if(!valid() || sweep>=2 || phase>=4 || mFullbrightWitnesses[sweep][phase] ||
           (phase && !mFullbrightWitnesses[sweep][phase-1]) || (sweep && !mFullbrightWitnesses[0][3]))
            return fail("material-source-fullbright-phase-witness");
        mFullbrightWitnesses[sweep][phase]=true;return true;
    }
    bool appendFullbrightPhysical(unsigned sweep,Id serial,const std::vector<FullbrightDrawSource>& sources,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose)
    {
        if(!valid() || sweep>=2 || serial!=mFullbrightPhysical[sweep].size()+1 || sources.empty() ||
           sources.size()!=nodes.size() || sources.size()!=spans.size() ||
           sources.size()>ImpostorMaterialSourcePacket::maxDraws-nativeRuns() ||
           globalPhysicalDraws()>=ImpostorMaterialSourcePacket::maxDraws || !pose.valid() || !count || count%3 ||
           std::uint64_t(first)+count>(std::numeric_limits<std::uint32_t>::max)())return fail("material-source-fullbright-physical-input");
        const unsigned phase=(sources.front().state.alphaMask?2u:0u)+(sources.front().skinned?1u:0u);
        if(mFullbrightWitnesses[sweep][phase] || (phase && !mFullbrightWitnesses[sweep][phase-1]) ||
           (sweep && !mFullbrightWitnesses[0][3]))return fail("material-source-fullbright-physical-phase");
        std::uint64_t cursor=first;std::array<bool,ImpostorMaterialSourcePacket::maxNodes> seen{};std::size_t members=0;
        std::size_t ownedVertices=vertexCount(),ownedIndices=indexCount();
        for(std::size_t at=0;at<nodes.size();++at) {
            const auto& source=sources[at];
            if(nodes[at]>=mNodes.size() || spans[at].firstIndex!=cursor || !spans[at].indexCount || spans[at].indexCount%3 ||
               spans[at].indexCount>std::uint64_t(first)+count-cursor ||
               (source.state.alphaMask?2u:0u)+(source.skinned?1u:0u)!=phase ||
               !source.vertices || !source.indices || !source.texture || !source.vertexCount || source.indexCount!=spans[at].indexCount ||
               !validImpostorFullbrightState(source.state) || source.vertexCount>FullbrightSnapshot::maxVertices-ownedVertices ||
               source.indexCount>FullbrightSnapshot::maxIndices-ownedIndices)
                return fail("material-source-fullbright-exact-partition");
            ownedVertices+=source.vertexCount;ownedIndices+=source.indexCount;
            cursor+=spans[at].indexCount;if(!seen[nodes[at]]){seen[nodes[at]]=true;++members;}
        }
        if(cursor!=std::uint64_t(first)+count)return fail("material-source-fullbright-incomplete-partition");
        try {
            auto& bank=mFullbright[sweep];const auto firstDraw=bank.size();
            for(std::size_t at=0;at<sources.size();++at) {
                const auto& source=sources[at];FullbrightRun run;run.source=source;
                run.source.vertices=nullptr;run.source.indices=nullptr;run.source.texture=nullptr;
                run.vertices.assign(source.vertices,source.vertices+source.vertexCount);
                run.indices.assign(source.indices,source.indices+source.indexCount);run.pose=pose;
                run.proof={nodes[at],serial,spans[at].firstIndex,spans[at].indexCount};
                std::size_t selected=0;for(;selected<mTextures.size();++selected)if(sameFullbrightTexture(mTextures[selected].pixels,*source.texture))break;
                if(selected==mTextures.size() && !cachePbrTexture(0xffffff00u-static_cast<std::uint32_t>(selected),0xffffffffu,*source.texture))return false;
                run.texture=selected;mPbrVertices+=source.vertexCount;mPbrIndices+=source.indexCount;bank.push_back(std::move(run));
            }
            mFullbrightPhysical[sweep].push_back({serial,first,count,firstDraw,nodes.size(),members});
            for(std::size_t at=0;at<mNodes.size();++at)if(seen[at])++mNodes[at].physicalDraws;
            return true;
        }catch(...){return fail("material-source-fullbright-owned-allocation");}
    }
    bool witnessAlphaPhase(unsigned sweep,unsigned phase) {
        if(!valid() || sweep>=2 || phase>=2 || !mAlphaSkipWitnessed[sweep] || mAlphaWitnesses[sweep][phase] || (phase && !mAlphaWitnesses[sweep][phase-1]) ||
           (sweep && !mAlphaWitnesses[0][1]))return fail("material-source-alpha-phase-witness");
        mAlphaWitnesses[sweep][phase]=true;return true;
    }
    bool appendAlphaPhysical(unsigned sweep,Id serial,const std::vector<ImpostorAlphaPostDrawSource>& sources,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose)
    {
        if(!valid() || sweep>=2 || !mAlphaSkipWitnessed[sweep] || serial!=mAlphaPhysical[sweep].size()+1 || sources.empty() || sources.size()!=nodes.size() || sources.size()!=spans.size() ||
           sources.size()>ImpostorMaterialSourcePacket::maxDraws-nativeRuns() || globalPhysicalDraws()>=ImpostorMaterialSourcePacket::maxDraws ||
           !pose.valid() || !count || count%3 || std::uint64_t(first)+count>(std::numeric_limits<std::uint32_t>::max)())return fail("material-source-alpha-physical-input");
        const unsigned phase=sources.front().geometry.skinned?0u:1u;
        if(mAlphaWitnesses[sweep][phase] || (phase && !mAlphaWitnesses[sweep][0]) || (sweep && !mAlphaWitnesses[0][1]))return fail("material-source-alpha-physical-phase");
        std::uint64_t cursor=first;std::array<bool,ImpostorMaterialSourcePacket::maxNodes> seen{};std::size_t members=0,ownedVertices=vertexCount(),ownedIndices=indexCount();
        for(std::size_t at=0;at<nodes.size();++at) {
            const auto& source=sources[at].geometry;
            if(nodes[at]>=mNodes.size() || spans[at].firstIndex!=cursor || !spans[at].indexCount || spans[at].indexCount%3 ||
               spans[at].indexCount>std::uint64_t(first)+count-cursor || (source.skinned?0u:1u)!=phase || !source.vertices || !source.indices || !source.texture ||
               !source.vertexCount || source.indexCount!=spans[at].indexCount || !validImpostorAlphaPostState(source.state,source.skinned,sweep,mAlphaSkipScreenCopy[sweep]) ||
               !sources[at].parameters.valid() ||
               source.vertexCount>FullbrightSnapshot::maxVertices-ownedVertices || source.indexCount>FullbrightSnapshot::maxIndices-ownedIndices)
                return fail("material-source-alpha-exact-partition");
            cursor+=spans[at].indexCount;ownedVertices+=source.vertexCount;ownedIndices+=source.indexCount;
            if(!seen[nodes[at]]){seen[nodes[at]]=true;++members;}
        }
        if(cursor!=std::uint64_t(first)+count)return fail("material-source-alpha-incomplete-partition");
        try {
            auto& bank=mAlpha[sweep];const auto firstDraw=mAlphaEvents[sweep].size();
            for(std::size_t at=0;at<sources.size();++at) {
                const auto& source=sources[at].geometry;AlphaRun run;run.source=sources[at];
                run.source.geometry.vertices=nullptr;run.source.geometry.indices=nullptr;run.source.geometry.texture=nullptr;
                run.vertices.assign(source.vertices,source.vertices+source.vertexCount);run.indices.assign(source.indices,source.indices+source.indexCount);
                run.pose=pose;run.proof={nodes[at],serial,spans[at].firstIndex,spans[at].indexCount,sources[at].parameters};
                std::size_t selected=0;for(;selected<mTextures.size();++selected)if(sameFullbrightTexture(mTextures[selected].pixels,*source.texture))break;
                if(selected==mTextures.size() && !cachePbrTexture(0xffffff00u-static_cast<std::uint32_t>(selected),0xffffffffu,*source.texture))return false;
                run.texture=selected;mPbrVertices+=source.vertexCount;mPbrIndices+=source.indexCount;
                mAlphaEvents[sweep].push_back({ImpostorMaterialAlphaBank::Simple,bank.size()});bank.push_back(std::move(run));
            }
            mAlphaPhysical[sweep].push_back({serial,first,count,firstDraw,nodes.size(),members});
            for(std::size_t at=0;at<mNodes.size();++at)if(seen[at])++mNodes[at].physicalDraws;return true;
        }catch(...){return fail("material-source-alpha-owned-allocation");}
    }
    template<class Source,class Vertex>
    bool appendLitAlphaPhysical(unsigned sweep,Id serial,const std::vector<Source>& sources,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose,
        std::array<std::vector<LitAlphaRun<Source,Vertex>>,2>& banks,ImpostorMaterialAlphaBank family,unsigned roles)
    {
        if(!valid() || sweep>=2 || !mAlphaLitInputs[sweep].enabled || !mAlphaSkipWitnessed[sweep] ||
           serial!=mAlphaPhysical[sweep].size()+1 || sources.empty() || sources.size()!=nodes.size() || sources.size()!=spans.size() ||
           sources.size()>ImpostorMaterialSourcePacket::maxDraws-nativeRuns() || globalPhysicalDraws()>=ImpostorMaterialSourcePacket::maxDraws ||
           !pose.valid() || !count || count%3 || std::uint64_t(first)+count>(std::numeric_limits<std::uint32_t>::max)())return fail("material-source-lit-alpha-physical-input");
        const unsigned phase=sources.front().skinned?0u:1u;
        if(mAlphaWitnesses[sweep][phase] || (phase && !mAlphaWitnesses[sweep][0]) || (sweep && !mAlphaWitnesses[0][1]))return fail("material-source-lit-alpha-phase");
        std::uint64_t cursor=first;std::array<bool,ImpostorMaterialSourcePacket::maxNodes> seen{};
        std::size_t members=0,ownedVertices=vertexCount(),ownedIndices=indexCount();
        for(std::size_t at=0;at<nodes.size();++at) {
            const auto& source=sources[at];
            if(nodes[at]>=mNodes.size() || spans[at].firstIndex!=cursor || !spans[at].indexCount || spans[at].indexCount%3 ||
               spans[at].indexCount>std::uint64_t(first)+count-cursor || (source.skinned?0u:1u)!=phase || !source.vertices || !source.indices ||
               !source.vertexCount || source.indexCount!=spans[at].indexCount ||
               !validImpostorLitAlphaPostState(source.state,source.skinned,sweep,mAlphaSkipScreenCopy[sweep]) ||
               source.vertexCount>PbrMeshSnapshot::maxVertices-ownedVertices || source.indexCount>PbrMeshSnapshot::maxIndices-ownedIndices)
                return fail("material-source-lit-alpha-exact-partition");
            cursor+=spans[at].indexCount;ownedVertices+=source.vertexCount;ownedIndices+=source.indexCount;
            if(!seen[nodes[at]]){seen[nodes[at]]=true;++members;}
        }
        if(cursor!=std::uint64_t(first)+count)return fail("material-source-lit-alpha-incomplete-partition");
        try {
            auto& bank=banks[sweep];const auto firstDraw=mAlphaEvents[sweep].size();
            for(std::size_t at=0;at<sources.size();++at) {
                const auto& source=sources[at];LitAlphaRun<Source,Vertex> run;run.source=source;
                run.source.vertices=nullptr;run.source.indices=nullptr;run.source.textures={};
                run.vertices.assign(source.vertices,source.vertices+source.vertexCount);run.indices.assign(source.indices,source.indices+source.indexCount);
                run.pose=pose;run.proof={nodes[at],serial,spans[at].firstIndex,spans[at].indexCount};
                for(unsigned role=0;role<roles;++role) {
                    if(!source.textures[role])return fail("material-source-lit-alpha-image-role");
                    std::size_t selected=0;for(;selected<mTextures.size();++selected)if(samePbrMeshTexture(mTextures[selected].pixels,*source.textures[role]))break;
                    if(selected==mTextures.size() && !cachePbrTexture(0xffffff00u-static_cast<std::uint32_t>(selected),0xffffffffu,*source.textures[role]))return false;
                    run.textures[role]=selected;
                }
                mPbrVertices+=source.vertexCount;mPbrIndices+=source.indexCount;
                mAlphaEvents[sweep].push_back({family,bank.size()});bank.push_back(std::move(run));
            }
            mAlphaPhysical[sweep].push_back({serial,first,count,firstDraw,nodes.size(),members});
            for(std::size_t at=0;at<mNodes.size();++at)if(seen[at])++mNodes[at].physicalDraws;return true;
        }catch(...){return fail("material-source-lit-alpha-owned-allocation");}
    }
    bool appendLegacyAlphaPhysical(unsigned sweep,Id serial,const std::vector<LegacyAlphaDrawSource>& sources,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose) {
        return appendLitAlphaPhysical(sweep,serial,sources,nodes,spans,first,count,pose,mLegacyAlpha,ImpostorMaterialAlphaBank::Legacy,3);
    }
    bool appendPbrAlphaPhysical(unsigned sweep,Id serial,const std::vector<PbrAlphaDrawSource>& sources,
        const std::vector<std::uint16_t>& nodes,const std::vector<ImpostorMeshSourceRunSpan>& spans,
        std::uint32_t first,std::uint32_t count,const GrassDrawMatrices& pose) {
        return appendLitAlphaPhysical(sweep,serial,sources,nodes,spans,first,count,pose,mPbrAlpha,ImpostorMaterialAlphaBank::Pbr,4);
    }
    bool finish(ImpostorMaterialSourcePacket& output,const AvatarSnapshot* avatar=nullptr,const AvatarFrameView* avatarView=nullptr) {
        output={};if(!valid() || (mOpaque.empty()&&mMask.empty()&&mLegacy.empty()&&mFullbright[0].empty()&&mFullbright[1].empty()&&!alphaNativeRuns(0)&&!alphaNativeRuns(1)) || bool(avatar)!=bool(avatarView))return fail("material-source-finish-state");
        try {
            ImpostorMaterialSourcePacket packet;packet.depthCamera=mCamera;packet.nodes=mNodes;packet.events=mEvents;packet.physical=mPhysical;
            if(mSimple.nativeRuns()&&!mSimple.finish(packet.simple))return fail(mSimple.diagnostic().c_str());
            const auto freeze=[&](std::vector<PbrRun>& owned,PbrMeshSnapshot& bank,GrassFrameView& view,
                std::vector<ImpostorMaterialPbrDraw>& proofs,PbrMeshMode mode) {
                if(owned.empty())return true;
                std::vector<PbrMeshDrawSource> inputs;inputs.reserve(owned.size());
                view.width=mCamera.extent.width;view.height=mCamera.extent.height;
                for(const auto& run:owned) {
                    auto input=run.source;input.vertices=run.vertices.data();input.indices=run.indices.data();
                    for(std::size_t role=0;role<4;++role)input.textures[role]=&mTextures[run.textures[role]].pixels;
                    inputs.push_back(input);view.matrices.push_back(run.pose);proofs.push_back(run.proof);
                }
                return bank.capture(mIdentity,inputs.data(),inputs.size(),nullptr,mode)==GrassCheck::Ready;
            };
            if(!freeze(mOpaque,packet.opaque,packet.opaqueView,packet.opaqueDraws,PbrMeshMode::Opaque) ||
               !freeze(mMask,packet.mask,packet.maskView,packet.maskDraws,PbrMeshMode::AlphaMask))return fail("material-source-freeze-pbr-bank");
            if(!mLegacy.empty()) {
                std::vector<LegacyMaterialDrawSource> inputs;inputs.reserve(mLegacy.size());
                packet.legacyView.width=mCamera.extent.width;packet.legacyView.height=mCamera.extent.height;
                for(const auto& run:mLegacy) {
                    auto input=run.source;input.vertices=run.vertices.data();input.indices=run.indices.data();
                    for(std::size_t role=0;role<3;++role)input.textures[role]=&mTextures[run.textures[role]].pixels;
                    inputs.push_back(input);packet.legacyView.matrices.push_back(run.pose);packet.legacyDraws.push_back(run.proof);
                }
                if(packet.legacy.capture(mIdentity,inputs.data(),inputs.size())!=GrassCheck::Ready)return fail("material-source-freeze-legacy-bank");
            }
            for(unsigned sweep=0;sweep<2;++sweep) {
                if(mFullbright[0].empty() && mFullbright[1].empty())break;
                auto& post=packet.fullbrightPost[sweep];post.witnessedPhases=mFullbrightWitnesses[sweep];post.physical=mFullbrightPhysical[sweep];
                if(mFullbright[sweep].empty())continue;
                std::vector<FullbrightDrawSource> inputs;inputs.reserve(mFullbright[sweep].size());
                post.view.width=mCamera.extent.width;post.view.height=mCamera.extent.height;
                for(const auto& run:mFullbright[sweep]) {
                    auto input=run.source;input.vertices=run.vertices.data();input.indices=run.indices.data();input.texture=&mTextures[run.texture].pixels;
                    inputs.push_back(input);post.view.matrices.push_back(run.pose);post.draws.push_back(run.proof);
                }
                if(post.snapshot.capture(mIdentity,inputs.data(),inputs.size())!=GrassCheck::Ready)return fail("material-source-freeze-fullbright-bank");
            }
            for(unsigned sweep=0;sweep<2;++sweep) {
                if(!alphaNativeRuns(0) && !alphaNativeRuns(1))break;
                auto& post=packet.alphaPost[sweep];post.witnessedPhases=mAlphaWitnesses[sweep];post.physical=mAlphaPhysical[sweep];post.skipScreenCopy=mAlphaSkipScreenCopy[sweep];
                post.events=mAlphaEvents[sweep];post.litInputs=mAlphaLitInputs[sweep];
                if(!mAlpha[sweep].empty()) {
                    std::vector<FullbrightDrawSource> inputs;inputs.reserve(mAlpha[sweep].size());post.view.width=mCamera.extent.width;post.view.height=mCamera.extent.height;
                    for(const auto& run:mAlpha[sweep]) {
                        auto input=run.source.geometry;input.vertices=run.vertices.data();input.indices=run.indices.data();input.texture=&mTextures[run.texture].pixels;
                        inputs.push_back(input);post.view.matrices.push_back(run.pose);post.draws.push_back(run.proof);
                    }
                    if(post.snapshot.capture(mIdentity,inputs.data(),inputs.size(),nullptr,FullbrightCaptureOrder::ImpostorAlphaRiggedThenStatic)!=GrassCheck::Ready)
                        return fail("material-source-freeze-alpha-bank");
                }
                const auto freezeLit=[&](const auto& owned,auto& bank,auto& view,auto& proofs,unsigned roles) {
                    if(owned.empty())return true;
                    using Source=decltype(owned.front().source);std::vector<Source> inputs;inputs.reserve(owned.size());
                    view.width=mCamera.extent.width;view.height=mCamera.extent.height;
                    for(const auto& run:owned) {auto input=run.source;input.vertices=run.vertices.data();input.indices=run.indices.data();
                        for(unsigned role=0;role<roles;++role)input.textures[role]=&mTextures[run.textures[role]].pixels;
                        inputs.push_back(input);view.matrices.push_back(run.pose);proofs.push_back(run.proof);}
                    return bank.capture(mIdentity,inputs.data(),inputs.size())==GrassCheck::Ready;
                };
                if(!freezeLit(mLegacyAlpha[sweep],post.legacy,post.legacyView,post.legacyDraws,3) ||
                   !freezeLit(mPbrAlpha[sweep],post.pbr,post.pbrView,post.pbrDraws,4))return fail("material-source-freeze-lit-alpha-bank");
            }
            if(avatar){packet.avatar=*avatar;packet.avatarView=*avatarView;for(std::size_t at=0;at<avatar->draws().size();++at)
                packet.events.push_back({ImpostorMaterialSourceBank::Avatar,at});}
            auto& census=packet.census;census.complete=true;census.physicalDraws=mPhysical.size();census.nativeRuns=nativeRuns()-mFullbright[0].size()-mFullbright[1].size()-alphaNativeRuns(0)-alphaNativeRuns(1);census.nodeCount=mNodes.size();
            for(unsigned sweep=0;sweep<2;++sweep) {
                census.fullbrightPhysicalDraws[sweep]=mFullbrightPhysical[sweep].size();census.fullbrightNativeRuns[sweep]=mFullbright[sweep].size();
                for(const auto& call:mFullbrightPhysical[sweep]){census.fullbrightCrossNodePhysicalDraws[sweep]+=call.nodeCount>1;census.fullbrightPhysicalNodeMemberships[sweep]+=call.nodeCount;}
                for(const auto& run:mFullbright[sweep])++census.fullbrightPhaseRuns[sweep][(run.source.state.alphaMask?2u:0u)+(run.source.skinned?1u:0u)];
                census.alphaPhysicalDraws[sweep]=mAlphaPhysical[sweep].size();census.alphaNativeRuns[sweep]=alphaNativeRuns(sweep);
                for(const auto& call:mAlphaPhysical[sweep]){census.alphaCrossNodePhysicalDraws[sweep]+=call.nodeCount>1;census.alphaPhysicalNodeMemberships[sweep]+=call.nodeCount;}
                for(const auto& run:mAlpha[sweep])++census.alphaPhaseRuns[sweep][run.source.geometry.skinned?0u:1u];
                for(const auto& run:mLegacyAlpha[sweep])++census.alphaPhaseRuns[sweep][run.source.skinned?0u:1u];
                for(const auto& run:mPbrAlpha[sweep])++census.alphaPhaseRuns[sweep][run.source.skinned?0u:1u];
            }
            for(const auto& node:mNodes)census.rootCount+=node.parent==ImpostorMeshSourceNode::noParent;
            for(const auto& call:mPhysical){census.crossNodePhysicalDraws+=call.nodeCount>1;census.physicalNodeMemberships+=call.nodeCount;}
            for(const auto& event:mEvents) {
                if(event.bank==ImpostorMaterialSourceBank::Simple){const auto& draw=packet.simple.geometry.draws()[event.draw];census.staticRuns+=!draw.skinned;census.riggedRuns+=draw.skinned;census.maskRuns+=packet.simple.draws[event.draw].family==ImpostorMeshSourceFamily::Mask;}
                else if(event.bank==ImpostorMaterialSourceBank::Legacy){const auto& draw=packet.legacy.draws()[event.draw];census.staticRuns+=!draw.skinned;census.riggedRuns+=draw.skinned;census.maskRuns+=draw.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask;++census.legacyRuns;++census.legacyPassRuns[packet.legacyDraws[event.draw].pass];}
                else {const bool mask=event.bank==ImpostorMaterialSourceBank::Mask;const auto& draw=(mask?packet.mask:packet.opaque).draws()[event.draw];census.staticRuns+=!draw.skinned;census.riggedRuns+=draw.skinned;census.maskRuns+=mask;++census.pbrRuns;}
            }
            if(!packet.valid())return fail("material-source-finish-complete-packet");
            output=std::move(packet);mActive=false;return true;
        }catch(...){return fail("material-source-finish-allocation");}
    }
};
}
