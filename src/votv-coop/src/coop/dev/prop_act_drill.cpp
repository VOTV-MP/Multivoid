// coop/dev/prop_act_drill.cpp -- see coop/dev/prop_act_drill.h.

#include "coop/dev/prop_act_drill.h"

#include "coop/comms/chat_log.h"
#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/creatures/kerfur_entity.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_props.h"
#include "coop/dev/seams_drill.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_drive_stream.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/remote_prop.h"
#include "coop/session/rig_verdict.h"
#include "coop/save/join_window_baseline.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::prop_act_drill {
using namespace detail;

namespace {
// The phase this session runs, resolved by Install once the config is loaded and cleared by OnDisconnect. Empty before
// Install: every reader says "not armed" until then.
std::string g_phase;
// True once Install found a phase with steps: Tick's whole off path is this one load.
bool g_armed = false;
}  // namespace

namespace detail {

uint64_t NowMs() { return ::GetTickCount64(); }

const std::string& PhaseName() { return g_phase; }

// The lines the two peers say to each other in the lobby chat.
std::string ReadyHead(const Row& r) { return std::string(kTag) + " host " + r.name + " ready eid="; }
std::string DoneHead(const Row& r, int slot) { return std::string(kTag) + " c" + std::to_string(slot) + " " + r.name + " done "; }
std::string DragHead(const Row& r, bool fromHost) {
    return std::string(kTag) + (fromHost ? " host " : " c" + std::to_string(kClientSlot) + " ") + r.name + " dragged: ";
}

void Say(const std::string& line) { coop::chat_sync::QueueSend(line); }

void RigSay(End e, const std::string& why) {
    using O = coop::rig_verdict::Outcome;
    const std::string tag = "act-" + PhaseName();
    coop::rig_verdict::Say(tag.c_str(), e == End::Pass ? O::Pass : e == End::Fail ? O::Fail : O::Invalid, "%s", why.c_str());
}

std::string EndedHead() { return std::string(kTag) + " host " + PhaseName() + " ended"; }

void HostEnds(End e, const std::string& why) {
    RigSay(e, why);
    if (e != End::Pass) Say(EndedHead());
}

void HostVerdict(End e, const std::string& who, const std::string& prefix, const std::string& why) {
    UE_LOGW("%s host %s %s -- %s%s", kTag, who.c_str(), e == End::Fail ? "FAIL" : "INVALID", prefix.c_str(), why.c_str());
    HostEnds(e, prefix + why);
}

bool HostEnded() { return HostSaidLive(EndedHead(), nullptr); }

}  // namespace detail

