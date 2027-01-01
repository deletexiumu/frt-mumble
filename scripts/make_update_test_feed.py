#!/usr/bin/env python3
#
# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

r"""Makes a local test feed for the portable Windows update (docs/dev/updates.md, Testing). Run it on Windows:

  python make_update_test_feed.py --new-build <dir with mumble.exe, the DLLs and licenses/> --work <empty dir>

Needs: pip install bsdiff4==1.4.4 cryptography. The manifest is signed with the test key of
src/tests/TestUpdateManifest.

Makes in <work>:
  frtble\            portable copy of the given build, marked as version 1.6.9 (run it with MUMBLE_UPDATE_FAKE_VERSION=1.6.9)
  feed\              update-manifest.json + v1.7.90\ packages; serve it with
                     python -m http.server 18765 --bind 127.0.0.1 --directory <work>\feed
  expected\          what frtble\ must contain after the update (portable.json aside)
  cfg\                mumble_settings.json (quit without asking, no wizards) and a test certificate
and prints the environment variables and the arguments for the client.

Version 1.7.90 = that build with 1 MiB appended to mumble.exe (still runs), a changed license,
a new file added.txt and licenses/speex.txt removed.
"""

import argparse
import base64
import datetime
import hashlib
import json
import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, NoEncryption, PublicFormat, pkcs12
from cryptography.x509.oid import NameOID

SEED = hashlib.sha256(b"frt-mumble update manifest test key").digest()
PREFIX = b"frt-mumble-update-manifest-v1\n"
PORT = 18765
OLD, NEW = "1.6.9", "1.7.90"


def test_certificate() -> bytes:
    """A self-signed client certificate as an unencrypted PKCS #12 file."""
    key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "frtble update test")])
    now = datetime.datetime.now(datetime.timezone.utc)
    certificate = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
                   .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(days=1))
                   .not_valid_after(now + datetime.timedelta(days=365)).sign(key, hashes.SHA256()))
    return pkcs12.serialize_key_and_certificates(None, key, certificate, None, NoEncryption())


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--new-build", required=True)
    parser.add_argument("--work", required=True)
    args = parser.parse_args()
    script = Path(__file__).resolve().parent / "build_update_package.py"
    work = Path(args.work)
    work.mkdir(parents=True, exist_ok=True)

    old = work / "files-old"
    shutil.rmtree(old, ignore_errors=True)
    old.mkdir()
    build = Path(args.new_build)
    for name in ["mumble.exe", "speexdsp.dll", "rnnoise.dll", "mumble_ol.dll", "mumble_ol_helper.exe",
                 "mumble_ol_helper_x64.exe", "mumble_ol_x64.dll"]:
        if (build / name).is_file():
            shutil.copy2(build / name, old / name)
    shutil.copytree(build / "licenses", old / "licenses")

    new = work / "expected"
    shutil.rmtree(new, ignore_errors=True)
    shutil.copytree(old, new)
    with open(new / "mumble.exe", "ab") as stream:
        stream.write(os.urandom(1024 * 1024))
    with open(new / "licenses" / "gpl.txt", "a", encoding="utf-8") as stream:
        stream.write("\nchanged by the update test\n")
    (new / "added.txt").write_text("added by the update test\n", encoding="utf-8")
    (new / "licenses" / "speex.txt").unlink()

    feed = work / "feed"
    shutil.rmtree(feed, ignore_errors=True)
    packages = feed / f"v{NEW}"
    subprocess.run([sys.executable, str(script), "build", "--version", NEW, "--files", str(new),
                    "--base", f"{OLD}={old}", "--out-dir", str(packages)], check=True)
    (packages / f"frtble-{NEW}-windows-x64.zip").unlink()
    start = work / "start"
    subprocess.run([sys.executable, str(script), "build", "--version", OLD, "--files", str(old),
                    "--out-dir", str(start)], check=True)
    portable = work / "frtble"
    shutil.rmtree(portable, ignore_errors=True)
    with zipfile.ZipFile(start / f"frtble-{OLD}-windows-x64.zip") as archive:
        archive.extractall(work)
    shutil.rmtree(start)

    installer = packages / f"frtble-{NEW}-x64.exe"
    installer.write_bytes(b"not an installer")

    def entry(path: Path) -> dict:
        data = path.read_bytes()
        return {"name": path.name, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                "urls": [f"http://127.0.0.1:{PORT}/v{NEW}/{path.name}"]}

    payload = {
        "schema": 1, "sequence": 1, "generatedAt": "2027-01-01T00:00:00Z",
        "latest": {"windows": {
            "version": NEW, "tag": f"v{NEW}", "arch": "x64",
            "pageURL": f"https://github.com/deletexiumu/frt-mumble/releases/tag/v{NEW}",
            "files": [entry(installer)],
            "packages": {"full": entry(packages / f"frtble-{NEW}-x64-full.frtpkg"),
                         "deltas": [{"from": OLD, **entry(packages / f"frtble-{NEW}-x64-from-{OLD}.frtpkg")}]},
        }},
        "releases": [{"version": NEW, "platforms": ["windows"],
                      "notes": f"<!-- platforms: windows -->\n# frtble {NEW}\n\nUpdate test.\n"}],
    }
    raw = json.dumps(payload, separators=(",", ":")).encode("utf-8")
    key = Ed25519PrivateKey.from_private_bytes(SEED)
    signature = key.sign(PREFIX + raw)
    (feed / "update-manifest.json").write_text(json.dumps(
        {"format": 1, "payload": base64.b64encode(raw).decode(), "signature": base64.b64encode(signature).decode()}))
    public = key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw).hex()

    cfg = work / "cfg"
    cfg.mkdir(exist_ok=True)
    (cfg / "mumble_settings.json").write_text(json.dumps({
        "mumble_has_quit_normally": True, "ui": {"quit_behavior": "AlwaysQuit"},
        "misc": {"audio_wizard_has_been_shown": True}}), encoding="utf-8")
    # Without a certificate the client opens the certificate wizard; it imports this one instead.
    (cfg / "MumbleAutomaticCertificateBackup.p12").write_bytes(test_certificate())

    print(f"MUMBLE_UPDATE_FEED_URL=http://127.0.0.1:{PORT}/update-manifest.json")
    print(f"MUMBLE_UPDATE_TEST_PUBLIC_KEY={public}")
    print(f"MUMBLE_UPDATE_FAKE_VERSION={OLD}")
    print(f"arguments: -m -c {cfg / 'mumble_settings.json'} --default-certificate-dir {cfg} --hidden")
    for path in sorted(packages.iterdir()):
        print(path.name, path.stat().st_size)


if __name__ == "__main__":
    main()
