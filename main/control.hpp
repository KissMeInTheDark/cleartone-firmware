#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <charconv>
#include <algorithm>
#include "stream_policy.hpp"

namespace ct {
/** 控制任务实际应用的选曲、播放和音量版本。 */
struct SyncVersion {
    unsigned generation{}, transportRev{}, volumeRev{};

    bool operator!=(const SyncVersion &other) const {
        return generation != other.generation || transportRev != other.transportRev || volumeRev != other.volumeRev;
    }

    /** 三个十进制版本各最多十位，另留两个空格和结束符。 */
    void format(char (&text)[33]) const {
        std::snprintf(text, sizeof(text), "%u %u %u", generation, transportRev, volumeRev);
    }
};

/** 旧服务端立即响应时补足 500 ms 周期，新目标只让出一次控制任务的处理时间。 */
struct SyncSchedule {
    static constexpr int periodMs = 500;
    int retryMs = 1000;

    /** 请求耗时只抵扣正常同步周期，失败始终从一秒开始独立退避。 */
    int delayMs(int status, SyncVersion applied, SyncVersion received, int64_t elapsedMs) {
        if (status != 200) {
            const int delay = retryMs;
            retryMs = std::min(4000, retryMs * 2);
            return delay;
        }
        retryMs = 1000;
        if (applied != received) return 30;
        return elapsedMs >= periodMs ? 0 : periodMs - int(elapsedMs);
    }
};

/** 设备只接受短小且完整的目标快照，不接收远端 URL 或脚本。 */
struct Target {
    unsigned generation{}, play{}, volume{}, transportRev{}, volumeRev{};
    char id[65]{};

    SyncVersion version() const { return {generation, transportRev, volumeRev}; }

    bool parse(const char *text) {
        const char *end = text + std::strlen(text);
        for (auto *field : {&generation, &play, &volume, &transportRev, &volumeRev}) {
            auto r = std::from_chars(text, end, *field);
            if (r.ec != std::errc{} || r.ptr == end || *r.ptr != ' ' || *field > INT32_MAX) return false;
            text = r.ptr + 1;
        }
        if (!generation || play > 1 || volume > 60 || !transportRev || !volumeRev) return false;
        if (std::strcmp(text, "-") == 0 && !play) id[0] = 0;
        else if (stream::validId(text)) std::memcpy(id, text, 65);
        else return false;
        return true;
    }
};

/** 音量和播放各自带版本，重复轮询不得撤销用户在设备按键上的选择。 */
struct Controls {
    Target desired{};
    int gain = 0;
    bool paused = true;
    int64_t until = 0;

    bool update(const Target &next) {
        bool changed = desired.generation != next.generation;
        if (changed || desired.transportRev != next.transportRev) paused = !next.play;
        if (desired.volumeRev != next.volumeRev) gain = next.volume;
        desired = next;
        return changed;
    }

    void key(unsigned mask) {
        if (mask & 1) gain = std::min(60, gain + 2);
        if ((mask & 2) && desired.id[0]) paused = !paused;
        if (mask & 4) gain = std::max(0, gain - 2);
    }

    /** 只有明确选中的可播放目标才能打开功放。离线按键和空闲音量同步都不能解除静音。 */
    int speakerGain(int64_t now) const { return desired.id[0] && !hold(now) ? gain : 0; }

    void wake(int64_t now) { until = now + 4000000; }
    bool listening(int64_t now) const { return now < until; }
    bool hold(int64_t now) const { return paused || listening(now); }
};
} // namespace ct