namespace {

namespace E   = ue_wrap::engine;
namespace EL  = coop::element;
namespace PAH = coop::prop_act_host;
namespace KE  = coop::kerfur_entity;
namespace PRP = coop::remote_prop;
namespace DP  = coop::dev::drill_props;
using ue_wrap::FVector;

constexpr const wchar_t* kKerfurNpc = L"kerfurOmega_C";

// Once a session: the session start calls Install many times, and EdgeInstall sets the client's announce hold.
bool g_installed = false;

// The host's spawn: the puppet's facing, then the rest of a fan round it, the first direction and distance whose
// column has a floor (found by a trace) AND a route from the puppet (the NavMesh), so the client's walk can arrive.
constexpr float kAheadCm[] = {200.f, 150.f, 250.f};
constexpr float kFanDeg[] = {0.f, 45.f, -45.f, 90.f, -90.f, 135.f, -135.f, 180.f};
constexpr int kFanCount = static_cast<int>(sizeof(kFanDeg) / sizeof(kFanDeg[0]));
int g_fanDir = -1;                       // the fan index a step's first target took; its pair's second reads it
constexpr float kDropCm = 40.f;          // above the floor, so the prop settles
constexpr float kFloorDownCm = 400.f;    // how far under the puppet's middle the floor is looked for
constexpr float kMinColumnCm = 20.f;     // a column whose floor is nearer than this to its start began inside geometry
constexpr float kNpcLiftCm = 60.f;       // a kerfur NPC is placed above the floor so its capsule clears it

const Phase* ActivePhase() {
    return g_phase == "honest" ? &Honest() : g_phase == "snack" ? &Snack() : g_phase == "seams" ? &Seams()
         : g_phase == "convert" ? &Convert() : nullptr;
}

// The race, depart and edge phases have no row table for the core: each runs its peers by itself.
bool RaceArmed() { return g_phase == "race"; }
bool DepartArmed() { return g_phase == "depart"; }
bool EdgeArmed() { return g_phase == "edge"; }
// The seams drill's rejoined client (the rig's second life) runs its one line by itself.
bool SeamsRejoined() { return g_phase == "seams" && coop::dev::seams_drill::SecondLife(); }

// ---- host (judge) ------------------------------------------------------------------------------------------------

enum class HStep : uint8_t { Arm, Spawn, Announce, Prep, AwaitGrab, AwaitDrive, AwaitDone, Judge, Finale, Done };
HStep g_hstep = HStep::Arm;
uint64_t g_hStepMs = 0, g_hNextMs = 0;
uint64_t g_prepMs = 0;   // the row's hostPrep: when its first call ran, 0 before it
size_t g_hrow = 0;
ue_wrap::CachedObjRef g_target, g_target2;
EL::ElementId g_eid = EL::kInvalidId, g_eid2 = EL::kInvalidId;
EL::ElementId g_kerfurId = EL::kInvalidId;   // HostKerfur: the NPC's record, which the prop keeps through the turn-off
bool g_turnedOff = false;
Baseline g_base;

void HEnter(HStep s) {
    g_hstep = s;
    g_hStepMs = NowMs();
}

bool HExpired(uint64_t bound) { return NowMs() - g_hStepMs > bound; }

void HostFail(const Row* row, const std::string& why) {
    HostVerdict(End::Fail, PhaseName(), row ? std::string(row->name) + ": " : std::string(), why);
    g_hstep = HStep::Done;
    SnackRestoreTilt();   // a beer tilted for the spill arm is put back as it was
}

// A bound ran out with no event to decide on: the run measured nothing, so it is INVALID, never a verdict on the lane. The
// phase stops as it does on a FAIL.
void HostInvalid(const Row* row, const std::string& why) {
    HostVerdict(End::Invalid, PhaseName(), row ? std::string(row->name) + ": " : std::string(), why);
    g_hstep = HStep::Done;
    SnackRestoreTilt();
}

// What the client said when its step ended other than ok: its FAIL stays a FAIL, its INVALID stays INVALID.
// What the host says of a client's failed step: the reason itself is in the client's own log, beside its rig verdict.
std::string ReportOf(WordStatus st) {
    return std::string(st == WordStatus::Invalid ? "invalid " : "fail ") + "(its reason is in the client's log)";
}

void HostReported(const Row* row, const std::string& said) {
    if (said.compare(0, 8, "invalid ") == 0) HostInvalid(row, "the client reported: " + said.substr(8));
    else HostFail(row, "the client reported: " + said);
}

// The counters of the client's slot as the step begins, and the watch on its raw PropDestroy messages naming
// the step's props.
Baseline TakeBaseline(const Row& row, EL::ElementId eid, EL::ElementId eid2) {
    PRP::dev::WatchWireDestroys(kClientSlot, eid, eid2);
    Baseline b;
    b.destroys = PAH::CommitsOf(kClientSlot, PAH::internal::CommitStep::Destroy);
    b.unpacksRolled = PAH::UnpacksRolled();
    b.aborts = PAH::CommitsOf(kClientSlot, PAH::internal::CommitStep::Abort);
    b.eid2 = eid2;
    b.answered = PAH::AnsweredTotal(kClientSlot);
    b.wrongFamily = PAH::AnsweredFor(kClientSlot, coop::net::PropActReason::WrongFamily);
    b.fit = PAH::TallyOf(row.fitTally);
    b.kerfurBound = eid != EL::kInvalidId && KE::GetKerfurIdForEid(eid) != EL::kInvalidId;
    b.snackApplied = PAH::CommitsOf(kClientSlot, PAH::internal::CommitStep::SnackApplied);
    b.snackEnded = PAH::CommitsOf(kClientSlot, PAH::internal::CommitStep::SnackEnded);
    b.conversions = PAH::ConversionsRun();
    b.explosionsCaptured = coop::explosion_sync::GetCounters().captured;
    b.snowmen = LiveSnowmen();
    return b;
}

unsigned Wire(EL::ElementId eid) { return eid == EL::kInvalidId ? 0u : static_cast<unsigned>(eid); }

// The step's targets have rows: g_eid and g_eid2 set. False while one has not, or after a FAIL.
bool TargetAnnounced(const Row& row, ue_wrap::CachedObjRef& ref, EL::ElementId* eid) {
    void* const actor = ref.Get();
    if (!actor) {
        HostFail(&row, "the spawned prop was gone before it was announced");
        return false;
    }
    *eid = EL::Registry::Get().EidForActor(actor);
    if (*eid != EL::kInvalidId) return true;
    if (HExpired(kAnnounceBoundMs)) HostInvalid(&row, "the spawned prop was never announced");
    return false;
}

// HostKerfur: the NPC is announced and holds a kerfur record, it is turned off, and its prop is found (g_target is the
// NPC until then and the prop after). False while waiting, or after a FAIL.
bool KerfurPropReady(const Row& row) {
    if (!g_turnedOff) {
        void* const npc = g_target.Get();
        if (!npc) {
            HostFail(&row, "the kerfur NPC was gone before it was turned off");
            return false;
        }
        const EL::ElementId npcEid = EL::Registry::Get().EidForActor(npc);
        g_kerfurId = npcEid != EL::kInvalidId ? KE::GetKerfurIdForEid(npcEid) : EL::kInvalidId;
        if (g_kerfurId == EL::kInvalidId) {
            if (HExpired(kAnnounceBoundMs)) HostInvalid(&row, "the kerfur NPC never got a kerfur record");
            return false;
        }
        if (!DP::TurnOffKerfur(npc)) {
            HostFail(&row, "dropKerfurProp could not be called on the kerfur NPC");
            return false;
        }
        g_turnedOff = true;
        UE_LOGI("%s host %s: kerfur record %u turned off", kTag, row.name, static_cast<unsigned>(g_kerfurId));
        return false;
    }
    void* const prop = FindKerfurProp(g_kerfurId);
    if (!prop) {
        if (HExpired(kAnnounceBoundMs)) HostInvalid(&row, "the turned-off kerfur's prop was never found");
        return false;
    }
    g_target.Set(prop);
    return true;
}

// The targets are announced: take the counters, say the step is ready (a client-made target has no eid, said 0).
void SayReady(const Row& row) {
    g_base = TakeBaseline(row, g_eid, g_eid2);
    std::string line = ReadyHead(row) + std::to_string(Wire(g_eid));
    if (g_eid2 != EL::kInvalidId) line += " eid2=" + std::to_string(Wire(g_eid2));
    if (row.snack) line += SnackReadyTail(g_target.Get());
    if (SaysContents(row.ends)) UnpackHostReady();
    Say(line);
    UE_LOGI("%s host %s said ready: eid %u", kTag, row.name, Wire(g_eid));
    HEnter(row.grab ? HStep::AwaitGrab : HStep::AwaitDone);
}

struct Fit {
    bool fits;
    PAH::Tally first;
};

Fit CensusOf(void* actor, coop::net::PropActFamily family) {
    Fit f{};
    f.fits = PAH::dev::CensusFits(actor, static_cast<uint8_t>(family), &f.first);
    return f;
}

const char* FirstWord(const Fit& f) { return f.fits ? "none" : PAH::TallyName(f.first); }

// What the host's judge says of the row's target for each verb, logged, and checked against what the row expects: a
// row that asks and expects a grant must fit its verb, a refusal row must refuse it by its own term. Empty when the
// row holds, else the census line. Native rows (they never ask) are logged and not checked.
std::string CensusCheck(const Row& row, void* actor) {
    using coop::net::PropActFamily;
    const Fit pocket = CensusOf(actor, PropActFamily::Pocket), hold = CensusOf(actor, PropActFamily::Hold);
    const bool useRow = row.verb == Verb::Use || row.verb == Verb::Soap;
    const Fit use = useRow ? CensusOf(actor, PropActFamily::Use) : Fit{};
    char buf[320];
    int n = std::snprintf(buf, sizeof buf, "census %s pocket=%d pocket_first=%s hold=%d hold_first=%s", row.name,
                          pocket.fits ? 1 : 0, FirstWord(pocket), hold.fits ? 1 : 0, FirstWord(hold));
    if (useRow && n > 0 && static_cast<size_t>(n) < sizeof buf)
        std::snprintf(buf + n, sizeof buf - n, " use=%d use_first=%s", use.fits ? 1 : 0, FirstWord(use));
    std::string line = buf;
    if (row.target == Target::HostKerfur) {
        float volume = 0.f, bound = 0.f;
        if (ue_wrap::prop_gather::ReadVolumeAndBound(actor, volume, bound)) {
            char v[64];
            std::snprintf(v, sizeof v, " volume=%.0f bound=%.0f", volume, bound);
            line += v;
        } else {
            line += " volume=unread";
        }
    }
    line += E::IsActorRootSimulatingPhysics(actor) ? " simulating=1" : " simulating=0";
    UE_LOGI("%s %s", kTag, line.c_str());
    if (!row.asks) return {};
    const Fit& mine = row.verb == Verb::Pocket ? pocket : row.verb == Verb::Hold ? hold : use;
    if (row.ends == Ends::Refused) return mine.fits || mine.first != row.fitTally ? line : std::string();
    return mine.fits ? std::string() : line;
}

void ResetStep() {
    g_target.Reset();
    g_target2.Reset();
    g_eid = g_eid2 = g_kerfurId = EL::kInvalidId;
    g_turnedOff = false;
    g_prepMs = 0;
    SnackStepReset();
}

// The host's session, kept from its ticks: a phase that waits for a rejoin keeps its state through the last client's
// departure (the session-wide reset runs then while the session lives on); only a stopped session ends it.
const coop::net::Session* g_hostSession = nullptr;

void HostTick(coop::net::Session* s, const Phase& ph) {
    g_hostSession = s;
    if (g_hstep == HStep::Done) return;
    const uint64_t now = NowMs();
    if (now < g_hNextMs) return;
    g_hNextMs = now + kPollEveryMs;
    // A phase's finale may have the client leave and a new one be admitted (the seams and convert phases rejoin it).
    if (g_hstep != HStep::Arm && g_hstep != HStep::Finale && !s->HasPeerConn(kClientSlot)) {
        HostFail(nullptr, "the client left before the verdict");
        return;
    }
    const Row& row = ph.rows[g_hrow < ph.count ? g_hrow : 0];
    switch (g_hstep) {
    case HStep::Arm:
        // The client's join and its late window are over, so what is spawned reaches it as a live spawn.
        if (!s->IsSlotWorldReady(kClientSlot) || !coop::prop_snapshot::IsBracketClosed(kClientSlot) ||
            coop::join_window_baseline::IsLateWindowOpen(kClientSlot) || !coop::players::Registry::Get().Local() ||
            !ClientPuppetReady())
            return;
        UE_LOGI("%s host %s armed on slot %d", kTag, ph.name, kClientSlot);
        HEnter(HStep::Spawn);
        return;
    case HStep::Spawn: {
        // A row's target is placed by slot 1's puppet, so the next row waits for the line that says the client stands (a
        // ragdolled puppet lies at floor level): an event, with a bound that only says INVALID. The first row has none.
        if (g_hrow > 0 && !WordSaid(Word::Upright, g_hrow - 1, nullptr)) {
            if (HExpired(kDoneBoundMs)) HostInvalid(&row, "the client never said its player stood after the step before");
            return;
        }
        if (row.target == Target::Client) {
            // The client makes this step's target; the counters are taken now and the client acts on the line.
            SayReady(row);
            return;
        }
        if (row.target == Target::Dropped) {
            // The copy a client's drop put into the world is this step's target: the host spawns nothing.
            void* const born = SeamsDroppedActor();
            if (!born) {
                HostFail(&row, "no copy born by the client's drop stood on the host");
                return;
            }
            g_target.Set(born);
            HEnter(HStep::Announce);
            return;
        }
        void* actor = nullptr;
        if (const char* why = SpawnTarget(row, 0.f, &actor)) {
            if (const char* bad = InvalidText(why)) HostInvalid(&row, bad); else HostFail(&row, why);
            return;
        }
        g_target.Set(actor);
        if (row.target == Target::HostTwo) {
            void* second = nullptr;
            if (const char* why = SpawnTarget(row, kPairGapCm, &second)) {
                if (const char* bad = InvalidText(why)) HostInvalid(&row, bad); else HostFail(&row, why);
                return;
            }
            g_target2.Set(second);
        }
        HEnter(HStep::Announce);
        return;
    }
    case HStep::Announce:
        if (row.target == Target::HostKerfur && !KerfurPropReady(row)) return;
        if (!TargetAnnounced(row, g_target, &g_eid)) return;
        if (row.target == Target::HostTwo && !TargetAnnounced(row, g_target2, &g_eid2)) return;
        HEnter(HStep::Prep);
        return;
    case HStep::Prep: {
        void* const actor = g_target.Get();
        if (!actor) {
            HostFail(&row, "the target was gone before the host's prep");
            return;
        }
        if (row.hostPrep) {
            const uint64_t since = g_prepMs ? now - g_prepMs : 0;
            if (!g_prepMs) g_prepMs = now;
            bool done = false;
            if (const char* why = row.hostPrep(actor, since, &done)) {
                if (const char* bad = InvalidText(why)) HostInvalid(&row, bad);   // a bound, not a verdict
                else HostFail(&row, why);
                return;
            }
            if (!done) return;
        }
        const std::string bad = CensusCheck(row, actor);
        if (!bad.empty()) {
            HostFail(&row, "the host's judge contradicts the row: " + bad);
            return;
        }
        SayReady(row);
        return;
    }
    case HStep::AwaitGrab:
        if (!WordSaid(Word::Grabbed, g_hrow, nullptr)) {
            WordStatus said = WordStatus::Ok;
            if (WordSaid(Word::Done, g_hrow, &said)) {
                HostReported(&row, ReportOf(said));
                return;
            }
            if (HExpired(kDoneBoundMs)) HostInvalid(&row, "the client never grabbed the prop");
            return;
        }
        HEnter(HStep::AwaitDrive);
        return;
    case HStep::AwaitDrive: {
        void* const actor = g_target.Get();
        if (!actor) {
            HostFail(&row, "the dragged prop was gone on the host");
            return;
        }
        if (!PRP::IsActorDrivenByOtherThan(actor, -1)) {
            if (HExpired(kDragBoundMs)) HostInvalid(&row, "the host never saw the drag");
            return;
        }
        UE_LOGI("%s host %s: the dragged prop is driven by another peer (host copy simulating=%d)", kTag, row.name,
                E::IsActorRootSimulatingPhysics(actor) ? 1 : 0);
        Say(DragHead(row, true) + "driven");
        HEnter(HStep::AwaitDone);
        return;
    }
    case HStep::AwaitDone: {
        // The host's own events first: a snack's `settled` and an unpack's contents line, which the client decides on, and
        // the unpack's commit processed with no unpack, which ends the phase here.
        if (row.snack) SnackHostMarker(row, g_eid, g_base);
        if (SaysContents(row.ends)) {
            if (const char* why = UnpackHostWatch(row, g_eid, g_base)) {
                HostFail(&row, why);
                return;
            }
        }
        if (row.ends == Ends::Exploded) {
            if (const char* why = ExplodedHostWatch(row, g_eid, g_base)) {
                HostFail(&row, why);
                return;
            }
        }
        if (row.ends == Ends::Minted) {
            if (const char* why = MintedHostWatch(row, g_eid, g_base)) {
                HostFail(&row, why);
                return;
            }
        }
        WordStatus said = WordStatus::Ok;
        if (!WordSaid(Word::Done, g_hrow, &said)) {
            if (HExpired(kDoneBoundMs)) HostInvalid(&row, "the client never said it was done");
            return;
        }
        if (said != WordStatus::Ok) {
            HostReported(&row, ReportOf(said));
            return;
        }
        HEnter(HStep::Judge);
        return;
    }
    case HStep::Judge: {
        std::string why;
        switch (ph.judge(row, g_eid, g_base, &why)) {
        case Judged::Wait:
            if (HExpired(kJudgeBoundMs)) HostInvalid(&row, "still waiting: " + why);
            return;
        case Judged::Fail:
            HostFail(&row, why);
            return;
        case Judged::Pass:
            UE_LOGI("%s host %s step %s PASS -- %s", kTag, ph.name, row.name, why.c_str());
            // A refused row leaves its target standing on the host, where it can stand in the next row's trace (a bin on the bearing of the
            // next row's prop took the client's aim): the host destroys what it spawned.
            if (row.ends == Ends::Refused && row.target == Target::Host) {
                if (void* const left = g_target.Get()) E::DestroyActor(left);
            }
            ResetStep();
            if (++g_hrow < ph.count) {
                HEnter(HStep::Spawn);
                return;
            }
            if (ph.finale) {
                HEnter(HStep::Finale);   // the phase says its own end
                return;
            }
            HostEnds(End::Pass, "all steps held");
            UE_LOGI("%s host %s PASS -- all %u steps held", kTag, ph.name, static_cast<unsigned>(ph.count));
            g_hstep = HStep::Done;
            return;
        }
        return;
    }
    case HStep::Finale:
        if (ph.finale(s, true)) g_hstep = HStep::Done;
        return;
    case HStep::Done:
        return;
    }
}

}  // namespace

