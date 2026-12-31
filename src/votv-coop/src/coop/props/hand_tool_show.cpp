// coop/props/hand_tool_show.cpp -- see coop/props/hand_tool_show.h.
//
// prop_flamethrower_C, from its bytecode (0.9.0n): playerHandUse_LMB sets `eff_flamethrower` and `Audio` active and the
// actor's tick on, playerHandRelease_LMB all three off; the tick runs fireRay, which ignites what it reaches.
// prop_equipment_flashlight_c_C: each step of its held right use runs `crank`, which shows its lamps and plays a short fade,
// then goes on to open a name tag on this screen; a mirror is given the flash's own three calls, never `crank`.

#include "coop/props/hand_tool_show.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // hand_tool_show_off
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_timeline.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <string>

namespace coop::hand_tool_show {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace CC = ue_wrap::component_calls;

UE_FACT_FN(kRowFlameOn, "hand_tool_show", L"prop_flamethrower_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowFlameOff, "hand_tool_show", L"prop_flamethrower_C", L"playerHandRelease_LMB", Declared);
UE_FACT_FN(kRowCrank, "hand_tool_show", L"prop_equipment_flashlight_c_C", L"crank", Declared);
// The game's own hold change is this player's own hand's end: the tool its state was on is gone.
UE_FACT_FN(kRowUpdateHold, "hand_tool_show", L"mainPlayer_C", L"updateHold", Declared);
constexpr int kTagFlameOn = 0x48545301, kTagFlameOff = 0x48545302, kTagCrank = 0x48545303,
              kTagHold = 0x48545304;   // 'HTS' 1..4

// A sender's states and cues: 8 at once, 8 a second (a crank steps under three a second).
constexpr N::IntentBudget kBudget{8.0f, 8.0f};
constexpr uint8_t kNone = 0xFF;

void* Component(void* actor, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), name);
    if (off < 0) return nullptr;
    void* const c = *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + off);
    return c && R::IsLive(c) ? c : nullptr;
}

// The effect and the sound alone: the tick stays off, so a mirror casts no fireRay.
void ShowFlame(void* mirror, bool on) {
    for (const wchar_t* name : {L"eff_flamethrower", L"Audio"})
        if (void* const c = Component(mirror, name)) CC::SetActive(c, on, false);
}

// The lamps on and the fade from its start, whose own end puts them out.
void ShowCrank(void* mirror) {
    for (const wchar_t* name : {L"light_R", L"PointLight"})
        if (void* const c = Component(mirror, name)) ue_wrap::engine::SetComponentVisible(c, true, false);
    ue_wrap::engine_timeline::PlayFromStart(Component(mirror, L"timelineCrank"));
}

// The tools, by their wire id: the class, how a mirror shows the state (null: the tool has none) and how it shows a cue
// (null: none).
struct Tool {
    const wchar_t* cls;
    void (*state)(void* mirror, bool on);
    void (*cue)(void* mirror);
};
constexpr Tool kTools[N::kHandToolCount] = {
    {L"prop_flamethrower_C", &ShowFlame, nullptr},
    {L"prop_equipment_flashlight_c_C", nullptr, &ShowCrank},
};

// Another player's hand, by slot.
struct Slot {
    uint8_t lit = kNone;           // the tool whose state is on in this hand
    uint32_t holdGen = 0;          // HOST: the hold a client's state began under
    ue_wrap::CachedObjRef seen;    // the mirror last looked at for it
};
Slot g_slots[N::kMaxPeers];
coop::roster_ledger::PerSlotState<N::IntentBucket> g_buckets;   // HOST
N::RefusalTally g_refusals{"hand_tool_show"};

N::Session* g_session = nullptr;
bool g_watched = false;
// This player's own lit state and the hand actor it is on. Kept with or without a session: a host that lights before anyone
// connects still owes a joiner its state.
uint8_t g_ownLit = kNone;
ue_wrap::CachedObjRef g_ownActor;
Counts g_counts{};

bool IsHost() { return g_session && g_session->role() == N::Role::Host; }
uint8_t Me() { return static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()); }

// [dev] hand_tool_show_off, the tool drill's red: nothing is sent, so no peer but the holder's sees anything.
bool ShowOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::hand_tool_show_off);
    return off;
}

