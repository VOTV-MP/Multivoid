// coop/items/item_contents.cpp -- see coop/items/item_contents.h. The entries, the spends, the held pour and the holder's side;
// the host's seams that seed and end entries are in item_contents_seams.cpp.

#include "item_contents_internal.h"

#include "coop/items/item_contents.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/roster_ledger.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <cmath>
#include <iterator>
#include <list>
#include <unordered_map>
#include <unordered_set>

namespace coop::item_contents {
namespace detail {
namespace {

namespace N = coop::net;

constexpr float kSlack = 0.01f;                  // float noise on a spend
constexpr uint64_t kPourHoldMs = 5000;           // how long a pour waits for a count to arrive

std::unordered_map<std::string, std::unordered_map<std::wstring, Entry>> g_entries;
std::unordered_map<std::wstring, std::string> g_ownerOf;   // key -> the GUID that owns its entry
std::unordered_set<std::string> g_capSaid;                 // the GUIDs whose cap was said

// An entry that ended with its number still the host's: its key left its owner's profile, or its drop was answered. It keeps its
// number and leaves the live cap, so an item that comes back is counted from it and never from the claim (no reset by omission).
// One per key. Each GUID holds at most kMaxTombstonesPerGuid and evicts its own oldest first, so one GUID cannot flush another's;
// the pool as a whole is bounded at kMaxTombstones, its oldest going first.
struct Tomb {
    std::string guid;
    float value = 0.f;
    Source source = Source::Claimed;
    std::list<std::wstring>::iterator at;
};
std::unordered_map<std::wstring, Tomb> g_tombs;
std::list<std::wstring> g_tombOrder;                       // oldest first
std::unordered_map<std::string, size_t> g_tombsOf;         // per GUID
bool g_tombCapSaid = false;

void EraseTomb(const std::wstring& key) {
    const auto t = g_tombs.find(key);
    if (t == g_tombs.end()) return;
    const auto n = g_tombsOf.find(t->second.guid);
    if (n != g_tombsOf.end() && --n->second == 0) g_tombsOf.erase(n);
    g_tombOrder.erase(t->second.at);
    g_tombs.erase(t);
}

N::Session* g_session = nullptr;
dev::Counts g_counts;

// The one held pour of a slot (R: one per slot; a newer pour replaces it, and the replaced one is answered).
struct Pending {
    bool has = false;
    PourAsk ask;
    ResumeFn fn = nullptr;
};
coop::roster_ledger::PerSlotState<Pending> g_pending;
coop::roster_ledger::PerSlotState<bool> g_unseedable;       // the slot's profile seeds nothing
coop::roster_ledger::PerSlotState<bool> g_unseedableSaid;
coop::roster_ledger::PerSlotState<bool> g_defaultSaid;      // a held bag or concrete bucket started from its class default
coop::roster_ledger::PerSlotState<bool> g_dropRefusedSaid;  // a drop of another GUID's key was refused (said once)
coop::roster_ledger::PerSlotState<bool> g_rowRefusedSaid;   // the host's row could not be sent back to the slot (said once)
size_t g_pendingCount = 0;
// The one window of a slot's wait for its held item's count, shared by the held pour and the verbs on the held item: when it
// opened, zero while closed. It ends with the pending pour, the hand emptying or a verb that no longer waits.
coop::roster_ledger::PerSlotState<uint64_t> g_windowSince;

uint64_t OpenWindow(uint8_t slot, uint64_t since) {
    if (!g_windowSince[slot]) g_windowSince[slot] = since ? since : N::NowMs();
    return g_windowSince[slot];
}

void ClearPending(uint8_t slot) {
    if (g_pending[slot].has) --g_pendingCount;
    g_pending[slot] = Pending{};
    g_windowSince[slot] = 0;
}

// Answered and gone: the holder is given back what it poured, then the judge answers its own way.
void RefusePending(uint8_t slot, const char* why) {
    if (!g_pending[slot].has) return;
    const Pending p = g_pending[slot];
    ClearPending(slot);
    ++g_counts.pendingRefused;
    UE_LOGI("item_contents: slot %u's held pour of %.1f into '%ls' is refused: %s", static_cast<unsigned>(slot),
            static_cast<double>(p.ask.amount), p.ask.target.c_str(), why);
    SendRestore(slot, p.ask.amount);
    p.fn(slot, p.ask, Resume::Refuse);
}

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

}  // namespace

bool Red(const char* token) {
    static const std::string red = coop::config::ResolveEnum(::coop::config_registry::rows::item_contents_red);
    return red == token;
}

dev::Counts& MutableCounts() { return g_counts; }
N::Session* SessionNow() { return g_session; }
bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

const std::string& GuidOf(uint8_t slot) {
    static const std::string none;
    return InRoster(slot) ? coop::roster_ledger::Get(slot).guid : none;
}

Entry* Lookup(const std::string& guid, const std::wstring& key) {
    const auto g = g_entries.find(guid);
    if (g == g_entries.end()) return nullptr;
    const auto e = g->second.find(key);
    if (e == g->second.end()) return nullptr;
    if (e->second.dropped && N::NowMs() >= e->second.releaseAtMs) {
        // The drop's record never came: the entry ends at the lane's own deadline for it.
        ++g_counts.dropReleased;
        KeepAsTomb(guid, key, e->second.value, e->second.source);
        g_ownerOf.erase(key);
        g->second.erase(e);
        return nullptr;
    }
    return &e->second;
}

Entry* LookupAny(const std::wstring& key, const std::string** owner) {
    const auto o = g_ownerOf.find(key);
    if (o == g_ownerOf.end()) return nullptr;
    Entry* const e = Lookup(o->second, key);
    if (owner) *owner = e ? &o->second : nullptr;
    return e;
}

Add Insert(const std::string& guid, const std::wstring& key, const ClassRow& row, float value, Source source) {
    if (Lookup(guid, key)) return Add::Exists;
    const auto o = g_ownerOf.find(key);
    if (o != g_ownerOf.end() && o->second != guid && LookupAny(key)) return Add::Foreign;
    const auto tomb = g_tombs.find(key);
    if (tomb != g_tombs.end() && tomb->second.guid != guid) return Add::Foreign;
    auto& mine = g_entries[guid];
    if (mine.size() >= kMaxEntriesPerGuid) {
        if (g_capSaid.insert(guid).second)
            UE_LOGW("item_contents: guid %s holds %zu entries -- a seed past the cap is refused (said once)", guid.c_str(),
                    mine.size());
        return Add::Capped;
    }
    Entry e;
    e.value = Bound(row, value);
    e.source = source;
    e.row = &row;
    if (tomb != g_tombs.end()) {   // the item comes back: the number it left with, not the one it claims now
        e.value = Bound(row, tomb->second.value);
        e.source = tomb->second.source;
        EraseTomb(key);
    }
    mine[key] = e;
    g_ownerOf[key] = guid;
    return Add::Added;
}

bool Place(const std::string& guid, const std::wstring& key, const ClassRow& row, float value) {
    // The cap is checked before anything is erased: a take that cannot be counted leaves what stood under the key as it was.
    if (g_entries[guid].size() >= kMaxEntriesPerGuid && !g_entries[guid].count(key)) {
        if (g_capSaid.insert(guid).second)
            UE_LOGW("item_contents: guid %s holds %zu entries -- a take past the cap is not counted (said once)", guid.c_str(),
                    g_entries[guid].size());
        return false;
    }
    EraseTomb(key);   // a take the host observed is the truth over the number a key left with
    const auto o = g_ownerOf.find(key);
    if (o != g_ownerOf.end()) {
        g_entries[o->second].erase(key);   // a take the host observed is the truth over whatever stood under the key
        g_ownerOf.erase(o);
    }
    Entry e;
    e.value = Bound(row, value);
    e.source = Source::Observed;
    e.row = &row;
    g_entries[guid][key] = e;
    g_ownerOf[key] = guid;
    return true;
}

void Release(const std::string& guid, const std::wstring& key) {
    const auto g = g_entries.find(guid);
    if (g != g_entries.end()) g->second.erase(key);
    const auto o = g_ownerOf.find(key);
    if (o != g_ownerOf.end() && o->second == guid) g_ownerOf.erase(o);
    const auto t = g_tombs.find(key);
    if (t != g_tombs.end() && t->second.guid == guid) EraseTomb(key);
}

bool HasEntries(const std::string& guid) {
    const auto g = g_entries.find(guid);
    return g != g_entries.end() && !g->second.empty();
}

void TombstoneAbsent(const std::string& guid, const std::unordered_set<std::wstring>& present, const std::wstring& heldKey) {
    // [dev] the handover drill's red: an entry outlives its drop, and a profile that arrives without the item does not end it.
    if (Red("keep_at_drop")) return;
    const auto g = g_entries.find(guid);
    if (g == g_entries.end()) return;
    for (auto it = g->second.begin(); it != g->second.end();) {
        const std::wstring& key = it->first;
        const Entry& e = it->second;
        if (e.dropped || key == heldKey || present.count(key)) {
            ++it;
            continue;
        }
        KeepAsTomb(guid, key, e.value, e.source);
        g_ownerOf.erase(key);
        it = g->second.erase(it);
    }
}

void KeepAsTomb(const std::string& guid, const std::wstring& key, float value, Source source) {
    EraseTomb(key);
    const auto mine = g_tombsOf.find(guid);
    const bool overQuota = mine != g_tombsOf.end() && mine->second >= kMaxTombstonesPerGuid;
    if (overQuota || g_tombs.size() >= kMaxTombstones) {
        if (!g_tombCapSaid) {
            g_tombCapSaid = true;
            UE_LOGW("item_contents: guid %s holds %zu tombstones, %zu in all -- the oldest is dropped for each new one (said once)",
                    guid.c_str(), mine == g_tombsOf.end() ? size_t{0} : mine->second, g_tombs.size());
        }
        std::wstring oldest;   // this GUID's own when it is over its quota, else the pool's
        for (const std::wstring& k : g_tombOrder)
            if (!overQuota || g_tombs[k].guid == guid) {
                oldest = k;
                break;
            }
        EraseTomb(oldest);
    }
    g_tombOrder.push_back(key);
    g_tombs[key] = Tomb{guid, value, source, std::prev(g_tombOrder.end())};
    ++g_tombsOf[guid];
}

void EndDrop(const std::string& guid, const std::wstring& key) {
    const Entry* const e = Lookup(guid, key);   // a drop past its own deadline is a tombstone already
    if (!e) return;
    const float value = e->value;
    const Source source = e->source;
    Release(guid, key);
    KeepAsTomb(guid, key, value, source);
}

void ClearAll() {
    g_entries.clear();
    g_ownerOf.clear();
    g_capSaid.clear();
    g_tombs.clear();
    g_tombOrder.clear();
    g_tombsOf.clear();
    g_tombCapSaid = false;
}

bool FirstRowRefusal(uint8_t slot) {
    if (!InRoster(slot) || g_rowRefusedSaid[slot]) return false;
    g_rowRefusedSaid[slot] = true;
    return true;
}

void SetUnseedable(uint8_t slot, bool unseedable) {
    if (!InRoster(slot)) return;
    g_unseedable[slot] = unseedable;
    if (!unseedable) g_unseedableSaid[slot] = false;
}

// ---- the sends ----

namespace {

void SendState(uint8_t slot, const std::wstring& key, float value, uint8_t op) {
    if (!g_session || !InRoster(slot)) return;
    if (key.size() > sizeof(N::WireKey::data)) {
        UE_LOGW("item_contents: the key '%ls' is past the wire key (%zu chars) -- slot %u is not told its number",
                key.c_str(), sizeof(N::WireKey::data), static_cast<unsigned>(slot));
        return;
    }
    N::ItemContentStatePayload p{};
    N::WireKeyFromString(key, p.key);
    p.value = value;
    p.op = op;
    if (g_session->SendReliableToSlot(slot, N::ReliableKind::ItemContentState, &p, sizeof(p))) ++g_counts.statesSent;
    else UE_LOGW("item_contents: the session refused the state for slot %u", static_cast<unsigned>(slot));
}

}  // namespace

void SendSet(uint8_t slot, const std::wstring& key, float value) {
    if (Entry* const e = Lookup(GuidOf(slot), key)) e->corrected = true;
    SendState(slot, key, value, N::kItemContentOpSet);
}
void SendRestore(uint8_t slot, float amount) { SendState(slot, std::wstring(), amount, N::kItemContentOpRestore); }

void DrainPour(uint8_t slot) {
    if (!InRoster(slot) || !g_pending[slot].has) return;
    const Pending p = g_pending[slot];
    ClearPending(slot);
    ++g_counts.pendingDrained;
    p.fn(slot, p.ask, Resume::Retry);   // still no entry: the judge holds it again, under the time it first waited from
}

void SeedSettled(uint8_t slot, const std::wstring& key) {
    DrainPour(slot);
    float value = 0.f;
    if (coop::item_contents::Peek(GuidOf(slot), key, value)) SendSet(slot, key, value);
}

}  // namespace detail

using namespace detail;

// ---- the ledger ----

bool Peek(const std::string& guid, const std::wstring& key, float& value) {
    const Entry* const e = Lookup(guid, key);
    if (!e) return false;
    value = e->value;
    return true;
}

bool Set(const std::string& guid, const std::wstring& key, float value) {
    Entry* const e = Lookup(guid, key);
    if (!e || !Plausible(value)) return false;
    e->value = Bound(*e->row, value);
    return true;
}

void NoteHostWrite(const std::wstring& key, float value) {
    if (!Plausible(value)) return;
    if (Entry* const e = LookupAny(key)) {
        e->value = Bound(*e->row, value);
        return;
    }
    // A key that left its holder's profile is a tombstone: a claim of it is counted from the number it left with, which the
    // host's write is the newer of.
    // (its class's maximum bounds it again when the claim takes it, Insert).
    const auto t = g_tombs.find(key);
    if (t != g_tombs.end()) t->second.value = value > 0.f ? value : 0.f;
}

bool SpendAll(const std::string& guid, const std::wstring& key, float need) {
    Entry* const e = Lookup(guid, key);
    if (!e || !Plausible(need) || need < 0.f || e->value + kSlack < need) return false;
    e->value = e->value > need ? e->value - need : 0.f;
    return true;
}

float SpendUpTo(const std::string& guid, const std::wstring& key, float want) {
    Entry* const e = Lookup(guid, key);
    if (!e || !Plausible(want) || !(want > 0.f)) return 0.f;
    const float paid = want < e->value ? want : e->value;
    e->value -= paid;
    return paid;
}

bool RefusesDrop(uint8_t slot, const std::wstring& key) {
    const std::string* owner = nullptr;
    if (!InRoster(slot) || !LookupAny(key, &owner) || !owner || *owner == GuidOf(slot)) return false;
    ++g_counts.dropRefusedOwner;
    if (!g_dropRefusedSaid[slot]) {
        g_dropRefusedSaid[slot] = true;
        UE_LOGW("item_contents: slot %u dropped '%ls', which another player owns -- the drop is refused (said once)",
                static_cast<unsigned>(slot), key.c_str());
    }
    return true;
}

std::wstring HeldKey(uint8_t slot) {
    if (!InRoster(slot)) return {};
    std::wstring key = coop::hand_record_sync::HeldKey(slot);
    if (key.empty() || key == L"None") return {};
    // [dev] the forgekey drill's red: the key the hand record named is taken as the held item's, and a key with no entry is
    // counted from the held class's default, as if the hand record alone were a take.
    if (Red("handkey_trust")) {
        if (!Lookup(GuidOf(slot), key))
            if (const ClassRow* const row = RowOfClass(coop::hand_item::LastHeldClass(slot)))
                Insert(GuidOf(slot), key, *row, row->def, Source::Claimed);
        return key;
    }
    // The entry stands for the class it was counted under: a hand that holds another class under this key names a swap or a
    // forgery, and the key counts nothing (the row the table gives the held class is the entry's, or the key is no key).
    const Entry* const e = Lookup(GuidOf(slot), key);
    return e && e->row == RowOfClass(coop::hand_item::LastHeldClass(slot)) ? key : std::wstring();
}

bool PeekHeld(uint8_t slot, float& value) {
    const std::wstring key = HeldKey(slot);
    return !key.empty() && Peek(GuidOf(slot), key, value);
}

bool SetHeld(uint8_t slot, float value) {
    const std::wstring key = HeldKey(slot);
    return !key.empty() && Set(GuidOf(slot), key, value);
}

bool SpendAllHeld(uint8_t slot, float need) {
    const std::wstring key = HeldKey(slot);
    return !key.empty() && SpendAll(GuidOf(slot), key, need);
}

bool ReportsTrusted() {
    static const bool trusted = Red("trust");
    return trusted;
}

bool SpendUpToHeld(uint8_t slot, float want, float reported, float& paid) {
    paid = 0.f;
    const std::wstring key = HeldKey(slot);
    if (key.empty() || !Lookup(GuidOf(slot), key)) return false;
    paid = SpendUpTo(GuidOf(slot), key, want);
    if (paid + kSlack < reported) {
        // The client's can gave `reported` and the host took less: the holder is told what the host counts.
        ++g_counts.paidShort;
        float now = 0.f;
        Peek(GuidOf(slot), key, now);
        SendSet(slot, key, now);
    }
    return true;
}

bool PeekHeldOrDefault(uint8_t slot, const wchar_t* cls, float& value) {
    if (PeekHeld(slot, value)) return true;
    const std::wstring key = coop::hand_record_sync::HeldKey(slot);
    const ClassRow* const row = RowOfClass(cls);
    if (!InRoster(slot) || key.empty() || key == L"None" || !row) return false;
    if (RowOfClass(coop::hand_item::LastHeldClass(slot)) != row) return false;   // the hand holds another class under this key
    if (Insert(GuidOf(slot), key, *row, row->def, Source::Claimed) != Add::Added) return false;
    if (!g_defaultSaid[slot]) {
        g_defaultSaid[slot] = true;
        UE_LOGW("item_contents: slot %u holds a %ls the host never saw taken from the world -- its count starts at the class "
                "default %.0f (said once)", static_cast<unsigned>(slot), cls, static_cast<double>(row->def));
    }
    value = row->def;
    return true;
}

void RestoreHeld(uint8_t slot, float before) {
    const std::wstring key = HeldKey(slot);
    if (key.empty()) return;
    Set(GuidOf(slot), key, before);
    SendSet(slot, key, before);
}

// ---- the held pour ----

void HoldPour(uint8_t slot, const PourAsk& ask, ResumeFn fn) {
    if (!InRoster(slot) || !fn) return;
    const bool unseedable = g_unseedable[slot];
    // [dev] the firstpour drill's red: no pour waits, a pour with no count yet is refused.
    if (unseedable || Red("hold_off")) {
        if (unseedable && !g_unseedableSaid[slot]) {
            g_unseedableSaid[slot] = true;
            UE_LOGW("item_contents: slot %u's profile seeds nothing (quarantined or invalid) -- its pours are refused and given "
                    "back (said once)", static_cast<unsigned>(slot));
        }
        ++g_counts.pendingRefused;
        SendRestore(slot, ask.amount);
        fn(slot, ask, Resume::Refuse);
        return;
    }
    if (g_pending[slot].has) RefusePending(slot, "a newer pour replaced it");
    Pending& p = g_pending[slot];
    p.has = true;
    p.ask = ask;
    if (p.ask.sinceMs == 0) ++g_counts.pending;
    p.ask.sinceMs = OpenWindow(slot, p.ask.sinceMs);
    p.fn = fn;
    ++g_pendingCount;
}

void OnHeldKeyChanged(uint8_t slot) {
    if (!InRoster(slot)) return;
    const bool emptied = coop::hand_record_sync::HeldKey(slot).empty();
    if (!g_pending[slot].has) {
        if (emptied) g_windowSince[slot] = 0;   // a hold with no key starts its wait afresh
        return;
    }
    if (emptied) RefusePending(slot, "the hand emptied");
    else DrainPour(slot);
}

KeyWait WaitForHeldKey(uint8_t slot) {
    if (!InRoster(slot) || g_unseedable[slot]) return KeyWait::Ready;   // nothing to wait for: the caller refuses on what it reads
    const std::wstring key = coop::hand_record_sync::HeldKey(slot);
    const bool pours = g_pending[slot].has;   // the window is the pour's too: it ends with the pour
    if (!key.empty() && key != L"None") {
        if (!pours) g_windowSince[slot] = 0;
        return KeyWait::Ready;
    }
    if (N::NowMs() < OpenWindow(slot, 0) + kPourHoldMs) return KeyWait::Waiting;
    if (!pours) g_windowSince[slot] = 0;   // the bound passed: this verb is refused, the next gets a window of its own
    return KeyWait::Expired;
}

void Tick() {
    if (!g_pendingCount) return;   // the one test of every tick
    // The bound of a held pour is the only reader of the clock: nothing announces that a count never comes.
    const uint64_t now = N::NowMs();
    for (uint8_t s = 1; s < N::kMaxPeers; ++s)
        if (g_pending[s].has && now >= g_pending[s].ask.sinceMs + kPourHoldMs) RefusePending(s, "no count arrived in time");
}

void OnPeerLeft(uint8_t slot) {
    if (!InRoster(slot)) return;
    ClearPending(slot);   // its sender is gone: nothing to answer
    g_unseedable[slot] = false;
    g_unseedableSaid[slot] = false;
    g_defaultSaid[slot] = false;
    g_dropRefusedSaid[slot] = false;
    g_rowRefusedSaid[slot] = false;
}

void OnDisconnect() {
    // The entries and tombstones stay: the stored profile outlives the session, and a rejoin finds them (they clear at a world
    // change). The pours go unanswered, since the session that would carry the answer is gone.
    for (uint8_t s = 1; s < N::kMaxPeers; ++s) OnPeerLeft(s);
    g_counts = dev::Counts{};
    g_session = nullptr;
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || !InRoster(static_cast<uint8_t>(slot))) return;
    const uint8_t s = static_cast<uint8_t>(slot);
    const auto g = g_entries.find(GuidOf(s));
    if (g == g_entries.end()) return;
    for (auto& [key, e] : g->second)
        if (e.corrected && !e.dropped) SendState(s, key, e.value, N::kItemContentOpSet);
}

