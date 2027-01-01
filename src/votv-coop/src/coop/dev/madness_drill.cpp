// coop/dev/madness_drill.cpp -- see coop/dev/madness_drill.h.

#include "coop/dev/madness_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)
#include "madness_drill_detail.h"
#include "roll_drill_detail.h"     // GuestJoined (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/class_load_wait.h"  // AnyParked
#include "coop/net/session.h"
#include "coop/player/hand_item.h"  // LocalHandActor
#include "coop/player/players_registry.h"
#include "coop/props/host_spawn_watcher.h"  // IsPendingSpawn
#include "coop/save/save_transfer.h"  // WorldTakenFor
#include "coop/session/teleport_client.h"
#include "coop/world/madness_sync.h"   // IsCopy, dev::GunsDecided
#include "coop/world/shared_births.h"  // RefusalsOf

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // CallMainPlayerHoldObject
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::madness_drill {
namespace {

namespace CF = coop::config;
namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace TU = coop::dev::drill_turns;
namespace WI = ue_wrap::world_instances;
using ue_wrap::FVector;

constexpr const wchar_t* kMaster = L"madnessCombatMaster_C";
constexpr const wchar_t* kGuns[] = {L"prop_funGun_auto_mc_C", L"prop_funGun_mc_C", L"prop_funGun_minigun_mc_C",
                                    L"prop_funGun_pistol_mc_C", L"prop_funGun_shotgun_mc_C"};
constexpr int   kGunCount = 5;
constexpr float kApartCm = 30000.f;   // the guest's own zone, well past the 100 m of one
constexpr float kGunsCm = 2500.f;     // the guns lie where they were dropped, or rolled a little
constexpr float kGruntCm = 6000.f;    // the game's 50 m about the player, with room to have walked

float Flat(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// How many of `cls` stand in this world, and how many within `reach` of `at`.
struct Tally { FVector at; float reach; int near_ = 0; int all = 0; };
void Count(const wchar_t* cls, Tally& t) {
    WI::ForEach(
        cls,
        [](void* ctx, void* obj) {
            Tally& tally = *static_cast<Tally*>(ctx);
            FVector p{};
            ++tally.all;
            if (E::TryGetActorLocation(obj, p) && Flat(p, tally.at) < tally.reach) ++tally.near_;
        },
        &t);
}

Tally Guns(const FVector& at) {
    Tally t{at, kGunsCm};
    for (const wchar_t* gun : kGuns) Count(gun, t);
    return t;
}

Tally Grunts(const FVector& at) {
    Tally t{at, kGruntCm};
    Count(kGrunt, t);
    return t;
}

}  // namespace

void* Master() {
    void* one = nullptr;
    return WI::Find(kMaster, &one, 1) > 0 ? one : nullptr;
}

void* ObjectOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v;
}

int Kills() {
    void* const widget = ObjectOf(Master(), L"killcount");
    const int32_t off = widget ? R::FindPropertyOffset(R::ClassOf(widget), L"count") : -1;
    int32_t n = -1;
    if (off >= 0) std::memcpy(&n, static_cast<const uint8_t*>(widget) + off, sizeof(n));
    return n;
}

namespace {

bool RunOnMaster(const wchar_t* fn) {
    bool ran = false;
    TU::OnGT([&] {
        void* const master = Master();
        ue_wrap::ParamFrame f(master ? R::FindDispatchFunctionCached(R::ClassOf(master), fn) : nullptr);
        ran = f.valid() && ue_wrap::Call(master, f);
    });
    return ran;
}

// ---- what a game shows of the event ----

struct Shown { int master = 0, track = 0, kills = -1, gunsNear = 0, guns = 0, gruntsNear = 0, grunts = 0, running = 0; };

Shown Here() {
    Shown s;
    void* const me = PL::Registry::Get().Local();
    FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return s;
    void* const master = Master();
    const Tally guns = Guns(at), grunts = Grunts(at);
    s.master = master ? 1 : 0;
    s.track = master && E::IsAudioComponentPlaying(ObjectOf(master, L"MC_music")) ? 1 : 0;
    s.kills = Kills();
    s.gunsNear = guns.near_;
    s.guns = guns.all;
    s.gruntsNear = grunts.near_;
    s.grunts = grunts.all;
    s.running = master && coop::madness_sync::IsCopy(master) ? 1 : 0;  // the copy the host's end has not reached
    return s;
}

// A Shown as one answer, and read back from it.
std::string Answer(const Shown& s) {
    return TU::Text("ok %d %d %d %d %d %d %d %d", s.master, s.track, s.kills, s.gunsNear, s.guns, s.gruntsNear, s.grunts,
                    s.running);
}
bool Read(const std::string& text, Shown& s) {
    if (sscanf_s(text.c_str(), "%d %d %d %d %d %d %d %d", &s.master, &s.track, &s.kills, &s.gunsNear, &s.guns,
                 &s.gruntsNear, &s.grunts, &s.running) == 8)
        return true;
    TU::Invalid("the guest's answer did not read: %s", text.c_str());
    return false;
}

// The guest's answer once the host's marker `token` is behind what it was told and no birth it was told waits for its
// class; with `counted`, once its copy's count stands too and the lane has applied the score it owed.
std::string AtMark(uint32_t token, bool counted) {
    if (!TU::AwaitMark(DM::Tag::kMadness, token)) return "INVALID the host's marker never came";
    bool stood = false;
    if (!TU::Poll("the births told and the copy's count", 30, [&] {
            if (coop::element::class_load_wait::AnyParked("PropSpawn")) return false;
            if (!counted || stood) return true;
            stood = Kills() >= 0;
            return false;
        }))
        return "INVALID a birth still waited for its class, or the guest's copy never showed its count";
    Shown s;
    TU::OnGT([&] { s = Here(); });
    return Answer(s);
}

}  // namespace

// The actor of `cls` nearest `at` within `cm`, or null.
void* Nearest(const wchar_t* cls, const FVector& at, float cm) {
    struct Best { FVector at; float cm; void* found = nullptr; } best{at, cm};
    WI::ForEach(
        cls,
        [](void* ctx, void* obj) {
            Best& b = *static_cast<Best*>(ctx);
            FVector p{};
            if (!E::TryGetActorLocation(obj, p) || Flat(p, b.at) >= b.cm) return;
            b.cm = Flat(p, b.at);
            b.found = obj;
        },
        &best);
    return best.found;
}

namespace {

// The class of what this player's hand holds, empty when it holds nothing. Game thread.
std::wstring HeldClass() {
    void* const held = coop::hand_item::LocalHandActor();
    return held ? R::ClassNameOf(held) : std::wstring();
}

// The guest takes into its hand the event's gun of `cls` nearest it, by the hand key's own verb.
std::string Take(const std::wstring& cls) {
    bool ran = false;
    TU::OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        FVector at{};
        if (!me || !E::TryGetActorLocation(me, at)) return;
        void* const gun = Nearest(cls.c_str(), at, kGunsCm);
        bool collected = false;
        ran = gun && E::CallMainPlayerHoldObject(me, gun, collected);
    });
    if (!ran) return "INVALID no gun of the event's could be taken";
    if (!TU::Poll("the gun in the hand", 15, [&] { return HeldClass() == cls; }))
        return "INVALID the hand never showed the gun";
    return "ok";
}

