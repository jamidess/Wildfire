
/**
 * @file llviewertexture.cpp
 * @brief Object which handles a received image (and associated texture(s))
 *
 * $LicenseInfo:firstyear=2000&license=viewerlgpl$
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

#include "llviewertexture.h"

#include <mutex>
#include <string_view>
#include <unordered_map>

// Library includes
#include "llmath.h"
#include "llerror.h"
#include "llgl.h"
#include "llglheaders.h"
#include "llhost.h"
#include "llhttpconstants.h"
#include "llimage.h"
#include "llimagebmp.h"
#include "llimagej2c.h"
#include "llimagetga.h"
#include "llstl.h"
#include "message.h"
#include "lltimer.h"
#include "v4coloru.h"
#include "llnotificationsutil.h"

// viewer includes
#include "llimagegl.h"
#include "lldrawpool.h"
#include "lltexturefetch.h"
#include "llviewertexturelist.h"
#include "llviewercontrol.h"
#include "pipeline.h"
#include "llappviewer.h"
// <FS:Firedodo> 3D-Guided Neural Texture Synthesis
#include "firedodo_render_bridge.h"
#include "firedodo_gpu_budget_pressure.h"
#include "firedodo_viewer_texture_inbox.h"
#include "firedodo_d3d12_bc5_trials.h"
#include "firedodo_d3d12_texture_flow.h"
#include "firedodo_d3d12_texture_trace.h"
// </FS:Firedodo>
#include "llface.h"
#include "llmaterial.h"
#include "llviewercamera.h"
#include "lltextureentry.h"
#include "lltexturemanagerbridge.h"
#include "llmediaentry.h"
#include "llvovolume.h"
#include "llviewermedia.h"
#include "lltexturecache.h"
#include "llstartup.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <exception>
#include <memory>
#include <sstream>
#if LL_WINDOWS
#include <windows.h>
#include <psapi.h>
void firedodoWorldTextureMipRestoreFetchState(U64 key, bool fetching) noexcept;
bool firedodoD3D12WorldMipPressureEnabled() noexcept;
bool firedodoShouldHoldD3D12WorldMipUpgrade(U64 key, U32 requestedExtent) noexcept;
extern bool firedodoIsWorldTexKeyWantedByVisibleAlphaOrMaskNow(std::uint64_t texKey) noexcept;
extern bool firedodoIsCameraZoomInspectActiveNow() noexcept;
extern bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight) noexcept;
extern bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight,
    std::uint8_t* outComponents) noexcept;
extern bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight,
    std::uint8_t* outComponents,
    bool* outIsAlphaMask) noexcept;

namespace
{
bool isWantedByVisibleAlphaOrMask(const LLViewerTexture* img) noexcept
{
    if (!img)
    {
        return false;
    }
    const U64 nativeCopyKey = img->getNativeCopyTextureResource();
    if (nativeCopyKey != 0u && firedodoIsWorldTexKeyWantedByVisibleAlphaOrMaskNow(nativeCopyKey))
    {
        return true;
    }
    const U64 viewerPtrKey = static_cast<U64>(
        reinterpret_cast<std::uintptr_t>(static_cast<LLViewerTexture*>(const_cast<LLViewerTexture*>(img))));
    return viewerPtrKey != 0u && firedodoIsWorldTexKeyWantedByVisibleAlphaOrMaskNow(viewerPtrKey);
}

struct FiredodoImageGLAlphaMaskAccess : public LLImageGL
{
    static void syncWarmBcnAlphaMask(LLImageGL* glTex, bool isAlphaMask) noexcept
    {
        if (!glTex || glTex->getIsAlphaMask() == isAlphaMask)
        {
            return;
        }
        if (!isAlphaMask)
        {
            glTex->setNeedsAlphaAndPickMask(false);
            glTex->setNeedsAlphaAndPickMask(true);
            return;
        }
        if (glTex->getPrimaryFormat() != GL_RGBA &&
            glTex->getPrimaryFormat() != GL_SRGB_ALPHA &&
            glTex->getPrimaryFormat() != GL_BGRA_EXT)
        {
            glTex->*(&FiredodoImageGLAlphaMaskAccess::mFormatInternal) = GL_RGBA8;
            glTex->*(&FiredodoImageGLAlphaMaskAccess::mFormatPrimary) = GL_RGBA;
            glTex->*(&FiredodoImageGLAlphaMaskAccess::mFormatType) = GL_UNSIGNED_BYTE;
        }
        else if (glTex->getFormatType() == 0)
        {
            glTex->*(&FiredodoImageGLAlphaMaskAccess::mFormatType) = GL_UNSIGNED_BYTE;
        }
        glTex->setNeedsAlphaAndPickMask(false);
        glTex->setNeedsAlphaAndPickMask(true);
        (glTex->*(&FiredodoImageGLAlphaMaskAccess::calcAlphaChannelOffsetAndStride))();
        static constexpr U8 kSyntheticMaskPixels1x2[8] = {
            255u, 255u, 255u, 0u,
            255u, 255u, 255u, 255u
        };
        (glTex->*(&FiredodoImageGLAlphaMaskAccess::analyzeAlpha))(kSyntheticMaskPixels1x2, 1u, 2u);
    }
};
}
#else
static void firedodoWorldTextureMipRestoreFetchState(U64, bool) noexcept {}
#endif

static bool isD3D12StartupOrWarmupWindow() noexcept
{
    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        return true;
    }
    static LLTimer sPostLoginWarmupTimer;
    static bool sPostLoginWarmupAnchored = false;
    if (!sPostLoginWarmupAnchored)
    {
        sPostLoginWarmupTimer.reset();
        sPostLoginWarmupAnchored = true;
    }
    return sPostLoginWarmupTimer.getElapsedTimeF32() < 45.0f;
}
///////////////////////////////////////////////////////////////////////////////

// statics
namespace
{
// Firedodo fetched-job ownership begin: the registry and intrusive ref are main-only.
enum class FetchedTextureCreatePhase { Queued, Running, Finished, Failed, Cancelled };
struct FetchedTextureCreateJob
{
    LLPointer<LLViewerFetchedTexture> image;
    std::atomic<FetchedTextureCreatePhase> phase{FetchedTextureCreatePhase::Queued};
    std::exception_ptr failure;
#if LL_IMAGEGL_THREAD_CHECK
    std::vector<U8> debugBytes;
#endif
};
struct FetchedTextureDispatchGuard
{
    explicit FetchedTextureDispatchGuard(const std::shared_ptr<FetchedTextureCreateJob>& job)
        : pending(job) {}
    ~FetchedTextureDispatchGuard()
    {
        if (auto job = pending.lock())
        {
            auto expected = FetchedTextureCreatePhase::Queued;
            job->phase.compare_exchange_strong(expected, FetchedTextureCreatePhase::Cancelled,
                std::memory_order_acq_rel);
        }
    }
    std::weak_ptr<FetchedTextureCreateJob> pending;
};
struct FetchedTextureCreateRegistry
{
    std::array<std::shared_ptr<FetchedTextureCreateJob>, 64> jobs{};
    bool closing = false;
};
FetchedTextureCreateRegistry& fetchedTextureCreateRegistry()
{
    // Explicit main pumps empty this registry. A terminal fast-exit must not run
    // intrusive texture destruction from a late CRT destructor.
    static auto* registry = new FetchedTextureCreateRegistry;
    return *registry;
}
U64 sD3D12TextureAdmissionDeferred = 0u;
constexpr U64 kD3D12SavedRawFallbackBudgetBytes = 64ull * 1024ull * 1024ull;
constexpr U64 kD3D12SavedRawLowMemBudgetBytes = 16ull * 1024ull * 1024ull;
constexpr F32 kD3D12SavedRawLowMemMaxKeptSeconds = 1.0f;
// Firedodo fetched-job ownership end.

// Fetch counters are main-thread visit/event totals, not unique textures or
// a snapshot of the fetch worker map. Raw events may be observed at cleanup.
// NoImage/CpuReload/Mip classify proxy discard metadata, not D3D12 readiness.
struct D3D12TextureFetchProgress
{
    U64 newNoImageTotal = 0u, newCpuReloadTotal = 0u, newMipTotal = 0u;
    U64 reusedTotal = 0u, finishedTotal = 0u, transitionTotal = 0u;
    U64 idleMakeRequestTotal = 0u, idleDeleteTotal = 0u;
    U64 deferredNoImageTotal = 0u, deferredCpuReloadTotal = 0u, deferredMipTotal = 0u;
    U64 deferredWindowTotal = 0u, deferredBacklogTotal = 0u;
    U64 deferredReducedWindowTotal = 0u;
    U64 deferredCreateBacklogTotal = 0u;
    U64 deferredUploadCountBacklogTotal = 0u;
    U64 deferredUploadBytesBacklogTotal = 0u;
    U64 normalAdmittedTotal = 0u, priorityAdmittedTotal = 0u;
    U64 prioritizedPbrMipTotal = 0u;
    U64 normalDeferredTotal = 0u, priorityDeferredTotal = 0u;
    // Numeric states are the existing LLTextureFetchWorker::e_state values.
    std::array<U64, 15> pollStateTotals{}, transitionStateTotals{};
    U64 pollOtherStateTotal = 0u, transitionOtherStateTotal = 0u;
};
void noteD3D12TextureAdmissionDeferral(D3D12TextureFetchProgress& progress, U32 outstandingRequests,
    U32 requestLimit, bool priority, U32 pendingCreates, const firedodo_d3d12_texture_flow::Backlog& backlog,
    bool restoringWorldMip) noexcept
{
    ++(priority ? progress.priorityDeferredTotal : progress.normalDeferredTotal);
    if (outstandingRequests >= requestLimit)
    {
        ++progress.deferredWindowTotal;
        // Backlog is intentionally not sampled when the request window is closed.
        if (outstandingRequests < firedodo_d3d12_texture_flow::requestLimit(priority, false))
            ++progress.deferredReducedWindowTotal;
        return;
    }

    ++progress.deferredBacklogTotal;
    // Attribute the first failing backlog gate in the admission predicate's order.
    if (!restoringWorldMip && pendingCreates >= firedodo_d3d12_texture_flow::kMaxUploadsPerFrame)
        ++progress.deferredCreateBacklogTotal;
    else if (static_cast<U64>(backlog.pendingUploadCount) + backlog.asyncCount >= firedodo_d3d12_texture_flow::kMaxUploadsPerFrame)
        ++progress.deferredUploadCountBacklogTotal;
    else if (backlog.pendingUploadBytes + backlog.asyncBytes >= firedodo_d3d12_texture_flow::kMaxUploadBytesPerFrame)
        ++progress.deferredUploadBytesBacklogTotal;
}

D3D12TextureFetchProgress sD3D12TextureFetchProgress;
bool sD3D12TextureFetchProgressEnabled = false;
bool sD3D12WorldMipPressureHold = false;
U64 sD3D12WorldMipPressureDeferred = 0u;
#if LL_WINDOWS
bool shouldHoldD3D12WorldMipPromotions(bool alreadyHolding, const firedodo_gpu::PressureDecision& pressure,
    const firedodo_gpu::BudgetSnapshot& budget) noexcept
{
    if (!pressure.valid || pressure.reserveBytes == 0u) return false;
    const U64 reserve = pressure.reserveBytes * (alreadyHolding ? 2u : 1u);
    return budget.local.headroom() <= reserve;
}
#endif
std::atomic<U64> sD3D12RawNotifyAccepted{0u}, sD3D12RawNotifyRejected{0u};
std::atomic<U64> sD3D12WorldRawReferencesCleared{0u};

constexpr U32 kD3D12RawRejectBackoffFrames = 24u;
struct D3D12RawRejectState
{
    std::mutex mutex;
    std::unordered_map<const LLViewerFetchedTexture*, S32> preCreateDiscard;
    std::unordered_map<const LLViewerFetchedTexture*, U32> backoffUntilFrame;
};

D3D12RawRejectState& d3d12RawRejectState()
{
    // Global texture owners may release their last reference during static teardown.
    static auto* const state = new D3D12RawRejectState;
    return *state;
}

void recordD3D12PreCreateDiscard(const LLViewerFetchedTexture* tex, S32 discard) noexcept
{
    if (!tex) return;
    auto& state = d3d12RawRejectState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.preCreateDiscard[tex] = discard;
}

S32 consumeD3D12PreCreateDiscard(const LLViewerFetchedTexture* tex, S32 fallbackDiscard) noexcept
{
    if (!tex) return fallbackDiscard;
    auto& state = d3d12RawRejectState();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto it = state.preCreateDiscard.find(tex);
    if (it == state.preCreateDiscard.end()) return fallbackDiscard;
    const S32 prev = it->second;
    state.preCreateDiscard.erase(it);
    return prev;
}

void setD3D12RawRejectBackoff(const LLViewerFetchedTexture* tex, U32 frames = kD3D12RawRejectBackoffFrames) noexcept
{
    if (!tex) return;
    const U32 untilFrame = LLFrameTimer::getFrameCount() + frames;
    auto& state = d3d12RawRejectState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.backoffUntilFrame[tex] = untilFrame;
}

void clearD3D12RawRejectState(const LLViewerFetchedTexture* tex, bool clearPreCreate = false) noexcept
{
    if (!tex) return;
    auto& state = d3d12RawRejectState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.backoffUntilFrame.erase(tex);
    if (clearPreCreate)
    {
        state.preCreateDiscard.erase(tex);
    }
}

bool isD3D12RawRejectBackoffActive(const LLViewerFetchedTexture* tex) noexcept
{
    if (!tex) return false;
    const U32 curFrame = LLFrameTimer::getFrameCount();
    auto& state = d3d12RawRejectState();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto it = state.backoffUntilFrame.find(tex);
    if (it == state.backoffUntilFrame.end()) return false;
    if (static_cast<S32>(it->second - curFrame) > 0)
    {
        return true;
    }
    state.backoffUntilFrame.erase(it);
    return false;
}

bool isCloudParticleTextureUrl(const std::string& url, FTType ftType) noexcept
{
    if (ftType != FTT_LOCAL_FILE || url.empty()) return false;
    constexpr std::string_view kCloudFilename = "cloud-particle.j2c";
    return url.size() >= kCloudFilename.size() &&
        url.compare(url.size() - kCloudFilename.size(), kCloudFilename.size(), kCloudFilename) == 0;
}
}

std::uint32_t firedodoGetD3D12TextureCreateJobCount() noexcept
{
    U32 count = 0u;
    for (const auto& job : fetchedTextureCreateRegistry().jobs) count += (job != nullptr);
    return count;
}

std::uint64_t firedodoGetD3D12TextureAdmissionDeferred() noexcept
{
    return sD3D12TextureAdmissionDeferred;
}

void firedodoSetD3D12TextureFetchProgressEnabled(bool enabled) noexcept
{
    // Supplied on main by the existing create-pass cutover query.
    sD3D12TextureFetchProgressEnabled = enabled;
}

void firedodoLogD3D12TextureFetchProgress()
{
    const auto& progress = sD3D12TextureFetchProgress;
    const auto stateTotals = [](const std::array<U64, 15>& states)
    {
        std::ostringstream text;
        for (std::size_t state = 0u; state < states.size(); ++state)
        {
            if (state != 0u) text << ',';
            text << state << ':' << states[state];
        }
        return text.str();
    };
    LL_INFOS("Firedodo") << "D3D12TextureFetchProgress"
        << " newNoImageTotal=" << progress.newNoImageTotal
        << " newCpuReloadTotal=" << progress.newCpuReloadTotal
        << " newMipTotal=" << progress.newMipTotal
        << " reusedTotal=" << progress.reusedTotal
        << " finishedTotal=" << progress.finishedTotal
        << " transitionTotal=" << progress.transitionTotal
        << " idleMakeRequestTotal=" << progress.idleMakeRequestTotal
        << " idleDeleteTotal=" << progress.idleDeleteTotal
        << " deferredNoImageTotal=" << progress.deferredNoImageTotal
        << " deferredCpuReloadTotal=" << progress.deferredCpuReloadTotal
        << " deferredMipTotal=" << progress.deferredMipTotal
        << " deferredWindowTotal=" << progress.deferredWindowTotal
        << " deferredBacklogTotal=" << progress.deferredBacklogTotal
        << " deferredReducedWindowTotal=" << progress.deferredReducedWindowTotal
        << " deferredCreateBacklogTotal=" << progress.deferredCreateBacklogTotal
        << " deferredUploadCountBacklogTotal=" << progress.deferredUploadCountBacklogTotal
        << " deferredUploadBytesBacklogTotal=" << progress.deferredUploadBytesBacklogTotal
        << " localMipPressureHold=" << sD3D12WorldMipPressureHold
        << " localMipPressureDeferredTotal=" << sD3D12WorldMipPressureDeferred
        << " normalAdmittedTotal=" << progress.normalAdmittedTotal
        << " priorityAdmittedTotal=" << progress.priorityAdmittedTotal
        << " prioritizedPbrMipTotal=" << progress.prioritizedPbrMipTotal
        << " normalDeferredTotal=" << progress.normalDeferredTotal
        << " priorityDeferredTotal=" << progress.priorityDeferredTotal
        << " pollStateTotals=" << stateTotals(progress.pollStateTotals)
        << " transitionStateTotals=" << stateTotals(progress.transitionStateTotals)
        << " pollOtherStateTotal=" << progress.pollOtherStateTotal
        << " transitionOtherStateTotal=" << progress.transitionOtherStateTotal
        << " rawNotifyAcceptedTotal=" << sD3D12RawNotifyAccepted.load(std::memory_order_relaxed)
        << " rawNotifyRejectedTotal=" << sD3D12RawNotifyRejected.load(std::memory_order_relaxed)
        << " rawNotNeededTotal=" << firedodoWorldRawNotNeededTotal()
        << " worldRawReferencesClearedTotal=" << sD3D12WorldRawReferencesCleared.load(std::memory_order_relaxed)
        << LL_ENDL;
}

LLPointer<LLViewerTexture>        LLViewerTexture::sNullImagep = nullptr;
LLPointer<LLViewerTexture>        LLViewerTexture::sBlackImagep = nullptr;
LLPointer<LLViewerTexture>        LLViewerTexture::sCheckerBoardImagep = nullptr;
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sMissingAssetImagep = nullptr;
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sWhiteImagep = nullptr;
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sDefaultParticleImagep = nullptr;
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sDefaultImagep = nullptr;
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sSmokeImagep = nullptr;
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sFlatNormalImagep = nullptr;
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sDefaultIrradiancePBRp;
// [SL:KB] - Patch: Render-TextureToggle (Catznip-4.0)
LLPointer<LLViewerFetchedTexture> LLViewerFetchedTexture::sDefaultDiffuseImagep = nullptr;
// [/SL:KB]
LLViewerMediaTexture::media_map_t LLViewerMediaTexture::sMediaMap;
LLTexturePipelineTester* LLViewerTextureManager::sTesterp = nullptr;
F32 LLViewerFetchedTexture::sMaxVirtualSize = 8192.f*8192.f;

const std::string sTesterName("TextureTester");

S32 LLViewerTexture::sImageCount = 0;
S32 LLViewerTexture::sRawCount = 0;
S32 LLViewerTexture::sAuxCount = 0;
LLFrameTimer LLViewerTexture::sEvaluationTimer;
F32 LLViewerTexture::sDesiredDiscardBias = 0.f;
U32 LLViewerTexture::sBiasTexturesUpdated = 0;

S32 LLViewerTexture::sMaxSculptRez = 128; //max sculpt image size
constexpr S32 MAX_CACHED_RAW_IMAGE_AREA = 64 * 64;
const S32 MAX_CACHED_RAW_SCULPT_IMAGE_AREA = LLViewerTexture::sMaxSculptRez * LLViewerTexture::sMaxSculptRez;
constexpr S32 MAX_CACHED_RAW_TERRAIN_IMAGE_AREA = 128 * 128;
constexpr S32 DEFAULT_ICON_DIMENSIONS = 32;
constexpr S32 DEFAULT_THUMBNAIL_DIMENSIONS = 256;
U32 LLViewerTexture::sMinLargeImageSize = 65536; //256 * 256.
U32 LLViewerTexture::sMaxSmallImageSize = MAX_CACHED_RAW_IMAGE_AREA;
bool LLViewerTexture::sFreezeImageUpdates = false;
F32 LLViewerTexture::sCurrentTime = 0.0f;

constexpr F32 MEMORY_CHECK_WAIT_TIME = 1.0f;
//constexpr F32 MIN_VRAM_BUDGET = 768.f; // <FS:Ansariel> Expose max texture VRAM setting
F32 LLViewerTexture::sFreeVRAMMegabytes = MIN_VRAM_BUDGET;

LLViewerTexture::EDebugTexels LLViewerTexture::sDebugTexelsMode = LLViewerTexture::DEBUG_TEXELS_OFF;

const F64 log_2 = log(2.0);

LLUUID LLViewerTexture::sInvisiprimTexture1 = LLUUID::null;
LLUUID LLViewerTexture::sInvisiprimTexture2 = LLUUID::null;
#define TEX_INVISIPRIM1 "e97cf410-8e61-7005-ec06-629eba4cd1fb"
#define TEX_INVISIPRIM2 "38b86f85-2575-52a9-a531-23108d8da837"


//----------------------------------------------------------------------------------------------
//namespace: LLViewerTextureAccess
//----------------------------------------------------------------------------------------------

LLLoadedCallbackEntry::LLLoadedCallbackEntry(loaded_callback_func cb,
                      S32 discard_level,
                      bool need_imageraw, // Needs image raw for the callback
                      void* userdata,
                      LLLoadedCallbackEntry::source_callback_list_t* src_callback_list,
                      LLViewerFetchedTexture* target,
                      bool pause)
    : mCallback(cb),
      mLastUsedDiscard(MAX_DISCARD_LEVEL+1),
      mDesiredDiscard(discard_level),
      mNeedsImageRaw(need_imageraw),
      mUserData(userdata),
      mSourceCallbackList(src_callback_list),
      mPaused(pause)
{
    if(mSourceCallbackList)
    {
        mSourceCallbackList->insert(LLTextureKey(target->getID(), (ETexListType)target->getTextureListType()));
    }
}

LLLoadedCallbackEntry::~LLLoadedCallbackEntry()
{
}

void LLLoadedCallbackEntry::removeTexture(LLViewerFetchedTexture* tex)
{
    if (mSourceCallbackList && tex)
    {
        mSourceCallbackList->erase(LLTextureKey(tex->getID(), (ETexListType)tex->getTextureListType()));
    }
}

//static
void LLLoadedCallbackEntry::cleanUpCallbackList(LLLoadedCallbackEntry::source_callback_list_t* callback_list)
{
    //clear texture callbacks.
    if(callback_list && !callback_list->empty())
    {
        for(LLLoadedCallbackEntry::source_callback_list_t::iterator iter = callback_list->begin();
                iter != callback_list->end(); ++iter)
        {
            LLViewerFetchedTexture* tex = gTextureList.findImage(*iter);
            if(tex)
            {
                tex->deleteCallbackEntry(callback_list);
            }
        }
        callback_list->clear();
    }
}

LLViewerMediaTexture* LLViewerTextureManager::createMediaTexture(const LLUUID &media_id, bool usemipmaps, LLImageGL* gl_image)
{
    return new LLViewerMediaTexture(media_id, usemipmaps, gl_image);
}

void LLViewerTextureManager::findFetchedTextures(const LLUUID& id, std::vector<LLViewerFetchedTexture*> &output)
{
    return gTextureList.findTexturesByID(id, output);
}

void  LLViewerTextureManager::findTextures(const LLUUID& id, std::vector<LLViewerTexture*> &output)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    std::vector<LLViewerFetchedTexture*> fetched_output;
    gTextureList.findTexturesByID(id, fetched_output);
    std::vector<LLViewerFetchedTexture*>::iterator iter = fetched_output.begin();
    while (iter != fetched_output.end())
    {
        output.push_back(*iter);
        iter++;
    }

    //search media texture list
    if (output.empty())
    {
        LLViewerTexture* tex;
        tex = LLViewerTextureManager::findMediaTexture(id);
        if (tex)
        {
            output.push_back(tex);
        }
    }

}

LLViewerFetchedTexture* LLViewerTextureManager::findFetchedTexture(const LLUUID& id, S32 tex_type)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    return gTextureList.findImage(id, (ETexListType)tex_type);
}

LLViewerMediaTexture* LLViewerTextureManager::findMediaTexture(const LLUUID &media_id)
{
    return LLViewerMediaTexture::findMediaTexture(media_id);
}

LLViewerMediaTexture*  LLViewerTextureManager::getMediaTexture(const LLUUID& id, bool usemipmaps, LLImageGL* gl_image)
{
    LLViewerMediaTexture* tex = LLViewerMediaTexture::findMediaTexture(id);
    if(!tex)
    {
        tex = LLViewerTextureManager::createMediaTexture(id, usemipmaps, gl_image);
    }

    tex->initVirtualSize();

    return tex;
}

LLViewerFetchedTexture* LLViewerTextureManager::staticCastToFetchedTexture(LLTexture* tex, bool report_error)
{
    if(!tex)
    {
        return NULL;
    }

    S8 type = tex->getType();
    if(type == LLViewerTexture::FETCHED_TEXTURE || type == LLViewerTexture::LOD_TEXTURE)
    {
        return static_cast<LLViewerFetchedTexture*>(tex);
    }

    if(report_error)
    {
        LL_ERRS() << "not a fetched texture type: " << type << LL_ENDL;
    }

    return NULL;
}

LLPointer<LLViewerTexture> LLViewerTextureManager::getLocalTexture(bool usemipmaps, bool generate_gl_tex)
{
    LLPointer<LLViewerTexture> tex = new LLViewerTexture(usemipmaps);
    if(generate_gl_tex)
    {
        tex->generateGLTexture();
        tex->setCategory(LLGLTexture::LOCAL);
    }
    return tex;
}
LLPointer<LLViewerTexture> LLViewerTextureManager::getLocalTexture(const LLUUID& id, bool usemipmaps, bool generate_gl_tex)
{
    LLPointer<LLViewerTexture> tex = new LLViewerTexture(id, usemipmaps);
    if(generate_gl_tex)
    {
        tex->generateGLTexture();
        tex->setCategory(LLGLTexture::LOCAL);
    }
    return tex;
}
LLPointer<LLViewerTexture> LLViewerTextureManager::getLocalTexture(const LLImageRaw* raw, bool usemipmaps)
{
    LLPointer<LLViewerTexture> tex = new LLViewerTexture(raw, usemipmaps);
    tex->setCategory(LLGLTexture::LOCAL);
    return tex;
}
LLPointer<LLViewerTexture> LLViewerTextureManager::getLocalTexture(const U32 width, const U32 height, const U8 components, bool usemipmaps, bool generate_gl_tex)
{
    LLPointer<LLViewerTexture> tex = new LLViewerTexture(width, height, components, usemipmaps);
    if(generate_gl_tex)
    {
        tex->generateGLTexture();
        tex->setCategory(LLGLTexture::LOCAL);
    }
    return tex;
}

LLViewerFetchedTexture* LLViewerTextureManager::getFetchedTexture(const LLImageRaw* raw, FTType type, bool usemipmaps)
{
    LLImageDataSharedLock lock(raw);
    LLViewerFetchedTexture* ret = new LLViewerFetchedTexture(raw, type, usemipmaps);
    gTextureList.addImage(ret, TEX_LIST_STANDARD);
    return ret;
}

LLViewerFetchedTexture* LLViewerTextureManager::getFetchedTexture(
                                                   const LLUUID &image_id,
                                                   FTType f_type,
                                                   bool usemipmaps,
                                                   LLViewerTexture::EBoostLevel boost_priority,
                                                   S8 texture_type,
                                                   LLGLint internal_format,
                                                   LLGLenum primary_format,
                                                   LLHost request_from_host)
{
    return gTextureList.getImage(image_id, f_type, usemipmaps, boost_priority, texture_type, internal_format, primary_format, request_from_host);
}

LLViewerFetchedTexture* LLViewerTextureManager::getFetchedTextureFromFile(
                                                   const std::string& filename,
                                                   FTType f_type,
                                                   bool usemipmaps,
                                                   LLViewerTexture::EBoostLevel boost_priority,
                                                   S8 texture_type,
                                                   LLGLint internal_format,
                                                   LLGLenum primary_format,
                                                   const LLUUID& force_id)
{
    return gTextureList.getImageFromFile(filename, f_type, usemipmaps, boost_priority, texture_type, internal_format, primary_format, force_id);
}

//static
LLViewerFetchedTexture* LLViewerTextureManager::getFetchedTextureFromUrl(const std::string& url,
                                     FTType f_type,
                                     bool usemipmaps,
                                     LLViewerTexture::EBoostLevel boost_priority,
                                     S8 texture_type,
                                     LLGLint internal_format,
                                     LLGLenum primary_format,
                                     const LLUUID& force_id
                                     )
{
    return gTextureList.getImageFromUrl(url, f_type, usemipmaps, boost_priority, texture_type, internal_format, primary_format, force_id);
}

//static
LLImageRaw* LLViewerTextureManager::getRawImageFromMemory(const U8* data, U32 size, std::string_view mimetype)
{
    return gTextureList.getRawImageFromMemory(data, size, mimetype);
}

//static
LLViewerFetchedTexture* LLViewerTextureManager::getFetchedTextureFromMemory(const U8* data, U32 size, std::string_view mimetype)
{
    return gTextureList.getImageFromMemory(data, size, mimetype);
}

LLViewerFetchedTexture* LLViewerTextureManager::getFetchedTextureFromHost(const LLUUID& image_id, FTType f_type, LLHost host)
{
    return gTextureList.getImageFromHost(image_id, f_type, host);
}

// Create a bridge to the viewer texture manager.
class LLViewerTextureManagerBridge : public LLTextureManagerBridge
{
    /*virtual*/ LLPointer<LLGLTexture> getLocalTexture(bool usemipmaps = true, bool generate_gl_tex = true)
    {
        return LLViewerTextureManager::getLocalTexture(usemipmaps, generate_gl_tex);
    }

    /*virtual*/ LLPointer<LLGLTexture> getLocalTexture(const U32 width, const U32 height, const U8 components, bool usemipmaps, bool generate_gl_tex = true)
    {
        return LLViewerTextureManager::getLocalTexture(width, height, components, usemipmaps, generate_gl_tex);
    }

    /*virtual*/ LLGLTexture* getFetchedTexture(const LLUUID &image_id)
    {
        return LLViewerTextureManager::getFetchedTexture(image_id);
    }
};


void LLViewerTextureManager::init()
{
    {
        LLPointer<LLImageRaw> raw = new LLImageRaw(1,1,3);
        raw->clear(0x77, 0x77, 0x77, 0xFF);
        LLViewerTexture::sNullImagep = LLViewerTextureManager::getLocalTexture(raw.get(), true);
    }

    const S32 dim = 128;
    LLPointer<LLImageRaw> image_raw = new LLImageRaw(dim,dim,3);
    U8* data = image_raw->getData();

    memset(data, 0, dim * dim * 3);
    LLViewerTexture::sBlackImagep = LLViewerTextureManager::getLocalTexture(image_raw.get(), true);

#if 1
    LLPointer<LLViewerFetchedTexture> imagep = LLViewerTextureManager::getFetchedTexture(IMG_DEFAULT);
    LLViewerFetchedTexture::sDefaultImagep = imagep;

    for (S32 i = 0; i<dim; i++)
    {
        for (S32 j = 0; j<dim; j++)
        {
#if 0
            const S32 border = 2;
            if (i<border || j<border || i>=(dim-border) || j>=(dim-border))
            {
                *data++ = 0xff;
                *data++ = 0xff;
                *data++ = 0xff;
            }
            else
#endif
            {
                *data++ = 0x7f;
                *data++ = 0x7f;
                *data++ = 0x7f;
            }
        }
    }
    if (!imagep->createGLTexture(0, image_raw))
    {
        LL_WARNS() << "Failed to create default texture " << IMG_DEFAULT << LL_ENDL;
    }
    image_raw = NULL;
#else
    LLViewerFetchedTexture::sDefaultImagep = LLViewerTextureManager::getFetchedTexture(IMG_DEFAULT, true, LLGLTexture::BOOST_UI);
#endif
    LLViewerFetchedTexture::sDefaultImagep->dontDiscard();
    LLViewerFetchedTexture::sDefaultImagep->setCategory(LLGLTexture::OTHER);

    image_raw = new LLImageRaw(32,32,3);
    data = image_raw->getData();

    for (S32 i = 0; i < (32*32*3); i+=3)
    {
        S32 x = (i % (32*3)) / (3*16);
        S32 y = i / (32*3*16);
        U8 color = ((x + y) % 2) * 255;
        data[i] = color;
        data[i+1] = color;
        data[i+2] = color;
    }

    LLViewerTexture::sCheckerBoardImagep = LLViewerTextureManager::getLocalTexture(image_raw.get(), true);

    LLViewerTexture::initClass();

    // Create a texture manager bridge.
    gTextureManagerBridgep = new LLViewerTextureManagerBridge;

    if (LLMetricPerformanceTesterBasic::isMetricLogRequested(sTesterName) && !LLMetricPerformanceTesterBasic::getTester(sTesterName))
    {
        sTesterp = new LLTexturePipelineTester();
        if (!sTesterp->isValid())
        {
            delete sTesterp;
            sTesterp = NULL;
        }
    }
}

