# Playback and resuming downloads

[简体中文](playback.md)

## Memory and timing

The network task queues compressed packets in a PSRAM ring buffer. Each 120-byte packet contains 20 ms of mono Opus at 48 kbit/s. A contiguous 360000-byte allocation holds 3000 packets, or 60 seconds. A full queue blocks the producer until the output task releases a slot.

The output task follows the DMA write clock. Each packet yields 480 mono PCM16 samples at 24 kHz. Playback starts at 100 packets (2 seconds) and resumes after an underrun at 250 packets (5 seconds). Once the full track has arrived, the remaining packets play immediately, even for short tracks. The output task writes silence while idle, paused, buffering or finished to keep the clock running. A pause stops the next frame while prefetch continues. If an I²S write is in progress, the device finishes it before reporting `paused`. From that acknowledgement the position stays fixed.

Selecting or replaying a track resets the queue, decoder history and counters. Control calls do not wait for the network. The network task checks a local sequence number before accepting data from a pending request. Audio already submitted to DMA can still play. A pending network operation can delay the next request until it returns. The configured timeout per operation is 2500 ms.

### Control delivery and startup timing

The first sync gets the target. Once applied, its generation, transport revision and volume revision travel in `X-ClearTone-Wait` on the existing `POST /api/sync` connection. A compatible server waits up to 500 ms when the versions match and responds as soon as a command changes them. An immediate unchanged response from an older server leaves the rest of the roughly 500 ms period to the device. After a changed target the device yields about 30 ms for local control. Failure backoff is 1, 2 and then 4 seconds, capped at 4 seconds.

Updating both ends enables this automatically with existing network settings. The startup log `control wait enabled` indicates firmware support. Match the command, `target generation` and `first_write_ms` by generation. Host-to-serial timing includes network and logging delays. Measure acoustic onset separately.

### Prefetch and network diagnostics

Each request counts packets that leave at least 2 seconds queued, or 5 seconds after an underrun. Every 6 qualifying packets (120 ms of audio), the producer releases the queue lock and yields for 20 ms. This gives capture and idle tasks time to run. Low-buffer refills run without the extra delay. Queue capacity and retry backoff stay the same.

The station scans all channels and ranks matching 2.4 GHz access points by signal strength. This may extend initial association. With networking enabled, the serial console reports `radio` approximately every 5 seconds.

| Fields | Interpretation |
| --- | --- |
| `ch` / `rssi` | Channel and signal level in dBm. Values are 0 and −127 when unassociated |
| `cpu0` / `cpu1` | Busy time estimated from idle tasks in parts per thousand. 800 means 80%. −1 means no valid sample |
| `tasks` | Number of tasks sampled. Zero means no task snapshot was available |
| `int_free` / `int_total` and `ext_free` / `ext_total` | Available and total bytes in internal heap and PSRAM |

Correlate disconnect reasons and buffer levels with changes in [capture counters](acoustics.en.md). Start with silent media and volume zero. Check initial fill, midstream retries and recovery after draining the buffer. Share only aggregated [results](progress.en.md).

## Media endpoint

The device sends `GET /api/media/{id}` to the configured server. The identifier is a 64-character lowercase hexadecimal SHA-256 digest. Requests use Bearer authentication. HTTPS verifies the server against the built-in certificate bundle. Redirects are rejected. Use HTTPS to protect the device key.

- The initial request requires HTTP 200. Byte zero starts the first packet. Consecutive packets have no container, length prefix or file header.
- Responses require a quoted strong `ETag: "{id}"` and a positive `Content-Length` divisible by 120. Chunked transfer is rejected.
- Incomplete packets are discarded on disconnect. After 100 complete packets enter the queue, the next request starts at byte 12000 even if only 10 packets have played. The request includes `Range: bytes=12000-` and `If-Range: "{id}"`.
- Resumption requires HTTP 206, the same entity tag, the exact remaining length and the entire remaining byte range. For a 36000-byte file the example requires `Content-Range: bytes 12000-35999/36000` and 24000 remaining bytes. HTTP 200 on a resume request stops the current session.

## Diagnostics

| Field | Meaning |
| --- | --- |
| `state` | `idle`, `buffering`, `playing`, `paused`, `ended` or `error`. An error state requires intervention. |
| `bufferedMs` / `playedMs` | Time queued and time successfully submitted for output, in 20 ms increments. |
| `retries` / `underruns` | Automatic retry events and queue starvation events during this session. Normal completion does not count as an underrun. |
| `error` | `none` when healthy. Temporary failure reasons can coexist with playback until the next complete packet enters the queue. |

Connection failures, header or body read failures, and HTTP 408, 425, 429 and 5xx trigger retries. Backoff starts at 250 ms and doubles up to 4 seconds. Buffered audio continues playing. Losing the control connection alone does not interrupt the stream. Authentication failures, missing files, inconsistent entities or ranges, decoding errors and speaker write failures stop the current session. Fix the cause and select the track again. For initialization failures, check PSRAM and task resources before restarting.

The serial log reports `first_packet_ms` from track selection to the first complete queued packet, including waits and retries. For the same generation, `first_write_ms` measures time until the first successful I²S write. Measure audible onset externally. Download failures report the reason, resume offset and retry decision.

## Verification

Run the host test from the firmware project root.

~~~sh
c++ -std=c++17 -Wall -Wextra -Werror tests/player_test.cpp -o player_test
./player_test
~~~

The host test covers buffering thresholds, queue wraparound, track isolation and response validation. On the device, use existing media you have permission to play. Check short tracks, pause and resume, track changes during network waits, and disconnection and reconnection mid-download. Compare the range received by the server with the offset in the device log. Check the underrun count and listen for discontinuities.
