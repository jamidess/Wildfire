#pragma once

#include "firedodo_render_bridge.h"
#include "firedodo_native_lighting_parameters.h"
#include "firedodo_gl_avatar_capture.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_native_avatar.h"
#include "llframetimer.h"
#include "llglslshader.h"
#include "llspatialpartition.h"
#include "llvoavatar.h"
#include "llviewerjointmesh.h"
#include "llface.h"
#include "llviewershadermgr.h"
#include "pipeline.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <memory>
#include <vector>

// One collector spans all ordinary avatar pools in deferred rigid pass 1 and
// body pass 2. Completed joint draws preserve their effective source matrices,
// scalar skin rows, cloth inputs, baked/composite material images and MRT state.
extern bool gCubeSnapshot;

class FiredodoAvatarCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw
    {
        firedodo_native::AvatarDrawSource source;
        std::vector<firedodo_native::AvatarVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::size_t texture=0;
    };
    const Id mFrame=static_cast<Id>(LLFrameTimer::getFrameCount());
    firedodo_native::AvatarFrameView mView;
    firedodo_native::TerrainLightingParameters mLighting;
    std::vector<OwnedDraw> mOwned;
    std::vector<std::uint32_t> mTextureNames;
    std::vector<firedodo_native::SkyTextureSnapshot> mTextures;
    std::vector<std::array<GLint,4>> mSwizzles;
    firedodo_native::GrassCheck mCheck=firedodo_native::GrassCheck::Ready;
    const char* mStage="viewport";
    std::string mDiagnostic;
    std::size_t mRendered=0,mRigid=0,mBody=0,mCloth=0,mExcluded=0,mSourceDraw=0;
    std::size_t mOwnedVertices=0,mOwnedIndices=0;
    std::uint64_t mTextureBytes=0;

    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        using namespace firedodo_native;
        if(!name) { mStage="missing-effective-texture"; mCheck=GrassCheck::Missing; return false; }
        if(sampler) { mStage="sampler-object"; mCheck=GrassCheck::Unsupported; return false; }
        for(index=0;index<mTextureNames.size();++index) if(mTextureNames[index]==name) return true;
        if(mTextures.size()>=AvatarSnapshot::maxTextures)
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
            AvatarSnapshot::maxTextureBytes-mTextureBytes);
        if(result!=SkyTextureCheck::Ready)
            { mCheck=result==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        for(const auto& mip:image.mips) mTextureBytes+=mip.bytes.size();
        mTextureNames.push_back(name); mTextures.push_back(std::move(image)); mSwizzles.push_back(swizzle);
        return true;
    }

