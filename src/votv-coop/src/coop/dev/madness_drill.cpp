// coop/dev/madness_drill.cpp -- see coop/dev/madness_drill.h.

#include "coop/dev/madness_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/served_player.h"
#include "coop/dev/director/director.h"  // LookAt
#include "coop/dev/drill_hand.h"         // the fire key's press and release
#include "coop/dev/drill_marker.h"
#include "coop/dev/frame_gaps.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"  // LocalHandActor
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/save/save_transfer.h"  // WorldTakenFor
#include "coop/session/teleport_client.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_outbox.h"    // Drained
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
constexpr const wchar_t* kGrunt = L"prop_grunt_C";
constexpr const wchar_t* kGuns[] = {L"prop_funGun_auto_mc_C", L"prop_funGun_mc_C", L"prop_funGun_minigun_mc_C",
                                    L"prop_funGun_pistol_mc_C", L"prop_funGun_shotgun_mc_C"};
constexpr int   kGunCount = 5;
constexpr float kApartCm = 30000.f;   // the guest's own zone, well past the 100 m of one
constexpr float kGunsCm = 2500.f;     // the guns lie where they were dropped, or rolled a little
constexpr float kGruntCm = 6000.f;    // the game's 50 m about the player, with room to have walked
constexpr DWORD kSettleMs = 2000;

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

// The kills the master's count shows, -1 while it has none.
int Kills() {
    void* const widget = ObjectOf(Master(), L"killcount");
    const int32_t off = widget ? R::FindPropertyOffset(R::ClassOf(widget), L"count") : -1;
    int32_t n = -1;
    if (off >= 0) std::memcpy(&n, static_cast<const uint8_t*>(widget) + off, sizeof(n));
    return n;
}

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

struct Shown { int master = 0, track = 0, kills = -1, gunsNear = 0, guns = 0, gruntsNear = 0, grunts = 0; };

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
    return s;
}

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

// ---- the guest's own shots ----

constexpr int kShots = 16;      // past what any measured gun needs to end a grunt: 1, 4 and 10
constexpr int kAimTries = 600;  // a bound on the aims tried; the count of shots that left says what came of them

ue_wrap::CachedObjRef g_target;  // the guest's copy of the grunt it shoots at

template <class T>
T FieldOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    T v{};
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v;
}

float TargetHealth() { return FieldOf<float>(g_target.Get(), L"health"); }

// The camera turned at the copy; false once the copy has ended. Game thread.
bool Aim() {
    void* const me = PL::Registry::Get().Local();
    FVector at{};
    if (!me || TargetHealth() <= 0.f || !E::TryGetActorLocation(g_target.Get(), at)) return false;
    E::SetControlRotation(E::GetController(me), coop::director::LookAt(E::GetCameraLocation(), at));
    return true;
}

// One press and release of the fire key, when the gun's own reload lets it. False to stop: the copy has ended, or the
// hand holds nothing. Game thread.
bool FireOnce(int& shots, int& hits) {
    void* const me = PL::Registry::Get().Local();
    void* const gun = coop::hand_item::LocalHandActor();
    const float health = TargetHealth();
    if (!me || !gun || health <= 0.f) return false;
    const int ammo = FieldOf<int>(gun, L"ammo_primary");
    if (FieldOf<float>(gun, L"reload_primary") > 0.f || ammo <= 0) return true;
    if (!coop::dev::drill_hand::PressFire(me) || !coop::dev::drill_hand::ReleaseFire(me)) return false;
    if (FieldOf<int>(gun, L"ammo_primary") >= ammo) return true;  // the press did not reach the gun
    ++shots;
    if (TargetHealth() < health) ++hits;
    return true;
}

