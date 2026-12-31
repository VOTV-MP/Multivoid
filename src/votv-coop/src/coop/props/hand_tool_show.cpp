// coop/props/hand_tool_show.cpp -- see coop/props/hand_tool_show.h.
//
// prop_flamethrower_C, from its bytecode (0.9.0n): playerHandUse_LMB sets `eff_flamethrower` and `Audio` active and the
// actor's tick on, playerHandRelease_LMB all three off; the tick runs fireRay, which ignites what it reaches.
// prop_equipment_flashlight_c_C: each step of its held right use runs `crank`, which shows its lamps and plays a short fade,
// then goes on to open a name tag on this screen; a mirror is given the flash's own three calls, never `crank`.
// prop_arirGun_C: playerHandUse_RMB and actionOptionIndex flip `opened`; an opened gun's left use spawns arirGun_shoot_C from
// its `fire` arrow (so does `fireBeam`, which only its hard-hit event calls), and that actor's begin play traces, pushes,
// damages and then draws itself. A beam's hits are the host's alone: everywhere else its begin play is cancelled and only
// its look drawn, so the sounds of the hits are lost for a client; the gun's own shot sound stays. A thrown gun's hard hit
// runs where its copy simulates: the client that authors it asks the host, whose copy fires and tells the others.

#include "coop/props/hand_tool_show.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // hand_tool_show_off, hand_tool_beam_twice, hand_tool_ask_off, hand_tool_join_off
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/prop_drive_host.h"   // InAHand
#include "coop/props/prop_syncer.h"
#include "coop/props/prop_syncer_host.h"  // AuthorsOrJustDid
#include "coop/props/prop_throw.h"        // SeqFor
#include "ue_wrap/actors/arir_gun.h"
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
namespace AG = ue_wrap::arir_gun;
namespace EL = coop::element;

UE_FACT_FN(kRowFlameOn, "hand_tool_show", L"prop_flamethrower_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowFlameOff, "hand_tool_show", L"prop_flamethrower_C", L"playerHandRelease_LMB", Declared);
UE_FACT_FN(kRowCrank, "hand_tool_show", L"prop_equipment_flashlight_c_C", L"crank", Declared);
UE_FACT_FN(kRowGunUse, "hand_tool_show", L"prop_arirGun_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowGunWheel, "hand_tool_show", L"prop_arirGun_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowGunFire, "hand_tool_show", L"prop_arirGun_C", L"fireBeam", Declared);
UE_FACT_FN(kRowBeam, "hand_tool_show", L"arirGun_shoot_C", L"ReceiveBeginPlay", Declared);
// The game's own hold change is this player's own hand's end: the tool its state was on is gone.
UE_FACT_FN(kRowUpdateHold, "hand_tool_show", L"mainPlayer_C", L"updateHold", Declared);
constexpr int kTagFlameOn = 0x48545301, kTagFlameOff = 0x48545302, kTagCrank = 0x48545303, kTagHold = 0x48545304,
              kTagGunUse = 0x48545305, kTagGunWheel = 0x48545306, kTagGunFire = 0x48545307,
              kTagBeam = 0x48545308;   // 'HTS' 1..8

// A sender's states and cues: 8 at once, 8 a second (a crank steps under three a second).
constexpr N::IntentBudget kBudget{8.0f, 8.0f};
// A sender's beam shots: 5 at once, 10 a second (the game sets no reload on a click).
constexpr N::IntentBudget kShotBudget{5.0f, 10.0f};
constexpr uint8_t kNone = 0xFF;

void* Component(void* actor, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), name);
    if (off < 0) return nullptr;
    void* const c = *reinterpret_cast<void**>(static_cast<uint8_t*>(actor) + off);
    return c && R::IsLive(c) ? c : nullptr;
}

// The effect and the sound alone: the tick stays off, so a mirror casts no fireRay.
bool ShowFlame(void* mirror, bool on) {
    for (const wchar_t* name : {L"eff_flamethrower", L"Audio"})
        if (void* const c = Component(mirror, name)) CC::SetActive(c, on, false);
    return true;
}

