// <FS:Firedodo>
// firedodo_d3d12_backend_interop.cpp
// D3D12 Device/Queue initialization, DXGI VRAM budget monitoring, and native NGX session management.

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge_internal.h"
#include "firedodo_d3d12_dxr_support_internal.h"
#include "firedodo_d3d12_caps_internal.h"
#include "firedodo_streamline_runtime.h"

#include <atomic>
#include <d3d12sdklayers.h>
#include <filesystem>

extern std::uint64_t firedodoQueryD3D12TrackedUploadRingBytes() noexcept;

namespace
{
    std::atomic<bool> gFiredodoStagedDlssRrRuntimeAvailable{false};
}

bool firedodoIsStagedDlssRrRuntimeAvailable() noexcept
{
    return gFiredodoStagedDlssRrRuntimeAvailable.load(std::memory_order_acquire);
}

EFiredodoDLSSMode FiredodoRenderBridge::getDLSSMode() const
{
    if (!gSavedSettings.controlExists("RenderDLSSMode"))
    {
        return mDLSSMode;
    }
    static LLCachedControl<U32> mode(gSavedSettings, "RenderDLSSMode",
                                     static_cast<U32>(EFiredodoDLSSMode::Quality));
    const U32 rawMode = mode();
    if (rawMode > static_cast<U32>(EFiredodoDLSSMode::DLAA))
    {
        return EFiredodoDLSSMode::Quality;
    }
    return static_cast<EFiredodoDLSSMode>(rawMode);
}

void FiredodoRenderBridge::setDLSSMode(EFiredodoDLSSMode mode)
{
    const U32 rawMode = static_cast<U32>(mode);
    const EFiredodoDLSSMode sanitizedMode =
        (rawMode <= static_cast<U32>(EFiredodoDLSSMode::DLAA))
        ? mode
        : EFiredodoDLSSMode::Quality;

    if (gSavedSettings.controlExists("RenderDLSSMode") &&
        gSavedSettings.getU32("RenderDLSSMode") != static_cast<U32>(sanitizedMode))
    {
        gSavedSettings.setU32("RenderDLSSMode", static_cast<U32>(sanitizedMode));
    }
    if (gSavedSettings.controlExists("RenderFSAAType"))
    {
        const U32 curFsaa = gSavedSettings.getU32("RenderFSAAType");
        if (sanitizedMode != EFiredodoDLSSMode::Disabled && curFsaa != 3u)
        {
            gSavedSettings.setU32("RenderFSAAType", 3u);
        }
        else if (sanitizedMode == EFiredodoDLSSMode::Disabled && curFsaa == 3u)
        {
            gSavedSettings.setU32("RenderFSAAType", 0u);
        }
    }

    if (mDLSSMode == sanitizedMode)
    {
        return;
    }

    // An explicit Off/On permits one fresh feature after a returned SDK error.
    // Prepare retires the old feature behind its queue fence before recreating it.
    if (mDLSSSessionFault == DLSSSessionFault::EvaluationError &&
        mDLSSMode == EFiredodoDLSSMode::Disabled && sanitizedMode != EFiredodoDLSSMode::Disabled &&
        mD3D12SwapChainActive && mD3D12Device && !mNGXCleanupFailed &&
        !mMainWindowNativePresenterQuarantined && mSharedInteropLifetime.allowsCommands() &&
        SUCCEEDED(static_cast<ID3D12Device*>(mD3D12Device)->GetDeviceRemovedReason()))
    {
        mDLSSSessionFault = DLSSSessionFault::None;
        mDLSSFeatureMode = EFiredodoDLSSMode::Disabled;
    }

    mDLSSMode = sanitizedMode;
    invalidateDLSSOptimalSettings();
    mDLSSResetPending = true;
    if (firedodoIsNativeD3D12FullCutoverActive())
    {
        LL_INFOS("Firedodo") << "DLSS Mode changed to: " << static_cast<U32>(sanitizedMode)
                              << "; native D3D12 DLSS prepare will update render size and reset history." << LL_ENDL;
        return;
    }

    gPipeline.requestResizeScreenTexture();
    LL_INFOS("Firedodo") << "DLSS Mode changed to: " << static_cast<U32>(sanitizedMode)
                          << "; scheduling render-target resize and DLSS history reset." << LL_ENDL;
}

bool FiredodoRenderBridge::isFrameGenEnabled() const
{
    if (!mFrameGenSupported) return false;
    static LLCachedControl<bool> frameGen(gSavedSettings, "RenderDLSSFrameGen", false);
    return frameGen();
}

void FiredodoRenderBridge::setFrameGenEnabled(bool enabled)
{
    if (enabled && !mFrameGenSupported)
    {
        LL_WARNS("Firedodo") << "Frame Generation unavailable for the current Streamline runtime and adapter." << LL_ENDL;
        mFrameGenEnabled = false;
        return;
    }
    mFrameGenEnabled = enabled;
    if (gSavedSettings.controlExists("RenderDLSSFrameGen"))
    {
        gSavedSettings.setBOOL("RenderDLSSFrameGen", enabled);
    }
    LL_INFOS("Firedodo") << "DLSS Frame Generation set to: " << (enabled ? "ENABLED" : "DISABLED") << LL_ENDL;
}

bool FiredodoRenderBridge::is3DGuidedNeuralRenderingEnabled() const
{
    if (!mIsNvidia) return false;
    static LLCachedControl<bool> neuralRendering(gSavedSettings, "Render3DGuidedNeuralRendering", false);
    return neuralRendering();
}

void FiredodoRenderBridge::set3DGuidedNeuralRenderingEnabled(bool enabled)
{
    m3DGuidedNeuralRendering = enabled;
    if (gSavedSettings.controlExists("Render3DGuidedNeuralRendering"))
    {
        gSavedSettings.setBOOL("Render3DGuidedNeuralRendering", enabled);
    }
    if (!enabled)
    {
        mDLSSNRActive = false;
    }
}

F32 FiredodoRenderBridge::getDLSSResolutionScale() const
{
    return firedodo_bridge::dlssResolutionScale(static_cast<firedodo_bridge::DLSSMode>(mDLSSMode));
}

void FiredodoRenderBridge::getDLSSRenderSize(U32 outputWidth, U32 outputHeight,
                                             U32& renderWidth, U32& renderHeight) const
{
    if (firedodoIsNativeD3D12FullCutoverActive())
    {
        renderWidth = outputWidth;
        renderHeight = outputHeight;
        return;
    }

    auto* self = const_cast<FiredodoRenderBridge*>(this);
    if (!mInitialized)
    {
        self->init();
    }

    const EFiredodoDLSSMode configuredMode = getDLSSMode();
    if (!mIsNvidia || !mDLSSSupported || configuredMode == EFiredodoDLSSMode::Disabled)
    {
        renderWidth = outputWidth;
        renderHeight = outputHeight;
        return;
    }

    if (mDLSSMode != configuredMode)
    {
        self->mDLSSMode = configuredMode;
        self->invalidateDLSSOptimalSettings();
    }

    const bool worldStarted = (LLStartUp::getStartupState() >= STATE_STARTED);
    if (worldStarted)
    {
        if (!mNGXInitialized && !mNGXAttempted && outputWidth >= 64 && outputHeight >= 64)
        {
            self->initNGX();
        }

        if (mNGXInitialized && mNGXParameters && outputWidth >= 64 && outputHeight >= 64 &&
            (!mDLSSOptimalSettingsValid ||
             mDLSSOptimalMode != configuredMode ||
             mDLSSOptimalOutputWidth != outputWidth ||
             mDLSSOptimalOutputHeight != outputHeight))
        {
            self->updateDLSSOptimalSettings(outputWidth, outputHeight);
        }
    }

    if (mDLSSOptimalSettingsValid &&
        mDLSSOptimalMode == configuredMode &&
        mDLSSOptimalOutputWidth == outputWidth &&
        mDLSSOptimalOutputHeight == outputHeight &&
        mDLSSOptimalRenderWidth > 0 &&
        mDLSSOptimalRenderHeight > 0)
    {
        renderWidth = mDLSSOptimalRenderWidth;
        renderHeight = mDLSSOptimalRenderHeight;
        return;
    }

    if (configuredMode == EFiredodoDLSSMode::DLAA)
    {
        renderWidth = outputWidth;
        renderHeight = outputHeight;
        return;
    }

    const F32 scale = firedodo_bridge::dlssResolutionScale(
        static_cast<firedodo_bridge::DLSSMode>(configuredMode));
    renderWidth = static_cast<U32>(static_cast<F32>(outputWidth) * scale);
    renderHeight = static_cast<U32>(static_cast<F32>(outputHeight) * scale);
    renderWidth = (outputWidth >= 64u) ? llmin(outputWidth, llmax(64u, renderWidth & ~1u)) : llmax(2u, renderWidth & ~1u);
    renderHeight = (outputHeight >= 64u) ? llmin(outputHeight, llmax(64u, renderHeight & ~1u)) : llmax(2u, renderHeight & ~1u);
}

void FiredodoRenderBridge::invalidateDLSSOptimalSettings()
{
    mDLSSOptimalSettingsValid = false;
    mDLSSOptimalSettingsAttempted = false;
    mDLSSOptimalOutputWidth = 0;
    mDLSSOptimalOutputHeight = 0;
    mDLSSOptimalRenderWidth = 0;
    mDLSSOptimalRenderHeight = 0;
    mDLSSOptimalMode = EFiredodoDLSSMode::Disabled;
}

