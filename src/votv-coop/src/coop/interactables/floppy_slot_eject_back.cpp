// coop/interactables/floppy_slot_eject_back.cpp -- see coop/interactables/floppy_slot_internal.h. Two peers put a disc into one
// slot inside one poll: the host's slot holds the first, and a claim naming another disc is refused (RefuseClaim). The
// claimant's own insert destroyed its disc's actor, so its disc exists in its slot alone; when the host's canonical arrives,
// the claimant takes it back out through the game's own eject, and writes the canonical once the eject has finished.
//
// The end of the eject is an event: the finish function of the device's out-timeline, which runs after the body that spawns
// the disc from the slot's fields (serverBox_C::Timeline_2__FinishedFunc, laptop_C::Timeline_0__FinishedFunc). A laptop still
// sliding its last disc in refuses an eject (laptop_C.floppyProcess), so that eject is issued at the end of the insert's
// timeline (laptop_C::TL_floppy__FinishedFunc). The ejected disc is a client-born prop and crosses by the existing prop birth.

#include "floppy_slot_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/floppy_slot_eject_back.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <map>
#include <set>
#include <utility>

namespace coop::floppy_slot_sync::eject_back {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace L  = ue_wrap::laptop;
namespace SB = ue_wrap::serverbox;

UE_FACT_FN(kRowBoxEjectEnd, "floppy_slot_eject_back", L"serverBox_C", L"Timeline_2__FinishedFunc", Declared);
UE_FACT_FN(kRowLaptopEjectEnd, "floppy_slot_eject_back", L"laptop_C", L"Timeline_0__FinishedFunc", Declared);
UE_FACT_FN(kRowLaptopInsertEnd, "floppy_slot_eject_back", L"laptop_C", L"TL_floppy__FinishedFunc", Declared);
constexpr int kTagBoxEject = 0x464C5001;      // 'FLP'
constexpr int kTagLaptopEject = 0x464C5002;
constexpr int kTagLaptopInsert = 0x464C5003;

// Causes the host said a refusal for; a flood of distinct keys stops being said at the cap (the claims are rate-bound already).
constexpr size_t kMaxSaid = 32;

struct Pending {
    void*    device = nullptr;
    int32_t  objIndex = -1;   // the device's slot in the object array, for its destroy
    Slot     canonical;       // the newest the host said for this device
    uint32_t gen = 0;
    bool     issued = false;  // the game's eject was called and took; false while it waits (a laptop sliding its last disc in,
                              // the watches not live, an eject the game refused) -- the client's disc stays in the slot
};

std::map<uint32_t, Pending> g_pending;
std::map<uint32_t, std::wstring> g_claimed;  // per device: the record of the last disc this client claimed, sent or not
std::set<std::pair<uint32_t, std::wstring>> g_said;
dev::SwapCounts g_counts{};
dev::LandingFn g_observer = nullptr;
bool g_watchTried = false;
bool g_listening = false;
bool g_worldListening = false;

uint32_t IndexOf(uint32_t key) { return key & 0xFFFFu; }
FS::DeviceKind KindOf(uint32_t key) { return static_cast<FS::DeviceKind>(key >> 16); }

// Whether two records name one disc (detail::DiscIdentity).
bool SameRecord(const std::wstring& a, const std::wstring& b) { return detail::DiscIdentity(a) == detail::DiscIdentity(b); }

void Notify(FS::DeviceKind kind, size_t index, dev::Landing how) {
    if (g_observer) g_observer(static_cast<uint8_t>(kind), static_cast<uint8_t>(index), how);
}

bool WatchesLive(FS::DeviceKind kind) {
    if (kind == FS::DeviceKind::ServerBox) return sg::NameWatchLive(kRowBoxEjectEnd, kTagBoxEject);
    return sg::NameWatchLive(kRowLaptopEjectEnd, kTagLaptopEject) && sg::NameWatchLive(kRowLaptopInsertEnd, kTagLaptopInsert);
}

// The game's own eject, and whether it took: both devices clear the slot's type inside the call (serverBox_C ejectFloppy,
// laptop_C ejectDisc), and refuse with a hint when the slot is empty or (the laptop) still sliding a disc in. A slot that reads
// no disc afterwards was ejected; a slot with no disc before has nothing to eject and the call is not made.
bool IssueEject(FS::DeviceKind kind, void* device) {
    FS::Scalars st{};
    if (!FS::ReadScalars(kind, device, st) || st.floppyType < 0) return false;
    const bool called = kind == FS::DeviceKind::Laptop ? L::CallEjectDisc() : SB::CallEjectFloppy(device);
    return called && FS::ReadScalars(kind, device, st) && st.floppyType < 0;
}

bool TryIssue(const FS::DeviceKind kind, Pending& p) {
    if (p.issued || !IssueEject(kind, p.device)) return p.issued;
    p.issued = true;
    ++g_counts.ejected;
    return true;
}

// The client's disc stays where it is; every pending entry goes (a world change, a session's end).
void DropAll(const char* why) {
    if (g_pending.empty()) return;
    g_counts.dropped += static_cast<uint32_t>(g_pending.size());
    UE_LOGW("floppy_slot_sync: %zu eject(s) of a peer's own disc never finished (%s)", g_pending.size(), why);
    g_pending.clear();
}

void OnWorldChange() noexcept {
    DropAll("the world changed");
    g_claimed.clear();
}

// The eject's end, or the end of the insert a laptop waited on: the slot is empty and the disc stands, so the canonical goes in.
void Land(uint32_t key, Pending&& p) {
    const FS::DeviceKind kind = KindOf(key);
    const size_t index = IndexOf(key);
    detail::ApplySlot(kind, index, p.device, p.canonical);
    if (kind == FS::DeviceKind::Laptop) detail::SetLaptopGen(p.gen);
    ++g_counts.finished;
    UE_LOGI("floppy_slot_sync: CLIENT's disc is out; device %zu takes the host's canonical (key '%ls')", index,
            FS::ObjectDataKey(p.canonical.c.objectData).c_str());
    Notify(kind, index, dev::Landing::EjectedBack);
}

// A finish of the lane's own eject. The same functions end the local player's own eject of the device, so only a device this lane
// ejected is touched.
void OnEjectEnd(const sg::Call& c, FS::DeviceKind kind) {
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (KindOf(it->first) != kind || it->second.device != c.object || !it->second.issued) continue;
        const uint32_t key = it->first;
        Pending p = std::move(it->second);
        g_pending.erase(it);
        Land(key, std::move(p));
        return;
    }
}

