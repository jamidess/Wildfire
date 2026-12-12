#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#include <sl.h>

namespace
{
using Microsoft::WRL::ComPtr;
using sl::Result;

static_assert(sl::kSDKVersion == 0x0002000e0010fedcull);

void record(const char* format, ...)
{
    char field[512]{};
    va_list args;
    va_start(args, format);
    const int length = std::vsnprintf(field, sizeof(field), format, args);
    va_end(args);
    if (length >= 0 && static_cast<size_t>(length) < sizeof(field))
    {
        std::printf("FIREDODO_SL_PREFLIGHT_V2 %s\n", field);
    }
}

void logMessage(sl::LogType type, const char* message)
{
    std::fprintf(stderr, "[Streamline %d] %s\n", static_cast<int>(type), message ? message : "");
}

const char* resultName(Result result)
{
    switch (result)
    {
        case Result::eOk: return "eOk";
        case Result::eErrorDriverOutOfDate: return "eErrorDriverOutOfDate";
        case Result::eErrorOSOutOfDate: return "eErrorOSOutOfDate";
        case Result::eErrorOSDisabledHWS: return "eErrorOSDisabledHWS";
        case Result::eErrorNoSupportedAdapterFound: return "eErrorNoSupportedAdapterFound";
        case Result::eErrorAdapterNotSupported: return "eErrorAdapterNotSupported";
        case Result::eErrorNoPlugins: return "eErrorNoPlugins";
        case Result::eErrorFeatureMissing: return "eErrorFeatureMissing";
        case Result::eErrorFeatureNotSupported: return "eErrorFeatureNotSupported";
        case Result::eErrorFeatureFailedToLoad: return "eErrorFeatureFailedToLoad";
        case Result::eErrorFeatureMissingDependency: return "eErrorFeatureMissingDependency";
        case Result::eErrorInvalidParameter: return "eErrorInvalidParameter";
        case Result::eErrorMissingOrInvalidAPI: return "eErrorMissingOrInvalidAPI";
        default: return "other";
    }
}

void recordResult(const char* key, Result result)
{
    record("%s=%d", key, static_cast<int>(result));
    record("%sName=%s", key, resultName(result));
}

template<class Function>
Function* loadFunction(HMODULE module, const char* name)
{
    const auto address = GetProcAddress(module, name);
    if (!address)
    {
        std::fprintf(stderr, "Missing Streamline export %s\n", name);
    }
    return reinterpret_cast<Function*>(address);
}

std::wstring luidText(const LUID& luid)
{
    wchar_t value[18]{};
    std::swprintf(value, ARRAYSIZE(value), L"%08lX:%08lX",
                  static_cast<unsigned long>(luid.HighPart), static_cast<unsigned long>(luid.LowPart));
    return value;
}

bool sameLuid(const LUID& lhs, const LUID& rhs)
{
    return lhs.HighPart == rhs.HighPart && lhs.LowPart == rhs.LowPart;
}

bool findHighPerformanceAdapter(IDXGIFactory1& factory, LUID& luid)
{
    ComPtr<IDXGIFactory6> preferenceFactory;
    HRESULT hr = factory.QueryInterface(IID_PPV_ARGS(&preferenceFactory));
    if (SUCCEEDED(hr))
    {
        ComPtr<IDXGIAdapter1> adapter;
        hr = preferenceFactory->EnumAdapterByGpuPreference(
            0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter));
        if (SUCCEEDED(hr))
        {
            DXGI_ADAPTER_DESC1 preferred{};
            hr = adapter->GetDesc1(&preferred);
            if (SUCCEEDED(hr))
            {
                luid = preferred.AdapterLuid;
                record("osHighPerformanceAdapterLuid=%ls", luidText(luid).c_str());
            }
        }
    }
    record("osHighPerformanceDxgiHresult=0x%08lX", static_cast<unsigned long>(hr));
    return SUCCEEDED(hr);
}

