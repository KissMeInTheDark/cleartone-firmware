# Development and acceptance

[简体中文](progress.md) · [Overview](../README.en.md)

**0.2.0 · Release and silent hardware test**　Public releases, local settings, an offline USB page and [fork or local builds](build.en.md). Command-line USB flashing and verification passed on the target board. Browser writes were simulated. Browser-to-device flashing, network changes and audible tests are pending.

### Offline hardware measurements

Local ESP-IDF 6.1.1 builds on one board with dual microphones, hardware reference, AEC and Jarvis WakeNet. The amplifier was off, the DAC muted and I²S forced to zero. Cumulative counters were sampled after about 15 seconds of capture per boot.

| Capture configuration | Batches fed | Discarded batches | Lost DMA buffers |
| --- | ---: | ---: | ---: |
| Default compiler settings, 8 descriptors, high-performance full duplex | 87 | 87 | 736 |
| Capture speed optimization, 16 descriptors, high-performance full duplex | 222 | 8 | 15 |
| Same settings, low-cost full duplex | 233 | 0 | 0 |

The last run decoded 3,000 silent packets over 60 seconds with zero playback underruns. At about 96 seconds after boot, 1,487 batches had been processed without dropped batches or DMA losses. These short offline results cannot establish echo suppression, wake accuracy, network performance or long-term stability. Test residual echo in low-cost mode separately. See [diagnostics](acoustics.en.md).

**0.1.0-dev · Phase 1 · Engineering build verified. Hardware acceptance pending.** Check Actions on each revision. No test data is sent to a speaker.

The four-slot audio path, synchronized filters, AEC, offline wake engine and model partition build for ESP32-S3. Host tests cover filter response (relative RMS error below 0.001), wake holds with manual pause, three ring wraps, startup and refill thresholds, short tails, stale sessions, invalid headers and resume. None of these tests establishes acoustic accuracy or sustained hardware performance.

## Hardware test targets

All rows below await measurements. Record power, microphone spacing, volume, distance, noise, media length and Wi-Fi conditions. See [acoustics](acoustics.en.md) and [playback](playback.en.md).

| ID | Method | Target |
| --- | --- | --- |
| M1 | Quiet, 50 wakes each at 1 m and 3 m | At least 49 and 45 |
| M2 | Repeat over spoken playback, measure wake-word end to acoustic pause externally | At least 48 and 45, P95 ≤500 ms |
| M3 | 100 wake-plus-short-phrase trials with soft starts, pauses and natural endings | At least 98 complete captures within the four-second window. No speech recognition score |
| M4 | 12 hours of household noise, speech, impacts and playback including the wake word | Zero unintended pauses or attenuation |
| P1 | Eight hours each with and without a card, long single track, wake active | No resets, unintended stops, underruns or DMA loss. No card I/O |
| P2 | At least 20 seconds buffered, 3, 5 and 10 second outages, ten trials each | No gaps, skips or repeats, delivery restored within five seconds of reconnect |
| P3 | Drain the buffer completely ten times | Automatic frame-aligned recovery and visible diagnostics |
| P4 | Disconnect control, delay stale requests, wake while paused, stop during hold | Keep queued media available, reject stale data, preserve pause and stop |
| L1 | 50 warm selections, prepared tracks, throughput ≥10× bitrate, RTT ≤100 ms | P95 ≤1.5 s from target receipt to audible onset. Separate cold and weak-network trials |

Correlate `first_packet_ms` and `first_write_ms` by `gen`. Measure audible onset separately. Buffer exhaustion can cause silence. Persistent bookmarks, automatic chapter transitions and conversational latency are outside this phase.

Record firmware and server commits, board revision, scenario, trials, successes, P50/P95, underruns, retries, clips, minimum free heap and reproducibility. Share anonymized summaries only. Keep recordings and device and network identifiers private.
