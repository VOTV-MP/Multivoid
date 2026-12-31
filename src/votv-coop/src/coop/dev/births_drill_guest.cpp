// coop/dev/births_drill_guest.cpp -- the creature births drill's guest: it runs the host's commands in order and answers
// each with what it read on its own machine. See coop/dev/births_drill.h.

#include "births_drill_internal.h"  // what the halves share (src-local)

#include "harness/autotest/meet.h"
#include "harness/session_runtime.h"

#include "coop/world/shared_births.h"  // RefusalTotal
#include "coop/creatures/npc_adoption.h"     // BoundTwin, GhostSweepDone
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/local_grants.h"
#include "coop/session/net_pump.h"
#include "coop/world/spawn_authority.h"  // RefusalCount: the gore slithers' body
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/desk/dish_writers.h"  // SpawnToolgun
#include "ue_wrap/actors/toolgun.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::births_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace DM = coop::dev::drill_marker;
namespace CB = coop::shared_births;
namespace LG = coop::session::local_grants;
using TU::OnGT;
using TU::Poll;
using ue_wrap::FVector;

Seen g_seen[static_cast<size_t>(Kind::Count)];
uint32_t g_madeSeen[static_cast<size_t>(Kind::Count)];  // the mirrors made by the snapshot

Seen& SeenOf(Kind kind) { return g_seen[static_cast<size_t>(kind)]; }

void* HostPuppet() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(0);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

std::string Snap(std::istringstream& args) {
    std::vector<Kind> kinds;
    uint32_t n = 0;
    while (args >> n) kinds.push_back(static_cast<Kind>(n));
    bool loaded = true;
    if (!OnGT([&] {
            for (const Kind k : kinds) {
                loaded = Load(k) && loaded;
                SeenOf(k) = Live(k);
                g_madeSeen[static_cast<size_t>(k)] = Made(k);
            }
        }))
        return "INVALID the snapshot task faulted";
    return loaded ? "ok" : "INVALID a class of the step did not load here";
}

// The marker has been received, so what the host's lane sent before it has been applied.
std::string Judge(std::istringstream& args) {
    uint32_t marker = 0, k = 0;
    std::string mode;
    args >> marker >> k >> mode;
    if (!Poll("the host's marker", 60, [marker] { return DM::Count(DM::Tag::kBirths) >= marker; }))
        return "INVALID the host's marker never came";
    const uint32_t token = DM::TokenAt(DM::Tag::kBirths, marker - 1);
    const Kind kind = static_cast<Kind>(token >> 16);
    const uint32_t want = token & 0xffffu;
    if (static_cast<uint32_t>(kind) != k || want == 0) return "INVALID the host's marker is not this step's";
    size_t got = 0, bound = 0;
    if (!OnGT([&] {
            const std::vector<void*> fresh = NewSince(kind, SeenOf(kind));
            got = fresh.size();
            for (void* const one : fresh) bound += HasElement(one) ? 1 : 0;
        }))
        return "INVALID the count task faulted";
    const bool own = mode == "own";
    if (got != want)
        return TU::Text("FAIL the guest has %zu of the %u '%ls' it should", got, want, ClassName(kind));
    if (own && bound != 0) return TU::Text("FAIL the guest's own '%ls' is a copy", ClassName(kind));
    if (!own && bound != got) return TU::Text("FAIL %zu '%ls' of the guest's own", got - bound, ClassName(kind));
    return "ok";
}

// A mirror that may not last is judged by its making: exactly the marker's count since the snapshot.
std::string MadeHere(std::istringstream& args) {
    uint32_t marker = 0, k = 0;
    args >> marker >> k;
    if (!Poll("the host's marker", 60, [marker] { return DM::Count(DM::Tag::kBirths) >= marker; }))
        return "INVALID the host's marker never came";
    const uint32_t token = DM::TokenAt(DM::Tag::kBirths, marker - 1);
    const Kind kind = static_cast<Kind>(token >> 16);
    const uint32_t want = token & 0xffffu;
    if (static_cast<uint32_t>(kind) != k || want == 0) return "INVALID the host's marker is not this step's";
    uint32_t got = 0;
    if (!OnGT([&] { got = Made(kind) - g_madeSeen[static_cast<size_t>(kind)]; }))
        return "INVALID the count task faulted";
    if (got != want) return TU::Text("FAIL the guest was made %u mirrors of '%ls', not %u", got, ClassName(kind), want);
    return "ok";
}

