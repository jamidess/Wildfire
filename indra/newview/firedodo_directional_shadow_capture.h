// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_gl_directional_shadow_capture.h"
#include "firedodo_gl_avatar_shadow_capture.h"
#include "firedodo_gl_glow_depth_bias.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_simple.h"
#include "firedodo_native_shadow_vertex_weld.h"
#include "firedodo_native_projector_shadow.h"
#include "llface.h"
#include "llframetimer.h"
#include "llglcontextrevision.h"
#include "llglslshader.h"
#include "llspatialpartition.h"
#include "llvoavatar.h"
#include "llviewershadermgr.h"
#include "llviewerjointmesh.h"
#include "pipeline.h"

#include <cstring>
#include <exception>
#include <memory>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <tuple>

extern bool gCubeSnapshot;

namespace firedodo_directional_shadow_capture
{
using namespace firedodo_native;
struct Pending
{
    Id frame=0;
    DirectionalShadowSnapshot snapshot;
    ProjectorShadowSnapshot projectors;
    std::string projectorDiagnostic="projector-capture-not-requested";
    std::string diagnostic="shadow-capture-not-requested";
};
inline Pending& pending() { static thread_local Pending value; return value; }
inline bool take(Id frame,DirectionalShadowSnapshot& output,std::string* diagnostic=nullptr)
{
    output.clear(); auto& value=pending();
    const bool same=value.frame==frame;
    if(diagnostic) *diagnostic=same?value.diagnostic:"missing-same-frame-directional-shadow-capture";
    if(!same) return false;
    const bool ready=value.snapshot.ready();
    if(ready) output=std::move(value.snapshot);
    value.snapshot.clear(); // Projector capture has an independent one-use take.
    return ready;
}

// A source-generation observer borrows this immutable same-frame packet.
// Main-scene take retains its existing one-use ownership contract. No GL
// depth image is read and a later frame cannot borrow this packet.
inline const DirectionalShadowSnapshot* peek(Id frame)
{
    const auto& value=pending();
    return value.frame==frame && value.snapshot.ready()?&value.snapshot:nullptr;
}

// Explicit source-only consumers own deep copies before disarming. Release
// this capture's temporary CPU banks when no coordinated main consumer needs
// its one-use take; never discard a different frame's capture.
inline void discard(Id frame)
{
    auto& value=pending();
    if(value.frame==frame) value=Pending{};
}

// Counts come from the final admitted immutable snapshot. Empty filtered
// draws and cleared map recordings cannot create positive category evidence.
template<class Snapshot>
inline std::string systemAvatarCensus(const Snapshot& snapshot)
{
    std::vector<std::array<std::size_t,4>> maps(snapshot.cascades().size());
    std::array<std::size_t,4> parts{};
    std::array<std::size_t,3> permutations{};
    if(snapshot.ready()) for(std::size_t map=0;map<maps.size();++map)
    {
        const auto range=snapshot.cascades()[map];
        for(std::size_t at=0;at<range.count;++at)
        {
            const auto& draw=snapshot.draws()[range.first+at];
            if(!draw.avatarPose.enabled) continue;
            const auto part=static_cast<unsigned>(draw.avatarPart)-1;
            if(part>=parts.size()) continue;
            ++maps[map][part]; ++parts[part];
            const auto mask=draw.state.mask;
            ++permutations[mask==DirectionalShadowMask::Opaque?0:mask==DirectionalShadowMask::AvatarBlend?1:2];
        }
    }
    std::ostringstream result;
    result << " systemAvatarDraws=" << parts[0]+parts[1]+parts[2]+parts[3]
        << " systemAvatarBodyDraws=" << parts[0] << " systemAvatarHairDraws=" << parts[1]
        << " systemAvatarLashDraws=" << parts[2] << " systemAvatarSkirtDraws=" << parts[3]
        << " systemAvatarOpaqueDraws=" << permutations[0] << " systemAvatarBlendDraws=" << permutations[1]
        << " systemAvatarMaskDraws=" << permutations[2];
    const std::array<const char*,4> names{{"Body","Hair","Lash","Skirt"}};
    for(unsigned part=0;part<4;++part)
    {
        result << " systemAvatar" << names[part] << "ByMap=";
        for(std::size_t map=0;map<maps.size();++map) { if(map) result << ','; result << maps[map][part]; }
    }
    return result.str();
}

inline bool takeProjectors(Id frame,ProjectorShadowSnapshot& output,std::string* diagnostic=nullptr)
{
    output.clear(); auto& value=pending();
    const bool same=value.frame==frame;
    if(diagnostic) *diagnostic=same?value.projectorDiagnostic:"missing-same-frame-projector-shadow-capture";
    if(!same || !value.projectors.ready()) return false;
    output=std::move(value.projectors); value.projectors.clear(); return true;
}

class FrameCapture
{
    struct OwnedDraw
    {
        DirectionalShadowCasterSource source;
        std::shared_ptr<const DirectionalShadowOwnedGeometry> geometry;
        std::size_t texture=0;
    };
    DirectionalShadowParameters mParameters;
    ProjectorShadowParameters mProjectorParameters;
    std::array<std::vector<OwnedDraw>,6> mOwned;
    DirectionalShadowGeometryStore mGeometry;
    std::array<bool,6> mComplete{};
    std::vector<std::uint32_t> mTextureNames;
    std::vector<DirectionalShadowMaskImage> mTextures;
    std::vector<std::array<GLint,4>> mSwizzles;
    GrassCheck mCheck=GrassCheck::Ready;
    std::string mDiagnostic;
    const char* mStage="disabled";
    std::size_t mRendered=0,mRigged=0,mAnimated=0,mTerrain=0,mTree=0,mCustomGLTFSkipped=0;
    std::size_t mSystemAvatarRendered=0,mSystemAvatarExcluded=0,mSystemAvatarOwned=0;
    std::size_t mVertices=0,mIndices=0,mDraws=0,mRecoveredUv=0;
    std::size_t mVertexWeldDraws=0,mVertexWeldSource=0,mVertexWeldOwned=0,mVertexWeldMerged=0;
    std::size_t mRepeatedIndexTriangles=0,mEmptySourceDraws=0;
    std::array<std::size_t,6> mRenderedByCascade{};
    std::array<std::size_t,6> mRepeatedIndexTrianglesByCascade{};
    using SourceRange=std::tuple<std::uintptr_t,U32,U32,U32,U32>;
    std::set<SourceRange> mObservedSourceRanges;
    std::uint64_t mTextureBytes=0,mSourceTextureBytes=0;
    float mDepthUnit=0;

    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        if(!name || sampler) { mStage="missing-texture-or-sampler-object"; mCheck=GrassCheck::Unsupported; return false; }
        for(index=0;index<mTextureNames.size();++index) if(mTextureNames[index]==name) return true;
        if(mTextures.size()>=DirectionalShadowSnapshot::maxTextures)
            { mStage="aggregate-texture-limit"; mCheck=GrassCheck::Limit; return false; }
        struct Api
        {
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
            decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
            decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
            decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
            decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        SkyTextureSnapshot image; std::array<GLint,4> swizzle{};
        mStage="mask-material-texture";
        const auto check=captureSkyTexture2D(api,name,0,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,name,image,&mDiagnostic,&swizzle,
            SkyTextureSnapshot::maxBytes);
        if(check!=SkyTextureCheck::Ready)
            { mCheck=check==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        DirectionalShadowMaskImage mask;
        mStage="owned-selected-shadow-mask-channel";
        const auto packed=packDirectionalShadowMask(image,static_cast<std::uint32_t>(swizzle[3]),mask);
        if(packed!=SkyTextureCheck::Ready)
        {
            mDiagnostic="shadow-mask-pack check="+std::to_string(static_cast<unsigned>(packed));
            mCheck=packed==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::InvalidData;
            return false;
        }
        if(mask.bytes()>DirectionalShadowSnapshot::maxTextureBytes-mTextureBytes)
        {
            mStage="aggregate-shadow-mask-byte-limit"; mCheck=GrassCheck::Limit;
            mDiagnostic="owned="+std::to_string(mTextureBytes)+" requested="+
                std::to_string(mask.bytes())+" limit="+std::to_string(DirectionalShadowSnapshot::maxTextureBytes);
            return false;
        }
        for(const auto& mip:image.mips) mSourceTextureBytes+=mip.bytes.size();
        mTextureBytes+=mask.bytes();
        mTextureNames.push_back(name); mTextures.push_back(std::move(mask)); mSwizzles.push_back(swizzle);
        return true;
    }
    bool skin(LLDrawInfo* draw,GrassDrawMatrices& matrices,bool rigged,std::uint32_t program)
    {
        if(!rigged) return true;
        mStage="effective-linked-skin-palette";
        if(!draw || !draw->mAvatar || !draw->mSkinInfo) { mCheck=GrassCheck::Missing; return false; }
        struct Api
        {
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        // A short upload leaves the linked program's remaining matrix entries
        // intact. objectSkinV can address all 110 entries after its global clamp.
        // Copy that effective draw input, without updating the avatar CPU cache.
        if(captureDirectionalShadowSkinPalette(api,program,matrices.skin,mDiagnostic)) return true;
        mCheck=GrassCheck::Unsupported;
        return false;
    }
    bool classify(LLGLSLShader* shader,DirectionalShadowMask& mask,bool& rigged)
    {
        if(!shader) return false;
        const auto is=[&](LLGLSLShader& base)
        {
            if(shader==&base) { rigged=false; return true; }
            if(base.mRiggedVariant && shader==base.mRiggedVariant) { rigged=true; return true; }
            return false;
        };
        if(is(gDeferredShadowProgram)) { mask=DirectionalShadowMask::Opaque; return true; }
        if(is(gDeferredShadowGLTFAlphaMaskProgram) || is(gDeferredShadowGLTFAlphaBlendProgram))
            { mask=DirectionalShadowMask::PbrMask; return true; }
        if(is(gDeferredShadowAlphaMaskProgram) || is(gDeferredShadowFullbrightAlphaMaskProgram) ||
            is(gDeferredTreeShadowProgram)) { mask=DirectionalShadowMask::LegacyMask; return true; }
        return false;
    }
    bool classifyAvatar(LLGLSLShader* shader,DirectionalShadowMask& mask)
    {
        if(shader==&gDeferredAvatarShadowProgram) { mask=DirectionalShadowMask::Opaque; return true; }
        if(shader==&gDeferredAvatarAlphaShadowProgram) { mask=DirectionalShadowMask::AvatarBlend; return true; }
        if(shader==&gDeferredAvatarAlphaMaskShadowProgram) { mask=DirectionalShadowMask::AvatarMask; return true; }
        return false;
    }
    bool depthUnit();
public:
    explicit FrameCapture(Id frame)
    {
        static thread_local Id epoch=0;
        mParameters.identity={frame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),frame};
        mParameters.enabled=false;
        mProjectorParameters.identity=mParameters.identity; mProjectorParameters.enabled=false;
        mComplete.fill(true);
        pending().frame=frame; pending().snapshot.clear(); pending().projectors.clear();
        pending().diagnostic="directional-shadow-capture-in-progress";
        pending().projectorDiagnostic="projector-shadow-capture-in-progress";
    }
    void configure(DirectionalShadowParameters parameters)
    {
        parameters.identity=mParameters.identity; mParameters=std::move(parameters);
        for(unsigned cascade=0;cascade<4;++cascade) mComplete[cascade]=!mParameters.enabled;
        mStage=mParameters.enabled?"cascades":"disabled";
    }
    void configureProjectors(ProjectorShadowParameters parameters)
    {
        parameters.identity=mParameters.identity; mProjectorParameters=std::move(parameters);
        for(unsigned slot=0;slot<2;++slot) mComplete[slot+4]=!mProjectorParameters.activeSlots[slot];
    }
    void clearCascade(unsigned cascade)
    {
        if(cascade<6) { mComplete[cascade]=true; mOwned[cascade].clear(); }
    }
    void beginCascade(unsigned cascade,const std::array<float,16>& eyeToShadow)
    {
        if(cascade>=6) return;
        if(cascade<4) mParameters.eyeToShadow[cascade]=eyeToShadow;
        else { mProjectorParameters.eyeToShadow[cascade-4]=eyeToShadow; mProjectorParameters.activeSlots[cascade-4]=true; }
        mComplete[cascade]=false;
    }
    void endCascade(unsigned cascade) { if(cascade<6) mComplete[cascade]=true; }
    void skippedCustomGLTF() { ++mCustomGLTFSkipped; }
    void afterDraw(unsigned cascade,LLVertexBuffer* buffer,U32 first,U32 count,U32 offset,U32 indexCount,
        std::size_t suggestedPalette,LLDrawInfo* draw,bool terrain=false,bool tree=false,
        DirectionalShadowAvatarPart avatarPart=DirectionalShadowAvatarPart::None)
    {
        if(!indexCount) return;
        const bool avatar=avatarPart!=DirectionalShadowAvatarPart::None;
        ++mRendered; mTerrain+=terrain; mTree+=tree; mSystemAvatarRendered+=avatar;
        if(cascade<6) ++mRenderedByCascade[cascade];
        if(mCheck!=GrassCheck::Ready) return;
        try
        {
            mStage="actual-stock-shadow-program";
            auto* shader=LLGLSLShader::sCurBoundShaderPtr;
            DirectionalShadowMask mask{}; bool rigged=false;
            if(cascade>=6 || !(avatar?classifyAvatar(shader,mask):classify(shader,mask,rigged)))
                { mCheck=GrassCheck::Unsupported; return; }
            mRigged+=rigged; mAnimated+=draw && draw->mTextureMatrix!=nullptr;
            mStage="shadow-buffer-range";
            if(!buffer || !count || first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
                offset>buffer->getNumIndices() || indexCount>buffer->getNumIndices()-offset || indexCount%3)
                { mCheck=GrassCheck::InvalidData; return; }
            mObservedSourceRanges.emplace(reinterpret_cast<std::uintptr_t>(buffer),first,count,offset,indexCount);
            // Validate the bounded source range before reading. Aggregate
            // vertex admission uses only referenced, compacted vertices below.
            if(count>GrassSnapshot::maxVertices)
            {
                mStage="shadow-source-vertex-range-limit"; mCheck=GrassCheck::Limit;
                mDiagnostic="sourceVertices="+std::to_string(count)+" limit="+std::to_string(GrassSnapshot::maxVertices);
                return;
            }
            if(indexCount>DirectionalShadowSnapshot::maxIndices)
            {
                mStage="shadow-source-index-range-limit"; mCheck=GrassCheck::Limit;
                mDiagnostic="sourceIndices="+std::to_string(indexCount)+
                    " limit="+std::to_string(DirectionalShadowSnapshot::maxIndices);
                return;
            }
            // NoGeometry volume faces contain one vertex and the tape [v,v,v].
            // Repeated-index triangles have no raster coverage. Decode and bound
            // every index first, then remove only those triangles before any
            // active attribute/material admission; distinct-index draws stay exact.
            auto* elements=buffer->getMappedIndices();
            if(!elements || (std::uint64_t(offset)+indexCount)*sizeof(U16)>buffer->getIndicesSize())
                { mCheck=GrassCheck::Missing; return; }
            std::vector<std::uint32_t> sourceIndices(indexCount),indices;
            for(U32 index=0;index<indexCount;++index)
            {
                U16 element=0; std::memcpy(&element,elements+(std::size_t(offset)+index)*sizeof(U16),sizeof(element));
                if(element<first || element-first>=count) { mCheck=GrassCheck::InvalidData; return; }
                sourceIndices[index]=element-first;
            }
            mStage="shadow-repeated-index-triangles";
            std::size_t repeated=0;
            mCheck=filterDirectionalShadowTriangles(sourceIndices,count,indices,repeated);
            if(mCheck!=GrassCheck::Ready) return;
            if(repeated)
            {
                // The zero-coverage proof requires fill rasterization, just as
                // the full draw-state admission does. Preserve that precondition
                // even when no active triangles remain to query the full state.
                GLint polygon[2]={},profile=0;
                glGetIntegerv(GL_POLYGON_MODE,polygon);
                glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
                if(profile&GL_CONTEXT_CORE_PROFILE_BIT) polygon[1]=polygon[0];
                if(glGetError()!=GL_NO_ERROR || polygon[0]!=GL_FILL || polygon[1]!=GL_FILL)
                {
                    mCheck=GrassCheck::Unsupported;
                    mDiagnostic="unsupported-shadow-repeated-index-raster-state";
                    return;
                }
            }
            mRepeatedIndexTriangles+=repeated; mRepeatedIndexTrianglesByCascade[cascade]+=repeated;
            if(indices.empty()) { ++mEmptySourceDraws; return; }
            if(glIsEnabled(GL_POLYGON_OFFSET_FILL) && !depthUnit()) return;
            struct Api
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
                decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
                decltype(::glGetAttribLocation) glGetAttribLocation=::glGetAttribLocation;
                decltype(::glGetVertexAttribiv) glGetVertexAttribiv=::glGetVertexAttribiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
                decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            DirectionalShadowDrawState state; GrassDrawMatrices matrices; DirectionalShadowAvatarPose pose;
            std::array<float,16> animation{}; std::vector<std::uint32_t> names,samplers;
            mStage="effective-shadow-draw-state";
            const auto extent=cascade<4?mParameters.cascadeExtent[cascade]:
                mProjectorParameters.cascadeExtent[cascade-4];
            const bool captured=avatar?
                captureAvatarShadowDrawState(api,shader->mProgramObject,mask,state,matrices,pose,
                    animation,names,samplers,mDiagnostic,mDepthUnit,glClipControl!=nullptr,
                    glPolygonOffsetClamp!=nullptr,extent):
                captureDirectionalShadowDrawState(api,shader->mProgramObject,mask,rigged,suggestedPalette,
                    state,matrices,animation,names,samplers,mDiagnostic,mDepthUnit,
                    glClipControl!=nullptr,glPolygonOffsetClamp!=nullptr,extent);
            if(!captured) { mCheck=GrassCheck::Unsupported; return; }
            if(!skin(draw,matrices,rigged,shader->mProgramObject)) return;
            mStage="read-owned-cpu-mirrors";
            auto* data=buffer->getMappedData();
            const auto stream=[&](LLVertexBuffer::AttributeType type)->const U8*
            {
                if(!data || !buffer->hasDataType(type)) return nullptr;
                const auto stride=LLVertexBuffer::sTypeSize[type];
                const auto start=std::uint64_t(buffer->getOffset(type))+std::uint64_t(first)*stride;
                if(start+std::uint64_t(count)*stride>buffer->getSize()) return nullptr;
                return data+start;
            };
            const auto* position=stream(LLVertexBuffer::TYPE_VERTEX);
            const auto* uv=mask==DirectionalShadowMask::Opaque?nullptr:stream(LLVertexBuffer::TYPE_TEXCOORD0);
            const auto* color=mask==DirectionalShadowMask::PbrMask?stream(LLVertexBuffer::TYPE_COLOR):nullptr;
            const auto* weights=avatar?stream(LLVertexBuffer::TYPE_WEIGHT):
                rigged?stream(LLVertexBuffer::TYPE_WEIGHT4):nullptr;
            if(!position || (mask!=DirectionalShadowMask::Opaque && !uv) ||
                (mask==DirectionalShadowMask::PbrMask && !color) || ((rigged || avatar) && !weights) ||
                !data)
                { mCheck=GrassCheck::Missing; return; }
            std::vector<GrassVertex> vertices(count);
            std::vector<std::uint32_t> textureIndices(count);
            const bool indexed=mask==DirectionalShadowMask::LegacyMask && names.size()>1;
            for(U32 vertex=0;vertex<count;++vertex)
            {
                auto& target=vertices[vertex]; target.normal={{0,0,1}}; target.color={{255,255,255,255}};
                const auto* p=position+std::size_t(vertex)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX];
                std::memcpy(target.position.data(),p,sizeof(float)*3);
                if(uv) std::memcpy(target.uv.data(),uv+std::size_t(vertex)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0],sizeof(float)*2);
                if(color) std::memcpy(target.color.data(),color+std::size_t(vertex)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_COLOR],4);
                if(weights) std::memcpy(target.weights.data(),weights+std::size_t(vertex)*
                    LLVertexBuffer::sTypeSize[avatar?LLVertexBuffer::TYPE_WEIGHT:LLVertexBuffer::TYPE_WEIGHT4],
                    sizeof(float)*(avatar?1:4));
                if(indexed) std::memcpy(&textureIndices[vertex],p+sizeof(float)*3,sizeof(std::uint32_t));
            }
            std::vector<SimpleTextureBatch> groups;
            // Compact every draw by its actual index tape. Unreferenced slots
            // in an advertised vertex range are not shader inputs and can
            // contain uninitialized positions or skin weights. The same
            // splitter preserves triangle order for a one-image/opaque draw.
            mStage="referenced-shadow-vertex-compaction";
            mCheck=splitSimpleTextureBatch(vertices,indices,textureIndices,indexed?names.size():1,groups);
            if(mCheck!=GrassCheck::Ready) return;
            for(auto& group:groups)
            {
                if(mDraws>=DirectionalShadowSnapshot::maxDraws)
                {
                    mStage="shadow-draw-count-limit"; mCheck=GrassCheck::Limit;
                    mDiagnostic="owned="+std::to_string(mDraws)+" limit="+
                        std::to_string(DirectionalShadowSnapshot::maxDraws)+" cascade="+std::to_string(cascade);
                    return;
                }
                OwnedDraw owned; owned.source.state=state; owned.source.matrices=matrices;
                owned.source.avatarPose=pose; owned.source.avatarPart=avatarPart;
                if(mask!=DirectionalShadowMask::Opaque)
                {
                    // Authored avatar UVs are actual shader inputs. Preserve
                    // them exactly; snapshot validation rejects nonfinite UVs.
                    if(!avatar)
                    {
                        SimpleUVRecoveryStats recovery;
                        mStage="owned-invalid-mask-uv-recovery";
                        mCheck=recoverSimpleInvalidUVs(group.vertices,group.indices,recovery);
                        if(mCheck!=GrassCheck::Ready) return;
                        mRecoveredUv+=recovery.repairedComponents;
                    }
                    if(!captureTexture(names[group.textureIndex],samplers[group.textureIndex],owned.texture)) return;
                    for(unsigned channel=0;channel<4;++channel)
                        owned.source.state.textureSwizzle[channel]=static_cast<std::uint32_t>(mSwizzles[owned.texture][channel]);
                }
                // Every ordered corner keeps all of its captured shader-input
                // bytes. Identical payloads can share a physical vertex after
                // material splitting/UV recovery, before aggregate cap admission.
                // Keep the complete index tape, including repeats created here.
                ShadowVertexWeldStats weld;
                mStage="byte-exact-shadow-vertex-weld";
                mCheck=weldShadowVertices(group.vertices,group.indices,&weld);
                if(mCheck!=GrassCheck::Ready)
                {
                    mDiagnostic="check="+std::to_string(static_cast<unsigned>(mCheck));
                    return;
                }
                mVertexWeldSource+=weld.sourceVertices; mVertexWeldOwned+=weld.ownedVertices;
                mVertexWeldMerged+=weld.mergedVertices; mVertexWeldDraws+=weld.mergedVertices!=0;
                owned.source.geometry.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
                owned.source.geometry.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                    (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
                if(!owned.source.geometry.revision) owned.source.geometry.revision=1;
                owned.source.geometry.textureMatrix=animation; owned.source.geometry.skinned=rigged;
                const char* geometryDiagnostic="none";
                mCheck=mGeometry.intern(std::move(group.vertices),std::move(group.indices),
                    DirectionalShadowSnapshot::maxVertices,DirectionalShadowSnapshot::maxIndices,
                    owned.geometry,&geometryDiagnostic);
                if(mCheck!=GrassCheck::Ready) {
                    mStage=geometryDiagnostic;
                    const bool vertexLimit=std::strcmp(geometryDiagnostic,"shadow-vertex-count-limit")==0;
                    mDiagnostic="owned="+std::to_string(vertexLimit?mGeometry.vertexCount():mGeometry.indexCount())+
                        " incoming="+std::to_string(vertexLimit?group.vertices.size():group.indices.size())+
                        " limit="+std::to_string(vertexLimit?DirectionalShadowSnapshot::maxVertices:
                            DirectionalShadowSnapshot::maxIndices);
                    return;
                }
                mVertices=mGeometry.vertexCount(); mIndices=mGeometry.indexCount(); ++mDraws;
                mOwned[cascade].push_back(std::move(owned));
                if(avatar)
                {
                    ++mSystemAvatarOwned;
                }
            }
        }
        catch(const std::exception& error) { mCheck=GrassCheck::Limit; mDiagnostic=error.what(); }
        catch(...) { mCheck=GrassCheck::Limit; mDiagnostic="shadow-capture-exception"; }
    }
    void afterAvatar(unsigned cascade,LLViewerJointMesh& joint,LLFace& face,bool dummy,
        U32 first,U32 last,U32 drawCount,U32 drawOffset)
    {
        DirectionalShadowMask mask{};
        if(!drawCount || !classifyAvatar(LLGLSLShader::sCurBoundShaderPtr,mask)) return;
        auto* mesh=joint.getMesh();
        auto* avatar=mesh?dynamic_cast<LLVOAvatar*>(mesh->getAvatar()):nullptr;
        if(gCubeSnapshot || !LLPipeline::sShadowRender || LLPipeline::sRenderingHUDs ||
            LLPipeline::sReflectionRender || LLPipeline::sImpostorRender || dummy ||
            (avatar && (avatar->mIsDummy || avatar->isUIAvatar() || avatar->isControlAvatar() || avatar->isImpostor())))
            { ++mSystemAvatarExcluded; return; }
        if(mCheck!=GrassCheck::Ready) return;
        mStage="actual-system-avatar-shadow-source";
        if(!mesh || !avatar || avatar->isDead() || !mesh->hasWeights() || last<first ||
            gPipeline.mHeroProbeManager.isMirrorPass() || gPipeline.mHeroProbeManager.isRenderingPlanarMirror())
            { mDiagnostic="unsupported-system-avatar-shadow-source"; mCheck=GrassCheck::Unsupported; return; }
        const auto kind=joint.getMeshID();
        DirectionalShadowAvatarPart part=DirectionalShadowAvatarPart::None;
        if(mask==DirectionalShadowMask::Opaque && (kind==LLAvatarAppearanceDefines::MESH_ID_HEAD ||
            kind==LLAvatarAppearanceDefines::MESH_ID_UPPER_BODY || kind==LLAvatarAppearanceDefines::MESH_ID_LOWER_BODY))
            part=DirectionalShadowAvatarPart::Body;
        else if(mask!=DirectionalShadowMask::Opaque)
        {
            if(kind==LLAvatarAppearanceDefines::MESH_ID_HAIR) part=DirectionalShadowAvatarPart::Hair;
            else if(kind==LLAvatarAppearanceDefines::MESH_ID_EYELASH) part=DirectionalShadowAvatarPart::Lashes;
            else if(kind==LLAvatarAppearanceDefines::MESH_ID_SKIRT) part=DirectionalShadowAvatarPart::Skirt;
        }
        if(part==DirectionalShadowAvatarPart::None)
            { mDiagnostic="unsupported-system-avatar-shadow-mesh-permutation"; mCheck=GrassCheck::Unsupported; return; }
        afterDraw(cascade,face.getVertexBuffer(),first,last-first+1,drawOffset,drawCount,1,nullptr,false,false,part);
    }
    void finish()
    {
        auto& result=pending(); result.frame=mParameters.identity.frame; result.snapshot.clear(); result.projectors.clear();
        try
        {
            if(mCheck==GrassCheck::Ready)
            {
                mStage="owned-four-cascade-snapshot";
                std::array<std::vector<DirectionalShadowCasterSource>,4> storage;
                std::array<DirectionalShadowCascadeSource,4> sources{};
                for(unsigned cascade=0;cascade<4;++cascade)
                {
                    storage[cascade].reserve(mOwned[cascade].size());
                    for(auto& draw:mOwned[cascade])
                    {
                        draw.source.geometry.vertices=draw.geometry->vertices.data();
                        draw.source.geometry.vertexCount=draw.geometry->vertices.size();
                        draw.source.geometry.indices=draw.geometry->indices.data();
                        draw.source.geometry.indexCount=draw.geometry->indices.size();
                        if(draw.source.state.mask!=DirectionalShadowMask::Opaque)
                            draw.source.maskImage=&mTextures[draw.texture];
                        storage[cascade].push_back(draw.source);
                    }
                    sources[cascade]={mComplete[cascade],storage[cascade].data(),storage[cascade].size()};
                }
                GrassCaptureDiagnostic detail;
                mCheck=result.snapshot.capture(mParameters,sources,&detail);
                if(mCheck!=GrassCheck::Ready)
                {
                    std::ostringstream failure;
                    failure << std::setprecision(std::numeric_limits<float>::max_digits10)
                        << (detail.attribute?detail.attribute:"snapshot-admission")
                        << " draw=" << detail.sourceDraw << " element=" << detail.element;
                    std::size_t local=detail.sourceDraw;
                    for(unsigned cascade=0;cascade<4;++cascade)
                    {
                        if(local>=mOwned[cascade].size()) { local-=mOwned[cascade].size(); continue; }
                        const auto& draw=mOwned[cascade][local];
                        failure << " cascade=" << cascade << " cascadeDraw=" << local
                            << " resource=" << draw.source.geometry.resource
                            << " vertices=" << draw.geometry->vertices.size()
                            << " indices=" << draw.geometry->indices.size()
                            << " shaderPaletteJoints=" << draw.source.matrices.skin.joints.size();
                        if(detail.attribute && std::strcmp(detail.attribute,"shadow-skin-weight")==0 &&
                            detail.element<draw.geometry->vertices.size())
                        {
                            const auto& packed=draw.geometry->vertices[detail.element].weights;
                            float sum=0; bool finite=true,missingJoint=false;
                            failure << " packedWeights=";
                            for(unsigned lane=0;lane<4;++lane)
                            {
                                if(lane) failure << ',';
                                failure << packed[lane];
                            }
                            failure << " clampedJoints=";
                            for(unsigned lane=0;lane<4;++lane)
                            {
                                if(lane) failure << ',';
                                if(!std::isfinite(packed[lane]))
                                    { finite=false; failure << "nonfinite"; continue; }
                                const float index=std::floor(packed[lane]),weight=packed[lane]-index;
                                const float clamped=std::max(0.f,std::min(
                                    static_cast<float>(SkinPalette::maxJoints-1),index));
                                sum+=weight; failure << clamped;
                                missingJoint|=weight>0 && clamped>=draw.source.matrices.skin.joints.size();
                            }
                            failure << " fractionalSum=" << sum << " weightFailure="
                                << (!finite?"nonfinite-packed-weight":missingJoint?"active-joint-outside-owned-palette":
                                    sum<=0?"zero-fractional-sum":"nonfinite-fractional-sum");
                        }
                        break;
                    }
                    mDiagnostic=failure.str();
                }
            }
        }
        catch(const std::exception& error) { mCheck=GrassCheck::Limit; mDiagnostic=error.what(); result.snapshot.clear(); }
        catch(...) { mCheck=GrassCheck::Limit; mDiagnostic="shadow-snapshot-exception"; result.snapshot.clear(); }
        if(mCheck==GrassCheck::Ready)
        {
            try
            {
                std::array<std::vector<DirectionalShadowCasterSource>,2> storage;
                std::array<DirectionalShadowCascadeSource,2> sources{};
                for(unsigned slot=0;slot<2;++slot)
                {
                    for(auto& draw:mOwned[slot+4])
                    {
                        draw.source.geometry.vertices=draw.geometry->vertices.data();
                        draw.source.geometry.vertexCount=draw.geometry->vertices.size();
                        draw.source.geometry.indices=draw.geometry->indices.data();
                        draw.source.geometry.indexCount=draw.geometry->indices.size();
                        if(draw.source.state.mask!=DirectionalShadowMask::Opaque) draw.source.maskImage=&mTextures[draw.texture];
                        storage[slot].push_back(draw.source);
                    }
                    sources[slot]={mComplete[slot+4],storage[slot].data(),storage[slot].size()};
                }
                GrassCaptureDiagnostic detail;
                const auto check=result.projectors.capture(mProjectorParameters,sources,&detail);
                result.projectorDiagnostic=check==GrassCheck::Ready?"ready":
                    std::string(detail.attribute?detail.attribute:"projector-snapshot-admission")+
                    " draw="+std::to_string(detail.sourceDraw)+" element="+std::to_string(detail.element);
            }
            catch(...) { result.projectors.clear(); result.projectorDiagnostic="projector-snapshot-exception"; }
        }
        else result.projectorDiagnostic=std::string(mStage)+":"+mDiagnostic;
        LL_INFOS("Firedodo") << "NativeProjectorShadowCapture " << (result.projectors.ready()?"PASS":"FAIL")
            << " frame=" << mParameters.identity.frame << " enabled=" << mProjectorParameters.enabled
            << " activeSlots=" << mProjectorParameters.activeSlots[0] << ',' << mProjectorParameters.activeSlots[1]
            << " slotDraws=" << mOwned[4].size() << ',' << mOwned[5].size()
            << " aggregateLightDraws=" << mDraws << " aggregateUniqueVertices=" << mVertices
            << " aggregateUniqueIndices=" << mIndices << " aggregateGeometryReuses=" << mGeometry.reuseCount()
            << " aggregateIndexTopologyReuses=" << mGeometry.indexReuseCount()
            << " aggregateIndexSpanReuses=" << mGeometry.indexSpanReuseCount()
            << " aggregateIndexSpanSaved=" << mGeometry.indexSpanSavedCount()
            << " snapshotIndexSpanReuses=" << result.projectors.indexSpanReuses()
            << " snapshotIndexSpanSaved=" << result.projectors.indexSpanSavedIndices()
            << " vertexWeldDraws=" << mVertexWeldDraws
            << " vertexWeldSource=" << mVertexWeldSource << " vertexWeldOwned=" << mVertexWeldOwned
            << " vertexWeldMerged=" << mVertexWeldMerged
            << systemAvatarCensus(result.projectors)
            << " glShadowImageImports=0 reason=" << result.projectorDiagnostic << LL_ENDL;
        result.diagnostic=mCheck==GrassCheck::Ready?"ready":std::string(mStage)+":"+mDiagnostic;
        LL_INFOS("Firedodo") << "NativeDirectionalShadowCapture " << (result.snapshot.ready()?"PASS":"FAIL")
            << " frame=" << mParameters.identity.frame << " enabled=" << mParameters.enabled
            << " stage=" << mStage << " check=" << static_cast<unsigned>(mCheck)
            << " renderedDraws=" << mRendered << " ownedDraws=" << mDraws << " rigged=" << mRigged
            << " renderedByCascade=" << mRenderedByCascade[0] << ',' << mRenderedByCascade[1] << ','
                << mRenderedByCascade[2] << ',' << mRenderedByCascade[3]
            << " ownedByCascade=" << mOwned[0].size() << ',' << mOwned[1].size() << ','
                << mOwned[2].size() << ',' << mOwned[3].size()
            << " repeatedIndexTriangles=" << mRepeatedIndexTriangles
            << " repeatedIndexTrianglesByCascade=" << mRepeatedIndexTrianglesByCascade[0] << ','
                << mRepeatedIndexTrianglesByCascade[1] << ',' << mRepeatedIndexTrianglesByCascade[2] << ','
                << mRepeatedIndexTrianglesByCascade[3]
            << " emptySourceDraws=" << mEmptySourceDraws
            << " observedSourceRanges=" << mObservedSourceRanges.size()
            << " sourceRangeCensusComplete=" << (mCheck==GrassCheck::Ready)
            << " geometryReusedDraws=" << mGeometry.reuseCount()
            << " snapshotGeometryReusedDraws=" << result.snapshot.geometryReuses()
            << " indexTopologyReusedDraws=" << mGeometry.indexReuseCount()
            << " snapshotIndexTopologyReusedDraws=" << result.snapshot.indexReuses()
            << " indexSpanReusedDraws=" << mGeometry.indexSpanReuseCount()
            << " indexSpanSaved=" << mGeometry.indexSpanSavedCount()
            << " snapshotIndexSpanReusedDraws=" << result.snapshot.indexSpanReuses()
            << " snapshotIndexSpanSaved=" << result.snapshot.indexSpanSavedIndices()
            << " indexStorage=shared-local-topology indexSpanStorage=exact-contained-triangle-aligned"
            << " geometryStorage=byte-exact-shared-no-dropped-draws"
            << " vertexWeld=byte-exact-ordered-corners"
            << " vertexWeldDraws=" << mVertexWeldDraws
            << " vertexWeldSource=" << mVertexWeldSource << " vertexWeldOwned=" << mVertexWeldOwned
            << " vertexWeldMerged=" << mVertexWeldMerged
            << " drawLimit=" << DirectionalShadowSnapshot::maxDraws
            << " vertexLimit=" << DirectionalShadowSnapshot::maxVertices
            << " indexLimit=" << DirectionalShadowSnapshot::maxIndices
            << " animated=" << mAnimated << " terrain=" << mTerrain << " tree=" << mTree
            << " systemAvatarRenderedDraws=" << mSystemAvatarRendered
            << " systemAvatarOwnedDraws=" << mSystemAvatarOwned << " systemAvatarExcludedDraws=" << mSystemAvatarExcluded
            << " skippedCustomGLTFSceneManagerInvocations=" << mCustomGLTFSkipped
            << " ownedVertices=" << mVertices << " ownedIndices=" << mIndices
            << " ownedMaskTextures=" << mTextures.size() << " ownedTextureBytes=" << mTextureBytes
            << " sourceTextureBytes=" << mSourceTextureBytes << " maskStorage=selected-channel"
            << " recoveredUVComponents=" << mRecoveredUv
            << systemAvatarCensus(result.snapshot)
            << " path=actual-light-cull,owned-casters,no-gl-shadow-or-scene-pixels reason=" << result.diagnostic << LL_ENDL;
    }
};

