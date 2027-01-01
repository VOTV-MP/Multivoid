// coop/dev/births_drill_thief.cpp -- the creature births drill's step thief: a slapper hunts the player whose deed
// brought it. See coop/dev/births_drill.h. The guest's theft: a pillow beside the guest with its start written a 130 m
// route away, the host standing at that route's middle with a brick. The deeds of the guest's acts: the notepad and the
// crate's alarm. The host's own pillow. The leave, judged at the step rejoin.

#include "births_drill_internal.h"  // what the halves share (src-local)

#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns
#include "coop/creatures/slapper_target.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/director/stage.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/registry.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_damage.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/actors/slapper_summoner.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/component_template.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cmath>
#include <sstream>

namespace coop::dev::births_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace AF = ue_wrap::arir_follower;
namespace SS = ue_wrap::slapper_summoner;
namespace CT = ue_wrap::component_template;
namespace DIR = coop::director;
namespace PD = coop::player_damage;
using TU::Fail;
using TU::Invalid;
using TU::OnGT;
using TU::Poll;
using ue_wrap::CachedObjRef;
using ue_wrap::FVector;

constexpr const wchar_t* kPillow = L"prop_ariralPillow_C";
constexpr const wchar_t* kNotepad = L"prop_notebook_busterSpawner_C";
constexpr const wchar_t* kCrate = L"prop_arirContainer_v2_C";
constexpr const wchar_t* kSummoner = L"slapperSummoner_C";
constexpr uint8_t kUseAction = 4;          // the E option a player's use of a prop sends
constexpr float kRouteCm = 13000.f;        // the route from the pillow's start to the guest, at least
constexpr float kAwayCm = 5500.f;          // the host from the pillow and from its start: past the summoner's 50 m
constexpr float kStartCm = 10700.f;        // the start from the guest: past the summoner's radius from the pillow
constexpr float kStandCm = 80.f;           // how near the route's middle the host stands

CachedObjRef g_leaver;        // the slapper the guest leaves behind, judged at the step rejoin
struct LeaverRead {
    bool early = false;  // it had slapped while the guest was still here
    bool alive = false, slapped = false;
} g_leaverRead;  // what the looks at it read: the last one the first task after the departure

