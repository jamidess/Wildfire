#pragma once

#include "firedodo_gl_water_exclusion_capture.h"
#include "firedodo_render_bridge.h"
#include "firedodo_native_reflection_probe_viewer_capture.h"
#include "llface.h"
#include "llframetimer.h"
#include "llglslshader.h"
#include "llspatialpartition.h"
#include "llviewershadermgr.h"
#include <memory>
#include <sstream>

namespace firedodo_water_exclusion_capture
{
using namespace firedodo_native;
inline void cancelNoThrow(const char* reason) noexcept
{
    // Cancellation may itself allocate while draining/logging. A capture
    // scope must never unwind through the ordinary viewer render path.
    try { FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(reason); }
    catch(...) {}
}
class FrameCapture
{
    GrassIdentity mIdentity;
    Extent mExtent;
    struct Owned
    {
        std::vector<WaterExclusionVertex> vertices;
        std::vector<std::uint32_t> indices;
        WaterExclusionDrawState state;
        Id resource=0;
    };
    std::vector<Owned> mDraws;
    std::size_t mVertices=0,mIndices=0,mRendered=0,mWhite=0,mBlack=0;
    GrassCheck mCheck=GrassCheck::Ready;
    std::string mStage="clear-white-private-depth",mDiagnostic;
    ReflectionProbeViewerCapture* mSource=nullptr;
public:
    FrameCapture(Id frame,Extent extent,Id resource,ReflectionProbeViewerCapture* source=nullptr):
        mIdentity{frame,1,resource,frame},mExtent(extent),mSource(source)
    {
        // The pool is called immediately after the actual target clear. Verify
        // its fixed contract without reading framebuffer or texture pixels.
        GLfloat color[4]={}; GLdouble depth=0; GLboolean depthWrite=GL_FALSE,mask[4]={};
        glGetFloatv(GL_COLOR_CLEAR_VALUE,color); glGetDoublev(GL_DEPTH_CLEAR_VALUE,&depth);
        glGetBooleanv(GL_DEPTH_WRITEMASK,&depthWrite); glGetBooleanv(GL_COLOR_WRITEMASK,mask);
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        bool scissorCovers=true;
        if(glIsEnabled(GL_SCISSOR_TEST))
        {
            GLint box[4]={}; glGetIntegerv(GL_SCISSOR_BOX,box);
            scissorCovers=box[0]<=0 && box[1]<=0 && std::int64_t(box[0])+box[2]>=extent.width &&
                std::int64_t(box[1])+box[3]>=extent.height;
        }
        if(glGetError()!=GL_NO_ERROR || color[0]!=1 || depth!=1 || !depthWrite || !mask[0] ||
           viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=static_cast<int>(extent.width) ||
           viewport[3]!=static_cast<int>(extent.height) || !scissorCovers)
        {
            mCheck=GrassCheck::Unsupported; mDiagnostic="unsupported-water-exclusion-clear-state";
        }
    }
    void afterDraw(LLVertexBuffer* buffer,U32 first,U32 count,U32 offset,U32 indexCount)
    {
        if(!indexCount) return;
        ++mRendered; if(mCheck!=GrassCheck::Ready) return;
        try
        {
            mStage="actual-draw-color-shader";
            auto* shader=LLGLSLShader::sCurBoundShaderPtr;
            if(shader!=&gDrawColorProgram || !shader->mProgramObject)
                { mCheck=GrassCheck::Unsupported; return; }
            mStage="water-exclusion-buffer-range";
            if(!buffer || !count || first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               offset>buffer->getNumIndices() || indexCount>buffer->getNumIndices()-offset || indexCount%3)
                { mCheck=GrassCheck::InvalidData; return; }
            if(count>WaterExclusionSnapshot::maxVertices || indexCount>WaterExclusionSnapshot::maxIndices ||
               mDraws.size()>=WaterExclusionSnapshot::maxDraws)
                { mCheck=GrassCheck::Limit; return; }
            if(mSource && (!mSource->reserveSource(count,3*sizeof(WaterExclusionVertex)+sizeof(std::uint32_t)) ||
                !mSource->reserveSource(indexCount,3*sizeof(std::uint32_t)) ||
                !mSource->reserveSource(1,3*sizeof(Owned)+sizeof(WaterExclusionDrawSource)+sizeof(WaterExclusionDraw))))
                {mCheck=GrassCheck::Limit;return;}
            struct Api
            {
                decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
                decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
                decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
                decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
                decltype(&::glGetError) glGetError=&::glGetError;
            } api;
            Owned draw; draw.resource=reinterpret_cast<std::uintptr_t>(buffer);
            mStage="effective-water-exclusion-draw-state";
            if(!captureWaterExclusionDrawState(api,shader->mProgramObject,mExtent,draw.state,mDiagnostic,glClipControl!=nullptr))
                { mCheck=GrassCheck::Unsupported; return; }
            mStage="owned-water-exclusion-positions-indices";
            auto* data=buffer->getMappedData(); auto* elements=buffer->getMappedIndices();
            const auto stride=LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX];
            const auto start=std::uint64_t(buffer->getOffset(LLVertexBuffer::TYPE_VERTEX))+std::uint64_t(first)*stride;
            if(!data || !elements || !buffer->hasDataType(LLVertexBuffer::TYPE_VERTEX) || stride<3*sizeof(float) ||
               start+std::uint64_t(count)*stride>buffer->getSize() ||
               (std::uint64_t(offset)+indexCount)*sizeof(U16)>buffer->getIndicesSize())
                { mCheck=GrassCheck::Missing; return; }
            std::vector<std::uint32_t> remap(count,UINT32_MAX); draw.indices.reserve(indexCount);
            for(U32 index=0;index<indexCount;++index)
            {
                U16 element=0; std::memcpy(&element,elements+(std::size_t(offset)+index)*sizeof(U16),sizeof(element));
                if(element<first || element-first>=count) { mCheck=GrassCheck::InvalidData; return; }
                const auto local=element-first;
                if(remap[local]==UINT32_MAX)
                {
                    WaterExclusionVertex vertex;
                    std::memcpy(vertex.position.data(),data+start+std::uint64_t(local)*stride,sizeof(float)*3);
                    for(float value:vertex.position) if(!std::isfinite(value))
                        { mCheck=GrassCheck::InvalidData; mDiagnostic="nonfinite-water-exclusion-position"; return; }
                    remap[local]=static_cast<std::uint32_t>(draw.vertices.size()); draw.vertices.push_back(vertex);
                }
                draw.indices.push_back(remap[local]);
            }
            if(draw.vertices.size()>WaterExclusionSnapshot::maxVertices-mVertices ||
               draw.indices.size()>WaterExclusionSnapshot::maxIndices-mIndices)
                { mCheck=GrassCheck::Limit; return; }
            mVertices+=draw.vertices.size(); mIndices+=draw.indices.size();
            mWhite+=draw.state.value==1; mBlack+=draw.state.value==0; mDraws.push_back(std::move(draw));
        }
        catch(...) { mStage="water-exclusion-allocation"; mCheck=GrassCheck::Limit; }
    }
    bool finishSource(WaterExclusionSnapshot& snapshot,std::size_t& rendered,std::string& diagnostic)
    {
        rendered=mRendered;
        if(mCheck==GrassCheck::Ready) {
            try {
                std::vector<WaterExclusionDrawSource> sources;
                sources.reserve(mDraws.size());
                for(const auto& draw:mDraws) {
                    WaterExclusionDrawSource source;source.resource=draw.resource;source.revision=mIdentity.frame;
                    source.vertices=draw.vertices.data();source.vertexCount=draw.vertices.size();
                    source.indices=draw.indices.data();source.indexCount=draw.indices.size();source.state=draw.state;
                    sources.push_back(source);
                }
                mCheck=snapshot.capture(mIdentity,mExtent,sources.data(),sources.size());
            }catch(...) {mCheck=GrassCheck::Limit;}
        }
        if(mCheck!=GrassCheck::Ready) {diagnostic=mStage+":"+mDiagnostic;return false;}
        return snapshot.ready() && snapshot.draws().size()==mRendered;
    }
    void finish()
    {
        auto& bridge=FiredodoRenderBridge::getInstance(); WaterExclusionSnapshot snapshot;
        if(mCheck==GrassCheck::Ready)
        {
            std::vector<WaterExclusionDrawSource> sources;
            try
            {
                sources.reserve(mDraws.size());
                for(const auto& draw:mDraws)
                {
                    WaterExclusionDrawSource source; source.resource=draw.resource; source.revision=mIdentity.frame;
                    source.vertices=draw.vertices.data(); source.vertexCount=draw.vertices.size();
                    source.indices=draw.indices.data(); source.indexCount=draw.indices.size(); source.state=draw.state;
                    sources.push_back(source);
                }
                mStage="owned-water-exclusion-snapshot";
                mCheck=snapshot.capture(mIdentity,mExtent,sources.data(),sources.size());
            }
            catch(...) { mCheck=GrassCheck::Limit; mStage="water-exclusion-finish-allocation"; }
        }
        const bool captured=mCheck==GrassCheck::Ready;
        const bool staged=captured && bridge.stageNativeTerrainSkyWaterExclusion(snapshot);
        if(!staged) cancelNoThrow("native-water-exclusion-capture-failed");
        LL_INFOS("Firedodo") << "NativeWaterExclusionCapture " << (staged?"PASS":"FAIL")
            << " frame=" << mIdentity.frame << " check=" << static_cast<unsigned>(mCheck)
            << " stage=" << mStage << " diagnostic=" << mDiagnostic << " actualDraws=" << mRendered
            << " ownedDraws=" << mDraws.size() << " whiteWaterDraws=" << mWhite << " blackInvisibleDraws=" << mBlack
            << " vertices=" << mVertices << " indices=" << mIndices << " extent=" << mExtent.width << "x" << mExtent.height
            << " glImageReadbacks=0 privateDepth=1" << LL_ENDL;
    }
};
inline thread_local FrameCapture* active=nullptr;
// Independent source-domain capture. It neither stages into nor cancels the
// main-view presentation owner; both domains use the same original draw tap.
inline thread_local FrameCapture* sourceActive=nullptr;
class SourceFrameScope
{
    std::unique_ptr<FrameCapture> mCapture;
    FrameCapture* mPrevious=nullptr;
    ReflectionProbeSourceTicket mTicket;
public:
    SourceFrameScope(Extent extent,Id resource)
    {
        auto& sink=activeDefaultProbeViewerCapture();if(!sink.active())return;
        try {
            mTicket=sink.ticket;
            if(!sink.reserveSource(1,sizeof(FrameCapture)))return;
            mCapture=std::make_unique<FrameCapture>(mTicket.generation? sink.scene()->observation.frame:0,extent,resource,&sink);
            mPrevious=sourceActive;sourceActive=mCapture.get();
        }catch(...) {sink.fail("source-exclusion-allocation");}
    }
    ~SourceFrameScope() noexcept
    {
        if(!mCapture)return;sourceActive=mPrevious;
        try {
            auto& sink=activeDefaultProbeViewerCapture();auto* source=sink.scene();
            if(sink.ticket.serial!=mTicket.serial || sink.ticket.generation!=mTicket.generation)return;
            if(!source || sink.failed)return;
            WaterExclusionSnapshot snapshot;std::size_t rendered=0;std::string diagnostic;
            if(!mCapture->finishSource(snapshot,rendered,diagnostic)) {
                sink.fail(("source-exclusion:"+diagnostic).c_str());return;
            }
            source->exclusionExtent=snapshot.extent();source->exclusion=std::move(snapshot);
            auto& census=source->census.pass(ReflectionProbeSourcePass::Exclusion);
            census.observed=census.complete=true;census.drawn=rendered;census.captured=source->exclusion.draws().size();
            source->census.exclusionClearWhite=true;
        }catch(...) {try {activeDefaultProbeViewerCapture().fail("source-exclusion-finish");}catch(...) {}}
    }
    SourceFrameScope(const SourceFrameScope&)=delete;
};
class FrameScope
{
    std::unique_ptr<FrameCapture> mCapture;
    FrameCapture* mPrevious=nullptr;
public:
    FrameScope(bool requested,Id frame,Extent extent,Id resource)
    {
        if(!requested) return;
        auto& bridge=FiredodoRenderBridge::getInstance();
        if(!bridge.nativeTerrainSkyPresentationMatches(frame,extent.width,extent.height))
        {
            cancelNoThrow("native-water-exclusion-frame-or-extent-mismatch");
            return;
        }
        try { mCapture=std::make_unique<FrameCapture>(frame,extent,resource); mPrevious=active; active=mCapture.get(); }
        catch(...) { cancelNoThrow("native-water-exclusion-allocation-failed"); }
    }
    FrameScope(const FrameScope&)=delete;
    ~FrameScope() noexcept
    {
        if(!mCapture) return;
        active=mPrevious;
        try { mCapture->finish(); }
        catch(...) { cancelNoThrow("native-water-exclusion-finish-exception"); }
    }
};
inline void afterDraw(LLDrawInfo& draw)
{
    if(active && draw.mEnd>=draw.mStart)
        active->afterDraw(draw.mVertexBuffer.get(),draw.mStart,draw.mEnd-draw.mStart+1,draw.mOffset,draw.mCount);
    if(sourceActive && draw.mEnd>=draw.mStart)
        sourceActive->afterDraw(draw.mVertexBuffer.get(),draw.mStart,draw.mEnd-draw.mStart+1,draw.mOffset,draw.mCount);
}
inline void afterFace(LLFace& face)
{
    if(active && face.getVertexBuffer())
        active->afterDraw(face.getVertexBuffer(),static_cast<U32>(face.getGeomIndex()),face.getGeomCount(),
            static_cast<U32>(face.getIndicesStart()),face.getIndicesCount());
    if(sourceActive && face.getVertexBuffer())
        sourceActive->afterDraw(face.getVertexBuffer(),static_cast<U32>(face.getGeomIndex()),face.getGeomCount(),
            static_cast<U32>(face.getIndicesStart()),face.getIndicesCount());
}
}
