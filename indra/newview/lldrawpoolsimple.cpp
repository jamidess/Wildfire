/**
 * @file lldrawpoolsimple.cpp
 * @brief LLDrawPoolSimple class implementation
 *
 * $LicenseInfo:firstyear=2002&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "lldrawpoolsimple.h"

#include "llviewercamera.h"
#include "lldrawable.h"
#include "llface.h"
#include "llsky.h"
#include "pipeline.h"
#include "llspatialpartition.h"
#include "llviewershadermgr.h"
#include "llviewercontrol.h"
#include "llviewertexture.h"
#include "llvoavatar.h"
#include "llframetimer.h"
#include "llrender.h"
#include "gltfscenemanager.h"
#include "firedodo_native_grass.h"
#include "firedodo_native_simple.h"
#include "firedodo_native_world_object_registry.h"
#include "firedodo_native_probe_pbr_capture.h"
#include "firedodo_native_avatar_pool_diagnostic.h"
#include "firedodo_native_tree.h"
#include "firedodo_native_terrain_lighting.h"
#include "firedodo_gl_sky_texture_capture.h"
#include "firedodo_gl_simple_texture_capture.h"
#include "firedodo_render_bridge.h"
#include "firedodo_grass_once_diagnostics.h"
#include "firedodo_opaque_glow_capture.h"
#include "firedodo_fullbright_capture.h"
#include "firedodo_impostor_simple_attachment_main_capture.h"
#include "firedodo_impostor_viewer_capture.h"
#include "firedodo_gl_impostor_avatar_targets.h"
#include "firedodo_probe_environment_geometry_capture.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

extern bool gCubeSnapshot;

namespace
{
#if !LL_WINDOWS
// CPU metadata only. Pixel production happened before GL upload on the texture
// worker; a missing/pending publication rejects this native pass without readback.
bool captureNativeCopyMaterialTexture(const LLViewerTexture* source,
    firedodo_native::SkyTextureSnapshot& output)
{
    if(!source || !FiredodoRenderBridge::getInstance().captureNativeCpuTexture(
        source->getNativeCopyTextureResource(),output)) return false;
    const auto address=source->getAddressMode();
    output.u=output.v=address==LLTexUnit::TAM_WRAP?firedodo_native::SkyTextureWrap::Repeat:
        address==LLTexUnit::TAM_MIRROR?firedodo_native::SkyTextureWrap::Mirror:
            firedodo_native::SkyTextureWrap::Clamp;
    const auto* image=source->getGLTexture();
    output.filter=image && image->getFilteringOption()==LLTexUnit::TFO_POINT?
        firedodo_native::SkyTextureFilter::Point:firedodo_native::SkyTextureFilter::Linear;
    return true;
}
// Metadata tracks capture admission. Once accepted, the bridge owns the frozen
// packet and exact GPU leases; no drawable/texture pointer survives a frame.
struct NativeTextureOnceRequest
{
    U64 owner=0,epoch=0,start=0,deadline=0,lastLog=~U64(0);
    bool lighting=false,retained=false;
    firedodo_native::RetainedOnceKey key{};
    std::size_t reofferCursor=0;
    // IDs only: preserve the prior bounded interest during intermediate trials.
    std::array<U64,firedodo_native::TextureDiagnosticPacket::maxResources> savedInterest{};
    std::size_t savedInterestCount=0;
    bool begin(U64 deviceEpoch,U64 frame,bool lights)
    {
        if(owner)return false; // A second click cannot extend the deadline.
        static U64 next=1;
        if(!deviceEpoch || deviceEpoch==~U64(0) || next==~U64(0) ||
            frame>=~U64(0)-firedodo_native::TextureWantedSet::maxTtlFrames)return false;
        owner=next++;epoch=deviceEpoch;start=frame;lighting=lights;reofferCursor=0;
        savedInterest={};savedInterestCount=0;
        deadline=frame+firedodo_native::TextureWantedSet::maxTtlFrames;
        lastLog=~U64(0);return true;
    }
    bool valid(U64 deviceEpoch,U64 frame)const
    {return owner && epoch==deviceEpoch && frame>=start && frame<deadline;}
    bool progress(const char* label)
    {
        if(!retained) return false;
        const auto result=FiredodoRenderBridge::getInstance().nativeTextureOnceResult(key);
        if(result==firedodo_native::NativeOnceResult::Pending)
        {
            if(!valid(FiredodoRenderBridge::getInstance().nativeTextureStreamingEpoch(),LLFrameTimer::getFrameCount()))
                finish(label,"expired-or-invalidated");
        }
        else finish(label,result==firedodo_native::NativeOnceResult::Submitted?"submitted":"native-retired-or-failed");
        return true; // No recapture, including the terminal-observation frame.
    }
    void finish(const char* label,const char* outcome)
    {
        if(!owner)return;
        if(retained) FiredodoRenderBridge::getInstance().cancelNativeTextureOnce(key);
        FiredodoRenderBridge::getInstance().clearNativeTextureWanted(owner);
        LL_INFOS("Firedodo")<<label<<" request="<<owner<<" epoch="<<epoch
            <<" outcome="<<outcome<<" startedFrame="<<start<<" deadline="<<deadline
            <<" diagnosticPacket=1 fullSceneComplete=0"<<LL_ENDL;
        owner=epoch=start=deadline=0;lastLog=~U64(0);lighting=false;retained=false;key={};reofferCursor=0;
        savedInterest={};savedInterestCount=0;
    }
};
NativeTextureOnceRequest simpleTextureOnce,grassTextureOnce;

struct NativeTexturePacketSelection
{
    firedodo_native::TextureDiagnosticPacket packet;
    bool ready=false;
    firedodo_native::TextureCopyMiss reason=firedodo_native::TextureCopyMiss::NeedCpuPayload;
};
NativeTexturePacketSelection selectNativeTexturePacket(const std::vector<LLDrawInfo*>& draws,
    const std::vector<std::vector<U32>>* bindings,NativeTextureOnceRequest& request,const char* label)
{
    using namespace firedodo_native;
    NativeTexturePacketSelection output;
    auto& bridge=FiredodoRenderBridge::getInstance();
    const U64 frame=LLFrameTimer::getFrameCount();
    std::array<std::size_t,static_cast<std::size_t>(TextureCopyMiss::BusyDemand)+1> reasons{};
    bool selectedReady=true;
    U64 firstResource=0,firstRevision=0;std::size_t firstDraw=0,firstUnit=0;
    TextureReofferResult firstSource;
    LLUUID firstAssetId;
    S8 firstTextureType=LLViewerTexture::INVALID_TEXTURE_TYPE;
    std::size_t bindingRejects=0;
    std::array<std::size_t,static_cast<std::size_t>(TextureSourceGate::Count)> sourceGates{};
    static_assert(2*TextureDiagnosticPacket::maxResources<=TextureWantedSet::maxResources,
        "Selected plus pending texture interest must fit the existing wanted bound");
    constexpr auto pendingInterestLimit=TextureDiagnosticPacket::maxResources;
    if(!request.valid(bridge.nativeTextureStreamingEpoch(),frame))
        {request.savedInterest={};request.savedInterestCount=0;}
    std::array<std::uint64_t,pendingInterestLimit> pendingInterest{};
    auto stableInterest=request.savedInterest;
    std::size_t stableInterestCount=request.savedInterestCount;
    std::size_t pendingInterestCount=0,interestCapacitySkipped=0;
    const auto rememberInterest=[&](std::uint64_t resource)
    {
        if(!resource || resource==TextureWantedSet::invalid)return;
        for(std::size_t n=0;n<pendingInterestCount;++n)if(pendingInterest[n]==resource)return;
        if(pendingInterestCount==pendingInterest.size()){++interestCapacitySkipped;return;}
        pendingInterest[pendingInterestCount++]=resource;
        bool present=false;
        for(std::size_t n=0;n<stableInterestCount;++n)present=present || stableInterest[n]==resource;
        if(!present && stableInterestCount<stableInterest.size())stableInterest[stableInterestCount++]=resource;
    };
    const auto unionInterest=[](const std::uint64_t* selected,std::size_t selectedCount,
        const auto& interest,std::size_t interestCount,auto& output)
    {
        std::size_t count=0;
        for(std::size_t n=0;n<selectedCount;++n)output[count++]=selected[n];
        for(std::size_t n=0;n<interestCount;++n)
        {
            bool present=false;
            for(std::size_t k=0;k<count;++k)present=present || output[k]==interest[n];
            if(!present)output[count++]=interest[n];
        }
        return count;
    };
    // A ready diagnostic must not be postponed by continually selecting new
    // pending work. Reoffer is attempted only when no complete ready draw fits.
    bool readyOnly=false;
    for(std::size_t index=0;index<draws.size() && !readyOnly;++index)
    {
        const auto* draw=draws[index];
        const bool indexed=bindings && draw && draw->mTextureList.size()>1;
        const auto count=indexed?draw->mTextureList.size():std::size_t(1);
        std::array<std::uint64_t,256> tokens{};
        bool valid=draw && count<=tokens.size() && (!bindings || index<bindings->size());
        for(std::size_t unit=0;valid && unit<count;++unit)
        {
            auto* texture=indexed?draw->mTextureList[unit].get():draw->mTexture.get();
            const auto name=texture?texture->getTexName():0;
            valid=texture && name && (!bindings ||
                (unit<(*bindings)[index].size() && (*bindings)[index][unit]==name));
            if(valid)
            {
                tokens[unit]=texture->getNativeCopyTextureResource();
                SkyTextureSnapshot snapshot;
                valid=bridge.lookupNativeCpuTexture(tokens[unit],snapshot).reason==TextureCopyMiss::Ready;
            }
        }
        TextureDiagnosticPacket candidate;
        readyOnly=valid && candidate.consider(index,tokens.data(),count,true)==TexturePacketChoice::Selected;
    }
    const auto cursor=draws.empty()?std::size_t(0):request.reofferCursor%draws.size();
    auto nextCursor=draws.empty()?std::size_t(0):(cursor+1)%draws.size();
    for(std::size_t scan=0;scan<draws.size();++scan)
    {
        const auto index=(cursor+scan)%draws.size();
        auto* draw=draws[index];
        const bool indexed=bindings && draw && draw->mTextureList.size()>1;
        const auto count=indexed?draw->mTextureList.size():std::size_t(1);
        std::array<std::uint64_t,256> tokens{};
        std::array<LLViewerTexture*,256> sources{};
        bool valid=draw && count<=tokens.size() && (!bindings || index<bindings->size());
        for(std::size_t unit=0;valid && unit<count;++unit)
        {
            auto* texture=indexed?draw->mTextureList[unit].get():draw->mTexture.get();
            const auto name=texture?texture->getTexName():0;
            valid=texture && name && (!bindings ||
                (unit<(*bindings)[index].size() && (*bindings)[index][unit]==name));
            if(valid){tokens[unit]=texture->getNativeCopyTextureResource();sources[unit]=texture;}
        }
        if(!valid)
        {
            ++bindingRejects;
            ++reasons[static_cast<std::size_t>(TextureCopyMiss::UnsupportedSource)];
            (void)output.packet.consider(index,nullptr,0,false);continue;
        }
        auto trial=output.packet;
        if(trial.consider(index,tokens.data(),count,true)!=TexturePacketChoice::Selected)
        {
            ++reasons[static_cast<std::size_t>(TextureCopyMiss::Capacity)];
            (void)output.packet.consider(index,tokens.data(),count,true);continue;
        }
        // A complete candidate packet is admitted atomically. It is never
        // labelled as the full source pool; final selection replaces it below.
        // Keep the previous window (plus first-frame discoveries while free)
        // throughout the scan, so a worker arrival is not transiently cold.
        std::array<std::uint64_t,TextureWantedSet::maxResources> trialWanted{};
        const auto trialWantedCount=unionInterest(trial.resources(),trial.resourceCount(),
            stableInterest,stableInterestCount,trialWanted);
        auto reason=bridge.setNativeTextureWanted(request.owner,request.epoch,frame,request.deadline,
            trialWanted.data(),trialWantedCount);
        bool usable=reason==TextureCopyMiss::Ready,ready=usable;
        if(!usable)++reasons[static_cast<std::size_t>(reason)];
        for(std::size_t unit=0;usable && unit<count;++unit)
        {
            SkyTextureSnapshot snapshot;TextureReofferResult source;
            const auto result=readyOnly?bridge.lookupNativeCpuTexture(tokens[unit],snapshot):
                bridge.requestNativeCpuTexture(sources[unit],snapshot,&source);
            reason=result.reason;++reasons[static_cast<std::size_t>(reason)];
            const auto sourceGate=static_cast<std::size_t>(source.sourceDiagnostics.gate);
            if(sourceGate && sourceGate<sourceGates.size())++sourceGates[sourceGate];
            // Interest is not payload or a selected draw. Keep a bounded moving
            // window so a later producer can retain/admit this missing source.
            if(!readyOnly && (reason==TextureCopyMiss::NeedCpuPayload ||
                reason==TextureCopyMiss::PendingAdmission || reason==TextureCopyMiss::PendingCopy ||
                reason==TextureCopyMiss::BusyProducer || reason==TextureCopyMiss::InboxBudget))
                rememberInterest(tokens[unit]);
            // Actual bytes consume the shared frame budget even when a later
            // unit makes this draw unusable. Start beyond it next frame.
            if(source.bytes)nextCursor=(index+1)%draws.size();
            if(reason!=TextureCopyMiss::Ready && !firstResource)
            {firstResource=tokens[unit];firstRevision=result.publishedRevision;
             firstDraw=index;firstUnit=unit;firstSource=source;
             firstAssetId=sources[unit]->getID();firstTextureType=sources[unit]->getType();}
            ready=ready && reason==TextureCopyMiss::Ready;
            usable=reason==TextureCopyMiss::Ready || (!readyOnly &&
                (reason==TextureCopyMiss::PendingAdmission || reason==TextureCopyMiss::PendingCopy));
        }
        if(!usable)output.reason=reason;
        (void)output.packet.consider(index,tokens.data(),count,usable);
        if(usable)selectedReady=selectedReady && ready;
    }
    request.reofferCursor=nextCursor;
    // Selected payload remains capped at16. Fresh interest rotates at this
    // final install; the previous window was stable only during this scan.
    // Both are metadata only and cannot extend the outer request deadline.
    std::array<std::uint64_t,TextureWantedSet::maxResources> wantedResources{};
    const auto wantedCount=unionInterest(output.packet.resources(),output.packet.resourceCount(),
        pendingInterest,pendingInterestCount,wantedResources);
    const auto admitted=bridge.setNativeTextureWanted(request.owner,request.epoch,frame,request.deadline,
        wantedResources.data(),wantedCount);
    if(admitted==TextureCopyMiss::Ready)
        {request.savedInterest=pendingInterest;request.savedInterestCount=pendingInterestCount;}
    output.ready=output.packet.selectedDraws()!=0 && selectedReady && admitted==TextureCopyMiss::Ready;
    if(admitted!=TextureCopyMiss::Ready)output.reason=admitted;
    else if(output.ready)output.reason=TextureCopyMiss::Ready;
    else if(output.packet.selectedDraws())output.reason=TextureCopyMiss::PendingAdmission;
    if(output.ready || request.lastLog==~U64(0) || frame-request.lastLog>=30)
    {
        request.lastLog=frame;
        LL_INFOS("Firedodo")<<label<<" request="<<request.owner<<" epoch="<<request.epoch
            <<" frame="<<frame<<" deadline="<<request.deadline
            <<" reason="<<textureCopyMissName(output.reason)
            <<" sourceDraws="<<output.packet.sourceDraws()<<" selectedDraws="<<output.packet.selectedDraws()
            <<" skippedUnavailable="<<output.packet.skippedUnavailable()<<" skippedCapacity="<<output.packet.skippedCapacity()
            <<" invalidDraws="<<output.packet.invalidDraws()<<" readyOnly="<<readyOnly
            <<" packetDrawCap="<<TextureDiagnosticPacket::maxDraws<<" packetTextureCap="<<TextureDiagnosticPacket::maxResources
            <<" wanted="<<wantedCount<<" selectedWanted="<<output.packet.resourceCount()
            <<" pendingInterest="<<pendingInterestCount<<" pendingInterestCap="<<pendingInterestLimit
            <<" interestCapacitySkipped="<<interestCapacitySkipped<<" firstResource="<<firstResource
            <<" firstPublishedRevision="<<firstRevision<<" firstSourceDraw="<<firstDraw<<" firstUnit="<<firstUnit
            <<" firstAssetId="<<firstAssetId<<" firstTextureType="<<static_cast<int>(firstTextureType)
            <<" sourceClass="<<textureSourceClassName(firstSource.sourceDiagnostics.sourceClass)
            <<" fetchedType="<<firstSource.sourceDiagnostics.fetchedType
            <<" sourceGate="<<textureSourceGateName(firstSource.sourceDiagnostics.gate)
            <<" currentRaw="<<textureCpuEligibilityName(firstSource.sourceDiagnostics.currentRaw)
            <<" savedRaw="<<textureCpuEligibilityName(firstSource.sourceDiagnostics.savedRaw)
            <<" currentPointer="<<firstSource.sourceDiagnostics.currentPointer
            <<" currentValid="<<firstSource.sourceDiagnostics.currentValid
            <<" savedPointer="<<firstSource.sourceDiagnostics.savedPointer
            <<" bindingRejects="<<bindingRejects
            <<" rawSource="<<static_cast<unsigned>(firstSource.source)<<" rawDiscard="<<firstSource.rawDiscard
            <<" rawWidth="<<firstSource.width<<" rawHeight="<<firstSource.height<<" rawComponents="<<firstSource.components
            <<" offeredBytes="<<firstSource.bytes<<" offeredRevision="<<firstSource.revision
            <<" copiedBytes="<<firstSource.copiedBytes
            <<" backingReason="<<textureBackingReasonName(firstSource.backingReason)
            <<" backingProvenance="<<textureBackingProvenanceName(firstSource.backingProvenance)
            <<" backingReject="<<textureBackingRejectName(firstSource.backingReject)
            <<" backingVisible="<<firstSource.backingVisible<<" backingWanted="<<firstSource.backingWanted
            <<" backingRevision="<<firstSource.backingRevision<<" backingUploadStamp="<<firstSource.backingUploadStamp
            <<" producerCoverage=FetchedCreateOnly"
            <<" lastProducerState="<<textureProducerStateName(firstSource.sourceDiagnostics.producer.state)
            <<" lastProducerSerial="<<firstSource.sourceDiagnostics.producer.serial
            <<" lastProducerIssued="<<firstSource.sourceDiagnostics.producer.issued
            <<" lastProducerDropped="<<firstSource.sourceDiagnostics.producer.dropped
            <<" lastProducerLossHistory="<<firstSource.sourceDiagnostics.producer.lossHistory
            <<" lastProducerResource="<<firstSource.sourceDiagnostics.producer.event.resource
            <<" lastProducerEpoch="<<firstSource.sourceDiagnostics.producer.event.epoch
            <<" lastProducerGeneration="<<firstSource.sourceDiagnostics.producer.event.generation
            <<" lastProducerStamp="<<firstSource.sourceDiagnostics.producer.event.uploadStamp
            <<" lastProducerRevision="<<firstSource.sourceDiagnostics.producer.event.revision
            <<" lastProducerRoute="<<textureProducerRouteName(firstSource.sourceDiagnostics.producer.event.route)
            <<" lastProducerStage="<<textureProducerStageName(firstSource.sourceDiagnostics.producer.event.stage)
            <<" lastProducerAdmission="<<textureProducerAdmissionName(firstSource.sourceDiagnostics.producer.event.admission)
            <<" lastProducerPrepareReason="<<texturePrepareRawReasonName(firstSource.sourceDiagnostics.producer.event.prepareReason)
            <<" lastProducerGlResult="<<textureProducerGlResultName(firstSource.sourceDiagnostics.producer.event.glResult)
            <<" lastProducerPublication="<<textureProducerPublicationName(firstSource.sourceDiagnostics.producer.event.publication)
            <<" diagnosticPacket=1 fullSceneComplete=0 GLReadback=0 misses=";
        for(std::size_t n=0;n<reasons.size();++n)if(reasons[n])
            LL_CONT<<textureCopyMissName(static_cast<TextureCopyMiss>(n))<<':'<<reasons[n]<<',';
        LL_CONT<<" sourceGates=";
        for(std::size_t n=1;n<sourceGates.size();++n)if(sourceGates[n])
            LL_CONT<<textureSourceGateName(static_cast<TextureSourceGate>(n))<<':'<<sourceGates[n]<<',';
        LL_CONT<<LL_ENDL;
    }
    return output;
}

struct FiredodoImpostorFullbrightTargetApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(::glDrawBuffers) glDrawBuffers=::glDrawBuffers;
    decltype(&::glGetError) glGetError=&::glGetError;
};
thread_local firedodo_native::ImpostorAvatarDrawBufferScope firedodoImpostorFullbrightTargets;

// Fullbright has a single fragment output. Keep every other source material
// plane out of GL's undefined unwritten-output routing, including post sweep1.
class FiredodoImpostorFullbrightTargetScope
{
    bool mRequested=false,mReady=true;
public:
    FiredodoImpostorFullbrightTargetScope(const FiredodoImpostorFullbrightTargetScope&)=delete;
    FiredodoImpostorFullbrightTargetScope& operator=(const FiredodoImpostorFullbrightTargetScope&)=delete;
    FiredodoImpostorFullbrightTargetScope()
    {
        mRequested=LLPipeline::sImpostorRender && LLPipeline::sRenderDeferred;
        if(!mRequested) return;
        gGL.flush(); FiredodoImpostorFullbrightTargetApi api;
        const bool recovered=!firedodoImpostorFullbrightTargets.active() ||
            firedodoImpostorFullbrightTargets.end(api);
        mReady=recovered && firedodoImpostorFullbrightTargets.begin(api);
        if(!mReady)
        {
            firedodoImpostorViewerUnsupported(1,"fullbright-post-target-routing-unavailable");
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorFullbrightTargets BEGIN_FAIL "
                << firedodoImpostorFullbrightTargets.diagnostic() << LL_ENDL;
        }
    }
    ~FiredodoImpostorFullbrightTargetScope()
    {
        if(!mRequested || !firedodoImpostorFullbrightTargets.active()) return;
        gGL.flush(); FiredodoImpostorFullbrightTargetApi api;
        if(!firedodoImpostorFullbrightTargets.end(api))
        {
            // Keep the ticket for an explicit retry or source-target teardown.
            firedodoImpostorViewerUnsupported(1,"fullbright-post-target-routing-restore-failed");
            LL_WARNS("Firedodo") << "#Firedodo# ImpostorFullbrightTargets END_FAIL "
                << firedodoImpostorFullbrightTargets.diagnostic() << LL_ENDL;
        }
    }
    bool ready() const { return mReady; }
};
#endif
}

void firedodo_native::discardImpostorFullbrightTargetScope()
{
#if !LL_WINDOWS
    firedodoImpostorFullbrightTargets.discardForDestroyedTargets();
#endif
}

static LLTrace::BlockTimerStatHandle FTM_RENDER_SIMPLE_DEFERRED("Deferred Simple");
static LLTrace::BlockTimerStatHandle FTM_RENDER_GRASS_DEFERRED("Deferred Grass");


void LLDrawPoolGlow::renderPostDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLSLShader* shader = &gDeferredEmissiveProgram;

    LLGLEnable blend(GL_BLEND);
    gGL.flush();
    /// Get rid of z-fighting with non-glow pass.
    LLGLEnable polyOffset(GL_POLYGON_OFFSET_FILL);
#if !LL_WINDOWS
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    if (!firedodoIsNativeD3D12ZeroGlModeActive() && !firedodoIsNativeD3D12UiPassScopeActive())
    {
        glPolygonOffset(-1.0f, -1.0f);
    }
#endif
    gGL.setSceneBlendType(LLRender::BT_ADD);

    LLGLDepthTest depth(GL_TRUE, GL_FALSE);
    gGL.setColorMask(false, true);

    {
#if !LL_WINDOWS
        const bool mainView=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
            !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
        FiredodoOpaqueGlowCaptureScope nativeGlow(mainView,false);
#endif
        //first pass -- static objects
        shader->bind();
        pushBatches(LLRenderPass::PASS_GLOW, true, true);

        // second pass -- rigged objects
        shader = shader->mRiggedVariant;
        shader->bind();
        pushRiggedBatches(LLRenderPass::PASS_GLOW_RIGGED, true, true);
    }

    gGL.setColorMask(true, false);
    gGL.setSceneBlendType(LLRender::BT_ALPHA);
}

LLDrawPoolSimple::LLDrawPoolSimple() :
    LLRenderPass(POOL_SIMPLE)
{
}

static LLTrace::BlockTimerStatHandle FTM_RENDER_ALPHA_MASK("Alpha Mask");

LLDrawPoolAlphaMask::LLDrawPoolAlphaMask() :
    LLRenderPass(POOL_ALPHA_MASK)
{
}

LLDrawPoolFullbrightAlphaMask::LLDrawPoolFullbrightAlphaMask() :
    LLRenderPass(POOL_FULLBRIGHT_ALPHA_MASK)
{
}

//===============================
//DEFERRED IMPLEMENTATION
//===============================

S32 LLDrawPoolSimple::getNumDeferredPasses()
{
    return 1;
}

#if !LL_WINDOWS
static void captureNativeTexturedMeshGeometry(LLRenderPass& pool,
    const std::vector<LLDrawInfo*>& draws,const firedodo_native::GrassFrameView& view,
    const std::vector<std::vector<U32>>& textureBindings,
    const firedodo_native::TerrainLightingParameters* lighting,bool alphaMask,
    bool sourceCapture=false,std::size_t paletteSkips=0,NativeTextureOnceRequest* packetRequest=nullptr);

static void renderCapturedTexturedMesh(LLRenderPass& pool,LLGLSLShader& shader,bool alphaMask,bool light,
    bool mainPresentation=false,bool sourceCapture=false,NativeTextureOnceRequest* packetRequest=nullptr)
{
    FiredodoImpostorSimpleAttachmentMainCapture attachmentMain(mainPresentation,alphaMask);
    auto* worldAudit=mainPresentation?FiredodoRenderBridge::getExistingInstance():nullptr;
    if(worldAudit) worldAudit->beginNativeImpostorWorldSimpleAudit(alphaMask);
    std::vector<LLDrawInfo*> draws;
    std::vector<std::vector<U32>> textureBindings;
    firedodo_native::GrassFrameView view;
    firedodo_native::TerrainLightingParameters lighting;
    std::size_t paletteSkips=0,sourceReserved=0;
    std::size_t sourceBudget=0;
    bool sourceReady=true;
    if(sourceCapture)
    {
        const auto& sink=firedodo_native::probePbrViewerCapture();const auto* face=sink.current();
        sourceReady=face && face->payloadBytes<=sink.byteLimit();
        if(sourceReady)sourceBudget=sink.remainingPayloadBytes();
    }
    const auto reserveSource=[&](std::size_t bytes) {
        if(!sourceCapture)return true;
        if(!sourceReady || bytes>sourceBudget-sourceReserved){sourceReady=false;return false;}
        sourceReserved+=bytes;return true;
    };
    GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
    if(viewport[2]>0 && viewport[3]>0)
    {
        view.width=static_cast<std::uint32_t>(viewport[2]);
        view.height=static_cast<std::uint32_t>(viewport[3]);
    }
    if(light && !FiredodoRenderBridge::getInstance().captureNativeLightingParameters(lighting))
        lighting.preExposure=0.f;
    const auto renderCaptured=[&](U32 type,bool rigged)
    {
        auto* begin=gPipeline.beginRenderMap(type);
        auto* end=gPipeline.endRenderMap(type);
        for(auto iterator=begin;iterator!=end;)
        {
            LLDrawInfo* draw=*iterator; LLCullResult::increment_iterator(iterator,end);
            if(!draw || !draw->mCount) continue; // pushBatch also skips empty draw ranges.
            if(!draw->mVertexBuffer)
            {
                if(sourceCapture)sourceReady=false;
                pool.pushBatch(*draw,true,true); // Preserve the original missing-buffer diagnostic.
                continue;
            }
            if(rigged && (!draw->mAvatar || !draw->mSkinInfo || !LLRenderPass::uploadMatrixPalette(*draw)))
            {
                ++paletteSkips;
                continue; // The original rigged pass also waits for a loaded palette.
            }
            bool drew=false;
            try
            {
            if(alphaMask) LLGLSLShader::sCurBoundShaderPtr->setMinimumAlpha(draw->mAlphaMaskCutoff);
            const std::size_t bindingsCount=draw->mTextureList.size()>1?draw->mTextureList.size():1;
            if(sourceCapture && (draws.size()>=firedodo_native::GrassSnapshot::maxDraws ||
                bindingsCount>firedodo_native::GrassSnapshot::maxCaptureTextures ||
                !reserveSource(sizeof(firedodo_native::GrassDrawMatrices)+sizeof(LLDrawInfo*)+
                    sizeof(std::vector<U32>)+bindingsCount*sizeof(U32))))
            {
                sourceReady=false;pool.pushBatch(*draw,true,true);continue;
            }
            if(sourceCapture)
            {
                GLint cullMode=GL_BACK,frontFace=GL_CCW;
                glGetIntegerv(GL_CULL_FACE_MODE,&cullMode);glGetIntegerv(GL_FRONT_FACE,&frontFace);
                if(!glIsEnabled(GL_CULL_FACE) || cullMode!=GL_BACK || frontFace!=GL_CCW || glGetError()!=GL_NO_ERROR)
                {sourceReady=false;pool.pushBatch(*draw,true,true);continue;}
            }
            firedodo_native::GrassDrawMatrices capturedMatrices;
            bool matricesReady=false;
            LLRenderPass::applyModelMatrix(*draw); gGL.syncMatrices();
            const GLuint program=LLGLSLShader::sCurBoundShaderPtr->mProgramObject;
            const GLint clipLocation=glGetUniformLocation(program,
                rigged?"projection_matrix":"modelview_projection_matrix");
            const GLint modelViewLocation=glGetUniformLocation(program,"modelview_matrix");
            const GLint normalLocation=rigged?-1:glGetUniformLocation(program,"normal_matrix");
            if(clipLocation>=0 && modelViewLocation>=0 && (rigged || normalLocation>=0))
            {
                std::array<float,16> clip{},modelView{}; std::array<float,9> normal{};
                glGetUniformfv(program,clipLocation,clip.data());
                glGetUniformfv(program,modelViewLocation,modelView.data());
                auto& matrices=capturedMatrices;
                matrices.modelViewProjection=firedodo_native::treeClipFromOpenGL(clip);
                matrices.modelView=firedodo_native::treeMatrixFromOpenGL(modelView);
                if(rigged)
                {
                    static_assert(firedodo_native::SkinPalette::maxJoints==LL_MAX_JOINTS_PER_MESH_OBJECT,
                        "Native joint bound must match the object skinning shader");
                    const auto& palette=draw->mAvatar->updateSkinInfoMatrixPalette(draw->mSkinInfo);
                    const auto count=palette.mMatrixPalette.size();
                    if(count && count<=firedodo_native::SkinPalette::maxJoints && palette.mGLMp.size()==count*12)
                    {
                        if(!reserveSource(count*sizeof(std::array<float,12>)))
                        {pool.pushBatch(*draw,true,true);continue;}
                        matrices.skin.joints.resize(count);
                        for(std::size_t joint=0;joint<count;++joint)
                        {
                            std::array<float,12> glJoint{};
                            std::copy_n(palette.mGLMp.data()+joint*12,12,glJoint.begin());
                            matrices.skin.joints[joint]=firedodo_native::skinJointFromOpenGL(glJoint);
                        }
                        matricesReady=true;
                    }
                }
                else
                {
                    glGetUniformfv(program,normalLocation,normal.data());
                    matrices.normalTransform=firedodo_native::treeNormalFromOpenGL(normal);
                    matricesReady=true;
                }
            }
            drew=true;pool.pushBatch(*draw,true,true);
            // The ordinary GL draw always executes. Only the native capture
            // omits a complete attachment already owned by the self atlas.
            if(!attachmentMain.captureAfterDraw(*draw,rigged)) continue;
            if(worldAudit) worldAudit->observeNativeImpostorWorldSimpleCandidate(*draw,rigged,alphaMask);
            draws.push_back(draw);
            if(matricesReady) view.matrices.push_back(std::move(capturedMatrices));
            // bindFast may select a default image while the requested texture
            // is still loading; a null texture selects the white GL texture.
            // Capture what this draw actually sampled before another batch binds.
            struct BindingApi
            {
                decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                decltype(::glActiveTexture) glActiveTexture=::glActiveTexture;
            } bindingApi;
            std::vector<U32> bindings;
            firedodo_native::captureSimpleTextureBindings(bindingApi,
                draw->mTextureList.size()>1?draw->mTextureList.size():1,bindings);
            extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
            if(sourceCapture && !firedodoIsNativeD3D12ZeroGlModeActive())
            {
                GLint active=0;glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
                for(std::size_t unit=0;unit<bindings.size();++unit)
                {
                    glActiveTexture(GL_TEXTURE0+static_cast<GLenum>(unit));
                    GLint sampler=0;glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
                    if(sampler)sourceReady=false;
                }
                glActiveTexture(static_cast<GLenum>(active));
                if(glGetError()!=GL_NO_ERROR)sourceReady=false;
            }
            else if(sourceCapture)
            {
                sourceReady=false;
            }
            textureBindings.push_back(std::move(bindings));
            }
            catch(...)
            {
                if(!sourceCapture)throw;
                sourceReady=false;
                if(!drew)pool.pushBatch(*draw,true,true);
            }
        }
    };
    shader.bind(); renderCaptured(alphaMask?LLRenderPass::PASS_ALPHA_MASK:LLRenderPass::PASS_SIMPLE,false);
    shader.bind(true); renderCaptured(alphaMask?LLRenderPass::PASS_ALPHA_MASK_RIGGED:LLRenderPass::PASS_SIMPLE_RIGGED,true);
    const bool attachmentMainComplete=attachmentMain.finish();
    if(worldAudit) worldAudit->finishNativeImpostorWorldSimpleAudit(attachmentMainComplete,alphaMask);
    if(sourceCapture)
    {
        auto& sink=firedodo_native::probePbrViewerCapture();
        const auto mode=alphaMask?firedodo_native::TexturedMeshMode::AlphaMask:
            firedodo_native::TexturedMeshMode::OpaqueSimple;
        if(!sourceReady || !attachmentMainComplete)
            sink.fail(firedodo_native::PbrMeshMode::Opaque,"local-simple-source-metadata-or-read-budget");
        else if(draws.empty())sink.emptySimple(mode,paletteSkips);
        else captureNativeTexturedMeshGeometry(pool,draws,view,textureBindings,nullptr,alphaMask,true,paletteSkips);
        return;
    }
    if(attachmentMainComplete && !draws.empty()) captureNativeTexturedMeshGeometry(pool,draws,view,textureBindings,
        light?&lighting:nullptr,alphaMask,false,0,packetRequest);
}
#endif

void LLDrawPoolSimple::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
    LLGLDisable blend(GL_BLEND);
#if !LL_WINDOWS
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active() && firedodo_native::probePbrViewerCapture().capturesSimple();
    if(sourceCapture)
    {
        renderCapturedTexturedMesh(*this,gDeferredDiffuseProgram,false,false,false,true);
        return;
    }
    static LLCachedControl<bool> nativeOnce(gSavedSettings,
        "RenderExperimentalD3D12NativeSimpleOnce",false);
    static LLCachedControl<bool> lightingOnce(gSavedSettings,
        "RenderExperimentalD3D12NativeSimpleLightingOnce",false);
    const bool mainView=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    const bool presentation=mainView && FiredodoRenderBridge::getInstance().
        nativeTerrainSkyPresentationIncludesSimple();
    NativeTextureOnceRequest* packetRequest=nullptr;
    if(mainView && simpleTextureOnce.owner &&
        (presentation || !FiredodoRenderBridge::getInstance().nativeTextureStreamingRequested()))
        simpleTextureOnce.finish("NativeSimplePacket","disabled-or-scope-changed");
    if(mainView && !presentation && FiredodoRenderBridge::getInstance().nativeTextureStreamingRequested())
    {
        const U64 frame=LLFrameTimer::getFrameCount();
        const auto epoch=FiredodoRenderBridge::getInstance().nativeTextureStreamingEpoch();
        if(simpleTextureOnce.owner && !simpleTextureOnce.retained && !simpleTextureOnce.valid(epoch,frame))
            simpleTextureOnce.finish("NativeSimplePacket","expired-or-invalidated");
        if(nativeOnce || lightingOnce)
        {
            (void)simpleTextureOnce.begin(epoch,frame,lightingOnce);
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSimpleOnce",false);
            gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSimpleLightingOnce",false);
        }

        if(simpleTextureOnce.owner && !simpleTextureOnce.progress("NativeSimplePacket"))packetRequest=&simpleTextureOnce;
    }
    const bool capture=mainView && (nativeOnce || lightingOnce || presentation || packetRequest);
    if(!capture)
    {
        gDeferredDiffuseProgram.bind();
        pushBatches(LLRenderPass::PASS_SIMPLE,true,true);
        gDeferredDiffuseProgram.bind(true);
        pushRiggedBatches(LLRenderPass::PASS_SIMPLE_RIGGED,true,true);
        return;
    }

    if(presentation)
        firedodo_native::logNativeAvatarPoolCoverageOnce(gPipeline,LLFrameTimer::getFrameCount());
    renderCapturedTexturedMesh(*this,gDeferredDiffuseProgram,false,packetRequest?packetRequest->lighting:(lightingOnce || presentation),presentation,false,packetRequest);
    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSimpleOnce",false);
    gSavedSettings.setBOOL("RenderExperimentalD3D12NativeSimpleLightingOnce",false);
#else
    gDeferredDiffuseProgram.bind();
    pushBatches(LLRenderPass::PASS_SIMPLE,true,true);
    gDeferredDiffuseProgram.bind(true);
    pushRiggedBatches(LLRenderPass::PASS_SIMPLE_RIGGED,true,true);
#endif
}

#if !LL_WINDOWS
static void captureNativeTexturedMeshGeometry(LLRenderPass& pool,const std::vector<LLDrawInfo*>& sourceDraws,
    const firedodo_native::GrassFrameView& sourceView,
    const std::vector<std::vector<U32>>& sourceBindings,
    const firedodo_native::TerrainLightingParameters* lighting,bool alphaMask,bool sourceCapture,std::size_t paletteSkips,
    NativeTextureOnceRequest* packetRequest)
{
    using namespace firedodo_native;
    std::vector<LLDrawInfo*> packetDraws;
    std::vector<std::vector<U32>> packetBindings;
    GrassFrameView packetView;
    if(packetRequest && !sourceCapture)
    {
        if(!sourceView.valid(sourceDraws.size()))
        {packetRequest->finish("NativeSimplePacket","invalid-source-matrices");return;}
        const auto selected=selectNativeTexturePacket(sourceDraws,&sourceBindings,*packetRequest,"NativeSimplePacket");
        if(!selected.ready)return;
        packetView.width=sourceView.width;packetView.height=sourceView.height;packetView.clear=sourceView.clear;
        for(std::size_t n=0;n<selected.packet.selectedDraws();++n)
        {
            const auto index=selected.packet.selectedIndex(n);
            packetDraws.push_back(sourceDraws[index]);packetBindings.push_back(sourceBindings[index]);
            packetView.matrices.push_back(sourceView.matrices[index]);
        }
    }
    const auto& draws=packetRequest?packetDraws:sourceDraws;
    const auto& textureBindings=packetRequest?packetBindings:sourceBindings;
    const auto& inputView=packetRequest?packetView:sourceView;
    struct OwnedDraw
    {
        SimpleTextureBatch geometry;
        GrassDrawSource source;
        std::size_t texture=0;
        std::size_t originalDraw=0;
    };
    GrassSnapshot snapshot;
    GrassFrameView view;view.width=inputView.width;view.height=inputView.height;view.clear=inputView.clear;
    auto check=inputView.valid(draws.size()) && textureBindings.size()==draws.size()?
        GrassCheck::Ready:GrassCheck::InvalidData;
    const char* stage="draw-matrices-or-bindings";
    std::size_t sourceDraw=0,defaultTextures=0;
    const std::size_t textureLimit=alphaMask?GrassSnapshot::maxTextures:
        SimpleTextureCaptureLimits::maxTextures;
    const std::uint64_t textureByteLimit=alphaMask?(std::numeric_limits<std::uint64_t>::max)():
        SimpleTextureCaptureLimits::maxTextureBytes;
    const bool copyTextures=!sourceCapture && FiredodoRenderBridge::getInstance().nativeTextureStreamingRequested();
    std::uint64_t capturedTextureBytes=0;
    std::size_t sourceBudget=0,sourceReserved=0;
    if(sourceCapture)
    {
        const auto& sink=probePbrViewerCapture();const auto* face=sink.current();
        if(!face || face->payloadBytes>sink.byteLimit())
            {check=GrassCheck::Limit;stage="source-payload-scope";}
        else sourceBudget=sink.remainingPayloadBytes();
    }
    const auto reserveSource=[&](std::size_t bytes) {
        if(!sourceCapture)return true;
        if(bytes>sourceBudget-sourceReserved)return false;
        sourceReserved+=bytes;return true;
    };
    SimpleNormalRepairStats normalRepairs;
    SimpleUVRecoveryStats uvRepairs;
    std::vector<OwnedDraw> owned;
    std::vector<SkyTextureSnapshot> textures;
    std::vector<GLuint> textureNames;
    ViewerWorldCaptureBucketCounter registryBuckets;
    std::size_t registryResolvedDraws=0,registryContentUpdates=0;
    const auto registryFrame=static_cast<Id>(LLFrameTimer::getFrameCount());
    const auto registryDomain=sourceCapture?
        (alphaMask?ViewerWorldDrawDomain::AlphaMaskProbeSource:ViewerWorldDrawDomain::SimpleProbeSource):
        (alphaMask?ViewerWorldDrawDomain::SimpleAlphaMask:ViewerWorldDrawDomain::SimpleOpaque);
    const auto toRegistryUuid=[](const LLUUID& id)
    {
        WorldObjectRegistryUuid bytes{};
        std::memcpy(bytes.data(),id.mData,bytes.size());
        return bytes;
    };
    try
    {
        for(std::size_t drawIndex=0;check==GrassCheck::Ready && drawIndex<draws.size();++drawIndex)
        {
            sourceDraw=drawIndex; stage="source-draw";
            const auto* draw=draws[drawIndex];
            if(!draw || !draw->mVertexBuffer || !draw->mCount || draw->mEnd<draw->mStart)
                { check=GrassCheck::Missing; break; }
            auto* buffer=draw->mVertexBuffer.get();
            const U32 first=draw->mStart,count=U32(draw->mEnd)-first+1;
            stage="buffer-range";
            if(first>=buffer->getNumVerts() || count>buffer->getNumVerts()-first ||
               draw->mOffset>buffer->getNumIndices() || draw->mCount>buffer->getNumIndices()-draw->mOffset)
                { check=GrassCheck::InvalidData; break; }
            if(count>GrassSnapshot::maxVertices || draw->mCount>GrassSnapshot::maxIndices)
                { check=GrassCheck::Limit; break; }
            const bool indexed=draw->mTextureList.size()>1;
            if(sourceCapture)
            {
                // Budget the original ranges and texture splitting before
                // mapping/copying any source geometry or pose. GL draws have
                // already executed; failure rejects only this capture.
                // Non-indexed draws have one texture group (groupCount=1) and
                // copy each source vertex at most once; multi-texture draws
                // budget worst-case A,B,A triangle runs.
                const auto poseBytes=inputView.matrices[drawIndex].skin.joints.size()*sizeof(std::array<float,12>);
                constexpr std::size_t perGroupFixedBytes=
                    sizeof(OwnedDraw)+sizeof(GrassDraw)+sizeof(GrassDrawSource)+sizeof(GrassDrawMatrices);
                std::size_t drawReserveBytes=0;
                if(!simpleSourceDrawReserveBytes(indexed,static_cast<std::size_t>(count),
                    static_cast<std::size_t>(draw->mCount),perGroupFixedBytes,poseBytes,drawReserveBytes) ||
                    !reserveSource(drawReserveBytes))
                    {stage="source-geometry-read-budget";check=GrassCheck::Limit;break;}
            }
            std::vector<GrassVertex> vertices(count);
            std::vector<std::uint32_t> textureIndices(count),indices(draw->mCount);
            LLStrider<LLVector4a> position;
            LLStrider<LLVector3> normal;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> color;
            LLStrider<LLVector4a> weights;
            LLStrider<U16> element;
            const bool rigged=!inputView.matrices[drawIndex].skin.joints.empty();
            stage="vertex-and-index-map";
            const bool mapped=buffer->getVertexStrider(position,first,count) &&
                buffer->getNormalStrider(normal,first,count) && buffer->getTexCoord0Strider(uv,first,count) &&
                buffer->getColorStrider(color,first,count) &&
                (!rigged || buffer->getWeight4Strider(weights,first,count)) &&
                buffer->getIndexStrider(element,draw->mOffset,draw->mCount);
            if(!mapped) { buffer->unmapBuffer(); check=GrassCheck::Missing; break; }
            for(U32 vertex=0;vertex<count;++vertex)
            {
                const auto* p=position[vertex].getF32ptr();
                vertices[vertex].position={{p[0],p[1],p[2]}};
                vertices[vertex].normal={{normal[vertex].mV[0],normal[vertex].mV[1],normal[vertex].mV[2]}};
                vertices[vertex].uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                vertices[vertex].color={{color[vertex].mV[0],color[vertex].mV[1],
                    color[vertex].mV[2],color[vertex].mV[3]}};
                if(rigged) std::copy_n(weights[vertex].getF32ptr(),4,vertices[vertex].weights.begin());
                // The fourth lane contains integer bits, not a float conversion.
                if(indexed) std::memcpy(&textureIndices[vertex],p+3,sizeof(std::uint32_t));
            }
            for(U32 index=0;index<draw->mCount;++index)
            {
                if(element[index]<first || element[index]>draw->mEnd)
                    { check=GrassCheck::InvalidData; break; }
                indices[index]=element[index]-first;
            }
            buffer->unmapBuffer();
            if(check!=GrassCheck::Ready) break;
            std::vector<SimpleTextureBatch> groups;
            stage="texture-index-split";
            check=splitSimpleTextureBatch(vertices,indices,textureIndices,
                indexed?draw->mTextureList.size():1,groups);
            if(check!=GrassCheck::Ready) break;
            const auto* primaryTexture=draw->mTexture.notNull()?draw->mTexture.get():
                ((indexed && !draw->mTextureList.empty())?draw->mTextureList[0].get():nullptr);
            const GLuint primaryTexName=!textureBindings[drawIndex].empty()?textureBindings[drawIndex][0]:0u;
            ViewerWorldDrawIdentityDescriptor drawBaseDesc{};
            drawBaseDesc.domain=registryDomain;
            drawBaseDesc.frame=registryFrame;
            if(draw->mFiredodoOwnerID.notNull()) drawBaseDesc.ownerUuid=toRegistryUuid(draw->mFiredodoOwnerID);
            else if(draw->mAvatar.notNull() && draw->mAvatar->getID().notNull())
                drawBaseDesc.ownerUuid=toRegistryUuid(draw->mAvatar->getID());
            if(draw->mSkinInfo.notNull())
                drawBaseDesc.ownerLifetimeCookie=reinterpret_cast<std::uintptr_t>(draw->mSkinInfo.get()) ^
                    reinterpret_cast<std::uintptr_t>(draw->mAvatar.get());
            else if(draw->mAvatar.notNull())
                drawBaseDesc.ownerLifetimeCookie=reinterpret_cast<std::uintptr_t>(draw->mAvatar.get());
            else drawBaseDesc.ownerLifetimeCookie=reinterpret_cast<std::uintptr_t>(&pool);
            drawBaseDesc.exclusiveOwnerCookie=false;
            drawBaseDesc.skinHash=draw->mSkinInfo.notNull()?static_cast<std::uint64_t>(draw->mSkinInfo->mHash):0ull;
            drawBaseDesc.faceMask=draw->mFiredodoFaceMask!=0?static_cast<std::uint64_t>(draw->mFiredodoFaceMask):
                ((static_cast<std::uint64_t>(draw->mShaderMask)<<16) |
                 (static_cast<std::uint64_t>(draw->mBump)<<8) |
                 (static_cast<std::uint64_t>(draw->mShiny)<<2) |
                 (draw->mFullbright?2ull:0ull) | (draw->mHasGlow?1ull:0ull));
            if(draw->mMaterialID.notNull()) drawBaseDesc.materialUuid=toRegistryUuid(draw->mMaterialID);
            if(primaryTexture && primaryTexture->getID().notNull())
                drawBaseDesc.textureUuid=toRegistryUuid(primaryTexture->getID());
            drawBaseDesc.textureResourceId=(primaryTexture && primaryTexture->getNativeCopyTextureResource())?
                primaryTexture->getNativeCopyTextureResource():static_cast<std::uint64_t>(primaryTexName);
            drawBaseDesc.bufferLifetimeCookie=reinterpret_cast<std::uintptr_t>(buffer);
            drawBaseDesc.viewerMetadataCookie=(static_cast<std::uint64_t>(buffer->getTypeMask())<<32) ^
                (static_cast<std::uint64_t>(buffer->getNumVerts())<<16) ^
                static_cast<std::uint64_t>(buffer->getNumIndices());
            drawBaseDesc.bucketDrawOrdinal=registryBuckets.nextOrdinal(drawBaseDesc);
            for(std::size_t groupIndex=0;groupIndex<groups.size();++groupIndex)
            {
                auto& group=groups[groupIndex];
                stage="invalid-uv-recovery";
                GrassCaptureDiagnostic firstInvalidUV;
                bool hasInvalidUV=false;
                for(std::size_t vertex=0;vertex<group.vertices.size() && !hasInvalidUV;++vertex)
                {
                    for(std::size_t component=0;component<group.vertices[vertex].uv.size();++component)
                        if(!std::isfinite(group.vertices[vertex].uv[component]))
                        {
                            firstInvalidUV={drawIndex,vertex,component,"uv",group.vertices[vertex].uv[component]};
                            hasInvalidUV=true;
                            break;
                        }
                }
                SimpleUVRecoveryStats repairedUV;
                GrassCaptureDiagnostic uvDiagnostic;
                check=recoverSimpleInvalidUVs(group.vertices,group.indices,repairedUV,&uvDiagnostic);
                if(check!=GrassCheck::Ready)
                {
                    LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskUVRecovery ":"NativeSimpleUVRecovery ")
                        << "sourceDraw=" << drawIndex << " element=" << uvDiagnostic.element
                        << " attribute=" << uvDiagnostic.attribute << " component=" << uvDiagnostic.component
                        << " value=" << uvDiagnostic.value << " skinned=" << rigged << LL_ENDL;
                    break;
                }
                uvRepairs.repairedVertices+=repairedUV.repairedVertices;
                uvRepairs.repairedComponents+=repairedUV.repairedComponents;
                uvRepairs.neighborComponents+=repairedUV.neighborComponents;
                uvRepairs.zeroFallbackComponents+=repairedUV.zeroFallbackComponents;
                if(repairedUV.repairedComponents)
                {
                    const auto& first=group.vertices[firstInvalidUV.element];
                    LL_INFOS("Firedodo") << (alphaMask?"NativeAlphaMaskUVRecovery PASS ":"NativeSimpleUVRecovery PASS ")
                        << "sourceDraw=" << drawIndex << " textureGroup=" << groupIndex
                        << " textureIndex=" << group.textureIndex
                        << " sourceStart=" << draw->mStart << " sourceEnd=" << draw->mEnd
                        << " sourceOffset=" << draw->mOffset << " sourceCount=" << draw->mCount
                        << " bufferId=" << reinterpret_cast<std::uintptr_t>(buffer)
                        << " element=" << firstInvalidUV.element << " component=" << firstInvalidUV.component
                        << " sourceValue=" << firstInvalidUV.value
                        << " recoveredValue=" << first.uv[firstInvalidUV.component]
                        << " position=" << first.position[0] << ',' << first.position[1] << ',' << first.position[2]
                        << " skinned=" << rigged
                        << " repairedVertices=" << repairedUV.repairedVertices
                        << " repairedComponents=" << repairedUV.repairedComponents
                        << " neighborComponents=" << repairedUV.neighborComponents
                        << " zeroFallbackComponents=" << repairedUV.zeroFallbackComponents
                        << " policy=original-finite-incident-edge-mean-or-zero undefinedUVParity=0" << LL_ENDL;
                }
                stage="normal-reconstruction";
                SimpleNormalRepairStats repaired;
                check=repairSimpleNormals(group.vertices,group.indices,repaired);
                if(check!=GrassCheck::Ready) break;
                normalRepairs.repaired+=repaired.repaired;
                normalRepairs.fallback+=repaired.fallback;
                stage="effective-texture-binding";
                auto* texture=indexed?draw->mTextureList[group.textureIndex].get():draw->mTexture.get();
                const auto unit=indexed?group.textureIndex:0u;
                if(unit>=textureBindings[drawIndex].size()) { check=GrassCheck::Missing; break; }
                const GLuint name=textureBindings[drawIndex][unit];
                if(!name) { check=GrassCheck::Missing; break; }
                if(!texture || !texture->getTexName()) ++defaultTextures;
                std::size_t textureIndex=0;
                for(;textureIndex<textureNames.size();++textureIndex) if(textureNames[textureIndex]==name) break;
                if(textureIndex==textures.size())
                {
                    if(textures.size()>=textureLimit)
                        { stage="unique-texture-limit"; check=GrassCheck::Limit; break; }
                    struct Api
                    {
                        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
                        decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                        decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                        decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                        decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                        decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                    } api;
                    SkyTextureSnapshot captured; std::string diagnostics;
                    stage="texture-readback";
                    auto* cache=sourceCapture?probePbrViewerCapture().textureCache():nullptr;
                    std::uint64_t newlyReadBytes=0;
                    const auto textureCheck=copyTextures?
                        (texture && texture->getTexName()==name && captureNativeCopyMaterialTexture(texture,captured)?
                            SkyTextureCheck::Ready:SkyTextureCheck::Missing):
                        captureCachedSkyTexture2D(cache,api,name,0,gGLManager.mHasAnisotropic,
                            SkyTextureRole::Environment,name,captured,&diagnostics,nullptr,
                            textureByteLimit-capturedTextureBytes,
                            sourceCapture?static_cast<std::uint64_t>(sourceBudget-sourceReserved):SkyTextureSnapshot::maxBytes,
                            &newlyReadBytes);
                    if(copyTextures) stage="native-copy-pending-or-unsupported";
                    if(textureCheck!=SkyTextureCheck::Ready)
                    {
                        LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskTextureCapture ":"NativeSimpleTextureCapture ") << "sourceDraw=" << drawIndex
                            << " unit=" << unit << " texture=" << name
                            << " check=" << static_cast<unsigned>(textureCheck)
                            << " " << diagnostics << LL_ENDL;
                        check=textureCheck==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported;
                        break;
                    }
                    const auto fullTextureBytes=skyTextureMipBytes(captured);
                    if(fullTextureBytes>textureByteLimit-capturedTextureBytes ||
                        newlyReadBytes>(std::numeric_limits<std::size_t>::max)() ||
                        !reserveSource(static_cast<std::size_t>(newlyReadBytes)))
                        {check=GrassCheck::Limit;break;}
                    capturedTextureBytes+=fullTextureBytes;
                    if(cache)cache->markCharged(name);
                    textureNames.push_back(name); textures.push_back(std::move(captured));
                }
                OwnedDraw output; output.geometry=std::move(group); output.texture=textureIndex;
                output.originalDraw=drawIndex;
                output.source.skinned=rigged;
                if(alphaMask) output.source.alphaCutoff=draw->mAlphaMaskCutoff;




                if(draw->mModelMatrix)
                {
                    std::array<float,16> gl{}; std::memcpy(gl.data(),draw->mModelMatrix->mMatrix,sizeof(gl));
                    output.source.model=treeMatrixFromOpenGL(gl);
                }
                if(draw->mTextureMatrix && !indexed)
                {
                    std::array<float,16> gl{}; std::memcpy(gl.data(),draw->mTextureMatrix->mMatrix,sizeof(gl));
                    output.source.textureMatrix=treeMatrixFromOpenGL(gl);
                }
                stage="world-object-registry";
                auto groupDesc=drawBaseDesc;
                groupDesc.groupOrdinal=static_cast<std::uint32_t>(groupIndex);
                groupDesc.textureUnitIndex=static_cast<std::uint32_t>(unit);
                if(validWorldObjectRegistryUuid(groupDesc.ownerUuid) || groups.size()==1)
                {
                    groupDesc.textureUuid=(texture && texture->getID().notNull())?
                        toRegistryUuid(texture->getID()):WorldObjectRegistryUuid{};
                    groupDesc.textureResourceId=(texture && texture->getNativeCopyTextureResource())?
                        texture->getNativeCopyTextureResource():static_cast<std::uint64_t>(name);
                }
                WorldObjectRegistryMutationReceipt registryReceipt{};
                if(!FiredodoRenderBridge::getInstance().resolveNativeWorldDrawGeometry(
                    groupDesc,
                    output.geometry.vertices,output.geometry.indices,
                    output.source.model,output.source.textureMatrix,
                    &inputView.matrices[drawIndex].skin.joints,
                    output.source.alphaCutoff,rigged,





                    output.source.resource,output.source.revision,&registryReceipt))
                {
                    check=GrassCheck::InvalidData; break;
                }
                ++registryResolvedDraws;
                if(registryReceipt.geometryBufferUpdated) ++registryContentUpdates;
                owned.push_back(std::move(output)); view.matrices.push_back(inputView.matrices[drawIndex]);
                if(owned.size()>GrassSnapshot::maxDraws) { check=GrassCheck::Limit; break; }
            }
        }
        if(check==GrassCheck::Ready)
        {
            stage="owned-snapshot";
            std::vector<GrassDrawSource> sources;
            for(auto& draw:owned)
            {
                draw.source.vertices=draw.geometry.vertices.data(); draw.source.vertexCount=draw.geometry.vertices.size();
                draw.source.indices=draw.geometry.indices.data(); draw.source.indexCount=draw.geometry.indices.size();
                draw.source.texture=&textures[draw.texture]; sources.push_back(draw.source);
            }
            static Id epoch=0;
            const auto frame=static_cast<Id>(LLFrameTimer::getFrameCount());
            GrassCaptureDiagnostic diagnostics;
            const auto captureEpoch=packetRequest?packetRequest->epoch:++epoch;
            check=snapshot.capture({frame,captureEpoch,static_cast<Id>(reinterpret_cast<std::uintptr_t>(&pool)),frame},
                sources.data(),sources.size(),&diagnostics,textureLimit,textureByteLimit);
            if(check==GrassCheck::InvalidData)
            {
                LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskDataCapture ":"NativeSimpleDataCapture ") << "sourceDraw="
                    << (diagnostics.sourceDraw<owned.size()?owned[diagnostics.sourceDraw].originalDraw:0)
                    << " nativeDraw=" << diagnostics.sourceDraw << " element=" << diagnostics.element
                    << " attribute=" << diagnostics.attribute << " component=" << diagnostics.component
                    << " value=" << diagnostics.value << LL_ENDL;
                if(diagnostics.sourceDraw<owned.size() &&
                   diagnostics.element<owned[diagnostics.sourceDraw].geometry.vertices.size())
                {
                    const auto& vertex=owned[diagnostics.sourceDraw].geometry.vertices[diagnostics.element];
                    LL_WARNS("Firedodo") << (alphaMask?"NativeAlphaMaskDataVertex ":"NativeSimpleDataVertex ") << "weights=" << vertex.weights[0]
                        << ',' << vertex.weights[1] << ',' << vertex.weights[2] << ',' << vertex.weights[3]
                        << " jointCount=" << view.matrices[diagnostics.sourceDraw].skin.joints.size()
                        << " skinned=" << owned[diagnostics.sourceDraw].source.skinned << LL_ENDL;
                }
            }
        }
    }
    catch(const std::exception&) { snapshot.clear(); check=GrassCheck::Limit; }
    if(sourceCapture)
    {
        auto& sink=probePbrViewerCapture();
        const auto mode=alphaMask?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple;
        const auto capturedDraws=snapshot.draws().size();
        const auto rigged=static_cast<std::size_t>(std::count_if(snapshot.draws().begin(),snapshot.draws().end(),
            [](const GrassDraw& draw){return draw.skinned;}));
        const bool captured=check==GrassCheck::Ready && sink.captureSimple(mode,std::move(snapshot),std::move(view),
            capturedDraws,capturedDraws-rigged,rigged,paletteSkips);
        if(!captured)sink.fail(PbrMeshMode::Opaque,stage,draws.size(),capturedDraws);
        LL_INFOS("Firedodo") << "NativeBoundedSimpleSourceCapture " << (captured?"CAPTURED":"FAIL")
            << " alphaMask=" << alphaMask << " check=" << static_cast<unsigned>(check) << " stage=" << stage
            << " sourceDraws=" << draws.size() << " capturedDraws=" << capturedDraws
            << " riggedDraws=" << rigged << " riggedUnloadedPaletteSkips=" << paletteSkips
            << " reservedSourceBytes=" << sourceReserved << " sourceReadBudget=" << sourceBudget
            << " fullSceneComplete=0 nativeSubmission=0 sourceImageImports=0 probeImageImports=0" << LL_ENDL;
        return;
    }
    bool submitted=false;
#if LL_WINDOWS
    if(check==GrassCheck::Ready)
    {
        stage="native-render";
        if(packetRequest)
        {
            const RetainedOnceKey key{packetRequest->owner,snapshot.identity().resource,packetRequest->epoch,NativeOnceKind::Simple};
            const auto result=FiredodoRenderBridge::getInstance().queueNativeTextureOnce(key,
                packetRequest->start,packetRequest->deadline,draws.size(),snapshot,view,lighting);
            if(result==NativeOnceResult::Pending) { packetRequest->key=key; packetRequest->retained=true; }
            submitted=result==NativeOnceResult::Submitted;
        }
        else submitted=alphaMask?FiredodoRenderBridge::getInstance().runNativeAlphaMaskDiagnostic(snapshot,view,lighting):
            FiredodoRenderBridge::getInstance().runNativeSimpleDiagnostic(snapshot,view,lighting);
    }
#endif
    LL_INFOS("Firedodo") << (alphaMask?"NativeAlphaMaskCapture ":"NativeSimpleCapture ") << "check=" << static_cast<unsigned>(check)
        << " stage=" << stage << " sourceDraw=" << sourceDraw << " sourceDraws=" << draws.size()
        << " defaultTextures=" << defaultTextures
        << " capturedTextures=" << textures.size() << " textureLimit=" << textureLimit
        << " capturedTextureBytes=" << capturedTextureBytes << " textureByteLimit=" << textureByteLimit
        << " repairedNormals=" << normalRepairs.repaired << " degenerateNormalFallbacks=" << normalRepairs.fallback
        << " recoveredUVVertices=" << uvRepairs.repairedVertices
        << " recoveredUVComponents=" << uvRepairs.repairedComponents
        << " neighborUVComponents=" << uvRepairs.neighborComponents
        << " zeroFallbackUVComponents=" << uvRepairs.zeroFallbackComponents
        << " draws=" << snapshot.draws().size() << " vertices=" << snapshot.vertices().size()
        << " indices=" << snapshot.indices().size() << " textures=" << snapshot.textures().size()
        << " riggedDraws=" << std::count_if(view.matrices.begin(),view.matrices.end(),
            [](const auto& matrices) { return !matrices.skin.joints.empty(); })
        << " nativeSubmission=" << submitted
        << " registryResolvedDraws=" << registryResolvedDraws
        << " registryContentUpdates=" << registryContentUpdates
        << " diagnosticPacket=" << (packetRequest!=nullptr)
        << " fullSceneComplete=0 packetSourceDraws=" << sourceDraws.size()
        << (alphaMask?" coverage=PASS_ALPHA_MASK,PASS_ALPHA_MASK_RIGGED":" coverage=PASS_SIMPLE,PASS_SIMPLE_RIGGED")
        << LL_ENDL;
    if(packetRequest && !packetRequest->retained)
        packetRequest->finish("NativeSimplePacket",submitted?"submitted":"native-capture-or-render-failed");
    if(!submitted && (alphaMask?
       FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesAlphaMask():
       FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesSimple()))
        FiredodoRenderBridge::getInstance().cancelNativeTerrainSkyPresentation(alphaMask?
            "native-alpha-mask-capture-or-render-failed":"native-simple-capture-or-render-failed");
}
#endif

static LLTrace::BlockTimerStatHandle FTM_RENDER_ALPHA_MASK_DEFERRED("Deferred Alpha Mask");


void LLDrawPoolAlphaMask::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_ALPHA_MASK_DEFERRED);
    LLGLDisable blend(GL_BLEND);
#if !LL_WINDOWS
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active() && firedodo_native::probePbrViewerCapture().capturesSimple();
    if(sourceCapture)
    {
        renderCapturedTexturedMesh(*this,gDeferredDiffuseAlphaMaskProgram,true,false,false,true);
        return;
    }
    const bool mainView=!LLPipeline::sReflectionRender && !LLPipeline::sShadowRender &&
        !LLPipeline::sRenderingHUDs && !LLPipeline::sImpostorRender && !gCubeSnapshot;
    if(mainView && FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesAlphaMask())
    {
        renderCapturedTexturedMesh(*this,gDeferredDiffuseAlphaMaskProgram,true,true,true);
        return;
    }
#endif
    gDeferredDiffuseAlphaMaskProgram.bind();
    pushMaskBatches(LLRenderPass::PASS_ALPHA_MASK,true,true);
    gDeferredDiffuseAlphaMaskProgram.bind(true);
    pushRiggedMaskBatches(LLRenderPass::PASS_ALPHA_MASK_RIGGED,true,true);
}

// grass drawpool
// Main-thread observation only. This state does not own or alter Once work.
#if !LL_WINDOWS
namespace
{
firedodo_native::GrassOnceDiagnostics grassOnceDiagnostics;
std::uint8_t grassOnceDiagnosticFlags()
{
    static LLCachedControl<bool> native(gSavedSettings,"RenderExperimentalD3D12NativeGrassOnce",false);
    static LLCachedControl<bool> lighting(gSavedSettings,"RenderExperimentalD3D12NativeGrassLightingOnce",false);
    static LLCachedControl<bool> capture(gSavedSettings,"RenderExperimentalD3D12NativeGrassCaptureOnce",false);
    return static_cast<std::uint8_t>((native?1u:0u)|(lighting?2u:0u)|(capture?4u:0u));
}
firedodo_native::GrassOnceDiagnosticContext grassOnceDiagnosticContext(std::uint8_t flags)
{
    firedodo_native::GrassOnceDiagnosticContext context;
    context.frame=LLFrameTimer::getFrameCount();context.intentFlags=flags;
    static LLCachedControl<bool> copy_requested(gSavedSettings,"RenderD3D12TextureStreaming",false);
    context.copyRequested=copy_requested;
    context.scopeMask=(LLPipeline::sReflectionRender?1u:0u)|(LLPipeline::sShadowRender?2u:0u)|
        (LLPipeline::sRenderingHUDs?4u:0u)|(LLPipeline::sImpostorRender?8u:0u)|(gCubeSnapshot?16u:0u);
    context.mainView=context.scopeMask==0;
    context.poolEnabled=gPipeline.hasRenderType(LLDrawPool::POOL_GRASS);
    context.passEmpty=gPipeline.beginRenderMap(LLRenderPass::PASS_GRASS)==gPipeline.endRenderMap(LLRenderPass::PASS_GRASS);
    if(const auto* bridge=FiredodoRenderBridge::getExistingInstance())
    {
        context.epoch=bridge->nativeTextureStreamingEpoch();
        context.copyRequested=bridge->nativeTextureStreamingRequested();
        context.presentationRequested=bridge->nativeTerrainSkyPresentationIncludesGrass();
    }
    return context;
}
void logGrassOnceDiagnostic(const firedodo_native::GrassOnceDiagnosticEvent& event)
{
    if(!event)return;
    LL_INFOS("Firedodo")<<"NativeGrassDiag v1 stage="<<firedodo_native::grassOnceDiagnosticKindName(event.kind)
        <<" intent="<<event.intent<<" request="<<event.request<<" epoch="<<event.epoch
        <<" intentEpoch="<<event.intentEpoch<<" frame="<<event.frame<<" startFrame="<<event.start
        <<" diagnosticDeadline="<<event.deadline<<" requestDeadline="<<event.requestDeadline
        <<" reason="<<firedodo_native::grassOnceDiagnosticReasonName(event.reason)
        <<" requestedFlags="<<static_cast<U32>(event.requestedFlags)
        <<" observedFlags="<<static_cast<U32>(event.observedFlags)
        <<" mainView="<<event.mainView<<" globalMainSeen="<<event.globalMainSeen<<" poolMainSeen="<<event.poolMainSeen
        <<" scopeMask="<<event.scopeMask<<" copyRequested="<<event.copyRequested
        <<" presentationRequested="<<event.presentationRequested<<" poolEnabled="<<event.poolEnabled
        <<" passEmpty="<<event.passEmpty<<" armAccepted="<<event.armAccepted<<" sourceDraws="<<event.sourceDraws
        <<" emission="<<static_cast<U32>(event.emission)<<" terminal="<<event.terminal
        <<" maxFrames=120 maxEmissions=8 diagnosticOnly=1"<<LL_ENDL;
}
void logGrassOnceDiagnostics(const firedodo_native::GrassOnceDiagnosticEvents& events)
{
    for(std::size_t index=0;index<events.count;++index)logGrassOnceDiagnostic(events.events[index]);
}
}
#endif

void LLDrawPoolGrass::pollOnceDiagnostics()
{
#if !LL_WINDOWS
    const auto flags=grassOnceDiagnosticFlags();
    if(!flags && !grassOnceDiagnostics.active())
    {
        firedodo_native::GrassOnceDiagnosticContext idle;
        idle.frame=LLFrameTimer::getFrameCount();
        (void)grassOnceDiagnostics.poll(idle); // Observe automatic flag consumption without touching the bridge.
        return;
    }
    logGrassOnceDiagnostics(grassOnceDiagnostics.poll(grassOnceDiagnosticContext(flags)));
#endif
}

LLDrawPoolGrass::LLDrawPoolGrass() :
 LLRenderPass(POOL_GRASS)
{

}

void LLDrawPoolGrass::renderDeferred(S32 pass)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL;
#if !LL_WINDOWS
    pollOnceDiagnostics();
    if(grassOnceDiagnostics.active())
    {
        const auto context=grassOnceDiagnosticContext(grassOnceDiagnosticFlags());
        logGrassOnceDiagnostic(grassOnceDiagnostics.entry(context));
        if(!context.mainView)
            logGrassOnceDiagnostic(grassOnceDiagnostics.gate(context,firedodo_native::GrassOnceDiagnosticReason::MainViewExcluded));
        else if(context.presentationRequested)
            logGrassOnceDiagnostic(grassOnceDiagnostics.gate(context,firedodo_native::GrassOnceDiagnosticReason::PresentationScope));
        else if(!context.copyRequested)
            logGrassOnceDiagnostic(grassOnceDiagnostics.gate(context,firedodo_native::GrassOnceDiagnosticReason::CopyDisabled));
    }
    firedodo_probe_environment_capture::Grass localSourceGrass(this);
    {
        gDeferredNonIndexedDiffuseAlphaMaskProgram.bind();
        gDeferredNonIndexedDiffuseAlphaMaskProgram.setMinimumAlpha(0.5f);

        static LLCachedControl<bool> capture_once(gSavedSettings,
            "RenderExperimentalD3D12NativeGrassCaptureOnce",false);
        static LLCachedControl<bool> native_once(gSavedSettings,
            "RenderExperimentalD3D12NativeGrassOnce",false);
        static LLCachedControl<bool> lighting_once(gSavedSettings,
            "RenderExperimentalD3D12NativeGrassLightingOnce",false);
        const bool main_view=!LLPipeline::sReflectionRender &&
            !LLPipeline::sShadowRender && !LLPipeline::sRenderingHUDs &&
            !LLPipeline::sImpostorRender && !gCubeSnapshot;
        const bool presentation_grass_requested=FiredodoRenderBridge::getInstance().
            nativeTerrainSkyPresentationIncludesGrass();
        NativeTextureOnceRequest* packetRequest=nullptr;
        if(main_view && grassTextureOnce.owner &&
            (presentation_grass_requested || !FiredodoRenderBridge::getInstance().nativeTextureStreamingRequested()))
            grassTextureOnce.finish("NativeGrassPacket","disabled-or-scope-changed");
        if(main_view && !presentation_grass_requested && FiredodoRenderBridge::getInstance().nativeTextureStreamingRequested())
        {
            const U64 frame=LLFrameTimer::getFrameCount();
            const auto epoch=FiredodoRenderBridge::getInstance().nativeTextureStreamingEpoch();
            if(grassTextureOnce.owner && !grassTextureOnce.retained && !grassTextureOnce.valid(epoch,frame))
                grassTextureOnce.finish("NativeGrassPacket","expired-or-invalidated");
            if(native_once || lighting_once)
            {
                const bool armed=grassTextureOnce.begin(epoch,frame,lighting_once);
                logGrassOnceDiagnostic(grassOnceDiagnostics.arm(grassOnceDiagnosticContext(grassOnceDiagnosticFlags()),
                    armed,grassTextureOnce.owner,grassTextureOnce.deadline));
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeGrassOnce",false);
                gSavedSettings.setBOOL("RenderExperimentalD3D12NativeGrassLightingOnce",false);
                pollOnceDiagnostics(); // Track the existing reset; diagnostic code does not consume flags.
            }

            if(grassTextureOnce.owner && !grassTextureOnce.progress("NativeGrassPacket"))packetRequest=&grassTextureOnce;
        }
        const bool light_requested=(lighting_once || presentation_grass_requested ||
            (packetRequest && packetRequest->lighting)) && main_view;
        const bool native_requested=(native_once || light_requested || packetRequest) && main_view;
        const bool capture=(capture_once || native_requested) && main_view;
        std::vector<LLDrawInfo*> capturedDraws;
        firedodo_native::GrassFrameView nativeView;
        firedodo_native::TerrainLightingParameters nativeLighting;
        if(native_requested)
        {
            GLint viewport[4]={}; glGetIntegerv(GL_VIEWPORT,viewport);
            if(viewport[2]>0 && viewport[3]>0)
            {
                nativeView.width=static_cast<std::uint32_t>(viewport[2]);
                nativeView.height=static_cast<std::uint32_t>(viewport[3]);
            }
            if(light_requested && !FiredodoRenderBridge::getInstance().
                captureNativeLightingParameters(nativeLighting)) nativeLighting.preExposure=0.f;
        }
        auto* begin=gPipeline.beginRenderMap(LLRenderPass::PASS_GRASS);
        auto* end=gPipeline.endRenderMap(LLRenderPass::PASS_GRASS);
        if(capture && begin==end)
            logGrassOnceDiagnostic(grassOnceDiagnostics.emptyMap(grassOnceDiagnosticContext(grassOnceDiagnosticFlags())));
        for(auto iterator=begin;iterator!=end;)
        {
            LLDrawInfo* draw=*iterator;
            LLCullResult::increment_iterator(iterator,end);
            if(capture && draw) capturedDraws.push_back(draw);
            extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
            if(native_requested && draw && nativeView.width && nativeView.height &&
               !firedodoIsNativeD3D12ZeroGlModeActive())
            {
                applyModelMatrix(*draw);
                gGL.syncMatrices();
                const GLuint program=gDeferredNonIndexedDiffuseAlphaMaskProgram.mProgramObject;
                const bool realGlProgram=(program!=0 && program<0x40000000u);
                const GLint clipLocation=realGlProgram?
                    glGetUniformLocation(program,"modelview_projection_matrix"):-1;
                const GLint modelViewLocation=realGlProgram?
                    glGetUniformLocation(program,"modelview_matrix"):-1;
                const GLint normalLocation=realGlProgram?
                    glGetUniformLocation(program,"normal_matrix"):-1;
                if(clipLocation>=0 && modelViewLocation>=0 && normalLocation>=0)
                {
                    std::array<float,16> clipGl{},modelViewGl{};
                    std::array<float,9> normalGl{};
                    glGetUniformfv(program,clipLocation,clipGl.data());
                    glGetUniformfv(program,modelViewLocation,modelViewGl.data());
                    glGetUniformfv(program,normalLocation,normalGl.data());
                    firedodo_native::GrassDrawMatrices matrices;
                    matrices.modelViewProjection=firedodo_native::treeClipFromOpenGL(clipGl);
                    matrices.modelView=firedodo_native::treeMatrixFromOpenGL(modelViewGl);
                    matrices.normalTransform=firedodo_native::treeNormalFromOpenGL(normalGl);
                    nativeView.matrices.push_back(std::move(matrices));
                }
            }
            if(draw) pushBatch(*draw,true);
        }
        if(capture && !capturedDraws.empty()) captureNativeGrassGeometry(capturedDraws,
            native_requested?&nativeView:nullptr,native_requested,
            light_requested?&nativeLighting:nullptr);
    }
#else
    {
        gDeferredNonIndexedDiffuseAlphaMaskProgram.bind();
        gDeferredNonIndexedDiffuseAlphaMaskProgram.setMinimumAlpha(0.5f);
        auto* begin=gPipeline.beginRenderMap(LLRenderPass::PASS_GRASS);
        auto* end=gPipeline.endRenderMap(LLRenderPass::PASS_GRASS);
        for(auto iterator=begin;iterator!=end;)
        {
            LLDrawInfo* draw=*iterator;
            LLCullResult::increment_iterator(iterator,end);
            if(draw) pushBatch(*draw,true);
        }
    }
#endif
}

void LLDrawPoolGrass::captureNativeGrassGeometry(const std::vector<LLDrawInfo*>& sourceDraws,
    const firedodo_native::GrassFrameView* sourceView,bool native_requested,
    const firedodo_native::TerrainLightingParameters* lighting)
{
#if !LL_WINDOWS
    logGrassOnceDiagnostic(grassOnceDiagnostics.captureEntry(grassOnceDiagnosticContext(grassOnceDiagnosticFlags()),sourceDraws.size()));
    if(gSavedSettings.getBOOL("RenderExperimentalD3D12NativeGrassCaptureOnce"))
        gSavedSettings.setBOOL("RenderExperimentalD3D12NativeGrassCaptureOnce",false);
    if(native_requested) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeGrassOnce",false);
    if(lighting) gSavedSettings.setBOOL("RenderExperimentalD3D12NativeGrassLightingOnce",false);
    pollOnceDiagnostics();
    NativeTextureOnceRequest* packetRequest=native_requested && grassTextureOnce.owner &&
        !FiredodoRenderBridge::getInstance().nativeTerrainSkyPresentationIncludesGrass() &&
        FiredodoRenderBridge::getInstance().nativeTextureStreamingRequested()?&grassTextureOnce:nullptr;
    std::vector<LLDrawInfo*> packetDraws;
    firedodo_native::GrassFrameView packetView;
    if(packetRequest)
    {
        if(!sourceView || !sourceView->valid(sourceDraws.size()))
        {packetRequest->finish("NativeGrassPacket","invalid-source-matrices");return;}
        const auto selected=selectNativeTexturePacket(sourceDraws,nullptr,*packetRequest,"NativeGrassPacket");
        if(!selected.ready)return;
        packetView.width=sourceView->width;packetView.height=sourceView->height;packetView.clear=sourceView->clear;
        for(std::size_t n=0;n<selected.packet.selectedDraws();++n)
        {
            const auto index=selected.packet.selectedIndex(n);
            packetDraws.push_back(sourceDraws[index]);packetView.matrices.push_back(sourceView->matrices[index]);
        }
    }
    const auto& draws=packetRequest?packetDraws:sourceDraws;
    const auto* view=packetRequest?&packetView:sourceView;
    struct DrawStorage
    {
        std::vector<firedodo_native::GrassVertex> vertices;
        std::vector<std::uint32_t> indices;
        LLVertexBuffer* buffer=nullptr;
        const LLDrawInfo* draw=nullptr;
        GLuint textureName=0;
        std::size_t textureIndex=0;
        std::array<float,16> model{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
        std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    };
    std::vector<DrawStorage> storage;
    std::vector<GLuint> textureNames;
    firedodo_native::ViewerWorldCaptureBucketCounter registryBuckets;
    std::size_t registryResolvedDraws=0,registryContentUpdates=0;
    const auto toRegistryUuid=[](const LLUUID& id)
    {
        firedodo_native::WorldObjectRegistryUuid bytes{};
        std::memcpy(bytes.data(),id.mData,bytes.size());
        return bytes;
    };
    std::vector<firedodo_native::SkyTextureSnapshot> textures;
    std::vector<std::string> textureDiagnostics;
    const bool copyTextures=(native_requested || lighting) &&
        FiredodoRenderBridge::getInstance().nativeTextureStreamingRequested();
    auto check=firedodo_native::GrassCheck::Ready;
    try
    {
        storage.reserve(draws.size());
        textureNames.reserve(firedodo_native::GrassSnapshot::maxTextures);
        textures.reserve(firedodo_native::GrassSnapshot::maxTextures);
        textureDiagnostics.reserve(firedodo_native::GrassSnapshot::maxTextures);
        for(const LLDrawInfo* draw:draws)
        {
            if(!draw || !draw->mVertexBuffer || draw->mTexture.isNull() || !draw->mCount ||
               draw->mEnd<draw->mStart)
            {
                check=firedodo_native::GrassCheck::Missing; break;
            }
            const GLuint textureName=draw->mTexture->getTexName();
            if(!textureName) { check=firedodo_native::GrassCheck::Missing; break; }
            std::size_t textureIndex=0;
            for(;textureIndex<textureNames.size();++textureIndex)
                if(textureNames[textureIndex]==textureName) break;
            if(textureIndex==textureNames.size())
            {
                if(textures.size()>=firedodo_native::GrassSnapshot::maxTextures)
                {
                    check=firedodo_native::GrassCheck::Limit; break;
                }
                struct TextureApi
                {
                    decltype(::glGetTextureImage) glGetTextureImage=::glGetTextureImage;
                    decltype(::glGetTextureParameteriv) glGetTextureParameteriv=::glGetTextureParameteriv;
                    decltype(::glGetTextureParameterfv) glGetTextureParameterfv=::glGetTextureParameterfv;
                    decltype(::glGetTextureLevelParameteriv) glGetTextureLevelParameteriv=::glGetTextureLevelParameteriv;
                    decltype(::glBindBuffer) glBindBuffer=::glBindBuffer;
                } api;
                firedodo_native::SkyTextureSnapshot texture;
                std::string diagnostic;
                const auto textureCheck=copyTextures?
                    (captureNativeCopyMaterialTexture(draw->mTexture.get(),texture)?
                        firedodo_native::SkyTextureCheck::Ready:firedodo_native::SkyTextureCheck::Missing):
                    firedodo_native::captureSkyTexture2D(api,textureName,0,
                        gGLManager.mHasAnisotropic,firedodo_native::SkyTextureRole::Environment,
                        static_cast<std::uint64_t>(textureName),texture,&diagnostic);
                if(textureCheck!=firedodo_native::SkyTextureCheck::Ready)
                {
                    check=static_cast<firedodo_native::GrassCheck>(textureCheck); break;
                }
                textureNames.push_back(textureName);
                textures.push_back(std::move(texture));
                textureDiagnostics.push_back(std::move(diagnostic));
            }

            DrawStorage owned;
            owned.buffer=draw->mVertexBuffer.get(); owned.textureIndex=textureIndex;
            owned.draw=draw; owned.textureName=textureName;
            const U32 firstVertex=draw->mStart;
            const U32 vertexCount=U32(draw->mEnd)-firstVertex+1;
            const U32 indexCount=draw->mCount;
            owned.vertices.resize(vertexCount); owned.indices.resize(indexCount);
            LLStrider<LLVector3> position,normal;
            LLStrider<LLVector2> uv;
            LLStrider<LLColor4U> color;
            LLStrider<U16> indices;
            const bool mapped=owned.buffer->getVertexStrider(position,firstVertex,vertexCount) &&
                owned.buffer->getNormalStrider(normal,firstVertex,vertexCount) &&
                owned.buffer->getTexCoord0Strider(uv,firstVertex,vertexCount) &&
                owned.buffer->getColorStrider(color,firstVertex,vertexCount) &&
                owned.buffer->getIndexStrider(indices,draw->mOffset,indexCount);
            if(!mapped)
            {
                owned.buffer->unmapBuffer(); check=firedodo_native::GrassCheck::Missing; break;
            }
            for(U32 vertex=0;vertex<vertexCount;++vertex)
            {
                auto& output=owned.vertices[vertex];
                output.position={{position[vertex].mV[0],position[vertex].mV[1],
                    position[vertex].mV[2]}};
                output.normal={{normal[vertex].mV[0],normal[vertex].mV[1],
                    normal[vertex].mV[2]}};
                output.uv={{uv[vertex].mV[0],uv[vertex].mV[1]}};
                output.color={{color[vertex].mV[0],color[vertex].mV[1],
                    color[vertex].mV[2],color[vertex].mV[3]}};
            }
            for(U32 index=0;index<indexCount;++index)
            {
                const U32 value=indices[index];
                if(value<firstVertex || value>draw->mEnd)
                {
                    check=firedodo_native::GrassCheck::InvalidData; break;
                }
                owned.indices[index]=value-firstVertex;
            }
            owned.buffer->unmapBuffer();
            if(check!=firedodo_native::GrassCheck::Ready) break;
            if(draw->mModelMatrix)
            {
                std::array<float,16> gl{};
                std::memcpy(gl.data(),draw->mModelMatrix->mMatrix,sizeof(float)*16);
                owned.model=firedodo_native::treeMatrixFromOpenGL(gl);
            }
            if(draw->mTextureMatrix)
            {
                std::array<float,16> gl{};
                std::memcpy(gl.data(),draw->mTextureMatrix->mMatrix,sizeof(float)*16);
                owned.textureMatrix=firedodo_native::treeMatrixFromOpenGL(gl);
            }
            storage.push_back(std::move(owned));
        }
    }
    catch(const std::exception&)
    {
        check=firedodo_native::GrassCheck::Limit;
    }

    static firedodo_native::GrassSnapshot snapshot;
    static firedodo_native::Id epoch=0;
    const auto frame=static_cast<firedodo_native::Id>(LLFrameTimer::getFrameCount());
    if(check==firedodo_native::GrassCheck::Ready)
    {
        std::vector<firedodo_native::GrassDrawSource> sources;
        sources.reserve(storage.size());
        for(const auto& owned:storage)
        {
            firedodo_native::GrassDrawSource source;
            firedodo_native::ViewerWorldDrawIdentityDescriptor desc{};
            desc.domain=firedodo_native::ViewerWorldDrawDomain::Grass;
            desc.frame=frame;
            if(owned.draw && owned.draw->mFiredodoOwnerID.notNull())
                desc.ownerUuid=toRegistryUuid(owned.draw->mFiredodoOwnerID);
            desc.ownerLifetimeCookie=reinterpret_cast<std::uintptr_t>(this);
            desc.exclusiveOwnerCookie=false;
            desc.faceMask=owned.draw?static_cast<std::uint64_t>(owned.draw->mFiredodoFaceMask):0ull;
            if(owned.draw && owned.draw->mMaterialID.notNull())
                desc.materialUuid=toRegistryUuid(owned.draw->mMaterialID);
            if(owned.draw && owned.draw->mTexture.notNull() && owned.draw->mTexture->getID().notNull())
                desc.textureUuid=toRegistryUuid(owned.draw->mTexture->getID());
            desc.textureResourceId=(owned.draw && owned.draw->mTexture.notNull() &&
                owned.draw->mTexture->getNativeCopyTextureResource())?
                owned.draw->mTexture->getNativeCopyTextureResource():
                static_cast<std::uint64_t>(owned.textureName);
            desc.bufferLifetimeCookie=reinterpret_cast<std::uintptr_t>(owned.buffer);
            desc.viewerMetadataCookie=(static_cast<std::uint64_t>(owned.buffer->getTypeMask())<<32) ^
                (static_cast<std::uint64_t>(owned.vertices.size())<<16) ^
                static_cast<std::uint64_t>(owned.indices.size());
            desc.bucketDrawOrdinal=registryBuckets.nextOrdinal(desc);
            firedodo_native::WorldObjectRegistryMutationReceipt registryReceipt{};
            if(!FiredodoRenderBridge::getInstance().resolveNativeWorldDrawGeometry(
                desc,
                owned.vertices,owned.indices,
                owned.model,owned.textureMatrix,nullptr,.5f,false,


                source.resource,source.revision,&registryReceipt))
            {
                check=firedodo_native::GrassCheck::InvalidData; break;
            }
            ++registryResolvedDraws;
            if(registryReceipt.geometryBufferUpdated) ++registryContentUpdates;





            source.vertices=owned.vertices.data(); source.vertexCount=owned.vertices.size();
            source.indices=owned.indices.data(); source.indexCount=owned.indices.size();
            source.model=owned.model; source.textureMatrix=owned.textureMatrix;
            source.alphaCutoff=.5f; source.texture=&textures[owned.textureIndex];
            sources.push_back(source);
        }
        firedodo_native::GrassIdentity identity;
        identity.frame=frame; identity.epoch=packetRequest?packetRequest->epoch:++epoch;
        identity.resource=static_cast<firedodo_native::Id>(
            reinterpret_cast<std::uintptr_t>(this));
        identity.revision=frame;
        try { check=snapshot.capture(identity,sources.data(),sources.size()); }
        catch(const std::exception&)
        {
            snapshot.clear(); check=firedodo_native::GrassCheck::Limit;
        }
    }
    else snapshot.clear();

    std::uint64_t geometryHash=1469598103934665603ull;
    const auto hashBytes=[](std::uint64_t& hash,const void* data,std::size_t count)
    {
        const auto* bytes=static_cast<const std::uint8_t*>(data);
        for(std::size_t index=0;index<count;++index)
            { hash^=bytes[index]; hash*=1099511628211ull; }
    };
    if(snapshot.ready())
    {
        hashBytes(geometryHash,snapshot.vertices().data(),
            snapshot.vertices().size()*sizeof(snapshot.vertices()[0]));
        hashBytes(geometryHash,snapshot.indices().data(),
            snapshot.indices().size()*sizeof(snapshot.indices()[0]));
    }
    std::uint64_t textureHash=1469598103934665603ull;
    for(const auto& texture:snapshot.textures())
    {
        const auto revision=firedodo_native::skyTextureContentRevision(texture);
        hashBytes(textureHash,&revision,sizeof(revision));
    }
    bool submitted=false;
#if LL_WINDOWS
    if(native_requested && snapshot.ready() && view && view->valid(snapshot.draws().size()))
    {
        if(packetRequest)
        {
            const firedodo_native::RetainedOnceKey key{packetRequest->owner,snapshot.identity().resource,
                packetRequest->epoch,firedodo_native::NativeOnceKind::Grass};
            const auto result=FiredodoRenderBridge::getInstance().queueNativeTextureOnce(key,
                packetRequest->start,packetRequest->deadline,draws.size(),snapshot,*view,lighting);
            if(result==firedodo_native::NativeOnceResult::Pending)
            { packetRequest->key=key; packetRequest->retained=true; }
            submitted=result==firedodo_native::NativeOnceResult::Submitted;
        }
        else submitted=FiredodoRenderBridge::getInstance().runNativeGrassDiagnostic(snapshot,*view,lighting);
    }
#endif
    LL_INFOS("Firedodo") << "NativeGrassCapture v1 complete=" << snapshot.ready()
        << " frame=" << frame << " check=" << static_cast<unsigned>(check)
        << " draws=" << snapshot.draws().size() << " vertices="
        << snapshot.vertices().size() << " indices=" << snapshot.indices().size()
        << " textures=" << snapshot.textures().size() << " geometryHash=0x" << std::hex
        << geometryHash << " textureHash=0x" << textureHash << std::dec
        << " vertexColor=owned alphaCutoff=0.5 matrixComplete="
        << (view && view->valid(snapshot.draws().size()))
        << " lighting=" << (lighting!=nullptr)
        << " nativeSubmission=" << submitted
        << " registryResolvedDraws=" << registryResolvedDraws
        << " registryContentUpdates=" << registryContentUpdates << " diagnosticPacket=" << (packetRequest!=nullptr)
        << " packetSourceDraws=" << sourceDraws.size() << " fullSceneComplete=0" << LL_ENDL;
    if(packetRequest && !packetRequest->retained)
        packetRequest->finish("NativeGrassPacket",submitted?"submitted":"native-capture-or-render-failed");
#else
    (void)sourceDraws; (void)sourceView; (void)native_requested; (void)lighting;
#endif
}


// Fullbright drawpool
LLDrawPoolFullbright::LLDrawPoolFullbright() :
    LLRenderPass(POOL_FULLBRIGHT)
{
}

void LLDrawPoolFullbright::renderPostDeferred(S32 pass)
{
    renderPostDeferred(pass, nullptr);
}

void LLDrawPoolFullbright::renderPostDeferred(S32 pass,
    [[maybe_unused]] const FiredodoMorphFullbrightPreviewInputs* preview)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_FULLBRIGHT);

    LLGLSLShader* shader = nullptr;
    if (LLPipeline::sRenderingHUDs)
    {
        shader = &gHUDFullbrightProgram;
    }
    else
    {
        shader = &gDeferredFullbrightProgram;
    }

    gGL.setSceneBlendType(LLRender::BT_ALPHA);
#if !LL_WINDOWS
    const bool mainView=!gCubeSnapshot && !LLPipeline::sRenderingHUDs && !LLPipeline::sShadowRender &&
        !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender;
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sRenderingHUDs && !LLPipeline::sShadowRender &&
        !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active() && firedodo_native::probePbrViewerCapture().capturesFullbright();
    FiredodoFullbrightCaptureScope nativeFullbright(mainView,false,sourceCapture);
    FiredodoImpostorFullbrightTargetScope sourceTargets;
    if(!sourceTargets.ready()) return;
    const unsigned sourceSweep=LLPipeline::sImpostorRenderAlphaDepthPass?1u:0u;

    // render static
    shader->bind();
    const bool nativeStatic=firedodoImpostorViewerFullbrightPhaseBegin(false,false,sourceSweep);
    nativeFullbright.phaseBegin(false);
    pushBatches(LLRenderPass::PASS_FULLBRIGHT, true, true);
    nativeFullbright.phaseEnd(false);
    if(nativeStatic) firedodoImpostorViewerPhaseEnd();

    if (!LLPipeline::sRenderingHUDs)
    {
        // render rigged
        shader->bind(true);
        const bool nativeRigged=firedodoImpostorViewerFullbrightPhaseBegin(false,true,sourceSweep);
        nativeFullbright.phaseBegin(true);
        pushRiggedBatches(LLRenderPass::PASS_FULLBRIGHT_RIGGED, true, true);
        nativeFullbright.phaseEnd(true);
        if(nativeRigged) firedodoImpostorViewerPhaseEnd();
    }
#else
    shader->bind();
    auto* proof = preview ? preview->proof : nullptr;
    if (preview && preview->owns && preview->ready)
    {
        if (proof) ++proof->ownedReads;
        for (LLDrawInfo* draw : preview->fullbright)
        {
            if (proof) ++proof->ownedBatchCalls;
            pushBatch(*draw, true, true);
        }
    }
    else
    {
        if (proof) ++proof->legacyReads;
        pushBatches(LLRenderPass::PASS_FULLBRIGHT, true, true);
    }
    if (!LLPipeline::sRenderingHUDs)
    {
        shader->bind(true);
        pushRiggedBatches(LLRenderPass::PASS_FULLBRIGHT_RIGGED, true, true);
    }
#endif
}

void LLDrawPoolFullbrightAlphaMask::renderPostDeferred(S32 pass)
{
    renderPostDeferred(pass, nullptr);
}

void LLDrawPoolFullbrightAlphaMask::renderPostDeferred(S32 pass,
    [[maybe_unused]] const FiredodoMorphFullbrightPreviewInputs* preview)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_DRAWPOOL; //LL_RECORD_BLOCK_TIME(FTM_RENDER_FULLBRIGHT);

    // render unrigged unlit GLTF
    LL::GLTFSceneManager::instance().render(true, false, true);
    LL::GLTFSceneManager::instance().render(true, true, true);

    LLGLSLShader* shader = nullptr;
    if (LLPipeline::sRenderingHUDs)
    {
        shader = &gHUDFullbrightAlphaMaskProgram;
    }
    else
    {
        shader = &gDeferredFullbrightAlphaMaskProgram;
    }

    LLGLDisable blend(GL_BLEND);
#if !LL_WINDOWS
    const bool mainView=!gCubeSnapshot && !LLPipeline::sRenderingHUDs && !LLPipeline::sShadowRender &&
        !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender;
    const bool sourceCapture=gCubeSnapshot && !LLPipeline::sRenderingHUDs && !LLPipeline::sShadowRender &&
        !LLPipeline::sReflectionRender && !LLPipeline::sImpostorRender &&
        firedodo_native::probePbrViewerCapture().active() && firedodo_native::probePbrViewerCapture().capturesFullbright();
    FiredodoFullbrightCaptureScope nativeFullbright(mainView,true,sourceCapture);
    FiredodoImpostorFullbrightTargetScope sourceTargets;
    if(!sourceTargets.ready()) return;
    const unsigned sourceSweep=LLPipeline::sImpostorRenderAlphaDepthPass?1u:0u;

    // render static
    shader->bind();
    const bool nativeStatic=firedodoImpostorViewerFullbrightPhaseBegin(true,false,sourceSweep);
    nativeFullbright.phaseBegin(false);
    pushMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK, true, true);
    nativeFullbright.phaseEnd(false);
    if(nativeStatic) firedodoImpostorViewerPhaseEnd();

    if (!LLPipeline::sRenderingHUDs)
    {
        // render rigged
        shader->bind(true);
        const bool nativeRigged=firedodoImpostorViewerFullbrightPhaseBegin(true,true,sourceSweep);
        nativeFullbright.phaseBegin(true);
        pushRiggedMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED, true, true);
        nativeFullbright.phaseEnd(true);
        if(nativeRigged) firedodoImpostorViewerPhaseEnd();
    }
#else
    shader->bind();
    auto* proof = preview ? preview->maskProof : nullptr;
    if (preview && preview->ownsMask && preview->maskReady)
    {
        if (proof) ++proof->ownedReads;
        for (LLDrawInfo* draw : preview->fullbrightMask)
        {
            if (proof) ++proof->ownedBatchCalls;
            pushMaskBatch(*draw, true, true);
        }
    }
    else
    {
        if (proof) ++proof->legacyReads;
        pushMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK, true, true);
    }
    if (!LLPipeline::sRenderingHUDs)
    {
        shader->bind(true);
        auto* riggedProof = preview ? preview->riggedMaskProof : nullptr;
        if (preview && preview->ownsRiggedMask && preview->riggedMaskReady)
        {
            if (riggedProof) ++riggedProof->route.ownedReads;
            const LLVOAvatar* lastAvatar = nullptr;
            U64 lastMeshId = 0;
            bool skipLastSkin = false;
            for (LLDrawInfo* draw : preview->fullbrightRiggedMask)
            {
                llassert(draw);
                const bool ready = pushRiggedMaskBatch(*draw, true, true, lastAvatar, lastMeshId, skipLastSkin);
                if (riggedProof) riggedProof->notePalette(*draw, ready, true);
            }
        }
        else
        {
            if (riggedProof) ++riggedProof->route.legacyReads;
            pushRiggedMaskBatches(LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED, true, true, riggedProof);
        }
    }
#endif
}
