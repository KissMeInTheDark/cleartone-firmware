#pragma once

#include <algorithm>
#include <cstdint>

namespace ct {
/** 单路 24 → 16 kHz 流式低通重采样。每路独立保留历史，按相同帧号推进。 */
class Resample24To16 {
public:
    /** 每 3 个输入产生 2 个输出，允许跨块连续调用。 */
    void process(int16_t a, int16_t b, int16_t c, int16_t &first, int16_t &second) {
        push(a);
        first = filter<false>();
        push(b);
        second = filter<true>();
        push(c);
    }

private:
    // 48 kHz 上采样域的 128 点对称 Blackman 窗 sinc，截止 7 kHz。
    // 偶相 Q14 系数和为 16384，奇相为偶相倒序，绝对值和 31650 保证 int32 累加安全。
    static constexpr int16_t even[64] = {
        0, 0, -1, 1, 2, -4, 0, 10, -7, -15, 23, 12, -46, 12, 67, -61,
        -64, 133, 11, -203, 111, 226, -301, -140, 526, -125, -712, 661, 730, -1742, -193, 6805,
        9221, 3117, -1888, -494, 1138, -173, -639, 383, 266, -376, -22, 269, -101, -142, 129, 41,
        -103, 16, 60, -35, -23, 30, 2, -17, 6, 7, -5, -1, 2, 0, 0, 0
    };
    int16_t history[128]{};
    unsigned pos = 0;

    /** 镜像一份环形缓冲，内层卷积始终连续访问。 */
    void push(int16_t value) {
        pos = (pos - 1) & 63;
        history[pos] = history[pos + 64] = value;
    }

    /** 以最近输入为起点，选择输出相位并做舍入、饱和处理。 */
    template<bool odd>
    int16_t filter() const {
        int32_t sum = 0;
        for (unsigned i = 0; i < 64; ++i) {
            sum += history[pos + i] * even[odd ? 63 - i : i];
        }
        return static_cast<int16_t>(std::clamp<int32_t>((sum + 8192) >> 14, -32768, 32767));
    }
};
} // namespace ct