void OnBoxEjectEnd(const sg::Call& c) { OnEjectEnd(c, FS::DeviceKind::ServerBox); }
void OnLaptopEjectEnd(const sg::Call& c) { OnEjectEnd(c, FS::DeviceKind::Laptop); }

// The laptop's insert ended: an eject the lane waited on is issued now (floppyProcess is false at this body's end).
void OnLaptopInsertEnd(const sg::Call& c) {
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (KindOf(it->first) != FS::DeviceKind::Laptop || it->second.device != c.object || it->second.issued) continue;
        // An eject that does not take here stays held, and the 1 Hz retry issues it again; the client's disc is never written over.
        if (WatchesLive(FS::DeviceKind::Laptop)) TryIssue(FS::DeviceKind::Laptop, it->second);
        return;
    }
}

// A device destroyed with its eject pending never finishes it: the pending state goes with it, said.
void OnDeleted(void*, void* obj, void* cls, int32_t index) {
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (it->second.device != obj || it->second.objIndex != index || !OI::IsDeadTenant(obj, index, cls)) continue;
        ++g_counts.dropped;
        UE_LOGW("floppy_slot_sync: device %u was destroyed while its disc was being ejected -- the pending canonical is dropped",
                static_cast<unsigned>(IndexOf(it->first)));
        g_pending.erase(it);
        return;
    }
}

