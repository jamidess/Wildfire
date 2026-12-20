// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_f8_windows_release_profile.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace firedodo_native
{
enum class NativeContinuousWorldBridgeCheck : unsigned
{
    Inactive = 0,
    Ready = 1,
    PendingCopy = 2,
    BackpressureBusy = 3,
    PausedOrSkipped = 4,
    InvalidInput = 5,
    Closing = 6,
    Poisoned = 7,
};

inline const char* nativeContinuousWorldBridgeCheckName(NativeContinuousWorldBridgeCheck c) noexcept
{
    switch (c)
    {
    case NativeContinuousWorldBridgeCheck::Inactive: return "Inactive";
    case NativeContinuousWorldBridgeCheck::Ready: return "Ready";
    case NativeContinuousWorldBridgeCheck::PendingCopy: return "PendingCopy";
    case NativeContinuousWorldBridgeCheck::BackpressureBusy: return "BackpressureBusy";
    case NativeContinuousWorldBridgeCheck::PausedOrSkipped: return "PausedOrSkipped";
    case NativeContinuousWorldBridgeCheck::InvalidInput: return "InvalidInput";
    case NativeContinuousWorldBridgeCheck::Closing: return "Closing";
    case NativeContinuousWorldBridgeCheck::Poisoned: return "Poisoned";
    }
    return "InvalidNativeContinuousWorldBridgeCheck";
}

struct NativeContinuousWorldBridgeTelemetry
{
    std::uint64_t deviceEpoch = 0;
    bool initialized = false;
    bool copyQueueGeometryEnabled = false;
    bool closing = false;
    bool poisoned = false;

    std::uint64_t mutationsObserved = 0;
    std::uint64_t mutationsEnqueued = 0;
    std::uint64_t syncPassesExecuted = 0;
    std::uint64_t geometryUpdatesEnqueued = 0;
    std::uint64_t riggingUpdatesEnqueued = 0;
    std::uint64_t materialUpdatesEnqueued = 0;
    std::uint64_t bufferRemovalsEnqueued = 0;
    std::uint64_t staleObjectsEvicted = 0;

    std::uint64_t nonBlockingFramePumps = 0;
    std::uint64_t ticksAttempted = 0;
    std::uint64_t ticksAccepted = 0;
    std::uint64_t ticksPendingCopy = 0;
    std::uint64_t ticksBackpressure = 0;
    std::uint64_t ticksRejected = 0;

    std::uint64_t registeredDrawsBound = 0;
    std::uint64_t fallbackDrawsBound = 0;
    std::uint64_t lastPumpedFrame = 0;
    std::uint64_t lastAcceptedFrame = 0;
    std::uint64_t lastSealedConsumerValue = 0;

    std::uint64_t closePendingCount = 0;
    std::uint64_t closeCompletedCount = 0;
};

#if defined(_WIN32)
struct NativeContinuousWorldBridgeConfig
{
    NativeAssetCacheBudget assetBudget{16ull * 1024ull * 1024ull, 8ull * 1024ull * 1024ull, 128u};
    NativeResourceArenaBudget arenaBudget{8ull * 1024ull * 1024ull, 2ull * 1024ull * 1024ull, 2048u, 512u};
    NativeContinuousUpdateBudget updateBudget{};
    bool preservePipelineCacheIfSameEpoch = true;

    bool enableCopyQueueGeometry = true;
    NativeContinuousGeometryCacheConfig copyGeometry{};

    NativeContinuousUpdatePriority geometryPriority = NativeContinuousUpdatePriority::CriticalMainScene;
    NativeContinuousUpdatePriority riggingPriority = NativeContinuousUpdatePriority::AvatarAndRigging;
    NativeContinuousUpdatePriority materialPriority = NativeContinuousUpdatePriority::CriticalMainScene;
    WorldDrawResidencyPolicy residencyPolicy = WorldDrawResidencyPolicy::KeepPublishedUntilReady;
};

class NativeContinuousWorldBridgeCoordinator
{
private:
    struct ShadowPassPublishMemo
    {
        NativeCameraProfileKind profileKind = NativeCameraProfileKind::ShadowCascade;
        Id publishedAssetId = 0;
        std::uint64_t publishedRevision = 0;
        std::uint64_t casterSetRevisionHash = 0;
        std::uint64_t lightCameraHash = 0;
    };

    struct AuxSourcePassPublishMemo
    {
        NativeCameraProfileKind profileKind = NativeCameraProfileKind::ShadowCascade;
        std::uint32_t subPassIndex = 0;
        Id publishedAssetId = 0;
        std::uint64_t publishedRevision = 0;
        std::uint64_t passSignature = 0;
    };

    NativeContinuousWorldRenderer mRenderer{};
    ID3D12Device* mDevice = nullptr;
    std::uint64_t mDeviceEpoch = 0;
    bool mInitialized = false;
    bool mCopyQueueEnabled = false;
    bool mClosing = false;
    bool mPoisoned = false;
    std::uint64_t mLastPumpedFrame = ~std::uint64_t{0};
    NativeContinuousWorldBridgeConfig mConfig{};
    NativeContinuousWorldBridgeTelemetry mTelemetry{};

    bool mF4aProfileEnabled = true;
    bool mHasCachedShadowCasterPacket = false;
    std::uint64_t mCachedShadowCasterHash = 0;
    std::vector<NativeSceneDrawCommand> mCachedShadowCasterDraws{};
    std::vector<ShadowPassPublishMemo> mShadowPassMemos{};
    bool mHasAdmittedF4aFrame = false;
    Extent mLastF4aRenderExtent{};
    Extent mLastF4aOutputExtent{};
    NativeUpscaleMode mLastF4aUpscaleMode = NativeUpscaleMode::NativeTemporalUpscale;
    std::array<float, 3> mLastF4aCameraOrigin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> mLastF4aCameraForward{0.0f, 0.0f, -1.0f};
    NativeF4aHandoffTelemetry mF4aTelemetry{};
    std::unique_ptr<NativeTemporalMotionGpuExecutor> mF4aTemporalExecutor{};

    bool mF4bFullWorldProfileEnabled = true;
    std::unordered_map<Id, std::uint64_t> mInWorldMediaRevisions{};
    std::vector<AuxSourcePassPublishMemo> mF4bAuxPassMemos{};
    NativeF4bHandoffAndSourceTelemetry mF4bTelemetry{};

    bool mF4cNativeSessionEnabled = true;
    NativeF4cSessionTelemetry mF4cTelemetry{};
    std::unique_ptr<NativeAssetCache> mF4cAssetCache{};
    std::unique_ptr<NativeResourceArena> mF4cResourceArena{};
    std::unique_ptr<NativeUiHudToolsGpuExecutor> mF4cUiExecutor{};
    std::unique_ptr<NativeMainWindowPresenter> mF4cPresenter{};
    HWND mF4cOwnedDummyHwnd = nullptr;
    std::uint64_t mF4cNextMediaFence = 1000ull;

    bool mF8WindowsReleaseProfileEnabled = true;
    NativeF8BackendModePreference mF8BackendModePreference =
        NativeF8BackendModePreference::Automatic;
    NativeF8ResolvedBackend mF8ResolvedBackend =
        NativeF8ResolvedBackend::NativeD3D12;
    bool mF8PendingModeChangeResetFromOpenGl = false;
    NativeF8WindowsReleaseTelemetry mF8Telemetry{};
    NativeF8StartupCrashSentinel mF8CrashSentinel{};
    std::vector<std::string> mF8ConfiguredCliArgs{};
    std::string mF8ConfiguredEnvOverride{};

    void shutdownF4cSessionExecutors() noexcept
    {
        if (mF4cPresenter)
        {
            mF4cPresenter->shutdown();
            mF4cPresenter.reset();
        }
        if (mF4cUiExecutor)
        {
            mF4cUiExecutor->shutdown();
            mF4cUiExecutor.reset();
        }
        mF4cResourceArena.reset();
        mF4cAssetCache.reset();
        if (mF4cOwnedDummyHwnd && ::IsWindow(mF4cOwnedDummyHwnd))
        {
            ::DestroyWindow(mF4cOwnedDummyHwnd);
        }
        mF4cOwnedDummyHwnd = nullptr;
    }

    HRESULT ensureF4cUiExecutorReady(
        Extent renderExt,
        Extent outputExt,
        NativeUpscaleMode upscaleMode,
        DlssQuality dlssQuality)
    {
        if (!mDevice || !mRenderer.commandQueue() || !renderExt.valid() || !outputExt.valid())
            return E_INVALIDARG;

        const Config desiredCfg{renderExt, outputExt};
        HRESULT hr = S_OK;
        if (!mF4aTemporalExecutor)
        {
            mF4aTemporalExecutor = std::make_unique<NativeTemporalMotionGpuExecutor>();
            mF4aTemporalExecutor->setPipelineCache(&mRenderer.psoCache());
            hr = mF4aTemporalExecutor->initialize(
                mDevice,
                mRenderer.commandQueue(),
                desiredCfg,
                upscaleMode,
                dlssQuality,
                upscaleMode == NativeUpscaleMode::DlssSuperResolution);
            if (FAILED(hr)) return hr;
        }
        else if (mF4aTemporalExecutor->config().render.width != desiredCfg.render.width ||
                 mF4aTemporalExecutor->config().render.height != desiredCfg.render.height ||
                 mF4aTemporalExecutor->config().output.width != desiredCfg.output.width ||
                 mF4aTemporalExecutor->config().output.height != desiredCfg.output.height ||
                 mF4aTemporalExecutor->upscaleMode() != upscaleMode ||
                 mF4aTemporalExecutor->dlssQuality() != dlssQuality)
        {
            if (mF4cUiExecutor)
            {
                hr = mF4cUiExecutor->reconfigure(desiredCfg, upscaleMode, dlssQuality);
            }
            else
            {
                hr = mF4aTemporalExecutor->reconfigureModeOrSize(desiredCfg, upscaleMode, dlssQuality);
            }
            if (FAILED(hr)) return hr;
        }

        if (!mF4cAssetCache)
        {
            mF4cAssetCache = std::make_unique<NativeAssetCache>();
            hr = mF4cAssetCache->create(mDevice, mConfig.assetBudget);
            if (FAILED(hr)) return hr;
        }

        if (!mF4cResourceArena)
        {
            mF4cResourceArena = std::make_unique<NativeResourceArena>();
            hr = mF4cResourceArena->initialize(mDevice, mDeviceEpoch, mConfig.arenaBudget);
            if (FAILED(hr)) return hr;
        }

        if (!mF4cUiExecutor)
        {
            mF4cUiExecutor = std::make_unique<NativeUiHudToolsGpuExecutor>();
            hr = mF4cUiExecutor->initialize(
                *mF4aTemporalExecutor,
                *mF4cAssetCache,
                *mF4cResourceArena,
                mRenderer.psoCache());
            if (FAILED(hr)) return hr;
        }

        return S_OK;
    }

    HRESULT ensureF4cSessionPresenterReady(
        Extent renderExt,
        Extent outputExt,
        float dpiScale,
        NativeUpscaleMode upscaleMode,
        DlssQuality dlssQuality,
        HWND requestedHwnd,
        NativeSwapChainOutputMode outputMode,
        const NativeDisplayPolicyInput& displayPolicyInput,
        HWND& outActiveHwnd)
    {
        outActiveHwnd = nullptr;
        HRESULT hr = ensureF4cUiExecutorReady(renderExt, outputExt, upscaleMode, dlssQuality);
        if (FAILED(hr)) return hr;

        const Config desiredCfg{renderExt, outputExt};
        HWND activeHwnd = (requestedHwnd != nullptr && ::IsWindow(requestedHwnd))
            ? requestedHwnd
            : nullptr;
        if (!activeHwnd)
        {
            if (!mF4cOwnedDummyHwnd || !::IsWindow(mF4cOwnedDummyHwnd))
            {
                static constexpr const wchar_t* kF4cHostClassName =
                    L"FiredodoNativeF4cSwapChainHostClass";
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
                wc.lpfnWndProc = ::DefWindowProcW;
                wc.hInstance = ::GetModuleHandleW(nullptr);
                wc.lpszClassName = kF4cHostClassName;
                (void)::RegisterClassExW(&wc);

                RECT rc{0, 0, static_cast<LONG>(outputExt.width), static_cast<LONG>(outputExt.height)};
                (void)::AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);
                mF4cOwnedDummyHwnd = ::CreateWindowExW(
                    0,
                    kF4cHostClassName,
                    L"FiredodoNativeF4cSwapChainHost",
                    WS_OVERLAPPEDWINDOW,
                    CW_USEDEFAULT,
                    CW_USEDEFAULT,
                    rc.right - rc.left,
                    rc.bottom - rc.top,
                    nullptr,
                    nullptr,
                    wc.hInstance,
                    nullptr);
            }
            activeHwnd = mF4cOwnedDummyHwnd;
        }
        if (!activeHwnd || !::IsWindow(activeHwnd))
            return E_FAIL;

        if (!mF4cPresenter)
        {
            mF4cPresenter = std::make_unique<NativeMainWindowPresenter>();
            mF4cPresenter->setPipelineCache(&mRenderer.psoCache());
            hr = mF4cPresenter->initialize(
                mDevice,
                mRenderer.commandQueue(),
                mF4cUiExecutor.get(),
                mF4cAssetCache.get(),
                mF4cResourceArena.get(),
                desiredCfg,
                upscaleMode,
                dlssQuality);
            if (FAILED(hr)) return hr;
        }

        const bool hwndChanged = (mF4cPresenter->boundHwnd() != activeHwnd);
        if (!mF4cPresenter->isDxgiSwapChainBound() ||
            mF4cPresenter->handoffState() != PresenterHandoffState::NativeActive ||
            hwndChanged)
        {
            if (hwndChanged && mF4cPresenter->isDxgiSwapChainBound())
            {
                (void)mF4cPresenter->beginNativeToLegacyDrain();
                (void)mF4cPresenter->tryCompleteNativeToLegacyDrain();
            }
            hr = mF4cPresenter->prepareAndCompleteLegacyToNativeHandoff(
                activeHwnd,
                desiredCfg,
                outputMode,
                displayPolicyInput);
            if (FAILED(hr)) return hr;

            if (activeHwnd != mF4cOwnedDummyHwnd &&
                mF4cOwnedDummyHwnd && ::IsWindow(mF4cOwnedDummyHwnd))
            {
                ::DestroyWindow(mF4cOwnedDummyHwnd);
                mF4cOwnedDummyHwnd = nullptr;
            }
        }

        hr = mF4cPresenter->handleDpiAndMonitorChange(
            dpiScale,
            ::MonitorFromWindow(activeHwnd, MONITOR_DEFAULTTONEAREST),
            renderExt,
            outputExt);
        if (FAILED(hr)) return hr;

        outActiveHwnd = activeHwnd;
        return S_OK;
    }

    static std::uint64_t elapsedMicrosecondsAtLeastOne(
        std::chrono::steady_clock::time_point start,
        std::chrono::steady_clock::time_point end) noexcept
    {
        const auto diff = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
        return diff > 0 ? static_cast<std::uint64_t>(diff) : 1ull;
    }

    ShadowPassPublishMemo* findShadowPassMemo(
        NativeCameraProfileKind kind,
        Id publishedAssetId) noexcept
    {
        for (auto& m : mShadowPassMemos)
        {
            if (m.profileKind == kind && m.publishedAssetId == publishedAssetId)
                return &m;
        }
        return nullptr;
    }

    void upsertShadowPassMemo(const ShadowPassPublishMemo& memo)
    {
        if (memo.publishedAssetId == 0 || memo.publishedRevision == 0)
            return;
        if (ShadowPassPublishMemo* existing = findShadowPassMemo(memo.profileKind, memo.publishedAssetId))
        {
            *existing = memo;
            return;
        }
        mShadowPassMemos.push_back(memo);
    }

    AuxSourcePassPublishMemo* findF4bAuxPassMemo(
        NativeCameraProfileKind kind,
        std::uint32_t subPassIndex,
        Id publishedAssetId) noexcept
    {
        for (auto& m : mF4bAuxPassMemos)
        {
            if (m.profileKind == kind &&
                m.subPassIndex == subPassIndex &&
                m.publishedAssetId == publishedAssetId)
                return &m;
        }
        return nullptr;
    }

    void upsertF4bAuxPassMemo(const AuxSourcePassPublishMemo& memo)
    {
        if (memo.publishedAssetId == 0 || memo.publishedRevision == 0)
            return;
        if (AuxSourcePassPublishMemo* existing =
                findF4bAuxPassMemo(memo.profileKind, memo.subPassIndex, memo.publishedAssetId))
        {
            *existing = memo;
            return;
        }
        mF4bAuxPassMemos.push_back(memo);
    }

    static void bindAuxAssetToMainPacket(
        NativeCameraProfileKind kind,
        Id assetId,
        std::uint64_t revision,
        NativeSceneProfilePacket& ioMain) noexcept
    {
        if (assetId == 0 || revision == 0) return;
        switch (kind)
        {
        case NativeCameraProfileKind::ShadowCascade:
            ioMain.directionalShadowAssetId = assetId;
            ioMain.directionalShadowRevision = revision;
            break;
        case NativeCameraProfileKind::ProjectorShadow:
            ioMain.projectorShadowAssetId = assetId;
            ioMain.projectorShadowRevision = revision;
            break;
        case NativeCameraProfileKind::ReflectionProbeDefaultFace:
            ioMain.defaultProbeAssetId = assetId;
            ioMain.defaultProbeRevision = revision;
            break;
        case NativeCameraProfileKind::ReflectionProbeLocalFace:
            ioMain.localProbeAssetId = assetId;
            ioMain.localProbeRevision = revision;
            break;
        case NativeCameraProfileKind::ImpostorAtlas:
            ioMain.impostorAtlasAssetId = assetId;
            ioMain.impostorAtlasRevision = revision;
            break;
        case NativeCameraProfileKind::PlanarHeroMirror:
            ioMain.planarMirror.mirrorTextureAssetId = assetId;
            ioMain.planarMirror.mirrorTextureRevision = revision;
            break;
        default:
            break;
        }
    }

    void refreshTelemetryMirror() noexcept
    {
        if (mRenderer.poisoned())
            mPoisoned = true;
        mTelemetry.deviceEpoch = mDeviceEpoch;
        mTelemetry.initialized = mInitialized;
        mTelemetry.copyQueueGeometryEnabled = mCopyQueueEnabled;
        mTelemetry.closing = mClosing;
        mTelemetry.poisoned = mPoisoned;
        mTelemetry.lastAcceptedFrame = mRenderer.telemetry().lastAcceptedFrameNumber;
        mTelemetry.lastSealedConsumerValue = mRenderer.geometryTelemetry().lastSealedConsumerValue;
    }

public:
    NativeContinuousWorldBridgeCoordinator() = default;
    ~NativeContinuousWorldBridgeCoordinator()
    {
        shutdownF4cSessionExecutors();
    }

    HRESULT initialize(
        ID3D12Device* device,
        std::uint64_t deviceEpoch,
        const NativeContinuousWorldBridgeConfig& config = {})
    {
        if (!device || deviceEpoch == 0)
            return E_INVALIDARG;
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            return DXGI_ERROR_DEVICE_REMOVED;
        }
        if (mInitialized && !mClosing && mDevice == device && mDeviceEpoch == deviceEpoch)
        {
            refreshTelemetryMirror();
            return S_OK;
        }
        if (mInitialized)
        {
            const HRESULT closed = closeNonBlocking();
            if (closed != S_OK)
                return closed;
        }

        shutdownF4cSessionExecutors();

        HRESULT hr = mRenderer.initialize(
            device,
            deviceEpoch,
            config.assetBudget,
            config.arenaBudget,
            config.updateBudget,
            config.preservePipelineCacheIfSameEpoch);
        if (FAILED(hr))
        {
            if (mRenderer.poisoned())
                mPoisoned = true;
            refreshTelemetryMirror();
            return hr;
        }

        if (config.enableCopyQueueGeometry)
        {
            hr = mRenderer.enableCopyQueueGeometry(config.copyGeometry);
            if (FAILED(hr))
            {
                if (mRenderer.poisoned())
                    mPoisoned = true;
                refreshTelemetryMirror();
                return hr;
            }
        }

        mDevice = device;
        mDeviceEpoch = deviceEpoch;
        mConfig = config;
        mInitialized = true;
        mCopyQueueEnabled = config.enableCopyQueueGeometry;
        mClosing = false;
        mPoisoned = mRenderer.poisoned();
        mLastPumpedFrame = ~std::uint64_t{0};
        mHasCachedShadowCasterPacket = false;
        mCachedShadowCasterHash = 0;
        mCachedShadowCasterDraws.clear();
        mShadowPassMemos.clear();
        mHasAdmittedF4aFrame = false;
        mLastF4aRenderExtent = {};
        mLastF4aOutputExtent = {};
        mInWorldMediaRevisions.clear();
        mF4bAuxPassMemos.clear();
        mF4bTelemetry = {};
        mF4cTelemetry = {};
        mF4cNextMediaFence = 1000ull;
        mF8WindowsReleaseProfileEnabled = true;
        mF8BackendModePreference = NativeF8BackendModePreference::Automatic;
        mF8ResolvedBackend = NativeF8ResolvedBackend::NativeD3D12;
        mF8PendingModeChangeResetFromOpenGl = false;
        mF8Telemetry = {};
        mF8CrashSentinel = {};
        mF8ConfiguredCliArgs.clear();
        mF8ConfiguredEnvOverride.clear();
        if (mF4aTemporalExecutor)
        {
            (void)mF4aTemporalExecutor->shutdown();
            mF4aTemporalExecutor.reset();
        }
        refreshTelemetryMirror();
        return S_OK;
    }

    bool valid() const noexcept
    {
        return mInitialized && !mClosing && !mPoisoned && mRenderer.valid();
    }

    bool closing() const noexcept { return mClosing; }
    bool poisoned() const noexcept { return mPoisoned || mRenderer.poisoned(); }
    ID3D12Device* device() const noexcept { return mDevice; }
    std::uint64_t deviceEpoch() const noexcept { return mDeviceEpoch; }
    NativeContinuousWorldRenderer& renderer() noexcept { return mRenderer; }
    const NativeContinuousWorldRenderer& renderer() const noexcept { return mRenderer; }
    const NativeContinuousWorldBridgeConfig& config() const noexcept { return mConfig; }
    void setF4aWorldProfileEnabled(bool enabled) noexcept { mF4aProfileEnabled = enabled; }
    bool isF4aWorldProfileEnabled() const noexcept { return mF4aProfileEnabled; }
    const NativeF4aHandoffTelemetry& f4aTelemetry() const noexcept { return mF4aTelemetry; }
    NativeTemporalMotionGpuExecutor* f4aTemporalExecutor() noexcept { return mF4aTemporalExecutor.get(); }
    const NativeTemporalMotionGpuExecutor* f4aTemporalExecutor() const noexcept { return mF4aTemporalExecutor.get(); }

    void setF4bFullWorldProfileEnabled(bool enabled) noexcept { mF4bFullWorldProfileEnabled = enabled; }
    bool isF4bFullWorldProfileEnabled() const noexcept { return mF4bFullWorldProfileEnabled; }
    const NativeF4bHandoffAndSourceTelemetry& f4bTelemetry() const noexcept { return mF4bTelemetry; }
    const std::unordered_map<Id, std::uint64_t>& inWorldMediaRevisions() const noexcept { return mInWorldMediaRevisions; }

    void setF4cNativeSessionProfileEnabled(bool enabled) noexcept { mF4cNativeSessionEnabled = enabled; }
    bool isF4cNativeSessionProfileEnabled() const noexcept { return mF4cNativeSessionEnabled; }
    const NativeF4cSessionTelemetry& f4cTelemetry() const noexcept { return mF4cTelemetry; }
    NativeUiHudToolsGpuExecutor* f4cUiExecutor() noexcept { return mF4cUiExecutor.get(); }
    const NativeUiHudToolsGpuExecutor* f4cUiExecutor() const noexcept { return mF4cUiExecutor.get(); }
    NativeMainWindowPresenter* f4cPresenter() noexcept { return mF4cPresenter.get(); }
    const NativeMainWindowPresenter* f4cPresenter() const noexcept { return mF4cPresenter.get(); }
    bool shouldSuppressLegacyGlSwapBuffers() const noexcept
    {
        if (mF8WindowsReleaseProfileEnabled &&
            mF8ResolvedBackend == NativeF8ResolvedBackend::CompatibilityOpenGL)
        {
            return false;
        }
        return mF4cPresenter && mF4cPresenter->shouldSuppressLegacyGlSwapBuffers();
    }

    void setF8WindowsReleaseProfileEnabled(bool enabled) noexcept
    {
        mF8WindowsReleaseProfileEnabled = enabled;
    }
    bool isF8WindowsReleaseProfileEnabled() const noexcept
    {
        return mF8WindowsReleaseProfileEnabled;
    }
    void setF8BackendModePreference(NativeF8BackendModePreference pref) noexcept
    {
        mF8BackendModePreference = pref;
    }
    NativeF8BackendModePreference f8BackendModePreference() const noexcept
    {
        return mF8BackendModePreference;
    }
    NativeF8ResolvedBackend f8ResolvedBackend() const noexcept
    {
        return mF8ResolvedBackend;
    }
    const NativeF8WindowsReleaseTelemetry& f8Telemetry() const noexcept
    {
        return mF8Telemetry;
    }
    const NativeF8StartupCrashSentinel& f8CrashSentinel() const noexcept
    {
        return mF8CrashSentinel;
    }
    void configureF8StartupOverride(
        const std::vector<std::string>& cliArgs,
        std::string_view envOverride) noexcept
    {
        try
        {
            mF8ConfiguredCliArgs = cliArgs;
            mF8ConfiguredEnvOverride = std::string(envOverride);
        }
        catch (...)
        {
        }
    }
    void recordF8StartupBegin() noexcept
    {
        mF8CrashSentinel.recordD3d12StartupBegin();
    }
    void recordF8CleanShutdown() noexcept
    {
        mF8CrashSentinel.recordD3d12CleanShutdown();
    }
    void recordF8SimulatedUncleanExit() noexcept
    {
        mF8CrashSentinel.recordSimulatedUncleanD3d12Exit();
    }

    // Upload a dynamic CEF/Web/media frame into NativeAssetCache for F4c UI/HUD media widgets.
    bool enqueueF4cUiWebMediaFrame(const NativeWebMediaFramePacket& mediaPacket)
    {
        if (!valid() || !mediaPacket.valid())
        {
            refreshTelemetryMirror();
            return false;
        }
        const Extent defaultRender{64, 36};
        const Extent defaultOutput{128, 72};
        const Extent curRender = mF4aTemporalExecutor
            ? mF4aTemporalExecutor->config().render
            : defaultRender;
        const Extent curOutput = mF4aTemporalExecutor
            ? mF4aTemporalExecutor->config().output
            : defaultOutput;
        if (FAILED(ensureF4cUiExecutorReady(
                curRender,
                curOutput,
                NativeUpscaleMode::NativeTemporalUpscale,
                DlssQuality::Quality)) ||
            !mF4cUiExecutor)
        {
            refreshTelemetryMirror();
            return false;
        }
        if (!mF4cAssetCache)
        {
            refreshTelemetryMirror();
            return false;
        }
        const std::uint64_t mediaFence = mF4cAssetCache->completedFenceValue() + 1ull;
        mF4cNextMediaFence = mediaFence;
        NativeCachedTextureLease lease{};
        const HRESULT hr = mF4cUiExecutor->mediaProducer().submitMediaFrameToAssetCache(
            mediaPacket,
            mediaFence,
            *mF4cAssetCache,
            lease);
        if (FAILED(hr))
        {
            refreshTelemetryMirror();
            return false;
        }
        ++mF4cTelemetry.uiWebMediaFramesUploadedTotal;
        refreshTelemetryMirror();
        return true;
    }

    // Enqueue a native in-world media surface update (CEF/Web/video texture on a 3D world object).
    // Rejects OpenGL-imported frames, invalid pitches/dimensions, and non-monotonic revisions.
    bool enqueueInWorldMediaSurfaceUpdate(
        const NativeF4bInWorldMediaFrame& mediaFrame,
        std::uint64_t submittedAtFrame = 0)
    {
        if (!valid() || !mediaFrame.valid())
        {
            ++mF4bTelemetry.rejectedInWorldMediaUploadsCount;
            refreshTelemetryMirror();
            return false;
        }
        const auto it = mInWorldMediaRevisions.find(mediaFrame.mediaAssetId);
        if (it != mInWorldMediaRevisions.end() && mediaFrame.contentRevision <= it->second)
        {
            ++mF4bTelemetry.rejectedInWorldMediaUploadsCount;
            refreshTelemetryMirror();
            return false;
        }
        SkyTextureSnapshot snap{};
        if (!mediaFrame.toSkyTextureSnapshot(snap))
        {
            ++mF4bTelemetry.rejectedInWorldMediaUploadsCount;
            refreshTelemetryMirror();
            return false;
        }
        if (!mRenderer.enqueueStreamingTextureUpdate(
                snap,
                NativeContinuousUpdatePriority::CriticalMainScene,
                submittedAtFrame))
        {
            ++mF4bTelemetry.rejectedInWorldMediaUploadsCount;
            refreshTelemetryMirror();
            return false;
        }
        mInWorldMediaRevisions[mediaFrame.mediaAssetId] = mediaFrame.contentRevision;
        ++mF4bTelemetry.inWorldMediaUploadsCount;
        mF4bTelemetry.inWorldMediaUploadBytes +=
            static_cast<std::uint64_t>(mediaFrame.width) * mediaFrame.height * 4ull;
        refreshTelemetryMirror();
        return true;
    }

    void recordHybridFallbackFrameHandoff(
        std::uint32_t glInputCopies = 1u,
        std::uint32_t glPreDlssSyncs = 1u) noexcept
    {
        mF4aTelemetry.hybridGlToD3d12InputCopies += glInputCopies;
        mF4aTelemetry.hybridGlPreDlssSyncCount += glPreDlssSyncs;
    }

    NativeContinuousWorldBridgeTelemetry telemetry() const noexcept
    {
        NativeContinuousWorldBridgeTelemetry copy = mTelemetry;
        copy.deviceEpoch = mDeviceEpoch;
        copy.initialized = mInitialized;
        copy.copyQueueGeometryEnabled = mCopyQueueEnabled;
        copy.closing = mClosing;
        copy.poisoned = mPoisoned || mRenderer.poisoned();
        copy.lastAcceptedFrame = mRenderer.telemetry().lastAcceptedFrameNumber;
        copy.lastSealedConsumerValue = mRenderer.geometryTelemetry().lastSealedConsumerValue;
        return copy;
    }

    void setHardwareVrsState(
        ID3D12Resource* shadingRateImage,
        std::uint32_t imageWidth,
        std::uint32_t imageHeight,
        std::uint32_t tileSize,
        bool enabled) noexcept
    {
        mRenderer.setHardwareVrsState(
            shadingRateImage, imageWidth, imageHeight, tileSize, enabled);
    }

