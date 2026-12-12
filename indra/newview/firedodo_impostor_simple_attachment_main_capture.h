#pragma once

#include "firedodo_impostor_simple_attachment_main.h"
#include "firedodo_impostor_simple_attachment_capture.h"
#include "firedodo_impostor_indexed_attachment_viewer_stream.h"
#include "firedodo_render_bridge.h"
#include "llframetimer.h"
#include "pipeline.h"

#include <array>
#include <cstdint>
#include <cstring>

extern bool gCubeSnapshot;

// A main-view native capture decision only. The caller invokes this observer
// AFTER its ordinary GL draw, and always executes that draw. Native source,
// shadows, probes, and normal non-self impostor classification stay untouched.
class FiredodoImpostorSimpleAttachmentMainCapture
{
    using Ticket=firedodo_native::ImpostorSimpleAttachmentMainTicket;
    using Range=firedodo_native::ImpostorSimpleAttachmentMainRange;
    using Status=firedodo_native::ImpostorSimpleAttachmentMainStatus;
    using Route=firedodo_native::ImpostorSimpleAttachmentMainRoute;
    firedodo_native::ImpostorSimpleAttachmentMainCapture mCapture;
    firedodo_impostor_viewer_detail::SimpleAttachmentSetProof mProof;
    Ticket mTicket;
    LLVOAvatar* mAvatar=nullptr;
    FiredodoImpostorSimpleAttachmentRoots mRoots;
    std::size_t mExamined=0,mUnsupported=0,mSourceDraws=0;
    bool mActive=false,mArmed=false,mFailed=false,mFinished=false;
    bool mPoolAlphaMask=false;
    const char* mReason="";