std::string RunCommand(int, const std::string& command) {
    if (command.compare(0, 5, "take ") == 0) return Take(std::wstring(command.begin() + 5, command.end()));
    if (command.compare(0, 6, "shoot ") == 0)
        return Shoot(static_cast<uint32_t>(std::strtoul(command.c_str() + 6, nullptr, 10)));
    if (command.compare(0, 6, "fence ") == 0)
        return Fence(static_cast<uint32_t>(std::strtoul(command.c_str() + 6, nullptr, 10)));
    if (command == "held") {
        std::wstring held;
        TU::OnGT([&] { held = HeldClass(); });
        return "ok " + (held.empty() ? std::string("nothing") : std::string(held.begin(), held.end()));
    }
    if (command == "rejoin") return "ok";
    if (command == "shown") {
        Shown s;
        TU::OnGT([&] { s = Here(); });
        return Answer(s);
    }
    if (command.compare(0, 7, "atmark ") == 0) {
        uint32_t token = 0;
        int counted = 0;
        if (sscanf_s(command.c_str() + 7, "%u %d", &token, &counted) != 2) return "INVALID no marker to judge at";
        return AtMark(token, counted != 0);
    }
    // The host's guns land where the copy's own would, and the join's matching by place would take one for the other: what
    // tells them apart is that the copy's births were refused.
    if (command == "refused") {
        uint32_t n = 0;
        TU::OnGT([&] { for (const wchar_t* gun : kGuns) n += coop::shared_births::RefusalsOf(gun); });
        return n == kGunCount ? "ok" : TU::Text("FAIL the guest's copy of the event made guns of its own: %u of 5 refused", n);
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

// Asks what the guest's game shows, once a second, until `pred` holds of it: true then, and false after `seconds` with the
// last answer in `s`, or with a verdict said. For what no word of the host's tells: a run that ends unmet is INVALID.
template <class Pred>
bool GuestShows(int seconds, Shown& s, Pred pred) {
    for (int i = 0; i < seconds; ++i) {
        std::string text;
        if (TU::Ask("shown", 30, text) != TU::Answer::Ok || !Read(text, s)) return false;
        if (pred(s)) return true;
        ::Sleep(1000);
    }
    return false;
}

bool GuestAt(FVector& at) {
    void* const puppet = DS::Puppet();
    return puppet && E::TryGetActorLocation(puppet, at);
}

// The guest's game judged behind a marker, so what the host has said so far has reached it. False with a verdict said.
bool GuestAtMark(Shown& s, bool counted) {
    const uint32_t token = TU::Mark(DM::Tag::kMadness);
    std::string text;
    return token && TU::Ask(TU::Text("atmark %u %d", token, counted ? 1 : 0), 120, text) == TU::Answer::Ok && Read(text, s);
}

// A finished gun whose spawn has not gone out yet: the spawn watcher sends it at its next drain.
bool GunBirthPending() {
    bool pending = false;
    for (const wchar_t* gun : kGuns)
        WI::ForEach(
            gun,
            [](void* ctx, void* obj) {
                if (coop::host_spawn_watcher::IsPendingSpawn(obj)) *static_cast<bool*>(ctx) = true;
            },
            &pending);
    return pending;
}

// The host decides a ready guest's guns once its event's count stands. The guns it gave are sent before a marker is.
bool HostDecided() {
    if (TU::Poll("the host's decision on the guest's guns", 60,
                 [] { return coop::madness_sync::dev::GunsDecided(1) && !GunBirthPending(); }))
        return true;
    TU::Invalid("the host never decided the guest's guns, or never sent them");
    return false;
}

}  // namespace

// The guest stood on walkable ground 300 m from the host: a zone of its own.
bool SendGuestAway() {
    FVector to{};
    bool found = false, sent = false;
    TU::OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        FVector mine{};
        if (!me || !E::TryGetActorLocation(me, mine)) return;
        const uint8_t ground[] = {0};
        for (int i = 0; i < 16 && !found; ++i) {
            const float a = static_cast<float>(i) * 0.3927f;
            const float x = mine.X + kApartCm * std::cos(a), y = mine.Y + kApartCm * std::sin(a);
            ue_wrap::trace::Hit hit;
            FVector nav{};
            if (!ue_wrap::trace::LineHitForObjects(me, {x, y, mine.Z + 50000.f}, {x, y, mine.Z - 50000.f}, ground, 1,
                                                   nullptr, 0, &hit) ||
                !hit.blocked || !E::ProjectToNav(me, hit.point, {500.f, 500.f, 300.f}, &nav))
                continue;
            to = {nav.X, nav.Y, nav.Z + 150.f};
            found = true;
        }
        sent = found && coop::teleport_client::OrderToPose(harness::session_runtime::Session(), 1, to, {});
    });
    if (!sent) return TU::Invalid("no walkable ground 300 m from the host to send the guest to"), false;
    if (!TU::Poll("the guest to stand there", 30, [&] {
            FVector at{};
            return GuestAt(at) && Flat(at, to) < 1000.f;
        }))
        return TU::Invalid("the guest never stood 300 m from the host"), false;
    return true;
}