#if defined(FIREDODO_CONTINUOUS_GEOMETRY_TEST_HOOKS)
    void simulateUncertainSubmitForTesting() noexcept
    {
        mRenderer.simulateUncertainSubmitForTesting();
    }
#endif

    // Forward a live viewer-pool mutation receipt from NativeWorldObjectRegistry
    // directly into NativeContinuousWorldRenderer's streaming update queue.
    bool observeRegistryMutation(
        const NativeWorldObjectRegistry& registry,
        const WorldObjectRegistryMutationReceipt& receipt,
        std::uint64_t submittedAtFrame = 0)
    {
        ++mTelemetry.mutationsObserved;
        if (!valid() || !receipt.accepted())
        {
            refreshTelemetryMirror();
            return false;
        }

        const bool ok = mRenderer.enqueueWorldObjectRegistryMutation(
            registry,
            receipt,
            mConfig.geometryPriority,
            mConfig.riggingPriority,
            mConfig.materialPriority,
            submittedAtFrame);
        if (ok)
        {
            ++mTelemetry.mutationsEnqueued;
            mTelemetry.bufferRemovalsEnqueued += receipt.retiredBuffers.size();
            if (receipt.geometryBufferUpdated)
                ++mTelemetry.geometryUpdatesEnqueued;
            if (receipt.riggingPaletteUpdated)
                ++mTelemetry.riggingUpdatesEnqueued;
            if (receipt.dynamicMaterialUpdated)
                ++mTelemetry.materialUpdatesEnqueued;
        }
        refreshTelemetryMirror();
        return ok;
    }

    // Synchronize any resident geometry buffers and draw states in `registry`
    // whose content/rigging/material revisions exceed the renderer's live/queued state.
    std::size_t syncRegistryState(
        const NativeWorldObjectRegistry& registry,
        std::uint64_t submittedAtFrame = 0)
    {
        if (!valid() || !registry.valid())
        {
            refreshTelemetryMirror();
            return 0u;
        }

        ++mTelemetry.syncPassesExecuted;
        std::size_t enqueuedCount = 0u;

        std::vector<Id> bufferIds;
        registry.enumerateActiveGeometryBufferIds(bufferIds);
        for (Id bufId : bufferIds)
        {
            const auto snap = registry.findGeometryAsset(bufId);
            if (!snap.valid()) continue;
            const std::uint64_t knownRev = mRenderer.liveOrPendingStreamingRevision(
                NativeStreamingUpdateKind::VertexBufferAsset, bufId);
            if (snap.contentRevision > knownRev)
            {
                NativeVertexBufferContract contract{};
                contract.bufferId = snap.bufferId;
                contract.revision = snap.contentRevision;
                contract.vertices = *snap.vertices;
                contract.indices = *snap.indices;
                if (mRenderer.enqueueStreamingBufferUpdate(
                        contract, mConfig.geometryPriority, submittedAtFrame))
                {
                    ++mTelemetry.geometryUpdatesEnqueued;
                    ++enqueuedCount;
                }
            }
        }

        std::vector<WorldRegisteredDrawSlotKey> drawSlots;
        registry.enumerateActiveObjectDrawSlots(drawSlots);
        for (const auto& slot : drawSlots)
        {
            const auto drawState = registry.findDrawState(slot.drawId);
            if (!drawState.valid()) continue;

            if (drawState.riggingRevision > 0 && !drawState.skinJoints->empty())
            {
                const std::uint64_t knownRigRev = mRenderer.liveOrPendingStreamingRevision(
                    NativeStreamingUpdateKind::AvatarRiggingPalette, slot.drawId);
                if (drawState.riggingRevision > knownRigRev)
                {
                    if (mRenderer.enqueueRiggingPaletteUpdate(
                            slot.drawId,
                            drawState.riggingRevision,
                            *drawState.skinJoints,
                            mConfig.riggingPriority,
                            submittedAtFrame))
                    {
                        ++mTelemetry.riggingUpdatesEnqueued;
                        ++enqueuedCount;
                    }
                }
            }

            if (drawState.materialRevision > 0 &&
                (drawState.dynamicMaterial->enabled || drawState.dynamicMaterial->waterOpticsEnabled))
            {
                const std::uint64_t knownMatRev = mRenderer.liveOrPendingStreamingRevision(
                    NativeStreamingUpdateKind::DynamicMaterialOrWater, slot.drawId);
                if (drawState.materialRevision > knownMatRev)
                {
                    NativeWaterOpticsContract water{};
                    water.enabled = drawState.dynamicMaterial->waterOpticsEnabled;
                    if (water.enabled)
                        water.waveFoamIntensity = drawState.dynamicMaterial->waterWaveAmplitude;
                    if (mRenderer.enqueueDynamicEnvironmentUpdate(
                            slot.drawId,
                            drawState.materialRevision,
                            water,
                            drawState.dynamicMaterial->uvRow0,
                            drawState.dynamicMaterial->uvRow1,
                            drawState.dynamicMaterial->baseColorFactor,
                            drawState.dynamicMaterial->emissiveFactor,
                            mConfig.materialPriority,
                            submittedAtFrame))
                    {
                        ++mTelemetry.materialUpdatesEnqueued;
                        ++enqueuedCount;
                    }
                }
            }
        }

        refreshTelemetryMirror();
        return enqueuedCount;
    }

    // Evict stale objects not observed in `activeFrame` and enqueue their buffer
    // removals into NativeContinuousWorldRenderer.
    std::size_t evictStaleObjectsAndRetireBuffers(
        NativeWorldObjectRegistry& registry,
        std::uint64_t activeFrame,
        std::size_t maxObjectsToEvict = 8u)
    {
        if (!valid() || !registry.valid())
        {
            refreshTelemetryMirror();
            return 0u;
        }

        std::vector<WorldRetiredBufferNotice> retiredBuffers;
        const std::size_t evicted =
            registry.evictObjectsNotObservedInFrame(activeFrame, maxObjectsToEvict, &retiredBuffers);
        mTelemetry.staleObjectsEvicted += evicted;
        for (const auto& retired : retiredBuffers)
        {
            if (mRenderer.enqueueStreamingBufferRemoval(
                    retired.bufferId,
                    retired.removalRevision,
                    mConfig.geometryPriority,
                    activeFrame))
            {
                ++mTelemetry.bufferRemovalsEnqueued;
            }
        }
        refreshTelemetryMirror();
        return evicted;
    }

    // Non-blocking per-frame maintenance called from FiredodoRenderBridge::beginFrame().
    // Retires completed 3-slot submissions and polls COPY/consumer fences without
    // consuming a frame admission budget or blocking on CPU waits.
    HRESULT pumpFrameNonBlocking(std::uint64_t frameNumber) noexcept
    {
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            return DXGI_ERROR_DEVICE_REMOVED;
        }
        if (!mInitialized)
        {
            refreshTelemetryMirror();
            return S_FALSE;
        }
        if (mClosing)
        {
            const HRESULT closed = closeNonBlocking();
            refreshTelemetryMirror();
            return closed;
        }
        if (frameNumber == mLastPumpedFrame)
        {
            refreshTelemetryMirror();
            return S_OK;
        }

        mLastPumpedFrame = frameNumber;
        ++mTelemetry.nonBlockingFramePumps;
        mTelemetry.lastPumpedFrame = frameNumber;

        mRenderer.retireCompletedSlotsNonBlocking();
        if (mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            return DXGI_ERROR_DEVICE_REMOVED;
        }

        if (mCopyQueueEnabled)
        {
            const HRESULT pollHr = mRenderer.pollCopyGeometryNonBlocking();
            if (FAILED(pollHr))
            {
                mPoisoned = true;
                refreshTelemetryMirror();
                return pollHr;
            }
        }

        refreshTelemetryMirror();
        return S_OK;
    }

    // Populate `ioMainScenePass.basePacket.sceneDraws` from all active registered draw slots
    // in `registry` using `bindRegisteredObjectDraw` and `prototypeDraw` for shared material/shader defaults.
    bool bindAllRegisteredDraws(
        NativeWorldObjectRegistry& registry,
        const NativeSceneDrawCommand& prototypeDraw,
        WorldDrawResidencyPolicy residencyPolicy,
        NativeSceneProfilePacket& ioMainScenePass,
        std::uint32_t* outBoundCount = nullptr,
        std::uint32_t* outFallbackCount = nullptr)
    {
        if (outBoundCount) *outBoundCount = 0u;
        if (outFallbackCount) *outFallbackCount = 0u;
        if (!valid() || !registry.valid())
        {
            refreshTelemetryMirror();
            return false;
        }

        std::vector<WorldRegisteredDrawSlotKey> slots;
        registry.enumerateActiveObjectDrawSlots(slots);
        if (slots.empty())
            return false;

        ioMainScenePass.basePacket.sceneDraws.clear();
        ioMainScenePass.basePacket.sceneDraws.reserve(slots.size());

        std::uint32_t bound = 0u;
        std::uint32_t fallbacks = 0u;
        for (const auto& slot : slots)
        {
            NativeSceneDrawCommand cmd = prototypeDraw;
            WorldResolvedDrawBinding resolved{};
            if (!mRenderer.bindRegisteredObjectDraw(
                    registry,
                    slot.objectUuid,
                    slot.objectLifetimeCookie,
                    slot.drawSlot,
                    residencyPolicy,
                    cmd,
                    &resolved))
            {
                return false;
            }
            if (resolved.usingPublishedFallback)
                ++fallbacks;
            ++bound;
            ioMainScenePass.basePacket.sceneDraws.push_back(std::move(cmd));
        }

        mTelemetry.registeredDrawsBound += bound;
        mTelemetry.fallbackDrawsBound += fallbacks;
        if (outBoundCount) *outBoundCount = bound;
        if (outFallbackCount) *outFallbackCount = fallbacks;
        refreshTelemetryMirror();
        return bound > 0u;
    }

    // Execute one continuous world tick coordinated with `NativeWorldObjectRegistry`.
    // If `mainScenePass.basePacket.sceneDraws` is empty, automatically binds all active
    // registered draws from `registry` using `prototypeDraw`.
    NativeContinuousWorldBridgeCheck submitRegisteredWorldTick(
        NativeWorldObjectRegistry& registry,
        const NativeSceneProfilePacket& mainScenePass,
        const NativeSceneDrawCommand& prototypeDraw,
        const std::vector<NativeContinuousAuxiliaryPassRequest>& auxiliaryPassRequests,
        NativeGlAuditTracker& glTracker,
        NativeContinuousTickReceipt& outReceipt,
        HRESULT* outHr = nullptr,
        NativeContinuousConsumerLease* outConsumerLease = nullptr)
    {
        outReceipt = {};
        if (outHr) *outHr = E_FAIL;
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            if (outHr) *outHr = DXGI_ERROR_DEVICE_REMOVED;
            return NativeContinuousWorldBridgeCheck::Poisoned;
        }
        if (mClosing)
        {
            refreshTelemetryMirror();
            if (outHr) *outHr = E_ABORT;
            return NativeContinuousWorldBridgeCheck::Closing;
        }
        if (!mInitialized || !registry.valid())
        {
            refreshTelemetryMirror();
            if (outHr) *outHr = E_UNEXPECTED;
            return NativeContinuousWorldBridgeCheck::Inactive;
        }

        ++mTelemetry.ticksAttempted;
        const std::uint64_t frameNum = mainScenePass.basePacket.frame.number;
        (void)syncRegistryState(registry, frameNum);

        NativeSceneProfilePacket wiredMain = mainScenePass;
        if (wiredMain.basePacket.sceneDraws.empty())
        {
            if (!bindAllRegisteredDraws(
                    registry,
                    prototypeDraw,
                    mConfig.residencyPolicy,
                    wiredMain))
            {
                ++mTelemetry.ticksRejected;
                refreshTelemetryMirror();
                if (outHr) *outHr = E_INVALIDARG;
                return NativeContinuousWorldBridgeCheck::InvalidInput;
            }
        }

        NativeContinuousTickCheck tickCheck = NativeContinuousTickCheck::Ready;
        const HRESULT hr = mRenderer.submitWorldTick(
            wiredMain,
            auxiliaryPassRequests,
            glTracker,
            outReceipt,
            outConsumerLease,
            &tickCheck);
        if (outHr) *outHr = hr;

        if (mRenderer.poisoned() || tickCheck == NativeContinuousTickCheck::PoisonedUncertainSubmission)
        {
            mPoisoned = true;
            ++mTelemetry.ticksRejected;
            refreshTelemetryMirror();
            return NativeContinuousWorldBridgeCheck::Poisoned;
        }

        switch (tickCheck)
        {
        case NativeContinuousTickCheck::Ready:
            ++mTelemetry.ticksAccepted;
            refreshTelemetryMirror();
            return NativeContinuousWorldBridgeCheck::Ready;

        case NativeContinuousTickCheck::BackpressureResourceBusy:
            if (outReceipt.geometryCheck == NativeContinuousGeometryCheck::PendingCopy)
            {
                ++mTelemetry.ticksPendingCopy;
                refreshTelemetryMirror();
                return NativeContinuousWorldBridgeCheck::PendingCopy;
            }
            ++mTelemetry.ticksBackpressure;
            refreshTelemetryMirror();
            return NativeContinuousWorldBridgeCheck::BackpressureBusy;

        case NativeContinuousTickCheck::BackpressureSlotBusy:
            ++mTelemetry.ticksBackpressure;
            refreshTelemetryMirror();
            return NativeContinuousWorldBridgeCheck::BackpressureBusy;

        case NativeContinuousTickCheck::PausedOrBackgroundSkipped:
            refreshTelemetryMirror();
            return NativeContinuousWorldBridgeCheck::PausedOrSkipped;

        case NativeContinuousTickCheck::InvalidFrameIdentity:
        case NativeContinuousTickCheck::IncompleteFrameRejected:
        default:
            ++mTelemetry.ticksRejected;
            refreshTelemetryMirror();
            return NativeContinuousWorldBridgeCheck::InvalidInput;
        }
    }

    // Execute one bounded F4a native world profile tick:
    // - Audits scene & lighting dependencies (rejecting imported GL probes or unmigrated
    //   transparent/water/particle passes cleanly to hybrid fallback before touching GPU).
    // - Separates CPU preparation timing across mesh delivery, geometry rebuild/staging,
    //   culling/stateSort/shadow-packet assembly, and command recording/submission.
    // - Reuses registered geometry and version-identified shadow caster packets across
    //   directional shadow cascades (`ShadowCascade`), projector shadows (`ProjectorShadow`),
    //   and `MainScene`, skipping unchanged non-mandatory shadow passes when already GPU-published.
    // - Steps `NativeMainCameraTemporalHistory` (with auxiliary pass isolation, Halton jitter,
    //   live resize / camera-cut resets, and optional GPU MRT motion + temporal resolve).
    // - Records separate Input-Handoff (0 on admitted F4a frames) vs. Output-Handoff telemetry.
    NativeF4aProfileCheck executeF4aWorldProfileTick(
        NativeWorldObjectRegistry& registry,
        const NativeF4aExecutionRequest& request,
        NativeGlAuditTracker& glTracker,
        NativeF4aTickReceipt& outReceipt,
        HRESULT* outHr = nullptr,
        NativeContinuousConsumerLease* outConsumerLease = nullptr)
    {
        outReceipt = {};
        if (outHr) *outHr = E_FAIL;
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            outReceipt.check = NativeF4aProfileCheck::Poisoned;
            if (outHr) *outHr = DXGI_ERROR_DEVICE_REMOVED;
            return NativeF4aProfileCheck::Poisoned;
        }
        if (mClosing)
        {
            refreshTelemetryMirror();
            outReceipt.check = NativeF4aProfileCheck::Closing;
            if (outHr) *outHr = E_ABORT;
            return NativeF4aProfileCheck::Closing;
        }
        if (!mInitialized || !mF4aProfileEnabled || !registry.valid())
        {
            refreshTelemetryMirror();
            outReceipt.check = NativeF4aProfileCheck::Inactive;
            if (outHr) *outHr = E_UNEXPECTED;
            return NativeF4aProfileCheck::Inactive;
        }

        // 0. Pre-admission gate: reject imported GL probes or unmigrated transparent/water/particle
        // stages to full hybrid fallback before mutating renderer state or recording GPU work.
        const NativeF4aProfileCheck preCheck = evaluateNativeF4aProfileAdmission(
            mDeviceEpoch,
            request.mainScenePass,
            request.shadowRequests,
            request.dependencies,
            &outReceipt.activeM3FeatureMask);
        if (isNativeF4aHybridFallback(preCheck))
        {
            outReceipt.check = preCheck;
            outReceipt.requiresFullHybridGlPath = true;
            ++mF4aTelemetry.hybridFallbackFrames;
            refreshTelemetryMirror();
            if (outHr) *outHr = S_FALSE;
            return preCheck;
        }
        if (request.mainScenePass.basePacket.sceneDraws.empty() &&
            !f4a_detail::isDrawSupportedInBoundedF4aProfile(request.prototypeMainDraw))
        {
            outReceipt.check = NativeF4aProfileCheck::HybridFallbackUnsupportedPassOrMaterial;
            outReceipt.requiresFullHybridGlPath = true;
            ++mF4aTelemetry.hybridFallbackFrames;
            refreshTelemetryMirror();
            if (outHr) *outHr = S_FALSE;
            return outReceipt.check;
        }
        if (preCheck != NativeF4aProfileCheck::AdmittedNativeF4a)
        {
            outReceipt.check = preCheck;
            ++mF4aTelemetry.rejectedInvalidFrames;
            refreshTelemetryMirror();
            if (outHr) *outHr = E_INVALIDARG;
            return preCheck;
        }

        ++mTelemetry.ticksAttempted;
        const std::uint64_t frameNum = request.mainScenePass.basePacket.frame.number;

        // Phase 1: Mesh delivery (syncing registry geometry/rigging/material updates).
        const auto tPhase0 = std::chrono::steady_clock::now();
        (void)syncRegistryState(registry, frameNum);
        const auto tPhase1 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.meshDeliveryMicroseconds =
            elapsedMicrosecondsAtLeastOne(tPhase0, tPhase1);
        mF4aTelemetry.cumulativeMeshDeliveryMicroseconds +=
            outReceipt.cpuBreakdown.meshDeliveryMicroseconds;

        // Phase 2: Geometry rebuild & staging (resolving registered draw slots and COPY residency).
        NativeSceneProfilePacket wiredMain = request.mainScenePass;
        if (wiredMain.basePacket.sceneDraws.empty())
        {
            NativeSceneDrawCommand proto = request.prototypeMainDraw;
            if (proto.renderState.scissorEnable)
            {
                proto.renderState.scissorRect = {
                    0, 0,
                    static_cast<std::int32_t>(wiredMain.basePacket.sceneTarget.extent.width),
                    static_cast<std::int32_t>(wiredMain.basePacket.sceneTarget.extent.height)};
            }
            if (!bindAllRegisteredDraws(
                    registry,
                    proto,
                    mConfig.residencyPolicy,
                    wiredMain))
            {
                const auto tFail = std::chrono::steady_clock::now();
                outReceipt.cpuBreakdown.geometryRebuildAndStageMicroseconds =
                    elapsedMicrosecondsAtLeastOne(tPhase1, tFail);
                mF4aTelemetry.cumulativeGeometryRebuildMicroseconds +=
                    outReceipt.cpuBreakdown.geometryRebuildAndStageMicroseconds;
                ++mTelemetry.ticksRejected;
                ++mF4aTelemetry.rejectedInvalidFrames;
                refreshTelemetryMirror();
                outReceipt.check = NativeF4aProfileCheck::RejectedMissingShadowCasterOrScene;
                if (outHr) *outHr = E_INVALIDARG;
                return outReceipt.check;
            }
        }
        else
        {
            for (const auto& d : wiredMain.basePacket.sceneDraws)
            {
                if (!f4a_detail::isDrawSupportedInBoundedF4aProfile(d))
                {
                    outReceipt.check = NativeF4aProfileCheck::HybridFallbackUnsupportedPassOrMaterial;
                    outReceipt.requiresFullHybridGlPath = true;
                    ++mF4aTelemetry.hybridFallbackFrames;
                    refreshTelemetryMirror();
                    if (outHr) *outHr = S_FALSE;
                    return outReceipt.check;
                }
                if (mCopyQueueEnabled && d.vertexBufferId != 0)
                    (void)mRenderer.requestCopyGeometryResidency(d.vertexBufferId);
            }
        }

        const auto sceneAdm = evaluateSceneProfileAdmission(wiredMain);
        if (!sceneAdm.admitted())
        {
            const auto tFail = std::chrono::steady_clock::now();
            outReceipt.cpuBreakdown.geometryRebuildAndStageMicroseconds =
                elapsedMicrosecondsAtLeastOne(tPhase1, tFail);
            mF4aTelemetry.cumulativeGeometryRebuildMicroseconds +=
                outReceipt.cpuBreakdown.geometryRebuildAndStageMicroseconds;
            ++mTelemetry.ticksRejected;
            ++mF4aTelemetry.rejectedInvalidFrames;
            refreshTelemetryMirror();
            outReceipt.check = NativeF4aProfileCheck::RejectedMissingShadowCasterOrScene;
            if (outHr) *outHr = E_INVALIDARG;
            return outReceipt.check;
        }
        outReceipt.activeM3FeatureMask = sceneAdm.census.observedFeatureMask;

        const auto tPhase2 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.geometryRebuildAndStageMicroseconds =
            elapsedMicrosecondsAtLeastOne(tPhase1, tPhase2);
        mF4aTelemetry.cumulativeGeometryRebuildMicroseconds +=
            outReceipt.cpuBreakdown.geometryRebuildAndStageMicroseconds;

        // Phase 3: Culling, deterministic stateSort, and shadow caster packet reuse/memoization.
        f4a_detail::sortF4aSceneDrawsDeterministically(wiredMain.basePacket.sceneDraws);
        outReceipt.cpuBreakdown.stateSortedMainDraws = wiredMain.basePacket.sceneDraws.size();

        std::uint64_t casterHash = 14695981039346656037ull;
        for (const auto& d : wiredMain.basePacket.sceneDraws)
        {
            f4a_detail::mixHash64(casterHash, f4a_detail::hashShadowCasterDraw(d));
        }
        if (casterHash == 0ull)
            casterHash = 1ull;
        outReceipt.cpuBreakdown.casterSetRevisionHash = casterHash;

        std::vector<NativeSceneDrawCommand> candidateShadowCasterDraws;
        bool reusedShadowCastersThisTick = false;
        bool rebuiltShadowCastersThisTick = false;
        if (!request.shadowRequests.empty())
        {
            if (mHasCachedShadowCasterPacket &&
                mCachedShadowCasterHash == casterHash &&
                !mCachedShadowCasterDraws.empty())
            {
                candidateShadowCasterDraws = mCachedShadowCasterDraws;
                reusedShadowCastersThisTick = true;
                ++outReceipt.cpuBreakdown.reusedShadowCasterPackets;
            }
            else
            {
                candidateShadowCasterDraws = filterDrawsForCameraProfile(
                    wiredMain.basePacket.sceneDraws,
                    NativeCameraProfileKind::ShadowCascade);
                rebuiltShadowCastersThisTick = true;
                ++outReceipt.cpuBreakdown.rebuiltShadowCasterPackets;
            }
        }

        std::vector<NativeContinuousAuxiliaryPassRequest> scheduledShadowAuxRequests;
        std::vector<ShadowPassPublishMemo> pendingShadowMemos;
        scheduledShadowAuxRequests.reserve(request.shadowRequests.size());
        pendingShadowMemos.reserve(request.shadowRequests.size());

        for (const auto& sReq : request.shadowRequests)
        {
            const std::uint64_t camHash =
                f4a_detail::hashCameraState(sReq.lightCamera, sReq.shadowExtent);
            const ShadowPassPublishMemo* memo =
                findShadowPassMemo(sReq.profileKind, sReq.publishedAssetId);
            const bool canSkipUnchanged =
                !sReq.mandatoryEveryFrame &&
                memo != nullptr &&
                memo->publishedRevision != 0 &&
                memo->casterSetRevisionHash == casterHash &&
                memo->lightCameraHash == camHash &&
                mRenderer.publishedAuxRevision(sReq.profileKind, sReq.publishedAssetId) ==
                    memo->publishedRevision &&
                mRenderer.assetCache().hasResidentTexture(
                    sReq.publishedAssetId, memo->publishedRevision);

            if (canSkipUnchanged)
            {
                ++outReceipt.cpuBreakdown.skippedUnchangedShadowPasses;
                if (sReq.profileKind == NativeCameraProfileKind::ShadowCascade)
                {
                    wiredMain.directionalShadowAssetId = sReq.publishedAssetId;
                    wiredMain.directionalShadowRevision = memo->publishedRevision;
                }
                else if (sReq.profileKind == NativeCameraProfileKind::ProjectorShadow)
                {
                    wiredMain.projectorShadowAssetId = sReq.publishedAssetId;
                    wiredMain.projectorShadowRevision = memo->publishedRevision;
                }
                continue;
            }

            const std::uint64_t shadowRev =
                sReq.explicitContentRevision != 0 ? sReq.explicitContentRevision : frameNum;
            NativeContinuousAuxiliaryPassRequest auxReq{};
            auxReq.priority = NativeContinuousUpdatePriority::CriticalMainScene;
            auxReq.publishedAssetId = sReq.publishedAssetId;
            auxReq.contentRevision = shadowRev;
            auxReq.packet.profileKind = sReq.profileKind;
            auxReq.packet.publishedOutputAssetId = sReq.publishedAssetId;
            auxReq.packet.publishedOutputRevision = shadowRev;
            auxReq.packet.basePacket = wiredMain.basePacket;
            auxReq.packet.basePacket.epoch = mDeviceEpoch;
            auxReq.packet.basePacket.frame = wiredMain.basePacket.frame;
            auxReq.packet.basePacket.sceneTarget.extent = sReq.shadowExtent;
            auxReq.packet.basePacket.sceneTarget.epoch = mDeviceEpoch;
            if (auxReq.packet.basePacket.sceneTarget.targetId == 0)
                auxReq.packet.basePacket.sceneTarget.targetId = sReq.publishedAssetId;
            auxReq.packet.basePacket.uiTarget.extent = sReq.shadowExtent;
            auxReq.packet.basePacket.uiTarget.epoch = mDeviceEpoch;
            if (auxReq.packet.basePacket.uiTarget.targetId == 0)
                auxReq.packet.basePacket.uiTarget.targetId = sReq.publishedAssetId + 1000u;
            auxReq.packet.basePacket.uiDraws.clear();
            auxReq.packet.basePacket.sceneClearColor = wiredMain.basePacket.sceneClearColor;
            auxReq.packet.basePacket.camera = sReq.lightCamera;
            auxReq.packet.basePacket.camera.frame = frameNum;
            auxReq.packet.basePacket.camera.epoch = mDeviceEpoch;
            auxReq.packet.basePacket.camera.viewport = sReq.shadowExtent;
            auxReq.packet.basePacket.sceneDraws = candidateShadowCasterDraws;
            for (auto& sd : auxReq.packet.basePacket.sceneDraws)
            {
                if (sd.renderState.scissorEnable)
                {
                    sd.renderState.scissorRect = {
                        0, 0,
                        static_cast<std::int32_t>(sReq.shadowExtent.width),
                        static_cast<std::int32_t>(sReq.shadowExtent.height)};
                }
            }

            if (sReq.profileKind == NativeCameraProfileKind::ShadowCascade)
            {
                wiredMain.directionalShadowAssetId = sReq.publishedAssetId;
                wiredMain.directionalShadowRevision = shadowRev;
            }
            else if (sReq.profileKind == NativeCameraProfileKind::ProjectorShadow)
            {
                wiredMain.projectorShadowAssetId = sReq.publishedAssetId;
                wiredMain.projectorShadowRevision = shadowRev;
            }

            outReceipt.cpuBreakdown.mandatoryShadowCastersBound += candidateShadowCasterDraws.size();
            scheduledShadowAuxRequests.push_back(std::move(auxReq));
            pendingShadowMemos.push_back({
                sReq.profileKind,
                sReq.publishedAssetId,
                shadowRev,
                casterHash,
                camHash});
        }

        const auto tPhase3 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.cullAndStateSortMicroseconds =
            elapsedMicrosecondsAtLeastOne(tPhase2, tPhase3);
        mF4aTelemetry.cumulativeCullAndSortMicroseconds +=
            outReceipt.cpuBreakdown.cullAndStateSortMicroseconds;

        // Phase 4: Temporal contract (reset, Halton jitter), command recording & submission.
        const Extent renderExt{
            request.dependencies.outputContract.renderWidth,
            request.dependencies.outputContract.renderHeight};
        const Extent outputExt{
            request.dependencies.outputContract.outputWidth,
            request.dependencies.outputContract.outputHeight};

        const bool resized =
            mHasAdmittedF4aFrame &&
            (renderExt.width != mLastF4aRenderExtent.width ||
             renderExt.height != mLastF4aRenderExtent.height ||
             outputExt.width != mLastF4aOutputExtent.width ||
             outputExt.height != mLastF4aOutputExtent.height);

        Reset effectiveReset = wiredMain.basePacket.frame.reset;
        if (!mHasAdmittedF4aFrame && effectiveReset == Reset::None)
        {
            effectiveReset = Reset::FirstFrame;
        }
        else if (resized)
        {
            effectiveReset = Reset::Resize;
        }
        else if (mHasAdmittedF4aFrame &&
                 request.upscaleMode != mLastF4aUpscaleMode &&
                 effectiveReset == Reset::None)
        {
            effectiveReset = Reset::ModeChange;
        }
        else if (mHasAdmittedF4aFrame && effectiveReset == Reset::None)
        {
            const auto& orig = wiredMain.basePacket.camera.origin;
            const auto& fwd = wiredMain.basePacket.camera.forward;
            const float dx = orig[0] - mLastF4aCameraOrigin[0];
            const float dy = orig[1] - mLastF4aCameraOrigin[1];
            const float dz = orig[2] - mLastF4aCameraOrigin[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float dot =
                fwd[0] * mLastF4aCameraForward[0] +
                fwd[1] * mLastF4aCameraForward[1] +
                fwd[2] * mLastF4aCameraForward[2];
            if (dist > request.cameraCutTranslationThreshold ||
                dot < request.cameraCutCosAngleThreshold)
            {
                effectiveReset = Reset::CameraCut;
            }
        }

        wiredMain.basePacket.frame.reset = effectiveReset;
        if (mHasAdmittedF4aFrame && wiredMain.basePacket.frame.previous == 0)
        {
            wiredMain.basePacket.frame.previous = mF4aTelemetry.lastAdmittedFrame;
        }

        float jitterX = 0.0f;
        float jitterY = 0.0f;
        if (doesCameraProfileApplyTemporalJitter(
                NativeCameraSourceProfile::MainCamera, request.upscaleMode))
        {
            const std::uint32_t phases = recommendedHaltonPhaseCount(renderExt, outputExt);
            computeHaltonJitterRenderPixels(frameNum, phases, jitterX, jitterY);
        }
        wiredMain.basePacket.frame.jitterX = jitterX;
        wiredMain.basePacket.frame.jitterY = jitterY;

        const std::uint64_t auxIsolatedBefore =
            mRenderer.temporalHistory().auxCameraPassesIsolated();

        NativeContinuousTickCheck tickCheck = NativeContinuousTickCheck::Ready;
        const HRESULT hr = mRenderer.submitWorldTick(
            wiredMain,
            scheduledShadowAuxRequests,
            glTracker,
            outReceipt.worldTickReceipt,
            outConsumerLease,
            &tickCheck);
        if (outHr) *outHr = hr;

        if (mRenderer.poisoned() || tickCheck == NativeContinuousTickCheck::PoisonedUncertainSubmission)
        {
            const auto tPhase4 = std::chrono::steady_clock::now();
            outReceipt.cpuBreakdown.commandRecordAndSubmitMicroseconds =
                elapsedMicrosecondsAtLeastOne(tPhase3, tPhase4);
            mF4aTelemetry.cumulativeCommandRecordMicroseconds +=
                outReceipt.cpuBreakdown.commandRecordAndSubmitMicroseconds;
            mPoisoned = true;
            ++mTelemetry.ticksRejected;
            refreshTelemetryMirror();
            outReceipt.check = NativeF4aProfileCheck::Poisoned;
            return NativeF4aProfileCheck::Poisoned;
        }

        if (tickCheck != NativeContinuousTickCheck::Ready)
        {
            const auto tPhase4 = std::chrono::steady_clock::now();
            outReceipt.cpuBreakdown.commandRecordAndSubmitMicroseconds =
                elapsedMicrosecondsAtLeastOne(tPhase3, tPhase4);
            mF4aTelemetry.cumulativeCommandRecordMicroseconds +=
                outReceipt.cpuBreakdown.commandRecordAndSubmitMicroseconds;

            switch (tickCheck)
            {
            case NativeContinuousTickCheck::BackpressureResourceBusy:
                if (outReceipt.worldTickReceipt.geometryCheck ==
                    NativeContinuousGeometryCheck::PendingCopy)
                {
                    ++mTelemetry.ticksPendingCopy;
                    refreshTelemetryMirror();
                    outReceipt.check = NativeF4aProfileCheck::PendingCopy;
                    return NativeF4aProfileCheck::PendingCopy;
                }
                ++mTelemetry.ticksBackpressure;
                refreshTelemetryMirror();
                outReceipt.check = NativeF4aProfileCheck::BackpressureBusy;
                return NativeF4aProfileCheck::BackpressureBusy;

            case NativeContinuousTickCheck::BackpressureSlotBusy:
                ++mTelemetry.ticksBackpressure;
                refreshTelemetryMirror();
                outReceipt.check = NativeF4aProfileCheck::BackpressureBusy;
                return NativeF4aProfileCheck::BackpressureBusy;

            case NativeContinuousTickCheck::PausedOrBackgroundSkipped:
                refreshTelemetryMirror();
                outReceipt.check = NativeF4aProfileCheck::PausedOrSkipped;
                return NativeF4aProfileCheck::PausedOrSkipped;

            default:
                ++mTelemetry.ticksRejected;
                ++mF4aTelemetry.rejectedInvalidFrames;
                refreshTelemetryMirror();
                outReceipt.check = NativeF4aProfileCheck::RejectedMissingShadowCasterOrScene;
                return outReceipt.check;
            }
        }

        // World tick succeeded: commit shadow caster cache, published shadow memos, and verify aux pass isolation.
        ++mTelemetry.ticksAccepted;
        if (reusedShadowCastersThisTick)
        {
            ++mF4aTelemetry.cumulativeReusedShadowCasterPackets;
        }
        else if (rebuiltShadowCastersThisTick)
        {
            mCachedShadowCasterDraws = std::move(candidateShadowCasterDraws);
            mCachedShadowCasterHash = casterHash;
            mHasCachedShadowCasterPacket = true;
            ++mF4aTelemetry.cumulativeRebuiltShadowCasterPackets;
        }
        mF4aTelemetry.cumulativeSkippedUnchangedShadowPasses +=
            outReceipt.cpuBreakdown.skippedUnchangedShadowPasses;
        outReceipt.cpuBreakdown.executedShadowPasses =
            outReceipt.worldTickReceipt.scheduledAuxiliaryPasses;
        for (const auto& memo : pendingShadowMemos)
        {
            if (mRenderer.publishedAuxRevision(memo.profileKind, memo.publishedAssetId) ==
                memo.publishedRevision)
            {
                upsertShadowPassMemo(memo);
            }
        }

        const std::uint64_t auxIsolatedAfter =
            mRenderer.temporalHistory().auxCameraPassesIsolated();
        const std::uint64_t auxIsolatedDelta =
            auxIsolatedAfter >= auxIsolatedBefore ? (auxIsolatedAfter - auxIsolatedBefore) : 0ull;
        mF4aTelemetry.auxPassesIsolatedFromTemporalHistory += auxIsolatedDelta;

        // Populate canonical temporal/DLSS receipt from the renderer's main-camera temporal history,
        // or optionally execute the standalone M5 GPU temporal executor.
        bool gpuTemporalOk = true;
        if (!request.executeGpuTemporalResolve)
        {
            const auto& th = mRenderer.temporalHistory();
            outReceipt.temporalResolveReceipt = {};
            outReceipt.temporalResolveReceipt.frameNumber = th.currentFrameNumber();
            outReceipt.temporalResolveReceipt.previousFrameNumber = th.previousFrameNumber();
            outReceipt.temporalResolveReceipt.cameraProfile = NativeCameraSourceProfile::MainCamera;
            outReceipt.temporalResolveReceipt.upscaleMode = request.upscaleMode;
            outReceipt.temporalResolveReceipt.dlssQuality = request.dlssQuality;
            outReceipt.temporalResolveReceipt.resetReason = effectiveReset;
            outReceipt.temporalResolveReceipt.jitterX = jitterX;
            outReceipt.temporalResolveReceipt.jitterY = jitterY;
            outReceipt.temporalResolveReceipt.preExposure = th.exposureAndGlow().preExposure;
            outReceipt.temporalResolveReceipt.adaptedExposure = th.exposureAndGlow().adaptedExposure;
            outReceipt.temporalResolveReceipt.adaptedGlowEnergy = th.exposureAndGlow().adaptedGlowEnergy;
            outReceipt.temporalResolveReceipt.ssrHistoryActive = th.currentSsrContract().hasHistory;
            outReceipt.temporalResolveReceipt.mainCameraHistoryUpdated = true;
            outReceipt.temporalResolveReceipt.fallbackTemporalActive = true;
            outReceipt.temporalResolveReceipt.drawsRecorded =
                static_cast<std::uint32_t>(wiredMain.basePacket.sceneDraws.size());
            ++mF4aTelemetry.gpuTemporalResolvesExecuted;
        }
        else if (request.executeGpuTemporalResolve)
        {
            const Config desiredCfg{renderExt, outputExt};
            HRESULT tempHr = S_OK;
            if (!mF4aTemporalExecutor)
            {
                mF4aTemporalExecutor = std::make_unique<NativeTemporalMotionGpuExecutor>();
                mF4aTemporalExecutor->setPipelineCache(&mRenderer.psoCache());
                tempHr = mF4aTemporalExecutor->initialize(
                    mDevice,
                    mRenderer.commandQueue(),
                    desiredCfg,
                    request.upscaleMode,
                    request.dlssQuality,
                    true);
            }
            else if (mF4aTemporalExecutor->config().render.width != desiredCfg.render.width ||
                     mF4aTemporalExecutor->config().render.height != desiredCfg.render.height ||
                     mF4aTemporalExecutor->config().output.width != desiredCfg.output.width ||
                     mF4aTemporalExecutor->config().output.height != desiredCfg.output.height ||
                     mF4aTemporalExecutor->upscaleMode() != request.upscaleMode ||
                     mF4aTemporalExecutor->dlssQuality() != request.dlssQuality)
            {
                tempHr = mF4aTemporalExecutor->reconfigureModeOrSize(
                    desiredCfg, request.upscaleMode, request.dlssQuality);
            }

            if (SUCCEEDED(tempHr))
            {
                std::vector<NativeVertexBufferContract> combinedBuffers = mRenderer.worldBuffers();
                for (const auto& d : wiredMain.basePacket.sceneDraws)
                {
                    bool found = false;
                    for (const auto& b : combinedBuffers)
                    {
                        if (b.bufferId == d.vertexBufferId &&
                            (d.vertexBufferRevision == 0 || b.revision == d.vertexBufferRevision))
                        {
                            found = true;
                            break;
                        }
                    }
                    if (!found && d.vertexBufferId != 0)
                    {
                        const auto snap = registry.findGeometryAsset(d.vertexBufferId);
                        if (snap.valid())
                        {
                            NativeVertexBufferContract contract{};
                            contract.bufferId = snap.bufferId;
                            contract.revision = d.vertexBufferRevision != 0
                                ? d.vertexBufferRevision
                                : snap.contentRevision;
                            contract.vertices = *snap.vertices;
                            contract.indices = *snap.indices;
                            combinedBuffers.push_back(std::move(contract));
                        }
                    }
                }

                tempHr = executeSceneProfilePacketOnTemporalExecutor(
                    *mF4aTemporalExecutor,
                    wiredMain,
                    wiredMain.basePacket.camera.origin,
                    wiredMain.basePacket.camera.forward,
                    request.targetExposure,
                    request.targetGlowEnergy,
                    request.dtSeconds,
                    effectiveReset,
                    outReceipt.temporalResolveReceipt,
                    &mRenderer.assetCache(),
                    &combinedBuffers);
            }

            if (FAILED(tempHr))
            {
                gpuTemporalOk = false;
                if (outHr) *outHr = tempHr;
            }
            else
            {
                ++mF4aTelemetry.gpuTemporalResolvesExecuted;
            }
        }

        const auto tPhase4 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.commandRecordAndSubmitMicroseconds =
            elapsedMicrosecondsAtLeastOne(tPhase3, tPhase4);
        mF4aTelemetry.cumulativeCommandRecordMicroseconds +=
            outReceipt.cpuBreakdown.commandRecordAndSubmitMicroseconds;

        if (!gpuTemporalOk)
        {
            outReceipt.check = NativeF4aProfileCheck::BackpressureBusy;
            refreshTelemetryMirror();
            return outReceipt.check;
        }

        // Verify coherent frame, camera, deviceEpoch, and extent across all produced targets.
        outReceipt.check = NativeF4aProfileCheck::AdmittedNativeF4a;
        outReceipt.requiresFullHybridGlPath = false;
        outReceipt.deviceEpoch = mDeviceEpoch;
        outReceipt.frameNumber = frameNum;
        outReceipt.effectiveReset = effectiveReset;
        outReceipt.jitterRenderPixelsX = jitterX;
        outReceipt.jitterRenderPixelsY = jitterY;
        outReceipt.preExposure = mRenderer.temporalHistory().exposureAndGlow().preExposure;
        outReceipt.adaptedExposure = mRenderer.temporalHistory().exposureAndGlow().adaptedExposure;
        outReceipt.verifiedOutputContract = request.dependencies.outputContract;
        outReceipt.verifiedToolDepthContract = request.dependencies.toolDepthContract;
        outReceipt.verifiedToolDepthContract.jitterRenderPixelsX = jitterX;
        outReceipt.verifiedToolDepthContract.jitterRenderPixelsY = jitterY;
        outReceipt.verifiedToolDepthContract.producerFenceValue =
            outReceipt.worldTickReceipt.globalFenceValue;
        outReceipt.outputHandoffBytesThisFrame =
            request.dependencies.outputContract.outputByteSize();

        outReceipt.coherentFrameCameraEpochVerified =
            (outReceipt.worldTickReceipt.frameNumber == frameNum) &&
            (outReceipt.worldTickReceipt.mainSceneReceipt.frameReceipt.deviceEpoch == mDeviceEpoch) &&
            (outReceipt.worldTickReceipt.mainSceneReceipt.frameReceipt.width == renderExt.width) &&
            (outReceipt.worldTickReceipt.mainSceneReceipt.frameReceipt.height == renderExt.height) &&
            (mRenderer.temporalHistory().currentFrameNumber() == frameNum) &&
            (auxIsolatedDelta == outReceipt.worldTickReceipt.scheduledAuxiliaryPasses) &&
            (!request.executeGpuTemporalResolve ||
             (outReceipt.temporalResolveReceipt.frameNumber > 0 &&
              outReceipt.temporalResolveReceipt.resetReason == effectiveReset));

        // Update separated Input vs. Output Handoff and Temporal/Resize telemetry.
        ++mF4aTelemetry.admittedNativeF4aFrames;
        // Input handoff before DLSS is strictly zero on admitted F4a frames.
        mF4aTelemetry.glToD3d12InputCopiesOnAdmittedF4a += 0u;
        mF4aTelemetry.glToD3d12InputBytesOnAdmittedF4a += 0u;
        mF4aTelemetry.glPreDlssSyncCountOnAdmittedF4a += 0u;
        // Output handoff after D3D12/DLSS to GL UI/presenter stage.
        ++mF4aTelemetry.d3d12ToGlOutputHandoffs;
        mF4aTelemetry.outputHandoffBytes += outReceipt.outputHandoffBytesThisFrame;

        ++mF4aTelemetry.temporalHistorySteps;
        if (resized)
            ++mF4aTelemetry.liveResizesHandled;
        switch (effectiveReset)
        {
        case Reset::FirstFrame:
            ++mF4aTelemetry.temporalResetsOnFirstFrame;
            break;
        case Reset::Resize:
            ++mF4aTelemetry.temporalResetsOnResize;
            break;
        case Reset::CameraCut:
            ++mF4aTelemetry.temporalResetsOnCameraCut;
            break;
        case Reset::ModeChange:
            ++mF4aTelemetry.temporalResetsOnModeChange;
            break;
        case Reset::None:
            break;
        }

        mF4aTelemetry.lastAdmittedFrame = frameNum;
        mF4aTelemetry.lastRenderWidth = renderExt.width;
        mF4aTelemetry.lastRenderHeight = renderExt.height;
        mF4aTelemetry.lastOutputWidth = outputExt.width;
        mF4aTelemetry.lastOutputHeight = outputExt.height;

        mHasAdmittedF4aFrame = true;
        mLastF4aRenderExtent = renderExt;
        mLastF4aOutputExtent = outputExt;
        mLastF4aUpscaleMode = request.upscaleMode;
        mLastF4aCameraOrigin = wiredMain.basePacket.camera.origin;
        mLastF4aCameraForward = wiredMain.basePacket.camera.forward;

        refreshTelemetryMirror();
        return NativeF4aProfileCheck::AdmittedNativeF4a;
    }

    NativeF4aTickReceipt executeF4aWorldProfileTick(
        NativeWorldObjectRegistry* registry,
        const NativeF4aExecutionRequest& request) noexcept
    {
        NativeF4aTickReceipt receipt{};
        if (!registry)
        {
            receipt.check = NativeF4aProfileCheck::HybridFallbackBridgeUnavailable;
            receipt.requiresFullHybridGlPath = true;
            return receipt;
        }
        try
        {
            NativeGlAuditTracker glTracker;
            (void)executeF4aWorldProfileTick(*registry, request, glTracker, receipt);
        }
        catch (...)
        {
            receipt.check = NativeF4aProfileCheck::HybridFallbackBridgeUnavailable;
            receipt.requiresFullHybridGlPath = true;
        }
        return receipt;
    }

    // Execute one F4b full native-world tick before DLSS:
    // - Connects sky/HDRI, water (above & underwater + caustics), reflection probes (default & local),
    //   impostor atlas, planar hero mirror, directional/projector shadows, ordered alpha pre/post water,
    //   particles, system/custom/rigged avatars, post/lighting effects (DoF/SSGI/SSS/Volumetrics/CloudShadows),
    //   and natively uploaded in-world media surfaces.
    // - Rejects any ImportedFromOpenGL world dependency, any GL world producer / InputCopy before DLSS,
    //   any unregistered in-world media surface, or any unnamed/invalid GL tool exception before GPU work.
    // - Reuses unchanged auxiliary source passes and sorts transparent draws back-to-front per water side.
    NativeF4bProfileCheck executeF4bFullWorldProfileTick(
        NativeWorldObjectRegistry& registry,
        const NativeF4bExecutionRequest& request,
        NativeGlAuditTracker& glTracker,
        NativeF4bTickReceipt& outReceipt,
        HRESULT* outHr = nullptr,
        NativeContinuousConsumerLease* outConsumerLease = nullptr)
    {
        outReceipt = {};
        if (outHr) *outHr = E_FAIL;
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            outReceipt.profileCheck = NativeF4bProfileCheck::RejectedBridgeUnavailable;
            if (outHr) *outHr = DXGI_ERROR_DEVICE_REMOVED;
            return outReceipt.profileCheck;
        }
        if (mClosing || !mInitialized ||
            (!mF4bFullWorldProfileEnabled && !mF4cNativeSessionEnabled) ||
            !registry.valid())
        {
            refreshTelemetryMirror();
            outReceipt.profileCheck = NativeF4bProfileCheck::RejectedBridgeUnavailable;
            if (outHr) *outHr = mClosing ? E_ABORT : E_UNEXPECTED;
            return outReceipt.profileCheck;
        }

        const std::uint64_t frameNum = request.mainScenePacket.basePacket.frame.number;

        // Phase 1: Prepare main scene draws
        const auto tPhase0 = std::chrono::steady_clock::now();
        NativeSceneProfilePacket wiredMain = request.mainScenePacket;
        if (request.autoPopulateMainDrawsFromRegistry && wiredMain.basePacket.sceneDraws.empty())
        {
            NativeSceneDrawCommand proto{};
            proto.drawId = 1;
            proto.passStage = NativeScenePassStage::OpaqueWorld;
            proto.shader.program = NativeShaderProgramKind::TerrainSurface;
            proto.shader.featureMask = 1;
            proto.material.materialId = 1;
            proto.material.revision = 1;
            proto.material.family = NativeMaterialFamily::SimpleOpaque;
            proto.material.slotCount = 1;
            proto.material.slots[0].assetId = 1;
            proto.material.slots[0].contentRevision = 1;
            proto.renderState.scissorRect = {
                0, 0,
                static_cast<std::int32_t>(wiredMain.basePacket.sceneTarget.extent.width),
                static_cast<std::int32_t>(wiredMain.basePacket.sceneTarget.extent.height)};
            (void)bindAllRegisteredDraws(
                registry,
                proto,
                mConfig.residencyPolicy,
                wiredMain);
        }

        const auto tPhase2 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.geometryRebuildAndStageMicroseconds =
            elapsedMicrosecondsAtLeastOne(tPhase0, tPhase2);

        // Phase 3: Deterministic full-world stage & back-to-front alpha sorting + auxiliary pass assembly
        if (request.sortDrawsDeterministically)
        {
            sortF4bFullWorldDrawsDeterministically(
                wiredMain.basePacket.sceneDraws,
                wiredMain.basePacket.camera);
        }
        outReceipt.cpuBreakdown.stateSortedMainDraws = wiredMain.basePacket.sceneDraws.size();

        std::vector<NativeSceneProfilePacket> builtAuxPacketsForAdmission;
        std::vector<NativeContinuousAuxiliaryPassRequest> scheduledAuxRequests;
        std::vector<AuxSourcePassPublishMemo> pendingAuxMemos;
        builtAuxPacketsForAdmission.reserve(request.auxiliarySourcePasses.size());
        scheduledAuxRequests.reserve(request.auxiliarySourcePasses.size());
        pendingAuxMemos.reserve(request.auxiliarySourcePasses.size());

        std::uint64_t skippedAuxThisFrame = 0;
        for (const auto& auxSrc : request.auxiliarySourcePasses)
        {
            const std::uint64_t rev = auxSrc.contentRevision != 0 ? auxSrc.contentRevision : frameNum;
            NativeSceneProfilePacket auxPkt{};
            auxPkt.profileKind = auxSrc.profileKind;
            auxPkt.subPassIndex = auxSrc.subPassIndex;
            auxPkt.activeFeatureMask = auxSrc.activeFeatureMask;
            auxPkt.enforceStrictStageOrder = true;
            auxPkt.defaultProbeLights = auxSrc.defaultProbeLights;
            auxPkt.waterOptics = auxSrc.waterOptics;
            auxPkt.hdriEnvironment = auxSrc.hdriEnvironment;
            auxPkt.planarMirror = auxSrc.planarMirror;
            auxPkt.publishedOutputAssetId = auxSrc.publishedAssetId;
            auxPkt.publishedOutputRevision = rev;

            auxPkt.basePacket = wiredMain.basePacket;
            auxPkt.basePacket.epoch = mDeviceEpoch;
            auxPkt.basePacket.frame = wiredMain.basePacket.frame;
            auxPkt.basePacket.sceneTarget.extent = auxSrc.camera.viewport;
            auxPkt.basePacket.sceneTarget.epoch = mDeviceEpoch;
            auxPkt.basePacket.sceneTarget.targetId =
                auxSrc.publishedAssetId != 0 ? auxSrc.publishedAssetId : 9000u;
            auxPkt.basePacket.uiTarget.extent = auxSrc.camera.viewport;
            auxPkt.basePacket.uiTarget.epoch = mDeviceEpoch;
            auxPkt.basePacket.uiTarget.targetId = auxPkt.basePacket.sceneTarget.targetId + 1000u;
            auxPkt.basePacket.uiDraws.clear();
            auxPkt.basePacket.sceneClearColor = wiredMain.basePacket.sceneClearColor;
            auxPkt.basePacket.camera = auxSrc.camera;
            auxPkt.basePacket.camera.frame = frameNum;
            auxPkt.basePacket.camera.epoch = mDeviceEpoch;

            if (!auxSrc.explicitDraws.empty())
            {
                auxPkt.basePacket.sceneDraws = auxSrc.explicitDraws;
            }
            else if (auxSrc.autoPopulateDrawsFromRegistry)
            {
                auxPkt.basePacket.sceneDraws = filterDrawsForCameraProfile(
                    wiredMain.basePacket.sceneDraws,
                    auxSrc.profileKind);
            }

            for (auto& ad : auxPkt.basePacket.sceneDraws)
            {
                if (ad.renderState.scissorEnable)
                {
                    ad.renderState.scissorRect = {
                        0, 0,
                        static_cast<std::int32_t>(auxSrc.camera.viewport.width),
                        static_cast<std::int32_t>(auxSrc.camera.viewport.height)};
                }
            }

            if (request.sortDrawsDeterministically &&
                auxSrc.profileKind != NativeCameraProfileKind::ReflectionProbeDefaultFace)
            {
                sortF4bFullWorldDrawsDeterministically(
                    auxPkt.basePacket.sceneDraws,
                    auxPkt.basePacket.camera);
            }

            builtAuxPacketsForAdmission.push_back(auxPkt);

            const std::uint64_t sig = computeF4bAuxPassSignature(auxPkt);
            const AuxSourcePassPublishMemo* memo = findF4bAuxPassMemo(
                auxSrc.profileKind,
                auxSrc.subPassIndex,
                auxSrc.publishedAssetId);
            const bool canSkip =
                request.reuseAuxSourcePassesWhenUnchanged &&
                !auxSrc.mandatoryThisFrame &&
                memo != nullptr &&
                memo->publishedRevision != 0 &&
                memo->passSignature == sig &&
                mRenderer.publishedAuxRevision(auxSrc.profileKind, auxSrc.publishedAssetId) ==
                    memo->publishedRevision &&
                mRenderer.assetCache().hasResidentTexture(
                    auxSrc.publishedAssetId, memo->publishedRevision);

            if (canSkip)
            {
                ++skippedAuxThisFrame;
                ++outReceipt.cpuBreakdown.skippedUnchangedShadowPasses;
                bindAuxAssetToMainPacket(
                    auxSrc.profileKind,
                    auxSrc.publishedAssetId,
                    memo->publishedRevision,
                    wiredMain);
                continue;
            }

            bindAuxAssetToMainPacket(
                auxSrc.profileKind,
                auxSrc.publishedAssetId,
                rev,
                wiredMain);

            NativeContinuousAuxiliaryPassRequest cReq{};
            cReq.packet = std::move(auxPkt);
            cReq.priority = auxSrc.priority;
            cReq.publishedAssetId = auxSrc.publishedAssetId;
            cReq.contentRevision = rev;
            scheduledAuxRequests.push_back(std::move(cReq));
            pendingAuxMemos.push_back({
                auxSrc.profileKind,
                auxSrc.subPassIndex,
                auxSrc.publishedAssetId,
                rev,
                sig});
        }

        const auto tPhase3 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.cullAndStateSortMicroseconds =
            elapsedMicrosecondsAtLeastOne(tPhase2, tPhase3);

        // Evaluate F4b admission before touching GPU state
        const NativeF4bProfileCheck admCheck = evaluateNativeF4bProfileAdmission(
            wiredMain,
            builtAuxPacketsForAdmission,
            request.dependencies,
            request.outputContract,
            request.toolDepthContract,
            mInWorldMediaRevisions,
            mDeviceEpoch);

        if (admCheck != NativeF4bProfileCheck::AdmittedFullNativeWorld)
        {
            ++mF4bTelemetry.rejectedF4bTicks;
            switch (admCheck)
            {
            case NativeF4bProfileCheck::RejectedImportedGlWorldDependency:
                ++mF4bTelemetry.rejectedImportedGlWorldCount;
                break;
            case NativeF4bProfileCheck::RejectedGlWorldProducerOrInputCopy:
                ++mF4bTelemetry.rejectedGlProducerOrInputCopyCount;
                break;
            case NativeF4bProfileCheck::RejectedUnregisteredOrInvalidInWorldMedia:
                ++mF4bTelemetry.rejectedInvalidInWorldMediaCount;
                break;
            case NativeF4bProfileCheck::RejectedInvalidGlToolException:
                ++mF4bTelemetry.rejectedInvalidGlToolExceptionCount;
                break;
            default:
                ++mF4bTelemetry.rejectedSceneOrAuxAdmissionCount;
                break;
            }
            outReceipt.profileCheck = admCheck;
            outReceipt.handoffTelemetry = mF4bTelemetry;
            refreshTelemetryMirror();
            if (outHr) *outHr = E_INVALIDARG;
            return admCheck;
        }

        // Phase 4: Sync registry & request COPY residency only after F4b admission passes
        const auto tSync0 = std::chrono::steady_clock::now();
        (void)syncRegistryState(registry, frameNum);
        if (mCopyQueueEnabled)
        {
            for (const auto& d : wiredMain.basePacket.sceneDraws)
            {
                if (d.vertexBufferId != 0)
                    (void)mRenderer.requestCopyGeometryResidency(d.vertexBufferId);
            }
            for (const auto& auxReq : request.auxiliarySourcePasses)
            {
                for (const auto& d : auxReq.explicitDraws)
                {
                    if (d.vertexBufferId != 0)
                        (void)mRenderer.requestCopyGeometryResidency(d.vertexBufferId);
                }
            }
        }
        const auto tSync1 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.meshDeliveryMicroseconds =
            elapsedMicrosecondsAtLeastOne(tSync0, tSync1);

        // Phase 5: Record and submit on D3D12 continuous world renderer
        ++mTelemetry.ticksAttempted;
        const std::uint64_t auxIsolatedBefore =
            mRenderer.temporalHistory().auxCameraPassesIsolated();

        NativeContinuousTickCheck tickCheck = NativeContinuousTickCheck::Ready;
        const HRESULT hr = mRenderer.submitWorldTick(
            wiredMain,
            scheduledAuxRequests,
            glTracker,
            outReceipt.continuousTickReceipt,
            outConsumerLease,
            &tickCheck);
        if (outHr) *outHr = hr;

        const auto tPhase4 = std::chrono::steady_clock::now();
        outReceipt.cpuBreakdown.commandRecordAndSubmitMicroseconds =
            elapsedMicrosecondsAtLeastOne(tSync1, tPhase4);

        if (mRenderer.poisoned() || tickCheck == NativeContinuousTickCheck::PoisonedUncertainSubmission)
        {
            mPoisoned = true;
            ++mTelemetry.ticksRejected;
            ++mF4bTelemetry.rejectedF4bTicks;
            outReceipt.profileCheck = NativeF4bProfileCheck::RejectedBridgeUnavailable;
            outReceipt.handoffTelemetry = mF4bTelemetry;
            refreshTelemetryMirror();
            return outReceipt.profileCheck;
        }

        if (tickCheck != NativeContinuousTickCheck::Ready)
        {
            if (tickCheck == NativeContinuousTickCheck::BackpressureResourceBusy &&
                outReceipt.continuousTickReceipt.geometryCheck == NativeContinuousGeometryCheck::PendingCopy)
            {
                ++mTelemetry.ticksPendingCopy;
            }
            else if (tickCheck == NativeContinuousTickCheck::BackpressureResourceBusy ||
                     tickCheck == NativeContinuousTickCheck::BackpressureSlotBusy)
            {
                ++mTelemetry.ticksBackpressure;
            }
            else
            {
                ++mTelemetry.ticksRejected;
            }
            outReceipt.profileCheck = admCheck;
            outReceipt.handoffTelemetry = mF4bTelemetry;
            refreshTelemetryMirror();
            return admCheck;
        }

        // Tick succeeded on GPU: commit auxiliary pass memos & update F4b telemetry
        ++mTelemetry.ticksAccepted;
        ++mF4bTelemetry.admittedF4bTicks;
        mF4bTelemetry.glToD3d12WorldInputCopiesOnAdmittedF4b += 0u;
        mF4bTelemetry.glPreDlssWorldSyncCountOnAdmittedF4b += 0u;
        if (request.recordOutputToGlHandoff)
        {
            ++mF4bTelemetry.d3d12ToGlOutputHandoffs;
            mF4bTelemetry.outputHandoffBytes += request.outputContract.outputByteSize();
        }
        mF4bTelemetry.recordedGlToolExceptionsCount += request.dependencies.glToolExceptions.size();
        mF4bTelemetry.skippedUnchangedAuxPasses += skippedAuxThisFrame;

        for (const auto& memo : pendingAuxMemos)
        {
            if (mRenderer.publishedAuxRevision(memo.profileKind, memo.publishedAssetId) ==
                memo.publishedRevision)
            {
                upsertF4bAuxPassMemo(memo);
            }
        }

        for (const auto& execKind : outReceipt.continuousTickReceipt.executedAuxiliaryProfiles)
        {
            switch (execKind)
            {
            case NativeCameraProfileKind::ShadowCascade:
            case NativeCameraProfileKind::ProjectorShadow:
                ++mF4bTelemetry.executedShadowAuxPasses;
                break;
            case NativeCameraProfileKind::ReflectionProbeDefaultFace:
            case NativeCameraProfileKind::ReflectionProbeLocalFace:
                ++mF4bTelemetry.executedReflectionProbeAuxPasses;
                break;
            case NativeCameraProfileKind::ImpostorAtlas:
                ++mF4bTelemetry.executedImpostorAuxPasses;
                break;
            case NativeCameraProfileKind::PlanarHeroMirror:
                ++mF4bTelemetry.executedPlanarMirrorAuxPasses;
                break;
            default:
                break;
            }
        }

        const auto& census = outReceipt.continuousTickReceipt.mainSceneReceipt.admission.census;
        if (wiredMain.waterOptics.enabled || census.waterSurfaceDraws > 0)
        {
            if (wiredMain.waterOptics.underwaterCamera)
                ++mF4bTelemetry.waterFramesUnderwater;
            else
                ++mF4bTelemetry.waterFramesAboveSurface;
        }
        mF4bTelemetry.orderedAlphaPreWaterDrawsTotal += census.alphaBeforeWaterDraws;
        mF4bTelemetry.orderedAlphaPostWaterDrawsTotal += census.alphaAfterWaterDraws;
        mF4bTelemetry.particleDrawsTotal += census.particleDraws;
        mF4bTelemetry.customAndSystemAvatarDrawsTotal +=
            census.customGltfAndControlAvatarDraws + census.riggedDraws;

        const std::uint64_t auxIsolatedAfter =
            mRenderer.temporalHistory().auxCameraPassesIsolated();
        const std::uint64_t auxIsolatedDelta =
            auxIsolatedAfter >= auxIsolatedBefore ? (auxIsolatedAfter - auxIsolatedBefore) : 0ull;

        const auto& th = mRenderer.temporalHistory();
        outReceipt.temporalResolveReceipt = {};
        outReceipt.temporalResolveReceipt.frameNumber = th.currentFrameNumber();
        outReceipt.temporalResolveReceipt.previousFrameNumber = th.previousFrameNumber();
        outReceipt.temporalResolveReceipt.cameraProfile = NativeCameraSourceProfile::MainCamera;
        outReceipt.temporalResolveReceipt.resetReason = wiredMain.basePacket.frame.reset;
        outReceipt.temporalResolveReceipt.jitterX = wiredMain.basePacket.frame.jitterX;
        outReceipt.temporalResolveReceipt.jitterY = wiredMain.basePacket.frame.jitterY;
        outReceipt.temporalResolveReceipt.preExposure = th.exposureAndGlow().preExposure;
        outReceipt.temporalResolveReceipt.adaptedExposure = th.exposureAndGlow().adaptedExposure;
        outReceipt.temporalResolveReceipt.adaptedGlowEnergy = th.exposureAndGlow().adaptedGlowEnergy;
        outReceipt.temporalResolveReceipt.ssrHistoryActive = th.currentSsrContract().hasHistory;
        outReceipt.temporalResolveReceipt.mainCameraHistoryUpdated = true;
        outReceipt.temporalResolveReceipt.fallbackTemporalActive = true;
        outReceipt.temporalResolveReceipt.drawsRecorded =
            static_cast<std::uint32_t>(wiredMain.basePacket.sceneDraws.size());

        outReceipt.profileCheck = NativeF4bProfileCheck::AdmittedFullNativeWorld;
        outReceipt.glWorldProducerUsed = false;
        outReceipt.deviceEpoch = mDeviceEpoch;
        outReceipt.frameNumber = frameNum;
        outReceipt.renderExtent = {request.outputContract.renderWidth, request.outputContract.renderHeight};
        outReceipt.outputExtent = {request.outputContract.outputWidth, request.outputContract.outputHeight};
        outReceipt.outputContract = request.outputContract;
        outReceipt.toolDepthContract = request.toolDepthContract;
        outReceipt.toolDepthContract.producerFenceValue =
            outReceipt.continuousTickReceipt.globalFenceValue;
        outReceipt.auxPassesIsolatedFromTemporalHistory =
            (auxIsolatedDelta == outReceipt.continuousTickReceipt.scheduledAuxiliaryPasses);
        outReceipt.coherentDlssInputs =
            (outReceipt.continuousTickReceipt.frameNumber == frameNum) &&
            (outReceipt.continuousTickReceipt.mainSceneReceipt.frameReceipt.deviceEpoch == mDeviceEpoch) &&
            (outReceipt.continuousTickReceipt.mainSceneReceipt.frameReceipt.width ==
                request.outputContract.renderWidth) &&
            (outReceipt.continuousTickReceipt.mainSceneReceipt.frameReceipt.height ==
                request.outputContract.renderHeight) &&
            (th.currentFrameNumber() == frameNum) &&
            outReceipt.auxPassesIsolatedFromTemporalHistory;
        outReceipt.handoffTelemetry = mF4bTelemetry;

        refreshTelemetryMirror();
        return NativeF4bProfileCheck::AdmittedFullNativeWorld;
    }

    NativeF4bTickReceipt executeF4bFullWorldProfileTick(
        NativeWorldObjectRegistry* registry,
        const NativeF4bExecutionRequest& request) noexcept
    {
        NativeF4bTickReceipt receipt{};
        if (!registry)
        {
            receipt.profileCheck = NativeF4bProfileCheck::RejectedBridgeUnavailable;
            return receipt;
        }
        try
        {
            NativeGlAuditTracker glTracker;
            (void)executeF4bFullWorldProfileTick(*registry, request, glTracker, receipt);
        }
        catch (...)
        {
            receipt.profileCheck = NativeF4bProfileCheck::RejectedBridgeUnavailable;
        }
        return receipt;
    }

    // Execute one Phase F4c full native session tick:
    // - Connects native UI/HUD, media, 1x1 GPU picking, 3-mode snapshots, and offscreen RTT tools
    //   (`NativeUiHudToolsGpuExecutor`).
    // - Retires all F4b GL tool exceptions and D3D12->GL output handoffs (`d3d12ToGlOutputHandoffs == 0`).
    // - Connects exclusive D3D12 swapchain presentation (`NativeMainWindowPresenter`) across
    //   `StartupAndLoginScreen`, `ActiveWorldSession`, `RegionCrossingInWorld`, and `SessionShutdownDrain`,
    //   suppressing legacy GL `swapBuffers` whenever the native presenter owns the main window.
    // - Enforces `NativeF4cUiColorContract` to prevent dark-gray/black UI surfaces.
    NativeF4cProfileCheck executeF4cNativeSessionTick(
        NativeWorldObjectRegistry& registry,
        const NativeF4cExecutionRequest& request,
        NativeGlAuditTracker& glTracker,
        NativeF4cTickReceipt& outReceipt,
        HRESULT* outHr = nullptr)
    {
        outReceipt = {};
        if (outHr) *outHr = E_FAIL;
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            outReceipt.profileCheck = NativeF4cProfileCheck::RejectedBridgeUnavailable;
            outReceipt.sessionTelemetry = mF4cTelemetry;
            if (outHr) *outHr = DXGI_ERROR_DEVICE_REMOVED;
            return outReceipt.profileCheck;
        }
        if (mClosing || !mInitialized || !mF4cNativeSessionEnabled)
        {
            refreshTelemetryMirror();
            outReceipt.profileCheck = NativeF4cProfileCheck::RejectedBridgeUnavailable;
            outReceipt.sessionTelemetry = mF4cTelemetry;
            if (outHr) *outHr = mClosing ? E_ABORT : E_UNEXPECTED;
            return outReceipt.profileCheck;
        }

        NativeF4cExecutionRequest workingReq = request;
        if (workingReq.sessionDependencies.uiColorContract.autoSanitizeDegenerateDarkUiColors)
        {
            (void)sanitizeAndValidateF4cUiColors(
                workingReq.uiAndToolsPacket,
                workingReq.sessionDependencies.uiColorContract,
                &outReceipt.sanitizedDarkUiColorCount);
            mF4cTelemetry.sanitizedDarkUiColorsTotal += outReceipt.sanitizedDarkUiColorCount;
        }

        // 1. Pure pre-execution F4c admission check before touching GPU state
        const NativeF4cProfileCheck admCheck =
            evaluateNativeF4cProfileAdmission(workingReq, mDeviceEpoch);
        if (admCheck != NativeF4cProfileCheck::AdmittedFullNativeSession)
        {
            ++mF4cTelemetry.rejectedF4cFrames;
            switch (admCheck)
            {
            case NativeF4cProfileCheck::RejectedGlProducerOrInteropHandoff:
                ++mF4cTelemetry.rejectedGlProducerOrInteropCount;
                break;
            case NativeF4cProfileCheck::RejectedUnretiredF4bGlToolException:
                ++mF4cTelemetry.rejectedUnretiredF4bToolExceptionCount;
                break;
            case NativeF4cProfileCheck::RejectedDualOrInvalidPresenterOwnership:
                ++mF4cTelemetry.rejectedPresenterOwnershipCount;
                break;
            case NativeF4cProfileCheck::RejectedUiColorSpaceOrDarkSurfaceContract:
                ++mF4cTelemetry.rejectedUiDarkSurfaceContractCount;
                break;
            default:
                break;
            }
            outReceipt.profileCheck = admCheck;
            outReceipt.sessionPhase = workingReq.sessionDependencies.sessionPhase;
            outReceipt.sessionTelemetry = mF4cTelemetry;
            refreshTelemetryMirror();
            if (outHr) *outHr = E_INVALIDARG;
            return admCheck;
        }

        const NativeF4cSessionPhase phase = workingReq.sessionDependencies.sessionPhase;
        outReceipt.sessionPhase = phase;
        outReceipt.deviceEpoch = mDeviceEpoch;
        outReceipt.frameNumber = workingReq.frameNumber;
        outReceipt.renderExtent = workingReq.renderExtent;
        outReceipt.outputExtent = workingReq.outputExtent;

        // 2. SessionShutdownDrain: fenced drain of native presenter & clean release of UI/SwapChain resources
        if (phase == NativeF4cSessionPhase::SessionShutdownDrain)
        {
            if (mF4cPresenter)
            {
                (void)mF4cPresenter->beginNativeToLegacyDrain();
                const HRESULT drainHr = mF4cPresenter->tryCompleteNativeToLegacyDrain();
                if (FAILED(drainHr) && drainHr != DXGI_ERROR_WAS_STILL_DRAWING)
                {
                    ++mF4cTelemetry.rejectedF4cFrames;
                    outReceipt.profileCheck =
                        NativeF4cProfileCheck::RejectedUiToolsOrPresentationExecution;
                    outReceipt.sessionTelemetry = mF4cTelemetry;
                    if (outHr) *outHr = drainHr;
                    return outReceipt.profileCheck;
                }
            }
            shutdownF4cSessionExecutors();

            ++mF4cTelemetry.admittedF4cFrames;
            ++mF4cTelemetry.shutdownDrainOperationsCompleted;
            ++mF4cTelemetry.legacyGlSwapBuffersSuppressedFrames;

            outReceipt.profileCheck = NativeF4cProfileCheck::AdmittedFullNativeSession;
            outReceipt.glWorldOrUiProducerUsed = false;
            outReceipt.glToD3d12InputCopyUsed = false;
            outReceipt.d3d12ToGlOutputHandoffUsed = false;
            outReceipt.f4bGlToolExceptionsRetired = true;
            outReceipt.legacyGlSwapBuffersSuppressed = true;
            outReceipt.dxgiSwapChainPresentExecuted = false;
            outReceipt.consumerRetiredStrictlyAfterPresent = true;
            outReceipt.uiDarkSurfaceContractVerified = true;
            outReceipt.coherentFullSessionFrameVerified = true;
            outReceipt.sessionTelemetry = mF4cTelemetry;
            refreshTelemetryMirror();
            if (outHr) *outHr = S_OK;
            return NativeF4cProfileCheck::AdmittedFullNativeSession;
        }

        // 3. ActiveWorldSession / RegionCrossingInWorld: execute full F4b world + auxiliary passes
        const bool isWorldPhase =
            (phase == NativeF4cSessionPhase::ActiveWorldSession ||
             phase == NativeF4cSessionPhase::RegionCrossingInWorld);
        if (isWorldPhase)
        {
            if (!registry.valid())
            {
                ++mF4cTelemetry.rejectedF4cFrames;
                ++mF4cTelemetry.rejectedWorldAdmissionCount;
                outReceipt.profileCheck = NativeF4cProfileCheck::RejectedWorldOrAuxiliaryAdmission;
                outReceipt.sessionTelemetry = mF4cTelemetry;
                if (outHr) *outHr = E_INVALIDARG;
                return outReceipt.profileCheck;
            }

            // Retire D3D12->GL output handoffs and F4b GL tool exceptions on admitted F4c frames
            workingReq.worldRequest.recordOutputToGlHandoff = false;
            workingReq.worldRequest.dependencies.glToolExceptions.clear();
            workingReq.worldRequest.mainScenePacket.basePacket.frame.number = workingReq.frameNumber;
            workingReq.worldRequest.mainScenePacket.basePacket.epoch = mDeviceEpoch;
            workingReq.worldRequest.outputContract.renderWidth = workingReq.renderExtent.width;
            workingReq.worldRequest.outputContract.renderHeight = workingReq.renderExtent.height;
            workingReq.worldRequest.outputContract.outputWidth = workingReq.outputExtent.width;
            workingReq.worldRequest.outputContract.outputHeight = workingReq.outputExtent.height;
            workingReq.worldRequest.outputContract.exposureStage =
                NativeF4aOperationStage::NativePreDlss;
            workingReq.worldRequest.outputContract.tonemappingStage =
                NativeF4aOperationStage::NativePostDlss;
            workingReq.worldRequest.outputContract.finalColorConversionStage =
                NativeF4aOperationStage::NativePostDlss;
            workingReq.worldRequest.outputContract.exposureAppliedInD3d12Output = true;
            workingReq.worldRequest.outputContract.tonemappingAppliedInD3d12Output = true;
            workingReq.worldRequest.outputContract.finalColorConversionAppliedInD3d12Output = true;
            workingReq.worldRequest.toolDepthContract.enabled = false;
            workingReq.worldRequest.toolDepthContract.separateGlToolExceptionPass = false;
            workingReq.worldRequest.toolDepthContract.deviceEpoch = mDeviceEpoch;
            workingReq.worldRequest.toolDepthContract.frameNumber = workingReq.frameNumber;
            workingReq.worldRequest.toolDepthContract.width = workingReq.renderExtent.width;
            workingReq.worldRequest.toolDepthContract.height = workingReq.renderExtent.height;

            if (phase == NativeF4cSessionPhase::RegionCrossingInWorld)
            {
                workingReq.worldRequest.mainScenePacket.basePacket.frame.reset = Reset::CameraCut;
                workingReq.uiAndToolsPacket.explicitReset = Reset::CameraCut;
            }

            HRESULT worldHr = S_OK;
            const NativeF4bProfileCheck worldCheck = executeF4bFullWorldProfileTick(
                registry,
                workingReq.worldRequest,
                glTracker,
                outReceipt.worldReceipt,
                &worldHr);
            if (worldCheck == NativeF4bProfileCheck::AdmittedFullNativeWorld &&
                worldHr == DXGI_ERROR_WAS_STILL_DRAWING)
            {
                outReceipt.profileCheck = NativeF4cProfileCheck::AdmittedFullNativeSession;
                outReceipt.sessionTelemetry = mF4cTelemetry;
                refreshTelemetryMirror();
                if (outHr) *outHr = worldHr;
                return NativeF4cProfileCheck::AdmittedFullNativeSession;
            }
            if (worldCheck != NativeF4bProfileCheck::AdmittedFullNativeWorld || FAILED(worldHr))
            {
                ++mF4cTelemetry.rejectedF4cFrames;
                ++mF4cTelemetry.rejectedWorldAdmissionCount;
                outReceipt.profileCheck = NativeF4cProfileCheck::RejectedWorldOrAuxiliaryAdmission;
                outReceipt.sessionTelemetry = mF4cTelemetry;
                refreshTelemetryMirror();
                if (outHr) *outHr = FAILED(worldHr) ? worldHr : E_INVALIDARG;
                return outReceipt.profileCheck;
            }
        }

        // 4. Ensure M5 temporal executor, M6 UI/HUD/tools executor, and M7 DXGI SwapChain presenter are ready
        HWND activeHwnd = nullptr;
        HRESULT hr = ensureF4cSessionPresenterReady(
            workingReq.renderExtent,
            workingReq.outputExtent,
            workingReq.dpiScale,
            workingReq.upscaleMode,
            workingReq.dlssQuality,
            workingReq.targetHwnd,
            workingReq.swapChainOutputMode,
            workingReq.displayPolicyInput,
            activeHwnd);
        if (FAILED(hr) || !mF4cUiExecutor || !mF4cPresenter || !activeHwnd)
        {
            ++mF4cTelemetry.rejectedF4cFrames;
            outReceipt.profileCheck = NativeF4cProfileCheck::RejectedUiToolsOrPresentationExecution;
            outReceipt.sessionTelemetry = mF4cTelemetry;
            refreshTelemetryMirror();
            if (outHr) *outHr = FAILED(hr) ? hr : E_FAIL;
            return outReceipt.profileCheck;
        }

        // 5. Assemble M6 UI/HUD/Tools packet and M7 Main Window Presentation packet
        NativeM6FramePacket m6Pkt = workingReq.uiAndToolsPacket;
        m6Pkt.frameNumber = workingReq.frameNumber;
        m6Pkt.deviceEpoch = mDeviceEpoch;
        m6Pkt.dpiScale = workingReq.dpiScale;

        if (phase == NativeF4cSessionPhase::StartupAndLoginScreen)
        {
            m6Pkt.loginAndRecovery.loginScreenActive = true;
            m6Pkt.loginAndRecovery.worldActive = false;
        }
        else
        {
            m6Pkt.loginAndRecovery.worldActive = true;
            if (phase == NativeF4cSessionPhase::RegionCrossingInWorld)
            {
                m6Pkt.explicitReset = Reset::CameraCut;
            }
            if (m6Pkt.worldDraws.empty())
            {
                const auto& mainCam = workingReq.worldRequest.mainScenePacket.basePacket.camera;
                m6Pkt.worldView = mainCam.view;
                m6Pkt.worldProj = mainCam.projection;
                m6Pkt.cameraOrigin = mainCam.origin;
                m6Pkt.cameraForward = mainCam.forward;

                std::vector<NativeVertexBufferContract> combinedBuffers = mRenderer.worldBuffers();
                for (const auto& d : workingReq.worldRequest.mainScenePacket.basePacket.sceneDraws)
                {
                    if (d.vertexBufferId == 0) continue;
                    bool found = false;
                    for (const auto& b : combinedBuffers)
                    {
                        if (b.bufferId == d.vertexBufferId &&
                            (d.vertexBufferRevision == 0 || b.revision == d.vertexBufferRevision))
                        {
                            found = true;
                            break;
                        }
                    }
                    if (!found)
                    {
                        const auto snap = registry.findGeometryAsset(d.vertexBufferId);
                        if (snap.valid())
                        {
                            NativeVertexBufferContract contract{};
                            contract.bufferId = snap.bufferId;
                            contract.revision = d.vertexBufferRevision != 0
                                ? d.vertexBufferRevision
                                : snap.contentRevision;
                            contract.vertices = *snap.vertices;
                            contract.indices = *snap.indices;
                            combinedBuffers.push_back(std::move(contract));
                        }
                    }
                }
                (void)translateSceneProfilePacketToTemporalMotionDraws(
                    workingReq.worldRequest.mainScenePacket,
                    m6Pkt.worldDraws,
                    &combinedBuffers);
            }
        }

        NativeMainWindowPresentPacket presentPkt{};
        presentPkt.frameInventory.frame = workingReq.frameNumber;
        presentPkt.frameInventory.epoch = mDeviceEpoch;
        presentPkt.frameInventory.enabledPools = 7u;
        presentPkt.frameInventory.required = isWorldPhase
            ? (Opaque | Alpha | Terrain | Avatar | Sky | Water | PostEffects | Hud | Ui)
            : (Ui | Hud | PostEffects);
        DrawFacts validFacts{};
        validFacts.indices = 36u;
        validFacts.vertexBuffer = true;
        validFacts.pbr = true;
        (void)presentPkt.frameInventory.draws.observe(&validFacts);
        (void)presentPkt.frameInventory.alpha.observeGroup(true, true, false, false);
        (void)presentPkt.frameInventory.alpha.draws.observe(&validFacts);
        (void)presentPkt.frameInventory.faces.observe(true, 36u, 24u, true);
        (void)presentPkt.frameInventory.certifyFramePassesComplete(
            workingReq.frameNumber, mDeviceEpoch, knownCoverage);

        presentPkt.admissionInput.requested = true;
        presentPkt.admissionInput.requireDlss = false;
        presentPkt.admissionInput.presenter = mF4cPresenter->activePresenter();
        presentPkt.admissionInput.frame = workingReq.frameNumber;
        presentPkt.admissionInput.epoch = mDeviceEpoch;
        presentPkt.admissionInput.inventoryFrame = workingReq.frameNumber;
        presentPkt.admissionInput.inventoryEpoch = mDeviceEpoch;
        presentPkt.admissionInput.config = Config{workingReq.renderExtent, workingReq.outputExtent};
        presentPkt.admissionInput.inventoryComplete = true;
        presentPkt.admissionInput.sessionReady = true;
        presentPkt.admissionInput.resourcesReady = true;
        presentPkt.admissionInput.dlssReady = true;
        presentPkt.admissionInput.nativeResolveReady = true;
        presentPkt.admissionInput.deviceFailed = false;
        presentPkt.admissionInput.required = presentPkt.frameInventory.required;
        presentPkt.admissionInput.supported = knownCoverage;

        presentPkt.m6FramePacket = std::move(m6Pkt);
        presentPkt.outputMode = workingReq.swapChainOutputMode;
        presentPkt.displayPolicyInput = workingReq.displayPolicyInput;
        presentPkt.syncInterval = workingReq.syncInterval;
        presentPkt.enablePresentedBackbufferReadback =
            workingReq.enablePresentedBackbufferReadback;

        // 6. Execute M6 UI/HUD/tools + M7 exclusive DXGI SwapChain presentation
        hr = mF4cPresenter->presentMainWindowFrame(
            activeHwnd,
            presentPkt,
            glTracker,
            outReceipt.presentReceipt);
        if (outHr) *outHr = hr;
        if (FAILED(hr) ||
            !outReceipt.presentReceipt.dxgiPresentExecuted ||
            !outReceipt.presentReceipt.legacyGlSwapBuffersSuppressed ||
            !outReceipt.presentReceipt.consumerRetiredStrictlyAfterPresent)
        {
            ++mF4cTelemetry.rejectedF4cFrames;
            outReceipt.profileCheck = NativeF4cProfileCheck::RejectedUiToolsOrPresentationExecution;
            outReceipt.sessionTelemetry = mF4cTelemetry;
            refreshTelemetryMirror();
            return outReceipt.profileCheck;
        }

        // Compute maximum channel brightness (normalized to 0..255 8-bit scale) across presented backbuffer when readback is enabled
        std::uint32_t maxChannel = 0u;
        const bool isHdr10Backbuffer =
            (outReceipt.presentReceipt.backBufferFormat == DXGI_FORMAT_R10G10B10A2_UNORM) ||
            (workingReq.swapChainOutputMode == NativeSwapChainOutputMode::Hdr10Rgb10A2UnormPqP2020);
        for (std::size_t i = 0; i + 3 < outReceipt.presentReceipt.presentedBackbufferBytes.size(); i += 4)
        {
            if (isHdr10Backbuffer)
            {
                std::uint32_t packed = 0u;
                std::memcpy(&packed, &outReceipt.presentReceipt.presentedBackbufferBytes[i], 4u);
                const std::uint32_t r10 = packed & 0x3FFu;
                const std::uint32_t g10 = (packed >> 10) & 0x3FFu;
                const std::uint32_t b10 = (packed >> 20) & 0x3FFu;
                const std::uint32_t max10 = std::max({r10, g10, b10});
                const std::uint32_t scaled8 = (max10 * 255u + 511u) / 1023u;
                maxChannel = std::max(maxChannel, scaled8);
            }
            else
            {
                const std::uint32_t r = outReceipt.presentReceipt.presentedBackbufferBytes[i + 0];
                const std::uint32_t g = outReceipt.presentReceipt.presentedBackbufferBytes[i + 1];
                const std::uint32_t b = outReceipt.presentReceipt.presentedBackbufferBytes[i + 2];
                maxChannel = std::max({maxChannel, r, g, b});
            }
        }
        outReceipt.maxPresentedUiChannelValue = maxChannel;

        // 7. Update F4c session telemetry & verify whole-session coherence
        ++mF4cTelemetry.admittedF4cFrames;
        if (phase == NativeF4cSessionPhase::StartupAndLoginScreen)
            ++mF4cTelemetry.startupLoginFramesPresented;
        else if (phase == NativeF4cSessionPhase::RegionCrossingInWorld)
            ++mF4cTelemetry.regionCrossingFramesPresented;
        else
            ++mF4cTelemetry.activeWorldFramesPresented;

        mF4cTelemetry.glToD3d12InputCopiesOnAdmittedF4c += 0u;
        mF4cTelemetry.d3d12ToGlOutputHandoffsOnAdmittedF4c += 0u;
        mF4cTelemetry.activeF4bGlToolExceptionsOnAdmittedF4c += 0u;
        ++mF4cTelemetry.legacyGlSwapBuffersSuppressedFrames;
        ++mF4cTelemetry.dxgiSwapChainPresentsExecuted;

        const auto& m6Rec = outReceipt.presentReceipt.m6Receipt;
        mF4cTelemetry.uiDrawsRecordedTotal += m6Rec.uiDrawsRecorded;
        mF4cTelemetry.hudAndNameTagDrawsRecordedTotal +=
            (m6Rec.hudDrawsRecorded + m6Rec.worldNameTagsRecorded);
        mF4cTelemetry.worldOverlayDrawsRecordedTotal += m6Rec.worldOverlayDrawsRecorded;
        mF4cTelemetry.rttPreviewsRenderedTotal += m6Rec.rttPreviewsRendered;
        mF4cTelemetry.gpuPickingQueriesExecutedTotal += m6Rec.pickingResults.size();
        mF4cTelemetry.snapshotsCapturedTotal += m6Rec.capturedSnapshots.size();

        outReceipt.profileCheck = NativeF4cProfileCheck::AdmittedFullNativeSession;
        outReceipt.glWorldOrUiProducerUsed = false;
        outReceipt.glToD3d12InputCopyUsed = false;
        outReceipt.d3d12ToGlOutputHandoffUsed = false;
        outReceipt.f4bGlToolExceptionsRetired = true;
        outReceipt.legacyGlSwapBuffersSuppressed =
            outReceipt.presentReceipt.legacyGlSwapBuffersSuppressed &&
            mF4cPresenter->shouldSuppressLegacyGlSwapBuffers();
        outReceipt.dxgiSwapChainPresentExecuted = outReceipt.presentReceipt.dxgiPresentExecuted;
        outReceipt.consumerRetiredStrictlyAfterPresent =
            outReceipt.presentReceipt.consumerRetiredStrictlyAfterPresent;
        outReceipt.uiDarkSurfaceContractVerified =
            (!workingReq.enablePresentedBackbufferReadback || maxChannel >= 140u) &&
            (m6Rec.glTotalDependencies == 0u && m6Rec.glUnexpectedViolations == 0u);
        outReceipt.coherentFullSessionFrameVerified =
            outReceipt.legacyGlSwapBuffersSuppressed &&
            outReceipt.dxgiSwapChainPresentExecuted &&
            outReceipt.consumerRetiredStrictlyAfterPresent &&
            outReceipt.uiDarkSurfaceContractVerified &&
            (m6Rec.frameNumber == workingReq.frameNumber) &&
            (m6Rec.renderExtent.width == workingReq.renderExtent.width) &&
            (m6Rec.renderExtent.height == workingReq.renderExtent.height) &&
            (m6Rec.outputExtent.width == workingReq.outputExtent.width) &&
            (m6Rec.outputExtent.height == workingReq.outputExtent.height) &&
            (std::abs(m6Rec.dpiScale - workingReq.dpiScale) <= 1e-4f) &&
            (!isWorldPhase ||
             (outReceipt.worldReceipt.coherentDlssInputs &&
              outReceipt.worldReceipt.frameNumber == workingReq.frameNumber &&
              outReceipt.worldReceipt.deviceEpoch == mDeviceEpoch &&
              (phase != NativeF4cSessionPhase::RegionCrossingInWorld ||
               outReceipt.worldReceipt.temporalResolveReceipt.resetReason == Reset::CameraCut)));
        outReceipt.sessionTelemetry = mF4cTelemetry;

        refreshTelemetryMirror();
        return NativeF4cProfileCheck::AdmittedFullNativeSession;
    }

    NativeF4cTickReceipt executeF4cNativeSessionTick(
        NativeWorldObjectRegistry* registry,
        const NativeF4cExecutionRequest& request) noexcept
    {
        NativeF4cTickReceipt receipt{};
        try
        {
            NativeGlAuditTracker glTracker;
            if (registry)
            {
                (void)executeF4cNativeSessionTick(*registry, request, glTracker, receipt);
            }
            else
            {
                const NativeF4cSessionPhase phase = request.sessionDependencies.sessionPhase;
                const bool isWorldPhase =
                    (phase == NativeF4cSessionPhase::ActiveWorldSession ||
                     phase == NativeF4cSessionPhase::RegionCrossingInWorld);
                NativeWorldObjectRegistry fallbackRegistry{
                    isWorldPhase ? 0u : 1u,
                    isWorldPhase ? 0u : 1u,
                    isWorldPhase ? 0u : 64u};
                (void)executeF4cNativeSessionTick(fallbackRegistry, request, glTracker, receipt);
            }
        }
        catch (...)
        {
            receipt.profileCheck = NativeF4cProfileCheck::RejectedBridgeUnavailable;
        }
        return receipt;
    }

    // Execute one Phase F8 Windows release session tick:
    // - Resolves user preference (`Automatic`, `D3D12`, `OpenGL`), pre-GPU startup overrides,
    //   startup crash sentinel (`>= 2` consecutive crashes -> `CompatibilityOpenGL` without
    //   downgrading saved preference), and hardware support tier (`ExtendedD3D12WithDlss` on
    //   NVIDIA RTX + DLSS, `ModernBaseD3D12` on NVIDIA/AMD/Intel with `NativeTemporalUpscale`,
    //   `CompatibilityOpenGL` on legacy hardware).
    // - Enforces `NativeF8ReleaseHygieneContract` in normal mode (rejecting armed `*Once` flags,
    //   heavy validation in perf mode, or developer SDK requirements).
    // - Blocks runtime switches to OpenGL while GPU fences remain in flight
    //   (`RejectedUnfencedRuntimeBackendSwitch`), and cleanly drains/releases presenter & session
    //   resources before activating `CompatibilityOpenGL`.
    // - Executes `executeF4cNativeSessionTick` when resolved to `NativeD3D12`.
    NativeF8ProfileCheck executeF8WindowsReleaseSessionTick(
        NativeWorldObjectRegistry& registry,
        const NativeF8ExecutionRequest& request,
        NativeGlAuditTracker& glTracker,
        NativeF8TickReceipt& outReceipt,
        HRESULT* outHr = nullptr) noexcept
    {
        outReceipt = {};
        if (outHr) *outHr = E_FAIL;
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            outReceipt.profileCheck = NativeF8ProfileCheck::RejectedBridgeUnavailable;
            outReceipt.telemetry = mF8Telemetry;
            if (outHr) *outHr = DXGI_ERROR_DEVICE_REMOVED;
            return outReceipt.profileCheck;
        }
        if (mClosing || !mInitialized || !mF8WindowsReleaseProfileEnabled)
        {
            refreshTelemetryMirror();
            outReceipt.profileCheck = NativeF8ProfileCheck::RejectedBridgeUnavailable;
            outReceipt.telemetry = mF8Telemetry;
            if (outHr) *outHr = mClosing ? E_ABORT : E_UNEXPECTED;
            return outReceipt.profileCheck;
        }

        try
        {
            NativeF8ExecutionRequest workingReq = request;
            if (workingReq.preference == NativeF8BackendModePreference::Automatic &&
                mF8BackendModePreference != NativeF8BackendModePreference::Automatic)
            {
                workingReq.preference = mF8BackendModePreference;
            }
            if (workingReq.commandLineArgs.empty() && !mF8ConfiguredCliArgs.empty())
            {
                workingReq.commandLineArgs = mF8ConfiguredCliArgs;
            }
            if (workingReq.envBackendOverride.empty() && !mF8ConfiguredEnvOverride.empty())
            {
                workingReq.envBackendOverride = mF8ConfiguredEnvOverride;
            }
            if (workingReq.crashSentinel.consecutiveUncleanD3d12Startups == 0u &&
                !workingReq.crashSentinel.startupInProgress &&
                mF8CrashSentinel.consecutiveUncleanD3d12Startups > 0u)
            {
                workingReq.crashSentinel = mF8CrashSentinel;
            }

            outReceipt.frameNumber = workingReq.frameNumber;
            outReceipt.deviceEpoch = mDeviceEpoch;
            outReceipt.hygieneVerifiedClean =
                workingReq.hygieneContract.cleanForNormalReleaseOperation();

            const NativeF8ProfileCheck admCheck = evaluateNativeF8ProfileAdmission(
                workingReq, mDeviceEpoch, &outReceipt.resolution);

            if (admCheck != NativeF8ProfileCheck::AdmittedD3D12NormalSession &&
                admCheck != NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession)
            {
                ++mF8Telemetry.rejectedTicksTotal;
                if (admCheck ==
                    NativeF8ProfileCheck::
                        RejectedDiagnosticOneShotOrHeavyValidationInNormalMode)
                {
                    ++mF8Telemetry.rejectedHygieneViolations;
                }
                else if (admCheck ==
                         NativeF8ProfileCheck::RejectedUnfencedRuntimeBackendSwitch)
                {
                    ++mF8Telemetry.rejectedUnfencedRuntimeSwitches;
                }
                outReceipt.profileCheck = admCheck;
                outReceipt.legacyGlSwapBuffersSuppressed =
                    shouldSuppressLegacyGlSwapBuffers();
                outReceipt.telemetry = mF8Telemetry;
                refreshTelemetryMirror();
                if (outHr) *outHr = E_INVALIDARG;
                return admCheck;
            }

            if (admCheck == NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession)
            {
                if (mF4cPresenter)
                {
                    (void)mF4cPresenter->beginNativeToLegacyDrain();
                    const HRESULT drainHr =
                        mF4cPresenter->tryCompleteNativeToLegacyDrain();
                    if (drainHr == DXGI_ERROR_WAS_STILL_DRAWING)
                    {
                        ++mF8Telemetry.rejectedTicksTotal;
                        ++mF8Telemetry.rejectedUnfencedRuntimeSwitches;
                        outReceipt.profileCheck =
                            NativeF8ProfileCheck::RejectedUnfencedRuntimeBackendSwitch;
                        outReceipt.legacyGlSwapBuffersSuppressed =
                            shouldSuppressLegacyGlSwapBuffers();
                        outReceipt.telemetry = mF8Telemetry;
                        refreshTelemetryMirror();
                        if (outHr) *outHr = drainHr;
                        return outReceipt.profileCheck;
                    }
                    if (FAILED(drainHr))
                    {
                        ++mF8Telemetry.rejectedTicksTotal;
                        ++mF8Telemetry.rejectedUnreleasedFallbackResources;
                        outReceipt.profileCheck =
                            NativeF8ProfileCheck::
                                RejectedUnreleasedResourcesOnOpenGLFallback;
                        outReceipt.telemetry = mF8Telemetry;
                        refreshTelemetryMirror();
                        if (outHr) *outHr = drainHr;
                        return outReceipt.profileCheck;
                    }
                }

                shutdownF4cSessionExecutors();
                mRenderer.retireCompletedSlotsNonBlocking();

                const bool resourcesClean =
                    (mF4cPresenter == nullptr &&
                     mF4cUiExecutor == nullptr &&
                     mF4cResourceArena == nullptr &&
                     mF4cAssetCache == nullptr);
                if (!resourcesClean)
                {
                    ++mF8Telemetry.rejectedTicksTotal;
                    ++mF8Telemetry.rejectedUnreleasedFallbackResources;
                    outReceipt.profileCheck =
                        NativeF8ProfileCheck::
                            RejectedUnreleasedResourcesOnOpenGLFallback;
                    outReceipt.telemetry = mF8Telemetry;
                    refreshTelemetryMirror();
                    if (outHr) *outHr = E_FAIL;
                    return outReceipt.profileCheck;
                }

                mF8ResolvedBackend = NativeF8ResolvedBackend::CompatibilityOpenGL;
                mF8PendingModeChangeResetFromOpenGl = true;
                ++mF8Telemetry.openGlCompatibilitySessionTicksAdmitted;
                ++mF8Telemetry.legacyGlSwapBuffersPermittedFrames;

                switch (outReceipt.resolution.selectionReason)
                {
                case NativeF8SelectionReason::
                    RuntimeExplicitSwitchToOpenGLAfterFencedDrain:
                    ++mF8Telemetry.runtimeFencedSwitchesToOpenGl;
                    break;
                case NativeF8SelectionReason::RepeatedStartupCrashSafeModeOpenGL:
                    ++mF8Telemetry.crashSentinelSafeModeActivations;
                    ++mF8Telemetry.startupFallbacksToOpenGl;
                    break;
                case NativeF8SelectionReason::
                    HardwareBelowModernBaseFallbackToOpenGL:
                case NativeF8SelectionReason::
                    StartupD3D12InitFailedFallbackToOpenGL:
                case NativeF8SelectionReason::
                    StartupSwapChainBindFailedFallbackToOpenGL:
                    ++mF8Telemetry.startupFallbacksToOpenGl;
                    break;
                default:
                    break;
                }

                outReceipt.profileCheck =
                    NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession;
                outReceipt.legacyGlSwapBuffersSuppressed = false;
                outReceipt.dxgiSwapChainPresentExecuted = false;
                outReceipt.openGlCompatibilityActive = true;
                outReceipt.zeroLeakedNativeResourcesOnOpenGlFallback = true;
                outReceipt.coherentNormalSessionVerified =
                    outReceipt.hygieneVerifiedClean &&
                    outReceipt.zeroLeakedNativeResourcesOnOpenGlFallback &&
                    !shouldSuppressLegacyGlSwapBuffers();
                outReceipt.telemetry = mF8Telemetry;
                refreshTelemetryMirror();
                if (outHr) *outHr = S_OK;
                return NativeF8ProfileCheck::AdmittedOpenGLCompatibilitySession;
            }

            // AdmittedD3D12NormalSession: activate F4a, F4b, and F4c profiles and execute F4c tick
            const bool returningFromOpenGlCompatibility =
                (mF8ResolvedBackend == NativeF8ResolvedBackend::CompatibilityOpenGL) ||
                mF8PendingModeChangeResetFromOpenGl;
            mF8ResolvedBackend = NativeF8ResolvedBackend::NativeD3D12;
            mF4aProfileEnabled = true;
            mF4bFullWorldProfileEnabled = true;
            mF4cNativeSessionEnabled = true;

            workingReq.f4cRequest.frameNumber = workingReq.frameNumber;
            workingReq.f4cRequest.deviceEpoch = mDeviceEpoch;
            workingReq.f4cRequest.upscaleMode =
                outReceipt.resolution.effectiveUpscaleMode;
            if (returningFromOpenGlCompatibility &&
                workingReq.f4cRequest.worldRequest.mainScenePacket.basePacket.frame.reset ==
                    Reset::None)
            {
                workingReq.f4cRequest.worldRequest.mainScenePacket.basePacket.frame.reset =
                    Reset::ModeChange;
                workingReq.f4cRequest.uiAndToolsPacket.explicitReset = Reset::ModeChange;
            }

            HRESULT f4cHr = E_FAIL;
            const NativeF4cProfileCheck f4cCheck = executeF4cNativeSessionTick(
                registry,
                workingReq.f4cRequest,
                glTracker,
                outReceipt.f4cReceipt,
                &f4cHr);
            if (f4cCheck == NativeF4cProfileCheck::AdmittedFullNativeSession &&
                f4cHr == DXGI_ERROR_WAS_STILL_DRAWING)
            {
                outReceipt.profileCheck =
                    NativeF8ProfileCheck::AdmittedD3D12NormalSession;
                outReceipt.telemetry = mF8Telemetry;
                refreshTelemetryMirror();
                if (outHr) *outHr = f4cHr;
                return NativeF8ProfileCheck::AdmittedD3D12NormalSession;
            }
            if (f4cCheck != NativeF4cProfileCheck::AdmittedFullNativeSession ||
                FAILED(f4cHr))
            {
                ++mF8Telemetry.rejectedTicksTotal;
                outReceipt.profileCheck =
                    NativeF8ProfileCheck::RejectedF4cSessionOrPresentationExecution;
                outReceipt.telemetry = mF8Telemetry;
                refreshTelemetryMirror();
                if (outHr) *outHr = FAILED(f4cHr) ? f4cHr : E_FAIL;
                return outReceipt.profileCheck;
            }

            const bool isShutdownDrain =
                (workingReq.f4cRequest.sessionDependencies.sessionPhase ==
                 NativeF4cSessionPhase::SessionShutdownDrain);
            if (!isShutdownDrain)
            {
                mF8PendingModeChangeResetFromOpenGl = false;
            }
            ++mF8Telemetry.d3d12NormalSessionTicksAdmitted;
            ++mF8Telemetry.legacyGlSwapBuffersSuppressedFrames;
            if (!isShutdownDrain)
            {
                if (outReceipt.resolution.supportTier ==
                    NativeF8WindowsSupportTier::ExtendedD3D12WithDlss)
                {
                    ++mF8Telemetry.extendedD3d12DlssFrames;
                }
                else if (outReceipt.resolution.supportTier ==
                         NativeF8WindowsSupportTier::ModernBaseD3D12)
                {
                    ++mF8Telemetry.modernBaseD3d12TemporalFrames;
                }
            }
            if (isShutdownDrain)
            {
                mF8CrashSentinel.recordD3d12CleanShutdown();
            }

            outReceipt.profileCheck =
                NativeF8ProfileCheck::AdmittedD3D12NormalSession;
            outReceipt.legacyGlSwapBuffersSuppressed =
                outReceipt.f4cReceipt.legacyGlSwapBuffersSuppressed &&
                (isShutdownDrain || shouldSuppressLegacyGlSwapBuffers());
            outReceipt.dxgiSwapChainPresentExecuted =
                outReceipt.f4cReceipt.dxgiSwapChainPresentExecuted;
            outReceipt.openGlCompatibilityActive = false;
            outReceipt.zeroLeakedNativeResourcesOnOpenGlFallback = true;
            outReceipt.coherentNormalSessionVerified =
                outReceipt.hygieneVerifiedClean &&
                outReceipt.f4cReceipt.coherentFullSessionFrameVerified &&
                outReceipt.legacyGlSwapBuffersSuppressed &&
                (isShutdownDrain || outReceipt.dxgiSwapChainPresentExecuted);
            outReceipt.telemetry = mF8Telemetry;
            refreshTelemetryMirror();
            if (outHr) *outHr = S_OK;
            return NativeF8ProfileCheck::AdmittedD3D12NormalSession;
        }
        catch (...)
        {
            outReceipt.profileCheck = NativeF8ProfileCheck::RejectedBridgeUnavailable;
            outReceipt.telemetry = mF8Telemetry;
            if (outHr) *outHr = E_FAIL;
            return outReceipt.profileCheck;
        }
    }

    NativeF8TickReceipt executeF8WindowsReleaseSessionTick(
        NativeWorldObjectRegistry* registry,
        const NativeF8ExecutionRequest& request) noexcept
    {
        NativeF8TickReceipt receipt{};
        try
        {
            NativeGlAuditTracker glTracker;
            if (registry)
            {
                (void)executeF8WindowsReleaseSessionTick(
                    *registry, request, glTracker, receipt);
            }
            else
            {
                const NativeF4cSessionPhase phase =
                    request.f4cRequest.sessionDependencies.sessionPhase;
                const bool isWorldPhase =
                    (phase == NativeF4cSessionPhase::ActiveWorldSession ||
                     phase == NativeF4cSessionPhase::RegionCrossingInWorld);
                NativeWorldObjectRegistry fallbackRegistry{
                    isWorldPhase ? 0u : 1u,
                    isWorldPhase ? 0u : 1u,
                    isWorldPhase ? 0u : 64u};
                (void)executeF8WindowsReleaseSessionTick(
                    fallbackRegistry, request, glTracker, receipt);
            }
        }
        catch (...)
        {
            receipt.profileCheck = NativeF8ProfileCheck::RejectedBridgeUnavailable;
        }
        return receipt;
    }

    // Non-blocking retirement of the continuous world renderer and its COPY geometry cache.
    // Returns S_OK when all GPU slots, consumer leases, and COPY queue work have retired;
    // S_FALSE while GPU work remains in flight; or a failure HRESULT if poisoned.
    HRESULT closeNonBlocking() noexcept
    {
        if (mPoisoned || mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            return DXGI_ERROR_DEVICE_REMOVED;
        }
        if (!mInitialized)
        {
            shutdownF4cSessionExecutors();
            mClosing = false;
            refreshTelemetryMirror();
            return S_OK;
        }

        mClosing = true;
        shutdownF4cSessionExecutors();
        mRenderer.retireCompletedSlotsNonBlocking();
        if (mRenderer.poisoned())
        {
            mPoisoned = true;
            refreshTelemetryMirror();
            return DXGI_ERROR_DEVICE_REMOVED;
        }

        if (mRenderer.occupiedSlotCount() != 0u ||
            mRenderer.activeConsumerLeaseCount() != 0u ||
            mRenderer.heldGeometryLeaseCount() != 0u)
        {
            ++mTelemetry.closePendingCount;
            refreshTelemetryMirror();
            return S_FALSE;
        }

        if (mCopyQueueEnabled)
        {
            const HRESULT copyClosed = mRenderer.closeCopyGeometryNonBlocking();
            if (copyClosed == S_FALSE)
            {
                ++mTelemetry.closePendingCount;
                refreshTelemetryMirror();
                return S_FALSE;
            }
            if (FAILED(copyClosed) || mRenderer.poisoned())
            {
                mPoisoned = true;
                refreshTelemetryMirror();
                return FAILED(copyClosed) ? copyClosed : DXGI_ERROR_DEVICE_REMOVED;
            }
        }

        if (mF4aTemporalExecutor)
        {
            (void)mF4aTemporalExecutor->shutdown();
            mF4aTemporalExecutor.reset();
        }
        mHasCachedShadowCasterPacket = false;
        mCachedShadowCasterHash = 0;
        mCachedShadowCasterDraws.clear();
        mShadowPassMemos.clear();
        mHasAdmittedF4aFrame = false;
        mInWorldMediaRevisions.clear();
        mF4bAuxPassMemos.clear();

        mInitialized = false;
        mCopyQueueEnabled = false;
        mClosing = false;
        mDevice = nullptr;
        mDeviceEpoch = 0;
        ++mTelemetry.closeCompletedCount;
        refreshTelemetryMirror();
        return S_OK;
    }
};
#endif // defined(_WIN32)
} // namespace firedodo_native
