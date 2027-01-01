// coop/dev/furfur_drill_births.cpp -- the Furfur drill's arms over the game's own births: the ten a guest's wend skull
// bears (skull), and the toilet's Furfur at 03:33 (toilet).

#include "furfur_drill_host.h"

#include "coop/creatures/furfur_haunt.h"
#include "coop/creatures/furfur_toilet.h"
#include "coop/props/prop_drop_intent.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/daynightcycle.h"
#include "coop/player/players_registry.h"

#include <cstring>
#include <cwchar>
#include <string>

namespace coop::dev::furfur_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace DNC = ue_wrap::daynightcycle;
namespace T = coop::furfur_toilet;

constexpr int kSkullTen = 10;  // a burning wend skull's Furfurs
ue_wrap::CachedObjRef g_skull;  // the skull slot 1's release put down

void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource, const std::wstring&, const std::wstring& cls,
             void* actor) {
    if (slot == 1 && actor && _wcsicmp(cls.c_str(), L"prop_wendSkull_C") == 0) g_skull.Set(actor);
}

// At the host's feet, so that the host is the player nearest it: only the release names slot 1.
bool LayAndLight(void* skull) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    E::SetActorLocation(skull, ue_wrap::FVector{at.X + fwd.X * 100.f, at.Y + fwd.Y * 100.f, at.Z});
    ue_wrap::ParamFrame fr(R::FindDispatchFunctionCached(R::ClassOf(skull), L"ignite"));
    return fr.valid() && fr.Set<float>(L"fuel", 60.f) && ue_wrap::Call(skull, fr);
}

// The cycle rebuilds its hour from `day` each tick: `day` is written to the middle of the minute, and the clock stands.
bool WriteClock(int hour, int minute) {
    int32_t h = -1, mi = -1, d = -1;
    float total = 0.f, day = 0.f, scale = 0.f, maxT = 0.f;
    if (!DNC::ReadTimeZ(h, mi, d) || !DNC::ReadClock(total, day, scale) || !DNC::ReadMaxTime(maxT) || maxT <= 0.f)
        return false;
    const float minutes = static_cast<float>(((hour * 60 + minute) - (h * 60 + mi) + 1440) % 1440) + 0.5f;
    float to = day + minutes * maxT / 1440.f;
    while (to >= maxT) to -= maxT;
    DNC::ApplyClock(total, to);
    DNC::WriteTimeScale(0.f);
    return true;
}

bool ClockReads(int hour, int minute) {
    int32_t h = -1, mi = -1, d = -1;
    return DNC::ReadTimeZ(h, mi, d) && h == hour && mi == minute;
}

// The step after a clock write: true once the clock reads it, written again while it does not.
bool ClockStands(Host& h, int hour, int minute, int writeStep) {
    if (h.ticks < 5) return false;
    if (ClockReads(hour, minute)) return true;
    if (h.ticks < 30) return false;
    if (++h.retakes > 5) Invalid("the clock would not stand at %d:%02d", hour, minute);
    else Next(h, writeStep);
    return false;
}

// One screen's report of the toilet's scare: packed dreamers, bones, shown and the haunted slot.
bool Judge(const char* who, uint32_t packed) {
    const uint32_t dreamers = packed & 3, bones = (packed >> 2) & 3;
    const uint32_t shown = (packed >> 4) & 3, slot = (packed >> 6) & 3;
    if (shown != 1) Fail("%s saw %u Furfurs at the toilet, not one", who, shown);
    else if (slot != 1) Fail("%s was told it haunts slot %u, not guest 1", who, slot);
    else if (bones != 2) Fail("%s has %u bones of it, not one pair", who, bones);
    else if (dreamers != 0) Fail("a dreamer stands on %s", who);
    else return true;
    return false;
}

}  // namespace

void SkullArm(Host& h) {
    uint32_t got = 0;
    switch (h.step) {
    case 0: {
        if (Hellos(1) == 0) { Late(h, "guest 1's world", kBootMs); return; }
        static const bool subscribed = coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
        if (!subscribed) { Invalid("the releases' births cannot be heard"); return; }
        g_skull.Reset();
        Order(h, Cmd::Skull, 1);
        Next(h, 1);
        return;
    }
    case 1: {
        if (Answered(1, got) && got != 1) { Invalid("guest 1's drop of the skull did not run"); return; }
        void* const skull = g_skull.Get();
        if (!skull) { Late(h, "guest 1's skull born on the host"); return; }
        if (!LayAndLight(skull)) { Invalid("the skull's ignite did not run"); return; }
        Fact("guest 1's skull is laid before the host and lit");
        Next(h, 2);
        return;
    }
    case 2: {
        int met = 0, onSlot = 0;
        coop::furfur_haunt::DevSkulls(1, met, onSlot);
        if (met > onSlot)
            Fail("a Furfur of guest 1's skull haunts another player (%d met, %d on guest 1)", met, onSlot);
        else if (met >= kSkullTen)
            Pass("all ten of the skull guest 1 put down haunt guest 1, though the host stands nearest");
        else Late(h, "the skull's ten");
        return;
    }
    default:
        return;
    }
}

