/**
 * @file wildfire_firestorm_settings_filter.h
 * @brief Pure C++17 helpers for read-only Firestorm source detection,
 *        settings key filtering, AO folder-name conflict helpers, and safe
 *        local file copying into Wildfire's isolated profile.
 *
 * SPDX-License-Identifier: LGPL-2.1-only
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Wildfire Viewer Source Code
 * Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#ifndef WILDFIRE_FIRESTORM_SETTINGS_FILTER_H
#define WILDFIRE_FIRESTORM_SETTINGS_FILTER_H

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace wildfire_firestorm_import
{

inline std::filesystem::path utf8ToFsPath(std::string_view utf8)
{
    if (utf8.empty())
    {
        return {};
    }
#ifdef _WIN32
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0)
    {
        return std::filesystem::path(std::string(utf8));
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return std::filesystem::path(wide);
#else
    return std::filesystem::path(std::string(utf8));
#endif
}

inline std::string fsPathToUtf8(const std::filesystem::path& p)
{
    if (p.empty())
    {
        return {};
    }
#ifdef _WIN32
    const std::wstring wide = p.wstring();
    if (wide.empty())
    {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0)
    {
        return p.string();
    }
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), needed, nullptr, nullptr);
    return utf8;
#else
    return p.string();
#endif
}

inline std::string toLowerAscii(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s)
    {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

inline bool startsWith(std::string_view value, std::string_view prefix)
{
    return value.size() >= prefix.size() && value.substr(0, prefix.size()) == prefix;
}

inline std::string normalizePathForComparison(const std::filesystem::path& p)
{
    std::error_code ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(p, ec);
    if (ec || norm.empty())
    {
        norm = p.lexically_normal();
    }
    std::string s = fsPathToUtf8(norm);
    std::replace(s.begin(), s.end(), '\\', '/');
    while (s.size() > 1 && s.back() == '/')
    {
        // Keep Windows drive root like "c:/" intact
        if (s.size() == 3 && s[1] == ':' && s[2] == '/')
        {
            break;
        }
        s.pop_back();
    }
#ifdef _WIN32
    s = toLowerAscii(s);
#endif
    return s;
}

inline bool isSameOrSubpath(const std::filesystem::path& candidate, const std::filesystem::path& ancestor)
{
    if (candidate.empty() || ancestor.empty())
    {
        return false;
    }
    const std::string c = normalizePathForComparison(candidate);
    const std::string a = normalizePathForComparison(ancestor);
    if (c == a)
    {
        return true;
    }
    if (c.size() > a.size() && c.compare(0, a.size(), a) == 0)
    {
        return a.back() == '/' || c[a.size()] == '/';
    }
    return false;
}

inline bool isWildfireProfilePath(
    const std::filesystem::path& candidate,
    const std::filesystem::path& wildfireAppDir)
{
    if (candidate.empty())
    {
        return false;
    }
    if (!wildfireAppDir.empty() &&
        (isSameOrSubpath(candidate, wildfireAppDir) || isSameOrSubpath(wildfireAppDir, candidate)))
    {
        return true;
    }
    const std::string leaf = toLowerAscii(fsPathToUtf8(candidate.filename()));
    return leaf == "wildfire_x64" || leaf == "wildfireos_x64" || leaf == "wildfire" || leaf == "wildfireos";
}

enum class FirestormSourceLayout
{
    None = 0,
    AppDataProfile,
    BackupDirectory
};

struct FirestormSourceInfo
{
    FirestormSourceLayout layout = FirestormSourceLayout::None;
    std::filesystem::path rootDir;
    std::filesystem::path globalFilesDir;
    std::filesystem::path globalSettingsFile;
    bool hasGlobalSettings = false;

    bool isValid() const
    {
        return layout != FirestormSourceLayout::None && !rootDir.empty();
    }

    std::filesystem::path perAccountDir(std::string_view accountFolderName) const
    {
        if (rootDir.empty() || accountFolderName.empty())
        {
            return {};
        }
        return rootDir / utf8ToFsPath(accountFolderName);
    }

    bool hasPerAccountDir(std::string_view accountFolderName) const
    {
        if (!isValid() || accountFolderName.empty())
        {
            return false;
        }
        std::error_code ec;
        return std::filesystem::is_directory(perAccountDir(accountFolderName), ec) && !ec;
    }

    std::filesystem::path perAccountSettingsFile(std::string_view accountFolderName) const
    {
        const auto dir = perAccountDir(accountFolderName);
        if (dir.empty())
        {
            return {};
        }
        return dir / "settings_per_account.xml";
    }
};

inline bool hasAnyKnownGlobalFile(const std::filesystem::path& dir)
{
    static constexpr std::string_view kKnownGlobalFiles[] = {
        "settings.xml",
        "colors.xml",
        "stored_favorites.xml",
        "key_bindings.xml",
        "quick_preferences.xml",
        "autoreplace.xml",
        "ignorable_dialogs.xml",
        "grids.user.xml",
        "omnifilter.xml"
    };

    std::error_code ec;
    for (std::string_view fname : kKnownGlobalFiles)
    {
        if (std::filesystem::is_regular_file(dir / utf8ToFsPath(fname), ec) && !ec)
        {
            return true;
        }
    }
    return false;
}

inline bool hasAnyPerAccountSettingsSubdir(const std::filesystem::path& rootDir)
{
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(rootDir, ec))
    {
        if (ec)
        {
            break;
        }
        if (entry.is_directory(ec) && !ec)
        {
            const std::string name = toLowerAscii(fsPathToUtf8(entry.path().filename()));
            if (name == "user_settings" || name == "logs" || name == "browser_profile" ||
                name == "cef_cache" || name == "beams" || name == "beamscolors" ||
                name == "dictionaries" || name == "windlight" || name == "presets")
            {
                continue;
            }
            if (std::filesystem::is_regular_file(entry.path() / "settings_per_account.xml", ec) && !ec)
            {
                return true;
            }
        }
    }
    return false;
}

inline FirestormSourceInfo inspectFirestormSource(
    const std::filesystem::path& dir,
    const std::filesystem::path& wildfireAppDir)
{
    FirestormSourceInfo info;
    if (dir.empty() || isWildfireProfilePath(dir, wildfireAppDir))
    {
        return info;
    }

    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec)
    {
        return info;
    }

    const std::filesystem::path userSettingsDir = dir / "user_settings";
    if (std::filesystem::is_directory(userSettingsDir, ec) && !ec &&
        (hasAnyKnownGlobalFile(userSettingsDir) || hasAnyPerAccountSettingsSubdir(dir)))
    {
        info.layout = FirestormSourceLayout::AppDataProfile;
        info.rootDir = dir;
        info.globalFilesDir = userSettingsDir;
        info.globalSettingsFile = userSettingsDir / "settings.xml";
        info.hasGlobalSettings = std::filesystem::is_regular_file(info.globalSettingsFile, ec) && !ec;
        return info;
    }

    if (hasAnyKnownGlobalFile(dir) || hasAnyPerAccountSettingsSubdir(dir))
    {
        info.layout = FirestormSourceLayout::BackupDirectory;
        info.rootDir = dir;
        info.globalFilesDir = dir;
        info.globalSettingsFile = dir / "settings.xml";
        info.hasGlobalSettings = std::filesystem::is_regular_file(info.globalSettingsFile, ec) && !ec;
        return info;
    }

    return info;
}

inline std::vector<FirestormSourceInfo> detectDefaultFirestormSources(
    const std::filesystem::path& roamingAppDataDir,
    const std::filesystem::path& wildfireAppDir)
{
    std::vector<FirestormSourceInfo> results;
    if (roamingAppDataDir.empty())
    {
        return results;
    }

    static constexpr std::string_view kCandidates[] = {
        "Firestorm_x64",
        "FirestormOS_x64",
        "Firestorm"
    };

    for (std::string_view candidateName : kCandidates)
    {
        const auto candidate = roamingAppDataDir / utf8ToFsPath(candidateName);
        FirestormSourceInfo info = inspectFirestormSource(candidate, wildfireAppDir);
        if (info.isValid())
        {
            results.push_back(std::move(info));
        }
    }
    return results;
}

enum class SettingFilterReason
{
    Allowed = 0,
    BlockedPathOrIsolation,
    BlockedWildfireSpecific,
    BlockedRendererOrGraphics,
    BlockedSessionOrUpdater,
    BlockedCredentialOrSecret
};

inline SettingFilterReason classifyFirestormSetting(
    std::string_view key,
    bool /*isPerAccount*/,
    bool allowCredentialKeys = false)
{
    if (key.empty())
    {
        return SettingFilterReason::BlockedSessionOrUpdater;
    }

    // 0. Command-line / plaintext login credentials are NEVER imported or re-persisted,
    //    and third-party API keys / OAuth tokens require explicit credentials opt-in.
    if (startsWith(key, "UserLoginInfo"))
    {
        return SettingFilterReason::BlockedCredentialOrSecret;
    }
    static constexpr std::string_view kCredentialSecretKeys[] = {
        "GoogleTranslateAPIKey",
        "AzureTranslateAPIKey",
        "DeepLTranslateAPIKey",
        "FSPrimfeedViewerApiKey",
        "FSPrimfeedOAuthToken",
        "ExodusFlickrToken",
        "ExodusFlickrTokenSecret"
    };
    if (!allowCredentialKeys)
    {
        for (std::string_view secretKey : kCredentialSecretKeys)
        {
            if (key == secretKey)
            {
                return SettingFilterReason::BlockedCredentialOrSecret;
            }
        }
    }

    // 1. Paths, cache, log locations, and profile-isolation controls (NEVER imported)
    static constexpr std::string_view kBlockedPathKeys[] = {
        "CacheLocation",
        "CacheLocationTopFolder",
        "NewCacheLocation",
        "NewCacheLocationTopFolder",
        "FSSoundCacheLocation",
        "SettingsBackupPath",
        "InstantMessageLogPath",
        "VivoxLogDirectory",
        "DiskCacheDirName",
        "DiskCacheVersion",
        "DiskCachePercentOfTotal",
        "FSDiskCacheSize",
        "FSDiskCacheHighWaterPercent",
        "FSDiskCacheLowWaterPercent",
        "FSFilePickerOpenDirectory",
        "FSFilePickerSaveDirectory",
        "_NACL_PreProcHDDIncludeLocation",
        "PerAccountSettingsFile",
        "ClientSettingsFile",
        "CrashSettingsFile",
        "WarningSettingsFile",
        "SkinningSettingsFile",
        "UserLogFile",
        "ChatLogDirectory"
    };
    for (std::string_view blocked : kBlockedPathKeys)
    {
        if (key == blocked)
        {
            return SettingFilterReason::BlockedPathOrIsolation;
        }
    }

    // 2. Wildfire-specific D3D12, upscaler, DXR, weather, and enhanced-water controls
    static constexpr std::string_view kBlockedWildfirePrefixes[] = {
        "Wildfire",
        "Firedodo",
        "RenderD3D12",
        "RenderDLSS",
        "RenderFSR3",
        "RenderDXR",
        "RenderRTX",
        "RenderNative",
        "RenderShaderCache",
        "RenderMeshShader",
        "RenderVRS",
        "RenderDirectXHDR",
        "RenderHDR10",
        "RenderGTAO",
        "RenderSSGI",
        "RenderSSS",
        "RenderSkinGloss",
        "RenderPlanarMirror",
        "RenderScreenSpaceReflection",
        "RenderVolumetric",
        "RenderWaterCaustics",
        "RenderLook",
        "RenderCloudShadow",
        "RenderTerrainPBR",
        "RenderHeroProbe",
        "RenderSpecular"
    };
    for (std::string_view prefix : kBlockedWildfirePrefixes)
    {
        if (startsWith(key, prefix))
        {
            return SettingFilterReason::BlockedWildfireSpecific;
        }
    }

    static constexpr std::string_view kBlockedWildfireExact[] = {
        "RenderVariableRateShading",
        "RenderNVIDIAReflex",
        "RenderNsightDebugSupport",
        "RenderUseGTAO",
        "RenderUseSSGI",
        "RenderUseSSS",
        "RenderUseScreenSpaceSSS",
        "RenderSkinPeachFuzzStrength",
        "RenderSkinEarTransmissionStrength",
        "RenderEyeEnhancement",
        "RenderSkinSharpShadowFloor",
        "RenderSkinDirectSpecLayer",
        "RenderSkinPlanarMirrorParity",
        "RenderDlssRrSssGuide",
        "RenderUseFoliageSSS",
        "RenderWaterMaterials",
        "RenderWaterPBRFresnel",
        "RenderCinematicEyeAdaptation",
        "RenderDynamicExposureEnabled",
        "RenderClusteredForwardLights",
        "RenderContactShadows",
        "RenderDefaultProbeUpdatePeriod",
        "RenderReflectionProbeDynamicAllocation",
        "RenderFiredodoDebugOverlay"
    };
    for (std::string_view exact : kBlockedWildfireExact)
    {
        if (key == exact)
        {
            return SettingFilterReason::BlockedWildfireSpecific;
        }
    }

    // 3. Session, updater, crash, and version-migration controls
    static constexpr std::string_view kBlockedSessionKeys[] = {
        "UpdaterServiceSetting",
        "UpdaterShowReleaseNotes",
        "UpdaterWillingToTest",
        "CrashHostUrl",
        "PurgeDiskCacheOnStartup",
        "PurgeCacheOnStartup",
        "PurgeCacheOnNextStartup",
        "FSFirstRunAfterSettingsRestore",
        "SessionSettingsFile",
        "UserSessionSettingsFile",
        "LastRunVersion",
        "LastFeatureVersion",
        "LastGPUString",
        "SkipOptionalUpdateVersion",
        "FSLastSkinVersion",
        "ResetToolbarSettings"
    };
    for (std::string_view blocked : kBlockedSessionKeys)
    {
        if (key == blocked)
        {
            return SettingFilterReason::BlockedSessionOrUpdater;
        }
    }

    // 4. OpenGL / hardware-bound graphics & display controls
    // (User-experience Render* keys such as RenderFarClip, RenderName*,
    //  RenderHideGroupTitle, RenderAvatarMaxComplexity, RenderMaxPartCount,
    //  RenderHUDInSnapshot, RenderHighlight*, etc. remain allowed.)
    static constexpr std::string_view kBlockedGraphicsPrefixes[] = {
        "RenderDeferred",
        "RenderFSAA",
        "RenderGL",
        "RenderGlow",
        "RenderHDR",
        "RenderTonemap",
        "RenderDepthOfField",
        "RenderGamma",
        "RenderReflection",
        "RenderShadow",
        "RenderSkyAutoAdjust",
        "FullScreen"
    };
    for (std::string_view prefix : kBlockedGraphicsPrefixes)
    {
        if (startsWith(key, prefix))
        {
            return SettingFilterReason::BlockedRendererOrGraphics;
        }
    }

    static constexpr std::string_view kBlockedGraphicsExact[] = {
        "RenderMaxOpenGLVersion",
        "RenderAppleUseMultGL",
        "RenderVBOEnable",
        "RenderUseStreamVBO",
        "RenderQualityPerformance",
        "RenderMirrors",
        "RenderMaxVRAMBudget",
        "RenderMaxTextureResolution",
        "RenderTextureVRAMDivisor",
        "RenderResolutionMultiplier",
        "RenderCompressTextures",
        "RenderAnisotropic",
        "RenderExposure",
        "RenderSkyAmbientScale",
        "RenderObjectBump",
        "RenderTransparentWater",
        "RenderUseAdvancedAtmospherics",
        "RenderHiDPI",
        "RenderShaderLightingMaxLevel",
        "RenderDownScaleMethod",
        "RenderLocalLightCount",
        "RenderDisableVintageMode",
        "RenderEnableEmissiveBuffer",
        "RenderLitParticles",
        "RenderSoftParticles",
        "RenderSmoothLodTransitions",
        "RenderColorLutName",
        "RenderColorLutStrength",
        "RenderColorGradeTemperature",
        "RenderColorGradeTint",
        "RenderColorGradeContrast",
        "RenderColorGradeSaturation",
        "RenderColorGradeVibrance",
        "RenderHairAnisotropicSpecular",
        "RenderHairAnisoIntensity",
        "RenderGlassRefraction",
        "RenderFurFluffEnhancement",
        "RenderFurFluffIntensity",
        "RenderFurShellUpsample",
        "RenderBalanceInSnapshot",
        "RenderCameraJitter",
        "RenderCPUBasis",
        "RenderClass1MemoryBandwidth",
        "RenderDesaturateIrradiance",
        "RenderDebugNormalScale",
        "RenderDebugSH",
        "RenderDebugTextureBind",
        "RenderFlexTimeFactor",
        "RenderFogRatio",
        "RenderHighMemMinDiscardDecrement",
        "RenderLowMemMinDiscardIncrement",
        "RenderMaxTextureIndex",
        "RenderReservedTextureIndices",
        "RenderOcclusionTimeout",
        "RenderSculptSAThreshold",
        "RenderSpotLightsInNondeferred",
        "RenderTerrainDetail",
        "RenderTerrainLODFactor",
        "RenderTerrainScale",
        "RenderTreeLODFactor",
        "RenderVolumeSAFrameMax",
        "RenderVolumeSAProtection",
        "RenderVolumeSAThreshold",
        "RenderAnimateRes",
        "RenderAutoMaskAlphaDeferred",
        "RenderAutoMaskAlphaNonDeferred",
        "WindowWidth",
        "WindowHeight",
        "MinWindowWidth",
        "MinWindowHeight",
        "WindowMaximized",
        "WindowX",
        "WindowY"
    };
    for (std::string_view exact : kBlockedGraphicsExact)
    {
        if (key == exact)
        {
            return SettingFilterReason::BlockedRendererOrGraphics;
        }
    }

    return SettingFilterReason::Allowed;
}

