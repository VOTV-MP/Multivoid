// coop/dev/build_state_probe_p3a.cpp -- the building-state probe's third-part measure: what a host can perform for a client's
// act on a piece that stands. Logs `p3 <act> ...` lines; measures, judges nothing; the host runs
//   p1 -- customWall_C::fix by reflection on a damaged wall and on a full one.
//   p2 -- poster_C::actionOptionIndex(7), the take, with the client's puppet as `player`, then with the host's own player;
//         the client says what it sees of the new prop.
//   p3 -- K2_DestroyActor of an unfinished wall (the dismantle's destroy).
//   p4 -- buildWall(true) on an unfinished wall (the toolgun's build).
//   p5 -- customWall_C::addDamage and nail_C::addDamage by reflection, with a hit and an impact.
// and stages p6 for the client (build_state_probe_p3a_fix.cpp). Every wait is on an event or a rest; a bound only says
// UNMEASURED. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "building_state_drill_detail.h"

#include "coop/dev/drill_ground.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_key_index.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace PS = harness::autotest::peer_signal;
namespace PK = coop::prop_key_index;
namespace PD = coop::prop_drive_host;
namespace DG = coop::dev::drill_ground;
namespace HB = coop::hand_item;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace AL = ue_wrap::asset_load;
namespace BSD = coop::dev::building_state_drill::detail;

constexpr const wchar_t* kUnfinishedPath = L"/Game/objects/customWall_unfinished.customWall_unfinished_C";
constexpr const wchar_t* kPosterPath = L"/Game/objects/poster_c.poster_c_C";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";
constexpr const wchar_t* kNailPath = L"/Game/objects/nail.nail_C";

constexpr const char* kPosterSig[2] = {"p3_poster1", "p3_poster2"};   // host to client: the taken prop's key, or "none"
constexpr const char* kPosterAck[2] = {"p3_ack1", "p3_ack2"};         // client to host: its lines are out

constexpr uint64_t kFirstBoundMs = 900000;   // the client: the host reaches this part within this
constexpr uint64_t kPeerBoundMs = 300000;    // either peer: the other's next word comes within this
constexpr uint64_t kMirrorBoundMs = 90000;   // the client: the taken prop stands within this of the host's word
constexpr uint32_t kSetupBoundTicks = 3000;
constexpr uint32_t kStepBoundTicks = 3600;   // a step that waits on the game ends within this
constexpr uint32_t kWindowTicks = 60;        // an act's window: a line when it ends
constexpr int      kRestTicks = 60;
constexpr float    kWallYawDeg = 37.f;
const ue_wrap::FVector kImpact{0.f, 0.f, 100.f};

bool Alive(void* a) { return a && R::IsLive(a); }

// The instances of `cls` that stand now and were not in `before`.
std::vector<void*> Born(const wchar_t* cls, const std::vector<void*>& before) {
    std::vector<void*> out;
    for (void* a : Live(cls)) {
        bool known = false;
        for (void* b : before) known = known || a == b;
        if (!known) out.push_back(a);
    }
    return out;
}

void* Puppet() {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->actor() : nullptr;
}

void* LocalPlayer() { return coop::players::Registry::Get().Local(); }

// addDamage(actor, damage, hit, impact, skipSetting) as a swing makes it: `hit` is `hitter`'s own trace result written as a
// blocking hit on `target` and copied whole into the argument.
bool AddDamage(void* target, void* hitter, float damage) {
    void* fn = FnOf(target, L"addDamage");
    ue_wrap::ParamFrame f(fn);
    ue_wrap::FVector at{};
    if (!fn || !f.valid() || !E::TryGetActorLocation(target, at)) return false;
    const int32_t hitSize = R::FindParamSize(fn, L"hit");
    const int32_t fieldOff = R::FindPropertyOffset(R::ClassOf(hitter), L"hitResult");
    if (hitSize <= 0 || fieldOff < 0 || !E::WriteMainPlayerHitResult(hitter, target, nullptr, at)) return false;
    return f.Set<void*>(L"actor", hitter) && f.Set<float>(L"damage", damage) &&
           f.SetRaw(L"hit", static_cast<const char*>(hitter) + fieldOff, hitSize) &&
           f.Set<ue_wrap::FVector>(L"impact", kImpact) && ue_wrap::Call(target, f);
}

std::string AttachText(void* actor) {
    void* parent = nullptr;
    if (!Alive(actor)) return "gone";
    if (!E::GetAttachParentActor(actor, parent)) return "unread";
    return parent ? ClassOrNull(parent) + (parent == Puppet() ? "(the client's puppet)" : "") : std::string("none");
}

