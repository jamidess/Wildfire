#pragma once

#include "firedodo_render_bridge.h"
#include "firedodo_gl_glow_capture.h"
#include "firedodo_gl_glow_depth_bias.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_simple.h"
#include "llframetimer.h"
#include "llglslshader.h"
#include "llglcontextrevision.h"
#include "llspatialpartition.h"
#include "llvoavatar.h"
#include "llviewershadermgr.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <vector>

// Capture is armed only around the stock opaque glow pool invocation. Generic
// batch hooks observe completed draws while material culling, texture bindings,
// texture animation and the uploaded skin palette are still effective.
class FiredodoOpaqueGlowCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw
    {
        firedodo_native::GlowDrawSource source;
        firedodo_native::SimpleTextureBatch geometry;
        std::array<std::size_t,2> textures{};
    };
    const Id mFrame=static_cast<Id>(LLFrameTimer::getFrameCount());
    bool mPbrPool=false;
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
    std::uint64_t mTextureBytes=0;
    float mDepthBiasUnit=0;

    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        using namespace firedodo_native;
        if(!name) { mStage="missing-effective-texture"; mCheck=GrassCheck::Missing; return false; }
        if(sampler) { mStage="sampler-object"; mCheck=GrassCheck::Unsupported; return false; }
        for(index=0;index<mTextureNames.size();++index) if(mTextureNames[index]==name) return true;
        if(mTextures.size()>=GlowSnapshot::maxTextures)
            { mStage="aggregate-texture-limit"; mCheck=GrassCheck::Limit; return false; }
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
        const auto result=captureSkyTexture2D(api,name,0,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,name,image,&mDiagnostic,&swizzle,
            GlowSnapshot::maxTextureBytes-mTextureBytes);
        if(result!=SkyTextureCheck::Ready)
            { mCheck=result==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        for(const auto& mip:image.mips) mTextureBytes+=mip.bytes.size();
        mTextureNames.push_back(name); mTextures.push_back(std::move(image)); mSwizzles.push_back(swizzle);
        return true;
    }

    bool captureSkin(LLDrawInfo& draw,firedodo_native::GrassDrawMatrices& matrices,bool rigged)
    {
        using namespace firedodo_native;
        if(!rigged) return true;
        mStage="skin-palette";
        static_assert(SkinPalette::maxJoints==LL_MAX_JOINTS_PER_MESH_OBJECT,
            "Native joint bound must match the object skinning shader");
        if(!draw.mAvatar || !draw.mSkinInfo) { mCheck=GrassCheck::Missing; return false; }
        const auto& palette=draw.mAvatar->updateSkinInfoMatrixPalette(draw.mSkinInfo);
        const auto count=palette.mMatrixPalette.size();
        if(!count || count>SkinPalette::maxJoints || palette.mGLMp.size()!=count*12)
            { mCheck=GrassCheck::InvalidData; return false; }
        matrices.skin.joints.resize(count);
        for(std::size_t joint=0;joint<count;++joint)
        {
            std::array<float,12> glJoint{};
            std::copy_n(palette.mGLMp.data()+joint*12,12,glJoint.begin());
            matrices.skin.joints[joint]=skinJointFromOpenGL(glJoint);
        }
        return true;
    }
public:
    explicit FiredodoOpaqueGlowCapture(bool pbrPool):mPbrPool(pbrPool) {}

    void begin()
    {
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[2]<=0 || viewport[3]<=0 || viewport[2]>4096 || viewport[3]>4096)
            { mCheck=firedodo_native::GrassCheck::InvalidData; return; }
        mView.width=static_cast<std::uint32_t>(viewport[2]);
        mView.height=static_cast<std::uint32_t>(viewport[3]);
        if(!glIsEnabled(GL_POLYGON_OFFSET_FILL)) return;
        mStage="depth-bias-calibration";
        if(!glGetFramebufferAttachmentParameteriv)
            { mDiagnostic="missing-depth-bias-source-query"; mCheck=firedodo_native::GrassCheck::Unsupported; return; }
        GLint drawFramebuffer=0,depthBits=0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&drawFramebuffer);
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,drawFramebuffer?GL_DEPTH_ATTACHMENT:GL_DEPTH,
            GL_FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE,&depthBits);
        if(glGetError()!=GL_NO_ERROR || depthBits!=24)
            { mDiagnostic="unsupported-depth-bias-source-format"; mCheck=firedodo_native::GrassCheck::Unsupported; return; }
