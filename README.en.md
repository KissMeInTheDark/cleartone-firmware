# ClearTone Firmware

[简体中文](README.md) · English · [Acoustics](docs/acoustics.en.md) · [Playback](docs/playback.en.md) · [Progress](docs/progress.en.md)

An experimental, screen-free network speaker for long-form listening. Its companion repository is `cleartone-server` under the same GitHub account. Phase 1 targets the **Waveshare ESP32-S3-AUDIO-Board v1.1 N16R8**. On-device acoustic acceptance is pending.

## Get the USB kit

In **Actions → Firmware & USB kit**, choose a successful run and download `cleartone-esp32s3.zip` from **Artifacts**. For a custom build, [fork or build locally](docs/build.en.md) and edit only [config/audio.ini](config/audio.ini).

Extract the ZIP, privately fill out `device.ini` and open `flash.html` in desktop Chrome or Edge. Follow the [USB guide](docs/flash.en.md) to select the merged image, configuration and serial port. Back up first. Use settings-only mode for subsequent network changes. No setup app or local toolchain is required.

## Motivation and capabilities

A cup hitting a desk should not interrupt a book. A Wi-Fi hiccup should not repeat a sentence. ClearTone measures microphone capture, intentional wake-ups and continuous playback separately.

- Two ES7210 microphones and an analog speaker reference share a 24 kHz clock. Identical filters convert all three inputs to 16 kHz for local AEC and WakeNet. A single-mic configuration is available for comparison.
- Say **Jarvis**. In dual-mic mode a verified wake channel opens a four-second local listening window. Ordinary voice activity has no pause action. The latest 600 ms of pre-roll and four seconds after wake remain in volatile memory, never uploaded. An existing manual pause survives the window.
- A dedicated producer buffers up to 60 seconds of 48 kbit/s mono Opus in PSRAM. The player starts with two seconds queued, refills to five after starvation and handles short tails. Output is mono PCM16 at 24 kHz via ES8311. It keeps the clock running while paused.
- K1 raises volume, K2 toggles pause, K3 lowers volume. Range 0–60, initial target 5. The web console shows requested and reported states, levels, clipping, wakes, buffering, retries and underruns.
- No speech transcription, synthesis, spoken failure prompts, LLM, semantic commands, SD cache, persistent bookmark, chapter queue, Bluetooth, LCD, provisioning app, OTA or fleet support in this phase.

## Developer build with ESP-IDF

The dedicated `ctconfig` partition takes priority. Only a fully blank partition falls back to the SDK settings below. Malformed configuration leaves the device offline.

Check the [board documentation](https://docs.waveshare.net/ESP32-S3-AUDIO-Board/). Required hardware includes 16 MB flash, 8 MB octal PSRAM, TCA9555 and the audio components above. Other boards and revisions are unverified. The screen may stay disconnected.

Use an activated [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/index.html) **v6.1.1** shell and run from the repository root. The first build downloads public dependencies pinned in `dependencies.lock`.

~~~sh
idf.py set-target esp32s3
idf.py menuconfig
idf.py build
~~~

Run set-target once. In **ClearTone**, save settings to your local `sdkconfig`. Leave networking blank to measure acoustics offline.

| Setting without CONFIG_CT_ | Default and purpose |
| --- | --- |
| WIFI_SSID / WIFI_PASSWORD | Empty. 2.4 GHz, 1–32 bytes for SSID, up to 63 bytes for password |
| SERVER_URL | Empty. Device-reachable HTTPS origin with trusted certificate, e.g. `https://speaker.example.org`. Optional port, no path, trailing slash, credentials or query. HTTPS uses `pool.ntp.org` for time |
| DEVICE_KEY | Empty. Run `docker compose exec server cleartone keys` in the deployment directory and use only `CT_DEVICE_KEY`. For a standalone JAR, use the corresponding environment variable. Use 32–96 letters, digits, hyphens or underscores. Never install the admin key |
| ALLOW_HTTP | Off. Only for isolated LAN tests. HTTP exposes credentials and media in transit |
| MIC_GAIN / REF_GAIN | 30 / 27 dB, 0–37. Check clipping and levels |
| MIC_DISTANCE_MM | 40 is an initial estimate. Measure the port centers and set 10–250 mm |
| SINGLE_MIC | Off. Enable to isolate MIC1 plus reference |

Back up the device and a recovery image first. Check your serial port and board. The factory application and model partition can overwrite existing data. Replace PORT with your serial device and flash the entire project.

~~~sh
idf.py -p PORT flash monitor
~~~

Check the model name, AFE pipeline, levels and connection status. Start at a low volume, select a prepared track from the web console and measure reference levels during playback. Say Jarvis and verify pause and resume. A manual K2 pause must persist. Rebuild and reflash after changing settings. No setup app is required.

Treat local configuration, firmware, crash dumps, serial output and build directories as private. Credentials are compiled into the image and can be extracted from a device. Use a dedicated network and rotate keys.

## Development

See [acceptance tests](docs/progress.en.md), [hardware and AEC](docs/acoustics.en.md), [recovery and errors](docs/playback.en.md), [contributing](CONTRIBUTING.md) and [security](SECURITY.md). Hardware, acoustic processing, player and integration live in `main/board.cpp`, `acoustic.cpp`, `player.cpp` and `main.cpp`. GitHub Actions runs host tests and builds an unconfigured image.

OpenAI Codex (GPT-6) coordinated implementation, integration, testing and documentation. GPT-6.3 Astra (high) assisted with audio and web modules. No LLM runs on the speaker. WakeNet is an offline wake-word model.

Original code is licensed under [0BSD](LICENSE). [Third-party licenses](NOTICE.md) remain separate. The kit includes the wake model and third-party notices. No personal media is bundled.
