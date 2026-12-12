/**
 * @file lldrawpool.cpp
 * @brief LLDrawPoolMaterials class implementation
 * @author Jonathan "Geenz" Goodman
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2013, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "lldrawpoolmaterials.h"
#include "llviewershadermgr.h"
#include "llviewercontrol.h"
#include "pipeline.h"
#include "llglcommonfunc.h"
#include "llvoavatar.h"
#include "llframetimer.h"
#include "firedodo_native_legacy_material_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_render_bridge.h"
#include "firedodo_impostor_viewer_capture.h"
#include "firedodo_native_probe_pbr_capture.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <string>
#include <vector>

extern bool gCubeSnapshot;

#if !LL_WINDOWS
struct LLDrawPoolMaterials::NativeCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw
    {
        firedodo_native::LegacyMaterialDrawSource source;
        std::vector<firedodo_native::LegacyMaterialVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,3> textureIndices{};
    };
    Id frame=0;
    firedodo_native::GrassFrameView view;
    firedodo_native::GrassCheck check=firedodo_native::GrassCheck::Ready;
    const char* stage="viewport";
    std::string diagnostic;
    std::vector<OwnedDraw> owned;
    std::vector<GLuint> textureNames;
    std::vector<firedodo_native::SkyTextureSnapshot> textures;
    std::vector<std::array<GLint,4>> swizzles;
    std::array<std::size_t,24> passDraws{};
    std::size_t sourceDraw=0,eligibleDraws=0,staticDraws=0,riggedDraws=0;
    std::size_t capturedSelfRiggedDraws=0,capturedControlRiggedDraws=0,capturedOtherRiggedDraws=0;
    std::size_t riggedUnloadedPaletteSkips=0,ownedVertices=0,ownedIndices=0;
    std::uint64_t ownedTextureBytes=0,attemptedTextureBytes=0,eligibleIndices=0,eligibleRangeVertices=0;
    std::size_t eligibleSelfRiggedDraws=0;
    std::uint32_t seenPasses=0;
    bool sourceCapture=false;
    std::size_t sourceBudget=0,sourceReserved=0;
    firedodo_native::LegacyMaterialUVRecoveryStats uvRecovery;
    firedodo_native::LegacyMaterialFrameRecovery frameRecovery;

    bool reserveSource(std::size_t count,std::size_t stride=1)
    {
        if(!sourceCapture)return true;
        if(sourceReserved>sourceBudget || count>(sourceBudget-sourceReserved)/stride)
            {stage="source-payload-limit";check=firedodo_native::GrassCheck::Limit;return false;}
        sourceReserved+=count*stride;return true;
    }

    explicit NativeCapture(Id capturedFrame,bool boundedSource=false):frame(capturedFrame),sourceCapture(boundedSource)
    {
        using namespace firedodo_native;
        if(sourceCapture)
        {
            const auto& sink=probePbrViewerCapture();
            const auto* face=sink.current();
            if(!sink.active() || !sink.capturesLegacy() || !face || face->payloadBytes>sink.byteLimit())
                {stage="source-payload-scope";check=GrassCheck::Limit;return;}
            sourceBudget=sink.remainingPayloadBytes();
            if(!reserveSource(4+sizeof(SkyTextureSnapshot)+sizeof(SkyTextureMip)+sizeof(GLuint)+sizeof(std::array<GLint,4>)))return;
        }
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[2]<=0 || viewport[3]<=0)
            { check=GrassCheck::InvalidData; return; }
        view.width=static_cast<std::uint32_t>(viewport[2]);
        view.height=static_cast<std::uint32_t>(viewport[3]);
        // Descriptors for inactive roles are explicit owned neutral data. They
        // never stand in for a missing texture on a compiled active sampler.
        SkyTextureSnapshot neutral;
        neutral.resource=std::numeric_limits<Id>::max(); neutral.revision=1;
        neutral.role=SkyTextureRole::Environment; neutral.format=SkyTextureFormat::LinearRGBA8;
        neutral.filter=SkyTextureFilter::Point; neutral.lastMip=0;
        neutral.mips.push_back({1,1,{255,255,255,255}});
        textureNames.push_back(0); textures.push_back(std::move(neutral));
        swizzles.push_back({{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}});
        ownedTextureBytes=4;
    }

    void afterDraw(LLDrawInfo& draw,LLGLSLShader& shader,S32 pass)
    {
        using namespace firedodo_native;
        if(!draw.mCount) return;
        const bool rigged=pass>=12;
        if(check==GrassCheck::Ready) sourceDraw=eligibleDraws;
        ++eligibleDraws;
        ++passDraws[pass];
        if(rigged) ++riggedDraws; else ++staticDraws;
        eligibleIndices+=draw.mCount;
        if(draw.mEnd>=draw.mStart) eligibleRangeVertices+=std::uint64_t(draw.mEnd)-draw.mStart+1;
        if(rigged && draw.mAvatar && draw.mAvatar->isSelf()) ++eligibleSelfRiggedDraws;
        if(check!=GrassCheck::Ready) return;
        try
        {
            GLint cull=GL_BACK,front=GL_CCW;
            glGetIntegerv(GL_CULL_FACE_MODE,&cull); glGetIntegerv(GL_FRONT_FACE,&front);
            if(!glIsEnabled(GL_CULL_FACE) || cull!=GL_BACK || front!=GL_CCW)
                { stage="unsupported-cull-state"; check=GrassCheck::Unsupported; return; }
            if(!draw.mVertexBuffer || draw.mEnd<draw.mStart)
                { stage="source-buffer"; check=GrassCheck::Missing; return; }
            if(owned.size()>=LegacyMaterialSnapshot::maxDraws)
                { stage="draw-limit"; check=GrassCheck::Limit; return; }
            if(!reserveSource(sizeof(OwnedDraw)+sizeof(LegacyMaterialDraw)+sizeof(GrassDrawMatrices)))return;
            const auto localPass=pass%12;
            const bool hasNormalMap=localPass>=6;
            const bool hasSpecularMap=(localPass/3)%2!=0;
            const auto alphaMode=localPass%3==1?LegacyMaterialAlphaMode::AlphaMask:
                localPass%3==2?LegacyMaterialAlphaMode::Emissive:LegacyMaterialAlphaMode::Opaque;
            if(bool(shader.mDefines.count("HAS_NORMAL_MAP"))!=hasNormalMap ||
               bool(shader.mDefines.count("HAS_SPECULAR_MAP"))!=hasSpecularMap ||
               bool(shader.mDefines.count("HAS_SKIN"))!=rigged)
                { stage="shader-permutation"; check=GrassCheck::Unsupported; return; }
            OwnedDraw output;
            output.source.skinned=rigged;
            GrassDrawMatrices matrices;
            std::array<std::uint32_t,3> names{},samplers{};
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(&::glGetError) glGetError=&::glGetError;
            } stateApi;
            stage="effective-draw-state";
            if(!captureLegacyMaterialDrawState(stateApi,shader.mProgramObject,rigged,
                hasNormalMap,hasSpecularMap,alphaMode,output.source.material,matrices,
                output.source.textureMatrix,names,samplers,diagnostic))
                { check=GrassCheck::Unsupported; return; }
            if(rigged)
            {
                stage="owned-skin-palette";
                if(!draw.mAvatar || !draw.mSkinInfo)
                    { check=GrassCheck::Missing; return; }
                static_assert(SkinPalette::maxJoints==LL_MAX_JOINTS_PER_MESH_OBJECT,
                    "Native joint bound must match objectSkinV.glsl");
                const auto& palette=draw.mAvatar->updateSkinInfoMatrixPalette(draw.mSkinInfo);
                const auto count=palette.mMatrixPalette.size();
                if(!count || count>SkinPalette::maxJoints || palette.mGLMp.size()!=count*12)
                    { check=GrassCheck::InvalidData; return; }
                if(!reserveSource(count,sizeof(std::array<float,12>)))return;
                matrices.skin.joints.resize(count);
                for(std::size_t joint=0;joint<count;++joint)
                {
                    std::array<float,12> glJoint{};
                    std::copy_n(palette.mGLMp.data()+joint*12,12,glJoint.begin());
                    matrices.skin.joints[joint]=skinJointFromOpenGL(glJoint);
                }
                if(!matrices.valid()) { check=GrassCheck::InvalidData; return; }
            }
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            stage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset)
                { check=GrassCheck::InvalidData; return; }
            if(count>LegacyMaterialSnapshot::maxVertices ||
               draw.mCount>LegacyMaterialSnapshot::maxIndices-ownedIndices)
                { stage="aggregate-geometry-limit"; check=GrassCheck::Limit; return; }
            // Bound the original range before mapping or allocating it. Index
            // compaction may make the final owned contribution smaller.
            if(!reserveSource(count,sizeof(LegacyMaterialVertex)) ||
               !reserveSource(draw.mCount,sizeof(std::uint32_t)))return;
            output.vertices.resize(count); output.indices.resize(draw.mCount);
            LLStrider<LLVector4a> position,tangent,weights;
            LLStrider<LLVector3> normal;
            LLStrider<LLVector2> uv0,uv1,uv2;
            LLStrider<LLColor4U> color;
            LLStrider<U16> element;
            stage="vertex-and-index-map";
            const bool mapped=buffer->getVertexStrider(position,first,count) &&
                buffer->getNormalStrider(normal,first,count) &&
                buffer->getTexCoord0Strider(uv0,first,count) &&
                (!hasNormalMap || (buffer->getTangentStrider(tangent,first,count) &&
                    buffer->getTexCoord1Strider(uv1,first,count))) &&
                (!hasSpecularMap || buffer->getTexCoord2Strider(uv2,first,count)) &&
                buffer->getColorStrider(color,first,count) &&
                (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                buffer->getIndexStrider(element,draw.mOffset,draw.mCount);
            if(!mapped) { buffer->unmapBuffer(); check=GrassCheck::Missing; return; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                auto& target=output.vertices[vertex];
                std::copy_n(position[vertex].getF32ptr(),3,target.position.begin());
                std::copy_n(normal[vertex].mV,3,target.normal.begin());
                std::copy_n(uv0[vertex].mV,2,target.uv[0].begin());
                std::copy_n(color[vertex].mV,4,target.color.begin());
                if(hasNormalMap)
                {
                    std::copy_n(tangent[vertex].getF32ptr(),4,target.tangent.begin());
                    std::copy_n(uv1[vertex].mV,2,target.uv[1].begin());
                }
                if(hasSpecularMap) std::copy_n(uv2[vertex].mV,2,target.uv[2].begin());
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,target.weights.begin());
            }
            for(U32 index=0;index<draw.mCount;++index)
            {
                if(element[index]<first || element[index]>draw.mEnd)
                    { check=GrassCheck::InvalidData; stage="index-range"; break; }
                output.indices[index]=element[index]-first;
            }
            buffer->unmapBuffer();
            if(check!=GrassCheck::Ready) return;
            stage="indexed-vertex-compaction";
            check=compactLegacyMaterialIndexedVertices(output.vertices,output.indices);
            if(check!=GrassCheck::Ready) return;
            if(output.vertices.size()>LegacyMaterialSnapshot::maxVertices-ownedVertices)
                { stage="aggregate-geometry-limit"; check=GrassCheck::Limit; return; }
            LegacyMaterialUVRecoveryStats recoveredUV;
            GrassCaptureDiagnostic details;
            stage="invalid-uv-recovery";
            check=recoverLegacyMaterialInvalidUVs(output.vertices,output.indices,
                output.source.material,&recoveredUV,&details);
            LegacyMaterialFrameRecovery recoveredFrame;
            if(check==GrassCheck::Ready)
            {
                stage="invalid-frame-recovery";
                check=recoverLegacyMaterialInvalidFrames(output.vertices,output.indices,
                    output.source.material,&recoveredFrame,&details);
            }
            if(check!=GrassCheck::Ready)
            {
                diagnostic=std::string("attribute=")+details.attribute+" element="+
                    std::to_string(details.element)+" component="+std::to_string(details.component)+
                    " value="+std::to_string(details.value);
                return;
            }
            uvRecovery.repairedVertices+=recoveredUV.repairedVertices;
            uvRecovery.repairedComponents+=recoveredUV.repairedComponents;
            uvRecovery.neighborComponents+=recoveredUV.neighborComponents;
            uvRecovery.zeroFallbackComponents+=recoveredUV.zeroFallbackComponents;
            for(std::size_t role=0;role<3;++role)
            {
                uvRecovery.roles[role].repairedVertices+=recoveredUV.roles[role].repairedVertices;
                uvRecovery.roles[role].repairedComponents+=recoveredUV.roles[role].repairedComponents;
                uvRecovery.roles[role].neighborComponents+=recoveredUV.roles[role].neighborComponents;
                uvRecovery.roles[role].zeroFallbackComponents+=recoveredUV.roles[role].zeroFallbackComponents;
            }
            frameRecovery.normals.repairedNormals+=recoveredFrame.normals.repairedNormals;
            frameRecovery.tangents.repairedTangents+=recoveredFrame.tangents.repairedTangents;
            frameRecovery.tangents.repairedSigns+=recoveredFrame.tangents.repairedSigns;
            frameRecovery.parallelTangents+=recoveredFrame.parallelTangents;
            if(recoveredUV.repairedComponents)
                LL_INFOS("Firedodo") << "NativeLegacyMaterialUVRecovery PASS frame=" << frame
                    << " pass=" << pass << " sourceDraw=" << sourceDraw
                    << " sourceBuffer=" << reinterpret_cast<std::uintptr_t>(buffer)
                    << " start=" << draw.mStart << " end=" << draw.mEnd
                    << " offset=" << draw.mOffset << " count=" << draw.mCount
                    << " repairedVertices=" << recoveredUV.repairedVertices
                    << " repairedComponents=" << recoveredUV.repairedComponents
                    << " neighborComponents=" << recoveredUV.neighborComponents
                    << " zeroFallbackComponents=" << recoveredUV.zeroFallbackComponents
                    << " diffuseComponents=" << recoveredUV.roles[0].repairedComponents
                    << " normalComponents=" << recoveredUV.roles[1].repairedComponents
                    << " specularComponents=" << recoveredUV.roles[2].repairedComponents
                    << " undefinedUVParity=0" << LL_ENDL;
            for(std::size_t role=0;role<3;++role)
            {
                if(!names[role]) continue; // Explicit inactive neutral at index0.
                stage="texture-readback";
                if(samplers[role])
                {
                    diagnostic="sampler-object role="+std::to_string(role)+
                        " sampler="+std::to_string(samplers[role]);
                    check=GrassCheck::Unsupported; return;
                }
                std::size_t index=0;
                for(;index<textureNames.size();++index) if(textureNames[index]==names[role]) break;
                if(index==textureNames.size())
                {
                    if(textures.size()>=LegacyMaterialSnapshot::maxTextures)
                        { stage="aggregate-texture-count-limit"; check=GrassCheck::Limit; return; }
                    if(!reserveSource(sizeof(SkyTextureSnapshot)+14*sizeof(SkyTextureMip)+
                        sizeof(GLuint)+sizeof(std::array<GLint,4>)))return;
                    struct TextureApi
                    {
                        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                    } textureApi;
                    SkyTextureSnapshot texture;
                    std::array<GLint,4> swizzle{};
                    if(!legacyMaterialTextureBytesFit(ownedTextureBytes,0))
                        { stage="aggregate-texture-limit"; check=GrassCheck::Limit; return; }
                    auto* cache=sourceCapture?probePbrViewerCapture().textureCache():nullptr;
                    std::uint64_t newlyReadBytes=0;
                    const auto perOwnerRemaining=LegacyMaterialSnapshot::maxTextureBytes-ownedTextureBytes;
                    const auto faceRemaining=sourceCapture?
                        static_cast<std::uint64_t>(sourceBudget-sourceReserved):SkyTextureSnapshot::maxBytes;
                    const auto captured=captureCachedSkyTexture2D(cache,textureApi,names[role],0,
                        gGLManager.mHasAnisotropic,SkyTextureRole::Environment,names[role],
                        texture,&diagnostic,&swizzle,perOwnerRemaining,faceRemaining,&newlyReadBytes);
                    if(captured!=SkyTextureCheck::Ready)
                    {
                        diagnostic="role="+std::to_string(role)+" "+diagnostic;
                        check=captured==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported;
                        return;
                    }
                    const std::uint64_t bytes=skyTextureMipBytes(texture);
                    attemptedTextureBytes=bytes;
                    if(!legacyMaterialTextureBytesFit(ownedTextureBytes,bytes))
                        { stage="aggregate-texture-limit"; check=GrassCheck::Limit; return; }
                    if(newlyReadBytes>(std::numeric_limits<std::size_t>::max)() ||
                        !reserveSource(static_cast<std::size_t>(newlyReadBytes)))return;
                    if(cache)cache->markCharged(names[role]);
                    ownedTextureBytes+=bytes;
                    textureNames.push_back(names[role]); textures.push_back(std::move(texture));
                    swizzles.push_back(swizzle);
                }
                output.textureIndices[role]=index;
                for(unsigned channel=0;channel<4;++channel)
                    output.source.material.textureSwizzles[role][channel]=
                        static_cast<std::uint32_t>(swizzles[index][channel]);
            }
            output.source.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
            output.source.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
            if(!output.source.revision) output.source.revision=1;
            if(draw.mModelMatrix)
            {
                std::array<float,16> gl{}; std::memcpy(gl.data(),draw.mModelMatrix->mMatrix,sizeof(gl));
                output.source.model=treeMatrixFromOpenGL(gl);
            }
            owned.push_back(std::move(output)); view.matrices.push_back(std::move(matrices));
            ownedVertices+=owned.back().vertices.size(); ownedIndices+=owned.back().indices.size();
            if(rigged)
            {
                if(draw.mAvatar->isSelf()) ++capturedSelfRiggedDraws;
                else if(draw.mAvatar->isControlAvatar()) ++capturedControlRiggedDraws;
                else ++capturedOtherRiggedDraws;
            }
        }
        catch(const std::exception& error)
            { diagnostic=error.what(); check=GrassCheck::Limit; }
    }

    void finish(LLDrawPoolMaterials& pool)
    {
        using namespace firedodo_native;
        auto& bridge=FiredodoRenderBridge::getInstance();
        if(sourceCapture && seenPasses!=0x00ffffffu)
            {stage="incomplete-source-pass-sequence";check=GrassCheck::InvalidData;}
        if(!eligibleDraws && check==GrassCheck::Ready)
        {
            if(sourceCapture)
            {
                auto& sink=probePbrViewerCapture();
                const bool completed=sink.emptyLegacy(riggedUnloadedPaletteSkips);
                if(!completed)sink.fail(PbrMeshMode::Opaque,"local-legacy-empty-or-duplicate");
                LL_INFOS("Firedodo") << "NativeBoundedLegacySourceCapture " << (completed?"EMPTY":"FAIL")
                    << " frame=" << frame << " seenPasses=" << seenPasses << " eligibleDraws=0"
                    << " riggedUnloadedPaletteSkips=" << riggedUnloadedPaletteSkips
                    << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0" << LL_ENDL;
                return;
            }
            LL_INFOS("Firedodo") << "NativeLegacyMaterialCapture absent frame=" << frame
                << " staticDraws=0 riggedDraws=0 passes=24 riggedUnloadedPaletteSkips="
                << riggedUnloadedPaletteSkips << LL_ENDL;
            return;
        }
        LegacyMaterialSnapshot snapshot;
        TerrainLightingParameters lighting;
        bool submitted=false;
        std::size_t capturedDraws=0;
        if(check==GrassCheck::Ready)
        {
            try
            {
                if(seenPasses!=0x00ffffffu)
                    { stage="incomplete-pass-sequence"; check=GrassCheck::InvalidData; }
                else if(!sourceCapture)
                {
                    stage="lighting-parameters";
                    if(!bridge.captureNativeLightingParameters(lighting)) check=GrassCheck::InvalidData;
                }
                if(check==GrassCheck::Ready)
                {
                    stage="owned-snapshot";
                    std::vector<LegacyMaterialDrawSource> sources;
                    for(auto& draw:owned)
                    {
                        draw.source.vertices=draw.vertices.data(); draw.source.vertexCount=draw.vertices.size();
                        draw.source.indices=draw.indices.data(); draw.source.indexCount=draw.indices.size();
                        for(std::size_t role=0;role<3;++role)
                            draw.source.textures[role]=&textures[draw.textureIndices[role]];
                        sources.push_back(draw.source);
                    }
                    static Id epoch=0;
                    GrassCaptureDiagnostic details;
                    check=snapshot.capture({frame,++epoch,
                        static_cast<Id>(reinterpret_cast<std::uintptr_t>(&pool)),frame},
                        sources.data(),sources.size(),&details);
                    if(check!=GrassCheck::Ready)
                    {
                        sourceDraw=details.sourceDraw;
                        diagnostic=std::string("attribute=")+details.attribute+" element="+
                            std::to_string(details.element)+" component="+
                            std::to_string(details.component)+" value="+std::to_string(details.value);
                    }
                }
                if(check==GrassCheck::Ready)
                {
                    capturedDraws=snapshot.draws().size();
                    if(sourceCapture)
                    {
                        stage="source-contribution";
                        submitted=probePbrViewerCapture().captureLegacy(std::move(snapshot),std::move(view),eligibleDraws,
                            staticDraws,riggedDraws,riggedUnloadedPaletteSkips,seenPasses);
                    }
                    else
                    {
#if LL_WINDOWS
                        stage="native-render";
                        submitted=bridge.runNativeLegacyMaterialDiagnostic(snapshot,view,&lighting);
#endif
                    }
                }
            }
            catch(const std::exception& error)
                { diagnostic=error.what(); check=GrassCheck::Limit; }
        }
        if(sourceCapture)
        {
            if(!submitted)
            {
                const auto reason=std::string("local-legacy-")+stage+"-failed";
                probePbrViewerCapture().fail(PbrMeshMode::Opaque,reason.c_str());
            }
            LL_INFOS("Firedodo") << "NativeBoundedLegacySourceCapture " << (submitted?"CAPTURED":"FAIL")
                << " frame=" << frame << " seenPasses=" << seenPasses
                << " check=" << static_cast<unsigned>(check) << " stage=" << stage
                << " eligibleDraws=" << eligibleDraws << " staticDraws=" << staticDraws
                << " riggedDraws=" << riggedDraws << " capturedDraws=" << capturedDraws
                << " riggedUnloadedPaletteSkips=" << riggedUnloadedPaletteSkips
                << " sourceReserved=" << sourceReserved << " sourceBudget=" << sourceBudget
                << " ownedTextureBytes=" << ownedTextureBytes << " uniqueTextures=" << (textures.empty()?0:textures.size()-1)
                << " eligibleRangeVertices=" << eligibleRangeVertices << " ownedVertices=" << ownedVertices
                << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0 reason=" << diagnostic << LL_ENDL;
            return;
        }
        for(std::size_t pass=0;pass<passDraws.size();++pass)
            LL_INFOS("Firedodo") << "NativeLegacyMaterialPass frame=" << frame
                << " pass=" << pass << " rigged=" << (pass>=12)
                << " submittedGLDraws=" << passDraws[pass] << LL_ENDL;
        LL_INFOS("Firedodo") << "NativeLegacyMaterialCapture " << (submitted?"PASS":"FAIL")
            << " frame=" << frame << " check=" << static_cast<unsigned>(check)
            << " stage=" << stage << " sourceDraw=" << sourceDraw
            << " staticDraws=" << staticDraws << " riggedDraws=" << riggedDraws
            << " eligibleGLIndices=" << eligibleIndices << " eligibleGLRangeVertices=" << eligibleRangeVertices
            << " eligibleSelfRiggedDraws=" << eligibleSelfRiggedDraws
            << " capturedSelfRiggedDraws=" << capturedSelfRiggedDraws
            << " capturedControlRiggedDraws=" << capturedControlRiggedDraws
            << " capturedOtherRiggedDraws=" << capturedOtherRiggedDraws
            << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
            << " indices=" << snapshot.indices().size() << " textures=" << snapshot.textures().size()
            << " samplers=" << snapshot.samplerTextureIndices().size()
            << " ownedDraws=" << owned.size() << " ownedVertices=" << ownedVertices
            << " ownedIndices=" << ownedIndices << " ownedTextures=" << textures.size()
            << " ownedTextureBytes=" << ownedTextureBytes << " attemptedTextureBytes=" << attemptedTextureBytes
            << " maxTextureBytes=" << LegacyMaterialSnapshot::maxTextureBytes
            << " maxTextures=" << LegacyMaterialSnapshot::maxTextures
            << " maxSamplers=" << LegacyMaterialSnapshot::maxSamplers
            << " maxDraws=" << LegacyMaterialSnapshot::maxDraws
            << " maxVertices=" << LegacyMaterialSnapshot::maxVertices
            << " maxIndices=" << LegacyMaterialSnapshot::maxIndices
            << " riggedUnloadedPaletteSkips=" << riggedUnloadedPaletteSkips
            << " recoveredUVVertices=" << uvRecovery.repairedVertices
            << " recoveredUVComponents=" << uvRecovery.repairedComponents
            << " neighborUVComponents=" << uvRecovery.neighborComponents
            << " zeroFallbackUVComponents=" << uvRecovery.zeroFallbackComponents
            << " repairedNormals=" << frameRecovery.normals.repairedNormals
            << " repairedTangents=" << frameRecovery.tangents.repairedTangents
            << " repairedTangentSigns=" << frameRecovery.tangents.repairedSigns
            << " parallelTangents=" << frameRecovery.parallelTangents
            << " coverage=PASS_MATERIALS_24_STATIC_RIGGED " << diagnostic << LL_ENDL;
        if(!submitted && bridge.nativeTerrainSkyPresentationIncludesLegacyMaterial())
        {
            const auto reason=std::string("native-legacy-material-")+stage+"-failed";
            bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
        }
    }
};
#else
struct LLDrawPoolMaterials::NativeCapture {};
#endif

LLDrawPoolMaterials::LLDrawPoolMaterials()
:  LLRenderPass(LLDrawPool::POOL_MATERIALS)
{

}

LLDrawPoolMaterials::~LLDrawPoolMaterials()=default;

void LLDrawPoolMaterials::prerender()
{
    mShaderLevel = LLViewerShaderMgr::instance()->getShaderLevel(LLViewerShaderMgr::SHADER_OBJECT);
}

S32 LLDrawPoolMaterials::getNumDeferredPasses()
{
    // 12 render passes times 2 (one for each rigged and non rigged)
    return 12*2;
}

void LLDrawPoolMaterials::beginDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;

    bool rigged = false;
    if (pass >= 12)
    {
        rigged = true;
        pass -= 12;
    }
    U32 shader_idx[] =
    {
        0, //LLRenderPass::PASS_MATERIAL,
        //1, //LLRenderPass::PASS_MATERIAL_ALPHA,
        2, //LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
        3, //LLRenderPass::PASS_MATERIAL_ALPHA_GLOW,
        4, //LLRenderPass::PASS_SPECMAP,
        //5, //LLRenderPass::PASS_SPECMAP_BLEND,
        6, //LLRenderPass::PASS_SPECMAP_MASK,
        7, //LLRenderPass::PASS_SPECMAP_GLOW,
        8, //LLRenderPass::PASS_NORMMAP,
        //9, //LLRenderPass::PASS_NORMMAP_BLEND,
        10, //LLRenderPass::PASS_NORMMAP_MASK,
        11, //LLRenderPass::PASS_NORMMAP_GLOW,
        12, //LLRenderPass::PASS_NORMSPEC,
        //13, //LLRenderPass::PASS_NORMSPEC_BLEND,
        14, //LLRenderPass::PASS_NORMSPEC_MASK,
        15, //LLRenderPass::PASS_NORMSPEC_GLOW,
    };

    U32 idx = shader_idx[pass];

    mShader = &(gDeferredMaterialProgram[idx]);

    if (rigged)
    {
        llassert(mShader->mRiggedVariant != nullptr);
        mShader = mShader->mRiggedVariant;
    }

    gPipeline.bindDeferredShader(*mShader);
}

void LLDrawPoolMaterials::endDeferredPass(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;

    mShader->unbind();

    LLRenderPass::endRenderPass(pass);
}

void LLDrawPoolMaterials::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_MATERIAL;
#if !LL_WINDOWS
    const S32 fullPass=pass;
    const bool mainView=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active() && firedodo_native::probePbrViewerCapture().capturesLegacy();
    const bool nativeCapture=sourceCapture || (mainView &&
        FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesLegacyMaterial());
    if((mainView || sourceCapture) && fullPass==0)
    {
        mNativeCapture.reset();
        if(nativeCapture)
        {
            try { mNativeCapture=std::make_unique<NativeCapture>(LLFrameTimer::getFrameCount(),sourceCapture); }
            catch(const std::exception&)
            {
                if(sourceCapture)firedodo_native::probePbrViewerCapture().fail(
                    firedodo_native::PbrMeshMode::Opaque,"local-legacy-capture-allocation-failed");
                else FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(
                        "native-legacy-material-capture-allocation-failed");
            }
        }
    }
    auto* capture=nativeCapture && mNativeCapture &&
        mNativeCapture->sourceCapture==sourceCapture &&
        mNativeCapture->frame==static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount())?
        mNativeCapture.get():nullptr;
    if(capture)
    {
        if(sourceCapture && (capture->seenPasses&(1u<<fullPass)))
            {capture->stage="duplicate-source-pass";capture->check=firedodo_native::GrassCheck::InvalidData;}
        capture->seenPasses|=1u<<fullPass;
    }
#endif
    static const U32 type_list[] =
    {
        LLRenderPass::PASS_MATERIAL,
        //LLRenderPass::PASS_MATERIAL_ALPHA,
        LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
        LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
        LLRenderPass::PASS_SPECMAP,
        //LLRenderPass::PASS_SPECMAP_BLEND,
        LLRenderPass::PASS_SPECMAP_MASK,
        LLRenderPass::PASS_SPECMAP_EMISSIVE,
        LLRenderPass::PASS_NORMMAP,
        //LLRenderPass::PASS_NORMMAP_BLEND,
        LLRenderPass::PASS_NORMMAP_MASK,
        LLRenderPass::PASS_NORMMAP_EMISSIVE,
        LLRenderPass::PASS_NORMSPEC,
        //LLRenderPass::PASS_NORMSPEC_BLEND,
        LLRenderPass::PASS_NORMSPEC_MASK,
        LLRenderPass::PASS_NORMSPEC_EMISSIVE,
    };

    bool rigged = false;
    if (pass >= 12)
    {
        rigged = true;
        pass -= 12;
    }

    llassert(pass < sizeof(type_list)/sizeof(U32));

    U32 type = type_list[pass];
    if (rigged)
    {
        type += 1;
    }

    LLCullResult::drawinfo_iterator begin = gPipeline.beginRenderMap(type);
    LLCullResult::drawinfo_iterator end = gPipeline.endRenderMap(type);

    F32 lastIntensity = 0.f;
    F32 lastFullbright = 0.f;
    F32 lastMinimumAlpha = 0.f;
    LLVector4 lastSpecular = LLVector4(0, 0, 0, 0);

    GLint intensity = mShader->getUniformLocation(LLShaderMgr::ENVIRONMENT_INTENSITY);
    GLint brightness = mShader->getUniformLocation(LLShaderMgr::EMISSIVE_BRIGHTNESS);
    GLint minAlpha = mShader->getUniformLocation(LLShaderMgr::MINIMUM_ALPHA);
    GLint specular = mShader->getUniformLocation(LLShaderMgr::SPECULAR_COLOR);

    GLint diffuseChannel = mShader->enableTexture(LLShaderMgr::DIFFUSE_MAP);
    GLint specChannel = mShader->enableTexture(LLShaderMgr::SPECULAR_MAP);
    GLint normChannel = mShader->enableTexture(LLShaderMgr::BUMP_MAP);

    LLTexture* lastNormalMap = nullptr;
    LLTexture* lastSpecMap = nullptr;
    LLTexture* lastDiffuse = nullptr;

    gGL.getTexUnit(diffuseChannel)->unbindFast(LLTexUnit::TT_TEXTURE);

#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    const bool zeroGlShader = firedodoIsNativeD3D12ZeroGlModeActive() ||
                              (mShader->mProgramObject == 0 || mShader->mProgramObject >= 0x40000000u);

    if (intensity > -1 && !zeroGlShader)
    {
        glUniform1f(intensity, lastIntensity);
    }

    if (brightness > -1 && !zeroGlShader)
    {
        glUniform1f(brightness, lastFullbright);
    }

    if (minAlpha > -1 && !zeroGlShader)
    {
        glUniform1f(minAlpha, lastMinimumAlpha);
    }

    if (specular > -1 && !zeroGlShader)
    {
        glUniform4fv(specular, 1, lastSpecular.mV);
    }
#endif

    const LLVOAvatar* lastAvatar = nullptr;
    U64 lastMeshId = 0;
    bool skipLastSkin = false;

    for (LLCullResult::drawinfo_iterator i = begin; i != end; )
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_MATERIAL("materials draw loop");
        LLDrawInfo& params = **i;

        LLCullResult::increment_iterator(i, end);

        if (specular > -1 && params.mSpecColor != lastSpecular)
        {
            lastSpecular = params.mSpecColor;
#if !LL_WINDOWS
            if (!zeroGlShader)
            {
                glUniform4fv(specular, 1, lastSpecular.mV);
            }
#endif
        }

        if (intensity != -1 && lastIntensity != params.mEnvIntensity)
        {
            lastIntensity = params.mEnvIntensity;
#if !LL_WINDOWS
            if (!zeroGlShader)
            {
                glUniform1f(intensity, lastIntensity);
            }
#endif
        }

        if (minAlpha > -1 && lastMinimumAlpha != params.mAlphaMaskCutoff)
        {
            lastMinimumAlpha = params.mAlphaMaskCutoff;
#if !LL_WINDOWS
            if (!zeroGlShader)
            {
                glUniform1f(minAlpha, lastMinimumAlpha);
            }
#endif
        }

        F32 fullbright = params.mFullbright ? 1.f : 0.f;
        if (brightness > -1 && lastFullbright != fullbright)
        {
            lastFullbright = fullbright;
#if !LL_WINDOWS
            if (!zeroGlShader)
            {
                glUniform1f(brightness, lastFullbright);
            }
#endif
        }

        if (normChannel > -1 && params.mNormalMap != lastNormalMap)
        {
            lastNormalMap = params.mNormalMap;
            llassert(lastNormalMap);
            gGL.getTexUnit(normChannel)->bindFast(lastNormalMap);
        }

        if (specChannel > -1 && params.mSpecularMap != lastSpecMap)
        {
            lastSpecMap = params.mSpecularMap;
            llassert(lastSpecMap);
            gGL.getTexUnit(specChannel)->bindFast(lastSpecMap);
        }

        if (params.mTexture != lastDiffuse)
        {
            lastDiffuse = params.mTexture;
            if (lastDiffuse)
            {
                gGL.getTexUnit(diffuseChannel)->bindFast(lastDiffuse);
            }
            else
            {
                gGL.getTexUnit(diffuseChannel)->unbindFast(LLTexUnit::TT_TEXTURE);
            }
        }

        // upload matrix palette to shader
        if (rigged)
        {
            if (!uploadMatrixPalette(params.mAvatar, params.mSkinInfo, lastAvatar, lastMeshId, skipLastSkin))
            {
#if !LL_WINDOWS
                if(capture && params.mCount) ++capture->riggedUnloadedPaletteSkips;
#endif
                continue;
            }
        }

        applyModelMatrix(params);

        bool tex_setup = false;

        //not batching textures or batch has only 1 texture -- might need a texture matrix
        if (params.mTextureMatrix)
        {
            gGL.getTexUnit(0)->activate();
            gGL.matrixMode(LLRender::MM_TEXTURE);

            gGL.loadMatrix((GLfloat*)params.mTextureMatrix->mMatrix);
            gPipeline.mTextureMatrixOps++;

            tex_setup = true;
        }

        /*if (params.mGroup)  // TOO LATE
        {
            params.mGroup->rebuildMesh();
        }*/

        params.mVertexBuffer->setBuffer();
        params.mVertexBuffer->drawRange(LLRender::TRIANGLES, params.mStart, params.mEnd, params.mCount, params.mOffset);

#if !LL_WINDOWS
        firedodoCaptureImpostorLegacyAfterDraw(params,static_cast<unsigned>(fullPass));
        if(capture) capture->afterDraw(params,*mShader,fullPass);
#endif

        if (tex_setup)
        {
            gGL.getTexUnit(0)->activate();
            gGL.loadIdentity();
            gGL.matrixMode(LLRender::MM_MODELVIEW);
        }
    }
#if !LL_WINDOWS
    if((mainView || sourceCapture) && fullPass==23 && mNativeCapture)
    {
        if(capture) capture->finish(*this);
        mNativeCapture.reset();
    }
#endif
}
