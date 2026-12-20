# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
"""Compute a numeric Firedodo source identifier for CMake (standard library only)."""
import argparse
import hashlib
import os
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor


def file_digest(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def build_id(root, files, flavor):
    digest = hashlib.sha256(f"Firedodo source identity v1\n{flavor}\n".encode())
    files = sorted(files)
    # Resource trees contain many small files. Read a bounded number in
    # parallel, while folding their hashes into a deterministic sorted order.
    with ThreadPoolExecutor(max_workers=8) as executor:
        for path, content in zip(files, executor.map(file_digest, files)):
            relative = path.relative_to(root).as_posix()
            digest.update(f"{relative}:{content}\n".encode())
    return int(digest.hexdigest()[:15], 16)


HEADER_SUFFIXES = (".h", ".hh", ".hpp", ".hxx", ".inl", ".ipp", ".inc", ".tpp")


def header_build_id(root, files, flavor):
    """Conservatively invalidate viewer objects when repository headers change.

    MSBuild's compiler tracker can retain only the PCH read, losing transitive
    header dependencies. This identifier goes on every viewer/PCH compile
    command, so command tracking invalidates stale objects independently of
    those include records. Keep cpp files and assets out of this identifier:
    their changes must retain normal incremental compilation.
    """
    headers = []
    for path in files:
        name = path.name.lower()
        if name.endswith(".in"):
            name = name[:-3]
        if name.startswith("firedodo_") and name.endswith("_internal.h"):
            continue
        if name.endswith(HEADER_SUFFIXES):
            headers.append(path)
    return build_id(root, headers, f"viewer-header-abi-v1|{flavor}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--inputs", required=True, type=Path)
    parser.add_argument("--flavor", required=True)
    parser.add_argument("--expected", help="Reject a build whose source identity is stale")
    parser.add_argument("--headers-only", action="store_true",
                        help="Compute the viewer/PCH header dependency command identifier")
    args = parser.parse_args()
    # These are absolute CMake paths; normalize '..' without resolving every
    # file through the filesystem, which is expensive for the resource tree.
    files = [Path(os.path.abspath(line)) for line in args.inputs.read_text(encoding="utf-8").splitlines()]
    identity_function = header_build_id if args.headers_only else build_id
    identity = str(identity_function(Path(os.path.abspath(args.root)), files, args.flavor))
    if args.expected and identity != args.expected:
        parser.exit(1, "Firedodo source contents changed after configuration. Run CMake configure again before building.\n")
    if not args.expected:
        print(identity)
