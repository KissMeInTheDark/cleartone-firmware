# Development and acceptance

[简体中文](progress.md) · [Overview](../README.en.md)

## v0.4.0 · Control latency and pause acknowledgment

With both firmware and ClearTone Server at v0.4.0, the device reports the track, playback and volume revisions it has applied over the existing control connection. The server waits up to 500 ms when all three match and replies as soon as the target changes. Upgrading just one side preserves polling. The candidate firmware averaged 494 ms between idle heartbeats with the v0.3.0 server.

**The comparison used the official v0.3.0 pair and the corrected firmware and server candidates.** The candidates still reported 0.3.0. The public v0.4.0 kit has no separate on-board validation. Both runs used the same target board over Wi-Fi with a direct connection to the local server. Each run made 50 selections using silent Opus tracks with volume and output gain at zero.

| Interval (ms) | v0.3.0 median / P95 | Corrected candidate median / P95 |
| --- | ---: | ---: |
| Command sent to selection log received by host | 281.5 / 547 | 46.5 / 157 |
| Device selection to first complete packet queued | 55 / 88 | 55 / 141 |
| On-board selection to first I²S write | 315.5 / 336 | 320.5 / 425 |
| Command sent to first write log received by host | 648.5 / 875 | 360 / 500 |

The host received the first write log within 500 ms in 49/50 trials, up from 15/50. Most of the gain came from faster command delivery. The on-board P95 from selection to first write increased. Host timing includes network, scheduling and serial transfer. Percentiles were computed independently per row. The sequential runs did not isolate wireless interference or host load. Audible onset and listening quality remain untested.

### Pause acknowledgment

An earlier candidate advanced by one frame (20 ms) after the first pause report. A pause now blocks the next frame and waits for any write in progress to complete before acknowledging. In 20 additional pause and resume trials, the position held from the first pause report across at least two heartbeats and advanced again after every resume. The table compares only the corrected candidate with the official baseline.

### Playback and capture

Each build ran another 15 selections covering track changes during prefetch, pause, resume, stop, replay, continuous playback and natural completion of a short track. The 60-second buffer, two-second startup and five-second recovery thresholds, paced prefetch and double-buffered, split-core microphone processing were unchanged. Both runs held 59.96–59.98 seconds in the queue from 30 seconds into continuous playback. No resets, underruns, retries, discarded capture batches or DMA losses were observed.

Twice during the candidate run, the console showed device status that was over a second old. The maximum age was 1.788 seconds, below the five-second offline threshold. The cause remains unclear. These runs did not cover spoken wake words, network recovery or eight-hour playback.

## v0.3.0 · Candidate H baseline

**v0.3.0 incorporates all-channel Wi-Fi scanning, split-core capture and paced prefetch from candidate H.** One target board played an eight-hour silent track to completion. In a separate test, all 40 interrupted media transfers resumed automatically. The 30 short interruptions caused no underruns. Playback recovered after all 10 deliberate buffer drains. These results come from candidate H, which still reported v0.2.0. The public v0.3.0 package has not had a separate eight-hour run.

### Test conditions

One Waveshare ESP32-S3-AUDIO-Board v1.1 N16R8 ran an ESP-IDF 6.1.1 build with both microphones, hardware reference, AEC and Jarvis WakeNet active throughout. The board connected over Wi-Fi to ClearTone Server v0.3.0 on the same LAN. All Opus streams contained synthetic silence. Volume and output gain stayed at zero. The card configuration stayed unchanged and no microphone audio was recorded.

Core 1 captures and resamples input. Core 0 feeds the speech front end. Two reusable buffers alternate between them. Playback starts with two seconds buffered and refills to five seconds after an underrun. Once the applicable threshold is reached, prefetch yields for 20 ms every six packets. The queue holds up to 60 seconds. Retry backoff and the watchdog remain enabled.

### P1 · Continuous playback

The board streamed directly from the server and reached the natural end of the track after 1,440,000 packets of 20 ms each. All 14,401 status samples showed the device online. No reset, watchdog warning, Wi-Fi disconnect, unexpected stop, retry, underrun or backward progress was observed. Excluding the first 30 and last 60 seconds, the queue held 59.94–60.00 seconds.

- From receipt of the playback target, the first packet entered the queue after 26 ms and the first I²S write completed after 278 ms. This single device measurement cannot establish audible onset.
- Between the first and last serial samples, the speech front end received 449,986 batches. DMA losses, discarded capture batches, clipping and confirmed wakes were all zero. Count 5 ms DMA blocks and 64 ms capture batches separately.
- Idle task time indicated average utilization of 80.01% on core 0 and 61.04% on core 1. Free internal heap reached a sampled minimum of 82.6 KiB and a low watermark of 42.9 KiB since boot. The smallest observed value for the largest free block was 31.0 KiB. Free PSRAM reached a sampled minimum of 6.70 MiB. One run cannot rule out slow leaks.
- The Go server process on Windows amd64 averaged 0.222% of one logical core. Its working set averaged 17.59 MiB and peaked at 18.64 MiB in samples. This included heartbeats and status polling. Containers, transcoding, large library scans and remote deployments remain untested.

