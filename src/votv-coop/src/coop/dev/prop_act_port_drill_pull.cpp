// coop/dev/prop_act_port_drill_pull.cpp -- the pull arm of the ported families' drill (coop/dev/prop_act_port_drill): the FIRST,
// MEASURING increment. The host spawns an obelisk ahead; the asker takes the hook item into its hand, turns to the obelisk with the
// director's AimFan until its own use trace names it, and calls the hook's own playerHandUse_LMB (the hit is a blocking one, so the
// game plants the head on it as its item does). It then walks straight away in 2 m steps with the director. The instrument is the
// claim that the host's derived tension (the tick's formula over its mirror's ends and cable) follows the client's own
// `tensionLinear`: one line per step carries both side by side, and one line says when the host's mirror bit.
//
// Endings, each decided by an event. PASS: the host's obelisk, the asker's copy and the witness's are all loose (the outcome step).
// FAIL: a client tension over 350 was asked and refused (the tally is said), or the game's own pull body ran on a client's copy
// (the prop_act_port_ask_off red: the pull is never asked). INVALID: the head never bit the obelisk within its bound, the use
// trace never named it, or the walk ended 20 m out with no tension over 350. See coop/props/prop_act_curio.

#include "prop_act_port_drill_detail.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"
#include "coop/items/hook_sync.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_curio.h"
#include "coop/props/prop_act_port_dev.h"

#include "ue_wrap/actors/hook.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <memory>

namespace coop::dev::prop_act_port_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace H  = ue_wrap::hook;
namespace KD = coop::prop_act_kit::dev;
namespace RV = coop::rig_verdict;
using Vec = ue_wrap::FVector;

constexpr uint8_t kCurio = static_cast<uint8_t>(coop::net::PropActFamily::Curio);
constexpr float kAheadUU = 1500.f;        // past the walk sphere of the host's own player: no wake at the spawn
constexpr float kStepUU = 200.f;          // each director step away from the obelisk
constexpr float kStepReachCm = 30.f;      // a step has arrived within this of its point
constexpr int kStepDeadlineS = 30;
constexpr float kOutUU = 2000.f;          // the walk ends here (20 m) with no tension over 350
constexpr float kPullTension = 350.f;     // the game's own threshold (prop_obelisk's hookTension)
constexpr uint8_t kLooseBit = 2;          // the curios' obelisk state: kLoose
constexpr uint64_t kTensionGapMs = 100;   // the host tells a changed tension at most this often

// A loose obelisk: the curios' state names it in bit 1 of its flags, on the host's copy and on a client's.
bool ObeliskLoose(void* obelisk) {
    uint8_t f = 0;
    int32_t v = 0;
    return ReadState(obelisk, f, v) && (f & kLooseBit) != 0;
}

float Dist(const Vec& a, const Vec& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// ---- the asker's drive ----

enum class Ph : uint8_t { Aim, Bite, Walk };
struct Drive {
    Ph ph = Ph::Aim;
    coop::director::AimFan fan;
    uint64_t at = 0;
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    int steps = 0;
    bool saw350 = false;
    uint64_t sawAt = 0;
    float peakClient = 0.f, peakHost = 0.f;
    KD::Seen base;
};
Drive g;

void* HookOf(void* player) {
    void* const h = H::ActiveHookOf(player);
    return h && R::IsLive(h) ? h : nullptr;
}

// The client's own tension: hook_C's `tensionLinear`, which its own tick writes.
bool ClientTension(void* hook, float& t) {
    const int32_t off = hook ? R::FindPropertyOffset(R::ClassOf(hook), L"tensionLinear") : -1;
    if (off < 0) return false;
    t = *reinterpret_cast<const float*>(static_cast<const char*>(hook) + off);
    return true;
}

// The hook item's own LMB in the hand, as the hosted shots arms call a held item's verb.
bool FireHandLmb(void* player) {
    void* const held = coop::hand_item::LocalHandActor();
    void* const fn = held ? R::FindDispatchFunctionCached(R::ClassOf(held), L"playerHandUse_LMB") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<void*>(L"player", player) && ue_wrap::Call(held, f);
}

bool Late() { return Now() - g.at > kBoundMs; }

void StartStep(void* player, void* copy) {
    Vec me{}, obelisk{};
    if (!E::TryGetActorLocation(player, me) || !E::TryGetActorLocation(copy, obelisk))
        return Finish(RV::Outcome::Invalid, "pull: the asker's or the obelisk's place does not read");
    float dx = me.X - obelisk.X, dy = me.Y - obelisk.Y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.f) {   // on top of it: straight away along the way the player faces
        const Vec fwd = E::GetActorForwardVector(player);
        dx = -fwd.X;
        dy = -fwd.Y;
        len = std::sqrt(dx * dx + dy * dy);
        if (len < 1.f) return Finish(RV::Outcome::Invalid, "pull: no direction away from the obelisk");
    }
    const Vec to{me.X + dx / len * kStepUU, me.Y + dy / len * kStepUU, me.Z};
    // The carry walk: the hook item stays in the hand (the plain walk-to set runs ClearHand first, which put it down at the first step).
    g.walk = coop::director::StartBackgroundWalk(to, kStepReachCm, kStepDeadlineS, /*carry=*/true);
    if (!g.walk) Finish(RV::Outcome::Invalid, "pull: the step away did not start");
}

