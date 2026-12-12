#pragma once

#include "firedodo_impostor_main_capture.h"
#include "firedodo_impostor_generation_capture.h"
#include "firedodo_gl_impostor_main_capture.h"
#include "firedodo_gl_impostor_material_capture.h"
#include "firedodo_native_impostor_cache_policy.h"
#include "firedodo_render_bridge.h"
#include "llframetimer.h"
#include "llagent.h"
#include "llglslshader.h"
#include "llvoavatar.h"
#include "llviewercamera.h"
#include "llviewershadermgr.h"
#include "pipeline.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <string>

extern bool gCubeSnapshot;
extern bool gUseWireframe;

namespace firedodo_impostor_main_viewer_detail
{
struct StateApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
    decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
    decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
    decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
    decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
    decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
    decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
    decltype(::glGetBooleani_v) glGetBooleani_v=::glGetBooleani_v;
    decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
    decltype(::glIsEnabledi) glIsEnabledi=::glIsEnabledi;
    decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
    decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
    decltype(&::glGetError) glGetError=&::glGetError;
};
inline bool mainScope()
{
    return LLPipeline::sRenderDeferred && !LLPipeline::sShadowRender && !LLPipeline::sImpostorRender &&
        !LLPipeline::sReflectionRender && !LLPipeline::sRenderingHUDs && !gCubeSnapshot &&
        LLViewerCamera::sCurCameraID==LLViewerCamera::CAMERA_WORLD &&
        !gPipeline.mHeroProbeManager.isMirrorPass() && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
}
}

