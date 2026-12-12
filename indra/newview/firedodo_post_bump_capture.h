#pragma once

#include "firedodo_render_bridge.h"
#include "firedodo_gl_post_bump_capture.h"
#include "firedodo_gl_directional_shadow_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_post_bump.h"
#include "firedodo_native_simple.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_gl_glow_depth_bias.h"
#include "llglcontextrevision.h"
#include "llframetimer.h"
#include "llglslshader.h"
#include "llspatialpartition.h"
#include "llvoavatar.h"
#include "llviewershadermgr.h"
#include "pipeline.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <vector>

// Capture is armed only around the stock post-deferred POST_BUMP invocation.
// Completed draw hooks retain both authored UV lanes, effective alpha images,
// blend/depth state, texture animation and the entire linked skin palette.
class FiredodoPostBumpCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw
    {
        firedodo_native::PostBumpDrawSource source;
        std::vector<firedodo_native::PostBumpVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::array<std::size_t,2> textures{};
    };
    const Id mFrame=static_cast<Id>(LLFrameTimer::getFrameCount());
    firedodo_native::GrassFrameView mView;
    std::vector<OwnedDraw> mOwned;
    std::vector<std::uint32_t> mTextureNames;
    std::vector<firedodo_native::SkyTextureSnapshot> mTextures;
    std::vector<std::array<GLint,4>> mSwizzles;
    firedodo_native::GrassCheck mCheck=firedodo_native::GrassCheck::Ready;
    const char* mStage="viewport";
    std::string mDiagnostic;
    std::size_t mRendered=0,mRigged=0,mAnimated=0,mSourceDraw=0;
    std::size_t mOwnedVertices=0,mOwnedIndices=0,mRecoveredUv=0;
    const bool mSourceCapture;
    std::size_t* mSharedSourceReserved=nullptr;
    std::size_t mSourceBudget=0,mSourceReserved=0;
    std::uint32_t mSeenPhases=0;
    bool mPhaseOpen=false,mPhaseRigged=false;
    float mDepthUnit=0;
    std::uint64_t mTextureBytes=0;

    bool reserveSource(std::size_t count,std::size_t stride=1)
    {
        if(!mSourceCapture || !count || !stride)return true;
        const auto reserved=mSharedSourceReserved?*mSharedSourceReserved:mSourceReserved;
        if(reserved>mSourceBudget || count>(mSourceBudget-reserved)/stride)
            {mStage="source-payload-limit";mCheck=firedodo_native::GrassCheck::Limit;return false;}
        if(mSharedSourceReserved)*mSharedSourceReserved+=count*stride;
        mSourceReserved+=count*stride;return true;
    }

    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        using namespace firedodo_native;
        if(!name) { mStage="missing-effective-texture"; mCheck=GrassCheck::Missing; return false; }
        if(sampler) { mStage="sampler-object"; mCheck=GrassCheck::Unsupported; return false; }
        for(index=0;index<mTextureNames.size();++index) if(mTextureNames[index]==name) return true;
        if(mTextures.size()>=PostBumpSnapshot::maxTextures)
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
        const auto perOwnerRemaining=PostBumpSnapshot::maxTextureBytes-mTextureBytes;
        const auto currentReserved=mSharedSourceReserved?*mSharedSourceReserved:mSourceReserved;
        const auto faceRemaining=mSourceCapture && currentReserved<=mSourceBudget?
            static_cast<std::uint64_t>(mSourceBudget-currentReserved):
            (mSourceCapture?std::uint64_t{0}:SkyTextureSnapshot::maxBytes);
        const auto result=captureCachedSkyTexture2D(cache,api,name,0,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,name,image,&mDiagnostic,&swizzle,
            perOwnerRemaining,faceRemaining,&newlyReadBytes);
        if(result!=SkyTextureCheck::Ready)
            { mCheck=result==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        const auto fullBytes=skyTextureMipBytes(image);
        if(fullBytes>PostBumpSnapshot::maxTextureBytes-mTextureBytes)
            { mStage="aggregate-texture-limit"; mCheck=GrassCheck::Limit; return false; }
        if(newlyReadBytes>(std::numeric_limits<std::size_t>::max)() ||
            !reserveSource(static_cast<std::size_t>(newlyReadBytes)))return false;
        if(cache)cache->markCharged(name);
        mTextureBytes+=fullBytes;
        mTextureNames.push_back(name); mTextures.push_back(std::move(image)); mSwizzles.push_back(swizzle);
        return true;
    }

    bool depthUnit();

    bool recoverUv(std::vector<firedodo_native::PostBumpVertex>& vertices,
        const std::vector<std::uint32_t>& indices)
    {
        using namespace firedodo_native;
        // Each authored lane uses only its own finite incident donors. No
        // normals, colors or tangents are required by objects/bumpV/F.
        if(!reserveSource(vertices.size(),256))return false;
        std::vector<GrassVertex> view(vertices.size());
        for(unsigned role=0;role<2;++role)
        {
            for(std::size_t vertex=0;vertex<vertices.size();++vertex) {
                view[vertex].position=vertices[vertex].position;
                view[vertex].uv=role?vertices[vertex].uv1:vertices[vertex].uv0;
            }
            SimpleUVRecoveryStats stats; mCheck=recoverSimpleInvalidUVs(view,indices,stats);
            if(mCheck!=GrassCheck::Ready) return false;
            for(std::size_t vertex=0;vertex<vertices.size();++vertex)
                (role?vertices[vertex].uv1:vertices[vertex].uv0)=view[vertex].uv;
            mRecoveredUv+=stats.repairedComponents;
        }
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
    explicit FiredodoPostBumpCapture(bool sourceCapture=false,std::size_t* sharedSourceReserved=nullptr):
        mSourceCapture(sourceCapture),mSharedSourceReserved(sharedSourceReserved) {}
    void begin()
    {
        if(mSourceCapture)
        {
            using namespace firedodo_native;
            const auto& sink=probePbrViewerCapture();const auto* face=sink.current();
            if(!sink.active() || !sink.capturesPostBump() || !face || face->source.frame!=mFrame ||
                face->payloadBytes>sink.byteLimit())
                {mStage="source-payload-scope";mCheck=GrassCheck::Limit;return;}
            mSourceBudget=sink.remainingPayloadBytes();
        }
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]<=0 || viewport[3]<=0 ||
           viewport[2]>4096 || viewport[3]>4096)
            { mCheck=firedodo_native::GrassCheck::InvalidData; return; }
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
        const auto* expected=&gObjectBumpProgram;
        const bool rigged=shader && shader==expected->mRiggedVariant;
        // The same hook also sees deferred BUMP; that distinct shader is not POST_BUMP.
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
            mStage="source-buffer";
            if(!draw.mVertexBuffer || draw.mEnd<draw.mStart)
                { mCheck=GrassCheck::Missing; return; }
            if(mOwned.size()>=PostBumpSnapshot::maxDraws) { mCheck=GrassCheck::Limit; return; }
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            mStage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
                draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset ||
                draw.mCount%3) { mCheck=GrassCheck::InvalidData; return; }
            if(count>PostBumpSnapshot::maxVertices || draw.mCount>PostBumpSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            if(!reserveSource(sizeof(OwnedDraw)+sizeof(PostBumpDrawSource)+sizeof(PostBumpDraw)+
                    sizeof(PostBumpDrawState)+sizeof(GrassDrawMatrices)) ||
                !reserveSource(count,sizeof(PostBumpVertex)) || !reserveSource(draw.mCount,sizeof(std::uint32_t)))return;
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
                decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
                decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
                decltype(::glGetFramebufferAttachmentParameteriv) glGetFramebufferAttachmentParameteriv=::glGetFramebufferAttachmentParameteriv;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(::glGetBooleani_v) glGetBooleani_v=::glGetBooleani_v;
                decltype(::glIsEnabledi) glIsEnabledi=::glIsEnabledi;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            GrassDrawMatrices matrices; PostBumpDrawState state;
            std::array<float,16> animation{};
            std::array<std::uint32_t,2> names{},samplers{};
            if(glIsEnabled(GL_POLYGON_OFFSET_FILL) && !depthUnit()) return;
            mStage="effective-draw-state";
            if(!capturePostBumpDrawState(api,shader->mProgramObject,state,matrices,animation,
                names,samplers,mDiagnostic,rigged,mDepthUnit,glClipControl!=nullptr,glPolygonOffsetClamp!=nullptr))
                { mCheck=GrassCheck::Unsupported; return; }
            if(!captureSkin(shader->mProgramObject,matrices,rigged)) return;
            std::vector<PostBumpVertex> vertices(count);
            std::vector<std::uint32_t> indices(draw.mCount);
            LLStrider<LLVector4a> position,weights;
            LLStrider<LLVector2> uv0,uv1;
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
            auto* p=stream(LLVertexBuffer::TYPE_VERTEX); auto* t0=stream(LLVertexBuffer::TYPE_TEXCOORD0);
            auto* t1=stream(LLVertexBuffer::TYPE_TEXCOORD1); auto* w=rigged?stream(LLVertexBuffer::TYPE_WEIGHT4):nullptr;
            if(!p || !t0 || !t1 || (rigged && !w) || !indexData ||
                (std::uint64_t(draw.mOffset)+draw.mCount)*sizeof(U16)>buffer->getIndicesSize())
                { mCheck=GrassCheck::Missing; return; }
            position=reinterpret_cast<LLVector4a*>(p);
            position.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]);
            uv0=reinterpret_cast<LLVector2*>(t0);
            uv0.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0]);
            uv1=reinterpret_cast<LLVector2*>(t1);
            uv1.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD1]);
            if(rigged) { weights=reinterpret_cast<LLVector4a*>(w);
                weights.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT4]); }
            element=reinterpret_cast<U16*>(indexData)+draw.mOffset; element.setStride(0);
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr(); auto& target=vertices[vertex];
                target.position={{p[0],p[1],p[2]}};
                target.uv0={{uv0[vertex].mV[0],uv0[vertex].mV[1]}};
                target.uv1={{uv1[vertex].mV[0],uv1[vertex].mV[1]}};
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
                !reserveSource((std::min)(count,draw.mCount),sizeof(PostBumpVertex)) ||
                !reserveSource(draw.mCount,sizeof(std::uint32_t)))return;
            mCheck=compactPostBumpIndexedVertices(vertices,indices);
            if(mCheck!=GrassCheck::Ready) return;
            if(vertices.size()>PostBumpSnapshot::maxVertices-mOwnedVertices ||
               indices.size()>PostBumpSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            mStage="invalid-source-uv-recovery";
            if(!recoverUv(vertices,indices)) return;
            OwnedDraw output; output.source.state=state;
            for(unsigned role=0;role<2;++role)
            {
                if(!captureTexture(names[role],samplers[role],output.textures[role])) return;
                for(unsigned channel=0;channel<4;++channel)
                    output.source.state.textureSwizzles[role][channel]=
                        static_cast<std::uint32_t>(mSwizzles[output.textures[role]][channel]);
            }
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
            submitted=probePbrViewerCapture().emptyPostBump(mSeenPhases);
            if(!submitted)probePbrViewerCapture().fail(PbrMeshMode::Opaque,"local-post-bump-empty-or-duplicate");
            LL_INFOS("Firedodo") << "NativeBoundedPostBumpSourceCapture " << (submitted?"EMPTY":"FAIL")
                << " frame=" << mFrame << " draws=0 seenPhases=" << mSeenPhases
                << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0" << LL_ENDL;
            return;
        }
        if(!mRendered && !mSourceCapture)
        {
            LL_INFOS("Firedodo") << "NativePostBumpCapture EMPTY frame=" << mFrame
                << " renderedDraws=0" << LL_ENDL;
            return;
        }
        if(mCheck==GrassCheck::Ready)
        {
            try
            {
                mStage="owned-snapshot";
                std::vector<PostBumpDrawSource> sources; sources.reserve(mOwned.size());
                for(auto& draw:mOwned)
                {
                    draw.source.vertices=draw.vertices.data();
                    draw.source.vertexCount=draw.vertices.size();
                    draw.source.indices=draw.indices.data();
                    draw.source.indexCount=draw.indices.size();
                    draw.source.textures={{&mTextures[draw.textures[0]],&mTextures[draw.textures[1]]}};
                    sources.push_back(draw.source);
                }
                static Id epoch=0;
                const GrassIdentity identity{mFrame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),mFrame};
                PostBumpSnapshot snapshot; GrassCaptureDiagnostic details;
                mCheck=snapshot.capture(identity,sources.data(),sources.size(),&details);
                if(mCheck!=GrassCheck::Ready && details.attribute)
                    mDiagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                if(mCheck==GrassCheck::Ready)
                {
                    if(mSourceCapture)
                    {
                        mStage="source-contribution";
                        submitted=probePbrViewerCapture().capturePostBump(std::move(snapshot),std::move(mView),mRendered,mRendered-mRigged,mRigged,mSeenPhases);
                    }
                    else
                    {
                        mStage="native-stage";
                        submitted=bridge.stageNativePostBumpDiagnostic(snapshot,mView);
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
                const auto reason=std::string("local-post-bump-")+mStage+"-failed";
                probePbrViewerCapture().fail(PbrMeshMode::Opaque,reason.c_str());
            }
            LL_INFOS("Firedodo") << "NativeBoundedPostBumpSourceCapture " << (submitted?"CAPTURED":"FAIL")
                << " frame=" << mFrame << " check=" << static_cast<unsigned>(mCheck) << " stage=" << mStage
                << " draws=" << mRendered << " staticDraws=" << mRendered-mRigged << " riggedDraws=" << mRigged
                << " seenPhases=" << mSeenPhases << " sourceReserved=" << mSourceReserved << " sourceBudget=" << mSourceBudget
                << " calibratedDepthUnit=" << mDepthUnit
                << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0 reason=" << mDiagnostic << LL_ENDL;
            return;
        }
        LL_INFOS("Firedodo") << "NativePostBumpCapture " << (mCheck==GrassCheck::Ready?"PASS":"FAIL")
            << " frame=" << mFrame << " stage=" << mStage
            << " check=" << static_cast<unsigned>(mCheck) << " sourceDraw=" << mSourceDraw
            << " renderedDraws=" << mRendered << " riggedDraws=" << mRigged << " animatedDraws=" << mAnimated
            << " ownedDraws=" << mOwned.size() << " ownedVertices=" << mOwnedVertices
            << " ownedIndices=" << mOwnedIndices << " textures=" << mTextures.size()
            << " ownedTextureBytes=" << mTextureBytes << " recoveredUVComponents=" << mRecoveredUv
            << " calibratedDepthUnit=" << mDepthUnit
            << " nativeSubmission=" << submitted << " path=actual-draw,owned-inputs,no-gl-scene-color "
            << mDiagnostic << LL_ENDL;
        if(mCheck!=GrassCheck::Ready)
        {
            const std::string reason="native-post-bump-failed";
            bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
        }
    }
};

