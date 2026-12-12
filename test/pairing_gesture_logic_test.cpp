#include <cassert>
#include "cg/pairing_gesture_logic.h"

int main()
{
    using namespace CGPairingGesture;
    RtcState s{};
    assert(!recordBoot(s, 1000));
    assert(s.bootCount == 1);
    assert(!recordBoot(s, 100000));
    assert(s.bootCount == 2);
    assert(recordBoot(s, 200000));
    assert(s.bootCount == 3);

    // A reset outside the window starts a new sequence.
    assert(!recordBoot(s, 600001));
    assert(s.bootCount == 1);

    // Counter wrap is handled using unsigned subtraction.
    s = {};
    assert(!recordBoot(s, 0xFFFFFF00UL));
    assert(!recordBoot(s, 0x00000100UL));
    assert(s.bootCount == 2);

    // Corrupt state cannot count toward a gesture.
    s.checksum ^= 1;
    assert(!recordBoot(s, 0x00000200UL));
    assert(s.bootCount == 1);
    return 0;
}
