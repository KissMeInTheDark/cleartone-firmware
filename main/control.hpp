#pragma once

#include <cstdint>
#include <cstring>
#include <charconv>
#include <algorithm>
#include "stream_policy.hpp"

namespace ct {
/** 设备只接受短小且完整的目标快照，不接收远端 URL 或脚本。 */
struct Target {
    unsigned generation{}, play{}, volume{}, transportRev{}, volumeRev{};
    char id[65]{};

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