#if LL_WINDOWS
        const auto context=wglGetCurrentContext();
        const auto revision=llgl_context::revision();
        if(!context) { mCheck=firedodo_native::GrassCheck::Unsupported; return; }
        struct Cache { HGLRC context=nullptr; U64 revision=0; float unit=0; };
        static thread_local Cache cache;
        if(cache.context==context && cache.revision==revision && cache.unit>0)
            { mDepthBiasUnit=cache.unit; return; }
        struct ProbeApi
        {
#define FIREDODO_GLOW_PROBE_GL(name) decltype(::name) name=::name;
            FIREDODO_GLOW_PROBE_GL(glCreateTextures)
            FIREDODO_GLOW_PROBE_GL(glTextureStorage2D)
            FIREDODO_GLOW_PROBE_GL(glCreateFramebuffers)
            FIREDODO_GLOW_PROBE_GL(glNamedFramebufferTexture)
            FIREDODO_GLOW_PROBE_GL(glNamedFramebufferDrawBuffer)
            FIREDODO_GLOW_PROBE_GL(glNamedFramebufferReadBuffer)
            FIREDODO_GLOW_PROBE_GL(glCheckNamedFramebufferStatus)
            FIREDODO_GLOW_PROBE_GL(glDeleteFramebuffers)
            FIREDODO_GLOW_PROBE_GL(glClearNamedFramebufferfv)
            FIREDODO_GLOW_PROBE_GL(glCreateVertexArrays)
            FIREDODO_GLOW_PROBE_GL(glDeleteVertexArrays)
            FIREDODO_GLOW_PROBE_GL(glBindVertexArray)
            FIREDODO_GLOW_PROBE_GL(glCreateShader)
            FIREDODO_GLOW_PROBE_GL(glShaderSource)
            FIREDODO_GLOW_PROBE_GL(glCompileShader)
            FIREDODO_GLOW_PROBE_GL(glGetShaderiv)
            FIREDODO_GLOW_PROBE_GL(glDeleteShader)
            FIREDODO_GLOW_PROBE_GL(glCreateProgram)
            FIREDODO_GLOW_PROBE_GL(glAttachShader)
            FIREDODO_GLOW_PROBE_GL(glLinkProgram)
            FIREDODO_GLOW_PROBE_GL(glGetProgramiv)
            FIREDODO_GLOW_PROBE_GL(glDeleteProgram)
            FIREDODO_GLOW_PROBE_GL(glUseProgram)
            FIREDODO_GLOW_PROBE_GL(glGetUniformLocation)
            FIREDODO_GLOW_PROBE_GL(glUniform1f)
            FIREDODO_GLOW_PROBE_GL(glBindFramebuffer)
            FIREDODO_GLOW_PROBE_GL(glGetTextureImage)
            FIREDODO_GLOW_PROBE_GL(glBindBuffer)
            FIREDODO_GLOW_PROBE_GL(glGetDoublei_v)
            FIREDODO_GLOW_PROBE_GL(glGetFloati_v)
            FIREDODO_GLOW_PROBE_GL(glIsEnabledi)
            FIREDODO_GLOW_PROBE_GL(glEnablei)
            FIREDODO_GLOW_PROBE_GL(glDisablei)
            FIREDODO_GLOW_PROBE_GL(glViewportIndexedf)
            FIREDODO_GLOW_PROBE_GL(glDepthRangeIndexed)
            FIREDODO_GLOW_PROBE_GL(glPolygonOffsetClamp)
            FIREDODO_GLOW_PROBE_GL(glGetQueryiv)
#undef FIREDODO_GLOW_PROBE_GL
#define FIREDODO_GLOW_PROBE_CORE(name) decltype(&::name) name=&::name;
            FIREDODO_GLOW_PROBE_CORE(glDeleteTextures)
            FIREDODO_GLOW_PROBE_CORE(glGetIntegerv)
            FIREDODO_GLOW_PROBE_CORE(glGetBooleanv)
            FIREDODO_GLOW_PROBE_CORE(glGetFloatv)
            FIREDODO_GLOW_PROBE_CORE(glIsEnabled)
            FIREDODO_GLOW_PROBE_CORE(glEnable)
            FIREDODO_GLOW_PROBE_CORE(glDisable)
            FIREDODO_GLOW_PROBE_CORE(glDepthFunc)
            FIREDODO_GLOW_PROBE_CORE(glDepthMask)
            FIREDODO_GLOW_PROBE_CORE(glPolygonMode)
            FIREDODO_GLOW_PROBE_CORE(glPolygonOffset)
            FIREDODO_GLOW_PROBE_CORE(glPixelStorei)
            FIREDODO_GLOW_PROBE_CORE(glDrawArrays)
            FIREDODO_GLOW_PROBE_CORE(glGetError)
#undef FIREDODO_GLOW_PROBE_CORE
        } api;
        if(!firedodo_native::calibrateGlowDepthBiasUnit(api,mDepthBiasUnit,mDiagnostic))
            { mCheck=firedodo_native::GrassCheck::Unsupported; return; }
        cache={context,revision,mDepthBiasUnit};
        LL_INFOS("Firedodo") << "NativeOpaqueGlowDepthBias PASS unit=" << mDepthBiasUnit
            << " fixedD24Steps=" << mDepthBiasUnit*16777215.f << " contextRevision=" << revision << LL_ENDL;
