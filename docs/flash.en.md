# ClearTone local USB flashing

For Waveshare ESP32-S3-AUDIO-Board v1.1 N16R8. Use desktop Chrome or Edge, a data-capable USB cable and a working serial port. Check the board, power and port, close serial monitors and back up existing data first. The extracted kit works offline with no provisioning app.

## Upgrade an existing installation

Back up the device and keep your private `device.ini` safe. Choose **full installation** with the new image and your local settings to upgrade firmware. Settings-only mode writes just the device configuration. Full installation may overwrite NVS and existing partitions. Check the board and backups before proceeding.

## Installation

1. Extract the ZIP to a private folder. Edit `device.ini` locally. Keep it out of GitHub, issues and chat.
2. Save as UTF-8 with the `[cleartone]` section and five keys. No quotes, extra lines or comments. LF and CRLF are supported. Spaces and equals signs in passwords are significant.
3. Open `flash.html` in a desktop browser. Choose full installation, select `merged.bin` and your edited `device.ini`, confirm the overwrite warning and grant access to the correct port. Wait for verification. Reset if necessary.
4. Check the last report in the web console and test at low volume.

| Key | Meaning |
| --- | --- |
| ssid | 2.4 GHz SSID, 1–32 UTF-8 bytes |
| password | At most 63 bytes, empty for an open network |
| server_url | Reachable origin such as `https://speaker.example.org`. Use DNS or IPv4 with optional port. No paths, loopback or trailing slash |
| device_key | Run `docker compose exec server cleartone keys` on the server. Copy only the value of `CT_DEVICE_KEY` |
| allow_http | Default 0 requires HTTPS. Use 1 only in an isolated HTTP test LAN. Plaintext traffic exposes credentials |

**Configuration only** reads the partition table and writes the 4096-byte configuration sector at `0xe10000` if it matches. This is for devices already on this layout. **Full installation** writes from address zero and can overwrite NVS and other data. It is unsuitable for encrypted flash, secure boot or other boards. Do not erase the entire flash.

Check drivers, the cable and port ownership if no port appears. Hold BOOT, tap RESET and release BOOT to enter download mode. Keep your backup.

`audio.ini` records build settings. To change gain or microphone spacing, edit `config/audio.ini` in the source and rebuild. The checksums exclude editable `device.ini`. Credentials remain plaintext in your local file and on the device. Keep both private. Use trusted kits only. See LICENSE, NOTICE.md and licenses/ for terms.
