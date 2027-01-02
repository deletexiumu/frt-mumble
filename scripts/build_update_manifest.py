#!/usr/bin/env python3
#
# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

"""Builds, wraps and opens update-manifest.json (format: docs/dev/updates.md).

The publish job of .github/workflows/release.yml uses it. Signing itself is done with openssl; this script
only deals with the JSON:

- check: verifies the release notes (platform marker) and that a tag matches the version in CMakeLists.txt.
- plan: lists the versions older than this one that some platform's latest points to (one per line), so
  that the workflow can download their files.
- build: writes the manifest payload. Each platform's latest is the newest release whose notes mark that
  platform. It is computed again from docs/release-notes/v*.md every time; sizes and SHA-256 are computed
  from the local files.
- message: writes the message to sign (prefix + payload bytes).
- envelope: wraps payload and base64 signature into the published envelope.
- open: splits an envelope into payload, message to verify and raw signature.
- files: lists the files the latest entries point to (tag, name, SHA-256), for the CDN upload.
- bases: lists the older versions that changed --platform (default Windows), newest first, at most
  --count: the versions the update packages of this release get patches against
  (scripts/build_update_package.py).

Errors are printed and end the script with exit code 1.
"""

import argparse
import base64
import hashlib
import json
import re
import sys
from datetime import datetime, timezone
from pathlib import Path

SCHEMA = 1
FORMAT = 1
MAX_RELEASES = 20
# The client accepts up to 1 MiB; old notes are dropped to stay below half of that.
MAX_ENVELOPE_BYTES = 524_288
SIGNING_PREFIX = b"frt-mumble-update-manifest-v1\n"
# Platform -> CPU architecture of the installer that CI builds for it.
PLATFORMS = {"macos": "arm64", "windows": "x64"}
PLATFORM_MARKER = re.compile(r"<!--\s*platforms:([^>]*?)\s*-->")
PLATFORM_HEADING = re.compile(r"^#{1,6}\s+(macOS|Windows)\s*#*\s*$", re.MULTILINE | re.IGNORECASE)
NOTES_NAME = re.compile(r"^v(\d+)\.(\d+)\.(\d+)\.md$")
SHARED_FILES = ("SHA256SUMS.txt", "SHA256SUMS.txt.sig")
# Platform -> the part of the update package names after the version (scripts/build_update_package.py).
PACKAGE_PREFIX = {"macos": "macos-arm64", "windows": "x64"}
DELTA_NAME = re.compile(r"^frtble-(\d+\.\d+\.\d+)-(x64|macos-arm64)-from-(\d+\.\d+\.\d+)\.frtpkg$")


def fail(message: str) -> None:
    print(f"error: {message}", file=sys.stderr)
    sys.exit(1)


def parse_version(text: str) -> tuple:
    match = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)", text)
    if not match:
        fail(f"{text} is not a major.minor.patch version (pre-releases are not part of the manifest)")
    return tuple(int(part) for part in match.groups())


def platforms_of(notes: str, path: Path) -> list:
    """The platforms a release note marks, in the order of PLATFORMS."""
    lines = notes.splitlines()
    markers = PLATFORM_MARKER.findall(notes)
    if len(markers) != 1 or not lines or not PLATFORM_MARKER.fullmatch(lines[0].strip()):
        fail(f"{path} needs exactly one platform marker, on its first line")
    names = markers[0].split()
    if not names or any(name not in PLATFORMS for name in names) or len(set(names)) != len(names):
        fail(f"{path} has an invalid platform marker: {markers[0].strip()}")
    for heading in PLATFORM_HEADING.findall(notes):
        if heading.lower() not in names:
            fail(f"{path} has a '{heading}' section, but its marker does not name that platform")
    return [name for name in PLATFORMS if name in names]


def collect_releases(notes_dir: Path, version: tuple) -> list:
    """The release notes up to this version, newest first."""
    found = []
    for path in notes_dir.glob("v*.md"):
        match = NOTES_NAME.match(path.name)
        if not match:
            continue
        number = tuple(int(part) for part in match.groups())
        if number > version:
            continue
        text = path.read_text(encoding="utf-8")
        found.append((number, {
            "version": ".".join(str(part) for part in number),
            "platforms": platforms_of(text, path),
            "notes": text,
        }))
    found.sort(key=lambda item: item[0], reverse=True)
    return [entry for _, entry in found]


def latest_versions(releases: list) -> dict:
    result = {}
    for platform in PLATFORMS:
        match = next((entry["version"] for entry in releases if platform in entry["platforms"]), None)
        if match is None:
            fail(f"no release note marks {platform}")
        result[platform] = match
    return result


def installer_name(platform: str, version: str) -> str:
    """The installer the client downloads, as osxdist.py and the WiX bundle name it."""
    return f"frtble-{version}.dmg" if platform == "macos" else f"frtble-{version}-x64.exe"


