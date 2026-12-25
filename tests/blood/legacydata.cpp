// c++ -std=c++14 tests/blood/legacydata.cpp -o /tmp/nnb-blood-legacy
#include "../../source/blood/src/legacydata.h"
#include <cassert>

int main()
{
    using namespace BloodLegacy;
    for (int id = 0; id <= 124; ++id)
        assert(weapon(id) >= 0 && weapon(id) < 118);
    assert(weapon(81) == 81 && weapon(82) == 74 && weapon(85) == 78);
    assert(weapon(88) == 81 && weapon(89) == 82 && weapon(124) == 117);
    assert(duration(13, 15) == 55 && duration(13, 40) == 40);
    int const local[] = {30, 60, 48, 165, 16, 32, 30};
    for (int id = 82; id <= 88; ++id)
    {
        int const ticks = local[id-82];
        int last = -1, shots = 0;
        for (int t = 0; t < duration(id, ticks); ++t)
        {
            int const frame = pose(id, t, ticks);
            assert(frame >= last && frame < ticks);
            last = frame;
            if (t % 4) continue;
            int const trigger = dualTrigger(id, t-4, t);
            if (!trigger) continue;
            if (id == 84) assert(trigger == 2 + shots % 2);
            if (id == 85) assert(trigger == 5 + shots && t == 152 + 4*shots);
            if (id == 86) assert(trigger == 1);
            ++shots;
        }
        assert(shots == (id == 84 ? 8 : id == 85 ? 2 : id == 86 ? 4 : 0));
    }

    // Effects 42..67 in the old file occupy IDs also used by later actors.
    assert(sequence(42) == 4099 && sequence(4099) == 259);
    assert(sequence(67) == 4125 && sequence(68) == 68);
    assert(sequence(4096+16) == 802 && sequence(11520+17) == 801);
    assert(sequence(8192) == 517 && sequence(8704+8) == 550);
    assert(sequence(10496+8) == 680 && sequence(10752+8) == 680);
    assert(sequence(12032) == 752 && sequence(12032+16) == 769);
    assert(sequence(12032+18) == 771 && sequence(12032+19) == 12051);
    assert(sequence(12800) == 12800 && sequence(65000) == 65000);
}