public:
    void begin()
    {
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]<=0 || viewport[3]<=0 ||
           viewport[2]>4096 || viewport[3]>4096)
            { mCheck=firedodo_native::GrassCheck::InvalidData; return; }
        mView.width=static_cast<std::uint32_t>(viewport[2]);
        mView.height=static_cast<std::uint32_t>(viewport[3]);
        mStage="scene-lighting";
        if(!FiredodoRenderBridge::getInstance().captureNativeLightingParameters(mLighting))
            mCheck=firedodo_native::GrassCheck::InvalidData;
    }

    void afterDraw(LLViewerJointMesh& joint,LLFace& face,bool dummy,
        U32 first,U32 last,U32 drawCount,U32 drawOffset)
    {
        using namespace firedodo_native;
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        const bool body=shader==&gDeferredAvatarProgram;
        if(!drawCount || !shader || (!body && shader!=&gDeferredNonIndexedDiffuseAlphaMaskNoColorProgram)) return;
        if(gCubeSnapshot || LLPipeline::sRenderingHUDs || LLPipeline::sShadowRender ||
           LLPipeline::sReflectionRender || LLPipeline::sImpostorRender) { ++mExcluded; return; }
        auto* mesh=joint.getMesh();
        auto* avatar=mesh?dynamic_cast<LLVOAvatar*>(mesh->getAvatar()):nullptr;
        if(dummy || (avatar && (avatar->mIsDummy || avatar->isUIAvatar() || avatar->isControlAvatar() || avatar->isImpostor())))
            { ++mExcluded; return; }
        if(avatar) FiredodoRenderBridge::getInstance().observeNativeImpostorWorldAvatarCandidate(
            avatar->getID(),avatar,body?1u:0u);
        ++mRendered; mBody+=body; mRigid+=!body;
        if(mCheck!=GrassCheck::Ready) return;
        mSourceDraw=mRendered-1;
        try
        {
            mStage="shader-permutation";
            if(!mesh || !avatar || avatar->isDead() || joint.isTransparent() ||
               body!=mesh->hasWeights() || (!body && joint.getMeshID()!=LLAvatarAppearanceDefines::MESH_ID_EYEBALL_LEFT &&
               joint.getMeshID()!=LLAvatarAppearanceDefines::MESH_ID_EYEBALL_RIGHT) ||
               gPipeline.mHeroProbeManager.isMirrorPass() ||
               gPipeline.mHeroProbeManager.isRenderingPlanarMirror())
                { mDiagnostic="unsupported-system-avatar-source-or-mirror"; mCheck=GrassCheck::Unsupported; return; }
            // Observe the linked attribute instead of interpreting the UI
            // toggle: source #ifdef AVATAR_CLOTH includes defined 0 as well.
            if(body && !glGetAttribLocation) { mCheck=GrassCheck::Unsupported; return; }
            const bool cloth=body && glGetAttribLocation(shader->mProgramObject,"clothing")>=0;
            if(glGetError()!=GL_NO_ERROR) { mDiagnostic="avatar-active-cloth-query"; mCheck=GrassCheck::Unsupported; return; }
            mCloth+=cloth;
            mStage="source-buffer";
            if(!face.getVertexBuffer() || last<first)
                { mCheck=GrassCheck::Missing; return; }
            if(mOwned.size()>=AvatarSnapshot::maxDraws) { mCheck=GrassCheck::Limit; return; }
            auto* buffer=face.getVertexBuffer();
            const U32 count=last-first+1;
            mStage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
                drawOffset>buffer->getNumIndices() || drawCount>buffer->getNumIndices()-drawOffset ||
                drawCount%3) { mCheck=GrassCheck::InvalidData; return; }
            if(count>AvatarSnapshot::maxVertices || drawCount>AvatarSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
                decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
                decltype(::glGetAttribLocation) glGetAttribLocation=::glGetAttribLocation;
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
            AvatarDrawMatrices matrices; AvatarDrawState state;
            std::uint32_t name=0,sampler=0;
            mStage="effective-draw-state";
            if(!captureAvatarDrawState(api,shader->mProgramObject,state,matrices,name,sampler,
                mDiagnostic,body,cloth,glClipControl!=nullptr))
                { mCheck=GrassCheck::Unsupported; return; }
            std::vector<AvatarVertex> vertices(count);
            std::vector<std::uint32_t> indices(drawCount);
            LLStrider<LLVector4a> position,normal,clothing;
            LLStrider<F32> weight;
            LLStrider<LLVector2> uv;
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
            auto* n=stream(LLVertexBuffer::TYPE_NORMAL); auto* w=body?stream(LLVertexBuffer::TYPE_WEIGHT):nullptr;
            auto* c=cloth?stream(LLVertexBuffer::TYPE_CLOTHWEIGHT):nullptr;
            if(!p || !t || !n || (body && !w) || (cloth && !c) || !indexData ||
                (std::uint64_t(drawOffset)+drawCount)*sizeof(U16)>buffer->getIndicesSize())
                { mCheck=GrassCheck::Missing; return; }
            position=reinterpret_cast<LLVector4a*>(p);
            position.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]);
            uv=reinterpret_cast<LLVector2*>(t);
            uv.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0]);
            normal=reinterpret_cast<LLVector4a*>(n);
            normal.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_NORMAL]);
            if(body) { weight=reinterpret_cast<F32*>(w); weight.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT]); }
            if(cloth) { clothing=reinterpret_cast<LLVector4a*>(c); clothing.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_CLOTHWEIGHT]); }
            element=reinterpret_cast<U16*>(indexData)+drawOffset; element.setStride(0);
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr(); auto& target=vertices[vertex];
                target.position={{p[0],p[1],p[2]}};
                target.uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                std::copy_n(normal[vertex].getF32ptr(),3,target.normal.begin());
                if(body) target.weight=weight[vertex];
                if(cloth) std::copy_n(clothing[vertex].getF32ptr(),4,target.clothing.begin());
            }
            for(U32 index=0;index<drawCount;++index)
            {
                if(element[index]<first || element[index]>last)
                    { mCheck=GrassCheck::InvalidData; break; }
                indices[index]=element[index]-first;
            }
            if(mCheck!=GrassCheck::Ready) return;
            mStage="indexed-vertex-compaction";
            mCheck=compactAvatarIndexedVertices(vertices,indices);
            if(mCheck!=GrassCheck::Ready) return;
            if(vertices.size()>AvatarSnapshot::maxVertices-mOwnedVertices ||
               indices.size()>AvatarSnapshot::maxIndices-mOwnedIndices)
                { mCheck=GrassCheck::Limit; return; }
            // Check used source attributes before any material readback;
            // compacted-away invalid slots cannot poison this generation.
            mStage="defined-source-attributes";
            for(std::size_t vertexIndex=0;vertexIndex<vertices.size();++vertexIndex) {
                const auto& vertex=vertices[vertexIndex];
                auto normal=vertex.normal;
                const auto finite=[](const auto& values) { return std::all_of(values.begin(),values.end(),[](float value) { return std::isfinite(value); }); };
                if(!finite(vertex.position) || !finite(vertex.uv) || !finite(vertex.clothing) ||
                   !std::isfinite(vertex.weight) || !normalizeAvatarVector(normal) ||
                   (body && !validAvatarWeight(vertex.weight)) || !validAvatarTransformedVertex(vertex,matrices)) {
                    mDiagnostic="undefined-avatar-vertex-or-transformed-normal vertex="+
                        std::to_string(vertexIndex)+" weight="+std::to_string(vertex.weight)+
                        " body="+std::to_string(body)+" mesh="+std::to_string(joint.getMeshID());
                    mCheck=GrassCheck::InvalidData; return;
                }
            }
            // Preserve valid raw source fields; normalization above checks a
            // temporary copy only. No normal/UV recovery or fallback is used.
            OwnedDraw output; output.source.state=state; output.source.body=body;
            if(!captureTexture(name,sampler,output.texture)) return;
            for(unsigned channel=0;channel<4;++channel)
                output.source.state.textureSwizzle[channel]=static_cast<std::uint32_t>(mSwizzles[output.texture][channel]);
            output.vertices=std::move(vertices); output.indices=std::move(indices);
            output.source.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
            output.source.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
            if(!output.source.revision) output.source.revision=1;
            mOwnedVertices+=output.vertices.size(); mOwnedIndices+=output.indices.size();
            mOwned.push_back(std::move(output)); mView.matrices.push_back(matrices);
            FiredodoRenderBridge::getInstance().observeNativeImpostorGeometryOwnedDraw(avatar->getID(),avatar,body?1u:0u);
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
            LL_INFOS("Firedodo") << "NativeAvatarCapture EMPTY frame=" << mFrame
                << " renderedDraws=0 excludedDraws=" << mExcluded << LL_ENDL;
            return;
        }
        if(mCheck==GrassCheck::Ready)
        {
            try
            {
                mStage="owned-snapshot";
                std::vector<AvatarDrawSource> sources; sources.reserve(mOwned.size());
                for(auto& draw:mOwned)
                {
                    draw.source.vertices=draw.vertices.data();
                    draw.source.vertexCount=draw.vertices.size();
                    draw.source.indices=draw.indices.data();
                    draw.source.indexCount=draw.indices.size();
                    draw.source.texture=&mTextures[draw.texture];
                    sources.push_back(draw.source);
                }
                static Id epoch=0;
                const GrassIdentity identity{mFrame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),mFrame};
                AvatarSnapshot snapshot; GrassCaptureDiagnostic details;
                mCheck=snapshot.capture(identity,sources.data(),sources.size(),&details);
                if(mCheck!=GrassCheck::Ready && details.attribute)
                    mDiagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
                if(mCheck==GrassCheck::Ready)
                {
                    mStage="native-stage";
                    submitted=bridge.runNativeAvatarDiagnostic(snapshot,mView,&mLighting);
                    if(!submitted) mCheck=GrassCheck::Unsupported;
                }
            }
            catch(const std::exception& error) { mDiagnostic=error.what(); mCheck=GrassCheck::Limit; }
            catch(...) { mDiagnostic="snapshot-exception"; mCheck=GrassCheck::Limit; }
        }
        LL_INFOS("Firedodo") << "NativeAvatarCapture " << (mCheck==GrassCheck::Ready?"PASS":"FAIL")
            << " frame=" << mFrame << " stage=" << mStage
            << " check=" << static_cast<unsigned>(mCheck) << " sourceDraw=" << mSourceDraw
            << " renderedDraws=" << mRendered << " rigidDraws=" << mRigid << " bodyDraws=" << mBody << " clothDraws=" << mCloth << " excludedDraws=" << mExcluded
            << " ownedDraws=" << mOwned.size() << " ownedVertices=" << mOwnedVertices
            << " ownedIndices=" << mOwnedIndices << " textures=" << mTextures.size()
            << " ownedTextureBytes=" << mTextureBytes << " recoveredUVComponents=0"
            << " recoveredNormals=0"
            << " nativeSubmission=" << submitted << " path=actual-draw,owned-inputs,no-gl-scene-color "
            << mDiagnostic << LL_ENDL;
        if(mCheck!=GrassCheck::Ready)
        {
            const std::string reason="native-avatar-failed";
            bridge.cancelNativeTerrainSkyPresentation(reason.c_str());
        }
    }
};


