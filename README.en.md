<p align="center"><img src="themes/Default/mumble.png" width="160" alt="Alliance logo"></p>

<h1 align="center">FRT Mumble</h1>

<p align="center">The alliance's Mumble voice chat client for macOS and Windows.</p>

<p align="center"><a href="README.md">中文</a> · English</p>

![Main window](screenshots/main-en.png)

FRT Mumble is a customized fork of [the original Mumble](https://github.com/mumble-voip/mumble), improved for the way the alliance runs its fleets. It connects to regular Mumble servers and talks to people who use the original client.

## Installation

Download the newest version from [Releases](https://github.com/deletexiumu/frt-mumble/releases/latest).

| System | File | Requirements |
| --- | --- | --- |
| macOS | `Mumble-<version>.dmg` | Apple silicon, macOS 15 or newer |
| Windows | `mumble_client-<version>-x64.exe` | 64-bit Windows 10 or 11 |

- **macOS**: Open the disk image and drag Mumble to Applications. The app is not notarized by Apple. If macOS blocks the first start, choose "Open Anyway" in System Settings > Privacy & Security.
- **Windows**: Run the installer. It has no commercial signature, so SmartScreen may ask: choose "More info > Run anyway". It is installed next to the original Mumble and does not replace it.

Favorite servers, certificates and settings of the original Mumble are used as they are. From then on, new versions are downloaded in the background and installed when you quit Mumble.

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
- Fixes a possible crash when users leave, and lost sound after plugging in headsets or switching audio devices.

### Live translation

- Translates what others say while they speak, with the name of the speaker.
- Hold a button and speak to get text and speech in another language.
- Comes with a glossary of EVE terms. Works with Gemini, OpenAI, Grok, Qwen and self-hosted services, using your own API key. See [Live translation](docs/LiveTranslation.md).

### In-game overlay

- Works on macOS again, on top of games in windowed or borderless mode.
- Exclusion lists take effect on Windows.

### Performance

Measured on an Apple M4 Pro in December 2026:

| | Before | After |
| --- | --- | --- |
| CPU while connected but not talking (of one core) | 24% | 1.4% |
| Memory | 135 MB | 105 MB |
| Startup | 610–700 ms | 380–410 ms |
| RNNoise, one frame (10 ms of audio) | 470 µs | 107 µs |

### Updates

- Checks for updates and installs them on its own. Updates are signed. This can be turned off in Settings > Network.

### Removed

- Only the macOS and Windows clients remain. For the server or Linux, use [the original Mumble](https://github.com/mumble-voip/mumble).
- Speex noise suppression. Old settings switch to RNNoise.

## Building

See the [build instructions](docs/dev/build-instructions/README.md) and [Updates and releases](docs/dev/updates.md).

## Origin and license

FRT Mumble is based on [Mumble](https://www.mumble.info/) 1.7. Thanks to [everyone who contributed to Mumble](https://github.com/mumble-voip/mumble/graphs/contributors).

It is released under the original's BSD license, with the copyright held by The Mumble Developers and the contributors, see [LICENSE](LICENSE). The alliance's logo is not covered by that license.
