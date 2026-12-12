#pragma once

#include "firedodo_impostor_generation_capture.h"
#include "firedodo_gl_avatar_capture.h"
#include "firedodo_gl_avatar_alpha_capture.h"
#include "firedodo_impostor_material_witness.h"
#include "firedodo_gl_impostor_material_observation.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_gl_impostor_sampler_capture.h"
#include "firedodo_render_bridge.h"
#include "llface.h"
#include "llagent.h"
#include "llframetimer.h"
#include "llglslshader.h"
#include "llviewerjointmesh.h"
#include "llviewershadermgr.h"
#include "llvoavatar.h"
#include "llviewerjointattachment.h"
#include "pipeline.h"
#include "firedodo_impostor_simple_attachment_capture.h"
#include "firedodo_impostor_indexed_attachment_viewer_stream.h"
#include "firedodo_impostor_source_attachment_scope.h"
#include "firedodo_impostor_mesh_attachment_proof.h"
#include "firedodo_impostor_mesh_viewer_capture.h"
#include "firedodo_impostor_material_attachment_proof.h"
#include "firedodo_impostor_material_viewer_capture.h"
#include "firedodo_impostor_material_legacy_viewer_capture.h"
#include "firedodo_impostor_material_fullbright_post_viewer_capture.h"
#include "firedodo_impostor_material_alpha_post_viewer_capture.h"
#include "firedodo_impostor_material_lit_alpha_post_viewer_capture.h"
#include "lldrawpoolalpha.h"
#include "lldrawpoolwater.h"
#include "llenvironment.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <memory>
#include <limits>
#include <string>
#include <vector>

extern bool gCubeSnapshot;
extern bool gUseWireframe;

namespace firedodo_impostor_viewer_detail
{
using namespace firedodo_native;
using Pass=ImpostorGenerationCapturePass;

struct StateApi
{
    decltype(::glGetUniformLocation) glGetUniformLocation=::glGetUniformLocation;
    decltype(::glGetUniformfv) glGetUniformfv=::glGetUniformfv;
    decltype(::glGetUniformiv) glGetUniformiv=::glGetUniformiv;
    decltype(::glGetProgramiv) glGetProgramiv=::glGetProgramiv;
    decltype(::glGetActiveUniform) glGetActiveUniform=::glGetActiveUniform;
    decltype(::glGetAttribLocation) glGetAttribLocation=::glGetAttribLocation;
    decltype(::glGetVertexAttribiv) glGetVertexAttribiv=::glGetVertexAttribiv;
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
};
struct TextureApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
    decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
    decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
    decltype(::glGetSamplerParameteriv) glGetSamplerParameteriv=::glGetSamplerParameteriv;
    decltype(::glGetSamplerParameterfv) glGetSamplerParameterfv=::glGetSamplerParameterfv;
    decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
    decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
    decltype(&::glGetError) glGetError=&::glGetError;
};

// A separate generation-only observer. The expected pointer is a borrowed
// lifetime observation, never a native ID. Raw per-draw source arrays/images
// live only until the portable collector has copied them immediately.
class Attempt
{
    LLVOAvatar* mAvatar=nullptr;
    ImpostorGenerationCapture& mCollector;
    ImpostorIdentity mIdentity;
    ImpostorCacheStamp mStamp;
    Id mFrame=0,mPhysical=0;
    std::uintptr_t mCookie=0;
    Extent mExtent;
    ImpostorDepthCamera mDepthCamera;
    int mFramebuffer=0;
    unsigned mSourceColorPlanes=0;
    Pass mPass=Pass::DeferredRigid;
    std::size_t mPassDraws=0,mOwned=0,mMissing=0,mMaskedTransparent=0;
    bool mPassOpen=false,mFailed=false,mSunShadow=false,mContactShadow=false,mIndexedSource=false;
    ImpostorGenerationCensus mCensus;
    AlphaBlendAtmosphereParameters mAtmosphere;
    std::uint32_t mAtmosphereFields=0;
    std::string mDiagnostic;
    SimpleAttachmentSetProof mSimpleAttachment;
    std::vector<LLDrawInfo*> mSimpleSeen;
    MeshAttachmentSetProof mMeshAttachment;
    ImpostorMeshSourceCapture mMeshCapture;
    LLCullResult* mSourceCull=nullptr;
    bool mMeshProfile=false;
    std::array<std::uint16_t,FiredodoImpostorMeshAttachmentSet::maxNodes> mMeshNodeIndices{};
    std::vector<LLDrawInfo*> mMeshSeen;
    MaterialAttachmentSetProof mMaterialAttachment;
    ImpostorMaterialSourceCapture mMaterialCapture;
    bool mMaterialProfile=false;
    std::array<std::uint16_t,FiredodoImpostorMaterialAttachmentSet::maxNodes> mMaterialNodeIndices{};
    std::vector<LLDrawInfo*> mMaterialSeen;
    std::array<std::vector<LLDrawInfo*>,2> mFullbrightSeen;
    std::array<std::array<std::vector<LLDrawInfo*>,2>,2> mAlphaSeen;
    struct AlphaGroupWitness {LLSpatialGroup* group=nullptr;LLSpatialBridge* bridge=nullptr;float minimumZ=0,maximumZ=0;};
    std::vector<AlphaGroupWitness> mAlphaGroupWitnesses;
    bool mAlphaEnvironmentFrozen=false,mAlphaUnderwater=false,mAlphaSkipScreenCopy=false;
    float mAlphaWaterHeight=0;
    unsigned mLegacyPass=0;

