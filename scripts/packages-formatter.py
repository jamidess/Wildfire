#!/usr/bin/env python3
"""\
This module formats the package version and copyright information for the
viewer and its dependent packages.

$LicenseInfo:firstyear=2014&license=viewerlgpl$
Second Life Viewer Source Code
Copyright (C) 2014, Linden Research, Inc.

This library is free software; you can redistribute it and/or
modify it under the terms of the GNU Lesser General Public
License as published by the Free Software Foundation;
version 2.1 of the License only.

This library is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
Lesser General Public License for more details.

You should have received a copy of the GNU Lesser General Public
License along with this library; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA

Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
$/LicenseInfo$
"""
import os
import sys
import errno
import re
import subprocess
import argparse

parser = argparse.ArgumentParser(description='Format dependency version and copyright information for the viewer About box content')
parser.add_argument('channel', help='viewer channel name')
parser.add_argument('version', help='viewer version number')
parser.add_argument('install_dir', help="install dir of packages")
args = parser.parse_args()

_autobuild=os.getenv('AUTOBUILD', 'autobuild')
_autobuild_env=os.environ.copy()
# Coerce stdout encoding to utf-8 as cygwin's will be detected as cp1252 otherwise.
_autobuild_env["PYTHONIOENCODING"] = "utf-8"

pkg_line=re.compile(r'^([\w-]+):\s+(.*)$')

def autobuild(*args):
    """
    Launch autobuild with specified command-line arguments.
    Return its stdout pipe from which the caller can read.
    """
    # subprocess wants a list, not a tuple
    command = [_autobuild] + list(args)
    try:
        child = subprocess.Popen(command,
                                 stdin=None, stdout=subprocess.PIPE,
                                 universal_newlines=True, env=_autobuild_env)
    except OSError as err:
        if err.errno != errno.ENOENT:
            # Don't attempt to interpret anything but ENOENT
            raise
        # Here it's ENOENT: subprocess can't find the autobuild executable.
        sys.exit("packages-formatter on %s: can't run autobuild:\n%s\n%s" % \
                 (sys.platform, ' '.join(command), err))

    # no exceptions yet, let caller read stdout
    return child.stdout

info=dict(versions={},    copyrights={})
dups=dict(versions=set(), copyrights=set())

def add_info(key, pkg, lines):
    if pkg not in info[key]:
        info[key][pkg] = '\n'.join(lines)
    # <FS:Ansariel> Only add as duplicate of the version is duplicate and the copyright string does not match
    #else:
    elif info[key][pkg] != '\n'.join(lines):
        print("key: %s - pkg: %s - line: %s" % (key, pkg, lines))
    # </FS:Ansariel>
        dups[key].add(pkg)

versions=autobuild('install', '--versions', '--install-dir', args.install_dir)
copyrights=autobuild('install', '--copyrights', '--install-dir', args.install_dir)
viewer_copyright = copyrights.readline() # first line is the copyright for the viewer itself

# Two different autobuild outputs, but we treat them essentially the same way:
# populating each into a dict; each a subdict of 'info'.
for key, rawdata in ("versions", versions), ("copyrights", copyrights):
    lines = iter(rawdata)
    try:
        line = next(lines)
    except StopIteration:
        # rawdata is completely empty? okay...
        pass
    else:
        pkg_info = pkg_line.match(line)
        # The first line for each package must match pkg_line.
        if not pkg_info:
            sys.exit("Unrecognized --%s output: %r" % (key, line))
        # Only the very first line in rawdata MUST match; for the rest of
        # rawdata, matching the regexp is how we recognize the start of the
        # next package.
        while True:                     # iterate over packages in rawdata
            pkg = pkg_info.group(1)
            pkg_lines = [pkg_info.group(2).strip()]
            for line in lines:
                pkg_info = pkg_line.match(line)
                if pkg_info:
                    # we hit the start of the next package data
                    add_info(key, pkg, pkg_lines)
                    break
                else:
                    # no package prefix: additional line for same package
                    pkg_lines.append(line.rstrip())
            else:
                # last package in the output -- finished 'lines'
                add_info(key, pkg, pkg_lines)
                break

