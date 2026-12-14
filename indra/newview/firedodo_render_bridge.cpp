/**
 * @file firedodo_render_bridge.cpp
 * @brief Implementation of Wildfire Direct3D 12 & RTX Rendering Bridge
 *
 * <FS:Firedodo> Core D3D12 bridge initialization, lifecycle, and ABI helpers
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_render_bridge_internal.h"


bool FiredodoRenderBridge::ownsLiveSceneReplacementObject(const LLUUID&) const
{
    return false;
}

bool FiredodoRenderBridge::getLiveSceneReplacementDrawIdentity(const LLUUID&,
                                                                S32,
                                                                U64& faceMask) const
{
    faceMask = 0;
    return false;
}

bool FiredodoRenderBridge::suppressLiveSceneReplacementAlpha(const LLUUID&, U64)
{
    return false;
}

void FiredodoRenderBridge::noteLiveSceneReplacementAlphaDrawSkipped()
{
}


// <FS:Firedodo> MSVC 17.10/17.13 STL ABI compatibility for prebuilt libraries
#if defined(_MSC_VER)
extern "C" size_t __cdecl __std_find_first_of_trivial_pos_1(
    const char* _First1, size_t _Count1,
    const char* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}

extern "C" size_t __cdecl __std_find_first_of_trivial_pos_2(
    const wchar_t* _First1, size_t _Count1,
    const wchar_t* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}

extern "C" size_t __cdecl __std_find_first_of_trivial_pos_4(
    const uint32_t* _First1, size_t _Count1,
    const uint32_t* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}

extern "C" size_t __cdecl __std_find_first_of_trivial_pos_8(
    const uint64_t* _First1, size_t _Count1,
    const uint64_t* _First2, size_t _Count2) noexcept
{
    for (size_t i = 0; i < _Count1; ++i)
    {
        for (size_t j = 0; j < _Count2; ++j)
        {
            if (_First1[i] == _First2[j])
            {
                return i;
            }
        }
    }
    return _Count1;
}
#endif
// </FS:Firedodo>

namespace { FiredodoRenderBridge* sExistingFiredodoBridge=nullptr; }

FiredodoRenderBridge* FiredodoRenderBridge::getExistingInstance()
{
    return sExistingFiredodoBridge;
}

FiredodoRenderBridge& FiredodoRenderBridge::getInstance()
{
    static FiredodoRenderBridge sInstance;
    return sInstance;
}


FiredodoRenderBridge::FiredodoRenderBridge()
{
    sExistingFiredodoBridge=this;
    mReflexMode=0;
}

FiredodoRenderBridge::~FiredodoRenderBridge()
{
    sExistingFiredodoBridge=nullptr; // late global avatar cleanup must not resurrect/access this owner
    delete static_cast<NativeBridgeWorldObjectRegistryOwner*>(mNativeWorldObjectRegistry);
    mNativeWorldObjectRegistry=nullptr;
    // LLAppViewer::cleanup owns runtime shutdown while GL and viewer state are alive.
    // Cached controls and thread-local captures may already be destroyed at CRT exit.
    // A failed close retains these GPU owners; keep them quarantined until process exit.
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    (void)mNativeNGXDiagnosticCommands.release();
    (void)mNativeNGXSession.release();
#endif
}

bool firedodoIsNativeProbeCaptureActiveOrRequested() noexcept
{
    return false;
}

const char* FiredodoRenderBridge::getSuperResolutionTechName() const
{
    const bool requested = gSavedSettings.controlExists("RenderFSAAType") &&
        gSavedSettings.getU32("RenderFSAAType") == 3u && getDLSSMode() != EFiredodoDLSSMode::Disabled;
    return firedodo_rtx::nativeUpscalerName(getNativeUpscalerStatus(requested));
}

bool FiredodoRenderBridge::init()
{
    if (mInitialized)
    {
        return true;
    }

    LL_INFOS("Firedodo") << "Initializing Firedodo 3D-Guided Neural Rendering Bridge..." << LL_ENDL;

    // 1. Detect GPU via DXGI adapter enumeration (hardware vendor-agnostic on Windows)
    HMODULE dxgiMod = LoadLibraryW(L"dxgi.dll");
    if (dxgiMod)
    {
        auto pfnCreateDXGIFactory1 = reinterpret_cast<PFN_CreateDXGIFactory1>(GetProcAddress(dxgiMod, "CreateDXGIFactory1"));
        if (pfnCreateDXGIFactory1)
        {
            IDXGIFactory2* factory = nullptr;
            if (SUCCEEDED(pfnCreateDXGIFactory1(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory))) && factory)
            {
                for (UINT i = 0; ; ++i)
                {
                    IDXGIAdapter1* cand = nullptr;
                    if (factory->EnumAdapters1(i, &cand) == DXGI_ERROR_NOT_FOUND) break;
                    DXGI_ADAPTER_DESC1 desc = {};
                    cand->GetDesc1(&desc);
                    if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
                    {
                        char nameBuf[256] = {0};
                        WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nameBuf, sizeof(nameBuf) - 1, nullptr, nullptr);

                        if (desc.DedicatedVideoMemory > mDedicatedVRAMBytes)
                        {
                            mDedicatedVRAMBytes = static_cast<U64>(desc.DedicatedVideoMemory);
                            mGPUModelName = nameBuf;
                            if (desc.VendorId == 0x10DE)
                            {
                                mGPUVendor = EFiredodoGPUVendor::NVIDIA;
                                mIsNvidia = true;
                                mIsAmd = false;
                                mIsIntel = false;
                            }
                            else if (desc.VendorId == 0x1002 || desc.VendorId == 0x1022)
                            {
                                mGPUVendor = EFiredodoGPUVendor::AMD;
                                mIsAmd = true;
                                mIsNvidia = false;
                                mIsIntel = false;
                            }
                            else if (desc.VendorId == 0x8086)
                            {
                                mGPUVendor = EFiredodoGPUVendor::Intel;
                                mIsIntel = true;
                                mIsNvidia = false;
                                mIsAmd = false;
                            }
                        }
                    }
                    cand->Release();
                }
                factory->Release();
            }
        }
        FreeLibrary(dxgiMod);
    }

    if ((mGPUModelName.empty() || mGPUModelName == "Unknown GPU") && !gGLManager.mGLRenderer.empty())
    {
        mGPUModelName = gGLManager.mGLRenderer;
    }
    if (mDedicatedVRAMBytes == 0 && gGLManager.mVRAM > 0)
    {
        mDedicatedVRAMBytes = static_cast<U64>(gGLManager.mVRAM) * 1024ULL * 1024ULL;
    }

    if (mIsNvidia)
    {
        LL_INFOS("Firedodo") << "NVIDIA GPU Detected: " << mGPUModelName
                             << " (" << (mDedicatedVRAMBytes >> 20) << " MB VRAM)" << LL_ENDL;

        std::string lowerModel = mGPUModelName;
        std::transform(lowerModel.begin(), lowerModel.end(), lowerModel.begin(), ::tolower);
        const bool isLegacyNonTensorNvidia =
            (lowerModel.find("gtx") != std::string::npos) ||
            (lowerModel.find("gt ") != std::string::npos) ||
            (lowerModel.find("geforce mx") != std::string::npos) ||
            (lowerModel.find("nvs ") != std::string::npos) ||
            (lowerModel.find("quadro k") != std::string::npos) ||
            (lowerModel.find("quadro m") != std::string::npos) ||
            (lowerModel.find("quadro p") != std::string::npos);
        const bool isLikelyTensorNvidia =
            (lowerModel.find("rtx") != std::string::npos) ||
            (lowerModel.find("titan") != std::string::npos) ||
            (lowerModel.find("ada") != std::string::npos) ||
            (lowerModel.find("blackwell") != std::string::npos) ||
            (lowerModel.find(" l40") != std::string::npos) ||
            (lowerModel.find(" l4") != std::string::npos) ||
            (lowerModel.find(" a40") != std::string::npos) ||
            (lowerModel.find(" a10") != std::string::npos) ||
            (lowerModel.find(" a6000") != std::string::npos) ||
            (lowerModel.find(" a5000") != std::string::npos) ||
            (lowerModel.find(" a4000") != std::string::npos) ||
            (lowerModel.find(" a2000") != std::string::npos) ||
            (!isLegacyNonTensorNvidia && !lowerModel.empty());
        // R83 (C14): Preliminary Tensor/DLSS eligibility; initNGX() performs the authoritative
        // NGX SuperSampling.Available / SuperSamplingDenoising.Available capability query.
        if (isLikelyTensorNvidia)
        {
            mDLSSSupported = true;
            mDLSSRRSupported = true;
            mMeshShaderSupported = false;
            mMeshShaderTier = 0;
            mRTXVSRSupported = false;
            LL_INFOS("Firedodo") << "Tensor-capable NVIDIA adapter detected (" << mGPUModelName
                                 << "); authoritative DLSS capability verified via NGX runtime." << LL_ENDL;
        }
    }
    else if (mIsAmd)
    {
        mDLSSSupported = false;
        mFrameGenSupported = false;
        LL_INFOS("Firedodo") << "AMD Radeon GPU Verified: " << mGPUModelName
                             << " (" << (mDedicatedVRAMBytes >> 20) << " MB VRAM)."
                             << LL_ENDL;
    }
    else
    {
        mDLSSSupported = false;
        mFrameGenSupported = false;
        LL_INFOS("Firedodo") << "GPU Verified: " << mGPUModelName
                             << " (" << (mDedicatedVRAMBytes >> 20) << " MB VRAM)."
                             << LL_ENDL;
    }

    // Load Firedodo settings from saved settings
    if (gSavedSettings.controlExists("RenderDLSSMode"))
    {
        mDLSSMode = static_cast<EFiredodoDLSSMode>(gSavedSettings.getU32("RenderDLSSMode"));
        LL_INFOS("Firedodo") << "Configured Super Resolution Mode: " << static_cast<U32>(mDLSSMode) << LL_ENDL;
    }
    if (gSavedSettings.controlExists("RenderDLSSFrameGen"))
    {
        const bool requested = gSavedSettings.getBOOL("RenderDLSSFrameGen");
        mFrameGenEnabled = requested && mFrameGenSupported;
        LL_INFOS("Firedodo") << "Frame Generation requested: " << (requested ? "On" : "Off") << LL_ENDL;
    }

    const bool hdrRequested = gSavedSettings.controlExists("RenderDirectXHDR") &&
                              gSavedSettings.getBOOL("RenderDirectXHDR");
    if (gViewerWindow && gViewerWindow->getPlatformWindow())
    {
        const S32 winW = gViewerWindow->getWindowWidthRaw();
        const S32 winH = gViewerWindow->getWindowHeightRaw();
        if (winW > 0 && winH > 0)
        {
            (void)initD3D12SwapChain(gViewerWindow->getPlatformWindow(),
                                     static_cast<U32>(winW),
                                     static_cast<U32>(winH));
        }
    }
    LL_INFOS("Firedodo") << "Runtime profile: adapter='" << (mD3D12Initialized ? mD3D12StatusName : mGPUModelName)
                          << "', backend='Direct3D 12 (Native Full Cutover / Zero-GL)'"
                          << ", DLSS mode=" << static_cast<U32>(mDLSSMode)
                          << ", upscaler='" << getSuperResolutionTechName() << "'"
                          << ", swapchain=" << (mD3D12SwapChainActive && !mMainWindowNativePresenterQuarantined
                                ? firedodo_rtx::nativeSwapChainModel : "deferred until window ready")
                          << ", presentation mode=" << firedodo_rtx::presentationModeLabel(firedodo_rtx::nativePresentationMode)
                          << ", HDR=" << (hdrRequested ? (mHDRActive ? "active" : "requested") : "off") << LL_ENDL;

    if (mIsNvidia)
    {
        if (gSavedSettings.controlExists("RenderFiredodoSelfTest") &&
            gSavedSettings.getBOOL("RenderFiredodoSelfTest"))
        {
            runAllPreflights();
            gSavedSettings.setBOOL("RenderFiredodoSelfTest", false);
        }
        initReflex();
        LL_INFOS("Firedodo") << "Native DirectX 12 pipeline initialized (Pre-Tonemap HDR DLSS SR, SM 6.6 Bindless & ExecuteIndirect ready)." << LL_ENDL;
    }

    mInitialized = true;
    return true;
}

void FiredodoRenderBridge::shutdown()
{
    firedodo_native::ViewerTextureInbox::instance().configure(false,mNativeImpostorBackendEpoch);
    resetNativeWorldObjectRegistry();
    mNativeImpostorBackendShutdownRequested=true;
    if (!mInitialized)
    {
        if(mD3D12Device || mD3D12Queue) shutdownD3D12Backend();
        return;
    }

    invalidateGpuBudgetSnapshot();
    if (!releaseD3D12SwapChain()) return;

    shutdownMeshShaders();
    shutdownRTXVSR();
    shutdownRTXDI();
    shutdownDLSSRR();
    shutdownVRS();
    shutdownDXR();
    shutdownReflex();
    shutdownFrameGeneration();
    if (!releasePresentResources()) return;
    shutdownD3D12Backend();
    LL_INFOS("Firedodo") << "Shutting down Wildfire D3D12 Rendering Bridge." << LL_ENDL;
    mInitialized = false;
}

bool FiredodoRenderBridge::runAllPreflights()
{
    LL_INFOS("Firedodo") << "Firedodo native D3D12 full-cutover active; legacy GL-D3D12 interop preflights retired." << LL_ENDL;
    return mD3D12Initialized || initD3D12Backend();
}

bool FiredodoRenderBridge::initD3D12()
{
    return initD3D12Backend();
}

void FiredodoRenderBridge::shutdownD3D12()
{
    resetNativeWorldObjectRegistry();
    mNativeImpostorBackendShutdownRequested=true;
    shutdownD3D12Backend();
}
// </FS:Firedodo>
