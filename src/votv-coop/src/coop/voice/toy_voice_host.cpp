// coop/voice/toy_voice_host.cpp -- see coop/voice/toy_voice_host.h.

#include "coop/voice/toy_voice_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_act_judge.h"
#include "ue_wrap/actors/mic_repeater.h"

#include <algorithm>
#include <atomic>
#include <unordered_map>

namespace coop::voice::toy::host {
namespace {

namespace MR = ue_wrap::mic_repeater;

coop::net::Session* g_session = nullptr;
StateSink g_here = nullptr;  // the host's own machine
Table g_table;
std::unordered_map<uint32_t, uint64_t> g_recordingSince;  // by element id, when its recording was granted, ms
// By element id, when the host's own game took a play: its sound starts half a second after the press.
std::unordered_map<uint32_t, uint64_t> g_gamePlayAt;
constexpr uint64_t kGamePlayMs = 1000;
coop::net::IntentBucket g_pace[coop::net::kMaxPeers];
std::atomic<bool> g_plays[coop::net::kMaxPeers];  // the game thread writes it as the table changes
bool g_muteOff = false;  // [dev] the toy voice drill's red: the host's mute does not reach the toys

bool Hosting() { return g_session && g_session->running() && g_session->role() == coop::net::Role::Host; }

bool Guests() {
    for (int s = 1; s < coop::net::kMaxPeers; ++s)
        if (g_session->IsSlotConnected(s)) return true;
    return false;
}

uint32_t MutedSlots() {
    uint32_t mask = 0;
    for (int s = 0; s < coop::net::kMaxPeers && !g_muteOff; ++s)
        if (coop::roster_ledger::Get(s).mutedOnServer) mask |= 1u << s;
    return mask;
}

coop::net::ToyVoiceStatePayload StateOf(uint32_t eid, Reason why, uint8_t presser) {
    const Entry e = g_table.Of(eid);
    coop::net::ToyVoiceStatePayload p{};
    p.eid = eid;
    p.serial = e.serial;
    p.mode = static_cast<uint8_t>(e.mode);
    p.speaker = e.speaker;
    p.streamer = e.streamer;
    p.reason = static_cast<uint8_t>(why);
    p.presser = presser;
    p.length = e.length;
    return p;
}

// One player's state, the host's own handed to its own machine.
void Answer(int slot, uint32_t eid, Reason why, uint8_t presser) {
    const auto p = StateOf(eid, why, presser);
    if (slot == 0) g_here(p);
    else g_session->SendReliableToSlot(slot, coop::net::ReliableKind::ToyVoiceState, &p, sizeof(p));
}

// Whose toy plays is the frame gate's to know at once; then each changed entry goes to all. `pressed` is the toy that
// `presser`'s press was of: its state alone says whose press made it.
void Publish(const Changed& changed, uint32_t pressed = coop::element::kInvalidId, uint8_t presser = kNobody) {
    bool plays[coop::net::kMaxPeers] = {};
    for (const auto& [eid, e] : g_table.Rows())
        if (e.mode == Mode::Playing && e.speaker < coop::net::kMaxPeers) plays[e.speaker] = true;
    for (int s = 0; s < coop::net::kMaxPeers; ++s) g_plays[s].store(plays[s], std::memory_order_relaxed);
    for (const uint32_t eid : changed) {
        const auto p = StateOf(eid, Reason::None, eid == pressed ? presser : kNobody);
        g_session->SendReliable(coop::net::ReliableKind::ToyVoiceState, &p, sizeof(p));
        g_here(p);  // the host's own copy
    }
}

// The facts the host reads from its own copy of the toy.
Facts FactsOf(void* toy, bool byHost) {
    Facts f{byHost, Guests()};
    MR::ReadGameUse(toy, f.gameRuns, f.gameRecorded);
    const auto played = g_gamePlayAt.find(coop::element::Registry::Get().EidForActor(toy));
    if (played != g_gamePlayAt.end() && coop::net::NowMs() - played->second < kGamePlayMs) f.gameRuns = true;
    return f;
}

// A press that is ours, applied; the game's recording goes with one that empties it.
Reason Judge(void* toy, uint32_t eid, Op op, uint8_t presser, uint32_t serial, const Whose& whose, Changed& changed) {
    const Reason r = Press(g_table, eid, op, presser, serial, MutedSlots(), changed);
    if (r != Reason::None) return r;
    if (whose.emptiesGame) MR::ClearRecorded(toy);
    if (op == Op::Record) g_recordingSince[eid] = coop::net::NowMs();
    return r;
}

void OnMuted(int slot, bool muted) {
    if (!muted || g_muteOff || !Hosting() || slot < 0 || slot >= coop::net::kMaxPeers) return;
    for (auto [eid, e] : std::vector(g_table.Rows())) {  // a recording cut short keeps the length it reached
        if (e.mode != Mode::Recording || e.speaker != slot) continue;
        const uint64_t tenths = (coop::net::NowMs() - g_recordingSince[eid]) / 100;
        e.length = static_cast<uint16_t>(std::min<uint64_t>(tenths, kMaxTenths));
        g_table.Copy(eid, e);
    }
    Changed changed;
    Muted(g_table, static_cast<uint8_t>(slot), changed);
    Publish(changed);
}

}  // namespace

void Install(coop::net::Session* session, StateSink here) {
    g_session = session;
    g_here = here;
    coop::roster_ledger::SubscribeMutedOnServer(&OnMuted);
    // Read once: this runs every tick, and a flag's read opens the ini.
    static const bool s_muteOff = coop::config::ResolveFlag(coop::config_registry::rows::toy_voice_drill) &&
                                  coop::config::ResolveFlag(coop::config_registry::rows::toy_voice_mute_off);
    g_muteOff = s_muteOff;
}

void OnAsk(const coop::net::ToyVoiceAskPayload& ask, int senderSlot) {
    if (!Hosting() || senderSlot < 0 || senderSlot >= coop::net::kMaxPeers) return;
    const auto slot = static_cast<uint8_t>(senderSlot);
    const auto op = static_cast<Op>(ask.op);
    Changed changed;
    if (!IsPress(op)) {  // a word of the speaker's machine: not paced, not answered
        Word(g_table, ask.eid, op, slot, ask.serial, ask.length, changed);
        Publish(changed);
        return;
    }
    // Every press gets its state or its reason. The pace is taken first, whatever the ask names.
    const Reason why = [&] {
        if (!g_pace[slot].Take(kPressBudget, coop::net::NowMs())) return Reason::NotTaken;
        void* const toy = coop::element::LivePropActor(ask.eid);
        if (!toy || !MR::Is(toy)) return Reason::NotTaken;
        if (!coop::prop_act_judge::InReach(*g_session, slot, toy)) return Reason::TooFar;
        const Entry e = g_table.Of(ask.eid);
        if (e.serial != ask.serial) return Reason::Quicker;
        const Whose whose = TakerOf(op, e.mode, FactsOf(toy, false));
        if (whose.taker != Taker::Ours) return whose.reason;
        return Judge(toy, ask.eid, op, slot, ask.serial, whose, changed);
    }();
    Publish(changed, ask.eid, slot);
    if (std::find(changed.begin(), changed.end(), ask.eid) == changed.end()) Answer(slot, ask.eid, why, slot);
}

Taker OwnPress(void* toy, Op op, Reason selfRefusal) {
    if (!Hosting()) return Taker::Game;
    const uint32_t eid = coop::element::Registry::Get().EidForActor(toy);
    if (eid == coop::element::kInvalidId) return Taker::Game;
    const Entry e = g_table.Of(eid);
    const Facts facts = FactsOf(toy, true);
    const Whose whose = TakerOf(op, e.mode, facts);
    if (whose.taker == Taker::Game) {
        if (op == Op::Play) g_gamePlayAt[eid] = coop::net::NowMs();
        // A host alone records or streams by the game over a held recording of ours: the entry goes, its take with it.
        if (!facts.gameRuns && e.mode == Mode::Held && (op == Op::Record || op == Op::Stream)) {
            Changed gone;
            Ended(g_table, eid, gone);
            Publish(gone, eid, 0);
        }
        return Taker::Game;
    }
    Changed changed;
    const Reason why = selfRefusal != Reason::None ? selfRefusal : Judge(toy, eid, op, 0, e.serial, whose, changed);
    Publish(changed, eid, 0);
    if (std::find(changed.begin(), changed.end(), eid) == changed.end()) Answer(0, eid, why, 0);
    return whose.taker;
}

void OnElementEnded(uint32_t eid) {
    if (!Hosting()) return;
    Changed changed;
    Ended(g_table, eid, changed);
    g_recordingSince.erase(eid);
    if (!changed.empty()) Publish(changed);
}

void OnPeerLeft(int slot) {
    if (slot < 0 || slot >= coop::net::kMaxPeers) return;
    g_pace[slot].Reset();
    if (!Hosting()) return;
    Changed changed;
    Gone(g_table, static_cast<uint8_t>(slot), changed);
    Publish(changed);
}

void SendJoin(int slot) {
    if (!Hosting()) return;
    for (const auto& [eid, e] : g_table.Rows()) Answer(slot, eid, Reason::None, kNobody);
}

void OnSessionEnd() {
    g_table.Clear();
    g_recordingSince.clear();
    g_gamePlayAt.clear();
    for (auto& bucket : g_pace) bucket.Reset();
    for (auto& plays : g_plays) plays.store(false, std::memory_order_relaxed);
}

bool Plays(int slot) {
    return slot >= 0 && slot < coop::net::kMaxPeers && g_plays[slot].load(std::memory_order_relaxed);
}

}  // namespace coop::voice::toy::host
