#pragma once

#include "firedodo_render_bridge.h"
#include "firedodo_gl_fullbright_capture.h"
#include "firedodo_gl_directional_shadow_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_simple.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "llframetimer.h"
#include "llglslshader.h"
#include "llspatialpartition.h"
#include "llvoavatar.h"
#include "llviewershadermgr.h"
#include "pipeline.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <limits>
#include <vector>

// Capture is armed around one actual ordinary or masked fullbright pool.
// Completed batch hooks observe indexed textures, effective state, texture
// animation and the linked skin palette before the source UV reset.
class FiredodoFullbrightCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw
    {
        firedodo_native::FullbrightDrawSource source;
        firedodo_native::FullbrightTextureBatch geometry;
        std::size_t texture=0;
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
    const bool mAlphaMask;
    const bool mSourceCapture;
    std::size_t mSourceBudget=0,mSourceReserved=0;
    std::uint32_t mSeenPhases=0;
    bool mPhaseOpen=false,mPhaseRigged=false;
    std::uint64_t mTextureBytes=0;

    bool reserveSource(std::size_t count,std::size_t stride=1)
    {
        if(!mSourceCapture)return true;
        if(!count || !stride)return true;
        if(mSourceReserved>mSourceBudget || count>(mSourceBudget-mSourceReserved)/stride)
            {mStage="source-payload-limit";mCheck=firedodo_native::GrassCheck::Limit;return false;}
        mSourceReserved+=count*stride;return true;
    }

    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        using namespace firedodo_native;
        if(!name) { mStage="missing-effective-texture"; mCheck=GrassCheck::Missing; return false; }
        if(sampler) { mStage="sampler-object"; mCheck=GrassCheck::Unsupported; return false; }
        for(index=0;index<mTextureNames.size();++index) if(mTextureNames[index]==name) return true;
        if(mTextures.size()>=FullbrightSnapshot::maxTextures)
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
        const auto perOwnerRemaining=FullbrightSnapshot::maxTextureBytes-mTextureBytes;
        const auto faceRemaining=mSourceCapture?
            static_cast<std::uint64_t>(mSourceBudget-mSourceReserved):SkyTextureSnapshot::maxBytes;
        const auto result=captureCachedSkyTexture2D(cache,api,name,0,gGLManager.mHasAnisotropic,
            SkyTextureRole::Environment,name,image,&mDiagnostic,&swizzle,
            perOwnerRemaining,faceRemaining,&newlyReadBytes);
        if(result!=SkyTextureCheck::Ready)
            { mCheck=result==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        const auto fullBytes=skyTextureMipBytes(image);
        if(fullBytes>FullbrightSnapshot::maxTextureBytes-mTextureBytes)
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
    explicit FiredodoFullbrightCapture(bool alphaMask,bool sourceCapture=false):
        mAlphaMask(alphaMask),mSourceCapture(sourceCapture) {}

    void begin()
    {
        if(mSourceCapture)
        {
            using namespace firedodo_native;
            const auto& sink=probePbrViewerCapture();const auto* face=sink.current();
            if(!sink.active() || !sink.capturesFullbright() || !face || face->source.frame!=mFrame ||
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
        const auto* expected=mAlphaMask?&gDeferredFullbrightAlphaMaskProgram:&gDeferredFullbrightProgram;
        const bool rigged=shader && shader==expected->mRiggedVariant;
        // Observe only this scope's ordinary or mask source program; no IS_ALPHA or GLTF unlit permutations.
        if(!draw.mCount)return;
        if(!shader || (shader!=expected && !rigged))
        {
            if(mSourceCapture){mStage="source-unexpected-program";mCheck=GrassCheck::Unsupported;}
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
            if(mOwned.size()>=FullbrightSnapshot::maxDraws) { mCheck=GrassCheck::Limit; return; }
            auto* buffer=draw.mVertexBuffer.get();
            const U32 first=draw.mStart,count=U32(draw.mEnd)-first+1;
            mStage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
                draw.mOffset>buffer->getNumIndices() || draw.mCount>buffer->getNumIndices()-draw.mOffset ||
                draw.mCount%3) { mCheck=GrassCheck::InvalidData; return; }
            if(count>FullbrightSnapshot::maxVertices || draw.mCount>FullbrightSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            const bool indexed=draw.mTextureList.size()>1;
            const std::size_t geometryPalette=indexed?draw.mTextureList.size():1;
            const std::size_t paletteSize=geometryPalette;
            if(paletteSize>FullbrightSnapshot::maxTextures) { mCheck=GrassCheck::Limit; return; }
            // Reserve the original CPU range and linked state before reading
            // attributes or copying geometry. Contiguous run expansion is
            // charged separately before the splitter allocates those owners.
            if(!reserveSource(count,sizeof(FullbrightVertex)+sizeof(std::uint32_t)) ||
                !reserveSource(draw.mCount,sizeof(std::uint32_t)) ||
                !reserveSource(paletteSize,2*sizeof(std::uint32_t)))return;
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
                decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
                decltype(::glGetIntegeri_v) glGetIntegeri_v=::glGetIntegeri_v;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(::glGetBooleani_v) glGetBooleani_v=::glGetBooleani_v;
                decltype(::glIsEnabledi) glIsEnabledi=::glIsEnabledi;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
                decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            FullbrightDrawState state; GrassDrawMatrices matrices;
            std::array<float,16> animation{};
            std::vector<std::uint32_t> names,samplers;
            mStage="effective-draw-state";
            if(!captureFullbrightDrawState(api,shader->mProgramObject,state,matrices,animation,
                paletteSize,names,samplers,mDiagnostic,rigged,mAlphaMask,glClipControl!=nullptr)) { mCheck=GrassCheck::Unsupported; return; }
            if(!captureSkin(shader->mProgramObject,matrices,rigged)) return;
            std::vector<FullbrightVertex> vertices(count);
            std::vector<std::uint32_t> textureIndices(count),indices(draw.mCount);
            LLStrider<LLVector4a> position,weights;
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
            auto* e=stream(LLVertexBuffer::TYPE_COLOR); auto* w=rigged?stream(LLVertexBuffer::TYPE_WEIGHT4):nullptr;
            if(!p || !t || !e || (rigged && !w) || !indexData ||
                (std::uint64_t(draw.mOffset)+draw.mCount)*sizeof(U16)>buffer->getIndicesSize())
                { mCheck=GrassCheck::Missing; return; }
            position=reinterpret_cast<LLVector4a*>(p);
            position.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]);
            uv=reinterpret_cast<LLVector2*>(t);
            uv.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0]);
            color=reinterpret_cast<LLColor4U*>(e);
            color.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_COLOR]);
            if(rigged) { weights=reinterpret_cast<LLVector4a*>(w);
                weights.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT4]); }
            element=reinterpret_cast<U16*>(indexData)+draw.mOffset; element.setStride(0);
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr(); auto& target=vertices[vertex];
                target.position={{p[0],p[1],p[2]}};
                target.uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                std::copy_n(color[vertex].mV,4,target.color.begin());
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
            std::vector<FullbrightTextureBatch> groups;
            if(mSourceCapture)
            {
                std::size_t runs=0;
                std::uint32_t previous=(std::numeric_limits<std::uint32_t>::max)();
                for(std::size_t triangle=0;triangle<indices.size();triangle+=3)
                {
                    const auto texture=textureIndices[indices[triangle+2]];
                    if(texture>=geometryPalette){mCheck=GrassCheck::InvalidData;return;}
                    if(!runs || previous!=texture){++runs;previous=texture;}
                }
                const auto splitVertices=runs<=1?
                    (std::min)(static_cast<std::size_t>(count),indices.size()):indices.size();
                if(runs>FullbrightSnapshot::maxDraws-mOwned.size() ||
                    !reserveSource(count,2*sizeof(std::uint32_t)) ||
                    !reserveSource(splitVertices,sizeof(FullbrightVertex)) ||
                    !reserveSource(indices.size(),sizeof(std::uint32_t)) ||
                    !reserveSource(runs,sizeof(OwnedDraw)+sizeof(FullbrightDraw)+sizeof(FullbrightDrawState)+
                        sizeof(GrassDrawMatrices)+sizeof(FullbrightDrawSource)) ||
                    !reserveSource(runs,matrices.skin.joints.size()*sizeof(std::array<float,12>)))
                    {mStage="source-split-payload-limit";mCheck=GrassCheck::Limit;return;}
            }
            mStage="contiguous-texture-runs";
            mCheck=splitFullbrightTextureBatch(vertices,indices,textureIndices,geometryPalette,groups);
            if(mCheck!=GrassCheck::Ready) return;
            for(auto& group:groups)
            {
                if(mOwned.size()>=FullbrightSnapshot::maxDraws ||
                    group.vertices.size()>FullbrightSnapshot::maxVertices-mOwnedVertices ||
                    group.indices.size()>FullbrightSnapshot::maxIndices-mOwnedIndices)
                    { mCheck=GrassCheck::Limit; return; }
                // Only UV is read by the source fullbright shader. Reuse the
                // established finite incident-donor policy over a UV-only view;
                // never require or invent unused source normals/tangents.
                if(!reserveSource(group.vertices.size(),sizeof(GrassVertex)))return;
                std::vector<GrassVertex> uvView(group.vertices.size());
                for(std::size_t vertex=0;vertex<group.vertices.size();++vertex) {
                    uvView[vertex].position=group.vertices[vertex].position;
                    uvView[vertex].uv=group.vertices[vertex].uv;
                }
                SimpleUVRecoveryStats recovery;
                mStage="invalid-uv-recovery";
                mCheck=recoverSimpleInvalidUVs(uvView,group.indices,recovery);
                if(mCheck!=GrassCheck::Ready) return;
                for(std::size_t vertex=0;vertex<group.vertices.size();++vertex)
                    group.vertices[vertex].uv=uvView[vertex].uv;
                mRecoveredUv+=recovery.repairedComponents;
                OwnedDraw output; output.source.state=state;
                const auto paletteIndex=group.textureIndex;
                if(!captureTexture(names[paletteIndex],samplers[paletteIndex],output.texture)) return;
                for(unsigned channel=0;channel<4;++channel)
                    output.source.state.textureSwizzle[channel]=
                        static_cast<std::uint32_t>(mSwizzles[output.texture][channel]);
                output.geometry=std::move(group);
                output.source.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
                output.source.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                    (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
                if(!output.source.revision) output.source.revision=1;
                output.source.textureMatrix=animation; output.source.skinned=rigged;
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
        if(mSourceCapture && (mSeenPhases!=3u || mPhaseOpen))
            {mStage="source-incomplete-phases";mCheck=GrassCheck::InvalidData;}
        if(mSourceCapture && !mRendered && mCheck==GrassCheck::Ready)
        {
            submitted=probePbrViewerCapture().emptyFullbright(mAlphaMask,mSeenPhases);
            if(!submitted)probePbrViewerCapture().fail(PbrMeshMode::Opaque,"local-fullbright-empty-or-duplicate");
            LL_INFOS("Firedodo") << "NativeBoundedFullbrightSourceCapture " << (submitted?"EMPTY":"FAIL")
                << " frame=" << mFrame << " alphaMask=" << mAlphaMask << " physicalDraws=0"
                << " seenPhases=" << mSeenPhases
                << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0" << LL_ENDL;
            return;
        }
        if(!mRendered && !mSourceCapture)
        {
            LL_INFOS("Firedodo") << "NativeFullbrightCapture EMPTY frame=" << mFrame
                << " renderedDraws=0 alphaMask=" << mAlphaMask << LL_ENDL;
            return;
        }
        if(mCheck==GrassCheck::Ready)
        {
            try
            {
                mStage="owned-snapshot";
                std::vector<FullbrightDrawSource> sources; sources.reserve(mOwned.size());
                for(auto& draw:mOwned)
                {
                    draw.source.vertices=draw.geometry.vertices.data();
                    draw.source.vertexCount=draw.geometry.vertices.size();
                    draw.source.indices=draw.geometry.indices.data();
                    draw.source.indexCount=draw.geometry.indices.size();
                    draw.source.texture=&mTextures[draw.texture];
                    sources.push_back(draw.source);
                }
                static Id epoch=0;
                const GrassIdentity identity{mFrame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),mFrame};
                FullbrightSnapshot snapshot; GrassCaptureDiagnostic details;
                mCheck=snapshot.capture(identity,sources.data(),sources.size(),&details);
                if(mCheck!=GrassCheck::Ready && details.attribute)
                    mDiagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                if(mCheck==GrassCheck::Ready)
                {
                    if(mSourceCapture)
                    {
                        mStage="source-contribution";
                        submitted=probePbrViewerCapture().captureFullbright(mAlphaMask,std::move(snapshot),std::move(mView),
                            mRendered,mRendered-mRigged,mRigged,mSeenPhases);
                    }
                    else
                    {
                        mStage="native-stage";
                        submitted=bridge.stageNativeFullbrightDiagnostic(snapshot,mView,mAlphaMask);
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
                const auto reason=std::string("local-fullbright-")+mStage+"-failed";
                probePbrViewerCapture().fail(PbrMeshMode::Opaque,reason.c_str());
            }
            LL_INFOS("Firedodo") << "NativeBoundedFullbrightSourceCapture " << (submitted?"CAPTURED":"FAIL")
                << " frame=" << mFrame << " alphaMask=" << mAlphaMask << " check=" << static_cast<unsigned>(mCheck)
                << " stage=" << mStage << " physicalDraws=" << mRendered << " staticPhysical=" << mRendered-mRigged
                << " riggedPhysical=" << mRigged << " nativeDraws=" << mOwned.size() << " seenPhases=" << mSeenPhases
                << " sourceReserved=" << mSourceReserved << " sourceBudget=" << mSourceBudget
                << " fullSceneComplete=0 sourceImageImports=0 probeImageImports=0 reason=" << mDiagnostic << LL_ENDL;
            return;
        }
        LL_INFOS("Firedodo") << "NativeFullbrightCapture " << (mCheck==GrassCheck::Ready?"PASS":"FAIL")
            << " frame=" << mFrame << " alphaMask=" << mAlphaMask << " stage=" << mStage
            << " check=" << static_cast<unsigned>(mCheck) << " sourceDraw=" << mSourceDraw
            << " renderedDraws=" << mRendered << " riggedDraws=" << mRigged << " animatedDraws=" << mAnimated
            << " ownedDraws=" << mOwned.size() << " ownedVertices=" << mOwnedVertices
            << " ownedIndices=" << mOwnedIndices << " textures=" << mTextures.size()
            << " ownedTextureBytes=" << mTextureBytes << " recoveredUVComponents=" << mRecoveredUv
            << " nativeSubmission=" << submitted << " path=actual-draw,owned-inputs,no-gl-scene-color "
            << mDiagnostic << LL_ENDL;
        if(mCheck!=GrassCheck::Ready)
        {
            const std::string reason="native-fullbright-failed";
            bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
        }
    }
};

inline thread_local FiredodoFullbrightCapture* firedodoActiveFullbrightCapture=nullptr;
class FiredodoFullbrightCaptureScope
{
    FiredodoFullbrightCapture mCapture;
    FiredodoFullbrightCapture* mPrevious=nullptr;
    bool mArmed=false;
public:
    explicit FiredodoFullbrightCaptureScope(bool eligible,bool alphaMask=false,bool sourceCapture=false):
        mCapture(alphaMask,sourceCapture)
    {
        mArmed=sourceCapture || (eligible && FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesFullbright());
        if(mArmed)
        {
            mCapture.begin(); mPrevious=firedodoActiveFullbrightCapture;
            firedodoActiveFullbrightCapture=&mCapture;
        }
    }
    FiredodoFullbrightCaptureScope(const FiredodoFullbrightCaptureScope&)=delete;
    FiredodoFullbrightCaptureScope& operator=(const FiredodoFullbrightCaptureScope&)=delete;
    ~FiredodoFullbrightCaptureScope()
    {
        if(mArmed) { firedodoActiveFullbrightCapture=mPrevious; mCapture.finish(); }
    }
    void phaseBegin(bool rigged) {if(mArmed)mCapture.phaseBegin(rigged);}
    void phaseEnd(bool rigged) {if(mArmed)mCapture.phaseEnd(rigged);}
};

inline void firedodoCaptureFullbrightAfterDraw(LLDrawInfo& draw)
{
    if(firedodoActiveFullbrightCapture) firedodoActiveFullbrightCapture->afterDraw(draw);
}