inline bool isFirestormSettingAllowed(
    std::string_view key,
    bool isPerAccount,
    bool allowCredentialKeys = false)
{
    return classifyFirestormSetting(key, isPerAccount, allowCredentialKeys) == SettingFilterReason::Allowed;
}

// ---------------------------------------------------------------------------
// AO set folder name helpers (e.g. "My Set:SO:SM:**")
// ---------------------------------------------------------------------------

inline std::string extractAOSetBaseName(std::string_view rawFolderName)
{
    const size_t colonPos = rawFolderName.find(':');
    if (colonPos == std::string_view::npos)
    {
        return std::string(rawFolderName);
    }
    return std::string(rawFolderName.substr(0, colonPos));
}

inline bool hasAOSetDefaultMarker(std::string_view rawFolderName)
{
    size_t pos = rawFolderName.find(':');
    while (pos != std::string_view::npos)
    {
        const size_t next = rawFolderName.find(':', pos + 1);
        const std::string_view token = (next == std::string_view::npos)
            ? rawFolderName.substr(pos + 1)
            : rawFolderName.substr(pos + 1, next - pos - 1);
        if (token == "**")
        {
            return true;
        }
        pos = next;
    }
    return false;
}

inline std::string formatImportedAOSetFolderName(std::string_view rawFolderName, bool allowDefaultMarker)
{
    if (allowDefaultMarker || !hasAOSetDefaultMarker(rawFolderName))
    {
        return std::string(rawFolderName);
    }

    std::string result = extractAOSetBaseName(rawFolderName);
    size_t pos = rawFolderName.find(':');
    while (pos != std::string_view::npos)
    {
        const size_t next = rawFolderName.find(':', pos + 1);
        const std::string_view token = (next == std::string_view::npos)
            ? rawFolderName.substr(pos + 1)
            : rawFolderName.substr(pos + 1, next - pos - 1);
        if (!token.empty() && token != "**")
        {
            result.push_back(':');
            result.append(token);
        }
        pos = next;
    }
    return result;
}