// A word about `slot`'s hand: to one peer when `toSlot` is not negative, else to every peer but `skip`. A client's reaches
// the host.
void Send(uint8_t slot, uint8_t tool, uint8_t what, int toSlot, int skip) {
    if (!g_session || !g_session->connected() || ShowOff()) return;
    N::HandToolShowPayload p{};
    p.slot = slot;
    p.tool = tool;
    p.what = what;
    const bool ok = toSlot >= 0 ? g_session->SendReliableToSlot(toSlot, N::ReliableKind::HandToolShow, &p, sizeof(p))
                                : g_session->SendReliable(N::ReliableKind::HandToolShow, &p, sizeof(p), skip);
    if (ok) ++g_counts.sent;
}

// This player's own. A client's hand is announced ahead of it on the one ordered lane, so the host judges it on that hand.
void SayOwn(uint8_t tool, uint8_t what) {
    if (!g_session || !g_session->connected()) return;
    if (!IsHost() && what != N::kHandToolOff)
        coop::hand_item::AnnounceHeldNow(*g_session, coop::players::Registry::Get().Local(), coop::hand_item::LocalHandActor());
    Send(Me(), tool, what, -1, -1);
}

void EndOwn() {
    const uint8_t tool = g_ownLit;
    g_ownLit = kNone;
    g_ownActor.Set(nullptr);
    SayOwn(tool, N::kHandToolOff);
}

void OnFlamePost(const SG::Call& c) {
    if (!c.object || !coop::hand_item::IsLocalHandViewActor(c.object)) return;
    if (c.tag == kTagFlameOn) {
        if (g_ownLit == N::kHandToolFlame && g_ownActor.Is(c.object)) return;
        g_ownLit = N::kHandToolFlame;
        g_ownActor.Set(c.object);
        SayOwn(N::kHandToolFlame, N::kHandToolOn);
    } else if (g_ownLit == N::kHandToolFlame) {
        EndOwn();
    }
}

void OnCrankPost(const SG::Call& c) {
    if (c.object && coop::hand_item::IsLocalHandViewActor(c.object)) SayOwn(N::kHandToolCrank, N::kHandToolCue);
}

void OnUpdateHoldPost(const SG::Call& c) {
    if (g_ownLit == kNone || !c.object || c.object != coop::players::Registry::Get().Local()) return;
    EndOwn();
}

bool IsTool(void* actor, uint8_t tool) {
    return actor && coop::hand_item::ClassNameIsA(R::ToString(R::NameOf(R::ClassOf(actor))), kTools[tool].cls);
}

// The slot's lit state put on `mirror`, once for each mirror.
void ShowLit(uint8_t slot, void* mirror) {
    Slot& s = g_slots[slot];
    if (!mirror || s.seen.Is(mirror)) return;
    s.seen.Set(mirror);
    if (!IsTool(mirror, s.lit)) return;
    kTools[s.lit].state(mirror, true);
    ++g_counts.shown;
    UE_LOGI("hand_tool_show: slot %u's tool %u is shown lit here", static_cast<unsigned>(slot), static_cast<unsigned>(s.lit));
}

void Unlight(uint8_t slot) {
    Slot& s = g_slots[slot];
    if (s.lit == kNone) return;
    void* const mirror = coop::hand_item::MirrorActorForSlot(slot);
    if (mirror && s.seen.Is(mirror) && IsTool(mirror, s.lit)) {
        kTools[s.lit].state(mirror, false);
        UE_LOGI("hand_tool_show: slot %u's tool %u is put out here", static_cast<unsigned>(slot), static_cast<unsigned>(s.lit));
    }
    s.lit = kNone;
    s.seen.Set(nullptr);
}

// Another player's state or cue, put on this peer's mirror of its hand.
void Apply(uint8_t slot, uint8_t tool, uint8_t what) {
    if (what == N::kHandToolOff) {
        if (g_slots[slot].lit == tool) Unlight(slot);
        return;
    }
    if (what == N::kHandToolCue) {
        void* const mirror = coop::hand_item::MirrorActorNow(slot);
        if (!IsTool(mirror, tool)) return;
        kTools[tool].cue(mirror);
        ++g_counts.cues;
        return;
    }
    g_slots[slot].lit = tool;
    g_slots[slot].seen.Set(nullptr);
    ShowLit(slot, coop::hand_item::MirrorActorNow(slot));
}

void Refuse(uint8_t slot, const char* why) {
    ++g_counts.refused;
    g_refusals.Note(slot, why, N::RefusalTally::Clock::now());
}

