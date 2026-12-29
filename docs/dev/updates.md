# Updates and releases

The client checks for, downloads and installs its own updates. Releases are built and published by
`.github/workflows/release.yml` when a version tag is pushed. The scheme is the one of
[EVE-O Preview](https://github.com/deletexiumu/eve-o-preview) (`docs/update-manifest.md` there).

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
   git tag v1.0.<n> && git push origin v1.0.<n>
   ```

   `1.0` comes from `VERSION "1.0.${BUILD_NUMBER}"` in `CMakeLists.txt`; `<n>` becomes the build number,
   i.e. the patch component of the client's version. It must grow with every release, because Windows
   installers and the updater compare versions. `MUMBLE_COMPATIBLE_VERSION_*` next to it is the Mumble
   release whose protocol and plugin API the client implements. Servers and plugins are told that version,
   so it only changes when changes of the original Mumble are merged.
3. The workflow checks tag and notes, builds both clients on the own machines (`build.yml`, see
   `self-hosted-runners.md`), signs the macOS app, and publishes the GitHub release with
   `Mumble-<version>.dmg`, `mumble_client-<version>-x64.exe` and `.msi`, `SHA256SUMS.txt`,
   `SHA256SUMS.txt.sig` and `update-manifest.json`. The release is marked latest.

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
              "files": [{"name": "Mumble-1.0.1.dmg", "size": 123, "sha256": "…", "urls": ["…"]},
                        {"name": "SHA256SUMS.txt", …}, {"name": "SHA256SUMS.txt.sig", …}]},
    "windows": {"…": "the same with mumble_client-1.0.1-x64.exe, arch x64"}
  },
  "releases": [{"version": "1.0.1", "platforms": ["macos", "windows"], "notes": "<the Markdown notes>"}]
}
```

- `latest.<platform>` is the newest release whose notes mark the platform. It is computed again from
  the notes in the repository for every release, so a release that only changes one platform leaves the
  other one pointing to the older files.
- `urls` lists the CDN first (when configured) and GitHub last.
- `sequence` is the Unix time of generation. The client remembers the largest one it accepted and
  rejects older manifests, so an old manifest cannot be replayed.
- `releases` holds the notes of up to 20 releases, newest first, within a budget of 512 KiB.
- `scripts/build_update_manifest.py` writes and opens manifests; `src/tests/TestUpdateManifest` checks
  the client against fixtures that `make_fixture.py` there generates with that script and a test key.

## What the client does

Source: `src/mumble/updates/`.

- **Checking.** 10 s after the start if the last check is at least an hour old, then once a day (the
  timer wakes up hourly), and from "Help > Check for Updates". The setting "Check for application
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
- **Downloading.** The installer's URLs in order, https only (test feeds: same origin), not more than the
  announced size, SHA-256 equal to the manifest's. With "Download application updates automatically"
  (`update.auto_install_updates`, default on) this happens in the background; the update is then
  installed when Mumble quits, or right away with "Help > Restart to Update to <version>". There is no
  install on idle because a restart drops the voice connection. Without the setting the dialog asks.
- **macOS.** The running app must be signed with a certificate (not ad hoc), writable and on APFS. The
  disk image is mounted read-only, `Mumble.app` copied to a staging directory on the same volume, checked
  (valid signature that satisfies the running app's designated requirement, same bundle identifier,
  `CFBundleVersion` equal to the offered version), and swapped with the installed app in one
  `renamex_np(RENAME_SWAP)`. If the installed copy then fails the signature check, the old app is swapped
  back. The replaced app is removed at the next start. After "Restart to Update" a shell waits for the
  old process to exit and opens the app again.
- **Windows.** Only installations made with the installer (an MSI with the client's upgrade code, running
  from Program Files) update themselves. A PowerShell script waits for Mumble to exit, runs
  `mumble_client-<version>-x64.exe /passive /norestart` (it asks for elevation) and, after "Restart to
  Update", starts Mumble again when the installer succeeded. Its log is `install.log` in the update cache.
- Builds that cannot update themselves show the release page instead.
- A version whose installation failed is not installed automatically again.
- State (`sequence`, last check, skipped and failed version, the downloaded installer) is kept in
  `update_state.json` in Mumble's data directory; downloads in the cache directory's `Updates` folder.

### Testing

`MUMBLE_UPDATE_FEED_URL` replaces the sources with one manifest URL (http allowed, files must come from
the same origin); its signature is checked with `MUMBLE_UPDATE_TEST_PUBLIC_KEY` (64 hex digits), and the
sequence is neither checked nor stored. `MUMBLE_UPDATE_FAKE_VERSION=0.9.0` makes a build claim an older
version, to run the whole update on a real installation.