// The lamps on and the fade from its start, whose own end puts them out.
void ShowCrank(void* mirror, uint8_t) {
    for (const wchar_t* name : {L"light_R", L"PointLight"})
        if (void* const c = Component(mirror, name)) ue_wrap::engine::SetComponentVisible(c, true, false);
    ue_wrap::engine_timeline::PlayFromStart(Component(mirror, L"timelineCrank"));
}

// The barrel opened or closed by the wheel's own action, whose montage and sound play on the copy. False while a montage
// plays there: the gun ignores the action until it ends.
bool ShowOpen(void* mirror, bool on) {
    bool opened = false, moving = false;
    if (!AG::ReadOpen(mirror, opened, moving) || opened == on) return true;
    if (moving) return false;
    AG::ToggleOpen(mirror);
    return true;
}

bool g_firing = false;  // set around a fire this lane runs: the beam born inside is no new shot

void FireGun(void* gun) {
    g_firing = true;
    AG::Fire(gun);
    g_firing = false;
}

// The copy of `slot`'s gun turned as its holder looks, and fired. It is attached and simulates nothing, so the shot's
// recoil force moves it nowhere.
void ShootCopy(void* mirror, uint8_t slot) {
    coop::RemotePlayer* const holder = coop::players::Registry::Get().Puppet(slot);
    if (!holder || !holder->valid()) return;
    AG::AimAlong(mirror, holder->GetSyncedAimRotation());
    FireGun(mirror);
}

// The tools, by their wire id: the class, how a mirror shows the state (null: the tool has none; false: not now, ask
// again) and how it shows a cue (null: none).
struct Tool {
    const wchar_t* cls;
    bool (*state)(void* mirror, bool on);
    void (*cue)(void* mirror, uint8_t slot);
};
constexpr Tool kTools[N::kHandToolCount] = {
    {L"prop_flamethrower_C", &ShowFlame, nullptr},
    {L"prop_equipment_flashlight_c_C", nullptr, &ShowCrank},
    {L"prop_arirGun_C", &ShowOpen, &ShootCopy},
};

// Another player's hand, by slot.
struct Slot {
    uint8_t lit = kNone;         // the tool whose state is on in this hand
    uint8_t closing = kNone;     // a tool whose state is off and whose copy has not taken it yet
    bool pending = false;        // the copy in `seen` has still to show the lit state
    uint32_t holdGen = 0;        // HOST: the hold a client's state began under
    ue_wrap::CachedObjRef seen;  // the mirror last looked at for it
};
Slot g_slots[N::kMaxPeers];
coop::roster_ledger::PerSlotState<N::IntentBucket> g_buckets;   // HOST
coop::roster_ledger::PerSlotState<N::IntentBucket> g_shots;     // HOST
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

// [dev] hand_tool_beam_twice, the drill's second red: this client's own beam keeps its body, so its hits run here too.
bool BeamTwice() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::hand_tool_beam_twice);
    return on;
}

// [dev] hand_tool_ask_off, the thrown gun's red: a client's hard hit on a gun it authors is not asked of the host.
bool AskOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::hand_tool_ask_off);
    return off;
}