void LLViewerTextureManager::cleanup()
{
    stop_glerror();

    delete gTextureManagerBridgep;
    LLImageGL::sDefaultGLTexture = NULL;
    LLViewerTexture::sNullImagep = NULL;
    LLViewerTexture::sBlackImagep = NULL;
    LLViewerTexture::sCheckerBoardImagep = NULL;
    LLViewerFetchedTexture::sDefaultImagep = NULL;
    LLViewerFetchedTexture::sSmokeImagep = NULL;
    LLViewerFetchedTexture::sMissingAssetImagep = NULL;
    LLTexUnit::sWhiteTexture = 0;
    LLViewerFetchedTexture::sWhiteImagep = NULL;

    LLViewerFetchedTexture::sFlatNormalImagep = NULL;
    LLViewerFetchedTexture::sDefaultIrradiancePBRp = NULL;

    LLViewerMediaTexture::cleanUpClass();
}

//----------------------------------------------------------------------------------------------
//----------------------------------------------------------------------------------------------
//start of LLViewerTexture
//----------------------------------------------------------------------------------------------
// static
void LLViewerTexture::initClass()
{
    LLImageGL::sDefaultGLTexture = LLViewerFetchedTexture::sDefaultImagep->getGLTexture();

    if (sInvisiprimTexture1.isNull())
    {
        sInvisiprimTexture1 = LLUUID(TEX_INVISIPRIM1);
    }
    if (sInvisiprimTexture2.isNull())
    {
        sInvisiprimTexture2 = LLUUID(TEX_INVISIPRIM2);
    }
}

//static
void LLViewerTexture::updateClass()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    sCurrentTime = gFrameTimeSeconds;

    LLTexturePipelineTester* tester = (LLTexturePipelineTester*)LLMetricPerformanceTesterBasic::getTester(sTesterName);
    if (tester)
    {
        tester->update();
    }

    LLViewerMediaTexture::updateClass();
    // This is a divisor used to determine how much VRAM from our overall VRAM budget to use.
    // This is **cumulative** on whatever the detected or manually set VRAM budget is.
    // If we detect 2048MB of VRAM, this will, by default, only use 1024.
    // If you set 1024MB of VRAM, this will, by default, use 512.
    // -Geenz 2025-03-03
    static LLCachedControl<U32> tex_vram_divisor(gSavedSettings, "RenderTextureVRAMDivisor", 2);
    static LLCachedControl<U32> max_vram_budget(gSavedSettings, "RenderMaxVRAMBudget", 0);
    static LLCachedControl<bool> max_vram_budget_enabled(gSavedSettings, "FSLimitTextureVRAMUsage"); // <FS:Ansariel> Expose max texture VRAM setting

    F64 texture_bytes_alloc = LLImageGL::getTextureBytesAllocated() / 1024.0 / 1024.0;
    F64 vertex_bytes_alloc = LLVertexBuffer::getBytesAllocated() / 1024.0 / 1024.0;

    // Keep the existing conservative allowance for memory not covered by these
    // counters (including mip chains and driver/native interop overhead).
    // This is a pressure estimate, not a measurement of actual GPU residency.
    constexpr F64 VRAM_ESTIMATE_MULTIPLIER = 2.0;
    F32 used = (F32)ll_round(VRAM_ESTIMATE_MULTIPLIER * (texture_bytes_alloc + vertex_bytes_alloc));

    // <FS:Ansariel> Expose max texture VRAM setting
    // For debugging purposes, it's useful to be able to set the VRAM budget manually.
    // But when manual control is not enabled, use the VRAM divisor.
    // While we're at it, assume we have 1024 to play with at minimum when the divisor is in use.  Works more elegantly with the logic below this.
    // -Geenz 2025-03-21
    // F32 budget = max_vram_budget == 0 ? llmax(1024, (F32)gGLManager.mVRAM / tex_vram_divisor) : (F32)max_vram_budget;
    F32 budget = !max_vram_budget_enabled ? llmax(1024, (F32)gGLManager.mVRAM / (tex_vram_divisor() > 0.f ? tex_vram_divisor() : 1.f)) : (F32)max_vram_budget;

    // Try to leave at least half a GB for everyone else and for bias,
    // but keep at least 768MB for ourselves
    // Viewer can 'overshoot' target when scene changes, if viewer goes over budget it
    // can negatively impact performance, so leave 20% of a breathing room for
    // 'bias' calculation to kick in.
    F32 target = llmax(llmin(budget - 512.f, budget * 0.8f), MIN_VRAM_BUDGET);
    const auto* bridge = FiredodoRenderBridge::getExistingInstance();
    if (firedodo_gpu::isBridgeD3D12SwapChainActive(bridge))
    {
        target = llmin(target, 8192.0f);
    }
    sFreeVRAMMegabytes = llmax(target - used, 0.f);

    const F32 estimated_over_pct = (used - target) / target;
    static firedodo_gpu::TexturePressureController gpu_pressure_controller;
    static LLCachedControl<bool> textures_fullres(gSavedSettings, "TextureLoadFullRes", false);
    firedodo_gpu::BudgetSnapshot gpu_budget;
    if (!bridge || !bridge->getGpuBudgetSnapshot(gpu_budget)) gpu_budget = {};
    const auto gpu_pressure = gpu_pressure_controller.update(gpu_budget, textures_fullres());
#if LL_WINDOWS
    if (firedodoD3D12WorldMipPressureEnabled())
    {
        extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
        const bool hold = firedodoIsNativeD3D12FullCutoverActive() &&
            shouldHoldD3D12WorldMipPromotions(sD3D12WorldMipPressureHold, gpu_pressure, gpu_budget);
        if (hold != sD3D12WorldMipPressureHold)
        {
            sD3D12WorldMipPressureHold = hold;
            LL_INFOS("Firedodo") << "D3D12WorldMipPressure hold=" << hold
                << " localHeadroomBytes=" << gpu_budget.local.headroom()
                << " reserveBytes=" << gpu_pressure.reserveBytes << " sample=" << gpu_pressure.reason << LL_ENDL;
        }
    }
#endif
    // Independent normalized pressure: do not add process usage to texture
    // bytes or reinterpret a whole-process budget as a texture-only target.
    F32 over_pct = estimated_over_pct;
    if (gpu_pressure.active) over_pct = llmax(over_pct, (F32)gpu_pressure.pressure);

    bool is_sys_low = isSystemMemoryLow();
    bool is_sys_critical = isSystemMemoryCritical();
    const bool legacy_is_low = is_sys_low || estimated_over_pct > 0.f;
    bool is_low = is_sys_low || over_pct > 0.f;

    static bool was_low = false;
    static bool was_sys_low = false;
    static LLFrameTimer sEmergencyDownrezTimer;
    static bool sHasRunEmergencyDownrez = false;

    // RAM pressure can begin while VRAM pressure is already active.
    if (is_sys_low && !was_sys_low)
    {
        sDesiredDiscardBias = llmax(sDesiredDiscardBias, 1.5f * LLMemory::getSystemMemoryBudgetFactor());
    }
    was_sys_low = is_sys_low;

    constexpr F32 FREE_PERCENTAGE_TRESHOLD = -0.1f;
    constexpr U32 FREE_SYS_MEM_TRESHOLD = 100;
    static LLCachedControl<U32> min_free_main_memory(gSavedSettings, "RenderMinFreeMainMemoryThreshold", 512);
    const S32Megabytes MIN_FREE_MAIN_MEMORY(min_free_main_memory() + FREE_SYS_MEM_TRESHOLD);
    // Keep legacy entry hysteresis independent: prior measured GPU pressure
    // must not suppress a later legacy/system entry or its existing response.
    if (!legacy_is_low && estimated_over_pct < -0.05f && getFreeSystemMemory() > MIN_FREE_MAIN_MEMORY)
    {
        was_low = false;
    }
    if (legacy_is_low && !was_low)
    {
        if (!is_sys_low && estimated_over_pct > 0.25f)
        {
            // Only jump immediately to 1.5 when exceeding the full VRAM budget (1.25 * target);
            // between target and budget, let the gradual ramp below adjust bias smoothly.
            sDesiredDiscardBias = llmax(sDesiredDiscardBias, 1.5f);
        }

        was_low = true;
    }

    // Recheck severity even if the earlier low-memory state never cleared.
    const bool is_hw_vram_critical = (estimated_over_pct > 2.f)
        && (gGLManager.mVRAM <= 0 || used > (F32)gGLManager.mVRAM * 0.90f);
    if ((is_sys_critical || is_hw_vram_critical)
        && (!sHasRunEmergencyDownrez || sEmergencyDownrezTimer.getElapsedTimeF32() > 120.f))
    { // Keep emergency work bounded and preserve the existing cooldown.
        sHasRunEmergencyDownrez = true;
        sEmergencyDownrezTimer.reset();
        sBiasTexturesUpdated = 0;
        LL_WARNS() << "Low system memory detected, emergency downrezzing off screen textures" << LL_ENDL;
        U32 immediate_updates = 0;
        for (auto& image : gTextureList)
        {
            gTextureList.updateImageDecodePriority(image, false /*will modify gTextureList otherwise!*/);
            if (++immediate_updates >= 256)
            {
                break;
            }
        }
    }

    if (is_low)
    {
        // ramp up discard bias over time to free memory
        if (sEvaluationTimer.getElapsedTimeF32() > MEMORY_CHECK_WAIT_TIME)
        {
            static LLCachedControl<F32> low_mem_min_discard_increment(gSavedSettings, "RenderLowMemMinDiscardIncrement", .1f);

            F32 increment = low_mem_min_discard_increment + llmax(over_pct, 0.f);
            sDesiredDiscardBias += increment * gFrameIntervalSeconds;
        }
    }
    else
    {
        // lower discard bias over time when at least 10% of budget is free
        if (over_pct < FREE_PERCENTAGE_TRESHOLD && getFreeSystemMemory() > MIN_FREE_MAIN_MEMORY
            && (!firedodo_gpu::isBridgeD3D12SwapChainActive(bridge)
                || getFreeSystemMemory() > S32Megabytes(2048 + FREE_SYS_MEM_TRESHOLD)))
        {
            // don't execute above until the slam to 1.5 has a chance to take effect
            sEvaluationTimer.reset();

            if (sDesiredDiscardBias > 1.f)
            {
                static LLCachedControl<F32> high_mem_discard_decrement(gSavedSettings, "RenderHighMemMinDiscardDecrement", .1f);

                F32 decrement = high_mem_discard_decrement - llmin(over_pct - FREE_PERCENTAGE_TRESHOLD, 0.f);
                sDesiredDiscardBias -= decrement * gFrameIntervalSeconds;
            }
        }
    }

    // set to max discard bias if the window has been backgrounded for a while
    static F32 last_desired_discard_bias = 1.f;
    static F32 last_texture_update_count_bias = 1.f;
    static bool was_backgrounded = false;
    static LLFrameTimer backgrounded_timer;
    static LLCachedControl<F32> minimized_discard_time(gSavedSettings, "TextureDiscardMinimizedTime", 1.f);
    static LLCachedControl<F32> backgrounded_discard_time(gSavedSettings, "TextureDiscardBackgroundedTime", 60.f);

    bool in_background = (gViewerWindow && !gViewerWindow->getWindow()->getVisible()) || !gFocusMgr.getAppHasFocus();
    bool is_minimized  = gViewerWindow && gViewerWindow->getWindow()->getMinimized() && in_background;
    if (in_background)
    {
        F32 discard_time = is_minimized ? minimized_discard_time : backgrounded_discard_time;
        if (discard_time > 0.f && backgrounded_timer.getElapsedTimeF32() > discard_time)
        {
            if (!was_backgrounded)
            {
                LL_INFOS() << "Viewer was " << (is_minimized ? "minimized" : "backgrounded") << " for " << discard_time
                           << "s, freeing up video memory." << LL_ENDL;

                last_desired_discard_bias = sDesiredDiscardBias;
                was_backgrounded = true;
            }
            sDesiredDiscardBias = 5.f;
        }
    }
    else
    {
        backgrounded_timer.reset();
        if (was_backgrounded)
        { // if the viewer was backgrounded
            LL_INFOS() << "Viewer is no longer backgrounded or minimized, resuming normal texture usage." << LL_ENDL;
            was_backgrounded = false;
            sDesiredDiscardBias = last_desired_discard_bias;
        }
    }

    sDesiredDiscardBias = llclamp(sDesiredDiscardBias, 1.f, (in_background || is_sys_critical) ? 5.f : 4.f);
    if (firedodo_gpu::isBridgeD3D12SwapChainActive(bridge) && !in_background && !gpu_pressure.active && !is_sys_low && !is_sys_critical)
    {
        sDesiredDiscardBias = llclamp(sDesiredDiscardBias, 1.f, 1.5f);
    }
    if (last_texture_update_count_bias < sDesiredDiscardBias)
    {
        // bias increased, reset texture update counter to
        // let updates happen at an increased rate.
        last_texture_update_count_bias = sDesiredDiscardBias;
        sBiasTexturesUpdated = 0;
    }
    else if (last_texture_update_count_bias > sDesiredDiscardBias + 0.1f)
    {
        // bias decreased, 0.1f is there to filter out small fluctuations
        // and not reset sBiasTexturesUpdated too often.
        // Bias jumps to 1.5 at low memory, so getting stuck at 1.1 is not
        // a problem.
        last_texture_update_count_bias = sDesiredDiscardBias;
    }

    if (gpu_pressure.entered || gpu_pressure.released || (gpu_pressure.active && gpu_pressure.newSample))
    {
        static LLFrameTimer sGpuPressureWarnTimer;
        static bool sGpuPressureWarned = false;
        if (!sGpuPressureWarned || sGpuPressureWarnTimer.getElapsedTimeF32() >= 5.0f)
        {
            sGpuPressureWarnTimer.reset();
            sGpuPressureWarned = true;
            LL_WARNS("Firedodo") << "TextureGpuBudgetPressure frame=" << LLFrameTimer::getFrameCount()
                << " valid=" << gpu_pressure.valid << " active=" << gpu_pressure.active
                << " reason=" << gpu_pressure.reason << " sampleSerial=" << gpu_budget.serial
                << " backendEpoch=" << gpu_budget.backendEpoch << " sampleFrame=" << gpu_budget.frame
                << " sampleAgeMs=" << gpu_budget.ageSeconds * 1000.0
                << " localBudgetBytes=" << gpu_budget.local.budgetBytes
                << " localUsageBytes=" << gpu_budget.local.usageBytes
                << " reserveBytes=" << gpu_pressure.reserveBytes
                << " measuredOverPct=" << gpu_pressure.rawPressure
                << " measuredPressure=" << gpu_pressure.pressure
                << " estimatedOverPct=" << estimated_over_pct << " combinedOverPct=" << over_pct
                << " healthySamples=" << gpu_pressure.healthySamples
                << " discardBias=" << sDesiredDiscardBias << " fullRes=" << textures_fullres() << LL_ENDL;
        }
    }
    if (is_low)
    {
        static LLFrameTimer report_timer;
        static bool reported = false;
        if (!reported || report_timer.getElapsedTimeF32() >= 10.f)
        {
            report_timer.reset();
            reported = true;
            LL_WARNS("Firedodo") << "TextureMemoryPressure physicalAvailableMB=" << getFreeSystemMemory().value()
                << " processResidentMB=" << U32Megabytes(LLMemory::getAllocatedMemKB()).value()
                << " textureMB=" << texture_bytes_alloc
                << " vertexMB=" << vertex_bytes_alloc
                << " estimatedGpuMB=" << used
                << " targetMB=" << target
                << " discardBias=" << sDesiredDiscardBias
                << " systemLow=" << is_sys_low
                << " systemCritical=" << is_sys_critical
                << " estimatedOverPct=" << estimated_over_pct
                << " gpuPressureValid=" << gpu_pressure.valid
                << " gpuPressureActive=" << gpu_pressure.active
                << " gpuPressure=" << gpu_pressure.pressure
                << " combinedOverPct=" << over_pct
                << " gpuSampleSerial=" << gpu_budget.serial
                << " gpuBackendEpoch=" << gpu_budget.backendEpoch
                << " gpuSampleAgeMs=" << gpu_budget.ageSeconds * 1000.0 << LL_ENDL;
        }
    }

    LLViewerTexture::sFreezeImageUpdates = false;
}

static U32 sProcessWorkingSetMB = 0;
static U32 sProcessPagefileUsageMB = 0;

//static
U32Megabytes LLViewerTexture::getFreeSystemMemory()
{
    static LLFrameTimer timer;
    static U32Megabytes physical_res = U32Megabytes(U32_MAX);

    if (timer.getElapsedTimeF32() < MEMORY_CHECK_WAIT_TIME) //call this once per second.
    {
        return physical_res;
    }

    timer.reset();

    LLMemory::updateMemoryInfo();
    // Available physical memory already includes reclaimable standby pages on Windows.
    // Commit headroom and a trimmed working set do not make more RAM available.
    physical_res = LLMemory::getAvailableMemKB();
#if defined(LL_LLVIEWERTEXTURE_H)
#if LL_WINDOWS
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    if (::K32GetProcessMemoryInfo(::GetCurrentProcess(), &pmc, sizeof(pmc)))
    {
        sProcessWorkingSetMB = static_cast<U32>(pmc.WorkingSetSize / (1024ULL * 1024ULL));
        sProcessPagefileUsageMB = static_cast<U32>(pmc.PagefileUsage / (1024ULL * 1024ULL));
    }
    else
    {
        sProcessWorkingSetMB = U32Megabytes(LLMemory::getAllocatedMemKB()).value();
        sProcessPagefileUsageMB = sProcessWorkingSetMB;
    }
#else
    sProcessWorkingSetMB = U32Megabytes(LLMemory::getAllocatedMemKB()).value();
    sProcessPagefileUsageMB = sProcessWorkingSetMB;
#endif
#endif
    return physical_res;
}

S32Megabytes get_render_free_main_memory_treshold()
{
    static LLCachedControl<U32> min_free_main_memory(gSavedSettings, "RenderMinFreeMainMemoryThreshold", 512);
    U32 threshold_mb = min_free_main_memory;
#if defined(LL_LLVIEWERTEXTURE_H)
    const auto* bridge = FiredodoRenderBridge::getExistingInstance();
    if (bridge && bridge->isD3D12SwapChainActive())
    {
        threshold_mb = llmax(threshold_mb, 1024U);
    }
#endif
    const U32Megabytes MIN_FREE_MAIN_MEMORY(threshold_mb);
    return MIN_FREE_MAIN_MEMORY;
}

//static
bool LLViewerTexture::isSystemMemoryLow()
{
    const U32Megabytes free_mem = getFreeSystemMemory();
    return free_mem < get_render_free_main_memory_treshold();
}

//static
bool LLViewerTexture::isSystemMemoryCritical()
{
    const U32Megabytes free_mem = getFreeSystemMemory();
    return free_mem < get_render_free_main_memory_treshold() / 2;
}

//end of static functions
//-------------------------------------------------------------------------------------------
const U32 LLViewerTexture::sCurrentFileVersion = 1;

LLViewerTexture::LLViewerTexture(bool usemipmaps) :
    LLGLTexture(usemipmaps)
{
    init(true);

    mID.generate();
    sImageCount++;
}

LLViewerTexture::LLViewerTexture(const LLUUID& id, bool usemipmaps) :
    LLGLTexture(usemipmaps),
    mID(id)
{
    init(true);

    sImageCount++;
}

LLViewerTexture::LLViewerTexture(const U32 width, const U32 height, const U8 components, bool usemipmaps)  :
    LLGLTexture(width, height, components, usemipmaps)
{
    init(true);

    mID.generate();
    sImageCount++;
}

LLViewerTexture::LLViewerTexture(const LLImageRaw* raw, bool usemipmaps) :
    LLGLTexture(raw, usemipmaps)
{
    init(true);

    mID.generate();
    sImageCount++;
}

namespace
{
    std::atomic<std::uint64_t> sFiredodoD3D12SceneTexDestroyEpoch{1u};
}

std::uint64_t firedodoGetD3D12SceneTextureDestroyEpoch() noexcept
{
    return sFiredodoD3D12SceneTexDestroyEpoch.load(std::memory_order_acquire);
}

LLViewerTexture::~LLViewerTexture()
{
    if (mD3D12SceneHandle.has_value())
    {
        sFiredodoD3D12SceneTexDestroyEpoch.fetch_add(1u, std::memory_order_release);
    }
    mD3D12SceneHandle.reset();
    firedodo_native::ViewerTextureInbox::instance().remove(mNativeCopyTextureResource);
    // LL_DEBUGS("Avatar") << mID << LL_ENDL;
    cleanup();
    sImageCount--;
}

LLHandle<LLViewerTexture> LLViewerTexture::getD3D12SceneHandle()
{
    assert_main_thread();
    if (!mD3D12SceneHandle) mD3D12SceneHandle.emplace(this);
    return *mD3D12SceneHandle;
}

// virtual
firedodo_native::TextureReofferResult LLViewerTexture::reofferNativeCopyTexture(
    std::uint64_t expectedEpoch, std::uint64_t maximumBytes)
{
    (void)expectedEpoch;
    (void)maximumBytes;
    using namespace firedodo_native;
    TextureReofferResult result;
    result.status = TextureReofferStatus::UnsupportedSource;
    result.sourceDiagnostics.gate = TextureSourceGate::BaseUnsupported;
    // Unsupported classes have no fetched-create observations. Class identity
    // is metadata only and must not inspect mutable raw/GL producer fields.
    if (on_main_thread())
    {
        switch (getType())
        {
        case LOCAL_TEXTURE: result.sourceDiagnostics.sourceClass = TextureSourceClass::Local; break;
        case MEDIA_TEXTURE: result.sourceDiagnostics.sourceClass = TextureSourceClass::Media; break;
        case DYNAMIC_TEXTURE: result.sourceDiagnostics.sourceClass = TextureSourceClass::Dynamic; break;
        case FETCHED_TEXTURE: result.sourceDiagnostics.sourceClass = TextureSourceClass::Fetched; break;
        case LOD_TEXTURE: result.sourceDiagnostics.sourceClass = TextureSourceClass::LOD; break;
        default: break;
        }
    }
    return result;
}

// virtual
void LLViewerTexture::init(bool firstinit)
{
    if (!mNativeCopyTextureResource)
        mNativeCopyTextureResource = firedodo_native::ViewerTextureInbox::allocateResourceToken();
    mMaxVirtualSize = 0.f;
    mMaxVirtualSizeResetInterval = 1;
    mMaxVirtualSizeResetCounter = mMaxVirtualSizeResetInterval;
    mParcelMedia = NULL;

    memset(&mNumVolumes, 0, sizeof(U32)* LLRender::NUM_VOLUME_TEXTURE_CHANNELS);
    mVolumeList[LLRender::LIGHT_TEX].clear();
    mVolumeList[LLRender::SCULPT_TEX].clear();

    for (U32 i = 0; i < LLRender::NUM_TEXTURE_CHANNELS; i++)
    {
        mNumFaces[i] = 0;
        mFaceList[i].clear();
    }

    mMainQueue  = LL::WorkQueue::getInstance("mainloop");
    mImageQueue = LL::WorkQueue::getInstance("LLImageGL");
}

//virtual
S8 LLViewerTexture::getType() const
{
    return LLViewerTexture::LOCAL_TEXTURE;
}

void LLViewerTexture::cleanup()
{
    if (LLAppViewer::getTextureFetch())
    {
        LLAppViewer::getTextureFetch()->updateRequestPriority(mID, 0.f);
    }

    mFaceList[LLRender::DIFFUSE_MAP].clear();
    mFaceList[LLRender::NORMAL_MAP].clear();
    mFaceList[LLRender::SPECULAR_MAP].clear();
    mVolumeList[LLRender::LIGHT_TEX].clear();
    mVolumeList[LLRender::SCULPT_TEX].clear();
}

// virtual
void LLViewerTexture::dump()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    LLGLTexture::dump();

    LL_INFOS() << "LLViewerTexture"
            << " mID " << mID
            << LL_ENDL;
}

void LLViewerTexture::setBoostLevel(S32 level)
{
    if(mBoostLevel != level)
    {
        const S32 prev_boost = mBoostLevel;
        mBoostLevel = level;
        if (mGLTexturep.notNull())
        {
            extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
            mGLTexturep->setCategory(mBoostLevel);
            if (LLVertexBuffer::sLazyGLBufferMode &&
                !firedodoIsNativeD3D12FullCutoverActive() &&
                getID() != IMG_DEFAULT &&
                (getType() == LLViewerTexture::FETCHED_TEXTURE ||
                 getType() == LLViewerTexture::LOD_TEXTURE) &&
                prev_boost < LLViewerTexture::BOOST_HUD &&
                mBoostLevel >= LLViewerTexture::BOOST_HUD &&
                mGLTexturep->getHasGLTexture())
            {
                mGLTexturep->forceToInvalidateGLTexture();
            }
        }
        if(mBoostLevel != LLViewerTexture::BOOST_NONE &&
            mBoostLevel != LLViewerTexture::BOOST_SELECTED &&
            mBoostLevel != LLViewerTexture::BOOST_ICON &&
            mBoostLevel != LLViewerTexture::BOOST_THUMBNAIL)
        {
            setNoDelete();
        }
    }

    // strongly encourage anything boosted to load at full res
    if (mBoostLevel >= LLViewerTexture::BOOST_HIGH)
    {
        mMaxVirtualSize = 2048.f * 2048.f;
    }
}

bool LLViewerTexture::isActiveFetching()
{
    return false;
}

bool LLViewerTexture::bindDebugImage(const S32 stage)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if (stage < 0) return false;

    bool res = true;
    if (LLViewerTexture::sCheckerBoardImagep.notNull() && (this != LLViewerTexture::sCheckerBoardImagep.get()))
    {
        res = gGL.getTexUnit(stage)->bind(LLViewerTexture::sCheckerBoardImagep);
    }

    if(!res)
    {
        return bindDefaultImage(stage);
    }

    return res;
}

bool LLViewerTexture::bindDefaultImage(S32 stage)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if (stage < 0) return false;

    bool res = true;
    if (LLViewerFetchedTexture::sDefaultImagep.notNull() && (this != LLViewerFetchedTexture::sDefaultImagep.get()))
    {
        // use default if we've got it
        res = gGL.getTexUnit(stage)->bind(LLViewerFetchedTexture::sDefaultImagep);
    }
    if (!res && LLViewerTexture::sNullImagep.notNull() && (this != LLViewerTexture::sNullImagep))
    {
        res = gGL.getTexUnit(stage)->bind(LLViewerTexture::sNullImagep);
    }
    if (!res)
    {
        LL_WARNS() << "LLViewerTexture::bindDefaultImage failed." << LL_ENDL;
    }
    stop_glerror();

    LLTexturePipelineTester* tester = (LLTexturePipelineTester*)LLMetricPerformanceTesterBasic::getTester(sTesterName);
    if (tester)
    {
        tester->updateGrayTextureBinding();
    }
    return res;
}

//virtual
bool LLViewerTexture::isMissingAsset()const
{
    return false;
}

//virtual
void LLViewerTexture::forceImmediateUpdate()
{
}

void LLViewerTexture::addTextureStats(F32 virtual_size, bool needs_gltexture) const
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if(needs_gltexture)
    {
        mNeedsGLTexture = true;
    }

    virtual_size = llmin(virtual_size, LLViewerFetchedTexture::sMaxVirtualSize);

    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    if (firedodoIsNativeD3D12FullCutoverActive() &&
        getType() == LLViewerTexture::LOD_TEXTURE &&
        mBoostLevel == LLViewerTexture::BOOST_NONE &&
        const_cast<LLViewerTexture*>(this)->getNumVolumes(LLRender::SCULPT_TEX) == 0)
    {
        const F32 max_world_vsize = 2048.0f * 2048.0f;
        virtual_size = llmin(virtual_size, max_world_vsize);
        mMaxVirtualSize = llmin(mMaxVirtualSize, max_world_vsize);
    }

    if (virtual_size > mMaxVirtualSize)
    {
        mMaxVirtualSize = virtual_size;
    }
}

void LLViewerTexture::resetTextureStats()
{
    mMaxVirtualSize = 0.0f;
    mMaxVirtualSizeResetCounter = 0;
}

//virtual
F32 LLViewerTexture::getMaxVirtualSize()
{
    return mMaxVirtualSize;
}

//virtual
void LLViewerTexture::setKnownDrawSize(S32 width, S32 height)
{
    //nothing here.
}

//virtual
void LLViewerTexture::addFace(U32 ch, LLFace* facep)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    llassert(ch < LLRender::NUM_TEXTURE_CHANNELS);

    if(mNumFaces[ch] >= mFaceList[ch].size())
    {
        mFaceList[ch].resize(2 * mNumFaces[ch] + 1);
    }
    mFaceList[ch][mNumFaces[ch]] = facep;
    facep->setIndexInTex(ch, mNumFaces[ch]);
    mNumFaces[ch]++;
    mLastFaceListUpdateTimer.reset();
}

//virtual
void LLViewerTexture::removeFace(U32 ch, LLFace* facep)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    llassert(ch < LLRender::NUM_TEXTURE_CHANNELS);

    if(mNumFaces[ch] > 1)
    {
        S32 index = facep->getIndexInTex(ch);
        llassert(index < (S32)mFaceList[ch].size());
        llassert(index < (S32)mNumFaces[ch]);
        mFaceList[ch][index] = mFaceList[ch][--mNumFaces[ch]];
        mFaceList[ch][index]->setIndexInTex(ch, index);
    }
    else
    {
        mFaceList[ch].clear();
        mNumFaces[ch] = 0;
    }
    mLastFaceListUpdateTimer.reset();
}

S32 LLViewerTexture::getTotalNumFaces() const
{
    S32 ret = 0;

    for (U32 i = 0; i < LLRender::NUM_TEXTURE_CHANNELS; ++i)
    {
        ret += mNumFaces[i];
    }

    return ret;
}

S32 LLViewerTexture::getNumFaces(U32 ch) const
{
    llassert(ch < LLRender::NUM_TEXTURE_CHANNELS);
    return ch < LLRender::NUM_TEXTURE_CHANNELS ? mNumFaces[ch] : 0;
}


//virtual
void LLViewerTexture::addVolume(U32 ch, LLVOVolume* volumep)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if (mNumVolumes[ch] >= mVolumeList[ch].size())
    {
        mVolumeList[ch].resize(2 * mNumVolumes[ch] + 1);
    }
    mVolumeList[ch][mNumVolumes[ch]] = volumep;
    volumep->setIndexInTex(ch, mNumVolumes[ch]);
    mNumVolumes[ch]++;
    mLastVolumeListUpdateTimer.reset();
}

//virtual
void LLViewerTexture::removeVolume(U32 ch, LLVOVolume* volumep)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if (mNumVolumes[ch] > 1)
    {
        S32 index = volumep->getIndexInTex(ch);
        llassert(index < (S32)mVolumeList[ch].size());
        llassert(index < (S32)mNumVolumes[ch]);
        mVolumeList[ch][index] = mVolumeList[ch][--mNumVolumes[ch]];
        mVolumeList[ch][index]->setIndexInTex(ch, index);
    }
    else
    {
        mVolumeList[ch].clear();
        mNumVolumes[ch] = 0;
    }
    mLastVolumeListUpdateTimer.reset();
}

S32 LLViewerTexture::getNumVolumes(U32 ch) const
{
    return mNumVolumes[ch];
}

