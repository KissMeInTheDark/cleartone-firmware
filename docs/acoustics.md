# 拾音、回声参考与唤醒

[English](acoustics.en.md)

适用硬件为无屏 Waveshare ESP32-S3-AUDIO-Board v1.1 N16R8。接线以[原厂 v1.1 原理图](https://files.waveshare.com/wiki/ESP32-S3-AUDIO-Board/ESP32-S3-AUDIO-Board_1.1.pdf)为准。以下为固件配置和实测方法，板上电平、阵列间距、唤醒率和回声抑制效果仍需实测。

## 时钟与通道

I²C 使用 GPIO10（SCL）和 GPIO11（SDA）。初始化时先把 TCA9555 的 EXIO8 输出锁存清零，再设为输出并启动编解码器。控制任务仅在选中可播放曲目且音量大于 0 时启用功放。启动串口应出现 `startup pa=0 dac_mute=1`。EXIO9、10、11 分别为 K1 音量加、K2 暂停、K3 音量减，低电平有效。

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

[ESP-SR AFE](https://docs.espressif.com/projects/esp-sr/en/latest/audio_front_end/README.html) 使用 `AFE_TYPE_FD` 和 `AFE_MODE_LOW_COST` 低开销全双工模式、硬件回采 AEC 和 Jarvis WakeNet。双麦按 `MMR` 交织，开启阵列处理，仅 `WAKENET_CHANNEL_VERIFIED`（−1）触发回调。单麦对照按 `MR` 输入，仅 `WAKENET_DETECTED`（1）触发。VAD 和双麦候选不触发暂停。

双麦默认每 64 ms 产生一批输入。核心 1 上的采集任务负责读入、测量和重采样，核心 0 上的送入任务调用 `afe->feed`。两个预分配的片内缓冲块通过空闲和就绪队列交接。前端处理完才归还对应块，采集任务可同时准备下一批。唤醒检测继续在核心 1 运行。

AFE 单声道 PCM16 在 PSRAM 中滚动保留 600 ms。唤醒确认时取截至当前帧的 9600 个样本，再收集 64000 个样本。启动不足 600 ms 时前端补零。下次确认会重启采集并覆盖上一段。看到 `Local snapshot ready` 后，可在本地调试器中查看 `snapshot->pcm` 的 73600 个样本。片段只保留在易失内存，不写文件、不上传、不输出到日志。

## 静音检查与资源诊断

没有有效网络设置时，每次启动执行一次 60 秒离线检查。3000 个静音 Opus 包复用播放队列，实际执行解码并向 I²S 写零，功放保持关闭。约一分钟后应出现 `state=ended`、`position_ms=60000`、`gaps=0`、`output=0`，采集继续。此时没有测试 Wi-Fi、远端预取、实际出声、回声抑制效果或唤醒率。

- `rx_blocks` 只统计成功送入 AFE 的批次。`discarded` 包括采集丢弃和 AFE 送入失败的整批输入，`dma_lost` 统计底层接收队列丢失的缓冲块。二者都是启动以来的累计值，检查计数增量。
- `max_us(read/filter/feed)` 为启动以来读入、测量与重采样、送入声学前端三段各自最大耗时，单位微秒。读入包含等待采样，滤波计时不含等待空闲缓冲块的时间。不同任务可以并行，三个最大值不能相加估算延迟。默认双麦每批 1024 个 16 kHz 样本，覆盖 64 ms。DMA 每个描述符 5 ms，16 个描述符名义覆盖 80 ms。
- `heap_min` 包含外部内存。`internal_min` 是片内可按字节访问的内存低水位，`internal_largest` 是当前最大连续片内空闲块。实际联网时需观察 Wi-Fi 与 TLS 启用后的余量。

## 现场检查

1. 在 `menuconfig → ClearTone` 设置参数，重新构建并在目标板上更新、重启后生效。麦克风增益 `CT_MIC_GAIN` 默认 30 dB，参考增益 `CT_REF_GAIN` 默认 27 dB，两者允许 0–37，由驱动映射到硬件档位。建议先在 0–30 dB 内按 3 dB 调整。量取两支麦克风中心距后填写 `CT_MIC_DISTANCE_MM`（10–250 mm，默认 40 mm 为待校准值）。
2. 核对启动时的输入格式、模型名和实际 AFE 流程。缺少 Jarvis 模型时会记录错误并跳过采集。分别靠近两支麦克风讲话，检查相应峰值。低音量播放已知素材，观察参考通道是否随播放和静音变化。
3. `mic1`、`mic2`、`ref`、`clean` 是各自最近一帧的绝对峰值（0–32768），前三项来自原始输入，最后一项来自 AFE 输出。两侧有处理延迟，不能用瞬时峰值比计算回声消除量。`clips` 累计三个输入达到 −32768 或 32767 的样本数，`wakes` 累计确认次数。出现 DMA 溢出、短读写或 AFE 错误时先排查时序和负载，再评估录音。
4. 在同一位置和音量下，分别测试安静、纯播放、普通说话和播放中说出唤醒词。记录误触发次数、唤醒成功次数与总尝试次数、削顶增量和停播延迟。打开 `CT_SINGLE_MIC` 后重复相同测试。单麦模式仍计量两个麦克风，只有 MIC1 参与识别。