namespace detail {

// The text after `head` in the first row of the lobby record that `slot` said.
bool ClientSaid(int slot, const std::string& head, std::string* rest) {
    bool found = false;
    coop::chat_log::ForEach([&](const coop::chat_log::Row& r) {
        if (found || r.slot != slot || r.text.compare(0, head.size(), head) != 0) return;
        found = true;
        if (rest) *rest = r.text.substr(head.size());
    });
    return found;
}

namespace {
coop::net::Session* g_wordSession = nullptr;   // the session the words ride
std::vector<uint32_t> g_words;                 // HOST: the client's words, in the order they came
uint32_t g_wordBase = 0, g_wordsRead = 0;      // the marker count when the session began, and how many of its words are in g_words

uint32_t WordToken(Word w, size_t row, WordStatus st) {
    return (static_cast<uint32_t>(w) << 24) | (static_cast<uint32_t>(row & 0xFFFFu) << 8) | static_cast<uint32_t>(st);
}

// The marker keeps its last eight tokens only, so the host reads each tick and keeps what it read.
void PollWords() {
    const uint32_t n = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kPropActDrill) - g_wordBase;
    for (; g_wordsRead < n; ++g_wordsRead)
        g_words.push_back(coop::dev::drill_marker::TokenAt(coop::dev::drill_marker::Tag::kPropActDrill, g_wordBase + g_wordsRead));
}
}  // namespace