bool PullDrive(void* copy, uint32_t eid, bool fresh) {
    if (fresh) {
        if (g.walk) coop::director::CancelBackgroundWalk(*g.walk);
        g = Drive{};
        g.at = Now();
        g.base = KD::Read();
    }
    void* const player = coop::players::Registry::Get().Local();
    if (!player || !copy) return false;
    if (g.ph == Ph::Aim) {
        // The use trace names the obelisk: what the game's own item reads for its hit.
        ue_wrap::hit_result::Hit hit;
        const bool aimed = ue_wrap::hit_result::ReadField(player, L"hitresult", &hit) && hit.blocking && hit.actor == copy;
        Vec at{};
        if (!E::TryGetActorLocation(copy, at)) return false;
        const auto s = g.fan.Tick(player, at, aimed);
        if (s == coop::director::AimFan::State::Failed)
            Finish(RV::Outcome::Invalid, "pull: no pose of the fan put the use trace on the obelisk (%d poses)", g.fan.Poses());
        else if (s == coop::director::AimFan::State::Aimed) {
            if (!FireHandLmb(player)) return Finish(RV::Outcome::Invalid, "pull: the hook item's own playerHandUse_LMB did not run"), false;
            Fact("pull: aimed after %d fan poses, the hook's own playerHandUse_LMB called", g.fan.Poses());
            g.ph = Ph::Bite;
            g.at = Now();
        } else if (Late()) {
            Finish(RV::Outcome::Invalid, "pull: the use trace never named the obelisk");
        }
        return false;
    }
    void* const hook = HookOf(player);
    if (g.ph == Ph::Bite) {
        H::State st;
        if (hook && H::ReadState(hook, st) && st.attachedA) {
            void *a = nullptr, *b = nullptr;
            H::AttachedActors(hook, a, b);
            if (a != copy)
                return Finish(RV::Outcome::Invalid, "pull: the hook's head bit %p (class %ls), not the obelisk", a,
                              a ? R::ClassNameOf(a).c_str() : L"none"),
                       false;
            Fact("pull: the asker's hook bit the obelisk (eid %u), cable length %.0f", eid, st.dist);
            g.ph = Ph::Walk;
            g.at = Now();
        } else if (Late()) {
            Finish(RV::Outcome::Invalid, "pull: the hook never bit within its bound");
        }
        return false;
    }
    // Walking away: every tick the client's tension and the asks' tally are read, every step a line says both tensions.
    float t = 0.f;
    const bool read = ClientTension(hook, t);
    if (read && t > g.peakClient) g.peakClient = t;
    if (read && t > kPullTension && !g.saw350) {
        g.saw350 = true;
        g.sawAt = Now();
        Fact("pull: the client's own tension passed %.0f (%.0f), the pull is asked of the host", kPullTension, t);
    }
    const KD::Seen now = KD::Read();
    const uint32_t replies = now.replies - g.base.replies, granted = now.granted - g.base.granted;
    if (g.saw350 && replies > granted)
        return Finish(RV::Outcome::Fail, "pull: a client tension over %.0f was asked and refused: asked %u, answered %u, granted %u, refused %u; "
                      "host-derived tension %.0f, client %.0f", kPullTension, now.asked - g.base.asked, replies, granted, replies - granted,
                      HostTensionSeen(), t),
               false;
    if (g.saw350 && Now() - g.sawAt > kBoundMs)
        return Finish(RV::Outcome::Invalid, "pull: the client's tension passed %.0f and nothing loosened within the bound (asked %u, answered %u)",
                      kPullTension, now.asked - g.base.asked, replies),
               false;
    if (!g.walk) {
        StartStep(player, copy);
        return false;
    }
    const int state = g.walk->state.load();
    if (state == 0) return false;
    Vec me{}, obelisk{};
    E::TryGetActorLocation(player, me);
    E::TryGetActorLocation(copy, obelisk);
    ++g.steps;
    const float away = Dist(me, obelisk);
    const float host = HostTensionSeen();
    if (host > g.peakHost) g.peakHost = host;
    H::State st;
    const bool have = hook && H::ReadState(hook, st);
    Fact("pull step %d (%s): %.0f uu out, host-derived tension %.0f, client tensionLinear %.0f%s, cable %.0f", g.steps,
         state == 1 ? "arrived" : "stopped", away, host, t, read ? "" : " (unread)", have ? st.dist : -1.f);
    g.walk.reset();
    if (state == 2) return Finish(RV::Outcome::Invalid, "pull: the walk away stopped %.0f uu out (peak: host %.0f, client %.0f)", away, g.peakHost,
                                  g.peakClient),
                          false;
    if (away > kOutUU && !g.saw350)
        return Finish(RV::Outcome::Invalid, "pull: the walk ended %.0f uu out with no client tension over %.0f (peak: host %.0f, client %.0f)", away,
                      kPullTension, g.peakHost, g.peakClient),
               false;
    return false;
}