float Flat(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// The gamemode counts no slapper and no boar invasion runs: what the summoner asks before it bears one.
bool SlapperGate() {
    if (Poll("no slapper counted and no boar invasion", 60, [] { return SlapperFree(); })) return true;
    Invalid("the gamemode still counts a slapper, or a boar invasion runs");
    return false;
}

// A new thing of `cls` beside the guest, once it is enrolled. Its eid, 0 with INVALID said.
uint32_t BesideGuest(const wchar_t* cls, CachedObjRef& thing) {
    OnGT([&] {
        FVector him{}, at{};
        if (!At(Puppet(), him)) return;
        for (int i = 0; i < 8; ++i)
            if (Beside(him, 150.f, 45.f * i, at)) {
                thing.Set(Stand(cls, at));
                return;
            }
    });
    uint32_t eid = 0;
    if (thing.Get() && Poll("the thing's enrolment", 30, [&] {
            eid = thing.Alive() ? EidOf(thing.Get()) : 0u;
            return eid != 0;
        }))
        return eid;
    Invalid("no '%ls' could be stood beside the guest and enrolled", cls);
    return 0;
}

// ---- the guest's theft ----

struct Plan {
    FVector start{};    // where the pillow is said to have stood
    FVector middle{};   // the point halfway along the route from the guest to it
};

// A NavMesh point about `from` whose route is at least kRouteCm long, far enough from `from`, its route's middle
// kAwayCm from both ends.
bool PlanRoute(const FVector& from, Plan& out) {
    void* const me = Me();
    for (const float ring : {12000.f, 14000.f, 16000.f, 19000.f})
        for (int i = 0; i < 16; ++i) {
            const float rad = static_cast<float>(i) * 22.5f * 3.14159265f / 180.f;
            const FVector want{from.X + std::cos(rad) * ring, from.Y + std::sin(rad) * ring, from.Z};
            FVector s{};
            std::vector<FVector> way;
            if (!E::ProjectToNav(me, want, FVector{1500.f, 1500.f, 20000.f}, &s) || !E::FindNavPath(me, from, s, way) ||
                way.size() < 2 || Flat(way.back(), s) > 300.f || Flat(from, s) < kStartCm)
                continue;
            float length = 0.f;
            for (size_t k = 1; k < way.size(); ++k) length += Flat(way[k - 1], way[k]);
            if (length < kRouteCm) continue;
            float run = 0.f;
            FVector middle = way.back();
            for (size_t k = 1; k < way.size(); ++k) {
                const float seg = Flat(way[k - 1], way[k]);
                if (seg > 0.f && run + seg >= length * 0.5f) {
                    const float t = (length * 0.5f - run) / seg;
                    const FVector& a = way[k - 1];
                    const FVector& b = way[k];
                    middle = FVector{a.X + (b.X - a.X) * t, a.Y + (b.Y - a.Y) * t, a.Z + (b.Z - a.Z) * t};
                    break;
                }
                run += seg;
            }
            if (Flat(middle, s) < kAwayCm || Flat(middle, from) < kAwayCm) continue;
            out.start = FVector{s.X, s.Y, s.Z + 100.f};
            out.middle = middle;
            return true;
        }
    return false;
}

// The director's walk of the host to `to`.
bool WalkHost(const FVector& to) {
    DIR::DirectorGoal goal;
    goal.targetPos = to;
    goal.reachCm = kStandCm;
    OnGT([&] { goal.epoch = DIR::WalkEpoch(); });
    if (!DIR::StageWalk(goal, TU::Tag())) {
        Invalid("the host's walk to the route's middle did not start: %hs", goal.failReason);
        return false;
    }
    float way = 0.f;
    OnGT([&] {
        FVector me{};
        if (!At(Me(), me)) return;
        if (!DIR::RouteInLegs(Me(), me, to, kStandCm, &way)) way = Flat(me, to);
    });
    DIR::ControlManager mgr;
    DIR::AddWalkToProcesses(mgr, goal);
    mgr.Run(goal, static_cast<int>(way / 300.f * 2.f) + 90);
    if (goal.reached) return true;
    Invalid("the host did not walk to the route's middle: %hs", goal.failReason);
    return false;
}

void* TargetOf(void* slapper) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(slapper), L"getTarget"));
    return f.valid() && ue_wrap::Call(slapper, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
}

// What the slapper does on its way: it passes the host, who keeps his brick, and slaps the guest.
bool Hunt(const CachedObjRef& slapper, const CachedObjRef& brick) {
    uint32_t sent = 0, hushed = 0;
    OnGT([&] {
        sent = PD::DeliveredCount();
        hushed = PD::HushedSounds();
    });
    bool nearHost = false, hit = false, gone = false;
    for (int i = 0; i < 1800 && !hit && !gone && !TU::Over(); ++i) {
        OnGT([&] {
            TU::Heal();
            void* const s = slapper.Get();
            if (!s) {
                gone = true;
                return;
            }
            if (!brick.Alive() || coop::hand_item::LocalHandActor() != brick.Get()) {
                Fail("the host was robbed");
                return;
            }
            void* about[coop::players::kMaxPeers];
            const int32_t n = AF::PlayersWithinReach(s, about, coop::players::kMaxPeers);
            bool host = false, guest = false;
            for (int32_t k = 0; k < n; ++k) {
                host = host || about[k] == Me();
                guest = guest || about[k] == Puppet();
            }
            nearHost = nearHost || host;
            bool slapped = false;
            AF::ReadSlapped(s, slapped);
            const bool delivered = PD::DeliveredCount() != sent;
            if (slapped && delivered)
                hit = true;
            else if (!delivered && PD::HushedSounds() != hushed)
                Fail("the guest's slap was made and never sent to him");
            else if (slapped && !guest)
                Fail("the slapper slapped %hs, not the guest", host ? "the host" : "nobody it hunts");
        });
        if (!hit) ::Sleep(100);
    }
    if (TU::Over()) return false;
    if (!hit)
        Invalid(gone ? "the slapper was gone before it reached the guest" : "the slapper never reached the guest");
    else if (!nearHost)
        Invalid("the slapper never came within its reach of the host");
    return hit && nearHost;
}