// ---------------------------------------------------------------------------
// Safe file-copy & pre-import backup helpers (strictly read-only on source)
// ---------------------------------------------------------------------------

inline std::filesystem::path createTimestampedPreImportBackupDir(
    const std::filesystem::path& userSettingsDir,
    std::string* errorOut = nullptr)
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y%m%d_%H%M%S");
    const std::string baseName = oss.str();

    const std::filesystem::path backupRoot = userSettingsDir / "pre_import_backups";
    std::error_code ec;
    std::filesystem::create_directories(backupRoot, ec);
    if (ec)
    {
        if (errorOut)
        {
            *errorOut = "Could not create backup root directory: " + ec.message();
        }
        return {};
    }

    for (unsigned suffix = 0u; suffix < 100u; ++suffix)
    {
        const std::string dirName = (suffix == 0u) ? baseName : (baseName + "_" + std::to_string(suffix));
        const std::filesystem::path candidate = backupRoot / utf8ToFsPath(dirName);
        if (!std::filesystem::exists(candidate, ec) && !ec)
        {
            std::filesystem::create_directories(candidate, ec);
            if (!ec)
            {
                return candidate;
            }
            if (errorOut)
            {
                *errorOut = "Could not create timestamped backup directory: " + ec.message();
            }
            return {};
        }
    }

    if (errorOut)
    {
        *errorOut = "Could not allocate unique timestamped backup directory";
    }
    return {};
}