void FiredodoRenderBridge::updateDLSSOptimalSettings(U32 outputWidth, U32 outputHeight)
{
    if (firedodoIsNativeD3D12FullCutoverActive())
    {
        return;
    }

    const EFiredodoDLSSMode configuredMode = getDLSSMode();
    if (mDLSSMode != configuredMode)
    {
        mDLSSMode = configuredMode;
        invalidateDLSSOptimalSettings();
    }

    if (!mNGXInitialized || !mNGXParameters || outputWidth < 64 || outputHeight < 64 ||
        mDLSSMode == EFiredodoDLSSMode::Disabled)
    {
        return;
    }

    const bool sameQuery = mDLSSOptimalSettingsAttempted &&
                           mDLSSOptimalOutputWidth == outputWidth &&
                           mDLSSOptimalOutputHeight == outputHeight &&
                           mDLSSOptimalMode == mDLSSMode;
    if (sameQuery)
    {
        return;
    }

    const bool wasValid = mDLSSOptimalSettingsValid;
    U32 prevEffectiveW = mDLSSOptimalRenderWidth;
    U32 prevEffectiveH = mDLSSOptimalRenderHeight;
    if (!wasValid)
    {
        if (mDLSSMode == EFiredodoDLSSMode::DLAA)
        {
            prevEffectiveW = outputWidth;
            prevEffectiveH = outputHeight;
        }
        else
        {
            const F32 scale = getDLSSResolutionScale();
            prevEffectiveW = llmax(2u, static_cast<U32>(static_cast<F32>(outputWidth) * scale) & ~1u);
            prevEffectiveH = llmax(2u, static_cast<U32>(static_cast<F32>(outputHeight) * scale) & ~1u);
        }
    }

    mDLSSOptimalSettingsAttempted = true;
    mDLSSOptimalOutputWidth = outputWidth;
    mDLSSOptimalOutputHeight = outputHeight;
    mDLSSOptimalMode = mDLSSMode;

    U32 optimalWidth = 0;
    U32 optimalHeight = 0;
    U32 maxWidth = 0;
    U32 maxHeight = 0;
    U32 minWidth = 0;
    U32 minHeight = 0;
    F32 sharpness = 0.0f;
#if !FIREDODO_HAS_NVIDIA_NGX_SDK
    (void)maxWidth; (void)maxHeight; (void)minWidth; (void)minHeight; (void)sharpness;
    (void)optimalWidth; (void)optimalHeight;
    mDLSSOptimalSettingsValid = false;
    return;
#else
    const NVSDK_NGX_Result result = safe_ngx_dlss_get_optimal_settings(
        reinterpret_cast<NVSDK_NGX_Parameter*>(mNGXParameters), outputWidth, outputHeight,
        getNGXDLSSPerfQuality(mDLSSMode), &optimalWidth, &optimalHeight,
        &maxWidth, &maxHeight, &minWidth, &minHeight, &sharpness);

    if (mDLSSMode == EFiredodoDLSSMode::DLAA)
    {
        optimalWidth = outputWidth;
        optimalHeight = outputHeight;
        maxWidth = outputWidth;
        maxHeight = outputHeight;
        minWidth = outputWidth;
        minHeight = outputHeight;
    }
    else
    {
        firedodo_bridge::normalizeDLSSOptimalRenderSize(
            static_cast<firedodo_bridge::DLSSMode>(mDLSSMode),
            optimalWidth, optimalHeight);

        if (NVSDK_NGX_FAILED(result) || optimalWidth < 64 || optimalHeight < 64 ||
            optimalWidth > outputWidth || optimalHeight > outputHeight)
        {
            mDLSSOptimalSettingsValid = false;
            LL_WARNS("Firedodo") << "NGX did not provide valid DLSS optimal settings (0x"
                                  << std::hex << result << std::dec
                                  << "); retaining the documented fallback render scale." << LL_ENDL;
            return;
        }
    }
#endif

    mDLSSOptimalRenderWidth = optimalWidth;
    mDLSSOptimalRenderHeight = optimalHeight;
    mDLSSOptimalSettingsValid = true;
    mDLSSResetPending = true;
    if (prevEffectiveW != optimalWidth || prevEffectiveH != optimalHeight)
    {
        gPipeline.requestResizeScreenTexture();
    }

    LL_INFOS("Firedodo") << "NGX DLSS optimal render size for mode "
                          << static_cast<U32>(mDLSSMode) << ": "
                          << optimalWidth << "x" << optimalHeight << " -> "
                          << outputWidth << "x" << outputHeight
                          << " (dynamic range " << minWidth << "x" << minHeight
                          << " to " << maxWidth << "x" << maxHeight
                          << ", sharpness " << sharpness
                          << "); history reset scheduled." << LL_ENDL;
}

bool FiredodoRenderBridge::setupArchSpoof()
{
    return false;
}
namespace
{
struct GpuBudgetNotificationState
{
    std::mutex mutex;
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    HANDLE eventHandle = nullptr;
    DWORD cookie = 0;
    U32 luidLow = 0;
    S32 luidHigh = 0;
    U64 backendEpoch = 0;
    bool attemptedForScope = false;
    bool registered = false;

    void unregisterLocked(bool safeComRelease) noexcept
    {
        if (safeComRelease)
        {
            if (registered && adapter && cookie != 0)
            {
                adapter->UnregisterVideoMemoryBudgetChangeNotification(cookie);
            }
            adapter.Reset();
        }
        else
        {
            (void)adapter.Detach();
        }
        cookie = 0;
        registered = false;
        attemptedForScope = false;
        if (eventHandle)
        {
            CloseHandle(eventHandle);
            eventHandle = nullptr;
        }
        luidLow = 0;
        luidHigh = 0;
        backendEpoch = 0;
    }

