// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_cache_policy.h"
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
// Source deferred pool passes0/1 are rigid/body. Pass2 has no linked shader
// and executes no physical geometry. The two post invocations are separate:
// the legacy source avatar route resets its RGB mask and writes depth in both.
// An explicitly witnessed empty pair represents a corrected viewer route that
// executes neither post draw; missing observations are never inferred as empty.
enum class ImpostorGenerationCapturePass { DeferredRigid, DeferredBody, DeferredNoop, Post0, Post1, DeferredSimple, DeferredAlphaMask, DeferredPbrOpaque, DeferredPbrMask, DeferredLegacyMaterial, FullbrightPost, AlphaPost };

// Build owned camera metadata from the actual installed GL matrix stacks.
// This is a CPU metadata conversion, not a rendered-image observation. Both
// source and main capture use this boundary so clip depth is remapped once.
// Anchor names the physical avatar render position. Animated bounds offsets
// remain represented by the owned source camera and the current emitted quad.
inline bool makeImpostorDepthCameraFromOpenGL(Id frame,Extent extent,
    const std::array<float,16>& projectionGL,const std::array<float,16>& viewGL,
    const std::array<double,3>& coordinateOrigin,const std::array<float,3>& anchor,
    ImpostorDepthCamera& output,const std::array<float,16>* linkedNativeMvp=nullptr)
{
    ImpostorDepthCamera candidate; candidate.enabled=true; candidate.frame=frame; candidate.extent=extent;
    candidate.coordinateOrigin=coordinateOrigin; candidate.anchor=anchor;
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
        candidate.projection[row*4+column]=projectionGL[column*4+row];
        candidate.view[row*4+column]=viewGL[column*4+row];
    }
    for(unsigned column=0;column<4;++column)
        candidate.projection[8+column]=.5f*(candidate.projection[8+column]+candidate.projection[12+column]);
    if(!candidate.validFor(frame,extent) || (linkedNativeMvp &&
       !impostorDepthMatrixMatches(impostorDepthMultiply(candidate.projection,candidate.view),*linkedNativeMvp))) return false;
    output=candidate; return true;
}
inline bool impostorDepthQuadCenterMatchesCorners(const ImpostorDepthCamera& camera,
    const std::array<float,3>& expectedCenter,const std::array<float,3>& first,
    const std::array<float,3>& opposite)
{
    if(!camera.enabled || !camera.valid()) return false;
    for(unsigned lane=0;lane<3;++lane) {
        const double centre=(double(first[lane])+opposite[lane])*.5;
        const double expected=expectedCenter[lane];
        const double scale=(std::max)({1.0,std::abs(centre),std::abs(expected)});
        if(!std::isfinite(centre) || !std::isfinite(expected) || std::abs(centre-expected)>
            64.0*std::numeric_limits<float>::epsilon()*scale) return false;
    }
    return true;
}
inline bool impostorDepthAnchorMatchesCorners(const ImpostorDepthCamera& camera,
    const std::array<float,3>& first,const std::array<float,3>& opposite)
{
    return impostorDepthQuadCenterMatchesCorners(camera,camera.anchor,first,opposite);
}

struct ImpostorGenerationCaptureLimits
{
    std::size_t maxAttempts=8,maxLineages=256,maxDeferredDraws=64,maxPostDraws=64;
    std::size_t maxVertices=1024*1024,maxIndices=3*1024*1024;
    std::uint64_t maxTextureBytes=64ull*1024*1024,maxOwnedSourceBytes=128ull*1024*1024;
    // Frozen source-world banks have their own cumulative frame reservation.
    // Keep ordinary avatar/material quotas unchanged and refuse oversized
    // world banks before ownership/material reads.
    std::uint64_t maxShadowSourceBytes=192ull*1024*1024;
    bool valid() const {
        return maxAttempts && maxAttempts<=8 && maxLineages && maxLineages<=256 &&
            maxDeferredDraws && maxDeferredDraws<=AvatarSnapshot::maxDraws &&
            maxPostDraws && maxPostDraws<=ImpostorAvatarAlphaPass::maxDraws &&
            maxVertices && maxVertices<=AvatarSnapshot::maxVertices &&
            maxIndices && maxIndices<=AvatarSnapshot::maxIndices && maxTextureBytes && maxOwnedSourceBytes &&
            maxShadowSourceBytes && maxShadowSourceBytes<=192ull*1024*1024;
    }
};

struct ImpostorGenerationCaptureFlags
{
    bool previewAvatar=false,forProfile=false,specificAttachment=false;
    bool muted=false,tooComplex=false,rlvSilhouette=false;
    // Count attached objects conservatively, independently of their current
    // visibility. This prerequisite cannot certify a partial system avatar.
    std::size_t attachmentDraws=0,unsupportedDraws=0;
    // At most two certified viewer roots, never native resource identities.
    // The nonzero prefix is canonical; holes and repeated roots reject.
    std::array<std::uintptr_t,2> approvedSimpleAttachmentCookies{};
    std::array<bool,2> approvedSimpleAttachmentMeshRoots{};
    // Frozen executed shader family for each approved root. Cutoff/texture
    // alpha are material data and never grant admission to the MASK phase.
    std::array<bool,2> approvedSimpleAttachmentAlphaMaskRoots{};
    std::size_t approvedSimpleAttachmentCount() const {
        return approvedSimpleAttachmentCookies[0]?(approvedSimpleAttachmentCookies[1]?2u:1u):0u;
    }
    // Separate owned mesh transaction; it grants no legacy root permissions.
    bool meshProfile=false,meshSimple=false,meshMask=false;
    bool materialProfile=false,materialSimple=false,materialPbrOpaque=false,materialPbrMask=false,materialMask=false,materialLegacy=false,materialFullbright=false,materialAlpha=false;
    bool valid() const {
        if(materialProfile) return !meshProfile && !meshSimple && !meshMask && !previewAvatar && !forProfile &&
            !specificAttachment && !muted && !tooComplex && !rlvSilhouette && !unsupportedDraws &&
            attachmentDraws && attachmentDraws<=128 && (materialPbrOpaque || materialPbrMask || materialLegacy || materialFullbright || materialAlpha) &&
            approvedSimpleAttachmentCookies==std::array<std::uintptr_t,2>{} &&
            approvedSimpleAttachmentMeshRoots==std::array<bool,2>{} &&
            approvedSimpleAttachmentAlphaMaskRoots==std::array<bool,2>{};
        if(materialSimple || materialPbrOpaque || materialPbrMask || materialMask || materialLegacy || materialFullbright || materialAlpha) return false;
        if(meshProfile) return !previewAvatar && !forProfile && !specificAttachment && !muted && !tooComplex &&
            !rlvSilhouette && !unsupportedDraws && attachmentDraws && attachmentDraws<=128 && (meshSimple||meshMask) &&
            approvedSimpleAttachmentCookies==std::array<std::uintptr_t,2>{} &&
            approvedSimpleAttachmentMeshRoots==std::array<bool,2>{} &&
            approvedSimpleAttachmentAlphaMaskRoots==std::array<bool,2>{};
        if(meshSimple||meshMask) return false;
        return !previewAvatar && !forProfile && !specificAttachment && !muted && !tooComplex &&
            !rlvSilhouette && !unsupportedDraws &&
            attachmentDraws==approvedSimpleAttachmentCount() &&
            (!approvedSimpleAttachmentMeshRoots[0] || approvedSimpleAttachmentCookies[0]) &&
            (!approvedSimpleAttachmentMeshRoots[1] || approvedSimpleAttachmentCookies[1]) &&
            (!approvedSimpleAttachmentAlphaMaskRoots[0] || approvedSimpleAttachmentCookies[0]) &&
            (!approvedSimpleAttachmentAlphaMaskRoots[1] || approvedSimpleAttachmentCookies[1]) &&
            (!approvedSimpleAttachmentCookies[1] ||
             (approvedSimpleAttachmentCookies[0] && approvedSimpleAttachmentCookies[0]!=approvedSimpleAttachmentCookies[1]));
    }
};

struct ImpostorGenerationPostInputs
{
    TerrainLightingParameters lighting;
    bool hasAtmosphere=false,hasPbr=false,hasSpatialProbes=false;
    AlphaBlendAtmosphereParameters atmosphere;
    TerrainPbrLightingSnapshot pbr;
    AlphaProbeSnapshot spatial;
    ImpostorModernSourceNativeInputs nativeInputs;
    bool directionalShadowPermutation=false;
    std::shared_ptr<const DirectionalShadowRenderer> shadows;
    std::shared_ptr<const DirectionalShadowSnapshot> shadowCasters;
    ImpostorDirectionalShadowBankLease shadowBankLease;
    DirectionalShadowParameters shadowParameters;
    std::array<float,2> shadowScreenResolution{};
    ImpostorContactShadowParameters contact;
    bool valid(Id frame) const {
        const auto* nativeMetadata=nativeInputs.empty()?nullptr:&nativeInputs.metadata();
        return validImpostorCacheId(frame) && lighting.valid() && lighting.preExposure==1.f &&
            (lighting.classicMode!=0.f || (hasPbr && pbr.hasEnvironment())) &&
            (!hasAtmosphere || atmosphere.valid()) && (!hasPbr || pbr.validFor(frame,nativeMetadata)) &&
            (nativeInputs.empty() || (lighting.classicMode==0.f && hasPbr && !hasSpatialProbes &&
                nativeInputs.validFor(frame,pbr))) &&
            (!hasSpatialProbes || (lighting.classicMode==0.f && hasPbr && pbr.probesEnabled &&
                spatial.validFor(frame) && spatial.environmentTransform()==pbr.environmentTransform)) && contact.valid() &&
            (!contact.enabled || (directionalShadowPermutation && shadowParameters.enabled)) &&
            (shadowBankLease.empty() || (shadowBankLease.valid() && shadowBankLease.snapshot()==shadowCasters.get())) &&
            validImpostorDirectionalShadowInputs(frame,directionalShadowPermutation,shadowCasters,
                shadowParameters,shadowScreenResolution,shadows,shadowBankLease);
    }
};

struct ImpostorGenerationCaptureStats
{
    std::size_t attempts=0,physicalDraws=0,deferredDraws=0,simpleAttachmentDraws=0;
    std::array<std::size_t,2> postDraws{};
    std::size_t vertices=0,indices=0;
    std::uint64_t textureBytes=0,ownedSourceBytes=0;
    std::uint64_t frameTextureBytes=0,frameSourceBytes=0;
    std::uint64_t ownedShadowSourceBytes=0,frameShadowSourceBytes=0;
    bool armed=false,active=false,ready=false,failed=false;
};