inline thread_local std::unique_ptr<FiredodoAvatarCapture> firedodoActiveAvatarCapture;
inline bool firedodoAvatarMainView()
{
    return !gCubeSnapshot && !LLPipeline::sRenderingHUDs && !LLPipeline::sShadowRender &&
        !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender;
}
inline void firedodoBeginAvatarCapture(bool eligible)
{
    auto& bridge=FiredodoRenderBridge::getInstance();
    if(!eligible || !firedodoAvatarMainView() || !bridge.nativeTerrainSkyPresentationIncludesAvatar()) return;
    if(firedodoActiveAvatarCapture) {
        firedodoActiveAvatarCapture.reset(); bridge.cancelNativeTerrainSkyPresentation("stale-native-avatar-capture"); return;
    }
    firedodoActiveAvatarCapture=std::make_unique<FiredodoAvatarCapture>(); firedodoActiveAvatarCapture->begin();
    bridge.observeNativeImpostorWorldExclusionCollector(0,true);
}
inline void firedodoEndAvatarCapture(bool eligible)
{
    if(!eligible || !firedodoAvatarMainView() || !firedodoActiveAvatarCapture) return;
    auto completed=std::move(firedodoActiveAvatarCapture); completed->finish();
    auto& bridge=FiredodoRenderBridge::getInstance();
    bridge.observeNativeImpostorWorldExclusionCollector(0,false,bridge.nativeTerrainSkyPresentationIncludesAvatar());
}
inline void firedodoCaptureAvatarAfterDraw(LLViewerJointMesh& joint,LLFace& face,bool dummy,
    U32 first,U32 last,U32 count,U32 offset)
{
    if(firedodoActiveAvatarCapture) firedodoActiveAvatarCapture->afterDraw(joint,face,dummy,first,last,count,offset);
}