void LLViewerTexture::reorganizeFaceList()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    static const F32 MAX_WAIT_TIME = 20.f; // seconds
    static const U32 MAX_EXTRA_BUFFER_SIZE = 4;

    if(mLastFaceListUpdateTimer.getElapsedTimeF32() < MAX_WAIT_TIME)
    {
        return;
    }

    for (U32 i = 0; i < LLRender::NUM_TEXTURE_CHANNELS; ++i)
    {
        if(mNumFaces[i] + MAX_EXTRA_BUFFER_SIZE > mFaceList[i].size())
    {
        return;
    }

        mFaceList[i].erase(mFaceList[i].begin() + mNumFaces[i], mFaceList[i].end());
    }

    mLastFaceListUpdateTimer.reset();
}

void LLViewerTexture::reorganizeVolumeList()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    static const F32 MAX_WAIT_TIME = 20.f; // seconds
    static const U32 MAX_EXTRA_BUFFER_SIZE = 4;


    for (U32 i = 0; i < LLRender::NUM_VOLUME_TEXTURE_CHANNELS; ++i)
    {
        if (mNumVolumes[i] + MAX_EXTRA_BUFFER_SIZE > mVolumeList[i].size())
        {
            return;
        }
    }

    if(mLastVolumeListUpdateTimer.getElapsedTimeF32() < MAX_WAIT_TIME)
    {
        return;
    }

    mLastVolumeListUpdateTimer.reset();
    for (U32 i = 0; i < LLRender::NUM_VOLUME_TEXTURE_CHANNELS; ++i)
    {
        mVolumeList[i].erase(mVolumeList[i].begin() + mNumVolumes[i], mVolumeList[i].end());
    }
}

bool LLViewerTexture::isLargeImage()
{
    return  (S32)mTexelsPerImage > LLViewerTexture::sMinLargeImageSize;
}

bool LLViewerTexture::isInvisiprim() const
{
    return isInvisiprim(mID);
}

//static
bool LLViewerTexture::isInvisiprim(const LLUUID& id)
{
    return (id == sInvisiprimTexture1) || (id == sInvisiprimTexture2);
}

//virtual
void LLViewerTexture::updateBindStatsForTester()
{
    LLTexturePipelineTester* tester = (LLTexturePipelineTester*)LLMetricPerformanceTesterBasic::getTester(sTesterName);
    if (tester)
    {
        tester->updateTextureBindingStats(this);
    }
}

//----------------------------------------------------------------------------------------------
//end of LLViewerTexture
//----------------------------------------------------------------------------------------------

const std::string& fttype_to_string(const FTType& fttype)
{
    static const std::string ftt_unknown("FTT_UNKNOWN");
    static const std::string ftt_default("FTT_DEFAULT");
    static const std::string ftt_server_bake("FTT_SERVER_BAKE");
    static const std::string ftt_host_bake("FTT_HOST_BAKE");
    static const std::string ftt_map_tile("FTT_MAP_TILE");
    static const std::string ftt_local_file("FTT_LOCAL_FILE");
    static const std::string ftt_error("FTT_ERROR");
    switch(fttype)
    {
        case FTT_UNKNOWN: return ftt_unknown; break;
        case FTT_DEFAULT: return ftt_default; break;
        case FTT_SERVER_BAKE: return ftt_server_bake; break;
        case FTT_HOST_BAKE: return ftt_host_bake; break;
        case FTT_MAP_TILE: return ftt_map_tile; break;
        case FTT_LOCAL_FILE: return ftt_local_file; break;
    }
    return ftt_error;
}

//----------------------------------------------------------------------------------------------
//start of LLViewerFetchedTexture
//----------------------------------------------------------------------------------------------

//static
LLViewerFetchedTexture* LLViewerFetchedTexture::getSmokeImage()
{
    if (sSmokeImagep.isNull())
    {
        sSmokeImagep = LLViewerTextureManager::getFetchedTexture(IMG_SMOKE);
    }

    sSmokeImagep->addTextureStats(1024.f * 1024.f);

    return sSmokeImagep;
}

LLViewerFetchedTexture::LLViewerFetchedTexture(const LLUUID& id, FTType f_type, const LLHost& host, bool usemipmaps)
    : LLViewerTexture(id, usemipmaps),
    mTargetHost(host)
{
    init(true);
    mFTType = f_type;
    if (mFTType == FTT_HOST_BAKE)
    {
        // <FS:Ansariel> [Legacy Bake]
        //LL_WARNS() << "Unsupported fetch type " << mFTType << LL_ENDL;
        mCanUseHTTP = false;
        // </FS:Ansariel> [Legacy Bake]
    }
    generateGLTexture();
}

LLViewerFetchedTexture::LLViewerFetchedTexture(const LLImageRaw* raw, FTType f_type, bool usemipmaps)
    : LLViewerTexture(raw, usemipmaps)
{
    init(true);
    mFTType = f_type;
}

LLViewerFetchedTexture::LLViewerFetchedTexture(const std::string& url, FTType f_type, const LLUUID& id, bool usemipmaps)
    : LLViewerTexture(id, usemipmaps),
    mUrl(url)
{
    init(true);
    mFTType = f_type;
    generateGLTexture();
}

void LLViewerFetchedTexture::init(bool firstinit)
{
    mOrigWidth = 0;
    mOrigHeight = 0;
    mHasAux = false;
    mNeedsAux = false;
    mLastWorkerDiscardLevel = -1;
    mRequestedDiscardLevel = -1;
    mD3D12RejectedRawDiscard = -1;
    mRequestedDownloadPriority = 0.f;
    mFullyLoaded = false;
    mCanUseHTTP = true;
    mDesiredDiscardLevel = MAX_DISCARD_LEVEL + 1;
    mMinDesiredDiscardLevel = MAX_DISCARD_LEVEL + 1;

    mDecodingAux = false;

    mKnownDrawWidth = 0;
    mKnownDrawHeight = 0;
    mKnownDrawSizeChanged = false;

    if (firstinit)
    {
        mInImageList = 0;
    }

    // Only set mIsMissingAsset true when we know for certain that the database
    // does not contain this image.
    mIsMissingAsset = false;

    mLoadedCallbackDesiredDiscardLevel = S8_MAX;
    mPauseLoadedCallBacks = false;

    mNeedsCreateTexture = false;

    mIsRawImageValid = false;
    mRawDiscardLevel = INVALID_DISCARD_LEVEL;
    mMinDiscardLevel = 0;

    mHasFetcher = false;
    mIsFetching = false;
    mFetchState = 0;
    mFetchPriority = 0;
    mDownloadProgress = 0.f;
    mFetchDeltaTime = 999999.f;
    mRequestDeltaTime = 0.f;
    mForSculpt = false;
    mIsFetched = false;
    mInFastCacheList = false;

    mSavedRawImage = NULL;
    mForceToSaveRawImage  = false;
    mSaveRawImage = false;
    mSavedRawDiscardLevel = -1;
    mDesiredSavedRawDiscardLevel = -1;
    mLastReferencedSavedRawImageTime = 0.0f;
    mKeptSavedRawImageTime = 0.f;
    mLastCallBackActiveTime = 0.f;
    mForceCallbackFetch = false;

    mFTType = FTT_UNKNOWN;
}

LLViewerFetchedTexture::~LLViewerFetchedTexture()
{
    assert_main_thread();
    // Cleanup invokes loaded callbacks. Expire scene references first.
    if (mD3D12SceneHandle.has_value())
    {
        sFiredodoD3D12SceneTexDestroyEpoch.fetch_add(1u, std::memory_order_release);
    }
    mD3D12SceneHandle.reset();
    //*NOTE getTextureFetch can return NULL when Viewer is shutting down.
    // This is due to LLWearableList is singleton and is destroyed after
    // LLAppViewer::cleanup() was called. (see ticket EXT-177)
    if (mHasFetcher && LLAppViewer::getTextureFetch())
    {
        LLAppViewer::getTextureFetch()->deleteRequest(getID(), true);
    }
    firedodoWorldTextureMipRestoreFetchState(getNativeCopyTextureResource(), false);
    cleanup();
}

//virtual
S8 LLViewerFetchedTexture::getType() const
{
    return LLViewerTexture::FETCHED_TEXTURE;
}

FTType LLViewerFetchedTexture::getFTType() const
{
    return mFTType;
}

void LLViewerFetchedTexture::cleanup()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    mWorldPickCoverage.beginUpload();
    for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
        iter != mLoadedCallbackList.end(); )
    {
        LLLoadedCallbackEntry *entryp = *iter++;
        // We never finished loading the image.  Indicate failure.
        // Note: this allows mLoadedCallbackUserData to be cleaned up.
        entryp->mCallback( false, this, NULL, NULL, 0, true, entryp->mUserData );
        entryp->removeTexture(this);
        delete entryp;
    }
    mLoadedCallbackList.clear();
    mNeedsAux = false;

    // Clean up image data
    destroyRawImage();
    clearD3D12RawRejectState(this, true);
    mSavedRawImage = NULL;
    mSavedRawDiscardLevel = -1;
}

//access the fast cache
bool LLViewerFetchedTexture::loadFromFastCache(bool allowDefer)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if(!mInFastCacheList)
    {
        return true; //no need to access the fast cache.
    }

    LLTimer fastCacheTimer;
    if (allowDefer)
    {
        const auto status = LLAppViewer::getTextureCache()->tryReadPreview(getID(), mRawImage, mRawDiscardLevel);
        if (status == LLTextureCache::PreviewReadStatus::Pending)
        {
            return false; // stay in mFastCacheList until the background preview reader finishes
        }
    }
    else
    {
        mRawImage = LLAppViewer::getTextureCache()->readPreview(getID(), mRawDiscardLevel);
    }

    mInFastCacheList = false;
    add(LLTextureFetch::sCacheAttempt, 1.0);
    if(mRawImage.notNull())
    {
        F32 cachReadTime = fastCacheTimer.getElapsedTimeF32();

        add(LLTextureFetch::sCacheHit, 1.0);
        record(LLTextureFetch::sCacheHitRate, LLUnits::Ratio::fromValue(1));
        sample(LLTextureFetch::sCacheReadLatency, cachReadTime);

        mRawIsThumbnail = true;
        mFullWidth = mRawImage->getWidth() << mRawDiscardLevel;
        mFullHeight = mRawImage->getHeight() << mRawDiscardLevel;
        setTexelsPerImage();

        if(mFullWidth > MAX_IMAGE_SIZE || mFullHeight > MAX_IMAGE_SIZE)
        {
            //discard all oversized textures.
            destroyRawImage();
            LL_WARNS() << "oversized, setting as missing" << LL_ENDL;
            setIsMissingAsset();
            mRawDiscardLevel = INVALID_DISCARD_LEVEL;
        }
        else
        {
            if (mBoostLevel == LLGLTexture::BOOST_ICON)
            {
                // Shouldn't do anything usefull since texures in fast cache are 16x16,
                // it is here in case fast cache changes.
                S32 expected_width = mKnownDrawWidth > 0 ? mKnownDrawWidth : DEFAULT_ICON_DIMENSIONS;
                S32 expected_height = mKnownDrawHeight > 0 ? mKnownDrawHeight : DEFAULT_ICON_DIMENSIONS;
                if (mRawImage && (mRawImage->getWidth() > expected_width || mRawImage->getHeight() > expected_height))
                {
                    // scale oversized icon, no need to give more work to gl
                    mRawImage->scale(expected_width, expected_height);
                }
            }

            if (mBoostLevel == LLGLTexture::BOOST_THUMBNAIL)
            {
                if (mRawImage && (mRawImage->getWidth() > DEFAULT_THUMBNAIL_DIMENSIONS || mRawImage->getHeight() > DEFAULT_THUMBNAIL_DIMENSIONS))
                {
                    // Scale oversized thumbnail
                    // thumbnails aren't supposed to go over DEFAULT_THUMBNAIL_DIMENSIONS
                    mRawImage->scale(DEFAULT_THUMBNAIL_DIMENSIONS, DEFAULT_THUMBNAIL_DIMENSIONS);
                }
            }

            mRequestedDiscardLevel = mDesiredDiscardLevel + 1;
            mIsRawImageValid = true;
#if LL_WINDOWS
            extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
            if (mRawDiscardLevel > 0 && mBoostLevel == LLGLTexture::BOOST_NONE &&
                firedodoIsNativeD3D12FullCutoverActive())
            {
                const LLImageDataSharedLock lock(mRawImage);
                const U64 key = getNativeCopyTextureResource();
                if (firedodoRememberD3D12FastCachePreview(key, mRawImage->getWidth(), mRawImage->getHeight(),
                        mRawImage->getComponents(), mRawImage->getData(), mRawImage->getDataSize()))
                {
                    firedodoTraceWorldTextureFetch(mID, "fastCachePreviewStored", mRawDiscardLevel,
                        mRawImage->getWidth(), key);
                }
            }
#endif
            addToCreateTexture();
        }
    }
    else
    {
        record(LLTextureFetch::sCacheHitRate, LLUnits::Ratio::fromValue(0));
    }
    return true;
}

void LLViewerFetchedTexture::setForSculpt()
{
    static const S32 MAX_INTERVAL = 8; //frames

    forceToSaveRawImage(0, F32_MAX);

    setBoostLevel(llmax((S32)getBoostLevel(),
        (S32)LLGLTexture::BOOST_SCULPTED));

    mForSculpt = true;
    if(isForSculptOnly() && hasGLTexture() && !getBoundRecently())
    {
        mWorldPickCoverage.beginUpload();
        destroyGLTexture(); //sculpt image does not need gl texture.
        mTextureState = ACTIVE;
    }
    setMaxVirtualSizeResetInterval(MAX_INTERVAL);
}

bool LLViewerFetchedTexture::isForSculptOnly() const
{
    return mForSculpt && !mNeedsGLTexture;
}

bool LLViewerFetchedTexture::isDeleted()
{
    return mTextureState == DELETED;
}


bool LLViewerFetchedTexture::isFullyLoaded() const
{
    // Unfortunately, the boolean "mFullyLoaded" is never updated correctly so we use that logic
    // to check if the texture is there and completely downloaded
    return (mFullWidth != 0) && (mFullHeight != 0) && !mIsFetching && !mHasFetcher;
}


// virtual
void LLViewerFetchedTexture::dump()
{
    // Threaded creation can be updating the image proxy until main-thread completion.
    if (mNeedsCreateTexture)
    {
        LL_INFOS() << "Dump deferred: create=1" << LL_ENDL;
        return;
    }
    LLViewerTexture::dump();

    LL_INFOS() << "Dump : " << mID
            << ", mIsMissingAsset = " << (S32)mIsMissingAsset
            << ", mFullWidth = " << (S32)mFullWidth
            << ", mFullHeight = " << (S32)mFullHeight
            << ", mOrigWidth = " << (S32)mOrigWidth
            << ", mOrigHeight = " << (S32)mOrigHeight
            << LL_ENDL;
    LL_INFOS() << "     : "
            << " mFullyLoaded = " << (S32)mFullyLoaded
            << ", mFetchState = " << (S32)mFetchState
            << ", mFetchPriority = " << (S32)mFetchPriority
            << ", mDownloadProgress = " << (F32)mDownloadProgress
            << LL_ENDL;
    const S32 currentDiscard = mGLTexturep.notNull() ? getDiscardLevel() : -1;
    LL_INFOS() << "     : "
            << " proxy=" << (currentDiscard >= 0 ? getWidth(currentDiscard) : 0)
            << 'x' << (currentDiscard >= 0 ? getHeight(currentDiscard) : 0)
            << " currentDiscard=" << currentDiscard
            << " fetchCurrentDiscard=" << (mGLTexturep.notNull() ? getCurrentDiscardLevelForFetching() : -1)
            << " desiredDiscard=" << (S32)mDesiredDiscardLevel
            << " requestedDiscard=" << mRequestedDiscardLevel
            << " minDiscard=" << mMinDiscardLevel
            << " saveRaw=" << needsToSaveRawImage()
            << " knownDraw=" << mKnownDrawWidth << 'x' << mKnownDrawHeight
            << " maxVirtualSize=" << mMaxVirtualSize
            << " lastHttp=" << mLastHttpGetStatus.toTerseString()
            << LL_ENDL;
    LL_INFOS() << "     : "
            << " mHasFetcher = " << (S32)mHasFetcher
            << ", mIsFetching = " << (S32)mIsFetching
            << ", mIsFetched = " << (S32)mIsFetched
            << ", mBoostLevel = " << (S32)mBoostLevel
            << LL_ENDL;
}

///////////////////////////////////////////////////////////////////////////////
// ONLY called from LLViewerFetchedTextureList
void LLViewerFetchedTexture::destroyTexture()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;

    if (mNeedsCreateTexture)//return if in the process of generating a new texture.
    {
        return;
    }

    //LL_DEBUGS("Avatar") << mID << LL_ENDL;
    mWorldPickCoverage.beginUpload();
    destroyGLTexture();
    if (getDiscardLevel() >= 0 && mGLTexturep.notNull())
    {
        mGLTexturep->forceToInvalidateGLTexture();
        mTextureState = DELETED;
    }
    mFullyLoaded = false;
}

void LLViewerFetchedTexture::addToCreateTexture(bool* nativeRawAccepted)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    bool force_update = false;
    if (getComponents() != mRawImage->getComponents())
    {
        // We've changed the number of components, so we need to move any
        // objects using this pool to a different pool.
        mComponents = mRawImage->getComponents();
        mGLTexturep->setComponents(mComponents);
        force_update = true;

        for (U32 j = 0; j < LLRender::NUM_TEXTURE_CHANNELS; ++j)
        {
            llassert(mNumFaces[j] <= mFaceList[j].size());

            for(U32 i = 0; i < mNumFaces[j]; i++)
            {
                mFaceList[j][i]->dirtyTexture();
            }
        }

        mSavedRawDiscardLevel = -1;
        mSavedRawImage = NULL;
    }

    if(isForSculptOnly())
    {
        //just update some variables, not to create a real GL texture.
        mWorldPickCoverage.beginUpload();
        createGLTexture(mRawDiscardLevel, mRawImage, 0, false);
        mNeedsCreateTexture = false;
        destroyRawImage();
    }
    else if(!force_update && getDiscardLevel() > -1 && getDiscardLevel() <= mRawDiscardLevel)
    {
        mNeedsCreateTexture = false;
        destroyRawImage(nativeRawAccepted);
    }
    else
    {
        scheduleCreateTexture();
    }
    return;
}

// ONLY called from LLViewerTextureList
bool LLViewerFetchedTexture::preCreateTexture(S32 usename/*= 0*/)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
#if LL_IMAGEGL_THREAD_CHECK
    mGLTexturep->checkActiveThread();
#endif

    if (!mNeedsCreateTexture)
    {
        destroyRawImage();
        return false;
    }
    mNeedsCreateTexture = false;

    if (mRawImage.isNull())
    {
        LL_ERRS() << "LLViewerTexture trying to create texture with no Raw Image" << LL_ENDL;
    }
    if (mRawImage->isBufferInvalid())
    {
        LL_WARNS() << "Can't create a texture: invalid image data" << LL_ENDL;
        destroyRawImage();
        return false;
    }
    //  LL_INFOS() << llformat("IMAGE Creating (%d) [%d x %d] Bytes: %d ",
    //                      mRawDiscardLevel,
    //                      mRawImage->getWidth(), mRawImage->getHeight(),mRawImage->getDataSize())
    //          << mID.getString() << LL_ENDL;

    // <FS:Techwolf Lupindo> texture comment metadata reader
    if (!mRawImage->mComment.empty())
    {
        std::string comment = mRawImage->mComment;
        mComment["comment"] = comment;
        std::size_t position = 0;
        std::size_t length = comment.length();
        while (position < length)
        {
            std::size_t equals_position = comment.find("=", position);
            if (equals_position != std::string::npos)
            {
                std::string type = comment.substr(position, equals_position - position);
                position = comment.find("&", position);
                if (position != std::string::npos)
                {
                    mComment[type] = comment.substr(equals_position + 1, position - (equals_position + 1));
                    position++;
                }
                else
                {
                    mComment[type] = comment.substr(equals_position + 1, length - (equals_position + 1));
                }
            }
            else
            {
                position = equals_position;
            }
        }
    }
    // </FS:Techwolf Lupindo>

    bool res = true;

    // store original size only for locally-sourced images
    if (mUrl.compare(0, 7, "file://") == 0)
    {
        mOrigWidth = mRawImage->getWidth();
        mOrigHeight = mRawImage->getHeight();

        // This is only safe because it's a local image and fetcher doesn't use raw data
        // from local images, but this might become unsafe in case of changes to fetcher
        if (mBoostLevel == BOOST_PREVIEW)
        {
            // A local file with a preview flag likely means mesh's texture upload
            // which should follow normal upload scaling rules
            mRawImage->biasedScaleToPowerOfTwo(LLViewerFetchedTexture::MAX_IMAGE_SIZE_DEFAULT);
        }
        else
        { // leave black border, do not scale image content
            mRawImage->expandToPowerOfTwo(MAX_IMAGE_SIZE, false);
        }

        mFullWidth = mRawImage->getWidth();
        mFullHeight = mRawImage->getHeight();
        setTexelsPerImage();
    }
    else
    {
        mOrigWidth = mFullWidth;
        mOrigHeight = mFullHeight;
    }

    bool size_okay = true;

    S32 discard_level = mRawDiscardLevel;
    if (mRawDiscardLevel < 0)
    {
        LL_DEBUGS() << "Negative raw discard level when creating image: " << mRawDiscardLevel << LL_ENDL;
        discard_level = 0;
    }

    U32 raw_width = mRawImage->getWidth() << discard_level;
    U32 raw_height = mRawImage->getHeight() << discard_level;

    if (raw_width > MAX_IMAGE_SIZE || raw_height > MAX_IMAGE_SIZE)
    {
        LL_INFOS() << "Width or height is greater than " << MAX_IMAGE_SIZE << ": (" << raw_width << "," << raw_height << ")" << LL_ENDL;
        size_okay = false;
    }

    if (!LLImageGL::checkSize(mRawImage->getWidth(), mRawImage->getHeight()))
    {
        // A non power-of-two image was uploaded (through a non standard client)
        LL_INFOS() << "Non power of two width or height: (" << mRawImage->getWidth() << "," << mRawImage->getHeight() << ")" << LL_ENDL;
        size_okay = false;
    }

    if (!size_okay)
    {
        // An inappropriately-sized image was uploaded (through a non standard client)
        // We treat these images as missing assets which causes them to
        // be renderd as 'missing image' and to stop requesting data
        LL_WARNS() << "!size_ok, setting as missing" << LL_ENDL;
        setIsMissingAsset();
        destroyRawImage();
        return false;
    }

    if (mGLTexturep->getHasExplicitFormat())
    {
        LLGLenum format = mGLTexturep->getPrimaryFormat();
        S8 components = mRawImage->getComponents();
        if ((format == GL_RGBA && components < 4)
            || (format == GL_RGB && components < 3))
        {
            LL_WARNS() << "Can't create a texture " << mID << ": invalid image format " << std::hex << format << " vs components " << (U32)components << LL_ENDL;
            // Was expecting specific format but raw texture has insufficient components for
            // such format, using such texture will result in crash or will display wrongly
            // if we change format. Texture might be corrupted server side, so just set as
            // missing and clear cashed texture (do not cause reload loop, will retry&recover
            // during new session)
            setIsMissingAsset();
            destroyRawImage();
            LLAppViewer::getTextureCache()->removeFromCache(mID);
            return false;
        }
    }

    return res;
}

bool LLViewerFetchedTexture::createTexture(S32 usename/*= 0*/)
{
    if (!mNeedsCreateTexture)
    {
        return false;
    }

    const auto pickRevision = mWorldPickCoverage.beginUpload();

    // Invalidate old CPU backing before ANY upload validation/admission. A
    // successful GL upload may have no native copy (explicit format/budget).
    using namespace firedodo_native;
    auto& nativeInbox = ViewerTextureInbox::instance();
    auto nativeUpload = nativeInbox.beginUpload(getNativeCopyTextureResource());
    TextureProducerEvent observed;
    observed.resource = getNativeCopyTextureResource();
    observed.epoch = nativeUpload.contextEpoch();
    observed.generation = nativeUpload.contextGeneration();
    observed.uploadStamp = nativeUpload.observedStamp();
    observed.route = on_main_thread() ? TextureProducerRoute::FetchedCreateMain : TextureProducerRoute::FetchedCreateWorker;
    TextureProducerScope producerObservation(mNativeProducerDiagnostic, observed);

    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    if (!firedodoIsNativeD3D12FullCutoverActive()
        && (!hasGLTexture() || getDiscardLevel() > mDesiredDiscardLevel)
        && mRawImage.notNull()
        && getUseMipMaps()
        && !mDontDiscard
        && !mForceToSaveRawImage
        && !mSaveRawImage
        && mBoostLevel < LLGLTexture::BOOST_HIGH
        && mFTType != FTT_LOCAL_FILE
        && mUrl.compare(0, 7, "file://") != 0
        && mRawDiscardLevel >= 0
        && mRawDiscardLevel < mDesiredDiscardLevel
        && mDesiredDiscardLevel <= MAX_DISCARD_LEVEL)
    {
        S32 scale_shift = mDesiredDiscardLevel - mRawDiscardLevel;
        U32 target_w = mRawImage->getWidth() >> scale_shift;
        U32 target_h = mRawImage->getHeight() >> scale_shift;
        if (target_w >= 4 && target_h >= 4
            && (target_w << scale_shift) == (U32)mRawImage->getWidth()
            && (target_h << scale_shift) == (U32)mRawImage->getHeight())
        {
            // The fetch worker and cache may still own the raw image at its original discard.
            auto scaled = mRawImage->scaled(target_w, target_h, LLImageRaw::ScaleAllocation::AllowFailure);
            if (scaled.notNull())
            {
                mRawImage = scaled;
                mRawDiscardLevel = mDesiredDiscardLevel;
            }
        }
    }

    extern bool firedodoNotifyWorldTextureRawCreated(
        U64 textureKey,
        U32 width,
        U32 height,
        const std::uint8_t* rawPixels,
        U32 srcComponents,
        bool isAlphaOnlyFormat,
        bool allowNewSlotAllocation) noexcept;
#if defined(LL_LLVIEWERTEXTURE_H)
    if (mRawImage.notNull()
        && !firedodoIsNativeD3D12FullCutoverActive()
        && mBoostLevel < LLGLTexture::BOOST_SUPER_HIGH
        && mBoostLevel != LLGLTexture::BOOST_AVATAR
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_SELF
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED_SELF
        && mBoostLevel != LLGLTexture::BOOST_UI
        && mBoostLevel != LLGLTexture::BOOST_ICON
        && mBoostLevel != LLGLTexture::BOOST_THUMBNAIL
        && mBoostLevel != LLGLTexture::BOOST_SCULPTED
        && mBoostLevel != LLGLTexture::BOOST_MAP
        && mBoostLevel != LLGLTexture::BOOST_MAP_VISIBLE
        && FiredodoRenderBridge::getExistingInstance()
        && FiredodoRenderBridge::getExistingInstance()->isD3D12SwapChainActive())
    {
        const U32 max_dim = (mMaxVirtualSize > 512.0f * 512.0f + 1.0f || mBoostLevel == LLGLTexture::BOOST_TERRAIN) ? 1024u : 512u;
        U32 target_w = mRawImage->getWidth();
        U32 target_h = mRawImage->getHeight();
        S32 extra_discard = 0;
        while ((target_w > max_dim || target_h > max_dim) && target_w >= 8 && target_h >= 8)
        {
            target_w >>= 1;
            target_h >>= 1;
            ++extra_discard;
        }
        if (extra_discard > 0)
        {
            auto scaled = mRawImage->scaled(target_w, target_h, LLImageRaw::ScaleAllocation::AllowFailure);
            if (scaled.notNull())
            {
                mRawImage = scaled;
            }
        }
    }
#endif
    const bool isSculptOrUiTex =
        (mBoostLevel == LLGLTexture::BOOST_UI) ||
        (mBoostLevel == LLGLTexture::BOOST_ICON) ||
        (mBoostLevel == LLGLTexture::BOOST_THUMBNAIL) ||
        (mBoostLevel == LLGLTexture::BOOST_PREVIEW) ||
        (mBoostLevel == LLGLTexture::BOOST_HUD) ||
        (mBoostLevel == LLGLTexture::BOOST_SCULPTED) ||
        (mBoostLevel == LLGLTexture::BOOST_MAP) ||
        (mBoostLevel == LLGLTexture::BOOST_MAP_VISIBLE) ||
        (getNumVolumes(LLRender::SCULPT_TEX) > 0);
    const bool skipRedundantNativeInboxCopy =
        firedodoIsNativeD3D12FullCutoverActive() &&
        !isSculptOrUiTex &&
        (getType() == LLViewerTexture::LOD_TEXTURE || getType() == LLViewerTexture::FETCHED_TEXTURE);

    // CPU-owned bytes after prescale, before GL. Observation adds no pixel owner.
    ViewerTextureInbox::Prepared nativeCopy;
    observed.admission = !nativeUpload ? TextureProducerAdmission::UploadUnavailable :
        mRawImage.isNull() ? TextureProducerAdmission::NoRaw :
        mGLTexturep->getHasExplicitFormat() ? TextureProducerAdmission::ExplicitFormat : TextureProducerAdmission::NotTried;
    if (nativeUpload && mRawImage.notNull() && !mGLTexturep->getHasExplicitFormat() && !skipRedundantNativeInboxCopy)
    {
        LLImageDataSharedLock lock(mRawImage);
        nativeCopy = nativeInbox.prepareRaw(getNativeCopyTextureResource(), mRawImage->getData(),
            static_cast<std::size_t>(mRawImage->getDataSize()),
            static_cast<U32>(mRawImage->getWidth()), static_cast<U32>(mRawImage->getHeight()),
            static_cast<unsigned>(mRawImage->getComponents()),
            mRawDiscardLevel >= 0 ? static_cast<unsigned>(mRawDiscardLevel) : 0u,
            ViewerTextureSource::GlUpload, nativeUpload.stamp(), observed.prepareReason);
        observed.admission = nativeCopy ? TextureProducerAdmission::Prepared : TextureProducerAdmission::PrepareRejected;
        observed.revision = nativeCopy.revision();
    }
    observed.stage = TextureProducerStage::Prepared;
    producerObservation.observe(observed);
    const bool createGlTexNow = !firedodoIsNativeD3D12FullCutoverActive() || isSculptOrUiTex;
    const LLPointer<LLImageRaw> uploadedRaw = mRawImage;
    // An implicit RGB upload can disable legacy alpha analysis for later revisions.
    // Native coverage uses the layout of this decoded revision.
    const bool capturePickCoverage = skipRedundantNativeInboxCopy && !createGlTexNow && usename == 0 &&
        uploadedRaw.notNull() && uploadedRaw->getComponents() == 4 &&
        mGLTexturep->getTarget() == LLTexUnit::TT_TEXTURE && !mGLTexturep->getHasExplicitFormat();
    if (firedodoIsNativeD3D12FullCutoverActive() && !isSculptOrUiTex)
    {
        recordD3D12PreCreateDiscard(this, getDiscardLevel());
    }
    bool res = mGLTexturep->createGLTexture(mRawDiscardLevel, uploadedRaw, usename, createGlTexNow, mBoostLevel);
    if (res && capturePickCoverage)
    {
        LLImageDataSharedLock lock(uploadedRaw);
        const S32 bytes = uploadedRaw->getDataSize();
        if (bytes > 0)
        {
            mWorldPickCoverage.publish(pickRevision, uploadedRaw->getData(), static_cast<std::size_t>(bytes),
                                      static_cast<unsigned>(uploadedRaw->getWidth()),
                                      static_cast<unsigned>(uploadedRaw->getHeight()));
        }
    }
    observed.stage = TextureProducerStage::GLResult;
    observed.glResult = res ? TextureProducerGlResult::Succeeded : TextureProducerGlResult::Failed;
    producerObservation.observe(observed);
    if (res && nativeCopy)
        observed.publication = nativeInbox.publish(std::move(nativeCopy)) ? TextureProducerPublication::Published : TextureProducerPublication::Rejected;
    observed.stage = TextureProducerStage::PublishResult;
    producerObservation.finish(observed);
    return res;
}

