#pragma once

#include "firedodo_render_bridge.h"
#include "firedodo_gl_bump_capture.h"
#include "firedodo_gl_directional_shadow_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_legacy_material.h"
#include "llframetimer.h"
#include "llglslshader.h"
#include "llspatialpartition.h"
#include "llvoavatar.h"
#include "llviewershadermgr.h"
#include "pipeline.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_native_probe_pbr_capture.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <vector>

// Capture is armed only around the stock deferred BUMP pool invocation. BUMP
// batch hooks observe completed draws while material culling, texture bindings,
// texture animation and the uploaded skin palette are still effective.
class FiredodoBumpCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw
    {
        firedodo_native::LegacyMaterialDrawSource source;
        std::vector<firedodo_native::LegacyMaterialVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,2> textures{};
    };
    const Id mFrame=static_cast<Id>(LLFrameTimer::getFrameCount());
    firedodo_native::GrassFrameView mView;
    firedodo_native::TerrainLightingParameters mLighting;
    std::vector<OwnedDraw> mOwned;
    std::vector<std::uint32_t> mTextureNames;
    std::vector<firedodo_native::SkyTextureSnapshot> mTextures;
    std::vector<std::array<GLint,4>> mSwizzles;
    firedodo_native::GrassCheck mCheck=firedodo_native::GrassCheck::Ready;
    const char* mStage="viewport";
    std::string mDiagnostic;
    std::size_t mRendered=0,mRigged=0,mAnimated=0,mSourceDraw=0;
    std::size_t mOwnedVertices=0,mOwnedIndices=0,mRecoveredUv=0,mRecoveredNormals=0,mRecoveredTangents=0,mRecoveredTangentSigns=0;
    const bool mSourceCapture;
    std::size_t mSourceBudget=0,mSourceReserved=0;
    std::uint32_t mSeenPhases=0;
    bool mPhaseOpen=false,mPhaseRigged=false;
    std::uint64_t mTextureBytes=0;

    bool reserveSource(std::size_t count,std::size_t stride=1)
    {
        if(!mSourceCapture || !count || !stride)return true;
        if(mSourceReserved>mSourceBudget || count>(mSourceBudget-mSourceReserved)/stride)
            {mStage="source-payload-limit";mCheck=firedodo_native::GrassCheck::Limit;return false;}
        mSourceReserved+=count*stride;return true;
    }
    bool sourceRasterDomain()
    {
        mStage="source-raster-domain";
        GLdouble range[2]{};GLint provoking=0,origin=GL_LOWER_LEFT,depth=GL_NEGATIVE_ONE_TO_ONE;
        glGetDoublev(GL_DEPTH_RANGE,range);glGetIntegerv(GL_PROVOKING_VERTEX,&provoking);
        if(glClipControl)
            {glGetIntegerv(GL_CLIP_ORIGIN,&origin);glGetIntegerv(GL_CLIP_DEPTH_MODE,&depth);}
        bool clipped=false;
        for(unsigned plane=0;plane<8;++plane)clipped=clipped || glIsEnabled(GL_CLIP_DISTANCE0+plane)!=0;
        if(range[0]!=0 || range[1]!=1 || provoking!=GL_LAST_VERTEX_CONVENTION ||
            origin!=GL_LOWER_LEFT || depth!=GL_NEGATIVE_ONE_TO_ONE || clipped ||
            glIsEnabled(GL_DEPTH_CLAMP) || glIsEnabled(GL_RASTERIZER_DISCARD) || glGetError()!=GL_NO_ERROR)
            {mCheck=firedodo_native::GrassCheck::Unsupported;return false;}
        return true;
    }

    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        using namespace firedodo_native;
        if(!name) { mStage="missing-effective-texture"; mCheck=GrassCheck::Missing; return false; }
        if(sampler) { mStage="sampler-object"; mCheck=GrassCheck::Unsupported; return false; }
        for(index=0;index<mTextureNames.size();++index) if(mTextureNames[index]==name) return true;
        if(mTextures.size()>=LegacyMaterialSnapshot::maxTextures)
            { mStage="aggregate-texture-limit"; mCheck=GrassCheck::Limit; return false; }
        if(!reserveSource(sizeof(SkyTextureSnapshot)+14*sizeof(SkyTextureMip)+
            sizeof(std::uint32_t)+sizeof(std::array<GLint,4>)))return false;
        struct TextureApi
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
        mStage="texture-readback";
        auto* cache=mSourceCapture?probePbrViewerCapture().textureCache():nullptr;
        std::uint64_t newlyReadBytes=0;
        const auto perOwnerRemaining=LegacyMaterialSnapshot::maxTextureBytes-mTextureBytes;
        const auto faceRemaining=mSourceCapture?
            static_cast<std::uint64_t>(mSourceBudget-mSourceReserved):SkyTextureSnapshot::maxBytes;
        const auto result=captureCachedSkyTexture2D(cache,api,name,0,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,name,image,&mDiagnostic,&swizzle,
            perOwnerRemaining,faceRemaining,&newlyReadBytes);
        if(result!=SkyTextureCheck::Ready)
            { mCheck=result==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        const auto fullBytes=skyTextureMipBytes(image);
        if(fullBytes>LegacyMaterialSnapshot::maxTextureBytes-mTextureBytes)
            { mStage="aggregate-texture-limit"; mCheck=GrassCheck::Limit; return false; }
        if(newlyReadBytes>(std::numeric_limits<std::size_t>::max)() ||
            !reserveSource(static_cast<std::size_t>(newlyReadBytes)))return false;
        if(cache)cache->markCharged(name);
        mTextureBytes+=fullBytes;
        mTextureNames.push_back(name); mTextures.push_back(std::move(image)); mSwizzles.push_back(swizzle);
        return true;
    }

    bool captureSkin(std::uint32_t program,firedodo_native::GrassDrawMatrices& matrices,bool rigged)
    {
        if(!rigged) return true;
        if(!reserveSource(firedodo_native::SkinPalette::maxJoints,sizeof(std::array<float,12>)))return false;
        mStage="effective-linked-skin-palette";
        struct Api
        {
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
            decltype(&::glGetError) glGetError=&::glGetError;
        } api;
        // Short uploads retain program tail entries addressed by objectSkinV's
        // global clamp. Own the completed draw's full linked palette verbatim.
        if(firedodo_native::captureDirectionalShadowSkinPalette(api,program,matrices.skin,mDiagnostic)) return true;
        mCheck=firedodo_native::GrassCheck::Unsupported; return false;
    }
