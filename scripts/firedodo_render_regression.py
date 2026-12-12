"""Focused native-renderer regressions; never treats missing fixtures as a pass.

Examples (Windows, with an already built viewer):
  python -B scripts/firedodo_render_regression.py --suite npot_ui
  python -B scripts/firedodo_render_regression.py --suite npot_ui_loading
  python -B scripts/firedodo_render_regression.py --suite npot_ui_floaters
  python -B scripts/firedodo_render_regression.py --suite npot_ui_floaters_cache
  python -B scripts/firedodo_render_regression.py --suite all --plan
  python -B scripts/firedodo_render_regression.py --suite npot_ui --fixture-exe D:/new-proof.exe

The NPOT fixture links production viewer objects and must read real GPU pixels.
The loading fixture adds four real PNGs, actual UI callbacks, aging and GPU reset.
The floater fixture draws complete camera/movement windows and checks scaled widget pixels.
The cache group adds --exercise-ui-cache and real dynamic LLStatBar pixel checks.
In all, --fixture-*, --loading-fixture-*, --floater-fixture-* and --cached-floater-fixture-* select each UI proof build.
Historical log findings and runner unit tests are NOT rendering verification.
--vegetation-replay opts in to the shared real grass/tree probe with --vegetation-manifest.
--vegetation-grass-path-parity additionally requires16 home/neighbor render-map/fallback depth frames.
Those probes remain INCOMPLETE because independent pixel acceptance is still missing.
Exit codes: 0=selected GPU suite passed; 1=failed; 77=incomplete/not run.
"""
from __future__ import annotations

import argparse
import csv
from datetime import datetime, timezone
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import shlex
import stat
import struct
import subprocess
import sys
import time
import uuid

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
DEFAULT_D = Path(os.environ.get("FIREDODO_SHARED_ROOT", str(ROOT)))
GROUPS = ("npot_ui", "npot_ui_loading", "npot_ui_floaters", "npot_ui_floaters_cache", "linden_grass", "linden_tree", "blinn_foliage")
UI_GROUPS = ("npot_ui", "npot_ui_loading", "npot_ui_floaters", "npot_ui_floaters_cache")
FLOATER_GROUPS = frozenset(("npot_ui_floaters", "npot_ui_floaters_cache"))
APP_FIXTURE_GROUPS = frozenset((*FLOATER_GROUPS, "offline_app", "linden_vegetation", "linden_grass", "linden_tree", "blinn_foliage"))
VEGETATION_GROUPS = ("linden_grass", "linden_tree")
FIXTURE_FILENAMES = {"npot_ui": "firedodo_ui_npot_regression.cpp",
                     "npot_ui_loading": "firedodo_ui_loading_regression.cpp",
                     "npot_ui_floaters": "firedodo_ui_floater_regression.cpp",
                     "npot_ui_floaters_cache": "firedodo_ui_floater_regression.cpp"}
FLOATER_WIDGETS = (("camera_rotate", "Cam_Rotate_Out", 78, 78),
                   ("movement_forward", "Movement_Forward_Off", 24, 24))
UI_ASSET = "indra/newview/skins/default/textures/bottomtray/Cam_Rotate_Out.png"
LOADING_ASSETS = (
    ("Cam_Rotate_Out", "ui_loading_camera_rotate", 25, 300, False),
    ("Movement_Forward_Off", "ui_loading_movement_forward", 20, 80, True),
    ("Movement_TurnLeft_Off", "ui_loading_movement_turnleft", 5, 40, True),
    ("Movement_Up_Off", "ui_loading_movement_up", 15, 80, False),
)
PROTECTED_SHA = "b1aed88de5139ba70fa7fc143c87db281c6fb3bf34aa0204c95edaf4dd1bee25"
EXPLICIT_OBJECTS = (
    "firedodo_d3d12_cutover_scene.obj", "firedodo_d3d12_cutover_core.obj",
    "firedodo_d3d12_shaders.obj", "firedodo_d3d12_rtx_features.obj",
    "firedodo_d3d12_backend_interop.obj", "pipeline.obj", "llviewerpartsim.obj",
    "llviewertexture.obj", "llviewertexturelist.obj", "llviewerdisplay.obj",
    "llenvironment.obj", "llviewerregion.obj", "llvoavatar.obj", "llvovolume.obj",
    "llmeshrepository.obj", "llviewerwindow.obj", "lltoolselect.obj", "lltoolpie.obj",
    "llviewermenu.obj", "llviewershadermgr.obj", "llsnapshotlivepreview.obj",
    "llstatusbar.obj", "llgltfmaterialpreviewmgr.obj", "llselectmgr.obj",
    "llspatialpartition.obj", "llviewerjointmesh.obj",
)


class Incomplete(RuntimeError):
    """Missing prerequisites or coverage; distinct from a regression failure."""


def need(value, message):
    if not value:
        raise RuntimeError(message)


def utc():
    return datetime.now(timezone.utc).isoformat()


def pin(path):
    path = Path(path)
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    return {"path": str(path), "bytes": path.stat().st_size, "sha256": digest}


