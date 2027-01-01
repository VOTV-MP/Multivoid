// coop/dev/furfur_drill_every.cpp -- the Furfur drill's arm with a second guest (every): guest 2 sees guest 1's Furfur
// and its eyes, its own looks change nothing, it rejoins, and guest 1 dies and leaves.

#include "furfur_drill_host.h"

#include "ue_wrap/actors/furfur.h"

namespace coop::dev::furfur_drill::detail {
namespace {

namespace F = ue_wrap::furfur;

constexpr const char* kWentFaced = "it went while guest 1 faced it";
constexpr const char* kWentGuest2 = "it went when guest 2 turned away";

// Guest 2's judgement of its copy, once it has walked near: true once it is in and the arm goes on.
bool JudgeGuest2(Host& h) {
    uint32_t got = 0;
    if (h.ticks == 1) Order(h, Cmd::NearLook, 2);
    if (View(h).vanishes > h.vanishes0 && !Answered(2, got)) {
        bool lastSeen = false;
        if (Answers(h, &lastSeen) > 0 && lastSeen) {
            Retake(h, kWentFaced, 1);
            return false;
        }
    }
    if (!Answered(2, got)) {
        Late(h, "guest 2's look at its copy", 2 * kBoundMs);
        return false;
    }
    if (got == 0) Fail("the animation looks at guest 2's own player");
    else if (got == 2) Fail("guest 2's copy is not shown");
    else if (got != 1) Invalid("guest 2 stands too near guest 1 to tell whose eyes the copy's are");
    else return true;
    return false;
}

}  // namespace

void EveryArm(Host& h) {
    void* const f = Furfur(h);
    uint32_t got = 0;
    if (h.step > 1 && !f) {
        Invalid("the drill's Furfur is gone");
        return;
    }
    switch (h.step) {
    case 0:
        if (Hellos(1) == 0 || Hellos(2) == 0) { Late(h, "both guests' worlds", kBootMs); return; }
        Next(h, 1);
        return;
    case 1:
        if (Setup(h, 1, false)) Next(h, 2);
        return;
    case 2:
        if (JudgeGuest2(h)) Next(h, 3);
        return;
    case 3:
        if (h.ticks == 1) Order(h, Cmd::Away, 2);
        if (View(h).vanishes > h.vanishes0) { Retake(h, kWentGuest2, 1); return; }
        if (!Answered(2, got)) { Late(h, "guest 2's turn away"); return; }
        h.answers0 = Answers(h);
        Next(h, 4);
        return;
    case 4: {
        const int r = Keeps(h);
        if (r < 0) { Retake(h, kWentGuest2, 1); return; }
        if (r == 0) { Late(h, "30 `sens` answers after guest 2 turned away"); return; }
        h.count0 = static_cast<uint32_t>(Hellos(2));
        Fact("rejoin now");  // the rig kills guest 2 on this line and boots it again
        Next(h, 5);
        return;
    }
    case 5:
        if (static_cast<uint32_t>(Hellos(2)) <= h.count0) { Late(h, "guest 2's rejoin", kBootMs); return; }
        h.setup = 0;
        if (View(h).shown) {
            Order(h, Cmd::Copy, 2);
            Next(h, 7);
        } else {
            Fact("it ended while guest 2 was away: shown again for the rejoined guest");
            Next(h, 6);
        }
        return;
    case 6:
        if (!Setup(h, 1, false)) return;
        Order(h, Cmd::Copy, 2);
        Next(h, 7);
        return;
    case 7:
        if (!Answered(2, got)) {
            bool lastSeen = false;
            if (View(h).vanishes > h.vanishes0 && Answers(h, &lastSeen) > 0 && lastSeen) {
                h.setup = 0;
                Next(h, 6);
            } else Late(h, "guest 2's copy after its rejoin");
            return;
        }
        if (got != 1) { Fail("guest 2's copy did not show after its rejoin"); return; }
        h.vanishes0 = View(h).vanishes;
        Order(h, Cmd::Kill, 1);
        Next(h, 8);
        return;
    case 8:
        if (!Answered(1, got)) { Late(h, "guest 1's death and revival", 2 * kBoundMs); return; }
        Next(h, 9);
        return;
    case 9: {
        if (h.ticks < 60) return;
        const auto v = View(h);
        if (v.vanishes == h.vanishes0) { Fail("guest 1's death did not end it"); return; }
        if (v.vanishes != h.vanishes0 + 1) { Fail("%u `disappear`s for one death", v.vanishes - h.vanishes0); return; }
        Fact("guest 1's death ended it once, seen=%d", v.lastSeen ? 1 : 0);
        h.setup = 0;
        Next(h, 10);
        return;
    }
    case 10:
        if (Setup(h, 1, false)) Next(h, 11);
        return;
    case 11: {
        const int r = Keeps(h);
        if (r < 0) { Retake(h, kWentFaced, 10); return; }
        if (r == 0) { Late(h, "30 `sens` answers with guest 1 facing it"); return; }
        h.vanishes0 = View(h).vanishes;
        if (!Kick(1)) { Invalid("guest 1 could not be made to leave"); return; }
        Next(h, 12);
        return;
    }
    case 12:
        if (View(h).vanishes == h.vanishes0) { Late(h, "its end once guest 1 left"); return; }
        F::SetRadius(f, h.radius);
        h.appears0 = View(h).appears;
        Next(h, 13);
        return;
    case 13: {
        const auto v = View(h);
        if (v.appears <= h.appears0 || !v.shown) { Late(h, "its next showing"); return; }
        if (v.slot == 1) Fail("the next one haunts the player who left");
        else Pass("guest 2 saw it and its eyes followed guest 1, it kept through guest 2's turn and showed to its "
                  "rejoin; guest 1's death and leave each ended it, and the next haunts slot %u", v.slot);
        return;
    }
    default:
        return;
    }
}

}  // namespace coop::dev::furfur_drill::detail
