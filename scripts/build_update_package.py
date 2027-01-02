#!/usr/bin/env python3
#
# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

"""Builds the portable Windows client and the update packages of both clients (format: docs/dev/updates.md).

The publish job of .github/workflows/release.yml uses it:

- extract: unpacks the client files from a release's MSI (msiextract, from msitools) or portable zip, or
  with --platform macos the app bundle from its disk image (7-Zip 21 or newer, which reads APFS).
- build: writes frtble-<version>-windows-x64.zip (the portable client), the full update package
  frtble-<version>-x64-full.frtpkg and, for every --base, a delta package
  frtble-<version>-x64-from-<base>.frtpkg with binary patches against that older version. With --platform
  macos there is no zip and the packages are frtble-<version>-macos-arm64-full.frtpkg and
  frtble-<version>-macos-arm64-from-<base>.frtpkg; their paths are relative to the app bundle. Every
  package is applied again and compared with the files before it is written.
- apply: applies a package to a directory, the way the client does.

Errors are printed and end the script with exit code 1.
"""

import argparse
import hashlib
import json
import os
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

MAGIC = b"FRTPKG01"
# Format 2 adds "executable" to files and the list "dirs" (macOS). Windows packages stay at format 1, which
# the Windows clients of 1.7 to 1.9 read.
FORMAT = 1
FORMAT_WITH_MODES = 2
# The client refuses larger headers and blocks.
MAX_HEADER_BYTES = 1024 * 1024
MAX_BLOCK_BYTES = 32 * 1024 * 1024
# A block holds this much uncompressed data, a patch record at most RECORD_BYTES of diff and extra data.
BLOCK_BYTES = 8 * 1024 * 1024
RECORD_BYTES = 4 * 1024 * 1024
PORTABLE_FILE = "portable.json"
PORTABLE_DIR = "frtble"
# "_" for the app bundle's _CodeSignature.
PATH_PART = re.compile(r"^[A-Za-z0-9_][A-Za-z0-9._-]*$")
MSI_CLIENT_DIR = Path("ProgramFiles64Folder") / "frtble" / "client"
# Platform -> (prefix of the package names after the version, a file every client has).
PLATFORMS = {"windows": ("x64", "mumble.exe"), "macos": ("macos-arm64", "Contents/Info.plist")}


class Tree:
    """The files of one client version: relative path (with /) -> bytes, the paths of the executable files
    and every directory (macOS only; both empty on Windows)."""

    def __init__(self, files: dict, executable: set = frozenset(), dirs: list = ()):
        self.files = files
        self.executable = set(executable)
        self.dirs = sorted(dirs)

    def __eq__(self, other) -> bool:
        return (self.files, self.executable, self.dirs) == (other.files, other.executable, other.dirs)


def fail(message: str) -> None:
    print(f"error: {message}", file=sys.stderr)
    sys.exit(1)


def check_path(path: str) -> str:
    parts = path.split("/")
    if (not parts or any(not PATH_PART.match(part) or part.endswith(".") for part in parts)
            or path == PORTABLE_FILE):
        fail(f"not an acceptable file path: {path!r}")
    return path


def client_files(directory: Path, platform: str = "windows") -> Tree:
    """Every file below directory, without portable.json. On macOS also which are executable, and the
    directories; symbolic links are refused there (the packages cannot hold them)."""
    result, executable, dirs = {}, set(), []
    for path in sorted(directory.rglob("*")):
        name = path.relative_to(directory).as_posix()
        if platform == "macos" and path.is_symlink():
            fail(f"{directory} contains the symbolic link {name}")
        if path.is_dir() and platform == "macos":
            dirs.append(check_path(name))
        elif path.is_file() and name != PORTABLE_FILE:
            result[check_path(name)] = path.read_bytes()
            if platform == "macos" and path.stat().st_mode & 0o111:
                executable.add(name)
    required = PLATFORMS[platform][1]
    if required not in result:
        fail(f"{directory} has no {required}")
    lowered = [name.lower() for name in [*result, *dirs]]
    if len(set(lowered)) != len(lowered):
        fail(f"{directory} has file names that differ only in case")
    return Tree(result, executable, dirs)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def block(data: bytes) -> bytes:
    """One block: its length, then the data as qCompress() writes it (big-endian length, zlib stream)."""
    packed = struct.pack(">I", len(data)) + zlib.compress(data, 9)
    if len(data) > MAX_BLOCK_BYTES or len(packed) > MAX_BLOCK_BYTES:
        fail("a block is too large")
    return struct.pack("<I", len(packed)) + packed