bool Theft() {
    if (!SlapperGate()) return false;
    Plan plan;
    bool planned = false;
    OnGT([&] {
        FVector him{};
        planned = At(Puppet(), him) && PlanRoute(him, plan);
    });
    if (!planned) {
        Invalid("no NavMesh point a 130 m route from the guest, with the route's middle 55 m from both ends");
        return false;
    }
    if (!WalkHost(plan.middle)) return false;
    CachedObjRef pillow;
    const uint32_t eid = BesideGuest(kPillow, pillow);
    if (eid == 0) return false;
    const std::string s = TU::Text(" %.1f %.1f %.1f", plan.start.X, plan.start.Y, plan.start.Z);
    const std::string snap = "snap " + Num(static_cast<uint32_t>(Kind::Slapper));
    if (!Turn("place " + Num(eid) + s, 60) || !Turn(snap, 120)) return false;
    CachedObjRef brick;
    bool taken = false;
    OnGT([&] { taken = coop::dev::drill_hand::TakeIntoHandNow(L"brick", L"prop_C"); });
    if (!taken || !Poll("the brick in the host's hand", 10, [&] {
            brick.Set(coop::hand_item::LocalHandActor());
            return brick.Get() != nullptr;
        })) {
        Invalid("the host could not take a brick into his hand");
        return false;
    }
    Seen before;
    const char* unfit = "the host's pillow component could not be read";
    OnGT([&] {
        void* const comp = pillow.Alive() ? CT::Get(pillow.Get(), kSummoner) : nullptr;
        SS::State st;
        FVector me{}, at{};
        if (!comp || !SS::Read(comp, st) || !At(Me(), me) || !At(st.thing, at)) return;
        if (Flat(me, at) < kAwayCm || Flat(me, plan.start) < kAwayCm) {
            unfit = "the host stands within 55 m of the pillow or of its start";
        } else if (Flat(at, plan.start) <= st.radius + 200.f) {
            unfit = "the start is within the summoner's radius of the pillow";
        } else if (Load(Kind::Slapper)) {
            before = Live(Kind::Slapper);
            if (SS::SetStart(comp, plan.start)) unfit = nullptr;
        }
    });
    if (unfit) {
        Invalid("%hs", unfit);
        return false;
    }
    CachedObjRef slapper;
    bool back = false;
    if (!Poll("the slapper at the pillow's start", 60, [&] {
            TU::Heal();
            const std::vector<void*> fresh = NewSince(Kind::Slapper, before);
            FVector at{};
            if (!fresh.empty()) slapper.Set(fresh.front());
            else back = pillow.Alive() && At(pillow.Get(), at) && Flat(at, plan.start) < 300.f;
            return back || !fresh.empty();
        })) {
        Invalid("no slapper was born and the pillow did not go back");
        return false;
    }
    if (back) {
        Fail("the pillow is back at its start and no slapper was born");
        return false;
    }
    size_t count = 0;
    bool enrolled = false;
    OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();
        const std::vector<void*> mine = NewSince(Kind::Slapper, before);
        count = mine.size();
        for (void* const one : mine) enrolled = enrolled || HasElement(one);
    });
    if (count != 1 || !enrolled) {
        Fail("the guest's theft brought %zu slappers, %hs", count, enrolled ? "one of them enrolled" : "none enrolled");
        return false;
    }
    if (!Judged(Kind::Slapper, 1, false)) return false;
    const char* whom = nullptr;  // what getTarget answered, when not the guest's puppet
    bool lives = false;
    OnGT([&] {
        lives = slapper.Alive();
        void* const target = lives ? TargetOf(slapper.Get()) : nullptr;
        if (lives && target != Puppet()) whom = target == Me() ? "the host" : "neither player";
    });
    if (!lives) {
        Invalid("the slapper was gone before its target was read");
        return false;
    }
    if (whom) {
        Fail("getTarget() answers %hs", whom);
        return false;
    }
    if (!Hunt(slapper, brick)) return false;
    if (!Poll("the slapper to go", 180, [&] {
            TU::Heal();
            return !slapper.Alive();
        })) {
        Invalid("the slapper never went");
        return false;
    }
    float off = -1.f;
    bool kept = false;
    OnGT([&] {
        FVector at{};
        if (pillow.Alive() && At(pillow.Get(), at)) off = Flat(at, plan.start);
        kept = brick.Alive() && coop::hand_item::LocalHandActor() == brick.Get();
    });
    if (!kept) {
        Fail("the host was robbed");
        return false;
    }
    if (off < 0.f || off > 300.f) {
        Fail("the host's pillow is not at its start (%.0f cm off)", off);
        return false;
    }
    std::string where;
    if (TU::Ask("where " + Num(eid), 60, where) != TU::Answer::Ok) {
        Invalid("the guest did not say where its pillow is");
        return false;
    }
    UE_LOGI("births: the guest's pillow stands at %hs, its start being%hs", where.c_str(), s.c_str());
    OnGT([&] {
        coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        if (pillow.Alive()) E::DestroyActor(pillow.Get());
    });
    return Turn("up", 90);
}

