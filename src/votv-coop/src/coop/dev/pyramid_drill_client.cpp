// coop/dev/pyramid_drill_client.cpp -- the client's steps of the pyramid drill: its own POST watches on the four brain bodies
// (a POST fires only for a body that ran) and on the montage's begin notify, the host's word that the wisp's gather ran, and
// the judge over the lane's counts and the commit's facts; see coop/dev/pyramid_drill.h. The log, chat and verdict are
// pyramid_drill.cpp.

#include "pyramid_drill_detail.h"

#include "coop/creatures/piramid_sync.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// The stub the montage's begin notify arrives at (the pyramid's graph entry 815 switches on the notify's name).
UE_FACT_FN(kRowNotifyBegin, "dev.pyramid_drill",L"piramid2_C", L"OnNotifyBegin_A01F082C4E4A49A74A14309C32B9B944", Declared);

namespace coop::dev::pyramid_drill::detail {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace PS = coop::piramid_sync;

namespace {

enum class CS { Start, WaitHost, WaitCommit };
CS g_c = CS::Start;

constexpr int kTagBodyBase = 0x50594400;    // 'PYD' + the row
constexpr int kTagNotifyBegin = 0x50594E42;  // 'PYNB'
bool g_watched[PS::kBrainRowCount] = {};
bool g_notifyWatched = false;
R::ParamOffset g_notifyName{L"NotifyName"};  // the notify stub's parameter

// The commit's later facts, read after the lane's own: the application seen once, the latch read on a later tick, the begin
// notifies counted.
bool g_sawApplied = false;
bool g_nextRead = false;
int  g_notifyBegin = 0;

void CGo(CS s) {
    g_c = s;
    Go();
}

// A brain body ran on this client: its refusal did not hold. None is let by, the gather's commit being past the reached-check.
void OnBodyRan(const sg::Call& c) {
    if (Ended() || Armed() == false) return;
    const size_t row = static_cast<size_t>(c.tag - kTagBodyBase);
    if (row >= PS::kBrainRowCount) return;
    Fail("the mirror's brain ran %ls", PS::BrainRow(row).Name());
}

// The montage's notify stub finished on the pyramid: the one named "begin" is counted (the stub also runs for the "gather" and
// "del" notifies).
void OnNotifyBeginPost(const sg::Call& c) {
    if (Ended() || !c.locals) return;
    const int32_t off = g_notifyName.Of(c.function);
    if (off < 0) return;
    R::FName name{};
    std::memcpy(&name, c.locals + off, sizeof(name));
    if (!R::NameEquals(name, L"begin")) return;
    if (++g_notifyBegin == 1) Fact("the montage's begin notify arrived");
}

bool Watch() {
    for (size_t i = 0; i < PS::kBrainRowCount; ++i)
        if (!g_watched[i]) g_watched[i] = sg::WatchName(PS::BrainRow(i), kTagBodyBase + static_cast<int>(i), nullptr, &OnBodyRan);
    if (!g_notifyWatched) g_notifyWatched = sg::WatchName(kRowNotifyBegin, kTagNotifyBegin, nullptr, &OnNotifyBeginPost);
    sg::ResolvePendingNames();
    for (size_t i = 0; i < PS::kBrainRowCount; ++i)
        if (!g_watched[i] || !sg::NameWatchLive(PS::BrainRow(i), kTagBodyBase + static_cast<int>(i))) return false;
    if (!g_notifyWatched || !sg::NameWatchLive(kRowNotifyBegin, kTagNotifyBegin)) return false;
    return PS::WatchesLive();  // and the lane's own refusals stand, or a body running first would be the drill's false FAIL
}

// The commit's four facts: the mirror gathering right after the graph call and on a later tick, isWalking down, the wisp
// mirror's gathered up, and the montage's begin notify. A wrong fact is a FAIL where it reads; the notify's absence is a FAIL
// only when the gathering fell with none (the montage ended), else the step's bound says INVALID. True once all four hold.
bool CommitFacts(const PS::DrillReads& r) {
    const PS::EntryReads& e = r.entry;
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
    if (!g_sawApplied) {
        g_sawApplied = true;
        Fact("the commit ran on the mirror: gathering, not walking, the wisp gathered");
        return false;  // the latch is read on a later tick
    }
    if (!g_nextRead) {
        g_nextRead = true;
        if (!PS::MirrorGathering(r.entryPyramidEid)) {
            Fail("the mirror was not gathering on the next tick");
            return false;
        }
        Fact("the mirror is still gathering on a later tick");
    }
    if (g_notifyBegin > 0) return true;
    if (!PS::MirrorGathering(r.entryPyramidEid)) {
        Fail("the montage ended with no begin notify");
        return false;
    }
    Late("the montage's begin notify never came");
    return false;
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
        if (!ClientMayStart()) {
            Go();  // the world's readiness is a marker, not a clock: the watches' bound counts from the world being ready
            return;
        }
        if (!Watch()) {
            Late("a brain or notify watch never went live");
            return;
        }
        Fact("the four brain bodies and the begin notify are watched for a POST and the lane's watches stand; the client's "
             "world is ready");
        Say("c-ready");
        CGo(CS::WaitHost);
        return;
    case CS::WaitHost: {
        // The host's word carries how many PyramidGathers it sent. The word is a chat line read inline while the gather is
        // handed to the game thread, so the word can be read before the receive has run: only a host that sent none is a FAIL.
        std::string sent;
        if (!Rest("h-gathered ", &sent)) {
            Late("the host never said its gather ran", kClientBoundMs);
            return;
        }
        if (std::atoi(sent.c_str()) < 1) return Fail("the gather never reached the client");
        CGo(CS::WaitCommit);
        return;
    }
    case CS::WaitCommit: {
        const PS::DrillReads r = PS::ReadForDrill();
        if (r.arrived < 1) {
            Late("the gather the host sent has not arrived");
            return;
        }
        if (!r.entry.applied) {
            // A received gather is applied, held or dropped inside its receive, so one that is neither is decided.
            if (r.pending) {
                Late("the gather still waits for a mirror's bind");
                return;
            }
            return Fail("the host's gather arrived and the mirror never gathered");
        }
        if (!CommitFacts(r)) return;
        if (r.refused < 1) return Fail("no brain body was refused on the client");
        char why[200];
        std::snprintf(why, sizeof(why), "the game's gather commit ran from the host's word: gathering, not walking, the wisp "
                      "gathered, begin notify seen; %llu brain bodies refused", r.refused);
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
    g_sawApplied = g_nextRead = false;
    g_notifyBegin = 0;
}

}  // namespace coop::dev::pyramid_drill::detail
