#include "../main/resample.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

/** 统计稳态误差，通带对照包含 FIR 群延迟，阻带对照为零。 */
static double relativeError(int hz, bool pass) {
    constexpr double pi = 3.14159265358979323846;
    const double omega = 2 * pi * hz / 24000;
    ct::Resample24To16 converter;
    double energy = 0;
    for (int n = 0; n < 24240; n += 3) {
        int16_t input[3], output[2];
        for (int i = 0; i < 3; ++i) {
            input[i] = std::lround(16000 * std::cos(omega * (n + i)));
        }
        converter.process(input[0], input[1], input[2], output[0], output[1]);
        if (n < 240) continue;
        for (int i = 0; i < 2; ++i) {
            const double expected = pass ? std::cos(omega * (n + i * 1.5 - 31.75)) : 0;
            const double error = output[i] / 16000.0 - expected;
            energy += error * error;
        }
    }
    return std::sqrt(energy / 8000);
}

/** 校验两相直流增益、幅相误差和混叠抑制，不依赖设备或外部测试库。 */
int main() {
    for (int value : {-32768, -1, 0, 1, 32767}) {
        ct::Resample24To16 converter;
        int16_t a, b;
        for (int i = 0; i < 32; ++i) converter.process(value, value, value, a, b);
        if (a != value || b != value) return EXIT_FAILURE;
    }
    double pass = 0, stop = 0;
    for (int f = 100; f <= 6000; f += 100) pass = std::max(pass, relativeError(f, true));
    for (int f = 8000; f <= 12000; f += 100) stop = std::max(stop, relativeError(f, false));
    std::printf("Worst relative RMS error: pass %.7f, stop %.7f\n", pass, stop);
    return pass < 0.001 && stop < 0.001 ? EXIT_SUCCESS : EXIT_FAILURE;
}