#else
        mDiagnostic="unsupported-depth-bias-calibration-platform";
        mCheck=firedodo_native::GrassCheck::Unsupported;
#endif
    }

    void afterDraw(LLDrawInfo& draw,bool pbr)
    {
        using namespace firedodo_native;
        if(!draw.mCount) return;
        ++mRendered;
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        const bool rigged=shader && shader->mDefines.count("HAS_SKIN");
        mRigged+=rigged; mAnimated+=draw.mTextureMatrix!=nullptr;
        if(mCheck!=GrassCheck::Ready) return;
        mSourceDraw=mRendered-1;
        try
        {
            mStage="shader-permutation";
            auto* expected=mPbrPool?&gPBRGlowProgram:&gDeferredEmissiveProgram;
            if(pbr!=mPbrPool || !shader || shader!=(rigged?expected->mRiggedVariant:expected))
                { mCheck=GrassCheck::Unsupported; return; }
            mStage="source-buffer";
            if(!draw.mVertexBuffer || draw.mEnd<draw.mStart)
                { mCheck=GrassCheck::Missing; return; }
            if(mOwned.size()>=GlowSnapshot::maxDraws) { mCheck=GrassCheck::Limit; return; }
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            mStage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
                draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset ||
                draw.mCount%3) { mCheck=GrassCheck::InvalidData; return; }
            if(count>GlowSnapshot::maxVertices || draw.mCount>GlowSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            const bool indexed=!pbr && draw.mTextureList.size()>1;
            const std::size_t geometryPalette=indexed?draw.mTextureList.size():1;
            const std::size_t paletteSize=pbr?2:geometryPalette;
            if(paletteSize>GlowSnapshot::maxTextures) { mCheck=GrassCheck::Limit; return; }
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
                decltype(::glGetFramebufferAttachmentParameteriv) glGetFramebufferAttachmentParameteriv=::glGetFramebufferAttachmentParameteriv;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            GlowDrawState state; GrassDrawMatrices matrices;
            std::array<float,16> animation{};
            std::vector<std::uint32_t> names,samplers;
            mStage="effective-draw-state";
            if(!captureGlowDrawState(api,shader->mProgramObject,pbr,state,matrices,animation,
                paletteSize,names,samplers,mDiagnostic,rigged,mDepthBiasUnit)) { mCheck=GrassCheck::Unsupported; return; }
            if(!captureSkin(draw,matrices,rigged)) return;
            std::vector<GrassVertex> vertices(count);
            std::vector<std::uint32_t> textureIndices(count),indices(draw.mCount);
            LLStrider<LLVector4a> position,weights;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> emissive;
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
            auto* e=stream(LLVertexBuffer::TYPE_EMISSIVE); auto* w=rigged?stream(LLVertexBuffer::TYPE_WEIGHT4):nullptr;
            if(!p || !t || !e || (rigged && !w) || !indexData ||
                (std::uint64_t(draw.mOffset)+draw.mCount)*sizeof(U16)>buffer->getIndicesSize())
                { mCheck=GrassCheck::Missing; return; }
            position=reinterpret_cast<LLVector4a*>(p);
            position.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]);
            uv=reinterpret_cast<LLVector2*>(t);
            uv.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0]);
            emissive=reinterpret_cast<LLColor4U*>(e);
            emissive.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_EMISSIVE]);
            if(rigged) { weights=reinterpret_cast<LLVector4a*>(w);
                weights.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT4]); }
            element=reinterpret_cast<U16*>(indexData)+draw.mOffset; element.setStride(0);
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr(); auto& target=vertices[vertex];
                target.position={{p[0],p[1],p[2]}}; target.normal={{0,0,1}};
                target.uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                std::copy_n(emissive[vertex].mV,4,target.color.begin());
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,target.weights.begin());
                if(indexed) std::memcpy(&textureIndices[vertex],p+3,sizeof(std::uint32_t));
            }
            for(U32 index=0;index<draw.mCount;++index)
            {
                if(element[index]<first || element[index]>draw.mEnd)
                    { mCheck=GrassCheck::InvalidData; break; }
                indices[index]=element[index]-first;
            }
            if(mCheck!=GrassCheck::Ready) return;
            std::vector<SimpleTextureBatch> groups;
            mStage="contiguous-texture-runs";
            mCheck=splitSimpleTextureBatch(vertices,indices,textureIndices,geometryPalette,groups);
            if(mCheck!=GrassCheck::Ready) return;
            for(auto& group:groups)
            {
                if(mOwned.size()>=GlowSnapshot::maxDraws ||
                    group.vertices.size()>GlowSnapshot::maxVertices-mOwnedVertices ||
                    group.indices.size()>GlowSnapshot::maxIndices-mOwnedIndices)
                    { mCheck=GrassCheck::Limit; return; }
                SimpleUVRecoveryStats recovery;
                mStage="invalid-uv-recovery";
                mCheck=recoverSimpleInvalidUVs(group.vertices,group.indices,recovery);
                if(mCheck!=GrassCheck::Ready) return;
                mRecoveredUv+=recovery.repairedComponents;
                OwnedDraw output; output.source.state=state;
                for(unsigned role=0;role<(pbr?2u:1u);++role)
                {
                    const auto paletteIndex=pbr?role:group.textureIndex;
                    if(!captureTexture(names[paletteIndex],samplers[paletteIndex],output.textures[role])) return;
                    for(unsigned channel=0;channel<4;++channel)
                        output.source.state.textureSwizzles[role][channel]=
                            static_cast<std::uint32_t>(mSwizzles[output.textures[role]][channel]);
                }
                output.geometry=std::move(group);
                output.source.geometry.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
                output.source.geometry.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                    (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
                if(!output.source.geometry.revision) output.source.geometry.revision=1;
                output.source.geometry.textureMatrix=animation; output.source.geometry.skinned=rigged;
                mOwnedVertices+=output.geometry.vertices.size(); mOwnedIndices+=output.geometry.indices.size();
                mOwned.push_back(std::move(output)); mView.matrices.push_back(matrices);
            }
        }
        catch(const std::exception& error) { mDiagnostic=error.what(); mCheck=GrassCheck::Limit; }
        catch(...) { mDiagnostic="capture-exception"; mCheck=GrassCheck::Limit; }
    }

    void finish()
    {
        using namespace firedodo_native;
        auto& bridge=FiredodoRenderBridge::getInstance();
        bool submitted=false;
        if(!mRendered)
        {
            LL_INFOS("Firedodo") << "NativeOpaqueGlowCapture EMPTY frame=" << mFrame
                << " pbrPool=" << mPbrPool << " renderedDraws=0" << LL_ENDL;
            return;
        }
        if(mCheck==GrassCheck::Ready)
        {
            try
            {
                mStage="owned-snapshot";
                std::vector<GlowDrawSource> sources; sources.reserve(mOwned.size());
                for(auto& draw:mOwned)
                {
                    draw.source.geometry.vertices=draw.geometry.vertices.data();
                    draw.source.geometry.vertexCount=draw.geometry.vertices.size();
                    draw.source.geometry.indices=draw.geometry.indices.data();
                    draw.source.geometry.indexCount=draw.geometry.indices.size();
                    draw.source.geometry.texture=&mTextures[draw.textures[0]];
                    if(draw.source.state.pbr) draw.source.emissiveTexture=&mTextures[draw.textures[1]];
                    sources.push_back(draw.source);
                }
                static Id epoch=0;
                const GrassIdentity identity{mFrame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),mFrame};
                GlowSnapshot snapshot; GrassCaptureDiagnostic details;
                mCheck=snapshot.capture(identity,sources.data(),sources.size(),&details);
                if(mCheck!=GrassCheck::Ready && details.attribute)
                    mDiagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                if(mCheck==GrassCheck::Ready)
                {
                    mStage="native-stage";
                    submitted=bridge.runNativeOpaqueGlowSceneDiagnostic(snapshot,mView,mPbrPool);
                    if(!submitted) mCheck=GrassCheck::Unsupported;
                }
            }
            catch(const std::exception& error) { mDiagnostic=error.what(); mCheck=GrassCheck::Limit; }
            catch(...) { mDiagnostic="snapshot-exception"; mCheck=GrassCheck::Limit; }
        }
        LL_INFOS("Firedodo") << "NativeOpaqueGlowCapture " << (mCheck==GrassCheck::Ready?"PASS":"FAIL")
            << " frame=" << mFrame << " pbrPool=" << mPbrPool << " stage=" << mStage
            << " check=" << static_cast<unsigned>(mCheck) << " sourceDraw=" << mSourceDraw
            << " renderedDraws=" << mRendered << " riggedDraws=" << mRigged << " animatedDraws=" << mAnimated
            << " ownedDraws=" << mOwned.size() << " ownedVertices=" << mOwnedVertices
            << " ownedIndices=" << mOwnedIndices << " textures=" << mTextures.size()
            << " ownedTextureBytes=" << mTextureBytes << " recoveredUVComponents=" << mRecoveredUv
            << " nativeSubmission=" << submitted << " path=actual-draw,owned-inputs,no-gl-scene-color "
            << mDiagnostic << LL_ENDL;
        if(mCheck!=GrassCheck::Ready)
        {
            const std::string reason=std::string("native-opaque-glow-")+(mPbrPool?"pbr":"simple")+"-failed";
            bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
        }
    }
};