// Observe immediately after the executed LLVOAvatar source draw's end/flush,
// before its program or pose is changed. `vertices` are the very six values
// emitted by that draw, not a second camera-derived billboard calculation.
// This optional observer never reads GL atlas pixels and cannot unwind the
// normal source renderer on a missing native image or a query/allocation error.
inline void firedodoCaptureMainImpostorAfterDraw(LLVOAvatar* avatar,
    const std::array<firedodo_native::ImpostorBillboardVertex,6>& vertices) noexcept
{
    using namespace firedodo_native;
    ImpostorMainCapture* capture=nullptr;
    try {
        if(!firedodo_impostor_main_viewer_detail::mainScope()) return;
        auto* bridge=FiredodoRenderBridge::getExistingInstance();
        if(!bridge || !(capture=bridge->nativeImpostorMainCaptureContext())) return;
        const Id serial=capture->observe();
        if(!serial) return;
        const auto reject=[&](const char* reason,bool missing=false) { capture->reject(serial,reason,missing); };
        if(capture->frame()!=static_cast<Id>(LLFrameTimer::getFrameCount())) { reject("impostor-main-frame-changed"); return; }
        if(!avatar || avatar->isDead() || avatar->mIsDummy || avatar->isUIAvatar() || avatar->isControlAvatar() ||
           !avatar->isBuilt() || !avatar->isFullyLoaded() ||
           (!avatar->isImpostor() && !bridge->nativeImpostorSelfSceneOverride(avatar->getID(),avatar)) ||
           avatar->isVisuallyMuted() || avatar->isTooComplex() || avatar->isRlvSilhouette() ||
           avatar->getOverallAppearance()!=LLVOAvatar::AOA_NORMAL || gUseWireframe ||
           gPipeline.hasRenderDebugMask(LLPipeline::RENDER_DEBUG_IMPOSTORS)) {
            reject("unsupported-impostor-main-avatar-or-debug-route"); return;
        }
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        if(shader!=&gDeferredImpostorProgram || !shader->mProgramObject) { reject("impostor-main-not-stock-deferred-program"); return; }
        const auto planes=avatar->mImpostor.getNumTextures();
        if(!avatar->mImpostor.isComplete() || (planes!=3 && planes!=4)) { reject("impostor-main-incomplete-source-cache"); return; }
        ImpostorBillboardDraw draw;
        draw.vertices=vertices;
        firedodo_impostor_main_viewer_detail::StateApi api; std::string diagnostic;
        const std::array<std::uint32_t,3> textures{{avatar->mImpostor.getTexture(0),
            avatar->mImpostor.getTexture(1),avatar->mImpostor.getTexture(2)}};
        if(!captureImpostorMainDrawState(api,shader->mProgramObject,textures,capture->width(),capture->height(),
            draw,diagnostic,glClipControl!=nullptr)) { reject(diagnostic.c_str()); return; }
        // Admit the executed state before asking for any regeneration. A
        // missing native lease must not warm an unsupported draw or bad pose.
        for(const auto& vertex:vertices) {
            for(float value:vertex.position) if(!std::isfinite(value)) { reject("impostor-main-observed-position-nonfinite"); return; }
            for(float value:vertex.uv) if(!std::isfinite(value)) { reject("impostor-main-observed-uv-nonfinite"); return; }
            const std::array<float,4> position{{vertex.position[0],vertex.position[1],vertex.position[2],1}};
            const std::array<float,4> uv{{vertex.uv[0],vertex.uv[1],0,1}};
            for(unsigned row=0;row<4;++row) {
                float clip=0,texcoord=0;
                for(unsigned lane=0;lane<4;++lane) {
                    clip+=draw.modelViewProjection[row*4+lane]*position[lane];
                    texcoord+=draw.textureMatrix[row*4+lane]*uv[lane];
                }
                if(!std::isfinite(clip) || !std::isfinite(texcoord)) { reject("impostor-main-observed-transformed-coordinate-nonfinite"); return; }
            }
        }
        // An explicit depth request or admitted per-face planar prim must
        // regenerate from this executed target before acquiring a cached
        // image. Both profiles retain their bounded fresh-source handshake.
        const bool freshDepth=bridge->nativeImpostorWorldDepthSceneWantsTarget();
        bool freshPlanarPrim=bridge->nativeImpostorWorldPlanarPrimSceneWantsTarget(avatar->getID(),avatar);
        if(freshPlanarPrim && !freshDepth) {
            NativeImpostorAtlasImage current;
            // A current continuous Mesh lease already owns the source faces.
            // The old explicit per-face prim handshake belongs to Legacy.
            if(bridge->acquireNativeImpostor(avatar->getID(),avatar,current) &&
               (current.isMeshSource() || current.preservesPbrMaterials()))
                freshPlanarPrim=false;
        }
        if(!avatar->isSelf() && avatar->isImpostor() && (freshDepth || freshPlanarPrim)) {
            if(bridge->requestNativeImpostorWorldPreparation(avatar->getID(),avatar))
                capture->deferSource(serial);
            else reject(freshPlanarPrim?"impostor-world-planar-prim-source-preparation-rejected":"impostor-world-depth-source-preparation-rejected");
            return;
        }
        ImpostorIdentity expected; ImpostorCacheReuseStamp stamp;
        const bool hasTicket=bridge->nativeImpostorTicket(avatar->getID(),avatar,expected,stamp);
        if(hasTicket && expected.backend!=capture->backend()) {
            reject("impostor-main-native-cache-missing-or-not-retired",true); return;
        }
        if(!hasTicket || !bridge->acquireNativeImpostor(avatar->getID(),avatar,draw.image)) {
            if(!avatar->isSelf() && avatar->isImpostor() &&
               bridge->requestNativeImpostorWorldPreparation(avatar->getID(),avatar)) {
                capture->deferSource(serial); return;
            }
            reject("impostor-main-native-cache-missing-or-not-retired",true); return;
        }
        const auto extent=draw.image.extent();
        if(draw.image.preservesPbrMaterials() && (planes!=4 ||
           !captureImpostorMainMaterialState(api,shader->mProgramObject,avatar->mImpostor.getTexture(3),diagnostic))) {
            reject(diagnostic.empty()?"impostor-main-four-material-plane-contract":diagnostic.c_str());return;
        }
        if(extent.width!=avatar->mImpostor.getWidth() || extent.height!=avatar->mImpostor.getHeight()) {
            reject("impostor-main-native-source-extent-mismatch",true); return;
        }
        draw.identity=expected;
        if(bridge->nativeImpostorSelfSceneDepthOverride(avatar->getID(),avatar) ||
           bridge->nativeImpostorWorldSceneDepthOverride(avatar->getID(),avatar)) {
            std::array<float,16> projectionGL{},viewGL{};
            std::memcpy(projectionGL.data(),&gGL.getProjectionMatrix()[0][0],sizeof(projectionGL));
            std::memcpy(viewGL.data(),&gGL.getModelviewMatrix()[0][0],sizeof(viewGL));
            const auto coordinateOrigin=gAgent.getPosGlobalFromAgent(LLVector3::zero);
            const auto anchor=avatar->getRenderPosition();
            if(!makeImpostorDepthCameraFromOpenGL(capture->frame(),{capture->width(),capture->height()},
                projectionGL,viewGL,{{coordinateOrigin.mdV[0],coordinateOrigin.mdV[1],coordinateOrigin.mdV[2]}},
                {{anchor.mV[0],anchor.mV[1],anchor.mV[2]}},draw.depthCamera,&draw.modelViewProjection)) {
                reject("impostor-main-installed-depth-camera-does-not-match-linked-mvp"); return;
            }
            // Verify this actual draw's animated bounds center separately from
            // the physical root shared with the source camera. These are the
            // emitted corners, preserving the source's unnormalized quad axes.
            const auto quadCenter=anchor+avatar->getImpostorOffset();
            if(!impostorDepthQuadCenterMatchesCorners(draw.depthCamera,
                {{quadCenter.mV[0],quadCenter.mV[1],quadCenter.mV[2]}},vertices[0].position,vertices[2].position)) {
                reject("impostor-main-depth-current-center-does-not-match-emitted-quad"); return;
            }
        }
        ImpostorIdentity current; ImpostorCacheReuseStamp currentStamp;
        if(!bridge->nativeImpostorTicket(avatar->getID(),avatar,current,currentStamp) ||
           !sameImpostorBillboardIdentity(current,expected) || currentStamp!=stamp ||
           capture->frame()!=static_cast<Id>(LLFrameTimer::getFrameCount())) {
            reject("impostor-main-native-ticket-changed",true); return;
        }
        const bool appended=capture->append(serial,reinterpret_cast<std::uintptr_t>(avatar),expected,draw);
        if(!appended && capture->diagnostic()=="impostor-depth-coordinate-origin-or-anchor-changed") {
            const auto& sourceCamera=draw.image.depthCamera();
            const auto& mainCamera=draw.depthCamera;
            // Observe the rejected immutable metadata only. Keep the exact
            // guard, actual draw packet and all GL state unchanged.
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorDepthAnchorMismatch sourceFrame=" << sourceCamera.frame
                << " mainFrame=" << mainCamera.frame
                << " originEqual=" << (sourceCamera.coordinateOrigin==mainCamera.coordinateOrigin)
                << " anchorEqual=" << (sourceCamera.anchor==mainCamera.anchor)
                << std::defaultfloat << std::setprecision(std::numeric_limits<double>::max_digits10)
                << " sourceOrigin=" << sourceCamera.coordinateOrigin[0] << ',' << sourceCamera.coordinateOrigin[1] << ',' << sourceCamera.coordinateOrigin[2]
                << " mainOrigin=" << mainCamera.coordinateOrigin[0] << ',' << mainCamera.coordinateOrigin[1] << ',' << mainCamera.coordinateOrigin[2]
                << " sourceAnchor=" << sourceCamera.anchor[0] << ',' << sourceCamera.anchor[1] << ',' << sourceCamera.anchor[2]
                << " mainAnchor=" << mainCamera.anchor[0] << ',' << mainCamera.anchor[1] << ',' << mainCamera.anchor[2]
                << " guardUnchanged=1 GLStateChanged=0" << LL_ENDL;
        }
        if(appended && draw.image.simpleAttachmentMeshRootCount())
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMainMesh PASS frame=" << capture->frame()
                << " sourceFrame=" << draw.image.sourceFrame() << " generation=" << expected.generation
                << " meshRoots=" << draw.image.simpleAttachmentMeshRootCount()
                << " meshDraws=" << draw.image.simpleAttachmentMeshDrawCount()
                << " meshVertices=" << draw.image.simpleAttachmentMeshVertexCount()
                << " meshIndices=" << draw.image.simpleAttachmentMeshIndexCount()
                << " preserveDepth=" << draw.depthCamera.enabled << " GLAtlasUploads=0" << LL_ENDL;
        if(appended && draw.image.isMeshSource())
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMainMeshSource PASS frame=" << capture->frame()
                << " sourceFrame=" << draw.image.sourceFrame() << " generation=" << expected.generation
                << " extent=" << extent.width << 'x' << extent.height
                << " physical=" << draw.image.meshSourceCensus().physicalDraws
                << " nativeRuns=" << draw.image.meshSourceCensus().nativeRuns
                << " crossNodePhysical=" << draw.image.meshSourceCensus().crossNodePhysicalDraws
                << " nodeMemberships=" << draw.image.meshSourceCensus().physicalNodeMemberships
                << " geometryMetadata=" << bool(draw.image.geometry())
                << " preserveDepth=" << draw.depthCamera.enabled << " GLAtlasUploads=0" << LL_ENDL;
        if(appended && draw.image.preservesPbrMaterials())
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMainMaterialSource PASS frame=" << capture->frame()
                << " sourceFrame=" << draw.image.sourceFrame() << " generation=" << expected.generation
                << " materialPlanes=" << draw.image.materialPlaneCount()
                << " geometryMetadata=" << bool(draw.image.geometry())
                << " preserveDepth=" << draw.depthCamera.enabled << " GLAtlasUploads=0" << LL_ENDL;
    }
    catch(...) { if(capture) capture->cancel("impostor-main-viewer-observer-exception"); }
}
