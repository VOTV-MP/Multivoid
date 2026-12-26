// coop/dev/rows_drill_fur_grave.cpp -- the murder kerfur's grave steps of the creature rows' drill, the host's half: a
// grave the host stands is dug by the host and, through its copy, by the guest, and the host judges what the copy
// shows, what its own scoop judge refused and what the grave bears. `furgrave` is one guest, `furgravejoin` and
// `furgravelost` one guest who joins again. See coop/dev/rows_drill.h.

#include "rows_drill_fur_internal.h"  // what the murder kerfur's steps share (src-local)

#include "drill_creature_stage.h"  // the stage of the creature drills (src-local)

#include "coop/creatures/murderfur_hunt.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/props/scoop.h"
#include "coop/save/save_transfer.h"

#include "harness/session_runtime.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

namespace coop::dev::rows_drill::detail {
namespace {

namespace ST = coop::dev::drill_stage;
namespace CS = coop::scoop;
namespace MH = coop::murderfur_hunt;
namespace AC = ue_wrap::ambient_creature;
namespace E  = ue_wrap::engine;
using ue_wrap::FVector;

constexpr float kSameCm = 10.f;   // the guest's copy stands this near the host's grave
constexpr float kPivotCm = 0.5f;  // and its pivot this near the point of its step
constexpr float kFarCm = 1500.f;  // the guest this far from the grave is out of its reach
constexpr float kNearCm = 500.f;  // and this near, in it
constexpr wchar_t kShovelCls[] = L"prop_shovel_C";
constexpr int kWhys = static_cast<int>(CS::Why::kCount);

// The grave the host stands.
struct Grave {
    ue_wrap::CachedObjRef ref;
    FVector at{};
};

// What the guest reads of its copy.
struct View {
    int count = 0, step = -1;
    float dist = -1.f, pivot = -1.f;
    uint32_t runs = 0, number = 0;  // its digOut runs for the host's steps, and the grave's number
};

bool Tell(const std::string& command, std::string& text, int seconds = 90) {
    if (TU::Ask(command, seconds, text) == TU::Answer::Ok) return true;
    TU::Invalid("'%hs' got no answer", command.c_str());  // dropped when a verdict is already said
    return false;
}

bool Do(const std::string& command, int seconds = 90) {
    std::string text;
    return Tell(command, text, seconds);
}

std::string At(const char* verb, const FVector& at) { return TU::Text("%hs %.1f %.1f %.1f", verb, at.X, at.Y, at.Z); }

// What the host has sent is with the guest: the lanes' next pass has sent it and the transport has it acknowledged.
bool Flushed() {
    if (!ST::Frames(30)) {
        TU::Invalid("no frames were counted before a send");
        return false;
    }
    if (TU::Poll("the host's sends to reach the guest", 60,
                 [] { return harness::session_runtime::Session().SlotReliableIdle(1); }))
        return true;
    TU::Invalid("the host's sends to the guest never drained");
    return false;
}

bool Viewed(const Grave& g, View& out) {
    std::string text;
    if (!Flushed() || !Tell(At("grave at", g.at), text)) return false;
    std::istringstream in(text);
    if (in >> out.count >> out.step >> out.dist >> out.pivot >> out.runs >> out.number) return true;
    TU::Invalid("the guest's reading of the grave did not parse: %hs", text.c_str());
    return false;
}

bool Stand(Grave& g) {
    bool stood = false;
    TU::OnGT([&] {
        void* const dig = fur::StandGrave(ST::Puppet());
        if (!dig || !E::TryGetActorLocation(dig, g.at)) return;
        g.ref.Set(dig);
        stood = true;
    });
    if (!stood) TU::Invalid("no grave stood");
    return stood;
}

bool HostDig(const Grave& g, int number) {
    bool dug = false;
    TU::OnGT([&] {
        void* const d = g.ref.Get();
        dug = d && fur::Dig(d);
    });
    if (dug && ST::Frames(20)) return true;
    TU::Invalid("the host's dig %d did not run", number);
    return false;
}

int HostStep(const Grave& g) {
    int step = -1;
    TU::OnGT([&] {
        if (void* const d = g.ref.Get()) ReadInt(d, L"step", step);
    });
    return step;
}

CS::Counts Counted() {
    CS::Counts c;
    TU::OnGT([&] { c = CS::GetCounts(); });
    return c;
}

// The host's judge of a guest's ask made after `before`: `why` the reason it refused under, or -1 when it ran it.
bool Judged(const CS::Counts& before, int& why) {
    CS::Counts now;
    if (!TU::Poll("the host to judge the guest's ask", 60, [&] {
            now = CS::GetCounts();
            return now.ran > before.ran || now.refused > before.refused;
        })) {
        TU::Invalid("the host never judged the guest's ask");
        return false;
    }
    why = -1;
    for (int k = 0; k < kWhys; ++k)
        if (now.refusedBy[k] > before.refusedBy[k]) why = k;
    return true;
}

const char* WhyOf(int why) { return why < 0 ? "not refused" : CS::WhyName(static_cast<CS::Why>(why)); }

void Clean() {
    TU::OnGT([] {
        for (void* const k : InstancesOf(fur::kFurCls)) E::DestroyActor(k);
        for (void* const g : InstancesOf(fur::kDigCls)) E::DestroyActor(g);
        fur::ReleaseAchievements();
    });
    Do("grave stop");
}

// Both peers hold the achievement watch and no grave or kerfur stands; the dirt holes there before are counted.
bool Begin(uint32_t& hostHoles, uint32_t& guestHoles) {
    bool held = false, taken = false;
    TU::OnGT([&] {
        fur::Forget();
        held = fur::HoldAchievements();
        taken = fur::One() || !InstancesOf(fur::kDigCls).empty();
        hostHoles = fur::Holes();
    });
    if (!held || taken) {
        TU::Invalid(taken ? "a grave or a murder kerfur stands already" : "the achievement watch is not live");
        return false;
    }
    std::string text;
    if (!Do("grave ready") || !Tell("grave holes", text)) return false;
    std::istringstream in(text);
    if (in >> guestHoles) return true;
    TU::Invalid("the guest's count of holes did not parse: %hs", text.c_str());
    return false;
}

// g3: the copy's own dig timer asks nothing, judged after the host's fourth dig.
bool CopyTimer(const Grave& g) {
    if (!Do(At("grave approach", g.at), 600) || !Do("grave hand shovel") || !Do(At("grave attempt", g.at)) ||
        !HostDig(g, 4) || !Flushed())
        return false;
    std::string text;
    if (!Tell("grave asked", text)) return false;
    std::istringstream in(text);
    int asks = -1;
    if (!(in >> asks)) {
        TU::Invalid("the guest's count of asks did not parse: %hs", text.c_str());
        return false;
    }
    if (asks != 0) {
        TU::Fail("g3: the copy's own dig timer sent %d asks", asks);
        return false;
    }
    const int step = HostStep(g);
    if (step != 4) {
        TU::Invalid("g3: after the fourth dig the grave is at step %d", step);
        return false;
    }
    UE_LOGI("rows: g3 ok -- the copy's timer sent no ask, the grave at step 4");
    return true;
}

// g4: the guest's own tool digs on its copy, and the host's grave climbs to `want`.
bool GuestDigs(const Grave& g, const char* tool, int want) {
    const CS::Counts before = Counted();
    std::string text;
    if (!Tell(TU::Text("grave swing %hs %.1f %.1f %.1f", tool, g.at.X, g.at.Y, g.at.Z), text, 600)) return false;
    std::istringstream in(text);
    int asks = 0;
    if (!(in >> asks) || asks < 1) {
        TU::Invalid("g4: the %hs's use asked nothing", tool);
        return false;
    }
    if (asks > 1) {
        TU::Fail("g4: one use of the %hs asked %d times", tool, asks);
        return false;
    }
    int why = -1;
    if (!Judged(before, why)) return false;
    const int step = HostStep(g);
    if (why >= 0)
        TU::Fail("g4: the host refused the %hs's dig: %hs", tool, WhyOf(why));
    else if (step != want)
        TU::Fail("g4: after the %hs's dig the grave is at step %d, not %d", tool, step, want);
    else
        UE_LOGI("rows: g4 ok -- the %hs's dig ran on the host, step %d", tool, step);
    return !TU::Over();
}

// One forged ask and the reason the host refused it under.
bool Refused(uint32_t number, const FVector& at, const char* how, CS::Why want, const char* what) {
    const CS::Counts before = Counted();
    if (!Do(TU::Text("grave forge %u %.1f %.1f %.1f %hs", number, at.X, at.Y, at.Z, how))) return false;
    int why = -1;
    if (!Judged(before, why)) return false;
    if (why != static_cast<int>(want)) {
        TU::Fail("g5: %hs: %hs, not %hs", what, WhyOf(why), WhyOf(static_cast<int>(want)));
        return false;
    }
    UE_LOGI("rows: g5 ok -- %hs: %hs", what, WhyOf(why));
    return true;
}

// The host's puppet of the guest is over `cm` from the grave (`away`), or within it.
bool GuestAt(const Grave& g, float cm, bool away) {
    if (TU::Poll("the guest's puppet where its walk ended", 60, [&] {
            FVector p{};
            void* const puppet = ST::Puppet();
            return puppet && E::TryGetActorLocation(puppet, p) && (away ? Cm(p, g.at) > cm : Cm(p, g.at) < cm);
        }))
        return true;
    TU::Invalid("g5: the host never saw the guest %hs", away ? "away from the grave" : "back at the grave");
    return false;
}

// g5: three asks no honest client sends, each refused under its own reason, and the grave stays. The number of a
// fixture that is no grave is a dirt mound's the host stands beside it.
bool Forged(const Grave& g, uint32_t number) {
    ue_wrap::CachedObjRef mound;
    const FVector beside{g.at.X + 150.f, g.at.Y, g.at.Z};
    TU::OnGT([&] {
        if (void* const m = AC::SpawnFixture(false, beside, ue_wrap::FRotator{})) mound.Set(m);
    });
    std::string text;
    uint32_t fixture = 0;
    if (!Flushed() || !Tell(At("grave fixture", beside), text)) return false;
    std::istringstream in(text);
    if (!(in >> fixture) || !fixture) {
        TU::Invalid("g5: the guest has no numbered copy of the host's dirt mound");
        return false;
    }
    const int step = HostStep(g);
    if (!Do("grave hand none") ||
        !TU::Poll("the guest's empty hand", 60, [] { return coop::hand_item::HeldItem(1).empty(); }) ||
        !Refused(number, g.at, "ask", CS::Why::NoTool, "an empty hand"))
        return false;
    if (!Do("grave hand shovel") || !Do(At("grave away", g.at), 600) ||
        !TU::Poll("the guest's shovel", 60, [] { return coop::hand_item::HeldClass(1) == kShovelCls; }) ||
        !GuestAt(g, kFarCm, true) || !Refused(number, g.at, "ask", CS::Why::OutOfReach, "out of reach"))
        return false;
    if (!Do(At("grave approach", g.at), 600) || !GuestAt(g, kNearCm, false) ||
        !Refused(fixture, beside, "wire", CS::Why::NoGrave, "the number of a dirt mound"))
        return false;
    TU::OnGT([&] {
        if (void* const m = mound.Get()) E::DestroyActor(m);
    });
    const int now = HostStep(g);
    if (now != step) {
        TU::Fail("g5: the forged asks left the grave at step %d, from %d", now, step);
        return false;
    }
    return true;
}

// g7: the seventh dig, and the guest's ask handed to the host's judge in the first game task that finds the kerfur born
// while the grave still stands.
bool LateDig(const Grave& g, uint32_t number) {
    const CS::Counts before = Counted();
    coop::net::ScoopAskPayload p{};
    p.elementId = number;
    p.x = g.at.X;
    p.y = g.at.Y;
    p.z = g.at.Z;
    p.what = coop::net::scoop_what::kGrave;
    bool dug = false;
    TU::OnGT([&] {
        void* const d = g.ref.Get();
        dug = d && fur::Dig(d);
    });
    if (!dug) {
        TU::Invalid("the host's dig 7 did not run");
        return false;
    }
    bool handed = false, gone = false;
    const uint64_t until = ::GetTickCount64() + 60000;
    while (!handed && !gone && ::GetTickCount64() < until) {
        TU::OnGT([&] {
            if (!g.ref.Get()) {
                gone = true;
            } else if (fur::One()) {
                CS::OnAsk(1, p);
                handed = true;
            }
        });
        ::Sleep(1);
    }
    if (!handed) {
        TU::Invalid("g7: %hs", gone ? "the grave ended with no kerfur seen" : "no kerfur was born at dig 7");
        return false;
    }
    if (!fur::Wait("the grave to end", 30, [] { return InstancesOf(fur::kDigCls).empty(); })) return false;
    if (!ST::Frames(30)) {
        TU::Invalid("no frames were counted after the grave's end");
        return false;
    }
    const CS::Counts after = Counted();
    constexpr int kDone = static_cast<int>(CS::Why::Finished);
    int kerfurs = 0;
    TU::OnGT([&] { kerfurs = fur::Read().count; });
    if (kerfurs != 1)
        TU::Fail("g7: %d murder kerfurs after a late dig", kerfurs);
    else if (after.refusedBy[kDone] == before.refusedBy[kDone])
        TU::Fail("g7: the late dig was not refused as dug through (refused %u, ran %u)", after.refused - before.refused,
                 after.ran - before.ran);
    else
        UE_LOGI("rows: g7 ok -- the late dig refused as dug through, one kerfur");
    return !TU::Over();
}

// g8: at the kerfur's first look, both machines hold one kerfur, one dirt hole more than before and no grave.
bool Ended(uint32_t hostBefore, uint32_t guestBefore) {
    uint32_t looks = 0;
    TU::OnGT([&] { looks = MH::Looks(); });
    if (!fur::Wait("the kerfur's first look", 120, [&] { return MH::Looks() > looks; })) return false;
    std::string text;
    if (!Flushed() || !Tell("grave end", text)) return false;
    std::istringstream in(text);
    int kerfurs = -1, graves = -1;
    uint32_t holes = 0;
    if (!(in >> kerfurs >> holes >> graves)) {
        TU::Invalid("g8: the guest's counts did not parse: %hs", text.c_str());
        return false;
    }
    int myKerfurs = 0, myGraves = 0;
    uint32_t myHoles = 0;
    TU::OnGT([&] {
        myKerfurs = fur::Read().count;
        myGraves = static_cast<int>(InstancesOf(fur::kDigCls).size());
        myHoles = fur::Holes();
    });
    if (kerfurs != 1 || myKerfurs != 1 || holes != guestBefore + 1 || myHoles != hostBefore + 1 || graves || myGraves)
        TU::Fail("g8: the guest has %d kerfurs, %u holes (%u before), %d graves; the host %d, %u (%u before), %d",
                 kerfurs, holes, guestBefore, graves, myKerfurs, myHoles, hostBefore, myGraves);
    else
        UE_LOGI("rows: g8 ok -- one kerfur, one hole more and no grave on both");
    return !TU::Over();
}

// The guest goes (the rig's --rejoin) and is back in the world, answering.
bool Gone() {
    UE_LOGI("rows: the murder kerfur's grave stands for the rejoin");
    if (TU::Poll("the guest to leave", 300,
                 [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return true;
    TU::Invalid("the guest never left");
    return false;
}

}  // namespace

bool FurGraveHost() {
    uint32_t hostHoles = 0, guestHoles = 0;
    Grave g;
    View one, two;
    if (!Begin(hostHoles, guestHoles) || !Stand(g) || !HostDig(g, 1) || !Viewed(g, one) || !HostDig(g, 2) ||
        !Viewed(g, two))
        return false;
    if (two.count != 1 || two.dist > kSameCm) {
        TU::Fail("g1: the guest has %d graves, the nearest %.0f cm off", two.count, two.dist);
        return false;
    }
    UE_LOGI("rows: g1 ok -- one grave on the guest, %.1f cm off the host's", two.dist);
    if (!HostDig(g, 3)) return false;
    if (two.step != 2)
        TU::Fail("g2: the guest's copy is at step %d after the second dig", two.step);
    else if (two.pivot < 0.f || two.pivot > kPivotCm)
        TU::Fail("g2: the copy's pivot is %.1f cm off points[3]", two.pivot);
    else if (two.runs - one.runs != 1)
        TU::Fail("g2: %u digOut runs in our scope for the second dig", two.runs - one.runs);
    else
        UE_LOGI("rows: g2 ok -- step 2, the pivot %.2f cm off points[3], one run", two.pivot);
    if (TU::Over() || !Flushed() || !CopyTimer(g) || !GuestDigs(g, "shovel", 5) || !Forged(g, two.number) ||
        !GuestDigs(g, "rake", 6) || !LateDig(g, two.number) || !Ended(hostHoles, guestHoles))
        return false;
    Clean();
    return true;
}

// g6: a joiner's copy takes the step silently.
bool FurGraveJoinHost() {
    uint32_t hostHoles = 0, guestHoles = 0;
    Grave g;
    if (!Begin(hostHoles, guestHoles) || !Stand(g) || !HostDig(g, 1) || !HostDig(g, 2) || !HostDig(g, 3) || !Gone() ||
        !Do("grave again", 900))
        return false;
    View v;
    if (!Viewed(g, v)) return false;
    if (v.count != 1 || v.step != 3 || v.runs != 0) {
        TU::Fail("g6: the joiner has %d graves, at step %d, after %u digOut runs in our scope", v.count, v.step,
                 v.runs);
        return false;
    }
    UE_LOGI("rows: g6 ok -- the joiner's grave is at step 3 with no digOut run");
    Clean();
    return true;
}

// g9: a grave that ends after the host captured its world for a joiner ends for the joiner too.
bool FurGraveLostHost() {
    uint32_t hostHoles = 0, guestHoles = 0;
    Grave g;
    if (!Begin(hostHoles, guestHoles) || !Stand(g)) return false;
    for (int i = 1; i <= 6; ++i)
        if (!HostDig(g, i)) return false;
    uint32_t captures = 0;
    TU::OnGT([&] { captures = coop::save_transfer::WorldCapturesFor(1); });
    if (!Gone()) return false;
    if (!TU::Poll("the host to capture its world for the guest's join", 600,
                  [&] { return coop::save_transfer::WorldCapturesFor(1) > captures; })) {
        TU::Invalid("g9: the host never captured its world for the rejoin");
        return false;
    }
    if (!HostDig(g, 7) || !fur::Wait("the grave to end", 30, [] { return InstancesOf(fur::kDigCls).empty(); }))
        return false;
    // The kerfur it bore is no part of g9 and would hunt the host through the guest's whole load.
    TU::OnGT([] {
        for (void* const k : InstancesOf(fur::kFurCls)) E::DestroyActor(k);
    });
    if (!Do("grave again", 900)) return false;
    std::string text;
    if (!Tell("grave lost", text, 600)) return false;
    std::istringstream in(text);
    int seen = 0, graves = -1;
    uint32_t holes = 0;
    if (!(in >> seen >> graves >> holes)) {
        TU::Invalid("g9: the guest's counts did not parse: %hs", text.c_str());
        return false;
    }
    if (!seen) {
        TU::Invalid("g9: the joiner was never seen holding its save's grave");
        return false;
    }
    if (graves != 0)
        TU::Fail("g9: after the census-end the joiner's grave stands (%d)", graves);
    else if (holes != guestHoles + 1)
        TU::Fail("g9: the joiner has %u dirt holes, %u before the grave", holes, guestHoles);
    else
        UE_LOGI("rows: g9 ok -- the save's grave ended with the census, one hole more");
    if (TU::Over()) return false;
    Clean();
    return true;
}

}  // namespace coop::dev::rows_drill::detail