inline bool FrameCapture::depthUnit()
{
    mStage="shadow-depth-bias-calibration";
    GLint framebuffer=0,bits=0;
    if(!glGetFramebufferAttachmentParameteriv) { mCheck=GrassCheck::Unsupported; return false; }
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&framebuffer);
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,framebuffer?GL_DEPTH_ATTACHMENT:GL_DEPTH,
        GL_FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE,&bits);
    if(glGetError()!=GL_NO_ERROR || bits!=24)
        { mDiagnostic="unsupported-shadow-bias-depth-format"; mCheck=GrassCheck::Unsupported; return false; }
#if LL_WINDOWS
    const auto context=wglGetCurrentContext(); const auto revision=llgl_context::revision();
    struct Cache { HGLRC context=nullptr; U64 revision=0; float unit=0; };
    static thread_local Cache cache;
    if(!context) { mDiagnostic="missing-shadow-gl-context"; mCheck=GrassCheck::Unsupported; return false; }
    if(cache.context==context && cache.revision==revision && cache.unit>0)
        { mDepthUnit=cache.unit; return true; }
    struct Api
    {
#define FIREDODO_SHADOW_PROBE_GL(name) decltype(::name) name=::name;
        FIREDODO_SHADOW_PROBE_GL(glCreateTextures)
        FIREDODO_SHADOW_PROBE_GL(glTextureStorage2D)
        FIREDODO_SHADOW_PROBE_GL(glCreateFramebuffers)
        FIREDODO_SHADOW_PROBE_GL(glNamedFramebufferTexture)
        FIREDODO_SHADOW_PROBE_GL(glNamedFramebufferDrawBuffer)
        FIREDODO_SHADOW_PROBE_GL(glNamedFramebufferReadBuffer)
        FIREDODO_SHADOW_PROBE_GL(glCheckNamedFramebufferStatus)
        FIREDODO_SHADOW_PROBE_GL(glDeleteFramebuffers)
        FIREDODO_SHADOW_PROBE_GL(glClearNamedFramebufferfv)
        FIREDODO_SHADOW_PROBE_GL(glCreateVertexArrays)
        FIREDODO_SHADOW_PROBE_GL(glDeleteVertexArrays)
        FIREDODO_SHADOW_PROBE_GL(glBindVertexArray)
        FIREDODO_SHADOW_PROBE_GL(glCreateShader)
        FIREDODO_SHADOW_PROBE_GL(glShaderSource)
        FIREDODO_SHADOW_PROBE_GL(glCompileShader)
        FIREDODO_SHADOW_PROBE_GL(glGetShaderiv)
        FIREDODO_SHADOW_PROBE_GL(glDeleteShader)
        FIREDODO_SHADOW_PROBE_GL(glCreateProgram)
        FIREDODO_SHADOW_PROBE_GL(glAttachShader)
        FIREDODO_SHADOW_PROBE_GL(glLinkProgram)
        FIREDODO_SHADOW_PROBE_GL(glGetProgramiv)
        FIREDODO_SHADOW_PROBE_GL(glDeleteProgram)
        FIREDODO_SHADOW_PROBE_GL(glUseProgram)
        FIREDODO_SHADOW_PROBE_GL(glGetUniformLocation)
        FIREDODO_SHADOW_PROBE_GL(glUniform1f)
        FIREDODO_SHADOW_PROBE_GL(glBindFramebuffer)
        FIREDODO_SHADOW_PROBE_GL(glGetTextureImage)
        FIREDODO_SHADOW_PROBE_GL(glBindBuffer)
        FIREDODO_SHADOW_PROBE_GL(glGetDoublei_v)
        FIREDODO_SHADOW_PROBE_GL(glGetFloati_v)
        FIREDODO_SHADOW_PROBE_GL(glIsEnabledi)
        FIREDODO_SHADOW_PROBE_GL(glEnablei)
        FIREDODO_SHADOW_PROBE_GL(glDisablei)
        FIREDODO_SHADOW_PROBE_GL(glViewportIndexedf)
        FIREDODO_SHADOW_PROBE_GL(glDepthRangeIndexed)
        FIREDODO_SHADOW_PROBE_GL(glPolygonOffsetClamp)
        FIREDODO_SHADOW_PROBE_GL(glGetQueryiv)
#undef FIREDODO_SHADOW_PROBE_GL
#define FIREDODO_SHADOW_PROBE_CORE(name) decltype(&::name) name=&::name;
        FIREDODO_SHADOW_PROBE_CORE(glDeleteTextures)
        FIREDODO_SHADOW_PROBE_CORE(glGetIntegerv)
        FIREDODO_SHADOW_PROBE_CORE(glGetBooleanv)
        FIREDODO_SHADOW_PROBE_CORE(glGetFloatv)
        FIREDODO_SHADOW_PROBE_CORE(glIsEnabled)
        FIREDODO_SHADOW_PROBE_CORE(glEnable)
        FIREDODO_SHADOW_PROBE_CORE(glDisable)
        FIREDODO_SHADOW_PROBE_CORE(glDepthFunc)
        FIREDODO_SHADOW_PROBE_CORE(glDepthMask)
        FIREDODO_SHADOW_PROBE_CORE(glPolygonMode)
        FIREDODO_SHADOW_PROBE_CORE(glPolygonOffset)
        FIREDODO_SHADOW_PROBE_CORE(glPixelStorei)
        FIREDODO_SHADOW_PROBE_CORE(glDrawArrays)
        FIREDODO_SHADOW_PROBE_CORE(glGetError)
#undef FIREDODO_SHADOW_PROBE_CORE
    } api;
    if(!calibrateGlowDepthBiasUnit(api,mDepthUnit,mDiagnostic)) { mCheck=GrassCheck::Unsupported; return false; }
    cache={context,revision,mDepthUnit}; return true;