// A word about `slot`'s hand, or about the loose gun `eid`: to one peer when `toSlot` is not negative, else to every peer
// but `skip`. A client's reaches the host.
void Send(uint8_t slot, uint8_t tool, uint8_t what, int toSlot, int skip, uint32_t eid = 0) {
    if (!g_session || !g_session->connected() || ShowOff()) return;
    N::HandToolShowPayload p{};
    p.slot = slot;
    p.tool = tool;
    p.what = what;
    p.eid = eid;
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

// This player's own held gun after its open or close use: said when it differs from what was last said.
void OnGunOpenPost(const SG::Call& c) {
    if (!c.object || !coop::hand_item::IsLocalHandViewActor(c.object)) return;
    bool opened = false, moving = false;
    if (!AG::ReadOpen(c.object, opened, moving)) return;
    if (opened == (g_ownLit == N::kHandToolArir && g_ownActor.Is(c.object))) return;
    if (!opened) return EndOwn();
    g_ownLit = N::kHandToolArir;
    g_ownActor.Set(c.object);
    SayOwn(N::kHandToolArir, N::kHandToolOn);
}

// HOST: a gun lying in the world fired by itself (a hard hit): every peer's copy of it fires a beam too.
void SayLoose(void* gun) {
    const EL::ElementId e = gun ? EL::Registry::Get().EidForActor(gun) : EL::kInvalidId;
    if (e != EL::kInvalidId) Send(Me(), N::kHandToolArir, N::kHandToolCue, -1, -1, static_cast<uint32_t>(e));
}

// A beam's begin play, wherever it is born. Its hits are the host's: elsewhere the body is cancelled and its look drawn.
SG::Verdict OnBeamPre(const SG::Call& c) {
    if (!c.object || !g_session || !g_session->connected()) return SG::Verdict::Run;
    void* const gun = AG::GunOf(c.object);
    const bool own = gun && coop::hand_item::IsLocalHandViewActor(gun);
    if (own) SayOwn(N::kHandToolArir, N::kHandToolCue);
    if (IsHost()) {
        if (!own && !g_firing) SayLoose(gun);
        return SG::Verdict::Run;
    }
    if (own && BeamTwice()) return SG::Verdict::Run;
    AG::DrawLook(c.object);
    return SG::Verdict::Cancel;
}

// CLIENT: the hard hit of a gun this peer threw or syncs, asked of the host by the gun's element id.
void AskLoose(void* gun) {
    if (!gun || (!coop::prop_throw::SeqFor(gun) && !coop::prop_syncer::AuthorsActorHere(gun)) || AskOff()) return;
    const EL::ElementId e = EL::Registry::Get().EidForActor(gun);
    if (EL::Registry::IsAllowedHostAllocatedEid(e))
        Send(Me(), N::kHandToolArir, N::kHandToolCue, -1, -1, static_cast<uint32_t>(e));
}

// CLIENT: a copy's own hard hit fires nothing here; the host's gun fires, and its word fires this copy. The hit set the
// copy's one-shot flag before it fired: cleared here and set by the host's word, so a hit that was not asked, or was
// refused, is taken again.
SG::Verdict OnGunFirePre(const SG::Call& c) {
    if (!g_session || !g_session->connected() || IsHost() || g_firing) return SG::Verdict::Run;
    AskLoose(c.object);
    AG::SetFired(c.object, false);
    return SG::Verdict::Cancel;
}

// The game's own hold change: the tool this player's state was on is gone, and an arir gun taken out open (its record keeps
// `opened`) is open. That is said after the new hold, on the same lane.
void OnUpdateHoldPost(const SG::Call& c) {
    if (!c.object || c.object != coop::players::Registry::Get().Local()) return;
    if (g_ownLit != kNone) EndOwn();
    void* const held = coop::hand_item::LocalHandActor();
    bool opened = false, moving = false;
    if (!held || !AG::ReadOpen(held, opened, moving) || !opened) return;
    g_ownLit = N::kHandToolArir;
    g_ownActor.Set(held);
    SayOwn(N::kHandToolArir, N::kHandToolOn);
}

bool IsTool(void* actor, uint8_t tool) {
    return actor && coop::hand_item::ClassNameIsA(R::ToString(R::NameOf(R::ClassOf(actor))), kTools[tool].cls);
}

// The slot's lit state put on `mirror`: each mirror is looked at once, and asked again while it cannot take the state yet.
void ShowLit(uint8_t slot, void* mirror) {
    Slot& s = g_slots[slot];
    if (!mirror) return;
    if (!s.seen.Is(mirror)) {
        s.seen.Set(mirror);
        s.pending = IsTool(mirror, s.lit);
    }
    if (!s.pending || !kTools[s.lit].state(mirror, true)) return;
    s.pending = false;
    ++g_counts.shown;
    UE_LOGI("hand_tool_show: slot %u's tool %u is shown lit here", static_cast<unsigned>(slot), static_cast<unsigned>(s.lit));
}

// The off state put on the slot's mirror, when it could not take it at once.
void ShowClosing(uint8_t slot) {
    Slot& s = g_slots[slot];
    void* const mirror = coop::hand_item::MirrorActorForSlot(slot);
    if (!mirror || !s.seen.Is(mirror) || kTools[s.closing].state(mirror, false)) s.closing = kNone;
}

void Unlight(uint8_t slot) {
    Slot& s = g_slots[slot];
    if (s.lit == kNone) return;
    void* const mirror = coop::hand_item::MirrorActorForSlot(slot);
    if (mirror && s.seen.Is(mirror) && IsTool(mirror, s.lit)) {
        if (!kTools[s.lit].state(mirror, false)) s.closing = s.lit;
        UE_LOGI("hand_tool_show: slot %u's tool %u is put out here", static_cast<unsigned>(slot), static_cast<unsigned>(s.lit));
    }
    s.lit = kNone;
    s.pending = false;
    if (s.closing == kNone) s.seen.Set(nullptr);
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
        kTools[tool].cue(mirror, slot);
        ++g_counts.cues;
        return;
    }
    Slot& s = g_slots[slot];
    s.lit = tool;
    s.closing = kNone;
    s.pending = false;
    s.seen.Set(nullptr);
    ShowLit(slot, coop::hand_item::MirrorActorNow(slot));
}