# Now that we've run through all of both outputs -- are there duplicates?
if any(pkgs for pkgs in list(dups.values())):
    for key, pkgs in list(dups.items()):
        if pkgs:
            print("Duplicate %s for %s" % (key, ", ".join(pkgs)), file=sys.stderr)
    sys.exit(1)

print("%s %s" % (args.channel, args.version))
print("Copyright (C) 2025-2026 Wildfire contributors (Creators: Jamidess, Jasmine Ocean) (GNU LGPL v2.1).")
print("Derived from Firestorm Viewer and Second Life Viewer:")
print(viewer_copyright.rstrip())
print("Copyright (C) Linden Research, Inc.")
print()
version = list(info['versions'].items())
version.sort()
for pkg, pkg_version in version:
    print(': '.join([pkg, pkg_version]))
    try:
        print(info['copyrights'][pkg])
    except KeyError:
        sys.exit("No copyright for %s" % pkg)
    print()

wildfire_components = [
    (
        "AMD FidelityFX SDK",
        "2.4.0 (AMD FSR Upscaling & Frame Generation)",
        "Copyright (C) Advanced Micro Devices, Inc. All rights reserved. "
        "MIT License (API headers and signed DX12 runtime binaries: "
        "amd_fidelityfx_loader_dx12.dll, amd_fidelityfx_upscaler_dx12.dll, "
        "amd_fidelityfx_framegeneration_dx12.dll). "
        "AMD, the AMD Arrow logo, Radeon, FidelityFX, and AMD FSR are trademarks "
        "of Advanced Micro Devices, Inc.",
    ),
    (
        "AMD FidelityFX CAS",
        "1.x (Contrast Adaptive Sharpening)",
        "Copyright (C) 2017-2019 Advanced Micro Devices, Inc. MIT License.",
    ),
    (
        "Microsoft DirectX 12 Agility SDK",
        "1.621.0",
        "Copyright (C) Microsoft Corporation. Microsoft DirectX Software License Terms "
        "(see MICROSOFT_DIRECTX_AGILITY_SDK_LICENSE.txt).",
    ),
    (
        "Microsoft DirectX Shader Compiler (DXC)",
        "1.10.2611",
        "Copyright (C) Microsoft Corporation / LLVM Project. Microsoft DXC, LLVM Release, "
        "and MIT Licenses (see MICROSOFT_DXC_LICENSE.txt, DXC_LICENSE_LLVM.txt, DXC_LICENSE_MIT.txt).",
    ),
    (
        "NVIDIA Streamline Host Interface Headers",
        "2.14.16 (MIT headers only)",
        "Copyright (C) 2022-2026 NVIDIA Corporation. MIT License (API headers only; "
        "no proprietary NVIDIA DLSS or Streamline runtime binaries are bundled).",
    ),
    (
        "Intel XeGTAO",
        "1.0",
        "Copyright (C) 2021 Intel Corporation. MIT License.",
    ),
    (
        "Khronos PBR Neutral Tone Mapping",
        "1.0",
        "Copyright (C) The Khronos Group Inc. Apache License 2.0.",
    ),
    (
        "Dave Hoskins Hash without Sine",
        "1.0",
        "Copyright (C) 2014 David Hoskins. MIT License.",
    ),
]
for comp_name, comp_ver, comp_copy in wildfire_components:
    print("%s: %s" % (comp_name, comp_ver))
    print(comp_copy)
    print()

print(
    "Second Life(TM) Viewer Artwork Copyright (C) 2008 Linden Research, Inc., "
    "licensed under Creative Commons Attribution-ShareAlike 3.0 (CC BY-SA 3.0); "
    "see LICENSE-logos.txt. Wildfire replaces Second Life and Firestorm logos "
    "with independent Wildfire artwork. The Wildfire name, logos, icons, and "
    "login hero artwork are reserved branding of the Wildfire project "
    "(All rights reserved; see NOTICE.txt and EULA.txt)."
)
print("See licenses.txt, NOTICE.txt, and EULA.txt in the installation folder for full texts.")