std::string Kept(std::istringstream& args) {
    uint32_t eids[2] = {0, 0};
    args >> eids[0] >> eids[1];
    std::string out = "ok";
    if (!OnGT([&] {
            for (int i = 0; i < 2 && out == "ok"; ++i) {
                const char* const what = i == 0 ? "kerfur" : "follower";
                const auto eid = static_cast<coop::element::ElementId>(eids[i]);
                if (!coop::element::LiveActorOfType(eid, coop::element::ElementType::Npc))
                    out = TU::Text("FAIL the guest has no copy of the kept %hs, eid %u", what, eids[i]);
                else if (!coop::npc_adoption::BoundTwin(eids[i]))
                    out = TU::Text("FAIL the kept %hs, eid %u, is a fallback mirror, not the guest's saved twin", what,
                                   eids[i]);
            }
        }))
        return "INVALID the read task faulted";
    return out;
}

std::string Copy(std::istringstream& args) {
    uint32_t k = 0, eid = 0, total = 0;
    args >> k >> eid >> total;
    const Kind kind = static_cast<Kind>(k);
    bool there = false;
    uint32_t alive = 0;
    if (!OnGT([&] {
            there = coop::element::LiveActorOfType(static_cast<coop::element::ElementId>(eid),
                                                   coop::element::ElementType::Npc) != nullptr;
            alive = Alive(kind);
        }))
        return "INVALID the read task faulted";
    if (!there) return TU::Text("FAIL the guest has no copy of the '%ls' born while it loaded", ClassName(kind));
    if (alive != total) return TU::Text("FAIL the guest has %u '%ls', the host %u", alive, ClassName(kind), total);
    return "ok";
}

// ---- the guest's own calls ----

std::string OwnKrampus() {
    float asleep = 1.f;
    if (!Poll("the guest's clock past day 4", 60, [] {
            int32_t h = 0, m = 0, day = 0;
            return ue_wrap::daynightcycle::ReadTimeZ(h, m, day) && day > 4;
        }))
        return "INVALID the guest's clock never read past day 4";
    std::string out;
    if (!OnGT([&] {
            ue_wrap::vitals::Read(ue_wrap::vitals::Field::Sleeping, &asleep);
            if (asleep != 0.f) {
                out = "INVALID the guest reads asleep";
                return;
            }
            Load(Kind::Krampus);
            const Seen before = Live(Kind::Krampus);
            const uint32_t was = CB::RefusalTotal();
            FVector at{};
            void* const tree = Near(3000.f, 180.f, at) ? Stand(L"prop_xmastree_C", at) : nullptr;
            if (!tree || !SpawnKrampus(tree))
                out = "INVALID the guest's tree call did not run";
            else if (!NewSince(Kind::Krampus, before).empty())
                out = "FAIL the guest's own tree bore a krampus";
            else if (CB::RefusalTotal() == was)
                out = "INVALID the guest's tree call reached no birth (its gates)";
            else
                out = "ok";
        }))
        return "INVALID the tree task faulted";
    return out;
}

std::string OwnSlithers() {
    std::string out;
    if (!OnGT([&] {
            void* const spawner = Instance(L"goreSlithersSpawner_C");
            if (!spawner) {
                out = "INVALID no gore slithers spawner in the guest's world";
                return;
            }
            Load(Kind::Slither);
            const Seen before = Live(Kind::Slither);
            const uint64_t was = coop::spawn_authority::RefusalCount("goreSlithersSpawner.spawn");
            if (!SpawnSlithers(spawner))
                out = "INVALID the guest's spawn call did not run";
            else if (!NewSince(Kind::Slither, before).empty())
                out = "FAIL the guest's own spawn bore a gore slither";
            else if (coop::spawn_authority::RefusalCount("goreSlithersSpawner.spawn") == was)
                out = "FAIL the guest's own spawn was not refused";
            else
                out = "ok";
        }))
        return "INVALID the spawn task faulted";
    return out;
}