def file_entry(files_dir: Path, name: str, urls: list) -> dict:
    path = files_dir / name
    if not path.is_file():
        fail(f"{name} is missing in {files_dir}")
    data = path.read_bytes()
    return {"name": name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "urls": urls}


def platform_latest(args: argparse.Namespace, platform: str, version: str) -> dict:
    tag = f"v{version}"
    files_dir = Path(args.files_dir) if version == args.version else Path(args.older_dir) / tag

    def entry(name: str) -> dict:
        urls = []
        if args.cdn_base:
            urls.append(f"{args.cdn_base.rstrip('/')}/{tag}/{name}")
        urls.append(f"https://github.com/{args.repo}/releases/download/{tag}/{name}")
        return file_entry(files_dir, name, urls)

    result = {
        "version": version,
        "tag": tag,
        "pageURL": f"https://github.com/{args.repo}/releases/tag/{tag}",
        "arch": PLATFORMS[platform],
        "files": [entry(name) for name in (installer_name(platform, version), *SHARED_FILES)],
    }
    # Windows releases before the portable client (1.7.0) and macOS releases before 1.10.0 have no update
    # packages.
    prefix = PACKAGE_PREFIX[platform]
    full = f"frtble-{version}-{prefix}-full.frtpkg"
    if (files_dir / full).is_file():
        deltas = []
        for path in sorted(files_dir.glob(f"frtble-{version}-{prefix}-from-*.frtpkg")):
            match = DELTA_NAME.match(path.name)
            if not match or match.group(1) != version or match.group(2) != prefix:
                fail(f"unexpected package {path.name}")
            deltas.append({"from": match.group(3), **entry(path.name)})
        deltas.sort(key=lambda item: parse_version(item["from"]), reverse=True)
        result["packages"] = {"full": entry(full), "deltas": deltas}
    return result


def project_version(cmake: Path) -> str:
    """major.minor from `VERSION "1.0.${BUILD_NUMBER}"` in CMakeLists.txt."""
    match = re.search(r'VERSION\s+"(\d+)\.(\d+)\.\$\{BUILD_NUMBER\}"', cmake.read_text(encoding="utf-8"))
    if not match:
        fail(f"no VERSION \"<major>.<minor>.${{BUILD_NUMBER}}\" in {cmake}")
    return f"{match.group(1)}.{match.group(2)}"


def check(args: argparse.Namespace) -> None:
    """Checks all release notes and, with --tag, that the tag is v<major>.<minor>.<n> of CMakeLists.txt.

    Prints the version and the build number (the patch component) as `version=…` and `build_number=…`.
    """
    for path in sorted(Path(args.notes_dir).glob("v*.md")):
        if not NOTES_NAME.match(path.name):
            fail(f"{path.name} is not named v<major>.<minor>.<patch>.md")
        platforms_of(path.read_text(encoding="utf-8"), path)
    prefix = project_version(Path(args.cmake))
    if args.tag:
        match = re.fullmatch(r"v(\d+\.\d+)\.(\d+)", args.tag)
        if not match or match.group(1) != prefix:
            fail(f"tag {args.tag} is not v{prefix}.<build number>")
        build_number = int(match.group(2))
        version = f"{prefix}.{build_number}"
        if not (Path(args.notes_dir) / f"v{version}.md").is_file():
            fail(f"release notes {args.notes_dir}/v{version}.md are missing")
    else:
        build_number = 0
        version = f"{prefix}.0"
    print(f"version={version}")
    print(f"build_number={build_number}")


def plan(args: argparse.Namespace) -> None:
    releases = collect_releases(Path(args.notes_dir), parse_version(args.version))
    for version in sorted({v for v in latest_versions(releases).values() if v != args.version}):
        print(version)