    ~GpuBudgetNotificationState()
    {
        std::lock_guard<std::mutex> lock(mutex);
        const bool dxgiLoaded = (GetModuleHandleW(L"dxgi.dll") != nullptr);
        unregisterLocked(dxgiLoaded);
    }
};

GpuBudgetNotificationState sGpuBudgetNotification;

void unregisterGpuBudgetChangeNotification() noexcept
{
    std::lock_guard<std::mutex> lock(sGpuBudgetNotification.mutex);
    sGpuBudgetNotification.unregisterLocked(true);
}

bool isGpuBudgetNotificationInitializedFor(U32 luidLow, S32 luidHigh, U64 backendEpoch) noexcept
{
    std::lock_guard<std::mutex> lock(sGpuBudgetNotification.mutex);
    return sGpuBudgetNotification.attemptedForScope &&
           sGpuBudgetNotification.luidLow == luidLow &&
           sGpuBudgetNotification.luidHigh == luidHigh &&
           sGpuBudgetNotification.backendEpoch == backendEpoch;
}

bool pollGpuBudgetChangeNotificationSignaled(U32 luidLow, S32 luidHigh, U64 backendEpoch) noexcept
{
    std::lock_guard<std::mutex> lock(sGpuBudgetNotification.mutex);
    if (!sGpuBudgetNotification.registered || !sGpuBudgetNotification.eventHandle ||
        sGpuBudgetNotification.luidLow != luidLow ||
        sGpuBudgetNotification.luidHigh != luidHigh ||
        sGpuBudgetNotification.backendEpoch != backendEpoch)
    {
        return false;
    }
    return WaitForSingleObject(sGpuBudgetNotification.eventHandle, 0) == WAIT_OBJECT_0;
}

Microsoft::WRL::ComPtr<IDXGIAdapter3> acquireGpuBudgetAdapterAndEnsureEvent(
    const LUID& luid,
    U64 backendEpoch,
    const char*& outStage,
    S32& outResult) noexcept
{
    std::lock_guard<std::mutex> lock(sGpuBudgetNotification.mutex);
    if (sGpuBudgetNotification.adapter &&
        sGpuBudgetNotification.luidLow == luid.LowPart &&
        sGpuBudgetNotification.luidHigh == luid.HighPart &&
        sGpuBudgetNotification.backendEpoch == backendEpoch)
    {
        outStage = "adapter-cached";
        outResult = S_OK;
        return sGpuBudgetNotification.adapter;
    }

    sGpuBudgetNotification.unregisterLocked(true);
    sGpuBudgetNotification.luidLow = luid.LowPart;
    sGpuBudgetNotification.luidHigh = luid.HighPart;
    sGpuBudgetNotification.backendEpoch = backendEpoch;
    sGpuBudgetNotification.attemptedForScope = true;

    if (!pfn_CreateDXGIFactory1)
    {
        outStage = "factory-unavailable";
        outResult = E_NOINTERFACE;
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    outStage = "factory-create";
    outResult = pfn_CreateDXGIFactory1(
        __uuidof(IDXGIFactory4),
        reinterpret_cast<void**>(factory.GetAddressOf()));
    if (FAILED(outResult) || !factory)
    {
        if (SUCCEEDED(outResult)) outResult = E_POINTER;
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    outStage = "adapter-lookup";
    outResult = factory->EnumAdapterByLuid(
        luid,
        __uuidof(IDXGIAdapter3),
        reinterpret_cast<void**>(adapter.GetAddressOf()));
    if (FAILED(outResult) || !adapter)
    {
        if (SUCCEEDED(outResult)) outResult = E_POINTER;
        return nullptr;
    }

    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (ev)
    {
        DWORD cookie = 0;
        const HRESULT regHr = adapter->RegisterVideoMemoryBudgetChangeNotificationEvent(ev, &cookie);
        if (SUCCEEDED(regHr) && cookie != 0)
        {
            sGpuBudgetNotification.eventHandle = ev;
            sGpuBudgetNotification.cookie = cookie;
            sGpuBudgetNotification.registered = true;
            // Drain any initial signal emitted during registration since we are querying right now.
            (void)WaitForSingleObject(ev, 0);
        }
        else
        {
            CloseHandle(ev);
        }
    }

    sGpuBudgetNotification.adapter = adapter;
    return adapter;
}
} // namespace

void FiredodoRenderBridge::invalidateGpuBudgetSnapshot()
{
    mGpuBudgetScopeActive = false;
    mGpuBudgetSnapshot = {};
    mNativeRtxBudgetPressure.reset();
    mNativeRtxBudgetSuppressed = false;
    if (mGpuBudgetDeviceLost || mNativeImpostorCacheClosing ||
        mNativeImpostorBackendShutdownRequested || !mD3D12Initialized)
    {
        unregisterGpuBudgetChangeNotification();
    }
    // Preserve the retry deadline and serial across lifecycle transitions.
}

bool FiredodoRenderBridge::getGpuBudgetSnapshot(firedodo_gpu::BudgetSnapshot& out) const
{
    out = {};
    if (!mD3D12Initialized || !mD3D12Device || !mGpuBudgetScopeActive || mGpuBudgetDeviceLost ||
        mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested || !mGpuBudgetLuidKnown ||
        !mGpuBudgetSnapshot.attempted || !mGpuBudgetSnapshot.scopeValid ||
        mGpuBudgetSnapshot.backendEpoch != mNativeImpostorBackendEpoch ||
        !mGpuBudgetSnapshot.luidKnown || mGpuBudgetSnapshot.nodeIndex != 0 ||
        mGpuBudgetSnapshot.luidLow != mGpuBudgetLuidLow || mGpuBudgetSnapshot.luidHigh != mGpuBudgetLuidHigh)
        return false;
    const double age = firedodoGpuBudgetNowSeconds() - mGpuBudgetSampleAtSeconds;
    if (!std::isfinite(age) || age < 0) return false;
    out = mGpuBudgetSnapshot;
    out.ageSeconds = age;
    out.knownUploadRingBytes = firedodoQueryD3D12TrackedUploadRingBytes();
    return true;
}

void FiredodoRenderBridge::refreshGpuBudgetSnapshot()
{
    if (!mD3D12Initialized || !mD3D12Device || !mGpuBudgetScopeActive || mGpuBudgetDeviceLost ||
        mNativeImpostorCacheClosing || mNativeImpostorBackendShutdownRequested || !mGpuBudgetLuidKnown)
    {
        unregisterGpuBudgetChangeNotification();
        invalidateGpuBudgetSnapshot();
        return;
    }
    const double started = firedodoGpuBudgetNowSeconds();
    const bool budgetEventSignaled = pollGpuBudgetChangeNotificationSignaled(
        mGpuBudgetLuidLow, mGpuBudgetLuidHigh, mNativeImpostorBackendEpoch);
    const bool needsNotificationInit = !isGpuBudgetNotificationInitializedFor(
        mGpuBudgetLuidLow, mGpuBudgetLuidHigh, mNativeImpostorBackendEpoch);
    if (!budgetEventSignaled && !needsNotificationInit && started < mGpuBudgetNextAttemptSeconds) return;

    firedodo_gpu::BudgetSnapshot sample;
    sample.attempted = true;
    sample.backendEpoch = mNativeImpostorBackendEpoch;
    sample.serial = ++mGpuBudgetSerial;
    sample.frame = LLFrameTimer::getFrameCount();
    sample.nodeIndex = 0;
    auto* device = static_cast<ID3D12Device*>(mD3D12Device);
    {
        sample.stage = "device-status";
        sample.result = device->GetDeviceRemovedReason();
        if (FAILED(sample.result))
        {
            sample.stage = "device-removed";
            mGpuBudgetDeviceLost = true;
            mGpuBudgetScopeActive = false;
            unregisterGpuBudgetChangeNotification();
        }
        else
        {
            const LUID luid = device->GetAdapterLuid();
            sample.luidKnown = true;
            sample.luidLow = luid.LowPart;
            sample.luidHigh = luid.HighPart;
            sample.scopeValid = sample.luidLow == mGpuBudgetLuidLow && sample.luidHigh == mGpuBudgetLuidHigh;
            if (!sample.scopeValid)
            {
                sample.stage = "adapter-scope-mismatch";
                sample.result = E_INVALIDARG;
                mGpuBudgetScopeActive = false;
                unregisterGpuBudgetChangeNotification();
            }
            else
            {
                Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter =
                    acquireGpuBudgetAdapterAndEnsureEvent(luid, mNativeImpostorBackendEpoch, sample.stage, sample.result);
                if (SUCCEEDED(sample.result) && adapter)
                {
                    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, nonLocal{};
                    sample.local.result = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local);
                    sample.local.known = SUCCEEDED(sample.local.result);
                    if (sample.local.known)
                    {
                        sample.local.budgetBytes = local.Budget;
                        sample.local.usageBytes = local.CurrentUsage;
                    }
                    sample.nonLocal.result = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocal);
                    sample.nonLocal.known = SUCCEEDED(sample.nonLocal.result);
                    if (sample.nonLocal.known)
                    {
                        sample.nonLocal.budgetBytes = nonLocal.Budget;
                        sample.nonLocal.usageBytes = nonLocal.CurrentUsage;
                    }
                    sample.stage = sample.local.known && sample.nonLocal.known ? "ready" :
                        sample.local.known || sample.nonLocal.known ? "partial" : "segment-query-failed";
                    sample.result = sample.local.known && sample.nonLocal.known ? S_OK :
                        !sample.local.known ? sample.local.result : sample.nonLocal.result;
                }
                else if (SUCCEEDED(sample.result))
                {
                    sample.result = E_POINTER;
                }
            }
        }
    }
    const auto deviceLostResult = [](S32 result)
    {
        return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
            result == DXGI_ERROR_DEVICE_HUNG;
    };
    if (deviceLostResult(sample.result) || deviceLostResult(sample.local.result) || deviceLostResult(sample.nonLocal.result))
    {
        sample.scopeValid = false;
        mGpuBudgetDeviceLost = true;
        mGpuBudgetScopeActive = false;
        unregisterGpuBudgetChangeNotification();
    }
    const double ended = firedodoGpuBudgetNowSeconds();
    sample.ageSeconds = 0;
    sample.costMilliseconds = (ended - started) * 1000.0;
    mGpuBudgetSnapshot = sample;
    mGpuBudgetSampleAtSeconds = ended;
    mGpuBudgetNextAttemptSeconds = ended + 2.0;
    if (sample.costMilliseconds > 8.0)
    {
        LL_WARNS("Firedodo") << "GpuBudgetProbeSlow frame=" << sample.frame
            << " epoch=" << sample.backendEpoch << " serial=" << sample.serial
            << " totalMs=" << sample.costMilliseconds << " stage=" << sample.stage
            << " result=" << sample.result << " localKnown=" << sample.local.known
            << " nonLocalKnown=" << sample.nonLocal.known << " cpuWallTime=1 gpuWaitAdded=0" << LL_ENDL;
    }
}


