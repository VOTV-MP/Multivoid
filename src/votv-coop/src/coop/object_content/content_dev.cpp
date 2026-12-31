// coop/object_content/content_dev.cpp -- see coop/object_content/content_dev.h.

#include "coop/object_content/content_dev.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/crc32.h"
#include "coop/net/net_clock.h"
#include "coop/object_content/content_detail.h"
#include "coop/object_content/kinds/whiteboard.h"

#include "ue_wrap/core/log.h"

#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <utility>

namespace coop::object_content::dev {
namespace {

ObserverFn g_observer = nullptr;

constexpr size_t kSignatureBytes = 8;
constexpr size_t kChunkOverhead = 12;   // length, type and CRC around the data

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void PutBe32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

// One chunk of `type` holding data[0..len), its CRC computed.
void PutChunk(std::vector<uint8_t>& out, const uint8_t* type, const uint8_t* data, size_t len) {
    PutBe32(out, static_cast<uint32_t>(len));
    const size_t at = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data, data + len);
    PutBe32(out, coop::net::Crc32(out.data() + at, 4 + len));
}

struct HeldCopy {
    detail::Copy copy;
    uint64_t     arrivedMs = 0;
};
std::vector<HeldCopy> g_heldCopies;

uint32_t CopyHoldMs() {
    static const uint32_t ms = static_cast<uint32_t>(coop::config::ResolveInt(coop::config_registry::rows::content_hold_copy_ms));
    return ms;
}

uint32_t RowHoldMs() {
    static const uint32_t ms =
        static_cast<uint32_t>(coop::config::ResolveInt(coop::config_registry::rows::content_hold_claim_rows_ms));
    return ms;
}

// The claims base's mirror gate: a row of a whiteboard key is held until its age reaches the hold.
bool MayMirrorRow(const wchar_t* key, uint32_t ageMs, bool first) {
    Key board = 0;
    if (std::wcsncmp(key, L"wb_", 3) != 0 || !whiteboard::drill::ParseClaimKey(key, board)) return true;
    if (first) {
        UE_LOGI("object_content: [dev] the claim row of '%ls' is HELD for %u ms", key, RowHoldMs());
        Note(Event(Seen::RowHeld, whiteboard::kKind, board));
        return false;
    }
    if (ageMs < RowHoldMs()) return false;
    UE_LOGI("object_content: [dev] the claim row of '%ls' is RELEASED after %u ms", key, ageMs);
    return true;
}

}  // namespace

void InstallHolds() {
    if (RowHoldMs() > 0) coop::device_occupancy::dev::SetMirrorGate(&MayMirrorRow);
}

bool HoldCopy(const detail::Copy& c) {
    if (CopyHoldMs() == 0) return false;
    g_heldCopies.push_back(HeldCopy{c, coop::net::NowMs()});
    UE_LOGI("object_content: [dev] the host's copy of board %016llx (revision %u) is HELD for %u ms",
            static_cast<unsigned long long>(c.board.key), c.rev, CopyHoldMs());
    Note(Event(Seen::CopyHeld, c.board.kind, c.board.key, -1, c.rev));
    return true;
}

void TickHeldCopies(uint64_t nowMs) {
    while (!g_heldCopies.empty() && nowMs - g_heldCopies.front().arrivedMs >= CopyHoldMs()) {
        const HeldCopy held = g_heldCopies.front();
        g_heldCopies.erase(g_heldCopies.begin());
        UE_LOGI("object_content: [dev] the host's copy of board %016llx (revision %u) is RELEASED after %u ms",
                static_cast<unsigned long long>(held.copy.board.key), held.copy.rev,
                static_cast<unsigned>(nowMs - held.arrivedMs));
        // As the sink's own Apply: a copy that cannot land yet waits for its object or its canvas.
        switch (detail::sink::ApplyCopy(held.copy)) {
        case detail::sink::Applied::WaitCanvas:   detail::join::Hold(held.copy, detail::join::Why::CanvasOpen); break;
        case detail::sink::Applied::WaitAnnounce: detail::join::Hold(held.copy, detail::join::Why::WaitAnnounce); break;
        case detail::sink::Applied::WaitNoObject: detail::join::Hold(held.copy, detail::join::Why::NoObject); break;
        case detail::sink::Applied::Done:
        case detail::sink::Applied::Refused:      break;
        }
    }
}

void ClearHeldCopies() { g_heldCopies.clear(); }

void SetObserver(ObserverFn fn) { g_observer = fn; }

void Note(const Event& e) {
    if (g_observer) g_observer(e);
}

namespace {
thread_local bool t_noReds = false;
}  // namespace

NoRedsScope::NoRedsScope() { t_noReds = true; }
NoRedsScope::~NoRedsScope() { t_noReds = false; }