// ---- the deeds of the guest's acts ----

// The guest uses a new thing of `cls` beside him; the slapper it brings hunts him. It is handed out in `slapper`.
bool ActDeed(const wchar_t* cls, const char* what, CachedObjRef& slapper) {
    if (!SlapperGate()) return false;
    CachedObjRef thing;
    const uint32_t eid = BesideGuest(cls, thing);
    if (eid == 0) return false;
    Seen before;
    OnGT([&] {
        Load(Kind::Slapper);
        before = Live(Kind::Slapper);
    });
    if (!Turn("use " + Num(eid), 60)) return false;
    if (!Poll("the slapper of the guest's act", 60, [&] {
            TU::Heal();
            const std::vector<void*> fresh = NewSince(Kind::Slapper, before);
            if (!fresh.empty()) slapper.Set(fresh.front());
            return !fresh.empty();
        })) {
        // Near a fuel tank the crate raises the treehouse's tank shooter in the slapper's place.
        Invalid("no slapper came of %hs", what);
        return false;
    }
    bool recorded = false;
    uint32_t slot = 0;
    OnGT([&] {
        if (const auto hunted = coop::slapper_target::Hunted(slapper.Get())) {
            recorded = true;
            slot = *hunted;
        }
    });
    if (!recorded) {
        Fail("the slapper of %hs has no record of whom it hunts", what);
        return false;
    }
    if (slot != 1) {
        Fail("a slapper of %hs hunts slot %u, not the guest", what, slot);
        return false;
    }
    return true;
}

bool DeedLeg(const wchar_t* cls, const char* what) {
    CachedObjRef slapper;
    if (!ActDeed(cls, what, slapper)) return false;
    OnGT([&] {
        if (slapper.Alive()) E::DestroyActor(slapper.Get());
    });
    return Turn("up", 90);
}

// ---- the host's own pillow ----

bool OwnPillow() {
    if (!SlapperGate() || !Turn("snap " + Num(static_cast<uint32_t>(Kind::Slapper)), 120)) return false;
    Seen before;
    bool stood = false;
    OnGT([&] {
        FVector him{};
        if (!At(Puppet(), him) || !Load(Kind::Slapper)) return;
        before = Live(Kind::Slapper);
        stood = StandThief(him);
    });
    if (!stood) {
        Invalid("the host's pillow could not be stood");
        return false;
    }
    if (!Poll("the slapper at the host's own pillow", 90, [&] {
            TU::Heal();
            return !NewSince(Kind::Slapper, before).empty();
        })) {
        Invalid("no slapper came to the host's pillow");
        return false;
    }
    size_t count = 0;
    bool enrolled = false, own = false;
    OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();
        const std::vector<void*> mine = NewSince(Kind::Slapper, before);
        count = mine.size();
        for (void* const one : mine) {
            enrolled = enrolled || HasElement(one);
            const auto hunted = coop::slapper_target::Hunted(one);
            own = hunted && *hunted == 0;
        }
    });
    if (count != 1 || !enrolled) {
        Fail("the host's own pillow left him %zu slappers, %hs", count,
             enrolled ? "one of them enrolled" : "none enrolled");
        return false;
    }
    if (!own) {
        Fail("the slapper of the host's own pillow does not hunt him");
        return false;
    }
    if (!Judged(Kind::Slapper, 1, false)) return false;
    OnGT([&] {
        for (void* const one : NewSince(Kind::Slapper, before)) E::DestroyActor(one);
    });
    return true;
}

// ---- the leave ----

// A slapper of the guest's act left standing, far enough that he leaves before it reaches him.
bool StandLeaver() {
    CachedObjRef slapper;
    if (!ActDeed(kCrate, "the crate's alarm", slapper)) return false;
    float away = 0.f;
    OnGT([&] {
        FVector at{}, him{};
        if (slapper.Alive() && At(slapper.Get(), at) && At(Puppet(), him)) away = Flat(at, him);
    });
    if (away < 3000.f) {
        Invalid("the leaver's slapper was born %.0f cm from the guest", away);
        return false;
    }
    g_leaver = slapper;
    return true;
}