bool FiredodoRenderBridge::initD3D12Backend()
{
    if (mD3D12Initialized)
    {
        // Retained debug infrastructure may be explicitly reused, but closing
        // or known-lost owners must never republish policy data.
        if (!mGpuBudgetDeviceLost && !mNativeImpostorCacheClosing &&
            !mNativeImpostorBackendShutdownRequested && mGpuBudgetLuidKnown)
            mGpuBudgetScopeActive = true;
        return true;
    }
    if (mNativeImpostorCache ||
        (mNativeImpostorCacheClosing && (mD3D12Device || mD3D12Queue)) ||
        mNativeImpostorBackendEpoch >= firedodo_native::invalidCompletion-1)
        return false; // no replacement backend may bypass a retained owner

    invalidateGpuBudgetSnapshot();
    mGpuBudgetLuidKnown = false;
    mFrameGenSupported = false;
    std::optional<firedodo_native::AdapterIdentity> requiredAdapter;

    const bool streamlineInitialized = firedodo_streamline::initialize();

    mD3D12Module = LoadLibraryW(L"d3d12.dll");
    mDXGIModule = LoadLibraryW(L"dxgi.dll");
    if (!mD3D12Module || !mDXGIModule)
    {
        firedodo_streamline::unload();
        LL_WARNS("Firedodo") << "Failed to load d3d12.dll or dxgi.dll." << LL_ENDL;
        return false;
    }

    auto sysCreateDevice = reinterpret_cast<PFN_D3D12CreateDevice>(GetProcAddress((HMODULE)mD3D12Module, "D3D12CreateDevice"));
    auto sysCreateFactory1 = reinterpret_cast<PFN_CreateDXGIFactory1>(GetProcAddress((HMODULE)mDXGIModule, "CreateDXGIFactory1"));
    pfn_D3D12CreateDevice = sysCreateDevice;
    pfn_CreateDXGIFactory1 = sysCreateFactory1;

    if (!pfn_D3D12CreateDevice || !pfn_CreateDXGIFactory1)
    {
        firedodo_streamline::unload();
        LL_WARNS("Firedodo") << "Missing D3D12 / DXGI export entrypoints." << LL_ENDL;
        return false;
    }

    auto readD3D12DiagEnvOpt = [](const wchar_t* name, bool& outExplicitSet) -> bool {
        wchar_t value[32]{};
        const DWORD len = GetEnvironmentVariableW(name, value, static_cast<DWORD>(ARRAYSIZE(value)));
        outExplicitSet = (len > 0u && len < ARRAYSIZE(value));
        return outExplicitSet &&
            (wcscmp(value, L"1") == 0 || _wcsicmp(value, L"on") == 0 || _wcsicmp(value, L"true") == 0);
    };
    bool dredEnvExplicit = false;
    bool gbvEnvExplicit = false;
    const bool dredEnvOn = readD3D12DiagEnvOpt(L"FIREDODO_D3D12_ENABLE_DRED", dredEnvExplicit);
    const bool autoDredTriggered = !dredEnvExplicit && firedodo_d3d12_caps::consumeAutoDredMarkerIfPresent();
    const bool dredRequested = dredEnvOn || autoDredTriggered;
    const bool gbvRequested = readD3D12DiagEnvOpt(L"FIREDODO_D3D12_ENABLE_GBV", gbvEnvExplicit);
    bool dredConfigured = false;
    bool debugLayerConfigured = false;
    bool gbvConfigured = false;
    if (dredRequested || gbvRequested)
    {
        using PfnD3D12GetDebugInterface = HRESULT(WINAPI*)(REFIID, void**);
        auto pfnGetDebug = reinterpret_cast<PfnD3D12GetDebugInterface>(
            GetProcAddress(reinterpret_cast<HMODULE>(mD3D12Module), "D3D12GetDebugInterface"));
        if (pfnGetDebug)
        {
            if (gbvRequested)
            {
                ID3D12Debug1* debug1 = nullptr;
                const HRESULT dbgHr = pfnGetDebug(__uuidof(ID3D12Debug1), reinterpret_cast<void**>(&debug1));
                if (SUCCEEDED(dbgHr) && debug1)
                {
                    debug1->EnableDebugLayer();
                    debugLayerConfigured = true;
                    debug1->SetEnableGPUBasedValidation(TRUE);
                    gbvConfigured = true;
                    debug1->Release();
                }
                else
                {
                    LL_WARNS("Firedodo") << "[D3D12DiagConfig] FIREDODO_D3D12_ENABLE_GBV=1 requested, "
                                         << "but ID3D12Debug1 unavailable hr=0x"
                                         << std::hex << static_cast<U32>(dbgHr) << std::dec << LL_ENDL;
                }
            }
            if (dredRequested)
            {
                ID3D12DeviceRemovedExtendedDataSettings* dredSettings = nullptr;
                const HRESULT dredHr = pfnGetDebug(
                    __uuidof(ID3D12DeviceRemovedExtendedDataSettings),
                    reinterpret_cast<void**>(&dredSettings));
                if (SUCCEEDED(dredHr) && dredSettings)
                {
                    dredSettings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
                    dredSettings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
                    ID3D12DeviceRemovedExtendedDataSettings1* dredSettings1 = nullptr;
                    if (SUCCEEDED(dredSettings->QueryInterface(
                            __uuidof(ID3D12DeviceRemovedExtendedDataSettings1),
                            reinterpret_cast<void**>(&dredSettings1))) && dredSettings1)
                    {
                        dredSettings1->SetBreadcrumbContextEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
                        dredSettings1->Release();
                    }
                    dredSettings->Release();
                    dredConfigured = true;
                }
                else
                {
                    LL_WARNS("Firedodo") << "[D3D12DiagConfig] FIREDODO_D3D12_ENABLE_DRED=1 requested, "
                                         << "but ID3D12DeviceRemovedExtendedDataSettings unavailable hr=0x"
                                         << std::hex << static_cast<U32>(dredHr) << std::dec << LL_ENDL;
                }
            }
        }
        else
        {
            LL_WARNS("Firedodo") << "[D3D12DiagConfig] D3D12GetDebugInterface missing from d3d12.dll" << LL_ENDL;
        }
    }
    firedodo_d3d12_caps::sessionDredConfiguredFlag().store(dredConfigured, std::memory_order_relaxed);
    LL_INFOS("Firedodo") << "[D3D12DiagConfig] dredRequested=" << (dredRequested ? 1 : 0)
                         << " dredConfigured=" << (dredConfigured ? 1 : 0)
                         << " gbvRequested=" << (gbvRequested ? 1 : 0)
                         << " gbvConfigured=" << (gbvConfigured ? 1 : 0)
                         << " debugLayerConfigured=" << (debugLayerConfigured ? 1 : 0)
                         << " autoDred=" << (autoDredTriggered ? 1 : 0)
                         << LL_ENDL;

    IDXGIFactory2* factory = nullptr;
    HRESULT hr = pfn_CreateDXGIFactory1(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory));
    if (FAILED(hr) || !factory)
    {
        firedodo_streamline::unload();
        LL_WARNS("Firedodo") << "CreateDXGIFactory1 failed." << LL_ENDL;
        return false;
    }

    IDXGIAdapter1* chosenAdapter = nullptr;
    LUID chosenAdapterLuid{};
    DXGI_ADAPTER_DESC1 chosenAdapterDesc{};
    for (UINT i = 0; ; ++i)
    {
        IDXGIAdapter1* cand = nullptr;
        if (factory->EnumAdapters1(i, &cand) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc = {};
        cand->GetDesc1(&desc);
        const auto identity=firedodoAdapterIdentity(desc.AdapterLuid);
        const bool isSoftwareAdapter = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        const auto* reqPtr = requiredAdapter ? &*requiredAdapter : nullptr;
        if (firedodo_native::eligibleAdapter(desc.VendorId, isSoftwareAdapter, identity, reqPtr) ||
            (!requiredAdapter &&
             firedodo_native::eligibleModernD3d12BaseAdapter(desc.VendorId, isSoftwareAdapter, identity, nullptr)))
        {
            chosenAdapter = cand;
            chosenAdapterLuid = desc.AdapterLuid;
            chosenAdapterDesc = desc;
            break;
        }
        cand->Release();
    }
    factory->Release();

    if(!chosenAdapter)
    {
        firedodo_streamline::unload();
        LL_WARNS("Firedodo") << "No compatible hardware D3D12 adapter"
            << (requiredAdapter ? " matches the existing D3D11 transport LUID" : " is available")
            << "; native D3D12 is disabled." << LL_ENDL;
        return false;
    }

    ID3D12Device* dev = nullptr;
    if (streamlineInitialized && firedodo_streamline::supportsAdapter(chosenAdapterLuid))
    {
        const auto hooks = firedodo_streamline::interposerHooks();
        hr = hooks.createDevice(chosenAdapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev));
        if (SUCCEEDED(hr) && dev && firedodo_streamline::registerDevice(*dev))
        {
            pfn_D3D12CreateDevice = hooks.createDevice;
            pfn_CreateDXGIFactory1 = hooks.createFactory;
            mFrameGenSupported = firedodo_streamline::isLiveFrameGenSupported();
            LL_INFOS("Firedodo") << "[StreamlinePilot] backend registered; frameGenSupported="
                                 << (mFrameGenSupported ? 1 : 0) << LL_ENDL;
        }
        else
        {
            firedodo_streamline::stop();
            if (dev)
            {
                dev->Release();
                dev = nullptr;
            }
            LL_WARNS("Firedodo") << "[StreamlinePilot] device creation or registration rejected; hr=0x"
                                << std::hex << hr << std::dec << LL_ENDL;
        }
    }
    if (!dev)
    {
        firedodo_streamline::unload();
        if (streamlineInitialized)
        {
            LL_WARNS("Firedodo") << "[StreamlinePilot] falling back to system D3D12 and NVAPI" << LL_ENDL;
        }
        hr = sysCreateDevice(chosenAdapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev));
    }
    LARGE_INTEGER umdVer{};
    const bool hasUmdVer =
        SUCCEEDED(chosenAdapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVer)) &&
        umdVer.QuadPart != 0;
    chosenAdapter->Release();

    if (FAILED(hr) || !dev)
    {
        firedodo_streamline::unload();
        LL_WARNS("Firedodo") << "D3D12CreateDevice failed with hr: 0x" << std::hex << hr << std::dec << LL_ENDL;
        return false;
    }
    mD3D12Device = dev;

    // Paket A (ARCH C9): unified D3D12Caps snapshot queried once per device and logged on one line.
    firedodo_d3d12_caps::resetCachedD3D12Caps();
    const firedodo_d3d12_caps::D3D12Caps caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
    sD3D12ResourceBindingTier = caps.resourceBindingTier;
    if (caps.valid)
    {
        LL_INFOS("Firedodo") << "DirectX 12 ResourceBindingTier " << sD3D12ResourceBindingTier
                             << (sD3D12ResourceBindingTier >= static_cast<U32>(D3D12_RESOURCE_BINDING_TIER_3)
                                 ? " (Full Bindless Heap Tier 3 ready)."
                                 : " detected.")
                             << LL_ENDL;
        LL_INFOS("Firedodo") << firedodo_d3d12_caps::formatCapsLogLine(caps) << LL_ENDL;
    }

    // Report the adapter's tier separately from support for our inline DXR path.
    mRaytracingTier = caps.raytracingTier;
    if (mRaytracingTier >= static_cast<U32>(D3D12_RAYTRACING_TIER_1_1))
    {
        ID3D12Device5* dev5 = nullptr;
        if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device5), reinterpret_cast<void**>(&dev5))))
        {
            mD3D12Device5 = dev5;
        }
    }

    mVRSTier = caps.variableShadingRateTier;
    mVRSSupported = (mVRSTier >= static_cast<U32>(D3D12_VARIABLE_SHADING_RATE_TIER_1));
    mMeshShaderTier = caps.meshShaderTier;
    mMeshShaderSupported = (mMeshShaderTier >= static_cast<U32>(D3D12_MESH_SHADER_TIER_1));

    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue* queue = nullptr;
    hr = dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&queue));
    if (FAILED(hr) || !queue)
    {
        LL_WARNS("Firedodo") << "D3D12 CreateCommandQueue failed." << LL_ENDL;
        return false;
    }
    (void)queue->SetName(L"Firedodo_DirectQueue");
    mD3D12Queue = queue;

    for (int i = 0; i < 3; ++i)
    {
        ID3D12CommandAllocator* alloc = nullptr;
        dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), reinterpret_cast<void**>(&alloc));
        mD3D12Allocators[i] = alloc;
        sD3D12MainAllocatorFenceValues[i] = 0;
    }
    sD3D12AuxAllocatorSlot = 0;
    sD3D12AuxAllocatorUsedLastAcquire = false;
    for (int i = 0; i < kD3D12AuxAllocatorRingSize; ++i)
    {
        if (sD3D12AuxCommandAllocators[i])
        {
            sD3D12AuxCommandAllocators[i]->Release();
            sD3D12AuxCommandAllocators[i] = nullptr;
        }
        ID3D12CommandAllocator* auxAlloc = nullptr;
        dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), reinterpret_cast<void**>(&auxAlloc));
        sD3D12AuxCommandAllocators[i] = auxAlloc;
        sD3D12AuxAllocatorFenceValues[i] = 0;
    }

    ID3D12GraphicsCommandList* cmdList = nullptr;
    hr = dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, reinterpret_cast<ID3D12CommandAllocator*>(mD3D12Allocators[0]), nullptr,
                                __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(&cmdList));
    if (FAILED(hr) || !cmdList)
    {
        LL_WARNS("Firedodo") << "D3D12 CreateCommandList failed." << LL_ENDL;
        return false;
    }
    cmdList->Close();
    mD3D12CommandList = cmdList;

    ID3D12GraphicsCommandList4* cmdList4 = nullptr;
    if (SUCCEEDED(cmdList->QueryInterface(__uuidof(ID3D12GraphicsCommandList4), reinterpret_cast<void**>(&cmdList4))))
    {
        mD3D12CommandList4 = cmdList4;
    }
    const bool hasDxrDevice = mD3D12Device5 != nullptr;
    const bool hasDxrCommandList = cmdList4 != nullptr;
    const bool hasDxrInterfaces = hasDxrDevice && hasDxrCommandList;
    const bool dxrBindlessSupported = hasDxrInterfaces &&
        firedodoSupportsD3D12Sm66Bindless(firedodo_streamline::nativeInterface(dev).get());
    mDXRSupported = firedodo_d3d12::supportsInlineDxr(static_cast<D3D12_RAYTRACING_TIER>(mRaytracingTier),
        dxrBindlessSupported, hasDxrDevice, hasDxrCommandList);
    LL_INFOS("Firedodo") << "Inline DXR capability: raytracingTier=" << mRaytracingTier
                         << " sm66Bindless=" << (hasDxrInterfaces ? (dxrBindlessSupported ? "yes" : "no") : "not-checked")
                         << " device5Acquired=" << hasDxrDevice << " commandList4Acquired=" << hasDxrCommandList
                         << " supported=" << mDXRSupported << LL_ENDL;
    mD3D12CommandList5 = nullptr;
    mMeshShaderCommandList6 = nullptr;

    ID3D12Fence* fence = nullptr;
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&fence));
    if (fence) (void)fence->SetName(L"Firedodo_BridgeMainFence");
    mD3D12Fence = fence;
    // The physical fence starts at zero; no value/proof survives its identity.
    mD3D12FenceValue = 0;
    mSharedInteropAcceptedWorkValue = 0;
    mSharedInteropRetireWorkValue = 0;
    mD3D12FenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    // Dedicated presentation command allocators & list
    for (int i = 0; i < 3; ++i)
    {
        ID3D12CommandAllocator* alloc = nullptr;
        dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), reinterpret_cast<void**>(&alloc));
        mD3D12PresentAllocators[i] = alloc;
    }

    ID3D12GraphicsCommandList* presentCmdList = nullptr;
    hr = dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, reinterpret_cast<ID3D12CommandAllocator*>(mD3D12PresentAllocators[0]), nullptr,
                                __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(&presentCmdList));
    if (SUCCEEDED(hr) && presentCmdList)
    {
        presentCmdList->Close();
        mD3D12PresentCommandList = presentCmdList;
    }

    ID3D12Fence* presentFence = nullptr;
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(&presentFence));
    if (presentFence) (void)presentFence->SetName(L"Firedodo_BridgePresentFence");
    mD3D12PresentFence = presentFence;
    mD3D12PresentFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    ++mNativeImpostorBackendEpoch;
    const LUID budgetLuid = dev->GetAdapterLuid();
    mGpuBudgetLuidLow = budgetLuid.LowPart;
    mGpuBudgetLuidHigh = budgetLuid.HighPart;
    mGpuBudgetLuidKnown = true;
    mGpuBudgetDeviceLost = false;
    mGpuBudgetScopeActive = true;
    mNativeImpostorCacheClosing=false;
    mNativeImpostorBackendShutdownRequested=false;
    mNativeImpostorCapturePersistent=false;
    mD3D12StatusVendor = firedodo_rtx::adapterVendor(chosenAdapterDesc.VendorId);
    mD3D12StatusName = ll_convert_wide_to_string(chosenAdapterDesc.Description);
    mD3D12StatusDedicatedVramBytes = static_cast<U64>(chosenAdapterDesc.DedicatedVideoMemory);
    if (hasUmdVer)
    {
        const DWORD hi = static_cast<DWORD>(umdVer.HighPart);
        const DWORD lo = umdVer.LowPart;
        LL_INFOS("Firedodo") << "Direct3D 12 Adapter UMD Driver Version: "
                             << HIWORD(hi) << "." << LOWORD(hi) << "."
                             << HIWORD(lo) << "." << LOWORD(lo)
                             << " (adapter=" << mD3D12StatusName << ")" << LL_ENDL;
    }
    mD3D12Initialized = true;
    LL_INFOS("Firedodo") << "Direct3D 12 Hardware Backend online." << LL_ENDL;
    return true;
}

