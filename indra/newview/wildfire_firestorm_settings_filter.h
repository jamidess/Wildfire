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
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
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
    BlockedSessionOrUpdater
};

inline SettingFilterReason classifyFirestormSetting(std::string_view key, bool /*isPerAccount*/)
{
    if (key.empty())
    {
        return SettingFilterReason::BlockedSessionOrUpdater;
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

inline bool isFirestormSettingAllowed(std::string_view key, bool isPerAccount)
{
    return classifyFirestormSetting(key, isPerAccount) == SettingFilterReason::Allowed;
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

} // namespace wildfire_firestorm_import

#endif // WILDFIRE_FIRESTORM_SETTINGS_FILTER_H
