#include "../main/control.hpp"
#include <cassert>
#include <string>

int main() {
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
