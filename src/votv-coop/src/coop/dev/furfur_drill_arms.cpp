// coop/dev/furfur_drill_arms.cpp -- the Furfur drill's arms with one guest (seen, own, last) and with none (alone).
// Each is a tick of its steps on the host; a step ends on an event, and a bound says only INVALID.

#include "furfur_drill_host.h"

#include "coop/creatures/furfur_dream.h"
#include "coop/creatures/furfur_gaze.h"
#include "coop/creatures/furfur_haunt.h"
#include "coop/creatures/served_player.h"
#include "coop/dev/director/director.h"
#include "coop/dev/furfur_red.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <cmath>

namespace coop::dev::furfur_drill::detail {
namespace {

namespace F = ue_wrap::furfur;
namespace GZ = coop::furfur_gaze;
namespace SP = coop::served_player;

constexpr const char* kWentFaced = "it went while guest 1 faced it";
constexpr const char* kWentTurned = "it went when the host turned away with the cover line whole";

// How far the host stands from it.
bool FromHost(void* f, float& cm) {
    ue_wrap::FVector who{}, where{};
    if (!PlayerAt(0, who) || !ue_wrap::engine::TryGetActorLocation(f, where)) return false;
    const float dx = who.X - where.X, dy = who.Y - where.Y, dz = who.Z - where.Z;
    cm = std::sqrt(dx * dx + dy * dy + dz * dz);
    return true;
}

// radius.X past the host's own distance, so that only the host's view keeps a Furfur that haunts it.
bool RaisePastHost(void* f) {
    float d = 0.f;
    return FromHost(f, d) && Reach(f, d + 1000.f, (std::max)(d + 1500.f, kRadiusFar));
}

// The own arm's showing went before its timer was written: the same steps again.
void OwnAgain(Host& h) {
    if (++h.retakes > kRetakes) {
        Invalid("the host's showing ended %d times before its timer was written", h.retakes);
        return;
    }
    if (!LetMove(h, 0)) { Invalid("the drill's Furfur could not be put back beside the host"); return; }
    h.appears0 = View(h).appears;
    Next(h, 2);
}

}  // namespace

void SeenArm(Host& h) {
    const bool gazeOff = coop::dev::furfur_red::Is(coop::dev::furfur_red::Red::GazeOff);
    void* const f = Furfur(h);
    uint32_t got = 0;
    switch (h.step) {
    case 0:
        if (!Here(1)) { Late(h, "guest 1's world", kBootMs); return; }
        Order(h, Cmd::Base, 1);
        Next(h, 1);
        return;
    case 1:
        if (!Answered(1, got)) { Late(h, "guest 1's counts"); return; }
        Next(h, 2);
        return;
    case 2:
        if (Setup(h, 1, gazeOff)) Next(h, 3);
        return;
    case 3: {
        const int r = Keeps(h);
        if (r < 0) Retake(h, kWentFaced, 2);
        else if (r > 0) {
            if (h.walk) coop::director::CancelBackgroundWalk(*h.walk);  // one a retake left behind
            h.walk.reset();
            Next(h, 4);
        } else Late(h, "30 `sens` answers with guest 1 facing it");
        return;
    }
    case 4:  // a) the host's player, near, with a free line
        if (gazeOff) Face(f);
        if (View(h).vanishes > h.vanishes0) { Retake(h, kWentFaced, 2); return; }
        if (!h.walk) h.walk = WalkNear(f);
        if (!h.walk) { Invalid("no walk to it could start"); return; }
        if (h.walk->state.load() == 2) { Invalid("no walk to within 5 m of it"); return; }
        if (h.walk->state.load() == 1) Next(h, 5);
        else Late(h, "the walk to it");
        return;
    case 5:
        Face(f);
        if (View(h).vanishes > h.vanishes0) { Retake(h, kWentFaced, 2); return; }
        if (!Rendered(f)) { Late(h, "the host's view of it from near"); return; }
        Fact("the host's own rendered read is true");
        Next(h, 6);
        return;
    case 6:
        TurnAway(f);
        if (View(h).vanishes > h.vanishes0) { Retake(h, kWentTurned, 2); return; }
        if (h.ticks <= 5 || Rendered(f)) { Late(h, "the host's view of it to end"); return; }
        Fact("the host's own rendered read is false");
        h.answers0 = Answers(h);
        Next(h, 7);
        return;
    case 7:
        TurnAway(f);
        if (View(h).vanishes > h.vanishes0) { Retake(h, kWentTurned, 2); return; }
        if (Answers(h) < h.answers0 + kKeeps) { Late(h, "30 `sens` answers with the host turned away"); return; }
        Fact("a) it keeps with the host turned away");
        h.dreamers0 = CountDreamers();  // b)
        h.vanishes0 = View(h).vanishes;
        Next(h, 8);
        return;
    case 8:
        if (View(h).vanishes == h.vanishes0) {
            F::EndShowing(f);
            Late(h, "its end by its own timer");
            return;
        }
        Next(h, 9);
        return;
    case 9: {
        if (h.ticks < 30) return;
        const auto v = View(h);
        if (CountDreamers() > h.dreamers0) Fail("a dreamer stands on the host");
        else if (v.vanishes != h.vanishes0 + 1) Fail("%u `disappear`s for one end", v.vanishes - h.vanishes0);
        else if (!v.lastSeen) Fail("its end in guest 1's sight was not seen");
        else {
            Order(h, Cmd::Dream, 1);
            Next(h, 10);
        }
        return;
    }
    case 10:
        if (!Answered(1, got)) { Late(h, "guest 1's nightmare"); return; }
        if (got != 1) Fail("guest 1's next nightmare is not the Furfur's");
        else if (coop::furfur_dream::TakeDream()) Fail("the host's next nightmare is the Furfur's");
        else {
            Fact("b) seen in guest 1's sight: its nightmare alone, and no dreamer");
            h.setup = 0;  // c)
            Next(h, 11);
        }
        return;
    case 11:
        if (Setup(h, 1, false)) Next(h, 12);
        return;
    case 12: {
        const int r = Keeps(h);
        if (r < 0) Retake(h, kWentFaced, 11);
        else if (r > 0) {
            Order(h, Cmd::Away, 1);
            h.flag = false;
            Next(h, 13);
        } else Late(h, "30 `sens` answers with guest 1 facing it");
        return;
    }
    case 13: {  // c) no retake from here: the line must be whole when guest 1 turns away
        const auto v = View(h);
        const bool replied = Answered(1, got);
        if (v.vanishes > h.vanishes0) {
            bool lastSeen = false;
            Answers(h, &lastSeen);
            if (lastSeen) Invalid("c: its own cover line ended it");
            else if (v.lastSeen) Fail("it says guest 1 saw its end, though guest 1 turned away");
            else if (replied) {
                Order(h, Cmd::Dream, 1);
                Next(h, 14);
            } else Late(h, "guest 1's answer that it turned away");
            return;
        }
        bool lastSeen = true;  // the view is remembered a moment: only from its first false answer does it count
        if (replied && !h.flag && Answers(h, &lastSeen) > 0 && !lastSeen) {
            h.flag = true;
            h.answers0 = Answers(h);
        }
        if (h.flag && Answers(h) >= h.answers0 + 2 * kKeeps) Fail("guest 1 turned away and it stayed");
        else Late(h, "its end once guest 1 turned away");
        return;
    }
    case 14:
        if (!Answered(1, got)) { Late(h, "guest 1's nightmare"); return; }
        if (got != 0) Fail("guest 1 has a nightmare after it turned away");
        else if (CountDreamers() > h.dreamers0) Fail("a dreamer stands on the host");
        else Pass("guest 1's view keeps it; its end in sight is guest 1's nightmare alone; out of sight, nobody's");
        return;
    default:
        return;
    }
}

void OwnArm(Host& h) {
    void* const f = Furfur(h);
    uint32_t got = 0;
    if (h.step > 1 && !f) {
        Invalid("the drill's Furfur is gone");
        return;
    }
    switch (h.step) {
    case 0:
        if (!Here(1)) { Late(h, "guest 1's world", kBootMs); return; }
        Order(h, Cmd::Base, 1);
        Next(h, 1);
        return;
    case 1:
        if (!Answered(1, got)) { Late(h, "guest 1's counts"); return; }
        if (!Spawn(h, 0)) { Invalid("no Furfur could be born beside the host"); return; }
        Quiet(h);
        coop::furfur_haunt::DevHaunt(Furfur(h), 0);
        h.appears0 = 0;
        Next(h, 2);
        return;
    case 2: {
        const auto v = View(h);
        if (v.appears > h.appears0 && v.shown) Next(h, 3);
        else Late(h, "its own `move` to place it behind cover");
        return;
    }
    case 3:
        Face(f);
        if (!View(h).shown) { OwnAgain(h); return; }
        if (!Rendered(f)) { Late(h, "the host's view of it"); return; }
        if (!RaisePastHost(f)) { Invalid("its radius could not be raised"); return; }
        h.count0 = 0;
        h.vanishes0 = View(h).vanishes;
        Next(h, 4);
        return;
    case 4:
        Face(f);
        if (View(h).vanishes > h.vanishes0) { OwnAgain(h); return; }
        if (Rendered(f)) ++h.count0;
        if (h.count0 < kKeeps) { Late(h, "30 rendered frames of it"); return; }
        h.dreamers0 = CountDreamers();
        Next(h, 5);
        return;
    case 5:
        Face(f);
        if (View(h).vanishes == h.vanishes0) {
            F::EndShowing(f);
            Late(h, "its end by its own timer");
            return;
        }
        Next(h, 6);
        return;
    case 6:
        Face(f);
        if (h.ticks < 30) return;
        if (CountDreamers() <= h.dreamers0) { Invalid("the host's end in its own sight bore no dreamer"); return; }
        Order(h, Cmd::Report, 1);
        Next(h, 7);
        return;
    case 7:
        if (!Answered(1, got)) { Late(h, "guest 1's report of the vanishing and its bones"); return; }
        if ((got & 3) != 0) Fail("the guest has the host's dreamer");
        else Pass("the host's dreamer stands on the host alone");
        return;
    default:
        return;
    }
}

void LastArm(Host& h) {
    void* const f = Furfur(h);
    if (h.step > 1 && !f) {
        Invalid("the drill's Furfur is gone");
        return;
    }
    switch (h.step) {
    case 0:
        if (!Here(1)) { Late(h, "guest 1's world", kBootMs); return; }
        Next(h, 1);
        return;
    case 1:
        if (Setup(h, 1, false)) Next(h, 2);
        return;
    case 2: {
        const int r = Keeps(h);
        if (r < 0) Retake(h, kWentFaced, 1);
        else if (r == 0) Late(h, "30 `sens` answers with guest 1 facing it");
        else {
            // radius.X below the host's distance: after the leave the camera read is the host's, past it, so the
            // graph keeps the showing and only letting go ends it.
            float d = 0.f;
            if (!FromHost(f, d) || !Reach(f, d * 0.5f, kRadiusFar)) {
                Invalid("its radius could not be drawn in");
                return;
            }
            h.dreamers0 = CountDreamers();
            h.vanishes0 = View(h).vanishes;
            h.count0 = View(h).letGos;
            h.flag = false;
            TurnAway(f);
            if (!Kick(1)) { Invalid("guest 1 could not be made to leave"); return; }
            Next(h, 3);
        }
        return;
    }
    case 3: {
        TurnAway(f);
        const auto v = View(h);
        if (v.vanishes > h.vanishes0) {
            if (v.letGos == h.count0) Invalid("its own cover line ended it: letting go was not tried");
            else Next(h, 4);
            return;
        }
        ue_wrap::FVector who{};
        if (!h.flag && !PlayerAt(1, who)) {  // the leave is here: its `sens` answers count from now
            h.flag = true;
            h.answers0 = Answers(h);
        }
        if (h.flag && Answers(h) >= h.answers0 + 2 * kKeeps) Fail("guest 1 left and its showing runs on");
        else Late(h, "its end by the graph once guest 1 left");
        return;
    }
    case 4: {
        TurnAway(f);
        if (h.ticks < 30) return;
        const auto v = View(h);
        if (v.vanishes != h.vanishes0 + 1) { Fail("%u `disappear`s for one leave", v.vanishes - h.vanishes0); return; }
        if (CountDreamers() > h.dreamers0) { Fail("a dreamer was born of a showing whose player left"); return; }
        if (!LetMove(h, 0)) { Invalid("the drill's Furfur could not be put back beside the host"); return; }
        h.appears0 = v.appears;
        Next(h, 5);
        return;
    }
    case 5: {
        const auto v = View(h);
        if (v.appears <= h.appears0 || !v.shown) { Late(h, "the host's own appear"); return; }
        if (v.slot != 0) Fail("it haunts slot %u with nobody there", v.slot);
        else if (GZ::Armed()) Fail("the sight hook is armed with nobody to serve");
        else {
            F::Tune(f, 0.f, 1.f, 600.f);  // no showing after this one
            h.vanishes0 = v.vanishes;
            Next(h, 6);
        }
        return;
    }
    case 6:
        if (View(h).vanishes == h.vanishes0) {
            F::EndShowing(f);
            Late(h, "the host's own disappear");
            return;
        }
        Next(h, 7);
        return;
    case 7: {
        if (h.ticks < 30) return;
        const auto v = View(h);
        if (v.vanishes != h.vanishes0 + 1) Fail("%u `disappear`s on the host alone", v.vanishes - h.vanishes0);
        else if (GZ::Armed()) Fail("the sight hook is armed with nobody to serve");
        else Pass("guest 1's leave ended it without a dreamer, and the host alone has the single-player Furfur");
        return;
    }
    default:
        return;
    }
}

void AloneArm(Host& h) {
    void* const f = Furfur(h);
    if (h.step > 0 && !f) {
        Invalid("the drill's Furfur is gone");
        return;
    }
    switch (h.step) {
    case 0:
        if (!Spawn(h, 0)) { Invalid("no Furfur could be born beside the host"); return; }
        Quiet(h);
        Next(h, 1);
        return;
    case 1: {
        const auto v = View(h);
        if (v.appears == 0 || !v.shown) { Late(h, "its own `move` to place it behind cover"); return; }
        if (SP::ServedSlot(f) != 0 || GZ::Armed()) {
            Fail("something is served with no guest (served slot %u, sight hook %d)", SP::ServedSlot(f), GZ::Armed());
            return;
        }
        F::Tune(f, 0.f, 1.f, 600.f);  // one showing
        Next(h, 2);
        return;
    }
    case 2:
        if (View(h).vanishes == 0) {
            if (h.ticks >= 30) F::EndShowing(f);
            Late(h, "its own disappear");
            return;
        }
        Next(h, 3);
        return;
    case 3: {
        if (h.ticks < 60) return;
        const auto v = View(h);
        if (v.appears != 1 || v.vanishes != 1)
            Fail("%u appears and %u disappears for one showing", v.appears, v.vanishes);
        else if (SP::ServedSlot(f) != 0 || GZ::Armed())
            Fail("something is served with no guest (served slot %u, sight hook %d)", SP::ServedSlot(f), GZ::Armed());
        else Pass("a host without guests: one appear, one disappear, nothing served or hooked");
        return;
    }
    default:
        return;
    }
}

}  // namespace coop::dev::furfur_drill::detail
