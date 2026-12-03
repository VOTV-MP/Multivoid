// coop/interactables/generator_sync.cpp -- see coop/interactables/generator_sync.h.

#include "coop/interactables/generator_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"
#include "coop/interactables/generator_gate.h"
#include "coop/items/item_contents.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/intent_queue.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/player/sleep_rest.h"
#include "coop/player/slot_mask.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_record_claims.h"

#include "ue_wrap/actors/generator_portable.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::generator_sync {
namespace {

namespace sg = ue_wrap::script_gate;
namespace G  = ue_wrap::generator_portable;
namespace N  = coop::net;
using Clock = std::chrono::steady_clock;
using Payload = N::GeneratorPayload;

// The two bodies whose end announces the host's generator: activateOutlets (every on/off change: the press's tryActivate,
// the tick's switch-off at fuel 0, the begin-play) and fuelup (every pour: gascanFuel, and the resume of the fuel box's
// overlap). The client's watches, on the pour, the press and the fuel box, are coop/interactables/generator_gate's.
UE_FACT_FN(kRowOutlets, "generator_sync", L"prop_generatorP_C", L"activateOutlets", Declared);
UE_FACT_FN(kRowFuelUp, "generator_sync", L"prop_generatorP_C", L"fuelup", Declared);
constexpr int kTagOutlets = 0x47454E4F;   // 'GENO'
constexpr int kTagFuelUp = 0x47454E46;    // 'GENF'

// A player's use reaches as far as the look-at trace (200 by default [RD: mainPlayer.armLength's class default; the
// cremator lever's judge states the same]); twice that is the reach, to which the authority adds the machine's bounds
// radius and a 600 uu allowance for the puppet's pose lagging the sender, as the chipper's and the cremator lever's judges do.
constexpr float kReachUU = 400.f;
// A sender's intents run from a bounded queue at a bounded rate (the chipper's and the cremator lever's bound).
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t kMaxPending = 8;
constexpr uint64_t kRefusalSayMs = 10000;
constexpr float kGainSlack = 0.05f;   // a gain the client's copy took, against the can's amount, in float arithmetic

std::atomic<N::Session*> g_session{nullptr};

N::Session* Running(N::Role role) {
    N::Session* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// The drill's red arms: the host refuses every intent, skips the join's states, and skips the carried can's bound.
bool JudgeOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::generator_judge_off);
    return off;
}
bool CarriedBoundOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::generator_carried_bound_off);
    return off;
}
bool JoinOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::generator_join_off);
    return off;
}

bool WireKeyable(const std::wstring& key) { return !key.empty() && key.size() <= sizeof(N::WireKey::data); }
bool ValidFuel(float f) { return std::isfinite(f) && f >= 0.f && f <= G::kMaxFuel; }
bool ValidGain(float f) { return std::isfinite(f) && f > 0.f && f <= G::kMaxFuel; }

Payload MakeState(const std::wstring& key, float fuel, bool active) {
    Payload p{};
    N::WireKeyFromString(key, p.key);
    p.fuel = std::fmin(std::fmax(fuel, 0.f), G::kMaxFuel);
    p.active = active ? 1 : 0;
    p.op = N::kGeneratorOpState;
    return p;
}

DrillView g_view;
// The drill reads a join state and an applied state of its own generator, by key: another generator's must not cover a
// missing one. Bounded by the generators of the world.
std::unordered_map<std::wstring, unsigned long long> g_joinSentBy, g_appliedBy;

// ---- the host's table: the generators a body announced, and what is owed each peer ----

struct Tracked {
    ue_wrap::CachedObjRef actor;
    std::wstring key;
    bool sentActive = false;
    bool sentOnce = false;
    bool dirty = false;                  // a body announced a change since the last send
    coop::players::SlotMask answerMask;  // the slots owed the host's state at the next flush (a refused intent's answer)
};
std::vector<Tracked> g_tracked;

Tracked* FindTracked(void* generator) {
    for (Tracked& t : g_tracked)
        if (t.actor.Is(generator)) return &t;
    return nullptr;
}