public:
    explicit FiredodoBumpCapture(bool sourceCapture=false):mSourceCapture(sourceCapture) {}
    void begin()
    {
        if(mSourceCapture)
        {
            using namespace firedodo_native;
            const auto& sink=probePbrViewerCapture();const auto* face=sink.current();
            if(!sink.active() || !sink.capturesBump() || !face || face->source.frame!=mFrame ||
                face->payloadBytes>sink.byteLimit())
                {mStage="source-payload-scope";mCheck=GrassCheck::Limit;return;}
            mSourceBudget=sink.remainingPayloadBytes();
        }
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]<=0 || viewport[3]<=0 ||
           viewport[2]>4096 || viewport[3]>4096)
            { mCheck=firedodo_native::GrassCheck::InvalidData; return; }
        if(!mSourceCapture && !FiredodoRenderBridge::getInstance().captureNativeLightingParameters(mLighting))
            { mCheck=firedodo_native::GrassCheck::Unsupported; mDiagnostic="lighting-inputs"; return; }
        mView.width=static_cast<std::uint32_t>(viewport[2]);
        mView.height=static_cast<std::uint32_t>(viewport[3]);
    }
    void phaseBegin(bool rigged)
    {
        if(!mSourceCapture)return;
        const auto bit=rigged?2u:1u;
        if(mPhaseOpen || (mSeenPhases&bit) || (rigged && mSeenPhases!=1u))
            {mStage="source-phase-order";mCheck=firedodo_native::GrassCheck::InvalidData;return;}
        mPhaseOpen=true;mPhaseRigged=rigged;
    }
    void phaseEnd(bool rigged)
    {
        if(!mSourceCapture)return;
        if(!mPhaseOpen || mPhaseRigged!=rigged)
            {mStage="source-phase-boundary";mCheck=firedodo_native::GrassCheck::InvalidData;return;}
        mPhaseOpen=false;mSeenPhases|=rigged?2u:1u;
    }

    void afterDraw(LLDrawInfo& draw)
    {
        using namespace firedodo_native;
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        const auto* expected=&gDeferredBumpProgram;
        const bool rigged=shader && shader==expected->mRiggedVariant;
        // The same pool also draws POST_BUMP; that distinct effect is not this shader.
        if(!draw.mCount)return;
        if(!shader || (shader!=expected && !rigged))
        {
            if(mSourceCapture && mPhaseOpen){mStage="source-unexpected-program";mCheck=GrassCheck::Unsupported;}
            return;
        }
        if(mSourceCapture && (!mPhaseOpen || mPhaseRigged!=rigged))
            {mStage="source-draw-phase";mCheck=GrassCheck::InvalidData;return;}
        ++mRendered;
        mRigged+=rigged; mAnimated+=draw.mTextureMatrix!=nullptr;
        if(mCheck!=GrassCheck::Ready) return;
        mSourceDraw=mRendered-1;
        try
        {
            mStage="shader-permutation";
            if(gPipeline.mHeroProbeManager.isMirrorPass() ||
               gPipeline.mHeroProbeManager.isRenderingPlanarMirror())
                { mDiagnostic="active-mirror-clip-not-ported"; mCheck=GrassCheck::Unsupported; return; }
            if(mSourceCapture && !sourceRasterDomain())return;
            mStage="source-buffer";
            if(!draw.mVertexBuffer || draw.mEnd<draw.mStart)
                { mCheck=GrassCheck::Missing; return; }
            if(mOwned.size()>=LegacyMaterialSnapshot::maxDraws) { mCheck=GrassCheck::Limit; return; }
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            mStage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
                draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset ||
                draw.mCount%3) { mCheck=GrassCheck::InvalidData; return; }
            if(count>LegacyMaterialSnapshot::maxVertices || draw.mCount>LegacyMaterialSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            if(!reserveSource(sizeof(OwnedDraw)+sizeof(LegacyMaterialDrawSource)+sizeof(LegacyMaterialDraw)+sizeof(GrassDrawMatrices)) ||
                !reserveSource(count,sizeof(LegacyMaterialVertex)) ||
                !reserveSource(draw.mCount,sizeof(std::uint32_t)))return;
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
                decltype(::glGetFramebufferAttachmentParameteriv) glGetFramebufferAttachmentParameteriv=::glGetFramebufferAttachmentParameteriv;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(::glGetBooleani_v) glGetBooleani_v=::glGetBooleani_v;
                decltype(::glIsEnabledi) glIsEnabledi=::glIsEnabledi;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            GrassDrawMatrices matrices; float minimumAlpha=0;
            std::array<float,16> animation{};
            std::array<std::uint32_t,2> names{},samplers{};
            mStage="effective-draw-state";
            if(!captureBumpDrawState(api,shader->mProgramObject,matrices,animation,minimumAlpha,
                names,samplers,mDiagnostic,rigged)) { mCheck=GrassCheck::Unsupported; return; }
            if(!captureSkin(shader->mProgramObject,matrices,rigged)) return;
            std::vector<LegacyMaterialVertex> vertices(count);
            std::vector<std::uint32_t> indices(draw.mCount);
            LLStrider<LLVector4a> position,normal,tangent,weights;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> color;
            LLStrider<U16> element;
            mStage="vertex-and-index-map";
            // Read the public owned CPU mirror without marking read-only
            // streams dirty or flushing/rebinding any GL vertex buffers.
            auto* data=buffer->getMappedData(); auto* indexData=buffer->getMappedIndices();
            const auto stream=[&](LLVertexBuffer::AttributeType type)->U8* {
                if(!data || !buffer->hasDataType(type)) return nullptr;
                const auto stride=LLVertexBuffer::sTypeSize[type];
                const auto offset=std::uint64_t(buffer->getOffset(type))+std::uint64_t(first)*stride;
                if(offset+std::uint64_t(count)*stride>buffer->getSize()) return nullptr;
                return data+offset;
            };
            auto* p=stream(LLVertexBuffer::TYPE_VERTEX); auto* t=stream(LLVertexBuffer::TYPE_TEXCOORD0);
            auto* n=stream(LLVertexBuffer::TYPE_NORMAL); auto* tangentData=stream(LLVertexBuffer::TYPE_TANGENT); auto* e=stream(LLVertexBuffer::TYPE_COLOR); auto* w=rigged?stream(LLVertexBuffer::TYPE_WEIGHT4):nullptr;
            if(!p || !t || !n || !tangentData || !e || (rigged && !w) || !indexData ||
                (std::uint64_t(draw.mOffset)+draw.mCount)*sizeof(U16)>buffer->getIndicesSize())
                { mCheck=GrassCheck::Missing; return; }
            position=reinterpret_cast<LLVector4a*>(p);
            position.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]);
            uv=reinterpret_cast<LLVector2*>(t);
            uv.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0]);
            normal=reinterpret_cast<LLVector4a*>(n);
            normal.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_NORMAL]);
            tangent=reinterpret_cast<LLVector4a*>(tangentData);
            tangent.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TANGENT]);
            color=reinterpret_cast<LLColor4U*>(e);
            color.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_COLOR]);
            if(rigged) { weights=reinterpret_cast<LLVector4a*>(w);
                weights.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT4]); }
            element=reinterpret_cast<U16*>(indexData)+draw.mOffset; element.setStride(0);
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr(); auto& target=vertices[vertex];
                target.position={{p[0],p[1],p[2]}};
                std::copy_n(normal[vertex].getF32ptr(),3,target.normal.begin());
                target.uv[0]={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                target.uv[1]=target.uv[2]=target.uv[0];
                std::copy_n(tangent[vertex].getF32ptr(),4,target.tangent.begin());
                std::copy_n(color[vertex].mV,4,target.color.begin());
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,target.weights.begin());
            }
            for(U32 index=0;index<draw.mCount;++index)
            {
                if(element[index]<first || element[index]>draw.mEnd)
                    { mCheck=GrassCheck::InvalidData; break; }
                indices[index]=element[index]-first;
            }
            if(mCheck!=GrassCheck::Ready) return;
            mStage="indexed-vertex-compaction";
            if(!reserveSource(count,sizeof(std::uint32_t)) ||
                !reserveSource((std::min)(count,draw.mCount),sizeof(LegacyMaterialVertex)) ||
                !reserveSource(draw.mCount,sizeof(std::uint32_t)))return;
            mCheck=compactLegacyMaterialIndexedVertices(vertices,indices);
            if(mCheck!=GrassCheck::Ready) return;
            if(vertices.size()>LegacyMaterialSnapshot::maxVertices-mOwnedVertices ||
               indices.size()>LegacyMaterialSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            OwnedDraw output;
            output.source.material.hasNormalMap=true;
            output.source.material.minimumAlpha=minimumAlpha;
            output.source.material.alphaMode=minimumAlpha>0?LegacyMaterialAlphaMode::AlphaMask:LegacyMaterialAlphaMode::Opaque;
            LegacyMaterialUVRecoveryStats recoveredUV;
            LegacyMaterialFrameRecovery recoveredFrame;
            mStage="invalid-source-frame-recovery";
            // Recovery copies only bounded source attributes. Charge a
            // conservative per-vertex workspace before those helper owners.
            if(!reserveSource(vertices.size(),512))return;
            mCheck=recoverLegacyMaterialInvalidUVs(vertices,indices,output.source.material,&recoveredUV);
            if(mCheck==GrassCheck::Ready)
                mCheck=recoverLegacyMaterialInvalidFrames(vertices,indices,output.source.material,&recoveredFrame);
            if(mCheck!=GrassCheck::Ready) return;
            mRecoveredUv+=recoveredUV.repairedComponents;
            mRecoveredNormals+=recoveredFrame.normals.repairedNormals;
            mRecoveredTangents+=recoveredFrame.tangents.repairedTangents;
            mRecoveredTangentSigns+=recoveredFrame.tangents.repairedSigns;
            // The BUMP shader samples both assets at UV0; auxiliary legacy UVs
            // are only container storage and remain the same owned source UV.
            for(auto& vertex:vertices) vertex.uv[1]=vertex.uv[2]=vertex.uv[0];
            for(unsigned role=0;role<2;++role)
            {
                if(!captureTexture(names[role],samplers[role],output.textures[role])) return;
                for(unsigned channel=0;channel<4;++channel)
                    output.source.material.textureSwizzles[role][channel]=
                        static_cast<std::uint32_t>(mSwizzles[output.textures[role]][channel]);
            }
            output.source.material.textureSwizzles[2]=output.source.material.textureSwizzles[0];
            output.vertices=std::move(vertices); output.indices=std::move(indices);
            output.source.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
            output.source.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
            if(!output.source.revision) output.source.revision=1;
            output.source.textureMatrix=animation; output.source.skinned=rigged;
            mOwnedVertices+=output.vertices.size(); mOwnedIndices+=output.indices.size();
            mOwned.push_back(std::move(output)); mView.matrices.push_back(matrices);
        }
        catch(const std::exception& error) { mDiagnostic=error.what(); mCheck=GrassCheck::Limit; }
        catch(...) { mDiagnostic="capture-exception"; mCheck=GrassCheck::Limit; }
    }

    void finish()
    {
        using namespace firedodo_native;
        auto& bridge=FiredodoRenderBridge::getInstance();
        bool submitted=false;
        if(mSourceCapture && (mSeenPhases!=3u || mPhaseOpen))
            {mStage="source-incomplete-phases";mCheck=GrassCheck::InvalidData;}
        if(mSourceCapture && !mRendered && mCheck==GrassCheck::Ready)
        {
            submitted=probePbrViewerCapture().emptyBump(mSeenPhases);
            if(!submitted)probePbrViewerCapture().fail(PbrMeshMode::Opaque,"local-bump-empty-or-duplicate");
            LL_INFOS("Firedodo") << "NativeBoundedBumpSourceCapture " << (submitted?"EMPTY":"FAIL")
                << " frame=" << mFrame << " draws=0 seenPhases=" << mSeenPhases
                << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0" << LL_ENDL;
            return;
        }
        if(!mRendered && !mSourceCapture)
        {
            LL_INFOS("Firedodo") << "NativeBumpCapture EMPTY frame=" << mFrame
                << " renderedDraws=0" << LL_ENDL;
            return;
        }
        if(mCheck==GrassCheck::Ready)
        {
            try
            {
                mStage="owned-snapshot";
                std::vector<LegacyMaterialDrawSource> sources; sources.reserve(mOwned.size());
                for(auto& draw:mOwned)
                {
                    draw.source.vertices=draw.vertices.data();
                    draw.source.vertexCount=draw.vertices.size();
                    draw.source.indices=draw.indices.data();
                    draw.source.indexCount=draw.indices.size();
                    draw.source.textures={{&mTextures[draw.textures[0]],&mTextures[draw.textures[1]],&mTextures[draw.textures[0]]}};
                    sources.push_back(draw.source);
                }
                static Id epoch=0;
                const GrassIdentity identity{mFrame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),mFrame};
                LegacyMaterialSnapshot snapshot; GrassCaptureDiagnostic details;
                mCheck=snapshot.capture(identity,sources.data(),sources.size(),&details);
                if(mCheck!=GrassCheck::Ready && details.attribute)
                    mDiagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                if(mCheck==GrassCheck::Ready)
                {
                    if(mSourceCapture)
                    {
                        mStage="source-contribution";
                        submitted=probePbrViewerCapture().captureBump(std::move(snapshot),std::move(mView),mRendered,mRendered-mRigged,mRigged,mSeenPhases);
                    }
                    else
                    {
                        mStage="native-stage";
                        submitted=bridge.runNativeBumpDiagnostic(snapshot,mView,&mLighting);
                    }
                    if(!submitted) mCheck=GrassCheck::Unsupported;
                }
            }
            catch(const std::exception& error) { mDiagnostic=error.what(); mCheck=GrassCheck::Limit; }
            catch(...) { mDiagnostic="snapshot-exception"; mCheck=GrassCheck::Limit; }
        }
        if(mSourceCapture)
        {
            if(!submitted)
            {
                const auto reason=std::string("local-bump-")+mStage+"-failed";
                probePbrViewerCapture().fail(PbrMeshMode::Opaque,reason.c_str());
            }
            LL_INFOS("Firedodo") << "NativeBoundedBumpSourceCapture " << (submitted?"CAPTURED":"FAIL")
                << " frame=" << mFrame << " check=" << static_cast<unsigned>(mCheck) << " stage=" << mStage
                << " draws=" << mRendered << " staticDraws=" << mRendered-mRigged << " riggedDraws=" << mRigged
                << " seenPhases=" << mSeenPhases << " sourceReserved=" << mSourceReserved << " sourceBudget=" << mSourceBudget
                << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0 reason=" << mDiagnostic << LL_ENDL;
            return;
        }
        LL_INFOS("Firedodo") << "NativeBumpCapture " << (mCheck==GrassCheck::Ready?"PASS":"FAIL")
            << " frame=" << mFrame << " stage=" << mStage
            << " check=" << static_cast<unsigned>(mCheck) << " sourceDraw=" << mSourceDraw
            << " renderedDraws=" << mRendered << " riggedDraws=" << mRigged << " animatedDraws=" << mAnimated
            << " ownedDraws=" << mOwned.size() << " ownedVertices=" << mOwnedVertices
            << " ownedIndices=" << mOwnedIndices << " textures=" << mTextures.size()
            << " ownedTextureBytes=" << mTextureBytes << " recoveredUVComponents=" << mRecoveredUv
            << " recoveredNormals=" << mRecoveredNormals
            << " recoveredTangents=" << mRecoveredTangents << " recoveredTangentSigns=" << mRecoveredTangentSigns
            << " nativeSubmission=" << submitted << " path=actual-draw,owned-inputs,no-gl-scene-color "
            << mDiagnostic << LL_ENDL;
        if(mCheck!=GrassCheck::Ready)
        {
            const std::string reason="native-bump-failed";
            bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
        }
    }
};

