// coop/object_content/content_dev.cpp -- see coop/object_content/content_dev.h.

#include "coop/object_content/content_dev.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/crc32.h"
#include "coop/net/net_clock.h"
#include "coop/object_content/content_detail.h"

#include <cstring>
#include <memory>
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

}  // namespace

void SetObserver(ObserverFn fn) { g_observer = fn; }

void Note(const Event& e) {
    if (g_observer) g_observer(e);
}

const Reds& Red() {
    static const Reds reds = [] {
        Reds r;
        r.claimOff = coop::config::ResolveFlag(coop::config_registry::rows::content_claim_off);
        r.crossOff = coop::config::ResolveFlag(coop::config_registry::rows::content_cross_off);
        r.holderOff = coop::config::ResolveFlag(coop::config_registry::rows::content_holder_off);
        r.capOff = coop::config::ResolveFlag(coop::config_registry::rows::content_cap_off);
        r.onePerSlotOff = coop::config::ResolveFlag(coop::config_registry::rows::content_one_per_slot_off);
        r.revOff = coop::config::ResolveFlag(coop::config_registry::rows::content_rev_off);
        r.gateOpenOff = coop::config::ResolveFlag(coop::config_registry::rows::content_gate_open_off);
        r.relayRaw = coop::config::ResolveFlag(coop::config_registry::rows::content_relay_raw);
        r.joinOff = coop::config::ResolveFlag(coop::config_registry::rows::content_join_off);
        r.structureOff = coop::config::ResolveFlag(coop::config_registry::rows::content_structure_off);
        r.strikeOff = coop::config::ResolveFlag(coop::config_registry::rows::content_strike_off);
        r.capSec = static_cast<uint32_t>(coop::config::ResolveInt(coop::config_registry::rows::wb_cap_sec));
        return r;
    }();
    return reds;
}

bool SendRaw(int slot, Kind kind, Key key, uint32_t metaRev, std::vector<uint8_t> bytes, std::function<void(bool)> onEnd) {
    namespace B = coop::net::bulk;
    auto picture = std::make_shared<const B::Bytes>(std::move(bytes));
    const B::Handle h = detail::send::SendTo(slot, detail::BoardKey{kind, key}, metaRev, std::move(picture),
                                             [onEnd](B::Handle, const B::SendStatus& st) {
                                                 if (onEnd) onEnd(st.state == B::SendState::Done);
                                             });
    return h.Valid();
}

bool HostAnnounce(int slot, Kind kind, Key key, uint32_t rev) {
    const Adapter* const a = Find(kind);
    wchar_t claimKey[48];
    if (!detail::IsHost() || !a || !a->claimKeyOf(key, claimKey, sizeof(claimKey) / sizeof(claimKey[0]))) return false;
    coop::device_occupancy::AnnounceRev(slot, claimKey, rev);
    return true;
}

uint32_t ForceBump(Kind kind, Key key) {
    if (!detail::IsHost()) return 0;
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