std::string OwnTreehouse() {
    std::string out;
    if (!OnGT([&] {
            void* const house = Instance(L"treehouse_C");
            if (!house || GrayboarsNear(house) == 0) {
                out = "INVALID no grayboar within the guest's treehouse";
                return;
            }
            Load(Kind::PigBeater);
            Load(Kind::Shooter);
            const Seen beaters = Live(Kind::PigBeater), shooters = Live(Kind::Shooter);
            const uint32_t was = CB::RefusalTotal();
            if (!TryPigShooter(house))
                out = "INVALID the guest's treehouse call did not run";
            else if (!NewSince(Kind::PigBeater, beaters).empty() || !NewSince(Kind::Shooter, shooters).empty())
                out = "FAIL the guest's own treehouse bore an ariral";
            else if (CB::RefusalTotal() == was)
                out = "INVALID the guest's treehouse call reached no birth (its gates)";
            else
                out = "ok";
        }))
        return "INVALID the treehouse task faulted";
    return out;
}

// The guest's own egg bears its own antibreather, which is taken away once judged: it hunts the player.
std::string OwnEgg() {
    std::string out;
    void* born = nullptr;
    Seen before;
    if (!OnGT([&] {
            Load(Kind::Antibreather);
            before = Live(Kind::Antibreather);
            const uint32_t was = CB::RefusalTotal();
            FVector at{};
            void* const egg = Near(3000.f, 45.f, at) ? Stand(L"wolfgangEggs_C", at) : nullptr;
            if (!egg || !HitEgg(egg, Me())) {
                out = "INVALID the guest's egg call did not run";
                return;
            }
            const std::vector<void*> fresh = NewSince(Kind::Antibreather, before);
            if (fresh.size() == 1)
                born = fresh.front();
            else if (CB::RefusalTotal() != was)
                out = "FAIL the guest's own egg was refused";
            else
                out = TU::Text("INVALID the guest's egg bore %zu", fresh.size());
        }))
        return "INVALID the egg task faulted";
    if (!born) return out;
    if (!OnGT([&] {
            const std::vector<void*> fresh = NewSince(Kind::Antibreather, before);
            if (fresh.size() != 1 || fresh.front() != born)
                out = "FAIL the guest's own antibreather did not live";
            else if (HasElement(born))
                out = "FAIL the guest's own antibreather is a copy";
            else
                out = "ok";
            E::DestroyActor(born);
        }))
        return "INVALID the egg task faulted";
    return out;
}

// The guest's own bomb bottle, broken 30 m away, lights its own two fires, which are taken away once judged.
std::string OwnFire() {
    std::string out;
    if (!OnGT([&] {
            Load(Kind::Fire);
            FVector at{};
            void* const bottle = Near(3000.f, 0.f, at) ? Stand(L"prop_bombBottle_C", at) : nullptr;
            const Seen before = Live(Kind::Fire);
            const uint32_t was = CB::RefusalsOf(ClassName(Kind::Fire));
            if (!bottle || !BreakBottle(bottle)) {
                out = "INVALID the guest's bottle could not be broken";
                return;
            }
            const std::vector<void*> fires = NewSince(Kind::Fire, before);
            if (CB::RefusalsOf(ClassName(Kind::Fire)) != was)
                out = "FAIL the guest's own bottle was refused its fire";
            else if (fires.empty())
                out = "INVALID the guest's bottle tried no fire (its ground trace)";
            else if (fires.size() != 2)
                out = TU::Text("FAIL the guest's own bottle lit %zu fires, not 2", fires.size());
            else
                out = "ok";
            for (void* const one : fires) E::DestroyActor(one);
        }))
        return "INVALID the bottle task faulted";
    return out;
}

size_t NewTvs() {
    return NewSince(Kind::TvFloor, SeenOf(Kind::TvFloor)).size() + NewSince(Kind::TvFloor1, SeenOf(Kind::TvFloor1)).size();
}

// A second for a TV a spawner here would make a frame after its begin play.
bool SecondTv(size_t want) {
    bool more = false;
    for (int i = 0; i < 10 && !more; ++i) {
        ::Sleep(100);
        OnGT([&] { more = NewTvs() > want; });
    }
    return more;
}

// The host's spawner left him one TV of the kind: here its copy, and nothing of this machine's own.
std::string TvCopy(std::istringstream& args) {
    uint32_t k = 0;
    args >> k;
    const Kind kind = static_cast<Kind>(k);
    if (!Poll("the copy of the host's TV", 40, [&] {
            for (void* const one : NewSince(kind, SeenOf(kind)))
                if (HasElement(one)) return true;
            return false;
        }))
        return "FAIL the guest has no copy of the host's TV";
    if (SecondTv(1)) return "FAIL the host's spawner left the guest a TV of its own beside the host's";
    return "ok";
}

