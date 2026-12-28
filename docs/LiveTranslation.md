# Live translation

Mumble can translate what other users say while they are speaking. *Self → Live Translation…* opens a web page that shows
the captions and contains all settings. The page is served by Mumble itself and is only accessible from the same computer.

While you are deafened, the server doesn't send any audio, so that there is nothing to translate.

In order to find out how to say something in another language, select the language at the bottom of the page and hold
the button while speaking. This is translated for you only: Nothing is transmitted to the server meanwhile, regardless
of the transmission mode. The translation can be copied and played.
If something was misunderstood, the original text can be corrected and translated once more, or the translation can be
edited. An edited translation is played with a voice of the browser.

What you say is translated by a conversation model once you have finished, even if a dedicated translation model is
selected for the others. The latter translate while listening, which is faster but less accurate.

**The audio is sent to the service that you select.** Make sure that the people you are talking to agree with that. If
the audio must not leave your network, use a self-hosted model.

The translation stops one minute after the last page was closed, so that it doesn't continue unnoticed.

## Services

| Service | Models | Both directions | Glossary | Text only |
|---|---|---|---|---|
| Google Gemini Live | `gemini-4-live-translate` | no | yes | no |
| | `gemini-live-1`, `gemini-4-live` | yes | yes | no |
| OpenAI Realtime | `gpt-realtime-translate` | no | no | no |
| | `gpt-realtime-2.1` | yes | yes | yes |
| Grok Voice | `grok-voice-latest` | yes | yes | yes |
| Qwen LiveTranslate | `qwen3.8-livetranslate-flash-realtime`, `qwen3.5-livetranslate-flash-realtime` | no | yes | yes |
| Self-hosted | Everything that implements `/v1/realtime` of OpenAI, e.g. vLLM-Omni, LocalAI or Speaches | yes | yes | yes |

The page offers the models that the service reports for your key, limited to those that work live. Others can be entered
by hand. Models with `translate` in their name are treated as dedicated
translation models.

## Configuration file

The settings are stored in `live_translate.json` next to the database of Mumble. The file contains the API keys, which is
why only your user account can read it. The keys are never sent to the web page.

## Implementation

The code is located in `src/mumble/livetranslate`:

- `AudioTap` hands the decoded audio of each speaker from the audio thread to the main thread.
- `SpeechStream` cuts the audio of one speaker into utterances, so that silence isn't transmitted.
- `Protocol` translates between the events of a service and those of Mumble. It doesn't perform any I/O.
- `Lane` is one connection to the service. It handles one utterance at a time, which is how the translation is attributed
  to its speaker. If several people talk at once, there are several lanes.
- `Interpreter` assigns the utterances to the lanes.
- `Service` holds the configuration and the captions.
- `WebServer` serves the page from the `web` directory. Requests to `/api/` require a token, which is part of the address
  that Mumble opens.

In order to add a service, derive from `Protocol`, and add it to `Protocol::create()`, `Protocol::providers()`,
`Protocol::capabilities()` and `Protocol::pricing()`.

`web/eve-terms.json` contains the terms that are part of the prompt and is maintained by hand. `web/eve-sde.json` is
generated from the static data of EVE Online by `scripts/generate-eve-glossary.py`. EVE Online and all names are the
intellectual property of CCP hf.