// The event begun by its master's birth, as the console command begins it.
bool Begin() {
    bool made = false;
    TU::OnGT([&] {
        void* const me = PL::Registry::Get().Local();
        FVector at{};
        made = me && E::TryGetActorLocation(me, at) && ue_wrap::item_spawn::Spawn(kMaster, at);
    });
    if (!made) return TU::Invalid("the host's event could not be begun"), false;
    return true;
}

bool HostCounts() {
    if (TU::Poll("the host's kill count", 20, [] { return Kills() >= 0; })) return true;
    TU::Invalid("the host's own event never showed its count");
    return false;
}

// The copy stands on the guest, judged behind the host's word of it; its track plays later, with no word of its own.
bool GuestBegan() {
    if (!TU::Poll("the guest's join closed", 600, [] { return coop::dev::roll_drill::detail::GuestJoined(); }))
        return TU::Invalid("the guest's join never closed"), false;
    Shown s;
    if (!GuestAtMark(s, false)) return false;
    if (s.master != 1) return TU::Fail("the event never began on the guest"), false;
    if (GuestShows(20, s, [](const Shown& g) { return g.track == 1; })) return true;
    if (!TU::Over()) TU::Invalid("the guest's track never played");
    return false;
}

// Five guns lie by the guest, on both games, and the two games hold as many in all: judged once the host has decided the
// guest's guns and the guest's copy has its count, by when it has made or been refused its own.
bool GunsMatch() {
    Shown s;
    if (!HostDecided() || !GuestAtMark(s, true)) return false;
    Tally host{};
    bool read = false;
    TU::OnGT([&] {
        FVector at{};
        read = GuestAt(at);
        host = Guns(at);
    });
    if (!read) return TU::Invalid("the guest's puppet did not read"), false;
    if (host.near_ != kGunCount) return TU::Fail("%d guns lie by the guest on the host, not five", host.near_), false;
    if (s.gunsNear != kGunCount || s.guns != host.all)
        return TU::Fail("the guest sees %d guns by it and %d in all, the host %d and %d", s.gunsNear, s.guns, host.near_,
                        host.all),
               false;
    return true;
}