#else
    mDiagnostic="unsupported-shadow-depth-bias-platform"; mCheck=GrassCheck::Unsupported; return false;
#endif
}

inline thread_local FrameCapture* activeFrame=nullptr;
inline thread_local int activeCascade=-1;
class FrameScope
{
    std::unique_ptr<FrameCapture> mCapture;
    FrameCapture* mPrevious=nullptr;
public:
    FrameScope(bool requested,Id frame)
    {
        if(!requested) return;
        mCapture=std::make_unique<FrameCapture>(frame); mPrevious=activeFrame; activeFrame=mCapture.get();
    }
    FrameScope(const FrameScope&)=delete;
    FrameScope& operator=(const FrameScope&)=delete;
    ~FrameScope() { if(mCapture) { activeFrame=mPrevious; mCapture->finish(); } }
    void configure(DirectionalShadowParameters parameters) { if(mCapture) mCapture->configure(std::move(parameters)); }
    void clearCascade(unsigned cascade) { if(mCapture) mCapture->clearCascade(cascade); }
    void configureProjectors(ProjectorShadowParameters parameters) { if(mCapture) mCapture->configureProjectors(std::move(parameters)); }
    bool armed() const { return bool(mCapture); }
};
class CascadeScope
{
    int mPrevious=-1;
    unsigned mCascade=0;
    FrameCapture* mFrame=nullptr;
public:
    CascadeScope(unsigned cascade,const std::array<float,16>& eyeToShadow):mCascade(cascade)
    {
        if(!activeFrame || cascade>=6) return;
        mFrame=activeFrame; mPrevious=activeCascade; activeCascade=static_cast<int>(cascade);
        mFrame->beginCascade(cascade,eyeToShadow);
    }
    CascadeScope(const CascadeScope&)=delete;
    CascadeScope& operator=(const CascadeScope&)=delete;
    ~CascadeScope() { if(mFrame) { mFrame->endCascade(mCascade); activeCascade=mPrevious; } }
};
inline void afterDraw(LLDrawInfo& draw)
{
    if(activeFrame && activeCascade>=0 && draw.mEnd>=draw.mStart)
        activeFrame->afterDraw(static_cast<unsigned>(activeCascade),draw.mVertexBuffer.get(),draw.mStart,
            U32(draw.mEnd)-draw.mStart+1,draw.mOffset,draw.mCount,
            std::max<std::size_t>(1,draw.mTextureList.size()),&draw);
}
inline void afterTerrain(LLFace& face)
{
    if(activeFrame && activeCascade>=0 && face.getVertexBuffer())
        activeFrame->afterDraw(static_cast<unsigned>(activeCascade),face.getVertexBuffer(),face.getGeomIndex(),
            face.getGeomCount(),static_cast<U32>(face.getIndicesStart()),face.getIndicesCount(),1,nullptr,true);
}
inline void afterTree(LLVertexBuffer& buffer)
{
    if(activeFrame && activeCascade>=0)
        activeFrame->afterDraw(static_cast<unsigned>(activeCascade),&buffer,0,buffer.getNumVerts(),0,
            buffer.getNumIndices(),1,nullptr,false,true);
}
inline void afterAvatar(LLViewerJointMesh& joint,LLFace& face,bool dummy,
    U32 first,U32 last,U32 count,U32 offset)
{
    if(activeFrame && activeCascade>=0 && activeCascade<6)
        activeFrame->afterAvatar(static_cast<unsigned>(activeCascade),joint,face,dummy,first,last,count,offset);
}
inline void skippedCustomGLTF()
{
    if(activeFrame && activeCascade>=0) activeFrame->skippedCustomGLTF();
}
}
