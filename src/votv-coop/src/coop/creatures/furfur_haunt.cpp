// coop/creatures/furfur_haunt.cpp -- see coop/creatures/furfur_haunt.h.

#include "coop/creatures/furfur_haunt.h"

#include "coop/creatures/furfur_copy.h"
#include "coop/creatures/furfur_gaze.h"
#include "coop/creatures/served_player.h"
#include "coop/dev/furfur_red.h"  // [dev] reds
#include "coop/element/death_seam.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/sleep_sync.h"
#include "coop/props/prop_act_fire_ask.h"
#include "coop/props/prop_act_kitchen.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_hold.h"
#include "coop/props/remote_prop.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/furfur.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

UE_FACT_FN(kRowAppearWendussy, "furfur_haunt", L"wendussy_C", L"appear", Declared);
UE_FACT_FN(kRowMoveWendussy, "furfur_haunt", L"wendussy_C", L"move", Declared);
UE_FACT_FN(kRowDisappearWendussy, "furfur_haunt", L"wendussy_C", L"disappear", Declared);
UE_FACT_FN(kRowIgniteSkull, "furfur_haunt", L"prop_wendSkull_C", L"ignite", Declared);
UE_FACT_FN(kRowMicrowaveSkull, "furfur_haunt", L"prop_wendSkull_C", L"microwave", Declared);