namespace {

// The guest counts what the host does, judged behind a marker; a kill the host counts meanwhile may or may not be in.
bool KillsMatch(const char* what) {
    int before = -1, after = -1;
    if (!TU::Poll("the host's count to rise", 20, [&] { return (before = Kills()) > 0; }))
        return TU::Invalid("%s: the host counted nothing", what), false;
    Shown s;
    if (!GuestAtMark(s, true)) return false;
    TU::OnGT([&] { after = Kills(); });
    if (s.kills >= before && s.kills <= after) return true;
    TU::Fail("%s: the host counts %d, the guest %d", what, after, s.kills);
    return false;
}

// The grunt within the game's reach of the guest that chases the guest, nearest first.
struct Hunter { FVector at; void* grunt = nullptr; float cm = kGruntCm; };
Hunter HunterOfGuest() {
    Hunter h{};
    if (!GuestAt(h.at)) return h;
    WI::ForEach(
        kGrunt,
        [](void* ctx, void* obj) {
            Hunter& best = *static_cast<Hunter*>(ctx);
            FVector p{};
            if (SP::ServedSlot(obj) != 1 || !E::TryGetActorLocation(obj, p) || Flat(p, best.at) >= best.cm) return;
            best.cm = Flat(p, best.at);
            best.grunt = obj;
        },
        &h);
    return h;
}

bool GruntsHunt(ue_wrap::CachedObjRef& hunter) {
    if (!RunOnMaster(L"spawnGrunt")) return TU::Invalid("the host's grunt roll did not run"), false;
    Hunter made{};
    TU::OnGT([&] {
        made = HunterOfGuest();
        hunter.Set(made.grunt);
    });
    if (!made.grunt) return TU::Fail("a roll made no grunt about the guest and after it"), false;  // the roll is synchronous
    const float from = made.cm;
    Tally home{};
    TU::OnGT([&] {
        FVector at{};
        if (void* const me = PL::Registry::Get().Local(); me && E::TryGetActorLocation(me, at)) home = Grunts(at);
    });
    if (home.near_ == 0) return TU::Fail("the roll made no grunt about the host"), false;
    float now = from;
    if (!TU::Poll("the grunt to come at the guest", 60, [&] {
            FVector at{}, p{};
            if (!hunter.Get() || !GuestAt(at) || !E::TryGetActorLocation(hunter.Get(), p)) return false;
            now = Flat(p, at);
            return now < 400.f || now < from * 0.6f;
        }))
        return TU::Invalid("the grunt made for the guest did not come at it: %.0f cm away, then %.0f", from, now), false;
    Shown s;
    if (!GuestAtMark(s, true)) return false;
    if (s.gruntsNear > 0) return true;
    TU::Fail("the guest sees no grunt by it (%d in all)", s.grunts);
    return false;
}

void Play() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("stage");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (!TU::Asked("guard", 30) || !SendGuestAway()) return;