def full_blocks(data: bytes) -> list:
    return [block(data[i:i + BLOCK_BYTES]) for i in range(0, len(data), BLOCK_BYTES)] or [block(b"")]


def patch_records(old: bytes, new: bytes):
    """bsdiff's records (x bytes added to the old data, y new bytes, then skip z old bytes), none longer than
    RECORD_BYTES."""
    import bsdiff4.core
    import bsdiff4.format

    control_block, diff, extra = bsdiff4.core.diff(old, new)
    controls = bsdiff4.format.unpack_control_block(control_block)
    diff_pos = extra_pos = 0
    for x, y, z in controls:
        while x > RECORD_BYTES:
            yield RECORD_BYTES, 0, 0, diff[diff_pos:diff_pos + RECORD_BYTES], b""
            diff_pos += RECORD_BYTES
            x -= RECORD_BYTES
        while y > RECORD_BYTES:
            yield x, RECORD_BYTES, 0, diff[diff_pos:diff_pos + x], extra[extra_pos:extra_pos + RECORD_BYTES]
            diff_pos += x
            extra_pos += RECORD_BYTES
            x = 0
            y -= RECORD_BYTES
        yield x, y, z, diff[diff_pos:diff_pos + x], extra[extra_pos:extra_pos + y]
        diff_pos += x
        extra_pos += y


def patch_blocks(old: bytes, new: bytes) -> list:
    blocks, current = [], bytearray()
    for x, y, z, diff, extra in patch_records(old, new):
        current += struct.pack("<qqq", x, y, z) + diff + extra
        if len(current) >= BLOCK_BYTES:
            blocks.append(block(bytes(current)))
            current = bytearray()
    if current or not blocks:
        blocks.append(block(bytes(current)))
    return blocks


def apply_patch(old: bytes, payloads: list, size: int) -> bytes:
    """Applies the records with the same checks as the client; bsdiff4 does the byte work."""
    import bsdiff4.core
    import bsdiff4.format

    controls, diffs, extras = [], [], []
    old_pos = new_pos = 0
    for payload in payloads:
        pos = 0
        while pos < len(payload):
            if pos + 24 > len(payload):
                raise ValueError("truncated record")
            x, y, z = struct.unpack_from("<qqq", payload, pos)
            pos += 24
            if (x < 0 or y < 0 or pos + x + y > len(payload) or new_pos + x + y > size or old_pos < 0
                    or old_pos + x > len(old)):
                raise ValueError("bad record")
            controls.append((x, y, z))
            diffs.append(payload[pos:pos + x])
            extras.append(payload[pos + x:pos + x + y])
            pos += x + y
            old_pos += x + z
            new_pos += x + y
    if new_pos != size:
        raise ValueError("the patch does not fill the file")
    return bsdiff4.core.patch(old, bsdiff4.format.pack_control_block(*controls), b"".join(diffs), b"".join(extras))


def file_data(item):
    """Worker: the blocks of one file of one package, a patch if base data is given."""
    package, path, new, old = item
    if old is None:
        return package, path, "full", full_blocks(new)
    return package, path, "patch", patch_blocks(old, new)


def write_packages(packages: list, version: str, tree: Tree, jobs: int, platform: str = "windows") -> None:
    """Writes every package of (path, base version, base Tree); base version "" is the full package.
    The files of all packages are compressed and diffed side by side."""
    files = tree.files
    work = []
    for index, (_, _, base) in enumerate(packages):
        for path, data in files.items():
            if base.files.get(path) != data:
                work.append((index, path, data, base.files.get(path)))
    results = {}
    with ProcessPoolExecutor(max_workers=max(1, jobs)) as pool:
        for index, path, kind, blocks in pool.map(file_data, work):
            results[(index, path)] = (kind, blocks)
    for index, (out, base_version, base) in enumerate(packages):
        entries = []
        for path, data in files.items():
            entry = {"path": path, "size": len(data), "sha256": sha256(data)}
            if (index, path) in results:
                kind, blocks = results[(index, path)]
                entry["data"] = kind
                entry["blocks"] = len(blocks)
                if kind == "patch":
                    entry["baseSha256"] = sha256(base.files[path])
            else:
                entry["data"] = "same"
            if path in tree.executable:
                entry["executable"] = True
            entries.append(entry)
        header = {"format": FORMAT, "version": version, "base": base_version, "files": entries}
        if platform == "macos":
            header["format"] = FORMAT_WITH_MODES
            header["dirs"] = tree.dirs
        header_bytes = json.dumps(header, separators=(",", ":")).encode("utf-8")
        if len(header_bytes) > MAX_HEADER_BYTES:
            fail("the package header is too large")
        with open(out, "wb") as stream:
            stream.write(MAGIC + struct.pack("<I", len(header_bytes)) + header_bytes)
            for path in files:
                for data in results.get((index, path), (None, []))[1]:
                    stream.write(data)
        if apply_package(out, base) != tree:
            fail(f"{out.name} does not reproduce the files")
        print(f"wrote {out.name} ({out.stat().st_size} bytes)")