bool FiredodoRenderBridge::retireSharedInteropResources(U32)
{
    return true;
}

bool FiredodoRenderBridge::signalSharedInteropWorkFence()
{
    return true;
}

bool FiredodoRenderBridge::waitSharedInteropWorkFence(U64, U32, bool* waited)
{
    if (waited) *waited = false;
    return true;
}

bool FiredodoRenderBridge::initSharedInteropFence()
{
    return false;
}

void FiredodoRenderBridge::shutdownSharedInteropFence()
{
}

bool FiredodoRenderBridge::signalGLInteropFence(U64& value)
{
    value = 0;
    return false;
}

bool FiredodoRenderBridge::waitD3D12ForInteropFence(U64)
{
    return false;
}

bool FiredodoRenderBridge::signalD3D12InteropFence(U64& value)
{
    value = 0;
    return false;
}

bool FiredodoRenderBridge::waitGLForInteropFence(U64)
{
    return false;
}

bool FiredodoRenderBridge::runD3D12PresentationPreflight()
{
    return false;
}

bool FiredodoRenderBridge::runD3D12PresentationCopyPreflight()
{
    return false;
}

bool FiredodoRenderBridge::runD3D12PresentationFencePreflight()
{
    return false;
}

bool FiredodoRenderBridge::runD3D12DirectInteropCapabilityPreflight()
{
    return false;
}

bool FiredodoRenderBridge::runD3D12DirectInteropSharedTexturePreflight()
{
    return false;
}

bool FiredodoRenderBridge::runD3D12DirectInteropGBufferPreflight(bool)
{
    return false;
}
void FiredodoRenderBridge::shutdownD3D12Backend()
{
    // Revoke worker admission before any uncertain-owner early return. The
    // queue/cache remain alive until actual COPY and DIRECT consumers retire.
    firedodo_native::ViewerTextureInbox::instance().configure(false,mNativeImpostorBackendEpoch);
    mNativeCopyTextureClosing=mNativeCopyTextureClosing || mNativeCopyTextureCache!=nullptr;
    mNativeCopyTextureClosing=mNativeCopyTextureClosing || mNativeGeometryCache!=nullptr;
    // Invalidate before any uncertain-owner early return can retain a device.
    invalidateGpuBudgetSnapshot();
    if(!releaseNativeLocalProbeUpdates())return; // retain uncertain local work without waiting
    if(!releaseNativeDefaultProbeSource())return; // preserve uncertain source work without waiting
    const bool keepCaptureBackend=mNativeImpostorCapturePersistent && !mNativeImpostorBackendShutdownRequested;
    if(!keepCaptureBackend)
    {
        if(mNativeImpostorContinuous) mNativeImpostorContinuous->reset();
        mNativeImpostorContinuousFrameActive=false;
        mNativeImpostorContinuousFrame=0;
        if(mNativeImpostorGeometryRoute) mNativeImpostorGeometryRoute->reset();
        mNativeImpostorGeometryFrame=0;
        cancelNativeImpostorWorldPreparation("world-warm-backend-closing");
        resetNativeWorldObjectRegistry();
        mNativeImpostorCacheClosing=true;
        if(auto* cache=static_cast<firedodo_native::NativeImpostorCache*>(mNativeImpostorCache))
        {
            const HRESULT closed=cache->close();
            if(closed!=S_OK) return; // nonblocking; preserve uncertain producers and backend
            delete cache; mNativeImpostorCache=nullptr;
        }
    }
    if(auto* job=static_cast<NativeWaterNormalFrameJob*>(mNativeWaterNormalFrameJob)) {
        job->worker.cancel();
        pollNativeWaterNormalFrameDiagnostic();
        if(mNativeWaterNormalFrameJob)return; // keep backend alive; never wait in a frame
    }
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    // Native NGX owns strong device/queue references and possibly in-flight
    // history. Never tear down the shared backend before its bounded close.
    if (!shutdownNativeNGXSession()) return;
#endif
    if (!releaseNativeCloudDiagnostic(5000)) return; // keep uncertain cloud resources and device alive
    if (!releaseNativeSkyHazeDiagnostic(5000)) return; // keep uncertain haze resources and device alive
    if (!releaseNativeSkyStarDiagnostic(5000)) return; // keep uncertain star resources and device alive
    if (!releaseNativeSkyBodyDiagnostic(5000)) return; // keep uncertain body resources and device alive
    if (!releaseNativeTerrainDiagnostic(5000)) return; // keep uncertain terrain resources and device alive
    delete static_cast<NativeSsrHistoryOwner*>(mNativeSsrHistory); mNativeSsrHistory=nullptr;
    delete static_cast<NativeAmbientOcclusionCaptureOwner*>(mNativeAmbientOcclusionCapture);
    mNativeAmbientOcclusionCapture=nullptr;
    if (!releaseNativeTreeDiagnostic(5000)) return; // keep uncertain tree resources and device alive
    if (!releaseNativeGrassDiagnostic(5000)) return; // keep uncertain grass resources and device alive
    if (!releaseNativeWaterDiagnostic(5000)) return; // keep uncertain water resources and device alive
    if(auto* combined=static_cast<NativeTerrainTreeSceneDiagnosticOwner*>(
        mNativeTerrainTreeSceneDiagnostic))
    {
        if(combined->uncertain) return;
        if(combined->submitted && FAILED(combined->commands.wait(5000))) return;
        if(combined->submitted && FAILED(combined->scene.retire(combined->fenceIdentity,
            combined->commands.submitted()))) return;
        delete combined;
        mNativeTerrainTreeSceneDiagnostic=nullptr;
    }
    mNativeTerrainTreeSceneArmed=false;
    mNativeTerrainTreeSceneFrame=0;
    delete static_cast<firedodo_native::SpecialSceneFrameOwner*>(mNativeTerrainSkyScene);
    mNativeTerrainSkyScene=nullptr;
    mNativeTerrainSkyPresentationArmed=false;
    mNativeTerrainSkyPresentationIncludesTree=false;
    mNativeTerrainSkyPresentationIncludesGrass=false;
    mNativeTerrainSkyPresentationIncludesWater=false;
    mNativeTerrainSkyRelightingComplete=false;
    if (!releaseNativeContinuousWorldBridge()) return; // Keep in-flight continuous world slots and COPY cache alive.
    if (!releaseLiveGBuffer()) return; // Keep in-flight resources and their device alive on timeout.
    // Latch proof only after ALL preceding owners retired. Closing blocks new
    // COPY borrowers; a later frame may retire only the retained Once and cache.
    if(!mNativeCopyClosePrerequisiteArmed && mNativeCopyTextureCache)
    {
        mNativeCopyClosePrerequisite=nativeTextureCloseIdentity();
        mNativeCopyClosePrerequisiteArmed=true;
    }
    if(mNativeCopyClosePrerequisiteArmed &&
        !mNativeCopyClosePrerequisite.same(nativeTextureCloseIdentity()))
    {
        (void)mNativeCopyCloseRetry.observeClose(mNativeCopyClosePrerequisite,
            firedodo_native::CacheCloseOutcome::Failed);
        return;
    }
    if(!releaseNativeTextureOnce()) return;
    if(!releaseNativeGeometryCache()) return; // Preserve the latched owner proof while geometry retires.
    mNativeCopyClosePrerequisiteArmed=false;
    if(!retireNativeTextureCacheAtShutdown()) return;
    if (!releaseD3D12SwapChain()) return;
    mInteropInitialized = false;
    shutdownFrameGeneration();
    shutdownReflex();
    shutdownDLSSRR();
    shutdownRTXDI();
    shutdownMeshShaders();
    shutdownVRS();
    shutdownDXR();
    // A debug-session cache retains the initialized backend infrastructure,
    // after normal feature-owner cleanup. No cache GPU work runs without an arm.
    if(keepCaptureBackend) return;

    unregisterGpuBudgetChangeNotification();
    shutdownNGX();
    if (mNGXCleanupFailed) return;
    firedodo_streamline::stop();

    if (mD3D12PresentFenceEvent)
    {
        CloseHandle(mD3D12PresentFenceEvent);
        mD3D12PresentFenceEvent = nullptr;
    }
    if (mD3D12PresentFence)
    {
        reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence)->Release();
        mD3D12PresentFence = nullptr;
    }
    if (mD3D12PresentCommandList)
    {
        reinterpret_cast<ID3D12GraphicsCommandList*>(mD3D12PresentCommandList)->Release();
        mD3D12PresentCommandList = nullptr;
    }
    for (int i = 0; i < 3; ++i)
    {
        if (mD3D12PresentAllocators[i])
        {
            reinterpret_cast<ID3D12CommandAllocator*>(mD3D12PresentAllocators[i])->Release();
            mD3D12PresentAllocators[i] = nullptr;
        }
    }

    if (mD3D12FenceEvent)
    {
        CloseHandle(mD3D12FenceEvent);
        mD3D12FenceEvent = nullptr;
    }
    if (mD3D12Fence)
    {
        reinterpret_cast<ID3D12Fence*>(mD3D12Fence)->Release();
        mD3D12Fence = nullptr;
    }
    if (mMeshShaderCommandList6)
    {
        reinterpret_cast<ID3D12GraphicsCommandList6*>(mMeshShaderCommandList6)->Release();
        mMeshShaderCommandList6 = nullptr;
    }
    if (mD3D12CommandList5)
    {
        reinterpret_cast<ID3D12GraphicsCommandList5*>(mD3D12CommandList5)->Release();
        mD3D12CommandList5 = nullptr;
    }
    if (mD3D12CommandList4)
    {
        reinterpret_cast<ID3D12GraphicsCommandList4*>(mD3D12CommandList4)->Release();
        mD3D12CommandList4 = nullptr;
    }
    if (mD3D12CommandList)
    {
        reinterpret_cast<ID3D12GraphicsCommandList*>(mD3D12CommandList)->Release();
        mD3D12CommandList = nullptr;
    }
    for (int i = 0; i < 3; ++i)
    {
        if (mD3D12Allocators[i])
        {
            reinterpret_cast<ID3D12CommandAllocator*>(mD3D12Allocators[i])->Release();
            mD3D12Allocators[i] = nullptr;
        }
        sD3D12MainAllocatorFenceValues[i] = 0;
    }
    sD3D12AuxAllocatorSlot = 0;
    sD3D12AuxAllocatorUsedLastAcquire = false;
    for (int i = 0; i < kD3D12AuxAllocatorRingSize; ++i)
    {
        if (sD3D12AuxCommandAllocators[i])
        {
            sD3D12AuxCommandAllocators[i]->Release();
            sD3D12AuxCommandAllocators[i] = nullptr;
        }
        sD3D12AuxAllocatorFenceValues[i] = 0;
    }
    if (mD3D12Queue)
    {
        reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue)->Release();
        mD3D12Queue = nullptr;
    }
    if (mD3D12Device5)
    {
        reinterpret_cast<ID3D12Device5*>(mD3D12Device5)->Release();
        mD3D12Device5 = nullptr;
    }
    if (mD3D12Device)
    {
        firedodo_native::processNativeAssetCache().invalidateDevice(
            reinterpret_cast<ID3D12Device*>(mD3D12Device));
        firedodo_native::processNativePipelineCache().invalidateDevice(
            reinterpret_cast<ID3D12Device*>(mD3D12Device));
        firedodo_native::processNativePipelineCache().advanceDeviceEpoch();
        firedodo_native::invalidateCachedD3DShaders();
        reinterpret_cast<ID3D12Device*>(mD3D12Device)->Release();
        mD3D12Device = nullptr;
        mNativeCopyTextureClosing=false;
        mNativeCopyTextureFailed=false;
    }
    firedodo_streamline::unload();
    mFrameGenSupported = false;
    sD3D12ResourceBindingTier = 0u;
    if (mD3D12Module)
    {
        FreeLibrary(reinterpret_cast<HMODULE>(mD3D12Module));
        mD3D12Module = nullptr;
    }
    if (mDXGIModule)
    {
        FreeLibrary(reinterpret_cast<HMODULE>(mDXGIModule));
        mDXGIModule = nullptr;
    }
    mVRSSupported = false;
    mVRSTier = 0;
    mDXRSupported = false;
    mRaytracingTier = 0;
    mD3D12Initialized = false;
}