    TU::StepIs("start");
    if (!Begin() || !GuestBegan() || !HostCounts()) return;
    TU::StepPassed();

    TU::StepIs("guns");
    if (!GunsMatch() || !TU::Asked("refused", 30)) return;
    TU::StepPassed();

    TU::StepIs("grunts");
    ue_wrap::CachedObjRef hunter;
    if (!GruntsHunt(hunter)) return;
    TU::StepPassed();

    TU::StepIs("kills");
    bool killed = false;
    TU::OnGT([&] { killed = hunter.Get() && E::DestroyActor(hunter.Get()); });
    if (!killed) return TU::Invalid("the grunt was gone before it could be killed");
    if (!KillsMatch("a kill")) return;
    TU::StepPassed();

    TU::StepIs("end");
    if (!RunOnMaster(L"BndEvt__madnessCombatMaster_MC_music_K2Node_ComponentBoundEvent_0_OnAudioFinished__DelegateSignature"))
        return TU::Invalid("the host's track end did not run");
    Shown s;
    if (!GuestAtMark(s, false)) return;
    if (s.running) return TU::Fail("the host's end never reached the guest's copy");
    int left = -1;
    if (!GuestShows(60, s, [&](const Shown& g) {
            TU::OnGT([&] { left = Grunts({}).all; });
            return g.master == 0 && g.grunts == 0 && left == 0;
        })) {
        if (!TU::Over())
            TU::Invalid("the event never ended on both games: the guest's master %d, grunts %d on the guest and %d on the host",
                        s.master, s.grunts, left);
        return;
    }
    TU::StepPassed();
    TU::PassAll();
}