// A spawner of the guest's own: its begin play is refused and it makes no TV.
std::string OwnTv() {
    std::string out;
    void* spawner = nullptr;
    size_t was = 0;
    if (!OnGT([&] {
            was = NewTvs();
            const uint64_t refused = coop::spawn_authority::RefusalCount("tvSpawner.ReceiveBeginPlay");
            FVector at{};
            spawner = Near(300.f, 180.f, at) ? Stand(L"prop_tvSpawner_C", at) : nullptr;
            if (!spawner)
                out = "INVALID the guest's TV spawner could not be stood";
            else if (coop::spawn_authority::RefusalCount("tvSpawner.ReceiveBeginPlay") == refused)
                out = "unrefused";
        }))
        return "INVALID the spawner task faulted";
    if (!out.empty() && out != "unrefused") return out;
    const bool made = SecondTv(was);
    if (made) return "FAIL the guest's own spawner made a TV";
    if (!out.empty()) return "FAIL the guest's own spawner was not refused";
    OnGT([&] { E::DestroyActor(spawner); });
    return "ok";
}

// ---- the two private steps and the walk ----

std::string Apart() {
    FVector goal{};
    bool found = false;
    if (!OnGT([&] {
            FVector him{};
            if (!At(HostPuppet(), him)) return;
            for (int i = 0; i < 8 && !found; ++i) {
                FVector at{};
                if (Beside(him, 9000.f, 45.f * i, at) && std::hypot(at.X - him.X, at.Y - him.Y) >= 7500.f) {
                    goal = at;
                    found = true;
                }
            }
        }))
        return "INVALID the walk's task faulted";
    if (!found) return "INVALID no ground 75 m from the host is on the NavMesh";
    harness::autotest::meet::WalkToPoint(TU::Tag(), goal, 300.f, "90 m from the host");
    bool apart = false;
    OnGT([&] {
        FVector me{}, him{};
        apart = At(Me(), me) && At(HostPuppet(), him) && std::hypot(me.X - him.X, me.Y - him.Y) >= 7000.f;
    });
    return apart ? "ok" : "INVALID the guest could not walk 70 m from the host";
}

std::string Thief() {
    std::string out;
    Seen& before = SeenOf(Kind::Slapper);
    uint32_t was = 0;
    if (!OnGT([&] {
            FVector him{};
            if (!At(HostPuppet(), him)) {
                out = "INVALID no host puppet";
            } else if (!SlapperFree()) {
                out = "INVALID the guest's gamemode already counts a slapper or a boar invasion";
            } else {
                Load(Kind::Slapper);
                before = Live(Kind::Slapper);
                was = CB::RefusalsOf(ClassName(Kind::Slapper));
                if (!StandThief(him)) out = "INVALID the guest's pillow could not be stood";
            }
        }))
        return "INVALID the pillow task faulted";
    if (!out.empty()) return out;
    bool refused = false;
    if (!Poll("the slapper at the guest's own pillow", 90, [&] {
            refused = CB::RefusalsOf(ClassName(Kind::Slapper)) != was;
            return refused || !NewSince(Kind::Slapper, before).empty();
        }))
        return "INVALID no slapper came to the guest's pillow";
    return refused ? "FAIL the guest's own slapper was refused" : "ok";
}

