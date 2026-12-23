#pragma once

namespace ct {

/** 一次读取同一首曲目的状态。时间以毫秒计，字符串均为静态常量。 */
struct Playback {
    const char *state;
    const char *error;
    int bufferedMs, playedMs, retries, underruns;
};

/** 在板级音频初始化后调用一次，空闲时也维持扬声器时钟。 */
void startPlayer();

/** 切歌或重播时丢弃上一轮的队列及解码历史，空标识表示停止。 */
void selectTrack(const char *id, unsigned generation);

/** 合并用户暂停与唤醒保持，不中断预取。 */
void setPaused(bool paused);

/** 获取线程安全的播放快照。 */
Playback playback();

} // namespace ct
