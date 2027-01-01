#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
"""
Wildfire TPV Isolation & Rebranding Regression Test.

Verifies Linden Lab Third-Party Viewer Policy (TPVP) isolation guarantees so Wildfire
never modifies, overwrites, blocks, or shares profile, cache, registry, mutex, binary,
LSL Bridge, or external server traffic with Firestorm or Second Life Viewer.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
INDRA = REPO_ROOT / "indra"
NEWVIEW = INDRA / "newview"


def read_text_lf(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")


class TestWildfireTpvIsolation(unittest.TestCase):
    def test_01_profile_cache_mutex_and_log_isolation(self) -> None:
        constants = read_text_lf(INDRA / "llcommon" / "indra_constants.h")
        self.assertIn('const std::string APP_NAME = "Wildfire";', constants)
        self.assertNotIn('const std::string APP_NAME = "Firestorm";', constants)

        win32 = read_text_lf(NEWVIEW / "llappviewerwin32.cpp")
        self.assertIn('L"WildfireAppMutex"', win32)
        self.assertNotIn('L"SecondLifeAppMutex"', win32)
        self.assertIn('APP_NAME + ".log"', win32)
        self.assertIn('APP_NAME + ".dmp"', win32)
        self.assertNotIn('"Firestorm.log"', win32)
        self.assertNotIn('"Firestorm.dmp"', win32)

        app = read_text_lf(NEWVIEW / "llappviewer.cpp")
        self.assertIn('WATCHDOG_MARKER_FILE_NAME(SAFE_FILE_NAME_PREFIX + ".watchdog_marker")', app)
        self.assertNotIn('WATCHDOG_MARKER_FILE_NAME("SecondLife.watchdog_marker")', app)
        self.assertNotIn("firestormviewer.org/support", app)
        self.assertNotIn("firestormviewer.org/choose-your-platform", app)

    def test_02_binary_target_channel_rc_and_ui_identity(self) -> None:
        bv = read_text_lf(INDRA / "cmake" / "BuildVersion.cmake")
        self.assertIn('set(VIEWER_CHANNEL "Wildfire Beta" CACHE STRING "Viewer Channel Name")', bv)
        self.assertIn('VIEWER_CHANNEL MATCHES "^Wildfire( [A-Za-z0-9_-]+)*$"', bv)

        llman = read_text_lf(INDRA / "lib" / "python" / "indra" / "util" / "llmanifest.py")
        self.assertIn("CHANNEL_VENDOR_BASE = 'Wildfire'", llman)

        root_cm = read_text_lf(INDRA / "CMakeLists.txt")
        self.assertIn("add_dependencies(viewer ${VIEWER_BINARY_NAME})", root_cm)
        self.assertNotIn("add_dependencies(viewer firestorm-bin)", root_cm)

        nv_cm = read_text_lf(NEWVIEW / "CMakeLists.txt")
        self.assertIn('set(VIEWER_BINARY_NAME "wildfire-bin" CACHE STRING', nv_cm)
        self.assertIn('set(MACOSX_BUNDLE_GUI_IDENTIFIER "org.wildfire.viewer")', nv_cm)
        self.assertIn('set(MACOSX_BUNDLE_BUNDLE_NAME "Wildfire")', nv_cm)

        vman = read_text_lf(NEWVIEW / "viewer_manifest.py")
        self.assertIn("src='%s/wildfire-bin.exe' % self.args['configuration'], dst=self.final_exe()", vman)
        self.assertIn("wildfire-bin\\..*", vman)
        self.assertNotIn("www.firestormviewer.org", vman)

        fsman = read_text_lf(NEWVIEW / "fs_viewer_manifest.py")
        self.assertIn('return self.channel().removeprefix("Wildfire").strip()', fsman)
        self.assertIn('pdbName = "wildfire-bin.pdb"', fsman)
        self.assertIn('"wildfire-bin.exe"', fsman)

        rc = read_text_lf(NEWVIEW / "res" / "viewerRes.rc")
        self.assertIn('"Loading Wildfire ..."', rc)
        self.assertIn('VALUE "ProductName", "Wildfire"', rc)
        self.assertIn('VALUE "OriginalFilename", "wildfire-bin.exe"', rc)

        strings = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "strings.xml")
        self.assertIn('<string name="APP_NAME">Wildfire</string>', strings)
        self.assertIn('<string name="CAPITALIZED_APP_NAME">WILDFIRE</string>', strings)
        self.assertIn('<string name="APP_NAME_ABBR">WF</string>', strings)
        self.assertIn('<string name="InvFolder #Wildfire">#Wildfire</string>', strings)

        about = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "floater_about.xml")
        self.assertIn("Wildfire is an independent native Direct3D 12 viewer", about)
        self.assertNotIn("Firedodo", about)

        prefs = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "panel_preferences_graphics1.xml")
        self.assertIn('label="Enhanced Graphics"', prefs)
        self.assertIn('label="Show Performance Overlay (OSD)"', prefs)
        self.assertNotIn('label="Firedodo', prefs)

    def test_03_nsis_installer_never_touches_firestorm_or_sl(self) -> None:
        nsi = read_text_lf(NEWVIEW / "installers" / "windows" / "installer_template.nsi")
        self.assertIn('!define LINDEN_KEY      "SOFTWARE\\Wildfire"', nsi)
        self.assertNotIn("The Phoenix Firestorm Project", nsi)
        self.assertNotIn("firestormviewer.org", nsi)
        self.assertNotIn("SecondLifeViewer2\\uninst.exe", nsi)
        self.assertIsNone(
            re.search(r"(?:RMDir|Delete)[^\n]*Firestorm", nsi, re.IGNORECASE),
            "NSIS installer must NEVER delete or clean Firestorm folders",
        )
        self.assertIn(r'RMDir /r "$2\AppData\Roaming\Wildfire_x64\logs"', nsi)
        self.assertIn(r'RMDir /r "$2\AppData\Local\Wildfire_x64"', nsi)
        self.assertIn(r'RMDir /r "$2\AppData\Local\WildfireOS_x64"', nsi)
        self.assertIn(r'RMDir /r "$0\Wildfire"', nsi)
        self.assertIn("MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 $(CreateUrlRegistryEntries)", nsi)
        self.assertIn("MB_YESNO|MB_DEFBUTTON2 $(DeleteRegistryKeysMB)", nsi)
        self.assertNotIn("CheckCPUFlagsAVX2_Prompt", nsi.split("Function CheckCPUFlagsAVX2_Prompt")[-1].split("FunctionEnd", 1)[-1])

        lang_en = (NEWVIEW / "installers" / "windows" / "lang_en-us.nsi").read_bytes().decode("utf-16")
        self.assertIn("Installing Wildfire...", lang_en)
        self.assertNotIn("Firestorm", lang_en)
        self.assertNotIn("firestormviewer.org", lang_en)

    def test_04_local_login_page_and_no_firestorm_network_calls(self) -> None:
        login_dir = NEWVIEW / "skins" / "default" / "html" / "common" / "wildfire_login"
        login_html = login_dir / "index.html"
        self.assertTrue(login_html.is_file(), "Missing local static Wildfire login page")
        self.assertTrue((login_dir / "hero.jpg").is_file(), "Missing Wildfire login hero artwork")
        self.assertTrue((login_dir / "logo.png").is_file(), "Missing Wildfire login logo")
        html_raw = login_html.read_bytes()
        self.assertFalse(html_raw.startswith(b"\xef\xbb\xbf"), "UTF-8 BOM in wildfire_login/index.html")
        html_txt = html_raw.decode("utf-8")
        self.assertIn("<title>Wildfire Viewer</title>", html_txt)
        self.assertIn('url("hero.jpg")', html_txt)
        self.assertIn('src="logo.png"', html_txt)
        self.assertIn("textContent", html_txt)
        self.assertNotIn("phoenixviewer.com", html_txt)
        self.assertNotIn("firestormviewer.org", html_txt)
        self.assertIsNone(re.search(r"<script[^>]+src=", html_txt, re.IGNORECASE))

        panel_login_cpp = read_text_lf(NEWVIEW / "llpanellogin.cpp")
        self.assertIn("use_local_wildfire_login", panel_login_cpp)
        self.assertIn('"wildfire_login"', panel_login_cpp)
        self.assertIn('"index.html"', panel_login_cpp)

        fs_panel_login_cpp = read_text_lf(NEWVIEW / "fspanellogin.cpp")
        self.assertIn("shouldUseWildfireLocalLogin(", fs_panel_login_cpp)
        self.assertIn('"wildfire_login_hero_bg"', fs_panel_login_cpp)
        self.assertIn("resolveWildfireLocalLoginUrl(", fs_panel_login_cpp)
        self.assertIn('"wildfire_login"', fs_panel_login_cpp)
        self.assertGreaterEqual(fs_panel_login_cpp.count("resolveWildfireLocalLoginUrl("), 3)

        # Verify native full-bleed hero image is wired in textures.xml and NUI login XUI
        hero_tex = NEWVIEW / "skins" / "default" / "textures" / "windows" / "wildfire_login_hero.jpg"
        self.assertTrue(hero_tex.is_file(), "Missing wildfire_login_hero.jpg skin texture")
        textures_xml = read_text_lf(NEWVIEW / "skins" / "default" / "textures" / "textures.xml")
        self.assertIn('name="wildfire_login_hero"', textures_xml)
        nui_login = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "panel_fs_nui_login.xml")
        self.assertIn('name="wildfire_login_hero_bg"', nui_login)
        self.assertIn('image_name="wildfire_login_hero"', nui_login)

        # Verify Wildfire login logo and multi-size app/installer ICOs exist and have valid headers
        login_logo = NEWVIEW / "skins" / "default" / "textures" / "windows" / "login_fs_logo.png"
        self.assertTrue(login_logo.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"))
        for ico in (
            NEWVIEW / "res" / "firestorm_icon.ico",
            NEWVIEW / "icons" / "private-os" / "firestorm_icon.ico",
            NEWVIEW / "icons" / "release" / "firestorm_icon.ico",
            NEWVIEW / "installers" / "windows" / "firestorm_icon.ico",
        ):
            raw = ico.read_bytes()
            self.assertEqual(raw[:4], b"\x00\x00\x01\x00", f"Invalid ICO header: {ico}")
            self.assertGreater(len(raw), 10000, f"Unexpectedly small ICO: {ico}")

        for rel in (
            NEWVIEW / "app_settings" / "grids.xml",
            NEWVIEW / "fsgridhandler.cpp",
            NEWVIEW / "llviewernetwork.cpp",
            NEWVIEW / "skins" / "default" / "xui" / "en" / "panel_fs_login.xml",
            NEWVIEW / "skins" / "starlight" / "xui" / "en" / "panel_fs_login.xml",
            NEWVIEW / "skins" / "starlightcui" / "xui" / "en" / "panel_fs_login.xml",
        ):
            txt = read_text_lf(rel)
            self.assertIn("wildfire://login", txt, f"Expected wildfire://login in {rel.name}")
            self.assertNotIn("phoenixviewer.com", txt, f"Legacy phoenixviewer.com still in {rel}")

        fsdata = read_text_lf(NEWVIEW / "fsdata.cpp")
        self.assertIn("mBaseURL.clear();", fsdata)
        self.assertIn("mFSDataDone = true;", fsdata)
        self.assertIn("mAgentsDone = true;", fsdata)
        self.assertNotIn("http://phoenixviewer.com", fsdata)

        settings = read_text_lf(NEWVIEW / "app_settings" / "settings.xml")
        self.assertNotIn("phoenixviewer.com", settings)
        self.assertNotIn("firestormviewer.org", settings)

        startup = read_text_lf(NEWVIEW / "llstartup.cpp")
        self.assertIn('gSavedSettings.getString("GridListDownloadURL").empty()', startup)
        self.assertIn('if (!grid_status_url.empty())', startup)

    def test_05_lsl_bridge_and_inventory_folder_isolation(self) -> None:
        inv_h = read_text_lf(NEWVIEW / "llinventoryfunctions.h")
        self.assertIn('#define ROOT_FIRESTORM_FOLDER   "#Wildfire"', inv_h)
        self.assertIn("get_or_create_viewer_root_folder(", inv_h)
        self.assertIn("get_or_create_viewer_subfolder(", inv_h)
        bridge_h = read_text_lf(NEWVIEW / "fslslbridge.h")
        self.assertIn('const std::string FS_BRIDGE_NAME = "#Wildfire LSL Bridge v";', bridge_h)

        # Ensure all callers creating #Wildfire or its standard subfolders go through the coalesced helper
        # so startup races (Bridge + Wearable Favorites + AOEngine) cannot create duplicate #Wildfire folders.
        for caller_rel, expected_call in (
            ("fslslbridge.cpp", "get_or_create_viewer_subfolder("),
            ("fsfloaterwearablefavorites.cpp", "get_or_create_viewer_subfolder("),
            ("aoengine.cpp", "get_or_create_viewer_subfolder("),
            ("particleeditor.cpp", "get_or_create_viewer_root_folder("),
        ):
            caller_txt = read_text_lf(NEWVIEW / caller_rel)
            self.assertIn(expected_call, caller_txt, f"Expected coalesced viewer folder helper in {caller_rel}")
            self.assertIsNone(
                re.search(r"createNewCategory\s*\([^;]*ROOT_FIRESTORM_FOLDER", caller_txt),
                f"Direct uncoalesced createNewCategory(..., ROOT_FIRESTORM_FOLDER) found in {caller_rel}",
            )

    def test_06_branded_ui_assets_and_artwork_license_notices(self) -> None:
        # Verify CC BY-SA 3.0 artwork license notices are present in About and release scripts
        self.assertTrue((REPO_ROOT / "doc" / "LICENSE-logos.txt").is_file())
        about = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "floater_about.xml")
        self.assertIn("CC BY-SA 3.0", about)
        self.assertIn("LICENSE-logos.txt", about)

        pkg_ps1 = read_text_lf(REPO_ROOT / "release_tools" / "package_beta_release.ps1")
        self.assertIn("LICENSE-logos.txt", pkg_ps1)
        self.assertIn("CC BY-SA 3.0", pkg_ps1)

        exp_ps1 = read_text_lf(REPO_ROOT / "release_tools" / "export_public_source.ps1")
        self.assertIn("doc/LICENSE-logos.txt", exp_ps1)
        self.assertIn("CC BY-SA 3.0", exp_ps1)
        self.assertNotIn("'doc/firestorm_256.png'", exp_ps1)

        # Verify key replaced UI, installer, and crash-logger branding assets have valid headers
        for png in (
            NEWVIEW / "skins" / "default" / "textures" / "firestorm_icon.png",
            NEWVIEW / "skins" / "default" / "textures" / "icons" / "SL_Logo.png",
            NEWVIEW / "skins" / "metaharper" / "textures" / "icons" / "SL_Logo.png",
            NEWVIEW / "skins" / "starlight" / "textures" / "icons" / "SL_Logo.png",
            NEWVIEW / "skins" / "starlightcui" / "textures" / "icons" / "SL_Logo.png",
            NEWVIEW / "skins" / "default" / "textures" / "toolbar_icons" / "phoenix.png",
            NEWVIEW / "skins" / "default" / "textures" / "windows" / "login_sl_logo.png",
            NEWVIEW / "res-sdl" / "firestorm_icon.png",
            NEWVIEW / "icons" / "release" / "secondlife_1024.png",
            NEWVIEW / "installers" / "darwin" / "firestorm-release-dmg" / "background.png",
        ):
            self.assertTrue(
                png.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"),
                f"Invalid PNG header: {png}",
            )

        crash_ico = INDRA / "win_crash_logger" / "firestorm_icon.ico"
        self.assertEqual(crash_ico.read_bytes()[:4], b"\x00\x00\x01\x00")
        for bmp in (
            NEWVIEW / "installers" / "windows" / "firestorm_icon.BMP",
            NEWVIEW / "installers" / "windows" / "firestorm_icon_small.BMP",
            NEWVIEW / "installers" / "windows" / "install_icon.BMP",
            NEWVIEW / "installers" / "windows" / "uninstall_icon.BMP",
        ):
            self.assertEqual(bmp.read_bytes()[:2], b"BM", f"Invalid BMP header: {bmp}")
        spinner = NEWVIEW / "skins" / "default" / "html" / "en-us" / "loading" / "sl_logo_rotate_black.gif"
        self.assertTrue(spinner.read_bytes().startswith((b"GIF87a", b"GIF89a")))

    def test_07_help_menus_about_credits_and_preferences_tab_identity(self) -> None:
        # Help & Content menus must not direct Wildfire users to Firestorm support/wiki/blog
        for menu_path in (
            NEWVIEW / "skins" / "default" / "xui" / "en" / "menu_viewer.xml",
            NEWVIEW / "skins" / "default" / "xui" / "en" / "menu_login.xml",
        ):
            txt = read_text_lf(menu_path)
            self.assertIn("https://github.com/jamidess/Wildfire", txt)
            self.assertIn("https://github.com/jamidess/Wildfire/issues", txt)
            self.assertNotIn("firestormviewer.org", txt)
            self.assertNotIn("firestorm_support_group", txt)
            self.assertNotIn("Firestorm Blog", txt)

        # English strings must not send Wildfire users to Firestorm support/downloads
        strings = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "strings.xml")
        self.assertNotIn("firestormviewer.org/support", strings)
        self.assertNotIn("firestormviewer.org/choose-your-platform", strings)
        self.assertNotIn("firestormviewer.org/join-secondlife", strings)
        self.assertIn("https://github.com/jamidess/Wildfire/releases", strings)
        self.assertIn("https://github.com/jamidess/Wildfire/issues", strings)

        # About keeps upstream Firestorm, Starlight, and UI Artist credits while clarifying independence
        about = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "floater_about.xml")
        self.assertIn('label="Firestorm Credits"', about)
        self.assertIn("UI Artists and Designers:", about)
        self.assertIn("Wildfire is forked from Firestorm", about)
        self.assertNotIn("Special thanks to our Firestorm Support Team", about)

        # Preferences tab displays Wildfire while preserving internal name="firestorm" for C++
        for pref_path in (
            NEWVIEW / "skins" / "default" / "xui" / "en" / "floater_preferences.xml",
            NEWVIEW / "skins" / "starlightcui" / "xui" / "en" / "floater_preferences.xml",
            NEWVIEW / "skins" / "vintage" / "xui" / "en" / "floater_preferences.xml",
            NEWVIEW / "skins" / "default" / "xui" / "en" / "panel_preferences_firestorm.xml",
        ):
            txt = read_text_lf(pref_path)
            self.assertIn('label="Wildfire"', txt, f"Expected label=Wildfire in {pref_path}")
            self.assertIn('name="firestorm"', txt, f"Internal name=firestorm must remain in {pref_path}")
            self.assertNotIn('label="Firestorm"', txt, f"Stale label=Firestorm in {pref_path}")

        # Public GitHub CONTRIBUTING.md must be branded for Wildfire, not upstream Firestorm PRs
        contrib = read_text_lf(REPO_ROOT / "CONTRIBUTING.md")
        self.assertIn("# Contributing to Wildfire", contrib)
        self.assertIn("https://github.com/jamidess/Wildfire/issues", contrib)
        self.assertNotIn("# Firestorm Pull Request Guidelines", contrib)

    def test_08_window_class_api_keys_byo_dlss_crash_dumps_and_translations(self) -> None:
        # B2: Unique Windows window class so Wildfire installer/SLURL never collides with Firestorm/SL
        app_h = read_text_lf(NEWVIEW / "llappviewer.h")
        self.assertIn('sWindowClass = "Wildfire";', app_h)
        self.assertNotIn('sWindowClass = "Second Life";', app_h)

        nsi = read_text_lf(NEWVIEW / "installers" / "windows" / "installer_template.nsi")
        self.assertIn('FindWindow $0 "Wildfire" ""', nsi)
        self.assertNotIn('FindWindow $0 "Second Life" ""', nsi)
        self.assertIn("ManifestSupportedOS all", nsi)
        self.assertIn("un.DeleteProtocolIfOwned", nsi)

        # B3: Third-party Firestorm API keys stripped and User-Agent rebranded
        vars_cmake = read_text_lf(INDRA / "cmake" / "Variables.cmake")
        self.assertIn('set(FLICKR_API_KEY ""', vars_cmake)
        self.assertIn('set(FLICKR_API_SECRET ""', vars_cmake)
        self.assertIn('set(DDISCORD_API_KEY ""', vars_cmake)
        pf_h = read_text_lf(NEWVIEW / "fsprimfeedconnect.h")
        self.assertNotIn('"Firestorm-PF"', pf_h)
        settings = read_text_lf(NEWVIEW / "app_settings" / "settings.xml")
        self.assertNotIn("2941e7f9-5662-4e78-9d25-c8622e954791", settings)

        # B7: Zero proprietary NVIDIA DLLs or NGX shim bundled in CMake/manifest
        nv_cm = read_text_lf(NEWVIEW / "CMakeLists.txt")
        self.assertNotIn("firedodo_ngx_d3d12_shim", nv_cm)
        self.assertIn("FIREDODO_HAS_NVIDIA_NGX_SDK=0", nv_cm)
        self.assertTrue((NEWVIEW / "third_party" / "streamline" / "sl.h").is_file())
        self.assertFalse((NEWVIEW / "third_party" / "streamline" / "sl_nvperf.h").exists())
        self.assertFalse((NEWVIEW / "firedodo_ngx_d3d12_shim.cpp").exists())
        self.assertTrue((NEWVIEW / "third_party" / "fidelityfx" / "api" / "include" / "ffx_api.h").is_file())
        self.assertTrue((NEWVIEW / "third_party" / "fidelityfx" / "LICENSE").is_file())

        vman = read_text_lf(NEWVIEW / "viewer_manifest.py")
        for forbidden in ("firedodo_ngx_d3d12_shim.dll", "nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssg.dll", "sl.interposer.dll", "d3d12SDKLayers.dll"):
            self.assertNotIn(forbidden, vman, f"Forbidden binary referenced in viewer_manifest.py: {forbidden}")

        # 3.1: Local Windows crash minidump handler wired
        win32 = read_text_lf(NEWVIEW / "llappviewerwin32.cpp")
        self.assertIn("MiniDumpWriteDump", win32)
        self.assertIn("SetUnhandledExceptionFilter", win32)

        # 3.5: Dangerous upstream Linden Lab / Firestorm release workflows removed
        self.assertFalse((REPO_ROOT / ".github" / "workflows" / "build.yaml").exists())
        self.assertFalse((REPO_ROOT / ".github" / "workflows" / "tag-release.yaml").exists())
        self.assertFalse((REPO_ROOT / ".github" / "workflows" / "tag-fs-build.yml").exists())

        # 3.3: No Firedodo APP_NAME or Firestorm support URLs in localized strings.xml
        for strings_path in sorted((NEWVIEW / "skins" / "default" / "xui").glob("*/strings.xml")):
            txt = read_text_lf(strings_path)
            self.assertNotIn(">Firedodo<", txt, f"Stale Firedodo APP_NAME in {strings_path}")
            self.assertNotIn("firestormviewer.org/support", txt, f"Firestorm support URL in {strings_path}")
            self.assertNotIn("firestormviewer.org/join-secondlife", txt, f"Firestorm join URL in {strings_path}")
            self.assertNotIn("firestormviewer.org/choose-your-platform", txt, f"Firestorm download URL in {strings_path}")

        # B1 & B7: Compliance and documentation files present
        for doc_rel in ("PRIVACY.md", "EULA.txt", "NOTICE", "SECURITY.md", "doc/DLSS_BYO_GUIDE.md"):
            self.assertTrue((REPO_ROOT / doc_rel).is_file(), f"Missing required compliance file: {doc_rel}")

    def test_09_amd_fsr_mit_license_trademark_and_ui_naming(self) -> None:
        # AMD FidelityFX SDK v2.4.0 lists amd_fidelityfx_{loader,upscaler,framegeneration}_dx12.dll
        # under the MIT License; legal notices must accurately reflect MIT and include AMD trademark attribution.
        for doc_path in (
            REPO_ROOT / "EULA.txt",
            REPO_ROOT / "NOTICE",
            NEWVIEW / "licenses-win32.txt",
        ):
            txt = read_text_lf(doc_path)
            flat = re.sub(r"\s+", " ", txt)
            self.assertIn("MIT License", flat, f"Expected MIT License mention in {doc_path}")
            self.assertIn(
                "Advanced Micro Devices, Inc.",
                flat,
                f"Expected AMD copyright/trademark attribution in {doc_path}",
            )
            self.assertIn("AMD FSR", flat, f"Expected AMD FSR trademark attribution in {doc_path}")
            self.assertNotIn(
                "no reverse engineering",
                flat.lower(),
                f"Stale non-MIT binary restriction in {doc_path}",
            )

        local_bin_lic = REPO_ROOT / "third_party" / "AMD-FidelityFX" / "v2.4.0" / "AMD_FIDELITYFX_BINARY_LICENSE.txt"
        if local_bin_lic.is_file():
            bin_lic = read_text_lf(local_bin_lic)
            self.assertIn("Permission is hereby granted, free of charge", bin_lic)
            self.assertIn("to deal\nin the Software without restriction", bin_lic)
            self.assertIn("Copyright (C) Advanced Micro Devices, Inc. All rights reserved.", bin_lic)
            self.assertIn("trademarks of\nAdvanced Micro Devices, Inc.", bin_lic)
            self.assertNotIn("No reverse engineering", bin_lic)
            self.assertNotIn("US$10", bin_lic)

        # User-facing menus follow AMD's versionless "AMD FSR" / "AMD FSR Upscaling" / "AMD FSR Frame Generation" naming.
        prefs_xml = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "panel_preferences_graphics1.xml")
        adv_xml = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "floater_preferences_graphics_advanced.xml")
        prefs_cpp = read_text_lf(NEWVIEW / "llfloaterpreference.cpp")
        rtx_cpp = read_text_lf(NEWVIEW / "firedodo_d3d12_rtx_features.cpp")

        self.assertIn('label="AMD FSR"', prefs_xml)
        self.assertIn('label="AMD FSR"', adv_xml)
        self.assertIn('label="AMD FSR Upscaling - Quality"', prefs_xml)
        self.assertIn('label="AMD FSR Frame Generation"', prefs_xml)
        self.assertNotIn("AMD FSR 3.1", prefs_xml)
        self.assertNotIn("AMD FSR 3.1", adv_xml)
        self.assertNotIn('"FSR 3.1', prefs_cpp)
        self.assertNotIn("AMD FSR 3.1", rtx_cpp)

        # About Wildfire (packages-formatter.py, floater_about.xml, and build_firedodo.ps1) must include
        # AMD FidelityFX MIT + trademarks, omit unused FMOD/Havok, and sync contributors.txt + packages-info.txt.
        pkg_fmt = read_text_lf(REPO_ROOT / "scripts" / "packages-formatter.py")
        about_xml = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "floater_about.xml")
        build_ps1 = read_text_lf(REPO_ROOT / "build_firedodo.ps1")

        self.assertIn("AMD FidelityFX SDK", pkg_fmt)
        self.assertIn("AMD FSR are trademarks", pkg_fmt)
        self.assertIn("Microsoft DirectX 12 Agility SDK", pkg_fmt)
        self.assertIn("no proprietary NVIDIA DLSS or Streamline runtime binaries are bundled", pkg_fmt)

        self.assertIn("AMD FidelityFX SDK v2.4.0", about_xml)
        self.assertIn("AMD FSR are trademarks of Advanced Micro Devices, Inc.", about_xml)
        self.assertNotIn("FMOD Sound System", about_xml)
        self.assertNotIn("Havok", about_xml)

        self.assertIn("contributors.txt", build_ps1)
        self.assertIn("packages-info.txt", build_ps1)

    def test_10_wildfire_own_license_credits_and_branding(self) -> None:
        # Wildfire Credits tab in About must credit Jamidess and Jasmine Ocean
        about_xml = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "floater_about.xml")
        self.assertIn('label="Wildfire Credits"', about_xml)
        self.assertIn('name="wildfire_credits_panel"', about_xml)
        self.assertIn("Jamidess, Jasmine Ocean", about_xml)
        self.assertIn("Copyright (C) 2025-2026 Wildfire contributors", about_xml)
        self.assertIn("reserved branding of the Wildfire project", about_xml)

        # Harmonized 2025-2026 copyright, creators, and branding/trademark notice across legal docs & metadata
        for doc_rel in ("NOTICE", "EULA.txt", "README.md", "doc/LICENSE-source.txt", "WILDFIRE-SOURCE_LICENSE_HEADER.txt"):
            txt = read_text_lf(REPO_ROOT / doc_rel)
            self.assertIn("2025-2026", txt, f"Expected 2025-2026 copyright year in {doc_rel}")
            self.assertIn("Jamidess", txt, f"Expected Jamidess credit in {doc_rel}")
            self.assertIn("Jasmine Ocean", txt, f"Expected Jasmine Ocean credit in {doc_rel}")

        for brand_doc in ("NOTICE", "EULA.txt", "README.md", "doc/LICENSE-source.txt"):
            txt = re.sub(r"\s+", " ", read_text_lf(REPO_ROOT / brand_doc)).lower()
            self.assertTrue(
                ("reserved branding" in txt) or ("reserved brand assets" in txt),
                f"Expected branding clause in {brand_doc}",
            )
            self.assertTrue(
                ("does not restrict" in txt) or ("without restricting" in txt),
                f"Expected LGPL non-restriction note in {brand_doc}",
            )

        rc = read_text_lf(NEWVIEW / "res" / "viewerRes.rc")
        self.assertIn("Copyright \\251 2025-2026 Wildfire contributors", rc)

        pkg_fmt = read_text_lf(REPO_ROOT / "scripts" / "packages-formatter.py")
        self.assertIn("Copyright (C) 2025-2026 Wildfire contributors (Creators: Jamidess, Jasmine Ocean) (GNU LGPL v2.1).", pkg_fmt)
        self.assertIn("reserved branding of the Wildfire project", pkg_fmt)

        # Representative Wildfire-authored source files carry SPDX LGPL-2.1-only + Wildfire copyright
        for src_rel in (
            "build_firedodo.ps1",
            "scripts/firedodo_source_id.py",
            "scripts/generate_weather_snowflake_atlas.py",
            "indra/newview/llfloaterpersonalweather.h",
            "indra/newview/llfloaterpersonalweather.cpp",
            "indra/newview/app_settings/shaders_hlsl/post/tonemap_aces_pbr.hlsl",
            "indra/newview/firedodo_weather_director.h",
        ):
            head = read_text_lf(REPO_ROOT / src_rel)[:500]
            self.assertIn("SPDX-License-Identifier: LGPL-2.1-only", head, f"Missing SPDX header in {src_rel}")
            self.assertIn("Copyright (C) 2025-2026 Wildfire contributors", head, f"Missing copyright header in {src_rel}")

    def test_11_wildfire_independent_versioning_and_upstream_parity(self) -> None:
        # Wildfire uses its own semantic version file while keeping Firestorm/LL parity and generation labels
        wf_ver_path = NEWVIEW / "VIEWER_VERSION_WILDFIRE.txt"
        self.assertTrue(wf_ver_path.is_file(), "Missing VIEWER_VERSION_WILDFIRE.txt")
        wf_ver = read_text_lf(wf_ver_path).strip()
        self.assertRegex(wf_ver, r"^\d+\.\d+\.\d+$", f"Invalid Wildfire version: {wf_ver}")

        fs_ver = read_text_lf(NEWVIEW / "VIEWER_VERSION_FS.txt").strip()
        self.assertRegex(fs_ver, r"^\d+\.\d+\.\d+$")
        self.assertNotEqual(wf_ver, fs_ver, "Wildfire version should be independent of Firestorm's version")

        bv = read_text_lf(INDRA / "cmake" / "BuildVersion.cmake")
        self.assertIn('set(VIEWER_VERSION_BASE_FILE "${CMAKE_CURRENT_SOURCE_DIR}/newview/VIEWER_VERSION_WILDFIRE.txt")', bv)
        self.assertIn('set(VIEWER_VERSION_FS_FILE "${CMAKE_CURRENT_SOURCE_DIR}/newview/VIEWER_VERSION_FS.txt")', bv)
        self.assertIn("VIEWER_VERSION_FS_MAJOR", bv)

        cfg_sh = read_text_lf(REPO_ROOT / "scripts" / "configure_firestorm.sh")
        self.assertIn("indra/newview/VIEWER_VERSION_WILDFIRE.txt", cfg_sh)
        self.assertNotIn("indra/newview/VIEWER_VERSION_FS.txt", cfg_sh)

        fsv = read_text_lf(NEWVIEW / "fsversionvalues.h.in")
        self.assertIn('LL_VIEWER_VERSION_FS{"@VIEWER_VERSION_FS@"}', fsv)
        self.assertIn("#define LL_VIEWER_GENERATION_MAJOR @VIEWER_VERSION_FS_MAJOR@", fsv)

        app = read_text_lf(NEWVIEW / "llappviewer.cpp")
        self.assertIn('gen_args["[VERSION]"] = llformat("%d", LLVersionInfo::getInstance()->getFSViewerMajor());', app)
        self.assertIn('info["VIEWER_VERSION_FS"] = versionInfo.getFSViewerVersion();', app)

        en_strings = read_text_lf(NEWVIEW / "skins" / "default" / "xui" / "en" / "strings.xml")
        self.assertIn("Based on Firestorm: [VIEWER_VERSION_FS]", en_strings)
        self.assertIn("Parity with Second Life Viewer: [VIEWER_VERSION_LL]", en_strings)

        for rel_script in (
            REPO_ROOT / "release_tools" / "build_windows_installer.ps1",
            REPO_ROOT / "release_tools" / "package_beta_release.ps1",
        ):
            if rel_script.is_file():
                txt = read_text_lf(rel_script)
                self.assertIn('$channelSuffix = "-beta"', txt, f"Expected channel-based -beta suffix in {rel_script.name}")
                self.assertNotIn("7.2.5-beta", txt, f"Stale Firestorm version in {rel_script.name}")


if __name__ == "__main__":
    unittest.main()
