# Updates and releases

The client checks for, downloads and installs its own updates. Releases are built and published by
`.github/workflows/release.yml` when a version tag is pushed. The scheme is the one of
[EVE-O Preview](https://github.com/deletexiumu/eve-o-preview) (`docs/update-manifest.md` there).

## Version numbers

The client's version is `<major>.<minor>.<patch>`, counted from 1.0.0:

- A release with at least one new feature or other user-visible improvement raises `minor` and starts
  `patch` again at 0 (1.0.5 → 1.1.0).
- A release with only bug fixes raises `patch` (1.1.0 → 1.1.1).
- `major` is only raised for a fundamental change, when the user decides so (1.4.2 → 2.0.0).

`major.minor` are written in `CMakeLists.txt` (`VERSION "1.1.${BUILD_NUMBER}"`). The first pull request
after a release that adds a feature raises `minor` there, so that it already builds the version it will be
released in. `patch` is not written anywhere: it comes from the tag as `BUILD_NUMBER`. Released versions
are never renumbered.

## Publishing a release

1. Write `docs/release-notes/v<version>.md`. Its first line names the platforms the release changes:

   ```markdown
   <!-- platforms: macos windows -->
   ```

   Only those platforms are offered the update. Sections whose heading is exactly `macOS` or `Windows`
   are only shown on that platform, so changes for one platform go into such a section. A release that
   only changes Windows marks `windows` and must not have a `macOS` section.
2. Commit the notes to `master`, then tag that commit and push the tag:

   ```
   git tag v<major>.<minor>.<patch> && git push origin v<major>.<minor>.<patch>
   ```

   `<major>.<minor>` must be the one in `CMakeLists.txt` (see [Version numbers](#version-numbers));
   `<patch>` becomes `BUILD_NUMBER`. Every release must have a higher version than the one before,
   because Windows installers and the updater compare versions. `MUMBLE_COMPATIBLE_VERSION_*` next to it is the Mumble
   release whose protocol the client implements. Servers are told that version,
   so it only changes when changes of the original Mumble are merged.
3. The workflow checks tag and notes, builds both clients on the own machines (`build.yml`, see
   `self-hosted-runners.md`), signs the macOS app, makes the portable Windows client and its update
   packages and the macOS update packages (see [Update packages](#update-packages)), and publishes the GitHub release with
   `frtble-<version>.dmg`, `frtble-<version>-windows-x64.zip`, `frtble-<version>-x64-full.frtpkg`,
   `frtble-<version>-x64-from-<older version>.frtpkg`, `frtble-<version>-x64.exe` and `.msi`,
   `SHA256SUMS.txt`, `SHA256SUMS.txt.sig` and `update-manifest.json`. The release is marked latest. The
   installer is only kept for clients up to 1.6, which update by running it.

Running the workflow by hand is a rehearsal: same build, but a draft pre-release
`v<version>-rehearsal.<run>` that no client sees. Delete it afterwards.

### Keys and settings

| What | Where |
| --- | --- |
| ed25519 signing key (32-byte seed, hex) | secret `UPDATE_SIGNING_KEY`; the maintainer keeps the PEM file outside the repository |
| its public key, built into the client | `installer/update-public-key.txt` |
| certificate the macOS app is signed with (SHA-1) | variable `MAC_SIGNING_IDENTITY`, certificate in the Mac runner's login keychain |
| optional CDN (Cloudflare R2) | variables `R2_BUCKET`, `R2_PUBLIC_BASE_URL`; secrets `R2_ACCOUNT_ID`, `R2_ACCESS_KEY_ID`, `R2_SECRET_ACCESS_KEY` |

Changing the signing key or the certificate needs a release signed with the old ones that already
contains the new public key; clients reject anything else. The macOS updater only installs an app that
satisfies the designated requirement of the running one, i.e. that is signed with the same certificate.

CMake settings: `update-repository` (default `deletexiumu/frt-mumble`) is the repository whose releases
the client reads; `update-cdn-url` is the CDN base URL tried before GitHub. `build.yml` sets it from
`vars.R2_PUBLIC_BASE_URL`.

## The update manifest

`update-manifest.json` is an envelope:

```json
{"format": 1, "payload": "<base64 of the payload>", "signature": "<base64 of the ed25519 signature>"}
```

The signed message is `frt-mumble-update-manifest-v1\n` followed by the raw payload bytes. The prefix
keeps it apart from `SHA256SUMS.txt.sig`, which the same key signs. The payload:

```json
{
  "schema": 1,
  "sequence": 1798500000,
  "generatedAt": "2026-12-29T03:00:00Z",
  "latest": {
    "macos": {"version": "1.0.1", "tag": "v1.0.1", "arch": "arm64",
              "pageURL": "https://github.com/deletexiumu/frt-mumble/releases/tag/v1.0.1",
              "files": [{"name": "frtble-1.0.1.dmg", "size": 123, "sha256": "…", "urls": ["…"]},
                        {"name": "SHA256SUMS.txt", …}, {"name": "SHA256SUMS.txt.sig", …}],
              "packages": {"full": {"name": "frtble-1.0.1-macos-arm64-full.frtpkg", …},
                           "deltas": [{"from": "1.0.0", "name": "frtble-1.0.1-macos-arm64-from-1.0.0.frtpkg", …}]}},
    "windows": {"…": "the same with frtble-1.0.1-x64.exe, arch x64, and:",
                "packages": {"full": {"name": "frtble-1.0.1-x64-full.frtpkg", "size": 1, "sha256": "…", "urls": ["…"]},
                             "deltas": [{"from": "1.0.0", "name": "frtble-1.0.1-x64-from-1.0.0.frtpkg", …}]}}
  },
  "releases": [{"version": "1.0.1", "platforms": ["macos", "windows"], "notes": "<the Markdown notes>"}]
}
```

- `latest.<platform>` is the newest release whose notes mark the platform. It is computed again from
  the notes in the repository for every release, so a release that only changes one platform leaves the
  other one pointing to the older files.
- `urls` lists the CDN first (when configured) and GitHub last.
- `packages` only exists for Windows releases from 1.7.0 on and macOS releases from 1.10.0 on (or not, if
  the publish job could not make them). Older clients ignore it and still use the installer or disk image,
  the first of `files`.
- `sequence` is the Unix time of generation. The client remembers the largest one it accepted and
  rejects older manifests, so an old manifest cannot be replayed.
- `releases` holds the notes of up to 20 releases, newest first, within a budget of 512 KiB.
- `scripts/build_update_manifest.py` writes and opens manifests; `src/tests/TestUpdateManifest` checks
  the client against fixtures that `make_fixture.py` there generates with that script and a test key.

## Update packages

`scripts/build_update_package.py` makes them in the publish job.

Windows, from the files that the release's MSI installs (`msiextract`):

- `frtble-<version>-windows-x64.zip`: a folder `frtble` with these files and `portable.json`, which lists
  them. A folder with `portable.json` is a portable installation and updates itself.
- `frtble-<version>-x64-full.frtpkg`: every file, compressed.
- `frtble-<version>-x64-from-<older>.frtpkg`, for each of the last five Windows releases: binary patches
  (bsdiff) against that release's files, taken from its zip or, before 1.7.0, its MSI. Nearly every file
  changes with every build, but a patch of the 100 MB `mumble.exe` is about 2 MB. Files that did not change
  are only listed.

macOS, from the app in the release's disk image, which 7-Zip (21 or newer) reads on Linux; the files that
the app's `_CodeSignature/CodeResources` seals are checked against it:

- `frtble-<version>-macos-arm64-full.frtpkg`: every file of the app bundle, compressed (about as large as
  the disk image).
- `frtble-<version>-macos-arm64-from-<older>.frtpkg`, for each of the last five macOS releases, against the
  app in that release's disk image. The app is one 107 MB executable, an icon, `Info.plist` and the seal;
  from 1.8.0 to 1.9.0 the package is 2 MB instead of 50 MB.

The macOS packages are optional: if the app has a symbolic link (the format cannot hold one) or the disk
image cannot be read, the release has none, with a warning, and Macs download the disk image.

Every package is applied again and compared with the files before it is published. The format:
`FRTPKG01`, a little-endian uint32 header length, the JSON header
`{"format": 1, "version": "…", "base": "<older version or empty>", "files": [{"path", "size", "sha256",
"data": "full" | "patch" | "same", "blocks", "baseSha256" (patches)}]}` (macOS: `"format": 2`, files may
have `"executable": true`, which makes their mode 0755 instead of 0644, and `"dirs"` lists every directory
of the bundle, so that empty ones are created too), then the blocks of every full file
or patch in header order: a little-endian uint32 length and the block as `qCompress()` writes it (at most
32 MiB). A patch's blocks hold records `x, y, z` (little-endian int64) followed by x bytes that are added
to the old file and y new bytes; then z old bytes are skipped. The client code is
`src/mumble/updates/UpdatePackage.cpp`, tested by `src/tests/TestUpdatePackage` (fixtures from its
`make_fixture.py`).

## What the client does

Source: `src/mumble/updates/`.

- **Checking.** 10 s after the start if the last check is at least an hour old, then once a day (the
  timer wakes up hourly), and from "Help > Check for Updates" and its toolbar button. The setting "Check for application
  updates automatically" (`update.check_for_updates`) turns the automatic checks off. Manifest sources:
  `<update-cdn-url>/update-manifest.json`, then
  `https://github.com/<update-repository>/releases/latest/download/update-manifest.json`. Each request has
  a 15 s timeout, at most 1 MiB, and follows redirects only to https. A source fails on any error, a bad
  signature, an unknown format or an old sequence; then the next one is tried. A failed automatic check
  stays silent.
- **Offering.** Only `latest.<platform>` with the client's CPU architecture, newer than the running
  version and not skipped ("Skip This Version"; a manual check still shows a skipped version). The
  dialog shows the notes of every release since the running one that changed this platform, without the
  other platform's sections.
- **Downloading.** The delta package from the running version if the release has one, otherwise the full
  package (macOS: the disk image if the release has no packages); the full package also when a delta did not
  fit the installed files (found at quit, the next launch checks at once, whatever the check interval). The file's URLs in order, https only (test feeds: same origin), not more than the
  announced size, SHA-256 equal to the manifest's. With "Download application updates automatically"
  (`update.auto_install_updates`, default on) this happens in the background; the update is then
  installed when Mumble quits, or right away with "Help > Restart to Update to <version>". There is no
  install on idle because a restart drops the voice connection. Without the setting the dialog asks.
- **macOS.** The running app must be signed with a certificate (not ad hoc), writable and on APFS. A
  package is unpacked into a new app in a staging directory on the same volume (patches apply to the
  installed app's files, unchanged files are copied from it, each result is checked against the SHA-256 in
  the package); a disk image is mounted read-only and its app copied there. The new app is then checked
  (valid signature that satisfies the running app's designated requirement, same bundle identifier,
  `CFBundleVersion` equal to the offered version), and swapped with the installed app in one
  `renamex_np(RENAME_SWAP)`. If the installed copy then fails the signature check, the old app is swapped
  back. The replaced app is removed at the next start. After "Restart to Update" a shell waits for the
  old process to exit and opens the app again.
- **Windows.** A portable installation (a writable folder with `portable.json`) updates in place: the
  package is unpacked into `.frtble-update\new-<time>` inside it (patches apply to the installed files,
  each result is checked against the SHA-256 in the package), then the changed files are moved in. Windows
  lets programs and libraries that are in use be renamed, so the old ones are moved to
  `.frtble-update\old-<time>` first, together with files that the new version no longer has
  (`portable.json` lists what was installed). A failed move puts everything back. The next start removes
  `.frtble-update`; a file that a game still has open (the overlay) is removed at a later start.
  After "Restart to Update" a PowerShell script waits for Mumble to exit and starts it again.

  A copy that the old MSI installed (running from Program Files) is moved on its next update: the package
  creates a portable installation in `%LOCALAPPDATA%\Programs\frtble` from the installed files, shortcuts
  in the start menu and on the desktop and the `mumble:` link handler are created for the current user,
  and after Mumble has exited, `msiexec /x <product code> /passive` uninstalls the MSI (it asks for
  elevation once). The settings stay where they are.
- Builds that cannot update themselves show the release page instead.
- A version whose installation failed is not installed automatically again.
- State (`sequence`, last check, skipped and failed version, the downloaded installer) is kept in
  `update_state.json` in Mumble's data directory; downloads in the cache directory's `Updates` folder.

### Testing

`MUMBLE_UPDATE_FEED_URL` replaces the sources with one manifest URL (http allowed, files must come from
the same origin); its signature is checked with `MUMBLE_UPDATE_TEST_PUBLIC_KEY` (64 hex digits), and the
sequence is neither checked nor stored. `MUMBLE_UPDATE_FAKE_VERSION=0.9.0` makes a build claim an older
version, to run the whole update on a real installation.

On Windows, `scripts/make_update_test_feed.py` makes such a feed from a build: a portable copy that poses as
1.6.9, version 1.7.90 with a changed `mumble.exe`, an added and a removed file, its update packages, the
signed manifest and test settings. It prints the environment variables for the client and how to serve
the feed.