// ---- the guest ----

void* PropOf(uint32_t eid) {
    return coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid));
}

bool AwaitProp(uint32_t eid) {
    return Poll("the copy of the host's thing", 40, [eid] { return PropOf(eid) != nullptr; });
}

// The pillow's copy takes the start the host's takes, and this player's hand is empty.
std::string Place(std::istringstream& args) {
    uint32_t eid = 0;
    FVector start{};
    args >> eid >> start.X >> start.Y >> start.Z;
    if (!AwaitProp(eid)) return "INVALID no copy of the host's pillow";
    bool done = false;
    OnGT([&] {
        void* const comp = PropOf(eid) ? CT::Get(PropOf(eid), kSummoner) : nullptr;
        done = comp && SS::SetStart(comp, start) && coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
    });
    return done ? "ok" : "INVALID the guest's pillow or hand could not be written";
}

// A press of E on the copy, as the player's own.
std::string Use(std::istringstream& args) {
    uint32_t eid = 0;
    args >> eid;
    if (!AwaitProp(eid)) return "INVALID no copy of the host's thing to use";
    bool ran = false;
    OnGT([&] {
        void* const prop = PropOf(eid);
        void* const root = prop ? E::RootComponentOf(prop) : nullptr;
        FVector at{};
        ran = root && Me() && At(prop, at) &&
              ue_wrap::prop_use::CallActionOptionIndex(prop, Me(), root, at, kUseAction, root);
    });
    return ran ? "ok" : "INVALID the guest's use of the thing could not be run";
}

// A slap or the crate's punch may lay the guest down: the game's own get-up, asked again every 2 s, until he stands.
std::string Up() {
    int looks = 0;
    const bool stood = Poll("the guest on his feet", 60, [&looks] {
        bool lies = false, dead = false;
        if (!Me() || !E::ReadMainPlayerRagdollState(Me(), lies, dead) || dead) return false;
        if (lies && looks++ % 20 == 0) E::ForceMainPlayerGetUp(Me());
        return !lies;
    });
    return stood ? "ok" : "INVALID the guest never stood up";
}

std::string Where(std::istringstream& args) {
    uint32_t eid = 0;
    args >> eid;
    std::string out = "ok no copy";
    OnGT([&] {
        FVector at{};
        if (PropOf(eid) && At(PropOf(eid), at)) out = TU::Text("ok %.1f %.1f %.1f", at.X, at.Y, at.Z);
    });
    return out;
}

}  // namespace

std::string ThiefVerb(const std::string& verb, std::istringstream& args) {
    if (verb == "place") return Place(args);
    if (verb == "use") return Use(args);
    if (verb == "up") return Up();
    if (verb == "where") return Where(args);
    return {};
}

bool ThiefStep(bool leaves) {
    if (!Theft() || !DeedLeg(kNotepad, "the notepad") || !DeedLeg(kCrate, "the crate's alarm") || !OwnPillow())
        return false;
    return !leaves || StandLeaver();
}

bool LeaverStands() { return g_leaver.Raw() != nullptr; }

bool LookAtLeaver(bool gone) {
    bool slapped = false;
    const bool alive = g_leaver.Alive();
    if (alive) AF::ReadSlapped(g_leaver.Get(), slapped);
    if (!gone) {
        g_leaverRead.early = slapped;  // spent on him: the wait ends, the verdict being said already
        return slapped;
    }
    g_leaverRead = LeaverRead{false, alive, slapped};
    return true;
}

bool LeaverWalkedOff() {
    if (g_leaverRead.early) {
        Invalid("the slapper reached the guest before he left");
        return false;
    }
    if (!g_leaverRead.alive) {
        Invalid("the leaver's slapper was gone before he left");
        return false;
    }
    if (!g_leaverRead.slapped) {
        Fail("the leaver's slapper hunts on: its `slapped` reads false");
        return false;
    }
    if (Poll("the leaver's slapper to go", 180, [] {
            TU::Heal();
            return !g_leaver.Alive();
        }))
        return true;
    Invalid("the leaver's slapper never went");
    return false;
}

}  // namespace coop::dev::births_drill::detail
