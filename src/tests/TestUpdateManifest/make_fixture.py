#!/usr/bin/env python3
#
# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

"""Writes manifest.json and cases.json next to this script for TestUpdateManifest.

The manifest is built with scripts/build_update_manifest.py and signed with openssl, like release.yml does,
but with a test key whose seed anyone can compute. Run it from anywhere after changing the script or the
manifest format, and commit the result.
"""

import base64
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = HERE.parent.parent.parent / "scripts" / "build_update_manifest.py"
SEED = hashlib.sha256(b"frt-mumble update manifest test key").digest()
OTHER_SEED = hashlib.sha256(b"frt-mumble update manifest other key").digest()
PKCS8_PREFIX = bytes.fromhex("302e020100300506032b657004220420")
PREFIX = b"frt-mumble-update-manifest-v1\n"
REPO = "deletexiumu/frt-mumble"
CDN = "https://dl.example.com"

# 1.7.4 changes only macOS, 1.7.3 only Windows, 1.7.2 and 1.7.1 both.
NOTES = {"1.7.4": "macos", "1.7.3": "windows", "1.7.2": "macos windows", "1.7.1": "macos windows"}


def run(*args: str) -> bytes:
    return subprocess.run(args, check=True, capture_output=True).stdout


def notes_text(version: str, platforms: str) -> str:
    sections = "".join(f"\n## {'macOS' if p == 'macos' else 'Windows'}\n\n- {p} change in {version}.\n"
                       for p in platforms.split())
    return f"<!-- platforms: {platforms} -->\n# Mumble {version}\n\nRelease {version}.\n{sections}"


def key_file(seed: bytes, work: Path) -> Path:
    key = work / "key.der"
    key.write_bytes(PKCS8_PREFIX + seed)
    return key


def sign(seed: bytes, message: bytes, work: Path) -> str:
    path = work / "message"
    path.write_bytes(message)
    out = work / "sig.bin"
    run("openssl", "pkeyutl", "-sign", "-keyform", "DER", "-inkey", str(key_file(seed, work)), "-rawin",
        "-in", str(path), "-out", str(out))
    return base64.b64encode(out.read_bytes()).decode("ascii")


def public_key(seed: bytes, work: Path) -> str:
    der = run("openssl", "pkey", "-inform", "DER", "-in", str(key_file(seed, work)), "-pubout", "-outform", "DER")
    return der[-32:].hex()


def envelope(payload: bytes, signature: str, fmt: int = 1) -> str:
    return json.dumps({"format": fmt, "payload": base64.b64encode(payload).decode("ascii"), "signature": signature},
                      separators=(",", ":"))


def compact(value: dict) -> bytes:
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def main() -> None:
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        notes = work / "notes"
        notes.mkdir()
        for version, platforms in NOTES.items():
            (notes / f"v{version}.md").write_text(notes_text(version, platforms), encoding="utf-8")
        files = work / "files"
        older = work / "older" / "v1.7.3"
        for directory, version in ((files, "1.7.4"), (older, "1.7.3")):
            directory.mkdir(parents=True)
            names = [f"frtble-{version}.dmg", f"frtble-{version}-x64.exe", "SHA256SUMS.txt", "SHA256SUMS.txt.sig"]
            if version == "1.7.3":
                # The Windows release has update packages, the full one and two with patches.
                names += [f"frtble-{version}-x64-full.frtpkg", f"frtble-{version}-x64-from-1.7.1.frtpkg",
                          f"frtble-{version}-x64-from-1.7.2.frtpkg"]
            for name in names:
                (directory / name).write_text(f"{version} {name}\n", encoding="utf-8")
        payload_path = work / "payload.json"
        run(sys.executable, str(SCRIPT), "build", "--version", "1.7.4", "--repo", REPO, "--notes-dir", str(notes),
            "--files-dir", str(files), "--older-dir", str(work / "older"), "--cdn-base", CDN,
            "--out", str(payload_path))
        payload_obj = json.loads(payload_path.read_bytes())
        payload_obj["sequence"] = 1700000000
        payload_obj["generatedAt"] = "2023-11-14T22:13:20Z"
        payload = compact(payload_obj)
        good = sign(SEED, PREFIX + payload, work)
        (HERE / "manifest.json").write_text(envelope(payload, good) + "\n", encoding="ascii")

        no_sha = json.loads(payload)
        for entry in no_sha["latest"].values():
            del entry["files"][0]["sha256"]
        schema2 = json.loads(payload)
        schema2["schema"] = 2
        bad_name = json.loads(payload)
        bad_name["latest"]["windows"]["files"][0]["name"] = "../mumble.exe"
        bad_from = json.loads(payload)
        bad_from["latest"]["windows"]["packages"]["deltas"][0]["from"] = "1.7"
        no_full = json.loads(payload)
        del no_full["latest"]["windows"]["packages"]["full"]
        invalid = [
            {"name": "tampered payload",
             "envelope": envelope(payload.replace(b'"sequence":1700000000', b'"sequence":1700000001'), good)},
            {"name": "signed with another key", "envelope": envelope(payload, sign(OTHER_SEED, PREFIX + payload, work))},
            {"name": "signed without prefix", "envelope": envelope(payload, sign(SEED, payload, work))},
            {"name": "format is not 1", "envelope": envelope(payload, good, fmt=2)},
            {"name": "schema is not 1", "envelope": envelope(compact(schema2), sign(SEED, PREFIX + compact(schema2), work))},
            {"name": "installer without sha256", "envelope": envelope(compact(no_sha), sign(SEED, PREFIX + compact(no_sha), work))},
            {"name": "file name with a path", "envelope": envelope(compact(bad_name), sign(SEED, PREFIX + compact(bad_name), work))},
            {"name": "delta package without a version", "envelope": envelope(compact(bad_from), sign(SEED, PREFIX + compact(bad_from), work))},
            {"name": "packages without the full one", "envelope": envelope(compact(no_full), sign(SEED, PREFIX + compact(no_full), work))},
            {"name": "not JSON", "envelope": "not json"},
        ]
        cases = {
            "publicKey": public_key(SEED, work),
            "sequence": 1700000000,
            "latest": payload_obj["latest"],
            "intermediate": [
                {"platform": "macos", "running": "1.7.1", "offered": "1.7.4", "versions": ["1.7.4", "1.7.2"]},
                {"platform": "macos", "running": "1.7.0", "offered": "1.7.4", "versions": ["1.7.4", "1.7.2", "1.7.1"]},
                {"platform": "windows", "running": "1.7.1", "offered": "1.7.3", "versions": ["1.7.3", "1.7.2"]},
                {"platform": "windows", "running": "1.7.3", "offered": "1.7.3", "versions": []},
            ],
            "invalid": invalid,
        }
        (HERE / "cases.json").write_text(json.dumps(cases, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