**Full acceptance is pending.** Play an eight-hour track with a card installed and another without one. Keep wake detection active and leave the card unused. Require zero resets, unexpected stops, underruns and DMA losses on a normal network. Real audio workloads and listening tests remain open.

### P2 and P3 · Media interruption and resume

A relay closed the media connection after sending 37 bytes of a 120-byte packet and rejected reconnections for the specified duration. Wi-Fi stayed associated. All 40 trials verified the content identifier, Range offset and HTTP 206 response. Each transfer resumed at the start of the incomplete packet. No backward progress was observed.

Both latency columns measure seconds from the moment reconnections were allowed. With 10 trials per group, the nearest-rank P95 is the slowest observation.

| Test | Outage | Buffer before outage | Auto recovery | Underruns | Resume response P50 / P95 | Progress confirmed by server P50 / P95 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| P2 | 3 s | 20.52–26.40 s | 10/10 | 0 | 1.870 / 2.007 | 2.24 / 2.84 |
| P2 | 5 s | 21.90–26.30 s | 10/10 | 0 | 3.191 / 3.725 | 3.72 / 4.57 |
| P2 | 10 s | 20.58–22.08 s | 10/10 | 0 | 3.083 / 3.451 | 3.73 / 4.02 |
| P3 | 13 s | 5.98–7.24 s | 10/10 | 10 | 3.006 / 3.096 | 4.19 / 4.54 |

- **P2** requires at least 20 seconds buffered and ten network outages each of 3, 5 and 10 seconds. Delivery must resume within five seconds of reconnection without gaps, skips or repeats. The minimum reserve during the short interruptions was 13.56 seconds. Wi-Fi disconnection, access point power loss and continuity with distinguishable audio still need testing.
- **P3** requires ten buffer drains, automatic packet-aligned recovery without reselecting the track and useful diagnostics in the web UI. Each drain caused one underrun. Management status confirmed advancing playback within 4.54 seconds of allowing reconnections. Logs distinguished interrupted reads from response header failures. Web diagnostics still need verification. Draining the buffer causes a playback gap.

### P4 · Control and playback state

Blocking the control connection for eight seconds made the device appear offline. Playback advanced 11.92 seconds between disconnection and the next report, with zero underruns. A separate manual pause held the position until playback resumed.

Hardware checks remain for rejecting delayed data after track changes, keeping a manual pause after a wake and honoring a stop when the wake window expires.

## Acoustic and startup targets

All rows await measurements. See [acoustics](acoustics.en.md) and [playback](playback.en.md) for calibration and fault injection. Gain, microphone spacing and residual echo also require measurement.

| ID | Method | Target |
| --- | --- | --- |
| M1 | Quiet, 50 wakes each at 1 m and 3 m | At least 49 and 45 successes respectively |
| M2 | Repeat M1 over normal audiobook playback, measure wake-word end to acoustic pause externally | At least 48 and 45 successes respectively, P95 ≤ 500 ms |
| M3 | 100 wake-plus-phrase trials with soft starts, pauses and natural endings. Inspect the four-second window locally | At least 98 complete captures. Longer commands and semantic recognition are out of scope |
| M4 | 12 hours of background noise, coughs, impacts, speech and playback including the wake word | Zero unintended pauses or attenuation. Record conditions for each wake |
| L1 | 50 warm selections, prepared tracks, throughput ≥ 10× bitrate, RTT ≤ 100 ms | P95 ≤ 1.5 s from target receipt to audible onset. Report cold and weak-network trials separately |

Match the first queued packet and first I²S write by playback generation. Measure audible onset externally. Persistent bookmarks, automatic chapter transitions and conversational latency are outside this phase.

## Earlier milestones

**v0.2.0** introduced an offline USB page, a separate settings partition and [custom builds](build.en.md). Command-line flashing and readback passed on the board. Browser writes were simulated in memory. Browser serial flashing and switching networks remain unverified.

Offline cumulative counters were sampled about 15 seconds after each boot on the same board. The amplifier was off, the DAC muted and I²S output forced to zero. Both microphones, hardware reference, AEC and wake detection were enabled.

| Capture configuration | Batches fed | Batches discarded | Lost DMA blocks |
| --- | ---: | ---: | ---: |
| Default compilation, 8 descriptors, high-performance full duplex | 87 | 87 | 736 |
| Capture speed optimization, 16 descriptors, high-performance full duplex | 222 | 8 | 15 |
| Same settings, low-cost full duplex | 233 | 0 | 0 |

The last configuration decoded 3,000 silent packets over 60 seconds with zero underruns. About 96 seconds after boot, 1,487 batches had been processed without discarded batches or DMA losses.

**v0.1.0-dev** verified builds with four-slot capture, three synchronized resamplers, single and dual microphones, AEC, wake detection and a separate model partition. Host tests covered the filter sweep (relative RMS error below 0.001), wake holds during manual pause, three ring wraps, short tracks, buffer thresholds, packet-aligned resume, invalid headers and stale responses.

For repeat runs, record firmware and server versions, board revision, power, acoustic and network conditions, trials, successes, latency percentiles, underruns, retries, losses, clipping, memory low watermarks and reproducibility. Publish only anonymized summaries.