// `presses` presses of the spawn tool with `pick`, a row of `kind`, by a player with the cheats: no birth here, no line,
// and each is asked of the host.
std::string ToolGun(Kind kind, const wchar_t* pick, uint32_t presses) {
    if (!Poll("the host's grant of the spawn menu", 60, [] {
            return LG::Has(coop::permissions::grants::Projected::SandboxMenu) &&
                   LG::Has(coop::permissions::grants::Projected::Cheats);
        }))
        return "INVALID the spawn menu's grant never arrived";
    std::string out;
    if (!OnGT([&] {
            namespace CR = ue_wrap::class_resolve;
            void* const tool = CR::ResolveClass(L"tool_spawn_C", CR::AnyFamily(), CR::Load::Immediate).cls;
            CR::ResolveClass(ue_wrap::dish_writers::kToolgunClass, CR::AnyFamily(), CR::Load::Immediate);
            void* const me = Me();
            FVector at{};
            if (!At(me, at) || !tool) {
                out = "INVALID no player or no spawn tool class";
                return;
            }
            void* const gun = ue_wrap::dish_writers::SpawnToolgun(FVector{at.X + 100.f, at.Y, at.Z});
            if (!gun) {
                out = "INVALID no toolgun could be stood";
                return;
            }
            Load(kind);
            const Seen before = Live(kind);
            const uint32_t refusals = CB::RefusalTotal();
            const uint64_t hints = HintRefusals();
            void* const cls = R::ClassOf(gun);
            ue_wrap::ParamFrame hold(R::FindDispatchFunctionCached(cls, L"playerHoldPre"));
            ue_wrap::ParamFrame press(R::FindDispatchFunctionCached(cls, L"playerHandUse_LMB"));
            const bool held = hold.valid() && hold.Set<void*>(L"player", me) && ue_wrap::Call(gun, hold);
            if (!held || !ue_wrap::toolgun::WritePick(gun, tool, pick)) {
                out = "INVALID the toolgun would not take the pick";
            } else {
                for (uint32_t i = 0; i < presses && out.empty(); ++i) {
                    const FVector ground{at.X + 250.f, at.Y, at.Z - 90.f};
                    if (!press.valid() || !press.Set<void*>(L"player", me) ||
                        !E::WriteMainPlayerHitResult(me, nullptr, nullptr, ground) || !ue_wrap::Call(gun, press))
                        out = "INVALID a press of the toolgun did not run";
                }
            }
            const uint32_t refused = CB::RefusalTotal() - refusals;
            const uint64_t said = HintRefusals() - hints;
            if (out.empty()) {
                if (!NewSince(kind, before).empty())
                    out = TU::Text("FAIL the guest's spawn tool bore a '%ls'", ClassName(kind));
                else if (refused != presses)
                    out = TU::Text("INVALID %u of the %u presses reached a birth", refused, presses);
                else if (said != 0)
                    out = TU::Text("FAIL %llu refusal lines stand for presses that were the host's to make",
                                   static_cast<unsigned long long>(said));
                else
                    out = "ok";
            }
            E::DestroyActor(gun);
        }))
        return "INVALID the toolgun task faulted";
    return out;
}

// ---- after the rejoin ----

std::string Counts(std::istringstream& args) {
    std::vector<std::pair<Kind, uint32_t>> want;
    uint32_t k = 0, n = 0;
    while (args >> k >> n) want.emplace_back(static_cast<Kind>(k), n);
    std::string out = "ok";
    if (!OnGT([&] {
            for (const auto& one : want) {
                const uint32_t got = Alive(one.first);
                if (got == one.second) continue;
                out = TU::Text("FAIL the rejoined guest has %u '%ls', the host %u", got, ClassName(one.first), one.second);
                return;
            }
        }))
        return "INVALID the count task faulted";
    return out;
}

std::string Run(const std::string& text) {
    std::istringstream args(text);
    std::string verb, what;
    args >> verb;
    if (verb == "snap") return Snap(args);
    if (verb == "judge") return Judge(args);
    if (verb == "made") return MadeHere(args);
    if (verb == "kept") return Kept(args);
    if (verb == "copy") return Copy(args);
    if (verb == "own") {
        args >> what;
        if (what == "krampus") return OwnKrampus();
        if (what == "slithers") return OwnSlithers();
        if (what == "treehouse") return OwnTreehouse();
        if (what == "egg") return OwnEgg();
        if (what == "fire") return OwnFire();
        if (what == "tv") return OwnTv();
    }
    if (verb == "tv") return TvCopy(args);
    if (verb == "apart") return Apart();
    if (verb == "thief") return Thief();
    if (verb == "toolgun") return ToolGun(Kind::Zombie, L"zombie", 2);
    if (verb == "toolactor") return ToolGun(Kind::Wendussy, L"wendigo_npc", 1);
    if (verb == "rejoin") return "ok";
    if (verb == "counts") return Counts(args);
    return "INVALID no such command: " + text;
}

}  // namespace

void RunGuest() {
    TU::RunGuest(
        // Joined, the world's creatures adopted and the leftover ones swept: what the host stood is all here.
        [] {
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle &&
                   coop::npc_adoption::GhostSweepDone();
        },
        // The rig kills this guest and relaunches it at this line (--rejoin-marker).
        "rejoin", [] { UE_LOGI("births: the guest is ready to rejoin"); },
        [](int, const std::string& command) {
            OnGT([] { TU::Heal(); });
            return Run(command);
        });
}

}  // namespace coop::dev::births_drill::detail