// Pure CPU collector for a dedicated EARLY frame arm. It never queries GL,
// initializes a native device, changes the main capture guard or imports an
// impostor framebuffer image. The viewer adapter must census every executed
// draw before accepting its shader/mesh, capture effective linked state while
// still bound, and call rejectDraw on every unsupported or failed observation.
// Material texture inputs are deep-owned at each actual physical draw.
//
// One newer arm permits at most8 sequential attempts, including rejections.
// A ticket is spent on begin, even when its flags or later capture fail. Source
// epochs are independent monotonic serials, never frame/backend/pointer IDs.
// All5 source phases and a complete external census are mandatory. A returned
// source can be taken once; caller revalidates its current registry ticket at
// submission. No caller-owned geometry/material pointers survive append.
class ImpostorGenerationCapture
{
    struct DeferredOwned { AvatarSnapshot snapshot; AvatarDrawMatrices pose; };
    struct SimpleOwned { GrassSnapshot snapshot; GrassDrawMatrices pose; AvatarDrawState state; bool mesh=false,alphaMask=false; };
    struct PostOwned { AlphaBlendSnapshot snapshot; GrassDrawMatrices pose; };
    struct ResourceOwner { Id resource=0,avatar=0; };
    std::vector<ImpostorIdentity> mSpent;
    std::vector<ResourceOwner> mResources;
    std::vector<DeferredOwned> mDeferred;
    std::vector<SimpleOwned> mSimple;
    ImpostorIndexedAttachmentBatch mIndexedAttachment;
    std::array<std::uintptr_t,2> mSimpleAttachmentCookies{};
    std::array<bool,2> mSimpleAttachmentMeshRoots{};
    std::array<bool,2> mSimpleAttachmentAlphaMaskRoots{};
    std::array<std::size_t,2> mSimpleAttachmentRootDraws{};
    std::size_t mSimpleCount=0;
    bool mSimpleDone=false,mAlphaMaskDone=false;
    bool mMeshProfile=false,mMeshSimple=false,mMeshMask=false;
    std::size_t mMeshPhysical=0,mMeshMaskPhysical=0,mMeshNodes=0;
    bool mMaterialProfile=false;
    std::array<bool,4> mMaterialFamilies{},mMaterialDone{};
    std::array<std::size_t,4> mMaterialPhysical{};
    std::size_t mMaterialNodes=0;
    bool mMaterialLegacy=false;
    unsigned mLegacyPass=0,mNextLegacyPass=0;
    std::array<std::size_t,24> mLegacyPhysical{};
    bool mMaterialFullbright=false;
    unsigned mFullbrightPhase=0,mNextFullbrightPhase=0;
    std::array<std::size_t,8> mFullbrightPhysical{},mFullbrightRuns{},mFullbrightMemberships{};
    bool mMaterialAlpha=false;
    unsigned mAlphaPhase=0,mNextAlphaPhase=0;
    std::array<std::size_t,4> mAlphaPhysical{},mAlphaRuns{},mAlphaMemberships{};
    std::array<std::vector<PostOwned>,2> mPost;
    std::array<ImpostorGenerationPostInputs,2> mPostInputs;
    ImpostorModernSourceNativeInputs mMaterialNativeInputs;
    std::array<bool,2> mEmptyPost{};
    const DirectionalShadowSnapshot* mShadowInputBank=nullptr;
    std::shared_ptr<const DirectionalShadowSnapshot> mOwnedShadowBank;
    ImpostorDirectionalShadowBankLease mOwnedShadowBankLease;
    ImpostorGenerationSource mOutput;
    ImpostorDepthCamera mDepthCamera;
    ImpostorGenerationCaptureLimits mLimits;
    ImpostorIdentity mIdentity;
    ImpostorCacheStamp mStamp;
    Extent mExtent;
    std::uintptr_t mCookie=0;
    Id mFrame=0,mLastFrame=0,mBackend=0,mLastBackend=0,mEpoch=0,mNextEpoch=1;
    std::size_t mAttempts=0,mPhysical=0,mPassDraws=0,mNextPass=0,mVertices=0,mIndices=0;
    std::size_t mDeferredCount=0;
    std::array<std::size_t,2> mPostCounts{};
    std::uint64_t mTextureBytes=0,mOwnedBytes=0;
    std::uint64_t mFrameTextureBytes=0,mFrameSourceBytes=0,mAttemptReadBytes=0;
    std::uint64_t mOwnedShadowSourceBytes=0,mFrameShadowSourceBytes=0;
    std::uint64_t mMaterialCredit=0,mSourceCredit=0;
    std::uint64_t mPostInputSourceCredit=0;
    bool mPostInputReserved=false;
    bool mArmed=false,mActive=false,mReady=false,mFailed=false,mPassOpen=false,mTransparentSeen=false;
    ImpostorGenerationCapturePass mPass=ImpostorGenerationCapturePass::DeferredRigid;
    std::string mDiagnostic;

