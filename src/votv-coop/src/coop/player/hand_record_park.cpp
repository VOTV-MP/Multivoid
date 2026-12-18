// coop/player/hand_record_park.cpp -- see coop/player/hand_record_park.h and coop/player/hand_record_sync.h.

#include "hand_record_park.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/roster_ledger.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::hand_record_sync {
namespace {

namespace SR = ue_wrap::save_record;
namespace CR = ue_wrap::class_resolve;
namespace N  = coop::net;

// A client's hand records the host judges: 4 at once, 2 a second. A record past it is not refused: the newest waits for
// the bucket to refill (a quick hotbar scroll ends on its final state), and a sender past it only replaces its own.
constexpr N::IntentBudget kBudget{4.0f, 2.0f};

// HOST: a client's newest record, waiting for its pacing token (raw: nothing of it is decoded before the token), and
// then, decoded, for every class it names to load. Every name was known at the decode (a registry asset or a listed
// class); `classLoaded` is set by the object index's OnClassLoaded and says one class has loaded since the last serve.
struct Parked {
    bool valid = false;
    std::vector<uint8_t> blob;
    bool decoded = false;
    SR::SaveRecord rec;
    bool waitingClasses = false;
    bool classLoaded = false;
};
coop::roster_ledger::PerSlotState<Parked> g_parked;
coop::roster_ledger::PerSlotState<coop::net::IntentBucket> g_bucket;

coop::roster_ledger::PerSlotState<uint32_t> g_replaced;     // a parked record a newer one replaced
coop::roster_ledger::PerSlotState<uint32_t> g_parkedTotal;  // records that began to wait on a class not loaded here
coop::roster_ledger::PerSlotState<uint32_t> g_woken;        // class-loaded announces that found a record waiting
coop::roster_ledger::PerSlotState<uint32_t> g_idleServes;   // serves that left a waiting record parked
coop::roster_ledger::PerSlotState<std::wstring> g_waitSaid;  // the class the slot's last "waits for" line named
bool g_wakeOff = false;   // [dev] the park drill's red arm (hand_record_park_red): the announce is counted, no record is woken

// Every number a record carries, finite: a non-finite one is refused whole, never clamped (hook_anchor's shape).
bool RecordFinite(const SR::SaveRecord& r) {
    for (float f : r.xform) if (!std::isfinite(f)) return false;
    for (const auto& grp : r.floats) for (float f : grp) if (!std::isfinite(f)) return false;
    for (const auto& grp : r.vectors) for (const auto& v : grp) for (float f : v) if (!std::isfinite(f)) return false;
    for (const auto& grp : r.rotators) for (const auto& v : grp) for (float f : v) if (!std::isfinite(f)) return false;
    for (const auto& grp : r.transforms) for (const auto& v : grp) for (float f : v) if (!std::isfinite(f)) return false;
    for (const auto& s : r.signals)
        for (float f : {s.size, s.decoded, s.downloadedAtQuality, s.locX, s.locY}) if (!std::isfinite(f)) return false;
    return true;
}

// The record's shape, after its token: decode, the sender's own slot, a key, finite numbers, the bounds. A refusal is
// counted under its own reason.
bool DecodeAndCheck(uint8_t sender, Parked& p) {
    uint8_t slot = 0;
    if (!detail::Decode(p.blob, slot, p.rec)) { detail::Refuse(sender, Refusal::Malformed, L""); return false; }
    p.blob = {};
    const wchar_t* cls = p.rec.className.c_str();
    if (slot != sender) { detail::Refuse(sender, Refusal::WrongSlot, cls); return false; }
    // A held item is a keyed prop: a record without its key is a can mid-construction or a forgery.
    if (p.rec.key.empty() || p.rec.key == L"None") { detail::Refuse(sender, Refusal::Keyless, cls); return false; }
    if (!RecordFinite(p.rec)) { detail::Refuse(sender, Refusal::NonFinite, cls); return false; }
    if (const std::string why = BoundsFault(p.rec); !why.empty()) {
        detail::Refuse(sender, Refusal::Bounds, cls, why.c_str());
        return false;
    }
    return true;
}

// Whether every class a record names is one this peer holds or could load (a registry asset or a listed class). A name that is
// neither is no class here, and the record is refused at its arrival: nothing waits for a class that cannot come. The first
// name that is neither, or null when every name is known.
const std::wstring* FirstUnknownName(const SR::SaveRecord& r) {
    for (const auto& group : r.classes)
        for (const auto& leaf : group)
            if (!leaf.empty() && !CR::KnownAsset(leaf.c_str())) return &leaf;
    return nullptr;
}

// Whether every class a record names resolves, by the class index alone (a host never loads for a client's name). `at` is
// the name the verdict rests on: the first one that is refused (Gone), else the first one not loaded (Missing).
enum class Names : uint8_t { Found, Missing, Gone };
Names ResolveNames(const SR::SaveRecord& r, const std::wstring*& at) {
    Names out = Names::Found;
    at = nullptr;
    for (const auto& group : r.classes)
        for (const auto& leaf : group) {
            if (leaf.empty()) continue;  // a null class is no name
            const CR::ClassState st = CR::ResolveClass(leaf.c_str(), CR::AnyFamily(), CR::Load::LookupOnly).state;
            if (st == CR::ClassState::Refused) { at = &leaf; return Names::Gone; }
            if (st != CR::ClassState::Found) {
                if (out == Names::Found) at = &leaf;
                out = Names::Missing;
            }
        }
    return out;
}

// The class a refused record is of, as the refusal line's detail: the refusal's own class field names the unknown leaf.
std::string HeldClassDetail(const SR::SaveRecord& r) {
    std::string s = "(the record is of ";
    for (size_t i = 0; i < r.className.size() && i < 64; ++i) {
        const wchar_t c = r.className[i];
        s += (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?';
    }
    return s + ")";
}

// The object index announced a class loaded: each parked record that waits on a class is served again in its own tick. The
// callback runs in the index's drain, so it marks and does nothing else.
void OnClassLoadedEvent(void* /*ctx*/, void* /*cls*/) {
    for (uint8_t s = 1; s < N::kMaxPeers; ++s) {
        if (!g_parked[s].waitingClasses) continue;
        ++g_woken[s];
        if (!g_wakeOff) g_parked[s].classLoaded = true;
    }
}

}  // namespace

namespace detail {

// HOST: the slot's parked record: once the hand state it follows is applied (the host applies a client's hand states at
// a pace, so the one applied may be older than the one that arrived: prop_nametag waits the same way) and the sender's
// bucket holds a token, it is decoded and checked. A class it names that no registry asset or listed class answers to is
// refused at once; one that is a known asset not loaded yet waits for the object index's OnClassLoaded (OnClassLoadedEvent).
void ServeParked(uint8_t slot) {
    Parked& p = g_parked[slot];
    if (!p.valid) return;
    if (coop::hand_item::HandStateOwed(slot)) return;
    if (!p.decoded) {
        if (!g_bucket[slot].Take(kBudget, coop::net::NowMs())) return;
        if (!DecodeAndCheck(slot, p)) { p = Parked{}; return; }
        if (const std::wstring* unknown = FirstUnknownName(p.rec)) {
            Refuse(slot, Refusal::ClassUnknown, unknown->c_str(), HeldClassDetail(p.rec).c_str());
            p = Parked{};
            return;
        }
        p.decoded = true;
    }
    if (!p.rec.classes.empty()) {
        if (p.waitingClasses && !p.classLoaded) { ++g_idleServes[slot]; return; }
        p.classLoaded = false;
        const std::wstring* at = nullptr;
        const Names n = ResolveNames(p.rec, at);
        if (n == Names::Gone) {
            Refuse(slot, Refusal::ClassUnknown, at->c_str(), HeldClassDetail(p.rec).c_str());
            p = Parked{};
            return;
        }
        if (n == Names::Missing) {
            if (!p.waitingClasses) {
                ++g_parkedTotal[slot];
                // Said once per slot per class: a sender that repeats a record naming the same class is no new line.
                if (g_waitSaid[slot] != *at) {
                    g_waitSaid[slot] = *at;
                    UE_LOGI("hand_record: slot %u's record waits for %.64ls to load", static_cast<unsigned>(slot), at->c_str());
                }
            }
            p.waitingClasses = true;
            return;
        }
    }
    SR::SaveRecord rec = std::move(p.rec);
    p = Parked{};
    Judge(slot, std::move(rec));
}

void Park(uint8_t slot, std::vector<uint8_t>&& blob) {
    Parked& p = g_parked[slot];
    if (p.valid) {
        const uint32_t n = ++g_replaced[slot];
        if ((n & (n - 1)) == 0)
            UE_LOGI("hand_record: slot %u's parked record replaced by a newer one (#%u)", static_cast<unsigned>(slot), n);
    }
    p = Parked{};
    p.valid = true;
    p.blob = std::move(blob);
    ServeParked(slot);
}

bool IsParked(uint8_t slot) { return g_parked[slot].valid; }

void ClearParked(uint8_t slot) {
    g_parked[slot] = Parked{};
    g_waitSaid[slot].clear();
}

void ResetPace(uint8_t slot) { g_bucket[slot] = coop::net::IntentBucket{}; }

void InstallPark() {
    g_wakeOff = coop::config::ResolveFlag(::coop::config_registry::rows::hand_record_park_red);
    // A parked record that waits on a class is woken by the index's announce; added once (a second add is a no-op).
    if (!ue_wrap::object_index::AddListener(
            ue_wrap::object_index::Listener{nullptr, nullptr, nullptr, nullptr, nullptr, &OnClassLoadedEvent, nullptr}))
        UE_LOGE("hand_record: the object index refused the class-loaded listener -- a parked record naming an unloaded class "
                "is never served");
}

}  // namespace detail

ParkCounts ParkCountsFor(uint8_t slot) {
    if (slot >= N::kMaxPeers) return {};
    return {g_parkedTotal[slot], g_woken[slot], g_idleServes[slot]};
}

}  // namespace coop::hand_record_sync
