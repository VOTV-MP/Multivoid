// coop/photo/album_view.cpp -- see coop/photo/album_view.h.

#include "coop/photo/album_view.h"

#include "album_ledger.h"
#include "album_send.h"
#include "album_state.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"

#include <algorithm>
#include <vector>

namespace coop::album_view {
namespace {

namespace PA = ue_wrap::photo_album;

uint64_t HashOf(const std::vector<uint8_t>& bytes) {  // FNV-1a
    uint64_t h = 14695981039346656037ull;
    for (const uint8_t b : bytes) h = (h ^ b) * 1099511628211ull;
    return h;
}

// One value of the first quantisation table moved by one; false when the bytes hold no such table.
bool Forge(std::vector<uint8_t>& jpeg) {
    size_t pos = 2;
    while (pos + 6 <= jpeg.size() && jpeg[pos] == 0xFF) {
        if (jpeg[pos + 1] == 0xDB) {  // marker, length, the table's precision and number, then its values
            uint8_t& value = jpeg[pos + 5];
            value = static_cast<uint8_t>(value > 1 ? value - 1 : value + 1);
            return true;
        }
        pos += 2 + ((static_cast<size_t>(jpeg[pos + 2]) << 8) | jpeg[pos + 3]);
    }
    return false;
}

}  // namespace

View Read() {
    View v;
    v.ledgersEmpty = coop::album_send::Idle();
    v.tailSettled = coop::album_sync::state::TailSettled();
    v.arrivalsWaiting = coop::album_sync::state::WaitingCount();
    v.changesSeen = coop::album_sync::state::ChangesSeen();
    v.entries = std::max(PA::Count(), 0);
    for (int i = 0; i < static_cast<int>(coop::album_host::Refusal::kCount); ++i)
        v.refused[i] = coop::album_host::RefusedCount(static_cast<coop::album_host::Refusal>(i));
    return v;
}

bool HashesOf(int32_t number, Hashes& out) {
    out = Hashes{};
    if (number < 0 || number >= PA::Count()) return false;
    std::vector<uint8_t> bytes;
    if (PA::Bytes(number, bytes)) out.picture = HashOf(bytes);
    if (PA::PrintedBytes(number, bytes)) out.printed = HashOf(bytes);
    return true;
}

Prints PrintsOf(int32_t number) {
    Prints p;
    std::vector<void*> prints;
    PA::StandingPrints(number, prints);
    p.standing = static_cast<int>(prints.size());
    p.showing = static_cast<int>(std::count_if(prints.begin(), prints.end(), [](void* o) { return PA::ShowsPicture(o); }));
    return p;
}

bool HostHoldsCut(int slot) { return coop::album_host::HoldsCut(slot); }

void HoldStreams(bool held) {
    static const bool allowed = coop::config::ResolveFlag(::coop::config_registry::rows::album_hold_streams);
    if (!allowed) return;
    coop::album_send::SetHeld(held);
    UE_LOGI("photo_album: [dev] this peer's picture streams are %s", held ? "held" : "released");
}

bool SendForged() {
    static const bool allowed = coop::config::ResolveFlag(::coop::config_registry::rows::album_forge_header);
    const uint32_t slot = coop::players::Registry::Get().LocalPeerId();
    const int32_t count = PA::Count();
    if (!allowed || slot == 0 || slot >= coop::album_ledger::kNumberStep || count < 0) return false;
    std::vector<uint8_t> jpeg;
    bool own = false;
    for (uint32_t n = slot; !own && n < static_cast<uint32_t>(count); n += coop::album_ledger::kNumberStep)
        own = PA::Bytes(static_cast<int32_t>(n), jpeg);
    if (!own || !Forge(jpeg)) return false;
    const uint32_t number = coop::album_ledger::NextOwnNumber(static_cast<uint32_t>(count), slot);
    UE_LOGI("photo_album: [dev] sending picture %u with a changed quantisation table", number);
    return coop::album_send::SendLoose(0, number, std::move(jpeg));
}

}  // namespace coop::album_view
