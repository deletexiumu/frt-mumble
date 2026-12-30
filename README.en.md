<p align="center"><img src="themes/Default/mumble.png" width="160" alt="Alliance logo"></p>

<h1 align="center">frtble</h1>

<p align="center">The alliance's voice chat client for macOS and Windows, based on Mumble.</p>

<p align="center"><a href="README.md">中文</a> · English · <a href="README.ja.md">日本語</a> · <a href="README.ru.md">Русский</a> · <a href="README.es.md">Español</a> · <a href="README.fr.md">Français</a> · <a href="README.ko.md">한국어</a></p>

![Main window](screenshots/main-en.png)

frtble is a customized fork of [the original Mumble](https://github.com/mumble-voip/mumble), improved for the way the alliance runs its fleets. It connects to regular Mumble servers and talks to people who use the original client.

## Installation

Download the newest version from [Releases](https://github.com/deletexiumu/frt-mumble/releases/latest).

| System | File | Requirements |
| --- | --- | --- |
| macOS | `frtble-<version>.dmg` | Apple silicon, macOS 15 or newer |
| Windows | `frtble-<version>-x64.exe` | 64-bit Windows 10 or 11 |

- **macOS**: Open the disk image and drag frtble to Applications. The app is not notarized by Apple. If macOS blocks the first start, choose "Open Anyway" in System Settings > Privacy & Security.
- **Windows**: Run the installer. It has no commercial signature, so SmartScreen may ask: choose "More info > Run anyway". It is installed next to the original Mumble and does not replace it.

Favorite servers, certificates and settings of the original Mumble are used as they are. From then on, new versions are downloaded in the background and installed when you quit frtble.

## Differences from the original Mumble

### Channels and messages

- **See where you are**: A bar above the channel list always names your current channel and the ones you listen to. Both are also marked in the list.
- **Channels stay collapsed**: Only channels that concern you are expanded by default. What you expand or collapse is remembered per server.
- **Frequent channels in one click**: Mark channels as favorites, or pick from those you often enter or listen to.
- **Announcements stay visible**: The server's announcement is pinned above the log. Users coming and going elsewhere are hidden unless you switch to the full log.
- Search results tell channels with the same name apart.

### Voice and noise suppression

- RNNoise is the default. It runs about 4 times as fast as before, and its attenuation is limited so that it doesn't swallow voices.
- DeepFilterNet3 is available for noisy surroundings.

### Live translation

- Translates what others say while they speak, with the name of the speaker.
- Hold a button and speak to get text and speech in another language.
- Comes with a glossary of EVE terms. Works with Gemini, OpenAI, Grok, Qwen and self-hosted services, using your own API key. See [Live translation](docs/LiveTranslation.md).

### In-game overlay

- Works on macOS again, on top of games in windowed or borderless mode.
- Can be moved and resized while playing: rest the cursor on it, then drag the middle one of the buttons that appear next to it, or click + and −. Clicks anywhere else still go to the game. This does not work in exclusive fullscreen mode on Windows.
- The clock and the frame rate can be enabled separately, each with its own font and color. They are shown above the user list and move together with it.
- Shows the frame rate of games on macOS too, which needs the Screen Recording permission.

### Bugs fixed

The original has these bugs. They are fixed here.

| System | Bug |
| --- | --- |
| All | Possible crash when a user leaves while their voice is arriving |
| All | Possible crash on disconnecting, because the audio threads still used the deleted user |
| All | Collapsed channels expanded on their own when the list scrolled |
| All | The log stopped following new messages after its size changed |
| Windows | No sound after unplugging a headset and plugging it in again, until a restart |
| Windows | Changes to the overlay's exclusion lists had no effect |
| macOS | Crashes or lost sound after audio devices were plugged in, removed or switched, and no fallback to the default device when the selected one is missing |
| macOS | Push-to-talk and other shortcuts needed a restart after granting the Accessibility permission |
| macOS | Shortcuts were shown as key codes when the client started with a Chinese input method |
| macOS | The connect dialog opened on another screen when the main window was on a secondary one, which looked like a freeze |
| High-DPI displays | The preview in the overlay's settings was cut off and out of place |

### Performance

Measured in December 2026, both versions with the same settings on the same test server (200 channels, 100 users), on a Mac with an Apple M4 Pro and a Windows 11 PC with a Ryzen 9 9955HX3D.

| | Mac before | Mac after | Windows before | Windows after |
| --- | --- | --- | --- | --- |
| CPU while connected but not talking (of one core) | 22% | 1.2% | 4.9% | 0.2% |
| Memory | 69 MB | 73 MB | 45 MB | 51 MB |
| Startup | 1.6 s | 1.2 s | 1.0 s | 1.0 s |
| RNNoise, one frame (10 ms of audio) | 470 µs | 107 µs | 354 µs | 78 µs |

### Updates

- Checks for updates and installs them on its own. Updates are signed. This can be turned off in Settings > Network.

### Removed

- Only the macOS and Windows clients remain. For the server or Linux, use [the original Mumble](https://github.com/mumble-voip/mumble).
- Speex noise suppression. Old settings switch to RNNoise.

## Building

See the [build instructions](docs/dev/build-instructions/README.md) and [Updates and releases](docs/dev/updates.md).

## Origin and license

frtble is based on [Mumble](https://www.mumble.info/) 1.7. Thanks to [everyone who contributed to Mumble](https://github.com/mumble-voip/mumble/graphs/contributors).

It is released under the original's BSD license, with the copyright held by The Mumble Developers and the contributors, see [LICENSE](LICENSE). The alliance's logo is not covered by that license.
