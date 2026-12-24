# Capture, echo reference and wake detection

[简体中文](acoustics.md)

Target hardware is the displayless Waveshare ESP32-S3-AUDIO-Board v1.1 N16R8. See the [v1.1 schematic](https://files.waveshare.com/wiki/ESP32-S3-AUDIO-Board/ESP32-S3-AUDIO-Board_1.1.pdf). The settings and checks below still require physical validation of levels, microphone spacing, wake accuracy and echo control.

## Clocks and channels

I²C uses GPIO10 for SCL and GPIO11 for SDA. The output latch of TCA9555 EXIO8 is set low before switching to output mode and starting the codecs. The amplifier requires a playable selection and nonzero volume. Check for `startup pa=0 dac_mute=1`. Active-low EXIO9, 10 and 11 map to K1 volume up, K2 pause and K3 volume down.

I²S0 shares MCLK on GPIO12, BCLK on GPIO13 and WS on GPIO14. Their targets are 6.144 MHz, 1.536 MHz and 24 kHz respectively. ES8311 receives standard Philips I²S on GPIO16. Hardware duplicates each mono sample across two 32-bit slots with 16 valid bits each. ES7210 returns four 16-bit TDM slots on GPIO15. Both directions use 64 clocks per frame. Clocks continue during silence.

| TDM slot | Physical input | Purpose |
| --- | --- | --- |
| 0 | MIC1 | First microphone |
| 1 | MIC3 | Hardware speaker feedback for AEC |
| 2 | MIC2 | Second microphone |
| 3 | MIC4 | Ignored |

All channels use the same two-phase FIR with independent history for synchronous conversion to 16 kHz. The filter uses a 128-tap Blackman-windowed sinc in the 48 kHz interpolation domain with a 7 kHz cutoff and approximately 1.32 ms of group delay. Run the host check at the repository root.

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/resample_test.cpp -o resample_test
./resample_test
```

The test checks both full-scale DC endpoints and samples 100–6000 Hz and 8000–12000 Hz in 100 Hz steps. Relative RMS error must stay below 0.001 against the delayed ideal signal in the passband and against zero in the stopband. This covers the digital filter only.

## Local processing

[ESP-SR AFE](https://docs.espressif.com/projects/esp-sr/en/latest/audio_front_end/README.html) runs `AFE_TYPE_FD` with `AFE_MODE_LOW_COST` with hardware-reference AEC and Jarvis WakeNet. Dual-mic mode interleaves `MMR`, enables array processing and triggers only on `WAKENET_CHANNEL_VERIFIED` (−1). Single-mic comparison uses `MR` and triggers only on `WAKENET_DETECTED` (1). VAD and preliminary dual-mic detections cannot pause playback.

In dual-mic mode each input batch spans 64 ms. Core 1 captures, meters and resamples audio while core 0 calls `afe->feed`. Two preallocated internal buffers move between free and ready queues. A buffer returns to the capture task only after the front end finishes with it. Wake detection stays on core 1.

A rolling buffer in PSRAM keeps 600 ms of mono PCM16 from AFE. Confirmation captures the last 9600 samples through the current frame and then collects another 64000 samples. Missing startup history is zero-padded. Each new confirmation restarts collection and replaces the previous clip. After `Local snapshot ready`, inspect the 73600 samples in `snapshot->pcm` with a local debugger. Audio stays in volatile memory. The firmware never saves, uploads or logs the clip.

## Silent check and resource diagnostics

Without valid network settings, each boot runs a 60-second offline check. The real queue and decoder process 3,000 silent Opus packets, with I²S forced to zero and the amplifier off. Expect `state=ended`, `position_ms=60000`, `gaps=0` and `output=0` after about one minute. Capture continues. This cannot verify Wi-Fi, streaming, audible output, echo rejection or wake accuracy.

- `rx_blocks` counts batches accepted by the AFE. `discarded` includes failed reads and rejected AFE batches and `dma_lost` counts dropped RX buffers. Check the change since your last sample.
- `max_us(read/filter/feed)` reports separate peak times since boot in microseconds for input, level measurement and filtering, and AFE feed. Input includes waiting for samples. Filter timing excludes waiting for a free buffer. The tasks can overlap, so adding the three peaks would overstate latency. The standard 1,024-sample dual-mic batch spans 64 ms at 16 kHz. Sixteen DMA descriptors at 5 ms give 80 ms of nominal coverage.
- `heap_min` includes external memory. `internal_min` is the internal byte-addressable heap low-water mark and `internal_largest` the current largest contiguous free block there. Check them again with Wi-Fi and TLS active.

## Hardware checks

1. Set options under `menuconfig → ClearTone`, rebuild, update the target and reboot. `CT_MIC_GAIN` defaults to 30 dB and `CT_REF_GAIN` to 27 dB. Both accept 0–37 and map to discrete driver settings. Start with 3 dB steps in the 0–30 dB range. Measure center-to-center spacing and set `CT_MIC_DISTANCE_MM` (10–250 mm). The 40 mm default is an estimate.
2. Verify the input format, model and active AFE pipeline at startup. If Jarvis is missing, the firmware logs an error and skips capture. Speak close to each microphone in turn and check the corresponding peak. Play known material at low volume and check whether the reference follows playback and muting.
3. `mic1`, `mic2`, `ref` and `clean` show the latest absolute peaks (0–32768). The first three are raw inputs and the last is AFE output. Processing delay makes instantaneous peak ratios unsuitable for measuring echo cancellation. `clips` counts samples at −32768 or 32767 across all three inputs. `wakes` counts confirmations. Investigate DMA overflow, short transfers or AFE errors before assessing clips.
4. Keep position and volume fixed. Test silence, playback alone, ordinary speech and the wake word during playback. Record false triggers, successful wakes out of total attempts, increased clipping and pause latency. Repeat with `CT_SINGLE_MIC` enabled. Both microphones still contribute to metering, while only MIC1 feeds recognition.