bool SayWord(Word word, const Row& row, WordStatus status) {
    const Phase* const ph = ActivePhase();
    if (!g_wordSession || !ph) return false;
    return coop::dev::drill_marker::Send(*g_wordSession, coop::dev::drill_marker::Tag::kPropActDrill,
                                         WordToken(word, static_cast<size_t>(&row - ph->rows), status));
}

bool WordSaid(Word word, size_t rowIndex, WordStatus* status) {
    PollWords();
    for (const uint32_t t : g_words) {
        if ((t >> 24) != static_cast<uint32_t>(word) || ((t >> 8) & 0xFFFFu) != rowIndex) continue;
        if (status) *status = static_cast<WordStatus>(t & 0xFFu);
        return true;
    }
    return false;
}

// True once slot 1's puppet is live and has a pose, the place and facing SpawnTarget reads. The HOST arm gates wait on it.
bool ClientPuppetReady() {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(kClientSlot);
    return rp.valid() && rp.HasPose();
}

bool MirrorGatherable(void* mirror, Verb verb) {
    return mirror && !coop::prop_drive_stream::IsParked(mirror) &&
           (verb != Verb::Pocket || ue_wrap::prop_gather::IsGatherable(mirror));
}

std::string MirrorState(void* mirror) {
    if (!mirror) return " (no mirror)";
    char buf[96];
    std::snprintf(buf, sizeof buf, " (child=%d frozen=%d simulating=%d parked=%d)", E::IsChildActor(mirror) ? 1 : 0,
                  ue_wrap::prop::IsFrozen(mirror) ? 1 : 0, E::IsActorRootSimulatingPhysics(mirror) ? 1 : 0,
                  coop::prop_drive_stream::IsParked(mirror) ? 1 : 0);
    return buf;
}