    bool alphaEnvironment() {
        if(!mMaterialProfile || !mMaterialAttachment.hasAlphaFamily() || !mMaterialAttachment.owner(*mAvatar) ||
           gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_ALPHA_PRE_WATER) || LLDrawPoolAlpha::sShowDebugAlpha || LLDrawPoolAlpha::sShowDebugAlphaRigged)
            return false;
        const float height=LLEnvironment::instance().getWaterHeight();const bool underwater=LLPipeline::sUnderWaterRender;
        const bool skip=LLDrawPoolWater::sSkipScreenCopy;
        if(!std::isfinite(height) || (mAlphaEnvironmentFrozen && (height!=mAlphaWaterHeight || underwater!=mAlphaUnderwater || skip!=mAlphaSkipScreenCopy)))return false;
        std::size_t ordinal=0;
        for(const auto& groups:mMaterialAttachment.alphaGroups)for(auto* group:groups) {
            if(!group || !group->getSpatialPartition())return false;
            auto* partition=group->getSpatialPartition();auto* bridge=partition->asBridge();
            const auto* extents=bridge?bridge->getSpatialExtents():group->getExtents();if(!extents)return false;
            const float minimum=extents[0].getF32ptr()[2],maximum=extents[1].getF32ptr()[2];
            if(!impostorAlphaPostGroupEligible(partition->mRenderByGroup,group->isDead(),underwater,minimum,maximum,height))return false;
            if(mAlphaEnvironmentFrozen) {
                if(ordinal>=mAlphaGroupWitnesses.size())return false;const auto& frozen=mAlphaGroupWitnesses[ordinal];
                if(frozen.group!=group || frozen.bridge!=bridge || frozen.minimumZ!=minimum || frozen.maximumZ!=maximum)return false;
            } else mAlphaGroupWitnesses.push_back({group,bridge,minimum,maximum});
            ++ordinal;
        }
        if(mAlphaEnvironmentFrozen && ordinal!=mAlphaGroupWitnesses.size())return false;
        mAlphaWaterHeight=height;mAlphaUnderwater=underwater;mAlphaSkipScreenCopy=skip;mAlphaEnvironmentFrozen=true;return true;
    }

    bool beginMeshSource() {
        const auto& set=mMeshAttachment.attachments;
        mMeshNodeIndices.fill(ImpostorMeshSourceNode::noParent);
        std::vector<ImpostorMeshSourceNode> nodes;nodes.reserve(set.nodeCount);
        // Preflight is UUID-canonical. The owned packet is parent-before-child.
        while(nodes.size()<set.nodeCount) {
            const auto before=nodes.size();
            for(std::size_t at=0;at<set.nodeCount;++at) {
                if(mMeshNodeIndices[at]!=ImpostorMeshSourceNode::noParent) continue;
                const auto& observed=set.nodes[at];
                std::uint16_t parent=ImpostorMeshSourceNode::noParent;
                if(observed.object!=observed.root) {
                    for(std::size_t prior=0;prior<set.nodeCount;++prior)
                        if(set.nodes[prior].object==observed.parent) parent=mMeshNodeIndices[prior];
                    if(parent==ImpostorMeshSourceNode::noParent) continue;
                }
                const auto index=static_cast<std::uint16_t>(nodes.size());
                nodes.push_back({Id(index)+1,mIdentity.generation,parent,0});mMeshNodeIndices[at]=index;
            }
            if(nodes.size()==before) return false;
        }
        return mMeshCapture.begin({mFrame,mCollector.sourceEpoch(),mIdentity.resource,mIdentity.generation},mDepthCamera,nodes);
    }
    void afterMeshDraw(LLDrawInfo& draw) {
        ++mPhysical;++mPassDraws;
        const auto* approved=mMeshAttachment.find(&draw);
        const bool mask=mPass==Pass::DeferredAlphaMask;
        if(mFailed || !mPassOpen || (!mask && mPass!=Pass::DeferredSimple) || !approved ||
           approved->alphaMask!=mask || !mMeshAttachment.matches(*approved) ||
           approved->node>=mMeshNodeIndices.size() ||
           mMeshNodeIndices[approved->node]==ImpostorMeshSourceNode::noParent ||
           std::find(mMeshSeen.begin(),mMeshSeen.end(),&draw)!=mMeshSeen.end() || !target() || !raster()) {
            rejectPhysical("mesh-source-physical-owner-target-or-repeat");return;
        }
        struct Budget {
            ImpostorGenerationCapture& collector;std::uint64_t material=0,source=0;
            bool reserveReadback(std::uint64_t imageBytes,std::uint64_t sourceBytes) {
                if(imageBytes>(std::numeric_limits<std::uint64_t>::max)()-material ||
                   sourceBytes>(std::numeric_limits<std::uint64_t>::max)()-source ||
                   !collector.reserveReadback(imageBytes,sourceBytes)) return false;
                material+=imageBytes;source+=sourceBytes;return true;
            }
        } budget{mCollector};
        std::vector<ImpostorMeshSourceFaceRange> ranges;ranges.reserve(approved->faces.size());
        for(const auto& part:approved->faces) {
            if(part.observation>=mMeshAttachment.attachments.faceCount || !part.vertices || !part.indices) {
                rejectPhysical("mesh-source-face-range-owner");return;
            }
            const auto& face=mMeshAttachment.attachments.faces[part.observation];
            if(face.node>=mMeshNodeIndices.size() || mMeshNodeIndices[face.node]==ImpostorMeshSourceNode::noParent ||
               std::uint64_t(part.first)+part.vertices-1>(std::numeric_limits<std::uint32_t>::max)()) {
                rejectPhysical("mesh-source-face-node-or-range");return;
            }
            ranges.push_back({mMeshNodeIndices[face.node],part.first,part.first+part.vertices-1,part.offset,part.indices});
        }
        const auto vertices=mMeshCapture.vertexCount(),indices=mMeshCapture.indexCount();
        if(!captureImpostorMeshViewerDraw(draw,mAvatar,approved->rigged,
            mask?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple,
            ranges,mMeshCapture.physicalDraws()+1,mMeshCapture,budget,mDiagnostic)) {
            rejectPhysical(mDiagnostic.empty()?"mesh-source-effective-draw-capture":mDiagnostic.c_str());return;
        }
        if(!mCollector.meshPhysicalDraw(mCookie,mPhysical,mMeshCapture.vertexCount()-vertices,
            mMeshCapture.indexCount()-indices,budget.material,budget.source) || !mMeshAttachment.matches(*approved) || !target()) {
            fail("mesh-source-charged-draw-or-current-ownership");return;
        }
        mMeshSeen.push_back(&draw);++mOwned;
    }
    bool beginMaterialSource() {
        const auto& set=mMaterialAttachment.attachments;
        mMaterialNodeIndices.fill(ImpostorMeshSourceNode::noParent);
        std::vector<ImpostorMeshSourceNode> nodes;nodes.reserve(set.nodeCount);
        while(nodes.size()<set.nodeCount) {
            const auto before=nodes.size();
            for(std::size_t at=0;at<set.nodeCount;++at) {
                if(mMaterialNodeIndices[at]!=ImpostorMeshSourceNode::noParent)continue;
                const auto& observed=set.nodes[at];std::uint16_t parent=ImpostorMeshSourceNode::noParent;
                if(observed.object!=observed.root) {
                    for(std::size_t prior=0;prior<set.nodeCount;++prior)
                        if(set.nodes[prior].object==observed.parent)parent=mMaterialNodeIndices[prior];
                    if(parent==ImpostorMeshSourceNode::noParent)continue;
                }
                const auto index=std::uint16_t(nodes.size());nodes.push_back({Id(index)+1,mIdentity.generation,parent,0});
                mMaterialNodeIndices[at]=index;
            }
            if(nodes.size()==before)return false;
        }
        return mMaterialCapture.begin({mFrame,mCollector.sourceEpoch(),mIdentity.resource,mIdentity.generation},mDepthCamera,nodes);
    }
    void afterMaterialDraw(LLDrawInfo& draw,bool pbr,unsigned legacyPass=24) {
        ++mPhysical;++mPassDraws;
        const auto* approved=mMaterialAttachment.find(&draw);
        const bool legacy=legacyPass<24;
        const bool masked=legacy?legacyPass%3==1:mPass==Pass::DeferredAlphaMask || mPass==Pass::DeferredPbrMask;
        const bool phase=legacy?(mPass==Pass::DeferredLegacyMaterial && legacyPass==mLegacyPass):pbr?(mPass==Pass::DeferredPbrOpaque || mPass==Pass::DeferredPbrMask):
            (mPass==Pass::DeferredSimple || mPass==Pass::DeferredAlphaMask);
        if(mFailed || !mPassOpen || !phase || !approved || approved->fullbright || approved->alphaBlend || approved->pbr!=pbr || approved->legacy!=legacy ||
           (legacy && approved->legacyPass!=legacyPass) || approved->alphaMask!=masked ||
           !mMaterialAttachment.matches(*approved) ||
           std::find(mMaterialSeen.begin(),mMaterialSeen.end(),&draw)!=mMaterialSeen.end() || !target() || !raster()) {
            rejectPhysical("material-source-physical-owner-target-or-repeat");return;
        }
        struct Budget {
            ImpostorGenerationCapture& collector;std::uint64_t material=0,source=0;
            bool reserveReadback(std::uint64_t images,std::uint64_t logical) {
                if(images>(std::numeric_limits<std::uint64_t>::max)()-material ||
                   logical>(std::numeric_limits<std::uint64_t>::max)()-source || !collector.reserveReadback(images,logical))return false;
                material+=images;source+=logical;return true;
            }
        } budget{mCollector};
        std::vector<ImpostorMeshSourceFaceRange> ranges;ranges.reserve(approved->faces.size());
        for(const auto& part:approved->faces) {
            if(part.observation>=mMaterialAttachment.attachments.faceCount || !part.vertices || !part.indices ||
               std::uint64_t(part.first)+part.vertices-1>(std::numeric_limits<std::uint32_t>::max)()) {
                rejectPhysical("material-source-face-range");return;
            }
            const auto& face=mMaterialAttachment.attachments.faces[part.observation];
            if(face.node>=mMaterialNodeIndices.size() || mMaterialNodeIndices[face.node]==ImpostorMeshSourceNode::noParent) {
                rejectPhysical("material-source-face-node");return;
            }
            ranges.push_back({mMaterialNodeIndices[face.node],part.first,part.first+part.vertices-1,part.offset,part.indices});
        }
        const auto vertices=mMaterialCapture.vertexCount(),indices=mMaterialCapture.indexCount();
        const bool captured=legacy?captureImpostorMaterialLegacyViewerDraw(draw,mAvatar,legacyPass,ranges,approved->roleImages,
            mMaterialCapture.legacyPhysicalDraws()+1,mMaterialCapture,budget,mDiagnostic):pbr?captureImpostorMaterialPbrViewerDraw(draw,mAvatar,approved->rigged,masked,ranges,
            approved->roleImages,mMaterialCapture.pbrPhysicalDraws(masked)+1,mMaterialCapture,budget,mDiagnostic):
            captureImpostorMeshViewerDraw(draw,mAvatar,approved->rigged,masked?ImpostorMeshSourceFamily::Mask:ImpostorMeshSourceFamily::Simple,
                ranges,mMaterialCapture.physicalDraws()+1,mMaterialCapture,budget,mDiagnostic);
        if(!captured){rejectPhysical(mDiagnostic.empty()?"material-source-effective-draw":mDiagnostic.c_str());return;}
        const bool charged=legacy?mCollector.materialLegacyPhysicalDraw(mCookie,mPhysical,mMaterialCapture.vertexCount()-vertices,
            mMaterialCapture.indexCount()-indices,budget.material,budget.source,legacyPass):
            mCollector.materialPhysicalDraw(mCookie,mPhysical,mMaterialCapture.vertexCount()-vertices,
                mMaterialCapture.indexCount()-indices,budget.material,budget.source);
        if(!charged || !mMaterialAttachment.matches(*approved) || !target()) {
            fail("material-source-charged-draw-or-current-ownership");return;
        }
        mMaterialSeen.push_back(&draw);++mOwned;
    }
    void afterFullbrightDraw(LLDrawInfo& draw) {
        ++mPhysical;++mPassDraws;
        const unsigned sweep=mLegacyPass/4,phase=mLegacyPass%4;const bool masked=phase>=2,rigged=phase%2;
        const auto* approved=mMaterialAttachment.find(&draw);
        if(mFailed || !mPassOpen || mPass!=Pass::FullbrightPost || sweep>=2 || !approved || !approved->fullbright ||
           approved->alphaMask!=masked || approved->rigged!=rigged || !mMaterialAttachment.matches(*approved) ||
           std::find(mFullbrightSeen[sweep].begin(),mFullbrightSeen[sweep].end(),&draw)!=mFullbrightSeen[sweep].end() || !target() || !raster()) {
            rejectPhysical("fullbright-post-physical-owner-target-or-repeat");return;
        }
        struct Budget {
            ImpostorGenerationCapture& collector;std::uint64_t material=0,source=0;
            bool reserveReadback(std::uint64_t images,std::uint64_t logical) {
                if(images>(std::numeric_limits<std::uint64_t>::max)()-material || logical>(std::numeric_limits<std::uint64_t>::max)()-source ||
                   !collector.reserveReadback(images,logical))return false;material+=images;source+=logical;return true;
            }
        } budget{mCollector};
        std::vector<ImpostorMeshSourceFaceRange> ranges;
        for(const auto& part:approved->faces) {
            if(part.observation>=mMaterialAttachment.attachments.faceCount || !part.vertices || !part.indices ||
               std::uint64_t(part.first)+part.vertices-1>(std::numeric_limits<std::uint32_t>::max)()) {
                rejectPhysical("fullbright-post-face-range");return;
            }
            const auto node=mMaterialAttachment.attachments.faces[part.observation].node;
            if(node>=mMaterialNodeIndices.size() || mMaterialNodeIndices[node]==ImpostorMeshSourceNode::noParent) {
                rejectPhysical("fullbright-post-face-node");return;
            }
            ranges.push_back({mMaterialNodeIndices[node],part.first,part.first+part.vertices-1,part.offset,part.indices});
        }
        const auto vertices=mMaterialCapture.vertexCount(),indices=mMaterialCapture.indexCount(),runs=mMaterialCapture.nativeRuns();
        if(!captureImpostorMaterialFullbrightViewerDraw(draw,mAvatar,masked,rigged,sweep,ranges,
            mMaterialCapture.fullbrightPhysicalDraws(sweep)+1,mMaterialCapture,budget,mDiagnostic)) {
            rejectPhysical(mDiagnostic.empty()?"fullbright-post-effective-draw":mDiagnostic.c_str());return;
        }
        if(!mCollector.materialFullbrightPhysicalDraw(mCookie,mPhysical,mMaterialCapture.vertexCount()-vertices,
            mMaterialCapture.indexCount()-indices,budget.material,budget.source,mMaterialCapture.nativeRuns()-runs,mMaterialAttachment.memberNodeCount(*approved)) ||
           !mMaterialAttachment.matches(*approved) || !target()) {fail("fullbright-post-charged-draw-or-current-ownership");return;}
        mFullbrightSeen[sweep].push_back(&draw);++mOwned;
    }
    void afterAlphaDraw(LLDrawInfo& draw,LLGLSLShader* shader) {
        ++mPhysical;++mPassDraws;const unsigned sweep=mLegacyPass/2,phase=mLegacyPass%2;const bool rigged=phase==0;
        const auto* approved=mMaterialAttachment.find(&draw);
        if(mFailed || !mPassOpen || mPass!=Pass::AlphaPost || sweep>=2 || !approved || !approved->alphaBlend || approved->rigged!=rigged ||
           !alphaEnvironment() || !mMaterialAttachment.matches(*approved) || mAlphaSeen[sweep][phase].size()>=mMaterialAttachment.alphaOrder[phase].size() ||
           mMaterialAttachment.alphaOrder[phase][mAlphaSeen[sweep][phase].size()]!=&draw || !target() || !raster()) {
            rejectPhysical("alpha-post-physical-owner-order-target-or-environment");return;
        }
        struct Budget {
            ImpostorGenerationCapture& collector;std::uint64_t material=0,source=0;
            bool reserveReadback(std::uint64_t images,std::uint64_t logical) {
                if(images>(std::numeric_limits<std::uint64_t>::max)()-material || logical>(std::numeric_limits<std::uint64_t>::max)()-source ||
                   !collector.reserveReadback(images,logical))return false;material+=images;source+=logical;return true;
            }
        } budget{mCollector};
        std::vector<ImpostorMeshSourceFaceRange> ranges;
        for(const auto& part:approved->faces) {
            if(part.observation>=mMaterialAttachment.attachments.faceCount || !part.vertices || !part.indices ||
               std::uint64_t(part.first)+part.vertices-1>(std::numeric_limits<std::uint32_t>::max)()) {rejectPhysical("alpha-post-face-range");return;}
            const auto node=mMaterialAttachment.attachments.faces[part.observation].node;
            if(node>=mMaterialNodeIndices.size() || mMaterialNodeIndices[node]==ImpostorMeshSourceNode::noParent) {rejectPhysical("alpha-post-face-node");return;}
            ranges.push_back({mMaterialNodeIndices[node],part.first,part.first+part.vertices-1,part.offset,part.indices});
        }
        const auto vertices=mMaterialCapture.vertexCount(),indices=mMaterialCapture.indexCount(),runs=mMaterialCapture.nativeRuns();
        const auto captureInputs=[&](LLGLSLShader& program,bool pbr,ImpostorMaterialAlphaLighting& inputs) {
            return FiredodoRenderBridge::getInstance().captureNativeImpostorMaterialAlphaInputs(mFrame,program,pbr,inputs,mDiagnostic,
                [&](std::uint64_t images,std::uint64_t logical){return budget.reserveReadback(images,logical);},mMaterialCapture.alphaLitInputs(sweep));
        };
        if(!captureImpostorMaterialLitAlphaViewerDraw(draw,mAvatar,shader,rigged,sweep,ranges,approved->roleImages,mMaterialCapture.alphaPhysicalDraws(sweep)+1,
            mMaterialCapture,budget,captureInputs,mDiagnostic)) {rejectPhysical(mDiagnostic.empty()?"alpha-post-effective-draw":mDiagnostic.c_str());return;}
        if(!mCollector.materialAlphaPhysicalDraw(mCookie,mPhysical,mMaterialCapture.vertexCount()-vertices,mMaterialCapture.indexCount()-indices,
            budget.material,budget.source,mMaterialCapture.nativeRuns()-runs,mMaterialAttachment.memberNodeCount(*approved),
            mMaterialCapture.alphaLitInputs(sweep)) ||
           !mMaterialAttachment.matches(*approved) || !target() || !alphaEnvironment()) {fail("alpha-post-charged-draw-or-current-ownership");return;}
        mAlphaSeen[sweep][phase].push_back(&draw);++mOwned;
    }
    // Diagnostic-only raw GL projection words, ordered exactly like the
    // admitted deferred avatar draws. Only explicit-self or pinned world-depth diagnostics.
    std::vector<std::array<float,16>> mVertexProjectionGL;
    bool mVertexWitnessAvailable=false;
    std::vector<ImpostorMaterialRasterObservation> mMaterialObservations;
    bool mMaterialWitnessAvailable=false;

    void fail(const char* reason) noexcept {
        if(!mFailed) {
            mFailed=true;
            if(mDiagnostic.empty()) { try { mDiagnostic=reason?reason:"viewer-generation-rejected"; } catch(...) {} }
        }
    }
    bool post() const { return mPass==Pass::Post0 || mPass==Pass::Post1; }
    static bool eye(S32 kind) {
        return kind==LLAvatarAppearanceDefines::MESH_ID_EYEBALL_LEFT || kind==LLAvatarAppearanceDefines::MESH_ID_EYEBALL_RIGHT;
    }
    static bool opaque(S32 kind) {
        return kind==LLAvatarAppearanceDefines::MESH_ID_HEAD || kind==LLAvatarAppearanceDefines::MESH_ID_UPPER_BODY ||
            kind==LLAvatarAppearanceDefines::MESH_ID_LOWER_BODY;
    }
    static bool transparent(S32 kind) {
        return kind==LLAvatarAppearanceDefines::MESH_ID_SKIRT || kind==LLAvatarAppearanceDefines::MESH_ID_EYELASH ||
            kind==LLAvatarAppearanceDefines::MESH_ID_HAIR;
    }
    void rejectPhysical(const char* reason) {
        fail(reason); ++mCensus.unsupportedDraws;
        mCollector.rejectDraw(mCookie,mPhysical,reason);
    }
    bool target(bool first=false) {
        if(!mAvatar || (mSourceColorPlanes!=3 && mSourceColorPlanes!=4) ||
           mAvatar->mImpostor.getNumTextures()!=mSourceColorPlanes ||
           !glGetFramebufferAttachmentParameteriv || !glGetTextureLevelParameteriv) return false;
        GLint framebuffer=0,viewport[4]={};
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&framebuffer); glGetIntegerv(GL_VIEWPORT,viewport);
        if(glGetError()!=GL_NO_ERROR || !framebuffer || (!first && framebuffer!=mFramebuffer) ||
           viewport[0]!=0 || viewport[1]!=0 || viewport[2]!=static_cast<GLint>(mExtent.width) ||
           viewport[3]!=static_cast<GLint>(mExtent.height)) return false;
        GLint buffers=0; glGetIntegerv(GL_MAX_DRAW_BUFFERS,&buffers);
        if(glGetError()!=GL_NO_ERROR || buffers<static_cast<GLint>(mSourceColorPlanes) || buffers>32) return false;
        for(GLint slot=0;slot<buffers;++slot) {
            GLint selected=0; glGetIntegerv(GL_DRAW_BUFFER0+static_cast<GLenum>(slot),&selected);
            const auto expected=(post() || mPass==Pass::FullbrightPost || mPass==Pass::AlphaPost)?(slot==0?GL_COLOR_ATTACHMENT0:GL_NONE):
                (slot<static_cast<GLint>(mSourceColorPlanes)?GL_COLOR_ATTACHMENT0+static_cast<GLenum>(slot):GL_NONE);
            if(glGetError()!=GL_NO_ERROR || static_cast<GLenum>(selected)!=expected) return false;
        }
        if(first) mFramebuffer=framebuffer;
        // The GL generator can have an emissive fourth color output. Its
        // billboard consumer samples only diffuse/specular/normal; certify
        // the optional source plane and routing without importing its pixels.
        for(unsigned plane=0;plane<=mSourceColorPlanes;++plane) {
            const bool depth=plane==mSourceColorPlanes;
            const auto attachment=depth?GL_DEPTH_ATTACHMENT:GL_COLOR_ATTACHMENT0+plane;
            const auto name=depth?mAvatar->mImpostor.getDepth():mAvatar->mImpostor.getTexture(plane);
            GLint type=0,object=0,level=0,layered=0;
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,attachment,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,attachment,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&object);
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,attachment,GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_LEVEL,&level);
            glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,attachment,GL_FRAMEBUFFER_ATTACHMENT_LAYERED,&layered);
            if(glGetError()!=GL_NO_ERROR || type!=GL_TEXTURE || static_cast<GLuint>(object)!=name || !name || level!=0 || layered) return false;
            GLint width=0,height=0,format=0;
            glGetTextureLevelParameteriv(name,0,GL_TEXTURE_WIDTH,&width);
            glGetTextureLevelParameteriv(name,0,GL_TEXTURE_HEIGHT,&height);
            glGetTextureLevelParameteriv(name,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
            if(glGetError()!=GL_NO_ERROR || width!=static_cast<GLint>(mExtent.width) || height!=static_cast<GLint>(mExtent.height)) return false;
            if(depth) { if(format!=GL_DEPTH_COMPONENT24) return false; }
            else if(plane==3) { if(format!=GL_RGB16F) return false; }
            else if(plane==2) { if(format!=GL_RGBA16) return false; }
            else {
                if(format!=GL_RGBA && format!=GL_RGBA8) return false;
                for(const auto component:{GL_TEXTURE_RED_SIZE,GL_TEXTURE_GREEN_SIZE,GL_TEXTURE_BLUE_SIZE,GL_TEXTURE_ALPHA_SIZE}) {
                    GLint bits=0; glGetTextureLevelParameteriv(name,0,component,&bits);
                    if(glGetError()!=GL_NO_ERROR || bits!=8) return false;
                }
            }
        }
        return true;
    }
    bool raster() {
        double range[2]={}; glGetDoublev(GL_DEPTH_RANGE,range);
        GLint origin=0x8ca1,mode=0x935e;
        if(glClipControl) { glGetIntegerv(0x935c,&origin); glGetIntegerv(0x935d,&mode); }
        bool clipped=false;
        if(glIsEnabledi(GL_SCISSOR_TEST,0)) {
            GLint box[4]={}; glGetIntegerv(GL_SCISSOR_BOX,box);
            clipped=box[0]>0 || box[1]>0 || box[2]<0 || box[3]<0 ||
                std::int64_t(box[0])+box[2]<mExtent.width || std::int64_t(box[1])+box[3]<mExtent.height;
        }
        bool clip=false; for(unsigned plane=0;plane<8;++plane) clip|=glIsEnabled(0x3000+plane)!=0;
        const bool clamp=glIsEnabled(0x864f)!=0,discard=glIsEnabled(0x8c89)!=0;
        const bool offset=glIsEnabled(GL_POLYGON_OFFSET_FILL)!=0;
        const bool logic=glIsEnabled(GL_COLOR_LOGIC_OP)!=0;
        return glGetError()==GL_NO_ERROR && range[0]==0 && range[1]==1 && origin==0x8ca1 && mode==0x935e &&
            !clipped && !clip && !clamp && !discard && !offset && !logic;
    }
    bool materialBytes(GLuint name,GLuint sampler,std::uint64_t& bytes,bool attachmentSampler=false) {
        bytes=0;
        if(!name || (!attachmentSampler && sampler) || !glGetTextureParameteriv || !glGetTextureLevelParameteriv) return false;
        for(auto* character:LLCharacter::sInstances) if(auto* avatar=dynamic_cast<LLVOAvatar*>(character)) {
            if(name==avatar->mImpostor.getDepth()) return false;
            for(unsigned plane=0;plane<avatar->mImpostor.getNumTextures();++plane)
                if(name==avatar->mImpostor.getTexture(plane)) return false;
        }
        if(attachmentSampler) {
            TextureApi api; ImpostorIndexedTextureSampling sampling; std::string diagnostic;
            if(!queryImpostorIndexedTextureSampling(api,name,sampler,gGLManager.mHasAnisotropic,sampling,&diagnostic)) {
                if(mDiagnostic.empty()) mDiagnostic=std::move(diagnostic);
                return false;
            }
            if(!sampling.totalBytes || sampling.totalBytes>mCollector.remainingMaterialBytes()) return false;
            bytes=sampling.totalBytes;
            return true;
        }
        GLint filter=0,base=0,last=0;
        glGetTextureParameteriv(name,GL_TEXTURE_MIN_FILTER,&filter);
        glGetTextureParameteriv(name,GL_TEXTURE_BASE_LEVEL,&base);
        glGetTextureParameteriv(name,GL_TEXTURE_MAX_LEVEL,&last);
        if(glGetError()!=GL_NO_ERROR || base<0 || base>13 || last<base) return false;
        const bool mip=filter==GL_LINEAR_MIPMAP_LINEAR || filter==GL_NEAREST_MIPMAP_LINEAR;
        for(GLint level=base;level<=last && level<base+14;++level) {
            GLint width=0,height=0,format=0;
            glGetTextureLevelParameteriv(name,level,GL_TEXTURE_WIDTH,&width);
            glGetTextureLevelParameteriv(name,level,GL_TEXTURE_HEIGHT,&height);
            glGetTextureLevelParameteriv(name,level,GL_TEXTURE_INTERNAL_FORMAT,&format);
            if(glGetError()!=GL_NO_ERROR || width<=0 || height<=0 || width>8192 || height>8192) return false;
            const bool hdr=format==GL_RGB16F || format==GL_RGBA16F || format==GL_RGBA32F || format==GL_RG16F || format==GL_RG32F;
            const auto added=std::uint64_t(width)*static_cast<unsigned>(height)*(hdr?16u:4u);
            if(added>mCollector.remainingMaterialBytes()-std::min(bytes,mCollector.remainingMaterialBytes())) return false;
            bytes+=added;
            if(!mip || (width==1 && height==1)) break;
        }
        return bytes!=0;
    }
    bool material(GLuint name,GLuint sampler,std::uint64_t reserved,SkyTextureSnapshot& output,std::array<GLint,4>& swizzle,
        Id sourceLocalId=0,bool diffuseAttachment=false) {
        if(!mPhysical || mPhysical>=impostorIndexedAttachmentPhysicalLimit) return false;
        TextureApi api; std::string diagnostic;
        const auto result=sourceLocalId?
            captureImpostorIndexedTexture2D(api,name,sampler,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,
                sourceLocalId,output,&diagnostic,&swizzle,reserved):diffuseAttachment?
            captureImpostorDiffuseAttachmentTexture2D(api,name,sampler,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,
                mPhysical,output,&diagnostic,&swizzle,reserved):
            captureSkyTexture2D(api,name,sampler,gGLManager.mHasAnisotropic,SkyTextureRole::Environment,
                mPhysical,output,&diagnostic,&swizzle,reserved);
        if(result!=SkyTextureCheck::Ready) { if(mDiagnostic.empty()) mDiagnostic=diagnostic; return false; }
        // Each observed physical material gets its own source-local serial;
        // indexed slots use their separate reserved high-bit namespace.
        // Identical pixels with different sampler state must never alias when
        // the post snapshots are combined. No pixel hash is a native identity.
        output.revision=mIdentity.generation;
        return true;
    }
    bool geometry(LLFace& face,U32 first,U32 last,U32 count,U32 offset,bool weighted,bool cloth,
        std::vector<AvatarVertex>& vertices,std::vector<std::uint32_t>& indices) {
        auto* buffer=face.getVertexBuffer();
        if(!buffer || last<first || !count || count%3 || first>=buffer->getNumVerts() || last>=buffer->getNumVerts() ||
           last-first+1>buffer->getNumVerts()-first || offset>buffer->getNumIndices() || count>buffer->getNumIndices()-offset ||
           last-first+1>AvatarSnapshot::maxVertices || count>AvatarSnapshot::maxIndices) return false;
        auto* data=buffer->getMappedData(); auto* elements=buffer->getMappedIndices();
        const U32 selected=last-first+1;
        const auto stream=[&](LLVertexBuffer::AttributeType type)->const U8* {
            if(!data || !buffer->hasDataType(type)) return nullptr;
            const auto stride=LLVertexBuffer::sTypeSize[type];
            const auto start=std::uint64_t(buffer->getOffset(type))+std::uint64_t(first)*stride;
            if(start+std::uint64_t(selected)*stride>buffer->getSize()) return nullptr;
            return data+start;
        };
        const auto* position=stream(LLVertexBuffer::TYPE_VERTEX); const auto* normal=stream(LLVertexBuffer::TYPE_NORMAL);
        const auto* uv=stream(LLVertexBuffer::TYPE_TEXCOORD0); const auto* weight=weighted?stream(LLVertexBuffer::TYPE_WEIGHT):nullptr;
        const auto* clothing=cloth?stream(LLVertexBuffer::TYPE_CLOTHWEIGHT):nullptr;
        if(!position || !normal || !uv || (weighted && !weight) || (cloth && !clothing) || !elements ||
           (std::uint64_t(offset)+count)*sizeof(U16)>buffer->getIndicesSize()) return false;
        vertices.resize(selected); indices.resize(count);
        for(U32 at=0;at<selected;++at) {
            auto& value=vertices[at];
            std::memcpy(value.position.data(),position+std::size_t(at)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX],3*sizeof(float));
            std::memcpy(value.normal.data(),normal+std::size_t(at)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_NORMAL],3*sizeof(float));
            std::memcpy(value.uv.data(),uv+std::size_t(at)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0],2*sizeof(float));
            if(weighted) std::memcpy(&value.weight,weight+std::size_t(at)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_WEIGHT],sizeof(float));
            if(cloth) std::memcpy(value.clothing.data(),clothing+std::size_t(at)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_CLOTHWEIGHT],4*sizeof(float));
        }
        for(U32 at=0;at<count;++at) {
            U16 element=0; std::memcpy(&element,elements+(std::size_t(offset)+at)*sizeof(U16),sizeof(element));
            if(element<first || element>last) return false;
            indices[at]=element-first;
        }
        return compactAvatarIndexedVertices(vertices,indices)==GrassCheck::Ready;
    }
    bool simpleGeometry(const SimpleAttachmentProof::Draw& draw,const GrassDrawMatrices& pose,
        const std::array<float,16>& animation,std::vector<GrassVertex>& vertices,std::vector<std::uint32_t>& indices) {
        auto* buffer=draw.buffer;
        if(!buffer || buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=sizeof(U16) ||
           draw.last<draw.first || draw.first>=buffer->getNumVerts() || draw.last>=buffer->getNumVerts() ||
           draw.offset>buffer->getNumIndices() || draw.count>buffer->getNumIndices()-draw.offset ||
           !buffer->getMappedData() || !buffer->getMappedIndices() ||
           (std::uint64_t(draw.offset)+draw.count)*sizeof(U16)>buffer->getIndicesSize()) return false;
        const U32 selected=draw.last-draw.first+1;
        const auto stream=[&](LLVertexBuffer::AttributeType type)->const U8* {
            if(!buffer->hasDataType(type)) return nullptr;
            const auto stride=LLVertexBuffer::sTypeSize[type];
            const auto start=std::uint64_t(buffer->getOffset(type))+std::uint64_t(draw.first)*stride;
            if(start+std::uint64_t(selected)*stride>buffer->getSize()) return nullptr;
            return buffer->getMappedData()+start;
        };
        const auto* position=stream(LLVertexBuffer::TYPE_VERTEX); const auto* normal=stream(LLVertexBuffer::TYPE_NORMAL);
        const auto* uv=stream(LLVertexBuffer::TYPE_TEXCOORD0); const auto* color=stream(LLVertexBuffer::TYPE_COLOR);
        if(!position || !normal || !uv || !color) return false;
        // Compact only referenced source vertices, keeping the original index
        // order. Each index must belong to the exact certified root face whose
        // interval was executed, even when a VBO also contains another object.
        std::vector<std::uint32_t> remap(selected,std::numeric_limits<std::uint32_t>::max());
        indices.reserve(draw.count); vertices.reserve(selected);
        for(const auto& face:draw.faces) for(U32 at=0;at<face.indices;++at) {
            U16 element=0;
            std::memcpy(&element,buffer->getMappedIndices()+(std::size_t(face.offset)+at)*sizeof(U16),sizeof(element));
            if(element<draw.first || element>draw.last || element<face.first ||
               std::uint64_t(element)>=std::uint64_t(face.first)+face.vertices) return false;
            const auto local=static_cast<U32>(element)-draw.first;
            auto& mapped=remap[local];
            if(mapped==std::numeric_limits<std::uint32_t>::max()) {
                GrassVertex value;
                std::memcpy(value.position.data(),position+std::size_t(local)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX],3*sizeof(float));
                std::memcpy(value.normal.data(),normal+std::size_t(local)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_NORMAL],3*sizeof(float));
                std::memcpy(value.uv.data(),uv+std::size_t(local)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_TEXCOORD0],2*sizeof(float));
                std::memcpy(value.color.data(),color+std::size_t(local)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_COLOR],4);
                U32 selector=0; std::memcpy(&selector,position+std::size_t(local)*LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX]+3*sizeof(float),sizeof(selector));
                if(selector) return false;
                const auto finite=[](const auto& data){return std::all_of(data.begin(),data.end(),[](float v){return std::isfinite(v);});};
                auto n=value.normal;
                if(!finite(value.position) || !finite(value.uv) || !normalizeAvatarVector(n)) return false;
                std::array<float,3> transformed{};
                for(unsigned row=0;row<3;++row) {
                    const auto start=row*4;
                    transformed[row]=pose.normalTransform[start]*n[0]+pose.normalTransform[start+1]*n[1]+pose.normalTransform[start+2]*n[2];
                    if(!std::isfinite(pose.modelView[start]*value.position[0]+pose.modelView[start+1]*value.position[1]+
                        pose.modelView[start+2]*value.position[2]+pose.modelView[start+3])) return false;
                }
                if(!normalizeAvatarVector(transformed)) return false;
                for(unsigned row=0;row<4;++row) {
                    const auto start=row*4;
                    if(!std::isfinite(pose.modelViewProjection[start]*value.position[0]+pose.modelViewProjection[start+1]*value.position[1]+
                        pose.modelViewProjection[start+2]*value.position[2]+pose.modelViewProjection[start+3])) return false;
                }
                for(unsigned row=0;row<2;++row) {
                    const auto start=row*4;
                    if(!std::isfinite(animation[start]*value.uv[0]+animation[start+1]*value.uv[1]+animation[start+3])) return false;
                }
                mapped=static_cast<std::uint32_t>(vertices.size()); vertices.push_back(value);
            }
            indices.push_back(mapped);
        }
        return indices.size()==draw.count && !vertices.empty();
    }
    bool indexedSourceAllowed() const {
        if(!mAvatar) return false;
        auto& bridge=FiredodoRenderBridge::getInstance();
        return mAvatar->isSelf()?bridge.nativeImpostorSelfSceneSourceActive(mAvatar->getID(),mAvatar):
            bridge.nativeImpostorWorldIndexedSourceAllowed(mAvatar->getID(),mAvatar);
    }
    bool indexedVerticesValid(const ImpostorIndexedAttachmentStream& stream,const GrassDrawMatrices& pose,
        const std::array<float,16>& animation) const {
        for(const auto& value:stream.vertices) {
            const auto finite=[](const auto& data) {
                return std::all_of(data.begin(),data.end(),[](float v){return std::isfinite(v);});
            };
            auto normal=value.normal;
            if(!finite(value.position) || !finite(value.uv) || !normalizeAvatarVector(normal)) return false;
            std::array<float,3> transformed{};
            for(unsigned row=0;row<3;++row) {
                const auto start=row*4;
                transformed[row]=pose.normalTransform[start]*normal[0]+pose.normalTransform[start+1]*normal[1]+
                    pose.normalTransform[start+2]*normal[2];
                if(!std::isfinite(pose.modelView[start]*value.position[0]+pose.modelView[start+1]*value.position[1]+
                    pose.modelView[start+2]*value.position[2]+pose.modelView[start+3])) return false;
            }
            if(!normalizeAvatarVector(transformed)) return false;
            for(unsigned row=0;row<4;++row) {
                const auto start=row*4;
                if(!std::isfinite(pose.modelViewProjection[start]*value.position[0]+pose.modelViewProjection[start+1]*value.position[1]+
                    pose.modelViewProjection[start+2]*value.position[2]+pose.modelViewProjection[start+3])) return false;
            }
            for(unsigned row=0;row<2;++row) {
                const auto start=row*4;
                if(!std::isfinite(animation[start]*value.uv[0]+animation[start+1]*value.uv[1]+animation[start+3])) return false;
            }
        }
        return true;
    }
    void afterIndexedSimpleDraw(LLDrawInfo& draw,const SimpleAttachmentProof::Draw& approved,bool alphaMask,
        const AvatarDrawState& state,const GrassDrawMatrices& pose,const std::array<float,16>& animation,
        const FiredodoIndexedAttachmentPalette& palette) {
        if(!mIndexedSource || !indexedSourceAllowed() || mSimpleAttachment.roots.count!=1 ||
           mSimpleAttachment.roots.meshCount()!=1 || mSimpleAttachment.draws.size()!=1 || !approved.indexed ||
           approved.last<approved.first || approved.faces.empty() || approved.faces.size()>8) {
            rejectPhysical("indexed-attachment-explicit-request-source-profile"); return;
        }
        const auto selected=std::uint64_t(approved.last)-approved.first+1;
        const auto count=std::uint64_t(approved.count);
        if(!count || count%3 || selected>GrassSnapshot::maxVertices || count>GrassSnapshot::maxIndices ||
           selected+count>GrassSnapshot::maxVertices || 2*count>GrassSnapshot::maxIndices) {
            rejectPhysical("indexed-attachment-original-and-run-geometry-reservation"); return;
        }
        std::array<std::uint64_t,2> pixels{};
        for(unsigned slot=0;slot<2;++slot)
            if(!materialBytes(palette.images[slot],palette.samplers[slot],pixels[slot],true)) {
                rejectPhysical("indexed-attachment-material-metadata-or-unsupported-sampler"); return;
            }
        // Charge the two original images plus a worst-case eight independently
        // owned run images before any geometry copy or image readback. The
        // cumulative collector keeps unused credit charged after rejection.
        const auto materialReservation=pixels[0]+pixels[1]+8*(std::max)(pixels[0],pixels[1]);
        std::uint64_t sourceBytes=sizeof(ImpostorGenerationSource)+sizeof(ImpostorIndexedAttachmentBatch);
        const auto add=[&](std::uint64_t amount,std::uint64_t stride=1) {
            const auto maximum=(std::numeric_limits<std::uint64_t>::max)();
            if(stride && amount>maximum/stride) return false;
            const auto bytes=amount*stride; if(bytes>maximum-sourceBytes) return false; sourceBytes+=bytes; return true;
        };
        if(!add(materialReservation) || !add(selected,sizeof(GrassVertex)+sizeof(std::uint32_t)) ||
           !add(2*count,sizeof(std::uint32_t)) || !add(count,sizeof(GrassVertex)) ||
           !add(approved.faces.size(),sizeof(ImpostorIndexedAttachmentFace)) ||
           !add(8,sizeof(ImpostorIndexedAttachmentRun)+sizeof(GrassSnapshot)+sizeof(GrassDraw)+sizeof(GrassDrawMatrices)+
                sizeof(AvatarDrawState)+sizeof(SkyTextureSnapshot)+14*sizeof(SkyTextureMip)+256) ||
           sourceBytes>(std::numeric_limits<std::uint64_t>::max)()/3 ||
           !mCollector.reserveReadback(materialReservation,3*sourceBytes)) {
            rejectPhysical("indexed-attachment-frame-readback-and-owned-run-reservation"); return;
        }
        ImpostorIndexedAttachmentStream stream;
        if(!captureSimpleIndexedAttachmentStream(approved,stream) || !indexedVerticesValid(stream,pose,animation)) {
            rejectPhysical("indexed-attachment-original-physical-stream"); return;
        }
        std::array<SkyTextureSnapshot,2> images;
        for(unsigned slot=0;slot<2;++slot) {
            Id serial=0;std::array<GLint,4> swizzle{};
            if(!impostorIndexedAttachmentMaterialId(mPhysical,slot,serial) ||
               !material(palette.images[slot],palette.samplers[slot],pixels[slot],images[slot],swizzle,serial) ||
               swizzle!=std::array<GLint,4>{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}}) {
                rejectPhysical("indexed-attachment-original-palette-ownership"); return;
            }
        }
        if(!indexedSourceAllowed() || !mSimpleAttachment.owner(*mAvatar) || !mSimpleAttachment.matches(approved) || !target()) {
            rejectPhysical("indexed-attachment-source-owner-or-face-selection-changed"); return;
        }
        ImpostorIndexedAttachmentBatchInput input;
        input.resource=mIdentity.resource;input.revision=mIdentity.generation;
        input.vertices=stream.vertices.data();input.vertexCount=stream.vertices.size();
        input.indices=stream.indices.data();input.indexCount=stream.indices.size();input.selectors=stream.selectors.data();
        input.faces=stream.faces.data();input.faceCount=stream.faces.size();input.palette={{&images[0],&images[1]}};
        input.textureMatrix=animation;input.alphaMask=alphaMask;input.alphaCutoff=state.minimumAlpha;
        if(!mCollector.indexedAttachmentDraw(mCookie,mPhysical,
            reinterpret_cast<std::uintptr_t>(mSimpleAttachment.rootForDraw(&draw)),input,pose,state)) {
            fail(mCollector.diagnostic().c_str()); return;
        }
        ++mOwned;
        // An indexed source belongs to its fresh explicit SELF or world request.
        // World ownership is bound from the full submitted source packet.
        FiredodoRenderBridge::getInstance().observeNativeImpostorSelfAttachmentSourceDraw(
            mAvatar->getID(),mAvatar,draw,alphaMask,state.minimumAlpha);
    }
