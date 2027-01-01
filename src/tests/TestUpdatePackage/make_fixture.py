#!/usr/bin/env python3
#
# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

"""Writes the fixtures of TestUpdatePackage next to this script: the files of two versions of a small fake
client in v1.0.0/ and v1.1.0/, and the packages of 1.1.0 that scripts/build_update_package.py makes from
them. Needs the Python package bsdiff4. Run it from anywhere after changing the script or the package format,
and commit the result.
"""

import random
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = HERE.parent.parent.parent / "scripts" / "build_update_package.py"


def program(seed: int, size: int) -> bytes:
    """Data that looks a little like a program: repeated pieces with small differences."""
    rng = random.Random(seed)
    pieces = [bytes(rng.randrange(256) for _ in range(512)) for _ in range(16)]
    data = bytearray()
    while len(data) < size:
        data += pieces[rng.randrange(len(pieces))]
    return bytes(data[:size])


def main() -> None:
    old = program(1, 200_000)
    new = bytearray(old)
    # A changed stretch, a few changed bytes (addresses) and a longer end.
    new[50_000:50_400] = program(2, 400)
    for i in range(60_000, 190_000, 9_973):
        new[i] = (new[i] + 7) % 256
    new += program(3, 30_000)
    versions = {
        "1.0.0": {"mumble.exe": old, "speexdsp.dll": program(4, 20_000), "removed.dll": program(5, 5_000),
                  "licenses/gpl.txt": b"GPL license text\n"},
        "1.1.0": {"mumble.exe": bytes(new), "speexdsp.dll": program(4, 20_000), "added.dll": program(6, 7_000),
                  "licenses/gpl.txt": b"GPL license text\n"},
    }
    for version, files in versions.items():
        directory = HERE / f"v{version}"
        shutil.rmtree(directory, ignore_errors=True)
        for path, data in files.items():
            (directory / path).parent.mkdir(parents=True, exist_ok=True)
            (directory / path).write_bytes(data)
    packages = HERE / "packages"
    shutil.rmtree(packages, ignore_errors=True)
    subprocess.run([sys.executable, str(SCRIPT), "build", "--version", "1.1.0", "--files", str(HERE / "v1.1.0"),
                    "--base", f"1.0.0={HERE / 'v1.0.0'}", "--out-dir", str(packages), "--jobs", "1"], check=True)
    (packages / "frtble-1.1.0-windows-x64.zip").unlink()


if __name__ == "__main__":
    main()