def write_new(path, data):
    with Path(path).open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(data, stream, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")


def safe_directory(path):
    """Reject protected destinations and reparse-point escapes before creation."""
    path = Path(path).absolute()
    need(".." not in path.parts, "Parent traversal in artifact path")
    # resolve() expands Windows short names. Check both spellings so e.g. an
    # APPDAT~1 alias cannot evade the protected-destination rule.
    for spelling in (path, path.resolve()):
        for part in spelling.parts:
            folded = part.casefold()
            need(folded != "appdata", "Artifact path must not enter AppData")
            need(folded != "baselines" and not folded.startswith("handoff-final-"),
                 "Artifact path must not enter a baseline or handoff directory")
    for item in (path, *path.parents):
        if item.exists():
            need(not item.is_symlink() and not (getattr(item.stat(), "st_file_attributes", 0) & 0x400),
                 f"Reparse/symlink artifact path: {item}")
            need(item.is_dir(), f"Artifact ancestor is not a directory: {item}")
    return path


def new_run(root):
    root = safe_directory(root)
    root.mkdir(parents=True, exist_ok=True)
    name = datetime.now(timezone.utc).strftime("run_%Y%m%dT%H%M%S_%fZ_") + uuid.uuid4().hex[:8]
    run = root / name
    run.mkdir(exist_ok=False)
    return run


def isolated_environment(folder, release):
    folder = safe_directory(folder)
    folder.mkdir(parents=True, exist_ok=False)
    env = {k: v for k, v in os.environ.items()
           if not k.upper().startswith("FIREDODO_")}
    for name, keys in (("Roaming", ("APPDATA",)), ("Local", ("LOCALAPPDATA",)),
                       ("Temp", ("TEMP", "TMP"))):
        target = folder / name
        target.mkdir(exist_ok=False)
        for key in keys:
            env[key] = str(target)
    # lldir_win32 falls back to real Windows AppData if these directories do not exist.
    need(all(Path(env[key]).is_dir() for key in ("APPDATA", "LOCALAPPDATA", "TEMP", "TMP")),
         "Isolation directories were not created")
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    env["FIREDODO_D3D12_PSO_CACHE_PATH"] = str(folder / "Local/pso_cache.bin")
    env["FIREDODO_D3D12_BCN_CACHE_DIR"] = str(folder / "Local/bcn_cache")
    env["FIREDODO_REGRESSION_ARTIFACT_DIR"] = str(folder)
    env["PATH"] = str(release) + os.pathsep + env.get("PATH", "")
    return env


def protected_snapshot(repo):
    paths = [repo / "build-vc170-64/newview/Release/firestorm-bin.exe"]
    # Read-only bounded fingerprints, not a claim of complete vendor-DLL I/O tracing.
    live = Path(os.environ.get("APPDATA", "")) / "Wildfire_x64"
    paths += [live / "logs/Firestorm.log", live / "logs/Firestorm.old",
              live / "user_settings/settings.xml"]
    return {str(p): (pin(p) if p.is_file() else None) for p in paths}


def check_idle():
    options = dict(capture_output=True, text=True, errors="replace", timeout=20,
                   creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    result = subprocess.run(["tasklist.exe", "/FO", "CSV", "/NH"], **options)
    if result.returncode == 0:
        names = {row[0].casefold().removesuffix(".exe") for row in csv.reader(result.stdout.splitlines()) if row}
    else:
        # Some Windows sessions deny tasklist's query while permitting local Get-Process.
        fallback = subprocess.run(
            ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command",
             "Get-Process -ErrorAction Stop | Select-Object -ExpandProperty ProcessName"],
            **options,
        )
        if fallback.returncode != 0:
            raise Incomplete("Unable to verify that the viewer and its plugins are idle")
        names = {name.strip().casefold() for name in fallback.stdout.splitlines() if name.strip()}
    if not names:
        raise Incomplete("The Windows process inventory is empty")
    busy = {"firestorm-bin", "firestorm", "firedodo", "slplugin", "dullahan_host"}
    need(names.isdisjoint(busy),
         "Viewer/plugin active; close it before the independent GPU fixture")


def command(argv, cwd, env, prefix, timeout):
    started = time.monotonic()
    outcome = {"argv": [str(x) for x in argv], "cwd": str(cwd), "timedOut": False}
    try:
        result = subprocess.run(outcome["argv"], cwd=cwd, env=env, capture_output=True,
                                timeout=timeout, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        stdout, stderr = result.stdout, result.stderr
        outcome["exitCode"] = result.returncode
    except subprocess.TimeoutExpired as error:
        stdout, stderr = error.stdout or b"", error.stderr or b""
        outcome.update(exitCode=None, timedOut=True)
    for suffix, data in (("stdout.log", stdout), ("stderr.log", stderr)):
        target = Path(str(prefix) + "." + suffix)
        with target.open("xb") as stream:
            stream.write(data)
        outcome[suffix.split(".")[0]] = pin(target)
    outcome["seconds"] = round(time.monotonic() - started, 3)
    return outcome


def load_json_output(text, identity_key="mode"):
    def pairs(items):
        result = {}
        for key, value in items:
            need(key not in result, f"Duplicate fixture JSON key: {key}")
            result[key] = value
        return result
    def invalid(value):
        raise RuntimeError("Nonfinite fixture JSON: " + value)
    decoder = json.JSONDecoder(object_pairs_hook=pairs, parse_constant=invalid)
    candidates = []
    for match in re.finditer(r"(?m)^\s*\{", text):
        try:
            value, end = decoder.raw_decode(text[match.start():].lstrip())
        except json.JSONDecodeError:
            continue
        if isinstance(value, dict) and identity_key in value:
            candidates.append(value)
    need(len(candidates) == 1, "Expected exactly one top-level fixture JSON report with " + identity_key)
    return candidates[0]


def validate_gpu_mode(report, mode, expected_status="PASS"):
    need(report.get("status") == expected_status, "GPU fixture reported a regression or unexpected acceptance scope")
    need(report.get("mode") == mode, "Wrong GPU mode")
    need("RTX 4080" in report.get("adapterName", ""), "RTX 4080 hardware evidence missing")
    need(report.get("debugLayerEnabled") is (mode == "debug"), "Debug-layer mode mismatch")
    need(type(report.get("debugWarningsErrors")) is int and report["debugWarningsErrors"] == 0,
         "Missing or nonzero D3D12 warning/error count")


def validate_ui_report(report, mode):
    """Fixture assertions are GPU tests; these checks only validate their inventory."""
    validate_gpu_mode(report, mode)
    case = report.get("cases", {}).get("npot_ui")
    need(isinstance(case, dict) and case.get("status") == "PASS", "Missing NPOT production case")
    for key in ("productionHooksUsed", "gpuReadbackVerified", "imageUnchangedWithUnpaddedAlias", "independentPngOracle"):
        need(case.get(key) is True, "Required production/pixel assertion missing: " + key)
    need(isinstance(case.get("sourceAsset"), str) and case["sourceAsset"].replace("\\", "/") == UI_ASSET,
         "Actual camera sprite was not identified")
    for key in ("imageOriginalWidth", "paddedWidth", "uiBackingWidth", "pixelsCompared", "mismatchedPixels"):
        need(type(case.get(key)) is int, "Integer pixel/mapping evidence missing: " + key)
    need(0 < case["imageOriginalWidth"] < case["paddedWidth"], "Fixture did not exercise NPOT padding")
    need(case["uiBackingWidth"] == case["paddedWidth"], "Padded UI backing missing after lifecycle")
    need(case["pixelsCompared"] >= case["imageOriginalWidth"] ** 2,
         "Insufficient GPU pixel comparison coverage")
    need(case["mismatchedPixels"] == 0, "GPU pixels differ from the real padded asset oracle")
    quadrants = case.get("opaquePixelsByQuadrant")
    need(isinstance(quadrants, list) and len(quadrants) == 4 and
         all(type(value) is int and value >= 25 for value in quadrants),
         "Independent PNG landmarks missing from one or more quadrants")
    return case


def validate_ui_pixels(folder, case):
    """Recompute comparisons from actual GPU readbacks, independently of JSON counters."""
    width, height = case.get("targetWidth"), case.get("targetHeight")
    need(type(width) is int and type(height) is int and width == height == 128,
         "Expected the fixed128x128 production fixture target")
    images, pins = {}, {}
    for name in ("initial", "delayed", "oracle", "background"):
        path = Path(folder) / ("npot_ui_" + name + ".rgba")
        need(path.is_file(), "Pixel artifact missing: " + name)
        pixels = path.read_bytes()
        need(len(pixels) == width * height * 4, "RGBA artifact length mismatch: " + name)
        images[name], pins[name] = pixels, pin(path)
    mask_path = Path(folder) / "npot_ui_oracle_mask.bin"
    need(mask_path.is_file(), "Independent PNG oracle mask missing")
    mask = mask_path.read_bytes()
    need(len(mask) == width * height and all(value in (0, 1) for value in mask), "Invalid PNG oracle mask")
    need(sum(mask) >= 500, "PNG oracle mask did not cover enough actual sprite pixels")
    need(case.get("oracleTolerance") == 3, "Unexpected independent PNG blend tolerance")
    need(case.get("oraclePixelsCompared") == sum(mask), "Fixture and runner oracle pixel inventories differ")
    pins["oracleMask"] = pin(mask_path)
    comparisons = {}
    for name, left, right in (("temporal", "initial", "delayed"),
                              ("initialOracle", "initial", "oracle"),
                              ("delayedOracle", "delayed", "oracle")):
        a, b = images[left], images[right]
        mismatches = maximum = compared = 0
        tolerance = 1 if name == "temporal" else 3
        for offset in range(0, len(a), 4):
            if name != "temporal" and not mask[offset // 4]:
                continue
            compared += 1
            error = max(abs(a[offset + c] - b[offset + c]) for c in range(4))
            maximum = max(maximum, error)
            mismatches += error > tolerance
        comparisons[name] = {"pixelsCompared": compared, "mismatchedPixels": mismatches,
                             "maxChannelError": maximum, "tolerancePerChannel": tolerance}
    return {"artifacts": pins, "comparisons": comparisons,
            "status": "PASS" if all(c["mismatchedPixels"] == 0 for c in comparisons.values()) else "FAIL"}


def loading_source_asset(name):
    return "indra/newview/skins/default/textures/bottomtray/" + name + ".png"


def loading_asset_rows(case):
    assets = case.get("assets")
    expected = {item[0] for item in LOADING_ASSETS}
    need(isinstance(assets, list) and len(assets) == len(expected), "Expected all four loading assets")
    need(all(isinstance(asset, dict) and asset.get("name") in expected for asset in assets),
         "Unknown loading asset")
    need(len({asset["name"] for asset in assets}) == len(expected), "Duplicate loading asset")
    return {asset["name"]: asset for asset in assets}


def validate_ui_loading_report(report, mode):
    validate_gpu_mode(report, mode)
    case = report.get("cases", {}).get("npot_ui_loading")
    need(isinstance(case, dict) and case.get("status") == "PASS", "Missing loading production case")
    for key in ("productionHooksUsed", "gpuReadbackVerified", "actualUIImageListCallbackUsed", "gpuResourceReset"):
        need(case.get(key) is True, "Loading production assertion missing: " + key)
    need(case.get("producerDelivery") in ("protected_raw_producer_adapter", "production_local_file"),
         "Unknown loading producer delivery")
    for key in ("networkFetchUsed", "fullFloaterRendered", "removedDeviceTested"):
        need(case.get(key) is False, "Loading coverage declaration missing: " + key)
    need(case.get("targetWidth") == case.get("targetHeight") == 128, "Wrong loading target extent")
    assets = loading_asset_rows(case)
    total = 0
    for name, prefix, opaque_minimum, transparent_minimum, aged_before_draw in LOADING_ASSETS:
        asset = assets[name]
        need(asset.get("status") == "PASS", "Loading asset reported failure: " + name)
        need(asset.get("sourceAsset") == loading_source_asset(name) and asset.get("artifactPrefix") == prefix,
             "Wrong loading asset identity: " + name)
        for key in ("originalWidth", "originalHeight", "paddedWidth", "paddedHeight", "wrongWorldAliasWidth",
                    "uiBackingWidth", "uiBackingHeight", "uiBackingBytes", "simulatedAgedFrameTicks",
                    "callbackNotifications", "renderedPendingFrames", "renderedRepeatFrames"):
            need(type(asset.get(key)) is int, "Integer loading evidence missing: " + key)
        need(all(0 < asset["original" + axis] < asset["padded" + axis] == asset["uiBacking" + axis]
                 for axis in ("Width", "Height")), "Padded loading backing missing: " + name)
        need(0 < asset["wrongWorldAliasWidth"] < asset["paddedWidth"], "Unpadded world alias not exercised")
        need(asset["uiBackingBytes"] == asset["paddedWidth"] * asset["paddedHeight"] * 4,
             "Wrong loading backing byte inventory")
        total += asset["uiBackingBytes"]
        need(asset["callbackNotifications"] == 1 and asset.get("callbackPendingBeforeDelivery") is True
             and asset.get("callbackRemovedAfterDispatch") is True, "Production loading callback not completed once")
        need(asset.get("neverDrawnBeforeAging") is aged_before_draw, "Missing never-drawn aging coverage")
        need(asset["simulatedAgedFrameTicks"] >= 960 and asset["renderedPendingFrames"] == 4
             and asset["renderedRepeatFrames"] == 24, "Missing loading aging/repeat coverage")
        need(asset.get("oracleTolerance") == 3 and asset.get("gradientPixelsExcluded") is True,
             "Wrong loading oracle policy")
        for key, minimum in (("opaquePixelsByQuadrant", opaque_minimum),
                             ("transparentPixelsByQuadrant", transparent_minimum)):
            values = asset.get(key)
            need(isinstance(values, list) and len(values) == 4 and
                 all(type(value) is int and value >= minimum for value in values),
                 "Missing loading PNG quadrant landmarks: " + name + "/" + key)
    need(type(case.get("selectedUiBackingBytes")) is int and case["selectedUiBackingBytes"] == total,
         "Wrong total loading backing byte inventory")
    return case


def pixel_difference(left, right, tolerance, mask=None):
    need(len(left) == len(right) and len(left) % 4 == 0, "Pixel comparison extent mismatch")
    compared = mismatches = maximum = 0
    for offset in range(0, len(left), 4):
        if mask is not None and not mask[offset // 4]:
            continue
        compared += 1
        error = max(abs(left[offset + channel] - right[offset + channel]) for channel in range(4))
        maximum = max(maximum, error)
        mismatches += error > tolerance
    return {"pixelsCompared": compared, "mismatchedPixels": mismatches,
            "maxChannelError": maximum, "tolerancePerChannel": tolerance}


def loading_png_oracle(source, width, height, background):
    """Independent blend/mask/landmark calculation from the decoded real PNG bytes."""
    need(type(width) is int and type(height) is int and 0 < width <= 120 and 0 < height <= 120,
         "Loading source extent does not fit the fixed target")
    need(len(source) == width * height * 4, "Loading source RGBA length mismatch")
    need(len(background) == 128 * 128 * 4, "Loading background RGBA length mismatch")
    oracle, mask = bytearray(background), bytearray([1]) * (128 * 128)
    opaque, transparent = [0] * 4, [0] * 4
    for y in range(height):
        for x in range(width):
            src = (y * width + x) * 4
            pixel = (127 - (8 + y)) * 128 + 8 + x
            dst, alpha = pixel * 4, source[src + 3]
            # Integer equivalent of positive std::lround in the fixture.
            for channel in range(4):
                foreground = source[src + channel] if channel < 3 else 255
                oracle[dst + channel] = (foreground * alpha + background[dst + channel] * (255 - alpha) + 127) // 255
            quadrant = (2 if y >= height // 2 else 0) | (1 if x >= width // 2 else 0)
            opaque[quadrant] += alpha >= 250
            transparent[quadrant] += alpha <= 5
            mask[pixel] = int(alpha <= 5 or alpha >= 250)
    return bytes(oracle), bytes(mask), opaque, transparent


def validate_ui_loading_pixels(folder, case):
    """Read every loading GPU artifact; fixture counters cannot grant a pass."""
    need(case.get("targetWidth") == case.get("targetHeight") == 128, "Wrong loading target extent")
    assets, results = loading_asset_rows(case), {}
    for name, prefix, opaque_minimum, transparent_minimum, _ in LOADING_ASSETS:
        asset, images, pins = assets[name], {}, {}
        need(asset.get("artifactPrefix") == prefix, "Wrong loading artifact prefix")
        for stage in ("initial", "delayed", "repeat", "reset", "background", "oracle", "source"):
            path = Path(folder) / (prefix + "_" + stage + ".rgba")
            need(path.is_file(), "Loading pixel artifact missing: " + name + "/" + stage)
            pixels = path.read_bytes()
            if stage != "source":
                need(len(pixels) == 128 * 128 * 4, "Loading RGBA artifact length mismatch: " + stage)
            images[stage], pins[stage] = pixels, pin(path)
        mask_path = Path(folder) / (prefix + "_oracle_mask.bin")
        landmarks_path = Path(folder) / (prefix + "_landmarks.json")
        need(mask_path.is_file() and landmarks_path.is_file(), "Loading mask/landmarks artifact missing")
        mask = mask_path.read_bytes()
        oracle, expected_mask, opaque, transparent = loading_png_oracle(
            images["source"], asset.get("originalWidth"), asset.get("originalHeight"), images["background"])
        need(mask == expected_mask, "Loading oracle mask disagrees with decoded PNG alpha")
        need(images["oracle"] == oracle, "Loading oracle pixels disagree with decoded PNG/background")
        need(sum(mask) >= 500 and asset.get("oraclePixelsCompared") == sum(mask), "Wrong loading oracle coverage")
        need(asset.get("oracleTolerance") == 3 and asset.get("gradientPixelsExcluded") is True,
             "Wrong loading oracle policy")
        for actual, key, minimum in ((opaque, "opaquePixelsByQuadrant", opaque_minimum),
                                     (transparent, "transparentPixelsByQuadrant", transparent_minimum)):
            need(asset.get(key) == actual and all(value >= minimum for value in actual),
                 "Decoded PNG loading quadrant landmarks missing or inconsistent: " + name)
        landmarks = json.loads(landmarks_path.read_text(encoding="utf-8-sig"))
        need(landmarks.get("sourceWidth") == asset["originalWidth"] and
             landmarks.get("sourceHeight") == asset["originalHeight"] and
             landmarks.get("opaquePixelsByQuadrant") == opaque and
             landmarks.get("transparentPixelsByQuadrant") == transparent, "Loading landmark artifact disagrees with PNG")
        pins.update(oracleMask=pin(mask_path), landmarks=pin(landmarks_path))
        comparisons = {}
        for stage in ("initial", "delayed", "repeat", "reset"):
            comparisons[stage + "Oracle"] = pixel_difference(images[stage], oracle, 3, mask)
        for label, stage in (("temporal", "delayed"), ("repeat", "repeat"), ("reset", "reset")):
            comparisons[label] = pixel_difference(images[stage], images["initial"], 1)
        results[name] = {"artifacts": pins, "comparisons": comparisons,
                         "independentlyCalculatedOpaqueQuadrants": opaque,
                         "independentlyCalculatedTransparentQuadrants": transparent,
                         "status": "PASS" if all(c["mismatchedPixels"] == 0 for c in comparisons.values()) else "FAIL"}
    return {"assets": results, "status": "PASS" if all(row["status"] == "PASS" for row in results.values()) else "FAIL"}


def validate_ui_floaters_report(report, mode, group="npot_ui_floaters"):
    validate_gpu_mode(report, mode)
    case = report.get("cases", {}).get(group)
    need(isinstance(case, dict) and case.get("status") == "PASS", "Missing complete-floater production case")
    for key in ("productionHooksUsed", "gpuReadbackVerified", "fullFloaterBuilt", "fullFloaterRendered",
                "actualUIImageListCallbackUsed", "independentScaledWidgetOracleVerified"):
        need(case.get(key) is True, "Full-floater production assertion missing: " + key)
    need(case.get("producerDelivery") == "protected_raw_producer_adapter", "Wrong full-floater producer coverage")
    for key in ("networkFetchUsed", "actualFileFetchWorkerUsed", "fontPixelsOracleVerified", "deviceLossTested",
                "gradientPixelsExcluded"):
        need(case.get(key) is False, "Full-floater coverage declaration missing: " + key)
    for key in ("localAssetsDecoded", "loadedCallbacksCompleted", "cameraViewCount", "movementViewCount",
                "simulatedAgedFrameTicks", "reclaimReturnedBytes", "oraclePixelsCompared"):
        need(type(case.get(key)) is int, "Integer full-floater evidence missing: " + key)
    need(case["localAssetsDecoded"] >= 2 and case["loadedCallbacksCompleted"] >= 2,
         "Real full-floater assets/callbacks not exercised")
    need(case["cameraViewCount"] > 1 and case["movementViewCount"] > 1, "Complete widget trees were not built")
    need(case["simulatedAgedFrameTicks"] >= 960 and case["reclaimReturnedBytes"] >= 0,
         "Full-floater close/reclaim/age lifecycle not exercised")
    need(case.get("targetWidth") == case.get("targetHeight") == 512 and case.get("oracleTolerance") == 3,
         "Wrong full-floater extent/oracle tolerance")
    need(case.get("widgetMetadataFile") == "floater_widgets.json", "Wrong full-floater widget metadata identity")
    if group == "npot_ui_floaters":
        need(case.get("nativeUiSubpassPath", "direct_subpass0") == "direct_subpass0" and
             case.get("uiCacheScenario") is None, "Default floater group unexpectedly used the cache scenario")
    return case


def floater_widget_metadata(metadata):
    need(metadata.get("targetWidth") == metadata.get("targetHeight") == 512, "Wrong widget metadata extent")
    need(metadata.get("sourceRows") == "bottom-up" and metadata.get("outputRows") == "top-down" and
         metadata.get("sampling") == "bilinear_center_sample_padded_rgba" and metadata.get("uiScale") == [1, 1]
         and metadata.get("gradientPixelsExcluded") is False, "Wrong full-floater sampling contract")
    widgets = metadata.get("widgets")
    expected = {item[0] for item in FLOATER_WIDGETS}
    need(isinstance(widgets, list) and len(widgets) == 2 and
         all(isinstance(widget, dict) and widget.get("name") in expected for widget in widgets),
         "Expected both actual full-floater widgets")
    need(len({widget["name"] for widget in widgets}) == 2, "Duplicate full-floater widget")
    rows = {widget["name"]: widget for widget in widgets}
    for name, image, width, height in FLOATER_WIDGETS:
        widget = rows[name]
        need(widget.get("imageName") == image and widget.get("sourceAsset") == loading_source_asset(image),
             "Wrong actual full-floater image: " + name)
        need(widget.get("sourceWidth") == width and widget.get("sourceHeight") == height,
             "Wrong actual full-floater PNG extent")
        need(all(type(widget.get("padded" + axis)) is int and widget["padded" + axis] == 1 << (extent - 1).bit_length()
                 for axis, extent in (("Width", width), ("Height", height))), "Wrong full-floater padded backing extent")
        need(type(widget.get("wrongWorldAliasWidth")) is int and
             0 < widget["wrongWorldAliasWidth"] < widget["paddedWidth"], "Competing unpadded widget alias not GPU-resident")
        rect = widget.get("rectLTRB")
        need(isinstance(rect, list) and len(rect) == 4 and all(type(value) is int for value in rect), "Missing actual widget screen rectangle")
        left, top, right, bottom = rect
        need(0 <= left < right <= 512 and 0 <= bottom < top <= 512, "Widget rectangle outside target")
        need((right - left, top - bottom) != (width, height), "Widget did not exercise scaled rendering")
    return rows


def scaled_floater_oracle(metadata, sources, background):
    """Bilinear POT-resource sampling and straight-alpha blend over the control frame."""
    widgets = floater_widget_metadata(metadata)
    need(len(background) == 512 * 512 * 4, "Full-floater background length mismatch")
    oracle, mask, landmark_rows = bytearray(background), bytearray(512 * 512), {}
    for name, _, width, height in FLOATER_WIDGETS:
        widget, source = widgets[name], sources[name]
        need(len(source) == width * height * 4, "Full-floater source RGBA length mismatch")
        left, top, right, bottom = widget["rectLTRB"]
        dest_width, dest_height = right - left, top - bottom
        opaque, transparent = [0] * 4, [0] * 4
        def sample(x, y, channel):
            x = min(max(x, 0), widget["paddedWidth"] - 1)
            y = min(max(y, 0), widget["paddedHeight"] - 1)
            return source[(y * width + x) * 4 + channel] if x < width and y < height else 0
        for dy in range(dest_height):
            for dx in range(dest_width):
                sx, sy = (dx + 0.5) * width / dest_width - 0.5, (dy + 0.5) * height / dest_height - 0.5
                ix, iy = math.floor(sx), math.floor(sy)
                fx, fy = sx - ix, sy - iy
                sampled = [sum(sample(ix + xx, iy + yy, channel) * (fx if xx else 1.0 - fx) *
                               (fy if yy else 1.0 - fy) for yy in range(2) for xx in range(2)) for channel in range(4)]
                pixel = (511 - (bottom + dy)) * 512 + left + dx
                need(mask[pixel] == 0, "Independent full-floater widget rectangles overlap")
                mask[pixel] = 1
                offset, alpha = pixel * 4, sampled[3] / 255.0
                for channel in range(4):
                    foreground = sampled[channel] if channel < 3 else 255.0
                    oracle[offset + channel] = math.floor(foreground * alpha + background[offset + channel] * (1.0 - alpha) + 0.5)
                quadrant = (2 if dy >= dest_height // 2 else 0) | (1 if dx >= dest_width // 2 else 0)
                opaque[quadrant] += sampled[3] >= 250.0
                transparent[quadrant] += sampled[3] <= 5.0
        landmark_rows[name] = {"opaquePixelsByQuadrant": opaque, "transparentPixelsByQuadrant": transparent}
    return bytes(oracle), bytes(mask), landmark_rows


def validate_ui_floaters_pixels(folder, case):
    need(case.get("widgetMetadataFile") == "floater_widgets.json", "Wrong widget metadata filename")
    need(case.get("targetWidth") == case.get("targetHeight") == 512, "Wrong full-floater target extent")
    images, pins, sources = {}, {}, {}
    for stage in ("initial", "repeat", "delayed", "background", "oracle"):
        path = Path(folder) / ("floater_" + stage + ".rgba")
        need(path.is_file(), "Full-floater GPU artifact missing: " + stage)
        images[stage] = path.read_bytes()
        need(len(images[stage]) == 512 * 512 * 4, "Full-floater RGBA length mismatch: " + stage)
        pins[stage] = pin(path)
    metadata_path, mask_path = Path(folder) / "floater_widgets.json", Path(folder) / "floater_oracle_mask.bin"
    need(metadata_path.is_file() and mask_path.is_file(), "Full-floater widget metadata/mask missing")
    metadata = json.loads(metadata_path.read_text(encoding="utf-8-sig"))
    widgets = floater_widget_metadata(metadata)
    for name, _, _, _ in FLOATER_WIDGETS:
        path = Path(folder) / ("floater_" + name + "_source.rgba")
        need(path.is_file(), "Actual full-floater PNG RGBA missing: " + name)
        sources[name], pins[name + "Source"] = path.read_bytes(), pin(path)
    oracle, mask, landmarks = scaled_floater_oracle(metadata, sources, images["background"])
    need(mask_path.read_bytes() == mask, "Full-floater mask does not cover all actual widget pixels")
    need(images["oracle"] == oracle, "Full-floater oracle differs from independent bilinear PNG model")
    need(type(case.get("oraclePixelsCompared")) is int and case["oraclePixelsCompared"] == sum(mask),
         "Full-floater oracle pixel inventory mismatch")
    need(case.get("gradientPixelsExcluded") is False and case.get("oracleTolerance") == 3,
         "Full-floater gradient/tolerance contract mismatch")
    for name, _, _, _ in FLOATER_WIDGETS:
        for key, minimum in (("opaquePixelsByQuadrant", 5), ("transparentPixelsByQuadrant", 10)):
            values = landmarks[name][key]
            need(widgets[name].get(key) == values and all(value >= minimum for value in values),
                 "Independent scaled-widget quadrant landmarks missing or inconsistent: " + name)
    comparisons = {stage + "Oracle": pixel_difference(images[stage], oracle, 3, mask)
                   for stage in ("initial", "repeat", "delayed")}
    comparisons.update(temporal=pixel_difference(images["repeat"], images["initial"], 1),
                       delayed=pixel_difference(images["delayed"], images["initial"], 1))
    pins.update(widgetMetadata=pin(metadata_path), oracleMask=pin(mask_path))
    return {"artifacts": pins, "widgetMetadata": metadata, "independentLandmarks": landmarks,
            "comparisons": comparisons, "status": "PASS" if all(row["mismatchedPixels"] == 0 for row in comparisons.values()) else "FAIL"}


def validate_ui_cache_scenario(scenario, require_pass=True):
    need(isinstance(scenario, dict) and scenario.get("status") in ("PASS", "FAIL"), "Missing actual UI-cache scenario")
    if require_pass:
        need(scenario["status"] == "PASS", "Actual UI-cache scenario reported a regression")
    need(scenario.get("actualDisplayUi2dUsed") is True and scenario.get("actualTraceSamplesUsed") is True and
         scenario.get("actualDynamicWidget") == "LLStatBar", "Actual display traversal/dynamic trace widget missing")
    for key in ("cacheHitsBefore", "cacheHitsAfter", "cacheMissesAfter", "cacheBypassedAfter",
                "dynamicChangedPixels", "dynamicRepeatMismatchedPixels", "outsideDynamicMismatchedPixels",
                "staticOracleMismatchedPixels", "opaqueGreenLandmarksPerFrame", "lowGreenLandmarkErrors",
                "highGreenLandmarkErrors", "highRepeatGreenLandmarkErrors"):
        need(type(scenario.get(key)) is int and scenario[key] >= 0, "Invalid UI-cache integer evidence: " + key)
    need(scenario["cacheHitsAfter"] >= scenario["cacheHitsBefore"] + 3 and scenario["cacheMissesAfter"] > 0,
         "Actual UI cache did not record both misses and repeated hits")
    need(all(scenario.get(key) is True for key in ("lowFrameCacheHit", "highFrameCacheHit", "highRepeatFrameCacheHit")),
         "Measured low/high/repeat frames were not actual UI-cache hits")
    need(scenario.get("sampleLow") == 25 and scenario.get("sampleHigh") == 75,
         "Wrong actual dynamic LLTrace samples")
    for key, expected in (("meanLow", 25), ("meanHigh", 75), ("meanHighRepeat", 75)):
        value = scenario.get(key)
        need(type(value) in (int, float) and math.isfinite(value) and abs(value - expected) < 0.01,
             "Dynamic mean does not match the controlled actual sample: " + key)
    rect = scenario.get("dynamicRectLTRB")
    need(isinstance(rect, list) and len(rect) == 4 and all(type(value) is int for value in rect),
         "Actual dynamic widget screen rectangle missing")
    left, top, right, bottom = rect
    need(0 <= left < right <= 512 and 0 <= bottom < top <= 512 and right - left == 160 and top - bottom == 60,
         "Wrong actual LLStatBar extent")
    need(scenario["opaqueGreenLandmarksPerFrame"] == 4, "Expected four independent mean-line landmarks per frame")
    return scenario


def validate_ui_floaters_cache_report(report, mode):
    case = validate_ui_floaters_report(report, mode, "npot_ui_floaters_cache")
    need(case.get("nativeUiSubpassPath") == "production_display_ui2d_subpass1_2",
         "Real cacheable subpass1/dynamic subpass2 production traversal missing")
    scenario = validate_ui_cache_scenario(case.get("uiCacheScenario"))
    need(scenario["dynamicChangedPixels"] >= 16 and all(scenario[key] == 0 for key in
         ("dynamicRepeatMismatchedPixels", "outsideDynamicMismatchedPixels", "staticOracleMismatchedPixels",
          "lowGreenLandmarkErrors", "highGreenLandmarkErrors", "highRepeatGreenLandmarkErrors")),
         "Actual UI-cache scenario reported stale/damaged dynamic or static pixels")
    return case


def validate_ui_floaters_cache_pixels(folder, case):
    base = validate_ui_floaters_pixels(folder, case)
    scenario = validate_ui_cache_scenario(case.get("uiCacheScenario"), require_pass=False)
    scenario_path = Path(folder) / "floater_cache_scenario.json"
    need(scenario_path.is_file(), "Actual UI-cache scenario artifact missing")
    recorded = load_json_output(scenario_path.read_text(encoding="utf-8-sig"), "actualDynamicWidget")
    need(recorded == scenario, "UI-cache scenario artifact differs from fixture report")
    images, pins = {}, {"scenario": pin(scenario_path)}
    for stage in ("low", "high", "high_repeat"):
        path = Path(folder) / ("floater_cache_" + stage + ".rgba")
        need(path.is_file() and path.stat().st_size == 512 * 512 * 4, "Actual UI-cache GPU readback missing/truncated: " + stage)
        images[stage], pins[stage] = path.read_bytes(), pin(path)
    mask_path = Path(folder) / "floater_cache_dynamic_mask.bin"
    need(mask_path.is_file(), "Actual dynamic widget mask missing")
    left, top, right, bottom = scenario["dynamicRectLTRB"]
    dynamic_mask = bytearray(512 * 512)
    for y in range(bottom, top):
        offset = (511 - y) * 512 + left
        dynamic_mask[offset:offset + right - left] = bytes([1]) * (right - left)
    need(mask_path.read_bytes() == dynamic_mask, "UI-cache dynamic mask differs from the complete actual widget rectangle")
    outside_mask = bytes(1 - value for value in dynamic_mask)
    png_mask = (Path(folder) / "floater_oracle_mask.bin").read_bytes()
    need(not any(a and b for a, b in zip(dynamic_mask, png_mask)), "Dynamic widget overlaps independent PNG targets")
    oracle = (Path(folder) / "floater_oracle.rgba").read_bytes()
    comparisons = {
        "dynamicChange": pixel_difference(images["high"], images["low"], 1, dynamic_mask),
        "dynamicRepeat": pixel_difference(images["high_repeat"], images["high"], 1, dynamic_mask),
        "outsideDynamic": pixel_difference(images["high"], images["low"], 1, outside_mask),
        "outsideDynamicRepeat": pixel_difference(images["high_repeat"], images["high"], 1, outside_mask),
        "repeatWholeFrame": pixel_difference(images["high_repeat"], images["high"], 1),
    }
    for stage in ("low", "high", "high_repeat"):
        comparisons[stage + "Oracle"] = pixel_difference(images[stage], oracle, 3, png_mask)
    landmarks = {}
    for stage, sample in (("low", 25), ("high", 75), ("high_repeat", 75)):
        # Use the controlled samples, after separately checking the real means.
        # LLStatBar::draw places an opaque green mean line at this actual X.
        x = left + int(sample * (right - left) / 100)
        values = []
        for dy in (25, 30, 35, 40):
            y = bottom + dy
            offset = ((511 - y) * 512 + x) * 4
            rgba = list(images[stage][offset:offset + 4])
            error = max(abs(a - b) for a, b in zip(rgba, (0, 255, 0, 255)))
            values.append({"screenXY": [x, y], "rgba": rgba, "maxChannelError": error, "matched": error <= 1})
        landmarks[stage] = values
    claimed_counts = {
        "dynamicChangedPixels": comparisons["dynamicChange"]["mismatchedPixels"],
        "dynamicRepeatMismatchedPixels": comparisons["dynamicRepeat"]["mismatchedPixels"],
        "outsideDynamicMismatchedPixels": comparisons["outsideDynamic"]["mismatchedPixels"],
        "staticOracleMismatchedPixels": sum(comparisons[stage + "Oracle"]["mismatchedPixels"] for stage in images),
        "lowGreenLandmarkErrors": sum(not value["matched"] for value in landmarks["low"]),
        "highGreenLandmarkErrors": sum(not value["matched"] for value in landmarks["high"]),
        "highRepeatGreenLandmarkErrors": sum(not value["matched"] for value in landmarks["high_repeat"]),
    }
    consistent = all(scenario[key] == value for key, value in claimed_counts.items())
    passed = (base["status"] == "PASS" and scenario["status"] == "PASS" and consistent and claimed_counts["dynamicChangedPixels"] >= 16 and
              all(row["mismatchedPixels"] == 0 for key, row in comparisons.items() if key != "dynamicChange") and
              all(value["matched"] for rows in landmarks.values() for value in rows))
    pins["dynamicMask"] = pin(mask_path)
    return {"status": "PASS" if passed else "FAIL", "baseFloaterPixels": base, "scenario": scenario,
            "artifacts": pins, "comparisons": comparisons, "greenLandmarks": landmarks,
            "independentlyRecomputedCounters": claimed_counts, "reportedCountersMatchRawPixels": consistent}


def included_fixture_sources(source, explicit=()):
    """Follow only quoted local implementation includes; never scan viewer headers."""
    source = Path(source).resolve()
    seen, result = {source}, []
    def visit(path):
        if not path.is_file():
            raise Incomplete("Included fixture source missing: " + str(path))
        text = path.read_text(encoding="utf-8-sig")
        for name in re.findall(r'^\s*#\s*include\s*"([^"\r\n]+\.cpp)"', text, re.MULTILINE):
            child = (path.parent / name).resolve()
            if child not in seen:
                seen.add(child)
                result.append(child)
                visit(child)
    visit(source)
    for path in explicit:
        path = Path(path).resolve()
        if path not in seen:
            seen.add(path)
            result.append(path)
            visit(path)
    return result


def fixture_included_sources(repo, group, source=None):
    if source is None:
        source = repo / "scripts/tests" / FIXTURE_FILENAMES[group]
    return included_fixture_sources(source)


def fixture_group_requirements(group):
    """Required app dependencies are explicit, never inferred from source text."""
    app = group in APP_FIXTURE_GROUPS
    return {"requiresCaBundle": app, "extraProductionObjects": ("llappviewerwin32.obj",) if app else ()}


def verify_extra_object_provenance(metadata, group):
    objects = metadata.get("buildInputs", {}).get("objects", [])
    verified = []
    for name in fixture_group_requirements(group)["extraProductionObjects"]:
        matching = [item for item in objects if isinstance(item, dict) and Path(item.get("path", "")).name.casefold() == name]
        if len(matching) != 1:
            raise Incomplete("Required app production-object pin missing: " + name)
        item = matching[0]
        if not Path(item["path"]).is_file() or pin(item["path"]) != item:
            raise Incomplete("Required app production-object pin changed: " + name)
        verified.append(item)
    return verified


def snapshot_fixture_sources(source, included_sources, scratch):
    folder = scratch / "inputs"
    folder.mkdir(exist_ok=False)
    snapshots = []
    for index, path in enumerate([source, *included_sources]):
        original = pin(path)
        target = folder / (f"{index:02d}_" + path.name)
        with target.open("xb") as stream:
            stream.write(path.read_bytes())
        need(pin(path) == original, "Fixture source changed while snapshotting")
        copied = pin(target)
        need(copied["sha256"] == original["sha256"] and copied["bytes"] == original["bytes"],
             "Fixture source snapshot differs from original")
        target.chmod(stat.S_IREAD)
        snapshots.append({"source": original, "snapshot": copied, "readOnly": True})
    return snapshots


def copy_fixture_runtime_assets(build, scratch):
    source = build / "newview/Release/ca-bundle.crt"
    if not source.is_file():
        raise Incomplete("Production ca-bundle.crt missing: " + str(source))
    original = pin(source)
    target = scratch / "ca-bundle.crt"
    with target.open("xb") as stream:
        stream.write(source.read_bytes())
    copied = pin(target)
    need(original["bytes"] > 0 and copied["sha256"] == original["sha256"] and copied["bytes"] == original["bytes"],
         "CA runtime asset copy differs from production source")
    need(pin(source) == original, "Production CA runtime asset changed while copying")
    return {"caBundle": {"source": original, "copy": copied}}


def validate_fixture_runtime_assets(exe, metadata, require_ca_bundle=False):
    required = require_ca_bundle or metadata.get("requiresCaBundle") is True
    assets = metadata.get("runtimeAssets", {})
    ca = assets.get("caBundle") if isinstance(assets, dict) else None
    if ca is None:
        if required:
            raise Incomplete("App/HTTP fixture requires pinned ca-bundle.crt beside its executable")
        return {"status": "LEGACY_NOT_REQUIRED", "caBundleRequired": False}
    need(isinstance(ca, dict) and isinstance(ca.get("source"), dict) and isinstance(ca.get("copy"), dict),
         "Malformed CA runtime asset provenance")
    expected_copy = (Path(exe).parent / "ca-bundle.crt").resolve()
    need(Path(ca["copy"].get("path", "")).resolve() == expected_copy, "CA runtime asset is not beside the fixture executable")
    for label in ("source", "copy"):
        recorded = ca[label]
        path = Path(recorded["path"])
        if not path.is_file():
            raise Incomplete("CA runtime asset missing: " + label)
        need(pin(path) == recorded, "CA runtime asset changed: " + label)
    need(ca["source"]["bytes"] > 0 and ca["source"]["bytes"] == ca["copy"]["bytes"] and
         ca["source"]["sha256"] == ca["copy"]["sha256"], "CA runtime asset provenance is not byte-identical")
    return {"status": "PASS", "caBundleRequired": required, "caBundle": ca}


def reuse_fixture_provenance(exe, source, manifest, included_sources=(), group=None):
    if not manifest.is_file():
        raise Incomplete("--fixture-exe requires its previous runner build report")
    previous = json.loads(manifest.read_text(encoding="utf-8-sig"))
    included_sources = included_fixture_sources(source, included_sources)
    source_pin = previous.get("buildInputs", {}).get("source")
    binary_pin = previous.get("fixtureExecutable")
    if not source.is_file() or source_pin != pin(source) or binary_pin != pin(exe):
        raise Incomplete("Reused fixture executable/source does not match build metadata")
    if previous.get("buildExecution", {}).get("exitCode") != 0:
        raise Incomplete("Reused fixture has no successful production-object build")
    included_pins = [pin(path) for path in included_sources if path.is_file()]
    recorded_includes = previous.get("buildInputs", {}).get("includedSources")
    provenance_field = "buildInputs.includedSources"
    if included_pins and recorded_includes is None:
        # The first loading-only compile recorded both files at the report root.
        # Accept that exact evidence layout without weakening the two-source pin.
        dependencies = previous.get("fixtureDependencies", [])
        if isinstance(dependencies, list) and all(dependencies.count(item) == 1 for item in [source_pin, *included_pins]):
            recorded_includes = included_pins
            provenance_field = "fixtureDependencies"
    if len(included_pins) != len(included_sources) or (recorded_includes or []) != included_pins:
        raise Incomplete("Reused fixture included source does not match build metadata")
    recorded_group = previous.get("fixtureGroup")
    compatible_floater_build = recorded_group in FLOATER_GROUPS and group in FLOATER_GROUPS
    if group is not None and recorded_group not in (None, group) and not compatible_floater_build:
        raise Incomplete("Reused executable was built for a different fixture group")
    effective_group = group if group is not None else previous.get("fixtureGroup")
    required_ca = fixture_group_requirements(effective_group)["requiresCaBundle"] or previous.get("requiresCaBundle") is True
    extra_objects = verify_extra_object_provenance(previous, effective_group)
    runtime = validate_fixture_runtime_assets(exe, previous, required_ca)
    return {"buildReport": pin(manifest), "source": source_pin, "executable": binary_pin,
            "includedSources": included_pins, "includedSourceMetadataField": provenance_field,
            "runtimeAssets": previous.get("runtimeAssets", {}), "requiresCaBundle": required_ca,
            "runtimeAssetVerification": runtime,
            "extraProductionObjects": extra_objects,
            "productionObjects": previous["buildInputs"].get("objects", []),
            "note": "These are the reused executable's linked objects, not a claim about the current viewer build"}


def historical_ui_findings(path):
    path = Path(path)
    need(path.stat().st_size <= 64 * 1024 * 1024, "Historical log exceeds64MiB")
    findings = []
    # Preserve physical LF line numbers: universal newline/splitlines corrupt these logs.
    for number, line in enumerate(path.read_bytes().decode("utf-8-sig", errors="replace").split("\n"), 1):
        if "Cam_Rotate_Out" not in line:
            continue
        ui = re.search(r"\bui=(\d+)x(\d+)", line)
        srv = re.search(r"\bsrvSize=(\d+)x(\d+)", line)
        original = re.search(r"\boriginal=(\d+)x(\d+)", line)
        uv = re.search(r"\buvMinMax=([\d.eE+,-]+)", line)
        matrix = re.search(r"\btexMatrix=([\d.eE+,-]+)", line)
        if not (ui and srv and original and uv and matrix and "srv=world-or-rtt" in line):
            continue
        expected = [int(ui[1]), int(ui[2])]
        actual = [int(srv[1]), int(srv[2])]
        orig = [int(original[1]), int(original[2])]
        bounds = [float(value) for value in uv[1].split(",")]
        transform = [float(value) for value in matrix[1].split(",")]
        if len(bounds) != 4 or not all(expected):
            continue
        # A deliberate compensating UV matrix could make an unpadded alias valid.
        # Only diagnose the recorded identity-transform failure, not that case.
        if len(transform) != 6 or any(abs(a - b) > 1e-5 for a, b in zip(transform, (1, 0, 0, 0, 1, 0))):
            continue
        # Mip selection changes pixel count, not normalized content coordinates.
        # A power-of-two downsample of the entire padded resource is legitimate.
        scaled_padded_resource = any(
            actual == [max(1, extent >> shift) for extent in expected] for shift in range(16))
        clipped_npot_uv = (all(0 < orig[i] < expected[i] for i in (0, 1)) and
                           abs(bounds[0]) < 1e-5 and abs(bounds[1]) < 1e-5 and
                           all(abs(bounds[i + 2] - orig[i] / expected[i]) < 0.005 for i in (0, 1)))
        if clipped_npot_uv and not scaled_padded_resource and any(actual[i] < expected[i] for i in (0, 1)):
            findings.append({"line": number, "regression": "local_npot_ui_uses_smaller_world_alias",
                             "ui": expected, "srvSize": actual, "original": orig,
                             "text": line.rstrip("\r")})
    return {"status": "REGRESSION_OBSERVED" if findings else "NO_MATCHING_EVIDENCE",
            "input": pin(path), "findings": findings,
            "scope": "Historical mapping assertion only; not current GPU pixel verification"}


def tlog_command(path, marker):
    raw = path.read_bytes()
    text = raw.decode("utf-16" if raw.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig", errors="replace")
    line = next((s for s in text.splitlines() if marker.casefold() in s.casefold()), None)
    if line is None:
        raise Incomplete(f"No {marker} command in {path}")
    return line


def tlog_tokens(path, marker):
    return shlex.split(tlog_command(path, marker), posix=False)


def raw_windows_tokens(line):
    """Keep response-file quoting, including escaped quotes inside /D values."""
    result = []
    index = 0
    while index < len(line):
        if line[index].isspace():
            index += 1
            continue
        start, quoted, slashes = index, False, 0
        while index < len(line):
            char = line[index]
            if char.isspace() and not quoted:
                break
            if char == '"' and slashes % 2 == 0:
                quoted = not quoted
            slashes = slashes + 1 if char == "\\" else 0
            index += 1
        need(not quoted, "Unterminated quote in compiler command")
        result.append(line[start:index])
    return result


def production_defines(line):
    tokens = raw_windows_tokens(line)
    defines, index = [], 0
    while index < len(tokens):
        token = tokens[index]
        if token == "/D":
            need(index + 1 < len(tokens), "Missing /D value in compiler command")
            defines.append("/D " + tokens[index + 1])
            index += 2
        else:
            if token.startswith("/D") and len(token) > 2:
                defines.append(token)
            index += 1
    return defines


def vcvars64():
    for base in (Path("C:/Program Files/Microsoft Visual Studio/2022"),
                 Path("C:/Program Files (x86)/Microsoft Visual Studio/2022")):
        for edition in ("Community", "BuildTools", "Professional", "Enterprise"):
            candidate = base / edition / "VC/Auxiliary/Build/vcvars64.bat"
            if candidate.is_file():
                return candidate
    raise Incomplete("Visual Studio2022 vcvars64.bat not found")


def fixture_vcvars64(build):
    cache = Path(build) / "CMakeCache.txt"
    if cache.is_file():
        configured = re.search(r"^CMAKE_GENERATOR_INSTANCE:[^=]+=(.*)$", cache.read_text(encoding="utf-8"), re.MULTILINE)
        instance = configured.group(1).strip().split(",version=", 1)[0] if configured else ""
        if instance:
            setup = Path(instance) / "VC/Auxiliary/Build/vcvars64.bat"
            if not setup.is_absolute() or not setup.is_file():
                raise Incomplete("CMake generator instance has no usable vcvars64.bat: " + instance)
            return setup
    return vcvars64()


def fixture_link_libraries(build, tokens):
    arguments = []
    inputs = []
    for token in tokens:
        path = (build / "newview" / token).resolve()
        if path.is_file():
            arguments.append(str(path))
            inputs.append(path)
        else:
            arguments.append(token)
    return arguments, inputs


def quote(path):
    value = str(path)
    need(not any(c in value for c in '\"\r\n%&|<>^!'), "Unsupported shell metacharacter in path")
    return '"' + value + '"'


def build_fixture(repo, build, source, run, env, report, included_sources=(), group="npot_ui"):
    if not source.is_file():
        raise Incomplete(f"Production NPOT GPU fixture missing: {source}")
    included_sources = included_fixture_sources(source, included_sources)
    for included in included_sources:
        if not included.is_file():
            raise Incomplete(f"Included production GPU fixture source missing: {included}")
    objdir = build / "newview/firestorm-bin.dir/Release"
    cltlog = objdir / "firestorm-bin.tlog/CL.command.1.tlog"
    linktlog = objdir / "firestorm-bin.tlog/link.command.1.tlog"
    if not cltlog.is_file() or not linktlog.is_file():
        raise Incomplete("Build viewer first: MSVC compile/link tlogs are missing")
    scratch = run / "build"
    scratch.mkdir(exist_ok=False)
    source_snapshots = snapshot_fixture_sources(source, included_sources, scratch)
    report["runtimeAssets"] = copy_fixture_runtime_assets(build, scratch)
    requirements = fixture_group_requirements(group)
    report["fixtureGroup"] = group
    report["requiresCaBundle"] = requirements["requiresCaBundle"]
    includes = []
    tokens = tlog_tokens(cltlog, "/I")
    index = 0
    while index < len(tokens):
        token = tokens[index].strip('"')
        if token in ("/I", "/external:I") and index + 1 < len(tokens):
            includes.append(token + quote(tokens[index + 1].strip('"')))
            index += 2
            continue
        for prefix in ("/external:I", "/I"):
            if token.startswith(prefix) and len(token) > len(prefix):
                includes.append(prefix + quote(token[len(prefix):].strip('"')))
                break
        index += 1
    libraries = [token.strip('"') for token in tlog_tokens(linktlog, "LLRENDER.LIB")
                 if token.strip('"').upper().endswith(".LIB") and not token.upper().startswith("/IMPLIB:")]
    need(any("llrender.lib" in item.casefold() for item in libraries), "No production llrender library")
    libraries, library_inputs = fixture_link_libraries(build, libraries)
    objects = {p.name.casefold(): p for p in objdir.glob("*.obj")}
    explicit_names = (*EXPLICIT_OBJECTS, *requirements["extraProductionObjects"])
    missing = [name for name in explicit_names if name not in objects]
    if missing:
        raise Incomplete("Missing production objects: " + ", ".join(missing))
    explicit = [objects[name] for name in explicit_names]
    support = sorted(p for name, p in objects.items()
                     if name not in explicit_names and name != "llappviewerwin32.obj")
    need(len(support) > 400, "Unexpectedly small production support-object inventory")
    report["buildInputs"] = {"source": source_snapshots[0]["source"], "compileTlog": pin(cltlog), "linkTlog": pin(linktlog),
                             "includedSources": [item["source"] for item in source_snapshots[1:]],
                             "sourceSnapshots": source_snapshots,
                             "extraProductionObjects": [pin(objects[name]) for name in requirements["extraProductionObjects"]],
                             "objects": [pin(p) for p in explicit + support],
                             "libraries": [pin(path) for path in library_inputs]}
    defines = production_defines(tlog_command(cltlog, "/I"))
    for required in ("GLM_ENABLE_EXPERIMENTAL", "GLM_FORCE_DEFAULT_ALIGNED_GENTYPES", "FIREDODO_VIEWER_HEADER_ABI_ID"):
        need(any(required in flag for flag in defines), "Production ABI define missing: " + required)
    report["productionDefines"] = defines
    flags = ["/nologo", "/c", "/MD", "/O2", "/Ob2", "/Zi", "/Fd" + quote(scratch / "compiler.pdb"),
             "/std:c++20", "/EHa", "/permissive-",
             "/Zc:wchar_t", "/GR", "/W3", "/WX", "/bigobj", "/external:W0",
             *defines, "/I" + quote(repo / "indra/newview"), *includes]
    stem = Path(FIXTURE_FILENAMES.get(group, "firedodo_" + group + "_regression.cpp")).stem
    obj = scratch / ("ui_npot.obj" if group == "npot_ui" else stem + ".obj")
    exe = scratch / (stem + ".exe")
    cl_rsp = scratch / "compile.rsp"
    cl_rsp.write_text("\n".join([*flags, quote(source), "/Fo" + quote(obj)]) + "\n", encoding="utf-8", newline="\n")
    setup = fixture_vcvars64(build)
    report["fixtureToolchain"] = {"vcvars64": pin(setup)}
    bat = ["@echo off", "setlocal DisableDelayedExpansion", "call " + quote(setup) + " >nul || exit /b 1",
           "cl.exe @" + quote(cl_rsp) + " || exit /b 2"]
    support_libs = []
    chunk = (len(support) + 2) // 3
    for index in range(3):
        lib = scratch / f"support_{index}.lib"
        rsp = scratch / f"support_{index}.rsp"
        rsp.write_text("\n".join(quote(p) for p in support[index * chunk:(index + 1) * chunk]) + "\n", encoding="utf-8", newline="\n")
        bat.append("lib.exe /NOLOGO /IGNORE:4006,4221 /OUT:" + quote(lib) + " @" + quote(rsp) + " || exit /b 3")
        support_libs.append(lib)
    link_rsp = scratch / "link.rsp"
    link_flags = ["/OUT:" + quote(exe), quote(obj), "/INCREMENTAL:NO", "/NOLOGO", "/SUBSYSTEM:CONSOLE",
                  "/DEBUG:FULL", "/PDB:" + quote(scratch / "fixture.pdb"),
                  "/LARGEADDRESSAWARE", "/OPT:REF", "/MACHINE:X64", "/NOEXP", "/NOIMPLIB",
                  "/IGNORE:4099,4217,4049", "/FORCE:MULTIPLE", "/NODEFAULTLIB:LIBCMT",
                  "/LIBPATH:" + quote(build / "newview"),
                  "/LIBPATH:" + quote(build / "packages/lib/release"),
                  "/LIBPATH:" + quote(build / "packages/lib/release/release"),
                  *[quote(p) for p in explicit + support_libs], *[quote(p) for p in libraries], "d3d12.lib", "dxgi.lib"]
    link_rsp.write_text("\n".join(link_flags) + "\n", encoding="utf-8", newline="\n")
    bat.append("link.exe @" + quote(link_rsp) + " || exit /b 5")
    script = scratch / "build.bat"
    script.write_text("\n".join(bat) + "\n", encoding="utf-8", newline="\n")
    print("Building production GPU fixture: " + group, flush=True)
    result = command(["cmd.exe", "/d", "/c", str(script)], scratch, env, scratch / "build", 540)
    report["buildExecution"] = result
    need(result["exitCode"] == 0 and not result["timedOut"], "GPU fixture compile/link failed; see build logs")
    symbols = scratch / "fixture.pdb"
    if symbols.is_file():
        report["fixtureSymbols"] = pin(symbols)
    # Object drift can otherwise silently mix a concurrently built viewer into the proof.
    for item in [report["fixtureToolchain"]["vcvars64"], report["buildInputs"]["source"], report["buildInputs"]["compileTlog"],
                 *report["buildInputs"]["includedSources"],
                 report["buildInputs"]["linkTlog"], *report["buildInputs"]["objects"],
                 *report["buildInputs"]["libraries"]]:
        need(pin(item["path"]) == item, "Production build input changed during fixture build")
    for snapshot in source_snapshots:
        need(pin(snapshot["snapshot"]["path"]) == snapshot["snapshot"], "Fixture source snapshot changed during build")
    report["runtimeAssetVerificationAfterBuild"] = validate_fixture_runtime_assets(exe, report)
    return exe


def run_ui_group(args, repo, build, group, folder, row):
    """One independently built fixture, with sequential isolated Retail/Debug runs."""
    folder.mkdir(parents=True, exist_ok=True)
    simple = group == "npot_ui"
    single = args.suite == group
    prefix = {"npot_ui_loading": "loading_", "npot_ui_floaters": "floater_",
              "npot_ui_floaters_cache": "cached_floater_"}.get(group, "")
    source_arg = getattr(args, prefix + "fixture_source")
    exe_arg = getattr(args, prefix + "fixture_exe")
    manifest_arg = getattr(args, prefix + "fixture_build_report")
    if not simple and single:
        source_arg = source_arg or args.fixture_source
        exe_arg = exe_arg or args.fixture_exe
        manifest_arg = manifest_arg or args.fixture_build_report
    source = (source_arg or repo / "scripts/tests" / FIXTURE_FILENAMES[group]).resolve()
    included = fixture_included_sources(repo, group, source)
    asset_names = ([loading_source_asset(item[0]) for item in LOADING_ASSETS] if group == "npot_ui_loading" else
                   [loading_source_asset(item[1]) for item in FLOATER_WIDGETS] if group in FLOATER_GROUPS else [UI_ASSET])
    asset_paths = [repo / name for name in asset_names]
    for asset in asset_paths:
        if not asset.is_file():
            raise Incomplete("Actual PNG asset missing: " + str(asset))
    row["sourceAssetsBefore"] = [pin(asset) for asset in asset_paths]
    if simple:
        row["sourceAssetBefore"] = row["sourceAssetsBefore"][0]
        row["pngLandmarkPolicy"] = {"minimumOpaquePixelsPerQuadrant": 25,
            "reason": "Actual78x78 semitransparent PNG has32/37/37/42 opaque pixels; gradient pixels are excluded from the opaque oracle mask"}
    try:
        if exe_arg:
            exe = exe_arg.resolve()
            if not exe.is_file():
                raise Incomplete("Fixture executable missing: " + str(exe))
            manifest = manifest_arg or exe.parent.parent / "report.json"
            row["fixtureProvenance"] = reuse_fixture_provenance(exe, source, manifest, included, group)
            row["runtimeAssets"] = row["fixtureProvenance"]["runtimeAssets"]
            row["requiresCaBundle"] = row["fixtureProvenance"]["requiresCaBundle"]
        else:
            env = isolated_environment(folder / "build-profile", build / "newview/Release")
            exe = build_fixture(repo, build, source, folder, env, row, included, group)
        row["fixtureExecutable"] = pin(exe)
        row["modes"] = []
        for mode in ("retail", "debug"):
            check_idle()
            profile = folder / mode
            env = isolated_environment(profile, build / "newview/Release")
            env["PATH"] = str(build / "packages/bin/release") + os.pathsep + env["PATH"]
            print(f"Running production GPU pixels: {group}/{mode}", flush=True)
            need([pin(asset) for asset in asset_paths] == row["sourceAssetsBefore"], "PNG changed before fixture execution")
            runtime_before = validate_fixture_runtime_assets(exe, row)
            scenario_args = ["--exercise-ui-cache"] if group == "npot_ui_floaters_cache" else []
            execution = command([exe, "--" + mode, *scenario_args, "--repo-root", repo, "--output-dir", profile],
                                profile, env, profile / "fixture", args.timeout)
            mode_row = {"mode": mode, "execution": execution, "status": "FAIL", "runtimeAssetsBefore": runtime_before}
            mode_row["sourceAssetsAfter"] = [pin(asset) if asset.is_file() else None for asset in asset_paths]
            if simple:
                mode_row["sourceAssetAfter"] = mode_row["sourceAssetsAfter"][0]
            row["modes"].append(mode_row)
            try:
                mode_row["runtimeAssetsAfter"] = validate_fixture_runtime_assets(exe, row)
                need(mode_row["sourceAssetsAfter"] == row["sourceAssetsBefore"], "PNG changed during fixture execution")
                data = load_json_output(Path(execution["stdout"]["path"]).read_text(encoding="utf-8", errors="replace"))
                mode_row["fixtureReport"] = data
                case = data.get("cases", {}).get(group, {})
                pixel_validator = {"npot_ui": validate_ui_pixels, "npot_ui_loading": validate_ui_loading_pixels,
                                   "npot_ui_floaters": validate_ui_floaters_pixels,
                                   "npot_ui_floaters_cache": validate_ui_floaters_cache_pixels}[group]
                mode_row["pixelVerification"] = pixel_validator(profile, case)
                need(execution["exitCode"] == 0 and not execution["timedOut"], "GPU fixture failed: " + group + "/" + mode)
                report_validator = {"npot_ui": validate_ui_report, "npot_ui_loading": validate_ui_loading_report,
                                    "npot_ui_floaters": validate_ui_floaters_report,
                                    "npot_ui_floaters_cache": validate_ui_floaters_cache_report}[group]
                report_validator(data, mode)
                need(mode_row["pixelVerification"]["status"] == "PASS", "Independent GPU readback comparisons failed")
                need(pin(exe) == row["fixtureExecutable"], "Fixture executable changed during execution")
                mode_row["status"] = "PASS"
            except Exception as error:
                mode_row["error"] = str(error)
        need(all(mode["status"] == "PASS" for mode in row["modes"]), "GPU fixture failed; inspect both mode reports")
        row["status"] = "PASS"
        row.pop("reason", None)
    finally:
        if "fixtureExecutable" in row:
            row["runtimeAssetVerificationFinal"] = validate_fixture_runtime_assets(Path(row["fixtureExecutable"]["path"]), row)
        row["sourceAssetsAfter"] = [pin(asset) if asset.is_file() else None for asset in asset_paths]
        row["sourceAssetsUnchanged"] = row["sourceAssetsAfter"] == row["sourceAssetsBefore"]
        if simple:
            row["sourceAssetAfter"] = row["sourceAssetsAfter"][0]
            row["sourceAssetUnchanged"] = row["sourceAssetsUnchanged"]
        need(row["sourceAssetsUnchanged"], "Actual PNG source asset changed")


def vegetation_input_path(root, relative):
    need(isinstance(relative, str) and relative and not Path(relative).is_absolute() and
         ".." not in Path(relative).parts and ":" not in relative, "Vegetation manifest path must remain relative")
    path = root / relative
    need(path.resolve().is_relative_to(root.resolve()), "Vegetation input escaped manifest directory")
    for parent in (path, *path.parents):
        if parent == root.parent:
            break
        if parent.exists():
            need(not parent.is_symlink() and not (getattr(parent.stat(), "st_file_attributes", 0) & 0x400),
                 "Linked vegetation manifest input")
    if not path.is_file():
        raise Incomplete("Captured vegetation input missing: " + str(path))
    return path


def vegetation_capture_validator():
    path = Path(__file__).parent / "firedodo_capture_vegetation_fixture.py"
    if not path.is_file():
        raise Incomplete("Vegetation capture/cache validator missing")
    name = "firedodo_regression_capture_validator"
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module  # dataclass resolves the declaring module.
    spec.loader.exec_module(module)
    return module, pin(path)


def vegetation_geometry_validator():
    path = Path(__file__).parent / "firedodo_validate_vegetation_replay.py"
    if not path.is_file():
        raise Incomplete("Independent vegetation geometry validator missing")
    spec = importlib.util.spec_from_file_location("firedodo_regression_geometry_validator", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module, pin(path)


def vegetation_grass_parity_validator():
    path = Path(__file__).parent / "firedodo_grass_path_parity.py"
    if not path.is_file():
        raise Incomplete("Independent grass-path parity validator missing")
    before = pin(path)
    geometry, _ = vegetation_geometry_validator()
    # Bind the helper's normal import to this exact, already pinned sibling.
    # A previously cached module from another directory must not replace it.
    name = "firedodo_validate_vegetation_replay"
    previous = sys.modules.get(name)
    sys.modules[name] = geometry
    try:
        spec = importlib.util.spec_from_file_location("firedodo_regression_grass_parity", path)
        module = importlib.util.module_from_spec(spec)
        try:
            spec.loader.exec_module(module)
        except ModuleNotFoundError as error:
            if error.name == "numpy":
                raise Incomplete("Grass-path depth parity requires numpy") from error
            raise
    finally:
        if previous is None:
            sys.modules.pop(name, None)
        else:
            sys.modules[name] = previous
    need(pin(path) == before, "Grass-path parity validator changed while loading")
    return module, before


def vegetation_parity_phases():
    return ("", "grass_fallback_", "neighbor_", "neighbor_grass_fallback_")


def validate_vegetation_depth_artifacts(profile, inputs):
    import numpy as np

    expected = [prefix + "frame_" + str(frame) for prefix in vegetation_parity_phases() for frame in range(4)]
    actual = {path.parent.name for path in profile.glob("*/world_depth.json")}
    need(actual == set(expected), "Grass-path parity requires exactly16 depth frames")
    grass = next(obj for obj in inputs["objects"] if obj["pcode"] == 95)
    artifacts, frames, prior_index = [], [], -1
    for name in expected:
        folder = profile / name
        metadata_path = folder / "world_depth.json"
        meta = load_json_output(metadata_path.read_text("utf-8-sig"), "schema")
        need(meta.get("schema") == "firedodo.world_depth_capture.v1" and
             meta.get("source") == "directPresentDepthD3D12" and meta.get("depthFile") == "world_depth.f32" and
             meta.get("dataType") == "float32_le" and meta.get("rowOrder") == "top_to_bottom" and
             meta.get("width") == meta.get("height") == 512 and meta.get("resourceFormat") == 39 and
             meta.get("dsvFormat") == 40 and meta.get("copyFormat") == 41 and meta.get("sampleCount") == 1 and
             meta.get("rowPitchBytes") == meta.get("fileRowBytes") == 2048 and
             meta.get("resourceStateBeforeAfter") == 16 and meta.get("copyState") == 2048 and
             all(meta.get(key) is True for key in ("copyCompletedByGpuFence", "resourceStateRestored", "colorUnchanged",
                                                  "rasterViewProjEqualsStateViewProj")) and
             type(meta.get("debugWarningsErrors")) is int and meta["debugWarningsErrors"] == 0,
             "World-depth resource/copy/state contract mismatch")
        need(type(meta.get("frameIndex")) is int and meta["frameIndex"] > prior_index,
             "World-depth frame indices must identify16 distinct chronological frames")
        prior_index = meta["frameIndex"]
        need(meta.get("matrixLayout") == "row_major" and meta.get("vectorConvention") == "column_vector" and
             meta.get("viewportOrigin") == "top_left" and meta.get("viewport") == [0, 0, 512, 512, 0, 1] and
             meta.get("sampleOffsetXY") == [0.5, 0.5] and meta.get("clipDepthRange") == [0, 1] and
             meta.get("jitterPixels") == [0, 0] and meta.get("clipFormulaStage") == "before_material_clip_depth_bias" and
             meta.get("materialClipDepthBiasCaptured") is False and type(meta.get("reverseZ")) is bool and
             meta.get("clearDepth") == (0 if meta["reverseZ"] else 1) and
             meta.get("depthComparison") == ("greater_equal" if meta["reverseZ"] else "less_equal"),
             "World-depth projection metadata mismatch")
        for key, count in (("viewMatrix", 16), ("projMatrix", 16), ("viewProjMatrix", 16), ("cameraOrigin", 3)):
            values = meta.get(key)
            need(isinstance(values, list) and len(values) == count and
                 all(type(value) in (int, float) and math.isfinite(value) for value in values),
                 "Invalid world-depth projection array: " + key)
        depth_path = folder / "world_depth.f32"
        need(depth_path.is_file() and depth_path.stat().st_size == 512 * 512 * 4,
             "World-depth float artifact missing/truncated")
        depth = np.frombuffer(depth_path.read_bytes(), dtype="<f4")
        need(np.isfinite(depth).all() and np.all((depth >= 0) & (depth <= 1)), "Invalid world-depth float values")
        nonclear = int(np.count_nonzero(depth != meta["clearDepth"]))
        need(type(meta.get("nonClearPixels")) is int and nonclear == meta["nonClearPixels"] and nonclear > 0 and
             type(meta.get("minimum")) in (int, float) and type(meta.get("maximum")) in (int, float) and
             abs(float(depth.min()) - meta["minimum"]) <= 1e-7 and abs(float(depth.max()) - meta["maximum"]) <= 1e-7,
             "World-depth metadata disagrees with raw floats")
        before, after = folder / "vegetation_scene.rgba", folder / "vegetation_scene_after_depth.rgba"
        need(before.is_file() and after.is_file() and before.stat().st_size == after.stat().st_size == 512 * 512 * 4 and
             before.read_bytes() == after.read_bytes(), "World-depth observation changed/truncated actual scene color")
        control_path = folder / "harvest_control.json"
        need(control_path.is_file(), "Actual grass fallback RAII control missing")
        control = load_json_output(control_path.read_text("utf-8-sig"), "schema")
        prefix = name.rsplit("frame_", 1)[0]
        forced = "grass_fallback_" in prefix
        need(control.get("schema") == "firedodo.vegetation_harvest_control.v1" and
             control.get("sameProcessGeometryPair") is True and control.get("forcedGrassPhase") is forced and
             control.get("phasePrefix") == prefix, "Grass fallback phase/control mismatch")
        stages = [control.get(key) for key in ("before", "during", "after")]
        need(all(isinstance(stage, dict) for stage in stages), "Grass fallback RAII stages missing")
        stable_keys = ("targetObjectUuid", "targetLocalId", "targetPcode", "targetAtlasUuid", "targetVboAddress",
                       "targetVertexStart", "targetVertices", "targetIndexStart", "targetIndices", "targetFacePoolType",
                       "originalMapEntries", "originalNonNullEntries", "matchedTargetEntries", "matchedDrawInfos")
        for index, stage in enumerate(stages):
            need(stage.get("schema") == "firedodo.vegetation_grass_fallback_control.v1" and
                 stage.get("targetObjectUuid") == grass["objectUuid"] and stage.get("targetLocalId") == grass["localId"] and
                 stage.get("targetPcode") == 95 and stage.get("targetAtlasUuid") == grass["diffuseTextureUuid"] and
                 isinstance(stage.get("targetVboAddress"), str) and re.fullmatch(r"0x[0-9a-fA-F]+", stage["targetVboAddress"]) and
                 int(stage["targetVboAddress"], 16) != 0 and stage.get("enabled") is forced and
                 stage.get("applyCalled") is (index > 0) and stage.get("suppressionActive") is (forced and index == 1) and
                 stage.get("restoreAttempted") is (index == 2) and stage.get("restoreSucceeded") is (index == 2) and
                 stage.get("mapStorageStable") is True and stage.get("activeCullMatches") is True and
                 stage.get("matchedTargetEntries") == stage.get("originalNonNullEntries") == 1 and
                 stage.get("currentMapEntries") == stage.get("originalMapEntries") and
                 stage.get("currentNonNullEntries") == (0 if forced and index == 1 else 1) and
                 stage.get("currentTargetNullEntries") == (1 if forced and index == 1 else 0) and
                 all(stage.get(key) == stages[0].get(key) for key in stable_keys),
                 "Grass fallback map suppression/RAII restoration not proved")
            matches = stage.get("matchedDrawInfos")
            need(isinstance(matches, list) and len(matches) == 1 and
                 matches[0].get("containsAdditionalGeometry") is False and matches[0].get("sourceAlphaMaskCutoff") == 0.5,
                 "Grass fallback control did not isolate one real grass draw-info")
        artifacts.extend(pin(path) for path in (metadata_path, depth_path, before, after, control_path))
        frames.append({"folder": name, "frameIndex": meta["frameIndex"], "nonClearPixels": nonclear,
                       "depth": pin(depth_path), "colorByteIdenticalBeforeAfter": True, "mapRestored": True})
    pairs = []
    for prefix in ("", "neighbor_"):
        baseline, forced = (profile / (prefix + part + "frame_3") for part in ("", "grass_fallback_"))
        cutoffs = []
        for folder, draw_id in ((baseline, 0), (forced, grass["localId"])):
            packet = load_json_output((folder / "native_draws.json").read_text("utf-8-sig"), "schema")
            draws = [draw for draw in packet["draws"] if draw.get("textureAssetUuid") == grass["diffuseTextureUuid"]]
            need(len(draws) == 1 and draws[0].get("drawId") == draw_id and
                 isinstance(draws[0].get("texCoordScaleBias"), list) and len(draws[0]["texCoordScaleBias"]) == 4,
                 "Paired native grass branch/cutoff evidence missing")
            cutoffs.append(draws[0]["texCoordScaleBias"][2])
        raw_a, raw_b = ((folder / "world_depth.f32").read_bytes() for folder in (baseline, forced))
        a, b = (np.frombuffer(raw, dtype="<f4") for raw in (raw_a, raw_b))
        pairs.append({"region": prefix or "home", "baselineCutoff": cutoffs[0], "fallbackCutoff": cutoffs[1],
                      "expectedLegacyCutoff": 0.5, "cutoffContractPassed": cutoffs[0] == cutoffs[1] == 0.5,
                      "comparedDepthPixels": int(a.size), "changedDepthPixels": int(np.count_nonzero(a != b)),
                      "fallbackNearerPixels": int(np.count_nonzero(b < a)), "fallbackFartherPixels": int(np.count_nonzero(b > a)),
                      "maximumDepthDifference": float(np.max(np.abs(a - b))), "depthByteIdentical": raw_a == raw_b})
    return {"artifactInventoryValidated": True, "frames": frames, "artifacts": artifacts, "pairs": pairs,
            "pairStatus": "PASS" if all(pair["cutoffContractPassed"] and pair["depthByteIdentical"] for pair in pairs) else "FAIL"}


def evaluate_vegetation_grass_path_parity(profile, inputs, verification):
    tools = [inputs[key] for key in ("grassParityValidator", "geometryValidator", "grassParityContractSource")]
    artifact_pins = verification["artifacts"]
    verify_input_pins(tools + artifact_pins)
    report = {"schema": "firedodo.runner_grass_path_parity.v1", "status": "FAIL", "overallVegetationRenderingStatus": "INCOMPLETE",
              "inWorldVerified": False, "toolsBefore": tools, "independentDepthValidation": verification["worldDepth"]}
    try:
        validator, validator_pin = vegetation_grass_parity_validator()
        need(validator_pin == inputs["grassParityValidator"], "Grass-path parity validator changed during replay")
        result = validator.evaluate(profile, inputs["manifest"]["path"])
        report["scopedResult"] = result
        need(result.get("schema") == "firedodo.grass_path_parity.v1" and result.get("status") in ("PASS", "FAIL") and
             result.get("overallVegetationRenderingStatus") == "INCOMPLETE" and result.get("inWorldVerified") is False and
             result.get("geometryChecksPassed") == 30, "Grass-path parity helper scope/30-check contract mismatch")
        actual_pairs = verification["worldDepth"]["pairs"]
        pairs = result.get("pairs")
        need(isinstance(pairs, list) and len(pairs) == 2 and
             [pair.get("region") for pair in pairs] == [pair["region"] for pair in actual_pairs], "Missing home/neighbor parity pair")
        for expected, observed in zip(actual_pairs, pairs):
            need(all(observed.get(key) == value for key, value in expected.items()),
                 "Grass-path helper counters disagree with actual depth bytes/cutoff")
            need(observed.get("sameIndexedNativeVertexBytes") is True and observed.get("sameNonGrassContext") is True,
                 "Grass-path helper omitted actual geometry/context parity")
        need(result["status"] == verification["worldDepth"]["pairStatus"], "Grass-path helper PASS disagrees with raw paired artifacts")
        report["status"] = result["status"]
    except Exception as error:
        report["error"] = type(error).__name__ + ": " + str(error)
    report["toolsAfter"] = [pin(item["path"]) if Path(item["path"]).is_file() else None for item in tools]
    report["toolsUnchanged"] = report["toolsAfter"] == tools
    report["artifactsUnchanged"] = all(Path(item["path"]).is_file() and pin(item["path"]) == item for item in artifact_pins)
    if not report["toolsUnchanged"] or not report["artifactsUnchanged"]:
        report.update(status="FAIL", error="Grass-path validator/source/artifact drift during evaluation")
    path = profile / "grass_path_parity.json"
    write_new(path, report)
    return {"status": report["status"], "report": pin(path), "toolsUnchanged": report["toolsUnchanged"],
            "artifactsUnchanged": report["artifactsUnchanged"], "error": report.get("error")}


def validate_vegetation_inputs(manifest_path):
    if manifest_path is None or not manifest_path.is_file():
        raise Incomplete("--vegetation-replay requires an existing --vegetation-manifest")
    need(manifest_path.stat().st_size <= 4 * 1024 * 1024, "Vegetation manifest exceeds4MiB")
    manifest_before = pin(manifest_path)
    manifest = load_json_output(manifest_path.read_text(encoding="utf-8-sig"), "schema")
    need(manifest.get("schema") == "firedodo.vegetation_fixture.v1" and
         manifest.get("extraction", {}).get("status") == "PASS", "Invalid vegetation extraction manifest")
    capture, validator_pin = vegetation_capture_validator()
    _, geometry_validator_pin = vegetation_geometry_validator()
    root = manifest_path.resolve().parent
    objects = manifest.get("objects")
    need(isinstance(objects, list) and len(objects) == 2 and
         [row.get("group") for row in objects] == list(VEGETATION_GROUPS),
         "Vegetation replay requires one real grass followed by one real tree")
    cache = vegetation_input_path(root, manifest.get("extraction", {}).get("cacheFile"))
    need(cache.stat().st_size <= 1024 * 1024, "Reduced vegetation cache exceeds1MiB")
    cache_uuid, records = capture.parse_object_cache(cache.read_bytes())
    need(cache_uuid == manifest["extraction"].get("regionCacheUuid") and len(records) == 2,
         "Reduced vegetation cache identity/count mismatch")
    pins, object_rows = [manifest_before, pin(cache), validator_pin, geometry_validator_pin], []
    for index, (obj, record) in enumerate(zip(objects, records)):
        need(record.pcode == (95 if index == 0 else 255), "Wrong real vegetation pcode order")
        raw_path = vegetation_input_path(root, obj.get("recordFile"))
        raw_pin = pin(raw_path)
        need(raw_pin["sha256"] == obj.get("recordSha256") and raw_path.read_bytes() == record.raw,
             "Reduced cache differs from the hash-pinned real object record")
        decoded = capture.vegetation_metadata(record)
        for key in ("objectUuid", "localId", "pcode", "scale", "positionRegion", "species"):
            need(decoded.get(key) == obj.get(key), "Captured vegetation object metadata mismatch: " + key)
        asset = str(uuid.UUID(obj.get("diffuseTextureUuid", "")))
        need(obj.get("speciesDefinition", {}).get("texture_id") == asset, "Species atlas identity mismatch")
        object_rows.append({**obj, "recordInput": raw_pin})
        pins.append(raw_pin)
    dependencies = manifest.get("dependencies")
    expected_assets = {obj["diffuseTextureUuid"] for obj in objects}
    need(isinstance(dependencies, list) and len(dependencies) == len(expected_assets) and
         {row.get("assetUuid") for row in dependencies} == expected_assets, "Vegetation atlas dependency inventory mismatch")
    dependency_rows = []
    for dependency in dependencies:
        if dependency.get("status") != "CAPTURED":
            raise Incomplete("A real vegetation atlas dependency was not captured")
        source = vegetation_input_path(root, dependency.get("file"))
        need(source.stat().st_size <= 64 * 1024 * 1024, "Vegetation BCn dependency exceeds64MiB")
        source_pin = pin(source)
        need(source_pin["sha256"] == dependency.get("sha256"), "Captured vegetation BCn SHA256 mismatch")
        parsed = capture.parse_bcn(source.read_bytes(), dependency["assetUuid"])
        for key in ("format", "width", "height", "mipCount", "bytes", "metaFlags"):
            need(parsed[key] == dependency.get(key), "Captured vegetation BCn metadata mismatch: " + key)
        # Historical v1 manifests omit this field. The raw header remains
        # authoritative; never rename/relabel their revision2 bytes as revision3.
        if "encoderRevision" in dependency:
            need(type(dependency["encoderRevision"]) is int and dependency["encoderRevision"] == parsed["encoderRevision"],
                 "Captured vegetation BCn metadata mismatch: encoderRevision")
        asset_hex = uuid.UUID(dependency["assetUuid"]).hex
        expected_name = (f"{asset_hex}_bc{1 if parsed['format'] == 71 else 3}_"
                         f"{parsed['width']}x{parsed['height']}_r{parsed['encoderRevision']}.bcn")
        need(source.name == expected_name, "Vegetation BCn filename does not match cache identity")
        pins.append(source_pin)
        dependency_rows.append({"assetUuid": dependency["assetUuid"], "source": source_pin,
                                "cacheRelativePath": asset_hex[:2] + "/" + expected_name, "metadata": parsed})
    need(pin(manifest_path) == manifest_before, "Vegetation manifest changed while validating inputs")
    return {"manifest": manifest_before, "cache": pin(cache), "objects": object_rows,
            "dependencies": dependency_rows, "inputPins": pins, "validator": validator_pin,
            "geometryValidator": geometry_validator_pin,
            "scope": "Reduced cache verified against raw records; sourceCacheSha256 describes the larger historical source cache"}


def verify_input_pins(pins):
    for item in pins:
        need(Path(item["path"]).is_file() and pin(item["path"]) == item, "Captured vegetation input changed: " + item["path"])


def stage_vegetation_dependencies(inputs, env):
    verify_input_pins(inputs["inputPins"])
    copies = []
    for dependency in inputs["dependencies"]:
        source = Path(dependency["source"]["path"])
        target = Path(env["FIREDODO_D3D12_BCN_CACHE_DIR"]) / dependency["cacheRelativePath"]
        safe_directory(target.parent).mkdir(parents=True, exist_ok=True)
        with target.open("xb") as stream:
            stream.write(source.read_bytes())
        copied = pin(target)
        need(copied["sha256"] == dependency["source"]["sha256"] and copied["bytes"] == dependency["source"]["bytes"],
             "Vegetation atlas copy differs from captured dependency")
        copies.append({"source": dependency["source"], "copy": copied, "assetUuid": dependency["assetUuid"]})
    return copies


def verify_vegetation_copies(copies):
    for row in copies:
        for label in ("source", "copy"):
            need(Path(row[label]["path"]).is_file() and pin(row[label]["path"]) == row[label],
                 "Vegetation dependency changed: " + label)


def validate_vegetation_artifacts(profile, inputs, data, grass_path_parity=False):
    need(data.get("status") == "INCOMPLETE" and data.get("productionCacheObjects") == 2 and
         data.get("neighborReplayExecuted") is grass_path_parity and data.get("gpuRenderingExecuted") is True and
         data.get("pixelOracleVerified") is False and type(data.get("debugWarningsErrors")) is int and
         data["debugWarningsErrors"] == 0, "Vegetation probe coverage/error contract mismatch")
    artifacts, geometry = [], []
    for source_root in ((profile, profile / "neighbor_geometry") if grass_path_parity else (profile,)):
        for obj in inputs["objects"]:
            prefix = str(obj["localId"])
            metadata_path = source_root / (prefix + "_geometry.json")
            need(metadata_path.is_file(), "Actual vegetation geometry metadata missing")
            metadata = json.loads(metadata_path.read_text(encoding="utf-8-sig"))
            need(metadata.get("localId") == obj["localId"] and isinstance(metadata.get("faces"), list) and metadata["faces"],
                 "Wrong/missing actual vegetation object faces")
            artifacts.append(pin(metadata_path))
            for face_index, face in enumerate(metadata["faces"]):
                for name, suffix, element_bytes, count_key in (("positions", "f32", 12, "vertices"),
                        ("uv", "f32", 8, "vertices"), ("indices", "u16", 2, "indices")):
                    path = source_root / f"{prefix}_face_{face_index}_{name}.{suffix}"
                    need(type(face.get(count_key)) is int and face[count_key] >= 3 and path.is_file() and
                         path.stat().st_size == face[count_key] * element_bytes, "Vegetation geometry stream missing/truncated")
                    need(face[count_key] <= (65536 if count_key == "vertices" else 1048576) and
                         (count_key != "indices" or face[count_key] % 3 == 0), "Invalid vegetation geometry stream count")
                    raw = path.read_bytes()
                    if name == "indices":
                        need(all(value[0] < face["vertices"] for value in struct.iter_unpack("<H", raw)), "Vegetation source index out of range")
                    else:
                        need(all(math.isfinite(value[0]) for value in struct.iter_unpack("<f", raw)), "Nonfinite vegetation geometry stream")
                    artifacts.append(pin(path))
            geometry.append({"localId": obj["localId"], "faces": metadata["faces"]})
    frames = []
    phases = vegetation_parity_phases() if grass_path_parity else ("",)
    for prefix, frame in ((prefix, frame) for prefix in phases for frame in range(4)):
        folder = profile / (prefix + "frame_" + str(frame))
        packet_path = folder / "native_draws.json"
        need(packet_path.is_file(), "Vegetation native packet missing")
        packet = json.loads(packet_path.read_text(encoding="utf-8-sig"))
        need(packet.get("schema") == "firedodo.vegetation_native_packet.v2" and
             packet.get("vertexStride") == 36 and isinstance(packet.get("draws"), list), "Wrong vegetation packet schema/layout")
        artifacts.append(pin(packet_path))
        for name, stride in (("native_vertices.bin", 36), ("native_indices.u32", 4),
                             ("native_arena_delta_vertices.bin", 36), ("native_arena_delta_indices.u32", 4),
                             ("vegetation_scene.rgba", 512 * 512 * 4)):
            path = folder / name
            need(path.is_file() and path.stat().st_size % stride == 0 and
                 (name != "vegetation_scene.rgba" or path.stat().st_size == stride), "Vegetation native/readback artifact missing/truncated")
            artifacts.append(pin(path))
        frames.append({"frame": frame, "nativeDrawCount": len(packet["draws"]), "packet": packet})
    if not grass_path_parity:
        need(not (profile / "neighbor_frame_0").exists(), "Unrequested neighboring-region output")
    validator, validator_pin = vegetation_geometry_validator()
    need(validator_pin == inputs["geometryValidator"], "Independent geometry validator changed during replay")
    fidelity = (validator.validate(profile, inputs["manifest"]["path"], require_neighbor=True, require_grass_fallback=True)
                if grass_path_parity else validator.validate(profile, inputs["manifest"]["path"]))
    need(fidelity.get("geometryFidelity") == "PASS" and fidelity.get("renderingStatus") == "INCOMPLETE" and
         fidelity.get("pixelOracleVerified") is False and fidelity.get("inWorldVerified") is False,
         "Independent vegetation validator did not prove scoped geometry fidelity")
    checks = fidelity.get("checks", [])
    expected_checks = {(prefix or "home", frame, obj["localId"]) for prefix in phases for frame in range(4)
                       if prefix or frame > 0 for obj in inputs["objects"]}
    need(isinstance(checks, list) and len(checks) == len(expected_checks) and
         {(row.get("phase"), row.get("frame"), row.get("localId")) for row in checks} == expected_checks,
         "Independent geometry validator omitted a real object/warm frame")
    fidelity_path = profile / "geometry_fidelity.json"
    write_new(fidelity_path, fidelity)
    depth = validate_vegetation_depth_artifacts(profile, inputs) if grass_path_parity else None
    if depth is not None:
        artifacts.extend(depth["artifacts"])
    verification = {"status": "INCOMPLETE", "artifactInventoryValidated": True, "geometryStreams": geometry,
            "frames": frames, "artifacts": artifacts, "pixelOracleVerified": False,
            "geometryFidelity": fidelity, "geometryFidelityReport": pin(fidelity_path),
            "reason": "Actual geometry/atlas/matrix fidelity passed; independent GPU pixel oracle remains missing"}
    if depth is not None:
        verification["worldDepth"] = depth
    return verification


def run_vegetation_replay(args, repo, build, folder, row):
    folder.mkdir(parents=True, exist_ok=False)
    row.update(status="INCOMPLETE", executionStatus="RUNNING", pixelOracleVerified=False)
    inputs = validate_vegetation_inputs(args.vegetation_manifest)
    parity = getattr(args, "vegetation_grass_path_parity", False)
    if parity:
        validator, validator_pin = vegetation_grass_parity_validator()
        inputs["grassParityValidator"] = validator_pin
        inputs["grassParityContractSource"] = pin(Path(validator.__file__).resolve().parents[1] / "indra/newview/lldrawpoolsimple.cpp")
        inputs["inputPins"].extend([inputs["grassParityValidator"], inputs["grassParityContractSource"]])
    row["capturedInputs"] = inputs
    row["grassPathParityRequested"] = parity
    source = (args.vegetation_fixture_source or repo / "scripts/tests/firedodo_vegetation_regression.cpp").resolve()
    included = included_fixture_sources(source)
    try:
        if args.vegetation_fixture_exe:
            exe = args.vegetation_fixture_exe.resolve()
            if not exe.is_file():
                raise Incomplete("Vegetation fixture executable missing")
            manifest = args.vegetation_fixture_build_report or exe.parent.parent / "report.json"
            row["fixtureProvenance"] = reuse_fixture_provenance(exe, source, manifest, included, "linden_vegetation")
            row["runtimeAssets"] = row["fixtureProvenance"]["runtimeAssets"]
            row["requiresCaBundle"] = True
        else:
            env = isolated_environment(folder / "build-profile", build / "newview/Release")
            exe = build_fixture(repo, build, source, folder, env, row, included, "linden_vegetation")
        row["fixtureExecutable"] = pin(exe)
        row["modes"] = []
        for mode in ("retail", "debug"):
            check_idle()
            profile = folder / mode
            env = isolated_environment(profile, build / "newview/Release")
            env["PATH"] = str(build / "packages/bin/release") + os.pathsep + env["PATH"]
            verify_input_pins(inputs["inputPins"])
            copies = stage_vegetation_dependencies(inputs, env)
            runtime_before = validate_fixture_runtime_assets(exe, row, True)
            print("Running incomplete production vegetation probe: " + mode, flush=True)
            argv = [exe, "--" + mode, "--repo-root", repo, "--output-dir", profile, "--cache-file", inputs["cache"]["path"]]
            if parity:
                argv.extend(["--capture-world-depth", "--neighbor-replay", "--force-grass-fallback"])
            execution = command(argv, profile, env, profile / "fixture", args.timeout)
            mode_row = {"requestedMode": mode, "execution": execution, "status": "FAIL",
                        "copiedBCnAssets": copies, "runtimeAssetsBefore": runtime_before,
                        "modeEvidence": "Pending independent adapter/debug-layer report validation"}
            row["modes"].append(mode_row)
            try:
                verify_input_pins(inputs["inputPins"])
                verify_vegetation_copies(copies)
                mode_row["runtimeAssetsAfter"] = validate_fixture_runtime_assets(exe, row, True)
                need(execution["exitCode"] == 77 and not execution["timedOut"], "Vegetation probe did not complete with its explicit INCOMPLETE exit77")
                data = load_json_output(Path(execution["stdout"]["path"]).read_text(encoding="utf-8", errors="replace"), "productionCacheObjects")
                mode_row["fixtureReport"] = data
                validate_gpu_mode(data, mode, "INCOMPLETE")
                mode_row.update(mode=data["mode"], adapterName=data["adapterName"],
                                debugLayerEnabled=data["debugLayerEnabled"],
                                modeEvidence="Fixture reports RTX4080 adapter, requested mode and actual debug-layer state")
                mode_row["artifactVerification"] = validate_vegetation_artifacts(profile, inputs, data, parity)
                if parity:
                    mode_row["grassPathParity"] = evaluate_vegetation_grass_path_parity(profile, inputs, mode_row["artifactVerification"])
                    need(mode_row["grassPathParity"]["status"] == "PASS", "Grass render-map/fallback depth/cutoff parity failed")
                need(pin(exe) == row["fixtureExecutable"], "Vegetation fixture executable changed")
                mode_row.update(status="INCOMPLETE", executionStatus="COMPLETED", pixelOracleVerified=False)
            except Exception as error:
                mode_row.update(executionStatus="FAILED", error=str(error))
        need(all(mode["executionStatus"] == "COMPLETED" for mode in row["modes"]), "Vegetation probe failed; inspect both mode reports")
        row.update(executionStatus="COMPLETED", geometryFidelity="PASS",
                   reason="Actual home-region geometry/native/GPU probes and geometry fidelity completed; independent pixel oracle remains missing")
        if parity:
            row.update(grassPathParity="PASS", reason="Actual16-frame geometry/RAII/depth and paired grass-path parity passed; full vegetation pixel oracle remains missing")
    finally:
        verify_input_pins(inputs["inputPins"])
        if "fixtureExecutable" in row:
            row["runtimeAssetVerificationFinal"] = validate_fixture_runtime_assets(exe, row, True)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=ROOT)
    parser.add_argument("--build-root", type=Path, default=DEFAULT_D / "build-vc170-64")
    parser.add_argument("--artifact-root", type=Path, default=DEFAULT_D / "diag/render-regressions")
    parser.add_argument("--suite", choices=("all", *GROUPS), default="all")
    parser.add_argument("--fixture-source", type=Path)
    parser.add_argument("--fixture-exe", type=Path, help="Use an already compiled production fixture; its hash is recorded")
    parser.add_argument("--fixture-build-report", type=Path,
                        help="Required source/executable provenance when using --fixture-exe")
    parser.add_argument("--loading-fixture-source", type=Path)
    parser.add_argument("--loading-fixture-exe", type=Path, help="Separate production callback/loading fixture executable")
    parser.add_argument("--loading-fixture-build-report", type=Path)
    parser.add_argument("--floater-fixture-source", type=Path)
    parser.add_argument("--floater-fixture-exe", type=Path, help="Separate complete camera/movement floater fixture")
    parser.add_argument("--floater-fixture-build-report", type=Path)
    parser.add_argument("--cached-floater-fixture-source", type=Path)
    parser.add_argument("--cached-floater-fixture-exe", type=Path)
    parser.add_argument("--cached-floater-fixture-build-report", type=Path)
    parser.add_argument("--historical-log", type=Path)
    parser.add_argument("--vegetation-manifest", type=Path,
                        help="Record captured real vegetation inputs; extraction is not rendering verification")
    parser.add_argument("--vegetation-replay", action="store_true",
                        help="Opt in to incomplete real grass/tree home-region GPU probes; no pixel-oracle PASS")
    parser.add_argument("--vegetation-grass-path-parity", action="store_true",
                        help="With replay+manifest, require16 home/neighbor render-map/fallback depth frames and exact paired parity")
    parser.add_argument("--vegetation-fixture-source", type=Path)
    parser.add_argument("--vegetation-fixture-exe", type=Path)
    parser.add_argument("--vegetation-fixture-build-report", type=Path)
    parser.add_argument("--plan", action="store_true", help="Write a plan; do not build or execute")
    parser.add_argument("--timeout", type=int, default=180)
    args = parser.parse_args(argv)
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    if args.vegetation_replay and args.suite not in ("all", *VEGETATION_GROUPS):
        parser.error("--vegetation-replay requires --suite all, linden_grass or linden_tree")
    if args.vegetation_grass_path_parity and (not args.vegetation_replay or args.vegetation_manifest is None):
        parser.error("--vegetation-grass-path-parity requires --vegetation-replay and --vegetation-manifest")
    repo, build = args.repo_root.resolve(), args.build_root.resolve()
    run = new_run(args.artifact_root)
    selected = list(GROUPS) if args.suite == "all" else [args.suite]
    report = {"schema": "firedodo-render-regression-v1", "startedUtc": utc(), "status": "INCOMPLETE",
              "runRoot": str(run), "driver": pin(Path(__file__)), "selectedGroups": selected,
              "groups": {}, "viewerExecuted": False, "inWorldVerified": False,
              "vegetationGrassPathParityRequested": args.vegetation_grass_path_parity,
              "notes": ["GPU fixtures are synthetic production-path regression tests, not in-world FPS measurements.",
                        "Historical logs and Python unit tests are separate evidence, not GPU pixel tests.",
                        "Protected-file fingerprints are bounded; they are not a complete filesystem trace."]}
    code = 77
    before = protected_snapshot(repo)
    report["protectedFilesBefore"] = before
    try:
        if args.historical_log:
            report["historicalLog"] = historical_ui_findings(args.historical_log)
        if args.vegetation_manifest:
            captured = json.loads(args.vegetation_manifest.read_text(encoding="utf-8-sig"))
            need(captured.get("schema") == "firedodo.vegetation_fixture.v1", "Unknown vegetation capture schema")
            report["vegetationExtraction"] = {"manifest": pin(args.vegetation_manifest),
                                               "extraction": captured.get("extraction"),
                                               "renderingStatus": "INCOMPLETE",
                                               "note": "Captured inputs do not prove geometry harvest or GPU pixels"}
        for group in selected:
            report["groups"][group] = {"status": "INCOMPLETE", "reason": "Production-object fixture not implemented"}
            if group in VEGETATION_GROUPS:
                report["groups"][group]["reason"] = "Real replay requires --vegetation-replay and a captured manifest; pixel oracle remains missing"
        if args.plan:
            report["planOnly"] = True
        elif any(group in selected for group in UI_GROUPS) or (args.vegetation_replay and any(group in selected for group in VEGETATION_GROUPS)):
            if os.name != "nt":
                raise Incomplete("Production D3D12 fixture requires Windows")
            check_idle()
            protected = before.get(str(repo / "build-vc170-64/newview/Release/firestorm-bin.exe"))
            need(protected is not None and protected["sha256"] == PROTECTED_SHA, "Protected C viewer SHA256 mismatch")
            gpu_groups = [group for group in UI_GROUPS if group in selected]
            for group in gpu_groups:
                row = report["groups"][group] = {"status": "RUNNING"}
                # Preserve the established single-NPOT build/report layout.
                folder = run if len(gpu_groups) == 1 else run / group
                try:
                    run_ui_group(args, repo, build, group, folder, row)
                except Incomplete as error:
                    row.update(status="INCOMPLETE", reason=str(error))
                except Exception as error:
                    row.update(status="FAIL", error=type(error).__name__ + ": " + str(error))
                if folder != run:
                    write_new(folder / "report.json", {"schema": report["schema"], "group": group, **row})
                # Old NPOT build metadata and reuse paths remain compatible.
                if group == "npot_ui" or len(gpu_groups) == 1:
                    for key in ("buildInputs", "buildExecution", "fixtureExecutable", "fixtureSymbols",
                                "fixtureProvenance", "productionDefines", "sourceAssetBefore", "sourceAssetAfter",
                                "sourceAssetUnchanged", "pngLandmarkPolicy", "runtimeAssets", "requiresCaBundle",
                                "runtimeAssetVerificationAfterBuild", "runtimeAssetVerificationFinal", "fixtureGroup"):
                        if key in row:
                            report[key] = row[key]
            if args.vegetation_replay and any(group in selected for group in VEGETATION_GROUPS):
                folder = run / "linden_vegetation"
                row = report["vegetationReplay"] = {"status": "INCOMPLETE", "pixelOracleVerified": False}
                try:
                    run_vegetation_replay(args, repo, build, folder, row)
                except Incomplete as error:
                    row.update(status="INCOMPLETE", executionStatus="NOT_RUN", reason=str(error))
                except Exception as error:
                    row.update(status="FAIL", executionStatus="FAILED", error=type(error).__name__ + ": " + str(error))
                folder.mkdir(exist_ok=True)
                replay_path = folder / "report.json"
                write_new(replay_path, {"schema": report["schema"], "group": "linden_vegetation", **row})
                for group in VEGETATION_GROUPS:
                    if group in selected:
                        report["groups"][group] = {"status": row["status"], "executionStatus": row.get("executionStatus"),
                            "sharedReplayReport": pin(replay_path), "pixelOracleVerified": False,
                            "reason": row.get("reason", row.get("error", "Independent pixel oracle remains missing"))}
        if any(row["status"] == "FAIL" for row in report["groups"].values()):
            report["status"] = "FAIL"
            code = 1
        if report["groups"] and all(row["status"] == "PASS" for row in report["groups"].values()):
            report["status"] = "PASS"
            code = 0
    except Incomplete as error:
        report["reason"] = str(error)
    except Exception as error:
        report.update(status="FAIL", error=type(error).__name__ + ": " + str(error))
        for row in report["groups"].values():
            if row.get("status") == "RUNNING":
                row["status"] = "FAIL"
        code = 1
    finally:
        if "sourceAssetBefore" in report:
            asset = Path(report["sourceAssetBefore"]["path"])
            report["sourceAssetAfter"] = pin(asset) if asset.is_file() else None
            report["sourceAssetUnchanged"] = report["sourceAssetAfter"] == report["sourceAssetBefore"]
            if not report["sourceAssetUnchanged"]:
                report.update(status="FAIL", error="Actual camera PNG source asset changed")
                code = 1
        after = protected_snapshot(repo)
        report["protectedFilesAfter"] = after
        report["sampledProtectedFilesUnchanged"] = after == before
        if after != before:
            report.update(status="FAIL", error="Protected viewer/live-profile fingerprint changed")
            code = 1
        report.update(finishedUtc=utc(), exitCode=code)
        write_new(run / "report.json", report)
        print(json.dumps({"status": report["status"], "report": str(run / "report.json"), "exitCode": code}))
    return code


if __name__ == "__main__":
    raise SystemExit(main())
