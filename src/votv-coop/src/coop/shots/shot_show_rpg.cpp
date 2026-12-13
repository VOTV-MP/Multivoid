#include "shot_show_rpg.h"

#include "coop/net/peer_lag.h"
#include "coop/shots/shot_ring.h"
#include "coop/shots/shot_rows.h"
#include "ue_wrap/core/log.h"

namespace coop::shots::show::rpg_cues {
namespace {

// The host cannot authorize more simultaneous shots for one shooter than fit in its judging ring.
Record g_records[players::kMaxPeers][ring::kCap];
bool g_fullSaid[players::kMaxPeers]{};

bool Available(const Record& record, uint64_t now) {
    const auto retention = FindRow(kRpgRow)->maxLifeMs + static_cast<uint64_t>(net::peer_lag::kRetransmitSlackMs);
    return record.cue.shotSeq == 0 || now - record.seenMs > retention;
}

}  // namespace

Record* Find(uint8_t shooter, uint16_t seq, uint64_t now) {
    for (Record& record : g_records[shooter])
        if (record.cue.shotSeq == seq && !Available(record, now)) return &record;
    return nullptr;
}

Record* Remember(const net::ShotCuePayload& cue, uint64_t now) {
    if (Record* record = Find(cue.slot, cue.shotSeq, now)) return record;
    Record* settled = nullptr;
    for (Record& record : g_records[cue.slot]) {
        if (Available(record, now)) return &(record = Record{cue, {}, now, false});
        if (record.spent && (!settled || record.seenMs < settled->seenMs)) settled = &record;
    }
    // A UDP pose without a record cannot create an actor. Reuse a terminal slot before refusing a new cue.
    if (settled) return &(*settled = Record{cue, {}, now, false});
    if (!g_fullSaid[cue.slot]) {
        g_fullSaid[cue.slot] = true;
        UE_LOGW("shots: RPG cue history full shooter=%u", unsigned(cue.slot));
    }
    return nullptr;
}

void Clear(int shooter) {
    for (Record& record : g_records[shooter]) record = {};
    g_fullSaid[shooter] = false;
}

void ClearAll() {
    for (int slot = 0; slot < players::kMaxPeers; ++slot) Clear(slot);
}

}  // namespace coop::shots::show::rpg_cues
