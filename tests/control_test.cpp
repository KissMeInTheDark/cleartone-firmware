#include "../main/control.hpp"
#include <cassert>
#include <string>

/** 等待头应只描述控制任务已应用的版本，不能混入本地按键修改后的音量。 */
void testAppliedVersion() {
    ct::Controls control{};
    ct::Target target{};
    char header[33];
    assert(target.parse("7 0 5 13 29 -"));
    assert(control.desired.version() != target.version());
    control.update(target);
    control.key(1);
    control.desired.version().format(header);
    assert(std::string(header) == "7 13 29");
    assert(target.parse("2147483647 0 5 2147483647 2147483647 -"));
    target.version().format(header);
    assert(std::string(header) == "2147483647 2147483647 2147483647");
}

/** 旧服务端立即返回时补足周期，长轮询已等满时直接重订。 */
void testSyncTiming() {
    ct::SyncSchedule schedule{};
    const ct::SyncVersion applied{7, 13, 29};
    assert(schedule.delayMs(200, applied, applied, 0) == 500);
    assert(schedule.delayMs(200, applied, applied, 35) == 465);
    assert(schedule.delayMs(200, applied, applied, 500) == 0);
    assert(schedule.delayMs(200, applied, applied, 520) == 0);
    // 任一版本改变，都只让出一次控制任务的处理时间。
    assert(schedule.delayMs(200, {}, applied, 2) == 30);
    assert(schedule.delayMs(200, applied, {8, 13, 29}, 2) == 30);
    assert(schedule.delayMs(200, applied, {7, 14, 29}, 250) == 30);
    assert(schedule.delayMs(200, applied, {7, 13, 30}, 501) == 30);
}

/** 断线、协议错误和 HTTP 错误共用退避，成功时的短延时不影响下一轮退避。 */
void testSyncBackoff() {
    ct::SyncSchedule schedule{};
    const ct::SyncVersion applied{7, 13, 29};
    assert(schedule.delayMs(0, {}, {}, 0) == 1000);
    assert(schedule.delayMs(-1, {}, {}, 2500) == 2000);
    assert(schedule.delayMs(503, {}, {}, 5) == 4000);
    assert(schedule.delayMs(-2, {}, {}, 5) == 4000);
    assert(schedule.delayMs(200, {}, applied, 5) == 30);
    assert(schedule.delayMs(-1, {}, applied, 2500) == 1000);
    assert(schedule.delayMs(200, applied, applied, 510) == 0);
    assert(schedule.delayMs(503, applied, applied, 5) == 1000);
}

int main() {
    testAppliedVersion();
    testSyncTiming();
    testSyncBackoff();
    ct::Target idle{}, play{}, volume{}, resume{};
    ct::Controls control{};
    const std::string id(64, 'b');
    assert(control.speakerGain(0) == 0);
    control.key(1);
    assert(control.gain == 2 && control.speakerGain(0) == 0);
    assert(idle.parse("1 0 5 1 1 -"));
    assert(control.update(idle) && control.hold(0));
    assert(control.gain == 5 && control.speakerGain(0) == 0);
    assert(play.parse(("2 1 5 2 1 " + id).c_str()));
    assert(control.update(play) && !control.hold(0));
    assert(control.speakerGain(0) == 5);
    control.wake(1);
    assert(control.speakerGain(1) == 0 && control.speakerGain(4000001) == 5);
    assert(control.hold(4000000) && !control.hold(4000001));
    control.key(2);
    control.wake(5000000);
    assert(!control.update(play) && control.hold(9000001));
    assert(volume.parse(("2 1 20 2 2 " + id).c_str()));
    assert(!control.update(volume) && control.gain == 20 && control.paused);
    assert(control.speakerGain(9000001) == 0);
    control.key(4);
    assert(resume.parse(("2 1 20 3 2 " + id).c_str()));
    assert(!control.update(resume) && control.gain == 18 && !control.paused);
    assert(control.speakerGain(9000001) == 18);
    control.wake(10000000);
    assert(control.update(idle) && control.hold(16000000));
    for (auto bad : {"", "1 1 5 1 1 -", "1 0 61 1 1 -", "1 0 2 3 4 ../",
                     "1 0 5 1 -", "99999999999999 0 5 1 1 -", "-1 0 5 1 1 -"}) {
        ct::Target target{};
        assert(!target.parse(bad));
    }
}