// Spawns the row's class on the first floor found round slot 1's puppet, its facing first, then the rest of the fan;
// the column must have a floor AND a NavMesh route from the puppet that ends within kReachCm of it (a floor the route
// does not touch is skipped). `extraCm` further along that direction when it is a pair's second, so the client's walk
// to the mirror is short. A kerfur row spawns the NPC. Null on success, else why not.
const char* SpawnTarget(const Row& row, float extraCm, void** out) {
    void* const player = coop::players::Registry::Get().Local();   // the floor trace's world context
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(kClientSlot);
    void* const puppet = rp.valid() ? rp.GetActor() : nullptr;
    FVector at{};
    if (!player) return "the host's player was not there";
    if (!puppet || !E::TryGetActorLocation(puppet, at)) return "slot 1's puppet place could not be read";
    FVector fwd = E::GetActorForwardVector(puppet);
    const float len = std::sqrt(fwd.X * fwd.X + fwd.Y * fwd.Y);
    if (len < 0.1f) return "slot 1's puppet facing could not be read";
    const bool npc = row.target == Target::HostKerfur;
    void* const cls = npc ? nullptr : ue_wrap::asset_load::LoadObjectByPath(row.path);
    if (!npc && !cls) return "the target's class did not load";
    // A step's first target (extraCm 0) searches the whole fan and keeps its direction; the pair's second reads it.
    const bool second = extraCm > 0.f && g_fanDir >= 0;
    // A row that must stand clear of the client's body (the mirror-spill arm) names its one distance, never a nearer one.
    const float oneAhead[] = {row.snack ? row.snack->aheadCm : 0.f};
    const bool fixedAhead = oneAhead[0] > 0.f;
    const float* const aheads = fixedAhead ? oneAhead : kAheadCm;
    const int aheadCount = fixedAhead ? 1 : static_cast<int>(sizeof(kAheadCm) / sizeof(kAheadCm[0]));
    for (int i = second ? g_fanDir : 0; i < (second ? g_fanDir + 1 : kFanCount); ++i) {
        const float rad = kFanDeg[i] * (3.14159265f / 180.f);
        const float dx = (fwd.X * std::cos(rad) - fwd.Y * std::sin(rad)) / len;
        const float dy = (fwd.X * std::sin(rad) + fwd.Y * std::cos(rad)) / len;
        for (int a = 0; a < aheadCount; ++a) {
            const float ahead = aheads[a] + extraCm;
            const float x = at.X + dx * ahead, y = at.Y + dy * ahead;
            float floorZ = 0.f;
            void* p = nullptr;
            if (!DP::FloorAt(player, x, y, at.Z, kFloorDownCm, kMinColumnCm, &floorZ)) continue;
            if (!coop::director::RouteInLegs(player, at, FVector{x, y, floorZ}, kReachCm)) {
                UE_LOGI("%s host %s: no route from slot 1's puppet reaches the column %.0f uu away at %.0f deg",
                        kTag, row.name, ahead, kFanDeg[i]);
                continue;
            }
            const DP::Drop d = DP::DropOnFloor(player, cls, kKerfurNpc, x, y, at.Z, kFloorDownCm, kMinColumnCm,
                                               npc ? kDropCm + kNpcLiftCm : kDropCm, &p, &floorZ);
            if (d == DP::Drop::NoFloor) continue;
            if (d == DP::Drop::SpawnFailed) return "the target did not spawn";
            UE_LOGI("%s host %s spawned %ls at (%.0f, %.0f, %.0f), %.0f uu away at %.0f deg from slot 1's puppet's "
                    "facing", kTag, row.name, npc ? kKerfurNpc : row.leaf, x, y, floorZ + kDropCm, ahead, kFanDeg[i]);
            if (!second) g_fanDir = i;
            *out = p;
            return nullptr;
        }
    }
    if (!second) g_fanDir = -1;
    // Why the columns missed, read again at the facing's first column and under the puppet itself.
    static const char* const kMiss[] = {"floor", "trace did not run", "no hit", "starts inside geometry"};
    DP::FloorMiss facing = DP::FloorMiss::None, own = DP::FloorMiss::None;
    float z = 0.f;
    DP::FloorAt(player, at.X + fwd.X / len * aheads[0], at.Y + fwd.Y / len * aheads[0], at.Z,
                kFloorDownCm,
                kMinColumnCm, &z, &facing);
    DP::FloorAt(player, at.X, at.Y, at.Z, kFloorDownCm, kMinColumnCm, &z, &own);
    static char why[220];
    std::snprintf(why, sizeof why, "INVALID: no floor a route reaches was found round slot 1's puppet (puppet at %.0f %.0f "
                  "%.0f; facing column: %s; own column: %s)", at.X, at.Y, at.Z, kMiss[static_cast<int>(facing)],
                  kMiss[static_cast<int>(own)]);
    return why;
}

}  // namespace detail

