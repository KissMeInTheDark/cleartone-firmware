# 拾音、回声参考与唤醒

[English](acoustics.en.md)

适用硬件为无屏 Waveshare ESP32-S3-AUDIO-Board v1.1 N16R8。接线以[原厂 v1.1 原理图](https://files.waveshare.com/wiki/ESP32-S3-AUDIO-Board/ESP32-S3-AUDIO-Board_1.1.pdf)为准。以下为固件配置和实测方法，板上电平、阵列间距、唤醒率和回声抑制效果仍需实测。

## 时钟与通道

I²C 使用 GPIO10（SCL）和 GPIO11（SDA）。TCA9555 的 EXIO8 在 DAC 静音后启用功放。EXIO9、10、11 分别为 K1 音量加、K2 暂停、K3 音量减，低电平有效。

I²S0 共用 GPIO12 MCLK、GPIO13 BCLK 和 GPIO14 WS，目标频率依次为 6.144 MHz、1.536 MHz 和 24 kHz。ES8311 从 GPIO16 接收标准 Philips I²S，左右 32 位槽各取 16 位，硬件复制同一个单声道样本。ES7210 从 GPIO15 返回四个 16 位 TDM 槽。两个方向每帧均为 64 位。播放停止时仍保持时钟。

| TDM 槽 | 物理输入 | 用途 |
| --- | --- | --- |
| 0 | MIC1 | 第一支麦克风 |
| 1 | MIC3 | 喇叭硬件回采，提供 AEC 参考 |
| 2 | MIC2 | 第二支麦克风 |
| 3 | MIC4 | 忽略 |

每路使用独立历史的同一组双相 FIR，同步转换到 16 kHz。滤波器在 48 kHz 插值域使用 128 个抽头和 Blackman 窗，截止频率 7 kHz，群延迟约 1.32 ms。可在仓库根目录运行以下主机自检。

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/resample_test.cpp -o resample_test
./resample_test
```

测试覆盖正负满幅直流，以 100 Hz 步长抽测 100–6000 Hz 通带和 8000–12000 Hz 阻带。通带对比补偿延迟后的理想信号，阻带对比零，两者的相对均方根误差都须小于 0.001。该测试只验证数字滤波。

## 本地处理

[ESP-SR AFE](https://docs.espressif.com/projects/esp-sr/en/latest/audio_front_end/README.html) 使用 `AFE_TYPE_FD` 高性能模式、硬件回采 AEC 和 Jarvis WakeNet。双麦按 `MMR` 交织，开启阵列处理，仅 `WAKENET_CHANNEL_VERIFIED`（−1）触发回调。单麦对照按 `MR` 输入，仅 `WAKENET_DETECTED`（1）触发。VAD 和双麦候选不触发暂停。

AFE 单声道 PCM16 在 PSRAM 中滚动保留 600 ms。唤醒确认时取截至当前帧的 9600 个样本，再收集 64000 个样本。启动不足 600 ms 时前端补零。下次确认会重启采集并覆盖上一段。看到 `Local snapshot ready` 后，可在本地调试器中查看 `snapshot->pcm` 的 73600 个样本。片段只保留在易失内存，不写文件、不上传、不输出到日志。

## 现场检查

1. 在 `menuconfig → ClearTone` 设置参数，重新构建并在目标板上更新、重启后生效。麦克风增益 `CT_MIC_GAIN` 默认 30 dB，参考增益 `CT_REF_GAIN` 默认 27 dB，两者允许 0–37，由驱动映射到硬件档位。建议先在 0–30 dB 内按 3 dB 调整。量取两支麦克风中心距后填写 `CT_MIC_DISTANCE_MM`（10–250 mm，默认 40 mm 为待校准值）。
2. 核对启动时的输入格式、模型名和实际 AFE 流程。缺少 Jarvis 模型时会记录错误并跳过采集。分别靠近两支麦克风讲话，检查相应峰值。低音量播放已知素材，观察参考通道是否随播放和静音变化。
3. `mic1`、`mic2`、`ref`、`clean` 是各自最近一帧的绝对峰值（0–32768），前三项来自原始输入，最后一项来自 AFE 输出。两侧有处理延迟，不能用瞬时峰值比计算回声消除量。`clips` 累计三个输入达到 −32768 或 32767 的样本数，`wakes` 累计确认次数。出现 DMA 溢出、短读写或 AFE 错误时先排查时序和负载，再评估录音。
4. 在同一位置和音量下，分别测试安静、纯播放、普通说话和播放中说出唤醒词。记录误触发次数、唤醒成功次数与总尝试次数、削顶增量和停播延迟。打开 `CT_SINGLE_MIC` 后重复相同测试。单麦模式仍计量两个麦克风，只有 MIC1 参与识别。
