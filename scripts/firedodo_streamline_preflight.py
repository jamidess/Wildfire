"""Audited Streamline 2.14.16 D3D12 capability preflight, without a viewer build."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import stat
import subprocess

import firedodo_render_regression as runner


SDK_VERSION = "2.14.16"
SDK_ARCHIVE_SHA256 = "32041e51db0cab709a271b72a352281b690c2abbd669a827809401a5dd23956b"
HEADER_INVENTORY_SHA256 = "a964df8f62d87eb845167493e145338ad053ac83dc20ba14809bbbba571bfa09"
DLL_SHA256 = {
    "nvngx_dlssg.dll": "8d59d49b36410dd6b62fef2503a5871d347415bd85d943fa0848563a95dd50c7",
    "sl.common.dll": "38eea3b4209afc455636ea372b5933d65fcc13becec6c84d101dcfc4d8648f75",
    "sl.dlss_g.dll": "3ed9538df724993bea8a050195a6a78b9c8c8a566d5b05ade477aab3c390e90f",
    "sl.interposer.dll": "b1d7395aebd7b9722841d64dcf7433680020b6a8e421f851c16d5ba0c2182edf",
    "sl.pcl.dll": "5698c38e722318681f215c9fe68e45b9bedd51378acc699d8eee26e961e57770",
    "sl.reflex.dll": "443577e869352436ff7ec8f4d9c90418d3e95368436ce219261e0f4f07a38122",
}
HOST_BLOCKERS = frozenset((
    "eErrorDriverOutOfDate", "eErrorOSOutOfDate", "eErrorOSDisabledHWS",
    "eErrorNoSupportedAdapterFound", "eErrorAdapterNotSupported",
))
SOURCE = Path(__file__).resolve().with_name("tests") / "firedodo_streamline_preflight.cpp"
PROTOCOL_PREFIX = b"FIREDODO_SL_PREFLIGHT_V2 "
PROTOCOL_FIELD = re.compile(rb"[A-Za-z][A-Za-z0-9]*=[\x20-\x7e]*")
LUID = re.compile(r"[0-9A-F]{8}:[0-9A-F]{8}")


def real_path(path, directory=False):
    info = path.lstat()
    mode_check = stat.S_ISDIR if directory else stat.S_ISREG
    if not mode_check(info.st_mode) or (
        getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    ):
        raise ValueError(f"Expected a regular {'directory' if directory else 'file'} at {path}")
    return path


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_sdk(root):
    root = real_path(root.absolute(), directory=True).resolve(strict=True)
    headers = real_path(root / "include", directory=True)
    runtime = real_path(real_path(root / "bin", directory=True) / "x64", directory=True)
    header_files = [real_path(path) for path in sorted(headers.iterdir())]
    if any(path.suffix != ".h" for path in header_files):
        raise ValueError(f"Unexpected entries in {headers}")
    inventory = "".join(f"{path.name} {sha256(path)}\n" for path in header_files)
    if len(header_files) != 24 or hashlib.sha256(inventory.encode("ascii")).hexdigest() != HEADER_INVENTORY_SHA256:
        raise ValueError("Streamline 2.14.16 header inventory differs from the official archive")
    if {path.name for path in runtime.iterdir()} != DLL_SHA256.keys():
        raise ValueError(f"Expected exactly the six pinned production DLLs at {runtime}")
    for name, expected in DLL_SHA256.items():
        if sha256(real_path(runtime / name)) != expected:
            raise ValueError(f"Streamline runtime hash does not match the official archive: {name}")
    return headers, runtime


def invoke(command, workdir, prefix, timeout):
    with (workdir / f"{prefix}.stdout.log").open("wb") as stdout, (
        workdir / f"{prefix}.stderr.log"
    ).open("wb") as stderr:
        return subprocess.run(command, cwd=workdir, stdout=stdout, stderr=stderr,
                              timeout=timeout, check=False).returncode


def build_probe(headers, workdir):
    flags = ("/nologo", "/EHsc", "/std:c++17", "/W3", "/MT",
             "/I" + runner.quote(headers), runner.quote(SOURCE), "/Fe:streamline-preflight.exe",
             "/Fo:streamline-preflight.obj", "/link", "dxgi.lib")
    # The script is generated in a fresh output directory and all inserted paths
    # are validated by the existing build runner's quoting helper.
    batch = ("@echo off\nsetlocal DisableDelayedExpansion\nset CL=\nset _CL_=\nset LINK=\n"
             f"call {runner.quote(runner.vcvars64())} >nul || exit /b 2\n"
             f"cl.exe {' '.join(flags)}\nexit /b %errorlevel%\n")
    (workdir / "build.cmd").write_text(batch, encoding="ascii")
    return invoke(["cmd.exe", "/d", "/c", "build.cmd"], workdir, "build", 120)


def parse_probe(output_bytes):
    output = {}
    for line in output_bytes.splitlines():
        if not line.startswith(PROTOCOL_PREFIX):
            continue
        field = line[len(PROTOCOL_PREFIX):]
        if not PROTOCOL_FIELD.fullmatch(field):
            raise ValueError("Malformed marked Streamline helper field")
        key, value = field.decode("ascii").split("=", 1)
        if key in output:
            raise ValueError(f"Duplicate marked Streamline helper field: {key}")
        output[key] = value
    if output.get("protocolVersion") != "2":
        raise ValueError("Missing Streamline helper protocol version 2")
    return output


def adapter_selection_verified(observed, requested_luid):
    candidates = [value for key, value in observed.items() if re.fullmatch(r"candidateLuid[1-9][0-9]*", key)]
    selected = observed.get("adapterLuid")
    if not candidates or len(set(candidates)) != len(candidates) or (
        not all(LUID.fullmatch(candidate) for candidate in candidates)
        or observed.get("matchingNvidiaHardwareAdapters") != str(len(candidates))
        or selected not in candidates
    ):
        return False
    reason = observed.get("adapterSelectionReason")
    if requested_luid:
        return selected == requested_luid and reason == "explicit_luid"
    if len(candidates) == 1:
        return reason == "single_matching_luid"
    return (
        reason == "os_high_performance_preference"
        and observed.get("osHighPerformanceDxgiHresult") == "0x00000000"
        and observed.get("osHighPerformanceAdapterLuid") == selected
    )


def capability_status(observed, exit_code, requested_luid=None):
    if exit_code or observed.get("interposerPathVerified") != "1" or (
        observed.get("init") != "0" or observed.get("shutdown") != "0"
    ) or not adapter_selection_verified(observed, requested_luid):
        return "INCOMPLETE"
    if observed.get("dlssGSupportName") in HOST_BLOCKERS:
        return "UNSUPPORTED"
    expected = ("dlssGRequirements", "dlssGSupport", "reflexSupport", "pclSupport")
    if all(observed.get(key) == "0" for key in expected) and observed.get("dlssGD3D12Supported") == "1":
        return "PASS"
    return "INCOMPLETE"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk-root", type=Path, required=True, help="Staged SDK with include and bin/x64")
    parser.add_argument("--artifact-dir", type=Path, help="New directory for the standalone build and logs")
    parser.add_argument("--adapter", default="NVIDIA GeForce RTX 4080", help="Exact DXGI name")
    parser.add_argument("--adapter-luid", type=str.upper, help="Choose this matching DXGI LUID as HHHHHHHH:LLLLLLLL")
    parser.add_argument("--verify-only", action="store_true", help="Verify pins without running any SDK code")
    args = parser.parse_args(argv)
    if args.verify_only == bool(args.artifact_dir):
        parser.error("Specify either --verify-only or --artifact-dir")
    if args.adapter_luid is not None and not LUID.fullmatch(args.adapter_luid):
        parser.error("--adapter-luid must have two eight-digit hexadecimal halves, high then low")
    report = {
        "schema": "firedodo.streamline_preflight.v2",
        "scope": "Official SDK and DXGI adapter capability before device creation",
        "sdkVersion": SDK_VERSION,
        "officialArchiveSha256": SDK_ARCHIVE_SHA256,
        "headerInventorySha256": HEADER_INVENTORY_SHA256,
        "runtimeSha256": DLL_SHA256,
        "adapterRequested": args.adapter,
        "adapterLuidRequested": args.adapter_luid,
        "packageVerification": "INCOMPLETE",
        "capabilityStatus": "NOT_RUN",
        "frameGenerationExecution": "NOT_RUN",
        "hardwareScheduling": "NOT_OBSERVED",
    }
    workdir = None
    try:
        if args.artifact_dir:
            candidate = args.artifact_dir.absolute()
            candidate.mkdir()
            workdir = candidate.resolve(strict=True)
        headers, runtime = verify_sdk(args.sdk_root)
        report.update(packageVerification="PASS", headers=str(headers), runtime=str(runtime))
        if workdir:
            report["sourceSha256"] = sha256(SOURCE)
            report["buildExitCode"] = build_probe(headers, workdir)
            if report["buildExitCode"] != 0:
                raise ValueError("Standalone compilation failed. See build logs.")
            # Recheck the package after the build, before loading any SDK DLL.
            if verify_sdk(args.sdk_root) != (headers, runtime):
                raise ValueError("Streamline package moved during the build")
            executable = workdir / "streamline-preflight.exe"
            report["executableSha256"] = sha256(executable)
            probe_args = [str(executable), str(runtime), str(workdir), args.adapter, args.adapter_luid or ""]
            report["probeExitCode"] = invoke(probe_args, workdir, "probe", 45)
            report["probe"] = parse_probe((workdir / "probe.stdout.log").read_bytes())
            report["capabilityStatus"] = capability_status(report["probe"], report["probeExitCode"], args.adapter_luid)
            if report["probe"].get("dlssGSupportName") == "eErrorOSDisabledHWS":
                report["hardwareScheduling"] = "REJECTED_BY_SDK"
            elif (report["probe"].get("dlssGSupport") == "0" and
                  report["probe"].get("dlssGHwsRequired") == "1"):
                report["hardwareScheduling"] = "ACCEPTED_BY_SDK"
    except (OSError, UnicodeError, ValueError, runner.Incomplete, subprocess.TimeoutExpired) as exc:
        report["error"] = str(exc)
        if workdir:
            report["capabilityStatus"] = "INCOMPLETE"
    if workdir:
        (workdir / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
    if report["capabilityStatus"] == "UNSUPPORTED":
        return 1
    passed = report["packageVerification"] == "PASS" if args.verify_only else report["capabilityStatus"] == "PASS"
    return 0 if passed else 77


if __name__ == "__main__":
    raise SystemExit(main())