// ---- the holder ----

void OnState(const N::ItemContentStatePayload& p) {
    UE_ASSERT_GAME_THREAD("item_contents::OnState");
    const std::wstring key = N::StringFromWireKey(p.key);
    void* const hand = coop::hand_item::LocalHandActor();
    ++g_counts.statesApplied;
    if (p.op == N::kItemContentOpRestore) {
        // A pour the host did not take: the can the player poured from gets it back.
        const ClassRow* const row = hand ? RowOfActor(hand) : nullptr;
        float have = 0.f;
        if (!row || row->kind != Kind::GasCan || !ReadActor(hand, *row, have)) {
            UE_LOGW("item_contents: a pour of %.1f was given back and the hand holds no counted can -- nothing to give it to",
                    static_cast<double>(p.value));
            return;
        }
        WriteActor(hand, *row, Bound(*row, have + p.value));
        UE_LOGI("item_contents: the host did not take %.1f of this player's pour -- it is back in the can (%.1f -> %.1f)",
                static_cast<double>(p.value), static_cast<double>(have), static_cast<double>(Bound(*row, have + p.value)));
        return;
    }
    const ClassRow* heldRow = hand ? RowOfActor(hand) : nullptr;
    const bool heldIsIt = heldRow && ue_wrap::prop::GetInteractableKeyString(hand) == key;
    if (heldIsIt) WriteActor(hand, *heldRow, p.value);
    // The inventory record of that key, whichever class it is: its own class says where its number is.
    bool stored = false;
    ue_wrap::save_record::SaveRecord rec;
    if (ue_wrap::inventory::ReadByKey(key, rec))
        if (const ClassRow* const row = RowOfClass(rec.className)) stored = WriteInventory(key, *row, p.value);
    UE_LOGI("item_contents: the host counts %.1f for '%ls' (held %d, in the pockets %d)", static_cast<double>(p.value),
            key.c_str(), heldIsIt ? 1 : 0, stored ? 1 : 0);
}

void Install(N::Session* session) {
    g_session = session;
    InstallSeams(session);
}

namespace dev {
bool EntryOf(const std::string& guid, const std::wstring& key, float& value, Source& source) {
    const Entry* const e = Lookup(guid, key);
    if (!e) return false;
    value = e->value;
    source = e->source;
    return true;
}
Counts CountsNow() { return g_counts; }

bool SeedStaged(uint8_t slot, const std::wstring& key, const wchar_t* cls, float value) {
    const ClassRow* const row = cls ? RowOfClass(cls) : nullptr;
    const std::string& guid = GuidOf(slot);
    if (!row || guid.empty() || key.empty() || !Plausible(value) || !Place(guid, key, *row, value)) return false;
    ++g_counts.seededObserved;
    UE_LOGI("item_contents: [dev] a drill staged '%ls' (%ls) into slot %u's hand: %.1f is the host's count", key.c_str(), cls,
            static_cast<unsigned>(slot), static_cast<double>(value));
    DrainPour(slot);
    return true;
}
}  // namespace dev

}  // namespace coop::item_contents