inline bool backupExistingFileIntoDir(
    const std::filesystem::path& existingFile,
    const std::filesystem::path& backupDestFile,
    std::string* errorOut = nullptr)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(existingFile, ec) || ec)
    {
        return true; // Nothing currently exists to overwrite
    }
    const auto parent = backupDestFile.parent_path();
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, ec);
        if (ec)
        {
            if (errorOut)
            {
                *errorOut = ec.message();
            }
            return false;
        }
    }
    const bool ok = std::filesystem::copy_file(
        existingFile, backupDestFile, std::filesystem::copy_options::overwrite_existing, ec);
    if (!ok || ec)
    {
        if (errorOut)
        {
            *errorOut = ec ? ec.message() : "Failed to back up existing file";
        }
        return false;
    }
    return true;
}

inline bool backupExistingFlatDirIntoDir(
    const std::filesystem::path& existingDir,
    const std::filesystem::path& backupDestDir,
    std::string* errorOut = nullptr)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(existingDir, ec) || ec)
    {
        return true; // Nothing currently exists to overwrite
    }
    for (const auto& entry : std::filesystem::directory_iterator(existingDir, ec))
    {
        if (ec)
        {
            if (errorOut)
            {
                *errorOut = ec.message();
            }
            return false;
        }
        if (entry.is_regular_file(ec) && !ec)
        {
            if (!backupExistingFileIntoDir(entry.path(), backupDestDir / entry.path().filename(), errorOut))
            {
                return false;
            }
        }
    }
    return true;
}