std::optional<bool> LLViewerFetchedTexture::sampleWorldPickCoverage(const LLVector2& uv) const
{
    if (!LLVertexBuffer::sLazyGLBufferMode || isMissingAsset()) return {};
    return mWorldPickCoverage.sample(uv.mV[0], uv.mV[1], [this]() {
        // The owner holds its exchange lock here, so a worker cannot begin
        // replacing the current source's metadata during this check.
        return mGLTexturep.notNull() && mGLTexturep->getTarget() == LLTexUnit::TT_TEXTURE &&
            !mGLTexturep->getHasExplicitFormat();
    });
}

// Firedodo native CPU reoffer begin: no callbacks, fetching or GL readback.
firedodo_native::TextureReofferResult LLViewerFetchedTexture::reofferNativeCopyTexture(
    std::uint64_t expectedEpoch, std::uint64_t maximumBytes)
{
    using namespace firedodo_native;
    TextureReofferResult result;
    auto& observed = result.sourceDiagnostics;
    const auto finish = [&](TextureReofferResult output, TextureSourceGate gate)
    {
        output.sourceDiagnostics = observed;
        output.sourceDiagnostics.gate = gate;
        return output;
    };
    if (!on_main_thread() || !expectedEpoch ||
        expectedEpoch == (std::numeric_limits<std::uint64_t>::max)() || !getNativeCopyTextureResource())
    {
        result.status = TextureReofferStatus::InvalidRequest;
        return finish(result, TextureSourceGate::InvalidRequest);
    }
    observed.sourceClass = getType() == LOD_TEXTURE ? TextureSourceClass::LOD : TextureSourceClass::Fetched;
    observed.fetchedType = static_cast<int>(getFTType());
    auto& inbox = ViewerTextureInbox::instance();
    const auto expectedGeneration = inbox.generation();
    observed.producer = mNativeProducerDiagnostic.snapshot(getNativeCopyTextureResource(), expectedEpoch, expectedGeneration);
    if (!inbox.enabled())
    {
        result.status = TextureReofferStatus::Disabled;
        return finish(result, TextureSourceGate::Disabled);
    }
    if (inbox.epoch() != expectedEpoch)
    {
        result.status = TextureReofferStatus::StaleEpoch;
        return finish(result, TextureSourceGate::StaleEpoch);
    }
    auto& registry = fetchedTextureCreateRegistry();
    if (registry.closing)
    {
        result.status = TextureReofferStatus::Disabled;
        return finish(result, TextureSourceGate::Closing);
    }
    // Raw pointers/validity are main-owned only after every busy guard.
    if (mCreatePending || mNeedsCreateTexture)
    {
        result.status = TextureReofferStatus::BusyProducer;
        return finish(result, TextureSourceGate::CreatePending);
    }
    for (const auto& job : registry.jobs)
    {
        if (job && job->image.get() == this)
        {
            result.status = TextureReofferStatus::BusyProducer;
            return finish(result, TextureSourceGate::WorkerOwned);
        }
    }
    if (mGLTexturep.isNull() || mGLTexturep->getHasExplicitFormat())
    {
        result.status = TextureReofferStatus::UnsupportedSource;
        return finish(result, mGLTexturep.isNull() ? TextureSourceGate::NoGlTexture : TextureSourceGate::ExplicitFormat);
    }
    if (!maximumBytes)
    {
        result.status = TextureReofferStatus::InboxBudget;
        return finish(result, TextureSourceGate::FrameBudget);
    }

    const auto limits = inbox.limits();
    observed.currentPointer = mRawImage.notNull();
    observed.currentValid = mIsRawImageValid;
    observed.savedPointer = mSavedRawImage.notNull();
    observed.currentRaw = !observed.currentPointer ? TextureCpuEligibility::Absent :
        !observed.currentValid ? TextureCpuEligibility::CurrentInvalid : TextureCpuEligibility::NotObserved;
    observed.savedRaw = observed.savedPointer ? TextureCpuEligibility::NotObserved : TextureCpuEligibility::Absent;
    const std::array<LLPointer<LLImageRaw>, 2> candidates = {
        mIsRawImageValid ? mRawImage : LLPointer<LLImageRaw>{}, mSavedRawImage};
    const std::array<int, 2> discards = {mRawDiscardLevel, mSavedRawDiscardLevel};
    TextureReofferResult frameLimited;
    bool hasFrameLimited = false;
    for (std::size_t index = 0; index < candidates.size(); ++index)
    {
        const auto& raw = candidates[index];
        auto& eligibility = index ? observed.savedRaw : observed.currentRaw;
        if (raw.isNull()) continue;
        if (index && raw.get() == candidates[0].get())
        {
            eligibility = TextureCpuEligibility::Duplicate;
            continue;
        }
        LLImageDataSharedLock lock(raw);
        result.source = index ? TextureReofferSource::SavedRaw : TextureReofferSource::CurrentRaw;
        result.rawDiscard = discards[index];
        result.width = static_cast<std::uint32_t>(raw->getWidth());
        result.height = static_cast<std::uint32_t>(raw->getHeight());
        result.components = static_cast<unsigned>(raw->getComponents());
        const auto pixels = static_cast<std::uint64_t>(result.width) * result.height;
        if (!raw->getData() || !result.width || !result.height ||
            result.width > limits.maxExtent || result.height > limits.maxExtent ||
            (result.components != 3 && result.components != 4) ||
            result.rawDiscard < 0 || result.rawDiscard > 31 ||
            static_cast<std::uint64_t>(raw->getDataSize()) != pixels * result.components ||
            pixels * 4 > limits.maxTextureBytes)
        {
            eligibility = classifyTextureCpuRaw(raw->getData() != nullptr, result.width, result.height,
                result.components, result.rawDiscard, static_cast<std::uint64_t>(raw->getDataSize()),
                limits.maxExtent, limits.maxTextureBytes);
            result.status = TextureReofferStatus::UnsupportedSource;
            continue;
        }
        eligibility = TextureCpuEligibility::Eligible;
        if (pixels * 4 > maximumBytes)
        {
            eligibility = TextureCpuEligibility::FrameByteLimit;
            result.status = TextureReofferStatus::InboxBudget;
            if (!hasFrameLimited) { frameLimited = result; hasFrameLimited = true; }
            continue;
        }
        auto prepared = inbox.prepareRaw(getNativeCopyTextureResource(), raw->getData(),
            static_cast<std::size_t>(raw->getDataSize()), result.width, result.height,
            result.components, static_cast<unsigned>(result.rawDiscard), ViewerTextureSource::CpuReoffer);
        if (!prepared)
        {
            result.status = !inbox.enabled() ? TextureReofferStatus::Disabled :
                inbox.epoch() != expectedEpoch ? TextureReofferStatus::StaleEpoch : TextureReofferStatus::InboxBudget;
            return finish(result, TextureSourceGate::PrepareRejected);
        }
        result.bytes = pixels * 4;
        result.copiedBytes = result.bytes;
        result.revision = prepared.revision();
        if (!inbox.enabled() || inbox.epoch() != expectedEpoch || inbox.generation() != expectedGeneration)
        {
            result.status = !inbox.enabled() ? TextureReofferStatus::Disabled : TextureReofferStatus::StaleEpoch;
            return finish(result, TextureSourceGate::StaleEpoch);
        }
        if (inbox.publish(std::move(prepared))) result.status = TextureReofferStatus::Offered;
        else result.status = !inbox.enabled() ? TextureReofferStatus::Disabled : TextureReofferStatus::StaleEpoch;
        return finish(result, result.status == TextureReofferStatus::Offered ? TextureSourceGate::Offered : TextureSourceGate::PublicationRejected);
    }
    if (hasFrameLimited) return finish(frameLimited, TextureSourceGate::FrameBudget);
    if (result.status == TextureReofferStatus::NeedCpuPayload)
        return finish(inbox.reofferRetained(getNativeCopyTextureResource(), expectedEpoch, expectedGeneration, maximumBytes), TextureSourceGate::RetainedFallback);
    return finish(result, TextureSourceGate::RawUnsupported);
}
// Firedodo native CPU reoffer end.

void LLViewerFetchedTexture::postCreateTexture()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if (!mNeedsCreateTexture)
    {
        return;
    }
#if LL_IMAGEGL_THREAD_CHECK
    mGLTexturep->checkActiveThread();
#endif

    setActive();

    // rebuild any volumes that are using this texture for sculpts in case their LoD has changed
    for (U32 i = 0; i < mNumVolumes[LLRender::SCULPT_TEX]; ++i)
    {
        LLVOVolume* volume = mVolumeList[LLRender::SCULPT_TEX][i];
        if (volume)
        {
            volume->mSculptChanged = true;
            gPipeline.markRebuild(volume->mDrawable);
        }
    }

    if (!needsToSaveRawImage())
    {
        mNeedsAux = false;
    }
    destroyRawImage(); // will save raw image if needed

    mNeedsCreateTexture = false;
}

void LLViewerFetchedTexture::initPendingTextureCreations()
{
    assert_main_thread();
    auto& registry = fetchedTextureCreateRegistry();
    for (const auto& job : registry.jobs) if (job) return;
    registry.closing = false;
}

void LLViewerFetchedTexture::finishPendingTextureCreations(bool shutting_down)
{
    assert_main_thread();
    auto& registry = fetchedTextureCreateRegistry();
    if (shutting_down) registry.closing = true;
    for (auto& pending : registry.jobs)
    {
        if (!pending) continue;
        if (registry.closing)
        {
            auto queued = FetchedTextureCreatePhase::Queued;
            pending->phase.compare_exchange_strong(queued, FetchedTextureCreatePhase::Cancelled,
                std::memory_order_acq_rel);
        }
        const auto phase = pending->phase.load(std::memory_order_acquire);
        if (phase == FetchedTextureCreatePhase::Queued || phase == FetchedTextureCreatePhase::Running)
            continue;
        // Null the intrusive owner on main before a worker can destroy its last
        // shared job wrapper. No final LLPointer release is delegated to a queue.
        LLPointer<LLViewerFetchedTexture> image = std::move(pending->image);
        auto failure = std::move(pending->failure);
        pending.reset();
        if (!image) continue;
#if LL_IMAGEGL_THREAD_CHECK
        image->mGLTexturep->mActiveThread = LLThread::currentID();
#endif
        try
        {
            image->mGLTexturep->finishThreadedTextureUpdate();
            if (phase == FetchedTextureCreatePhase::Finished && !registry.closing)
            {
                image->postCreateTexture();
            }
            else if (phase == FetchedTextureCreatePhase::Cancelled && !registry.closing)
            {
                // Expired/closed/rejected target: retry through the existing bounded
                // main-thread creation queue, not a second asynchronous callback.
                if (!image->mCreatePending)
                {
                    image->mCreatePending = true;
                    gTextureList.mCreateTextureList.push(image);
                }
            }
            else
            {
                image->mNeedsCreateTexture = false;
                image->destroyRawImage();
            }
        }
        catch (...)
        {
            failure = std::current_exception();
            image->mNeedsCreateTexture = false;
            image->destroyRawImage();
        }
        if (failure)
        {
            try { std::rethrow_exception(failure); }
            catch (const std::exception& error)
            {
                LL_WARNS("Texture") << "Threaded texture creation failed: " << error.what() << LL_ENDL;
            }
            catch (...) { LL_WARNS("Texture") << "Threaded texture creation failed." << LL_ENDL; }
        }
    }
}

void LLViewerFetchedTexture::scheduleCreateTexture()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    assert_main_thread();
    if (mNeedsCreateTexture) return;
    mNeedsCreateTexture = true;
    if (!preCreateTexture()) return;
    mNeedsCreateTexture = true;
    auto& registry = fetchedTextureCreateRegistry();
    if (registry.closing)
    {
        mNeedsCreateTexture = false;
        destroyRawImage();
        return;
    }
    auto mainq = LLImageGLThread::sEnabledTextures ? mMainQueue.lock() : nullptr;
    if (mainq)
    {
        for (auto& pending : registry.jobs)
        {
            if (pending) continue;
            auto job = std::make_shared<FetchedTextureCreateJob>();
            job->image = this; // Acquired, and ultimately released, on main.
            auto dispatch = std::make_shared<FetchedTextureDispatchGuard>(job);
#if LL_IMAGEGL_THREAD_CHECK
            job->debugBytes.assign(mRawImage->getData(), mRawImage->getData() + mRawImage->getDataSize());
#endif
            if (!mGLTexturep->beginThreadedTextureUpdate())
            {
                mNeedsCreateTexture = false;
                destroyRawImage();
                return;
            }
            pending = job;
            bool posted = false;
            std::exception_ptr post_failure;
            try
            {
                posted = LL::WorkQueue::postMaybe(mImageQueue, [job, dispatch]()
                {
                    auto queued = FetchedTextureCreatePhase::Queued;
                    if (!job->phase.compare_exchange_strong(queued, FetchedTextureCreatePhase::Running,
                        std::memory_order_acq_rel)) return;
                    try
                    {
                        auto* image = job->image.get();
#if LL_IMAGEGL_THREAD_CHECK
                        image->mGLTexturep->mActiveThread = LLThread::currentID();
                        llassert(job->debugBytes.size() == static_cast<std::size_t>(image->mRawImage->getDataSize()));
                        llassert(memcmp(image->mRawImage->getData(), job->debugBytes.data(), job->debugBytes.size()) == 0);
#endif
                        image->createTexture();
                        job->phase.store(FetchedTextureCreatePhase::Finished, std::memory_order_release);
                    }
                    catch (...)
                    {
                        job->failure = std::current_exception();
                        job->phase.store(FetchedTextureCreatePhase::Failed, std::memory_order_release);
                    }
                });
            }
            catch (...)
            {
                post_failure = std::current_exception();
            }
            if (!posted)
            {
                auto queued = FetchedTextureCreatePhase::Queued;
                if (job->phase.compare_exchange_strong(queued, FetchedTextureCreatePhase::Cancelled,
                    std::memory_order_acq_rel) || queued == FetchedTextureCreatePhase::Cancelled)
                    job->failure = std::move(post_failure);
                finishPendingTextureCreations();
            }
            return;
        }
    }
    // Threading disabled, absent origin, or full bounded job registry.
    if (!mCreatePending)
    {
        mCreatePending = true;
        gTextureList.mCreateTextureList.push(this);
    }
}

// Call with 0,0 to turn this feature off.
//virtual
void LLViewerFetchedTexture::setKnownDrawSize(S32 width, S32 height)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if(mKnownDrawWidth < width || mKnownDrawHeight < height)
    {
        mKnownDrawWidth = llmax(mKnownDrawWidth, width);
        mKnownDrawHeight = llmax(mKnownDrawHeight, height);

        mKnownDrawSizeChanged = true;
        mFullyLoaded = false;
    }
    addTextureStats((F32)(mKnownDrawWidth * mKnownDrawHeight));
}

void LLViewerFetchedTexture::setDebugText(const std::string& text)
{
    for (U32 i = 0; i < LLRender::NUM_TEXTURE_CHANNELS; ++i)
    {
        for (S32 fi = 0; fi < getNumFaces(i); ++fi)
        {
            LLFace* facep = (*(getFaceList(i)))[fi];

            if (facep)
            {
                LLDrawable* drawable = facep->getDrawable();
                if (drawable)
                {
                    drawable->getVObj()->setDebugText(text);
                }
            }
        }
    }
}

extern bool gCubeSnapshot;

//virtual
void LLViewerFetchedTexture::processTextureStats()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    llassert(!gCubeSnapshot);  // should only be called when the main camera is active
    llassert(!LLPipeline::sShadowRender);

    if(mFullyLoaded)
    {
        if(mDesiredDiscardLevel > mMinDesiredDiscardLevel)//need to load more
        {
            mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, mMinDesiredDiscardLevel);
            mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, (S32)mLoadedCallbackDesiredDiscardLevel);
            mFullyLoaded = false;
        }
        //setDebugText("fully loaded");
    }
    else
    {
        updateVirtualSize();

        static LLCachedControl<bool> textures_fullres(gSavedSettings,"TextureLoadFullRes", false);

        extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
        U32 max_tex_res = MAX_IMAGE_SIZE_DEFAULT;
        const bool d3d12_world_cap = (!firedodoIsNativeD3D12FullCutoverActive()
            && mBoostLevel < LLGLTexture::BOOST_HIGH
            && mBoostLevel != LLGLTexture::BOOST_AVATAR
            && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED
            && mBoostLevel != LLGLTexture::BOOST_AVATAR_SELF
            && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED_SELF
            && mBoostLevel != LLGLTexture::BOOST_UI
            && mBoostLevel != LLGLTexture::BOOST_ICON
            && mBoostLevel != LLGLTexture::BOOST_THUMBNAIL
            && mBoostLevel != LLGLTexture::BOOST_SCULPTED
            && mBoostLevel != LLGLTexture::BOOST_MAP
            && mBoostLevel != LLGLTexture::BOOST_MAP_VISIBLE
            && FiredodoRenderBridge::getExistingInstance()
            && FiredodoRenderBridge::getExistingInstance()->isD3D12SwapChainActive());
        if (mBoostLevel < LLGLTexture::BOOST_HIGH || d3d12_world_cap)
        {
            // restrict texture resolution to download based on RenderMaxTextureResolution
            static LLCachedControl<U32> max_texture_resolution(gSavedSettings, "RenderMaxTextureResolution", 2048);
            // sanity clamp debug setting to avoid settings hack shenanigans
            max_tex_res = (U32)llclamp((U32)max_texture_resolution, 512, MAX_IMAGE_SIZE_DEFAULT);
            if (d3d12_world_cap)
            {
                max_tex_res = llmin(max_tex_res, 512u);
            }
            mMaxVirtualSize = llmin(mMaxVirtualSize, (F32)(max_tex_res * max_tex_res));
        }

        if (textures_fullres)
        {
            mDesiredDiscardLevel = 0;
        }
        else if (mDontDiscard && (mBoostLevel == LLGLTexture::BOOST_ICON || mBoostLevel == LLGLTexture::BOOST_THUMBNAIL))
        {
            if (mFullWidth > MAX_IMAGE_SIZE_DEFAULT || mFullHeight > MAX_IMAGE_SIZE_DEFAULT)
            {
                mDesiredDiscardLevel = 1; // MAX_IMAGE_SIZE_DEFAULT = 2048 and max size ever is 4096
            }
            else
            {
                mDesiredDiscardLevel = 0;
            }
        }
        else if(!mFullWidth || !mFullHeight)
        {
            mDesiredDiscardLevel =  llmin(getMaxDiscardLevel(), (S32)mLoadedCallbackDesiredDiscardLevel);
        }
        else
        {
            if(!mKnownDrawWidth || !mKnownDrawHeight || (S32)mFullWidth <= mKnownDrawWidth || (S32)mFullHeight <= mKnownDrawHeight)
            {
                if (mFullWidth > max_tex_res || mFullHeight > max_tex_res)
                {
                    mDesiredDiscardLevel = 1;
                }
                else
                {
                    mDesiredDiscardLevel = 0;
                }
            }
            else if(mKnownDrawSizeChanged)//known draw size is set
            {
                mDesiredDiscardLevel = (S8)llmin(log((F32)mFullWidth / mKnownDrawWidth) / log_2,
                                                     log((F32)mFullHeight / mKnownDrawHeight) / log_2);
                mDesiredDiscardLevel =  llclamp(mDesiredDiscardLevel, (S8)0, (S8)getMaxDiscardLevel());
                mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, mMinDesiredDiscardLevel);
                mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, (S32)mLoadedCallbackDesiredDiscardLevel);
            }
            mKnownDrawSizeChanged = false;
            if (d3d12_world_cap && mFullWidth > 0 && mFullHeight > 0)
            {
                while (mDesiredDiscardLevel < getMaxDiscardLevel()
                       && ((mFullWidth >> mDesiredDiscardLevel) > 512 || (mFullHeight >> mDesiredDiscardLevel) > 512))
                {
                    ++mDesiredDiscardLevel;
                }
            }

            if(getDiscardLevel() >= 0 && (getDiscardLevel() <= mDesiredDiscardLevel))
            {
                mFullyLoaded = true;
            }
        }
    }

    if(mForceToSaveRawImage && mDesiredSavedRawDiscardLevel >= 0) //force to refetch the texture.
    {
        mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, (S8)mDesiredSavedRawDiscardLevel);
        if(getDiscardLevel() < 0 || getDiscardLevel() > mDesiredDiscardLevel)
        {
            mFullyLoaded = false;
        }
    }

    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    if (!firedodoIsNativeD3D12FullCutoverActive()
        && mBoostLevel < LLGLTexture::BOOST_HIGH
        && mBoostLevel != LLGLTexture::BOOST_AVATAR
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_SELF
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED_SELF
        && mBoostLevel != LLGLTexture::BOOST_UI
        && mBoostLevel != LLGLTexture::BOOST_ICON
        && mBoostLevel != LLGLTexture::BOOST_THUMBNAIL
        && mBoostLevel != LLGLTexture::BOOST_SCULPTED
        && mBoostLevel != LLGLTexture::BOOST_MAP
        && mBoostLevel != LLGLTexture::BOOST_MAP_VISIBLE
        && mFullWidth > 0 && mFullHeight > 0
        && firedodo_gpu::isBridgeD3D12SwapChainActive(FiredodoRenderBridge::getExistingInstance()))
    {
        while (mDesiredDiscardLevel < getMaxDiscardLevel()
               && ((mFullWidth >> mDesiredDiscardLevel) > 512 || (mFullHeight >> mDesiredDiscardLevel) > 512))
        {
            ++mDesiredDiscardLevel;
        }
        if (getDiscardLevel() >= 0 && getDiscardLevel() <= mDesiredDiscardLevel)
        {
            mFullyLoaded = true;
        }
    }
}

//============================================================================

void LLViewerFetchedTexture::updateVirtualSize()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    reorganizeFaceList();
    reorganizeVolumeList();
}

S32 LLViewerFetchedTexture::getCurrentDiscardLevelForFetching()
{
    S32 current_discard = getDiscardLevel();
    if(mForceToSaveRawImage)
    {
        if(mSavedRawDiscardLevel < 0 || current_discard < 0)
        {
            current_discard = -1;
        }
        else
        {
            current_discard = llmax(current_discard, mSavedRawDiscardLevel);
        }
    }

    return current_discard;
}

bool LLViewerFetchedTexture::isActiveFetching()
{
    static LLCachedControl<bool> monitor_enabled(gSavedSettings,"DebugShowTextureInfo");

    // <FS:Ansariel> OpenSim compatibility
    //return mFetchState > 7 && mFetchState < 10 && monitor_enabled; //in state of WAIT_HTTP_REQ or DECODE_IMAGE.
    return mFetchState > 8 && mFetchState < 11 && monitor_enabled; //in state of WAIT_HTTP_REQ or DECODE_IMAGE.
}

void LLViewerFetchedTexture::setBoostLevel(S32 level)
{
    const S32 old_boost = mBoostLevel;
    LLViewerTexture::setBoostLevel(level);
    if (this == sDefaultImagep.get() || mID == IMG_DEFAULT)
    {
        return;
    }

    if (level >= LLViewerTexture::BOOST_HIGH)
    {
        mDesiredDiscardLevel = 0;
    }
    if (mBoostLevel >= LLGLTexture::BOOST_HUD && mBoostLevel < LLGLTexture::BOOST_MAX_LEVEL)
    {
        if (mMinDiscardLevel > 0)
        {
            mMinDiscardLevel = 0;
        }
        mD3D12RejectedRawDiscard = -1;
        clearD3D12RawRejectState(this);
    }

    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    const bool wasHudOrUi =
        (old_boost == LLViewerTexture::BOOST_HUD) || (old_boost == LLViewerTexture::BOOST_UI);
    const bool isHudOrUi =
        (level == LLViewerTexture::BOOST_HUD) || (level == LLViewerTexture::BOOST_UI);
    if (!wasHudOrUi && isHudOrUi)
    {
        const bool wasDownscaledPreviewBoost =
            (old_boost == LLViewerTexture::BOOST_ICON) || (old_boost == LLViewerTexture::BOOST_THUMBNAIL);
        const bool alreadyFullResResident =
            !wasDownscaledPreviewBoost &&
            mGLTexturep.notNull() &&
            mGLTexturep->getHasGLTexture() &&
            getDiscardLevel() == 0;
        if (!alreadyFullResResident)
        {
            if (mGLTexturep.notNull() && (!mGLTexturep->getHasGLTexture() || wasDownscaledPreviewBoost))
            {
                mGLTexturep->forceToInvalidateGLTexture();
            }
            mFullyLoaded = false;
            if (firedodoIsNativeD3D12FullCutoverActive() &&
                (mGLTexturep.isNull() || !mGLTexturep->getHasGLTexture() || getDiscardLevel() != 0))
            {
                forceToSaveRawImage(0, 10.0f);
            }
            if (on_main_thread() && mInImageList && mGLTexturep.notNull() &&
                !gCubeSnapshot && !LLPipeline::sShadowRender)
            {
                gTextureList.forceImmediateUpdate(this);
            }
        }
    }
    else if (old_boost < LLViewerTexture::BOOST_HUD &&
        old_boost != level &&
        level != LLViewerTexture::BOOST_NONE &&
        level != LLViewerTexture::BOOST_SELECTED &&
        (!firedodoIsNativeD3D12FullCutoverActive() ||
         level >= LLViewerTexture::BOOST_HUD ||
         level == LLViewerTexture::BOOST_SCULPTED) &&
        mGLTexturep.notNull() &&
        !mGLTexturep->getHasGLTexture() &&
        getDiscardLevel() >= 0)
    {
        mGLTexturep->forceToInvalidateGLTexture();
        mFullyLoaded = false;
    }
}

bool LLViewerFetchedTexture::processFetchResults(S32& desired_discard, S32 current_discard, S32 fetch_discard, F32 decode_priority,
                                                bool* nativeRawAccepted)
{
    // We may have data ready regardless of whether or not we are finished (e.g. waiting on write)
    if (mRawImage.notNull())
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - has raw image");
        LLTexturePipelineTester* tester = (LLTexturePipelineTester*)LLMetricPerformanceTesterBasic::getTester(sTesterName);
        if (tester)
        {
            mIsFetched = true;
            tester->updateTextureLoadingStats(this, mRawImage, LLAppViewer::getTextureFetch()->isFromLocalCache(mID));
        }
        mRawDiscardLevel = fetch_discard;
        mRawIsThumbnail = false;
        if ((mRawImage->getDataSize() > 0 && mRawDiscardLevel >= 0) &&
            (current_discard < 0 || mRawDiscardLevel < current_discard))
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - data good");

            // This is going to conflict with Develop, just pick from develop
            // where it uses setDimensions instead of setTexelsPerImage
            mFullWidth = mRawImage->getWidth() << mRawDiscardLevel;
            mFullHeight = mRawImage->getHeight() << mRawDiscardLevel;
            setTexelsPerImage();

            if (mFullWidth > MAX_IMAGE_SIZE || mFullHeight > MAX_IMAGE_SIZE)
            {
                //discard all oversized textures.
                destroyRawImage();
                LL_WARNS() << "oversize, setting as missing" << LL_ENDL;
                setIsMissingAsset();
                mRawDiscardLevel = INVALID_DISCARD_LEVEL;
                mIsFetching = false;
                mLastPacketTimer.reset();
                return false;
            }

            firedodoTraceWorldTextureFetch(mID, "decodedRaw", mRawDiscardLevel, mRawImage->getWidth());
            mIsRawImageValid = true;

            extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
            if (mBoostLevel == LLGLTexture::BOOST_ICON && !firedodoIsNativeD3D12FullCutoverActive())
            {
                S32 expected_width = mKnownDrawWidth > 0 ? mKnownDrawWidth : DEFAULT_ICON_DIMENSIONS;
                S32 expected_height = mKnownDrawHeight > 0 ? mKnownDrawHeight : DEFAULT_ICON_DIMENSIONS;
                if (mRawImage && (mRawImage->getWidth() > expected_width || mRawImage->getHeight() > expected_height))
                {
                    // scale oversized icon, no need to give more work to gl
                    // since we got mRawImage from thread worker and image may be in use (ex: writing cache), make a copy
                    //
                    // BOOST_ICON gets scaling because profile icons can have a bunch of different formats, not just j2c
                    // Might need another pass to use discard for j2c and scaling for everything else.
                    LLPointer<LLImageRaw> scaled = mRawImage->scaled(expected_width, expected_height);
                    if (scaled.notNull())
                    {
                        mRawImage = scaled;
                    }
                }
            }

            if (mBoostLevel == LLGLTexture::BOOST_THUMBNAIL && !firedodoIsNativeD3D12FullCutoverActive())
            {
                S32 expected_width = mKnownDrawWidth > 0 ? mKnownDrawWidth : DEFAULT_THUMBNAIL_DIMENSIONS;
                S32 expected_height = mKnownDrawHeight > 0 ? mKnownDrawHeight : DEFAULT_THUMBNAIL_DIMENSIONS;
                if (mRawImage && (mRawImage->getWidth() > expected_width || mRawImage->getHeight() > expected_height))
                {
                    // scale oversized icon, no need to give more work to gl
                    // since we got mRawImage from thread worker and image may be in use (ex: writing cache), make a copy
                    //
                    // Todo: probably needs to be remade to use discard, all thumbnails are supposed to be j2c,
                    // so no need to scale, should be posible to use discard to scale image down.
                    LLPointer<LLImageRaw> scaled = mRawImage->scaled(expected_width, expected_height);
                    if (scaled.notNull())
                    {
                        mRawImage = scaled;
                    }
                }
            }

            addToCreateTexture(nativeRawAccepted);

            return true;
        }
        else
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - data not needed");
            // Data is ready but we don't need it
            // (received it already while fetcher was writing to disk)
            destroyRawImage();
            return false; // done
        }
    }

    if (!mIsFetching)
    {
        if ((decode_priority > 0)
            && (mRawDiscardLevel < 0 || mRawDiscardLevel == INVALID_DISCARD_LEVEL)
            && mFetchState > 1) // 1 - initial, make sure fetcher did at least something
        {
            // We finished but received no data
            if (getDiscardLevel() < 0)
            {
                if (getFTType() != FTT_MAP_TILE)
                {
                    LL_WARNS() << mID
                        << " Fetch failure, setting as missing, decode_priority " << decode_priority
                        << " mRawDiscardLevel " << mRawDiscardLevel
                        << " current_discard " << current_discard
                        << " stats " << mLastHttpGetStatus.toHex()
                        << " worker state " << mFetchState
                        << LL_ENDL;
                }
                setIsMissingAsset();
                desired_discard = -1;
            }
            else
            {
                //LL_WARNS() << mID << ": Setting min discard to " << current_discard << LL_ENDL;
                if (current_discard >= 0)
                {
                    mMinDiscardLevel = current_discard;
                    //desired_discard = current_discard;
                }
                else
                {
                    S32 dis_level = getDiscardLevel();
                    mMinDiscardLevel = dis_level;
                    //desired_discard = dis_level;
                }
            }
            destroyRawImage();
        }
        else if (mRawImage.notNull())
        {
            // We have data, but our fetch failed to return raw data
            // *TODO: FIgure out why this is happening and fix it
            // Potentially can happen when TEX_LIST_SCALE and TEX_LIST_STANDARD
            // get requested for the same texture id at the same time
            // (two textures, one fetcher)
            destroyRawImage();
        }
    }

    return true;
}

#if LL_WINDOWS
extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
extern bool firedodoRequireLegacyEmissiveDiffuseRgb(U64 textureKey) noexcept;