public:
    Attempt(LLVOAvatar* avatar,const ImpostorIdentity& identity,const ImpostorCacheStamp& stamp,Id frame,
        ImpostorGenerationCapture& collector,LLCullResult* sourceCull=nullptr)
        :mAvatar(avatar),mCollector(collector),mIdentity(identity),mStamp(stamp),mFrame(frame),
         mCookie(reinterpret_cast<std::uintptr_t>(avatar)),mSourceCull(sourceCull) {
        auto& bridge=FiredodoRenderBridge::getInstance();
        mVertexWitnessAvailable=avatar && (bridge.nativeImpostorSelfSceneSourceActive(avatar->getID(),avatar) ||
            bridge.nativeImpostorWorldObservationSourceActive(avatar->getID(),avatar));
        mMaterialWitnessAvailable=mVertexWitnessAvailable;
    }

    bool begin(bool outerValidated) {
        ImpostorGenerationCaptureFlags flags;
        const auto rejectVariant=[&](bool rejected,const char* reason) {
            if(rejected) { ++flags.unsupportedDraws; fail(reason); }
        };
        rejectVariant(!mAvatar,"generation-missing-avatar");
        rejectVariant(!outerValidated,"generation-cull-or-clear-proof");
        if(mAvatar) {
            rejectVariant(mAvatar->isDead(),"generation-dead-avatar");
            rejectVariant(mAvatar->mIsDummy,"generation-dummy-avatar");
            rejectVariant(mAvatar->isUIAvatar(),"generation-ui-avatar");
            rejectVariant(mAvatar->isControlAvatar(),"generation-control-avatar");
            rejectVariant(!mAvatar->isBuilt(),"generation-avatar-not-built");
            rejectVariant(!mAvatar->isFullyLoaded(),"generation-avatar-not-fully-loaded");
            flags.muted=mAvatar->isVisuallyMuted(); flags.tooComplex=mAvatar->isTooComplex(); flags.rlvSilhouette=mAvatar->isRlvSilhouette();
            for(const auto& point:mAvatar->mAttachmentPoints) if(point.second)
                flags.attachmentDraws+=point.second->mAttachedObjects.size();
            auto& bridge=FiredodoRenderBridge::getInstance();
            const bool allowIndexed=mAvatar->isSelf() && bridge.nativeImpostorSelfSceneSourceActive(mAvatar->getID(),mAvatar);
            const bool allowOtherIndexed=!mAvatar->isSelf() && bridge.nativeImpostorWorldIndexedSourceAllowed(mAvatar->getID(),mAvatar);
            const bool legacy=buildImpostorSourceAttachmentProof(*mAvatar,bridge,mSimpleAttachment);
            if(mSourceCull && bridge.nativeImpostorContinuousSourceActive(mAvatar->getID(),mAvatar)) {
                FiredodoImpostorMeshAttachmentSet observed;const char* reason=nullptr;
                mMeshProfile=firedodoImpostorMeshAttachmentsPolicy(*mAvatar,observed,&reason) &&
                    observed.nodeCount && observed.faceCount &&
                    mMeshAttachment.build(*mAvatar,observed,*mSourceCull,&reason);
                if(mMeshProfile) {
                    mSimpleAttachment={};flags.meshProfile=true;flags.attachmentDraws=observed.nodeCount;
                    flags.meshSimple=mMeshAttachment.hasFamily(false);flags.meshMask=mMeshAttachment.hasFamily(true);
                }
                if(!mMeshProfile) {
                    FiredodoImpostorMaterialAttachmentSet material;
                    mMaterialProfile=firedodoImpostorMaterialAttachmentsPolicy(*mAvatar,material,&reason) &&
                        material.nodeCount && material.faceCount && mMaterialAttachment.build(*mAvatar,material,*mSourceCull,&reason);
                    if(mMaterialProfile) {
                        mSimpleAttachment={};flags.materialProfile=true;flags.attachmentDraws=material.nodeCount;
                        flags.materialSimple=mMaterialAttachment.hasFamily(false);flags.materialMask=mMaterialAttachment.hasFamily(true);
                        flags.materialPbrOpaque=mMaterialAttachment.hasPbrFamily(false);flags.materialPbrMask=mMaterialAttachment.hasPbrFamily(true);
                        flags.materialLegacy=mMaterialAttachment.hasLegacyFamily();
                        flags.materialFullbright=mMaterialAttachment.hasFullbrightFamily();
                        flags.materialAlpha=mMaterialAttachment.hasAlphaFamily();
                        // Material alpha keeps its ordinary source shader.
                        // Admit the existing CPU sky, completed level-zero
                        // native default profile, or completed level 1..3
                        // native scene-probe profile, with no unowned screen
                        // or shadow dependency. Each linked draw is witnessed.
                        std::array<std::uint64_t,9> nativePublication{};
                        std::array<std::uint64_t,5> nativeSceneProbeScope{};
                        std::uint64_t completedSceneProbeRevision=0;
                        const auto* bridge=FiredodoRenderBridge::getExistingInstance();
                        const bool nativeDefaultProfile=LLPipeline::sReflectionProbesEnabled &&
                            gSavedSettings.getBOOL("RenderReflectionsEnabled") && LLPipeline::sReflectionProbeLevel==0 &&
                            gSavedSettings.getS32("RenderReflectionProbeLevel")==0 && bridge &&
                            bridge->nativeImpostorDefaultProbePublication(nativePublication);
                        const bool nativeSceneProbeProfile=gSavedSettings.getBOOL("RenderExperimentalD3D12NativeSceneProbes") &&
                            LLPipeline::sReflectionProbesEnabled && gSavedSettings.getBOOL("RenderReflectionsEnabled") &&
                            LLPipeline::sReflectionProbeLevel>=1 && LLPipeline::sReflectionProbeLevel<=3 &&
                            gSavedSettings.getS32("RenderReflectionProbeLevel")==LLPipeline::sReflectionProbeLevel && bridge &&
                            bridge->nativeImpostorSceneProbePolicy(nativeSceneProbeScope,completedSceneProbeRevision);
                        rejectVariant(mMaterialAttachment.hasLitAlphaFamily() &&
                            ((!nativeDefaultProfile && !nativeSceneProbeProfile &&
                              (LLPipeline::sReflectionProbesEnabled || gSavedSettings.getBOOL("RenderReflectionsEnabled"))) ||
                             gSavedSettings.getS32("RenderShadowDetail")!=0 || gSavedSettings.getBOOL("RenderRTXContactShadows") ||
                             gSavedSettings.getBOOL("RenderScreenSpaceReflections")),"generation-lit-alpha-source-owned-profile-required");
                    }
                }
            }
            rejectVariant(!legacy && !mMeshProfile && !mMaterialProfile,"generation-attachment-source-face-proof");
            mIndexedSource=std::any_of(mSimpleAttachment.draws.begin(),mSimpleAttachment.draws.end(),
                [](const SimpleAttachmentProof::Draw& draw){return draw.indexed;});
            rejectVariant(mIndexedSource && !allowIndexed && !allowOtherIndexed,"generation-indexed-source-not-explicit-request");
            for(std::size_t at=0;at<mSimpleAttachment.roots.count;++at) {
                flags.approvedSimpleAttachmentCookies[at]=reinterpret_cast<std::uintptr_t>(mSimpleAttachment.roots.roots[at]);
                flags.approvedSimpleAttachmentMeshRoots[at]=!mSimpleAttachment.roots.mesh[at].asset.isNull();
                flags.approvedSimpleAttachmentAlphaMaskRoots[at]=mSimpleAttachment.roots.alphaMask[at];
            }
            mExtent={mAvatar->mImpostor.getWidth(),mAvatar->mImpostor.getHeight()};
            mSourceColorPlanes=mAvatar->mImpostor.getNumTextures();
            rejectVariant(mSourceColorPlanes!=3 && mSourceColorPlanes!=4,"generation-source-color-plane-count");
            rejectVariant(mMaterialProfile && mSourceColorPlanes!=4,"generation-material-source-requires-four-planes");
            rejectVariant(!mAvatar->mImpostor.isComplete(),"generation-incomplete-source-target");
            rejectVariant(gSavedSettings.getBOOL("RenderAvatarFriendsOnly") && !mAvatar->isSelf() && !mAvatar->isBuddy(),
                "generation-friends-only-avatar");
        }
        rejectVariant(gCubeSnapshot,"generation-cube-snapshot");
        rejectVariant(LLPipeline::sRenderingHUDs,"generation-hud-render");
        rejectVariant(!LLPipeline::sRenderDeferred,"generation-not-deferred");
        rejectVariant(!LLPipeline::sImpostorRender,"generation-not-impostor-render");
        rejectVariant(!LLPipeline::sShadowRender,"generation-not-source-shadow-scope");
        rejectVariant(LLPipeline::sReflectionRender,"generation-reflection-render");
        rejectVariant(gUseWireframe,"generation-wireframe");
        rejectVariant(gPipeline.mHeroProbeManager.isMirrorPass() || gPipeline.mHeroProbeManager.isRenderingPlanarMirror(),
            "generation-mirror-render");
        rejectVariant(gSavedSettings.getBOOL("DebugRenderHitboxes"),"generation-debug-hitboxes");
        // Deferred source generation no longer repeats rigid eyes under the
        // skinned alpha program. Its two witnessed post phases execute no
        // avatar geometry and require no source-post lighting/shadow bank.
        mSunShadow=false; mContactShadow=false;
        mCensus.attachmentDraws=(mMeshProfile || mMaterialProfile || flags.approvedSimpleAttachmentCount())?0:flags.attachmentDraws;
        mCensus.silhouette=flags.muted || flags.tooComplex || flags.rlvSilhouette;
        mCensus.unsupportedDraws=flags.unsupportedDraws;
        // generateImpostor has installed its tight source camera before this
        // observer begins. Read the live CPU matrix stacks, before rigid/body
        // draws alter local transforms and before the final mask loads identity.
        if(mAvatar) {
            std::array<float,16> projectionGL{},viewGL{};
            std::memcpy(projectionGL.data(),&gGL.getProjectionMatrix()[0][0],sizeof(projectionGL));
            std::memcpy(viewGL.data(),&gGL.getModelviewMatrix()[0][0],sizeof(viewGL));
            const auto coordinateOrigin=gAgent.getPosGlobalFromAgent(LLVector3::zero);
            // Keep the physical root stable across idle animation. The tight
            // source camera already owns its animated bounds/look-at offset.
            const auto anchor=mAvatar->getRenderPosition();
            if(!makeImpostorDepthCameraFromOpenGL(mFrame,mExtent,projectionGL,viewGL,
                {{coordinateOrigin.mdV[0],coordinateOrigin.mdV[1],coordinateOrigin.mdV[2]}},
                {{anchor.mV[0],anchor.mV[1],anchor.mV[2]}},mDepthCamera)) {
                ++flags.unsupportedDraws; fail("generation-invalid-installed-source-depth-camera");
            }
        }
        const bool started=mCollector.begin(mIdentity,mCookie,mStamp,mExtent,flags,&mDepthCamera);
        if(!started || !target(true)) { fail(started?"initial-impostor-target-proof":mCollector.diagnostic().c_str()); return false; }
        if(mMeshProfile && !beginMeshSource()) {fail("mesh-source-owned-node-camera-initialization");return false;}
        if(mMaterialProfile && !beginMaterialSource()) {fail("material-source-owned-node-camera-initialization");return false;}
        return true;
    }
    void phaseBegin(Pass pass,bool sourceReady,bool witnessedEmptyPost=false,unsigned legacyPass=0) {
        mPass=pass; mPassDraws=0; mPassOpen=true; mAtmosphere={}; mAtmosphereFields=0;mLegacyPass=legacyPass;
        ImpostorGenerationPostInputs inputs;
        auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        bool admitted=!mFailed && sourceReady && target();
        // The Simple pool binds its shader inside renderDeferred; the exact
        // linked static program and uniforms are observed after each draw.
        if(pass==Pass::AlphaPost) {
            // This boundary precedes the sorted loop's program selection.
            admitted=admitted && legacyPass<4 && alphaEnvironment() &&
                mMaterialCapture.witnessAlphaSkipScreenCopy(legacyPass/2,LLDrawPoolWater::sSkipScreenCopy);
        }
        else if(pass==Pass::FullbrightPost) {
            const unsigned phase=legacyPass%4;const bool masked=phase>=2,rigged=phase%2;
            auto* base=masked?&gDeferredFullbrightAlphaMaskProgram:&gDeferredFullbrightProgram;
            admitted=admitted && legacyPass<8 && mMaterialProfile && mMaterialAttachment.hasFullbrightFamily() &&
                mMaterialAttachment.owner(*mAvatar) && shader==(rigged?base->mRiggedVariant:base);
        }
        else if(pass==Pass::DeferredLegacyMaterial)
            admitted=admitted && legacyPass<24 && mMaterialProfile && mMaterialAttachment.hasLegacyFamily() && mMaterialAttachment.owner(*mAvatar);
        else if(pass==Pass::DeferredPbrOpaque || pass==Pass::DeferredPbrMask)
            admitted=admitted && mMaterialProfile && mMaterialAttachment.hasPbrFamily(pass==Pass::DeferredPbrMask) && mMaterialAttachment.owner(*mAvatar);
        else if(pass==Pass::DeferredSimple || pass==Pass::DeferredAlphaMask)
            admitted=admitted && (mMaterialProfile?
                (mMaterialAttachment.hasFamily(pass==Pass::DeferredAlphaMask) && mMaterialAttachment.owner(*mAvatar)):mMeshProfile?
                (mMeshAttachment.hasFamily(pass==Pass::DeferredAlphaMask) && mMeshAttachment.owner(*mAvatar)):
                (mSimpleAttachment.requiresFamily(pass==Pass::DeferredAlphaMask) && mSimpleAttachment.owner(*mAvatar)));
        else if(pass==Pass::DeferredNoop) admitted=admitted && shader==nullptr;
        else if(pass==Pass::DeferredRigid) admitted=admitted && shader==&gDeferredNonIndexedDiffuseAlphaMaskNoColorProgram;
        else if(pass==Pass::DeferredBody) admitted=admitted && shader==&gDeferredAvatarProgram;
        else if(post()) {
            admitted=admitted && shader==&gDeferredAvatarAlphaProgram;
            if(admitted && !witnessedEmptyPost && (shader->mDefines.find("HAS_SUN_SHADOW")!=shader->mDefines.end())!=mSunShadow) {
                admitted=false; ++mCensus.unsupportedDraws;
                fail("post-eye-shadow-permutation-changed");
            }
            if(admitted && !witnessedEmptyPost) admitted=FiredodoRenderBridge::getInstance().captureNativeImpostorPostInputs(mFrame,*shader,inputs,pass==Pass::Post1?1u:0u);
            if(admitted && !witnessedEmptyPost) {
                StateApi api;
                if(inputs.hasAtmosphere) mAtmosphere=inputs.atmosphere;
                admitted=captureAlphaBlendAtmosphere(api,shader->mProgramObject,mAtmosphere,mAtmosphereFields,mDiagnostic);
                if(admitted) { inputs.hasAtmosphere=true; inputs.atmosphere=mAtmosphere; }
            }
        } else admitted=false;
        if(!mCollector.beginPass(pass,post() && !witnessedEmptyPost?&inputs:nullptr,witnessedEmptyPost,legacyPass) || !admitted) {
            fail(admitted?mCollector.diagnostic().c_str():"generation-phase-program-target-or-inputs"); ++mMissing;
        }
    }
    void phaseEnd() {
        if(mPass==Pass::AlphaPost) {
            const unsigned sweep=mLegacyPass/2,phase=mLegacyPass%2;
            if(sweep>=2 || !alphaEnvironment() || mAlphaSeen[sweep][phase]!=mMaterialAttachment.alphaOrder[phase] ||
               !mMaterialCapture.witnessAlphaPhase(sweep,phase))fail("alpha-post-complete-ordered-phase-census");
        }
        if(mPass==Pass::FullbrightPost) {
            const unsigned sweep=mLegacyPass/4,phase=mLegacyPass%4;
            if(sweep>=2)fail("fullbright-post-phase-range");
            else {
                const auto seen=std::size_t(std::count_if(mFullbrightSeen[sweep].begin(),mFullbrightSeen[sweep].end(),[&](const auto* info) {
                    const auto* draw=mMaterialAttachment.find(info);return draw && draw->fullbright && draw->alphaMask==(phase>=2) && draw->rigged==bool(phase%2);
                }));
                if(seen!=mMaterialAttachment.fullbrightDrawCount(phase>=2,phase%2) || !mMaterialAttachment.owner(*mAvatar) ||
                   !mMaterialCapture.witnessFullbrightPhase(sweep,phase))fail("fullbright-post-complete-phase-census");
            }
        }
        if(mPass==Pass::DeferredLegacyMaterial) {
            const auto seen=std::size_t(std::count_if(mMaterialSeen.begin(),mMaterialSeen.end(),[&](const auto* info){
                const auto* draw=mMaterialAttachment.find(info);return draw && draw->legacy && draw->legacyPass==mLegacyPass;
            }));
            if(seen!=mMaterialAttachment.legacyDrawCount(mLegacyPass) || !mMaterialAttachment.owner(*mAvatar))
                fail("generation-material-legacy-slot-complete-census");
        }
        if(mPass==Pass::DeferredSimple || mPass==Pass::DeferredAlphaMask || mPass==Pass::DeferredPbrOpaque || mPass==Pass::DeferredPbrMask) {
            const bool masked=mPass==Pass::DeferredAlphaMask || mPass==Pass::DeferredPbrMask;
            const bool pbr=mPass==Pass::DeferredPbrOpaque || mPass==Pass::DeferredPbrMask;
            if(mMaterialProfile) {
                const auto seen=std::size_t(std::count_if(mMaterialSeen.begin(),mMaterialSeen.end(),[&](const auto* info) {
                    const auto* draw=mMaterialAttachment.find(info);return draw && !draw->legacy && draw->alphaMask==masked && draw->pbr==pbr;
                }));
                if(seen!=mMaterialAttachment.familyDrawCount(masked,pbr) || !mMaterialAttachment.owner(*mAvatar))
                    fail("generation-material-family-complete-census");
            } else if(mMeshProfile) {
                const auto seen=static_cast<std::size_t>(std::count_if(mMeshSeen.begin(),mMeshSeen.end(),[&](const auto* info) {
                    const auto* draw=mMeshAttachment.find(info);return draw && draw->alphaMask==masked;
                }));
                if(seen!=mMeshAttachment.familyDrawCount(masked) || !mMeshAttachment.owner(*mAvatar))
                    fail("generation-mesh-family-complete-census");
            } else {
            const auto seen=static_cast<std::size_t>(std::count_if(mSimpleSeen.begin(),mSimpleSeen.end(),[&](const auto* info) {
                const auto* draw=mSimpleAttachment.find(info); return draw && draw->alphaMask==masked;
            }));
            if(seen!=mSimpleAttachment.familyDrawCount(masked) || !mSimpleAttachment.owner(*mAvatar))
                fail("generation-simple-attachment-complete-census");
            }
        }
        if(!mPassOpen || !mCollector.endPass(mPassDraws)) fail("generation-phase-end-or-draw-census");
        mPassOpen=false;
    }
    bool simpleRequired(bool alphaMask=false) const { return mMaterialProfile?mMaterialAttachment.hasFamily(alphaMask):
        mMeshProfile?mMeshAttachment.hasFamily(alphaMask):mSimpleAttachment.requiresFamily(alphaMask); }
    bool pbrRequired(bool alphaMask=false) const {return mMaterialProfile && mMaterialAttachment.hasPbrFamily(alphaMask);}
    bool legacyRequired() const {return mMaterialProfile && mMaterialAttachment.hasLegacyFamily();}
    bool fullbrightRequired() const {return mMaterialProfile && mMaterialAttachment.hasFullbrightFamily();}
    bool alphaRequired() const {return mMaterialProfile && mMaterialAttachment.hasAlphaFamily();}
    void observedAlphaDraw(LLDrawInfo& draw,LLGLSLShader* shader) {
        if(mMaterialProfile && mPass==Pass::AlphaPost){afterAlphaDraw(draw,shader);return;}
        ++mPhysical;++mPassDraws;rejectPhysical("alpha-draw-outside-material-profile");
    }
    void afterLegacyDraw(LLDrawInfo& draw,unsigned pass) {
        if(mMaterialProfile){afterMaterialDraw(draw,false,pass);return;}
        ++mPhysical;++mPassDraws;rejectPhysical("legacy-draw-outside-material-profile");
    }
    void afterPbrDraw(LLDrawInfo& draw) {
        if(mMaterialProfile){afterMaterialDraw(draw,true);return;}
        ++mPhysical;++mPassDraws;rejectPhysical("pbr-draw-outside-material-profile");
    }
    void afterSimpleDraw(LLDrawInfo& draw) {
        if(mMaterialProfile && mPass==Pass::FullbrightPost){afterFullbrightDraw(draw);return;}
        if(mMaterialProfile) {afterMaterialDraw(draw,false);return;}
        if(mMeshProfile) {afterMeshDraw(draw);return;}
        ++mPhysical; ++mPassDraws; ++mCensus.simpleAttachmentDraws;
        const bool alphaMask=mPass==Pass::DeferredAlphaMask;
        if(alphaMask) ++mCensus.alphaMaskAttachmentDraws;
        const auto* approved=mSimpleAttachment.find(&draw);
        if(mFailed) { mCollector.rejectDraw(mCookie,mPhysical,"prior-viewer-capture-failure"); return; }
        if(!mPassOpen || (mPass!=Pass::DeferredSimple && !alphaMask) || !approved || approved->alphaMask!=alphaMask ||
           !mSimpleAttachment.requiresFamily(alphaMask) || !mSimpleAttachment.owner(*mAvatar) ||
           !mSimpleAttachment.matches(*approved) ||
           std::find(mSimpleSeen.begin(),mSimpleSeen.end(),&draw)!=mSimpleSeen.end()) {
            rejectPhysical("generation-foreign-or-repeated-simple-attachment-draw"); return;
        }
        mSimpleSeen.push_back(&draw);
        if(!target() || !raster()) { rejectPhysical("generation-simple-attachment-target-or-raster"); return; }
        AvatarDrawState state; GrassDrawMatrices pose; std::array<float,16> animation{}; GLuint name=0,sampler=0;
        FiredodoIndexedAttachmentPalette palette;
        if(approved->indexed) palette.expected=approved->palette;
        if((approved->indexed && (!mIndexedSource || !indexedSourceAllowed())) ||
           !captureSimpleAttachmentState(draw,state,pose,animation,name,sampler,mDiagnostic,alphaMask,approved->indexed?&palette:nullptr) ||
           !impostorDepthMatrixMatches(impostorDepthMultiply(mDepthCamera.projection,pose.modelView),pose.modelViewProjection)) {
            rejectPhysical("generation-simple-attachment-effective-source-state"); return;
        }
        if(approved->indexed) {
            afterIndexedSimpleDraw(draw,*approved,alphaMask,state,pose,animation,palette); return;
        }
        if(approved->last<approved->first || std::uint64_t(approved->last)-approved->first+1>GrassSnapshot::maxVertices ||
           approved->count>GrassSnapshot::maxIndices) { rejectPhysical("simple-attachment-geometry-reservation-range"); return; }
        std::uint64_t pixels=0;
        if(!materialBytes(name,sampler,pixels,true)) { rejectPhysical("simple-attachment-material-metadata-or-budget"); return; }
        const auto sourceBytes=pixels+std::uint64_t(approved->last-approved->first+1)*(sizeof(GrassVertex)+sizeof(std::uint32_t))+
            std::uint64_t(approved->count)*sizeof(std::uint32_t)+sizeof(GrassSnapshot)+sizeof(GrassDrawMatrices)+
            sizeof(GrassDraw)+sizeof(AvatarDrawState)+sizeof(SkyTextureSnapshot)+14*sizeof(SkyTextureMip)+256;
        if(!mCollector.reserveReadback(pixels,sourceBytes)) { rejectPhysical("simple-attachment-frame-readback-reservation"); return; }
        std::vector<GrassVertex> vertices; std::vector<std::uint32_t> indices;
        if(!simpleGeometry(*approved,pose,animation,vertices,indices)) { rejectPhysical("simple-attachment-exact-source-geometry"); return; }
        SkyTextureSnapshot image; std::array<GLint,4> swizzle{};
        if(!material(name,sampler,pixels,image,swizzle,0,true) || swizzle!=std::array<GLint,4>{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}} ||
           !mSimpleAttachment.owner(*mAvatar) || !mSimpleAttachment.matches(*approved) || !target()) {
            rejectPhysical("simple-attachment-source-material-or-owner-changed"); return;
        }
        GrassDrawSource source; source.resource=mIdentity.resource; source.revision=mIdentity.generation;
        source.vertices=vertices.data(); source.vertexCount=vertices.size(); source.indices=indices.data(); source.indexCount=indices.size();
        source.texture=&image; source.textureMatrix=animation; source.alphaCutoff=state.minimumAlpha;
        // Effective linked MVP/MV already contain the prim model transform.
        // Leave source.model identity to avoid applying the model twice.
        if(!mCollector.simpleAttachmentDraw(mCookie,mPhysical,reinterpret_cast<std::uintptr_t>(mSimpleAttachment.rootForDraw(&draw)),source,pose,state))
            fail(mCollector.diagnostic().c_str());
        else {
            ++mOwned;
            FiredodoRenderBridge::getInstance().observeNativeImpostorSelfAttachmentMaterialSourceDraw(
                mAvatar->getID(),mAvatar,draw,alphaMask,mCensus.simpleAttachmentDraws-1,mPhysical,name);
            FiredodoRenderBridge::getInstance().observeNativeImpostorWorldAttachmentMaterialSourceDraw(
                mAvatar->getID(),mAvatar,draw,alphaMask,mCensus.simpleAttachmentDraws-1,mPhysical,name,sampler);
            FiredodoRenderBridge::getInstance().observeNativeImpostorWorldAttachmentSourceDraw(
                mAvatar->getID(),mAvatar,draw,alphaMask,state.minimumAlpha);
            FiredodoRenderBridge::getInstance().observeNativeImpostorSelfAttachmentSourceDraw(
                mAvatar->getID(),mAvatar,draw,alphaMask,state.minimumAlpha);
        }
    }
    void unsupported(std::size_t count,const char* reason) {
        mCensus.unsupportedDraws+=count?count:1; fail(reason); ++mMissing;
    }
    void afterDraw(LLViewerJointMesh& joint,LLFace& face,bool dummy,U32 first,U32 last,U32 count,U32 offset) {
        ++mPhysical; ++mPassDraws;
        auto* mesh=joint.getMesh(); auto* shader=LLGLSLShader::sCurBoundShaderPtr;
        auto* avatar=mesh?dynamic_cast<LLVOAvatar*>(mesh->getAvatar()):nullptr;
        const auto kind=joint.getMeshID();
        const bool rigid=mPass==Pass::DeferredRigid,body=mPass==Pass::DeferredBody;
        const bool blended=body && transparent(kind);
        if(rigid && eye(kind)) ++mCensus.rigidEyeDraws;
        else if(body && opaque(kind)) ++mCensus.opaqueBodyDraws;
        else if(blended) ++mCensus.transparentBodyDraws;
        else if(mPass==Pass::Post0 && eye(kind)) ++mCensus.postDeferredEyeDraws;
        else if(mPass==Pass::Post1 && eye(kind)) ++mCensus.postDeferredRepeatEyeDraws;
        else { rejectPhysical("unsupported-generation-joint-route"); return; }
        if(mFailed) { mCollector.rejectDraw(mCookie,mPhysical,"prior-viewer-capture-failure"); return; }
        if(!mPassOpen || !count || dummy || avatar!=mAvatar || !mesh || !shader ||
           (body && (!mesh->hasWeights() || shader!=&gDeferredAvatarProgram)) ||
           (rigid && (mesh->hasWeights() || shader!=&gDeferredNonIndexedDiffuseAlphaMaskNoColorProgram)) ||
           (post() && (mesh->hasWeights() || shader!=&gDeferredAvatarAlphaProgram))) {
            rejectPhysical("foreign-avatar-or-generation-program"); return;
        }
        try {
            if(!target() || !raster()) { rejectPhysical("generation-raster-or-target-proof"); return; }
            StateApi api; AvatarDrawMatrices pose; AvatarDrawState state;
            GrassDrawMatrices postPose; AlphaBlendDrawState postState; std::array<float,16> animation{};
            GLuint name=0,sampler=0; bool cloth=false;
            std::array<float,16> vertexProjectionGL{};
            ImpostorMaterialRasterObservation materialObservation;
            if(post()) {
                std::vector<std::uint32_t> names,samplers;
                if(!captureAvatarAlphaBlendDrawState(api,shader->mProgramObject,postState,postPose,animation,names,samplers,mDiagnostic) ||
                   !captureAlphaBlendAtmosphere(api,shader->mProgramObject,mAtmosphere,mAtmosphereFields,mDiagnostic) || names.size()!=1 || samplers.size()!=1) {
                    rejectPhysical("post-eye-effective-state-or-atmosphere"); return;
                }
                name=names[0]; sampler=samplers[0]; pose.body=true; pose.palette=postState.avatarSkin.palette;
                pose.modelViewProjection=postPose.modelViewProjection;
            } else {
                if(body) {
                    if(!glGetAttribLocation) { rejectPhysical("missing-body-cloth-reflection"); return; }
                    cloth=glGetAttribLocation(shader->mProgramObject,"clothing")>=0;
                    if(glGetError()!=GL_NO_ERROR) { rejectPhysical("body-cloth-reflection-error"); return; }
                }
                if(!captureAvatarDrawState(api,shader->mProgramObject,state,pose,name,sampler,mDiagnostic,body,cloth,
                    glClipControl!=nullptr,AvatarDrawScope::ImpostorGeneration,blended,
                    mVertexWitnessAvailable?&vertexProjectionGL:nullptr)) {
                    rejectPhysical("deferred-effective-source-state"); return;
                }
                if(mMaterialWitnessAvailable)
                    materialObservation=captureImpostorMaterialRasterObservation(api,
                        AvatarDrawScope::ImpostorGeneration,mFrame,LLFrameTimer::getFrameCount());
            }
            if((body || post()) && mDepthCamera.enabled &&
               !impostorDepthMatrixMatches(mDepthCamera.projection,pose.modelViewProjection)) {
                rejectPhysical("actual-source-projection-changed-from-depth-camera"); return;
            }
            if(last<first || std::uint64_t(last)-first+1>AvatarSnapshot::maxVertices || count>AvatarSnapshot::maxIndices) {
                rejectPhysical("source-geometry-reservation-range"); return;
            }
            std::uint64_t pixels=0;
            if(!materialBytes(name,sampler,pixels)) { rejectPhysical("source-material-metadata-or-budget"); return; }
            const auto metadata=post()?sizeof(AlphaBlendSnapshot)+sizeof(GrassDrawMatrices)+sizeof(GrassDraw)+sizeof(AlphaBlendDrawState):
                sizeof(AvatarSnapshot)+sizeof(AvatarDrawMatrices)+sizeof(AvatarDraw)+sizeof(AvatarDrawState)+sizeof(std::uint32_t);
            const auto vertexStride=post()?sizeof(GrassVertex):sizeof(AvatarVertex);
            const auto sourceBytes=pixels+std::uint64_t(last-first+1)*vertexStride+std::uint64_t(count)*sizeof(std::uint32_t)+
                metadata+sizeof(SkyTextureSnapshot)+14*sizeof(SkyTextureMip)+256;
            if(!mCollector.reserveReadback(pixels,sourceBytes)) { rejectPhysical("frame-source-readback-reservation"); return; }
            std::vector<AvatarVertex> vertices; std::vector<std::uint32_t> indices;
            if(!geometry(face,first,last,count,offset,body || post(),cloth,vertices,indices)) {
                rejectPhysical("source-geometry-mirror-or-index-range"); return;
            }
            for(const auto& value:vertices) {
                auto normal=value.normal;
                const auto finite=[](const auto& values) { return std::all_of(values.begin(),values.end(),[](float v){return std::isfinite(v);}); };
                if(!finite(value.position) || !finite(value.uv) || !finite(value.clothing) || !std::isfinite(value.weight) ||
                   !normalizeAvatarVector(normal) || ((body || post()) && !validAvatarWeight(value.weight)) || !validAvatarTransformedVertex(value,pose)) {
                    rejectPhysical("undefined-selected-source-attributes"); return;
                }
                if(post()) for(unsigned row=0;row<2;++row) {
                    const auto at=row*4;
                    if(!std::isfinite(animation[at]*value.uv[0]+animation[at+1]*value.uv[1]+animation[at+3])) {
                        rejectPhysical("undefined-post-texture-coordinate"); return;
                    }
                }
            }
            SkyTextureSnapshot image; std::array<GLint,4> swizzle{};
            if(!material(name,sampler,pixels,image,swizzle)) { rejectPhysical("source-material-capture"); return; }
            if(post()) {
                AlphaBlendDrawSource output; output.state=postState;
                for(unsigned channel=0;channel<4;++channel) output.state.textureSwizzle[channel]=static_cast<std::uint32_t>(swizzle[channel]);
                std::vector<GrassVertex> postVertices; postVertices.reserve(vertices.size());
                for(const auto& value:vertices) {
                    GrassVertex copied; copied.position=value.position; copied.normal=value.normal; copied.uv=value.uv;
                    copied.weights[0]=value.weight; copied.color={{255,255,255,255}}; postVertices.push_back(copied);
                }
                auto& raw=output.geometry; raw.resource=mIdentity.resource; raw.revision=mIdentity.generation;
                raw.vertices=postVertices.data(); raw.vertexCount=postVertices.size(); raw.indices=indices.data(); raw.indexCount=indices.size();
                raw.texture=&image; raw.textureMatrix=animation; raw.alphaCutoff=postState.minimumAlpha;
                if(!mCollector.postDraw(mCookie,mPhysical,output,postPose)) fail(mCollector.diagnostic().c_str()); else ++mOwned;
            } else {
                if(blended && !state.blendEnabled) ++mMaskedTransparent;
                AvatarDrawSource output; output.resource=mIdentity.resource; output.revision=mIdentity.generation;
                output.vertices=vertices.data(); output.vertexCount=vertices.size(); output.indices=indices.data(); output.indexCount=indices.size();
                output.texture=&image; output.state=state; output.body=body;
                for(unsigned channel=0;channel<4;++channel) output.state.textureSwizzle[channel]=static_cast<std::uint32_t>(swizzle[channel]);
                if(!mCollector.deferredDraw(mCookie,mPhysical,output,pose)) fail(mCollector.diagnostic().c_str());
                else {
                    ++mOwned;
                    // Diagnostic allocation failure only makes this evidence
                    // unavailable; it cannot cancel an admitted native source.
                    if(mVertexWitnessAvailable) {
                        try {
                            if(mVertexProjectionGL.size()<64) mVertexProjectionGL.push_back(vertexProjectionGL);
                            else { mVertexWitnessAvailable=false; mVertexProjectionGL.clear(); }
                        } catch(...) { mVertexWitnessAvailable=false; mVertexProjectionGL.clear(); }
                    }
                    if(mMaterialWitnessAvailable) {
                        try {
                            if(mMaterialObservations.size()<64) mMaterialObservations.push_back(materialObservation);
                            else { mMaterialWitnessAvailable=false; mMaterialObservations.clear(); }
                        } catch(...) { mMaterialWitnessAvailable=false; mMaterialObservations.clear(); }
                    }
                }
            }
        } catch(const std::exception& error) { if(mDiagnostic.empty()) mDiagnostic=error.what(); rejectPhysical("viewer-source-ownership-exception"); }
          catch(...) { rejectPhysical("viewer-source-ownership-exception"); }
    }
    void finish(bool maskComplete) {
        const bool continuousSource=FiredodoRenderBridge::getInstance().nativeImpostorContinuousSourceActive(mAvatar->getID(),mAvatar);
        bool submitted=false; ImpostorIdentity current; ImpostorCacheStamp currentStamp;
        ImpostorGenerationCensus ownedSourceCensus;
        const bool ticket=FiredodoRenderBridge::getInstance().nativeImpostorTicket(mAvatar->getID(),mAvatar,current,currentStamp);
        const bool attachmentComplete=mMaterialProfile?
            (mMaterialAttachment.owner(*mAvatar) && mMaterialSeen.size()+mFullbrightSeen[0].size()+mAlphaSeen[0][0].size()+mAlphaSeen[0][1].size()==mMaterialAttachment.draws.size() &&
             mFullbrightSeen[0].size()==mFullbrightSeen[1].size() && mAlphaSeen[0][0].size()==mAlphaSeen[1][0].size() &&
             mAlphaSeen[0][1].size()==mAlphaSeen[1][1].size()):mMeshProfile?
            (mMeshAttachment.owner(*mAvatar) && mMeshSeen.size()==mMeshAttachment.draws.size()):
            (mSimpleAttachment.owner(*mAvatar) && mSimpleSeen.size()==mSimpleAttachment.draws.size());
        if(!maskComplete || !target() || mPassOpen || !ticket || currentStamp!=mStamp || !attachmentComplete ||
           LLFrameTimer::getFrameCount()!=mFrame) fail("generation-final-mask-target-frame-or-ticket");
        if(mSimpleAttachment.roots.mixedFamilies()) {
            auto& bridge=FiredodoRenderBridge::getInstance();
            const bool allowed=mAvatar->isSelf()?bridge.nativeImpostorSelfMixedSourceAllowed(mAvatar->getID(),mAvatar):
                bridge.nativeImpostorWorldMixedSourceAllowed(mAvatar->getID(),mAvatar);
            if(!allowed) fail("generation-mixed-source-authorization-expired");
        }
        if(mIndexedSource && !indexedSourceAllowed()) fail("generation-indexed-source-authorization-expired");
        if(mSimpleAttachment.explicitOtherPerFacePrims &&
           !FiredodoRenderBridge::getInstance().nativeImpostorWorldPerFacePrimSourceAllowed(mAvatar->getID(),mAvatar))
            fail("generation-other-per-face-prim-depth-source-authorization-expired");
        if(mSimpleAttachment.explicitOtherMaskPerFacePrims &&
           !FiredodoRenderBridge::getInstance().nativeImpostorWorldMaskPerFacePrimSourceAllowed(mAvatar->getID(),mAvatar))
            fail("generation-other-mask-per-face-prim-depth-source-authorization-expired");
        mCensus.complete=!mFailed && !mMissing;
        ImpostorMeshSourcePacket mesh;
        if(mMeshProfile && (!mMeshCapture.finish(mesh) || !mMeshAttachment.owner(*mAvatar)))
            fail("generation-mesh-final-owned-source-or-census");
        ImpostorMaterialSourcePacket material;
        if(mMaterialProfile && (!mMaterialCapture.finish(material) || !mMaterialAttachment.owner(*mAvatar)))
            fail("generation-material-final-owned-source-or-census");
        if(mCollector.finish(current,mCookie,mCensus,mMeshProfile?&mesh:nullptr,mMaterialProfile?&material:nullptr) && !mFailed) {
            ImpostorGenerationSource source; ImpostorCacheStamp stamp;
            if(mCollector.take(source,stamp)) {
                if(source.indexedAttachment.enabled()!=mIndexedSource) fail("generation-indexed-source-packet-profile-changed");
                ownedSourceCensus=source.census;
                auto& bridge=FiredodoRenderBridge::getInstance();
                submitted=!mFailed && bridge.submitNativeImpostor(mAvatar->getID(),mAvatar,source,stamp);
                if(submitted && mMeshProfile) LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMeshSource SUBMITTED frame=" << mFrame
                    << " generation=" << mIdentity.generation << " physical=" << source.meshSource.census.physicalDraws
                    << " nativeRuns=" << source.meshSource.census.nativeRuns << " nodes=" << source.meshSource.census.nodeCount
                    << " crossNodePhysical=" << source.meshSource.census.crossNodePhysicalDraws
                    << " nodeMemberships=" << source.meshSource.census.physicalNodeMemberships
                    << " riggedRuns=" << source.meshSource.census.riggedRuns << " maskRuns=" << source.meshSource.census.maskRuns
                    << " systemAvatarDraws=" << source.meshSource.avatar.draws().size() << " GLAtlasUploads=0" << LL_ENDL;
                if(submitted && mMaterialProfile) LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMaterialSource SUBMITTED frame=" << mFrame
                    << " generation=" << mIdentity.generation << " physical=" << source.materialSource.census.physicalDraws
                    << " nativeRuns=" << source.materialSource.census.nativeRuns << " pbrRuns=" << source.materialSource.census.pbrRuns
                    << " legacyRuns=" << source.materialSource.census.legacyRuns
                    << " nodes=" << source.materialSource.census.nodeCount << " colorPlanes=" << mSourceColorPlanes
                    << " riggedRuns=" << source.materialSource.census.riggedRuns << " maskRuns=" << source.materialSource.census.maskRuns
                    << " systemAvatarDraws=" << source.materialSource.avatar.draws().size() << " GLAtlasUploads=0" << LL_ENDL;
                if(submitted && !mMeshProfile && !mMaterialProfile) bridge.observeNativeImpostorSourceGL(mAvatar->getID(),mAvatar,mIdentity,
                    source,mVertexProjectionGL,mMaterialObservations,mExtent.width,mExtent.height,{{mAvatar->mImpostor.getTexture(0),
                        mAvatar->mImpostor.getTexture(1),mAvatar->mImpostor.getTexture(2)}},mAvatar->mImpostor.getDepth());
            }
        }
        // The synchronous claim ends only after actual cache submission. A
        // later generation or departure cannot turn this into a valid success.
        FiredodoRenderBridge::getInstance().finishNativeImpostorContinuousSource(mAvatar->getID(),mAvatar,submitted);
        if(!continuousSource || !submitted) LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorCapture " << (submitted?"PASS":"FAIL")
            << " stage=finalize pass=" << static_cast<unsigned>(mPass)
            << " frame=" << mFrame << " sourceEpoch=" << mCollector.sourceEpoch() << " avatar=" << mIdentity.avatar
            << " resource=" << mIdentity.resource << " generation=" << mIdentity.generation
            << " physical=" << mPhysical << " owned=" << mOwned << " opaque=" << mCensus.opaqueBodyDraws
            << " rigid=" << mCensus.rigidEyeDraws << " blended=" << mCensus.transparentBodyDraws
            << " maskedTransparent=" << mMaskedTransparent
            << " post0=" << mCensus.postDeferredEyeDraws << " post1=" << mCensus.postDeferredRepeatEyeDraws
            << " unsupported=" << mCensus.unsupportedDraws << " attachments=" << mCensus.attachmentDraws
            << " simpleAttachmentDraws=" << mCensus.simpleAttachmentDraws
            << " alphaMaskAttachmentDraws=" << mCensus.alphaMaskAttachmentDraws
            << " attachmentFamily=" << (!mSimpleAttachment.roots.count?"none":
                mSimpleAttachment.roots.mixedFamilies()?(mAvatar->isSelf()?"mixed-self-simple-alpha-mask":"mixed-other-simple-alpha-mask"):
                mSimpleAttachment.requiresFamily(true)?"ordinary-alpha-mask":"opaque-simple")
            << " simpleAttachmentRoots=" << mSimpleAttachment.roots.count
            << " simpleAttachmentMeshRoots=" << mSimpleAttachment.roots.meshCount()
            << " ownedSimpleAttachmentMeshRoots=" << ownedSourceCensus.simpleAttachmentMeshRoots
            << " simpleAttachmentMeshDraws=" << ownedSourceCensus.simpleAttachmentMeshDraws
            << " simpleAttachmentMeshVertices=" << ownedSourceCensus.simpleAttachmentMeshVertices
            << " simpleAttachmentMeshIndices=" << ownedSourceCensus.simpleAttachmentMeshIndices
            << " missing=" << mMissing << " complete=" << mCensus.complete << " submitted=" << submitted
            << " sunShadowPermutation=" << mSunShadow << " contactShadows=" << mContactShadow
            << " contactDepthImageImports=0 sourceColorPlanes=" << mSourceColorPlanes
            << " ignoredSourceEmissivePlanes=" << (mSourceColorPlanes==4?1:0)
            << " depthCamera=" << mDepthCamera.enabled << " depthCameraMetadataOnly=1"
            << " GLAtlasUploads=0 mainCollectorChanged=0 reason=" << (mDiagnostic.empty()?mCollector.diagnostic():mDiagnostic) << LL_ENDL;
        if(!submitted) mCollector.cancel("viewer-generation-not-submitted");
    }
    void cancel(const char* reason) noexcept {
        try { mCollector.cancel(reason); } catch(...) {}
        if(mAvatar) FiredodoRenderBridge::getInstance().finishNativeImpostorContinuousSource(mAvatar->getID(),mAvatar,false);
    }
    void phaseFailure(const char* reason) { fail(reason); ++mMissing; }
};
}