inline bool createPreImportBackup(const std::filesystem::path& targetFile, std::string* errorOut = nullptr)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(targetFile, ec) || ec)
    {
        return true; // Nothing to back up
    }
    std::filesystem::path backupPath = targetFile;
    backupPath += ".pre_import.bak";
    const bool ok = std::filesystem::copy_file(
        targetFile, backupPath, std::filesystem::copy_options::overwrite_existing, ec);
    if (!ok || ec)
    {
        if (errorOut)
        {
            *errorOut = ec ? ec.message() : "Failed to create pre-import backup";
        }
        return false;
    }
    return true;
}

inline bool copyFileReadOnlyFromSource(
    const std::filesystem::path& srcFile,
    const std::filesystem::path& dstFile,
    std::string* errorOut = nullptr)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(srcFile, ec) || ec)
    {
        return false; // Optional file absent in Firestorm source
    }
    if (isSameOrSubpath(srcFile, dstFile) && isSameOrSubpath(dstFile, srcFile))
    {
        if (errorOut)
        {
            *errorOut = "Source and destination refer to the same file";
        }
        return false;
    }
    const auto parent = dstFile.parent_path();
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, ec);
        if (ec)
        {
            if (errorOut)
            {
                *errorOut = ec.message();
            }
            return false;
        }
    }
    const bool ok = std::filesystem::copy_file(
        srcFile, dstFile, std::filesystem::copy_options::overwrite_existing, ec);
    if (!ok || ec)
    {
        if (errorOut)
        {
            *errorOut = ec ? ec.message() : "Failed to copy file";
        }
        return false;
    }
    return true;
}

