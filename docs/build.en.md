# Build from a fork or local source

[简体中文](build.md) · [USB guide](flash.en.md) · [Overview](../README.en.md)

For a ready-made kit, sign in to GitHub and download the artifact from a successful **Firmware & USB kit** run. No local compiler is needed.

## Settings

Commit only the four public integer settings under `[audio]` in `config/audio.ini`. The packager rejects unknown options. `mic_gain_db` defaults to 30 and `reference_gain_db` to 27, each in 0–37. `mic_distance_mm` defaults to 40, measured center to center in 10–250 mm. Set `single_mic` to 0 for dual input or 1 for MIC1 plus reference.

Edit the private `device.ini` only after extracting the kit. Never commit network credentials or include them in artifacts. Changing networks does not require a rebuild. Packaging uses `build/portable.config` independently of your local `sdkconfig`.

## GitHub Actions

1. Sign in, choose **Fork → Create fork**, inspect the code and enable Actions in your own fork if necessary. Check organization policy and your Actions allowance.
2. Edit **Code → config → audio.ini** and commit. Push triggers a build. For defaults, use **Actions → Firmware & USB kit → Run workflow** and choose your branch.
3. Check that both **host** and **esp32s3** succeeded for the intended commit. In **Artifacts**, download `cleartone-esp32s3.zip`. Retention is 14 days. Run again if expired.
4. Extract everything, fill in `device.ini` locally and open the included `flash.html`. Follow the [USB instructions](flash.en.md).

## Local build

Choose **Code → Download ZIP**, extract it and enter the folder containing `Dockerfile`. Edit `config/audio.ini`. With Docker Buildx and Linux containers, run this command.

~~~sh
docker buildx build --target assets --output type=local,dest=dist .
~~~

The result is `dist/cleartone-esp32s3.zip`. No Git history or port access is needed. The first build requires internet access and several GB of storage.

With ESP-IDF 6.1.1, ESP32-S3 tools, Node.js 22 and npm already installed, activate the IDF shell and run `python tools/bundle.py` instead. Both methods package the same file layout. Timestamps may differ across builds. After extraction verify `sha256sum -c SHA256SUMS`, or compare `Get-FileHash .\merged.bin -Algorithm SHA256` on Windows.

If the workflow button is missing, check the default branch, write permissions and Actions settings. [Downloads](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/download-workflow-artifacts) require GitHub sign-in. Review the bundled third-party terms before redistribution.
