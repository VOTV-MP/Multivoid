// harness/autotest/autotest_spawner_roll_eyes.cpp -- TEST-ONLY: the spawner roll drill's eyes arm.
//
// On each peer in turn, at night from day 4: the eye ticker is ticked until it begins an eye, the lane must hold a
// record of it at once, and the other peer must get a copy under that owner and number. A count of eyer_C would be
// filled by the other peer's copies, so none is taken.

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"
#include "spawner_roll_drill.h"  // co-located private header

#include "coop/creatures/owner_entity_sync.h"
#include "coop/dev/set_clock.h"
#include "coop/player/players_registry.h"

#include <cstdint>
#include <sstream>
#include <string>

namespace harness::autotest::spawner_roll {
namespace {

namespace OE = coop::owner_entity_sync;
namespace PS = harness::autotest::peer_signal;

// The ticker asks for day number 4 or later, and the clock speaks the number one higher.
constexpr int kEyeDayShown = 5;

bool Night() {
    int hour = 0, minute = 0, day = 0;
    float frac = 0.f;
    return coop::dev::set_clock::ReadCurrent(hour, minute, day, frac) && day >= kEyeDayShown &&
           (hour >= 20 || hour <= 4);
}

// The other peer's eyes, named by `mark`, stand here as a copy.
bool See(const char* mark) {
    int slot = 0;
    uint16_t seq = 0;
    if (!AwaitEyes(mark, slot, seq)) return false;
    if (!WaitWorld("the copy of the other peer's eyes", 60,
                   [&] { return OE::dev::MirrorActor(slot, seq) != nullptr; }))
        return false;
    return Check(true, "the other peer's eyes stand here as a copy");
}

}  // namespace

void SetEyeNight() {
    OnGameThread([] { coop::dev::set_clock::SetClock(kEyeDayShown, 23, 0); });
}

bool OwnEye(const char* mark, Roll& eye) {
    if (!WaitWorld("night from day 4 on this peer's clock", 60, [] { return Night(); })) return false;
    if (!TakeRoll(Spawner::Eyes, eye)) return false;
    uint16_t seq = 0;
    int slot = 0;
    bool live = false;
    OnGameThread([&] {
        void* const a = eye.actor.Get();
        if (!a) return;
        live = true;
        seq = OE::dev::OwnedSeq(a);
        slot = coop::players::Registry::Get().LocalPeerId();
    });
    if (!live) {
        Invalid("the eyes this peer's ticker bore were gone before the lane was asked about them");
        return false;
    }
    if (!Check(seq != 0, "the lane records the eyes this peer's own ticker bore")) return false;
    PS::Mark(mark, std::to_string(slot) + " " + std::to_string(seq));
    return true;
}

bool AwaitEyes(const char* mark, int& slot, uint16_t& seq) {
    std::string text;
    if (!AwaitPeer(mark, text)) return false;
    std::istringstream in(text);
    unsigned number = 0;
    if (!(in >> slot >> number)) {
        Invalid("the other peer's word of its eyes did not read: '%s'", text.c_str());
        return false;
    }
    seq = static_cast<uint16_t>(number);
    return true;
}

bool EyesArm() {
    Roll eye;
    if (!IsClientRole()) {
        SetEyeNight();
        if (!OwnEye("roll-eye-host", eye) || !AwaitPeer("roll-eye-host-seen")) return false;
        PS::Mark("roll-eye-turn");
        return See("roll-eye-client");
    }
    if (!See("roll-eye-host")) return false;
    PS::Mark("roll-eye-host-seen");
    if (!AwaitPeer("roll-eye-turn")) return false;
    return OwnEye("roll-eye-client", eye);
}

}  // namespace harness::autotest::spawner_roll