inline thread_local FiredodoBumpCapture* firedodoActiveBumpCapture=nullptr;
class FiredodoBumpCaptureScope
{
    FiredodoBumpCapture mCapture;
    FiredodoBumpCapture* mPrevious=nullptr;
    bool mArmed=false;
public:
    explicit FiredodoBumpCaptureScope(bool eligible,bool sourceCapture=false):mCapture(sourceCapture)
    {
        mArmed=sourceCapture || (eligible && FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesBump());
        if(mArmed)
        {
            mCapture.begin(); mPrevious=firedodoActiveBumpCapture;
            firedodoActiveBumpCapture=&mCapture;
        }
    }
    FiredodoBumpCaptureScope(const FiredodoBumpCaptureScope&)=delete;
    FiredodoBumpCaptureScope& operator=(const FiredodoBumpCaptureScope&)=delete;
    ~FiredodoBumpCaptureScope()
    {
        if(mArmed) { firedodoActiveBumpCapture=mPrevious; mCapture.finish(); }
    }
    void phaseBegin(bool rigged) {if(mArmed)mCapture.phaseBegin(rigged);}
    void phaseEnd(bool rigged) {if(mArmed)mCapture.phaseEnd(rigged);}
};

inline void firedodoCaptureBumpAfterDraw(LLDrawInfo& draw)
{
    if(firedodoActiveBumpCapture) firedodoActiveBumpCapture->afterDraw(draw);
}
