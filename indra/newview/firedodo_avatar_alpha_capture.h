#pragma once

#include "firedodo_avatar_capture.h"
#include "firedodo_gl_avatar_alpha_capture.h"

// All physical postdeferred joint draws are retained in source order. This is
// alphaV/alphaF IS_AVATAR_SKIN: no opaque-body cloth or tint assumptions.
class FiredodoAvatarAlphaCapture
{
    using Id=firedodo_native::Id;
    struct OwnedDraw {
        firedodo_native::AlphaBlendDrawSource source;
        std::vector<firedodo_native::GrassVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::size_t texture=0;
    };
    const Id mFrame=static_cast<Id>(LLFrameTimer::getFrameCount());
    firedodo_native::GrassFrameView mView;
    firedodo_native::TerrainLightingParameters mLighting;
    firedodo_native::AlphaBlendAtmosphereParameters mAtmosphere;
    std::uint32_t mAtmosphereFields=0;
    std::vector<OwnedDraw> mOwned;
    std::vector<std::uint32_t> mTextureNames;
    std::vector<firedodo_native::SkyTextureSnapshot> mTextures;
    std::vector<std::array<GLint,4>> mSwizzles;
    firedodo_native::GrassCheck mCheck=firedodo_native::GrassCheck::Ready;
    const char* mStage="viewport";
    std::string mDiagnostic;
    std::size_t mRendered=0,mExcluded=0,mSourceDraw=0,mHair=0,mLashes=0,mSkirt=0,mDepthOnly=0,mRgbOnly=0;
    std::size_t mOwnedVertices=0,mOwnedIndices=0;
    std::uint64_t mTextureBytes=0;
    bool captureTexture(std::uint32_t name,std::uint32_t sampler,std::size_t& index)
    {
        using namespace firedodo_native;
        if(!name) { mStage="missing-effective-texture"; mCheck=GrassCheck::Missing; return false; }
        if(sampler) { mStage="sampler-object"; mCheck=GrassCheck::Unsupported; return false; }
        for(index=0;index<mTextureNames.size();++index) if(mTextureNames[index]==name) return true;
        if(mTextures.size()>=AlphaBlendSnapshot::maxTextures)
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
            AlphaBlendSnapshot::maxTextureBytes-mTextureBytes);
        if(result!=SkyTextureCheck::Ready)
            { mCheck=result==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported; return false; }
        for(const auto& mip:image.mips) mTextureBytes+=mip.bytes.size();
        mTextureNames.push_back(name); mTextures.push_back(std::move(image)); mSwizzles.push_back(swizzle);
        return true;
    }