void Refuse(uint8_t slot, const char* why) {
    ++g_counts.refused;
    g_refusals.Note(slot, why, N::RefusalTally::Clock::now());
}

// HOST: a client's ask to fire the loose gun it names, which it threw or syncs, whether or not it is down or dead by the
// blow, as in the single game. The gun fires as its own hard hit would, so its beam's begin play names it to every peer.
void HostFireAsked(const N::HandToolShowPayload& p, uint8_t slot) {
    if (p.tool != N::kHandToolArir || p.what != N::kHandToolCue) return Refuse(slot, "a loose gun takes only a shot");
    if (!g_shots[slot].Take(kShotBudget, N::NowMs())) return Refuse(slot, "past the budget");
    void* const gun = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (!AG::IsGun(gun)) return Refuse(slot, "no gun of that id");
    if (!coop::prop_syncer_host::AuthorsOrJustDid(p.eid, slot)) return Refuse(slot, "the sender neither threw nor syncs that gun");
    if (coop::prop_drive_host::InAHand(gun)) return Refuse(slot, "the gun is in a hand");
    bool fired = false;
    if (!AG::ReadFired(gun, fired) || fired) return Refuse(slot, "the gun has fired");
    AG::SetFired(gun, true);   // as its own hit does, which fires a gun once
    AG::Fire(gun);
    ++g_counts.asked;
}

// HOST: a client's word about its own hand, or about a loose gun. An off takes no token and asks no hand: a dropped one would
// leave the state on.
void HostTake(const N::HandToolShowPayload& p, uint8_t slot) {
    if (p.eid) return HostFireAsked(p, slot);
    if (p.what == N::kHandToolOff) {
        if (g_slots[slot].lit != p.tool) return;
        Unlight(slot);
        Send(slot, p.tool, p.what, -1, slot);
        return;
    }
    const bool shot = p.tool == N::kHandToolArir && p.what == N::kHandToolCue;
    if (!(shot ? g_shots[slot].Take(kShotBudget, N::NowMs()) : g_buckets[slot].Take(kBudget, N::NowMs())))
        return Refuse(slot, "past the budget");
    if (coop::players::Registry::Get().IsDown(slot)) return Refuse(slot, "the sender is dead or fallen");
    // The hold announced ahead of this word may still be owed by the hand lane's pacing: applied now, so the word is judged
    // on the hand it follows.
    if (coop::hand_item::HandStateOwed(slot)) coop::hand_item::ApplyOwedNow(*g_session, slot);
    if (!coop::hand_item::HeldClassIsA(slot, kTools[p.tool].cls))
        return Refuse(slot, "the sender's hand does not hold the tool");
    if (shot && g_slots[slot].lit != N::kHandToolArir) return Refuse(slot, "the sender's gun is not open here");
    Apply(slot, p.tool, p.what);
    if (p.what == N::kHandToolOn) g_slots[slot].holdGen = coop::hand_item::HoldGeneration(slot);
    Send(slot, p.tool, p.what, -1, slot);
}