bool chooseAdapter(const wchar_t* name, const wchar_t* requestedLuid, ComPtr<IDXGIFactory1>& factory,
                   DXGI_ADAPTER_DESC1& selected)
{
    const HRESULT createResult = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    record("createDxgiFactoryHresult=0x%08lX", static_cast<unsigned long>(createResult));
    if (FAILED(createResult))
    {
        return false;
    }
    unsigned matchingEntries = 0;
    std::vector<DXGI_ADAPTER_DESC1> matches;
    for (UINT index = 0;; ++index)
    {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT enumerated = factory->EnumAdapters1(index, &adapter);
        if (enumerated == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }
        DXGI_ADAPTER_DESC1 description{};
        const HRESULT described = SUCCEEDED(enumerated) ? adapter->GetDesc1(&description) : enumerated;
        if (FAILED(described))
        {
            record("enumerateDxgiAdapterHresult=0x%08lX", static_cast<unsigned long>(described));
            return false;
        }
        if (description.VendorId == 0x10de && !(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            std::wcscmp(description.Description, name) == 0)
        {
            ++matchingEntries;
            if (std::none_of(matches.begin(), matches.end(), [&](const DXGI_ADAPTER_DESC1& match) {
                return sameLuid(match.AdapterLuid, description.AdapterLuid);
            }))
            {
                matches.push_back(description);
                record("candidateLuid%zu=%ls", matches.size(), luidText(description.AdapterLuid).c_str());
            }
        }
    }
    record("matchingNvidiaHardwareAdapterEntries=%u", matchingEntries);
    record("matchingNvidiaHardwareAdapters=%zu", matches.size());
    if (matches.empty())
    {
        record("adapterSelectionFailure=no_matching_adapter");
        return false;
    }
    if (*requestedLuid)
    {
        const auto match = std::find_if(matches.begin(), matches.end(), [&](const DXGI_ADAPTER_DESC1& candidate) {
            return luidText(candidate.AdapterLuid) == requestedLuid;
        });
        if (match == matches.end())
        {
            record("adapterSelectionFailure=explicit_luid_not_found");
            return false;
        }
        selected = *match;
        record("adapterSelectionReason=explicit_luid");
    }
    else if (matches.size() == 1)
    {
        selected = matches.front();
        record("adapterSelectionReason=single_matching_luid");
    }
    else
    {
        LUID preferred{};
        if (!findHighPerformanceAdapter(*factory.Get(), preferred))
        {
            record("adapterSelectionFailure=ambiguous_adapter_luids");
            return false;
        }
        const auto match = std::find_if(matches.begin(), matches.end(), [&](const DXGI_ADAPTER_DESC1& candidate) {
            return sameLuid(candidate.AdapterLuid, preferred);
        });
        // Only the OS's first-ranked high performance adapter may resolve an
        // ambiguity. Never choose the first of several same-name matches.
        if (match == matches.end())
        {
            record("adapterSelectionFailure=os_preferred_adapter_not_a_match");
            return false;
        }
        selected = *match;
        record("adapterSelectionReason=os_high_performance_preference");
    }
    record("adapterLuid=%ls", luidText(selected.AdapterLuid).c_str());
    record("adapterVendorId=0x%04X", selected.VendorId);
    record("adapterDeviceId=0x%04X", selected.DeviceId);
    return true;
}

void recordRequirements(PFun_slGetFeatureRequirements& getRequirements)
{
    sl::FeatureRequirements requirements{};
    const Result result = getRequirements(sl::kFeatureDLSS_G, requirements);
    recordResult("dlssGRequirements", result);
    // OS/driver versions can be returned even when one of the requirements fails.
    record("dlssGRequirementFlags=%u", static_cast<unsigned>(requirements.flags));
    record("osDetected=%s", requirements.osVersionDetected.toStr().c_str());
    record("osRequired=%s", requirements.osVersionRequired.toStr().c_str());
    record("driverDetected=%s", requirements.driverVersionDetected.toStr().c_str());
    record("driverRequired=%s", requirements.driverVersionRequired.toStr().c_str());
    using Flags = sl::FeatureRequirementFlags;
    record("dlssGD3D12Supported=%d", !!(requirements.flags & Flags::eD3D12Supported));
    record("dlssGHwsRequired=%d", !!(requirements.flags & Flags::eHardwareSchedulingRequired));
    record("dlssGVsyncOffRequired=%d", !!(requirements.flags & Flags::eVSyncOffRequired));
    if (requirements.requiredTags)
    {
        std::string tags;
        for (uint32_t n = 0; n < requirements.numRequiredTags; ++n)
        {
            if (n)
            {
                tags += ',';
            }
            tags += std::to_string(requirements.requiredTags[n]);
        }
        record("dlssGRequiredTags=%s", tags.c_str());
    }
}

int probe(HMODULE interposer, const wchar_t* runtime, const wchar_t* logDirectory,
          const wchar_t* adapterName, const wchar_t* requestedLuid)
{
    const auto init = loadFunction<PFun_slInit>(interposer, "slInit");
    const auto shutdown = loadFunction<PFun_slShutdown>(interposer, "slShutdown");
    const auto getRequirements = loadFunction<PFun_slGetFeatureRequirements>(interposer, "slGetFeatureRequirements");
    const auto isSupported = loadFunction<PFun_slIsFeatureSupported>(interposer, "slIsFeatureSupported");
    if (!init || !shutdown || !getRequirements || !isSupported)
    {
        return 2;
    }
    const sl::Feature features[] = { sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL };
    const wchar_t* paths[] = { runtime };
    sl::Preferences preferences{};
    preferences.featuresToLoad = features;
    preferences.numFeaturesToLoad = 3;
    preferences.pathsToPlugins = paths;
    preferences.numPathsToPlugins = 1;
    preferences.pathToLogsAndData = logDirectory;
    preferences.logMessageCallback = logMessage;
    preferences.renderAPI = sl::RenderAPI::eD3D12;
    preferences.engine = sl::EngineType::eCustom;
    preferences.engineVersion = "7.2.5";
    preferences.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseFrameBasedResourceTagging;
    record("sdkVersion=2.14.16");
    record("sdkVersionEncoded=0x%016llX", static_cast<unsigned long long>(sl::kSDKVersion));
    const Result initialized = init(preferences, sl::kSDKVersion);
    recordResult("init", initialized);
    if (initialized != Result::eOk)
    {
        return 2;
    }

    recordRequirements(*getRequirements);
    ComPtr<IDXGIFactory1> factory;
    DXGI_ADAPTER_DESC1 selected{};
    const bool foundAdapter = chooseAdapter(adapterName, requestedLuid, factory, selected);
    if (foundAdapter)
    {
        sl::AdapterInfo adapterInfo{};
        adapterInfo.deviceLUID = reinterpret_cast<uint8_t*>(&selected.AdapterLuid);
        adapterInfo.deviceLUIDSizeInBytes = static_cast<uint32_t>(sizeof(selected.AdapterLuid));
        recordResult("dlssGSupport", isSupported(sl::kFeatureDLSS_G, adapterInfo));
        recordResult("reflexSupport", isSupported(sl::kFeatureReflex, adapterInfo));
        recordResult("pclSupport", isSupported(sl::kFeaturePCL, adapterInfo));
    }
    const Result stopped = shutdown();
    recordResult("shutdown", stopped);
    return foundAdapter && stopped == Result::eOk ? 0 : 2;
}
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 5)
    {
        std::fprintf(stderr, "Expected absolute runtime path, log directory, DXGI adapter name, and optional LUID\n");
        return 2;
    }
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    record("protocolVersion=2");
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS))
    {
        record("configureDllSearchWin32Error=%lu", GetLastError());
        return 2;
    }
    const DLL_DIRECTORY_COOKIE directory = AddDllDirectory(argv[1]);
    if (!directory)
    {
        record("registerRuntimeDirectoryWin32Error=%lu", GetLastError());
        return 2;
    }
    const std::wstring interposerPath = std::wstring(argv[1]) + L"\\sl.interposer.dll";
    const HMODULE interposer = LoadLibraryExW(interposerPath.c_str(), nullptr,
                                            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!interposer)
    {
        record("loadInterposerWin32Error=%lu", GetLastError());
        RemoveDllDirectory(directory);
        return 2;
    }
    wchar_t loadedPath[32768]{};
    const DWORD loadedLength = GetModuleFileNameW(interposer, loadedPath, ARRAYSIZE(loadedPath));
    const bool correctPath = loadedLength && loadedLength < ARRAYSIZE(loadedPath) &&
                             _wcsicmp(loadedPath, interposerPath.c_str()) == 0;
    record("interposerPathVerified=%d", correctPath);
    const int result = correctPath ? probe(interposer, argv[1], argv[2], argv[3], argv[4]) : 2;
    FreeLibrary(interposer);
    RemoveDllDirectory(directory);
    return result;
}