const Reds& Red() {
    static const Reds none;
    if (t_noReds) return none;
    static const Reds reds = [] {
        Reds r;
        r.claimOff = coop::config::ResolveFlag(coop::config_registry::rows::content_claim_off);
        r.crossOff = coop::config::ResolveFlag(coop::config_registry::rows::content_cross_off);
        r.holderOff = coop::config::ResolveFlag(coop::config_registry::rows::content_holder_off);
        r.capOff = coop::config::ResolveFlag(coop::config_registry::rows::content_cap_off);
        r.onePerSlotOff = coop::config::ResolveFlag(coop::config_registry::rows::content_one_per_slot_off);
        r.reachOff = coop::config::ResolveFlag(coop::config_registry::rows::content_reach_off);
        r.revOff = coop::config::ResolveFlag(coop::config_registry::rows::content_rev_off);
        r.gateOpenOff = coop::config::ResolveFlag(coop::config_registry::rows::content_gate_open_off);
        r.relayRaw = coop::config::ResolveFlag(coop::config_registry::rows::content_relay_raw);
        r.joinOff = coop::config::ResolveFlag(coop::config_registry::rows::content_join_off);
        r.structureOff = coop::config::ResolveFlag(coop::config_registry::rows::content_structure_off);
        r.strikeOff = coop::config::ResolveFlag(coop::config_registry::rows::content_strike_off);
        r.budgetOff = coop::config::ResolveFlag(coop::config_registry::rows::content_budget_off);
        r.paperKindOff = coop::config::ResolveFlag(coop::config_registry::rows::content_paper_kind_off);
        const std::string paper = coop::config::ResolveEnum(coop::config_registry::rows::content_new_paper_red);
        r.newBirthOff = paper == "birth";
        r.newClaimEarly = paper == "early";
        r.newRecordSent = paper == "record";
        r.capSec = static_cast<uint32_t>(coop::config::ResolveInt(coop::config_registry::rows::wb_cap_sec));
        return r;
    }();
    return reds;
}

bool SendRaw(int slot, Kind kind, Key key, uint32_t metaRev, std::vector<uint8_t> bytes, std::function<void(bool, uint8_t)> onEnd) {
    namespace B = coop::net::bulk;
    auto picture = std::make_shared<const B::Bytes>(std::move(bytes));
    const B::Handle h = detail::send::SendTo(slot, detail::BoardKey{kind, key}, metaRev, std::move(picture),
                                             [onEnd](B::Handle, const B::SendStatus& st) {
                                                 if (onEnd) onEnd(st.state == B::SendState::Done, static_cast<uint8_t>(st.reason));
                                             });
    return h.Valid();
}

bool HostAnnounce(int slot, Kind kind, Key key, uint32_t rev) {
    const Adapter* const a = Find(kind);
    wchar_t claimKey[48];
    if (!detail::IsHost() || !a || !Announces(*a) || !a->claimKeyOf(key, claimKey, sizeof(claimKey) / sizeof(claimKey[0]))) return false;
    coop::device_occupancy::AnnounceRev(slot, claimKey, rev);
    return true;
}

uint32_t ForceBump(Kind kind, Key key) {
    const Adapter* const a = Find(kind);
    if (!detail::IsHost() || !a || !Announces(*a)) return 0;   // a kind with no claim key has no revision to announce
    const detail::BoardKey b{kind, key};
    const uint32_t rev = detail::state::Bump(b);
    detail::state::MarkChanged(b, -1);
    return rev;
}

std::vector<uint8_t> SplitIdat(const std::vector<uint8_t>& png) {
    if (png.size() < kSignatureBytes + kChunkOverhead) return png;
    std::vector<uint8_t> out(png.begin(), png.begin() + kSignatureBytes);
    size_t pos = kSignatureBytes;
    bool split = false;
    while (png.size() - pos >= kChunkOverhead) {
        const uint32_t len = Be32(png.data() + pos);
        if (len > png.size() - pos - kChunkOverhead) return png;
        const uint8_t* const type = png.data() + pos + 4;
        const uint8_t* const data = png.data() + pos + 8;
        if (!split && std::memcmp(type, "IDAT", 4) == 0 && len >= 2) {
            PutChunk(out, type, data, len / 2);
            PutChunk(out, type, data + len / 2, len - len / 2);
            split = true;
        } else {
            out.insert(out.end(), png.begin() + static_cast<std::ptrdiff_t>(pos),
                       png.begin() + static_cast<std::ptrdiff_t>(pos + kChunkOverhead + len));
        }
        pos += kChunkOverhead + len;
    }
    return split ? out : png;
}

}  // namespace coop::object_content::dev