public:
    void begin() {
        GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
        if(viewport[0]!=0 || viewport[1]!=0 || viewport[2]<=0 || viewport[3]<=0 ||
           viewport[2]>4096 || viewport[3]>4096) { mCheck=firedodo_native::GrassCheck::InvalidData; return; }
        mView.width=static_cast<std::uint32_t>(viewport[2]); mView.height=static_cast<std::uint32_t>(viewport[3]);
        mStage="scene-lighting";
        if(!FiredodoRenderBridge::getInstance().captureNativeLightingParameters(mLighting))
            mCheck=firedodo_native::GrassCheck::InvalidData;
    }
    void afterDraw(LLViewerJointMesh& joint,LLFace& face,bool dummy,
        U32 first,U32 last,U32 drawCount,U32 drawOffset)
    {
        using namespace firedodo_native;
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        if(!drawCount || shader!=&gDeferredAvatarAlphaProgram) return;
        auto* mesh=joint.getMesh(); auto* avatar=mesh?dynamic_cast<LLVOAvatar*>(mesh->getAvatar()):nullptr;
        if(!firedodoAvatarMainView() || dummy || (avatar && (avatar->mIsDummy || avatar->isUIAvatar() ||
           avatar->isControlAvatar() || avatar->isImpostor()))) { ++mExcluded; return; }
        if(avatar) FiredodoRenderBridge::getInstance().observeNativeImpostorWorldAvatarCandidate(
            avatar->getID(),avatar,3);
        ++mRendered; mSourceDraw=mRendered-1;
        if(mCheck!=GrassCheck::Ready) return;
        try {
            mStage="world-cpu-sky-after-draw";
            if(!FiredodoRenderBridge::getInstance().captureNativeWorldCpuSkyBinding(mFrame,*shader,mDiagnostic))
                { mCheck=GrassCheck::Unsupported;return; }
            mStage="shader-source";
            const auto kind=joint.getMeshID();
            if(!mesh || !avatar || avatar->isDead() || !mesh->hasWeights() ||
               (kind!=LLAvatarAppearanceDefines::MESH_ID_HAIR && kind!=LLAvatarAppearanceDefines::MESH_ID_EYELASH &&
                kind!=LLAvatarAppearanceDefines::MESH_ID_SKIRT) || shader->mShaderLevel<3 ||
               !shader->mFeatures.hasReflectionProbes || gPipeline.mHeroProbeManager.isMirrorPass() ||
               gPipeline.mHeroProbeManager.isRenderingPlanarMirror()) {
                mDiagnostic="unsupported-transparent-system-avatar-source-or-permutation"; mCheck=GrassCheck::Unsupported; return;
            }
            mHair+=kind==LLAvatarAppearanceDefines::MESH_ID_HAIR;
            mLashes+=kind==LLAvatarAppearanceDefines::MESH_ID_EYELASH;
            mSkirt+=kind==LLAvatarAppearanceDefines::MESH_ID_SKIRT;
            mStage="raster-boundary";
            double depthRange[2]={}; glGetDoublev(GL_DEPTH_RANGE,depthRange);
            GLint origin=0x8ca1,depthMode=0x935e;
            if(glClipControl) { glGetIntegerv(0x935c,&origin); glGetIntegerv(0x935d,&depthMode); }
            bool clipped=false;
            if(glIsEnabledi(GL_SCISSOR_TEST,0)) {
                GLint box[4]={}; glGetIntegerv(GL_SCISSOR_BOX,box);
                clipped=box[0]>0 || box[1]>0 || box[2]<0 || box[3]<0 ||
                    std::int64_t(box[0])+box[2]<mView.width || std::int64_t(box[1])+box[3]<mView.height;
            }
            bool userClip=false; for(unsigned plane=0;plane<8;++plane) userClip|=glIsEnabled(0x3000+plane)!=0;
            if(glGetError()!=GL_NO_ERROR || depthRange[0]!=0 || depthRange[1]!=1 || origin!=0x8ca1 ||
               depthMode!=0x935e || clipped || userClip || glIsEnabled(0x864f) ||
               glIsEnabled(0x8c89) || glIsEnabled(GL_POLYGON_OFFSET_FILL)) {
                mDiagnostic="unsupported-avatar-alpha-clip-depth-scissor"; mCheck=GrassCheck::Unsupported; return;
            }
            auto* buffer=face.getVertexBuffer();
            if(!buffer || last<first) { mStage="source-buffer"; mCheck=GrassCheck::Missing; return; }
            const U32 count=last-first+1;
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first || drawOffset>buffer->getNumIndices() ||
               drawCount>buffer->getNumIndices()-drawOffset || drawCount%3) { mCheck=GrassCheck::InvalidData; return; }
            if(mOwned.size()>=AlphaBlendSnapshot::maxDraws || count>AlphaBlendSnapshot::maxVertices ||
               drawCount>AlphaBlendSnapshot::maxIndices-mOwnedIndices) { mCheck=GrassCheck::Limit; return; }
            struct StateApi
            {
                decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
                decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
                decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
                decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
                decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
                decltype(::glGetVertexAttribiv) glGetVertexAttribiv=::glGetVertexAttribiv;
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
            GrassDrawMatrices matrices; AlphaBlendDrawState state; std::array<float,16> animation{};
            std::vector<std::uint32_t> names,samplers;
            mStage="effective-forward-state";
            if(!captureAvatarAlphaBlendDrawState(api,shader->mProgramObject,state,matrices,animation,names,samplers,mDiagnostic) ||
               !captureAlphaBlendAtmosphere(api,shader->mProgramObject,mAtmosphere,mAtmosphereFields,mDiagnostic)) {
                mCheck=GrassCheck::Unsupported; return;
            }
            mDepthOnly+=state.colorWriteMask==0; mRgbOnly+=state.colorWriteMask==7;
            mStage="owned-cpu-streams";
            auto* data=buffer->getMappedData(); auto* indexData=buffer->getMappedIndices();
            const auto stream=[&](LLVertexBuffer::AttributeType type)->U8* {
                if(!data || !buffer->hasDataType(type)) return nullptr;
                const auto stride=LLVertexBuffer::sTypeSize[type];
                const auto offset=std::uint64_t(buffer->getOffset(type))+std::uint64_t(first)*stride;
                if(offset+std::uint64_t(count)*stride>buffer->getSize()) return nullptr;
                return data+offset;
            };
            auto* pos=stream(LLVertexBuffer::TYPE_VERTEX); auto* norm=stream(LLVertexBuffer::TYPE_NORMAL);
            auto* tex=stream(LLVertexBuffer::TYPE_TEXCOORD0); auto* weights=stream(LLVertexBuffer::TYPE_WEIGHT);
            if(!pos || !norm || !tex || !weights || !indexData ||
               (std::uint64_t(drawOffset)+drawCount)*sizeof(U16)>buffer->getIndicesSize()) { mCheck=GrassCheck::Missing; return; }
            LLStrider<LLVector4a> position,normal; LLStrider<LLVector2> uv; LLStrider<F32> weight; LLStrider<U16> element;
            position=reinterpret_cast<LLVector4a*>(pos); position.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]);
            normal=reinterpret_cast<LLVector4a*>(norm); normal.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_NORMAL]);
            uv=reinterpret_cast<LLVector2*>(tex); uv.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0]);
            weight=reinterpret_cast<F32*>(weights); weight.setStride(LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT]);
            element=reinterpret_cast<U16*>(indexData)+drawOffset; element.setStride(0);
            std::vector<AvatarVertex> used(count); std::vector<std::uint32_t> indices(drawCount);
            for(U32 at=0;at<count;++at) {
                std::copy_n(position[at].getF32ptr(),3,used[at].position.begin());
                std::copy_n(normal[at].getF32ptr(),3,used[at].normal.begin());
                used[at].uv={{uv[at].mV[0],uv[at].mV[1]}}; used[at].weight=weight[at];
            }
            for(U32 at=0;at<drawCount;++at) {
                if(element[at]<first || element[at]>last) { mCheck=GrassCheck::InvalidData; return; }
                indices[at]=element[at]-first;
            }
            mStage="first-reference-compaction"; mCheck=compactAvatarIndexedVertices(used,indices);
            if(mCheck!=GrassCheck::Ready) return;
            if(used.size()>AlphaBlendSnapshot::maxVertices-mOwnedVertices) { mCheck=GrassCheck::Limit; return; }
            AvatarDrawMatrices pose; pose.body=true; pose.palette=state.avatarSkin.palette; pose.modelViewProjection=matrices.modelViewProjection;
            OwnedDraw output; output.source.state=state; output.source.geometry.textureMatrix=animation;
            output.source.geometry.alphaCutoff=state.minimumAlpha;
            for(std::size_t at=0;at<used.size();++at) {
                const auto& vertex=used[at]; auto checked=vertex.normal;
                const auto finite=[](const auto& values) { return std::all_of(values.begin(),values.end(),[](float value){return std::isfinite(value);}); };
                if(!finite(vertex.position) || !finite(vertex.uv) || !normalizeAvatarVector(checked) ||
                   !validAvatarWeight(vertex.weight) || !validAvatarTransformedVertex(vertex,pose)) {
                    mDiagnostic="undefined-avatar-alpha-source vertex="+std::to_string(at)+" weight="+std::to_string(vertex.weight);
                    mCheck=GrassCheck::InvalidData; return;
                }
                GrassVertex target; target.position=vertex.position; target.normal=vertex.normal; target.uv=vertex.uv;
                target.weights[0]=vertex.weight; target.color={{255,255,255,255}}; output.vertices.push_back(target);
            }
            mStage="material-asset";
            if(names.size()!=1 || samplers.size()!=1 || !captureTexture(names[0],samplers[0],output.texture)) {
                if(mCheck==GrassCheck::Ready) mCheck=GrassCheck::Unsupported; return;
            }
            for(unsigned channel=0;channel<4;++channel) output.source.state.textureSwizzle[channel]=static_cast<std::uint32_t>(mSwizzles[output.texture][channel]);
            output.indices=std::move(indices);
            output.source.geometry.resource=static_cast<Id>(reinterpret_cast<std::uintptr_t>(buffer));
            output.source.geometry.revision=(static_cast<Id>(buffer->getTypeMask())<<32) ^
                (static_cast<Id>(buffer->getNumVerts())<<16) ^ buffer->getNumIndices();
            if(!output.source.geometry.revision) output.source.geometry.revision=1;
            mOwnedVertices+=output.vertices.size(); mOwnedIndices+=output.indices.size();
            mOwned.push_back(std::move(output)); mView.matrices.push_back(matrices);
            FiredodoRenderBridge::getInstance().observeNativeImpostorGeometryOwnedDraw(avatar->getID(),avatar,3u);
        } catch(const std::exception& error) { mDiagnostic=error.what(); mCheck=GrassCheck::Limit; }
          catch(...) { mDiagnostic="capture-exception"; mCheck=GrassCheck::Limit; }
    }
    void finish() {
        using namespace firedodo_native;
        auto& bridge=FiredodoRenderBridge::getInstance(); bool staged=false;
        if(!mRendered) { LL_INFOS("Firedodo") << "NativeAvatarAlphaCapture EMPTY frame=" << mFrame << " excludedDraws=" << mExcluded << LL_ENDL; return; }
        if(mCheck==GrassCheck::Ready) try {
            mStage="owned-snapshot"; std::vector<AlphaBlendDrawSource> sources;
            for(auto& draw:mOwned) {
                draw.source.geometry.vertices=draw.vertices.data(); draw.source.geometry.vertexCount=draw.vertices.size();
                draw.source.geometry.indices=draw.indices.data(); draw.source.geometry.indexCount=draw.indices.size();
                draw.source.geometry.texture=&mTextures[draw.texture]; sources.push_back(draw.source);
            }
            static Id epoch=0; AlphaBlendSnapshot snapshot; GrassCaptureDiagnostic details;
            mCheck=snapshot.capture({mFrame,++epoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(this)),mFrame},sources.data(),sources.size(),&details);
            if(mCheck!=GrassCheck::Ready && details.attribute) mDiagnostic=std::string(details.attribute)+" draw="+std::to_string(details.sourceDraw);
            if(mCheck==GrassCheck::Ready) {
                mStage="native-stage"; staged=bridge.stageNativeAvatarAlphaDiagnostic(snapshot,mView,&mLighting,&mAtmosphere,mHair,mLashes,mSkirt);
                if(!staged) mCheck=GrassCheck::Unsupported;
            }
        } catch(const std::exception& error) { mDiagnostic=error.what(); mCheck=GrassCheck::Limit; }
          catch(...) { mDiagnostic="snapshot-exception"; mCheck=GrassCheck::Limit; }
        LL_INFOS("Firedodo") << "NativeAvatarAlphaCapture " << (mCheck==GrassCheck::Ready?"PASS":"FAIL")
            << " frame=" << mFrame << " stage=" << mStage << " check=" << static_cast<unsigned>(mCheck)
            << " sourceDraw=" << mSourceDraw << " renderedDraws=" << mRendered << " ownedDraws=" << mOwned.size()
            << " hairDraws=" << mHair << " lashDraws=" << mLashes << " skirtDraws=" << mSkirt
            << " depthOnlyDraws=" << mDepthOnly << " rgbOnlyDraws=" << mRgbOnly
            << " vertices=" << mOwnedVertices << " indices=" << mOwnedIndices << " textures=" << mTextures.size()
            << " textureBytes=" << mTextureBytes << " recovery=0 staged=" << staged
            << " path=owned-source-draws,scalar45-gpu,no-cloth-or-tint,no-water-clip,source-order " << mDiagnostic << LL_ENDL;
        if(mCheck!=GrassCheck::Ready) bridge.cancelNativeTerrainSkyPresentation("native-avatar-alpha-failed");
    }
};
inline thread_local std::unique_ptr<FiredodoAvatarAlphaCapture> firedodoActiveAvatarAlphaCapture;
inline void firedodoBeginAvatarAlphaCapture(bool eligible) {
    auto& bridge=FiredodoRenderBridge::getInstance();
    if(!eligible || !firedodoAvatarMainView() || !bridge.nativeTerrainSkyPresentationIncludesAvatarAlpha()) return;
    if(firedodoActiveAvatarAlphaCapture) { firedodoActiveAvatarAlphaCapture.reset(); bridge.cancelNativeTerrainSkyPresentation("stale-avatar-alpha-capture"); return; }
    firedodoActiveAvatarAlphaCapture=std::make_unique<FiredodoAvatarAlphaCapture>(); firedodoActiveAvatarAlphaCapture->begin();
    bridge.observeNativeImpostorWorldExclusionCollector(1,true);
}
inline void firedodoEndAvatarAlphaCapture(bool eligible) {
    if(!eligible || !firedodoAvatarMainView() || !firedodoActiveAvatarAlphaCapture) return;
    auto completed=std::move(firedodoActiveAvatarAlphaCapture); completed->finish();
    auto& bridge=FiredodoRenderBridge::getInstance();
    bridge.observeNativeImpostorWorldExclusionCollector(1,false,bridge.nativeTerrainSkyPresentationIncludesAvatarAlpha());
}
inline void firedodoCaptureAvatarAlphaAfterDraw(LLViewerJointMesh& joint,LLFace& face,bool dummy,U32 first,U32 last,U32 count,U32 offset) {
    if(firedodoActiveAvatarAlphaCapture) firedodoActiveAvatarAlphaCapture->afterDraw(joint,face,dummy,first,last,count,offset);
}