inline bool FiredodoPostBumpCapture::depthUnit()
{
    using namespace firedodo_native;
    mStage="post-bump-depth-bias-calibration";
    GLint framebuffer=0,bits=0;
    if(!glGetFramebufferAttachmentParameteriv) { mCheck=GrassCheck::Unsupported; return false; }
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&framebuffer);
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,framebuffer?GL_DEPTH_ATTACHMENT:GL_DEPTH,
        GL_FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE,&bits);
    if(glGetError()!=GL_NO_ERROR || bits!=24)
        { mDiagnostic="unsupported-post-bump-bias-depth-format"; mCheck=GrassCheck::Unsupported; return false; }
#if LL_WINDOWS
    const auto context=wglGetCurrentContext(); const auto revision=llgl_context::revision();
    struct Cache { HGLRC context=nullptr; U64 revision=0; float unit=0; };
    static thread_local Cache cache;
    if(!context) { mDiagnostic="missing-post-bump-gl-context"; mCheck=GrassCheck::Unsupported; return false; }
    if(cache.context==context && cache.revision==revision && cache.unit>0)
        { mDepthUnit=cache.unit; return true; }
    struct Api
    {
#define FIREDODO_POST_BUMP_PROBE_GL(name) decltype(::name) name=::name;
        FIREDODO_POST_BUMP_PROBE_GL(glCreateTextures)
        FIREDODO_POST_BUMP_PROBE_GL(glTextureStorage2D)
        FIREDODO_POST_BUMP_PROBE_GL(glCreateFramebuffers)
        FIREDODO_POST_BUMP_PROBE_GL(glNamedFramebufferTexture)
        FIREDODO_POST_BUMP_PROBE_GL(glNamedFramebufferDrawBuffer)
        FIREDODO_POST_BUMP_PROBE_GL(glNamedFramebufferReadBuffer)
        FIREDODO_POST_BUMP_PROBE_GL(glCheckNamedFramebufferStatus)
        FIREDODO_POST_BUMP_PROBE_GL(glDeleteFramebuffers)
        FIREDODO_POST_BUMP_PROBE_GL(glClearNamedFramebufferfv)
        FIREDODO_POST_BUMP_PROBE_GL(glCreateVertexArrays)
        FIREDODO_POST_BUMP_PROBE_GL(glDeleteVertexArrays)
        FIREDODO_POST_BUMP_PROBE_GL(glBindVertexArray)
        FIREDODO_POST_BUMP_PROBE_GL(glCreateShader)
        FIREDODO_POST_BUMP_PROBE_GL(glShaderSource)
        FIREDODO_POST_BUMP_PROBE_GL(glCompileShader)
        FIREDODO_POST_BUMP_PROBE_GL(glGetShaderiv)
        FIREDODO_POST_BUMP_PROBE_GL(glDeleteShader)
        FIREDODO_POST_BUMP_PROBE_GL(glCreateProgram)
        FIREDODO_POST_BUMP_PROBE_GL(glAttachShader)
        FIREDODO_POST_BUMP_PROBE_GL(glLinkProgram)
        FIREDODO_POST_BUMP_PROBE_GL(glGetProgramiv)
        FIREDODO_POST_BUMP_PROBE_GL(glDeleteProgram)
        FIREDODO_POST_BUMP_PROBE_GL(glUseProgram)
        FIREDODO_POST_BUMP_PROBE_GL(glGetUniformLocation)
        FIREDODO_POST_BUMP_PROBE_GL(glUniform1f)
        FIREDODO_POST_BUMP_PROBE_GL(glBindFramebuffer)
        FIREDODO_POST_BUMP_PROBE_GL(glGetTextureImage)
        FIREDODO_POST_BUMP_PROBE_GL(glBindBuffer)
        FIREDODO_POST_BUMP_PROBE_GL(glGetDoublei_v)
        FIREDODO_POST_BUMP_PROBE_GL(glGetFloati_v)
        FIREDODO_POST_BUMP_PROBE_GL(glIsEnabledi)
        FIREDODO_POST_BUMP_PROBE_GL(glEnablei)
        FIREDODO_POST_BUMP_PROBE_GL(glDisablei)
        FIREDODO_POST_BUMP_PROBE_GL(glViewportIndexedf)
        FIREDODO_POST_BUMP_PROBE_GL(glDepthRangeIndexed)
        FIREDODO_POST_BUMP_PROBE_GL(glPolygonOffsetClamp)
        FIREDODO_POST_BUMP_PROBE_GL(glGetQueryiv)
#undef FIREDODO_POST_BUMP_PROBE_GL
#define FIREDODO_POST_BUMP_PROBE_CORE(name) decltype(&::name) name=&::name;
        FIREDODO_POST_BUMP_PROBE_CORE(glDeleteTextures)
        FIREDODO_POST_BUMP_PROBE_CORE(glGetIntegerv)
        FIREDODO_POST_BUMP_PROBE_CORE(glGetBooleanv)
        FIREDODO_POST_BUMP_PROBE_CORE(glGetFloatv)
        FIREDODO_POST_BUMP_PROBE_CORE(glIsEnabled)
        FIREDODO_POST_BUMP_PROBE_CORE(glEnable)
        FIREDODO_POST_BUMP_PROBE_CORE(glDisable)
        FIREDODO_POST_BUMP_PROBE_CORE(glDepthFunc)
        FIREDODO_POST_BUMP_PROBE_CORE(glDepthMask)
        FIREDODO_POST_BUMP_PROBE_CORE(glPolygonMode)
        FIREDODO_POST_BUMP_PROBE_CORE(glPolygonOffset)
        FIREDODO_POST_BUMP_PROBE_CORE(glPixelStorei)
        FIREDODO_POST_BUMP_PROBE_CORE(glDrawArrays)
        FIREDODO_POST_BUMP_PROBE_CORE(glGetError)
#undef FIREDODO_POST_BUMP_PROBE_CORE
    } api;
    if(!calibrateGlowDepthBiasUnit(api,mDepthUnit,mDiagnostic)) { mCheck=GrassCheck::Unsupported; return false; }
    cache={context,revision,mDepthUnit}; return true;
