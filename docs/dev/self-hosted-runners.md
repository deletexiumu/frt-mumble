# Self-hosted CI runners

The `Build` workflow runs on the maintainer's own machines for commits pushed to this
repository, and on GitHub's machines for pull requests from forks.

| Runner | Machine | Labels |
| --- | --- | --- |
| `cookie-mac` | Apple Silicon Mac | `self-hosted, macOS, ARM64, frt-mumble` |
| `qiao-windows` | Windows 11, Ryzen 9 9955HX3D, 62 GB | `self-hosted, Windows, X64, frt-mumble` |

## Safety

The repository is public. Code from strangers must not run on these machines:

- `runs-on` in `build.yml` sends pull requests whose head is in a fork to GitHub's machines.
- Workflows of every outside contributor need a maintainer's approval before they run
  (Settings → Actions → General → "Require approval for all external contributors").
  A fork could otherwise change `runs-on` in its own copy of the workflow.

Only approve a fork's run after reading its changes to `.github/`.

## Switching back to GitHub's machines

Set the repository variable `CI_USE_HOSTED_RUNNERS` to `true` (Settings → Secrets and
variables → Actions → Variables). Delete it to use the own machines again. Jobs for an
offline machine otherwise wait in the queue until it is back.

Releases (`release.yml`) ignore the variable and always build on the own machines: the macOS
app is signed with the certificate in the Mac's login keychain (see `docs/dev/updates.md`).

## What the machines keep between runs

`actions/checkout` cleans the workspace on every run. To avoid downloading and rebuilding
everything each time, the workflow keeps these in the runner's tool cache
(`$RUNNER_TOOL_CACHE`, `_work/_tool` in the runner directory):

- the prebuilt dependencies (`mumble_env.<triplet>.<commit>`)
- the compiler cache (`ccache`, at most 5 GB)
- CMake's FetchContent downloads (`fetchcontent`, e.g. the RNNoise model)
- the ASIO and G15 SDK archives (`downloads`)
- cargo's target directory for DeepFilterNet3 (`cargo-target`): a clean build of the crate
  took 2-4 minutes
- on Windows, the VC redist installer that goes into the installer (`vc_redist`, one copy per address and
  compiler version): downloading it on every build stalled for up to 15 minutes. A copy is used
  for a week and then downloaded again; if that download fails, the old copy is used with a warning

GitHub's cache actions are skipped on these machines.

The runner itself downloads the job's actions before the first step, every time: on the Windows
machine that took 4-5 minutes. Both runners have `ACTIONS_RUNNER_ACTION_ARCHIVE_CACHE` in the
`.env` file of the runner directory (`~/actions-runner/action-cache` on macOS,
`D:\gh\action-cache` on Windows; the runner reads `.env` when it starts), and the last step of
the build job (`cache_actions.sh`) stores the job's actions there as
`<owner>_<repo>/<commit>.zip` (Windows) or `.tar.gz` (macOS). The runner looks them up by commit,
so the build job pins its actions to commits. After updating an action, the first job downloads
it once more.

These machines have many cores, so Ninja would start a link for every test program at once
when the compiler cache is warm. The workflow allows at most 6 links at the same time, because
more ran the Windows machine out of memory.

## macOS

- Runner directory: `~/actions-runner/frt-mumble`, started at login by a LaunchAgent
  (`./svc.sh status|stop|start|uninstall`).
- Releases sign the app with the certificate whose SHA-1 is in the repository variable
  `MAC_SIGNING_IDENTITY` ("Mumble Local Build" in the login keychain). `codesign` must be
  allowed to use its private key without asking, and the runner has to run in the login session:
  the LaunchAgent that `./svc.sh install` writes contains `SessionCreate`, which gives the runner its
  own security session without the login keychain, and `codesign` then fails with
  `errSecInternalComponent`. Delete that key from
  `~/Library/LaunchAgents/actions.runner.deletexiumu-frt-mumble.cookie-mac.plist` after every
  `./svc.sh install`, then `./svc.sh stop && ./svc.sh start`.
- Uses the Command Line Tools and Homebrew. The workflow installs missing formulae
  (`bash coreutils aria2 gnu-tar xz ccache`) without updating Homebrew.

## Windows

- Runner directory: `D:\gh\frt-mumble`, started at login by the scheduled task
  "GitHub Actions runner (frt-mumble)" through `start-runner.ps1`, which sets `PATH` and
  the WiX variables. Output goes to `runner-console.log`.
- Visual Studio 2026 Professional with the C++ and ATL components.
- Tools in `D:\gh\tools`: Python 3.13, ccache, aria2, WiX 3.14 binaries. 7-Zip and Git
  (portable, in the user profile) are installed system-wide or per user.
- `C:\WixSharp` and `C:\vcvars-bash` are created by the first run and kept.
- Downloads from GitHub are slow without a proxy. When Clash Verge listens on
  `127.0.0.1:7897`, `start-runner.ps1` routes the jobs' HTTP(S) traffic through it.

## Registering a runner again

```bash
gh api -X POST repos/deletexiumu/frt-mumble/actions/runners/registration-token --jq .token
```

Then run `config.sh` (macOS) or `config.cmd` (Windows) in the runner directory with
`--url https://github.com/deletexiumu/frt-mumble --token <token> --labels frt-mumble --replace`.