inline thread_local FiredodoOpaqueGlowCapture* firedodoActiveOpaqueGlowCapture=nullptr;
class FiredodoOpaqueGlowCaptureScope
{
    FiredodoOpaqueGlowCapture mCapture;
    FiredodoOpaqueGlowCapture* mPrevious=nullptr;
    bool mArmed=false;
public:
    FiredodoOpaqueGlowCaptureScope(bool eligible,bool pbrPool):mCapture(pbrPool)
    {
        mArmed=eligible && FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesOpaqueGlow();
        if(mArmed)
        {
            mCapture.begin(); mPrevious=firedodoActiveOpaqueGlowCapture;
            firedodoActiveOpaqueGlowCapture=&mCapture;
        }
    }
    FiredodoOpaqueGlowCaptureScope(const FiredodoOpaqueGlowCaptureScope&)=delete;
    FiredodoOpaqueGlowCaptureScope& operator=(const FiredodoOpaqueGlowCaptureScope&)=delete;
    ~FiredodoOpaqueGlowCaptureScope()
    {
        if(mArmed) { firedodoActiveOpaqueGlowCapture=mPrevious; mCapture.finish(); }
    }
};

inline void firedodoCaptureOpaqueGlowAfterDraw(LLDrawInfo& draw,bool pbr)
{
    if(firedodoActiveOpaqueGlowCapture) firedodoActiveOpaqueGlowCapture->afterDraw(draw,pbr);
}
