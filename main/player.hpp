#pragma once

namespace ct {

/** 一次读取同一首曲目的状态。时间以毫秒计，字符串均为静态常量。 */
struct Playback {
    const char *state;
    const char *error;
    int bufferedMs, playedMs, retries, underruns;
};

/** 无网络配置时运行一次静音自检，正常联网时等待点播。 */
void startPlayer(bool configured);

/** 切歌或重播时丢弃上一轮的队列及解码历史，空标识表示停止。 */
void selectTrack(const char *id, unsigned generation);

/** 合并用户暂停与唤醒保持，不中断预取。 */
void setPaused(bool paused);

/** 获取线程安全的播放快照。 */
Playback playback();

} // namespace ct
