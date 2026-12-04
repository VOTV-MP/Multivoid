// coop/world/spill_replay.cpp -- see coop/world/spill_replay.h.

#include "coop/world/spill_replay.h"
#include "coop/world/spill_dev_flags.h"
#include "coop/world/spill_intent_judge.h"

#include "coop/net/session.h"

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
// blood_replay_off); a row whose decal is gone is left out, and the next tick prunes it (PruneEndedRows).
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

void PruneEndedRows() {
    // A spill, blood mark or world mark whose decal ended leaves its record, so a joiner is sent no word for it: the end itself is
    // the grime lane's (every grime decal is an element, and its end goes to the slots that hold its bind).
    for (std::vector<Sent>* record : {&g_spills, &g_bloodSpills, &g_worldMarks})
        for (auto it = record->begin(); it != record->end();) it = it->decal.Get() ? std::next(it) : record->erase(it);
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