    void fail(const char* reason) noexcept {
        if(mFailed) return;
        mFailed=true; ++mUnsupported; mReason=reason;
        // Do not revoke the self owner here: later avatar GL passes must keep
        // the same route for the remainder of this already issued frame.
        try { FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(reason); } catch(...) {}
    }
    static Range range(const LLDrawInfo& draw,LLViewerObject* root=nullptr,std::size_t faces=0) {
        Range value;
        value.drawCookie=reinterpret_cast<std::uintptr_t>(&draw);
        value.bufferCookie=reinterpret_cast<std::uintptr_t>(draw.mVertexBuffer.get());
        value.attachmentCookie=reinterpret_cast<std::uintptr_t>(root);
        value.first=draw.mStart; value.last=draw.mEnd; value.offset=draw.mOffset; value.count=draw.mCount; value.faces=faces;
        return value;
    }
    bool rootsMatchTicket(const FiredodoImpostorSimpleAttachmentRoots& roots,const Ticket& ticket) const {
        if(!ticket.valid() || !roots.count || roots.count>roots.roots.size() ||
           roots.count!=ticket.rootCount() || !sameFiredodoImpostorSimpleAttachmentRoots(roots,mRoots) ||
           !sameFiredodoImpostorSimpleAttachmentRoots(roots,mProof.roots)) return false;
        std::size_t faces=0;
        for(std::size_t at=0;at<roots.roots.size();++at) {
            if(at>=roots.count) {
                if(roots.roots[at] || !roots.ids[at].isNull() || roots.faces[at] ||
                   roots.mesh[at]!=FiredodoImpostorSimpleAttachmentMeshStamp{} ||
                   ticket.attachmentCookies[at] || ticket.rootFaces[at]) return false;
                continue;
            }
            const auto* root=roots.roots[at]; const auto& proof=mProof.proofs[at];
            if(!root || ticket.attachmentCookies[at]!=reinterpret_cast<std::uintptr_t>(root) ||
               roots.alphaMask[at]!=(ticket.mixedFamilies?ticket.rootAlphaMask[at]:ticket.alphaMask) ||
               ticket.rootFaces[at]!=roots.faces[at] || root->getID()!=roots.ids[at] ||
               root->getNumTEs()!=roots.faces[at] || proof.root!=root || !proof.drawable ||
               static_cast<std::size_t>(proof.drawable->getNumFaces())!=roots.faces[at] || proof.draws.empty()) return false;
            faces+=roots.faces[at];
        }
        const bool indexed=mProof.draws.size()==1 && mProof.draws[0].indexed;
        if(indexed!=ticket.indexedAttachment || (indexed && ticket.nativeAttachmentRuns<2)) return false;
        return faces==ticket.expectedFaces;
    }
    static bool indicesOwned(const firedodo_impostor_viewer_detail::SimpleAttachmentProof::Draw& draw) {
        const auto* buffer=draw.buffer;
        if(!buffer || buffer->getIndicesType()!=GL_UNSIGNED_SHORT || buffer->getIndicesStride()!=sizeof(U16) ||
           !buffer->getMappedIndices() || draw.last<draw.first ||
           draw.first>=buffer->getNumVerts() || draw.last>=buffer->getNumVerts() ||
           draw.offset>buffer->getNumIndices() || draw.count>buffer->getNumIndices()-draw.offset ||
           (std::uint64_t(draw.offset)+draw.count)*sizeof(U16)>buffer->getIndicesSize()) return false;
        std::size_t checked=0;
        for(const auto& face:draw.faces) for(U32 at=0;at<face.indices;++at) {
            U16 element=0;
            std::memcpy(&element,buffer->getMappedIndices()+(std::size_t(face.offset)+at)*sizeof(U16),sizeof(element));
            if(element<draw.first || element>draw.last || element<face.first ||
               std::uint64_t(element)>=std::uint64_t(face.first)+face.vertices) return false;
            ++checked;
        }
        return checked==draw.count;
    }
public:
    explicit FiredodoImpostorSimpleAttachmentMainCapture(bool enabled,bool alphaMask=false) noexcept {
        mPoolAlphaMask=alphaMask;
        if(!enabled) return;
        try {
            if(LLPipeline::sReflectionRender || LLPipeline::sShadowRender || LLPipeline::sRenderingHUDs ||
               LLPipeline::sImpostorRender || gCubeSnapshot) return;
            auto& bridge=FiredodoRenderBridge::getInstance();
            std::size_t sourceDraws=0;
            bool explicitSelfPerFacePrims=false;
            const auto status=bridge.nativeImpostorSelfSimpleAttachmentMainTarget(mAvatar,mRoots,mTicket,sourceDraws,
                &explicitSelfPerFacePrims);
            if(status==Status::Inactive) return;
            // Both real pools execute their ordinary GL draws. Homogeneous
            // exclusion uses one pool; mixed exclusion spans both real pools.
            if(status==Status::Active && !mTicket.mixedFamilies && mTicket.alphaMask!=alphaMask) return;
            mActive=true;
            mSourceDraws=sourceDraws;
            if(status!=Status::Active) { fail("simple-main-target-rejected"); return; }
            if(!mAvatar || !mAvatar->isSelf() || !mTicket.valid() ||
               mTicket.mainFrame!=LLFrameTimer::getFrameCount() ||
               mTicket.avatarCookie!=reinterpret_cast<std::uintptr_t>(mAvatar) ||
               !mProof.build(*mAvatar,false,mTicket.mixedFamilies,mTicket.indexedAttachment,false,explicitSelfPerFacePrims) ||
               !mProof.owner(*mAvatar) || !rootsMatchTicket(mRoots,mTicket) ||
               !sourceDraws || sourceDraws>8 || sourceDraws!=mProof.draws.size()) {
                fail("simple-main-current-root-set-or-source-census"); return;
            }
            std::array<Range,8> ranges{}; std::size_t count=0;
            for(const auto& draw:mProof.draws) {
                auto* root=mProof.rootForDraw(draw.info);
                if(count>=ranges.size() || !root || !mProof.matches(draw) || !indicesOwned(draw)) {
                    fail("simple-main-owned-face-or-index-proof"); return;
                }
                ranges[count++]=range(*draw.info,root,draw.faces.size());
            }
            mArmed=mTicket.mixedFamilies?
                bridge.beginNativeImpostorSelfMixedAttachmentMain(mTicket,ranges.data(),count,alphaMask):
                mCapture.arm(mTicket,ranges.data(),count);
            if(!mArmed) fail(mTicket.mixedFamilies?"self-mixed-main-union-range-or-family-begin":mCapture.diagnostic());
        } catch(...) { mActive=true; fail("simple-main-observer-allocation-or-proof-exception"); }
    }
    bool captureAfterDraw(LLDrawInfo& draw,bool rigged) noexcept {
        if(!mActive) return true;
        ++mExamined;
        if(mFailed || !mArmed || mFinished) return false;
        try {
            if(!mAvatar || !mProof.owner(*mAvatar) || !rootsMatchTicket(mRoots,mTicket) ||
               LLFrameTimer::getFrameCount()!=mTicket.mainFrame) {
                fail("simple-main-physical-owner-or-frame-changed"); return false;
            }
            const auto* owned=mProof.find(&draw);
            auto* root=owned?mProof.rootForDraw(&draw):nullptr;
            if(owned && (!root || rigged || !mProof.matches(*owned) || !indicesOwned(*owned))) {
                fail("simple-main-physical-owned-face-or-index-changed"); return false;
            }
            if(owned && owned->indexed) {
                firedodo_impostor_viewer_detail::FiredodoIndexedAttachmentPalette palette;
                palette.expected=owned->palette;
                firedodo_native::AvatarDrawState state; firedodo_native::GrassDrawMatrices pose;
                std::array<float,16> animation{}; GLuint image=0,sampler=0; std::string diagnostic;
                if(!mTicket.indexedAttachment || !firedodo_impostor_viewer_detail::captureSimpleAttachmentState(
                    draw,state,pose,animation,image,sampler,diagnostic,mPoolAlphaMask,&palette) ||
                   !FiredodoRenderBridge::getInstance().nativeImpostorSelfIndexedMaterialMatches(
                       mAvatar->getID(),mAvatar,palette.images,palette.samplers)) {
                    fail("indexed-main-effective-palette-or-selector-changed"); return false;
                }
            }
            else if(owned) {
                firedodo_native::AvatarDrawState state; firedodo_native::GrassDrawMatrices pose;
                std::array<float,16> animation{}; GLuint image=0,sampler=0; std::string diagnostic;
                if(!firedodo_impostor_viewer_detail::captureSimpleAttachmentState(
                    draw,state,pose,animation,image,sampler,diagnostic,mPoolAlphaMask) ||
                   !FiredodoRenderBridge::getInstance().nativeImpostorSelfAttachmentMaterialMatches(
                       mAvatar->getID(),mAvatar,draw,mPoolAlphaMask,image,sampler)) {
                    fail("diffuse-main-effective-material-or-source-face-binding-changed"); return false;
                }
            }
            const auto observed=range(draw,root,owned?owned->faces.size():0);
            const auto route=mTicket.mixedFamilies?
                FiredodoRenderBridge::getInstance().observeNativeImpostorSelfMixedAttachmentMain(mTicket,observed):
                mCapture.observe(mTicket,observed,true);
            if(route==Route::Reject) { fail(mTicket.mixedFamilies?"self-mixed-main-physical-range-rejected":mCapture.diagnostic()); return false; }
            return route==Route::Capture;
        } catch(...) { fail("simple-main-physical-proof-exception"); return false; }
    }
    bool finish() noexcept {
        if(!mActive) return true;
        if(mFinished) { fail("simple-main-repeated-viewer-finish"); return false; }
        mFinished=true;
        try {
            auto& bridge=FiredodoRenderBridge::getInstance();
            LLVOAvatar* avatar=nullptr; FiredodoImpostorSimpleAttachmentRoots roots; Ticket current; std::size_t sourceDraws=0;
            const auto status=bridge.nativeImpostorSelfSimpleAttachmentMainTarget(avatar,roots,current,sourceDraws);
            if(status!=Status::Active || avatar!=mAvatar || !mAvatar || !mProof.owner(*mAvatar) ||
               !rootsMatchTicket(roots,current) ||
               sourceDraws!=mProof.draws.size() || !firedodo_native::sameImpostorSimpleAttachmentMainTicket(current,mTicket))
                fail("simple-main-final-owner-ticket-or-source-changed");
            if(!mFailed) for(const auto& draw:mProof.draws)
                if(!mProof.rootForDraw(draw.info) || !mProof.matches(draw) || !indicesOwned(draw)) {
                    fail("simple-main-final-face-or-index-changed"); break;
                }
            if(mTicket.mixedFamilies) {
                firedodo_native::ImpostorSimpleAttachmentMainStats stats;
                const auto progress=bridge.finishNativeImpostorSelfMixedAttachmentMain(mTicket,mPoolAlphaMask,mArmed && !mFailed,stats);
                using Progress=firedodo_native::ImpostorSimpleAttachmentMainProgress;
                const bool localComplete=!mFailed && progress!=Progress::Rejected;
                LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorMixedAttachmentMain "
                    << (progress==Progress::Complete?"PASS":progress==Progress::Pending?"PENDING":"FAIL")
                    << " stage=viewer frame=" << mTicket.mainFrame << " sourceFrame=" << mTicket.sourceFrame
                    << " alphaMask=" << mPoolAlphaMask << " localComplete=" << localComplete << " unionComplete=" << stats.complete
                    << " examined=" << stats.examined << " excluded=" << stats.excluded << " expected=" << stats.expected
                    << " familyCompletions=" << stats.familyCompletions[0] << ',' << stats.familyCompletions[1]
                    << " GLDrawsPreserved=1" << LL_ENDL;
                return localComplete && (mPoolAlphaMask?bridge.nativeTerrainSkyPresentationIncludesAlphaMask():
                    bridge.nativeTerrainSkyPresentationIncludesSimple());
            }
            const bool complete=mArmed && !mFailed && mCapture.finish(current);
            if(!complete && !mFailed) fail(mCapture.diagnostic());
            auto stats=mCapture.stats(); stats.examined=mExamined; stats.unsupported=(std::max)(stats.unsupported,mUnsupported);
            if(!mArmed) {
                stats.expected=mSourceDraws; stats.missing=mSourceDraws; stats.expectedFaces=mTicket.expectedFaces;
                stats.expectedRoots=mTicket.rootCount(); stats.expectedRootFaces=mTicket.rootFaces;
            }
            stats.complete=complete && !mFailed;
            bridge.completeNativeImpostorSelfSimpleAttachmentMain(mTicket,stats,mFailed?mReason:mCapture.diagnostic());
            LL_INFOS("Firedodo") << "#Firedodo# NativeImpostorSimpleAttachmentMain " << (stats.complete?"PASS":"FAIL")
                << " stage=viewer frame=" << mTicket.mainFrame << " sourceFrame=" << mTicket.sourceFrame
                << " generation=" << mTicket.identity.generation << " examined=" << stats.examined
                << " excluded=" << stats.excluded << " unrelated=" << stats.unrelated << " expected=" << stats.expected
                << " excludedFaces=" << stats.excludedFaces << " expectedFaces=" << stats.expectedFaces
                << " excludedRoots=" << stats.excludedRoots << " expectedRoots=" << stats.expectedRoots
                << " excludedRootFaces=" << stats.excludedRootFaces[0] << ',' << stats.excludedRootFaces[1]
                << " expectedRootFaces=" << stats.expectedRootFaces[0] << ',' << stats.expectedRootFaces[1]
                << " excludedRootDraws=" << stats.excludedRootDraws[0] << ',' << stats.excludedRootDraws[1]
                << " meshRoots=" << mRoots.meshCount()
                << " alphaMask=" << mTicket.alphaMask
                << " meshRootMask=" << ((!mRoots.mesh[0].asset.isNull()?1u:0u)|(!mRoots.mesh[1].asset.isNull()?2u:0u))
                << " missing=" << stats.missing << " unsupported=" << stats.unsupported << " complete=" << stats.complete
                << " GLDrawsPreserved=1 sourceCaptureChanged=0 reason=" << (mFailed?mReason:mCapture.diagnostic()) << LL_ENDL;
            return stats.complete && (mTicket.alphaMask?bridge.nativeTerrainSkyPresentationIncludesAlphaMask():
                bridge.nativeTerrainSkyPresentationIncludesSimple());
        } catch(...) { fail("simple-main-final-proof-exception"); return false; }
    }
};