def read_package(path: Path):
    data = path.read_bytes()
    if data[:8] != MAGIC:
        raise ValueError("not an update package")
    (length,) = struct.unpack_from("<I", data, 8)
    if length > MAX_HEADER_BYTES:
        raise ValueError("header too large")
    header = json.loads(data[12:12 + length])
    pos = 12 + length
    blocks = {}
    for entry in header["files"]:
        payloads = []
        for _ in range(entry.get("blocks", 0)):
            (size,) = struct.unpack_from("<I", data, pos)
            packed = data[pos + 4:pos + 4 + size]
            pos += 4 + size
            (expected,) = struct.unpack_from(">I", packed, 0)
            payload = zlib.decompress(packed[4:])
            if len(payload) != expected:
                raise ValueError("block size mismatch")
            payloads.append(payload)
        blocks[entry["path"]] = payloads
    if pos != len(data):
        raise ValueError("trailing data")
    return header, blocks


def apply_package(package: Path, base: Tree) -> Tree:
    """The files a package produces, given the files of its base (empty for a full package)."""
    header, blocks = read_package(package)
    if header.get("format") not in (FORMAT, FORMAT_WITH_MODES):
        raise ValueError("unknown package format")
    with_modes = header["format"] == FORMAT_WITH_MODES
    if not with_modes and ("dirs" in header or any("executable" in entry for entry in header["files"])):
        raise ValueError("modes in a format 1 package")
    dirs = [check_path(path) for path in header.get("dirs", [])]
    result, executable = {}, set()
    base = base.files
    for entry in header["files"]:
        path = check_path(entry["path"])
        kind = entry["data"]
        if kind == "full":
            data = b"".join(blocks[path])
        elif kind == "patch":
            old = base.get(path)
            if old is None or sha256(old) != entry["baseSha256"]:
                raise ValueError(f"{path}: base file differs")
            data = apply_patch(old, blocks[path], entry["size"])
        elif kind == "same":
            data = base.get(path)
            if data is None:
                raise ValueError(f"{path}: missing in the base")
        else:
            raise ValueError(f"{path}: unknown data {kind}")
        if len(data) != entry["size"] or sha256(data) != entry["sha256"]:
            raise ValueError(f"{path}: result differs")
        result[path] = data
        if entry.get("executable", False) is True:
            executable.add(path)
    for directory in dirs:
        if directory in result:
            raise ValueError(f"{directory}: a file and a directory")
    return Tree(result, executable, dirs)


def portable_json(files: dict) -> bytes:
    return json.dumps({"format": FORMAT, "files": list(files)}, indent=1).encode("utf-8") + b"\n"