// A generator joins the table at its first change, whoever caused it, and leaves at its destroy. A generator with no key
// the wire can name is not synced, and said once.
Tracked* Track(void* generator) {
    if (Tracked* t = FindTracked(generator)) return t;
    std::wstring key = G::KeyOf(generator);
    if (!WireKeyable(key)) return nullptr;
    Tracked t;
    t.actor.Set(generator);
    t.key = std::move(key);
    g_tracked.push_back(std::move(t));
    return &g_tracked.back();
}

std::vector<void*> g_keylessSaid;

void SayKeyless(void* generator) {
    for (void* g : g_keylessSaid)
        if (g == generator) return;
    g_keylessSaid.push_back(generator);
    UE_LOGW("generator_sync: generator %p holds no key the wire can name -- it is not synced (said once per generator)",
            generator);
}

void NoteChange(void* generator) {
    if (Tracked* t = Track(generator)) t->dirty = true;
    else SayKeyless(generator);
}

void OnAnnouncedPost(const sg::Call& call) {
    if (Running(N::Role::Host)) NoteChange(call.object);
}

// The table's sends. `slot` -1 is every client. Said at the first send of a generator and at each on/off edge.
void SendState(N::Session& s, int slot, Tracked& t, float fuel, bool active) {
    const Payload p = MakeState(t.key, fuel, active);
    if (slot < 0) s.SendReliable(N::ReliableKind::GeneratorState, &p, sizeof(p));
    else s.SendReliableToSlot(slot, N::ReliableKind::GeneratorState, &p, sizeof(p));
    ++g_view.statesSent;
    if (slot < 0 && (!t.sentOnce || active != t.sentActive))
        UE_LOGI("generator_sync: '%ls' is %s with %.1f fuel", t.key.c_str(), active ? "on" : "off", p.fuel);
    if (slot < 0) {
        t.sentOnce = true;
        t.sentActive = active;
    }
}

