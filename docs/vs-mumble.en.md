# How frtble differs from the original Mumble

[中文](vs-mumble.md) · English

This list contains every improvement of frtble over [the original Mumble](https://github.com/mumble-voip/mumble) 1.7, and the bugs of the original that are fixed. Each entry names the version that introduced it. The notes of each version are on [Releases](https://github.com/deletexiumu/frt-mumble/releases).

## Improvements

### Channels and messages

| Improvement | Version |
| --- | --- |
| A bar above the channel list always names your current channel and the ones you listen to. Both are also marked in the list | 1.0.0 |
| Only your current and listened channels are expanded by default, and collapse again once you leave. What you expand or collapse yourself is remembered per server | 1.0.0 |
| Channels can be marked as favorites, and a menu lists those you often enter or listen to | 1.0.0 |
| A star button in the toolbar opens your favorite and frequently used channels | 1.1.0 |
| The server's announcement is pinned above the log, so new messages don't push it away | 1.0.0 |
| Users connecting, disconnecting and moving elsewhere are hidden unless you switch to the full log | 1.0.0 |
| Users entering or leaving a channel you listen to are logged. The original doesn't log them at all | 1.0.0 |
| Search results tell channels with the same name apart | 1.0.0 |
| The channels you listened to, with their volume, come back after quitting, restarting or reconnecting | 1.0.5 |

### Voice and noise suppression

| Improvement | Version |
| --- | --- |
| RNNoise is the default and runs about 4 times as fast (quantized weights, SIMD code chosen for the CPU on x86) | 1.0.0 |
| RNNoise's attenuation can be limited, by default to 30 dB, so that it doesn't swallow quiet speech and the background between words | 1.0.0 |
| DeepFilterNet3 is available for noisy surroundings. The settings explain what each option suits | 1.0.0 |
| Users whose audio contains an echo (someone else's voice or your own coming back through them) or harsh audio (sudden loud bursts, clipping) are marked. Hovering over their name tells why, and the log says so once. Can be turned off in Settings > Audio Output | 1.2.0 |
| The marked users are listed below the channel tree, so there is no need to search for them in a channel with hundreds of people: click to find them in the tree, or mute and unmute them right there | 1.4.0 |
| Right-click a user to mute them for 30 minutes to 24 hours, or for a duration of your choice. The mute ends by itself and lasts across reconnects and restarts | 1.2.0 |
| Protection from sudden loud sounds: when someone gets much louder than they usually speak (a knock on the microphone, shouting, clipping, feedback), the sound is pressed down at once, without added delay, and nothing gets louder than an adjustable limit (−6 dB by default). Can be turned off in Settings > Audio Output | 1.4.0 |

### Live translation

| Improvement | Version |
| --- | --- |
| Translates what others say while they speak, with the name of the speaker | 1.0.0 |
| Hold a button and speak to get text and speech in another language | 1.0.0 |
| Comes with a glossary of EVE terms. Works with Gemini, OpenAI, Grok, Qwen and self-hosted services, and offers the models that the service supports | 1.0.0 |
| Speaker names are shown in full and aligned with the captions | 1.0.2 |

See [Live translation](LiveTranslation.md) for how to use it.

### In-game overlay

| Improvement | Version |
| --- | --- |
| Works on macOS again, on top of games in windowed or borderless mode | 1.0.0 |
| Can be moved while playing: rest the cursor on it and drag the button that appears. Clicks anywhere else still go to the game | 1.0.3 |
| The clock and the frame rate can be enabled separately, each with its own font and color, and are shown as one block with the user list (frame rate above the clock) | 1.0.3 |
| Shows the frame rate of games on macOS too (needs the Screen Recording permission) | 1.0.3 |
| Can be resized while playing with the + and − buttons | 1.0.5 |
| The frame rate and the clock are as large as the names by default and scale with the overlay | 1.0.5 |
| When listening to several channels, users are grouped below the names of their channels, in the colors of the channel tree: blue for your own channel, orange for those you listen to | 1.3.0 |
| Takes up less width: names like "ALLIANCE-CORP-Name" are shown without the alliance, and the mute icon takes the place of the avatar | 1.3.0 |

### Shortcuts (macOS)

| Improvement | Version |
| --- | --- |
| Checks the Accessibility permission at startup, explains why push-to-talk doesn't work without it and helps to grant it | 1.0.0 |
| Points out that shortcuts can be key combinations | 1.0.0 |

### Performance

| Improvement | Version |
| --- | --- |
| Echo cancellation and noise suppression are skipped while you are muted, deafened or not pressing push-to-talk. Connected but not talking, the CPU use drops from 22% to 1.2% on a Mac and from 4.9% to 0.2% on Windows | 1.0.0 |
| Less work at startup: the system's certificates load in the background, PortAudio starts only when used, the LCD logo is drawn only if there is an LCD, and the macOS themes no longer name fonts that aren't installed. Startup on a Mac takes 1.2 s instead of 1.6 s | 1.0.0 |

The full measurements are in the [README](../README.en.md#performance).

### Installation and updates

| Improvement | Version |
| --- | --- |
| Checks for updates, downloads them in the background and installs them when you quit. Updates are signed. This can be turned off in Settings > Network | 1.0.0 |
| On Windows it is installed next to the original Mumble and doesn't replace it. Favorite servers, certificates and settings are shared | 1.0.0 |
| A "Check for Updates" button at the right end of the toolbar | 1.0.4 |

## Bugs of the original that are fixed

| System | Bug | Version |
| --- | --- | --- |
| All | Possible crash when a user leaves while their voice is arriving | 1.0.0 |
| All | Possible crash on disconnecting, because the audio threads still used the deleted user | 1.0.0 |
| All | Collapsed channels expanded on their own when the list scrolled | 1.0.0 |
| All | The log stopped following new messages after its size changed | 1.0.0 |
| All | Listened channels were lost after quitting or reconnecting (servers keep them only for registered users) and had to be added again one by one | 1.0.5 |
| All | Users talking while muted disappeared from the in-game overlay | 1.0.5 |
| All | The in-game overlay cut off the end of long names, and the mute icon covered what was left of it | 1.2.0 |
| All | Packets longer than 60 ms were sent if the settings file asked for them, and official Mumble 1.5 clients play them as silence | 1.4.0 |
| Windows | No sound after unplugging a headset and plugging it in again, until a restart | 1.0.0 |
| Windows | Changes to the overlay's exclusion lists had no effect (they were saved to the settings file but read from the registry) | 1.0.0 |
| macOS | Crashes or lost sound after audio devices were plugged in, removed or switched, and no fallback to the default device when the selected one is missing | 1.0.0 |
| macOS | Push-to-talk and other shortcuts needed a restart after granting the Accessibility permission | 1.0.0 |
| macOS | Shortcuts were shown as key codes when the client started with a Chinese input method | 1.0.0 |
| macOS | The connect dialog opened on another screen when the main window was on a secondary one, which looked like a freeze | 1.0.0 |
| High-DPI displays | The preview in the overlay's settings was cut off and out of place | 1.0.0 |

## Removed

| What | Version |
| --- | --- |
| Only the macOS and Windows clients remain. For the server or Linux, use the original Mumble | 1.0.0 |
| Speex noise suppression. Old settings switch to RNNoise | 1.0.0 |