void Install(coop::net::Session* s) {
    if (!s || g_installed) return;
    // The session start calls this every pump tick, so the answer is latched whatever it is, off included (a resolve
    // reads the environment and scans the ini): the config is read once per session, OnDisconnect clears the latch.
    g_installed = true;
    coop::dev::drill_marker::Enable();
    g_wordBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kPropActDrill);
    g_wordsRead = 0;
    g_words.clear();
    // The seams drill's own switch names its phase; the act drill's row names every other. Read here, after the config
    // is loaded, and nowhere earlier.
    const bool seamsSwitch = coop::config::ResolveFlag(::coop::config_registry::rows::seams_drill);
    const std::string actRow = coop::config::ResolveEnum(::coop::config_registry::rows::prop_act_drill);
    g_phase = seamsSwitch ? std::string("seams") : actRow;
    if (g_phase == "off") return;
    if (g_phase == "seams") {
        if (const char* missing = SeamsMissingRow()) {
            UE_LOGW("%s phase seams borrows the row '%s' and its table has none -- nothing will run", kTag, missing);
            RigSay(End::Invalid, std::string("the seams phase borrows the row '") + missing + "' and its table has none");
            return;
        }
    }
    if (g_phase == "convert" && !ConvertRowsInvalid().empty()) {
        UE_LOGW("%s %s -- nothing will run", kTag, ConvertRowsInvalid().c_str());
        RigSay(End::Invalid, ConvertRowsInvalid());
        return;
    }
    if (!ActivePhase() && !RaceArmed() && !DepartArmed() && !EdgeArmed()) {
        UE_LOGW("%s phase '%s' has no steps in this build -- nothing will run", kTag, g_phase.c_str());
        RigSay(End::Invalid, "phase '" + g_phase + "' has no steps in this build (resolved from seams_drill=" +
                                 (seamsSwitch ? "1" : "0") + ", prop_act_drill='" + actRow + "')");
        return;
    }
    g_armed = true;
    UE_LOGI("%s armed: phase %s on the %s", kTag, PhaseName().c_str(),
            s->role() == coop::net::Role::Host ? "host" : "client");
    if (EdgeArmed()) EdgeInstall(s);
}