def encoded_size(payload: dict) -> int:
    raw = len(json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8"))
    return (raw + 2) // 3 * 4 + 200


def build(args: argparse.Namespace) -> None:
    releases = collect_releases(Path(args.notes_dir), parse_version(args.version))
    if not releases or releases[0]["version"] != args.version:
        fail(f"release notes v{args.version}.md are missing")
    versions = latest_versions(releases)
    now = datetime.now(timezone.utc)
    payload = {
        "schema": SCHEMA,
        "sequence": int(now.timestamp()),
        "generatedAt": now.strftime("%Y-%m-%dT%H:%M:%SZ"),
        "latest": {platform: platform_latest(args, platform, versions[platform]) for platform in PLATFORMS},
        "releases": releases[:MAX_RELEASES],
    }
    keep = set(versions.values())
    while encoded_size(payload) > MAX_ENVELOPE_BYTES:
        removable = [i for i, entry in enumerate(payload["releases"]) if entry["version"] not in keep]
        if not removable:
            fail("the manifest is too large and no old notes can be dropped")
        del payload["releases"][removable[-1]]
    Path(args.out).write_bytes(json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8"))
    summary = ", ".join(f"{name} {entry['version']}" for name, entry in payload["latest"].items())
    print(f"payload written; this release changes {' '.join(releases[0]['platforms'])}; latest: {summary}")


def message(args: argparse.Namespace) -> None:
    Path(args.out).write_bytes(SIGNING_PREFIX + Path(args.payload).read_bytes())


def envelope(args: argparse.Namespace) -> None:
    payload = Path(args.payload).read_bytes()
    signature = Path(args.signature).read_text(encoding="ascii").strip()
    if len(base64.b64decode(signature, validate=True)) != 64:
        fail("the signature is not 64 bytes long")
    document = {"format": FORMAT, "payload": base64.b64encode(payload).decode("ascii"), "signature": signature}
    data = json.dumps(document, separators=(",", ":")).encode("ascii") + b"\n"
    if len(data) > MAX_ENVELOPE_BYTES:
        fail(f"the manifest has {len(data)} bytes, more than the budget of 512 KiB")
    Path(args.out).write_bytes(data)
    print(f"wrote {args.out} ({len(data)} bytes)")


def open_envelope(args: argparse.Namespace) -> None:
    try:
        document = json.loads(Path(args.envelope).read_bytes())
        payload = base64.b64decode(document["payload"], validate=True)
        signature = base64.b64decode(document["signature"], validate=True)
    except (ValueError, KeyError, TypeError) as error:
        fail(f"cannot parse the envelope: {error}")
    if document.get("format") != FORMAT or len(signature) != 64:
        fail("wrong envelope format or signature length")
    Path(args.payload_out).write_bytes(payload)
    Path(args.message_out).write_bytes(SIGNING_PREFIX + payload)
    Path(args.signature_out).write_bytes(signature)


def list_files(args: argparse.Namespace) -> None:
    payload = json.loads(Path(args.payload).read_bytes())
    seen = set()
    for platform in PLATFORMS:
        entry = payload["latest"][platform]
        packages = entry.get("packages", {})
        for file in [*entry["files"], *([packages["full"]] if packages else []), *packages.get("deltas", [])]:
            line = f"{entry['tag']} {file['name']} {file['sha256']}"
            if len(line.split()) != 3:
                fail(f"white space in a file name or tag: {line}")
            if line not in seen:
                seen.add(line)
                print(line)


def bases(args: argparse.Namespace) -> None:
    releases = collect_releases(Path(args.notes_dir), parse_version(args.version))
    older = [entry["version"] for entry in releases if entry["version"] != args.version and args.platform in entry["platforms"]]
    for version in older[:args.count]:
        print(version)


def main(argv: list) -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)

    sub = commands.add_parser("check", help="check release notes and the tag")
    sub.add_argument("--notes-dir", default="docs/release-notes")
    sub.add_argument("--cmake", default="CMakeLists.txt")
    sub.add_argument("--tag", default="", help="the pushed tag, e.g. v1.0.0")
    sub.set_defaults(handler=check)

    sub = commands.add_parser("plan", help="list older versions some platform's latest points to")
    sub.add_argument("--version", required=True)
    sub.add_argument("--notes-dir", required=True)
    sub.set_defaults(handler=plan)

    sub = commands.add_parser("build", help="write the manifest payload")
    sub.add_argument("--version", required=True)
    sub.add_argument("--repo", required=True, help="e.g. deletexiumu/frt-mumble")
    sub.add_argument("--notes-dir", required=True)
    sub.add_argument("--files-dir", required=True, help="the files of this release, SHA256SUMS.txt included")
    sub.add_argument("--older-dir", default="older", help="files of older releases in <dir>/v<version>/")
    sub.add_argument("--cdn-base", default="", help="public URL of the CDN; empty: GitHub only")
    sub.add_argument("--out", required=True)
    sub.set_defaults(handler=build)

    sub = commands.add_parser("message", help="write the message to sign")
    sub.add_argument("--payload", required=True)
    sub.add_argument("--out", required=True)
    sub.set_defaults(handler=message)

    sub = commands.add_parser("envelope", help="wrap payload and signature")
    sub.add_argument("--payload", required=True)
    sub.add_argument("--signature", required=True, help="file with one line of base64")
    sub.add_argument("--out", required=True)
    sub.set_defaults(handler=envelope)

    sub = commands.add_parser("open", help="split an envelope")
    sub.add_argument("--envelope", required=True)
    sub.add_argument("--payload-out", required=True)
    sub.add_argument("--message-out", required=True)
    sub.add_argument("--signature-out", required=True)
    sub.set_defaults(handler=open_envelope)

    sub = commands.add_parser("files", help="list the files the latest entries point to")
    sub.add_argument("--payload", required=True)
    sub.set_defaults(handler=list_files)

    sub = commands.add_parser("bases", help="list the older versions of a platform to make patches against")
    sub.add_argument("--version", required=True)
    sub.add_argument("--notes-dir", required=True)
    sub.add_argument("--platform", choices=PLATFORMS, default="windows")
    sub.add_argument("--count", type=int, default=5)
    sub.set_defaults(handler=bases)

    args = parser.parse_args(argv)
    args.handler(args)


if __name__ == "__main__":
    main(sys.argv[1:])