namespace
{
void noteLegacyEmissiveDiffuseTexture(LLViewerFetchedTexture& texture, bool scheduleRawRefresh)
{
    const U64 key = texture.getNativeCopyTextureResource();
    if (!key || texture.getFTType() != FTT_DEFAULT || !texture.getUrl().empty() || texture.getID().isNull() ||
        texture.getNumVolumes(LLRender::SCULPT_TEX) > 0 || !firedodoRequireLegacyEmissiveDiffuseRgb(key))
    {
        return;
    }

    const S32 currentDiscard = texture.getDiscardLevel();
    if (!scheduleRawRefresh || currentDiscard < 0 || texture.isMissingAsset()) return;

    const S32 desiredDiscard = texture.getDesiredDiscardLevel();
    const S32 discard = desiredDiscard >= 0 ? std::min(currentDiscard, desiredDiscard) : currentDiscard;
    const S32 savedDiscard = texture.getSavedRawImageLevel();
    if (!texture.hasCallbacks() && savedDiscard >= 0 && savedDiscard <= discard)
    {
        // An adequate saved image would otherwise suppress the new raw offer.
        texture.forceToRefetchTexture(discard, 2.f);
    }
    else
    {
        texture.forceToSaveRawImage(discard, 2.f);
    }
}

void noteLegacyEmissiveDiffuseFaces(LLViewerFetchedTexture& texture)
{
    if (!on_main_thread() || !firedodoIsNativeD3D12FullCutoverActive()) return;
    const auto& faces = *texture.getFaceList(LLRender::DIFFUSE_MAP);
    const auto count = std::min(faces.size(), static_cast<std::size_t>(texture.getNumFaces(LLRender::DIFFUSE_MAP)));
    for (std::size_t index = 0; index < count; ++index)
    {
        const LLFace* face = faces[index];
        const LLViewerObject* object = face ? face->getViewerObject() : nullptr;
        if (!object || object->isDead() || object->isHUDAttachment()) continue;
        const S32 te = face->getTEOffset();
        if (te < 0 || te >= object->getNumTEs()) continue;
        const LLTextureEntry* entry = face->getTextureEntry();
        const LLMaterial* material = entry ? entry->getMaterialParams().get() : nullptr;
        if (material && material->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
            entry->getID() == texture.getID() && object->getRenderMaterialID(static_cast<U8>(te)).isNull() &&
            !entry->getGLTFMaterial() && !entry->getGLTFRenderMaterial())
        {
            noteLegacyEmissiveDiffuseTexture(texture, false);
            return;
        }
    }
}
}

void firedodoNoteLegacyEmissiveDiffuseTexture(LLViewerTexture* texture)
{
    if (texture && on_main_thread() && firedodoIsNativeD3D12FullCutoverActive() &&
        (texture->getType() == LLViewerTexture::FETCHED_TEXTURE || texture->getType() == LLViewerTexture::LOD_TEXTURE))
    {
        noteLegacyEmissiveDiffuseTexture(static_cast<LLViewerFetchedTexture&>(*texture), true);
    }
}
#endif

bool LLViewerFetchedTexture::updateFetch()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    static LLCachedControl<bool> textures_decode_disabled(gSavedSettings, "TextureDecodeDisabled", false);

    if (textures_decode_disabled) // don't fetch the surface textures in wireframe mode
    {
        return false;
    }

    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    const bool observeD3D12Fetch = sD3D12TextureFetchProgressEnabled;

    mFetchState = 0;
    mFetchPriority = 0;
    mFetchDeltaTime = 999999.f;
    mRequestDeltaTime = 999999.f;

#ifndef LL_RELEASE_FOR_DOWNLOAD
    if (mID == LLAppViewer::getTextureFetch()->mDebugID)
    {
        LLAppViewer::getTextureFetch()->mDebugCount++; // for setting breakpoints
    }
#endif

    if (mNeedsCreateTexture)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - needs create");
        // We may be fetching still (e.g. waiting on write)
        // but don't check until we've processed the raw data we have
        return false;
    }
    if (mIsMissingAsset)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - missing asset");
        llassert(!mHasFetcher);
        return false; // skip
    }
    if (!mLoadedCallbackList.empty() && mRawImage.notNull())
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - callback pending");
        return false; // process any raw image data in callbacks before replacing
    }
    if (mInFastCacheList)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - in fast cache");
        return false;
    }
    if (mGLTexturep.isNull())
    { // fix for crash inside getCurrentDiscardLevelForFetching (shouldn't happen but appears to be happening)
        llassert(false);
        return false;
    }

#if LL_WINDOWS
    // Classify already-linked faces before the first compressed cache lookup can claim the asset.
    if (getDiscardLevel() < 0) noteLegacyEmissiveDiffuseFaces(*this);
#endif
    S32 current_discard = getCurrentDiscardLevelForFetching();
    S32 desired_discard = getDesiredDiscardLevel();
    F32 decode_priority = mMaxVirtualSize;
    S32 mipRestoreDiscard = -1;
    S32 warmResidentDiscard = -1;
    std::uint32_t warmResidentLoadedW = 0u;
    // <FS:Ansariel> Replace frequently called gSavedSettings
    //const U32 override_tex_discard_level = gSavedSettings.getU32("TextureDiscardLevel");
    static LLCachedControl<U32> sTextureDiscardLevel(gSavedSettings, "TextureDiscardLevel");
    // </FS:Ansariel>
#if LL_WINDOWS
    const bool allowHudBcnCache =
        (mBoostLevel == LLGLTexture::BOOST_HUD) &&
        !mSaveRawImage &&
        mSavedRawImage.isNull() &&
        mLoadedCallbackList.empty() &&
        !mNeedsAux;
    const bool eligibleD3D12WorldBcnCache =
        mFTType == FTT_DEFAULT && mUrl.empty() && mID.notNull() &&
        (!needsToSaveRawImage() || allowHudBcnCache) &&
        mLoadedCallbackList.empty() && !mNeedsAux &&
        !mForSculpt && getNumVolumes(LLRender::SCULPT_TEX) == 0 &&
        mBoostLevel != LLGLTexture::BOOST_UI &&
        mBoostLevel != LLGLTexture::BOOST_ICON &&
        mBoostLevel != LLGLTexture::BOOST_THUMBNAIL &&
        mBoostLevel != LLGLTexture::BOOST_PREVIEW &&
        mBoostLevel != LLGLTexture::BOOST_SCULPTED &&
        mBoostLevel != LLGLTexture::BOOST_MAP &&
        mBoostLevel != LLGLTexture::BOOST_MAP_VISIBLE &&
        mBoostLevel != LLGLTexture::BOOST_AVATAR &&
        mBoostLevel != LLGLTexture::BOOST_AVATAR_SELF &&
        mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED &&
        mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED_SELF &&
        mID != IMG_INVISIBLE &&
        mID != IMG_DEFAULT &&
        mID != IMG_DEFAULT_AVATAR &&
        mID != IMG_WHITE &&
        firedodoIsNativeD3D12FullCutoverActive();
    if (eligibleD3D12WorldBcnCache)
    {
        const std::uintptr_t texKey = static_cast<std::uintptr_t>(getNativeCopyTextureResource());
        std::uint32_t warmFw = 0u, warmFh = 0u, warmLw = 0u, warmLh = 0u;
        std::uint8_t warmComponents = 0u;
        bool warmIsAlphaMask = false;
        const bool warmQueryOk = (texKey != 0u) &&
            firedodoQueryD3D12DiskBcnWarmCommitInfo(
                mID.mData, texKey, &warmFw, &warmFh, &warmLw, &warmLh, &warmComponents, &warmIsAlphaMask);
        if (warmQueryOk)
        {
            const std::uint8_t resolvedWarmComponents =
                (warmComponents == 3u || warmComponents == 4u)
                    ? warmComponents
                    : (warmIsAlphaMask ? 4u : 0u);
            bool componentsChanged = false;
            const bool allowWarmComponentsUpdate =
                (getComponents() == 0) ||
                (getDiscardLevel() < 0 && getComponents() == 3 && resolvedWarmComponents == 4u);
            if ((resolvedWarmComponents == 3u || resolvedWarmComponents == 4u) &&
                allowWarmComponentsUpdate &&
                getComponents() != static_cast<S8>(resolvedWarmComponents))
            {
                mComponents = static_cast<S8>(resolvedWarmComponents);
                if (mGLTexturep.notNull())
                {
                    mGLTexturep->setComponents(mComponents);
                }
                componentsChanged = true;
            }
            bool alphaMaskChanged = false;
            if (mGLTexturep.notNull())
            {
                const bool wantAlphaMask =
                    warmIsAlphaMask && (resolvedWarmComponents == 4u || getComponents() == 4);
                const bool prevAlphaMask = mGLTexturep->getIsAlphaMask();
                if (prevAlphaMask != wantAlphaMask)
                {
                    FiredodoImageGLAlphaMaskAccess::syncWarmBcnAlphaMask(mGLTexturep.get(), wantAlphaMask);
                    alphaMaskChanged = (mGLTexturep->getIsAlphaMask() != prevAlphaMask);
                }
            }
            if (componentsChanged || alphaMaskChanged)
            {
                for (U32 j = 0; j < LLRender::NUM_TEXTURE_CHANNELS; ++j)
                {
                    llassert(mNumFaces[j] <= mFaceList[j].size());
                    for (U32 i = 0; i < mNumFaces[j] && i < mFaceList[j].size(); ++i)
                    {
                        LLFace* facep = mFaceList[j][i];
                        if (facep && facep->getDrawable() != nullptr && !facep->getDrawable()->isDead())
                        {
                            facep->dirtyTexture();
                            if (LLViewerObject* vobj = facep->getViewerObject(); vobj && !vobj->isDead())
                            {
                                vobj->dirtyMesh();
                            }
                        }
                    }
                }
                for (U32 j = 0; j < LLRender::NUM_VOLUME_TEXTURE_CHANNELS; ++j)
                {
                    llassert(mNumVolumes[j] <= mVolumeList[j].size());
                    for (U32 i = 0; i < mNumVolumes[j] && i < mVolumeList[j].size(); ++i)
                    {
                        if (LLVOVolume* volp = mVolumeList[j][i]; volp && !volp->isDead())
                        {
                            volp->dirtyMesh();
                        }
                    }
                }
            }
            warmResidentLoadedW = warmLw;
            if (warmFw > 0u && warmFh > 0u &&
                (mFullWidth == 0 || mFullHeight == 0) &&
                warmFw >= warmLw && warmFh >= warmLh &&
                warmFw <= static_cast<std::uint32_t>(MAX_IMAGE_SIZE) &&
                warmFh <= static_cast<std::uint32_t>(MAX_IMAGE_SIZE))
            {
                mFullWidth = static_cast<S32>(warmFw);
                mFullHeight = static_cast<S32>(warmFh);
                setTexelsPerImage();
                if (mOrigWidth == 0 || mOrigHeight == 0)
                {
                    mOrigWidth = mFullWidth;
                    mOrigHeight = mFullHeight;
                }
                if (decode_priority > 0.f && !gCubeSnapshot && !LLPipeline::sShadowRender)
                {
                    processTextureStats();
                    desired_discard = getDesiredDiscardLevel();
                    decode_priority = mMaxVirtualSize;
                }
            }
        }
        if (texKey == 0u || !warmQueryOk || warmLw <= 64u || warmLh == 0u)
        {
            warmResidentDiscard = -1;
        }
        else
        {
            const std::uint32_t maxD3D12Dim = static_cast<std::uint32_t>(MAX_IMAGE_SIZE_DEFAULT);
            const std::uint32_t effFw = (mFullWidth > 0)
                ? static_cast<std::uint32_t>(mFullWidth)
                : (warmFw > 0u ? warmFw : maxD3D12Dim);
            const std::uint32_t effFh = (mFullHeight > 0)
                ? static_cast<std::uint32_t>(mFullHeight)
                : (warmFh > 0u ? warmFh : maxD3D12Dim);
            const std::uint32_t capFw = std::min(effFw, maxD3D12Dim);
            const std::uint32_t capFh = std::min(effFh, maxD3D12Dim);
            if (warmLw >= capFw && warmLh >= capFh)
            {
                warmResidentDiscard = (effFw > maxD3D12Dim || effFh > maxD3D12Dim) ? 1 : 0;
            }
            else
            {
                S32 d = 0;
                while (d < MAX_DISCARD_LEVEL &&
                       ((std::max<std::uint32_t>(1u, effFw >> static_cast<std::uint32_t>(d)) > warmLw) ||
                        (std::max<std::uint32_t>(1u, effFh >> static_cast<std::uint32_t>(d)) > warmLh)))
                {
                    ++d;
                }
                warmResidentDiscard = d;
            }
            if (current_discard < 0 || warmResidentDiscard < current_discard)
            {
                current_discard = warmResidentDiscard;
            }
            if (allowHudBcnCache && warmResidentDiscard >= 0 && warmResidentDiscard <= desired_discard)
            {
                if (mForceToSaveRawImage)
                {
                    mForceToSaveRawImage = false;
                    mDesiredSavedRawDiscardLevel = -1;
                    mKeptSavedRawImageTime = 0.0f;
                }
                if (warmResidentDiscard == 0)
                {
                    mFullyLoaded = true;
                }
            }
        }
    }
    extern S32 firedodoWorldTextureMipRestoreDiscard(U64 key, U32 width, U32 height,
        S32 desiredDiscard, S32 maxDiscard, bool mayStart) noexcept;
    extern void firedodoCancelWorldTextureMipRestore(U64 key) noexcept;
    const U64 mipRestoreKey = getNativeCopyTextureResource();
    if (mFTType == FTT_DEFAULT && mID.notNull() && mUrl.empty() && mFullWidth > 0 && mFullHeight > 0 &&
        decode_priority > 0.f && current_discard >= 0 && !mForSculpt && !needsToSaveRawImage() &&
        mLoadedCallbackList.empty() && (mBoostLevel == LLGLTexture::BOOST_NONE || mBoostLevel == LLGLTexture::BOOST_SELECTED) &&
        sTextureDiscardLevel() == 0u)
    {
        mipRestoreDiscard = firedodoWorldTextureMipRestoreDiscard(mipRestoreKey,
            static_cast<U32>(mFullWidth), static_cast<U32>(mFullHeight), desired_discard, getMaxDiscardLevel(),
            !mIsFetching && current_discard <= desired_discard);
        if (mipRestoreDiscard >= 0)
        {
            // Reacquire the same quality from the normal fetch/cache path without retaining a saved raw image.
            current_discard = -1;
            desired_discard = mipRestoreDiscard;
        }
    }
#endif

    if (mIsFetching)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - is fetching");
        // Sets mRawDiscardLevel, mRawImage, mAuxRawImage
        S32 fetch_discard = current_discard;

        if (mRawImage.notNull()) sRawCount--;
        if (mAuxRawImage.notNull()) sAuxCount--;
        // keep in mind that fetcher still might need raw image, don't modify original
        bool completedWithResult = false;
        bool finished = LLAppViewer::getTextureFetch()->getRequestFinished(getID(), fetch_discard, mFetchState, mRawImage, mAuxRawImage,
            mLastHttpGetStatus, completedWithResult);
        if (mRawImage.notNull()) sRawCount++;
        if (mAuxRawImage.notNull())
        {
            mHasAux = true;
            sAuxCount++;
        }
        if (finished)
        {
#if LL_WINDOWS
            firedodoWorldTextureMipRestoreFetchState(mipRestoreKey, false);
#endif
            if (mRawImage.isNull())
                firedodoTraceWorldTextureFetch(mID, "finishedNoRaw", mRequestedDiscardLevel, mFetchState);
            mIsFetching = false;
            mLastFetchState = -1;
            mLastPacketTimer.reset();
        }
        else
        {
            mFetchState = LLAppViewer::getTextureFetch()->getFetchState(mID, mDownloadProgress, mRequestedDownloadPriority,
                mFetchPriority, mFetchDeltaTime, mRequestDeltaTime, mCanUseHTTP);
        }

        if (observeD3D12Fetch)
        {
            auto& progress = sD3D12TextureFetchProgress;
            progress.finishedTotal += finished;
            if (mFetchState >= 0 && static_cast<std::size_t>(mFetchState) < progress.pollStateTotals.size())
                ++progress.pollStateTotals[mFetchState];
            else
                ++progress.pollOtherStateTotal;
        }

        const bool finishingForcedRawRecovery = finished && current_discard < 0 &&
            mForceToSaveRawImage && getDiscardLevel() >= 0 && !mSaveRawImage && mLoadedCallbackList.empty();
#if LL_WINDOWS
        if (mipRestoreDiscard >= 0 && finished && completedWithResult && mRawImage.isNull() &&
            mLastHttpGetStatus.getType() == HTTP_FORBIDDEN)
        {
            firedodoCancelWorldTextureMipRestore(mipRestoreKey);
            mipRestoreDiscard = -1;
            current_discard = getCurrentDiscardLevelForFetching();
            desired_discard = getDesiredDiscardLevel();
        }
#endif
        if (finishingForcedRawRecovery && completedWithResult && mRawImage.isNull() && mFTType == FTT_DEFAULT && mUrl.empty() &&
            mLastHttpGetStatus.getType() == HTTP_FORBIDDEN && firedodoIsNativeD3D12FullCutoverActive())
        {
            mD3D12RejectedRawDiscard = mRequestedDiscardLevel;
        }
        bool nativeRawAccepted = false;
        const bool delivered = finished && completedWithResult && mRawImage.notNull() &&
            !finishingForcedRawRecovery && mipRestoreDiscard < 0;
        const bool processed = processFetchResults(desired_discard, current_discard, fetch_discard, decode_priority,
                                (finishingForcedRawRecovery || mipRestoreDiscard >= 0) ? &nativeRawAccepted : nullptr);
        if (delivered && mHasFetcher && !mIsFetching && (mNeedsCreateTexture || !processed) &&
            !needsToSaveRawImage() && mLoadedCallbackList.empty() && firedodoIsNativeD3D12FullCutoverActive())
        {
            // The picture is here, so the request only keeps others out of the window. The other list can share it.
            const ETexListType otherList = getTextureListType() == TEX_LIST_STANDARD ? TEX_LIST_SCALE : TEX_LIST_STANDARD;
            const LLViewerFetchedTexture* other = gTextureList.findImage(mID, otherList);
            if (!other || !other->hasFetcher())
            {
                LLAppViewer::getTextureFetch()->deleteRequest(getID(), true);
                mHasFetcher = false;
            }
        }
        if (!processed)
        {
            return false;
        }

        if (mipRestoreDiscard >= 0 && finished)
        {
            // A completed restore offer can leave an encode in flight or a retry cooldown.
            // Re-evaluate the renderer's request on the next update.
            mipRestoreDiscard = -1;
            current_discard = getCurrentDiscardLevelForFetching();
            desired_discard = getDesiredDiscardLevel();
        }
        else if (nativeRawAccepted && !mForceToSaveRawImage && fetch_discard >= 0)
        {
            // A finished worker still holds the same raw image. Use the updated
            // discard only when that delivery already satisfied the request.
            const S32 requiredDiscard = llmin(desired_discard, getMaxDiscardLevel());
            const S32 refreshedDiscard = getCurrentDiscardLevelForFetching();
            if (fetch_discard <= requiredDiscard && refreshedDiscard >= 0 && refreshedDiscard <= requiredDiscard)
            {
                current_discard = refreshedDiscard;
            }
        }

        if (mIsFetching)
        {
            static const F32 MAX_HOLD_TIME = 5.0f; //seconds to wait before canceling fecthing if decode_priority is 0.f.
            if (decode_priority > 0.0f || mStopFetchingTimer.getElapsedTimeF32() > MAX_HOLD_TIME)
            {
                mStopFetchingTimer.reset();
                LLAppViewer::getTextureFetch()->updateRequestPriority(mID, decode_priority);
            }
        }
    }

    if (warmResidentDiscard >= 0 && mipRestoreDiscard < 0 &&
        (current_discard < 0 || warmResidentDiscard < current_discard))
    {
        current_discard = warmResidentDiscard;
    }

    desired_discard = llmin(desired_discard, getMaxDiscardLevel());

#if LL_WINDOWS
    const bool wantedAlphaOrMask =
        firedodoIsNativeD3D12FullCutoverActive() && isWantedByVisibleAlphaOrMask(this);
    if (wantedAlphaOrMask && mD3D12RejectedRawDiscard >= 0 && current_discard < 0)
    {
        mD3D12RejectedRawDiscard = -1;
        clearD3D12RawRejectState(this);
    }
#else
    const bool wantedAlphaOrMask = false;
#endif

    bool make_request = true;
    if (decode_priority <= 0)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - priority <= 0");
        make_request = false;
    }
    else if (mipRestoreDiscard < 0 && mDesiredDiscardLevel > getMaxDiscardLevel())
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - desired > max");
        make_request = false;
    }
    else  if (mNeedsCreateTexture || mIsMissingAsset)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - create or missing");
        make_request = false;
    }
    else if (!mIsFetching && current_discard < 0 && getDiscardLevel() >= 0 && mForceToSaveRawImage &&
             !wantedAlphaOrMask &&
             !(mBoostLevel >= LLGLTexture::BOOST_HUD && mBoostLevel < LLGLTexture::BOOST_MAX_LEVEL) &&
             mD3D12RejectedRawDiscard >= 0 && desired_discard == mD3D12RejectedRawDiscard &&
             !mSaveRawImage && mLoadedCallbackList.empty() && firedodoIsNativeD3D12FullCutoverActive())
    {
        // A forbidden raw recovery is terminal for this request. Keep the
        // displayed image and let the completed worker retire normally.
        make_request = false;
    }
    else if (firedodoIsNativeD3D12FullCutoverActive() &&
             !mIsFetching &&
             !(mBoostLevel >= LLGLTexture::BOOST_HUD && mBoostLevel < LLGLTexture::BOOST_MAX_LEVEL) &&
             !isCloudParticleTextureUrl(mUrl, mFTType) &&
             isD3D12RawRejectBackoffActive(this))
    {
        make_request = false;
    }
    else if (current_discard >= 0 && current_discard <= mMinDiscardLevel)
    {
        if (mBoostLevel >= LLGLTexture::BOOST_HUD &&
            mBoostLevel < LLGLTexture::BOOST_MAX_LEVEL &&
            mMinDiscardLevel > 0 &&
            current_discard > desired_discard &&
            (mFetchDeltaTime > 4.0f || (!mIsFetching && mLastPacketTimer.getElapsedTimeF32() > 4.0f)))
        {
            mMinDiscardLevel = 0;
            mD3D12RejectedRawDiscard = -1;
            mLastPacketTimer.reset();
        }
        else
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - current < min");
            make_request = false;
        }
    }

    if (make_request)
    {
        if (mIsFetching)
        {
            // already requested a higher resolution mip
            if (mRequestedDiscardLevel <= desired_discard)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - requested < desired");
                make_request = false;
            }
        }
        else
        {
            // already at a higher resolution mip, don't discard
            if (current_discard >= 0 && current_discard <= desired_discard)
            {
                LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - current <= desired");
                make_request = false;
            }
        }
    }

#if LL_WINDOWS
    extern bool firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(
        const U8 assetUuidBytes[16],
        U64 textureKey,
        class LLViewerFetchedTexture* ownerTex,
        S32 requestedGoalDim,
        bool wantBc5Normal);
    extern bool firedodoShouldHoldD3D12WorldBcnCacheFetch(
        U64 textureKey,
        S32 desiredDiscard,
        S32 fullWidth,
        S32 fullHeight);
    if (make_request && mipRestoreDiscard < 0 && eligibleD3D12WorldBcnCache)
    {
        const U64 bcnTexKey = getNativeCopyTextureResource();
        if (bcnTexKey != 0u)
        {
            bool bcnHoldFetch = false;
            const S32 fullW = static_cast<S32>(mFullWidth);
            const S32 fullH = static_cast<S32>(mFullHeight);
            if (desired_discard >= 0 && desired_discard < 32)
            {
                S32 requestedGoalDim = 64;
                if (fullW > 0 && fullH > 0)
                {
                    requestedGoalDim = llmax(64, llmax(fullW, fullH) >> desired_discard);
                }
                else if (mDontDiscard || !mUseMipMaps || mBoostLevel >= LLGLTexture::BOOST_HIGH)
                {
                    requestedGoalDim = MAX_IMAGE_SIZE_DEFAULT;
                }
                else
                {
                    requestedGoalDim = llclamp(
                        static_cast<S32>(ceilf(sqrtf(llmax(mMaxVirtualSize, 64.f * 64.f)))),
                        64,
                        static_cast<S32>(MAX_IMAGE_SIZE_DEFAULT));
                }
                const bool wantBc5Normal =
                    (firedodoClassifyWorldBc5FaceUse(*this) == firedodo_d3d12_bc5::RawRole::NormalOnly);
                if (firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(
                        mID.mData, bcnTexKey, this, requestedGoalDim, wantBc5Normal))
                {
                    bcnHoldFetch = true;
                }
            }
            if (bcnHoldFetch ||
                firedodoShouldHoldD3D12WorldBcnCacheFetch(bcnTexKey, desired_discard, fullW, fullH))
            {
                make_request = false;
                firedodoTraceWorldTextureFetch(mID, "bcnDiskCacheHold", desired_discard, llmax(fullW, fullH));
            }
        }
    }

    // Keep the submitted mip while LOCAL headroom is tight. Existing workers still poll above.
    if (make_request && sD3D12WorldMipPressureHold && mipRestoreDiscard < 0 &&
        mFTType == FTT_DEFAULT && mID.notNull() && mUrl.empty() && getType() == LLViewerTexture::LOD_TEXTURE &&
        mBoostLevel == LLGLTexture::BOOST_NONE && !needsToSaveRawImage() && mLoadedCallbackList.empty() &&
        !mForSculpt && getNumVolumes(LLRender::SCULPT_TEX) == 0 && sTextureDiscardLevel() == 0u &&
        current_discard > desired_discard && desired_discard >= 0 && desired_discard < 32 &&
        mFullWidth > 0 && mFullHeight > 0 && firedodoIsNativeD3D12FullCutoverActive())
    {
        const U32 requestedExtent = static_cast<U32>(std::max(mFullWidth, mFullHeight)) >> desired_discard;
        const U32 alphaMaskGoalExtent = firedodoIsCameraZoomInspectActiveNow() ? 256u : 128u;
        const bool exemptAlphaMaskBaseOrLowMip =
            wantedAlphaOrMask &&
            (requestedExtent <= 256u || warmResidentDiscard < 0 || warmResidentLoadedW < alphaMaskGoalExtent);
        if (!exemptAlphaMaskBaseOrLowMip &&
            firedodoShouldHoldD3D12WorldMipUpgrade(getNativeCopyTextureResource(), requestedExtent))
        {
            make_request = false;
            ++sD3D12WorldMipPressureDeferred;
            firedodoTraceWorldTextureFetch(mID, "localMipPressureHold", desired_discard, static_cast<S32>(requestedExtent));
        }
    }
