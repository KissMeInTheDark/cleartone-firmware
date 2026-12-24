#include "../main/stream_policy.hpp"

#include <array>
#include <cstdlib>
#include <string>

using namespace ct::stream;

namespace {

/** 即使使用发布构建也执行所有检查。 */
void check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "player test failed at line %d\n", line);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expr) check((expr), __LINE__)

/** 离线检测无远端标识，完整走完一圈后必须停止，不干扰下次正常点播。 */
void testOffline() {
    static uint8_t storage[capacity * packetBytes];
    Session s;
    s.prepareSilence(storage, 1);
    CHECK(s.active() && !s.id[0] && s.queue.complete() && s.queue.size() * packetMs == 60000);
    uint8_t frame[packetBytes];
    for (int i = 0; i < capacity; ++i) {
        CHECK(s.queue.ready());
        s.queue.peek(storage, frame);
        CHECK(frame[0] == 0xfb && frame[1] == 0x41 && frame[2] == packetBytes - 5);
        ++s.queue.played;
    }
    CHECK(!s.queue.ready() && s.queue.ended() && !s.queue.underruns);
    s.select(nullptr, 2, 3);
    CHECK(!s.active() && !s.queue.total);
}

/** 验证初始水位、断供计数、恢复水位与不足水位的完整尾部。 */
void testWatermarks() {
    Queue q;
    q.total = 360;
    q.received = 99;
    CHECK(!q.ready() && !q.underruns);
    ++q.received;
    CHECK(q.ready());
    q.played = 99;
    CHECK(q.ready());
    ++q.played;
    CHECK(!q.ready() && !q.ready() && q.underruns == 1);
    q.received += 249;
    CHECK(!q.ready());
    ++q.received;
    CHECK(q.ready());
    q.played = q.received;
    CHECK(!q.ready() && q.underruns == 2);
    q.received = q.total;
    CHECK(q.ready());
    q.played = q.total;
    CHECK(!q.ready() && q.ended() && q.underruns == 2);
    q = {};
    q.total = q.received = 1;
    CHECK(q.ready() && !q.ended());
}

/** 模拟一次预取、低水位补包和耗尽后的再缓冲。让出 CPU 不得影响断点。 */
void testPrefetchPacing() {
    Queue q;
    q.total = capacity;
    int burst = 0;
    for (int i = 1; i <= 111; ++i) {
        q.received = i;
        CHECK(q.shouldYield(burst) == (i == 105 || i == 111));
        CHECK(q.offset() == i * packetBytes);
    }
    CHECK(q.ready());
    q.played = q.received;
    CHECK(!q.ready() && q.underruns == 1);
    for (int i = 1; i <= 255; ++i) {
        ++q.received;
        CHECK(q.shouldYield(burst) == (i == 255));
        CHECK(q.ready() == (i >= 250));
    }

    // 播放消耗后跌回水位以下，只有再次达标的包参与计数。
    ++q.received;
    CHECK(!q.shouldYield(burst));
    q.played += 10;
    CHECK(q.size() == 246 && burst == 1);
    for (int i = 247; i < 254; ++i) {
        ++q.received;
        CHECK(!q.shouldYield(burst));
    }
    ++q.received;
    CHECK(q.size() == 254 && q.shouldYield(burst));
}

/** 使用包序号作为标记，验证满队列背压、多轮回绕和暂停时的断点。 */
void testQueue() {
    std::array<uint8_t, capacity * packetBytes> bytes;
    uint8_t packet[packetBytes] = {};
    Queue q;
    q.total = 3 * capacity + 7;
    while (!q.ended()) {
        while (q.size() < capacity && !q.complete()) {
            std::memcpy(packet, &q.received, sizeof(q.received));
            CHECK(q.push(bytes.data(), packet));
        }
        CHECK(!q.push(bytes.data(), packet));
        const auto offset = q.offset();
        CHECK(offset == q.received * 120);
        CHECK(q.ready());
        q.peek(bytes.data(), packet);
        int sequence;
        std::memcpy(&sequence, packet, sizeof(sequence));
        CHECK(sequence == q.played);
        ++q.played;
        CHECK(offset == q.offset());
    }
    CHECK(q.played == q.total && !q.underruns);
}

