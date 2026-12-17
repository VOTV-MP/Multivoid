// coop/dev/pyramid_drill_client.cpp -- the client's steps of the pyramid drill: its own POST watches on the four brain bodies
// (a POST fires only for a body that ran), the host's word that the wisp's gather ran, and the judge over the lane's counts;
// see coop/dev/pyramid_drill.h. The log, chat and verdict are pyramid_drill.cpp.

#include "pyramid_drill_detail.h"

#include "coop/creatures/piramid_sync.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"

#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdio>
#include <string>

namespace coop::dev::pyramid_drill::detail {

namespace sg = ue_wrap::script_gate;
namespace PS = coop::piramid_sync;

namespace {

enum class CS { Start, WaitHost, WaitReplay };
CS g_c = CS::Start;

constexpr int kTagBodyBase = 0x50594400;  // 'PYD' + the row
constexpr size_t kRowReached = 1;         // PS::BrainRow's checkIfReached, the one body the gather replay runs
bool g_watched[PS::kBrainRowCount] = {};
int  g_replayBodies = 0;                  // the replay's own checkIfReached bodies, the only one allowed to run

void CGo(CS s) {
    g_c = s;
    Go();
}

// A brain body ran on this client: its refusal did not hold. The replay's own reached-check, a reflected call of ours, is the
// one body that may.
void OnBodyRan(const sg::Call& c) {
    if (Ended() || Armed() == false) return;
    const size_t row = static_cast<size_t>(c.tag - kTagBodyBase);
    if (row >= PS::kBrainRowCount) return;
    if (row == kRowReached && c.fromOurCode) {
        ++g_replayBodies;
        return;
    }
    Fail("the mirror's brain ran %ls", PS::BrainRow(row).Name());
}

bool Watch() {
    for (size_t i = 0; i < PS::kBrainRowCount; ++i)
        if (!g_watched[i]) g_watched[i] = sg::WatchName(PS::BrainRow(i), kTagBodyBase + static_cast<int>(i), nullptr, &OnBodyRan);
    sg::ResolvePendingNames();
    for (size_t i = 0; i < PS::kBrainRowCount; ++i)
        if (!g_watched[i] || !sg::NameWatchLive(PS::BrainRow(i), kTagBodyBase + static_cast<int>(i))) return false;
    return PS::WatchesLive();  // and the lane's own refusals stand, or a body running first would be the drill's false FAIL
}

// The entry route's four facts (pyramid_gather_entry, the lane's logs `pyramid-entry: <fact> <value>`): the mirror gathering right
// after the graph call and on the next tick, isWalking down, the wisp mirror's gathered up, and the montage's begin notify. A wrong
// fact is a FAIL where it reads; the notify's absence is a FAIL only when the gathering fell with none (the montage ended), else
// the step's bound says INVALID. True once all four hold.
bool EntryFacts(const PS::EntryReads& e) {
    if (!e.applied) {
        Late("the entry route never applied the gather");
        return false;
    }
    if (!e.called) {
        Fail("the entry call into the pyramid's graph was not made");
        return false;
    }
    if (!e.gatheringNow) {
        Fail("the entry call left the mirror not gathering");
        return false;
    }
    if (!e.notWalking) {
        Fail("the mirror's isWalking stayed set after the entry");
        return false;
    }
    if (!e.wispGathered) {
        Fail("the wisp mirror's gathered is false after the entry");
        return false;
    }
    if (!e.nextRead) {
        Late("the entry route's next-tick read never came");
        return false;
    }
    if (!e.gatheringNext) {
        Fail("the mirror was not gathering on the next tick");
        return false;
    }
    if (e.endedWithoutBegin) {
        Fail("the montage ended with no begin notify");
        return false;
    }
    if (e.notifyBegin < 1) {
        Late("the montage's begin notify never came");
        return false;
    }
    return true;
}

void ClientStep() {
    if (g_c != CS::Start && Seen("h-fail")) {
        Invalid("the host failed first");
        return;
    }
    if (g_c != CS::Start && Seen("h-invalid")) {
        Invalid("the host said INVALID first");
        return;
    }
    switch (g_c) {
    case CS::Start:
        if (!ClientMayStart() || !Watch()) return;
        Fact("the four brain bodies are watched for a POST and the lane's watches stand; the client's world is ready");
        Say("c-ready");
        CGo(CS::WaitHost);
        return;
    case CS::WaitHost:
        if (!Seen("h-gathered")) {
            Late("the host never said its gather ran", kClientBoundMs);
            return;
        }
        CGo(CS::WaitReplay);
        return;
    case CS::WaitReplay: {
        const PS::DrillReads r = PS::ReadForDrill();
        if (r.arrived < 1) return Fail("the gather never reached the client");
        if (r.replayDropped > 0) return Fail("the replay was dropped at its deadline");
        if (r.entry.enabled && !EntryFacts(r.entry)) return;
        if (r.replayed < 1) {
            Late("the replay never landed");
            return;
        }
        if (r.refused < 1) return Fail("no brain body was refused on the client");
        char why[200];
        if (r.entry.enabled)
            std::snprintf(why, sizeof(why), "the entry route: gathering, not walking, the wisp gathered, begin notify seen; "
                          "%llu brain bodies refused", r.refused);
        else
            std::snprintf(why, sizeof(why), "the mirror is gathering after the relay; %llu brain bodies refused, %d replay body",
                          r.refused, g_replayBodies);
        Pass(why);
        Say("c-pass");
        return;
    }
    }
}

}  // namespace

void ClientTick(coop::net::Session&) { ClientStep(); }

void ResetClient() {
    g_c = CS::Start;
    g_replayBodies = 0;
}

}  // namespace coop::dev::pyramid_drill::detail