inline size_t copyDirectoryFilesFlat(
    const std::filesystem::path& srcDir,
    const std::filesystem::path& dstDir)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(srcDir, ec) || ec)
    {
        return 0;
    }
    std::filesystem::create_directories(dstDir, ec);
    if (ec)
    {
        return 0;
    }

    size_t copied = 0;
    for (const auto& entry : std::filesystem::directory_iterator(srcDir, ec))
    {
        if (ec)
        {
            break;
        }
        if (entry.is_regular_file(ec) && !ec)
        {
            if (copyFileReadOnlyFromSource(entry.path(), dstDir / entry.path().filename()))
            {
                ++copied;
            }
        }
    }
    return copied;
}

inline constexpr std::string_view kCreatedFilesManifestName = "created_files.txt";

inline bool isSafeRelativeManifestPath(const std::filesystem::path& rel)
{
    if (rel.empty() || rel.is_absolute() || rel.has_root_name() || rel.has_root_directory())
    {
        return false;
    }
    size_t parts = 0;
    for (const auto& part : rel)
    {
        const std::string p = fsPathToUtf8(part);
        if (p.empty() || p == "." || p == "..")
        {
            return false;
        }
        ++parts;
    }
    return parts > 0;
}

inline std::string normalizeManifestPathSlashes(std::string path)
{
    std::replace(path.begin(), path.end(), '\\', '/');
    return path;
}

inline bool copyFileReadOnlyFromSourceTrackingCreated(
    const std::filesystem::path& srcFile,
    const std::filesystem::path& dstFile,
    std::string_view manifestEntry,
    std::vector<std::string>& createdEntriesOut,
    std::string* errorOut = nullptr)
{
    std::error_code preEc;
    const bool existedBefore = std::filesystem::exists(dstFile, preEc) && !preEc;
    if (!copyFileReadOnlyFromSource(srcFile, dstFile, errorOut))
    {
        return false;
    }
    if (!existedBefore && !manifestEntry.empty())
    {
        createdEntriesOut.push_back(normalizeManifestPathSlashes(std::string(manifestEntry)));
    }
    return true;
}