// CLIENT: the host's loose gun fired: this peer's copy of it fires, and its beam is the look.
void FireLoose(uint32_t eid) {
    void* const gun = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    if (!AG::IsGun(gun)) return;
    FireGun(gun);
    AG::SetFired(gun, true);
    ++g_counts.cues;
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
        !SG::WatchName(kRowGunUse, kTagGunUse, nullptr, &OnGunOpenPost) ||
        !SG::WatchName(kRowGunWheel, kTagGunWheel, nullptr, &OnGunOpenPost) ||
        !SG::WatchName(kRowUpdateHold, kTagHold, nullptr, &OnUpdateHoldPost))
        UE_LOGE("hand_tool_show: a watch was refused -- a held tool's state or cue stays the holder's");
    if (!SG::WatchName(kRowBeam, kTagBeam, &OnBeamPre, nullptr) ||
        !SG::WatchName(kRowGunFire, kTagGunFire, &OnGunFirePre, nullptr))
        UE_LOGE("hand_tool_show: a beam watch was refused -- an arir gun's beam hits on every machine that makes one");
}

void KeepShown(void* mirror, std::vector<ue_wrap::save_record::RecordField>& keep) {
    // [dev] hand_tool_keep_off, the drill's red: the record's saved `opened` is written onto the copy.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::hand_tool_keep_off);
    // prop_arirGun_C's getData files [opened, fired] as the record's second group of bools.
    if (!off && IsTool(mirror, N::kHandToolArir))
        keep.push_back({ue_wrap::save_record::RecordGroup::Bools, 1, 0, 1});
}

void Tick() {
    if (!g_session || !g_session->connected()) return;
    if (g_refusals.Open()) g_refusals.Flush(N::RefusalTally::Clock::now());
    for (uint8_t s = 0; s < N::kMaxPeers; ++s) {
        if (g_slots[s].lit != kNone) ShowLit(s, coop::hand_item::MirrorActorForSlot(s));
        if (g_slots[s].closing != kNone) ShowClosing(s);
    }
}

void OnWire(const N::HandToolShowPayload& p, int senderSlot) {
    if (!g_session || p.tool >= N::kHandToolCount || p.what > N::kHandToolCue) return;
    const Tool& t = kTools[p.tool];
    if (p.what == N::kHandToolCue ? !t.cue : !t.state) return;
    if (IsHost()) {
        if (senderSlot > 0 && senderSlot < N::kMaxPeers) HostTake(p, static_cast<uint8_t>(senderSlot));
        return;
    }
    if (p.eid) {
        if (p.tool == N::kHandToolArir && p.what == N::kHandToolCue) FireLoose(p.eid);
        return;
    }
    if (p.slot < N::kMaxPeers && p.slot != Me()) Apply(p.slot, p.tool, p.what);
}

void OnPeerWorldReady(int slot) {
    if (!IsHost() || slot < 1 || slot >= N::kMaxPeers) return;
    // [dev] hand_tool_join_off, the drill's join red: the joiner is told nothing and sees no flame.
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::hand_tool_join_off);
    if (off) return;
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
    if (g_counts.sent || g_counts.shown || g_counts.cues || g_counts.asked || g_counts.refused)
        UE_LOGI("hand_tool_show: session end -- sent %u, states shown %u, cues shown %u, loose shots asked %u, refused %u",
                g_counts.sent, g_counts.shown, g_counts.cues, g_counts.asked, g_counts.refused);
    for (Slot& s : g_slots) s = Slot{};
    g_refusals.Clear();
    g_counts = Counts{};
}

}  // namespace coop::hand_tool_show