void Tick(coop::net::Session* s) {
    if (!g_armed) return;   // off, unresolved or a phase with no steps: the one check of the off path
    g_wordSession = s;
    // The host's machine runs on across the rejoin; only the rejoined client's life is routed away.
    if (SeamsRejoined()) {
        if (s && s->role() != coop::net::Role::Host && s->connected()) SeamsRejoinedTick(s);
        return;
    }
    if (RaceArmed()) {
        if (!s) return;
        if (s->role() == coop::net::Role::Host) RaceHostTick(s);
        else if (s->connected()) RaceClientTick(s);
        return;
    }
    if (DepartArmed()) {
        if (!s) return;
        if (s->role() == coop::net::Role::Host) DepartHostTick(s);
        else if (s->connected()) DepartClientTick(s);
        return;
    }
    if (EdgeArmed()) {
        if (!s) return;
        if (s->role() == coop::net::Role::Host) EdgeHostTick(s);
        else EdgeClientTick(s);   // the window row runs before the link is announced
        return;
    }
    const Phase* const ph = ActivePhase();
    if (!ph || !s) return;
    if (s->role() == coop::net::Role::Host) HostTick(s, *ph);
    else if (s->connected()) ClientTick(s, *ph);
}

void OnDisconnect() {
    // The host's last client leaving runs this reset while the session lives on: a phase whose finale has the client leave (the
    // seams and convert phases) keeps its host machine, which outlives that departure. Only a session that has stopped ends it.
    if (g_hstep == HStep::Finale && g_hostSession && g_hostSession->running()) return;
    g_hostSession = nullptr;
    g_wordSession = nullptr;
    g_words.clear();
    g_wordsRead = 0;
    g_installed = false;
    g_armed = false;
    g_phase.clear();
    g_hstep = HStep::Arm;
    g_hStepMs = g_hNextMs = 0;
    g_hrow = 0;
    ResetStep();
    g_base = Baseline{};
    ClientReset();
    SeamsFinaleReset();
    RaceReset();
    DepartReset();
    EdgeReset();
    ConvertReset();
}

}  // namespace coop::dev::prop_act_drill