bool FiredodoRenderBridge::initDLSSNR()
{
    return false;
}

bool FiredodoRenderBridge::runPrivateNGXFeature18Preflight()
{
    return false;
}

bool FiredodoRenderBridge::runPrivateNGXFeature18CreatePreflight()
{
    return false;
}

bool FiredodoRenderBridge::runPrivateNGXFeature18EvaluatePreflight()
{
    return false;
}

bool FiredodoRenderBridge::releaseSharedResources()
{
    return true;
}

bool FiredodoRenderBridge::allocateSharedResources(U32, U32, U32, U32)
{
    return false;
}

void FiredodoRenderBridge::shutdownDLSSNR()
{
    mDLSSNRActive = false;
    mDLSSNRInitialized = false;
}

bool FiredodoRenderBridge::evaluateDLSSNR(const Firedodo3DGuidancePack&)
{
    return false;
}

bool FiredodoRenderBridge::initInterop(bool initializeLegacyNGX)
{
    return initializeLegacyNGX ? initNGX() : initD3D12Backend();
}
bool FiredodoRenderBridge::initNGX()
{
#if !FIREDODO_HAS_NVIDIA_NGX_SDK
    if (!mNGXAttempted)
    {
        mNGXAttempted = true;
        mDLSSSupported = false;
        mDLSSRRSupported = false;
        LL_INFOS("Firedodo") << "Built without NVIDIA NGX SDK headers; native DLSS disabled (using fallback)." << LL_ENDL;
    }
    return false;
#else
    if (mNGXInitialized)
    {
        return true;
    }

    if (LLStartUp::getStartupState() < STATE_STARTED)
    {
        return false;
    }

    if (!mD3D12Device && !initD3D12Backend())
    {
        return false;
    }

    if (mNGXAttempted)
    {
        return false;
    }
    mNGXAttempted = true;

    wchar_t runtimeDir[32768] = {};
    wchar_t shimPath[32768] = {};
    const DWORD pathLength = GetModuleFileNameW(
        nullptr, runtimeDir, static_cast<DWORD>(std::size(runtimeDir)));
    wchar_t* separator = (pathLength && pathLength < std::size(runtimeDir)) ?
        wcsrchr(runtimeDir, L'\\') : nullptr;
    HMODULE ngx_mod = nullptr;
    if (separator)
    {
        wcscpy_s(shimPath, runtimeDir);
        wchar_t* shimSep = wcsrchr(shimPath, L'\\');
        if (shimSep)
        {
            wcscpy_s(shimSep + 1, std::size(shimPath) - (shimSep + 1 - shimPath),
                     L"firedodo_ngx_d3d12_shim.dll");
            ngx_mod = LoadLibraryW(shimPath);
        }
        *separator = L'\0';
    }
    {
        std::error_code ec;
        const bool stagedRrAvailable =
            (runtimeDir[0] != L'\0') &&
            std::filesystem::is_regular_file(std::filesystem::path(runtimeDir) / L"nvngx_dlssd.dll", ec);
        gFiredodoStagedDlssRrRuntimeAvailable.store(stagedRrAvailable, std::memory_order_release);
    }

    if (!ngx_mod)
    {
        char ngx_path[MAX_PATH] = { 0 };
        DWORD path_len = sizeof(ngx_path);
        HKEY hKey = nullptr;
        std::string dll_path = "nvngx.dll";

        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
        {
            if (RegQueryValueExA(hKey, "FullPath", nullptr, nullptr, reinterpret_cast<LPBYTE>(ngx_path), &path_len) == ERROR_SUCCESS)
            {
                dll_path = std::string(ngx_path) + "\\nvngx.dll";
            }
            RegCloseKey(hKey);
        }

        ngx_mod = LoadLibraryA(dll_path.c_str());
        if (!ngx_mod)
        {
            LL_WARNS("Firedodo") << "Failed to load NVIDIA NGX D3D12 runtime library; native super resolution unavailable." << LL_ENDL;
            return false;
        }
    }

    mNGXModule = ngx_mod;

    auto resolveSym = [&](const char* shimName, const char* rawName) -> FARPROC
    {
        FARPROC p = GetProcAddress(ngx_mod, shimName);
        return p ? p : GetProcAddress(ngx_mod, rawName);
    };

    nvsdk_ngx_d3d12_init = reinterpret_cast<PFN_NVSDK_NGX_D3D12_Init>(
        GetProcAddress(ngx_mod, "NVSDK_NGX_D3D12_Init"));
    nvsdk_ngx_d3d12_init_projectid = reinterpret_cast<PFN_NVSDK_NGX_D3D12_Init_ProjectID>(
        resolveSym("Firedodo_NGX_D3D12_Init_ProjectID", "NVSDK_NGX_D3D12_Init_ProjectID"));
    nvsdk_ngx_d3d12_getcapabilityparameters = reinterpret_cast<PFN_NVSDK_NGX_D3D12_GetCapabilityParameters>(
        resolveSym("Firedodo_NGX_D3D12_GetCapabilityParameters", "NVSDK_NGX_D3D12_GetCapabilityParameters"));
    nvsdk_ngx_d3d12_allocateparameters = reinterpret_cast<PFN_NVSDK_NGX_D3D12_AllocateParameters>(
        GetProcAddress(ngx_mod, "NVSDK_NGX_D3D12_AllocateParameters"));
    if (!nvsdk_ngx_d3d12_allocateparameters &&
        gFiredodoStagedDlssRrRuntimeAvailable.load(std::memory_order_acquire))
    {
        nvsdk_ngx_d3d12_allocateparameters = reinterpret_cast<PFN_NVSDK_NGX_D3D12_AllocateParameters>(
            nvsdk_ngx_d3d12_getcapabilityparameters);
    }
    nvsdk_ngx_d3d12_destroyparameters = reinterpret_cast<PFN_NVSDK_NGX_D3D12_DestroyParameters>(
        resolveSym("Firedodo_NGX_D3D12_DestroyParameters", "NVSDK_NGX_D3D12_DestroyParameters"));
    nvsdk_ngx_d3d12_createfeature = reinterpret_cast<PFN_NVSDK_NGX_D3D12_CreateFeature>(
        resolveSym("Firedodo_NGX_D3D12_CreateFeature", "NVSDK_NGX_D3D12_CreateFeature"));
    nvsdk_ngx_d3d12_releasefeature = reinterpret_cast<PFN_NVSDK_NGX_D3D12_ReleaseFeature>(
        resolveSym("Firedodo_NGX_D3D12_ReleaseFeature", "NVSDK_NGX_D3D12_ReleaseFeature"));
    nvsdk_ngx_d3d12_evaluatefeature = reinterpret_cast<PFN_NVSDK_NGX_D3D12_EvaluateFeature>(
        resolveSym("Firedodo_NGX_D3D12_EvaluateFeature", "NVSDK_NGX_D3D12_EvaluateFeature"));
    nvsdk_ngx_d3d12_shutdown1 = reinterpret_cast<PFN_NVSDK_NGX_D3D12_Shutdown1>(
        resolveSym("Firedodo_NGX_D3D12_Shutdown1", "NVSDK_NGX_D3D12_Shutdown1"));

    if ((!nvsdk_ngx_d3d12_init && !nvsdk_ngx_d3d12_init_projectid) ||
        !nvsdk_ngx_d3d12_getcapabilityparameters || !nvsdk_ngx_d3d12_destroyparameters ||
        !nvsdk_ngx_d3d12_createfeature || !nvsdk_ngx_d3d12_evaluatefeature)
    {
        LL_WARNS("Firedodo") << "Failed to resolve required NGX D3D12 function entrypoints; native super resolution unavailable." << LL_ENDL;
        return false;
    }

    wchar_t tempPath[MAX_PATH] = { 0 };
    DWORD tLen = GetTempPathW(MAX_PATH, tempPath);
    if (tLen == 0 || tLen >= MAX_PATH)
    {
        wcscpy_s(tempPath, L"C:\\Temp");
    }

    const wchar_t* paths[] = { runtimeDir };
    NVSDK_NGX_FeatureCommonInfo featureInfo = {};
    if (runtimeDir[0] != L'\0')
    {
        featureInfo.PathListInfo = { paths, 1 };
    }

    const auto nativeDevice = firedodo_streamline::nativeInterface(reinterpret_cast<ID3D12Device*>(mD3D12Device));
    ID3D12Device* dev12 = nativeDevice.get();
    NVSDK_NGX_Result result = kNGXExternalCallException;
    if (nvsdk_ngx_d3d12_init_projectid)
    {
        result = safe_ngx_d3d12_init_projectid(
            nvsdk_ngx_d3d12_init_projectid,
            "24480451-f00d-421a-ab97-8e6f1f42d2a0",
            NVSDK_NGX_ENGINE_TYPE_CUSTOM,
            "7.2.5",
            tempPath,
            dev12,
            runtimeDir[0] != L'\0' ? &featureInfo : nullptr,
            NVSDK_NGX_Version_API
        );
    }

    if (!NVSDK_NGX_SUCCEED(result) && nvsdk_ngx_d3d12_init)
    {
        result = safe_ngx_d3d12_init(
            nvsdk_ngx_d3d12_init,
            24480451ULL,
            tempPath,
            dev12,
            runtimeDir[0] != L'\0' ? &featureInfo : nullptr,
            NVSDK_NGX_Version_API
        );
    }

    if (NVSDK_NGX_SUCCEED(result) && nvsdk_ngx_d3d12_getcapabilityparameters)
    {
        NVSDK_NGX_Parameter* rawParams = nullptr;
        const NVSDK_NGX_Result capabilityResult = safe_ngx_d3d12_get_capability_parameters(
            nvsdk_ngx_d3d12_getcapabilityparameters, &rawParams);
        mNGXParameters = rawParams;
        if (NVSDK_NGX_SUCCEED(capabilityResult) && mNGXParameters)
        {
            firedodo_native::NgxLease lease;
            const auto ownership = mNGXOwnership.acquire(
                firedodo_native::NgxOwner::LegacyD3D11, lease);
            if (ownership != firedodo_native::NgxOwnershipResult::Granted)
            {
                LL_WARNS("Firedodo") << "Public D3D12 NGX initialization rejected because another NGX backend owns the session."
                    << LL_ENDL;
                safe_ngx_d3d12_destroy_parameters(nvsdk_ngx_d3d12_destroyparameters, mNGXParameters);
                mNGXParameters = nullptr;
                if (nvsdk_ngx_d3d12_shutdown1) safe_ngx_d3d12_shutdown1(nvsdk_ngx_d3d12_shutdown1, dev12);
                return false;
            }
            mLegacyNGXLease = lease;
            mNGXInitialized = true;
            // R83 (C14): Query authoritative NGX runtime capabilities instead of relying on GPU name strings.
            int dlssAvailable = 0;
            if (NVSDK_NGX_SUCCEED(rawParams->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &dlssAvailable)))
            {
                mDLSSSupported = (dlssAvailable != 0);
            }
            int dlssRrAvailable = 0;
            if (NVSDK_NGX_SUCCEED(rawParams->Get("SuperSamplingDenoising.Available", &dlssRrAvailable)))
            {
                mDLSSRRSupported = (dlssRrAvailable != 0);
            }
            LL_INFOS("Firedodo") << "NVIDIA public D3D12 NGX runtime initialized successfully (init=0x"
                                  << std::hex << result << ", capabilities=0x" << capabilityResult
                                  << std::dec << ", SuperSampling.Available=" << dlssAvailable
                                  << ", SuperSamplingDenoising.Available=" << dlssRrAvailable << ")." << LL_ENDL;
            return true;
        }

        LL_WARNS("Firedodo") << "D3D12 NGX could not obtain capability parameters (0x"
                              << std::hex << capabilityResult << std::dec
                              << "); native super resolution unavailable." << LL_ENDL;
        if (mNGXParameters && nvsdk_ngx_d3d12_destroyparameters)
        {
            safe_ngx_d3d12_destroy_parameters(nvsdk_ngx_d3d12_destroyparameters, mNGXParameters);
            mNGXParameters = nullptr;
        }
        if (nvsdk_ngx_d3d12_shutdown1)
        {
            safe_ngx_d3d12_shutdown1(nvsdk_ngx_d3d12_shutdown1, dev12);
        }
    }

    LL_WARNS("Firedodo") << "D3D12 NGX initialization returned code: 0x" << std::hex << result << std::dec
                          << "; native super resolution unavailable." << LL_ENDL;
    return false;