// HOST: a client's word about its own hand. An off takes no token and asks no hand: a dropped one would leave the state on.
void HostTake(const N::HandToolShowPayload& p, uint8_t slot) {
    if (p.what == N::kHandToolOff) {
        if (g_slots[slot].lit != p.tool) return;
        Unlight(slot);
        Send(slot, p.tool, p.what, -1, slot);
        return;
    }
    if (!g_buckets[slot].Take(kBudget, N::NowMs())) return Refuse(slot, "past the budget");
    // The hold announced ahead of this word may still be owed by the hand lane's pacing: applied now, so the word is judged
    // on the hand it follows.
    if (coop::hand_item::HandStateOwed(slot)) coop::hand_item::ApplyOwedNow(*g_session, slot);
    if (!coop::hand_item::HeldClassIsA(slot, kTools[p.tool].cls))
        return Refuse(slot, "the sender's hand does not hold the tool");
    Apply(slot, p.tool, p.what);
    if (p.what == N::kHandToolOn) g_slots[slot].holdGen = coop::hand_item::HoldGeneration(slot);
    Send(slot, p.tool, p.what, -1, slot);
}

// HOST: the hand lane applied a state of `slot`: a hold that is no longer the one the tool was lit under ends the state.
void OnHandApplied(uint8_t slot) {
    if (!IsHost() || slot == 0 || slot >= N::kMaxPeers) return;
    const Slot& s = g_slots[slot];
    if (s.lit == kNone) return;
    if (coop::hand_item::HeldClassIsA(slot, kTools[s.lit].cls) && s.holdGen == coop::hand_item::HoldGeneration(slot)) return;
    const uint8_t tool = s.lit;
    Unlight(slot);
    Send(slot, tool, N::kHandToolOff, -1, -1);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    coop::hand_item::SubscribeHandApplied(&OnHandApplied);
    if (g_watched) return;
    g_watched = true;
    if (!SG::WatchName(kRowFlameOn, kTagFlameOn, nullptr, &OnFlamePost) ||
        !SG::WatchName(kRowFlameOff, kTagFlameOff, nullptr, &OnFlamePost) ||
        !SG::WatchName(kRowCrank, kTagCrank, nullptr, &OnCrankPost) ||
        !SG::WatchName(kRowUpdateHold, kTagHold, nullptr, &OnUpdateHoldPost))
        UE_LOGE("hand_tool_show: a watch was refused -- a held tool's state or cue stays the holder's");
}

void Tick() {
    if (!g_session || !g_session->connected()) return;
    if (g_refusals.Open()) g_refusals.Flush(N::RefusalTally::Clock::now());
    for (uint8_t s = 0; s < N::kMaxPeers; ++s)
        if (g_slots[s].lit != kNone) ShowLit(s, coop::hand_item::MirrorActorForSlot(s));
}

void OnWire(const N::HandToolShowPayload& p, int senderSlot) {
    if (!g_session || p.tool >= N::kHandToolCount || p.what > N::kHandToolCue) return;
    const Tool& t = kTools[p.tool];
    if (p.what == N::kHandToolCue ? !t.cue : !t.state) return;
    if (IsHost()) {
        if (senderSlot > 0 && senderSlot < N::kMaxPeers) HostTake(p, static_cast<uint8_t>(senderSlot));
        return;
    }
    if (p.slot < N::kMaxPeers && p.slot != Me()) Apply(p.slot, p.tool, p.what);
}

void OnPeerWorldReady(int slot) {
    if (!IsHost() || slot < 1 || slot >= N::kMaxPeers) return;
    if (g_ownLit != kNone && g_ownActor.Get()) Send(Me(), g_ownLit, N::kHandToolOn, slot, -1);
    for (uint8_t s = 1; s < N::kMaxPeers; ++s)
        if (s != slot && g_slots[s].lit != kNone) Send(s, g_slots[s].lit, N::kHandToolOn, slot, -1);
}

void OnPeerLeft(int slot) {
    if (slot < 0 || slot >= N::kMaxPeers) return;
    const uint8_t s = static_cast<uint8_t>(slot);
    const uint8_t tool = g_slots[s].lit;
    Unlight(s);
    if (IsHost() && tool != kNone) Send(s, tool, N::kHandToolOff, -1, slot);
    g_slots[s] = Slot{};
}

Counts GetCounts() { return g_counts; }
bool Lit(uint8_t slot, uint8_t tool) { return slot < N::kMaxPeers && g_slots[slot].lit == tool; }

void OnDisconnect() {
    if (g_counts.sent || g_counts.shown || g_counts.cues || g_counts.refused)
        UE_LOGI("hand_tool_show: session end -- sent %u, states shown %u, cues shown %u, refused %u", g_counts.sent,
                g_counts.shown, g_counts.cues, g_counts.refused);
    for (Slot& s : g_slots) s = Slot{};
    g_refusals.Clear();
    g_counts = Counts{};
}

}  // namespace coop::hand_tool_show
