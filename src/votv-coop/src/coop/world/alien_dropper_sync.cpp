// coop/world/alien_dropper_sync.cpp -- see coop/world/alien_dropper_sync.h.

#include "coop/world/alien_dropper_sync.h"

#include "coop/dev/dropper_red.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/event_cue_sync.h"  // SendTo
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/alien_dropper.h"
#include "ue_wrap/actors/effects.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/votv_lib.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace coop::alien_dropper_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace D  = ue_wrap::alien_dropper;
namespace EL = coop::element;
namespace WA = coop::world_actor_sync;
namespace sg = ue_wrap::script_gate;
namespace Rd = coop::dev::dropper_red;

UE_FACT_FN(kRowBorn, "alien_dropper_sync", L"ufoAlienDropper_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowDeploy, "alien_dropper_sync", L"ufoAlienDropper_C", L"forceDeploy", Declared);
UE_FACT_FN(kRowCure, "alien_dropper_sync", L"ufoAlienDropper_C", L"CustomEvent_1", Declared);
UE_FACT_FN(kRowMoved, "alien_dropper_sync", L"ufoAlienDropper_C", L"Timeline_0__UpdateFunc", Declared);
UE_FACT_FN(kRowLanded, "alien_dropper_sync", L"ufoAlienDropper_C", L"Timeline_0__FinishedFunc", Declared);
UE_FACT_FN(kRowHint, "alien_dropper_sync", L"lib_C", L"addHint", Declared);
constexpr int kTag = 0x55414400;          // 'UAD' and the watch's index
constexpr uint8_t kHintType = 1;          // the enum_notifyType each of its three hints passes
constexpr size_t kMaxWaiting = 32;

// The dropper's hints, in the order its graph says them.
constexpr const wchar_t* kSighted = L"HOLY FUCK LOOK AN OOFO!!";
constexpr const wchar_t* kComing  = L"OH SHIT, WATCH OUT! ITS JOHN HALLOWEEN!! HES COMING!!";
constexpr const wchar_t* kPower   = L"I CAN FEEL THE POWER OF HALLOWEEN!!!!!!!!!111111111";

// HOST: what a dropper's graph has done.
struct Known {
    ue_wrap::CachedObjRef actor;
    int hints = 0;
    bool down = false, power = false, up = false;
};
struct Due { ue_wrap::CachedObjRef actor; Step step; };
struct Waiting { uint32_t eid; Step step; };

N::Session* g_session = nullptr;
bool g_watchTried = false;
bool g_look = false;               // HOST: a loaded save's dropper may stand from before the session: Settle looks
std::vector<Known> g_known;
std::vector<Due> g_due;            // HOST: steps taken, told once their dropper has an id
std::vector<Waiting> g_waiting;    // CLIENT: steps told before the copy stood here
R::ParamOffset g_context{L"__WorldContext"};

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

// The host's record of `dropper`; one first seen past its begin play (a loaded save's) starts from the actor.
Known& KnownOf(void* dropper) {
    std::erase_if(g_known, [](const Known& k) { return !k.actor.Alive(); });
    for (Known& k : g_known)
        if (k.actor.Is(dropper)) return k;
    const bool power = D::Powered(dropper);
    Known& k = g_known.emplace_back();
    k.actor.Set(dropper);
    k.hints = power ? 3 : 1;
    k.down = D::Arrived(dropper);
    k.power = power;
    k.up = D::Rising(dropper);
    return k;
}

void Take(void* dropper, Step s) {
    if (Rd::Is(Rd::Red::Tell) || !g_session->connected() || g_due.size() >= kMaxWaiting) return;
    Due& d = g_due.emplace_back();
    d.actor.Set(dropper);
    d.step = s;
}

N::EventCuePayload CueOf(Step s, EL::ElementId eid) {
    N::EventCuePayload p{};
    p.cueId = kCueDropper;
    p.x = static_cast<float>(s);
    p.y = static_cast<float>(eid);
    return p;
}

// A begin play. CLIENT: refused, so nothing of the graph runs here.
sg::Verdict OnBornPre(const sg::Call& c) {
    if (Is(N::Role::Host)) {
        std::erase_if(g_known, [&](const Known& k) { return k.actor.Is(c.object); });
        g_known.emplace_back().actor.Set(c.object);
    }
    return Is(N::Role::Client) && !Rd::Is(Rd::Red::Graph) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void OnDeployPost(const sg::Call& c) {
    if (!Is(N::Role::Host)) return;
    KnownOf(c.object).down = true;
    Take(c.object, Step::Down);
}

sg::Verdict OnHintPre(const sg::Call& c) {
    if (!Is(N::Role::Host)) return sg::Verdict::Run;
    const int32_t off = c.locals ? g_context.Of(c.function) : -1;
    void* context = nullptr;
    if (off >= 0) std::memcpy(&context, c.locals + off, sizeof(context));
    if (!D::IsDropper(context)) return sg::Verdict::Run;
    Known& k = KnownOf(context);
    ++k.hints;
    if (k.hints == 1) Take(context, Step::Sighted);
    else if (k.hints == 2) Take(context, Step::Coming);
    else if (k.hints == 3) {
        k.power = true;
        Take(context, Step::Power);
    }
    return sg::Verdict::Run;
}

void OnCurePost(const sg::Call& c) {
    if (Is(N::Role::Host) && D::Arrived(c.object)) Take(c.object, Step::Cured);
}

// Each frame of the descent and the rise. The first frame that runs backward is the leaving, which no body of its own marks.
void OnMovedPost(const sg::Call& c) {
    if (!Is(N::Role::Host) || !D::Rising(c.object)) return;
    Known& k = KnownOf(c.object);
    if (k.up) return;
    k.up = true;
    Take(c.object, Step::Up);
}

// CLIENT: the copy's descent ends in the zombies' loop and its rise in the actor's end, both the host's.
sg::Verdict OnLandedPre(const sg::Call&) {
    return Is(N::Role::Client) && !Rd::Is(Rd::Red::Graph) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: the host's step on this machine's copy, for this machine's player.
void Apply(void* copy, Step s) {
    if ((s == Step::Down && Rd::Is(Rd::Red::Down)) || (s == Step::Power && Rd::Is(Rd::Red::Power)) ||
        (s == Step::Cured && Rd::Is(Rd::Red::Cure)) || (s == Step::Up && Rd::Is(Rd::Red::Rise)))
        return;
    bool ran = true;
    switch (s) {
    case Step::Sighted: ran = ue_wrap::votv_lib::AddHint(kSighted, kHintType, copy); break;
    case Step::Coming:  ran = ue_wrap::votv_lib::AddHint(kComing, kHintType, copy); break;
    case Step::Down:
        E::SetActorTickEnabled(copy, true);   // its tick only flickers this machine's lamp posts as the saucer passes
        ran = D::Descend(copy);
        break;
    case Step::Power:
        ue_wrap::votv_lib::AddHint(kPower, kHintType, copy);
        ran = D::GivePower(copy, coop::players::Registry::Get().Local());
        break;
    case Step::Cured: ue_wrap::effects::Remove(L"bloodloss"); break;   // nothing to take is no failure
    case Step::Up: ran = D::Rise(copy); break;
    default: return;
    }
    if (ran) UE_LOGI("alien_dropper: the host's step %u shown here", static_cast<unsigned>(s));
    else UE_LOGW("alien_dropper: the host's step %u did not run whole here", static_cast<unsigned>(s));
}

void* CopyOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::WorldActor); }

void Settle() {
    if (!Is(N::Role::Host) || !WA::IsInstalled() || !coop::host_world_settle::Settled()) return;
    for (void* d : D::Droppers()) {
        KnownOf(d);
        WA::HostEnroll(d);
    }
    g_look = false;
    // Found after a client's world was ready: the joiner's function tells that client what stands.
    for (int slot = 1; slot < N::kMaxPeers; ++slot)
        if (g_session->IsSlotWorldReady(slot)) QueueConnectBroadcastForSlot(slot);
}

// HOST: the steps whose dropper has its id go out in order; a dropper that ended before it had one takes its steps with it.
void TellDue() {
    size_t kept = 0;
    for (const Due& d : g_due) {
        if (!d.actor.Alive() || !g_session->connected()) continue;
        const EL::ElementId eid = EL::Registry::Get().EidForActor(d.actor.Get());
        if (eid == EL::kInvalidId) {
            g_due[kept++] = d;
            continue;
        }
        const N::EventCuePayload p = CueOf(d.step, eid);
        const bool ok = coop::event_cue_sync::SendTo(p, -1);
        UE_LOGI("alien_dropper: step %u of eid=%u told to every player (ok=%d)", static_cast<unsigned>(d.step), static_cast<unsigned>(eid), ok ? 1 : 0);
    }
    g_due.resize(kept);
}

void ApplyWaiting() {
    std::vector<Waiting> still;
    for (const Waiting& w : g_waiting) {
        if (void* const copy = CopyOf(w.eid)) Apply(copy, w.step);
        else still.push_back(w);
    }
    g_waiting.swap(still);
}

}  // namespace