    bool fail(const char* reason) {
        if(!mFailed) {
            mFailed=true;
            try { mDiagnostic=reason?reason:"capture-rejected"; } catch(...) { mDiagnostic.clear(); }
        }
        return false;
    }
    void clearWork() {
        mDeferred.clear(); mSimple.clear(); mIndexedAttachment={}; mSimpleAttachmentCookies={}; mSimpleAttachmentMeshRoots={};
        mSimpleAttachmentAlphaMaskRoots={}; mSimpleAttachmentRootDraws={}; mSimpleDone=mAlphaMaskDone=false;
        mMeshProfile=mMeshSimple=mMeshMask=false;mMeshPhysical=mMeshMaskPhysical=mMeshNodes=0;
        mMaterialProfile=false;mMaterialFamilies={};mMaterialDone={};mMaterialPhysical={};mMaterialNodes=0;
        mMaterialLegacy=false;mLegacyPass=mNextLegacyPass=0;mLegacyPhysical={};
        mMaterialFullbright=false;mFullbrightPhase=mNextFullbrightPhase=0;
        mFullbrightPhysical={};mFullbrightRuns={};mFullbrightMemberships={};
        mMaterialAlpha=false;mAlphaPhase=mNextAlphaPhase=0;
        mAlphaPhysical={};mAlphaRuns={};mAlphaMemberships={};
        for(auto& pass:mPost) pass.clear(); mPostInputs={}; mMaterialNativeInputs={}; mEmptyPost={}; mDepthCamera={};
        mShadowInputBank=nullptr; mOwnedShadowBank.reset(); mOwnedShadowBankLease={};
        mOwnedShadowSourceBytes=0; mOwnedBytes=0;
        mPostInputSourceCredit=0; mPostInputReserved=false;
    }
    bool declaredEmptyPost() const {
        return mPassOpen && ((mPass==ImpostorGenerationCapturePass::Post0 && mEmptyPost[0]) ||
            (mPass==ImpostorGenerationCapturePass::Post1 && mEmptyPost[1]));
    }
    bool hasSimpleAttachmentFamily(bool alphaMask) const {
        if(mMaterialProfile) return mMaterialFamilies[alphaMask?3:0];
        if(mMeshProfile) return alphaMask?mMeshMask:mMeshSimple;
        for(std::size_t root=0;root<mSimpleAttachmentCookies.size();++root)
            if(mSimpleAttachmentCookies[root] && mSimpleAttachmentAlphaMaskRoots[root]==alphaMask) return true;
        return false;
    }
    bool attachmentPrefixesComplete() const {
        if(mMaterialProfile) {
            if(mMaterialLegacy && mNextLegacyPass!=24)return false;
            for(std::size_t at=0;at<4;++at) if(mMaterialFamilies[at] && !mMaterialDone[at]) return false;
            return true;
        }
        return (!hasSimpleAttachmentFamily(false) || mSimpleDone) &&
            (!hasSimpleAttachmentFamily(true) || mAlphaMaskDone);
    }
    static int materialFamily(ImpostorGenerationCapturePass pass) {
        switch(pass) {
        case ImpostorGenerationCapturePass::DeferredSimple:return 0;
        case ImpostorGenerationCapturePass::DeferredPbrOpaque:return 1;
        case ImpostorGenerationCapturePass::DeferredPbrMask:return 2;
        case ImpostorGenerationCapturePass::DeferredAlphaMask:return 3;
        default:return -1;
        }
    }
    bool physical(std::uintptr_t cookie,Id serial) {
        if(!mActive || !mPassOpen) return fail("draw-outside-active-pass");
        if(cookie!=mCookie || !cookie) return fail("draw-avatar-lifetime-mismatch");
        if(!validImpostorCacheId(serial) || serial!=std::uint64_t(mPhysical)+1)
            return fail("physical-draw-order-or-gap");
        ++mPhysical; ++mPassDraws;
        if(declaredEmptyPost()) return fail("physical-draw-in-declared-empty-post");
        return true;
    }
    bool spend(const ImpostorIdentity& identity) {
        auto prior=mSpent.end();
        for(auto at=mSpent.begin();at!=mSpent.end();++at) if(at->avatar==identity.avatar) { prior=at; break; }
        if(prior!=mSpent.end() && (identity.resource<prior->resource || identity.generation<=prior->generation ||
           identity.backend<prior->backend)) return fail("replayed-or-old-avatar-ticket");
        bool resourceKnown=false;
        for(const auto& owner:mResources) if(owner.resource==identity.resource) {
            if(owner.avatar!=identity.avatar) return fail("resource-ticket-avatar-alias");
            resourceKnown=true; break;
        }
        if((prior==mSpent.end() && mSpent.size()>=mLimits.maxLineages) ||
           (!resourceKnown && mResources.size()>=mLimits.maxLineages)) return fail("ticket-lineage-limit");
        // Bookkeeping is allocated before ownership of any source draw. Both
        // bounded vectors preserve tombstones across cancellation/frame arms.
        if(!resourceKnown) mResources.push_back({identity.resource,identity.avatar});
        if(prior==mSpent.end()) mSpent.push_back(identity); else *prior=identity;
        return true;
    }
    bool geometryFits(std::size_t vertices,std::size_t indices,std::uint64_t textureBytes,std::uint64_t bytes) {
        const auto materialAdded=textureBytes>mMaterialCredit?textureBytes-mMaterialCredit:0;
        const auto sourceAdded=bytes>mSourceCredit?bytes-mSourceCredit:0;
        return vertices<=mLimits.maxVertices-mVertices && indices<=mLimits.maxIndices-mIndices &&
            textureBytes<=mLimits.maxTextureBytes-mTextureBytes && bytes<=mLimits.maxOwnedSourceBytes-mOwnedBytes &&
            materialAdded<=remainingMaterialBytes() && sourceAdded<=remainingSourceBytes();
    }
    void charge(std::uint64_t materialBytes,std::uint64_t sourceBytes) {
        const auto materialUsed=(std::min)(materialBytes,mMaterialCredit);
        const auto sourceUsed=(std::min)(sourceBytes,mSourceCredit);
        mMaterialCredit-=materialUsed; mSourceCredit-=sourceUsed;
        mFrameTextureBytes+=materialBytes-materialUsed; mAttemptReadBytes+=materialBytes-materialUsed;
        mFrameSourceBytes+=sourceBytes-sourceUsed;
    }
    static bool textureBytes(const SkyTextureSnapshot& texture,std::uint64_t& bytes) {
        bytes=0;
        for(const auto& mip:texture.mips) {
            if(mip.bytes.size()>(std::numeric_limits<std::uint64_t>::max)()-bytes) return false;
            bytes+=mip.bytes.size();
        }
        return true;
    }
    static bool postInputBytes(const ImpostorGenerationPostInputs& inputs,std::uint64_t& bytes) {
        impostor_cache_detail::SourceByteCounter count;
        if(!count.add(sizeof(inputs)) || !count.add(inputs.nativeInputs.retainedCpuBytes()) ||
           !count.texture(inputs.pbr.brdf) || !count.texture(inputs.pbr.legacyLightFunc) ||
           !count.probe(inputs.pbr.radiance) || !count.probe(inputs.pbr.irradiance) || !count.spatial(inputs.spatial)) return false;
        bytes=count.value; return true;
    }
    GrassIdentity snapshotIdentity() const { return {mFrame,mEpoch,mIdentity.resource,mIdentity.generation}; }
    static AvatarDrawSource deferredSource(const DeferredOwned& owned) {
        const auto& packet=owned.snapshot; const auto& draw=packet.draws()[0];
        AvatarDrawSource source; source.resource=draw.resource; source.revision=draw.revision;
        source.vertices=packet.vertices().data()+draw.firstVertex; source.vertexCount=draw.vertexCount;
        source.indices=packet.indices().data()+draw.firstIndex; source.indexCount=draw.indexCount;
        source.texture=&packet.textures()[draw.textureIndex]; source.state=packet.states()[0]; source.body=draw.body;
        return source;
    }
    static GrassDrawSource simpleSource(const SimpleOwned& owned) {
        const auto& packet=owned.snapshot; const auto& draw=packet.draws()[0];
        GrassDrawSource source; source.resource=draw.resource; source.revision=draw.revision;
        source.vertices=packet.vertices().data()+draw.firstVertex; source.vertexCount=draw.vertexCount;
        source.indices=packet.indices().data()+draw.firstIndex; source.indexCount=draw.indexCount;
        source.texture=&packet.textures()[draw.textureIndex]; source.model=draw.model;
        source.textureMatrix=draw.textureMatrix; source.alphaCutoff=draw.alphaCutoff; source.skinned=draw.skinned;
        return source;
    }
    static AlphaBlendDrawSource postSource(const PostOwned& owned) {
        const auto& packet=owned.snapshot; const auto& geometry=packet.geometry(); const auto& draw=geometry.draws()[0];
        AlphaBlendDrawSource source; auto& value=source.geometry;
        value.resource=draw.resource; value.revision=draw.revision;
        value.vertices=geometry.vertices().data()+draw.firstVertex; value.vertexCount=draw.vertexCount;
        value.indices=geometry.indices().data()+draw.firstIndex; value.indexCount=draw.indexCount;
        value.texture=&geometry.textures()[draw.textureIndex]; value.model=draw.model;
        value.textureMatrix=draw.textureMatrix; value.alphaCutoff=draw.alphaCutoff; value.skinned=draw.skinned;
        source.state=packet.states()[0]; return source;
    }
    static bool sameCensus(const ImpostorGenerationCensus& a,const ImpostorGenerationCensus& b) {
        // Mesh labels are not an external completeness oracle. Only the
        // frozen root flags and successfully owned packets derive that subset.
        return a.complete && !a.silhouette && !a.unsupportedDraws && !a.transparentDraws && !a.attachmentDraws &&
            a.simpleAttachmentDraws==b.simpleAttachmentDraws &&
            a.alphaMaskAttachmentDraws==b.alphaMaskAttachmentDraws &&
            a.opaqueBodyDraws==b.opaqueBodyDraws && a.rigidEyeDraws==b.rigidEyeDraws &&
            a.transparentBodyDraws==b.transparentBodyDraws && a.postDeferredEyeDraws==b.postDeferredEyeDraws &&
            a.postDeferredRepeatEyeDraws==b.postDeferredRepeatEyeDraws;
    }
public:
    explicit ImpostorGenerationCapture(Id firstEpoch=1):mNextEpoch(firstEpoch) {}
    ImpostorGenerationCapture(const ImpostorGenerationCapture&)=delete;
    ImpostorGenerationCapture& operator=(const ImpostorGenerationCapture&)=delete;
    bool arm(Id frame,Id backend,const ImpostorGenerationCaptureLimits& limits=ImpostorGenerationCaptureLimits{}) {
        // Reaching a newer viewer frame expires the old window even if this
        // attempted new arm cannot pass its backend/limit/allocation checks.
        if(validImpostorCacheId(frame) && frame>mLastFrame && mArmed) disarm();
        if(!validImpostorCacheId(frame) || !validImpostorCacheId(backend) || frame<=mLastFrame ||
           backend<mLastBackend || !limits.valid()) return false;
        try {
            // Limits may be tightened but cannot recycle retained tombstones.
            if(mSpent.size()>limits.maxLineages || mResources.size()>limits.maxLineages) return false;
            mSpent.reserve(limits.maxLineages); mResources.reserve(limits.maxLineages);
            cancel("frame-rearmed"); mLimits=limits; mFrame=mLastFrame=frame; mBackend=mLastBackend=backend;
            mAttempts=0; mFrameTextureBytes=mFrameSourceBytes=mFrameShadowSourceBytes=0;
            mArmed=true; mFailed=false; mDiagnostic.clear(); return true;
        }
        catch(...) { return false; }
    }
    bool begin(const ImpostorIdentity& identity,std::uintptr_t lifetimeCookie,const ImpostorCacheStamp& stamp,
        Extent extent,const ImpostorGenerationCaptureFlags& flags=ImpostorGenerationCaptureFlags{},
        const ImpostorDepthCamera* depthCamera=nullptr)
    {
        if(!mArmed || mActive || mReady) return false;
        if(mAttempts>=mLimits.maxAttempts) { mDiagnostic="frame-attempt-limit"; return false; }
        ++mAttempts; clearWork(); mOutput={}; mFailed=false; mPassOpen=false;
        mPhysical=mPassDraws=mNextPass=mVertices=mIndices=0; mTextureBytes=0; mTransparentSeen=false;
        mDeferredCount=mSimpleCount=0; mPostCounts={}; mAttemptReadBytes=mMaterialCredit=mSourceCredit=0;
        mIdentity=identity; mStamp=stamp; mCookie=lifetimeCookie; mExtent=extent; mDiagnostic.clear(); mEpoch=0;
        mMeshProfile=flags.meshProfile;mMeshSimple=flags.meshSimple;mMeshMask=flags.meshMask;
        mMeshNodes=mMeshProfile?flags.attachmentDraws:0;
        mMaterialProfile=flags.materialProfile;
        mMaterialFamilies={{flags.materialSimple,flags.materialPbrOpaque,flags.materialPbrMask,flags.materialMask}};
        mMaterialNodes=mMaterialProfile?flags.attachmentDraws:0;
        mMaterialLegacy=flags.materialLegacy;
        mMaterialFullbright=flags.materialFullbright;
        mMaterialAlpha=flags.materialAlpha;
        // Every consumed attempt gets its own epoch, even if rejected. Never
        // rewind it after take, cancel, GL reset or a new native backend.
        if(!validImpostorCacheId(mNextEpoch)) return fail("source-epoch-exhausted");
        mEpoch=mNextEpoch++;
        if(!identity.valid() || identity.backend!=mBackend || !lifetimeCookie || !stamp.valid() ||
           !extent.width || !extent.height || extent.width>512 || extent.height>512) return fail("invalid-avatar-ticket-or-extent");
        try {
            if(!spend(identity)) return false;
            if(!flags.valid()) return fail("unsupported-avatar-generation-variant-or-attachments");
            mSimpleAttachmentCookies=flags.approvedSimpleAttachmentCookies;
            mSimpleAttachmentMeshRoots=flags.approvedSimpleAttachmentMeshRoots;
            mSimpleAttachmentAlphaMaskRoots=flags.approvedSimpleAttachmentAlphaMaskRoots;
            if(depthCamera) {
                if(!depthCamera->enabled || !depthCamera->validFor(mFrame,mExtent))
                    return fail("invalid-source-depth-camera-frame-or-metadata");
                mDepthCamera=*depthCamera;
            }
            mActive=true; return true;
        }
        catch(...) { return fail("ticket-bookkeeping-allocation"); }
    }
    bool beginPass(ImpostorGenerationCapturePass pass,const ImpostorGenerationPostInputs* inputs=nullptr,
        bool witnessedEmptyPost=false,unsigned legacyPass=0) {
        const bool simple=pass==ImpostorGenerationCapturePass::DeferredSimple;
        const bool alphaMask=pass==ImpostorGenerationCapturePass::DeferredAlphaMask;
        const auto materialAt=materialFamily(pass);
        const bool legacy=pass==ImpostorGenerationCapturePass::DeferredLegacyMaterial;
        const bool fullbright=pass==ImpostorGenerationCapturePass::FullbrightPost;
        const bool alphaPost=pass==ImpostorGenerationCapturePass::AlphaPost;
        const bool alphaPostOrder=mMaterialProfile && mMaterialAlpha && legacyPass<4 &&
            legacyPass==mNextAlphaPhase && mNextPass==4u+legacyPass/2 && attachmentPrefixesComplete();
        const bool fullbrightOrder=mMaterialProfile && mMaterialFullbright && legacyPass<8 &&
            legacyPass==mNextFullbrightPhase && mNextPass==3u+legacyPass/4 && attachmentPrefixesComplete();
        if(mMaterialFullbright && ((pass==ImpostorGenerationCapturePass::Post0 && mNextFullbrightPhase!=4) ||
           (pass==ImpostorGenerationCapturePass::Post1 && mNextFullbrightPhase!=8)))
            return fail("generation-fullbright-post-prefix-incomplete");
        if(mMaterialAlpha && ((pass==ImpostorGenerationCapturePass::Post1 && mNextAlphaPhase!=2) ||
           (fullbright && legacyPass>=4 && mNextAlphaPhase!=2)))
            return fail("generation-alpha-post-prefix-incomplete");
        bool legacyOrder=mMaterialProfile && mMaterialLegacy && legacyPass<24 && legacyPass==mNextLegacyPass && mNextPass==0 &&
            (!mMaterialFamilies[0] || mMaterialDone[0]);
        for(unsigned at=1;at<4;++at)if(mMaterialDone[at])legacyOrder=false;
        bool materialOrder=true;
        if(mMaterialProfile && materialAt>=0) {
            materialOrder=mNextPass==0 && mMaterialFamilies[materialAt] && !mMaterialDone[materialAt];
            for(int at=0;at<materialAt;++at) if(mMaterialFamilies[at] && !mMaterialDone[at]) materialOrder=false;
            for(int at=materialAt+1;at<4;++at) if(mMaterialDone[at]) materialOrder=false;
            if(materialAt==0 && mNextLegacyPass)materialOrder=false;
            if(materialAt>0 && mMaterialLegacy && mNextLegacyPass!=24)materialOrder=false;
        }
        if(!mActive || mPassOpen || (mNextPass>=5 && !(alphaPost && mNextPass==5)) ||
           (alphaPost ? !alphaPostOrder : fullbright ? !fullbrightOrder : legacy ? !legacyOrder : mMaterialProfile && materialAt>=0 ? !materialOrder :
            simple ? (!hasSimpleAttachmentFamily(false) || mSimpleDone || mAlphaMaskDone || mNextPass!=0) :
            alphaMask ? (!hasSimpleAttachmentFamily(true) || mAlphaMaskDone || mNextPass!=0 ||
                (hasSimpleAttachmentFamily(false) && !mSimpleDone)) :
            (static_cast<std::size_t>(pass)!=mNextPass || !attachmentPrefixesComplete())))
            return fail("generation-pass-order");
        mPass=pass; mPassOpen=true; mPassDraws=0;mLegacyPass=legacyPass;
        if(fullbright)mFullbrightPhase=legacyPass;
        if(alphaPost)mAlphaPhase=legacyPass;
        const bool post=pass==ImpostorGenerationCapturePass::Post0 || pass==ImpostorGenerationCapturePass::Post1;
        if(witnessedEmptyPost ? (!post || inputs || mPostInputReserved) : post!=bool(inputs))
            return fail("generation-post-input-boundary");
        if(mFailed) return false;
        if(!post) return true;
        const unsigned postIndex=pass==ImpostorGenerationCapturePass::Post0?0:1;
        if(postIndex && witnessedEmptyPost!=mEmptyPost[0]) return fail("post-empty-policy-changed");
        if(witnessedEmptyPost) {
            mEmptyPost[postIndex]=true;
            return true; // No input copy, probe/shadow lease or quota charge.
        }
        if(!inputs->valid(mFrame) || !inputs->contact.valid(mExtent))
            return fail("unsupported-post-lighting-or-shadow-dependency");
        if(inputs->nativeInputs.completedSpatial() &&
           (!inputs->nativeInputs.sourceScopeMatches(mIdentity,mEpoch) ||
            !inputs->nativeInputs.sourceCameraMatches(mDepthCamera)))
            return fail("post-completed-probe-source-scope-or-camera");
        if(postIndex && inputs->lighting.classicMode!=mPostInputs[0].lighting.classicMode)
            return fail("post-lighting-mode-changed");
        if(postIndex && !sameImpostorClass2PostInputs(mPostInputs[0],*inputs))
            return fail("post-class2-owned-provider-or-lighting-changed");
        if(postIndex && !mPostInputs[0].nativeInputs.samePublication(inputs->nativeInputs))
            return fail("post-native-publication-or-provider-changed");
        if(!mMaterialNativeInputs.empty() && !mMaterialNativeInputs.samePublication(inputs->nativeInputs))
            return fail("post-material-native-publication-or-provider-changed");
        if(postIndex && (inputs->hasSpatialProbes!=mPostInputs[0].hasSpatialProbes ||
           (inputs->hasSpatialProbes && (inputs->spatial.probeLevel()!=mPostInputs[0].spatial.probeLevel() ||
            inputs->spatial.environmentTransform()!=mPostInputs[0].spatial.environmentTransform()))))
            return fail("post-spatial-probe-representation-level-or-camera-changed");
        if(postIndex && (inputs->contact.enabled!=mPostInputs[0].contact.enabled ||
           inputs->directionalShadowPermutation!=mPostInputs[0].directionalShadowPermutation ||
           inputs->shadowCasters.get()!=mShadowInputBank ||
           (inputs->shadowCasters && (!mOwnedShadowBank || !sameImpostorDirectionalShadowIdentity(
                inputs->shadowCasters->identity(),mOwnedShadowBank->identity())))))
            return fail("post-shadow-bank-generation-changed");
        std::uint64_t bytes=0,shadowBytes=0;
        if(!postInputBytes(*inputs,bytes)) return fail("post-owned-source-limit");
        const auto postInputCreditUsed=(std::min)(bytes,mPostInputSourceCredit);
        if(mPostInputReserved ?
           (bytes>mLimits.maxOwnedSourceBytes-mOwnedBytes || bytes-postInputCreditUsed>remainingSourceBytes()) :
           !geometryFits(0,0,0,bytes))
            return fail("post-owned-source-limit");
        if(postIndex==0 && inputs->shadowCasters &&
           (!impostorDirectionalShadowSourceBytes(*inputs->shadowCasters,shadowBytes) ||
            shadowBytes>remainingShadowSourceBytes())) return fail("post-shadow-source-limit");
        if(mPostInputReserved) mFrameSourceBytes+=bytes-postInputCreditUsed;
        else charge(0,bytes);
        // The reservation survives allocation failure/cancel just like source
        // material reservations. The second physical eye pass shares it.
        mFrameShadowSourceBytes+=shadowBytes;
        try {
            if(postIndex==0 && inputs->shadowCasters) {
                if(inputs->shadowBankLease.valid() &&
                   inputs->shadowBankLease.snapshot()==inputs->shadowCasters.get())
                    mOwnedShadowBankLease=inputs->shadowBankLease;
                else if(!ImpostorDirectionalShadowBankLease::freeze(*inputs->shadowCasters,
                    mOwnedShadowBankLease,mLimits.maxShadowSourceBytes))
                    return fail("post-shadow-source-ownership");
                mOwnedShadowBank=mOwnedShadowBankLease.sharedSnapshot();
                mOwnedShadowSourceBytes=shadowBytes;
                mShadowInputBank=inputs->shadowCasters.get();
            }
            mPostInputs[postIndex]=*inputs;
            mPostInputs[postIndex].shadowCasters=mOwnedShadowBank;
            mPostInputs[postIndex].shadowBankLease=mOwnedShadowBankLease;
            mOwnedBytes+=bytes;
            // A conservative probe reservation belongs only to this input
            // packet. Any surplus remains charged and cannot fund later eye
            // surface copies, material reads or the other post invocation.
            mPostInputSourceCredit=0; mPostInputReserved=false; return true;
        }
        catch(...) { return fail("post-input-ownership-allocation"); }
    }
    bool simpleAttachmentDraw(std::uintptr_t cookie,Id physicalSerial,std::uintptr_t attachmentCookie,
        const GrassDrawSource& source,const GrassDrawMatrices& pose,const AvatarDrawState& state) {
        if(!physical(cookie,physicalSerial)) return false;
        if(mFailed) return false;
        if(mIndexedAttachment.enabled()) return fail("indexed-attachment-cannot-append-another-physical-draw");
        std::size_t root=mSimpleAttachmentCookies.size();
        for(std::size_t at=0;at<mSimpleAttachmentCookies.size();++at)
            if(attachmentCookie && mSimpleAttachmentCookies[at]==attachmentCookie) root=at;
        const bool alphaMask=mPass==ImpostorGenerationCapturePass::DeferredAlphaMask;
        if((mPass!=ImpostorGenerationCapturePass::DeferredSimple && !alphaMask) ||
           root==mSimpleAttachmentCookies.size() ||
           (root<mSimpleAttachmentCookies.size() && mSimpleAttachmentAlphaMaskRoots[root]!=alphaMask) ||
           !pose.valid() || !source.texture ||
           mSimple.size()>=ImpostorGenerationSource::maxSimpleAttachmentDraws)
            return fail("unsupported-simple-attachment-owner-route-or-state");
        if(alphaMask && (!std::isfinite(source.alphaCutoff) || source.alphaCutoff<0.f || source.alphaCutoff>1.f ||
           !std::isfinite(state.minimumAlpha) || state.minimumAlpha<0.f || state.minimumAlpha>1.f ||
           source.alphaCutoff!=state.minimumAlpha)) return fail("simple-attachment-mask-cutoff-or-state-mismatch");
        if(mDepthCamera.enabled && !impostorDepthMatrixMatches(
            impostorDepthMultiply(mDepthCamera.projection,pose.modelView),pose.modelViewProjection))
            return fail("simple-attachment-projection-does-not-match-source-depth-camera");
        std::uint64_t pixels=0; impostor_cache_detail::SourceByteCounter count;
        if(!textureBytes(*source.texture,pixels) || !count.add(sizeof(SimpleOwned)) ||
           !count.add(source.vertexCount,sizeof(GrassVertex)) || !count.add(source.indexCount,sizeof(std::uint32_t)) ||
           !count.add(sizeof(GrassDraw)+sizeof(AvatarDrawState)+sizeof(SkyTextureSnapshot)) ||
           !count.texture(*source.texture) || !geometryFits(source.vertexCount,source.indexCount,pixels,count.value))
            return fail("simple-attachment-owned-source-limit");
        charge(pixels,count.value);
        try {
            SimpleOwned owned;
            if(owned.snapshot.capture(snapshotIdentity(),&source,1)!=GrassCheck::Ready)
                return fail("simple-attachment-geometry-or-material-admission");
            GrassFrameView view; view.width=mExtent.width; view.height=mExtent.height; view.matrices.push_back(pose);
            if(!validImpostorSimpleAttachment(owned.snapshot,view,{state},mFrame,mEpoch,mExtent,alphaMask?1u:0u))
                return fail("simple-attachment-effective-state-or-transform");
            owned.pose=pose; owned.state=state; owned.mesh=mSimpleAttachmentMeshRoots[root]; owned.alphaMask=alphaMask;
            mSimple.push_back(std::move(owned));
            mVertices+=source.vertexCount; mIndices+=source.indexCount; mTextureBytes+=pixels; mOwnedBytes+=count.value;
            ++mSimpleCount; ++mSimpleAttachmentRootDraws[root]; return true;
        }
        catch(...) { return fail("simple-attachment-ownership-allocation"); }
    }
    bool indexedAttachmentDraw(std::uintptr_t cookie,Id physicalSerial,std::uintptr_t attachmentCookie,
        const ImpostorIndexedAttachmentBatchInput& input,const GrassDrawMatrices& pose,const AvatarDrawState& state) {
        // One actual GL invocation consumes exactly one serial even when any
        // later validation fails. No native run invents a physical event.
        if(!physical(cookie,physicalSerial)||mFailed) return false;
        const bool masked=mPass==ImpostorGenerationCapturePass::DeferredAlphaMask;
        if((mPass!=ImpostorGenerationCapturePass::DeferredSimple&&!masked)||
           !mSimple.empty()||mIndexedAttachment.enabled()||!attachmentCookie||
           mSimpleAttachmentCookies[0]!=attachmentCookie||mSimpleAttachmentCookies[1]||
           !mSimpleAttachmentMeshRoots[0]||mSimpleAttachmentAlphaMaskRoots[0]!=masked||input.alphaMask!=masked||
           (mDepthCamera.enabled&&!impostorDepthMatrixMatches(
                impostorDepthMultiply(mDepthCamera.projection,pose.modelView),pose.modelViewProjection)))
            return fail("indexed-attachment-requires-one-physical-mesh-root-and-family");
        std::uint64_t pixels=0,bytes=0; std::size_t reservedVertices=0,reservedIndices=0;
        if(!ImpostorIndexedAttachmentBatch::reservation(input,pixels,bytes,reservedVertices,reservedIndices)||
           !geometryFits(reservedVertices,reservedIndices,pixels,bytes)) return fail("indexed-attachment-owned-source-limit");
        charge(pixels,bytes);
        try {
            ImpostorIndexedAttachmentBatch owned;
            if(!owned.capture(input,pose,state)) return fail("indexed-attachment-original-ownership-or-selector-proof");
            std::vector<SimpleTextureBatch> batches; std::vector<GrassDrawSource> sources;
            if(!owned.nativeSources(batches,sources)) return fail("indexed-attachment-lowering");
            std::vector<SimpleOwned> complete; complete.reserve(sources.size());
            std::size_t vertices=0,indices=0;
            for(const auto& source:sources) {
                SimpleOwned run;
                if(run.snapshot.capture(snapshotIdentity(),&source,1)!=GrassCheck::Ready)
                    return fail("indexed-attachment-run-admission");
                GrassFrameView view; view.width=mExtent.width; view.height=mExtent.height; view.matrices.push_back(pose);
                if(!validImpostorSimpleAttachment(run.snapshot,view,{state},mFrame,mEpoch,mExtent,masked?1u:0u))
                    return fail("indexed-attachment-run-state-or-transform");
                run.pose=pose; run.state=state; run.mesh=true; run.alphaMask=masked;
                vertices+=source.vertexCount; indices+=source.indexCount;
                complete.push_back(std::move(run));
            }
            // Publish the entire native union together; no partial run prefix
            // survives a rejected capture or allocation.
            mSimple=std::move(complete); mIndexedAttachment=std::move(owned);
            mVertices+=vertices+input.vertexCount; mIndices+=indices+input.indexCount;
            mTextureBytes+=pixels; mOwnedBytes+=bytes;
            ++mSimpleCount; ++mSimpleAttachmentRootDraws[0]; return true;
        } catch(...) { return fail("indexed-attachment-ownership-allocation"); }
    }
    bool deferredDraw(std::uintptr_t cookie,Id physicalSerial,const AvatarDrawSource& source,const AvatarDrawMatrices& pose) {
        if(!physical(cookie,physicalSerial)) return false;
        if(mFailed) return false;
        const bool rigid=mPass==ImpostorGenerationCapturePass::DeferredRigid;
        if((!rigid && mPass!=ImpostorGenerationCapturePass::DeferredBody) || source.body==rigid ||
           source.body!=pose.body || !pose.valid() || source.state.scope!=AvatarDrawScope::ImpostorGeneration ||
           !source.state.valid() || !source.state.depthTest || !source.state.depthWrite || source.state.depthFunction!=0x0203 ||
           (rigid && (source.state.blendEnabled || source.state.transparentBody)) ||
           (source.body && source.state.blendEnabled && !source.state.transparentBody) ||
           (mTransparentSeen && source.body && !source.state.transparentBody)) return fail("unsupported-deferred-route-or-state");
        if(mDepthCamera.enabled && source.body &&
           !impostorDepthMatrixMatches(mDepthCamera.projection,pose.modelViewProjection))
            return fail("deferred-body-projection-does-not-match-source-depth-camera");
        if(mDeferred.size()>=mLimits.maxDeferredDraws || !source.texture) return fail("deferred-draw-or-material-limit");
        std::uint64_t pixels=0; impostor_cache_detail::SourceByteCounter count;
        if(!textureBytes(*source.texture,pixels) || !count.add(sizeof(DeferredOwned)) ||
           !count.add(source.vertexCount,sizeof(AvatarVertex)) || !count.add(source.indexCount,sizeof(std::uint32_t)) ||
           !count.add(sizeof(AvatarDraw)+sizeof(AvatarDrawState)+sizeof(SkyTextureSnapshot)+sizeof(std::uint32_t)) ||
           !count.texture(*source.texture) || !geometryFits(source.vertexCount,source.indexCount,pixels,count.value))
            return fail("deferred-owned-source-limit");
        charge(pixels,count.value);
        try {
            DeferredOwned owned;
            if(owned.snapshot.capture(snapshotIdentity(),&source,1)!=GrassCheck::Ready) return fail("deferred-geometry-or-material-admission");
            for(const auto& vertex:owned.snapshot.vertices())
                if(!validAvatarTransformedVertex(vertex,pose)) return fail("deferred-transformed-vertex");
            owned.pose=pose; mDeferred.push_back(std::move(owned));
            mVertices+=source.vertexCount; mIndices+=source.indexCount; mTextureBytes+=pixels; mOwnedBytes+=count.value;
            ++mDeferredCount; mTransparentSeen|=source.state.transparentBody; return true;
        }
        catch(...) { return fail("deferred-ownership-allocation"); }
    }
    bool postDraw(std::uintptr_t cookie,Id physicalSerial,const AlphaBlendDrawSource& source,const GrassDrawMatrices& pose) {
        if(!physical(cookie,physicalSerial)) return false;
        if(mFailed) return false;
        if(mPass!=ImpostorGenerationCapturePass::Post0 && mPass!=ImpostorGenerationCapturePass::Post1)
            return fail("post-draw-outside-post-pass");
        const auto pass=mPass==ImpostorGenerationCapturePass::Post0?0u:1u;
        const auto& geometry=source.geometry; const auto& state=source.state;
        if(!pose.valid() || !pose.skin.joints.empty() || geometry.skinned || !state.valid() ||
           !state.avatarSkin.enabled || state.fullbright || state.particle || state.useLitParticles)
            return fail("unsupported-post-avatar-route-or-state");
        if(mDepthCamera.enabled && !impostorDepthMatrixMatches(mDepthCamera.projection,pose.modelViewProjection))
            return fail("post-eye-projection-does-not-match-source-depth-camera");
        if(mPost[pass].size()>=mLimits.maxPostDraws || !geometry.texture) return fail("post-draw-or-material-limit");
        std::uint64_t pixels=0; impostor_cache_detail::SourceByteCounter count;
        if(!textureBytes(*geometry.texture,pixels) || !count.add(sizeof(PostOwned)) ||
           !count.add(geometry.vertexCount,sizeof(GrassVertex)) || !count.add(geometry.indexCount,sizeof(std::uint32_t)) ||
           !count.add(sizeof(GrassDraw)+sizeof(AlphaBlendDrawState)+sizeof(SkyTextureSnapshot)) ||
           !count.texture(*geometry.texture) || !geometryFits(geometry.vertexCount,geometry.indexCount,pixels,count.value))
            return fail("post-owned-source-limit");
        charge(pixels,count.value);
        try {
            PostOwned owned;
            if(owned.snapshot.capture(snapshotIdentity(),&source,1)!=GrassCheck::Ready) return fail("post-geometry-or-material-admission");
            AvatarDrawMatrices transform; transform.body=true; transform.palette=state.avatarSkin.palette;
            transform.modelViewProjection=pose.modelViewProjection;
            for(const auto& input:owned.snapshot.geometry().vertices()) {
                AvatarVertex vertex; vertex.position=input.position; vertex.normal=input.normal;
                vertex.uv=input.uv; vertex.weight=input.weights[0];
                if(!validAvatarTransformedVertex(vertex,transform)) return fail("post-transformed-vertex");
                for(unsigned row=0;row<2;++row) {
                    const auto offset=row*4; const auto& uv=geometry.textureMatrix;
                    if(!std::isfinite(uv[offset]*input.uv[0]+uv[offset+1]*input.uv[1]+uv[offset+3]))
                        return fail("post-transformed-texture-coordinate");
                }
            }
            owned.pose=pose; mPost[pass].push_back(std::move(owned));
            mVertices+=geometry.vertexCount; mIndices+=geometry.indexCount; mTextureBytes+=pixels; mOwnedBytes+=count.value;
            ++mPostCounts[pass]; return true;
        }
        catch(...) { return fail("post-ownership-allocation"); }
    }
    void rejectDraw(std::uintptr_t cookie,Id physicalSerial,const char* reason) {
        if(physical(cookie,physicalSerial)) fail(reason?reason:"unsupported-physical-draw");
    }
    bool endPass(std::size_t executedDrawCount) {
        if(!mActive || !mPassOpen) return fail("generation-pass-end-without-begin");
        const bool match=executedDrawCount==mPassDraws &&
            (mPass!=ImpostorGenerationCapturePass::DeferredNoop || !executedDrawCount) &&
            (declaredEmptyPost() ? !executedDrawCount :
             ((mPass!=ImpostorGenerationCapturePass::Post0 && mPass!=ImpostorGenerationCapturePass::Post1 &&
               mPass!=ImpostorGenerationCapturePass::DeferredSimple &&
               mPass!=ImpostorGenerationCapturePass::DeferredAlphaMask &&
               mPass!=ImpostorGenerationCapturePass::DeferredPbrOpaque &&
               mPass!=ImpostorGenerationCapturePass::DeferredPbrMask) || executedDrawCount));
        mPassOpen=false;
        if(mPass==ImpostorGenerationCapturePass::AlphaPost)++mNextAlphaPhase;
        else if(mPass==ImpostorGenerationCapturePass::FullbrightPost)++mNextFullbrightPhase;
        else if(mPass==ImpostorGenerationCapturePass::DeferredLegacyMaterial)++mNextLegacyPass;
        else if(mMaterialProfile && materialFamily(mPass)>=0) mMaterialDone[materialFamily(mPass)]=true;
        else if(mPass==ImpostorGenerationCapturePass::DeferredSimple) mSimpleDone=true;
        else if(mPass==ImpostorGenerationCapturePass::DeferredAlphaMask) mAlphaMaskDone=true;
        else ++mNextPass;
        if(!match) return fail("incomplete-physical-draw-pass-census");
        return !mFailed;
    }
    // A mesh collector owns its deep payload separately. This context still
    // charges every source draw against the same irreversible frame quotas.
    bool meshPhysicalDraw(std::uintptr_t cookie,Id serial,std::size_t vertices,std::size_t indices,
        std::uint64_t materialBytes,std::uint64_t logicalBytes) {
        if(!physical(cookie,serial)) return false;
        if(!mMeshProfile || (mPass!=ImpostorGenerationCapturePass::DeferredSimple &&
           mPass!=ImpostorGenerationCapturePass::DeferredAlphaMask) || !vertices || !indices ||
           mMeshPhysical>=ImpostorMeshSourcePacket::maxDraws || !logicalBytes ||
           !geometryFits(vertices,indices,materialBytes,logicalBytes)) return fail("mesh-owned-source-scope-or-budget");
        charge(materialBytes,logicalBytes);mOwnedBytes+=logicalBytes;mTextureBytes+=materialBytes;
        mVertices+=vertices;mIndices+=indices;++mMeshPhysical;
        mMeshMaskPhysical+=mPass==ImpostorGenerationCapturePass::DeferredAlphaMask;return true;
    }
    bool materialPhysicalDraw(std::uintptr_t cookie,Id serial,std::size_t vertices,std::size_t indices,
        std::uint64_t materialBytes,std::uint64_t logicalBytes) {
        if(!physical(cookie,serial)) return false;
        const int family=materialFamily(mPass);
        std::size_t count=0;for(auto value:mMaterialPhysical)count+=value;
        for(auto value:mLegacyPhysical)count+=value;
        for(auto value:mFullbrightPhysical)count+=value;for(auto value:mAlphaPhysical)count+=value;
        if(!mMaterialProfile || family<0 || !mMaterialFamilies[family] || !vertices || !indices ||
           count>=ImpostorMaterialSourcePacket::maxDraws || !logicalBytes ||
           !geometryFits(vertices,indices,materialBytes,logicalBytes)) return fail("material-owned-source-scope-or-budget");
        charge(materialBytes,logicalBytes);mOwnedBytes+=logicalBytes;mTextureBytes+=materialBytes;
        mVertices+=vertices;mIndices+=indices;++mMaterialPhysical[family];return true;
    }
    bool materialLegacyPhysicalDraw(std::uintptr_t cookie,Id serial,std::size_t vertices,std::size_t indices,
        std::uint64_t materialBytes,std::uint64_t logicalBytes,unsigned pass) {
        if(!physical(cookie,serial))return false;
        std::size_t count=0;for(auto value:mMaterialPhysical)count+=value;for(auto value:mLegacyPhysical)count+=value;
        for(auto value:mFullbrightPhysical)count+=value;for(auto value:mAlphaPhysical)count+=value;
        if(!mMaterialProfile || !mMaterialLegacy || mPass!=ImpostorGenerationCapturePass::DeferredLegacyMaterial ||
           pass!=mLegacyPass || pass>=24 || !vertices || !indices || !logicalBytes ||
           count>=ImpostorMaterialSourcePacket::maxDraws || !geometryFits(vertices,indices,materialBytes,logicalBytes))
            return fail("material-legacy-owned-source-scope-pass-or-budget");
        charge(materialBytes,logicalBytes);mOwnedBytes+=logicalBytes;mTextureBytes+=materialBytes;
        mVertices+=vertices;mIndices+=indices;++mLegacyPhysical[pass];return true;
    }
    bool materialFullbrightPhysicalDraw(std::uintptr_t cookie,Id serial,std::size_t vertices,std::size_t indices,
        std::uint64_t materialBytes,std::uint64_t logicalBytes,std::size_t nativeRuns,std::size_t nodeCount) {
        if(!physical(cookie,serial) || mFailed)return false;
        std::size_t count=0,runs=0;
        for(auto value:mMaterialPhysical)count+=value;for(auto value:mLegacyPhysical)count+=value;
        for(auto value:mFullbrightPhysical)count+=value;for(auto value:mFullbrightRuns)runs+=value;
        for(auto value:mAlphaPhysical)count+=value;for(auto value:mAlphaRuns)runs+=value;
        if(!mMaterialProfile || !mMaterialFullbright || mPass!=ImpostorGenerationCapturePass::FullbrightPost ||
           mFullbrightPhase>=8 || !vertices || !indices || !logicalBytes || !nativeRuns || !nodeCount ||
           nodeCount>nativeRuns || nodeCount>mMaterialNodes || nativeRuns>ImpostorMaterialSourcePacket::maxDraws-runs ||
           count>=ImpostorMaterialSourcePacket::maxDraws || !geometryFits(vertices,indices,materialBytes,logicalBytes))
            return fail("material-fullbright-owned-source-phase-or-budget");
        charge(materialBytes,logicalBytes);mOwnedBytes+=logicalBytes;mTextureBytes+=materialBytes;
        mVertices+=vertices;mIndices+=indices;++mFullbrightPhysical[mFullbrightPhase];
        mFullbrightRuns[mFullbrightPhase]+=nativeRuns;mFullbrightMemberships[mFullbrightPhase]+=nodeCount;return true;
    }
    bool materialAlphaPhysicalDraw(std::uintptr_t cookie,Id serial,std::size_t vertices,std::size_t indices,
        std::uint64_t materialBytes,std::uint64_t logicalBytes,std::size_t nativeRuns,std::size_t nodeCount,
        const ImpostorMaterialAlphaLighting* litInputs=nullptr) {
        if(!physical(cookie,serial) || mFailed)return false;
        std::size_t count=0,runs=0;
        for(auto value:mMaterialPhysical)count+=value;for(auto value:mLegacyPhysical)count+=value;
        for(auto value:mFullbrightPhysical)count+=value;for(auto value:mFullbrightRuns)runs+=value;
        for(auto value:mAlphaPhysical)count+=value;for(auto value:mAlphaRuns)runs+=value;
        if(!mMaterialProfile || !mMaterialAlpha || mPass!=ImpostorGenerationCapturePass::AlphaPost ||
           mAlphaPhase>=4 || !vertices || !indices || !logicalBytes || !nativeRuns || !nodeCount ||
           nodeCount>nativeRuns || nodeCount>mMaterialNodes || nativeRuns>ImpostorMaterialSourcePacket::maxDraws-runs ||
           count>=ImpostorMaterialSourcePacket::maxDraws || !geometryFits(vertices,indices,materialBytes,logicalBytes))
            return fail("material-alpha-owned-source-phase-or-budget");
        if(litInputs) {
            if(!litInputs->validFor(mFrame))return fail("material-alpha-source-lighting-frame");
            const auto& native=litInputs->nativeInputs;
            if(native.completedSpatial() && (!native.sourceScopeMatches(mIdentity,mEpoch) ||
                !native.sourceCameraMatches(mDepthCamera)))
                return fail("material-alpha-completed-probe-source-scope-or-camera");
            if(!mMaterialNativeInputs.empty()) {
                if(!mMaterialNativeInputs.samePublication(native))return fail("material-alpha-source-publication-changed");
            } else if(!native.empty()) {
                if(mAlphaPhase>=2 || (mPostInputs[0].hasPbr && !mPostInputs[0].nativeInputs.samePublication(native)))
                    return fail("material-alpha-source-native-publication-without-first-sweep");
                mMaterialNativeInputs=native;
            }
        }
        charge(materialBytes,logicalBytes);mOwnedBytes+=logicalBytes;mTextureBytes+=materialBytes;
        mVertices+=vertices;mIndices+=indices;++mAlphaPhysical[mAlphaPhase];
        mAlphaRuns[mAlphaPhase]+=nativeRuns;mAlphaMemberships[mAlphaPhase]+=nodeCount;return true;
    }
    bool finish(const ImpostorIdentity& currentIdentity,std::uintptr_t cookie,const ImpostorGenerationCensus& census,
        const ImpostorMeshSourcePacket* mesh=nullptr,const ImpostorMaterialSourcePacket* material=nullptr) {
        if(!mActive) return fail("generation-finish-without-begin");
        if(mMaterialProfile!=bool(material) || (material && (!material->valid() || material->hasAvatar() || mesh ||
           material->frame()!=mFrame || material->nodes.size()!=mMaterialNodes ||
           material->extent().width!=mExtent.width || material->extent().height!=mExtent.height ||
           material->depthCamera.enabled!=mDepthCamera.enabled || material->depthCamera.frame!=mDepthCamera.frame ||
           material->depthCamera.projection!=mDepthCamera.projection || material->depthCamera.view!=mDepthCamera.view ||
           material->depthCamera.coordinateOrigin!=mDepthCamera.coordinateOrigin || material->depthCamera.anchor!=mDepthCamera.anchor ||
           material->hasFullbrightPost()!=mMaterialFullbright || material->hasAlphaPost()!=mMaterialAlpha)))
            return fail("generation-material-profile-packet-or-census");
        if(material) {
            for(const auto& post:material->alphaPost)if(post.litInputs.enabled &&
                !mMaterialNativeInputs.samePublication(post.litInputs.nativeInputs))
                    return fail("generation-material-native-publication-or-provider-changed");
            const auto identityMatches=[&](const auto& bank) {
                return !bank.ready() || (bank.identity().frame==mFrame && bank.identity().epoch==mEpoch &&
                    bank.identity().resource==mIdentity.resource && bank.identity().revision==mIdentity.generation);
            };
            std::array<std::size_t,4> physical{};
            std::array<std::size_t,24> legacyPhysical{};
            for(const auto& call:material->physical) {
                if(call.bank==ImpostorMaterialSourceBank::Legacy) {
                    ++legacyPhysical[material->legacyDraws[material->events[call.firstEvent].draw].pass];continue;
                }
                int family=call.bank==ImpostorMaterialSourceBank::Opaque?1:call.bank==ImpostorMaterialSourceBank::Mask?2:
                    material->simple.draws[material->events[call.firstEvent].draw].family==ImpostorMeshSourceFamily::Mask?3:0;
                ++physical[family];
            }
            if(physical!=mMaterialPhysical || legacyPhysical!=mLegacyPhysical || !identityMatches(material->simple.geometry) ||
               !identityMatches(material->opaque) || !identityMatches(material->mask) || !identityMatches(material->legacy))
                return fail("generation-material-family-ticket-or-census");
            std::array<std::size_t,8> postPhysical{},postRuns{},postMemberships{};
            for(unsigned sweep=0;sweep<2;++sweep) {
                const auto& post=material->fullbrightPost[sweep];
                if(!identityMatches(post.snapshot))return fail("generation-fullbright-post-ticket");
                for(std::size_t at=0;at<post.draws.size();++at) {
                    const auto& state=post.snapshot.states()[at];const auto& draw=post.snapshot.draws()[at];
                    ++postRuns[sweep*4+(state.alphaMask?2u:0u)+(draw.skinned?1u:0u)];
                }
                for(const auto& call:post.physical) {
                    const auto& state=post.snapshot.states()[call.firstDraw];
                    const auto& draw=post.snapshot.draws()[call.firstDraw];
                    const auto phase=sweep*4+(state.alphaMask?2u:0u)+(draw.skinned?1u:0u);
                    ++postPhysical[phase];postMemberships[phase]+=call.nodeCount;
                }
            }
            if(postPhysical!=mFullbrightPhysical || postRuns!=mFullbrightRuns || postMemberships!=mFullbrightMemberships ||
               (mMaterialFullbright && mNextFullbrightPhase!=8))return fail("generation-fullbright-post-physical-census");
            std::array<std::size_t,4> alphaPhysical{},alphaRuns{},alphaMemberships{};
            for(unsigned sweep=0;sweep<2;++sweep) {
                const auto& post=material->alphaPost[sweep];
                if(!identityMatches(post.snapshot) || !identityMatches(post.legacy) || !identityMatches(post.pbr))
                    return fail("generation-alpha-post-ticket");
                for(std::size_t at=0;at<post.runCount();++at)++alphaRuns[sweep*2+(post.eventSkinned(at)?0u:1u)];
                for(const auto& call:post.physical) {
                    const auto phase=sweep*2+(post.eventSkinned(call.firstDraw)?0u:1u);
                    ++alphaPhysical[phase];alphaMemberships[phase]+=call.nodeCount;
                }
            }
            if(alphaPhysical!=mAlphaPhysical || alphaRuns!=mAlphaRuns || alphaMemberships!=mAlphaMemberships ||
               (mMaterialAlpha && mNextAlphaPhase!=4))return fail("generation-alpha-post-physical-census");
        }
        if(mMeshProfile!=bool(mesh) || (mesh && (!mesh->valid() || mesh->hasAvatar() ||
           mesh->frame()!=mFrame || mesh->geometry.identity().epoch!=mEpoch ||
           mesh->geometry.identity().resource!=mIdentity.resource ||
           mesh->geometry.identity().revision!=mIdentity.generation ||
           mesh->census.physicalDraws!=mMeshPhysical || mesh->nodes.size()!=mMeshNodes || mesh->extent().width!=mExtent.width ||
           mesh->extent().height!=mExtent.height || mesh->depthCamera.enabled!=mDepthCamera.enabled ||
           mesh->depthCamera.frame!=mDepthCamera.frame || mesh->depthCamera.extent.width!=mDepthCamera.extent.width ||
           mesh->depthCamera.extent.height!=mDepthCamera.extent.height ||
           mesh->depthCamera.projection!=mDepthCamera.projection || mesh->depthCamera.view!=mDepthCamera.view ||
           mesh->depthCamera.coordinateOrigin!=mDepthCamera.coordinateOrigin || mesh->depthCamera.anchor!=mDepthCamera.anchor)))
            return fail("generation-mesh-profile-packet-or-census");
        if(mesh) {
            Id previous=0;std::size_t maskPhysical=0,simplePhysical=0;
            for(const auto& draw:mesh->draws) if(draw.physicalSerial!=previous) {
                previous=draw.physicalSerial;
                const bool mask=draw.family==ImpostorMeshSourceFamily::Mask;
                maskPhysical+=mask;simplePhysical+=!mask;
                if(mask?!mMeshMask:!mMeshSimple) return fail("generation-mesh-family-not-observed");
            }
            if(maskPhysical!=mMeshMaskPhysical || simplePhysical!=mMeshPhysical-mMeshMaskPhysical)
                return fail("generation-mesh-physical-family-census");
        }

        if(!sameImpostorIdentity(mIdentity,currentIdentity) || cookie!=mCookie || !cookie)
            fail("generation-finish-ticket-or-lifetime-changed");
        if(mPassOpen || mNextPass!=5 || !attachmentPrefixesComplete() ||
           (mSimpleAttachmentCookies[0] && mSimple.empty()))
            fail("generation-finish-before-all-source-passes");
        for(std::size_t root=0;root<mSimpleAttachmentCookies.size();++root)
            if(mSimpleAttachmentCookies[root] && !mSimpleAttachmentRootDraws[root])
                fail("generation-finish-before-all-approved-simple-roots");
        if(mFailed) { mActive=false; clearWork(); return false; }
        ImpostorGenerationCensus expected; expected.complete=true; expected.simpleAttachmentDraws=mSimpleCount;
        if(mIndexedAttachment.enabled()) expected.alphaMaskAttachmentDraws=mIndexedAttachment.alphaMask()?1u:0u;
        else for(const auto& owned:mSimple) expected.alphaMaskAttachmentDraws+=owned.alphaMask;
        for(const auto& owned:mDeferred) {
            const auto& draw=owned.snapshot.draws()[0]; const auto& state=owned.snapshot.states()[0];
            expected.rigidEyeDraws+=!draw.body; expected.opaqueBodyDraws+=draw.body && !state.transparentBody;
            expected.transparentBodyDraws+=state.transparentBody;
        }
        expected.postDeferredEyeDraws=mPost[0].size(); expected.postDeferredRepeatEyeDraws=mPost[1].size();
        const bool emptyPosts=mEmptyPost[0] && mEmptyPost[1] && mPost[0].empty() && mPost[1].empty();
        const bool legacyPosts=!mEmptyPost[0] && !mEmptyPost[1] && !mPost[0].empty() && !mPost[1].empty();
        const bool complete=(mesh||material)?(expected.complete && !expected.silhouette && !expected.unsupportedDraws &&
            !expected.transparentDraws && !expected.attachmentDraws && !expected.simpleAttachmentDraws &&
            !expected.alphaMaskAttachmentDraws && (mMeshPhysical || (material && material->allPhysicalDraws())) && emptyPosts):expected.valid();
        if(!sameCensus(census,expected) || !complete || (!emptyPosts && !legacyPosts))
            { mActive=false; clearWork(); return fail("incomplete-whole-avatar-census-or-source"); }
        // Reserve avatar aggregation copies separately from the frozen bank.
        // Result post passes retain the same certified lease; aggregation does
        // not duplicate its world masks/geometry. The cumulative shadow charge
        // was made before its sole freeze. Ordinary source reservations still
        // survive failed aggregation/take/cancel and dedup only lowers them.
        if(mOwnedBytes>(std::numeric_limits<std::uint64_t>::max)()-sizeof(ImpostorGenerationSource) ||
           mOwnedBytes+sizeof(ImpostorGenerationSource)>(std::numeric_limits<std::uint64_t>::max)()/2)
            { mActive=false; clearWork(); return fail("aggregate-owned-source-overflow"); }
        const auto upperBytes=2*(mOwnedBytes+sizeof(ImpostorGenerationSource));
        if(!geometryFits(0,0,0,upperBytes))
            { mActive=false; clearWork(); return fail("aggregate-owned-source-limit"); }
        charge(0,upperBytes);
        try {
            ImpostorGenerationSource result; result.identity=mIdentity; result.census.complete=true; result.depthCamera=mDepthCamera;
            result.indexedAttachment=mIndexedAttachment;
            result.view.width=mExtent.width; result.view.height=mExtent.height;
            if(!mSimple.empty()) {
                result.simpleAttachmentView.width=mExtent.width; result.simpleAttachmentView.height=mExtent.height;
                std::vector<GrassDrawSource> simple; simple.reserve(mSimple.size());
                for(const auto& owned:mSimple) {
                    simple.push_back(simpleSource(owned)); result.simpleAttachmentView.matrices.push_back(owned.pose);
                    result.simpleAttachmentStates.push_back(owned.state);
                }
                if(result.simpleAttachment.capture(snapshotIdentity(),simple.data(),simple.size())!=GrassCheck::Ready)
                    { mActive=false; clearWork(); return fail("aggregate-simple-attachment-admission"); }
                result.census.simpleAttachmentDraws=mSimpleCount;
                for(std::size_t at=0;at<mSimple.size();++at) if(mSimple[at].alphaMask) {
                    result.simpleAttachmentAlphaMaskDrawMask|=std::uint32_t(1)<<at;
                    if(!mIndexedAttachment.enabled()) ++result.census.alphaMaskAttachmentDraws;
                }
                if(mIndexedAttachment.enabled()) result.census.alphaMaskAttachmentDraws=mIndexedAttachment.alphaMask()?1u:0u;
                for(std::size_t root=0;root<mSimpleAttachmentMeshRoots.size();++root)
                    result.census.simpleAttachmentMeshRoots+=mSimpleAttachmentMeshRoots[root] && mSimpleAttachmentRootDraws[root];
                for(std::size_t at=0;at<mSimple.size();++at) if(mSimple[at].mesh) {
                    const auto& draw=result.simpleAttachment.draws()[at];
                    result.simpleAttachmentMeshDrawMask|=std::uint32_t(1)<<at;
                    if(!mIndexedAttachment.enabled()) ++result.census.simpleAttachmentMeshDraws;
                    result.census.simpleAttachmentMeshVertices+=draw.vertexCount;
                    result.census.simpleAttachmentMeshIndices+=draw.indexCount;
                }
                if(mIndexedAttachment.enabled()) result.census.simpleAttachmentMeshDraws=1;
            }
            std::vector<AvatarDrawSource> deferred; deferred.reserve(mDeferred.size());
            for(const auto& owned:mDeferred) {
                deferred.push_back(deferredSource(owned)); result.view.matrices.push_back(owned.pose);
                const auto& draw=deferred.back(); result.census.rigidEyeDraws+=!draw.body;
                result.census.opaqueBodyDraws+=draw.body && !draw.state.transparentBody;
                result.census.transparentBodyDraws+=draw.state.transparentBody;
            }
            if(((!mesh && !material) || !deferred.empty()) &&
               result.avatar.capture(snapshotIdentity(),deferred.data(),deferred.size())!=GrassCheck::Ready)
                { mActive=false; clearWork(); return fail("aggregate-deferred-admission"); }
            result.hasAvatarPost=!emptyPosts;
            for(unsigned pass=0;result.hasAvatarPost && pass<2;++pass) {
                auto& target=result.avatarPost[pass]; const auto& inputs=mPostInputs[pass];
                target.view.width=mExtent.width; target.view.height=mExtent.height;
                target.lighting=inputs.lighting; target.hasAtmosphere=inputs.hasAtmosphere; target.atmosphere=inputs.atmosphere;
                target.hasPbr=inputs.hasPbr; target.pbr=inputs.pbr;
                target.hasSpatialProbes=inputs.hasSpatialProbes; target.spatial=inputs.spatial;
                target.nativeInputs=inputs.nativeInputs;
                target.directionalShadowPermutation=inputs.directionalShadowPermutation;
                target.shadowCasters=inputs.shadowCasters; target.shadowBankLease=inputs.shadowBankLease;
                target.shadowParameters=inputs.shadowParameters;
                target.shadowScreenResolution=inputs.shadowScreenResolution;
                target.contact=inputs.contact;
                std::vector<AlphaBlendDrawSource> sources; sources.reserve(mPost[pass].size());
                for(const auto& owned:mPost[pass]) { sources.push_back(postSource(owned)); target.view.matrices.push_back(owned.pose); }
                if(target.avatar.capture(snapshotIdentity(),sources.data(),sources.size())!=GrassCheck::Ready)
                    { mActive=false; clearWork(); return fail("aggregate-post-admission"); }
            }
            result.census.postDeferredEyeDraws=mPost[0].size(); result.census.postDeferredRepeatEyeDraws=mPost[1].size();
            if(mesh) {
                result.variant=ImpostorSourceVariant::Mesh;result.meshSource=*mesh;
                if(!deferred.empty()) {
                    result.meshSource.avatar=std::move(result.avatar);
                    result.meshSource.avatarView=std::move(result.view);
                }
                result.avatar={};result.view={};result.depthCamera={};
            }
            if(material) {
                result.variant=ImpostorSourceVariant::Material;result.materialSource=*material;
                if(!deferred.empty()) {
                    result.materialSource.avatar=std::move(result.avatar);
                    result.materialSource.avatarView=std::move(result.view);
                    for(std::size_t at=0;at<result.materialSource.avatar.draws().size();++at)
                        result.materialSource.events.push_back({ImpostorMaterialSourceBank::Avatar,at});
                }
                result.avatar={};result.view={};result.depthCamera={};
            }
            if(!sameCensus(census,result.census) || !result.valid())
                { mActive=false; clearWork(); return fail("incomplete-whole-avatar-census-or-source"); }
            std::uint64_t bytes=0;
            if(!impostorCacheSourceBytes(result,bytes) || bytes>upperBytes)
                { mActive=false; clearWork(); return fail("aggregate-owned-source-limit"); }
            const auto retainedShadowBytes=mOwnedShadowSourceBytes;
            mOutput=std::move(result); mActive=false; mReady=true; clearWork();
            mOwnedBytes=bytes; mOwnedShadowSourceBytes=retainedShadowBytes; return true;
        }
        catch(...) { mActive=false; clearWork(); return fail("generation-finalize-allocation"); }
    }
    bool take(ImpostorGenerationSource& source,ImpostorCacheStamp& stamp) {
        source={}; stamp={};
        if(!mReady || mFailed) return false;
        source=std::move(mOutput); stamp=mStamp; mOutput={}; mReady=false; mOwnedBytes=mOwnedShadowSourceBytes=0; return true;
    }
    bool take(ImpostorGenerationSource& source) { ImpostorCacheStamp stamp; return take(source,stamp); }
    void cancel(const char* reason="cancelled") {
        mActive=mReady=mPassOpen=false; mOutput={}; clearWork();
        if(reason && !mFailed) { try { mDiagnostic=reason; } catch(...) { mDiagnostic.clear(); } }
    }
    void disarm() { cancel("frame-disarmed"); mArmed=false; }
    bool expire(Id currentFrame) {
        if(mArmed && currentFrame!=mFrame) { disarm(); mDiagnostic="frame-expired"; return true; }
        return false;
    }
    // Reserve BEFORE GL material readback or selected geometry ownership. A
    // failed readback/cancel never refunds the frame budget. Append consumes
    // these credits, then charges any additional logical packet metadata.
    bool reserveReadback(std::uint64_t materialBytes,std::uint64_t logicalSourceBytes) {
        if(!mActive || !mPassOpen || mFailed || declaredEmptyPost() || materialBytes>remainingMaterialBytes() ||
           logicalSourceBytes>remainingSourceBytes()) return fail("readback-frame-budget-or-scope");
        mFrameTextureBytes+=materialBytes; mAttemptReadBytes+=materialBytes; mMaterialCredit+=materialBytes;
        mFrameSourceBytes+=logicalSourceBytes; mSourceCredit+=logicalSourceBytes; return true;
    }
    // Probe inputs are observed before beginPass, while no physical draw is
    // open. Reserve their readback once at each exact post boundary. Unlike
    // surface reservations, these bytes never become surface/material credit.
    // Cancellation or failed input capture does not refund the frame charge.
    bool reservePostInputReadback(std::uint64_t materialBytes,std::uint64_t logicalSourceBytes) {
        if(!mActive || mPassOpen || mFailed || (mNextPass!=3 && mNextPass!=4) ||
           (mNextPass==4 && mEmptyPost[0]) || mPostInputReserved ||
           materialBytes>remainingMaterialBytes() || logicalSourceBytes>remainingSourceBytes())
            return fail("post-input-readback-frame-budget-or-scope");
        mFrameTextureBytes+=materialBytes; mAttemptReadBytes+=materialBytes;
        mFrameSourceBytes+=logicalSourceBytes;
        mPostInputSourceCredit=logicalSourceBytes; mPostInputReserved=true; return true;
    }
    std::uint64_t remainingMaterialBytes() const {
        return (std::min)(mLimits.maxTextureBytes-mFrameTextureBytes,mLimits.maxTextureBytes-mAttemptReadBytes);
    }
    std::uint64_t remainingSourceBytes() const { return mLimits.maxOwnedSourceBytes-mFrameSourceBytes; }
    std::uint64_t remainingShadowSourceBytes() const { return mLimits.maxShadowSourceBytes-mFrameShadowSourceBytes; }
    bool hasSourceShadowBank() const {
        return mActive && mOwnedShadowBankLease.valid() &&
            mOwnedShadowBankLease.snapshot()==mOwnedShadowBank.get();
    }
    const ImpostorModernSourceNativeInputs* firstNativeSourceInputs() const {
        if(!mActive || mFailed)return nullptr;
        if(mPostInputs[0].nativeInputs.valid())return &mPostInputs[0].nativeInputs;
        return mMaterialNativeInputs.valid()?&mMaterialNativeInputs:nullptr;
    }
    bool armed() const { return mArmed; }
    bool active() const { return mActive; }
    bool materialAlphaPassOpen() const {
        return mActive && mPassOpen && !mFailed && mPass==ImpostorGenerationCapturePass::AlphaPost;
    }
    bool ready() const { return mReady; }
    Id frame() const { return mFrame; }
    Id backend() const { return mBackend; }
    Id sourceEpoch() const { return mEpoch; }
    Id nextPhysicalSerial() const { return std::uint64_t(mPhysical)+1; }
    const ImpostorIdentity& identity() const { return mIdentity; }
    std::uintptr_t lifetimeCookie() const { return mCookie; }
    const std::string& diagnostic() const { return mDiagnostic; }
    ImpostorGenerationCaptureStats stats() const {
        ImpostorGenerationCaptureStats result; result.attempts=mAttempts; result.physicalDraws=mPhysical;
        result.deferredDraws=mDeferredCount; result.simpleAttachmentDraws=mSimpleCount; result.postDraws=mPostCounts;
        result.vertices=mVertices; result.indices=mIndices; result.textureBytes=mTextureBytes; result.ownedSourceBytes=mOwnedBytes;
        result.frameTextureBytes=mFrameTextureBytes; result.frameSourceBytes=mFrameSourceBytes;
        result.ownedShadowSourceBytes=mOwnedShadowSourceBytes; result.frameShadowSourceBytes=mFrameShadowSourceBytes;
        result.armed=mArmed; result.active=mActive; result.ready=mReady; result.failed=mFailed; return result;
    }
};
}