std::string HandText(void* player) {
    void* held = player ? ReadObjectField(player, L"holding_actor") : nullptr;
    return "holding_actor=" + (held ? ClassOrNull(held) + " " + TransformOf(held) : std::string("none"));
}

// ---- the host ----

enum class HS : uint8_t { Setup, StageKey, P1, P2Take, P2Ack, P3, P4, P5Wall, P5Spawn, P5Rest, P5Nail, P5Settle, P5Hit, WaitFix,
                          Window, End };

struct Host {
    HS       st = HS::Setup;
    HS       resume = HS::End;
    void   (*report)() = nullptr;
    uint32_t setupTick = 0, stepTick = 0, winTick = 0;
    PeerWait wait;
    void *unfCls = nullptr, *posterCls = nullptr, *boxCls = nullptr, *nailCls = nullptr;
    ue_wrap::FVector at{}, fwd{};
    ue_wrap::CachedObjRef poster, newProp, unf, nail, wall;
    std::vector<void*> before;
    int      round = 0;
    Pair     pair;
    DG::Settle restA, restB;
} g_h;

void To(HS s) {
    g_h.st = s;
    g_h.stepTick = PumpTick();
}

bool Late() { return PumpTick() - g_h.stepTick >= kStepBoundTicks; }

// The act reads its end state `kWindowTicks` ticks on, then goes to `next`.
void Delay(void (*report)(), HS next) {
    g_h.report = report;
    g_h.resume = next;
    g_h.winTick = PumpTick();
    To(HS::Window);
}

void Skip(const char* act, const char* why, HS next) {
    Unmeasured(act, "%s", why);
    To(next);
}

ue_wrap::FVector Lane(int lane) { return Spot(g_h.at, g_h.fwd, lane); }

void* MakeWall(int lane) { return BSD::MakeWallAt(Lane(lane), kWallYawDeg); }

// Nothing was staged: the client is told so it does not wait for words that will not come.
void MarkNone() {
    P3aFixNoStage();
    PS::Mark(kPosterSig[0], "none");
    PS::Mark(kPosterSig[1], "none");
}

// p1: a damaged wall and a full one, each fixed by reflection.
void FixOnce(const char* what, void* wall) {
    void* fn = FnOf(wall, L"fix");
    ue_wrap::ParamFrame f(fn);
    Event("p3 p1 %s before fix: %s", what, Health(wall).c_str());
    if (!fn || !f.valid() || !ue_wrap::Call(wall, f)) {
        Unmeasured("p1", "fix did not run on the %s wall", what);
        return;
    }
    Event("p3 p1 %s after fix: isFine=%d %s", what, f.Get<bool>(L"isFine") ? 1 : 0, Health(wall).c_str());
}

void DoP1() {
    P3aFixAct("p1");
    void* hurt = MakeWall(1);
    void* full = MakeWall(2);
    float health = 0.f;
    void* dmg = hurt ? FnOf(hurt, L"damage") : nullptr;
    ue_wrap::ParamFrame d(dmg);
    if (!hurt || !full || !ReadFloatField(hurt, L"health", health) || !dmg || !d.valid() ||
        !d.Set<float>(L"damage", health - 50.f) || !ue_wrap::Call(hurt, d)) {
        Skip("p1", "the walls did not stand, or the damage did not run", HS::P2Take);
        return;
    }
    FixOnce("damaged (health 50)", hurt);
    FixOnce("full", full);
    To(HS::P2Take);
}

// p2: one poster take, round 0 with the client's puppet as `player`, round 1 with the host's own player.
void* Taker() { return g_h.round == 0 ? Puppet() : LocalPlayer(); }

void ReportPoster() {
    void* nu = g_h.newProp.Get();
    Event("p3 p2 round %d +%u: poster %s | new prop %s attach=%s key=%s | %s | HeldClass(slot0)=%s HeldClass(slot1)=%s",
          g_h.round + 1, PumpTick() - g_h.winTick, Alive(g_h.poster.Get()) ? "LIVE" : "gone",
          nu ? TransformOf(nu).c_str() : "none", AttachText(nu).c_str(), Key(nu).c_str(), HandText(Taker()).c_str(),
          Narrow(HB::HeldClass(0)).c_str(), Narrow(HB::HeldClass(1)).c_str());
    PS::Mark(kPosterSig[g_h.round], Key(nu));
}