inline size_t copyDirectoryFilesFlatTrackingCreated(
    const std::filesystem::path& srcDir,
    const std::filesystem::path& dstDir,
    std::string_view manifestPrefix,
    std::vector<std::string>& createdEntriesOut)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(srcDir, ec) || ec)
    {
        return 0;
    }
    std::filesystem::create_directories(dstDir, ec);
    if (ec)
    {
        return 0;
    }

    size_t copied = 0;
    for (const auto& entry : std::filesystem::directory_iterator(srcDir, ec))
    {
        if (ec)
        {
            break;
        }
        if (entry.is_regular_file(ec) && !ec)
        {
            const std::string fname = fsPathToUtf8(entry.path().filename());
            const std::string mEntry = manifestPrefix.empty()
                ? std::string{}
                : (std::string(manifestPrefix) + "/" + fname);
            if (copyFileReadOnlyFromSourceTrackingCreated(
                    entry.path(),
                    dstDir / entry.path().filename(),
                    mEntry,
                    createdEntriesOut))
            {
                ++copied;
            }
        }
    }
    return copied;
}

inline bool recordCreatedFilesManifest(
    const std::filesystem::path& backupDir,
    const std::vector<std::string>& createdEntries,
    std::string* errorOut = nullptr)
{
    if (backupDir.empty() || createdEntries.empty())
    {
        return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(backupDir, ec);
    if (ec)
    {
        if (errorOut)
        {
            *errorOut = ec.message();
        }
        return false;
    }

    const std::filesystem::path manifestPath = backupDir / utf8ToFsPath(kCreatedFilesManifestName);
    std::ofstream out(manifestPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        if (errorOut)
        {
            *errorOut = "Could not write created-files manifest: " + fsPathToUtf8(manifestPath);
        }
        return false;
    }

    std::unordered_set<std::string> seen;
    for (const std::string& raw : createdEntries)
    {
        const std::string norm = normalizeManifestPathSlashes(raw);
        if (!norm.empty() && seen.insert(norm).second)
        {
            out.write(norm.data(), static_cast<std::streamsize>(norm.size()));
            out.put('\n');
        }
    }
    out.flush();
    if (!out.good())
    {
        if (errorOut)
        {
            *errorOut = "Failed flushing created-files manifest: " + fsPathToUtf8(manifestPath);
        }
        return false;
    }
    return true;
}

inline bool removeCreatedFilesFromManifest(
    const std::filesystem::path& backupDir,
    const std::filesystem::path& wfUserSettingsDir,
    const std::filesystem::path& wfAppDir,
    size_t& filesRemovedOut,
    std::string* errorOut = nullptr)
{
    const std::filesystem::path manifestPath = backupDir / utf8ToFsPath(kCreatedFilesManifestName);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(manifestPath, ec) || ec)
    {
        return true; // Optional manifest absent (legacy backup)
    }

    std::ifstream in(manifestPath, std::ios::binary);
    if (!in.is_open())
    {
        if (errorOut)
        {
            *errorOut = "Could not open created-files manifest: " + fsPathToUtf8(manifestPath);
        }
        return false;
    }

    std::string line;
    while (std::getline(in, line))
    {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
        {
            line.pop_back();
        }
        if (line.empty())
        {
            continue;
        }
        std::filesystem::path baseRoot;
        std::filesystem::path relPath;
        if (startsWith(line, "global/"))
        {
            baseRoot = wfUserSettingsDir;
            relPath = utf8ToFsPath(line.substr(7));
        }
        else if (startsWith(line, "account/"))
        {
            const std::string rest = line.substr(8);
            const size_t slash = rest.find('/');
            if (slash == std::string::npos || slash == 0 || slash + 1 >= rest.size())
            {
                continue;
            }
            const std::filesystem::path acctDir = utf8ToFsPath(rest.substr(0, slash));
            const std::filesystem::path acctRel = utf8ToFsPath(rest.substr(slash + 1));
            if (!isSafeRelativeManifestPath(acctDir) || !isSafeRelativeManifestPath(acctRel))
            {
                continue;
            }
            baseRoot = wfAppDir / acctDir;
            relPath = acctRel;
        }
        else
        {
            continue;
        }

        if (baseRoot.empty() || !isSafeRelativeManifestPath(relPath))
        {
            continue;
        }
        const std::filesystem::path target = baseRoot / relPath;
        if (!isSameOrSubpath(target, baseRoot))
        {
            continue;
        }
        std::error_code rmEc;
        if (std::filesystem::is_regular_file(target, rmEc) && !rmEc)
        {
            if (!std::filesystem::remove(target, rmEc) || rmEc)
            {
                if (errorOut)
                {
                    *errorOut = rmEc ? rmEc.message() : ("Failed to remove created file: " + fsPathToUtf8(target));
                }
                return false;
            }
            ++filesRemovedOut;
        }
    }
    return true;
}