void ToiletArm(Host& h) {
    uint32_t got = 0, got2 = 0;
    switch (h.step) {
    case 0: {
        if (Hellos(1) == 0 || Hellos(2) == 0) { Late(h, "both guests' worlds", kBootMs); return; }
        void* const toilet = FirstToilet();
        if (!toilet || !E::TryGetActorLocation(toilet, h.watch.at)) {
            Invalid("the host's world has no toilet");
            return;
        }
        Quiet(h);
        Next(h, 1);
        return;
    }
    case 1:
        if (!WriteClock(3, 33)) { Late(h, "the clock"); return; }
        Next(h, 2);
        return;
    case 2:
        if (!ClockStands(h, 3, 33, 1)) return;
        Order(h, Cmd::Base, 1);
        Order(h, Cmd::Base, 2);
        Next(h, 3);
        return;
    case 3:
        if (!Answered(1, got) || !Answered(2, got2)) { Late(h, "both guests' counts"); return; }
        Order(h, Cmd::Watch, 1);
        Order(h, Cmd::Watch, 2);
        h.watch.on = true;
        Next(h, 4);
        return;
    case 4:
        if (!Answered(1, got) || !Answered(2, got2)) { Late(h, "both guests' watch of the toilet"); return; }
        if (got != 1 || got2 != 1) { Invalid("a guest's world has no toilet"); return; }
        h.count0 = T::DevBorn();
        h.count1 = T::DevRefused();
        h.bones0 = CountBones();
        h.dreamers0 = CountDreamers();
        Order(h, Cmd::Use, 1);
        Next(h, 5);
        return;
    case 5: {
        if (T::DevRefused() > h.count1) { Fail("the toilet's ask was refused: %s", T::DevWhy()); return; }
        if (!Answered(1, got)) { Late(h, "a Furfur at the toilet on guest 1's screen"); return; }
        const uint32_t born = T::DevBorn() - h.count0;
        if (born == 0) {
            Order(h, Cmd::Count, 2);
            Next(h, 6);
            return;
        }
        if (born != 1) { Fail("%u born for one use", born); return; }
        coop::furfur_haunt::DevView v{};
        if (coop::furfur_haunt::DevRead(T::DevLast(), v) && v.slot != 1) {
            Fail("it haunts slot %u, not guest 1", v.slot);
            return;
        }
        Order(h, Cmd::Report, 1);
        Next(h, 7);
        return;
    }
    case 6:
        if (!Answered(2, got)) { Late(h, "guest 2's count"); return; }
        if (got == 0 && h.watch.count == 0) Fail("none on the host and on guest 2");
        else Fail("the host bore none, yet %d show on the host and %u on guest 2", h.watch.count, got);
        return;
    case 7:
        if (!Answered(1, got)) { Late(h, "guest 1's report"); return; }
        if (!Judge("guest 1", got)) return;
        Order(h, Cmd::Report, 2);
        Next(h, 8);
        return;
    case 8:
        if (!Answered(2, got)) { Late(h, "guest 2's report"); return; }
        if (!Judge("guest 2", got)) return;
        Next(h, 9);
        return;
    case 9: {
        const int bones = CountBones() - h.bones0;
        if (bones < 2) { Late(h, "the host's pair of bones"); return; }
        if (h.watch.count != 1) Fail("%d Furfurs showed at the toilet on the host, not one", h.watch.count);
        else if (bones != 2) Fail("%d bones on the host, not one pair", bones);
        else if (CountDreamers() > h.dreamers0) Fail("a dreamer stands on the host");
        else {
            h.retakes = 0;
            Next(h, 10);
        }
        return;
    }
    case 10:
        if (!WriteClock(4, 0)) { Late(h, "the clock"); return; }
        Next(h, 11);
        return;
    case 11:
        if (!ClockStands(h, 4, 0, 10)) return;
        T::DevRefill(1);  // the hour alone may refuse it
        h.count0 = T::DevBorn();
        h.count1 = T::DevRefused();
        Order(h, Cmd::Ask, 1);
        Next(h, 12);
        return;
    case 12:
        if (T::DevBorn() > h.count0) Fail("one born at 4:00");
        else if (T::DevRefused() == h.count1) Late(h, "the host's judgement of the ask at 4:00");
        else if (std::strcmp(T::DevWhy(), "the clock is not at 3:33") != 0)
            Fail("refused at 4:00 for '%s'", T::DevWhy());
        else
            Pass("one Furfur at the toilet on all three screens, guest 1 haunted, one pair of bones, and none at 4:00");
        return;
    default:
        return;
    }
}

}  // namespace coop::dev::furfur_drill::detail