#endif

    bool isNewD3D12Request = false, newRequestPriority = false;
    bool prioritizedPbrMip = false;
    U32 pendingCreates = 0u;
    if (observeD3D12Fetch && mHasFetcher && !mIsFetching && make_request)
        ++sD3D12TextureFetchProgress.idleMakeRequestTotal;
    if (make_request && firedodoIsNativeD3D12FullCutoverActive() &&
        LLAppViewer::getTextureFetch()->getWorker(mID) == nullptr)
    {
        // Existing workers retain their request slot through both create paths.
        // Throttle before decode; keep polling and idle deletion below running.
        const bool rawConsumer = mSaveRawImage || !mLoadedCallbackList.empty() ||
            mBoostLevel == LLGLTexture::BOOST_UI || mBoostLevel == LLGLTexture::BOOST_ICON ||
            mBoostLevel == LLGLTexture::BOOST_THUMBNAIL || mBoostLevel == LLGLTexture::BOOST_HUD ||
            mBoostLevel == LLGLTexture::BOOST_SCULPTED || mBoostLevel == LLGLTexture::BOOST_MAP ||
            mBoostLevel == LLGLTexture::BOOST_MAP_VISIBLE || getNumVolumes(LLRender::SCULPT_TEX) > 0;
        const bool nativeFirstImage = getDiscardLevel() < 0 && warmResidentDiscard < 0;
        const bool initialBaseMipFetch = !mHasFetcher && nativeFirstImage;
        const bool nativeRawRecovery = mipRestoreDiscard >= 0 ||
            (mForceToSaveRawImage && getDiscardLevel() >= 0 && current_discard < 0);
        // PBR demand and coarse visible world mips compete ahead of fine background polish upgrades.
        // These mip upgrades still consume a request slot and obey the world backlog limits.
        constexpr F32 kNativePbrPriorityAreaCap = 512.f * 512.f;
        prioritizedPbrMip = !rawConsumer && current_discard >= 0 && current_discard > desired_discard &&
            mBoostLevel == LLGLTexture::BOOST_NONE && getType() == LLViewerTexture::LOD_TEXTURE &&
            mMaxVirtualSize > kNativePbrPriorityAreaCap + 1.f &&
            (getNumFaces(LLRender::BASECOLOR_MAP) > 0 ||
             getNumFaces(LLRender::METALLIC_ROUGHNESS_MAP) > 0 ||
             getNumFaces(LLRender::GLTF_NORMAL_MAP) > 0 ||
             getNumFaces(LLRender::EMISSIVE_MAP) > 0);
        const bool coarseVisibleWorldMip = !rawConsumer && current_discard > 2 && current_discard > desired_discard &&
            mBoostLevel == LLGLTexture::BOOST_NONE && getType() == LLViewerTexture::LOD_TEXTURE &&
            mMaxVirtualSize > 256.f * 256.f && getTotalNumFaces() > 0;
        const U32 activeRequests = static_cast<U32>(LLAppViewer::getTextureFetch()->getNumRequests());
        // Pictures that wait to be taken over hold memory but no request: past a few dozen they count too.
        constexpr U32 kFreeWaitingPictures = 32u;
        const U32 waitingPictures = static_cast<U32>(gTextureList.mCreateTextureList.size());
        const U32 outstandingRequests = activeRequests + (waitingPictures > kFreeWaitingPictures ? waitingPictures - kFreeWaitingPictures : 0u);
        const bool isHighPrioHudOrUi =
            (mBoostLevel >= LLGLTexture::BOOST_HUD && mBoostLevel < LLGLTexture::BOOST_MAX_LEVEL);
        const bool missingOrPreviewOnly =
            (getDiscardLevel() < 0) || (warmResidentDiscard < 0) || (warmResidentLoadedW <= 64u);
#if LL_WINDOWS
        const U32 alphaMaskGoalExtent =
            (wantedAlphaOrMask && firedodoIsCameraZoomInspectActiveNow()) ? 256u : 128u;
#else
        const U32 alphaMaskGoalExtent = 128u;
#endif
        const bool urgentVisibleAlphaMaskBaseMip =
            wantedAlphaOrMask &&
            ((getDiscardLevel() < 0) ||
             (current_discard < 0) ||
             (warmResidentDiscard < 0) ||
             (warmResidentLoadedW < alphaMaskGoalExtent) ||
             (mFullWidth > 0 && mFullHeight > 0 && desired_discard >= 0 && desired_discard < 32 &&
              ((static_cast<U32>(std::max(mFullWidth, mFullHeight)) >> desired_discard) <= 256u)));
        const bool residencyPressure = firedodoIsD3D12WorldTextureUnderPressure();
        const U32 baseRequestLimit = firedodo_d3d12_texture_flow::requestLimit(true, residencyPressure);
        const bool isCloudParticleTex = isCloudParticleTextureUrl(mUrl, mFTType);
        const bool isSelfAvatarHighPrio =
            (mBoostLevel == LLGLTexture::BOOST_AVATAR_SELF ||
             mBoostLevel == LLGLTexture::BOOST_AVATAR_BAKED_SELF);
        const U32 hudOrUiEmergencyLimit = std::max<U32>(baseRequestLimit, 80u);
        const U32 alphaMaskEmergencyLimit = std::max<U32>(baseRequestLimit, 88u);
        const U32 selfAvatarEmergencyLimit = std::max<U32>(baseRequestLimit, 96u);
        const bool bypassMissingOrPreviewStall =
            (missingOrPreviewOnly && (outstandingRequests < 64u)) ||
            (isHighPrioHudOrUi && (outstandingRequests < hudOrUiEmergencyLimit)) ||
            (urgentVisibleAlphaMaskBaseMip && (outstandingRequests < alphaMaskEmergencyLimit)) ||
            ((isSelfAvatarHighPrio || isCloudParticleTex) && (outstandingRequests < selfAvatarEmergencyLimit));
        const bool priority = isHighPrioHudOrUi || isCloudParticleTex || rawConsumer || nativeFirstImage || bypassMissingOrPreviewStall ||
            wantedAlphaOrMask || nativeRawRecovery || prioritizedPbrMip || coarseVisibleWorldMip ||
            mBoostLevel == LLGLTexture::BOOST_TERRAIN ||
            mBoostLevel == LLGLTexture::BOOST_AVATAR || mBoostLevel == LLGLTexture::BOOST_AVATAR_SELF ||
            mBoostLevel == LLGLTexture::BOOST_AVATAR_BAKED || mBoostLevel == LLGLTexture::BOOST_AVATAR_BAKED_SELF;
        isNewD3D12Request = true;
        newRequestPriority = priority;
        const U32 requestLimit = firedodo_d3d12_texture_flow::requestLimit(priority, residencyPressure);
        U32 effectiveRequestLimit = isHighPrioHudOrUi
            ? std::max<U32>(requestLimit, 80u)
            : requestLimit;
        const bool isRemoteAvatarHighPrio =
            !isSelfAvatarHighPrio &&
            (mBoostLevel == LLGLTexture::BOOST_AVATAR ||
             mBoostLevel == LLGLTexture::BOOST_AVATAR_BAKED);
        if (isSelfAvatarHighPrio || isCloudParticleTex)
        {
            effectiveRequestLimit = std::max<U32>(effectiveRequestLimit, 96u);
        }
        else if (isRemoteAvatarHighPrio)
        {
            effectiveRequestLimit = std::max<U32>(effectiveRequestLimit, 88u);
        }
        if (urgentVisibleAlphaMaskBaseMip)
        {
            effectiveRequestLimit = std::max<U32>(effectiveRequestLimit, 88u);
        }
        const bool exemptWorldBacklog =
            isHighPrioHudOrUi || isSelfAvatarHighPrio || isRemoteAvatarHighPrio || isCloudParticleTex || rawConsumer || urgentVisibleAlphaMaskBaseMip ||
            (outstandingRequests < 32u) || initialBaseMipFetch || bypassMissingOrPreviewStall;
        const bool inspectWorldBacklog = outstandingRequests < effectiveRequestLimit && !exemptWorldBacklog;
        firedodo_d3d12_texture_flow::Backlog backlog{};
        if (inspectWorldBacklog)
        {
            static U32 sCachedBacklogFrame = 0xFFFFFFFFu;
            static firedodo_d3d12_texture_flow::Backlog sCachedBacklog{};
            const U32 curFrame = LLFrameTimer::getFrameCount();
            if (sCachedBacklogFrame != curFrame)
            {
                sCachedBacklog = firedodoGetD3D12TextureBacklog();
                sCachedBacklogFrame = curFrame;
            }
            backlog = sCachedBacklog;
            if (!residencyPressure)
            {
                // Async encoder jobs hold uncompressed RGBA8 (compressing 4x-8x into BC1/BC3/BC5 across
                // 4-8 worker threads); convert to equivalent compressed upload pressure for admission.
                backlog.asyncCount /= 4u;
                backlog.asyncBytes /= 4u;
            }
        }
        const U32 rawPendingCreates = inspectWorldBacklog ?
            static_cast<U32>(gTextureList.mCreateTextureList.size()) + firedodoGetD3D12TextureCreateJobCount() : 0u;
        pendingCreates = (!residencyPressure) ? (rawPendingCreates / 2u) : rawPendingCreates;
        if (!bypassMissingOrPreviewStall &&
            !(isHighPrioHudOrUi && outstandingRequests < effectiveRequestLimit) &&
            !(urgentVisibleAlphaMaskBaseMip && outstandingRequests < effectiveRequestLimit) &&
            !firedodo_d3d12_texture_flow::canAdmitNewRequest(
                outstandingRequests, priority, exemptWorldBacklog, pendingCreates, backlog, residencyPressure, mipRestoreDiscard >= 0))
        {
            if (outstandingRequests >= effectiveRequestLimit)
                firedodoTraceWorldTextureFetch(mID, "admissionWindow", desired_discard, static_cast<S32>(outstandingRequests));
            else
                firedodoTraceWorldTextureFetch(mID, "admissionBacklog", desired_discard, static_cast<S32>(pendingCreates));
            make_request = false;
            ++sD3D12TextureAdmissionDeferred;
            if (observeD3D12Fetch)
            {
                auto& progress = sD3D12TextureFetchProgress;
                noteD3D12TextureAdmissionDeferral(progress, outstandingRequests, effectiveRequestLimit, priority,
                    pendingCreates, backlog, mipRestoreDiscard >= 0);
                if (getDiscardLevel() < 0) ++progress.deferredNoImageTotal;
                else if (current_discard < 0) ++progress.deferredCpuReloadTotal;
                else ++progress.deferredMipTotal;
            }
        }
    }

    if (make_request)
    {
        LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - make request");
        S32 w = 0, h = 0, c = 0;
        if (getDiscardLevel() >= 0)
        {
            w = mGLTexturep->getWidth(0);
            h = mGLTexturep->getHeight(0);
            c = mComponents;
        }
        else if (mFullWidth > 0 && mFullHeight > 0)
        {
            w = mFullWidth;
            h = mFullHeight;
            c = (mComponents > 0) ? mComponents : 4;
        }

        const U32 override_tex_discard_level = sTextureDiscardLevel();
        if (override_tex_discard_level != 0 && override_tex_discard_level <= MAX_DISCARD_LEVEL)
        {
            desired_discard = override_tex_discard_level;
        }

        // bypass texturefetch directly by pulling from LLTextureCache
        S32 fetch_request_response = -1;
        S32 worker_discard = -1;
        fetch_request_response = LLAppViewer::getTextureFetch()->createRequest(mFTType, mUrl, getID(), getTargetHost(), decode_priority,
            w, h, c, desired_discard, needsAux(), mCanUseHTTP, /*trace_world_acceptance=*/true);

        if (fetch_request_response >= 0) // positive values and 0 are discard values
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - request created");
#if LL_WINDOWS
            if (mipRestoreDiscard >= 0) firedodoWorldTextureMipRestoreFetchState(mipRestoreKey, true);
#endif
            mD3D12RejectedRawDiscard = -1;
            if (observeD3D12Fetch)
            {
                auto& progress = sD3D12TextureFetchProgress;
                if (!isNewD3D12Request) ++progress.reusedTotal;
                else
                {
                    ++(newRequestPriority ? progress.priorityAdmittedTotal : progress.normalAdmittedTotal);
                    if (prioritizedPbrMip) ++progress.prioritizedPbrMipTotal;
                    if (getDiscardLevel() < 0) ++progress.newNoImageTotal;
                    else if (current_discard < 0) ++progress.newCpuReloadTotal;
                    else ++progress.newMipTotal;
                }
            }
            mHasFetcher = true;
            mIsFetching = true;
            mLastWorkerDiscardLevel = worker_discard;
            // in some cases createRequest can modify discard, as an example
            // bake textures are always at discard 0
            mRequestedDiscardLevel = llmin(desired_discard, fetch_request_response);
            if (mipRestoreDiscard >= 0 && isNewD3D12Request)
                firedodoTraceWorldTextureFetch(mID, "restoreFetchAdmitted", mRequestedDiscardLevel, static_cast<S32>(pendingCreates));
            mFetchState = LLAppViewer::getTextureFetch()->getFetchState(mID, mDownloadProgress, mRequestedDownloadPriority,
                mFetchPriority, mFetchDeltaTime, mRequestDeltaTime, mCanUseHTTP);
        }
        else if (fetch_request_response == LLTextureFetch::CREATE_REQUEST_ERROR_TRANSITION)
        {
            LL_PROFILE_ZONE_NAMED_CATEGORY_TEXTURE("vftuf - processing transition error");
            // Request wasn't created because similar one finished or is in a transitional state, check worker state
            // As an example can happen if an image (like a server bake always fetches at dis 0), was scaled down to
            // needed discard after fetching then sudenly needed higher dis and worker wasn't yet deleted. Worker
            // discard will be identical to requested one and worker will have nothing new to do despite GL image
            // not being up to data.
            S32 desired_discard;
            S32 decoded_discard;
            bool decoded;
            S32 fetch_state = LLAppViewer::getTextureFetch()->getLastFetchState(mID, desired_discard, decoded_discard, decoded);
            firedodoTraceWorldTextureFetch(mID, "requestTransition", fetch_state > 1 ? desired_discard : -1, fetch_state);
            if (observeD3D12Fetch)
            {
                auto& progress = sD3D12TextureFetchProgress;
                ++progress.transitionTotal;
                if (fetch_state >= 0 && static_cast<std::size_t>(fetch_state) < progress.transitionStateTotals.size())
                    ++progress.transitionStateTotals[fetch_state];
                else
                    ++progress.transitionOtherStateTotal;
            }
            if (fetch_state > 1 && decoded && decoded_discard >= 0 && decoded_discard <= desired_discard)
            {
                // worker actually has the image
                if (mRawImage.notNull()) sRawCount--;
                if (mAuxRawImage.notNull()) sAuxCount--;
                decoded_discard = LLAppViewer::getTextureFetch()->getLastRawImage(getID(), mRawImage, mAuxRawImage);
                if (mRawImage.notNull()) sRawCount++;
                if (mAuxRawImage.notNull())
                {
                    mHasAux = true;
                    sAuxCount++;
                }
                if (decoded_discard < 0 || mRawImage.isNull())
                    firedodoTraceWorldTextureFetch(mID, "transitionNoRaw", decoded_discard, fetch_state);
                processFetchResults(desired_discard, current_discard, decoded_discard, decode_priority);
            }
            else
            {
                firedodoTraceWorldTextureFetch(mID, "transitionReplaySkipped", fetch_state > 1 ? decoded_discard : -1, fetch_state);
            }
        }

        // If createRequest() failed, that means one of two things:
        // 1. We're finishing up a request for this UUID, so we
        //    should wait for it to complete
        // 2. We've failed a request for this UUID, so there is
        //    no need to create another request
    }
    else if (mHasFetcher && !mIsFetching)
    {
        // Only delete requests that haven't received any network data
        // for a while.  Note - this is the normal mechanism for
        // deleting requests, not just a place to handle timeouts.
        const F32 FETCH_IDLE_TIME = 0.1f;
        if (mLastPacketTimer.getElapsedTimeF32() > FETCH_IDLE_TIME)
        {
            LL_DEBUGS("Texture") << "exceeded idle time " << FETCH_IDLE_TIME << ", deleting request: " << getID() << LL_ENDL;
            LLAppViewer::getTextureFetch()->deleteRequest(getID(), true);
            if (observeD3D12Fetch) ++sD3D12TextureFetchProgress.idleDeleteTotal;
            mHasFetcher = false;
        }
    }

    return mIsFetching;
}

void LLViewerFetchedTexture::clearFetchedResults()
{
    // <FS:Ansariel> For texture refresh
    mIsMissingAsset = false;

    if(mNeedsCreateTexture || mIsFetching)
    {
        return;
    }

    cleanup();
    mD3D12RejectedRawDiscard = -1;
    destroyGLTexture();

    if(getDiscardLevel() >= 0) //sculpty texture, force to invalidate
    {
        mGLTexturep->forceToInvalidateGLTexture();
    }
}

void LLViewerFetchedTexture::forceToDeleteRequest()
{
    if (mHasFetcher)
    {
        mHasFetcher = false;
        mIsFetching = false;
        firedodoWorldTextureMipRestoreFetchState(getNativeCopyTextureResource(), false);
    }

    resetTextureStats();

    mDesiredDiscardLevel = getMaxDiscardLevel() + 1;
}

void LLViewerFetchedTexture::setIsMissingAsset(bool is_missing)
{
    if (is_missing == mIsMissingAsset)
    {
        return;
    }
    mWorldPickCoverage.beginUpload();
    if (is_missing)
    {
        if (mUrl.empty())
        {
            LL_WARNS() << mID << ": Marking image as missing" << LL_ENDL;
        }
        else
        {
            // This may or may not be an error - it is normal to have no
            // map tile on an empty region, but bad if we're failing on a
            // server bake texture.
            if (getFTType() != FTT_MAP_TILE)
            {
                LL_WARNS() << mUrl << ": Marking image as missing" << LL_ENDL;
            }
        }
        if (mHasFetcher)
        {
            LLAppViewer::getTextureFetch()->deleteRequest(getID(), true);
            mHasFetcher = false;
            mIsFetching = false;
            firedodoWorldTextureMipRestoreFetchState(getNativeCopyTextureResource(), false);
            mLastPacketTimer.reset();
            mFetchState = 0;
            mFetchPriority = 0;
        }
    }
    else
    {
        LL_INFOS() << mID << ": un-flagging missing asset" << LL_ENDL;
    }
    mIsMissingAsset = is_missing;
}

void LLViewerFetchedTexture::setLoadedCallback( loaded_callback_func loaded_callback,
                                       S32 discard_level, bool keep_imageraw, bool needs_aux, void* userdata,
                                       LLLoadedCallbackEntry::source_callback_list_t* src_callback_list, bool pause)
{
    //
    // Don't do ANYTHING here, just add it to the global callback list
    //
    if (mLoadedCallbackList.empty())
    {
        // Put in list to call this->doLoadedCallbacks() periodically
        gTextureList.mCallbackList.insert(this);
        mLoadedCallbackDesiredDiscardLevel = (S8)discard_level;
    }
    else
    {
        mLoadedCallbackDesiredDiscardLevel = llmin(mLoadedCallbackDesiredDiscardLevel, (S8)discard_level);
    }

    if(mPauseLoadedCallBacks)
    {
        if(!pause)
        {
            unpauseLoadedCallbacks(src_callback_list);
        }
    }
    else if(pause)
    {
        pauseLoadedCallbacks(src_callback_list);
    }

    LLLoadedCallbackEntry* entryp = new LLLoadedCallbackEntry(loaded_callback, discard_level, keep_imageraw, userdata, src_callback_list, this, pause);
    mLoadedCallbackList.push_back(entryp);

    mNeedsAux |= needs_aux;
    if(keep_imageraw)
    {
        mSaveRawImage = true;
    }
    if (mNeedsAux && mAuxRawImage.isNull() && getDiscardLevel() >= 0)
    {
        if(mHasAux)
        {
            //trigger a refetch
            forceToRefetchTexture();
        }
        else
        {
            // We need aux data, but we've already loaded the image, and it didn't have any
            LL_WARNS() << "No aux data available for callback for image:" << getID() << LL_ENDL;
        }
    }
    mLastCallBackActiveTime = sCurrentTime ;
        mLastReferencedSavedRawImageTime = sCurrentTime;
}

void LLViewerFetchedTexture::clearCallbackEntryList()
{
    if(mLoadedCallbackList.empty())
    {
        return;
    }

    for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
            iter != mLoadedCallbackList.end(); )
    {
        LLLoadedCallbackEntry *entryp = *iter;

        // We never finished loading the image.  Indicate failure.
        // Note: this allows mLoadedCallbackUserData to be cleaned up.
        entryp->mCallback(false, this, NULL, NULL, 0, true, entryp->mUserData);
        iter = mLoadedCallbackList.erase(iter);
        delete entryp;
    }
    gTextureList.mCallbackList.erase(this);

    mLoadedCallbackDesiredDiscardLevel = S8_MAX;
    if(needsToSaveRawImage())
    {
        destroySavedRawImage();
    }

    return;
}

void LLViewerFetchedTexture::deleteCallbackEntry(const LLLoadedCallbackEntry::source_callback_list_t* callback_list)
{
    if(mLoadedCallbackList.empty() || !callback_list)
    {
        return;
    }

    S32 desired_discard = S8_MAX;
    S32 desired_raw_discard = INVALID_DISCARD_LEVEL;
    for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
            iter != mLoadedCallbackList.end(); )
    {
        LLLoadedCallbackEntry *entryp = *iter;
        if(entryp->mSourceCallbackList == callback_list)
        {
            // We never finished loading the image.  Indicate failure.
            // Note: this allows mLoadedCallbackUserData to be cleaned up.
            entryp->mCallback(false, this, NULL, NULL, 0, true, entryp->mUserData);
            iter = mLoadedCallbackList.erase(iter);
            delete entryp;
        }
        else
        {
            ++iter;

            desired_discard = llmin(desired_discard, entryp->mDesiredDiscard);
            if(entryp->mNeedsImageRaw)
            {
                desired_raw_discard = llmin(desired_raw_discard, entryp->mDesiredDiscard);
            }
        }
    }

    mLoadedCallbackDesiredDiscardLevel = desired_discard;
    if (mLoadedCallbackList.empty())
    {
        // If we have no callbacks, take us off of the image callback list.
        gTextureList.mCallbackList.erase(this);

        if(needsToSaveRawImage())
        {
            destroySavedRawImage();
        }
    }
    else if(needsToSaveRawImage() && mBoostLevel != LLGLTexture::BOOST_PREVIEW)
    {
        if(desired_raw_discard != INVALID_DISCARD_LEVEL)
        {
            mDesiredSavedRawDiscardLevel = desired_raw_discard;
        }
        else
        {
            destroySavedRawImage();
        }
    }
}

void LLViewerFetchedTexture::unpauseLoadedCallbacks(const LLLoadedCallbackEntry::source_callback_list_t* callback_list)
{
    if(!callback_list)
{
        mPauseLoadedCallBacks = false;
        return;
    }

    bool need_raw = false;
    for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
            iter != mLoadedCallbackList.end(); )
    {
        LLLoadedCallbackEntry *entryp = *iter++;
        if(entryp->mSourceCallbackList == callback_list)
        {
            entryp->mPaused = false;
            if(entryp->mNeedsImageRaw)
            {
                need_raw = true;
            }
        }
    }
    mPauseLoadedCallBacks = false ;
    mLastCallBackActiveTime = sCurrentTime ;
    mForceCallbackFetch = true;
    if(need_raw)
    {
        mSaveRawImage = true;
    }
}

void LLViewerFetchedTexture::pauseLoadedCallbacks(const LLLoadedCallbackEntry::source_callback_list_t* callback_list)
{
    if(!callback_list)
{
        return;
    }

    bool paused = true;

    for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
            iter != mLoadedCallbackList.end(); )
    {
        LLLoadedCallbackEntry *entryp = *iter++;
        if(entryp->mSourceCallbackList == callback_list)
        {
            entryp->mPaused = true;
        }
        else if(!entryp->mPaused)
        {
            paused = false;
        }
    }

    if(paused)
    {
        mPauseLoadedCallBacks = true;//when set, loaded callback is paused.
        resetTextureStats();
        mSaveRawImage = false;
    }
}

bool LLViewerFetchedTexture::doLoadedCallbacks()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    static const F32 MAX_INACTIVE_TIME = 900.f ; //seconds
    static const F32 MAX_IDLE_WAIT_TIME = 5.f ; //seconds

    if (mNeedsCreateTexture)
    {
        return false;
    }
    if(mPauseLoadedCallBacks)
    {
        destroyRawImage();
        return false; //paused
    }
    if(sCurrentTime - mLastCallBackActiveTime > MAX_INACTIVE_TIME && !mIsFetching)
    {
        if (mFTType == FTT_SERVER_BAKE)
        {
            //output some debug info
            LL_INFOS() << "baked texture: " << mID << "clears all call backs due to inactivity." << LL_ENDL;
            LL_INFOS() << mUrl << LL_ENDL;
            LL_INFOS() << "current discard: " << getDiscardLevel() << " current discard for fetch: " << getCurrentDiscardLevelForFetching() <<
                " Desired discard: " << getDesiredDiscardLevel() << "decode Pri: " << mMaxVirtualSize << LL_ENDL;
        }

        // Failed final callbacks still consume the per-frame callback budget.
        const bool callbacks_fired = !mLoadedCallbackList.empty();
        clearCallbackEntryList() ; //remove all callbacks.
        return callbacks_fired;
    }

    bool res = false;

    if (isMissingAsset())
    {
        if (mFTType == FTT_SERVER_BAKE)
        {
            //output some debug info
            LL_INFOS() << "baked texture: " << mID << "is missing." << LL_ENDL;
            LL_INFOS() << mUrl << LL_ENDL;
        }

        for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
            iter != mLoadedCallbackList.end(); )
        {
            LLLoadedCallbackEntry *entryp = *iter++;
            // We never finished loading the image.  Indicate failure.
            // Note: this allows mLoadedCallbackUserData to be cleaned up.
            entryp->mCallback(false, this, NULL, NULL, 0, true, entryp->mUserData);
            res = true;
            delete entryp;
        }
        mLoadedCallbackList.clear();

        // Remove ourself from the global list of textures with callbacks
        gTextureList.mCallbackList.erase(this);
        return res;
    }

    S32 gl_discard = getDiscardLevel();

    // If we don't have a legit GL image, set it to be lower than the worst discard level
    if (gl_discard == -1)
    {
        gl_discard = MAX_DISCARD_LEVEL + 1;
    }

    //
    // Determine the quality levels of textures that we can provide to callbacks
    // and whether we need to do decompression/readback to get it
    //
    S32 current_raw_discard = MAX_DISCARD_LEVEL + 1; // We can always do a readback to get a raw discard
    S32 best_raw_discard = gl_discard;  // Current GL quality level
    S32 current_aux_discard = MAX_DISCARD_LEVEL + 1;
    S32 best_aux_discard = MAX_DISCARD_LEVEL + 1;
    LLImageRaw *current_raw_image = nullptr;

    if (mIsRawImageValid)
    {
        // If we have an existing raw image, we have a baseline for the raw
        // and auxiliary quality levels.
        // Note: we call updateImagesCreateTextures before callbacks, which
        // leads to destroyRawImage and deletes raw image. So this case
        // might be rare or even never trigger as there is never a raw image,
        // only a saved one.
        current_raw_discard = mRawDiscardLevel;
        best_raw_discard = llmin(best_raw_discard, mRawDiscardLevel);
        best_aux_discard = llmin(best_aux_discard, mRawDiscardLevel); // We always decode the aux when we decode the base raw
        current_aux_discard = llmin(current_aux_discard, best_aux_discard);
        current_raw_image = mRawImage;
    }
    else if (mSavedRawImage.notNull())
    {
        // We have a saved raw image, we can use that as our baseline for
        // raw and auxiliary quality levels.
        current_raw_discard = mSavedRawDiscardLevel;
        best_raw_discard = llmin(best_raw_discard, mSavedRawDiscardLevel);
        best_aux_discard = llmin(best_aux_discard, mSavedRawDiscardLevel); // We always decode the aux when we decode the base raw
        current_aux_discard = llmin(current_aux_discard, best_aux_discard);
        current_raw_image = mSavedRawImage;
    }
    else
    {
        // We have no data at all, we need to get it
        // Do this by forcing the best aux discard to be 0.
        best_aux_discard = 0;
    }


    //
    // See if any of the callbacks would actually run using the data that we can provide,
    // and also determine if we need to perform any readbacks or decodes.
    //
    bool run_gl_callbacks = false;
    bool run_raw_callbacks = false;
    bool need_readback = false;

    for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
        iter != mLoadedCallbackList.end(); )
    {
        LLLoadedCallbackEntry *entryp = *iter++;

        if (entryp->mNeedsImageRaw)
        {
            if (mNeedsAux)
            {
                //
                // Need raw and auxiliary channels
                //
                if (entryp->mLastUsedDiscard > current_aux_discard)
                {
                    // We have useful data, run the callbacks
                    run_raw_callbacks = true;
                }
            }
            else
            {
                if (entryp->mLastUsedDiscard > current_raw_discard)
                {
                    // We have useful data, just run the callbacks
                    run_raw_callbacks = true;
                }
                else if (entryp->mLastUsedDiscard > best_raw_discard)
                {
                    // We can readback data, and then run the callbacks
                    need_readback = true;
                    run_raw_callbacks = true;
                }
            }
        }
        else
        {
            // Needs just GL
            if (entryp->mLastUsedDiscard > gl_discard)
            {
                // We have enough data, run this callback requiring GL data
                run_gl_callbacks = true;
            }
        }
    }

    if (need_readback)
    {
        readbackRawImage();
        if (mIsRawImageValid)
        {
            current_raw_discard = mRawDiscardLevel;
            current_raw_image = mRawImage;
        }
    }

    //
    // Run raw/auxiliary data callbacks
    //
    if (run_raw_callbacks && current_raw_image != nullptr && (current_raw_discard <= getMaxDiscardLevel()))
    {
        // Do callbacks which require raw image data.
        //LL_INFOS() << "doLoadedCallbacks raw for " << getID() << LL_ENDL;

        // Call each party interested in the raw data.
        for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
            iter != mLoadedCallbackList.end(); )
        {
            callback_list_t::iterator curiter = iter++;
            LLLoadedCallbackEntry *entryp = *curiter;
            if (entryp->mNeedsImageRaw && (entryp->mLastUsedDiscard > current_raw_discard))
            {
                // If we've loaded all the data there is to load or we've loaded enough
                // to satisfy the interested party, then this is the last time that
                // we're going to call them.

                mLastCallBackActiveTime = sCurrentTime;
                if(mNeedsAux && mAuxRawImage.isNull())
                {
                    LL_WARNS() << "Raw Image with no Aux Data for callback" << LL_ENDL;
                }
                bool final = current_raw_discard <= entryp->mDesiredDiscard;
                //LL_INFOS() << "Running callback for " << getID() << LL_ENDL;
                //LL_INFOS() << current_raw_image->getWidth() << "x" << current_raw_image->getHeight() << LL_ENDL;
                entryp->mLastUsedDiscard = current_raw_discard;
                entryp->mCallback(true, this, current_raw_image, mAuxRawImage, current_raw_discard, final, entryp->mUserData);
                if (final)
                {
                    iter = mLoadedCallbackList.erase(curiter);
                    delete entryp;
                }
                res = true;
            }
        }
    }

    //
    // Run GL callbacks
    //
    if (run_gl_callbacks && (gl_discard <= getMaxDiscardLevel()))
    {
        //LL_INFOS() << "doLoadedCallbacks GL for " << getID() << LL_ENDL;

        // Call the callbacks interested in GL data.
        for(callback_list_t::iterator iter = mLoadedCallbackList.begin();
            iter != mLoadedCallbackList.end(); )
        {
            callback_list_t::iterator curiter = iter++;
            LLLoadedCallbackEntry *entryp = *curiter;
            if (!entryp->mNeedsImageRaw && (entryp->mLastUsedDiscard > gl_discard))
            {
                mLastCallBackActiveTime = sCurrentTime;
                bool final = gl_discard <= entryp->mDesiredDiscard;
                entryp->mLastUsedDiscard = gl_discard;
                entryp->mCallback(true, this, NULL, NULL, gl_discard, final, entryp->mUserData);
                if (final)
                {
                    iter = mLoadedCallbackList.erase(curiter);
                    delete entryp;
                }
                res = true;
            }
        }
    }

    // Done with any raw image data at this point (will be re-created if we still have callbacks)
    destroyRawImage();

    //
    // If we have no callbacks, take us off of the image callback list.
    //
    if (mLoadedCallbackList.empty())
    {
        gTextureList.mCallbackList.erase(this);
    }
    else if(!res && mForceCallbackFetch && sCurrentTime - mLastCallBackActiveTime > MAX_IDLE_WAIT_TIME && !mIsFetching)
    {
        //wait for long enough but no fetching request issued, force one.
        forceToRefetchTexture(mLoadedCallbackDesiredDiscardLevel, 5.f);
        mForceCallbackFetch = false; //fire once.
    }

    return res;
}

//virtual
void LLViewerFetchedTexture::forceImmediateUpdate()
{
    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    if (mGLTexturep.notNull() &&
        !mGLTexturep->getHasGLTexture() &&
        getDiscardLevel() >= 0 &&
        (!firedodoIsNativeD3D12FullCutoverActive() ||
         mBoostLevel >= LLGLTexture::BOOST_HUD ||
         mBoostLevel == LLGLTexture::BOOST_SCULPTED))
    {
        if (mBoostLevel == LLGLTexture::BOOST_NONE)
        {
            setBoostLevel(LLGLTexture::BOOST_HIGH);
        }
        mGLTexturep->forceToInvalidateGLTexture();
        mFullyLoaded = false;
        gTextureList.forceImmediateUpdate(this);
        return;
    }
    //only immediately update a deleted texture which is now being re-used.
    if(!isDeleted())
    {
        return;
    }
    //if already called forceImmediateUpdate()
    if(mInImageList && mMaxVirtualSize == LLViewerFetchedTexture::sMaxVirtualSize)
    {
        return;
    }

    gTextureList.forceImmediateUpdate(this);
    return;
}

bool LLViewerFetchedTexture::needsToSaveRawImage()
{
    return mForceToSaveRawImage || mSaveRawImage;
}

firedodo_d3d12_bc5::RawRole firedodoClassifyWorldBc5FaceUse(const LLViewerTexture& tex) noexcept
{
    using namespace firedodo_d3d12_bc5;
    if (!on_main_thread() || tex.getNativeCopyTextureResource() == 0u ||
        (tex.getType() != LLViewerTexture::FETCHED_TEXTURE && tex.getType() != LLViewerTexture::LOD_TEXTURE))
    {
        return RawRole::Unknown;
    }
    // Destruction clears the weak scene handle before offering any remaining raw data.
    const S32 refs = tex.getNumRefs();
    if (refs <= 0 || refs == LL_REFCOUNT_FREE) return RawRole::Unknown;
    const auto& fetched = static_cast<const LLViewerFetchedTexture&>(tex);
    if (fetched.getFTType() != FTT_DEFAULT || !fetched.getUrl().empty()) return RawRole::Unknown;

    // Paket 3: Only glTF PBR normal maps are 2-channel XY; SL legacy Blinn-Phong NORMAL_MAP packs
    // glossiness in its alpha channel and must stay 4-channel (never BC5).
    const S32 normalFaces = static_cast<S32>(tex.getNumFaces(LLRender::GLTF_NORMAL_MAP));
    return classifyFaceUse(normalFaces, static_cast<S32>(tex.getTotalNumFaces()),
        tex.getNumVolumes(LLRender::SCULPT_TEX) > 0 || tex.getNumVolumes(LLRender::LIGHT_TEX) > 0);
}