def write_zip(out: Path, files: dict) -> None:
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path, data in {**files, PORTABLE_FILE: portable_json(files)}.items():
            info = zipfile.ZipInfo(f"{PORTABLE_DIR}/{path}", date_time=(2020, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            archive.writestr(info, data)


def check_code_resources(app: Path) -> None:
    """The files that the app's seal lists must have its SHA-256: a check that the disk image was read
    correctly. The executable itself is checked by the client, with the code signature."""
    seal = app / "Contents" / "_CodeSignature" / "CodeResources"
    if not seal.is_file():
        fail(f"{app.name} has no _CodeSignature/CodeResources")
    with open(seal, "rb") as stream:
        listed = plistlib.load(stream).get("files2", {})
    for name, value in listed.items():
        if not isinstance(value, dict) or "hash2" not in value:
            continue
        path = app / "Contents" / name
        if not path.is_file() or path.is_symlink():
            if value.get("optional"):
                continue
            fail(f"{app.name}: {name} is sealed but missing")
        if hashlib.sha256(path.read_bytes()).digest() != value["hash2"]:
            fail(f"{app.name}: {name} differs from its seal")


def extract_app(source: Path, temp: str) -> Path:
    """Unpacks a disk image with 7-Zip and returns its only app bundle."""
    seven = shutil.which("7zz") or shutil.which("7z")
    if not seven:
        fail("7-Zip (7zz or 7z) is needed to read a disk image")
    subprocess.run([seven, "x", "-y", f"-o{temp}", str(source)], check=True, stdout=subprocess.DEVNULL)
    apps = [path for path in Path(temp).iterdir() if path.suffix == ".app" and path.is_dir() and not path.is_symlink()]
    if len(apps) != 1:
        fail(f"{source} does not contain exactly one app")
    check_code_resources(apps[0])
    return apps[0]


def extract(args: argparse.Namespace) -> None:
    source = Path(args.source)
    out = Path(args.out)
    if out.exists() and any(out.iterdir()):
        fail(f"{out} is not empty")
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        if args.platform == "macos":
            if source.suffix != ".dmg":
                fail(f"{source} is not a disk image")
            root = extract_app(source, temp)
        elif source.suffix == ".msi":
            subprocess.run(["msiextract", "-C", temp, str(source)], check=True, stdout=subprocess.DEVNULL)
            root = Path(temp) / MSI_CLIENT_DIR
        elif source.suffix == ".zip":
            with zipfile.ZipFile(source) as archive:
                for name in archive.namelist():
                    if name.endswith("/"):
                        continue
                    parts = name.split("/")
                    if parts[0] != PORTABLE_DIR or len(parts) < 2:
                        fail(f"unexpected entry {name} in {source}")
                    if "/".join(parts[1:]) != PORTABLE_FILE:
                        check_path("/".join(parts[1:]))
                archive.extractall(temp)
            root = Path(temp) / PORTABLE_DIR
        else:
            fail(f"{source} is neither an MSI nor a zip")
        write_tree(client_files(root, args.platform), out)
    print(f"extracted {source.name} to {out}")


def write_tree(tree: Tree, out: Path) -> None:
    for directory in tree.dirs:
        (out / directory).mkdir(parents=True, exist_ok=True)
    for path, data in tree.files.items():
        target = out / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        target.chmod(0o755 if path in tree.executable else 0o644)


def build(args: argparse.Namespace) -> None:
    platform = args.platform
    tree = client_files(Path(args.files), platform)
    out = Path(args.out_dir)
    out.mkdir(parents=True, exist_ok=True)
    version = args.version
    prefix = PLATFORMS[platform][0]

    if platform == "windows":
        zip_path = out / f"frtble-{version}-windows-x64.zip"
        write_zip(zip_path, tree.files)
        print(f"wrote {zip_path.name}")

    packages = [(out / f"frtble-{version}-{prefix}-full.frtpkg", "", Tree({}))]
    for spec in args.base:
        base_version, _, directory = spec.partition("=")
        if not directory or not re.fullmatch(r"\d+\.\d+\.\d+", base_version) or base_version == version:
            fail(f"--base wants <older version>=<directory>, not {spec}")
        packages.append((out / f"frtble-{version}-{prefix}-from-{base_version}.frtpkg", base_version,
                         client_files(Path(directory), platform)))
    write_packages(packages, version, tree, args.jobs, platform)


def apply(args: argparse.Namespace) -> None:
    base = client_files(Path(args.base), args.platform) if args.base else Tree({})
    try:
        tree = apply_package(Path(args.package), base)
    except (ValueError, KeyError, struct.error, zlib.error) as error:
        fail(f"cannot apply {args.package}: {error}")
    write_tree(tree, Path(args.out))
    print(f"wrote {len(tree.files)} files to {args.out}")


def main(argv: list) -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)

    sub = commands.add_parser("extract", help="unpack the client files of an MSI or portable zip")
    sub.add_argument("--source", required=True)
    sub.add_argument("--out", required=True)
    sub.add_argument("--platform", choices=PLATFORMS, default="windows")
    sub.set_defaults(handler=extract)

    sub = commands.add_parser("build", help="write the portable zip and the update packages")
    sub.add_argument("--version", required=True)
    sub.add_argument("--files", required=True, help="directory with the client files")
    sub.add_argument("--base", action="append", default=[], help="<older version>=<directory with its files>")
    sub.add_argument("--out-dir", required=True)
    sub.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    sub.add_argument("--platform", choices=PLATFORMS, default="windows")
    sub.set_defaults(handler=build)

    sub = commands.add_parser("apply", help="apply a package")
    sub.add_argument("--package", required=True)
    sub.add_argument("--base", default="", help="directory with the files of the package's base version")
    sub.add_argument("--out", required=True)
    sub.add_argument("--platform", choices=PLATFORMS, default="windows")
    sub.set_defaults(handler=apply)

    args = parser.parse_args(argv)
    args.handler(args)


if __name__ == "__main__":
    main(sys.argv[1:])