/** 模拟同曲重播、控制端重启与停止，旧请求不能继续送入数据。 */
void testSelection() {
    Session s;
    const std::string id(64, 'b');
    s.select(id.c_str(), 7, 100);
    const auto old = s.epoch;
    s.queue.total = 20;
    s.queue.received = 10;
    s.retries = 2;
    s.error = {"read", true};
    CHECK(s.current(old));
    s.select(id.c_str(), 7, 200);
    CHECK(!s.current(old) && s.current(s.epoch));
    CHECK(!s.queue.size() && !s.queue.offset() && !s.retries && !s.error.reason);
    s.error = {"decode"};
    CHECK(!s.current(s.epoch));
    s.select("bad", 8, 300);
    CHECK(s.failed() && !s.id[0]);
    s.select("", 9, 400);
    CHECK(!s.failed() && !s.id[0]);
}

/** 暂停到达时，上一帧可能还在写入 I²S。首次报告已暂停后，进度不得再变化。 */
void testPauseDuringWrite() {
    Session s;
    const std::string id(64, 'a');
    s.select(id.c_str(), 4, 0);
    s.queue.total = 4000;
    s.queue.received = 657;
    s.queue.played = 152;
    const auto epoch = s.epoch;
    CHECK(s.queue.ready() && s.beginWrite(epoch, false));
    CHECK(std::strcmp(s.state(true), "playing") == 0);
    s.finishWrite(epoch, true);
    CHECK(std::strcmp(s.state(true), "paused") == 0 && s.queue.played == 153);
    CHECK(!s.beginWrite(epoch, true) && s.queue.played == 153);

    // 同曲重播后，原先尚在写入的帧不能影响新一轮。
    CHECK(s.beginWrite(epoch, false));
    s.select(id.c_str(), 5, 1);
    s.finishWrite(epoch, true);
    CHECK(std::strcmp(s.state(true), "paused") == 0 && s.queue.played == 0);
    s.queue.total = s.queue.received = 2;
    CHECK(s.queue.ready() && s.beginWrite(s.epoch, false));
    s.finishWrite(s.epoch, false);
    CHECK(std::strcmp(s.state(true), "error") == 0 && s.queue.played == 0);
}

/** 只接受当前实体的完整剩余区间，失败响应不得改变总包数。 */
void testResponse() {
    const std::string id(64, 'a');
    CHECK(validId(id.c_str()) && !validId(nullptr) && !validId(""));
    CHECK(!validId((id + "1").c_str()) && !validId(("F" + id.substr(1)).c_str()));
    int total = 0;
    CHECK(validate(200, 0, false, true, nullptr, 0, total).reason);
    CHECK(validate(200, 239, false, true, nullptr, 0, total).reason);
    CHECK(validate(200, 240, true, true, nullptr, 0, total).reason);
    CHECK(validate(200, INT64_MAX, false, true, nullptr, 0, total).reason);
    CHECK(validate(206, 240, false, true, "bytes 0-239/240", 0, total).reason);
    CHECK(!total);
    CHECK(!validate(200, 360, false, true, nullptr, 0, total).reason && total == 3);
    CHECK(validate(200, 480, false, true, nullptr, 0, total).reason);
    CHECK(validate(200, 360, false, true, nullptr, 120, total).reason);
    CHECK(validate(206, 240, false, true, nullptr, 120, total).reason);
    CHECK(validate(206, 240, false, false, "bytes 120-359/360", 120, total).reason);
    CHECK(validate(206, 240, false, true, "bytes 121-359/360", 120, total).reason);
    CHECK(validate(206, 240, false, true, "bytes 120-359/360x", 120, total).reason);
    CHECK(validate(206, 120, false, true, "bytes 120-239/240", 120, total).reason);
    CHECK(!validate(206, 240, false, true, "bytes 120-359/360", 120, total).reason);
    for (int code : {301, 307, 400, 401, 403, 404, 410, 416}) {
        auto result = validate(code, 0, false, false, nullptr, 120, total);
        CHECK(result.reason && !result.retry);
    }
    for (int code : {408, 425, 429, 500, 503}) {
        auto result = validate(code, 0, false, false, nullptr, 120, total);
        CHECK(result.reason && result.retry);
    }
    CHECK(total == 3);
}
} // namespace

int main() {
    testOffline();
    testWatermarks();
    testPrefetchPacing();
    testQueue();
    testSelection();
    testPauseDuringWrite();
    testResponse();
    std::puts("Player policy OK: watermarks, queue wrap, selection, resume, HTTP errors");
}