Take Begin(FS::DeviceKind kind, size_t index, void* device, const Slot& holds, const Slot& in, uint32_t gen) {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::disc_swap_off);
    const uint32_t key = detail::DeviceKey(kind, index);
    const std::wstring ownKey = FS::ObjectDataKey(holds.c.objectData);
    const std::wstring hostKey = FS::ObjectDataKey(in.c.objectData);
    if (off) {
        ++g_counts.overwrote;
        UE_LOGW("floppy_slot_sync: disc_swap_off -- this peer's disc (key '%ls') is written over by the host's (key '%ls') in "
                "device %zu", ownKey.c_str(), hostKey.c_str(), index);
        return Take::Overwrite;
    }
    Pending p;
    p.device = device;
    p.objIndex = R::InternalIndexOf(device);
    p.canonical = in;
    p.gen = gen;
    // A device with no slot in the object array is invisible to OnDeleted; RetryHeld's liveness test drops it instead.
    if (p.objIndex < 0)
        UE_LOGE("floppy_slot_sync: device %zu has no object-array index -- its destroy cannot be heard, the 1 Hz retry watches it", index);
    const bool slides = kind == FS::DeviceKind::Laptop && L::FloppyBusy();
    const bool live = WatchesLive(kind);
    if (live && !slides) TryIssue(kind, p);
    const bool issued = p.issued;
    g_pending[key] = std::move(p);
    // The client's disc is never written over: until its eject takes, the slot stays this peer's and the canonical waits.
    if (issued || slides)
        UE_LOGI("floppy_slot_sync: CLIENT's disc (key '%ls') meets the host's (key '%ls') in device %zu -- it comes back out through "
                "the game's own eject%s", ownKey.c_str(), hostKey.c_str(), index, slides ? " once the laptop's insert ends" : "");
    else
        UE_LOGW("floppy_slot_sync: CLIENT's disc (key '%ls') meets the host's (key '%ls') in device %zu, and its eject cannot run "
                "(%s) -- the disc stays in the slot and the eject is retried every second", ownKey.c_str(), hostKey.c_str(), index,
                live ? "the game's eject did not take" : "the finish watches are not live");
    return Take::Deferred;
}

}  // namespace

void EnsureWatches() {
    if (!g_listening) g_listening = OI::AddListener(OI::Listener{nullptr, nullptr, &OnDeleted});
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    if (g_watchTried) return;
    g_watchTried = true;
    const bool box = sg::WatchName(kRowBoxEjectEnd, kTagBoxEject, nullptr, &OnBoxEjectEnd);
    const bool eject = sg::WatchName(kRowLaptopEjectEnd, kTagLaptopEject, nullptr, &OnLaptopEjectEnd);
    const bool insert = sg::WatchName(kRowLaptopInsertEnd, kTagLaptopInsert, nullptr, &OnLaptopInsertEnd);
    if (box && eject && insert)
        UE_LOGI("floppy_slot_eject_back: the three eject and insert watches are registered");
    else
        UE_LOGE("floppy_slot_eject_back: a watch was refused (box eject=%d laptop eject=%d laptop insert=%d)", box ? 1 : 0,
                eject ? 1 : 0, insert ? 1 : 0);
}