// The gun in the hand fired at the copy of the grunt at `spot`, until the copy ends or kShots have left it.
std::string Shoot(const FVector& spot) {
    coop::dev::frame_gaps::Start();
    if (!TU::Poll("a copy of the host's grunt", 15, [&] {
            g_target.Set(Nearest(kGrunt, spot, 500.f));
            return g_target.Get() != nullptr;
        }))
        return "INVALID no copy of the host's grunt came";
    uint64_t sent = 0;
    TU::OnGT([&] { sent = coop::shots::GetCounters().hitMsgsSent; });
    int  shots = 0, hits = 0;
    bool on = true;
    for (int i = 0; i < kAimTries && shots < kShots && on; ++i) {
        TU::OnGT([&] { on = Aim(); });
        if (!on) break;
        const uint64_t from = coop::dev::frame_gaps::Serial();  // the camera follows the aim at the next frame
        for (int w = 0; w < 100 && coop::dev::frame_gaps::Serial() < from + 2; ++w) ::Sleep(5);
        TU::OnGT([&] { on = FireOnce(shots, hits); });
    }
    bool ended = false;
    TU::OnGT([&] {
        ended = TargetHealth() <= 0.f;
        sent = coop::shots::GetCounters().hitMsgsSent - sent;
    });
    return TU::Text("ok %d %d %llu %d", shots, hits, static_cast<unsigned long long>(sent), ended ? 1 : 0);
}

// The host's mark awaited, the guest's hit reports gone, then the mark sent back behind them: whether the copy has ended.
std::string Fence(uint32_t token) {
    if (!TU::AwaitMark(DM::Tag::kMadness, token)) return "INVALID the host's mark never came";
    if (!TU::Poll("the guest's hit reports to go", 30, [] { return coop::shots::outbox::Drained(); }))
        return "INVALID the guest's hit reports never left";
    bool sent = false, ended = false;
    TU::OnGT([&] {
        sent = DM::Send(harness::session_runtime::Session(), DM::Tag::kMadness, token);
        ended = TargetHealth() <= 0.f;
    });
    if (!sent) return "INVALID the guest's mark was not sent";
    return ended ? "ok 1" : "ok 0";
}