void Join() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;
    TU::StepIs("join");
    TU::OnGT([] { DS::GuardSelf(true); });
    bool early = false, ready = true, killed = false;
    if (!Begin() || !HostCounts()) return;
    if (!RunOnMaster(L"spawnGrunt")) return TU::Invalid("the host's grunt roll did not run");
    killed = TU::Poll("a grunt to kill", 5, [] {
        void* one = nullptr;
        return WI::Find(kGrunt, &one, 1) > 0 && E::DestroyActor(one);
    });
    TU::OnGT([&] { early = !coop::save_transfer::WorldTakenFor(1); });
    if (!early) return TU::Invalid("the guest's save was taken before the event began");
    if (!TU::Poll("the guest's save to be taken", 480, [] { return coop::save_transfer::WorldTakenFor(1); }))
        return TU::Invalid("no guest came for the save");
    if (!killed) return TU::Invalid("the host had no grunt to kill before the guest came");
    TU::OnGT([&] { ready = harness::session_runtime::Session().IsSlotWorldReady(1); });
    if (ready) return TU::Invalid("the guest was in the world before the event could be told of");
    if (!DS::GuestAlive()) return;
    TU::Asked("guard", 30);
    if (TU::Over()) return;
    bool on = false;
    TU::OnGT([&] { on = Master() != nullptr; });
    if (!on) return TU::Invalid("the host's event was over before the guest came");
    if (!GuestBegan() || !KillsMatch("the kills before the guest came") || !HostDecided()) return;
    int host = -1;
    TU::OnGT([&] { host = Guns({}).all; });
    Shown s;
    if (!GuestAtMark(s, true)) return;
    if (host != 2 * kGunCount || s.guns != host)
        return TU::Fail("the guns: %d on the host and %d on the guest, not five of the host's and five of the guest's", host,
                        s.guns);
    TU::StepPassed();
    TU::PassAll();
}

// How many of each of the event's guns stand in this world.
struct GunCounts { int n[kGunCount] = {}; };
GunCounts CountGuns() {
    GunCounts c;
    for (int i = 0; i < kGunCount; ++i) {
        Tally t{{}, 0.f};
        Count(kGuns[i], t);
        c.n[i] = t.all;
    }
    return c;
}

void Return() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("stage");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (!TU::Asked("guard", 30) || !SendGuestAway()) return;

    TU::StepIs("guns");
    if (!Begin() || !GuestBegan() || !HostCounts() || !GunsMatch()) return;
    TU::StepPassed();

    // One of the guns goes with the guest in its hand. A second set would grow every class of gun here; the gun in the
    // hand, dropped or lost, moves one class at most.
    TU::StepIs("return");
    if (!TU::Asked("take prop_funGun_pistol_mc_C", 60)) return;
    GunCounts before{}, after{};
    uint32_t left = 0;
    TU::OnGT([&] {
        before = CountGuns();
        left = harness::session_runtime::Session().peerGenerationForSlot(1);
    });
    if (!TU::Asked("rejoin", 60)) return;
    if (!TU::Poll("the guest to leave and come back", 600, [&] {
            const auto& s = harness::session_runtime::Session();
            const uint32_t now = s.peerGenerationForSlot(1);
            return now != 0 && now != left && s.IsSlotWorldReady(1);
        }))
        return TU::Invalid("the guest never came back");
    // A second set would be given as the host decides the returned guest's guns.
    if (!DS::GuestAlive() || !TU::Asked("guard", 30) || !GuestBegan() || !HostDecided()) return;
    std::string held;
    if (TU::Ask("held", 30, held) != TU::Answer::Ok) return;
    TU::OnGT([&] { after = CountGuns(); });
    int grew = 0;
    for (int i = 0; i < kGunCount; ++i) {
        if (after.n[i] > before.n[i]) ++grew;
        UE_LOGI("madness: %ls: %d here before the guest left, %d after it came back", kGuns[i], before.n[i], after.n[i]);
    }
    UE_LOGI("madness: the returned guest's hand holds %hs (it held the pistol when it left)", held.c_str());
    if (grew >= kGunCount - 1)
        return TU::Fail("the returned guest was given a second set: %d of the %d classes of gun grew", grew, kGunCount);
    TU::StepPassed();
    TU::PassAll();
}

void SayReadyToRejoin() { UE_LOGI("madness: guest ready to rejoin"); }

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    const std::string arm = CF::ResolveEnum(coop::config_registry::rows::madness_drill);
    if (arm == "off") return 0;
    TU::Open("madness", "madness");
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, "rejoin", &SayReadyToRejoin, &RunCommand);
    else if (arm == "play")
        Play();
    else if (arm == "return")
        Return();
    else if (arm == "shots")
        Shots();
    else
        Join();
    return 0;
}

}  // namespace coop::dev::madness_drill