inline bool isTimestampedBackupFolderName(std::string_view name)
{
    if (name.size() < 15 || name[8] != '_')
    {
        return false;
    }
    for (size_t i = 0; i < 15; ++i)
    {
        if (i == 8)
        {
            continue;
        }
        if (!std::isdigit(static_cast<unsigned char>(name[i])))
        {
            return false;
        }
    }
    if (name.size() == 15)
    {
        return true;
    }
    // Also allow optional "_<digits>" disambiguation suffix from same-second backups
    if (name[15] != '_' || name.size() == 16)
    {
        return false;
    }
    for (size_t i = 16; i < name.size(); ++i)
    {
        if (!std::isdigit(static_cast<unsigned char>(name[i])))
        {
            return false;
        }
    }
    return true;
}

inline std::filesystem::path findLatestPreImportBackupDir(const std::filesystem::path& userSettingsDir)
{
    if (userSettingsDir.empty())
    {
        return {};
    }
    const std::filesystem::path backupsRoot = userSettingsDir / "pre_import_backups";
    std::error_code rootEc;
    if (!std::filesystem::is_directory(backupsRoot, rootEc) || rootEc)
    {
        return {};
    }

    std::string bestName;
    std::filesystem::path bestPath;
    std::error_code iterEc;
    for (const auto& entry : std::filesystem::directory_iterator(backupsRoot, iterEc))
    {
        if (iterEc)
        {
            break;
        }
        std::error_code itemEc;
        if (!entry.is_directory(itemEc) || itemEc)
        {
            continue;
        }
        const std::string name = fsPathToUtf8(entry.path().filename());
        if (!isTimestampedBackupFolderName(name))
        {
            continue;
        }
        std::error_code globalEc;
        std::error_code accountEc;
        std::error_code manifestEc;
        const bool hasGlobal = std::filesystem::is_directory(entry.path() / "global", globalEc) && !globalEc;
        const bool hasAccount = std::filesystem::is_directory(entry.path() / "account", accountEc) && !accountEc;
        const bool hasManifest =
            std::filesystem::is_regular_file(entry.path() / utf8ToFsPath(kCreatedFilesManifestName), manifestEc) &&
            !manifestEc;
        if (!hasGlobal && !hasAccount && !hasManifest)
        {
            continue;
        }
        if (bestName.empty() || name > bestName)
        {
            bestName = name;
            bestPath = entry.path();
        }
    }
    return bestPath;
}

inline bool restoreDirectoryTree(
    const std::filesystem::path& srcDir,
    const std::filesystem::path& dstDir,
    size_t& filesRestoredOut,
    std::string* errorOut = nullptr)
{
    std::error_code rootEc;
    if (!std::filesystem::is_directory(srcDir, rootEc) || rootEc)
    {
        return true; // Optional backup subtree absent
    }
    std::filesystem::create_directories(dstDir, rootEc);
    if (rootEc)
    {
        if (errorOut)
        {
            *errorOut = rootEc.message();
        }
        return false;
    }

    std::error_code iterEc;
    for (std::filesystem::recursive_directory_iterator it(srcDir, iterEc), end; it != end && !iterEc; it.increment(iterEc))
    {
        const auto& entry = *it;
        std::error_code itemEc;
        if (!entry.is_regular_file(itemEc) || itemEc)
        {
            continue;
        }
        const auto rel = std::filesystem::relative(entry.path(), srcDir, itemEc);
        if (itemEc || rel.empty())
        {
            if (errorOut)
            {
                *errorOut = itemEc ? itemEc.message() : "Failed to compute relative backup path";
            }
            return false;
        }
        const auto targetPath = dstDir / rel;
        const auto parent = targetPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent, itemEc);
            if (itemEc)
            {
                if (errorOut)
                {
                    *errorOut = itemEc.message();
                }
                return false;
            }
        }
        const bool ok = std::filesystem::copy_file(
            entry.path(), targetPath, std::filesystem::copy_options::overwrite_existing, itemEc);
        if (!ok || itemEc)
        {
            if (errorOut)
            {
                *errorOut = itemEc ? itemEc.message() : ("Failed to restore file: " + fsPathToUtf8(targetPath));
            }
            return false;
        }
        ++filesRestoredOut;
    }
    if (iterEc)
    {
        if (errorOut)
        {
            *errorOut = iterEc.message();
        }
        return false;
    }
    return true;
}

} // namespace wildfire_firestorm_import

#endif // WILDFIRE_FIRESTORM_SETTINGS_FILTER_H
