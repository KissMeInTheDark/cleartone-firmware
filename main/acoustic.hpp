#pragma once

namespace ct {
/** 最近一帧的 PCM 绝对峰值与开机以来累计的输入削顶样本数、唤醒次数。 */
struct Levels {
    int mic1, mic2, ref, clean, clips, wakes;
    unsigned blocks, discarded, drops, readUs, filterUs, feedUs;
};

/** 原子读取采集与 AFE 最近一次上报的数值。 */
Levels levels();

/** 在板级初始化后调用一次。回调在 AFE 任务中运行，不应阻塞。 */
void startAcoustic(void (*onWake)());
} // namespace ct
