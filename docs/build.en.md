# Download, build and release the USB kit

[简体中文](build.md) · [USB guide](flash.en.md) · [Overview](../README.en.md)

## Download and verify the latest release

Open **Releases** on the right of the repository home page. Choose the release marked **Latest**. Under **Assets**, save **`cleartone-esp32s3.zip`** and **`SHA256SUMS`** from the same release in an empty directory. Public releases require no sign-in. Skip the two `Source code` archives, which contain only source files.

In that directory, run `sha256sum -c SHA256SUMS` on Linux. In Windows PowerShell, run `Get-FileHash .\cleartone-esp32s3.zip -Algorithm SHA256` and compare the result with the ZIP entry in the checksum file, ignoring case. If the values differ, stop and download the files again.

Extract the verified ZIP to a separate directory and follow the [USB guide](flash.en.md) to fill in the blank `device.ini`. The second `SHA256SUMS` inside the ZIP covers the extracted files except the editable `device.ini`.

To try a specific commit, sign in with read access to the repository. Select a successful **Actions → Firmware & USB kit** run and download both `cleartone-esp32s3.zip` and `SHA256SUMS` from **Artifacts** within 14 days.

## Build defaults

Since v0.3.0, `sdkconfig.defaults` enables FreeRTOS runtime statistics with 64-bit counters and the ESP Timer microsecond clock. Packaging verifies these options and blank network fields. It checks the merged application name and version against the project and `VERSION`, and checks that the image ends before the settings partition.

An existing ESP-IDF `sdkconfig` may retain older values. When statistics are disabled, `cpu0` and `cpu1` report −1. Back up private settings locally, build from a clean checkout with the new defaults, then reflash and restart. Release kits already include these settings.

## Settings

Commit only the four public integer settings under `[audio]` in `config/audio.ini`. The packager rejects unknown options. `mic_gain_db` defaults to 30 and `reference_gain_db` to 27, each in 0–37. `mic_distance_mm` defaults to 40, measured center to center in 10–250 mm. Set `single_mic` to 0 for dual input or 1 for MIC1 plus reference.

Edit the private `device.ini` only after extracting the kit. Never commit network credentials or include them in artifacts. Changing networks does not require a rebuild. Packaging uses `build/portable.config` independently of your local `sdkconfig`.

## GitHub Actions

1. Sign in, choose **Fork → Create fork**, inspect the code and enable Actions in your own fork if necessary. Check organization policy and your Actions allowance.
2. Edit **Code → config → audio.ini** and commit. Push triggers a build. For defaults, use **Actions → Firmware & USB kit → Run workflow** and choose your branch.
3. Check that both **host** and **esp32s3** succeeded for the intended commit. Download `cleartone-esp32s3.zip` and `SHA256SUMS` from that run’s **Artifacts** and verify the ZIP as above. Retention is 14 days. Run again if expired.
4. Extract everything, fill in `device.ini` locally and open the included `flash.html`. Follow the [USB instructions](flash.en.md).

## Local build

Choose **Code → Download ZIP**, extract it and enter the folder containing `Dockerfile`. Edit `config/audio.ini`. With Docker Buildx and Linux containers, run this command.

~~~sh
docker buildx build --target assets --output type=local,dest=dist .
~~~

The outputs are `dist/cleartone-esp32s3.zip` and `dist/SHA256SUMS`. No Git history or port access is needed. The first build requires internet access and several GB of storage.

With ESP-IDF 6.1.1, ESP32-S3 tools, Node.js 22 and npm already installed, activate the IDF shell and run `python tools/bundle.py` instead. Both methods package the same file layout. Timestamps may differ across builds. After extraction verify `sha256sum -c SHA256SUMS`, or compare `Get-FileHash .\merged.bin -Algorithm SHA256` on Windows.

## Publish a release as a maintainer

Enable Actions in your own repository and check your permission to push tags. For example, to release `0.4.0`, put the single line `0.4.0` in the root `VERSION` file, without a leading `v`. Commit and push the changes. Check the current commit and the repository that `origin` points to, then create and push the matching `vX.Y.Z` tag on that commit.

~~~sh
git tag v0.4.0
git push origin refs/tags/v0.4.0
~~~

Pushing the matching version tag triggers automatic publication. After tests, build and verification pass, check **Releases → Assets** for both `cleartone-esp32s3.zip` and `SHA256SUMS`. Ordinary branch pushes produce Actions artifacts only. Never move or reuse an existing tag. For a fix, increment the version and create a new tag.

## Troubleshooting

If the workflow button is missing, check the default branch, write permissions and Actions settings. [Actions artifact downloads](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/download-workflow-artifacts) require GitHub sign-in. Review the bundled third-party terms before redistribution.