#else
    mDiagnostic="unsupported-post-bump-depth-bias-platform"; mCheck=GrassCheck::Unsupported; return false;
#endif
}

inline thread_local FiredodoPostBumpCapture* firedodoActivePostBumpCapture=nullptr;
class FiredodoPostBumpCaptureScope
{
    FiredodoPostBumpCapture mCapture;
    FiredodoPostBumpCapture* mPrevious=nullptr;
    bool mArmed=false;
public:
    explicit FiredodoPostBumpCaptureScope(bool eligible,bool sourceCapture=false,std::size_t* sharedSourceReserved=nullptr):
        mCapture(sourceCapture,sharedSourceReserved)
    {
        mArmed=sourceCapture || (eligible && FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesPostBump());
        if(mArmed)
        {
            mCapture.begin(); mPrevious=firedodoActivePostBumpCapture;
            firedodoActivePostBumpCapture=&mCapture;
        }
    }
    FiredodoPostBumpCaptureScope(const FiredodoPostBumpCaptureScope&)=delete;
    FiredodoPostBumpCaptureScope& operator=(const FiredodoPostBumpCaptureScope&)=delete;
    ~FiredodoPostBumpCaptureScope()
    {
        if(mArmed) { firedodoActivePostBumpCapture=mPrevious; mCapture.finish(); }
    }
    void phaseBegin(bool rigged) {if(mArmed)mCapture.phaseBegin(rigged);}
    void phaseEnd(bool rigged) {if(mArmed)mCapture.phaseEnd(rigged);}
};

inline void firedodoCapturePostBumpAfterDraw(LLDrawInfo& draw)
{
    if(firedodoActivePostBumpCapture) firedodoActivePostBumpCapture->afterDraw(draw);
}