// ---- the host's observer ----

// The first tick the host's mirror of the asker's hook is bitten into the obelisk is said, with what the host derives from it; the
// derived tension is told to the asker (at most every kTensionGapMs, when it changed) for its lines.
void PullHostWatch(coop::net::Session& s, void* prop, uint32_t step, bool fresh) {
    static bool bitSaid = false;
    static int lastSent = -1;
    static uint64_t sentAt = 0;
    if (fresh) {
        bitSaid = false;
        lastSent = -1;
        sentAt = 0;
    }
    const uint32_t eid = EidOf(prop);
    if (!coop::hook_sync::BitingMirrorFrom(kAskerSlot, eid)) return;   // hook_sync's mirror of slot 1's hook: its `biteEid`
    float t = 0.f;
    const bool read = coop::prop_act_curio::dev::HostCableTension(kAskerSlot, eid, t);
    if (!bitSaid) {
        bitSaid = true;
        Fact("pull: the host's mirror of slot %u's hook bit eid %u (hook_sync mirror biteEid); derived tension %.0f%s",
             static_cast<unsigned>(kAskerSlot), eid, t, read ? "" : " (ends or cable unread)");
    }
    if (!read) return;
    const int v = t < 0.f ? 0 : (t > 65535.f ? 65535 : static_cast<int>(t));
    if (v == lastSent || Now() - sentAt < kTensionGapMs) return;
    lastSent = v;
    sentAt = Now();
    SendWord(s, Data(step, kTensionFlag, v));
}

// The host's obelisk, a hook item in the asker's hand, the asker's walk to the obelisk the framework makes before the drive.
const Step kPull[] = {
    {.what = "obelisk pull", .cls = L"prop_obelisk_C", .family = kCurio, .commit = false, .press = Press::Custom, .action = 0,
     .fn = nullptr, .hold = L"hook", .holdCls = L"prop_hook_C", .state = false, .seed = &ArmWalkSphere, .outcome = &ObeliskLoose,
     .localRuns = &coop::prop_act_curio::dev::LocalPullRuns, .drive = &PullDrive, .hostWatch = &PullHostWatch, .aheadUU = kAheadUU},
};

const ArmRegistrar kArms[] = {
    ArmRegistrar(MakeArm("pull", Kind::Verbs, kPull)),
};

}  // namespace
}  // namespace coop::dev::prop_act_port_drill::detail