void Install(N::Session* session) {
    if (session != g_session) g_look = true;   // the host's world began before its session
    g_session = session;
    if (!g_watchTried) {
        g_watchTried = true;   // a refusal is final for this game build: one attempt, the outcome said once
        const struct { const ue_wrap::facts::Function& row; sg::PreFn pre; sg::PostFn post; } watches[] = {
            {kRowBorn, &OnBornPre, nullptr},   {kRowDeploy, nullptr, &OnDeployPost}, {kRowCure, nullptr, &OnCurePost},
            {kRowMoved, nullptr, &OnMovedPost}, {kRowLanded, &OnLandedPre, nullptr}, {kRowHint, &OnHintPre, nullptr}};
        int i = 0, taken = 0;
        for (const auto& w : watches) taken += sg::WatchName(w.row, kTag + i++, w.pre, w.post) ? 1 : 0;
        if (taken == i) UE_LOGI("alien_dropper: the dropper is watched (%d bodies)", taken);
        else UE_LOGE("alien_dropper: only %d of %d watches were taken", taken, i);
    }
}

void Tick() {
    if (g_look) Settle();
    if (!g_due.empty()) TellDue();
    if (!g_waiting.empty()) ApplyWaiting();
}

void QueueConnectBroadcastForSlot(int slot) {
    if (Rd::Is(Rd::Red::Join) || Rd::Is(Rd::Red::Tell) || !Is(N::Role::Host)) return;
    for (void* d : D::Droppers()) {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(d);
        if (eid == EL::kInvalidId) continue;
        const Known k = KnownOf(d);
        const auto tell = [&](Step s) {
            const N::EventCuePayload p = CueOf(s, eid);
            const bool ok = coop::event_cue_sync::SendTo(p, slot);
            UE_LOGI("alien_dropper: step %u told to joiner slot %d (ok=%d)", static_cast<unsigned>(s), slot, ok ? 1 : 0);
        };
        if (k.up) tell(Step::Up);
        else if (k.down) tell(Step::Down);
        if (k.power && !k.up) tell(Step::Power);
    }
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueDropper) return false;
    if (!Is(N::Role::Client) || !(p.x >= 1.f && p.x < static_cast<float>(Step::Count)) || p.x != std::floor(p.x)) return true;
    if (!(p.y >= 0.f && p.y < 16777216.f) || p.y != std::floor(p.y)) return true;   // past 2^24 a float names no one id
    const uint32_t eid = static_cast<uint32_t>(p.y);
    if (!EL::Registry::IsAllowedHostAllocatedEid(eid)) return true;
    const Step s = static_cast<Step>(static_cast<uint8_t>(p.x));
    void* const copy = CopyOf(eid);
    if (copy) Apply(copy, s);
    else if (g_waiting.size() < kMaxWaiting) g_waiting.push_back({eid, s});
    return true;
}

void OnClientWorldReady() { g_waiting.clear(); }

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    g_due.clear();
    g_waiting.clear();
    // A host whose last client left keeps what it knows of a standing saucer, for a client that joins again.
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;
    g_known.clear();
    g_look = false;
    g_session = nullptr;
}

}  // namespace coop::alien_dropper_sync
