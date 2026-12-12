#pragma once

#include "firedodo_gl_water_haze_capture.h"
#include "firedodo_probe_default_post_capture.h"
#include "firedodo_render_bridge.h"
#include "llface.h"
#include "llglslshader.h"
#include "llviewershadermgr.h"
#include <cstring>
#include <limits>
#include <memory>

namespace firedodo_water_haze_capture
{
using namespace firedodo_native;
inline void cancelNoThrow(const char* reason) noexcept
{
    try { FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(reason); }
    catch(...) {}
}
class FrameCapture
{
    GrassIdentity mIdentity;
    Extent mExtent;
    bool mEnabledSetting=false,mObserved=false;
    int mAboveWater=1;
    std::uint32_t mDepthTexture=0,mExclusionTexture=0;
    WaterHazeParameters mParameters;
    struct Owned {
        std::vector<WaterHazeVertex> vertices;
        std::vector<std::uint32_t> indices;
        WaterHazeDrawState state;
        Id resource=0;
    };
    std::vector<Owned> mDraws;
    std::size_t mRendered=0,mVertices=0,mIndices=0;
    GrassCheck mCheck=GrassCheck::Ready;
    std::string mStage="water-haze-disabled-or-empty",mDiagnostic;
    ReflectionProbeViewerCapture* mSource=nullptr;
    static bool sameParameters(const WaterHazeParameters& a,const WaterHazeParameters& b)
    {
        const auto sampler=[](const WaterSceneSampler& x,const WaterSceneSampler& y) {
            return x.filter==y.filter && x.u==y.u && x.v==y.v;
        };
        return a.enabled==b.enabled && a.aboveWater==b.aboveWater && a.inverseProjection==b.inverseProjection &&
            a.waterPlane==b.waterPlane && a.fogColor==b.fogColor && a.density==b.density && a.ks==b.ks &&
            sampler(a.depthSampler,b.depthSampler) && sampler(a.exclusionSampler,b.exclusionSampler);
    }
    bool captureState(WaterHazeDrawState& state)
    {
        mStage="actual-water-haze-program";
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        if(shader!=&gHazeWaterProgram || !shader->mProgramObject) { mCheck=GrassCheck::Unsupported; return false; }
        struct Api {
            decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
            decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
            decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
            decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
            decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
            decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
            decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
            decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
            decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
            decltype(&::glGetError) glGetError=&::glGetError;
            decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
            decltype(&::glGetTexParameteriv) glGetTexParameteriv=&::glGetTexParameteriv;
            decltype(&::glGetTexParameterfv) glGetTexParameterfv=&::glGetTexParameterfv;
            decltype(&::glGetTexLevelParameteriv) glGetTexLevelParameteriv=&::glGetTexLevelParameteriv;
        } api;
        Extent checkpoint{},exclusion{};
        if(mSource)
        {
            if(!glGetProgramiv){mSource->fail("same-level-default-water-haze-reflection-entry");return false;}
            GLint count=0,capacity=0;glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORMS,&count);
            glGetProgramiv(shader->mProgramObject,GL_ACTIVE_UNIFORM_MAX_LENGTH,&capacity);
            if(count<0 || count>4096 || capacity<0 || capacity>4096 ||
                !mSource->reserveSource(static_cast<std::size_t>(count),static_cast<std::size_t>(capacity)+64u) ||
                !mSource->reserveSource(static_cast<std::size_t>(capacity)))return false;
            const auto& post=mSource->sameLevelDefault->post.waterHaze;
            checkpoint=post.checkpointExtent;exclusion=post.exclusionExtent;
            if(!checkpoint.valid() || !exclusion.valid()){mCheck=GrassCheck::Missing;return false;}
        }
        WaterHazeParameters parameters; mStage="effective-water-haze-uniforms-raster-samplers";
        if(!captureWaterHazeDrawState(api,shader->mProgramObject,mExtent,mDepthTexture,mExclusionTexture,
            parameters,state,mDiagnostic,glClipControl!=nullptr,gGLManager.mHasAnisotropic,checkpoint,exclusion) ||
            parameters.aboveWater!=mAboveWater || (mObserved && !sameParameters(parameters,mParameters)))
        {
            if(mDiagnostic.empty()) mDiagnostic="inconsistent-water-haze-frame-parameters";
            mCheck=GrassCheck::Unsupported; return false;
        }
        mParameters=std::move(parameters); mObserved=true; return true;
    }
public:
    FrameCapture(Id frame,Extent extent,Id resource,bool enabled,int aboveWater,
        std::uint32_t depthTexture,std::uint32_t exclusionTexture,ReflectionProbeViewerCapture* source=nullptr):
        mIdentity{frame,1,resource,frame},mExtent(extent),mEnabledSetting(enabled),mAboveWater(aboveWater),
        mDepthTexture(depthTexture),mExclusionTexture(exclusionTexture),mSource(source)
    {
        mParameters.enabled=false; mParameters.aboveWater=aboveWater;
    }
    void afterDraw(LLVertexBuffer* buffer,U32 first,U32 count,U32 offset,U32 indexCount,bool indexed)
    {
        if(!mEnabledSetting || !indexCount) return;
        ++mRendered; if(mCheck!=GrassCheck::Ready) return;
        try
        {
            mStage="water-haze-source-range";
            if(!buffer || !count || first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               indexCount%3 || (indexed && (offset>buffer->getNumIndices() || indexCount>buffer->getNumIndices()-offset)) ||
               (!indexed && indexCount!=count)) { mCheck=GrassCheck::InvalidData; return; }
            if(count>WaterHazeSnapshot::maxVertices || indexCount>WaterHazeSnapshot::maxIndices ||
               mDraws.size()>=WaterHazeSnapshot::maxDraws) { mCheck=GrassCheck::Limit; return; }
            if(mSource && (!mSource->reserveSource(count,3*sizeof(WaterHazeVertex)+sizeof(std::uint32_t)) ||
                !mSource->reserveSource(indexCount,3*sizeof(std::uint32_t)) ||
                !mSource->reserveSource(1,3*sizeof(Owned)+sizeof(WaterHazeDrawSource)+sizeof(WaterHazeDraw))))
                {mCheck=GrassCheck::Limit;return;}
            Owned draw; draw.resource=reinterpret_cast<std::uintptr_t>(buffer);
            if(!captureState(draw.state)) return;
            mStage="owned-water-haze-position-index-tape";
            auto* data=buffer->getMappedData(); auto* elements=buffer->getMappedIndices();
            const auto stride=LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX];
            const auto start=std::uint64_t(buffer->getOffset(LLVertexBuffer::TYPE_VERTEX))+std::uint64_t(first)*stride;
            if(!data || !buffer->hasDataType(LLVertexBuffer::TYPE_VERTEX) || stride<3*sizeof(float) ||
               start+std::uint64_t(count)*stride>buffer->getSize() ||
               (indexed && (!elements || (std::uint64_t(offset)+indexCount)*sizeof(U16)>buffer->getIndicesSize())))
                { mCheck=GrassCheck::Missing; return; }
            std::vector<std::uint32_t> remap(count,(std::numeric_limits<std::uint32_t>::max)());
            draw.indices.reserve(indexCount);
            for(U32 index=0;index<indexCount;++index)
            {
                std::uint32_t local=index;
                if(indexed)
                {
                    U16 element=0; std::memcpy(&element,elements+(std::size_t(offset)+index)*sizeof(U16),sizeof(element));
                    if(element<first || element-first>=count) { mCheck=GrassCheck::InvalidData; return; }
                    local=element-first;
                }
                if(remap[local]==(std::numeric_limits<std::uint32_t>::max)())
                {
                    WaterHazeVertex vertex;
                    std::memcpy(vertex.position.data(),data+start+std::uint64_t(local)*stride,sizeof(float)*3);
                    for(float value:vertex.position) if(!std::isfinite(value))
                        { mCheck=GrassCheck::InvalidData; mDiagnostic="nonfinite-water-haze-position"; return; }
                    remap[local]=static_cast<std::uint32_t>(draw.vertices.size()); draw.vertices.push_back(vertex);
                }
                draw.indices.push_back(remap[local]);
            }
            if(draw.vertices.size()>WaterHazeSnapshot::maxVertices-mVertices ||
               draw.indices.size()>WaterHazeSnapshot::maxIndices-mIndices) { mCheck=GrassCheck::Limit; return; }
            mVertices+=draw.vertices.size(); mIndices+=draw.indices.size(); mDraws.push_back(std::move(draw));
        }
        catch(...) { mStage="water-haze-allocation"; mCheck=GrassCheck::Limit; }
    }
    void finish()
    {
        WaterHazeSnapshot snapshot;
        if(mCheck==GrassCheck::Ready)
        {
            std::vector<WaterHazeDrawSource> sources;
            try
            {
                sources.reserve(mDraws.size());
                for(const auto& draw:mDraws)
                {
                    WaterHazeDrawSource source; source.resource=draw.resource; source.revision=mIdentity.frame;
                    source.vertices=draw.vertices.data(); source.vertexCount=draw.vertices.size();
                    source.indices=draw.indices.data(); source.indexCount=draw.indices.size(); source.state=draw.state;
                    sources.push_back(source);
                }
                mStage="owned-water-haze-snapshot";
                mCheck=snapshot.capture(mIdentity,mExtent,mParameters,sources.data(),sources.size());
            }
            catch(...) { mCheck=GrassCheck::Limit; mStage="water-haze-finish-allocation"; }
        }
        if(mSource)
        {
            if(mSource->failed)return;
            if(mCheck!=GrassCheck::Ready || (mEnabledSetting && mRendered && !mObserved))
                {mSource->fail("same-level-default-water-haze-tape");return;}
            // No water patches means no draw contribution even when the
            // atmospheric setting is enabled. Retain the observed no-effect
            // tape and discard the unused checkpoint witness explicitly.
            auto& post=mSource->sameLevelDefault->post.waterHaze;
            if(!mObserved){post.checkpointExtent={};post.exclusionExtent={};post.copySampling={};}
            post.snapshot=std::move(snapshot);post.observed=true;
            if(!post.validFor(mIdentity.frame,mExtent))mSource->fail("same-level-default-water-haze-metadata");
            return;
        }
        auto& bridge=FiredodoRenderBridge::getInstance();
        const bool staged=mCheck==GrassCheck::Ready && bridge.stageNativeTerrainSkyWaterHaze(snapshot);
        if(!staged) cancelNoThrow("native-water-haze-capture-failed");
        LL_INFOS("Firedodo") << "NativeWaterHazeCapture " << (staged?"PASS":"FAIL")
            << " frame=" << mIdentity.frame << " check=" << static_cast<unsigned>(mCheck)
            << " stage=" << mStage << " diagnostic=" << mDiagnostic << " enabledSetting=" << mEnabledSetting
            << " enabled=" << mParameters.enabled << " aboveWater=" << mParameters.aboveWater
            << " noEffect=" << !mParameters.enabled
            << " actualDraws=" << mRendered << " ownedDraws=" << mDraws.size()
            << " vertices=" << mVertices << " indices=" << mIndices << " extent=" << mExtent.width << "x" << mExtent.height
            << " glImageReadbacks=0 source=actual-water-haze-draw-tape" << LL_ENDL;
    }
};
inline thread_local FrameCapture* active=nullptr;
inline thread_local FrameCapture* sourceActive=nullptr;
class SourceFrameScope
{
    std::unique_ptr<FrameCapture> mCapture;
    FrameCapture* mPrevious=nullptr;
    ReflectionProbeViewerCapture* mSource=nullptr;
public:
    SourceFrameScope(Extent extent,Id resource,bool enabled,int aboveWater,
        std::uint32_t depthTexture,std::uint32_t exclusionTexture,Extent exclusionExtent)
    {
        mSource=firedodo_probe_default_post_capture::source();if(!mSource)return;
        try
        {
            auto& post=mSource->sameLevelDefault->post.waterHaze;
            if(post.observed || !mSource->reserveSource(1,sizeof(FrameCapture)))
                {mSource->fail("same-level-default-duplicate-water-haze");return;}
            post.exclusionExtent=exclusionExtent;
            mCapture=std::make_unique<FrameCapture>(mSource->scene()->observation.frame,extent,resource,
                enabled,aboveWater,depthTexture,exclusionTexture,mSource);
            mPrevious=sourceActive;sourceActive=mCapture.get();
        }
        catch(...){mSource->fail("same-level-default-water-haze-allocation");}
    }
    ~SourceFrameScope() noexcept
    {
        if(!mCapture)return;sourceActive=mPrevious;
        try{mCapture->finish();}catch(...){mSource->fail("same-level-default-water-haze-finish");}
    }
    SourceFrameScope(const SourceFrameScope&)=delete;
};
class FrameScope
{
    std::unique_ptr<FrameCapture> mCapture;
    FrameCapture* mPrevious=nullptr;
public:
    FrameScope(bool requested,Id frame,Extent extent,Id resource,bool enabled,int aboveWater,
        std::uint32_t depthTexture,std::uint32_t exclusionTexture)
    {
        if(!requested) return;
        try
        {
            if(!FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationMatches(frame,extent.width,extent.height))
                { cancelNoThrow("native-water-haze-frame-or-extent-mismatch"); return; }
            mCapture=std::make_unique<FrameCapture>(frame,extent,resource,enabled,aboveWater,depthTexture,exclusionTexture);
            mPrevious=active; active=mCapture.get();
        }
        catch(...) { cancelNoThrow("native-water-haze-allocation-failed"); }
    }
    FrameScope(const FrameScope&)=delete;
    ~FrameScope() noexcept
    {
        if(!mCapture) return;
        active=mPrevious;
        try { mCapture->finish(); }
        catch(...) { cancelNoThrow("native-water-haze-finish-exception"); }
    }
};
inline void afterFace(LLFace& face)
{
    if(sourceActive && face.getVertexBuffer())
        sourceActive->afterDraw(face.getVertexBuffer(),static_cast<U32>(face.getGeomIndex()),face.getGeomCount(),
            static_cast<U32>(face.getIndicesStart()),face.getIndicesCount(),true);
    if(active && face.getVertexBuffer())
        active->afterDraw(face.getVertexBuffer(),static_cast<U32>(face.getGeomIndex()),face.getGeomCount(),
            static_cast<U32>(face.getIndicesStart()),face.getIndicesCount(),true);
}
inline void afterArrays(LLVertexBuffer& buffer,U32 first,U32 count)
{
    if(sourceActive)sourceActive->afterDraw(&buffer,first,count,0,count,false);
    if(active) active->afterDraw(&buffer,first,count,0,count,false);
}
}