void LLViewerFetchedTexture::destroyRawImage(bool* nativeRawAccepted)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if (mAuxRawImage.notNull() && !needsToSaveRawImage())
    {
        sAuxCount--;
        mAuxRawImage = nullptr;
    }

    if (mRawImage.notNull())
    {
        sRawCount--;
        bool observedWorldRawClear = false;

        if(mIsRawImageValid)
        {
            extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
            extern void firedodoTagAsyncWorldTexEncodeAssetMeta(
                U64 textureKey,
                const U8 assetUuidBytes[16],
                U16 fullWidth,
                U16 fullHeight,
                bool isImmutableGridAsset);
            const bool isSculptOrUiTex =
                (mBoostLevel == LLGLTexture::BOOST_UI) ||
                (mBoostLevel == LLGLTexture::BOOST_ICON) ||
                (mBoostLevel == LLGLTexture::BOOST_THUMBNAIL) ||
                (mBoostLevel == LLGLTexture::BOOST_PREVIEW) ||
                (mBoostLevel == LLGLTexture::BOOST_HUD) ||
                (mBoostLevel == LLGLTexture::BOOST_SCULPTED) ||
                (mBoostLevel == LLGLTexture::BOOST_MAP) ||
                (mBoostLevel == LLGLTexture::BOOST_MAP_VISIBLE) ||
                (getNumVolumes(LLRender::SCULPT_TEX) > 0);
            S32 rawHandoffStatus = -1;
            if (!isSculptOrUiTex && firedodoIsNativeD3D12FullCutoverActive())
            {
                observedWorldRawClear = true;
#if LL_WINDOWS
                noteLegacyEmissiveDiffuseFaces(*this);
#endif
                const bool observeBc5Raw = firedodoWorldBc5RawCensusEnabled();
                const auto role = (firedodoWorldBc5TrialUsesEarlyRawRoles() || observeBc5Raw)
                    ? firedodoClassifyWorldBc5FaceUse(*this) : firedodo_d3d12_bc5::RawRole::Unknown;
                U32 earlyTrial = firedodo_d3d12_bc5::kTableSize;
                {
                    LLImageDataSharedLock lock(mRawImage);
                    if (mRawImage->getData() && mRawImage->getWidth() > 0 && mRawImage->getHeight() > 0)
                    {
                        const U64 texKey = (getNativeCopyTextureResource() != 0u)
                            ? getNativeCopyTextureResource()
                            : static_cast<U64>(reinterpret_cast<std::uintptr_t>(static_cast<LLViewerTexture*>(this)));
                        const bool isFastCacheOrCoarseMip =
                            mRawImage->getWidth() <= 64 && mRawImage->getHeight() <= 64;
                        const bool fullSizeUnknown = mFullWidth <= 0 || mFullHeight <= 0;
                        // A small picture of a large texture is not worth a file in the disk cache.
                        const bool isFarMip = isFastCacheOrCoarseMip && (mRawDiscardLevel > 2 || fullSizeUnknown);
                        // Only the thumbnail stands in for a picture that is still to come. What the fetcher delivers is
                        // the real one, however small: far away the scene asks for 64 x 64. When that answer passed for a
                        // stand-in too, it was dropped, the 16 x 16 thumbnail stayed on the wall and the same picture was
                        // loaded again every 24 frames for as long as it was in view.
                        const bool isCoarsePreviewPlaceholder = isFarMip && (mRawIsThumbnail || fullSizeUnknown);
                        const U16 taggedFullWidth = (isCoarsePreviewPlaceholder || mFullWidth <= 0)
                            ? 0u
                            : static_cast<U16>(std::min<U32>(static_cast<U32>(mFullWidth), 65535u));
                        const U16 taggedFullHeight = (isCoarsePreviewPlaceholder || mFullHeight <= 0)
                            ? 0u
                            : static_cast<U16>(std::min<U32>(static_cast<U32>(mFullHeight), 65535u));
                        const bool hasWorldConsumer =
                            getTotalNumFaces() > 0 || getNumVolumes(LLRender::LIGHT_TEX) > 0;
                        const bool wantedAlphaOrMask = isWantedByVisibleAlphaOrMask(this);
                        const bool allowWarmupSlot =
                            !firedodoIsD3D12WorldTextureUnderPressure() &&
                            (isFastCacheOrCoarseMip ||
                             (isD3D12StartupOrWarmupWindow() &&
                              (hasWorldConsumer || LLStartUp::getStartupState() < STATE_STARTED)));
                        const bool isCloudParticleTex = isCloudParticleTextureUrl(mUrl, mFTType);
                        if (isCloudParticleTex)
                        {
                            extern void firedodoPinWorldTextureKey(U64 texKey) noexcept;
                            firedodoPinWorldTextureKey(texKey);
                        }
                        const bool allowNewSlot =
                            isCloudParticleTex ||
                            (mBoostLevel == LLGLTexture::BOOST_AVATAR_BAKED) ||
                            (mBoostLevel == LLGLTexture::BOOST_AVATAR_BAKED_SELF) ||
                            (mBoostLevel == LLGLTexture::BOOST_AVATAR) ||
                            (mBoostLevel == LLGLTexture::BOOST_AVATAR_SELF) ||
                            (mBoostLevel == LLGLTexture::BOOST_TERRAIN) ||
                            (mBoostLevel > LLGLTexture::BOOST_NONE) ||
                            allowWarmupSlot ||
                            (wantedAlphaOrMask && hasWorldConsumer) ||
                            (mMaxVirtualSize > 64.f * 64.f && hasWorldConsumer);
                        firedodoTagAsyncWorldTexEncodeAssetMeta(
                            texKey,
                            mID.mData,
                            taggedFullWidth,
                            taggedFullHeight,
                            !isFarMip &&
                                taggedFullWidth > 0u &&
                                taggedFullHeight > 0u &&
                                (mFTType == FTT_DEFAULT && mUrl.empty() && mID.notNull() && !mForSculpt));
                        firedodoTraceWorldTextureFetch(mID, "nativeRawOffer",
                            mRawDiscardLevel, mRawImage->getWidth(), texKey);
                        const bool accepted = firedodoNotifyWorldTextureRawCreated(
                            texKey,
                            static_cast<U32>(mRawImage->getWidth()),
                            static_cast<U32>(mRawImage->getHeight()),
                            mRawImage->getData(),
                            static_cast<U32>(mRawImage->getComponents()),
                            mGLTexturep && (mGLTexturep->getPrimaryFormat() == GL_ALPHA),
                            allowNewSlot, role, earlyTrial, observeBc5Raw, mRawImage);
                        rawHandoffStatus = accepted;
                        (accepted ? sD3D12RawNotifyAccepted : sD3D12RawNotifyRejected).fetch_add(1u, std::memory_order_relaxed);
                        if (nativeRawAccepted)
                        {
                            *nativeRawAccepted = accepted;
                        }
                    }
                }
                if (earlyTrial < firedodo_d3d12_bc5::kTableSize)
                {
                    firedodoRememberWorldBc5TrialTexture(earlyTrial, this);
                }
                if (rawHandoffStatus >= 0)
                    firedodoTraceWorldTextureFetch(mID, "nativeRawHandoff", mRawDiscardLevel, rawHandoffStatus);
                if (rawHandoffStatus > 0)
                {
                    clearD3D12RawRejectState(this, true);
                    if (mLoadedCallbackList.empty() && !mSaveRawImage)
                    {
                        mSavedRawImage = nullptr;
                        mForceToSaveRawImage = false;
                        mKeptSavedRawImageTime = 0.0f;
                        mSavedRawDiscardLevel = -1;
                        mDesiredSavedRawDiscardLevel = -1;
                    }
                }
                else if (rawHandoffStatus == 0 && !needsToSaveRawImage())
                {
                    const S32 priorDiscard = consumeD3D12PreCreateDiscard(
                        this, mGLTexturep.notNull() ? mGLTexturep->getDiscardLevel() : -1);
                    const bool sys_low = isSystemMemoryLow();
                    const bool sys_critical = isSystemMemoryCritical();
                    const U64 saved_raw_budget = sys_low
                        ? kD3D12SavedRawLowMemBudgetBytes
                        : kD3D12SavedRawFallbackBudgetBytes;
                    const bool has_zero_demand =
                        (getTotalNumFaces() == 0) &&
                        (getNumVolumes(LLRender::LIGHT_TEX) == 0) &&
                        (getNumVolumes(LLRender::SCULPT_TEX) == 0) &&
                        (getBoostLevel() == LLGLTexture::BOOST_NONE) &&
                        (mMaxVirtualSize <= 0.f);
                    if (!has_zero_demand && !sys_critical &&
                        LLImageRaw::getAttachedDataBytes() < saved_raw_budget)
                    {
                        clearD3D12RawRejectState(this);
                        forceToSaveRawImage(mRawDiscardLevel, 0.0f);
                    }
                    else if (mGLTexturep.notNull())
                    {
                        // Apply a bounded frame backoff before updateFetch() retries this rejected raw offer
                        // instead of spinning at 355/sec. Never invalidate or clear mFullyLoaded when the
                        // texture already has resident GL or lower-mip data.
                        setD3D12RawRejectBackoff(this);
                        const bool hasResidentGlOrLowerMip =
                            mGLTexturep->getHasGLTexture() || (priorDiscard >= 0);
                        if (hasResidentGlOrLowerMip)
                        {
                            if (!mGLTexturep->getHasGLTexture() &&
                                priorDiscard >= 0 &&
                                mGLTexturep->getDiscardLevel() != priorDiscard)
                            {
                                mGLTexturep->setDiscardLevel(priorDiscard);
                            }
                        }
                        else
                        {
                            // Texture had no prior resident mip; reset discard so it does not claim full quality.
                            mGLTexturep->forceToInvalidateGLTexture();
                            mFullyLoaded = false;
                        }
                    }
                }
                else
                {
                    (void)consumeD3D12PreCreateDiscard(this, -1);
                }
            }
            else if (mBoostLevel == LLGLTexture::BOOST_HUD &&
                     firedodoIsNativeD3D12FullCutoverActive() &&
                     mRawDiscardLevel == 0 &&
                     mFTType == FTT_DEFAULT &&
                     mUrl.empty() &&
                     mID.notNull() &&
                     mLoadedCallbackList.empty() &&
                     !mNeedsAux &&
                     !mForSculpt &&
                     getNumVolumes(LLRender::SCULPT_TEX) == 0)
            {
                U32 earlyTrial = firedodo_d3d12_bc5::kTableSize;
                LLImageDataSharedLock lock(mRawImage);
                if (mRawImage->getData() && mRawImage->getWidth() > 0 && mRawImage->getHeight() > 0)
                {
                    const U64 texKey = (getNativeCopyTextureResource() != 0u)
                        ? getNativeCopyTextureResource()
                        : static_cast<U64>(reinterpret_cast<std::uintptr_t>(static_cast<LLViewerTexture*>(this)));
                    const U16 taggedFullWidth = static_cast<U16>(
                        std::min<U32>(static_cast<U32>(mFullWidth > 0 ? mFullWidth : mRawImage->getWidth()), 65535u));
                    const U16 taggedFullHeight = static_cast<U16>(
                        std::min<U32>(static_cast<U32>(mFullHeight > 0 ? mFullHeight : mRawImage->getHeight()), 65535u));
                    firedodoTagAsyncWorldTexEncodeAssetMeta(
                        texKey,
                        mID.mData,
                        taggedFullWidth,
                        taggedFullHeight,
                        taggedFullWidth > 0u && taggedFullHeight > 0u);
                    firedodoTraceWorldTextureFetch(mID, "nativeRawOfferHud",
                        mRawDiscardLevel, mRawImage->getWidth(), texKey);
                    const bool accepted = firedodoNotifyWorldTextureRawCreated(
                        texKey,
                        static_cast<U32>(mRawImage->getWidth()),
                        static_cast<U32>(mRawImage->getHeight()),
                        mRawImage->getData(),
                        static_cast<U32>(mRawImage->getComponents()),
                        mGLTexturep && (mGLTexturep->getPrimaryFormat() == GL_ALPHA),
                        /*allowNewSlotAllocation=*/true,
                        firedodo_d3d12_bc5::RawRole::Unknown,
                        earlyTrial,
                        false,
                        mRawImage);
                    (accepted ? sD3D12RawNotifyAccepted : sD3D12RawNotifyRejected).fetch_add(1u, std::memory_order_relaxed);
                    if (nativeRawAccepted)
                    {
                        *nativeRawAccepted = accepted;
                    }
                }
            }
            const bool skipZeroDemandCutoverSave =
                firedodoIsNativeD3D12FullCutoverActive() &&
                !isSculptOrUiTex &&
                !mSaveRawImage &&
                mLoadedCallbackList.empty() &&
                (getTotalNumFaces() == 0) &&
                (getNumVolumes(LLRender::LIGHT_TEX) == 0) &&
                (getNumVolumes(LLRender::SCULPT_TEX) == 0) &&
                (getBoostLevel() == LLGLTexture::BOOST_NONE) &&
                (mMaxVirtualSize <= 0.f);
            if (skipZeroDemandCutoverSave)
            {
                mForceToSaveRawImage = false;
            }
            else if (needsToSaveRawImage() &&
                (!firedodoIsNativeD3D12FullCutoverActive() || isSculptOrUiTex || mSaveRawImage ||
                 !mLoadedCallbackList.empty() || rawHandoffStatus <= 0))
            {
                saveRawImage();
            }
        }

        if (observedWorldRawClear)
            sD3D12WorldRawReferencesCleared.fetch_add(1u, std::memory_order_relaxed);
        mRawImage = nullptr;

        mIsRawImageValid = false;
        mRawDiscardLevel = INVALID_DISCARD_LEVEL;
        mRawIsThumbnail = false;
    }
}

void LLViewerFetchedTexture::saveRawImage()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    if(mRawImage.isNull() || mRawImage == mSavedRawImage || (mSavedRawDiscardLevel >= 0 && mSavedRawDiscardLevel <= mRawDiscardLevel))
    {
        return;
    }

    LLImageDataSharedLock lock(mRawImage);

    mSavedRawDiscardLevel = mRawDiscardLevel;
    if (mBoostLevel == LLGLTexture::BOOST_ICON)
    {
        S32 expected_width = mKnownDrawWidth > 0 ? mKnownDrawWidth : DEFAULT_ICON_DIMENSIONS;
        S32 expected_height = mKnownDrawHeight > 0 ? mKnownDrawHeight : DEFAULT_ICON_DIMENSIONS;
        if (mRawImage->getWidth() > expected_width || mRawImage->getHeight() > expected_height)
        {
            mSavedRawImage = new LLImageRaw(expected_width, expected_height, mRawImage->getComponents());
            mSavedRawImage->copyScaled(mRawImage);
        }
        else
        {
            mSavedRawImage = new LLImageRaw(mRawImage->getData(), mRawImage->getWidth(), mRawImage->getHeight(), mRawImage->getComponents());
        }
    }
    else if (mBoostLevel == LLGLTexture::BOOST_THUMBNAIL)
    {
        if (mRawImage->getWidth() > DEFAULT_THUMBNAIL_DIMENSIONS || mRawImage->getHeight() > DEFAULT_THUMBNAIL_DIMENSIONS)
        {
            mSavedRawImage = new LLImageRaw(DEFAULT_THUMBNAIL_DIMENSIONS, DEFAULT_THUMBNAIL_DIMENSIONS, mRawImage->getComponents());
            mSavedRawImage->copyScaled(mRawImage);
        }
        else
        {
            mSavedRawImage = new LLImageRaw(mRawImage->getData(), mRawImage->getWidth(), mRawImage->getHeight(), mRawImage->getComponents());
        }
    }
    else if (mBoostLevel == LLGLTexture::BOOST_SCULPTED)
    {
        const S32 raw_width = mRawImage->getWidth();
        const S32 raw_height = mRawImage->getHeight();
        if (raw_width != raw_height)
        {
            // Preserve exact oblong aspect ratio & control-row count (e.g. 512x8, 16x512, 1024x32
            // sculpted grass/foliage strips) for Zero-GL LLVolume::sculpt(), only halving both
            // axes together when an oversized dimension exceeds 1024.
            S32 target_width = raw_width;
            S32 target_height = raw_height;
            while ((target_width > 1024 || target_height > 1024) &&
                   target_width >= 8 && target_height >= 8)
            {
                target_width >>= 1;
                target_height >>= 1;
            }
            if (target_width != raw_width || target_height != raw_height)
            {
                mSavedRawImage = new LLImageRaw(target_width, target_height, mRawImage->getComponents());
                mSavedRawImage->copyScaled(mRawImage);
            }
            else
            {
                mSavedRawImage = new LLImageRaw(mRawImage->getData(), raw_width, raw_height, mRawImage->getComponents());
            }
        }
        else
        {
            S32 expected_width = mKnownDrawWidth > 0 ? mKnownDrawWidth : sMaxSculptRez;
            S32 expected_height = mKnownDrawHeight > 0 ? mKnownDrawHeight : sMaxSculptRez;
            if (raw_width > expected_width || raw_height > expected_height)
            {
                mSavedRawImage = new LLImageRaw(expected_width, expected_height, mRawImage->getComponents());
                mSavedRawImage->copyScaled(mRawImage);
            }
            else
            {
                mSavedRawImage = new LLImageRaw(mRawImage->getData(), raw_width, raw_height, mRawImage->getComponents());
            }
        }
    }
    else
    {
        mSavedRawImage = new LLImageRaw(mRawImage->getData(), mRawImage->getWidth(), mRawImage->getHeight(), mRawImage->getComponents());
    }

    if(mForceToSaveRawImage && mSavedRawDiscardLevel <= mDesiredSavedRawDiscardLevel)
    {
        mForceToSaveRawImage = false;
    }

    mLastReferencedSavedRawImageTime = sCurrentTime;
}

//force to refetch the texture to the discard level
void LLViewerFetchedTexture::forceToRefetchTexture(S32 desired_discard, F32 kept_time)
{
    mD3D12RejectedRawDiscard = -1;
    if(mForceToSaveRawImage)
    {
        desired_discard = llmin(desired_discard, mDesiredSavedRawDiscardLevel);
        kept_time = llmax(kept_time, mKeptSavedRawImageTime);
    }

    //trigger a new fetch.
    mForceToSaveRawImage = true ;
    mDesiredSavedRawDiscardLevel = desired_discard ;
    mKeptSavedRawImageTime = kept_time ;
    mLastReferencedSavedRawImageTime = sCurrentTime ;
    mSavedRawImage = NULL ;
    mSavedRawDiscardLevel = -1 ;
}

void LLViewerFetchedTexture::forceToSaveRawImage(S32 desired_discard, F32 kept_time)
{
    mKeptSavedRawImageTime = kept_time;
    mLastReferencedSavedRawImageTime = sCurrentTime;

    if(mSavedRawImage.notNull() && mSavedRawDiscardLevel > -1 && mSavedRawDiscardLevel <= desired_discard)
    {
        return; //raw imge is ready.
    }

    if(!mForceToSaveRawImage || mDesiredSavedRawDiscardLevel < 0 || mDesiredSavedRawDiscardLevel > desired_discard)
    {
        mForceToSaveRawImage = true;
        mDesiredSavedRawDiscardLevel = desired_discard;
    }
}

void LLViewerFetchedTexture::readbackRawImage()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;

    // readback the raw image from vram if the current raw image is null or smaller than the texture
    if (mGLTexturep.notNull() && mGLTexturep->getTexName() != 0 &&
        (mRawImage.isNull() || mRawImage->getWidth() < mGLTexturep->getWidth() || mRawImage->getHeight() < mGLTexturep->getHeight() ))
    {
        if (mRawImage.isNull())
        {
            sRawCount++;
        }
        mRawImage = new LLImageRaw();
        if (!mGLTexturep->readBackRaw(-1, mRawImage, false))
        {
            mRawImage = nullptr;
            mIsRawImageValid = false;
            mRawDiscardLevel = INVALID_DISCARD_LEVEL;
            sRawCount--;
        }
        else
        {
            mIsRawImageValid = true;
            mRawDiscardLevel = mGLTexturep->getDiscardLevel();
            mRawIsThumbnail = false;
        }
    }
}

void LLViewerFetchedTexture::destroySavedRawImage()
{
    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    const F32 effective_kept_time =
        (firedodoIsNativeD3D12FullCutoverActive() &&
         (isSystemMemoryLow() || isSystemMemoryCritical()) &&
         mLoadedCallbackList.empty() &&
         !mSaveRawImage &&
         mBoostLevel != LLGLTexture::BOOST_PREVIEW)
        ? llmin(mKeptSavedRawImageTime, kD3D12SavedRawLowMemMaxKeptSeconds)
        : mKeptSavedRawImageTime;
    if(getElapsedLastReferencedSavedRawImageTime() < effective_kept_time)
    {
        return; //keep the saved raw image.
    }

    mForceToSaveRawImage  = false;
    mSaveRawImage = false;

    clearCallbackEntryList();

    mSavedRawImage = NULL ;
    mForceToSaveRawImage  = false ;
    mSaveRawImage = false ;
    mSavedRawDiscardLevel = -1 ;
    mDesiredSavedRawDiscardLevel = -1 ;
    mLastReferencedSavedRawImageTime = 0.0f ;
    mKeptSavedRawImageTime = 0.f ;

    if(mAuxRawImage.notNull())
    {
        sAuxCount--;
        mAuxRawImage = NULL;
    }
}

LLImageRaw* LLViewerFetchedTexture::getSavedRawImage()
{
    mLastReferencedSavedRawImageTime = sCurrentTime;

    return mSavedRawImage;
}

const LLImageRaw* LLViewerFetchedTexture::getSavedRawImage() const
{
    return mSavedRawImage;
}

bool LLViewerFetchedTexture::hasSavedRawImage() const
{
    return mSavedRawImage.notNull();
}

F32 LLViewerFetchedTexture::getElapsedLastReferencedSavedRawImageTime() const
{
    return sCurrentTime - mLastReferencedSavedRawImageTime;
}

//----------------------------------------------------------------------------------------------
//end of LLViewerFetchedTexture
//----------------------------------------------------------------------------------------------

//----------------------------------------------------------------------------------------------
//start of LLViewerLODTexture
//----------------------------------------------------------------------------------------------
LLViewerLODTexture::LLViewerLODTexture(const LLUUID& id, FTType f_type, const LLHost& host, bool usemipmaps)
    : LLViewerFetchedTexture(id, f_type, host, usemipmaps)
{
    init(true);
}

LLViewerLODTexture::LLViewerLODTexture(const std::string& url, FTType f_type, const LLUUID& id, bool usemipmaps)
    : LLViewerFetchedTexture(url, f_type, id, usemipmaps)
{
    init(true);
}

void LLViewerLODTexture::init(bool firstinit)
{
    mTexelsPerImage = 64*64;
}

//virtual
S8 LLViewerLODTexture::getType() const
{
    return LLViewerTexture::LOD_TEXTURE;
}

bool LLViewerLODTexture::isUpdateFrozen()
{
    return LLViewerTexture::sFreezeImageUpdates
        || LLViewerTexture::sDesiredDiscardBias >= 1.75f
        || !gTextureList.mDownScaleQueue.empty();
}

// This is gauranteed to get called periodically for every texture
//virtual
void LLViewerLODTexture::processTextureStats()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    updateVirtualSize();
    if (mMaxVirtualSize <= 10.f &&
        LLStartUp::getStartupState() >= STATE_PRECACHE &&
        LLStartUp::getStartupState() < STATE_STARTED &&
        mBoostLevel < LLGLTexture::BOOST_HIGH &&
        (getTotalNumFaces() > 0 || getNumVolumes(LLRender::LIGHT_TEX) > 0))
    {
        // Seed base-mip demand while login finishes so warm .bcn entries and coarse mips
        // stream into D3D12 VRAM before STATE_STARTED reveals the scene.
        mMaxVirtualSize = 256.f * 256.f;
    }

    bool did_downscale = false;

    static LLCachedControl<bool> textures_fullres(gSavedSettings,"TextureLoadFullRes", false);

    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    F32 max_tex_res = MAX_IMAGE_SIZE_DEFAULT;
    const bool d3d12_world_cap = (!firedodoIsNativeD3D12FullCutoverActive()
        && mBoostLevel < LLGLTexture::BOOST_HIGH
        && mBoostLevel != LLGLTexture::BOOST_AVATAR
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_SELF
        && mBoostLevel != LLGLTexture::BOOST_AVATAR_BAKED_SELF
        && mBoostLevel != LLGLTexture::BOOST_UI
        && mBoostLevel != LLGLTexture::BOOST_ICON
        && mBoostLevel != LLGLTexture::BOOST_THUMBNAIL
        && mBoostLevel != LLGLTexture::BOOST_SCULPTED
        && mBoostLevel != LLGLTexture::BOOST_MAP
        && mBoostLevel != LLGLTexture::BOOST_MAP_VISIBLE
        && FiredodoRenderBridge::getExistingInstance()
        && FiredodoRenderBridge::getExistingInstance()->isD3D12SwapChainActive());
    if (mBoostLevel < LLGLTexture::BOOST_HIGH || d3d12_world_cap)
    {
        // restrict texture resolution to download based on RenderMaxTextureResolution
        static LLCachedControl<U32> max_texture_resolution(gSavedSettings, "RenderMaxTextureResolution", 2048);
        // sanity clamp debug setting to avoid settings hack shenanigans
        max_tex_res = (F32)llclamp((S32)max_texture_resolution, 512, MAX_IMAGE_SIZE_DEFAULT);
        const S32 d3d12_cap_dim = (mMaxVirtualSize > 512.0f * 512.0f + 1.0f || mBoostLevel == LLGLTexture::BOOST_TERRAIN) ? 1024 : 512;
        if (d3d12_world_cap)
        {
            max_tex_res = llmin(max_tex_res, (F32)d3d12_cap_dim);
        }
        mMaxVirtualSize = llmin(mMaxVirtualSize, max_tex_res * max_tex_res);
    }

    if (textures_fullres)
    {
        mDesiredDiscardLevel = 0;
    }
    // Generate the request priority and render priority
    else if (mDontDiscard || !mUseMipMaps)
    {
        mDesiredDiscardLevel = 0;
        if (mFullWidth > MAX_IMAGE_SIZE_DEFAULT || mFullHeight > MAX_IMAGE_SIZE_DEFAULT)
            mDesiredDiscardLevel = 1; // MAX_IMAGE_SIZE_DEFAULT = 2048 and max size ever is 4096
    }
    else if (mBoostLevel < LLGLTexture::BOOST_HIGH && mMaxVirtualSize <= 10.f)
    {
        // If the image has not been significantly visible in a while, we don't want it
        mDesiredDiscardLevel = llmin(mMinDesiredDiscardLevel, (S8)(MAX_DISCARD_LEVEL + 1));
        mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, (S32)mLoadedCallbackDesiredDiscardLevel);
    }
    else if (!mFullWidth  || !mFullHeight)
    {
        mDesiredDiscardLevel =  getMaxDiscardLevel();
        mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, (S32)mLoadedCallbackDesiredDiscardLevel);
    }
    else
    {
        //static const F64 log_2 = log(2.0);
        static const F64 log_4 = log(4.0);

        F32 discard_level = 0.f;

        // If we know the output width and height, we can force the discard
        // level to the correct value, and thus not decode more texture
        // data than we need to.
        if (mKnownDrawWidth && mKnownDrawHeight)
        {
            S32 draw_texels = mKnownDrawWidth * mKnownDrawHeight;
            draw_texels = llclamp(draw_texels, MIN_IMAGE_AREA, MAX_IMAGE_AREA);

            // Use log_4 because we're in square-pixel space, so an image
            // with twice the width and twice the height will have mTexelsPerImage
            // 4 * draw_size
            discard_level = (F32)(log(mTexelsPerImage / draw_texels) / log_4);
        }
        else
        {
            // Calculate the required scale factor of the image using pixels per texel
            discard_level = (F32)(log(mTexelsPerImage / mMaxVirtualSize) / log_4);
        }

        const F32 raw_discard_level = discard_level;
        discard_level = floorf(discard_level);

        F32 min_discard = 0.f;
        if (mFullWidth > max_tex_res || mFullHeight > max_tex_res)
            min_discard = 1.f;

        discard_level = llclamp(discard_level, min_discard, (F32)MAX_DISCARD_LEVEL);

        // Can't go higher than the max discard level
        mDesiredDiscardLevel = llmin(getMaxDiscardLevel() + 1, (S32)discard_level);
        // Clamp to min desired discard
        mDesiredDiscardLevel = llmin(mMinDesiredDiscardLevel, mDesiredDiscardLevel);
        if (d3d12_world_cap && mFullWidth > 0 && mFullHeight > 0)
        {
            const U32 cap_dim = (mMaxVirtualSize > 512.0f * 512.0f + 1.0f || mBoostLevel == LLGLTexture::BOOST_TERRAIN) ? 1024u : 512u;
            while (mDesiredDiscardLevel < getMaxDiscardLevel()
                   && (static_cast<U32>(mFullWidth >> mDesiredDiscardLevel) > cap_dim || static_cast<U32>(mFullHeight >> mDesiredDiscardLevel) > cap_dim))
            {
                ++mDesiredDiscardLevel;
            }
        }

        //
        // At this point we've calculated the quality level that we want,
        // if possible.  Now we check to see if we have it, and take the
        // proper action if we don't.
        //

        S32 current_discard = getDiscardLevel();
        if (current_discard >= 0 && mMaxVirtualSize > 10.f)
        {
            // Apply a deadband around existing GL discard levels so visible textures
            // near a mip boundary do not continuously downscale and immediately re-fetch.
            if (mDesiredDiscardLevel == current_discard + 1 && raw_discard_level < (F32)(current_discard + 1) + 0.25f)
            {
                mDesiredDiscardLevel = current_discard;
            }
            else if (mDesiredDiscardLevel == current_discard - 1 && raw_discard_level > (F32)current_discard - 0.15f)
            {
                mDesiredDiscardLevel = current_discard;
            }
        }
        if (d3d12_world_cap && mFullWidth > 0 && mFullHeight > 0)
        {
            const U32 cap_dim = (mMaxVirtualSize > 512.0f * 512.0f + 1.0f || mBoostLevel == LLGLTexture::BOOST_TERRAIN) ? 1024u : 512u;
            while (mDesiredDiscardLevel < getMaxDiscardLevel()
                   && (static_cast<U32>(mFullWidth >> mDesiredDiscardLevel) > cap_dim || static_cast<U32>(mFullHeight >> mDesiredDiscardLevel) > cap_dim))
            {
                ++mDesiredDiscardLevel;
            }
        }

        if (mBoostLevel < LLGLTexture::BOOST_AVATAR_BAKED)
        {
            if (current_discard < mDesiredDiscardLevel && !mForceToSaveRawImage)
            { // should scale down
                scaleDown();
            }
        }

        if (isUpdateFrozen() // we are out of memory and nearing max allowed bias
            && mBoostLevel < LLGLTexture::BOOST_SCULPTED
            && current_discard >= 0
            && current_discard <= 2
            && mDesiredDiscardLevel < current_discard)
        {
            // stop requesting more
            mDesiredDiscardLevel = current_discard;
        }
        mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, (S32)mLoadedCallbackDesiredDiscardLevel);
    }

    if(mForceToSaveRawImage && mDesiredSavedRawDiscardLevel >= 0)
    {
        mDesiredDiscardLevel = llmin(mDesiredDiscardLevel, (S8)mDesiredSavedRawDiscardLevel);
    }

    if (d3d12_world_cap && mFullWidth > 0 && mFullHeight > 0)
    {
        const U32 cap_dim = (mMaxVirtualSize > 512.0f * 512.0f + 1.0f || mBoostLevel == LLGLTexture::BOOST_TERRAIN) ? 1024u : 512u;
        while (mDesiredDiscardLevel < getMaxDiscardLevel()
               && (static_cast<U32>(mFullWidth >> mDesiredDiscardLevel) > cap_dim || static_cast<U32>(mFullHeight >> mDesiredDiscardLevel) > cap_dim))
        {
            ++mDesiredDiscardLevel;
        }
    }

    // selection manager will immediately reset BOOST_SELECTED but never unsets it
    // unset it immediately after we consume it
    if (getBoostLevel() == BOOST_SELECTED)
    {
        // <FS:minerjr> [FIRE-36016] - Re-added Store/Restore boost levels of selected objects
        //setBoostLevel(BOOST_NONE);
        // Restore the boost level instead of just setting to BOOST_NONE
        // Can cause Sculpts and other boosted objects to lose boost and become subject to discard levels with Bias over 1.0f
        const S32 restored_boost = mPrevBoostLevel;
        if (getBoostLevel() != restored_boost)
        {
            setBoostLevel(restored_boost);
        }
        restoreBoostLevel();
        // </FS:minerjr>> [FIRE-36016]
    }
}

extern LLGLSLShader gCopyProgram;

bool LLViewerLODTexture::scaleDown()
{
    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    if (firedodoIsNativeD3D12FullCutoverActive() || mGLTexturep.isNull() || !mGLTexturep->getHasGLTexture())
    {
        return false;
    }

    if (!mDownScalePending)
    {
        mDownScalePending = true;
        gTextureList.mDownScaleQueue.push(this);
    }

    return true;
}

//----------------------------------------------------------------------------------------------
//end of LLViewerLODTexture
//----------------------------------------------------------------------------------------------

//----------------------------------------------------------------------------------------------
//start of LLViewerMediaTexture
//----------------------------------------------------------------------------------------------
//static
void LLViewerMediaTexture::updateClass()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_TEXTURE;
    static const F32 MAX_INACTIVE_TIME = 30.f;

#if 0
    //force to play media.
    gSavedSettings.setBOOL("AudioStreamingMedia", true);
#endif

    for(media_map_t::iterator iter = sMediaMap.begin(); iter != sMediaMap.end(); )
    {
        LLViewerMediaTexture* mediap = iter->second;

        if(mediap->getNumRefs() == 1) //one reference by sMediaMap
        {
            //
            //Note: delay some time to delete the media textures to stop endlessly creating and immediately removing media texture.
            //
            if(mediap->getLastReferencedTimer()->getElapsedTimeF32() > MAX_INACTIVE_TIME)
            {
                media_map_t::iterator cur = iter++;
                sMediaMap.erase(cur);
                continue;
            }
        }
        ++iter;
    }
}

//static
void LLViewerMediaTexture::removeMediaImplFromTexture(const LLUUID& media_id)
{
    LLViewerMediaTexture* media_tex = findMediaTexture(media_id);
    if(media_tex)
    {
        media_tex->invalidateMediaImpl();
    }
}

//static
void LLViewerMediaTexture::cleanUpClass()
{
    sMediaMap.clear();
}

//static
LLViewerMediaTexture* LLViewerMediaTexture::findMediaTexture(const LLUUID& media_id)
{
    media_map_t::iterator iter = sMediaMap.find(media_id);
    if(iter == sMediaMap.end())
    {
        return NULL;
    }

    LLViewerMediaTexture* media_tex = iter->second;
    media_tex->setMediaImpl();
    media_tex->getLastReferencedTimer()->reset();

    return media_tex;
}

