# Debug log and log packages

The debug log is off by default. Users turn it on in Help > Record Debug Log; the setting `misc.debug_log` keeps it on
across restarts. The code is in `src/mumble/DebugLog.cpp`.

## Files

| | macOS | Windows |
| --- | --- | --- |
| Debug log | `~/Library/Logs/frtble/debug.log` | `debug-logs\debug.log` in the settings folder (`%APPDATA%\Mumble\Mumble`) |
| Regular log (always written) | `~/Library/Logs/Mumble.log` | `Console.txt` in the settings folder |

The debug log rotates at 10 MB and keeps 5 old files (`debug.1.log` is the newest of them). Every line is flushed at
once, so the lines before a crash are on disk.

## Lines

Each line has the time, the thread id, the level and a category in brackets:

| Category | Content |
| --- | --- |
| `debug` | start (version, system, Qt, screens, paths, the settings without secrets) and stop |
| `log` | every line of the regular log (`qDebug`, `qWarning`, …) |
| `state` | every 30 s: server, UDP and TCP ping, packets from and to the server (good/late/lost/resync), users, own channel and flags, transmit mode (0 continuous, 1 voice activity, 2 push-to-talk), input peaks, speech probability, bitrate, memory, CPU time and CPU use since the last line |
| `users` | when it changes: the listened channels and the users one can hear, with mute, ignore, volume and echo/harsh flags |
| `settings` | changed settings, as JSON patch operations with the old value |
| `proto` | control messages from (`<-`) and to (`->`) the server, except pings and voice |
| `net` | connection state changes (the values of `ServerHandlerState`), connect and disconnect with the reason |
| `talk` | talk state changes of every user (0 passive, 1 talking, 2 whispering, 3 shouting, 4 muted talking) |
| `shortcut` | global shortcuts pressed and released (only bound shortcuts, never other keys) |
| `overlay` | games that connect to the overlay and, on macOS, the game window that the overlay follows |
| `audio` | the input and output devices when the log starts |
| `app` | application state, added and removed screens, timers that fired late (the computer was probably asleep) |

## What is never written

`DebugLog::describe()` replaces the fields `password`, `tokens`, `key`, `client_nonce`, `server_nonce`, `texture`,
`comment`, `description`, `message`, `plugin_context`, `plugin_identity`, `data`, `certificates` and `address` of any
message by their size, and cuts other texts to 200 bytes. `DebugLog::redactSettings()` hides every setting whose name
contains `password`, `certificate`, `secret`, `token`, `api_key` or `apikey`. New code that writes to the debug log
must not write secrets or the texts of chat messages either.

## Log packages

Help > Report a Problem (`ReportProblemDialog`) calls `LogPackage::create()`, which writes a zip file
(`ZipWriter`, deflate from `qCompress`) with:

- `README.txt` with the user's description
- `system-info.txt`: version, system, screens, audio devices
- `settings.json` without secrets
- `debug-log/` and `log/`
- macOS: `crash-reports/` with up to 10 crash reports of the last 30 days from `~/Library/Logs/DiagnosticReports`
- Windows: `crash-events.txt` with the application errors and hangs of this program from the Windows event log. Crash
  dumps are not included because they contain the process memory.

Every text file is scrubbed: API keys in URLs, bearer tokens, keys that look like OpenAI, Google or xAI keys and the
passwords of the saved servers are replaced. With "Hide server addresses and IP addresses" (on by default) the host
names of the saved and the current server and all IPv4 addresses are replaced as well.

"Pack and Report on GitHub" saves the package on the desktop, shows it in the file manager and opens
`https://github.com/<update-repository>/issues/new` with the fields of `.github/ISSUE_TEMPLATE/bug_report.yml`
filled in. GitHub can't take files through the address, so the user drags the package into the form.
