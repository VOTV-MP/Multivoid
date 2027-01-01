// coop/world/light_string_host.cpp -- the host's half of the string-of-lights lane: what it takes of a guest, what it
// answers, what it tells everybody, and which player hung each standing string. See coop/world/light_string_sync.h.

#include "coop/world/light_string_rules.h"  // Refusal, its name

#include "light_string_internal.h"

#include "coop/items/save_record_wire.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/player_handshake.h"  // GuidForSlot

#include "ue_wrap/actors/light_string.h"
#include "ue_wrap/actors/prop.h"  // ReadActorSaveKey
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace coop::light_string_sync::detail::host {
namespace {

namespace DS = coop::element::death_seam;
namespace E  = ue_wrap::engine;
namespace LS = ue_wrap::light_string;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace W  = coop::save_record_wire;

constexpr float kTakeReachCm = 460.f;   // the look's 200, and half a step to the nearest point
constexpr size_t kMaxAnswers = 64;      // answers a slot's outbox holds at once: past it they are dropped, counted
// What one slot's outbox may hold, a joiner's set aside: past either, it is dropped and the slot is owed the set again.
constexpr size_t kMaxOutWords = 1024;
constexpr size_t kMaxOutBytes = 4u << 20;
constexpr int kChunksPerTick = 64;      // a slot's tick ends once it has sent this many chunks
constexpr N::IntentBudget kLayBudget{6.f, 1.f};
constexpr N::IntentBudget kTakeBudget{6.f, 2.f};
// The answers have a budget of their own, spent by the chunks each is sent in (ground_hose_host's).
constexpr N::IntentBudget kReplyBudget{4.f, 2.f};

// A blob owed to one slot. One queue a slot, so a guest takes the host's words in the order they were said: an answer
// that waits for its budget holds back what follows it.
struct Word {
    std::vector<uint8_t> blob;
    bool answer = false;
    bool set = false;   // of a joiner's set, which the bound leaves out: the set is what a passed bound owes
};
std::deque<Word> g_out[N::kMaxPeers];
// What each outbox holds, counted as words go in and out; `words` and `bytes` leave the set's out.
struct Held {
    size_t words = 0, bytes = 0, answers = 0;
};
Held g_held[N::kMaxPeers];
bool g_saidOverflow[N::kMaxPeers] = {};
struct Budgets {
    N::IntentBucket lay, take, reply;
};
coop::roster_ledger::PerSlotState<Budgets> g_budgets;
// The standing strings the host hung for a guest, by key, each with that player's guid: the share a player's next lay is
// judged by. Kept here because a roster row goes with its player.
std::unordered_map<std::wstring, std::string> g_makers;
std::unordered_set<std::wstring> g_granted;   // strings granted takes are ending: their word names the taker
N::RefusalTally g_tally{"light_string"};
size_t g_preset[N::kMaxPeers] = {};   // [dev] PresetShare
bool g_grantTwice = false;            // [dev] SayGrantTwice

void Push(int slot, std::vector<uint8_t> blob, bool answer) {
    Held& held = g_held[slot];
    ++held.words;
    held.bytes += blob.size();
    held.answers += answer ? 1 : 0;
    g_out[slot].push_back({std::move(blob), answer});
    if (held.words <= kMaxOutWords && held.bytes <= kMaxOutBytes) return;
    if (!g_saidOverflow[slot]) {
        g_saidOverflow[slot] = true;
        UE_LOGW("light_string: slot %d is owed %zu words, %zu bytes -- dropped, the set is owed in their place", slot,
                held.words, held.bytes);
    }
    QueueJoin(slot);
}

void Answer(int slot, std::vector<uint8_t> blob) {
    if (g_held[slot].answers >= kMaxAnswers) {
        ++g_counters.answersDropped;
        return;
    }
    Push(slot, std::move(blob), true);
}

// What is left of a slot's outbox goes unsent.
void Clear(int slot) {
    g_counters.answersDropped += static_cast<uint32_t>(g_held[slot].answers);
    g_held[slot] = {};
    g_out[slot].clear();
}

// An ask the host did not take: counted by its reason, said through the tally, and answered by the verb. A refused lay
// is answered with a gone that names its sender, whose item goes back; a refused take with a refusal.
// An MTA refusal names its reason to the client (CGame.cpp:3355-3370); this guest gets its item back and nothing else.
void Refuse(int slot, uint8_t op, const std::wstring& key, Refusal why) {
    ++g_counters.refused[static_cast<size_t>(why)];
    g_tally.Note(static_cast<uint8_t>(slot), RefusalName(why), N::RefusalTally::Clock::now());
    if (key.empty()) return;
    if (op == kLay) Answer(slot, GoneBlob(key, static_cast<uint8_t>(slot)));
    else if (op == kTake) Answer(slot, Blob(kRefused, key));
}

float AnswerCost(const std::vector<uint8_t>& blob) {
    return std::min(static_cast<float>(coop::blob_chunks::ChunkCount(blob.size())), kReplyBudget.burst);
}

size_t StandingOf(const std::string& maker) {
    return static_cast<size_t>(
        std::count_if(g_makers.begin(), g_makers.end(), [&](const auto& m) { return m.second == maker; }));
}

void OnLay(N::Session& s, int slot, const String& in) {
    if (void* const have = Find(in.key)) {   // said twice, or a string's key taken: the host's stands
        if (!Same(have, in)) Refuse(slot, kLay, in.key, Refusal::KeyTaken);
        String mine;
        if (Read(have, mine)) Answer(slot, Blob(kHave, mine));
        return;
    }
    const std::string maker = coop::player_handshake::GuidForSlot(slot);
    const Refusal why = JudgeLay(s, slot, in, maker, StandingOf(maker) + g_preset[slot]);
    if (why != Refusal::kCount) return Refuse(slot, kLay, in.key, why);
    if (!Build(in)) return Refuse(slot, kLay, in.key, Refusal::NotMade);
    g_makers[in.key] = maker;
    ++g_counters.laid;
    UE_LOGI("light_string: slot %d hung '%ls' (%zu points) -- the host has it", slot, in.key.c_str(), in.points.size());
    Broadcast(s, Blob(kHave, in));
}

void OnTake(N::Session& s, int slot, const std::wstring& key) {
    void* const string = Find(key);
    if (!string) return Answer(slot, GoneBlob(key, kNoTaker));   // taken already: the copy goes, with no item
    if (!InReach(s, slot, LS::Points(string), kTakeReachCm)) return Refuse(slot, kTake, key, Refusal::Reach);
    g_granted.insert(key);   // the end is drained later: its handler says nothing more of it
    if (!E::DestroyActor(string)) {   // it stands: no item for it, and its next end is told
        g_granted.erase(key);
        return Refuse(slot, kTake, key, Refusal::NotEnded);
    }
    ++g_counters.taken;
    UE_LOGI("light_string: slot %d took '%ls' down", slot, key.c_str());
    Broadcast(s, GoneBlob(key, static_cast<uint8_t>(slot)));
    if (g_grantTwice) Broadcast(s, GoneBlob(key, static_cast<uint8_t>(slot)));
}

// Whether a finished string other than the one in `ending` holds `key`.
bool HeldByAnother(const std::wstring& key, const R::SlotId& ending) {
    std::vector<void*> all;
    LS::List(all);
    return std::any_of(all.begin(), all.end(),
                       [&](void* o) { return R::SlotOf(o) != ending && LS::IsFinished(o) && LS::KeyOf(o) == key; });
}

}  // namespace

void Broadcast(N::Session& s, const std::vector<uint8_t>& blob) {
    // A joiner before its ready edge is owed the whole set there.
    for (int i = 1; i < static_cast<int>(N::kMaxPeers); ++i)
        if (s.IsSlotWorldReady(i)) Push(i, blob, false);
}

void Tick(N::Session& s) {
    for (int i = 1; i < static_cast<int>(N::kMaxPeers); ++i) {
        std::deque<Word>& out = g_out[i];
        if (out.empty() || !s.IsSlotWorldReady(i)) continue;
        int chunks = 0;
        for (int n = 0; n < kSendsPerTick && chunks < kChunksPerTick && !out.empty(); ++n) {
            const Word& w = out.front();
            if (w.answer && !g_budgets[i].reply.TakeN(kReplyBudget, N::NowMs(), AnswerCost(w.blob))) break;
            if (!coop::blob_chunks::SendBlobToSlot(&s, i, N::ReliableKind::LightString, NextSeq(), w.blob))
                break;   // the same one again next tick, so the order stands
            chunks += static_cast<int>(coop::blob_chunks::ChunkCount(w.blob.size()));
            Held& held = g_held[i];
            if (!w.set) {
                --held.words;
                held.bytes -= w.blob.size();
            }
            if (w.answer) {
                --held.answers;
                ++g_counters.answersSent;
            }
            out.pop_front();
        }
    }
}

void FlushLog() {
    if (g_tally.Open()) g_tally.Flush(N::RefusalTally::Clock::now());
}

void OnAsk(N::Session& s, int slot, const std::vector<uint8_t>& b) {
    if (!s.IsSlotWorldReady(slot)) return;   // a guest asks only after its announce
    size_t o = 0;
    uint8_t op = 0;
    if (!W::RdU8(b, o, op) || (op != kLay && op != kTake)) return Refuse(slot, 0, std::wstring(), Refusal::Malformed);
    String in;
    const bool keyed = W::RdWStr(b, o, in.key) && KeyOk(in.key);
    if (!keyed) in.key.clear();
    // The verb's budget is spent before anything is looked up.
    Budgets& budgets = g_budgets[slot];
    const bool paid = dev::RedIs(dev::Red::Budget) ||
                      (op == kLay ? budgets.lay.Take(kLayBudget, N::NowMs()) : budgets.take.Take(kTakeBudget, N::NowMs()));
    if (!paid) return Refuse(slot, op, in.key, Refusal::Budget);
    if (!keyed) return Refuse(slot, op, in.key, Refusal::Malformed);
    if (op == kTake) {
        if (o != b.size()) return Refuse(slot, op, in.key, Refusal::Malformed);
        return OnTake(s, slot, in.key);
    }
    switch (ReadString(b, o, kMaxGuestPoints, in)) {
        case Body::TooMany: return Refuse(slot, op, in.key, Refusal::TooMany);
        case Body::Bad: return Refuse(slot, op, in.key, Refusal::Malformed);
        case Body::Ok: break;
    }
    OnLay(s, slot, in);
}

// MTA's map send (CMapManager.cpp:195) deletes nothing: its client holds no copies, while a guest loads the save's.
void QueueJoin(int slot) {
    Clear(slot);   // the set says it all
    std::deque<Word>& out = g_out[slot];
    out.push_back({Blob(kSetBegin, std::wstring()), false, true});
    std::vector<void*> all;
    ListNow(all);
    size_t n = 0;
    for (void* o : all) {
        if (!LS::IsFinished(o)) continue;
        String mine;
        if (Read(o, mine)) {
            out.push_back({Blob(kHave, mine), false, true});
            ++n;
        } else if (KeyOk(mine.key) && !dev::RedIs(dev::Red::Keep)) {   // past the wire: the joiner keeps its save's copy
            out.push_back({Blob(kKeep, mine.key), false, true});
            ++g_counters.kept;
        }
    }
    out.push_back({Blob(kSetEnd, std::wstring()), false, true});
    UE_LOGI("light_string: slot %d is owed the host's %zu string(s)", slot, n);
}

void OnPeerLeft(int slot) {
    Clear(slot);
    g_saidOverflow[slot] = false;
}

// An ending string's key, by the sink's rule: one memory read. A string has its key from its construction (actor_save's
// construction script calls getKey), so one ended while still being hung is heard with a key no peer's string holds.
uint64_t KeyNote(void* string) {
    const R::FName key = ue_wrap::prop::ReadActorSaveKey(string);
    uint64_t note = 0;
    static_assert(sizeof(key) == sizeof(note));
    std::memcpy(&note, &key, sizeof(note));
    return note;
}

void OnEnd(const DS::ActorEnd& end) {
    N::Session* const s = Live(N::Role::Host);
    if (!s || end.streamedOut || !end.note) return;
    R::FName name{};
    std::memcpy(&name, &end.note, sizeof(name));
    const std::wstring key = R::ToString(name);
    const bool granted = g_granted.erase(key) > 0;   // told with its taker
    if (!KeyOk(key) || HeldByAnother(key, end.slot)) return;
    ++g_counters.ended;
    g_makers.erase(key);
    if (granted) return;
    UE_LOGI("light_string: '%ls' is gone on the host", key.c_str());
    Broadcast(*s, GoneBlob(key, kNoTaker));
}

uint32_t Owed() {
    size_t n = 0;
    for (const Held& held : g_held) n += held.answers;
    return static_cast<uint32_t>(n);
}

bool Idle() {
    return std::all_of(std::begin(g_out), std::end(g_out), [](const std::deque<Word>& out) { return out.empty(); });
}

// The four below are the drill's, for the guest's slot.
void ResetBudgets(int slot) { g_budgets[slot] = Budgets{}; }
void PresetShare(int slot, size_t strings) { g_preset[slot] = strings; }
size_t ShareOf(int slot) {
    const std::string maker = coop::player_handshake::GuidForSlot(slot);
    return maker.empty() ? 0 : StandingOf(maker) + g_preset[slot];
}
void SayGrantTwice(bool on) { g_grantTwice = on; }

void Reset(coop::subsystems::DisconnectEdge edge) {
    for (std::deque<Word>& out : g_out) out.clear();
    for (Held& held : g_held) held = {};
    g_granted.clear();
    g_tally.Clear();
    if (edge != coop::subsystems::DisconnectEdge::SessionEnd) return;
    g_makers.clear();
    std::fill(std::begin(g_saidOverflow), std::end(g_saidOverflow), false);
}

}  // namespace coop::light_string_sync::detail::host