#endif
}

bool FiredodoRenderBridge::drainLegacyNGX(U32 timeoutMs, S32& result)
{
    result = S_OK;
    if (!mLegacyNGXLease.valid()) return true;
    auto* queue = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
    auto* fence = reinterpret_cast<ID3D12Fence*>(mD3D12Fence);
    if (!queue || !fence || !mD3D12FenceEvent)
    {
        result = E_POINTER;
        return false;
    }
    const U64 target = ++mD3D12FenceValue;
    const HRESULT signalHr = queue->Signal(fence, target);
    if (FAILED(signalHr))
    {
        result = signalHr;
        return false;
    }
    if (fence->GetCompletedValue() < target)
    {
        const HRESULT eventHr = fence->SetEventOnCompletion(target, reinterpret_cast<HANDLE>(mD3D12FenceEvent));
        if (FAILED(eventHr))
        {
            result = eventHr;
            return false;
        }
        const DWORD waitResult = WaitForSingleObject(reinterpret_cast<HANDLE>(mD3D12FenceEvent), timeoutMs);
        if (waitResult != WAIT_OBJECT_0 || fence->GetCompletedValue() < target)
        {
            result = fence->GetCompletedValue() == (std::numeric_limits<U64>::max)()
                ? DXGI_ERROR_DEVICE_REMOVED : HRESULT_FROM_WIN32(WAIT_TIMEOUT);
            return false;
        }
    }
    return true;
}

bool FiredodoRenderBridge::cleanupLegacyNGXState()
{
    bool cleanupSucceeded = true;
#if FIREDODO_HAS_NVIDIA_NGX_SDK
    if (mDLSSFeature)
    {
        const bool released = nvsdk_ngx_d3d12_releasefeature &&
            NVSDK_NGX_SUCCEED(nvsdk_ngx_d3d12_releasefeature(reinterpret_cast<NVSDK_NGX_Handle*>(mDLSSFeature)));
        cleanupSucceeded = released && cleanupSucceeded;
        if (released) mDLSSFeature = nullptr;
    }
#else
    mDLSSFeature = nullptr;
#endif
    mDLSSWidth = mDLSSHeight = mDLSSOutputWidth = mDLSSOutputHeight = 0;
    mDLSSFeatureMode = EFiredodoDLSSMode::Disabled;
    mDLSSResetPending = true;
    invalidateDLSSOptimalSettings();
#if FIREDODO_HAS_NVIDIA_NGX_SDK
    if (mNGXParameters)
    {
        const bool destroyed = nvsdk_ngx_d3d12_destroyparameters &&
            NVSDK_NGX_SUCCEED(safe_ngx_d3d12_destroy_parameters(nvsdk_ngx_d3d12_destroyparameters, mNGXParameters));
        cleanupSucceeded = destroyed && cleanupSucceeded;
        if (destroyed) mNGXParameters = nullptr;
    }
    if (mNGXInitialized)
    {
        const auto nativeDevice = firedodo_streamline::nativeInterface(reinterpret_cast<ID3D12Device*>(mD3D12Device));
        auto* dev12 = nativeDevice.get();
        const bool shutDown = nvsdk_ngx_d3d12_shutdown1 && dev12 &&
            NVSDK_NGX_SUCCEED(safe_ngx_d3d12_shutdown1(nvsdk_ngx_d3d12_shutdown1, dev12));
        cleanupSucceeded = shutDown && cleanupSucceeded;
        if (shutDown) mNGXInitialized = false;
    }
#else
    mNGXParameters = nullptr;
    mNGXInitialized = false;
#endif
    return cleanupSucceeded;
}