std::string RunCommand(int, const std::string& command) {
    if (command.compare(0, 5, "take ") == 0) return Take(std::wstring(command.begin() + 5, command.end()));
    if (command.compare(0, 6, "shoot ") == 0) {
        FVector spot{};
        if (sscanf_s(command.c_str() + 6, "%f %f %f", &spot.X, &spot.Y, &spot.Z) != 3) return "INVALID no spot to shoot at";
        return Shoot(spot);
    }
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
        return TU::Text("ok %d %d %d %d %d %d %d", s.master, s.track, s.kills, s.gunsNear, s.guns, s.gruntsNear, s.grunts);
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
// last answer in `s`, or with a verdict said.
template <class Pred>
bool GuestShows(int seconds, Shown& s, Pred pred) {
    for (int i = 0; i < seconds; ++i) {
        std::string text;
        if (TU::Ask("shown", 30, text) != TU::Answer::Ok) return false;
        if (sscanf_s(text.c_str(), "%d %d %d %d %d %d %d", &s.master, &s.track, &s.kills, &s.gunsNear, &s.guns,
                     &s.gruntsNear, &s.grunts) != 7)
            return TU::Invalid("the guest's answer did not read: %s", text.c_str()), false;
        if (pred(s)) return true;
        ::Sleep(1000);
    }
    return false;
}

bool GuestAt(FVector& at) {
    void* const puppet = DS::Puppet();
    return puppet && E::TryGetActorLocation(puppet, at);
}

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

bool GuestBegan() {
    Shown s;
    if (GuestShows(20, s, [](const Shown& g) { return g.master == 1 && g.track == 1; })) return true;
    if (!TU::Over()) TU::Fail("the event never began on the guest: master %d, track %d", s.master, s.track);
    return false;
}

// Five guns lie by the guest, on both games, and the two games hold as many in all.
bool GunsMatch() {
    Shown s;
    GuestShows(20, s, [](const Shown& g) { return g.gunsNear >= kGunCount; });
    if (TU::Over()) return false;
    ::Sleep(kSettleMs);  // a gun of the guest's own has come by then
    GuestShows(1, s, [](const Shown&) { return true; });
    if (TU::Over()) return false;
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

bool KillsMatch(const char* what) {
    Shown s;
    int   host = -1;
    if (GuestShows(20, s, [&](const Shown& g) {
            TU::OnGT([&] { host = Kills(); });
            return host > 0 && g.kills == host;
        }))
        return true;
    if (!TU::Over()) TU::Fail("%s: the host counts %d, the guest %d", what, host, s.kills);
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
    float from = 0.f;
    if (!RunOnMaster(L"spawnGrunt")) return TU::Invalid("the host's grunt roll did not run"), false;
    if (!TU::Poll("a grunt for the guest", 5, [&] {
            const Hunter h = HunterOfGuest();
            hunter.Set(h.grunt);
            from = h.cm;
            return h.grunt != nullptr;
        }))
        return TU::Fail("a roll made no grunt about the guest and after it"), false;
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
        return TU::Fail("the grunt made for the guest did not come at it: %.0f cm away, then %.0f", from, now), false;
    Shown s;
    if (GuestShows(10, s, [](const Shown& g) { return g.gruntsNear > 0; })) return true;
    if (!TU::Over()) TU::Fail("the guest sees no grunt by it (%d in all)", s.grunts);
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
    int   left = -1;
    if (!GuestShows(60, s, [&](const Shown& g) {
            TU::OnGT([&] { left = Grunts({}).all; });
            return g.master == 0 && g.grunts == 0 && left == 0;
        })) {
        if (!TU::Over())
            TU::Fail("the event did not end on both games: the guest's master %d, grunts %d on the guest and %d on the host",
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
    if (!GuestBegan() || !KillsMatch("the kills before the guest came")) return;
    Shown  s;
    int    host = -1;
    if (!GuestShows(30, s, [&](const Shown& g) {
            TU::OnGT([&] { host = Guns({}).all; });
            return host == 2 * kGunCount && g.guns == host;
        })) {
        if (!TU::Over())
            TU::Fail("the guns: %d on the host and %d on the guest, not five of the host's and five of the guest's", host, s.guns);
        return;
    }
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
    if (!DS::GuestAlive() || !TU::Asked("guard", 30) || !GuestBegan()) return;
    if (!TU::Poll("the returned guest's pose", 60, [] {
            coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(1);
            return rp && rp->HasPose();
        }))
        return TU::Invalid("the returned guest never showed a pose");
    ::Sleep(kSettleMs);  // a second set would be given at the first tick that places the guest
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

// ---- the guest's shots, judged by the host's count ----

constexpr float kShotCm = 800.f;  // past the hand's reach, so the fire key shoots

// The grunts standing on the host are ended, so the line holds the one grunt. Each is a kill, counted before the judged one.
void ClearGrunts() {
    std::vector<void*> all;
    WI::ForEach(
        kGrunt, [](void* ctx, void* obj) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }, &all);
    for (void* grunt : all) E::DestroyActor(grunt);
}

// The grunt counted by the event's count, as the master's own spawnGrunt hands it.
void CountedBy(void* grunt, void* master) {
    void* const widget = ObjectOf(master, L"killcount");
    const int32_t off = widget ? R::FindPropertyOffset(R::ClassOf(grunt), L"killcount") : -1;
    if (off >= 0) std::memcpy(static_cast<uint8_t*>(grunt) + off, &widget, sizeof(widget));
}

// One gun's measure: a grunt of the event's count stands ahead of the guest, which shoots it with `cls` by the fire key,
// and the host's count says whether the shots reached the host. False on an answer that ends the run; `passed` is the gun's.
bool Measure(const wchar_t* cls, const char* name, bool& passed) {
    TU::StepIs(name);
    TU::OnGT([] { ClearGrunts(); });
    ::Sleep(kSettleMs);
    const std::wstring wide(cls);
    if (!TU::Asked("take " + std::string(wide.begin(), wide.end()), 60)) return false;
    const bool uncounted = CF::ResolveEnum(coop::config_registry::rows::madness_red) == "count";
    ue_wrap::CachedObjRef grunt;
    FVector spot{};
    int     count0 = -1;
    TU::OnGT([&] {
        void* const puppet = DS::Puppet();
        if (!puppet || !DS::PlaceAhead(puppet, kShotCm, spot)) return;
        void* const stood = ue_wrap::item_spawn::Spawn(kGrunt, spot);
        if (!stood) return;
        E::SetActorTickEnabled(stood, false);  // its run is its tick's: it stands where the line is
        if (!uncounted) CountedBy(stood, Master());
        count0 = Kills();
        grunt.Set(stood);
    });
    if (!grunt.Raw()) return TU::Invalid("the host could stand no grunt ahead of the guest"), false;
    std::string answer;
    if (TU::Ask(TU::Text("shoot %.0f %.0f %.0f", spot.X, spot.Y, spot.Z), 120, answer) != TU::Answer::Ok) return false;
    int                shots = 0, hits = 0, endedAtShots = 0;
    unsigned long long msgs = 0;
    if (sscanf_s(answer.c_str(), "%d %d %llu %d", &shots, &hits, &msgs, &endedAtShots) != 4)
        return TU::Invalid("the guest's answer did not read: %s", answer.c_str()), false;
    if (shots == 0) return TU::Invalid("no shot left the %hs: the line to the grunt was not clear", name), false;
    const uint32_t token = TU::Mark(DM::Tag::kMadness);
    std::string    ended;
    if (!token || TU::Ask(TU::Text("fence %u", token), 90, ended) != TU::Answer::Ok) return false;
    if (!TU::Poll("the guest's mark back", 60, [&] { return DM::Last(DM::Tag::kMadness) >= token; }))
        return TU::Invalid("the guest's mark never came back"), false;
    ::Sleep(kSettleMs);  // the hits ahead of the mark are judged, and a grunt they ended is gone
    int  count = -1;
    bool gone = false;
    TU::OnGT([&] {
        count = Kills();
        gone = !grunt.Alive();
    });
    passed = gone && count == count0 + 1;
    UE_LOGI("madness: %hs: %d shot(s) fired by the guest, %d hit(s) seen on its copy, %llu hit message(s) sent, its copy "
            "ended=%hs; the host's grunt ended=%d, its count %d -> %d -- %hs",
            name, shots, hits, msgs, ended.c_str(), gone ? 1 : 0, count0, count, passed ? "PASS" : "FAIL");
    return true;
}

// The guest's shots with the guns the event gives, by the fire key: each counts only when the host's count rose by one.
void Shots() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("stage");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (!TU::Asked("guard", 30) || !SendGuestAway()) return;

    TU::StepIs("guns");
    if (!Begin() || !GuestBegan() || !HostCounts() || !GunsMatch()) return;
    TU::StepPassed();

    // Every gun is measured and said at once, so one launch tells all three; the run's verdict follows the last.
    struct Measured { const wchar_t* cls; const char* name; };
    constexpr Measured kMeasured[] = {{L"prop_funGun_pistol_mc_C", "pistol_mc"},
                                      {L"prop_funGun_mc_C", "funGun_mc"},
                                      {L"prop_funGun_auto_mc_C", "auto_mc"}};
    std::string failed;
    for (const Measured& gun : kMeasured) {
        bool passed = false;
        if (!Measure(gun.cls, gun.name, passed)) return;
        if (passed) TU::StepPassed();
        else failed += std::string(" ") + gun.name;
    }
    if (!failed.empty()) return TU::Fail("the guest's shots did not count on the host with%s", failed.c_str());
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