// As MTA sends a vehicle's engine state when its setter runs (CStaticFunctionDefinitions.cpp:7268-7272): a generator's state
// leaves when a body announced a change, and there is no timer. The burn is the generator's own tick on every copy, from the
// same fuel and the same switch; it runs on the world's own time step, which differs between peers only while the host's
// sleep speeds its world up, and the state is sent at those edges too (NoteTimeScaleEdge).
void Flush(N::Session& s) {
    if (g_tracked.empty()) return;
    const bool peers = s.AnyWorldReadyPeer();
    for (size_t i = 0; i < g_tracked.size();) {
        Tracked& t = g_tracked[i];
        if (!t.dirty && t.answerMask.None()) {
            ++i;
            continue;
        }
        float fuel = 0.f;
        bool active = false;
        void* g = t.actor.Get();
        if (!g || !G::Read(g, fuel, active)) {
            g_tracked.erase(g_tracked.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        // At most one message a generator per slot per tick: the broadcast of a changed generator is also the answer to the
        // slots owed one, and a refusal with no change is answered to its sender alone.
        const bool broadcast = t.dirty && peers;
        if (broadcast) SendState(s, -1, t, fuel, active);
        for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
            if (!t.answerMask.Has(slot)) continue;
            if (!broadcast) SendState(s, slot, t, fuel, active);
            ++g_view.answers;
        }
        t.answerMask.ClearAll();
        t.dirty = false;
        ++i;
    }
}

// ---- the host's judge of a client's intent ----

enum Reason : uint8_t {
    kNotWorldReady, kNoGenerator, kWrongClass, kSenderDead, kOutOfReach, kNoCan, kEmptyCan, kTankFull, kAlready, kNoFuel,
    kNotRun, kQueueFull, kJudgeOff, kNoCount, kReasonCount
};
const char* const kReasonName[kReasonCount] = {
    "the sender's world is not ready", "no prop holds the key", "the key names no portable generator",
    "the sender's player is not alive", "the sender is not within reach", "the sender holds no gas can",
    "the sender's can holds nothing", "the tank has no room", "the generator is already in the state the press wanted",
    "the generator has no fuel to run on", "the host's copy did not take the call", "the sender's queue is full",
    "the drill's red: every intent is refused", "the held can's count did not arrive in time",
};
uint64_t g_refused[kReasonCount] = {};
struct Said { uint64_t nextMs = 0; uint64_t since = 0; };
Said g_said[kReasonCount];

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

void Refuse(Reason why, uint8_t slot, const std::wstring& key, const char* more) {
    ++g_refused[why];
    ++g_view.refused;
    if (why == kNoCan) ++g_view.refusedCan;
    if (why == kEmptyCan) ++g_view.refusedEmpty;
    g_view.lastRefusal = kReasonName[why];
    Said& sd = g_said[why];
    const uint64_t now = NowMs();
    if (now < sd.nextMs) { ++sd.since; return; }
    UE_LOGI("generator_sync: DENY slot=%u key='%ls' -- %s%s%s (%llu more since the last line)", static_cast<unsigned>(slot),
            key.c_str(), kReasonName[why], more ? ": " : "", more ? more : "", static_cast<unsigned long long>(sd.since));
    sd.nextMs = now + kRefusalSayMs;
    sd.since = 0;
}

// The host's answer to a refused intent: the state, to the sender alone, so its copy goes back to the host's. MTA answers
// every failed vehicle request to its sender (CGame.cpp:3042, :3098, :3358). The answer is owed here and sent by the next
// flush, in this tick, and a change of the same generator in the same tick goes out as the one broadcast that covers it.
void Answer(void* generator, uint8_t slot) {
    if (Tracked* t = Track(generator)) t->answerMask.Set(slot);
    else SayKeyless(generator);
}

struct Slot {
    N::IntentQueue<Payload> queue;
    bool waitSaid = false;   // a wait for the sender's body, said once a streak
    std::wstring fullKey;    // the generator of the newest intent a full queue refused, answered at the next serve
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

void ResumePour(uint8_t slot, const coop::item_contents::PourAsk& ask, coop::item_contents::Resume why);
constexpr const wchar_t* kCanClass = L"prop_gascan_C";

// True when the intent is dealt with, refused, done or held for the count of the can in the hand. `heldSince` is when a held
// pour first waited (zero for a new one).
bool Pour(N::Session& s, const Payload& p, uint8_t slot, void* generator, const std::wstring& key, uint64_t heldSince = 0) {
    float fuel = 0.f;
    bool active = false;
    if (!G::Read(generator, fuel, active)) {
        Refuse(kNotRun, slot, key, "unreadable");
        return true;
    }
    // The sender's hand state may still be owed (a hotbar scroll and a pour inside the pacing window): it is the hold the
    // client announced ahead of this request on the one ordered lane, so it is applied first.
    if (coop::hand_item::HandStateOwed(slot)) coop::hand_item::ApplyOwedNow(s, slot);
    if (!coop::hand_item::SenderHasGasCan(slot)) {
        Refuse(kNoCan, slot, key, nullptr);
        Answer(generator, slot);
        return true;
    }
    // The client's copy ran the pour as the game wrote it, so the amount is the fuel its own can gave. A carried can is the
    // host's own copy of a prop, and bounds it; a can in the hand is paid from the host's count of its key, below.
    float add = p.fuel;
    float content = 0.f;
    if (!CarriedBoundOff() && coop::hand_item::CarriedGasCanContent(slot, content)) {
        if (!(content > 0.f)) {
            Refuse(kEmptyCan, slot, key, nullptr);
            Answer(generator, slot);
            return true;
        }
        if (add > content + kGainSlack) {
            ++g_view.clamped;
            UE_LOGI("generator_sync: slot %u poured %.1f into '%ls' from a carried can of %.1f -- %.1f of it is not taken",
                    static_cast<unsigned>(slot), add, key.c_str(), content, add - content);
            add = content;
        }
    }
    const float room = G::kMaxFuel - fuel;
    if (!(room > 0.f)) {
        Refuse(kTankFull, slot, key, nullptr);
        Answer(generator, slot);
        return true;
    }
    if (add > room) {
        ++g_view.clamped;
        UE_LOGI("generator_sync: slot %u poured %.1f into '%ls' with room for %.1f -- %.1f of it is not taken",
                static_cast<unsigned>(slot), add, key.c_str(), room, add - room);
        add = room;
    }
    // A can in the hand pays from the host's count of its key: the tank never takes more than the can held.
    const bool held = coop::hand_item::HeldClassIsA(slot, kCanClass) && !coop::item_contents::ReportsTrusted();
    float before = 0.f, paid = add;
    if (held) {
        coop::item_contents::PeekHeld(slot, before);
        if (!coop::item_contents::SpendUpToHeld(slot, add, p.fuel, paid)) {
            coop::item_contents::PourAsk ask;
            ask.target = key;
            ask.amount = p.fuel;
            ask.sinceMs = heldSince;
            coop::item_contents::HoldPour(slot, ask, &ResumePour);
            return true;
        }
        if (!(paid > 0.f)) {
            Refuse(kEmptyCan, slot, key, nullptr);
            Answer(generator, slot);
            return true;
        }
        add = paid;
    }
    if (!G::WriteFuel(generator, fuel + add)) {
        if (held) coop::item_contents::RestoreHeld(slot, before);
        Refuse(kNotRun, slot, key, "the pour");
        Answer(generator, slot);
        return true;
    }
    if (!held) coop::hand_item::SpendCarriedGasCan(slot, add);
    NoteChange(generator);
    ++g_view.pours;
    UE_LOGI("generator_sync: slot %u poured %.1f into '%ls' on the host: %.1f -> %.1f (#%llu)", static_cast<unsigned>(slot),
            add, key.c_str(), fuel, fuel + add, g_view.pours);
    return true;
}

// A held pour's count arrived (Retry: judged again, under the time it first waited), or never did (Refuse: the sender's
// generator copy is set back to the host's state; the can is given back by the ledger).
void ResumePour(uint8_t slot, const coop::item_contents::PourAsk& ask, coop::item_contents::Resume why) {
    N::Session* const s = Running(N::Role::Host);
    void* const g = s ? coop::prop_key_index::Find(ask.target) : nullptr;
    if (why == coop::item_contents::Resume::Refuse) {
        Refuse(kNoCount, slot, ask.target, nullptr);
        if (g && G::IsGenerator(g)) Answer(g, slot);
        return;
    }
    if (!s || !g || !G::IsGenerator(g)) {
        Refuse(kNoGenerator, slot, ask.target, nullptr);
        return;
    }
    Payload p{};
    N::WireKeyFromString(ask.target, p.key);
    p.op = N::kGeneratorOpPour;
    p.fuel = ask.amount;
    Pour(*s, p, slot, g, ask.target, ask.sinceMs);
}

bool Press(const Payload& p, uint8_t slot, void* generator, const std::wstring& key) {
    float fuel = 0.f;
    bool active = false;
    if (!G::Read(generator, fuel, active)) {
        Refuse(kNotRun, slot, key, "unreadable");
        return true;
    }
    const bool wanted = p.active != 0;
    if (active == wanted) {   // the copy trailed the host by a send: the press must not invert the machine
        Refuse(kAlready, slot, key, wanted ? "on" : "off");
        Answer(generator, slot);
        return true;
    }
    // The game's own tryActivate; it toggles only while there is fuel, so a press that changed nothing is a refusal.
    bool now = active;
    if (!G::CallTryActivate(generator)) {
        Refuse(kNotRun, slot, key, "the press");
        Answer(generator, slot);
        return true;
    }
    float after = 0.f;
    if (!G::Read(generator, after, now) || now != wanted) {
        Refuse(kNoFuel, slot, key, wanted ? "on" : "off");
        Answer(generator, slot);
        return true;
    }
    NoteChange(generator);
    ++g_view.presses;
    UE_LOGI("generator_sync: host ran slot %u's press on '%ls' (%s, fuel %.1f) (#%llu)", static_cast<unsigned>(slot),
            key.c_str(), wanted ? "on" : "off", fuel, g_view.presses);
    return true;
}

// False keeps the intent at its sender's queue head, as the chipper's judge does: the host has no body for the sender yet.
// Everything else is run or refused, and consumed.
bool Execute(N::Session& s, const Payload& p, uint8_t slot) {
    const std::wstring key = N::StringFromWireKey(p.key);
    if (!s.IsSlotWorldReady(slot)) {
        Refuse(kNotWorldReady, slot, key, nullptr);
        return true;
    }
    void* generator = key.empty() ? nullptr : coop::prop_key_index::Find(key);
    if (!generator) {
        Refuse(kNoGenerator, slot, key, nullptr);
        return true;
    }
    // Authorize answers reach only; the key is the sender's word, so the actor it names must be a generator.
    if (!G::IsGenerator(generator)) {
        Refuse(kWrongClass, slot, key, nullptr);
        return true;
    }
    if (coop::players::Registry::Get().LifeOf(slot) != coop::players::PuppetLife::Alive) {
        Refuse(kSenderDead, slot, key, nullptr);
        Answer(generator, slot);
        return true;
    }
    const coop::element::IntentSubject subject =
        coop::element::IntentTarget::ForClientIntent(s, slot, kReachUU).Authorize(generator);
    if (subject.outcome == coop::element::IntentOutcome::NoBody) {
        if (!g_slots[slot].waitSaid) {
            g_slots[slot].waitSaid = true;
            UE_LOGI("generator_sync: slot %u's intents wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    if (!subject) {
        Refuse(kOutOfReach, slot, key, coop::element::OutcomeName(subject.outcome));
        Answer(generator, slot);
        return true;
    }
    if (JudgeOff()) {
        Refuse(kJudgeOff, slot, key, nullptr);
        Answer(generator, slot);
        return true;
    }
    return p.op == N::kGeneratorOpPour ? Pour(s, p, slot, generator, key) : Press(p, slot, generator, key);
}

void Serve(N::Session& s) {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        if (!sl.fullKey.empty()) {
            // The refused intent was a pour or press the sender's copy already ran or asked: the state goes back. The key is
            // resolved here, once a tick a slot at most, and not in the receive, which a flood would drive.
            void* g = coop::prop_key_index::Find(sl.fullKey);
            if (g && G::IsGenerator(g)) Answer(g, slot);
            sl.fullKey.clear();
        }
        sl.queue.Serve(kBudget, NowMs, [&](const Payload& p) {
            if (!Execute(s, p, slot)) return N::Served::Wait;   // a wait runs nothing: no token spent
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
}

// ---- the client's held states ----

struct Held {
    float fuel = 0.f;
    bool active = false;
};
std::unordered_map<std::wstring, Held> g_held;
constexpr size_t kMaxHeld = 64;
constexpr uint64_t kRetryNow = ~0ull;   // no index version is this: the next tick retries every held key
uint64_t g_heldVersion = 0;

// True when the state is dealt with: written onto its generator, or dropped because the key names no generator. False leaves
// it held until the prop lane resolves the key.
bool TryApply(const std::wstring& key, const Held& h) {
    void* g = coop::prop_key_index::Find(key);
    if (!g) return false;
    if (!G::IsGenerator(g)) {
        UE_LOGW("generator_sync: the host's state names '%ls', which is no portable generator here -- dropped", key.c_str());
        return true;
    }
    float fuel = 0.f;
    bool was = false;
    if (!G::Read(g, fuel, was)) return false;
    // MTA's client applies a state through the entity's setter, which stores the flag and drives the engine entity
    // (CClientVehicle.cpp:1196-1202, from CPacketHandler.cpp:3474). Here the setter is the game's own activateOutlets, run
    // after the fields are written and only when the on/off changed: the copy's two sockets power as in single player.
    G::WriteFuel(g, h.fuel);
    G::WriteActive(g, h.active);
    if (was != h.active && !G::CallActivateOutlets(g))
        UE_LOGW("generator_sync: the copy of '%ls' did not run activateOutlets -- its sockets do not show %s", key.c_str(),
                h.active ? "on" : "off");
    ++g_view.applied;
    ++g_appliedBy[key];
    if (was != h.active)
        UE_LOGI("generator_sync: the host's '%ls' is %s here (%.1f fuel)", key.c_str(), h.active ? "on" : "off", h.fuel);
    return true;
}

void RetryHeld() {
    if (g_held.empty()) return;
    const uint64_t version = coop::prop_key_index::Version();
    if (version == g_heldVersion) return;   // a read that missed cannot answer otherwise until the index moves
    g_heldVersion = version;
    for (auto it = g_held.begin(); it != g_held.end();)
        it = TryApply(it->first, it->second) ? g_held.erase(it) : std::next(it);
    g_view.held = g_held.size();
}

// ---- the host's watches ----

enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_regOutlets = Reg::Pending, g_regFuelUp = Reg::Pending;
bool g_settled = false;   // both watches settled, live or dead, and said once

void RegisterOnce() {
    struct Def { const ue_wrap::facts::Function& row; int tag; Reg& reg; };
    const Def defs[] = {
        {kRowOutlets, kTagOutlets, g_regOutlets},
        {kRowFuelUp, kTagFuelUp, g_regFuelUp},
    };
    for (const Def& d : defs) {
        if (d.reg != Reg::Pending) continue;
        if (sg::WatchName(d.row, d.tag, nullptr, &OnAnnouncedPost)) {
            d.reg = Reg::Registered;
        } else {
            d.reg = Reg::Refused;
            UE_LOGE("generator_sync: the script-body gate refused the watch on %ls::%ls -- the host's generator is not "
                    "announced for the rest of this process", d.row.Class(), d.row.Name());
        }
    }
}

// Until both watches settle, each tick resolves the pending names and asks the two rows; a watch that settled dead (its class
// declares no such function) is said once, and ends the asking as a live one does.
void SettleWatches() {
    if (g_settled || g_regOutlets != Reg::Registered || g_regFuelUp != Reg::Registered) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowOutlets, kTagOutlets) || !sg::NameWatchSettled(kRowFuelUp, kTagFuelUp)) return;
    g_settled = true;
    const bool outletsLive = sg::NameWatchLive(kRowOutlets, kTagOutlets);
    const bool fuelUpLive = sg::NameWatchLive(kRowFuelUp, kTagFuelUp);
    if (outletsLive && fuelUpLive) {
        UE_LOGI("generator_sync: the generator's activateOutlets and fuelup are watched");
        return;
    }
    UE_LOGE("generator_sync: the %s watch settled dead -- the host's generator is not announced for the rest of this process",
            !outletsLive && !fuelUpLive ? "activateOutlets and fuelup" : outletsLive ? "fuelup" : "activateOutlets");
}

// The host's world changed its time step: the sleep speeds it up, or ends (coop/player/sleep_rest announces each edge). A
// generator burns on the time step of the world it is in, so a running one on a client's world, which stays at 1, falls
// behind the host's through the sleep. Each running generator's state is sent at the edge, once, and the copies realign.
void MarkRunning(void*, void* generator) {
    float fuel = 0.f;
    bool active = false;
    if (G::Read(generator, fuel, active) && active) NoteChange(generator);
}

void NoteTimeScaleEdge() {
    if (Running(N::Role::Host)) G::ForEachGenerator(&MarkRunning, nullptr);
}

struct JoinCtx {
    N::Session* s;
    int slot;
};

// Divergence from MTA only in where the state rides: its entity-add packet carries a vehicle's whole state in one write
// (CPacketHandler.cpp:3472-3474), and a generator's state is a kind of its own, sent right after the joiner's ready edge.
void EachForJoin(void* ctx, void* generator) {
    JoinCtx& c = *static_cast<JoinCtx*>(ctx);
    float fuel = 0.f;
    bool active = false;
    if (!G::Read(generator, fuel, active)) return;
    Tracked* t = Track(generator);
    if (!t) {
        SayKeyless(generator);
        return;
    }
    const Payload p = MakeState(t->key, fuel, active);
    c.s->SendReliableToSlot(c.slot, N::ReliableKind::GeneratorState, &p, sizeof(p));
    ++g_view.joinSent;
    ++g_joinSentBy[t->key];
    ++g_view.statesSent;
}

}  // namespace

void Install(N::Session* session) {
    // This lane owns the generator's fuel and switch. The class declares its own getData and loadData, so the generic prop
    // record would cover it: a client's record intent would write both fields on the host past this lane's judge, and
    // loadData runs neither watched body. The join's state (SendJoin) and the announced changes carry what the record did.
    coop::prop_record_claims::DeclareClassOwnedElsewhere(L"prop_generatorP_C");
    g_session.store(session, std::memory_order_release);
    coop::sleep_rest::SubscribeFactorEdge(&NoteTimeScaleEdge);
    coop::generator_gate::Install(session);
    RegisterOnce();
}

void Tick() {
    RegisterOnce();
    SettleWatches();
    coop::generator_gate::SettleWatches();
    if (N::Session* s = Running(N::Role::Host)) {
        Serve(*s);
        Flush(*s);
    } else if (Running(N::Role::Client)) {
        RetryHeld();
    }
}

void OnState(const Payload& p) {
    if (p.op != N::kGeneratorOpState || p.active > 1 || !ValidFuel(p.fuel)) return;
    const std::wstring key = N::StringFromWireKey(p.key);
    if (key.empty()) return;
    const Held h{p.fuel, p.active != 0};
    if (TryApply(key, h)) {
        g_held.erase(key);
    } else if (g_held.size() >= kMaxHeld && g_held.find(key) == g_held.end()) {
        // The host is trusted, but a key that never binds stays held to the session's end: the cap keeps that bounded.
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("generator_sync: %zu generators' states are held for keys no copy has bound -- the state of '%ls' is "
                    "dropped (said once)", g_held.size(), key.c_str());
        }
    } else {
        // The index version this key missed at is the current one; keys already held missed at an older one and may resolve
        // at this one, so they are retried by the next tick (the held set only, one lookup each).
        g_heldVersion = g_held.empty() ? coop::prop_key_index::Version() : kRetryNow;
        g_held[key] = h;
    }
    g_view.held = g_held.size();
}

void OnIntent(int senderSlot, const Payload& p) {
    if (!Running(N::Role::Host) || senderSlot < 1 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const bool pour = p.op == N::kGeneratorOpPour && ValidGain(p.fuel);
    const bool press = p.op == N::kGeneratorOpPress && p.active <= 1;
    const std::wstring key = N::StringFromWireKey(p.key);
    if ((!pour && !press) || key.empty()) {
        Refuse(kNotRun, static_cast<uint8_t>(senderSlot), key, "a malformed intent");
        return;
    }
    Payload copy = p;
    Slot& sl = g_slots[static_cast<uint8_t>(senderSlot)];
    if (!sl.queue.Push(std::move(copy), kMaxPending)) {
        Refuse(kQueueFull, static_cast<uint8_t>(senderSlot), key, nullptr);
        sl.fullKey = key;
    }
}

void SendJoin(int slot) {
    N::Session* s = Running(N::Role::Host);
    if (!s || slot < 1 || slot >= static_cast<int>(N::kMaxPeers)) return;
    ++g_view.joinCalls;
    if (JoinOff()) return;
    JoinCtx ctx{s, slot};
    G::ForEachGenerator(&EachForJoin, &ctx);
}

void NoteDestroyed(void* actor) {
    if (g_tracked.empty()) return;
    for (size_t i = 0; i < g_tracked.size(); ++i) {
        if (g_tracked[i].actor.Raw() != actor) continue;
        g_tracked.erase(g_tracked.begin() + static_cast<std::ptrdiff_t>(i));
        return;
    }
}

DrillView ReadForDrill() { return g_view; }

unsigned long long JoinSentFor(const std::wstring& key) {
    const auto it = g_joinSentBy.find(key);
    return it == g_joinSentBy.end() ? 0 : it->second;
}

unsigned long long AppliedFor(const std::wstring& key) {
    const auto it = g_appliedBy.find(key);
    return it == g_appliedBy.end() ? 0 : it->second;
}

void OnDisconnect() {
    uint64_t refused = 0;
    for (const uint64_t n : g_refused) refused += n;
    if (g_view.pours || g_view.presses || g_view.statesSent || g_view.applied || refused)
        UE_LOGI("generator_sync: session end -- host pours=%llu presses=%llu clamped=%llu answers=%llu denied=%llu states "
                "sent=%llu join calls=%llu join states=%llu; client applied=%llu held=%llu", g_view.pours, g_view.presses,
                g_view.clamped, g_view.answers, static_cast<unsigned long long>(refused), g_view.statesSent, g_view.joinCalls,
                g_view.joinSent, g_view.applied, g_view.held);
    g_view = DrillView{};
    g_joinSentBy.clear();
    g_appliedBy.clear();
    for (uint64_t& n : g_refused) n = 0;
    for (Said& sd : g_said) sd = Said{};
    g_tracked.clear();
    g_keylessSaid.clear();
    g_held.clear();
    g_heldVersion = 0;
    g_session.store(nullptr, std::memory_order_release);
    coop::generator_gate::OnDisconnect();
}

}  // namespace coop::generator_sync