bool FiredodoRenderBridge::initNativeNGXSession()
{
#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    return false;
#else
    if(mNativeNGXSession)
    {
        return mNativeNGXSession->opened() &&
            mNGXOwnership.owns(mNativeNGXLease);
    }
    if(mNativeNGXLease.valid()) return false;
    if(!initD3D12Backend() || !mD3D12Device || !mD3D12Queue) return false;

    if(!mLegacyNGXLease.valid())
    {
        shutdownNGX();
        if(mNGXCleanupFailed) return false;
    }

    bool loadedForNative=false;
    if(!mNativeNGXModule)
    {
        wchar_t shimPath[32768]={};
        const DWORD pathLength=GetModuleFileNameW(
            nullptr,shimPath,static_cast<DWORD>(std::size(shimPath)));
        wchar_t* separator=pathLength && pathLength<std::size(shimPath) ?
            wcsrchr(shimPath,L'\\'):nullptr;
        if(!separator) return false;
        wcscpy_s(separator+1,std::size(shimPath)-(separator+1-shimPath),
            L"firedodo_ngx_d3d12_shim.dll");
        mNativeNGXModule=LoadLibraryW(shimPath);
        loadedForNative=mNativeNGXModule!=nullptr;
        if(!mNativeNGXModule) return false;
    }

    const HMODULE ngxModule=reinterpret_cast<HMODULE>(mNativeNGXModule);
    const auto dispatch=firedodo_native::resolveDlssShimDispatch(
        [&](const char* name) { return GetProcAddress(ngxModule,name); });
    if(!dispatch.valid())
    {
        if(loadedForNative)
        {
            FreeLibrary(ngxModule);
            mNativeNGXModule=nullptr;
        }
        return false;
    }

    firedodo_native::NgxLease nativeLease;
    if(mLegacyNGXLease.valid())
    {
        S32 drainResult=S_OK;
        firedodo_native::NgxRetirementCertificate proof;
        const auto handed=firedodo_native::handoffNgx(
            mNGXOwnership,mLegacyNGXLease,
            firedodo_native::NgxOwner::NativeD3D12,
            [&]() { return drainLegacyNGX(5000,drainResult); },
            [&]() { return cleanupLegacyNGXState(); },nativeLease,&proof);
        if(handed!=firedodo_native::NgxOwnershipResult::Granted)
        {
            if(mNGXOwnership.draining()) mNGXCleanupFailed=true;
            if(loadedForNative)
            {
                FreeLibrary(ngxModule);
                mNativeNGXModule=nullptr;
            }
            LL_WARNS("Firedodo") << "Native D3D12 NGX handoff rejected (drain=0x"
                << std::hex << drainResult << std::dec << ", drained="
                << proof.drained << ", cleaned=" << proof.cleaned
                << "); retaining the legacy ownership boundary." << LL_ENDL;
            return false;
        }
        mLegacyNGXLease={};
    }
    else
    {
        const auto acquired=mNGXOwnership.acquire(
            firedodo_native::NgxOwner::NativeD3D12,nativeLease);
        if(acquired!=firedodo_native::NgxOwnershipResult::Granted)
        {
            if(loadedForNative)
            {
                FreeLibrary(ngxModule);
                mNativeNGXModule=nullptr;
            }
            return false;
        }
    }

    mNativeNGXLease=nativeLease;

    wchar_t dataPath[MAX_PATH]={};
    wchar_t runtimePath[32768]={};
    const DWORD dataLength=GetTempPathW(MAX_PATH,dataPath);
    const DWORD runtimeLength=GetModuleFileNameW(
        nullptr,runtimePath,static_cast<DWORD>(std::size(runtimePath)));
    wchar_t* separator=runtimeLength && runtimeLength<std::size(runtimePath) ?
        wcsrchr(runtimePath,L'\\'):nullptr;
    if(!dataLength || dataLength>=MAX_PATH || !separator)
    {
        mNGXOwnership.release(mNativeNGXLease,true,true);
        mNativeNGXLease={};
        FreeLibrary(ngxModule);
        mNativeNGXModule=nullptr;
        return false;
    }
    *separator=L'\0';

    auto session=std::make_unique<firedodo_native::Session>(dispatch);
    const HRESULT opened=session->open(
        firedodo_streamline::nativeInterface(reinterpret_cast<ID3D12Device*>(mD3D12Device)).get(),
        firedodo_streamline::nativeInterface(reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue)).get(),
        mNGXOwnership,mNativeNGXLease,
        "24480451-f00d-421a-ab97-8e6f1f42d2a0","7.2.5",
        dataPath,runtimePath);
    if(FAILED(opened))
    {
        const HRESULT closed=session->opened() ? session->close(5000) : S_OK;
        if(FAILED(closed))
        {
            mNativeNGXSession=std::move(session);
            LL_WARNS("Firedodo") << "Native D3D12 NGX initialization failed (0x"
                << std::hex << opened << ") and partial cleanup failed (0x"
                << closed << std::dec << "); retaining its device, queue and lease."
                << LL_ENDL;
            return false;
        }
        const auto released=mNGXOwnership.release(mNativeNGXLease,true,true);
        if(released==firedodo_native::NgxOwnershipResult::Granted)
        {
            mNativeNGXLease={};
            FreeLibrary(ngxModule);
            mNativeNGXModule=nullptr;
        }
        LL_WARNS("Firedodo") << "Native D3D12 NGX initialization failed (0x"
            << std::hex << opened << std::dec << "); native ownership was retired."
            << LL_ENDL;
        return false;
    }
    mNativeNGXSession=std::move(session);
    LL_INFOS("Firedodo") << "Native D3D12 NGX session initialized with exclusive ownership."
        << LL_ENDL;
    return true;
#endif
}

bool FiredodoRenderBridge::shutdownNativeNGXSession()
{
#if !defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    return true;
#else
    if(!mNativeNGXSession)
    {
        if(mNativeNGXLease.valid()) return false;
        if(mNativeNGXModule)
        {
            FreeLibrary(reinterpret_cast<HMODULE>(mNativeNGXModule));
            mNativeNGXModule=nullptr;
        }
        return true;
    }
    const HRESULT closed=mNativeNGXSession->close(5000);
    if(FAILED(closed))
    {
        LL_WARNS("Firedodo") << "Native D3D12 NGX close failed (0x"
            << std::hex << closed << std::dec
            << "); retaining its session, device, queue and ownership lease."
            << LL_ENDL;
        return false;
    }
    mNativeNGXDiagnosticCommands.reset();
    delete static_cast<NativeNGXBurstDiagnosticOwner*>(mNativeNGXBurstDiagnostic);
    mNativeNGXBurstDiagnostic=nullptr;
    delete static_cast<NativeNGXSkyDiagnosticOwner*>(mNativeNGXSkyDiagnostic);
    mNativeNGXSkyDiagnostic=nullptr;
    delete static_cast<NativeSkyDxgiPresentationOwner*>(mNativeNGXSkyPresentation);
    mNativeNGXSkyPresentation=nullptr;
    const auto released=mNGXOwnership.release(mNativeNGXLease,true,true);
    if(released!=firedodo_native::NgxOwnershipResult::Granted)
    {
        LL_WARNS("Firedodo") << "Native D3D12 NGX close completed but its ownership lease could not be released."
            << LL_ENDL;
        return false;
    }
    mNativeNGXLease={};
    mNativeNGXSession.reset();
    if(mNativeNGXModule)
    {
        FreeLibrary(reinterpret_cast<HMODULE>(mNativeNGXModule));
        mNativeNGXModule=nullptr;
    }
    LL_INFOS("Firedodo")
        << "Native D3D12 NGX session retired: bounded close completed, ownership lease released, "
           "and the CRT-isolation shim was unloaded."
        << LL_ENDL;
    return true;
#endif
}

void FiredodoRenderBridge::shutdownNGX()
{
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    if(mNativeNGXLease.valid()) return;
#endif
    if(mNGXCleanupFailed)
    {
        return;
    }
    S32 drainResult=S_OK;
    bool cleanupSucceeded=true;
    const auto certificate=firedodo_native::retireNgx(
        [&]()
        {
            return drainLegacyNGX(5000,drainResult);
        },
        [&]()
        {
            cleanupSucceeded=cleanupLegacyNGXState();
            return cleanupSucceeded;
        });
    if(!certificate.drained)
    {
        mNGXCleanupFailed=true;
        LL_WARNS("Firedodo") << "Public D3D12 NGX GPU drain failed (0x"
            << std::hex << drainResult << std::dec
            << "); retaining NGX ownership and skipping SDK cleanup."
            << LL_ENDL;
        return;
    }
    if(mLegacyNGXLease.valid())
    {
        const auto released=mNGXOwnership.release(
            mLegacyNGXLease,certificate.drained,certificate.cleaned);
        if(released==firedodo_native::NgxOwnershipResult::Granted)
        {
            mLegacyNGXLease={};
        }
        else
        {
            cleanupSucceeded=false;
            mNGXCleanupFailed=true;
            LL_WARNS("Firedodo") << "Public D3D12 NGX ownership retained because cleanup was not proven complete."
                << LL_ENDL;
        }
    }
    if (!cleanupSucceeded)
    {
        mNGXCleanupFailed = true;
        return;
    }
    if (mNGXModule && certificate.complete())
    {
        FreeLibrary(reinterpret_cast<HMODULE>(mNGXModule));
        mNGXModule = nullptr;
    }
}

void FiredodoRenderBridge::shutdownInterop()
{
    mInteropInitialized = false;
}

LLVector2 FiredodoRenderBridge::getHaltonJitter(U32 frameIndex, U32 renderWidth, U32 renderHeight)
{
    float jx = 0.0f, jy = 0.0f;
    firedodo_bridge::haltonJitter(frameIndex, renderWidth, renderHeight, jx, jy);
    return LLVector2(jx, jy);
}

// </FS:Firedodo>