Claim JudgeClaim(FS::DeviceKind kind, size_t index, uint8_t senderSlot, const Slot& holder, const Slot& claim) {
    if (claim.st.floppyType < 0 || holder.st.floppyType < 0) return Claim::Take;
    if (SameRecord(holder.c.objectData, claim.c.objectData)) {
        // The laptop's rows are its quad's; a box's rows and read-writes are the slot's, and a claim that edits them is applied.
        const bool same = kind == FS::DeviceKind::Laptop || detail::SlotEquals(kind, holder, claim);
        return same ? Claim::Echo : Claim::Take;
    }
    ++g_counts.refused;
    const std::wstring claimKey = FS::ObjectDataKey(claim.c.objectData);
    if (g_said.size() < kMaxSaid && g_said.emplace(detail::DeviceKey(kind, index), claimKey).second)
        UE_LOGI("floppy_slot_sync: HOST's slot %zu holds key '%ls'; the claim of slot %u names key '%ls' and is refused -- the "
                "claimant is answered with the holder's canonical and takes its own disc back out (said once per cause)",
                index, FS::ObjectDataKey(holder.c.objectData).c_str(), static_cast<unsigned>(senderSlot), claimKey.c_str());
    return Claim::Refuse;
}

void NoteClaim(FS::DeviceKind kind, size_t index, const Slot& cur) {
    const uint32_t key = detail::DeviceKey(kind, index);
    if (cur.st.floppyType < 0) g_claimed.erase(key);
    else g_claimed[key] = cur.c.objectData;
}

bool IsPending(FS::DeviceKind kind, size_t index) {
    return !g_pending.empty() && g_pending.count(detail::DeviceKey(kind, index)) != 0;
}

Take AtCanonical(FS::DeviceKind kind, size_t index, void* device, bool held, const Slot& holds, const Slot& in, uint32_t gen,
                 bool ownClaim) {
    const uint32_t key = detail::DeviceKey(kind, index);
    auto pend = g_pending.find(key);
    if (pend != g_pending.end()) {
        // The newest wins; a write now would put the new disc's record where the eject's deferred spawn is still to read it.
        pend->second.canonical = in;
        pend->second.gen = gen;
        ++g_counts.replaced;
        g_claimed.erase(key);
        return Take::Deferred;
    }
    bool claimedHere = false;
    auto claimed = g_claimed.find(key);
    if (claimed != g_claimed.end()) {
        claimedHere = held && SameRecord(claimed->second, holds.c.objectData);
        g_claimed.erase(claimed);
    }
    // Only a disc this peer put there is its to take back: a replica of the host's own (a join, the host's swap) is the
    // canonical's to write over, and it was never claimed nor unreported.
    if (!held || !(ownClaim || claimedHere) || in.st.floppyType < 0 || SameRecord(holds.c.objectData, in.c.objectData))
        return Take::Apply;
    return Begin(kind, index, device, holds, in, gen);
}

void NoteLanding(FS::DeviceKind kind, size_t index, bool overwrote) {
    Notify(kind, index, overwrote ? dev::Landing::Overwrote : dev::Landing::Landed);
}

void RetryHeld() {
    if (g_pending.empty()) return;
    for (auto it = g_pending.begin(); it != g_pending.end();) {
        Pending& p = it->second;
        const FS::DeviceKind kind = KindOf(it->first);
        if (p.objIndex < 0 && !R::IsLive(p.device)) {
            ++g_counts.dropped;
            UE_LOGW("floppy_slot_sync: device %u was destroyed while its disc was being ejected -- the pending canonical is dropped",
                    static_cast<unsigned>(IndexOf(it->first)));
            it = g_pending.erase(it);
            continue;
        }
        const bool slides = kind == FS::DeviceKind::Laptop && L::FloppyBusy();   // the insert's own finish issues it
        if (!p.issued && !slides && WatchesLive(kind) && TryIssue(kind, p))
            UE_LOGI("floppy_slot_sync: device %u's eject of the client's own disc is issued now", static_cast<unsigned>(IndexOf(it->first)));
        ++it;
    }
}

void Reset() {
    DropAll("the session ended");
    g_claimed.clear();
    g_said.clear();
}

}  // namespace coop::floppy_slot_sync::eject_back

namespace coop::floppy_slot_sync::dev {

SwapCounts Counts() { return eject_back::g_counts; }

void SetLandingObserver(LandingFn fn) { eject_back::g_observer = fn; }

}  // namespace coop::floppy_slot_sync::dev
