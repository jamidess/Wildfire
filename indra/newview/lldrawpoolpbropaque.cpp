/**
 * @file lldrawpoolpbropaque.cpp
 * @brief LLDrawPoolGLTFPBR class implementation
 *
 * $LicenseInfo:firstyear=2022&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2022, Linden Research, Inc.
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

#include "lldrawpool.h"
#include "lldrawpoolpbropaque.h"
#include "llviewershadermgr.h"
#include "pipeline.h"
#include "gltfscenemanager.h"
#include "llfetchedgltfmaterial.h"
#include "llspatialpartition.h"
#include "llframetimer.h"
#include "llvoavatar.h"
#include "firedodo_gl_pbr_mesh_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_render_bridge.h"
#include "firedodo_opaque_glow_capture.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <vector>

extern bool gCubeSnapshot;

namespace
{
#if !LL_WINDOWS
struct NativePbrOwnedDraw
{
    firedodo_native::PbrMeshDrawSource source;
    std::vector<firedodo_native::PbrMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::array<std::size_t,4> textureIndices{};
};

// Use the actual program and bound images, including media substitutions and
// default images selected while assets load. The unarmed path stays untouched.
void renderCapturedPbr(LLRenderPass& pool,U32 type,bool sourceCapture=false)
{
    using namespace firedodo_native;
    auto& bridge=FiredodoRenderBridge::getInstance();
    const bool alphaMask=type==LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK;
    const auto mode=alphaMask?PbrMeshMode::AlphaMask:PbrMeshMode::Opaque;
    const char* coverage=alphaMask?"PASS_GLTF_PBR_ALPHA_MASK_STATIC_RIGGED":
        "PASS_GLTF_PBR_STATIC_RIGGED";
    const auto frame=static_cast<Id>(LLFrameTimer::getFrameCount());
    GrassFrameView view;
    TerrainLightingParameters lighting;
    GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
    if(viewport[2]>0 && viewport[3]>0)
    {
        view.width=static_cast<std::uint32_t>(viewport[2]);
        view.height=static_cast<std::uint32_t>(viewport[3]);
    }
    auto check=GrassCheck::Ready;
    const char* stage="viewport";
    std::string diagnostic;
    std::vector<NativePbrOwnedDraw> owned;
    std::vector<GLuint> textureNames;
    std::vector<SkyTextureSnapshot> textures;
    std::vector<std::array<GLint,4>> textureSwizzles;
    std::size_t sourceDraw=0,eligibleDraws=0,staticDraws=0,riggedDraws=0;
    std::size_t capturedSelfRiggedDraws=0,capturedControlRiggedDraws=0,capturedOtherRiggedDraws=0;
    std::size_t riggedUnloadedPaletteSkips=0;
    std::size_t ownedVertices=0,ownedIndices=0;
    std::size_t sourceBudget=0,sourceReserved=0;
    if(sourceCapture)
    {
        const auto& sink=probePbrViewerCapture();const auto* face=sink.current();
        if(!face || face->payloadBytes>sink.byteLimit())
            { check=GrassCheck::Limit; stage="source-payload-scope"; }
        else sourceBudget=sink.remainingPayloadBytes();
    }
    const auto reserveSource=[&](std::size_t bytes) {
        if(!sourceCapture)return true;
        if(bytes>sourceBudget-sourceReserved)return false;
        sourceReserved+=bytes;return true;
    };
    PbrMeshFrameRecovery frameRecovery;
    bool staticHasEmissive=false,riggedHasEmissive=false;
    const auto captureBatches=[&](U32 renderType,bool rigged)
    {
        // Match pushRiggedGLTFBatches' cached upload eligibility and order exactly.
        const LLVOAvatar* lastAvatar=nullptr;
        U64 lastMeshId=0;
        bool skipLastSkin=false;
        auto* begin=gPipeline.beginRenderMap(renderType);
        auto* end=gPipeline.endRenderMap(renderType);
        for(auto iterator=begin;iterator!=end;)
        {
            auto* draw=*iterator; LLCullResult::increment_iterator(iterator,end);
            if(check==GrassCheck::Ready) sourceDraw=eligibleDraws;
            if(!draw)
            {
                if(check==GrassCheck::Ready)
                    { check=GrassCheck::Missing; stage="missing-source-draw"; }
                continue;
            }
            if(rigged)
            {
                if(!draw->mSkinInfo)
                {
                    if(check==GrassCheck::Ready)
                        { check=GrassCheck::Missing; stage="missing-skin-info"; }
                    continue;
                }
                if(!LLRenderPass::uploadMatrixPalette(draw->mAvatar,draw->mSkinInfo,
                    lastAvatar,lastMeshId,skipLastSkin))
                {
                    if(draw->mCount) ++riggedUnloadedPaletteSkips;
                    continue; // Stock also waits for avatar/palette availability.
                }
            }
            const bool doubleSided=!glIsEnabled(GL_CULL_FACE) ||
                (draw->mGLTFMaterial.notNull() && draw->mGLTFMaterial->mDoubleSided);
            GLint cullMode=GL_BACK,frontFace=GL_CCW;
            if(!doubleSided) glGetIntegerv(GL_CULL_FACE_MODE,&cullMode);
            glGetIntegerv(GL_FRONT_FACE,&frontFace);
            // Keep the stock draw order and all binding/animation behavior. Read
            // uploaded matrices immediately afterwards, before the next draw sync.
            pool.pushGLTFBatch(*draw);
            if(!draw->mCount) continue;
            ++eligibleDraws;
            if(rigged) ++riggedDraws; else ++staticDraws;
            if(check!=GrassCheck::Ready) continue;
            try
            {
                if(!view.width || !view.height)
                    { stage="viewport"; check=GrassCheck::InvalidData; continue; }
                if(frontFace!=GL_CCW || (!doubleSided && cullMode!=GL_BACK))
                {
                    stage="unsupported-cull-state"; check=GrassCheck::Unsupported; continue;
                }
                if(!draw->mVertexBuffer || draw->mEnd<draw->mStart)
                {
                    stage="source-buffer"; check=GrassCheck::Missing; continue;
                }
                if(owned.size()>=PbrMeshSnapshot::maxDraws)
                    { stage="draw-limit"; check=GrassCheck::Limit; continue; }
                if(sourceCapture)
                {
                    // Charge the original range before any vertex/index or
                    // pose copy. Compaction can only reduce this conservative
                    // source budget; earlier modes retain their own charge.
                    const auto vertices=static_cast<std::size_t>(draw->mEnd)-draw->mStart+1;
                    if(vertices>PbrMeshSnapshot::maxVertices || draw->mCount>PbrMeshSnapshot::maxIndices ||
                        !reserveSource(vertices*sizeof(PbrMeshVertex)) ||
                        !reserveSource(static_cast<std::size_t>(draw->mCount)*sizeof(std::uint32_t)) ||
                        !reserveSource(sizeof(NativePbrOwnedDraw)+sizeof(PbrMeshDraw)+
                            sizeof(PbrMeshDrawSource)+sizeof(GrassDrawMatrices)))
                        { stage="source-geometry-read-budget"; check=GrassCheck::Limit; continue; }
                }
                NativePbrOwnedDraw output;
                GrassDrawMatrices matrices;
                std::array<GLuint,4> names{},samplers{};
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
                const auto* shader=LLGLSLShader::sCurBoundShaderPtr;
                const bool hasEmissive=shader && (shader->mDefines.count("HAS_EMISSIVE") ||
                    LLGLSLShader::sGlobalDefines.count("HAS_EMISSIVE"));
                if(rigged) riggedHasEmissive=hasEmissive; else staticHasEmissive=hasEmissive;
                output.source.skinned=rigged;
                if(!capturePbrMeshDrawState(stateApi,shader?shader->mProgramObject:0,
                    doubleSided,hasEmissive,output.source.material,matrices,
                    output.source.textureMatrix,names,samplers,diagnostic,rigged))
                    { check=GrassCheck::Unsupported; continue; }
                if(rigged)
                {
                    static_assert(SkinPalette::maxJoints==LL_MAX_JOINTS_PER_MESH_OBJECT,
                        "Native joint bound must match the object skinning shader");
                    stage="owned-skin-palette";
                    const auto& palette=draw->mAvatar->updateSkinInfoMatrixPalette(draw->mSkinInfo);
                    const auto count=palette.mMatrixPalette.size();
                    if(!count || count>SkinPalette::maxJoints || palette.mGLMp.size()!=count*12)
                        { check=GrassCheck::InvalidData; continue; }
                    if(!reserveSource(count*sizeof(std::array<float,12>)))
                        { stage="source-skin-read-budget"; check=GrassCheck::Limit; continue; }
                    matrices.skin.joints.resize(count);
                    for(std::size_t joint=0;joint<count;++joint)
                    {
                        std::array<float,12> glJoint{};
                        std::copy_n(palette.mGLMp.data()+joint*12,12,glJoint.begin());
                        matrices.skin.joints[joint]=skinJointFromOpenGL(glJoint);
                    }
                    if(!matrices.valid()) { check=GrassCheck::InvalidData; continue; }
                }
                auto* buffer=draw->mVertexBuffer.get();
                const U32 first=draw->mStart,count=U32(draw->mEnd)-first+1;
                stage="buffer-range";
                if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
                    draw->mOffset>buffer->getNumIndices() ||
                    draw->mCount>buffer->getNumIndices()-draw->mOffset)
                    { check=GrassCheck::InvalidData; continue; }
                // Bound the aggregate before allocating any per-draw arrays. The
                // snapshot's later validation alone cannot bound capture memory.
                if(count>PbrMeshSnapshot::maxVertices-ownedVertices ||
                    draw->mCount>PbrMeshSnapshot::maxIndices-ownedIndices)
                    { stage="aggregate-geometry-limit"; check=GrassCheck::Limit; continue; }
                output.vertices.resize(count); output.indices.resize(draw->mCount);
                LLStrider<LLVector4a> position,tangent,weights;
                LLStrider<LLVector3> normal;
                LLStrider<LLVector2> uv;
                LLStrider<LLColor4U> color;
                LLStrider<U16> element;
                stage="vertex-and-index-map";
                const bool mapped=buffer->getVertexStrider(position,first,count) &&
                    buffer->getNormalStrider(normal,first,count) &&
                    buffer->getTangentStrider(tangent,first,count) &&
                    buffer->getTexCoord0Strider(uv,first,count) &&
                    buffer->getColorStrider(color,first,count) &&
                    (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                    buffer->getIndexStrider(element,draw->mOffset,draw->mCount);
                if(!mapped)
                    { buffer->unmapBuffer(); check=GrassCheck::Missing; continue; }
                for(U32 vertex=0;vertex<count;++vertex)
                {
                    auto& target=output.vertices[vertex];
                    std::copy_n(position[vertex].getF32ptr(),3,target.position.begin());
                    std::copy_n(normal[vertex].mV,3,target.normal.begin());
                    std::copy_n(tangent[vertex].getF32ptr(),4,target.tangent.begin());
                    std::copy_n(uv[vertex].mV,2,target.uv.begin());
                    std::copy_n(color[vertex].mV,4,target.color.begin());
                    if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,target.weights.begin());
                }
                for(U32 index=0;index<draw->mCount;++index)
                {
                    if(element[index]<first || element[index]>draw->mEnd)
                        { check=GrassCheck::InvalidData; stage="index-range"; break; }
                    output.indices[index]=element[index]-first;
                }
                buffer->unmapBuffer();
                if(check!=GrassCheck::Ready) continue;
                stage="indexed-vertex-compaction";
                check=compactPbrMeshIndexedVertices(output.vertices,output.indices);
                if(check!=GrassCheck::Ready) continue;
                // Unchecked source normalization can leave NaN normals/tangents
                // on degenerate geometry. Recover only undefined shading frames
                // from submitted geometry before the strict native snapshot.
                // Valid source frames and every triangle remain unchanged.
                stage="invalid-frame-recovery";
                PbrMeshFrameRecovery repaired;
                GrassCaptureDiagnostic recoveryDetails;
                check=recoverPbrMeshInvalidFrames(output.vertices,output.indices,
                    &repaired,&recoveryDetails);
                if(check!=GrassCheck::Ready)
                {
                    diagnostic=std::string("attribute=")+recoveryDetails.attribute+
                        " element="+std::to_string(recoveryDetails.element)+
                        " component="+std::to_string(recoveryDetails.component)+
                        " value="+std::to_string(recoveryDetails.value);
                    continue;
                }
                frameRecovery.normals.repairedNormals+=repaired.normals.repairedNormals;
                frameRecovery.normals.triangleNormals+=repaired.normals.triangleNormals;
                frameRecovery.normals.edgeFallbacks+=repaired.normals.edgeFallbacks;
                frameRecovery.normals.axisFallbacks+=repaired.normals.axisFallbacks;
                frameRecovery.tangents.repairedTangents+=repaired.tangents.repairedTangents;
                frameRecovery.tangents.uvTangents+=repaired.tangents.uvTangents;
                frameRecovery.tangents.edgeFallbacks+=repaired.tangents.edgeFallbacks;
                frameRecovery.tangents.axisFallbacks+=repaired.tangents.axisFallbacks;
                frameRecovery.tangents.repairedSigns+=repaired.tangents.repairedSigns;
                frameRecovery.parallelTangents+=repaired.parallelTangents;
                for(std::size_t role=0;role<names.size();++role)
                {
                    stage="texture-readback";
                    if(samplers[role])
                    {
                        diagnostic="sampler-object role="+std::to_string(role)+
                            " sampler="+std::to_string(samplers[role]);
                        check=GrassCheck::Unsupported; break;
                    }
                    std::size_t index=0;
                    for(;index<textureNames.size();++index) if(textureNames[index]==names[role]) break;
                    if(index==textureNames.size())
                    {
                        if(textures.size()>=PbrMeshSnapshot::maxTextures)
                            { check=GrassCheck::Limit; break; }
                        // Each unique source image owns at most fourteen mip
                        // records. Bound cache metadata before the pixel helper
                        // allocates or reads any bytes from the original asset.
                        if(!reserveSource(sizeof(GLuint)+sizeof(SkyTextureSnapshot)+
                            sizeof(std::array<GLint,4>)+14*sizeof(SkyTextureMip)))
                            { stage="source-texture-cache-budget"; check=GrassCheck::Limit; break; }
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
                        auto* cache=sourceCapture?probePbrViewerCapture().textureCache():nullptr;
                        std::uint64_t newlyReadBytes=0;
                        const auto captured=captureCachedSkyTexture2D(cache,textureApi,names[role],samplers[role],
                            gGLManager.mHasAnisotropic,SkyTextureRole::Environment,names[role],
                            texture,&diagnostic,&swizzle,SkyTextureSnapshot::maxBytes,
                            sourceCapture?static_cast<std::uint64_t>(sourceBudget-sourceReserved):SkyTextureSnapshot::maxBytes,
                            &newlyReadBytes);
                        if(captured!=SkyTextureCheck::Ready)
                        {
                            diagnostic="role="+std::to_string(role)+" "+diagnostic;
                            check=captured==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported;
                            break;
                        }
                        if(sourceCapture)
                        {
                            if(newlyReadBytes>(std::numeric_limits<std::size_t>::max)() ||
                                !reserveSource(static_cast<std::size_t>(newlyReadBytes)))
                                { stage="source-texture-read-budget"; check=GrassCheck::Limit; break; }
                            if(cache)cache->markCharged(names[role]);
                        }
                        textureNames.push_back(names[role]); textures.push_back(std::move(texture));
                        textureSwizzles.push_back(swizzle);
                    }
                    output.textureIndices[role]=index;
                    for(unsigned channel=0;channel<4;++channel)
                        output.source.material.textureSwizzles[role][channel]=
                            static_cast<std::uint32_t>(textureSwizzles[index][channel]);
                }
                if(check!=GrassCheck::Ready) continue;
                output.source.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
                output.source.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                    (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
                if(!output.source.revision) output.source.revision=1;
                if(draw->mModelMatrix)
                {
                    std::array<float,16> gl{}; std::memcpy(gl.data(),draw->mModelMatrix->mMatrix,sizeof(gl));
                    output.source.model=treeMatrixFromOpenGL(gl);
                }
                owned.push_back(std::move(output)); view.matrices.push_back(std::move(matrices));
                ownedVertices+=owned.back().vertices.size(); ownedIndices+=owned.back().indices.size();
                if(rigged)
                {
                    if(draw->mAvatar->isSelf()) ++capturedSelfRiggedDraws;
                    else if(draw->mAvatar->isControlAvatar()) ++capturedControlRiggedDraws;
                    else ++capturedOtherRiggedDraws;
                }
            }
            catch(const std::exception& error)
            {
                diagnostic=error.what(); check=GrassCheck::Limit;
            }
        }
    };
    captureBatches(type,false);
    // Preserve the stock GL scene-manager position between both draw lists.
    LL::GLTFSceneManager::instance().render(true,true);
    gDeferredPBROpaqueProgram.bind(true);
    captureBatches(type+1,true);
    if(!eligibleDraws && check==GrassCheck::Ready)
    {
        if(sourceCapture)
        {
            auto& sink=probePbrViewerCapture();
            const bool completed=sink.empty(mode,riggedUnloadedPaletteSkips);
            if(!completed)sink.fail(mode,"empty-or-duplicate-mode-invocation",0,0);
            LL_INFOS("Firedodo") << "NativeBoundedPbrSourceCapture " << (completed?"EMPTY":"FAIL")
                << " frame=" << frame << " alphaMask=" << alphaMask
                << " eligibleDraws=0 staticDraws=0 riggedDraws=0 capturedDraws=0"
                << " riggedUnloadedPaletteSkips=" << riggedUnloadedPaletteSkips
                << " gltfSceneManagerExcluded=1 fullSceneComplete=0"
                << " sourceImageImports=0 probeImageImports=0" << LL_ENDL;
            return;
        }
        LL_INFOS("Firedodo") << "NativePbrMeshCapture absent frame=" << frame
            << " staticDraws=0 riggedDraws=0 riggedUnloadedPaletteSkips="
            << riggedUnloadedPaletteSkips << " alphaMask=" << alphaMask
            << " capturedSelfRiggedDraws=0 capturedControlRiggedDraws=0 capturedOtherRiggedDraws=0"
            << " coverage=" << coverage << " gltfSceneManagerExcluded=1" << LL_ENDL;
        return;
    }
    PbrMeshSnapshot snapshot;
    bool submitted=false;
    if(check==GrassCheck::Ready)
    {
        try
        {
            if(!sourceCapture)
            {
                stage="lighting-parameters";
                if(!bridge.captureNativeLightingParameters(lighting))
                    check=GrassCheck::InvalidData;
            }
            stage=check==GrassCheck::Ready?"owned-snapshot":stage;
            std::vector<PbrMeshDrawSource> sources;
            for(auto& draw:owned)
            {
                draw.source.vertices=draw.vertices.data(); draw.source.vertexCount=draw.vertices.size();
                draw.source.indices=draw.indices.data(); draw.source.indexCount=draw.indices.size();
                for(std::size_t role=0;role<4;++role)
                    draw.source.textures[role]=&textures[draw.textureIndices[role]];
                sources.push_back(draw.source);
            }
            static Id epoch=0;
            GrassCaptureDiagnostic details;
            if(check==GrassCheck::Ready)
                check=snapshot.capture({frame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(&pool)),frame},
                    sources.data(),sources.size(),&details,mode);
            if(check!=GrassCheck::Ready)
            {
                sourceDraw=details.sourceDraw;
                diagnostic=std::string("attribute=")+details.attribute+
                    " element="+std::to_string(details.element)+
                    " component="+std::to_string(details.component)+
                    " value="+std::to_string(details.value);
            }
#if LL_WINDOWS
            if(!sourceCapture && check==GrassCheck::Ready)
            {
                stage="native-render";
                submitted=bridge.runNativePbrMeshDiagnostic(snapshot,view,&lighting);
            }
#endif
        }
        catch(const std::exception& error)
            { diagnostic=error.what(); check=GrassCheck::Limit; }
    }
    if(sourceCapture)
    {
        auto& sink=probePbrViewerCapture();
        const auto capturedDraws=snapshot.draws().size();
        const auto capturedVertices=snapshot.vertices().size();
        const auto capturedIndices=snapshot.indices().size();
        const auto capturedTextures=snapshot.textures().size();
        bool captured=false;
        if(check==GrassCheck::Ready)
        {
            stage="bounded-source-sink";
            captured=sink.capture(std::move(snapshot),std::move(view),eligibleDraws,staticDraws,riggedDraws,
                riggedUnloadedPaletteSkips);
        }
        if(!captured)sink.fail(mode,stage,eligibleDraws,capturedDraws);
        LL_INFOS("Firedodo") << "NativeBoundedPbrSourceCapture " << (captured?"CAPTURED":"FAIL")
            << " frame=" << frame << " alphaMask=" << alphaMask
            << " check=" << static_cast<unsigned>(check) << " stage=" << stage
            << " sourceDraw=" << sourceDraw << " eligibleDraws=" << eligibleDraws
            << " staticDraws=" << staticDraws << " riggedDraws=" << riggedDraws
            << " capturedDraws=" << capturedDraws
            << " vertices=" << capturedVertices << " indices=" << capturedIndices
            << " textures=" << capturedTextures
            << " reservedSourceBytes=" << sourceReserved << " sourceReadBudget=" << sourceBudget
            << " riggedUnloadedPaletteSkips=" << riggedUnloadedPaletteSkips
            << " gltfSceneManagerExcluded=1 fullSceneComplete=0"
            << " sourceImageImports=0 probeImageImports=0 " << diagnostic << LL_ENDL;
        return;
    }
    LL_INFOS("Firedodo") << "NativePbrMeshCapture " << (submitted?"PASS":"FAIL")
        << " frame=" << frame << " check=" << static_cast<unsigned>(check) << " stage=" << stage
        << " sourceDraw=" << sourceDraw << " staticDraws=" << staticDraws
        << " riggedDraws=" << riggedDraws << " alphaMask=" << alphaMask
        << " capturedSelfRiggedDraws=" << capturedSelfRiggedDraws
        << " capturedControlRiggedDraws=" << capturedControlRiggedDraws
        << " capturedOtherRiggedDraws=" << capturedOtherRiggedDraws
        << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
        << " indices=" << snapshot.indices().size() << " textures=" << snapshot.textures().size()
        << " riggedUnloadedPaletteSkips=" << riggedUnloadedPaletteSkips
        << " staticHasEmissive=" << staticHasEmissive << " riggedHasEmissive=" << riggedHasEmissive
        << " repairedNormals=" << frameRecovery.normals.repairedNormals
        << " triangleNormals=" << frameRecovery.normals.triangleNormals
        << " normalEdgeFallbacks=" << frameRecovery.normals.edgeFallbacks
        << " normalAxisFallbacks=" << frameRecovery.normals.axisFallbacks
        << " repairedTangents=" << frameRecovery.tangents.repairedTangents
        << " uvTangents=" << frameRecovery.tangents.uvTangents
        << " tangentEdgeFallbacks=" << frameRecovery.tangents.edgeFallbacks
        << " tangentAxisFallbacks=" << frameRecovery.tangents.axisFallbacks
        << " repairedTangentSigns=" << frameRecovery.tangents.repairedSigns
        << " parallelTangents=" << frameRecovery.parallelTangents
        << " coverage=" << coverage << " gltfSceneManagerExcluded=1 "
        << diagnostic << LL_ENDL;
    if(!submitted && bridge.nativeTerrainSkyPresentationIncludesPbrMesh())
    {
        const auto reason=std::string(alphaMask?"native-pbr-alpha-mask-":"native-pbr-mesh-")+stage+"-failed";
        bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
    }
}
#endif
}

LLDrawPoolGLTFPBR::LLDrawPoolGLTFPBR(U32 type) :
    LLRenderPass(type)
{
    if (type == LLDrawPool::POOL_GLTF_PBR_ALPHA_MASK)
    {
        mRenderType = LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK;
    }
    else
    {
        mRenderType = LLPipeline::RENDER_TYPE_PASS_GLTF_PBR;
    }
}

S32 LLDrawPoolGLTFPBR::getNumDeferredPasses()
{
    return 1;
}

void LLDrawPoolGLTFPBR::renderDeferred(S32 pass)
{
    llassert(!LLPipeline::sRenderingHUDs);

    if (mRenderType == LLPipeline::RENDER_TYPE_PASS_GLTF_PBR_ALPHA_MASK)
    {
        LL::GLTFSceneManager::instance().renderOpaque();
    }

    gDeferredPBROpaqueProgram.bind();
#if !LL_WINDOWS
    const bool mainView=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    // The bounded source sink is independently armed for the actual cube eye.
    // It never borrows the main presentation request or its diagnostic owner.
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active();
    if(sourceCapture)
        renderCapturedPbr(*this,mRenderType,true);
    else if(mainView &&
        FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesPbrMesh())
        renderCapturedPbr(*this,mRenderType);
    else
    {
        pushGLTFBatches(mRenderType);

        LL::GLTFSceneManager::instance().render(true, true);

        gDeferredPBROpaqueProgram.bind(true);
        pushRiggedGLTFBatches(mRenderType + 1);
    }
#else
    pushGLTFBatches(mRenderType);

    LL::GLTFSceneManager::instance().render(true, true);

    gDeferredPBROpaqueProgram.bind(true);
    pushRiggedGLTFBatches(mRenderType + 1);
#endif
}

S32 LLDrawPoolGLTFPBR::getNumPostDeferredPasses()
{
    return 1;
}

std::size_t LLDrawPoolGLTFPBR::renderOwnedHudGltfGeometry(const FiredodoHudGltfInputs& inputs)
{
    llassert(LLPipeline::sRenderingHUDs);
    const auto& draws = mRenderType == LLRenderPass::PASS_GLTF_PBR ? inputs.opaque : inputs.mask;
    gHUDPBROpaqueProgram.bind();
    std::size_t submitted = 0;
    for (const auto& draw : draws)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_DRAWPOOL("pushGLTFBatch");
        pushGLTFBatch(*draw.get());
        ++submitted;
    }
    return submitted;
}

void LLDrawPoolGLTFPBR::renderPostDeferred(S32 pass)
{
    if (LLPipeline::sRenderingHUDs)
    {
        gHUDPBROpaqueProgram.bind();
        pushGLTFBatches(mRenderType);
    }
    else if (mRenderType == LLPipeline::RENDER_TYPE_PASS_GLTF_PBR) // HACK -- don't render glow except for the non-alpha masked implementation
    {
        gGL.setColorMask(false, true);
        {
#if !LL_WINDOWS
            const bool mainView=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
                !LLPipeline::sImpostorRender && !gCubeSnapshot;
            FiredodoOpaqueGlowCaptureScope nativeGlow(mainView,true);
#endif
            gPBRGlowProgram.bind();
            pushGLTFBatches(LLRenderPass::PASS_GLTF_GLOW);

            gPBRGlowProgram.bind(true);
            pushRiggedGLTFBatches(LLRenderPass::PASS_GLTF_GLOW_RIGGED);
        }

        gGL.setColorMask(true, false);
    }
}