void TakePoster() {
    P3aFixAct("p2");
    void* who = Taker();
    const ue_wrap::FVector at = Lane(3 + g_h.round), scale{1.f, 1.f, 1.f};
    const ue_wrap::FRotator rot{0.f, 90.f, 0.f};
    void* p = E::BeginDeferredSpawn(g_h.posterCls, at, rot, 1, &scale);
    void* fn = p && E::FinishDeferredSpawn(p, at, rot, &scale) ? FnOf(p, L"actionOptionIndex") : nullptr;
    ue_wrap::ParamFrame f(fn);
    g_h.before = Live(L"prop_poster_C");
    g_h.poster.Set(p);
    if (!who || !fn || !f.valid() || !f.Set<void*>(L"player", who) || !f.Set<uint8_t>(L"action", 7)) {
        Unmeasured("p2", "round %d: the poster, the taker or actionOptionIndex was not there", g_h.round + 1);
        PS::Mark(kPosterSig[g_h.round], "none");
        To(HS::P2Ack);
        return;
    }
    Event("p3 p2 round %d: taker %s %s | %s | poster %s", g_h.round + 1, g_h.round == 0 ? "the client's puppet" : "the host's own player",
          TransformOf(who).c_str(), HandText(who).c_str(), TransformOf(p).c_str());
    if (!ue_wrap::Call(p, f)) {
        Unmeasured("p2", "round %d: actionOptionIndex(7) did not run", g_h.round + 1);
        PS::Mark(kPosterSig[g_h.round], "none");
        To(HS::P2Ack);
        return;
    }
    const std::vector<void*> born = Born(L"prop_poster_C", g_h.before);
    g_h.newProp.Set(born.empty() ? nullptr : born[0]);
    Event("p3 p2 round %d after the call: %zu new prop_poster_C; poster %s", g_h.round + 1, born.size(), Alive(p) ? "LIVE" : "gone");
    Delay(&ReportPoster, HS::P2Ack);
}

// p3 and p4: an unfinished wall destroyed, and one built by buildWall(true).
void ReportUnfinished(const char* act) {
    Event("p3 %s +%u: unfinished wall %s", act, PumpTick() - g_h.winTick, Alive(g_h.unf.Get()) ? "LIVE" : "gone");
}

void ReportDismantle() { ReportUnfinished("p3"); }

void ReportBuild() {
    ReportUnfinished("p4");
    const std::vector<void*> born = Born(L"customWall_C", g_h.before);
    if (born.empty()) Event("p3 p4 no new customWall_C stands");
    for (void* w : born) Event("p3 p4 new wall: %s key=%s %s", TransformOf(w).c_str(), Key(w).c_str(), Health(w).c_str());
}

void DoUnfinished(bool build) {
    const char* act = build ? "p4" : "p3";
    const HS next = build ? HS::P5Wall : HS::P4;
    P3aFixAct(act);
    void* u = SpawnUnfinishedWall(g_h.unfCls, Lane(build ? 6 : 5), build ? "P4U" : "P3U");
    void* fn = u && build ? FnOf(u, L"buildWall") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!u || (build && (!fn || !f.valid() || !f.Set<bool>(L"isCheat", true)))) {
        Skip(act, "the unfinished wall did not stand or has no buildWall", next);
        return;
    }
    g_h.unf.Set(u);
    g_h.before = Live(L"customWall_C");
    const bool ran = build ? ue_wrap::Call(u, f) : E::DestroyActor(u);
    Event("p3 %s %s on the unfinished wall ran=%d", act, build ? "buildWall(true)" : "K2_DestroyActor", ran ? 1 : 0);
    if (!ran) Unmeasured(act, "the call did not run");
    Delay(build ? &ReportBuild : &ReportDismantle, next);
}

// p5: a wall hurt and then killed by addDamage, then a nailed pair's nail hit.
void ReportWallDeath() { Event("p3 p5 wall +%u: %s", PumpTick() - g_h.winTick, Health(g_h.wall.Get()).c_str()); }

void DoWallDamage() {
    P3aFixAct("p5");
    void* hitter = LocalPlayer();
    void* wall = MakeWall(7);
    float health = 0.f;
    if (!hitter || !wall || !ReadFloatField(wall, L"health", health)) {
        Skip("p5", "the wall or the hitter was not there", HS::P5Spawn);
        return;
    }
    g_h.wall.Set(wall);
    Event("p3 p5 wall before: %s", Health(wall).c_str());
    for (const float dmg : {20.f, health + 5.f}) {
        if (!AddDamage(wall, hitter, dmg)) Unmeasured("p5", "customWall_C::addDamage(%.0f) did not run", static_cast<double>(dmg));
        Event("p3 p5 wall after addDamage(%.0f): %s", static_cast<double>(dmg), Health(wall).c_str());
    }
    Delay(&ReportWallDeath, HS::P5Spawn);
}

