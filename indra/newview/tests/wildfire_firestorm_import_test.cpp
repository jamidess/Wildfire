// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone C++17 unit tests for Wildfire's Firestorm Import logic:
// source detection, TPV profile isolation guard, settings blocklist/allowlist,
// AO folder flag parsing, pre-import backups, and read-only file copying.

#include "wildfire_firestorm_settings_filter.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>

namespace
{

using namespace wildfire_firestorm_import;

int gChecks = 0;
int gFailures = 0;

void checkImpl(bool cond, const char* expr, int line)
{
    ++gChecks;
    if (!cond)
    {
        std::cerr << "[FAIL] line " << line << ": " << expr << "\n";
        ++gFailures;
    }
}

#define CHECK(expr) checkImpl(static_cast<bool>(expr), #expr, __LINE__)

void writeTextFile(const std::filesystem::path& path, const std::string& content)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

std::string readTextFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void testSettingsFilterPolicy()
{
    // Safe user-facing settings MUST be allowed
    CHECK(isFirestormSettingAllowed("UseAO", true));
    CHECK(isFirestormSettingAllowed("FSCurrentAOState", true));
    CHECK(isFirestormSettingAllowed("FSFavoriteGroups", true));
    CHECK(isFirestormSettingAllowed("FSInventoryCustomTabs", true));
    CHECK(isFirestormSettingAllowed("ShowNavbarFavoritesPanel", false));
    CHECK(isFirestormSettingAllowed("ShowFavoritesOnLogin", true));
    CHECK(isFirestormSettingAllowed("InventoryShowFavoritesTab", false));
    CHECK(isFirestormSettingAllowed("FSWearableFavoritesSortOrder", false));
    CHECK(isFirestormSettingAllowed("SkinCurrent", false));
    CHECK(isFirestormSettingAllowed("RenderFarClip", false));
    CHECK(isFirestormSettingAllowed("RenderName", false));
    CHECK(isFirestormSettingAllowed("RenderNameShowSelf", false));
    CHECK(isFirestormSettingAllowed("RenderHideGroupTitle", false));
    CHECK(isFirestormSettingAllowed("RenderAvatarMaxComplexity", false));
    CHECK(isFirestormSettingAllowed("RenderMaxPartCount", false));
    CHECK(isFirestormSettingAllowed("RenderHUDInSnapshot", false));

    // Button organization, chat colors, notifications, and LookAt settings MUST be allowed
    CHECK(isFirestormSettingAllowed("LockToolbars", false));
    CHECK(isFirestormSettingAllowed("SkinCurrentTheme", false));
    CHECK(isFirestormSettingAllowed("FSColorIMsDistinctly", false));
    CHECK(isFirestormSettingAllowed("FSColorUsername", false));
    CHECK(isFirestormSettingAllowed("FSContactSetsColorizeChat", false));
    CHECK(isFirestormSettingAllowed("NotificationNearbyChatOptions", false));
    CHECK(isFirestormSettingAllowed("NotificationFriendIMOptions", false));
    CHECK(isFirestormSettingAllowed("FSLegacyNotificationWell", false));
    CHECK(isFirestormSettingAllowed("FSKeywordOn", true));
    CHECK(isFirestormSettingAllowed("FSKeywords", true));
    CHECK(isFirestormSettingAllowed("FSKeywordColor", true));
    CHECK(isFirestormSettingAllowed("DebugLookAt", true));
    CHECK(isFirestormSettingAllowed("DebugLookAtHideOwn", true));
    CHECK(isFirestormSettingAllowed("DebugLookAtShowNames", false));
    CHECK(isFirestormSettingAllowed("ExodusLookAtLines", false));
    CHECK(isFirestormSettingAllowed("PrivateLookAtTarget", false));
    CHECK(isFirestormSettingAllowed("PrivateLocalLookAtTarget", false));
    CHECK(isFirestormSettingAllowed("PrivatePointAtTarget", false));
    CHECK(isFirestormSettingAllowed("FSLookAtTargetLimitDistance", false));
    CHECK(isFirestormSettingAllowed("FSLookAtTargetMaxDistance", false));
    CHECK(isFirestormSettingAllowed("ShowCrosshairs", false));

    // Paths & isolation keys MUST be blocked
    CHECK(classifyFirestormSetting("CacheLocation", false) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("NewCacheLocation", false) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("CacheLocationTopFolder", false) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("FSSoundCacheLocation", false) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("SettingsBackupPath", false) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("InstantMessageLogPath", true) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("VivoxLogDirectory", false) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("FSFilePickerOpenDirectory", false) == SettingFilterReason::BlockedPathOrIsolation);
    CHECK(classifyFirestormSetting("PerAccountSettingsFile", false) == SettingFilterReason::BlockedPathOrIsolation);

    // Wildfire-specific D3D12 / DLSS / FSR / DXR / Weather / Water keys MUST be blocked
    CHECK(classifyFirestormSetting("RenderD3D12AsyncCompute", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderDLSSMode", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderDLSSFrameGen", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderFSR3Mode", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderDXRPathTracingQuality", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderRTXDirectIllumination", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderShaderCacheEnabled", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("WildfireWeatherMode", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("WildfireWeatherPreset", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("WildfireEnhancedEepStrength", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("WildfireWaterGeoWaveScale", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("FiredodoAvatarFullRateSkinning", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderUseGTAO", false) == SettingFilterReason::BlockedWildfireSpecific);
    CHECK(classifyFirestormSetting("RenderVolumetricFog", false) == SettingFilterReason::BlockedWildfireSpecific);

    // OpenGL / legacy graphics & display keys MUST be blocked
    CHECK(classifyFirestormSetting("RenderDeferred", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderFSAASamples", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderQualityPerformance", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderShadowDetail", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderReflectionsEnabled", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderReflectionProbeLevel", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderMaxOpenGLVersion", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderVBOEnable", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("RenderGLMultiThreadedTextures", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("FullScreen", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("WindowWidth", false) == SettingFilterReason::BlockedRendererOrGraphics);
    CHECK(classifyFirestormSetting("WindowHeight", false) == SettingFilterReason::BlockedRendererOrGraphics);

    // Session / updater / crash keys MUST be blocked
    CHECK(classifyFirestormSetting("UpdaterServiceSetting", false) == SettingFilterReason::BlockedSessionOrUpdater);
    CHECK(classifyFirestormSetting("CrashHostUrl", false) == SettingFilterReason::BlockedSessionOrUpdater);
    CHECK(classifyFirestormSetting("PurgeDiskCacheOnStartup", false) == SettingFilterReason::BlockedSessionOrUpdater);
    CHECK(classifyFirestormSetting("FSFirstRunAfterSettingsRestore", false) == SettingFilterReason::BlockedSessionOrUpdater);
    CHECK(classifyFirestormSetting("ResetToolbarSettings", false) == SettingFilterReason::BlockedSessionOrUpdater);
    CHECK(classifyFirestormSetting("", false) == SettingFilterReason::BlockedSessionOrUpdater);
}

void testRepositorySettingsXmlAudit()
{
    const std::filesystem::path settingsPath("indra/newview/app_settings/settings.xml");
    if (!std::filesystem::is_regular_file(settingsPath))
    {
        return;
    }

    const std::string content = readTextFile(settingsPath);
    CHECK(!content.empty());

    // Ensure every Wildfire*, Firedodo*, RenderD3D12*, RenderDLSS*, RenderFSR3*,
    // RenderDXR*, RenderRTX* key present in the real settings.xml is blocked.
    const std::regex keyRe(R"(<key>((?:Wildfire|Firedodo|RenderD3D12|RenderDLSS|RenderFSR3|RenderDXR|RenderRTX)[A-Za-z0-9_]*)</key>)");
    size_t auditedCount = 0;
    for (std::sregex_iterator it(content.begin(), content.end(), keyRe), end; it != end; ++it)
    {
        const std::string key = (*it)[1].str();
        ++auditedCount;
        CHECK(!isFirestormSettingAllowed(key, false));
    }
    CHECK(auditedCount >= 30u);
}

void testAOSetFolderNameHelpers()
{
    CHECK(extractAOSetBaseName("Main AO:SO:SM:**") == "Main AO");
    CHECK(extractAOSetBaseName("Dance:DM") == "Dance");
    CHECK(extractAOSetBaseName("SimpleSet") == "SimpleSet");
    CHECK(extractAOSetBaseName("") == "");

    CHECK(hasAOSetDefaultMarker("Main AO:SO:SM:**"));
    CHECK(hasAOSetDefaultMarker("Main AO:**"));
    CHECK(!hasAOSetDefaultMarker("Main AO:SO:SM"));
    CHECK(!hasAOSetDefaultMarker("Main AO"));

    CHECK(formatImportedAOSetFolderName("Main AO:SO:SM:**", true) == "Main AO:SO:SM:**");
    CHECK(formatImportedAOSetFolderName("Main AO:SO:SM:**", false) == "Main AO:SO:SM");
    CHECK(formatImportedAOSetFolderName("Set:SO:XX:**:DM", false) == "Set:SO:XX:DM");
    CHECK(formatImportedAOSetFolderName("Dance:DM", false) == "Dance:DM");
    CHECK(formatImportedAOSetFolderName("SimpleSet", false) == "SimpleSet");
}

void testSourceDetectionAndReadOnlyCopy()
{
    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / utf8ToFsPath("wildfire_fs_import_test_\xC3\x85sa");

    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot, ec);
    CHECK(!ec);

    const std::filesystem::path roamingDir = tempRoot / "Roaming";
    const std::filesystem::path wfAppDir = roamingDir / "Wildfire_x64";
    const std::filesystem::path fsAppDir = roamingDir / "Firestorm_x64";
    const std::filesystem::path fsBackupDir = tempRoot / "MyFSBackup";
    const std::filesystem::path emptyDir = tempRoot / "Empty";

    std::filesystem::create_directories(wfAppDir / "user_settings", ec);
    std::filesystem::create_directories(emptyDir, ec);

    // Populate fake Firestorm AppData profile
    const std::string fsGlobalXml = "<llsd><map><key>SkinCurrent</key><map><key>Value</key><string>starlight</string></map></map></llsd>";
    writeTextFile(fsAppDir / "user_settings" / "settings.xml", fsGlobalXml);
    writeTextFile(fsAppDir / "user_settings" / "stored_favorites.xml", "<favs/>");
    writeTextFile(fsAppDir / "user_settings" / "beams" / "CustomBeam.xml", "<beam/>");
    writeTextFile(fsAppDir / "jane_doe" / "settings_per_account.xml", "<llsd><map/></llsd>");
    writeTextFile(fsAppDir / "jane_doe" / "toolbars.xml", "<toolbars/>");

    // Populate fake Firestorm Backup directory
    writeTextFile(fsBackupDir / "settings.xml", fsGlobalXml);
    writeTextFile(fsBackupDir / "jane_doe" / "settings_per_account.xml", "<llsd><map/></llsd>");

    // Populate fake Wildfire profile (must be rejected as source!)
    writeTextFile(wfAppDir / "user_settings" / "settings.xml", "<wf_original/>");

    // 1. Auto-detection finds Firestorm_x64
    const auto detected = detectDefaultFirestormSources(roamingDir, wfAppDir);
    CHECK(detected.size() == 1u);
    if (!detected.empty())
    {
        CHECK(detected[0].layout == FirestormSourceLayout::AppDataProfile);
        CHECK(detected[0].hasGlobalSettings);
        CHECK(detected[0].hasPerAccountDir("jane_doe"));
        CHECK(!detected[0].hasPerAccountDir("other_avatar"));
    }

    // 2. Backup layout detected cleanly
    const auto backupInfo = inspectFirestormSource(fsBackupDir, wfAppDir);
    CHECK(backupInfo.isValid());
    CHECK(backupInfo.layout == FirestormSourceLayout::BackupDirectory);
    CHECK(backupInfo.hasGlobalSettings);
    CHECK(backupInfo.hasPerAccountDir("jane_doe"));

    // 3. Isolation guard rejects Wildfire profile and subpaths
    CHECK(isWildfireProfilePath(wfAppDir, wfAppDir));
    CHECK(isWildfireProfilePath(wfAppDir / "user_settings", wfAppDir));
    CHECK(isWildfireProfilePath(roamingDir / "wildfire_x64", wfAppDir));
    CHECK(isWildfireProfilePath(roamingDir / "WildfireOS_x64", wfAppDir));
    CHECK(!inspectFirestormSource(wfAppDir, wfAppDir).isValid());
    CHECK(!inspectFirestormSource(wfAppDir / "user_settings", wfAppDir).isValid());
    CHECK(!inspectFirestormSource(emptyDir, wfAppDir).isValid());

    // 4. Pre-import backup & read-only copy preserve source byte-for-byte
    const auto wfSettings = wfAppDir / "user_settings" / "settings.xml";
    CHECK(createPreImportBackup(wfSettings));
    CHECK(readTextFile(wfAppDir / "user_settings" / "settings.xml.pre_import.bak") == "<wf_original/>");

    CHECK(copyFileReadOnlyFromSource(
        fsAppDir / "user_settings" / "stored_favorites.xml",
        wfAppDir / "user_settings" / "stored_favorites.xml"));
    CHECK(readTextFile(wfAppDir / "user_settings" / "stored_favorites.xml") == "<favs/>");
    CHECK(readTextFile(fsAppDir / "user_settings" / "stored_favorites.xml") == "<favs/>");

    // Absent optional file returns false cleanly without error
    std::string absentErr;
    CHECK(!copyFileReadOnlyFromSource(
        fsAppDir / "user_settings" / "does_not_exist.xml",
        wfAppDir / "user_settings" / "does_not_exist.xml",
        &absentErr));
    CHECK(absentErr.empty());

    // Flat directory copy
    const size_t beamCount = copyDirectoryFilesFlat(
        fsAppDir / "user_settings" / "beams",
        wfAppDir / "user_settings" / "beams");
    CHECK(beamCount == 1u);
    CHECK(readTextFile(wfAppDir / "user_settings" / "beams" / "CustomBeam.xml") == "<beam/>");

    // Source files completely untouched
    CHECK(readTextFile(fsAppDir / "user_settings" / "settings.xml") == fsGlobalXml);

    std::filesystem::remove_all(tempRoot, ec);
}

} // namespace

int main()
{
    testSettingsFilterPolicy();
    testRepositorySettingsXmlAudit();
    testAOSetFolderNameHelpers();
    testSourceDetectionAndReadOnlyCopy();

    std::cout << "wildfire_firestorm_import_test: " << gChecks << " checks, "
              << gFailures << " failure(s).\n";
    return gFailures == 0 ? 0 : 1;
}