LLViewerMediaTexture::LLViewerMediaTexture(const LLUUID& id, bool usemipmaps, LLImageGL* gl_image)
    : LLViewerTexture(id, usemipmaps),
    mMediaImplp(NULL),
    mUpdateVirtualSizeTime(0)
{
    sMediaMap.insert(std::make_pair(id, this));

    mGLTexturep = gl_image;

    if(mGLTexturep.isNull())
    {
        generateGLTexture();
    }

    mGLTexturep->setAllowCompression(false);

    mGLTexturep->setNeedsAlphaAndPickMask(false);

    mIsPlaying = false;

    setMediaImpl();

    setCategory(LLGLTexture::MEDIA);

    LLViewerTexture* tex = gTextureList.findImage(mID, TEX_LIST_STANDARD);
    if(tex) //this media is a parcel media for tex.
    {
        tex->setParcelMedia(this);
    }
}

//virtual
LLViewerMediaTexture::~LLViewerMediaTexture()
{
    LLViewerTexture* tex = gTextureList.findImage(mID, TEX_LIST_STANDARD);
    if(tex) //this media is a parcel media for tex.
    {
        tex->setParcelMedia(NULL);
    }
}

void LLViewerMediaTexture::reinit(bool usemipmaps /* = true */)
{
    llassert(mGLTexturep.notNull());

    mUseMipMaps = usemipmaps;
    getLastReferencedTimer()->reset();
    mGLTexturep->setUseMipMaps(mUseMipMaps);
    mGLTexturep->setNeedsAlphaAndPickMask(false);
}

void LLViewerMediaTexture::setUseMipMaps(bool mipmap)
{
    mUseMipMaps = mipmap;

    if(mGLTexturep.notNull())
    {
        mGLTexturep->setUseMipMaps(mipmap);
    }
}

//virtual
S8 LLViewerMediaTexture::getType() const
{
    return LLViewerTexture::MEDIA_TEXTURE;
}

void LLViewerMediaTexture::invalidateMediaImpl()
{
    mMediaImplp = NULL;
}

void LLViewerMediaTexture::setMediaImpl()
{
    if(!mMediaImplp)
    {
        mMediaImplp = LLViewerMedia::getInstance()->getMediaImplFromTextureID(mID);
    }
}

//return true if all faces to reference to this media texture are found
//Note: mMediaFaceList is valid only for the current instant
//      because it does not check the face validity after the current frame.
bool LLViewerMediaTexture::findFaces()
{
    mMediaFaceList.clear();

    bool ret = true;

    LLViewerTexture* tex = gTextureList.findImage(mID, TEX_LIST_STANDARD);
    if(tex) //this media is a parcel media for tex.
    {
        for (U32 ch = 0; ch < LLRender::NUM_TEXTURE_CHANNELS; ++ch)
        {
            const ll_face_list_t* face_list = tex->getFaceList(ch);
            U32 end = tex->getNumFaces(ch);
        for(U32 i = 0; i < end; i++)
        {
            if ((*face_list)[i]->isMediaAllowed())
            {
                mMediaFaceList.push_back((*face_list)[i]);
            }
        }
    }
    }

    if(!mMediaImplp)
    {
        return true;
    }

    //for media on a face.
    const std::list< LLVOVolume* >* obj_list = mMediaImplp->getObjectList();
    std::list< LLVOVolume* >::const_iterator iter = obj_list->begin();
    for(; iter != obj_list->end(); ++iter)
    {
        LLVOVolume* obj = *iter;
        if (obj->isDead())
        {
            // Isn't supposed to happen, objects are supposed to detach
            // themselves on markDead()
            // If this happens, viewer is likely to crash
            llassert(0);
            LL_WARNS() << "Dead object in mMediaImplp's object list" << LL_ENDL;
            ret = false;
            continue;
        }

        if (obj->mDrawable.isNull() || obj->mDrawable->isDead())
        {
            ret = false;
            continue;
        }

        S32 face_id = -1;
        S32 num_faces = obj->mDrawable->getNumFaces();
        while((face_id = obj->getFaceIndexWithMediaImpl(mMediaImplp, face_id)) > -1 && face_id < num_faces)
        {
            LLFace* facep = obj->mDrawable->getFace(face_id);
            if(facep)
            {
                mMediaFaceList.push_back(facep);
            }
            else
            {
                ret = false;
            }
        }
    }

    return ret;
}

void LLViewerMediaTexture::initVirtualSize()
{
    if(mIsPlaying)
    {
        return;
    }

    findFaces();
    for(std::list< LLFace* >::iterator iter = mMediaFaceList.begin(); iter!= mMediaFaceList.end(); ++iter)
    {
        addTextureStats((*iter)->getVirtualSize());
    }
}

void LLViewerMediaTexture::addMediaToFace(LLFace* facep)
{
    if(facep)
    {
        facep->setHasMedia(true);
    }
    if(!mIsPlaying)
    {
        return; //no need to add the face because the media is not in playing.
    }

    switchTexture(LLRender::DIFFUSE_MAP, facep);
}

void LLViewerMediaTexture::removeMediaFromFace(LLFace* facep)
{
    if(!facep)
    {
        return;
    }
    facep->setHasMedia(false);

    if(!mIsPlaying)
    {
        return; //no need to remove the face because the media is not in playing.
    }

    mIsPlaying = false; //set to remove the media from the face.
    switchTexture(LLRender::DIFFUSE_MAP, facep);
    mIsPlaying = true; //set the flag back.

    if(getTotalNumFaces() < 1) //no face referencing to this media
    {
        stopPlaying();
    }
}

//virtual
void LLViewerMediaTexture::addFace(U32 ch, LLFace* facep)
{
    LLViewerTexture::addFace(ch, facep);

    const LLTextureEntry* te = facep->getTextureEntry();
    if(te && te->getID().notNull())
    {
        LLViewerTexture* tex = gTextureList.findImage(te->getID(), TEX_LIST_STANDARD);
        if(tex)
        {
// [SL:KB] - Patch: Render-TextureToggle (Catznip-5.2)
            // See LLViewerMediaTexture::removeFace()
            if (facep->isDefaultTexture(ch))
            {
                return;
            }
// [/SL:KB]
            mTextureList.push_back(tex);//increase the reference number by one for tex to avoid deleting it.
            return;
        }
    }

    //check if it is a parcel media
    if(facep->getTexture() && facep->getTexture() != this && facep->getTexture()->getID() == mID)
    {
        mTextureList.push_back(facep->getTexture()); //a parcel media.
        return;
    }

    if(te && te->getID().notNull()) //should have a texture
    {
        LL_WARNS_ONCE() << "The face's texture " << te->getID() << " is not valid. Face must have a valid texture before media texture." << LL_ENDL;
        // This might break the object, but it likely isn't a 'recoverable' situation.
        LLViewerFetchedTexture* tex = LLViewerTextureManager::getFetchedTexture(te->getID());
        mTextureList.push_back(tex);
    }
}

//virtual
//void LLViewerMediaTexture::removeFace(U32 ch, LLFace* facep)
// [SL:KB] - Patch: Render-TextureToggle (Catznip-5.2)
void LLViewerMediaTexture::removeFace(U32 channel, LLFace* facep)
// [/SL:KB]
{
// [SL:KB] - Patch: Render-TextureToggle (Catznip-5.2)
    LLViewerTexture::removeFace(channel, facep);
// [/SL:KB]
//  LLViewerTexture::removeFace(ch, facep);

    const LLTextureEntry* te = facep->getTextureEntry();
    if(te && te->getID().notNull())
    {
        LLViewerTexture* tex = gTextureList.findImage(te->getID(), TEX_LIST_STANDARD);
        if(tex)
        {
            for(std::list< LLPointer<LLViewerTexture> >::iterator iter = mTextureList.begin();
                iter != mTextureList.end(); ++iter)
            {
                if(*iter == tex)
                {
// [SL:KB] - Patch: Render-TextureToggle (Catznip-5.2)
                    // Switching to the default texture results in clearing the media textures on all prims;
                    // a side-effect is that we loose out on the reference to the original (non-media)
                    // texture potentially letting it dissapear from memory if this was the only reference to it
                    // (which is harmless, it just means we'll need to grab it from the cache or refetch it but
                    // the LL - debug - code at the bottom of addFace/removeFace disagrees so we'll hang on
                    // to it (and then block readding it a seond time higher up)
                    if (facep->isDefaultTexture(channel))
                    {
                        return;
                    }
// [/SL:KB]
                    mTextureList.erase(iter); //decrease the reference number for tex by one.
                    return;
                }
            }

            std::vector<const LLTextureEntry*> te_list;

            for (U32 ch = 0; ch < 3; ++ch)
            {
            //
            //we have some trouble here: the texture of the face is changed.
            //we need to find the former texture, and remove it from the list to avoid memory leaking.

                llassert(mNumFaces[ch] <= mFaceList[ch].size());

                for(U32 j = 0; j < mNumFaces[ch]; j++)
                {
                    te_list.push_back(mFaceList[ch][j]->getTextureEntry());//all textures are in use.
                }
            }

            if (te_list.empty())
            {
                mTextureList.clear();
                return;
            }

            auto end = te_list.size();

            for(std::list< LLPointer<LLViewerTexture> >::iterator iter = mTextureList.begin();
                iter != mTextureList.end(); ++iter)
            {
                size_t i = 0;

                for(i = 0; i < end; i++)
                {
                    if(te_list[i] && te_list[i]->getID() == (*iter)->getID())//the texture is in use.
                    {
                        te_list[i] = NULL;
                        break;
                    }
                }
                if(i == end) //no hit for this texture, remove it.
                {
// [SL:KB] - Patch: Render-TextureToggle (Catznip-5.2)
                    // See above
                    if (facep->isDefaultTexture(channel))
                    {
                        return;
                    }
// [/SL:KB]
                    mTextureList.erase(iter); //decrease the reference number for tex by one.
                    return;
                }
            }
        }
    }

    //check if it is a parcel media
    for(std::list< LLPointer<LLViewerTexture> >::iterator iter = mTextureList.begin();
                iter != mTextureList.end(); ++iter)
    {
        if((*iter)->getID() == mID)
        {
            mTextureList.erase(iter); //decrease the reference number for tex by one.
            return;
        }
    }

    if(te && te->getID().notNull()) //should have a texture but none found
    {
        LL_ERRS() << "mTextureList texture reference number is corrupted. Texture id: " << te->getID() << " List size: " << (U32)mTextureList.size() << LL_ENDL;
    }
}

void LLViewerMediaTexture::stopPlaying()
{
    // Don't stop the media impl playing here -- this breaks non-inworld media (login screen, search, and media browser).
//  if(mMediaImplp)
//  {
//      mMediaImplp->stop();
//  }
    mIsPlaying = false;
}

void LLViewerMediaTexture::switchTexture(U32 ch, LLFace* facep)
{
    if(facep)
    {
        //check if another media is playing on this face.
        if(facep->getTexture() && facep->getTexture() != this
            && facep->getTexture()->getType() == LLViewerTexture::MEDIA_TEXTURE)
        {
            if(mID == facep->getTexture()->getID()) //this is a parcel media
            {
                return; //let the prim media win.
            }
        }

        if(mIsPlaying) //old textures switch to the media texture
        {
            facep->switchTexture(ch, this);
        }
        else //switch to old textures.
        {
            const LLTextureEntry* te = facep->getTextureEntry();
            if(te)
            {
                LLViewerTexture* tex = te->getID().notNull() ? gTextureList.findImage(te->getID(), TEX_LIST_STANDARD) : NULL;
                if(!tex && te->getID() != mID)//try parcel media.
                {
                    tex = gTextureList.findImage(mID, TEX_LIST_STANDARD);
                }
                if(!tex)
                {
                    tex = LLViewerFetchedTexture::sDefaultImagep;
                }
                facep->switchTexture(ch, tex);
            }
        }
    }
}

void LLViewerMediaTexture::setPlaying(bool playing)
{
    if(!mMediaImplp)
    {
        return;
    }
    if(!playing && !mIsPlaying)
    {
        return; //media is already off
    }

    if(playing == mIsPlaying && !mMediaImplp->isUpdated())
    {
        return; //nothing has changed since last time.
    }

    mIsPlaying = playing;
    if(mIsPlaying) //is about to play this media
    {
        if(findFaces())
        {
            //about to update all faces.
            mMediaImplp->setUpdated(false);
        }

        if(mMediaFaceList.empty())//no face pointing to this media
        {
            stopPlaying();
            return;
        }

        for(std::list< LLFace* >::iterator iter = mMediaFaceList.begin(); iter!= mMediaFaceList.end(); ++iter)
        {
            LLFace* facep = *iter;
            switchTexture(LLRender::DIFFUSE_MAP, facep);
        }
    }
    else //stop playing this media
    {
        U32 ch = LLRender::DIFFUSE_MAP;

        llassert(mNumFaces[ch] <= mFaceList[ch].size());
        for(U32 i = mNumFaces[ch]; i; i--)
        {
            switchTexture(ch, mFaceList[ch][i - 1]); //current face could be removed in this function.
        }
    }
    return;
}

//virtual
F32 LLViewerMediaTexture::getMaxVirtualSize()
{
    if(LLFrameTimer::getFrameCount() == mUpdateVirtualSizeTime)
    {
        return mMaxVirtualSize;
    }
    mUpdateVirtualSizeTime = LLFrameTimer::getFrameCount();

    if(!mMaxVirtualSizeResetCounter)
    {
        addTextureStats(0.f, false);//reset
    }

    if(mIsPlaying) //media is playing
    {
        for (U32 ch = 0; ch < LLRender::NUM_TEXTURE_CHANNELS; ++ch)
        {
            llassert(mNumFaces[ch] <= mFaceList[ch].size());
            for(U32 i = 0; i < mNumFaces[ch]; i++)
            {
                LLFace* facep = mFaceList[ch][i];
            if(facep->getDrawable()->isRecentlyVisible())
            {
                addTextureStats(facep->getVirtualSize());
            }
        }
    }
    }
    else //media is not in playing
    {
        findFaces();

        if(!mMediaFaceList.empty())
        {
            for(std::list< LLFace* >::iterator iter = mMediaFaceList.begin(); iter!= mMediaFaceList.end(); ++iter)
            {
                LLFace* facep = *iter;
                if(facep->getDrawable()->isRecentlyVisible())
                {
                    addTextureStats(facep->getVirtualSize());
                }
            }
        }
    }

    if(mMaxVirtualSizeResetCounter > 0)
    {
        mMaxVirtualSizeResetCounter--;
    }
    reorganizeFaceList();
    reorganizeVolumeList();

    return mMaxVirtualSize;
}
//----------------------------------------------------------------------------------------------
//end of LLViewerMediaTexture
//----------------------------------------------------------------------------------------------

//----------------------------------------------------------------------------------------------
//start of LLTexturePipelineTester
//----------------------------------------------------------------------------------------------
LLTexturePipelineTester::LLTexturePipelineTester() : LLMetricPerformanceTesterWithSession(sTesterName)
{
    addMetric("TotalBytesLoaded");
    addMetric("TotalBytesLoadedFromCache");
    addMetric("TotalBytesLoadedForLargeImage");
    addMetric("TotalBytesLoadedForSculpties");
    addMetric("StartFetchingTime");
    addMetric("TotalGrayTime");
    addMetric("TotalStablizingTime");
    addMetric("StartTimeLoadingSculpties");
    addMetric("EndTimeLoadingSculpties");

    addMetric("Time");
    addMetric("TotalBytesBound");
    addMetric("TotalBytesBoundForLargeImage");
    addMetric("PercentageBytesBound");

    mTotalBytesLoaded = (S32Bytes)0;
    mTotalBytesLoadedFromCache = (S32Bytes)0;
    mTotalBytesLoadedForLargeImage = (S32Bytes)0;
    mTotalBytesLoadedForSculpties = (S32Bytes)0;

    reset();
}

LLTexturePipelineTester::~LLTexturePipelineTester()
{
    LLViewerTextureManager::sTesterp = NULL;
}

void LLTexturePipelineTester::update()
{
    mLastTotalBytesUsed = mTotalBytesUsed;
    mLastTotalBytesUsedForLargeImage = mTotalBytesUsedForLargeImage;
    mTotalBytesUsed = (S32Bytes)0;
    mTotalBytesUsedForLargeImage = (S32Bytes)0;

    if(LLAppViewer::getTextureFetch()->getNumRequests() > 0) //fetching list is not empty
    {
        if(mPause)
        {
            //start a new fetching session
            reset();
            mStartFetchingTime = LLImageGL::sLastFrameTime;
            mPause = false;
        }

        //update total gray time
        if(mUsingDefaultTexture)
        {
            mUsingDefaultTexture = false;
            mTotalGrayTime = LLImageGL::sLastFrameTime - mStartFetchingTime;
        }

        //update the stablizing timer.
        updateStablizingTime();

        outputTestResults();
    }
    else if(!mPause)
    {
        //stop the current fetching session
        mPause = true;
        outputTestResults();
        reset();
    }
}

void LLTexturePipelineTester::reset()
{
    mPause = true;

    mUsingDefaultTexture = false;
    mStartStablizingTime = 0.0f;
    mEndStablizingTime = 0.0f;

    mTotalBytesUsed = (S32Bytes)0;
    mTotalBytesUsedForLargeImage = (S32Bytes)0;
    mLastTotalBytesUsed = (S32Bytes)0;
    mLastTotalBytesUsedForLargeImage = (S32Bytes)0;

    mStartFetchingTime = 0.0f;

    mTotalGrayTime = 0.0f;
    mTotalStablizingTime = 0.0f;

    mStartTimeLoadingSculpties = 1.0f;
    mEndTimeLoadingSculpties = 0.0f;
}

//virtual
void LLTexturePipelineTester::outputTestRecord(LLSD *sd)
{
    std::string currentLabel = getCurrentLabelName();
    (*sd)[currentLabel]["TotalBytesLoaded"]              = (LLSD::Integer)mTotalBytesLoaded.value();
    (*sd)[currentLabel]["TotalBytesLoadedFromCache"]     = (LLSD::Integer)mTotalBytesLoadedFromCache.value();
    (*sd)[currentLabel]["TotalBytesLoadedForLargeImage"] = (LLSD::Integer)mTotalBytesLoadedForLargeImage.value();
    (*sd)[currentLabel]["TotalBytesLoadedForSculpties"]  = (LLSD::Integer)mTotalBytesLoadedForSculpties.value();

    (*sd)[currentLabel]["StartFetchingTime"]             = (LLSD::Real)mStartFetchingTime;
    (*sd)[currentLabel]["TotalGrayTime"]                 = (LLSD::Real)mTotalGrayTime;
    (*sd)[currentLabel]["TotalStablizingTime"]           = (LLSD::Real)mTotalStablizingTime;

    (*sd)[currentLabel]["StartTimeLoadingSculpties"]     = (LLSD::Real)mStartTimeLoadingSculpties;
    (*sd)[currentLabel]["EndTimeLoadingSculpties"]       = (LLSD::Real)mEndTimeLoadingSculpties;

    (*sd)[currentLabel]["Time"]                          = LLImageGL::sLastFrameTime;
    (*sd)[currentLabel]["TotalBytesBound"]               = (LLSD::Integer)mLastTotalBytesUsed.value();
    (*sd)[currentLabel]["TotalBytesBoundForLargeImage"]  = (LLSD::Integer)mLastTotalBytesUsedForLargeImage.value();
    (*sd)[currentLabel]["PercentageBytesBound"]          = (LLSD::Real)(100.f * mLastTotalBytesUsed / mTotalBytesLoaded);
}

void LLTexturePipelineTester::updateTextureBindingStats(const LLViewerTexture* imagep)
{
    U32Bytes mem_size = imagep->getTextureMemory();
    mTotalBytesUsed += mem_size;

    if(MIN_LARGE_IMAGE_AREA <= (U32)(mem_size.value() / (U32)imagep->getComponents()))
    {
        mTotalBytesUsedForLargeImage += mem_size;
    }
}

void LLTexturePipelineTester::updateTextureLoadingStats(const LLViewerFetchedTexture* imagep, const LLImageRaw* raw_imagep, bool from_cache)
{
    U32Bytes data_size = (U32Bytes)raw_imagep->getDataSize();
    mTotalBytesLoaded += data_size;

    if(from_cache)
    {
        mTotalBytesLoadedFromCache += data_size;
    }

    if(MIN_LARGE_IMAGE_AREA <= (U32)(data_size.value() / (U32)raw_imagep->getComponents()))
    {
        mTotalBytesLoadedForLargeImage += data_size;
    }

    if(imagep->forSculpt())
    {
        mTotalBytesLoadedForSculpties += data_size;

        if(mStartTimeLoadingSculpties > mEndTimeLoadingSculpties)
        {
            mStartTimeLoadingSculpties = LLImageGL::sLastFrameTime;
        }
        mEndTimeLoadingSculpties = LLImageGL::sLastFrameTime;
    }
}

void LLTexturePipelineTester::updateGrayTextureBinding()
{
    mUsingDefaultTexture = true;
}

void LLTexturePipelineTester::setStablizingTime()
{
    if(mStartStablizingTime <= mStartFetchingTime)
    {
        mStartStablizingTime = LLImageGL::sLastFrameTime;
    }
    mEndStablizingTime = LLImageGL::sLastFrameTime;
}

void LLTexturePipelineTester::updateStablizingTime()
{
    if(mStartStablizingTime > mStartFetchingTime)
    {
        F32 t = mEndStablizingTime - mStartStablizingTime;

        if(t > F_ALMOST_ZERO && (t - mTotalStablizingTime) < F_ALMOST_ZERO)
        {
            //already stablized
            mTotalStablizingTime = LLImageGL::sLastFrameTime - mStartStablizingTime;

            //cancel the timer
            mStartStablizingTime = 0.f;
            mEndStablizingTime = 0.f;
        }
        else
        {
            mTotalStablizingTime = t;
        }
    }
    mTotalStablizingTime = 0.f;
}

//virtual
void LLTexturePipelineTester::compareTestSessions(llofstream* os)
{
    LLTexturePipelineTester::LLTextureTestSession* base_sessionp = dynamic_cast<LLTexturePipelineTester::LLTextureTestSession*>(mBaseSessionp);
    LLTexturePipelineTester::LLTextureTestSession* current_sessionp = dynamic_cast<LLTexturePipelineTester::LLTextureTestSession*>(mCurrentSessionp);
    if(!base_sessionp || !current_sessionp)
    {
        LL_ERRS() << "type of test session does not match!" << LL_ENDL;
    }

    //compare and output the comparison
    *os << llformat("%s\n", getTesterName().c_str());
    *os << llformat("AggregateResults\n");

    compareTestResults(os, "TotalGrayTime", base_sessionp->mTotalGrayTime, current_sessionp->mTotalGrayTime);
    compareTestResults(os, "TotalStablizingTime", base_sessionp->mTotalStablizingTime, current_sessionp->mTotalStablizingTime);
    compareTestResults(os, "StartTimeLoadingSculpties", base_sessionp->mStartTimeLoadingSculpties, current_sessionp->mStartTimeLoadingSculpties);
    compareTestResults(os, "TotalTimeLoadingSculpties", base_sessionp->mTotalTimeLoadingSculpties, current_sessionp->mTotalTimeLoadingSculpties);

    compareTestResults(os, "TotalBytesLoaded", base_sessionp->mTotalBytesLoaded, current_sessionp->mTotalBytesLoaded);
    compareTestResults(os, "TotalBytesLoadedFromCache", base_sessionp->mTotalBytesLoadedFromCache, current_sessionp->mTotalBytesLoadedFromCache);
    compareTestResults(os, "TotalBytesLoadedForLargeImage", base_sessionp->mTotalBytesLoadedForLargeImage, current_sessionp->mTotalBytesLoadedForLargeImage);
    compareTestResults(os, "TotalBytesLoadedForSculpties", base_sessionp->mTotalBytesLoadedForSculpties, current_sessionp->mTotalBytesLoadedForSculpties);

    *os << llformat("InstantResults\n");
    S32 size = llmin(base_sessionp->mInstantPerformanceListCounter, current_sessionp->mInstantPerformanceListCounter);
    for(S32 i = 0; i < size; i++)
    {
        *os << llformat("Time(B-T)-%.4f-%.4f\n", base_sessionp->mInstantPerformanceList[i].mTime, current_sessionp->mInstantPerformanceList[i].mTime);

        compareTestResults(os, "AverageBytesUsedPerSecond", base_sessionp->mInstantPerformanceList[i].mAverageBytesUsedPerSecond,
            current_sessionp->mInstantPerformanceList[i].mAverageBytesUsedPerSecond);

        compareTestResults(os, "AverageBytesUsedForLargeImagePerSecond", base_sessionp->mInstantPerformanceList[i].mAverageBytesUsedForLargeImagePerSecond,
            current_sessionp->mInstantPerformanceList[i].mAverageBytesUsedForLargeImagePerSecond);

        compareTestResults(os, "AveragePercentageBytesUsedPerSecond", base_sessionp->mInstantPerformanceList[i].mAveragePercentageBytesUsedPerSecond,
            current_sessionp->mInstantPerformanceList[i].mAveragePercentageBytesUsedPerSecond);
    }

    if(size < base_sessionp->mInstantPerformanceListCounter)
    {
        for(S32 i = size; i < base_sessionp->mInstantPerformanceListCounter; i++)
        {
            *os << llformat("Time(B-T)-%.4f- \n", base_sessionp->mInstantPerformanceList[i].mTime);

            *os << llformat(", AverageBytesUsedPerSecond, %d, N/A \n", base_sessionp->mInstantPerformanceList[i].mAverageBytesUsedPerSecond);
            *os << llformat(", AverageBytesUsedForLargeImagePerSecond, %d, N/A \n", base_sessionp->mInstantPerformanceList[i].mAverageBytesUsedForLargeImagePerSecond);
            *os << llformat(", AveragePercentageBytesUsedPerSecond, %.4f, N/A \n", base_sessionp->mInstantPerformanceList[i].mAveragePercentageBytesUsedPerSecond);
        }
    }
    else if(size < current_sessionp->mInstantPerformanceListCounter)
    {
        for(S32 i = size; i < current_sessionp->mInstantPerformanceListCounter; i++)
        {
            *os << llformat("Time(B-T)- -%.4f\n", current_sessionp->mInstantPerformanceList[i].mTime);

            *os << llformat(", AverageBytesUsedPerSecond, N/A, %d\n", current_sessionp->mInstantPerformanceList[i].mAverageBytesUsedPerSecond);
            *os << llformat(", AverageBytesUsedForLargeImagePerSecond, N/A, %d\n", current_sessionp->mInstantPerformanceList[i].mAverageBytesUsedForLargeImagePerSecond);
            *os << llformat(", AveragePercentageBytesUsedPerSecond, N/A, %.4f\n", current_sessionp->mInstantPerformanceList[i].mAveragePercentageBytesUsedPerSecond);
        }
    }
}

//virtual
LLMetricPerformanceTesterWithSession::LLTestSession* LLTexturePipelineTester::loadTestSession(LLSD* log)
{
    LLTexturePipelineTester::LLTextureTestSession* sessionp = new LLTexturePipelineTester::LLTextureTestSession();
    if(!sessionp)
    {
        return NULL;
    }

    F32 total_gray_time = 0.f;
    F32 total_stablizing_time = 0.f;
    F32 total_loading_sculpties_time = 0.f;

    F32 start_fetching_time = -1.f;
    F32 start_fetching_sculpties_time = 0.f;

    F32 last_time = 0.0f;
    S32 frame_count = 0;

    sessionp->mInstantPerformanceListCounter = 0;
    sessionp->mInstantPerformanceList.resize(128);
    sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedPerSecond = 0;
    sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedForLargeImagePerSecond = 0;
    sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAveragePercentageBytesUsedPerSecond = 0.f;
    sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mTime = 0.f;

    //load a session
    std::string currentLabel = getCurrentLabelName();
    bool in_log = (*log).has(currentLabel);
    while (in_log)
    {
        LLSD::String label = currentLabel;

        if(sessionp->mInstantPerformanceListCounter >= (S32)sessionp->mInstantPerformanceList.size())
        {
            sessionp->mInstantPerformanceList.resize(sessionp->mInstantPerformanceListCounter + 128);
        }

        //time
        F32 start_time = (F32)(*log)[label]["StartFetchingTime"].asReal();
        F32 cur_time   = (F32)(*log)[label]["Time"].asReal();
        if(start_time - start_fetching_time > F_ALMOST_ZERO) //fetching has paused for a while
        {
            sessionp->mTotalGrayTime += total_gray_time;
            sessionp->mTotalStablizingTime += total_stablizing_time;

            sessionp->mStartTimeLoadingSculpties = start_fetching_sculpties_time;
            sessionp->mTotalTimeLoadingSculpties += total_loading_sculpties_time;

            start_fetching_time = start_time;
            total_gray_time = 0.f;
            total_stablizing_time = 0.f;
            total_loading_sculpties_time = 0.f;
        }
        else
        {
            total_gray_time = (F32)(*log)[label]["TotalGrayTime"].asReal();
            total_stablizing_time = (F32)(*log)[label]["TotalStablizingTime"].asReal();

            total_loading_sculpties_time = (F32)(*log)[label]["EndTimeLoadingSculpties"].asReal() - (F32)(*log)[label]["StartTimeLoadingSculpties"].asReal();
            if(start_fetching_sculpties_time < 0.f && total_loading_sculpties_time > 0.f)
            {
                start_fetching_sculpties_time = (F32)(*log)[label]["StartTimeLoadingSculpties"].asReal();
            }
        }

        //total loaded bytes
        sessionp->mTotalBytesLoaded = (*log)[label]["TotalBytesLoaded"].asInteger();
        sessionp->mTotalBytesLoadedFromCache = (*log)[label]["TotalBytesLoadedFromCache"].asInteger();
        sessionp->mTotalBytesLoadedForLargeImage = (*log)[label]["TotalBytesLoadedForLargeImage"].asInteger();
        sessionp->mTotalBytesLoadedForSculpties = (*log)[label]["TotalBytesLoadedForSculpties"].asInteger();

        //instant metrics
        sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedPerSecond +=
            (*log)[label]["TotalBytesBound"].asInteger();
        sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedForLargeImagePerSecond +=
            (*log)[label]["TotalBytesBoundForLargeImage"].asInteger();
        sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAveragePercentageBytesUsedPerSecond +=
            (F32)(*log)[label]["PercentageBytesBound"].asReal();
        frame_count++;
        if(cur_time - last_time >= 1.0f)
        {
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedPerSecond /= frame_count;
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedForLargeImagePerSecond /= frame_count;
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAveragePercentageBytesUsedPerSecond /= frame_count;
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mTime = last_time;

            frame_count = 0;
            last_time = cur_time;
            sessionp->mInstantPerformanceListCounter++;
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedPerSecond = 0;
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAverageBytesUsedForLargeImagePerSecond = 0;
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mAveragePercentageBytesUsedPerSecond = 0.f;
            sessionp->mInstantPerformanceList[sessionp->mInstantPerformanceListCounter].mTime = 0.f;
        }
        // Next label
        incrementCurrentCount();
        currentLabel = getCurrentLabelName();
        in_log = (*log).has(currentLabel);
    }

    sessionp->mTotalGrayTime += total_gray_time;
    sessionp->mTotalStablizingTime += total_stablizing_time;

    if(sessionp->mStartTimeLoadingSculpties < 0.f)
    {
        sessionp->mStartTimeLoadingSculpties = start_fetching_sculpties_time;
    }
    sessionp->mTotalTimeLoadingSculpties += total_loading_sculpties_time;

    return sessionp;
}

LLTexturePipelineTester::LLTextureTestSession::LLTextureTestSession()
{
    reset();
}
LLTexturePipelineTester::LLTextureTestSession::~LLTextureTestSession()
{
}
void LLTexturePipelineTester::LLTextureTestSession::reset()
{
    mTotalGrayTime = 0.0f;
    mTotalStablizingTime = 0.0f;

    mStartTimeLoadingSculpties = 0.0f;
    mTotalTimeLoadingSculpties = 0.0f;

    mTotalBytesLoaded = 0;
    mTotalBytesLoadedFromCache = 0;
    mTotalBytesLoadedForLargeImage = 0;
    mTotalBytesLoadedForSculpties = 0;

    mInstantPerformanceListCounter = 0;
}
//----------------------------------------------------------------------------------------------
//end of LLTexturePipelineTester
//----------------------------------------------------------------------------------------------