void ReportNail() {
    void* nail = g_h.nail.Get();
    Event("p3 p5 nail +%u: %s | A %s | B %s", PumpTick() - g_h.winTick, nail ? NailState(nail).c_str() : "gone",
          Alive(g_h.pair.a) ? "LIVE" : "gone", Alive(g_h.pair.b) ? "LIVE" : "gone");
}

// The pair at rest on the prop lane with no drive open on either box.
bool PairRested() {
    ue_wrap::FVector la{}, lb{};
    Pair& p = g_h.pair;
    if (!LocOf(p.a, la) || !LocOf(p.b, lb)) return false;
    const bool sa = DG::Stable(g_h.restA, la, DG::Quiet(p.a), kRestTicks);
    const bool sb = DG::Stable(g_h.restB, lb, DG::Quiet(p.b), kRestTicks);
    return sa && sb && EidOf(p.a) && EidOf(p.b) && !PD::ContextOf(p.a, EidOf(p.a)).open && !PD::ContextOf(p.b, EidOf(p.b)).open;
}

void RestartRest() {
    DG::Restart(g_h.restA);
    DG::Restart(g_h.restB);
}

Res HostStep() {
    Host& h = g_h;
    switch (h.st) {
    case HS::Setup: {
        if (h.setupTick == 0) h.setupTick = PumpTick();
        if (!P3aWatchFix() || !Anchor(h.at, h.fwd) || !Alive(LocalPlayer()) || !Puppet()) {
            if (PumpTick() - h.setupTick < kSetupBoundTicks) return Res::Working;
            Unmeasured("p3a", "the client's puppet, the host's pawn or the fix watch was never there");
            MarkNone();
            To(HS::End);
            return Res::Working;
        }
        h.unfCls = AL::LoadObjectByPath(kUnfinishedPath);
        h.posterCls = AL::LoadObjectByPath(kPosterPath);
        h.boxCls = AL::LoadObjectByPath(kBoxPath);
        h.nailCls = AL::LoadObjectByPath(kNailPath);
        if (!h.unfCls || !h.posterCls || !h.boxCls || !h.nailCls) {
            Unmeasured("p3a", "a class did not load (unfinished=%d poster=%d box=%d nail=%d)", h.unfCls ? 1 : 0, h.posterCls ? 1 : 0,
                       h.boxCls ? 1 : 0, h.nailCls ? 1 : 0);
            MarkNone();
            To(HS::End);
            return Res::Working;
        }
        To(P3aFixStage(h.at, h.fwd) ? HS::StageKey : HS::P1);
        return Res::Working;
    }
    case HS::StageKey:
        if (P3aFixSend() != 0) To(HS::P1);
        return Res::Working;
    case HS::P1:
        DoP1();
        return Res::Working;
    case HS::P2Take:
        TakePoster();
        return Res::Working;
    case HS::P2Ack:
        if (AwaitPeer(h.wait, "p2", kPosterAck[h.round], "the client's poster lines", kPeerBoundMs) == 0) return Res::Working;
        h.poster.Reset();
        h.newProp.Reset();
        To(++h.round < 2 ? HS::P2Take : HS::P3);
        return Res::Working;
    case HS::P3:
        DoUnfinished(false);
        return Res::Working;
    case HS::P4:
        DoUnfinished(true);
        return Res::Working;
    case HS::P5Wall:
        DoWallDamage();
        return Res::Working;
    case HS::P5Spawn:   // a pair falls from the air above its lane, as the nail rounds' do
        if (!MakePair(h.boxCls, Lane(8), "P5", h.pair) || !h.pair.a || !h.pair.b) {
            Skip("p5", "the pair did not stand", HS::WaitFix);
            return Res::Working;
        }
        RestartRest();
        To(HS::P5Rest);
        return Res::Working;
    case HS::P5Rest:
    case HS::P5Settle:   // before the nail, and after it once the nail's own drives have closed
        if (PairRested()) {
            if (h.st == HS::P5Rest) To(HS::P5Nail);
            else To(HS::P5Hit);
        } else if (Late()) {
            Skip("p5", "the pair never rested with its drives closed", HS::WaitFix);
        }
        return Res::Working;
    case HS::P5Nail: {
        void* nail = nullptr;
        if (!NailThePair("p5", "P5N", h.nailCls, h.pair, nail)) {
            Skip("p5", "the nail did not stand", HS::WaitFix);
            return Res::Working;
        }
        h.nail.Set(nail);
        RestartRest();
        To(HS::P5Settle);
        return Res::Working;
    }
    case HS::P5Hit: {
        void* nail = h.nail.Get();
        if (!nail || !LocalPlayer()) {
            Skip("p5", "the nail or the hitter was gone", HS::WaitFix);
            return Res::Working;
        }
        Event("p3 p5 nail before: %s", NailState(nail).c_str());
        if (!AddDamage(nail, LocalPlayer(), 10.f)) Unmeasured("p5", "nail_C::addDamage(10) did not run");
        Event("p3 p5 nail after addDamage(10): %s", h.nail.Get() ? NailState(h.nail.Get()).c_str() : "gone");
        Delay(&ReportNail, HS::WaitFix);
        return Res::Working;
    }
    case HS::WaitFix:
        if (P3aFixAwait(h.wait) != 0) To(HS::End);
        return Res::Working;
    case HS::Window:
        if (PumpTick() - h.winTick < kWindowTicks) return Res::Working;
        if (h.report) h.report();
        To(h.resume);
        return Res::Working;
    default:
        return Res::Done;
    }
}

