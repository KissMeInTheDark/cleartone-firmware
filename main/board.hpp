#pragma once

#include <cstddef>
#include <cstdint>

namespace ct {
/** 初始化无屏板和共用时钟，保持 DAC 静音。 */
void initBoard();

/** 写入 24 kHz 单声道有符号 PCM16。 */
bool writeSpeaker(const int16_t *mono, size_t samples);

/** 设置 0–100 级输出，0 为静音。 */
void volume(int value);

/** 低三位分别为音量加、暂停、音量减，按下为 1。 */
unsigned buttons();

/** 采集任务就绪后开启 RX，避免模型加载期间积压旧样本。 */
void beginCapture();

/** 读取 frames 个完整四槽帧，发生丢帧时返回 false。 */
bool readCapture(int16_t *slots, size_t frames, unsigned &drops);
} // namespace ct
