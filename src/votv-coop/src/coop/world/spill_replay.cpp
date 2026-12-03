// coop/world/spill_replay.cpp -- see coop/world/spill_replay.h.

#include "coop/world/spill_replay.h"
#include "coop/interactables/decal_end_tally.h"
#include "coop/world/spill_dev_flags.h"
#include "coop/world/spill_intent_judge.h"

#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"

#include "ue_wrap/core/log.h"

#include <iterator>
#include <vector>

namespace coop::spill_sync {
namespace {

using Payload = coop::net::SpillPayload;

std::vector<Sent> g_spills;
std::vector<Sent> g_leafSpills;   // the fallen leaves it sent, for a joiner; a leaf's end goes by the grime lane
std::vector<Sent> g_bloodSpills;  // the bleeding drops it sent, for a joiner: a bleeder never pushes a spill out of g_spills
std::vector<Sent> g_worldMarks;   // the world blood and poo splats it sent: a bleeder's drops never push them out

// The live rows of the records a joiner is sent, in the order sent (the blood and world records not at all on the red arm
// blood_replay_off); a row whose decal is gone is left out, and the next tick says its end (SayEndedRows; a leaf's goes by the grime lane).
template <class Fn>
void ForEachReplayRow(Fn&& fn) {
    for (const std::vector<Sent>* record : {&g_spills, &g_leafSpills, &g_bloodSpills, &g_worldMarks}) {
        if ((record == &g_bloodSpills || record == &g_worldMarks) && BloodReplayOff()) continue;
        for (const Sent& row : *record)
            if (row.decal.Get()) fn(record, row);
    }
}

}  // namespace

void Keep(void* decal, const Payload& p, Rec which) {
    std::vector<Sent>& record = which == Rec::Leaf ? g_leafSpills : which == Rec::Blood ? g_bloodSpills : which == Rec::World ? g_worldMarks : g_spills;
    const size_t cap = which == Rec::Leaf ? kMaxLeaves : which == Rec::Blood ? kMaxBlood : which == Rec::World ? kMaxWorldMarks : kMaxSpills;
    if (record.size() >= cap) record.erase(record.begin());
    Sent row;
    row.decal.Set(decal);
    row.p = p;
    record.push_back(row);
}

void ForgetEndedLeaves() {
    for (auto it = g_leafSpills.begin(); it != g_leafSpills.end();) it = it->decal.Get() ? std::next(it) : g_leafSpills.erase(it);
}

void SayEndedRows(coop::net::Session& s) {
    // With no client connected in any state nobody holds the mark, and the next joiner's save already lacks the ended
    // decal: its end is dropped unsaid, as a leaf's is. Said after that joiner's replay it would destroy a twin the replay
    // just made. A client mid-join counts as connected: while no client is world-ready the send refuses and the row waits;
    // with one world-ready the end goes to the ready clients only, and the mid-join one keeps the decal its save holds.
    bool anyone = false;
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers); ++slot) anyone = anyone || s.HasPeerConn(slot);
    for (std::vector<Sent>* record : {&g_spills, &g_bloodSpills, &g_worldMarks})
        for (auto it = record->begin(); it != record->end();) {
            if (it->decal.Get()) {
                ++it;
                continue;
            }
            if (anyone) {
                Payload gone = it->p;
                gone.process = kGone;
                gone.splash = 0;
                if (!s.SendReliable(coop::net::ReliableKind::SpillState, &gone, sizeof(gone))) break;
                if (coop::decal_end_tally::Armed())
                    coop::decal_end_tally::Note(coop::decal_end_tally::Lane::SpillSent, coop::net::StringFromWireKey(gone.cls),
                                                {gone.loc[0], gone.loc[1], gone.loc[2]});
                UE_LOGI("spill: a %ls was wiped away", coop::net::StringFromWireKey(gone.cls).c_str());
            }
            it = record->erase(it);
        }
}

bool SaysEndOf(void* decal) {
    for (const std::vector<Sent>* record : {&g_spills, &g_bloodSpills, &g_worldMarks})
        for (const Sent& row : *record)
            if (row.decal.Is(decal)) return true;
    return false;
}

void ReplayTo(coop::net::Session& s, int slot) {
    size_t sent = 0, leaves = 0, blood = 0;
    ForEachReplayRow([&](const std::vector<Sent>* record, const Sent& row) {
        Payload again = row.p;
        again.splash = 0;   // a replay: it landed long ago
        if (s.SendReliableToSlot(slot, coop::net::ReliableKind::SpillState, &again, sizeof(again)))
            (record == &g_leafSpills ? leaves : record == &g_spills ? sent : blood)++;
    });
    if (sent || leaves || blood)
        UE_LOGI("spill: %zu spills, %zu fallen leaves and %zu blood marks and poo splats again for slot %d", sent, leaves, blood, slot);
}

size_t ReplayableRows() {
    size_t n = 0;
    ForEachReplayRow([&](const std::vector<Sent>*, const Sent&) { ++n; });
    return n;
}

size_t RowsKept() { return g_spills.size() + g_leafSpills.size() + g_bloodSpills.size() + g_worldMarks.size(); }

void ClearRecords() {
    g_spills.clear();
    g_leafSpills.clear();
    g_bloodSpills.clear();
    g_worldMarks.clear();
}

}  // namespace coop::spill_sync
