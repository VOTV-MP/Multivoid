// coop/shots/shot_wire.cpp -- see coop/shots/shot_wire.h.

#include "coop/shots/shot_wire.h"

#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/shots/shot_counters.h"
#include "coop/shots/shot_effect.h"
#include "coop/shots/shot_judge.h"
#include "coop/shots/shot_show.h"

#include "ue_wrap/core/log.h"

namespace coop::shots {
namespace {

coop::net::RefusalTally g_refusals{"shots"};

struct Counters {
    uint64_t reports = 0;
    uint64_t hitMsgs = 0;
    uint64_t cues    = 0;
    uint64_t looks   = 0;  // effect looks received
    uint64_t spent   = 0;  // of the cues, those that say the blast happened
    uint64_t refused = 0;
};
Counters g_counters;

}  // namespace

void OnReport(int slot, const coop::net::ShotReportPayload& p) {
    ++g_counters.reports;
    judge::OnReport(slot, p);
}

void OnHit(int slot, const coop::net::ShotHitPayload& p) {
    ++g_counters.hitMsgs;
    judge::OnHit(slot, p);
}

void OnCue(const coop::net::ShotCuePayload& p) {
    ++g_counters.cues;
    if (p.flags & coop::net::kShotCueSpent) ++g_counters.spent;
    // The receiver's own tests: a cue of its own slot, one not newer than its slot's last.
    if (const char* why = show::OnCue(p)) NoteRefused(0, why);   // the host's connection is slot 0
}

void OnEffect(const coop::net::ShotEffectPayload& p) {
    ++g_counters.looks;
    // The receiver's own tests: a prop that is not here, one that does not take the look.
    if (const char* why = effect::OnLook(p)) NoteRefused(0, why);   // the host's connection is slot 0
}

void NoteRefused(uint8_t slot, const char* why) {
    ++g_counters.refused;
    detail::NoteRefusal(why);
    g_refusals.Note(slot, why, coop::net::RefusalTally::Clock::now());
}

void FlushRefusals() {
    // The clock is read only while a window is open: this runs every tick.
    if (!g_refusals.Open()) return;
    g_refusals.Flush(coop::net::RefusalTally::Clock::now());
}

void ResetWire() {
    if (g_counters.reports || g_counters.hitMsgs || g_counters.cues || g_counters.refused)
        UE_LOGI("shots: wire end reports=%llu hit_msgs=%llu cues=%llu spent=%llu refused=%llu",
                static_cast<unsigned long long>(g_counters.reports), static_cast<unsigned long long>(g_counters.hitMsgs),
                static_cast<unsigned long long>(g_counters.cues), static_cast<unsigned long long>(g_counters.spent),
                static_cast<unsigned long long>(g_counters.refused));
    g_counters = Counters{};
    g_refusals.Clear();
}

}  // namespace coop::shots