namespace coop::furfur_haunt {
namespace {

namespace N = coop::net;
namespace F = ue_wrap::furfur;
namespace PL = coop::players;
namespace R = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace SP = coop::served_player;
namespace GZ = coop::furfur_gaze;
namespace RD = coop::dev::furfur_red;

bool Red(RD::Red red) { return RD::Is(red); }

constexpr int kTagAppear = 0x46480001;     // 'FH' 1
constexpr int kTagMove = 0x46480002;       // 'FH' 2
constexpr int kTagIgnite = 0x46480003;     // 'FH' 3
constexpr int kTagMicrowave = 0x46480004;  // 'FH' 4
constexpr int kTagDisappear = 0x46480005;  // 'FH' 5
constexpr uint64_t kBurnMs = 60000;        // a skull's ten are met within this of its burning
constexpr float kBurnCm = 1000.f;          // and within this of it
constexpr uint64_t kMicrowaveMs = 10000;   // its microwave's roll lights it a second after the run ends
constexpr uint64_t kReleasedMs = 300000;   // the client who last released a skull, this long: who put it in the fire

std::atomic<N::Session*> g_session{nullptr};

// HOST: each Furfur's player, keyed by its address and checked by its reference: an address may be another's by now.
struct Haunt {
    ue_wrap::CachedObjRef furfur;
    uint8_t slot = 0;
    bool skull = false;
    bool own = false;               // the host's own scare (a toilet's, 03:33): nobody else's
    bool toilet = false;            // a guest's scare: its sitter's from birth
    bool shownSinceChoose = false;
    bool shown = false;             // its `appear` ran and no `disappear` since: what a joiner is told
    bool showing = false;           // from its `appear` to the end of its `disappear`: its player is kept
    bool vanished = false;          // this showing's vanishing is sent
    bool gone = false;              // its player left
    bool forced = false;            // the drill's pick: not chosen anew while its player is here
    bool toldUnserved = false;
    uint32_t appears = 0, vanishes = 0;  // its calls, and the last vanishing's sight: the drill's reads
    bool lastSeen = false;
    uint32_t letGos = 0;  // LetGo's ticks on it: the drill's read
};
std::unordered_map<void*, Haunt> g_haunts;

// HOST: who burned each wend skull, where and when (its ten are born there three seconds later).
struct Burn {
    ue_wrap::CachedObjRef skull;  // read where it lies while it lives; at its end of play its last place is kept
    ue_wrap::FVector at{};
    uint8_t slot = 0;
    uint64_t ms = 0;
};
std::vector<Burn> g_burns;
std::unordered_map<void*, uint64_t> g_burned;                          // each skull's first ignite, once
std::unordered_map<void*, std::pair<uint8_t, uint64_t>> g_microwaved;  // the slot whose microwave run reached it
std::unordered_map<void*, std::pair<uint8_t, uint64_t>> g_released;    // the client whose release last put it down

std::mt19937& Rng() {
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}

N::Session* Live(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

float Dist2(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return (a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z);
}

// ---- the players ------------------------------------------------------------------------------------

// A player's body here: the host's own, or a posed puppet. Null when absent.
void* BodyOf(uint8_t slot) {
    if (slot == 0) return PL::Registry::Get().Local();
    coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(slot);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

bool Living(uint8_t slot) {
    void* const body = BodyOf(slot);
    if (!body) return false;
    if (slot == 0) return SP::HostAlive(body);
    return PL::Registry::Get().LifeOf(slot) == PL::PuppetLife::Alive;
}

bool Awake(uint8_t slot) { return coop::sleep_sync::PeerState(slot) == N::SleepPeerState::Awake; }

bool Dead(uint8_t slot) {
    if (slot == 0) {
        void* const body = BodyOf(0);
        return body && !SP::HostAlive(body);
    }
    return PL::Registry::Get().LifeOf(slot) == PL::PuppetLife::Dead;
}

// The living player nearest `at`, or the host.
uint8_t NearestSlot(const ue_wrap::FVector& at) {
    uint8_t best = 0;
    float bd = 3.4e38f;
    for (uint8_t s = 0; s < N::kMaxPeers; ++s) {
        ue_wrap::FVector b{};
        if (!Living(s) || !ue_wrap::engine::TryGetActorLocation(BodyOf(s), b)) continue;
        if (Dist2(b, at) < bd) {
            bd = Dist2(b, at);
            best = s;
        }
    }
    return best;
}

// A living player who is awake, at random; the host when there is none.
uint8_t RandomSlot() {
    uint8_t have[N::kMaxPeers];
    int n = 0;
    for (uint8_t s = 0; s < N::kMaxPeers; ++s)
        if (Living(s) && Awake(s)) have[n++] = s;
    if (n == 0) return 0;
    return have[std::uniform_int_distribution<int>(0, n - 1)(Rng())];
}

// ---- the haunting -----------------------------------------------------------------------------------

// HOST: the Furfur's camera reads answer its player, and its eyes on this screen look at it.
void Apply(void* f, Haunt& h) {
    if (SP::ServedSlot(f) != h.slot) {
        if (h.slot == 0) SP::Unserve(f);
        else if (!SP::Serve(f, h.slot, SP::kPlayerCamera) && !h.toldUnserved) {  // asked again at its next move
            h.toldUnserved = true;
            UE_LOGW("furfur_haunt: the Furfur %p's camera reads are not served yet -- it reads the host's", f);
        }
    }
    GZ::LookAt(f, h.slot);
}

// HOST: a wend skull's end of play (the death seam, by class): a skull that burned up before its ten were met leaves
// its last place, where they are born.
void OnSkullEnd(const coop::element::death_seam::ActorEnd& end) {
    for (Burn& b : g_burns) {
        if (b.skull.Raw() != end.actor || b.skull.Slot() != end.slot) continue;
        if (R::ObjectAt(end.slot.index) == end.actor) ue_wrap::engine::TryGetActorLocation(end.actor, b.at);
        b.skull.Reset();
    }
    g_burned.erase(end.actor);  // its address may be the next skull's
    g_microwaved.erase(end.actor);
    g_released.erase(end.actor);
}
bool g_skullEndSubscribed = false;
uint64_t g_classSetAsked = 0;

// HOST: the skull that burned lately where a Furfur was born, or null. The Halloween master sets the same flag as a
// skull does on the one it bears by the host's player, so the flag alone names no skull.
const Burn* BurnAt(const ue_wrap::FVector& at, uint64_t now) {
    for (auto it = g_burns.rbegin(); it != g_burns.rend(); ++it) {
        if (void* const skull = it->skull.Get()) ue_wrap::engine::TryGetActorLocation(skull, it->at);
        if (now - it->ms <= kBurnMs && Dist2(it->at, at) <= kBurnCm * kBurnCm) return &*it;
    }
    return nullptr;
}

// HOST: the player who burned it, when that player is here and living.
bool BurnerOf(const ue_wrap::FVector& at, uint64_t now, uint8_t& slot) {
    const Burn* const burn = BurnAt(at, now);
    if (!burn || !Living(burn->slot)) return false;
    slot = burn->slot;
    return true;
}

void Choose(void* f, Haunt& h, const char* why) {
    ue_wrap::FVector at{};
    ue_wrap::engine::TryGetActorLocation(f, at);
    const uint8_t was = h.slot;
    uint8_t burner = 0;
    const bool lit = h.skull && !Red(RD::Red::BurnerOff) && BurnerOf(at, N::NowMs(), burner);
    // A graph this build cannot answer haunts the host.
    h.slot = h.own || Red(RD::Red::HauntOff) || !GZ::CanServe(f) ? 0
             : !h.skull ? RandomSlot() : lit ? burner : NearestSlot(at);
    if (h.skull && !lit) why = "its burner unknown: the nearest player";
    h.shownSinceChoose = false;
    h.gone = false;
    h.forced = false;
    Apply(f, h);
    const char* const kind = h.own ? "host's own" : h.skull ? "skull's" : "natural";
    UE_LOGI("furfur_haunt: the %s Furfur %p haunts %s%u (%s; was %u)", kind, f, h.slot ? "slot " : "the host ", h.slot,
            why, was);
}

// HOST: the record of `f`, made (and its player chosen) at the first meeting. A record whose slot now holds another
// object is the old tenant's and is made afresh.
Haunt& Meet(void* f) {
    auto [it, fresh] = g_haunts.emplace(f, Haunt{});
    Haunt& h = it->second;
    if (!fresh && h.furfur.Is(f)) return h;
    h = Haunt{};
    h.furfur.Set(f);
    h.own = F::IsOneTime(f);
    ue_wrap::FVector born{};
    h.skull = F::NeedsNoRifle(f) && ue_wrap::engine::TryGetActorLocation(f, born) && BurnAt(born, N::NowMs());
    coop::world_actor_sync::HostEnroll(f);  // the level's own Furfur too: every guest needs a copy
    Choose(f, h, "first met");
    return h;
}

// HOST: the state of `f` to `slot` alone, or to every world-ready client when `slot` is negative.
void Send(void* f, uint8_t haunted, bool shown, bool seen, int slot) {
    N::Session* const s = Live(N::Role::Host);
    if (!s) return;
    const unsigned int eid = coop::world_actor_sync::HostEnroll(f);
    if (!eid) {
        UE_LOGW("furfur_haunt: the Furfur %p has no world-actor id -- no guest is told it %s", f,
                shown ? "shows" : "vanishes");
        return;
    }
    N::FurfurStatePayload p{};
    p.eid = eid;
    p.shown = shown ? 1 : 0;
    p.slot = haunted;
    p.seen = !shown && seen ? 1 : 0;
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    ue_wrap::engine::TryGetActorLocation(f, at);
    ue_wrap::engine::TryGetActorRotation(f, rot);
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    p.yaw = rot.Yaw;
    if (Red(RD::Red::StateOne) && slot < 0 && haunted > 0) slot = haunted;
    if (slot >= 0) s->SendReliableToSlot(slot, N::ReliableKind::FurfurState, &p, sizeof(p));
    else s->SendReliable(N::ReliableKind::FurfurState, &p, sizeof(p));
}

// ---- the graph's three verbs ----------------------------------------------------------------------

SG::Verdict OnMovePre(const SG::Call& call) {
    if (Live(N::Role::Client))
        return coop::furfur_copy::RefusesOwn(call.object, false) ? SG::Verdict::Cancel : SG::Verdict::Run;
    if (!Live(N::Role::Host) || !F::IsFurfur(call.object)) return SG::Verdict::Run;
    Haunt& h = Meet(call.object);
    if (h.showing) return SG::Verdict::Run;  // a showing keeps its player
    const bool natural = !h.skull && !h.own && !h.toilet && !h.forced;
    if (h.gone || Dead(h.slot) || (h.slot != 0 && !BodyOf(h.slot))) Choose(call.object, h, "its player is gone");
    else if (natural && h.shownSinceChoose && F::IsHidden(call.object)) Choose(call.object, h, "it hid");
    else if (natural && !Awake(h.slot)) Choose(call.object, h, "its player sleeps");
    else Apply(call.object, h);
    return SG::Verdict::Run;
}

SG::Verdict OnAppearPre(const SG::Call& call) {
    if (Live(N::Role::Client))
        return coop::furfur_copy::RefusesOwn(call.object, true) ? SG::Verdict::Cancel : SG::Verdict::Run;
    if (Live(N::Role::Host) && F::IsFurfur(call.object)) Meet(call.object);
    return SG::Verdict::Run;
}

void OnAppearPost(const SG::Call& call) {
    if (!Live(N::Role::Host) || !F::IsFurfur(call.object)) return;
    Haunt& h = Meet(call.object);
    h.shownSinceChoose = true;
    h.shown = true;
    h.showing = true;
    h.vanished = false;
    ++h.appears;
    if (h.slot != 0) GZ::Watch(call.object, h.slot);
    GZ::LookAt(call.object, h.slot);
    Send(call.object, h.slot, true, false, -1);
}

// HOST: the graph's `disappear`, its one a showing; the toilet's comes with no `appear` before it. The state goes out
// with the sight of it at this moment: the guest's view, or for the host's own the game's rendered read.
SG::Verdict OnDisappearPre(const SG::Call& call) {
    if (!Live(N::Role::Host) || !F::IsFurfur(call.object)) return SG::Verdict::Run;
    Haunt& h = Meet(call.object);
    h.shown = false;
    ++h.vanishes;
    if (h.vanished) return SG::Verdict::Run;
    h.vanished = true;
    const bool seen = !F::IsOneTime(call.object) && (h.slot != 0 ? GZ::Sees(call.object) : F::WasSeen(call.object));
    h.lastSeen = seen;
    Send(call.object, h.slot, false, seen, -1);
    return SG::Verdict::Run;
}

void OnDisappearPost(const SG::Call& call) {
    if (!Live(N::Role::Host)) return;
    const auto it = g_haunts.find(call.object);
    if (it == g_haunts.end()) return;
    it->second.showing = false;
    GZ::Drop(call.object);
}

// ---- who burned a skull ------------------------------------------------------------------------------

// HOST: a microwave's run ends in the skull's `microwave(microwave)`, whose roll lights it a second later.
SG::Verdict OnMicrowavePre(const SG::Call& call) {
    if (!Live(N::Role::Host) || !call.object) return SG::Verdict::Run;
    static void* sFn = nullptr;
    static int32_t sOff = -1;
    if (call.function != sFn) {
        sFn = call.function;
        sOff = R::FindParamOffset(call.function, L"microwave");
    }
    void* const m = sOff >= 0 && call.locals ? *reinterpret_cast<void**>(call.locals + sOff) : nullptr;
    const uint8_t starter = m ? coop::prop_act_kitchen::MicrowaveStarter(m) : 0xFF;
    if (starter != 0xFF) g_microwaved[call.object] = {starter, N::NowMs()};
    return SG::Verdict::Run;
}

// HOST: a client let go of a held skull: the host's birth of it is that player's release.
void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource, const std::wstring&, const std::wstring& cls,
             void* actor) {
    if (actor && _wcsicmp(cls.c_str(), L"prop_wendSkull_C") == 0) g_released[actor] = {slot, N::NowMs()};
}

// HOST: a skull's first ignite names its burner: the client whose light the host is running, the player whose press
// started the microwave it came out of, the player holding or dragging it, the client whose release last put it
// down (who put it in the fire), or else the player nearest it.
SG::Verdict OnIgnitePre(const SG::Call& call) {
    if (!Live(N::Role::Host) || !call.object) return SG::Verdict::Run;
    const uint64_t now = N::NowMs();
    if (!g_burned.emplace(call.object, now).second) return SG::Verdict::Run;
    Burn b;
    b.ms = now;
    b.skull.Set(call.object);
    ue_wrap::engine::TryGetActorLocation(call.object, b.at);
    const char* how = "the player nearest it";
    const uint8_t lighting = coop::prop_act_fire_ask::LightingSlot();
    const int driving = coop::remote_prop::DrivingSlotOf(call.object);
    auto mw = g_microwaved.find(call.object);
    auto rel = g_released.find(call.object);
    if (lighting != 0xFF) {
        b.slot = lighting;
        how = "its light";
    } else if (mw != g_microwaved.end() && now - mw->second.second < kMicrowaveMs) {
        b.slot = mw->second.first;
        how = "its microwave's start";
    } else if (driving >= 1 && driving < N::kMaxPeers) {
        b.slot = static_cast<uint8_t>(driving);
        how = "the client dragging it";
    } else if (coop::prop_hold::HostHolds(call.object)) {
        b.slot = 0;
        how = "the host holding it";
    } else if (rel != g_released.end() && now - rel->second.second < kReleasedMs && BodyOf(rel->second.first)) {
        b.slot = rel->second.first;
        how = "the client whose release put it down";
    } else {
        b.slot = NearestSlot(b.at);
    }
    g_burns.push_back(b);
    if (g_burns.size() > 16) g_burns.erase(g_burns.begin());
    UE_LOGI("furfur_haunt: a wend skull burns at %.0f %.0f %.0f -- its Furfurs haunt %s%u (%s)", b.at.X, b.at.Y, b.at.Z,
            b.slot ? "slot " : "the host ", b.slot, how);
    return SG::Verdict::Run;
}

// HOST: the record's player left. A showing ends by its own graph (LetGo); any other record is the host's from now, so
// a `move` still waiting out its delay shows an ordinary showing of the host's, and the camera serve goes with it.
void PlayerLeft(void* f, Haunt& h) {
    if (h.showing) {
        h.gone = true;
        return;
    }
    h.slot = 0;
    h.gone = false;
    if (h.furfur.Alive()) Apply(f, h);
}

// HOST: a showing that cannot go on is ended by its own graph: its timer is run out until its `disappear` runs, each
// tick because the fade-in's end sets the timer back to 0. Its player left, died, or has no body here that can be
// served (the camera read would be the host's).
void LetGo() {
    for (auto& [f, h] : g_haunts) {
        if (!h.shown || !h.furfur.Alive()) continue;
        const bool unserved = h.slot != 0 && (Dead(h.slot) || !BodyOf(h.slot) || SP::ServedSlot(f) != h.slot);
        if (!(h.gone || unserved) || Red(RD::Red::LetGoOff)) continue;
        ++h.letGos;
        F::EndShowing(f);
    }
}

std::atomic<bool> g_watched{false};

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watched.exchange(true, std::memory_order_acq_rel)) return;
    if (!SG::WatchName(kRowAppearWendussy, kTagAppear, &OnAppearPre, &OnAppearPost))
        UE_LOGE("furfur_haunt: the watch on wendussy_C::appear did not register -- no guest sees a showing");
    if (!SG::WatchName(kRowMoveWendussy, kTagMove, &OnMovePre, nullptr))
        UE_LOGE("furfur_haunt: the watch on wendussy_C::move did not register -- a guest's copies run on their own");
    if (!SG::WatchName(kRowDisappearWendussy, kTagDisappear, &OnDisappearPre, &OnDisappearPost))
        UE_LOGE("furfur_haunt: the watch on wendussy_C::disappear did not register -- no guest is told a vanishing");
    if (!SG::WatchName(kRowIgniteSkull, kTagIgnite, &OnIgnitePre, nullptr) ||
        !SG::WatchName(kRowMicrowaveSkull, kTagMicrowave, &OnMicrowavePre, nullptr))
        UE_LOGE("furfur_haunt: a watch on the wend skull did not register -- its Furfurs haunt the player nearest it");
    coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
}

void Tick() {
    if (!Live(N::Role::Host)) return;
    // A skull is read where it lies when a Furfur is met (BurnerOf), and its last place is kept at its end of play. The
    // seam subscribes by class name, which resolves once the class is loaded: asked again at each new class set.
    if (!g_skullEndSubscribed && ue_wrap::object_index::ClassSetVersion() != g_classSetAsked) {
        g_classSetAsked = ue_wrap::object_index::ClassSetVersion();
        g_skullEndSubscribed = coop::element::death_seam::Install() &&
                               coop::element::death_seam::SubscribeClass(L"prop_wendSkull_C", &OnSkullEnd);
    }
    if (g_haunts.empty()) return;
    for (auto it = g_haunts.begin(); it != g_haunts.end();) {
        if (!it->second.furfur.Alive()) it = g_haunts.erase(it);  // gone with its world, or ended
        else ++it;
    }
    LetGo();
    GZ::Tick();
}

void HauntToilet(void* furfur, uint8_t slot) {
    Haunt& h = g_haunts[furfur];
    h = Haunt{};
    h.furfur.Set(furfur);
    h.slot = slot;
    h.toilet = true;
    Apply(furfur, h);
    if (slot != 0) GZ::Watch(furfur, slot);  // its `disappear` comes with no `appear` before it
    UE_LOGI("furfur_haunt: the toilet's Furfur %p haunts slot %u, who used it", furfur, slot);
}

void QueueConnectBroadcastForSlot(int slot) {
    for (auto& [f, h] : g_haunts)
        if (h.shown && h.furfur.Alive()) Send(f, h.slot, true, false, slot);
}

void OnPeerLeft(uint8_t slot) {
    for (auto& [f, h] : g_haunts)
        if (h.slot == slot) PlayerLeft(f, h);
    for (auto it = g_released.begin(); it != g_released.end();) {
        if (it->second.first == slot) it = g_released.erase(it);
        else ++it;
    }
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) {
        for (auto& [f, h] : g_haunts)
            if (h.slot != 0) PlayerLeft(f, h);  // a showing ends as any other, and the next `move` picks the host
        g_released.clear();
        return;
    }
    for (auto& [f, h] : g_haunts)
        if (h.furfur.Alive()) SP::Unserve(f);
    g_haunts.clear();
    GZ::Clear();
    g_burns.clear();
    g_burned.clear();
    g_microwaved.clear();
    g_released.clear();
}

void DevHaunt(void* furfur, uint8_t slot) {
    if (!F::IsFurfur(furfur)) return;
    Haunt& h = Meet(furfur);
    h.slot = Red(RD::Red::HauntOff) ? 0 : slot;
    h.forced = true;
    h.gone = false;
    Apply(furfur, h);
}

bool DevRead(void* furfur, DevView& out) {
    const auto it = g_haunts.find(furfur);
    if (it == g_haunts.end() || !it->second.furfur.Is(furfur)) return false;
    const Haunt& h = it->second;
    out = DevView{h.slot, h.shown, h.appears, h.vanishes, h.lastSeen, h.letGos};
    return true;
}

void DevSkulls(uint8_t slot, int& met, int& onSlot) {
    met = onSlot = 0;
    for (auto& [f, h] : g_haunts) {
        if (!h.skull || !h.furfur.Alive()) continue;
        ++met;
        if (h.slot == slot) ++onSlot;
    }
}

}  // namespace coop::furfur_haunt
