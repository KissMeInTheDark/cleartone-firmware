#pragma once

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace ct::stream {

constexpr int packetBytes = 120;
constexpr int packetMs = 20;
constexpr int samples = 480;
constexpr int capacity = 60000 / packetMs;
constexpr int startup = 2000 / packetMs;
constexpr int recovery = 5000 / packetMs;

/** 仅允许内容标识作为 URL 的最后一段。 */
inline bool validId(const char *id) {
    return id && std::strlen(id) == 64 && std::strspn(id, "0123456789abcdef") == 64;
}

/** 使用单调递增的包序号，多次绕回后仍能定位断点。 */
struct Queue {
    int total = 0;
    int received = 0;
    int played = 0;
    int underruns = 0;
    bool playing = false;

    int size() const { return received - played; }
    bool complete() const { return total > 0 && received == total; }
    bool ended() const { return complete() && !size(); }
    int64_t offset() const { return int64_t(received) * packetBytes; }

    int threshold() const { return underruns ? recovery : startup; }

    /** 每次请求独立计数。低水位时全速补包，水位充足后每 6 包让出一次 CPU。 */
    bool shouldYield(int &burst) const {
        if (size() < threshold() || ++burst < 6) return false;
        burst = 0;
        return true;
    }

    /** 只有收到整包才推进断点，已播位置不影响下载偏移。 */
    bool push(uint8_t *storage, const uint8_t *packet) {
        if (size() >= capacity || received >= total) return false;
        std::memcpy(storage + (received % capacity) * packetBytes, packet, packetBytes);
        ++received;
        return true;
    }

    /** 只在输出任务需要新包时检查水位，尾部完整时可直接播完。 */
    bool ready() {
        if (!size()) {
            if (playing && !complete()) ++underruns;
            playing = false;
        } else if (complete() || size() >= threshold()) {
            playing = true;
        }
        return playing;
    }

    /** 先复制，待扬声器写入成功再释放槽位。 */
    void peek(const uint8_t *storage, uint8_t *packet) const {
        std::memcpy(packet, storage + (played % capacity) * packetBytes, packetBytes);
    }
};

/** 非空原因用于诊断，只有临时错误才应自动重连。 */
struct Result {
    const char *reason = nullptr;
    bool retry = false;
};

/** 一次播放的共享状态。仅在锁内复制小块数据，网络、解码和 DMA 均在锁外。 */
struct Session {
    unsigned epoch = 0;
    unsigned generation = 0;
    char id[65] = {};
    int64_t selectedUs = 0;
    Queue queue;
    int retries = 0;
    Result error;
    bool writing = false;

    /** 用本地序号隔离重播及远端代次重复，不依赖服务端计数连续。 */
    void select(const char *track, unsigned nextGeneration, int64_t nowUs) {
        const unsigned next = epoch + 1;
        *this = {};
        epoch = next;
        generation = nextGeneration;
        selectedUs = nowUs;
        if (track && track[0]) {
            if (validId(track)) std::memcpy(id, track, sizeof(id));
            else error = {"invalid_id"};
        }
    }

    /** 无网络配置时将一整圈静音 Opus 帧交给同一个解码器，始终不设置远程曲目标识。 */
    void prepareSilence(uint8_t *storage, int64_t nowUs) {
        // RFC 6716 §3.2.5，20 ms 单声道静音帧，Code 3 单帧填充到定长包。
        constexpr uint8_t silence[packetBytes] = {0xfb, 0x41, packetBytes - 5, 0xff, 0xfe};
        select(nullptr, 0, nowUs);
        queue.total = capacity;
        while (queue.push(storage, silence)) {}
    }

    /** 在释放队列锁前标记本次输出，暂停不能抢先确认尚未提交的最后一帧。 */
    bool beginWrite(unsigned ticket, bool paused) {
        if (paused || !current(ticket)) return false;
        writing = true;
        return true;
    }

    /** 只结算本轮的写入。返回值表示首次成功提交，供起播计时使用。 */
    bool finishWrite(unsigned ticket, bool ok) {
        if (ticket != epoch || !writing) return false;
        writing = false;
        if (failed()) return false;
        if (!ok) {
            error = {"speaker"};
            return false;
        }
        return queue.played++ == 0;
    }

    /** 暂停请求立即阻止下一帧，已开始的写入结束后才上报稳定的暂停位置。 */
    const char *state(bool paused) const {
        if (failed()) return "error";
        if (!active()) return "idle";
        if (queue.ended()) return "ended";
        if (paused && !writing) return "paused";
        return queue.playing ? "playing" : "buffering";
    }

    bool active() const { return id[0] || queue.total; }
    bool failed() const { return error.reason && !error.retry; }
    bool current(unsigned ticket) const { return ticket == epoch && !failed(); }
};

/** 校验首取或续传响应。相同实体的总长度在整次播放中保持不变。 */
inline Result validate(int status, int64_t length, bool chunked, bool etagMatches,
                       const char *contentRange, int64_t offset, int &total) {
    if (status == 408 || status == 425 || status == 429 || (status >= 500 && status < 600))
        return {"server_busy", true};
    if (status == 401 || status == 403) return {"unauthorized"};
    if (status == 404 || status == 410) return {"not_found"};
    if (status >= 300 && status < 400) return {"redirect"};
    if (status == 416 || (offset && status == 200)) return {"range"};
    if (status != (offset ? 206 : 200)) return {"http_status"};
    if (!etagMatches) return {"etag"};
    // 限制总时长，保证 playedMs 在 int 范围内。
    constexpr int64_t limit = int64_t(INT_MAX / packetMs) * packetBytes;
    if (chunked || length <= 0 || length > limit - offset || length % packetBytes)
        return {"length"};
    const int64_t bytes = offset + length;
    if (total && int64_t(total) * packetBytes != bytes) return {"length"};
    if (offset) {
        char expected[80];
        std::snprintf(expected, sizeof(expected), "bytes %lld-%lld/%lld",
                      (long long)offset, (long long)(bytes - 1), (long long)bytes);
        if (!contentRange || std::strcmp(contentRange, expected)) return {"range"};
    } else if (contentRange) {
        return {"range"};
    }
    total = int(bytes / packetBytes);
    return {};
}

} // namespace ct::stream