inline thread_local std::unique_ptr<firedodo_impostor_viewer_detail::Attempt> firedodoActiveImpostorViewerCapture;
// Optional observation must never unwind the ordinary GL source render. The
// portable cancellation retains its first diagnostic where possible and drops
// only CPU capture ownership; no GL state is changed at these boundaries.
inline void firedodoCancelImpostorViewerCapture(const char* reason="viewer-capture-cancelled") noexcept {
    if(firedodoActiveImpostorViewerCapture) firedodoActiveImpostorViewerCapture->cancel(reason);
    firedodoActiveImpostorViewerCapture.reset();
}
inline bool firedodoBeginImpostorViewerCapture(LLVOAvatar* avatar,const firedodo_native::ImpostorIdentity& identity,
    const firedodo_native::ImpostorCacheStamp& stamp,firedodo_native::Id frame,
    firedodo_native::ImpostorGenerationCapture& armContext,bool outerValidated=true,LLCullResult* sourceCull=nullptr) noexcept {
    try {
        if(firedodoActiveImpostorViewerCapture) {
            firedodoCancelImpostorViewerCapture("overlapping-viewer-generation");
            armContext.cancel("overlapping-viewer-generation"); return false;
        }
        if(!avatar) return false;
        auto attempt=std::make_unique<firedodo_impostor_viewer_detail::Attempt>(avatar,identity,stamp,frame,armContext,sourceCull);
        const bool accepted=attempt->begin(outerValidated);
        firedodoActiveImpostorViewerCapture=std::move(attempt); return accepted;
    } catch(...) {
        firedodoCancelImpostorViewerCapture("viewer-attempt-allocation");
        try { armContext.cancel("viewer-attempt-allocation"); } catch(...) {}
        if(avatar) FiredodoRenderBridge::getInstance().finishNativeImpostorContinuousSource(avatar->getID(),avatar,false);
        return false;
    }
}
inline void firedodoImpostorViewerPhaseBegin(firedodo_native::ImpostorGenerationCapturePass pass,bool sourceReady=true,
    bool witnessedEmptyPost=false) noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        try { firedodoActiveImpostorViewerCapture->phaseBegin(pass,sourceReady,witnessedEmptyPost); }
        catch(...) { firedodoCancelImpostorViewerCapture("viewer-phase-input-exception"); }
    }
}
inline void firedodoImpostorViewerPhaseEnd() noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        try { firedodoActiveImpostorViewerCapture->phaseEnd(); }
        catch(...) { firedodoCancelImpostorViewerCapture("viewer-phase-end-exception"); }
    }
}
inline bool firedodoImpostorViewerSimplePhaseBegin(bool alphaMask=false) noexcept {
    if(!firedodoActiveImpostorViewerCapture) return false;
    try {
        if(!firedodoActiveImpostorViewerCapture->simpleRequired(alphaMask)) return false;
        firedodoActiveImpostorViewerCapture->phaseBegin(alphaMask?
            firedodo_native::ImpostorGenerationCapturePass::DeferredAlphaMask:firedodo_native::ImpostorGenerationCapturePass::DeferredSimple,true);
        return true;
    } catch(...) { firedodoCancelImpostorViewerCapture("viewer-simple-phase-exception"); return false; }
}
inline void firedodoCaptureImpostorSimpleAfterDraw(LLDrawInfo& draw) noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        try { firedodoActiveImpostorViewerCapture->afterSimpleDraw(draw); }
        catch(...) { firedodoCancelImpostorViewerCapture("viewer-simple-physical-observation-exception"); }
    }
}
inline bool firedodoImpostorViewerPbrPhaseBegin(bool alphaMask=false) noexcept {
    if(!firedodoActiveImpostorViewerCapture)return false;
    try {
        if(!firedodoActiveImpostorViewerCapture->pbrRequired(alphaMask))return false;
        firedodoActiveImpostorViewerCapture->phaseBegin(alphaMask?
            firedodo_native::ImpostorGenerationCapturePass::DeferredPbrMask:firedodo_native::ImpostorGenerationCapturePass::DeferredPbrOpaque,true);
        return true;
    }catch(...){firedodoCancelImpostorViewerCapture("viewer-pbr-phase-exception");return false;}
}
inline void firedodoCaptureImpostorPbrAfterDraw(LLDrawInfo& draw) noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        try {firedodoActiveImpostorViewerCapture->afterPbrDraw(draw);}
        catch(...){firedodoCancelImpostorViewerCapture("viewer-pbr-physical-observation-exception");}
    }
}
inline bool firedodoImpostorViewerLegacyPhaseBegin(unsigned pass) noexcept {
    if(!firedodoActiveImpostorViewerCapture)return false;
    try {
        if(!firedodoActiveImpostorViewerCapture->legacyRequired())return false;
        firedodoActiveImpostorViewerCapture->phaseBegin(firedodo_native::ImpostorGenerationCapturePass::DeferredLegacyMaterial,true,false,pass);
        return true;
    }catch(...){firedodoCancelImpostorViewerCapture("viewer-legacy-phase-exception");return false;}
}
inline bool firedodoImpostorViewerFullbrightPhaseBegin(bool masked,bool rigged,unsigned sweep) noexcept {
    if(!firedodoActiveImpostorViewerCapture)return false;
    try {
        if(!firedodoActiveImpostorViewerCapture->fullbrightRequired())return false;
        firedodoActiveImpostorViewerCapture->phaseBegin(firedodo_native::ImpostorGenerationCapturePass::FullbrightPost,true,false,
            sweep*4+(masked?2u:0u)+(rigged?1u:0u));return true;
    }catch(...){firedodoCancelImpostorViewerCapture("viewer-fullbright-post-phase-exception");return false;}
}
inline bool firedodoImpostorViewerAlphaPhaseBegin(bool rigged,unsigned sweep) noexcept {
    if(!firedodoActiveImpostorViewerCapture)return false;
    try {
        if(!firedodoActiveImpostorViewerCapture->alphaRequired())return false;
        firedodoActiveImpostorViewerCapture->phaseBegin(firedodo_native::ImpostorGenerationCapturePass::AlphaPost,true,false,sweep*2+(rigged?0u:1u));return true;
    }catch(...){firedodoCancelImpostorViewerCapture("viewer-alpha-post-phase-exception");return false;}
}
inline void firedodoCaptureImpostorAlphaAfterDraw(LLDrawInfo& draw,LLGLSLShader* shader) noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        try{firedodoActiveImpostorViewerCapture->observedAlphaDraw(draw,shader);}
        catch(...){firedodoCancelImpostorViewerCapture("viewer-alpha-post-physical-exception");}
    }
}
inline void firedodoCaptureImpostorLegacyAfterDraw(LLDrawInfo& draw,unsigned pass) noexcept {
    if(firedodoActiveImpostorViewerCapture){
        try{firedodoActiveImpostorViewerCapture->afterLegacyDraw(draw,pass);}
        catch(...){firedodoCancelImpostorViewerCapture("viewer-legacy-physical-observation-exception");}
    }
}
inline void firedodoCaptureImpostorViewerAfterDraw(LLViewerJointMesh& joint,LLFace& face,bool dummy,U32 first,U32 last,U32 count,U32 offset) noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        try { firedodoActiveImpostorViewerCapture->afterDraw(joint,face,dummy,first,last,count,offset); }
        catch(...) { firedodoCancelImpostorViewerCapture("viewer-physical-observation-exception"); }
    }
}
inline void firedodoImpostorViewerUnsupported(std::size_t count,const char* reason) noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        try { firedodoActiveImpostorViewerCapture->unsupported(count,reason); }
        catch(...) { firedodoCancelImpostorViewerCapture(reason?reason:"viewer-unsupported-observation-exception"); }
    }
}
inline void firedodoFinishImpostorViewerCapture(bool maskComplete) noexcept {
    if(firedodoActiveImpostorViewerCapture) {
        auto attempt=std::move(firedodoActiveImpostorViewerCapture);
        try { attempt->finish(maskComplete); }
        catch(...) { attempt->cancel("viewer-finalize-exception"); }
    }
}
