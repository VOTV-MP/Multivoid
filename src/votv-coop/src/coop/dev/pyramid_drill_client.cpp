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
        if (r.replayed < 1) {
            Late("the replay never landed");
            return;
        }
        if (r.refused < 1) return Fail("no brain body was refused on the client");
        char why[160];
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