// ---- the client: p6 first, then the two poster rounds ----

enum class CS : uint8_t { Fix, PosterSig, PosterFind, Finished };

struct Client {
    CS       st = CS::Fix;
    uint64_t ms = 0;
    int      round = 0;
    PeerWait wait;
    std::wstring key;
} g_c;

void CTo(CS s) {
    g_c.st = s;
    g_c.ms = coop::net::NowMs();
}

// The round's lines are out: the host is told, and the next round's word is waited for.
void RoundDone(const char* ack) {
    PS::Mark(kPosterAck[g_c.round], ack);
    CTo(++g_c.round >= 2 ? CS::Finished : CS::PosterSig);
}

Res ClientStep() {
    Client& c = g_c;
    switch (c.st) {
    case CS::Fix:
        if (P3aFixClient() == Res::Done) CTo(CS::PosterSig);
        return Res::Working;
    case CS::PosterSig: {
        const int w = AwaitPeer(c.wait, "p2", kPosterSig[c.round], "the host's taken prop", c.round == 0 ? kFirstBoundMs : kPeerBoundMs);
        if (w == 0) return Res::Working;
        if (w < 0 || c.wait.text == "none") {
            if (w > 0) Event("p3 p2 round %d: the host's take made no prop with a key", c.round + 1);
            RoundDone("none");
            return Res::Working;
        }
        c.key = Widen(c.wait.text);
        CTo(CS::PosterFind);
        return Res::Working;
    }
    case CS::PosterFind: {
        if (!PollDue(c.wait, coop::net::NowMs())) return Res::Working;
        void* prop = PK::Find(c.key);
        if (!prop && coop::net::NowMs() - c.ms < kMirrorBoundMs) return Res::Working;
        void* player = LocalPlayer();
        if (!prop) Unmeasured("p2", "round %d: the taken prop %s never stood on the client", c.round + 1, Narrow(c.key).c_str());
        else Event("p3 p2 round %d client sees: %s %s attach=%s | own %s | HeldClass(slot0)=%s", c.round + 1, ClassOrNull(prop).c_str(),
                   TransformOf(prop).c_str(), AttachText(prop).c_str(), HandText(player).c_str(), Narrow(HB::HeldClass(0)).c_str());
        RoundDone("done");
        return Res::Working;
    }
    default:
        return Res::Done;
    }
}

}  // namespace

std::vector<void*> Live(const wchar_t* cls) {
    std::vector<void*> out;
    void* c = ue_wrap::object_index::ClassByName(cls);
    if (!c) return out;
    ue_wrap::object_index::ForEachInstance(
        c,
        [](void* ctx, void* obj, int32_t) {
            if (Alive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        },
        &out);
    return out;
}

std::string Key(void* actor) {
    const std::wstring k = Alive(actor) ? ue_wrap::prop::GetInteractableKeyString(actor) : std::wstring();
    return WireableKey(k) ? Narrow(k) : std::string("none");
}

std::string Health(void* wall) {
    if (!Alive(wall)) return "gone";
    float h = -1.f, m = -1.f;
    const bool ok = ReadFloatField(wall, L"health", h) && ReadFloatField(wall, L"maxHealth", m);
    char buf[80];
    std::snprintf(buf, sizeof(buf), "health=%.2f maxHealth=%.2f%s ", static_cast<double>(h), static_cast<double>(m), ok ? "" : "?");
    return buf + CrackOf(wall);
}

Res TickP3aHost() { return HostStep(); }

Res TickP3aClient() { return ClientStep(); }

void ResetP3a() {
    g_h = Host{};
    g_c = Client{};
    ResetP3aFix();
}

}  // namespace coop::dev::build_state_probe::detail
