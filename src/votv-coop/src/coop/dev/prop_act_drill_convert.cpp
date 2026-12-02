// coop/dev/prop_act_drill_convert.cpp -- the act drill's phase `convert`: a client's use of a raw patty, a raw sausage, a
// burger dough, a hotdog dough and the lantern prank's notepad is run on the host's copy (prop_act_host's Convert), and
// a client that joins afterwards sees what the host made. See coop/dev/prop_act_drill.h.
//
//   rows   -- the core's step machine over the table below: the client does the game's own action 4 (the notepad's use
//             is the same call) on the host's prop, the host grants and runs the conversion on its copy once, the
//             copy ends in the host's destroy, and what it made is born on the host and mirrored on the client.
//   joiner -- after the last row the host says RowsDoneHead; the first life prints ConvertLifeOneMarker on it (the rig's
//             --rejoin-marker) and is killed. When a new client is admitted to its slot and sent its snapshot, the host says
//             JoinedHead with the props it holds then (the made ones, the raw ones consumed); the rejoined client waits for
//             its own snapshot to have been applied and judges them. That is the phase's verdict (the host says none)."

#include "coop/dev/prop_act_drill.h"
#include "prop_act_drill_client_steps.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/remote_prop.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::prop_act_drill::detail {
namespace {

namespace EL  = coop::element;
namespace PAH = coop::prop_act_host;
namespace PRP = coop::remote_prop;

constexpr const wchar_t* kPatty   = L"/Game/objects/prop_cookingFood_rawPatty.prop_cookingFood_rawPatty_C";
constexpr const wchar_t* kSausage = L"/Game/objects/prop_cookingFood_rawSausage.prop_cookingFood_rawSausage_C";
constexpr const wchar_t* kBurger  = L"/Game/objects/prop_cookingFood_doughBurger.prop_cookingFood_doughBurger_C";
constexpr const wchar_t* kHotdog  = L"/Game/objects/prop_cookingFood_doughHotdog.prop_cookingFood_doughHotdog_C";
constexpr const wchar_t* kNotepad = L"/Game/objects/prop_notebook_busterSpawner.prop_notebook_busterSpawner_C";

// The notepad row leaves a plain notebook, which the prop contents count, and sends an Ariral at the door, an NPC: the
// host reads its element through the spawn catch (UnpackHostWatch) and this client its NPC mirror (StepAwaitContents).
constexpr Row kRows[] = {
    {"raw patty",   kPatty,   L"prop_cookingFood_rawPatty_C",       Verb::Use, Ends::Converted, nullptr},
    {"raw sausage", kSausage, L"prop_cookingFood_rawSausage_C",     Verb::Use, Ends::Converted, nullptr},
    {"burger dough", kBurger, L"prop_cookingFood_doughBurger_C",    Verb::Use, Ends::Converted, nullptr},
    {"hotdog dough", kHotdog, L"prop_cookingFood_doughHotdog_C",    Verb::Use, Ends::Converted, nullptr},
    {"notepad",     kNotepad, L"prop_notebook_busterSpawner_C",     Verb::Use, Ends::Converted, nullptr},
};

uint32_t Since(uint32_t now, uint32_t then) { return now - then; }

// The host's side of every step: one destroy commit from the client, the eid dead, exactly one conversion run on the
// host, and no raw PropDestroy of the client's naming the target. (The contents line the host waits to say, and the
// client's mirrors of what the conversion made, are UnpackHostWatch's and the client's.)
Judged Judge(const Row&, EL::ElementId eid, const Baseline& base, std::string* why) {
    const uint32_t commits = Since(PAH::CommitsOf(kClientSlot, PAH::internal::CommitStep::Destroy), base.destroys);
    if (commits == 0) {
        *why = "no destroy commit from the client yet";
        return Judged::Wait;
    }
    if (commits != 1) {
        *why = std::to_string(commits) + " destroy commits for one use";
        return Judged::Fail;
    }
    if (EL::LivePropActor(eid)) {
        *why = "the eid is still live on the host after the commit";
        return Judged::Fail;
    }
    const uint32_t ran = Since(PAH::ConversionsRun(), base.conversions);
    if (ran != 1) {
        *why = std::to_string(ran) + " conversions on the host, 1 expected";
        return Judged::Fail;
    }
    const uint32_t raw = PRP::dev::WireDestroysNaming(eid);
    if (raw != 0) {
        *why = std::to_string(raw) + " raw PropDestroy naming the target, 0 expected";
        return Judged::Fail;
    }
    *why = "one destroy commit, the eid dead, one conversion run on the host, no raw PropDestroy from the client";
    return Judged::Pass;
}

// ---- the joiner leg ----------------------------------------------------------------------------------------------------

constexpr uint64_t kLeaveBoundMs = 30000;     // HOST: the rows-done line to the first life's departure (the rig's kill)
constexpr uint64_t kRejoinBoundMs = 240000;   // HOST: the departure to the rejoiner's slot being admitted and its snapshot sent

// HOST: what the passed rows made (the props' eids) and the raw eids they consumed, each joined by commas.
std::string g_made, g_raw;
std::vector<EL::ElementId> g_madeIds;   // the same props' eids, for the join red's skip
bool g_left = false;      // the first life's slot has been seen empty
uint64_t g_leftMs = 0;

const char* const kEidsTag = "eids=";
const char* const kRawTag = "raw=";

void Append(std::string& list, const std::string& add) {
    if (add.empty()) return;
    if (!list.empty()) list += ",";
    list += add;
}

// The eids after `tag` in `text`, up to the first character that is neither a digit nor a comma.
std::vector<EL::ElementId> ListAfter(const std::string& text, const char* tag) {
    std::vector<EL::ElementId> out;
    const size_t at = text.find(tag);
    if (at == std::string::npos) return out;
    for (const char* p = text.c_str() + at + std::strlen(tag); *p;) {
        char* end = nullptr;
        const EL::ElementId id = static_cast<EL::ElementId>(std::strtoul(p, &end, 10));
        if (end == p) break;
        out.push_back(id);
        p = *end == ',' ? end + 1 : end;
    }
    return out;
}

// The ids of `list` that `stands` says still stand, as a comma list.
template <class Fn>
std::string Standing(const std::string& list, Fn stands) {
    std::string out;
    for (const EL::ElementId id : ListAfter("x=" + list, "x="))
        if (stands(id)) Append(out, std::to_string(static_cast<unsigned>(id)));
    return out;
}

// The join red's seam (prop_snapshot::dev): a made prop's row is left out of the rejoiner's snapshot.
bool SkipMade(uint32_t eid) { return std::find(g_madeIds.begin(), g_madeIds.end(), eid) != g_madeIds.end(); }

void Fail(const std::string& why) {
    UE_LOGW("%s c%d convert FAIL -- %s", kTag, kClientSlot, why.c_str());
    RigSay(End::Fail, why);
    g_cstep = CStep::Done;
}

void Invalid(const std::string& why) {
    UE_LOGW("%s c%d convert INVALID -- %s", kTag, kClientSlot, why.c_str());
    RigSay(End::Invalid, why);
    g_cstep = CStep::Done;
}

}  // namespace

const Phase& Convert() {
    static const Phase p{"convert", kRows, sizeof(kRows) / sizeof(kRows[0]), &Judge, true};
    return p;
}

std::string RowsDoneHead() { return std::string(kTag) + " host convert rows done"; }
std::string JoinedHead() { return std::string(kTag) + " host convert joined "; }
std::string ConvertLifeOneMarker() { return std::string(kTag) + " c1 convert LIFE 1 DONE"; }

void ConvertRowPassed(EL::ElementId rawEid) {
    Append(g_made, LastContentsEids());
    for (const EL::ElementId id : ListAfter("x=" + LastContentsEids(), "x=")) g_madeIds.push_back(id);
    Append(g_raw, std::to_string(static_cast<unsigned>(rawEid)));
}

void HostRowsDoneSay() {
    Say(RowsDoneHead());
    static const bool joinRed = coop::config::ResolveFlag(::coop::config_registry::rows::prop_act_convert_join_red);
    if (joinRed) {
        coop::prop_snapshot::dev::SetSkipJoinEid(&SkipMade);
        UE_LOGI("%s host convert: red arm -- the made props are left out of the rejoiner's snapshot", kTag);
    }
}

// HOST, each poll after the rows: the first life leaves, a new client is admitted to its slot and its snapshot is sent
// (IsBracketClosed, the same event the first arm waits on), and only then are the made props that still stand listed: what a
// joiner is owed is what the host holds at the join, not at the last row. Bounds say INVALID.
static const char* JoinTick(coop::net::Session* s, uint64_t sinceMs, bool* done) {
    const bool here = s->HasPeerConn(kClientSlot);
    if (!g_left) {
        if (here) return sinceMs > kLeaveBoundMs ? "INVALID: the first life never left (the rig's rejoin marker did not fire)" : nullptr;
        g_left = true;
        g_leftMs = NowMs();
        UE_LOGI("%s host convert: the first life left; waiting for the rejoin", kTag);
        return nullptr;
    }
    if (!here || !s->IsSlotWorldReady(kClientSlot) || !coop::prop_snapshot::IsBracketClosed(kClientSlot) ||
        coop::join_window_baseline::IsLateWindowOpen(kClientSlot))
        return NowMs() - g_leftMs > kRejoinBoundMs ? "INVALID: no client was admitted to the slot and sent its snapshot" : nullptr;
    const std::string made = Standing(g_made, [](EL::ElementId id) { return EL::LivePropActor(id) != nullptr; });
    const std::string raw = Standing(g_raw, [](EL::ElementId id) { return EL::LivePropActor(id) == nullptr; });
    if (made.empty()) return "INVALID: none of the props the conversions made stands on the host at the join, so a joiner has nothing to see";
    UE_LOGI("%s host convert: at the join the host holds props %s; the consumed raw eids %s", kTag, made.c_str(), raw.c_str());
    Say(JoinedHead() + kEidsTag + made + " " + kRawTag + raw);
    *done = true;
    return nullptr;
}

// The join red's seam is cleared at every end of the join tick, an INVALID included: a later joiner of the session is left whole.
const char* HostJoinTick(coop::net::Session* s, uint64_t sinceMs, bool* done) {
    const char* const why = JoinTick(s, sinceMs, done);
    if (why || *done) coop::prop_snapshot::dev::SetSkipJoinEid(nullptr);
    return why;
}

void ConvertReset() {
    g_made.clear();
    g_madeIds.clear();
    coop::prop_snapshot::dev::SetSkipJoinEid(nullptr);
    g_raw.clear();
    g_left = false;
    g_leftMs = 0;
}

// CLIENT, first life: the host's rows-done line, live, is the event the rig kills this life on.
void StepAwaitRowsDone(uint64_t now) {
    if (now < g_cNextMs) return;
    g_cNextMs = now + kPollEveryMs;
    if (!HostSaidLive(RowsDoneHead(), nullptr)) {
        if (CExpired(kJudgeBoundMs)) Invalid("the host never said its rows were done");
        return;
    }
    UE_LOGI("%s", ConvertLifeOneMarker().c_str());
    g_cstep = CStep::Done;
}

// CLIENT, rejoined: the host says what it holds at this client's admission, and the verdict waits for this client's own
// snapshot to have been applied, the case that lowers the reconcile window (event_feed.cpp, ReliableKind::SnapshotComplete,
// whose NoteReconcileComplete is its last call; world_load_episode.h LastReconcileLowerReason): every PropSpawn of the
// snapshot has been handled by then, so a mirror missing with no bind waiting is lost.
//
// Only the made props are judged here. A minted NPC is not: the host's last client leaving drops its NPC elements, and a
// standing one is registered again under a new eid by the next join's scan, so the row-time eid names nothing at the join.
// The Ariral's mirroring is the notepad row's own check and its prop_act_ariral_off red; a mirrored NPC's join is the NPC
// lane's.
//
// The raw eids' absence fails only if a raw prop survived the host's destroy and so entered the snapshot; the
// prop_act_convert_off red already covers that cause at the first row, so this check is an assertion with no red of its own.
void StepJoinerView(uint64_t now) {
    static bool sWaitSaid = false, sAppliedSaid = false;
    if (!sWaitSaid) {
        sWaitSaid = true;
        UE_LOGI("%s c%d convert: waiting for this client's snapshot and the host's joined line", kTag, kClientSlot);
    }
    if (now < g_cNextMs) return;
    g_cNextMs = now + kPollEveryMs;
    std::string rest;
    const bool said = HostSaid(JoinedHead(), &rest);
    const bool snapshotApplied = !coop::world_load_episode::InReconcileWindow() &&
                                 std::strcmp(coop::world_load_episode::LastReconcileLowerReason(), "SnapshotComplete") == 0;
    if (snapshotApplied && !sAppliedSaid) {
        sAppliedSaid = true;
        UE_LOGI("%s c%d convert: this client's snapshot is applied", kTag, kClientSlot);
    }
    if (!said || !snapshotApplied) {
        if (CExpired(kMirrorBoundMs))
            Invalid(said ? "this client's snapshot never completed" : "the host never said what it holds at the join");
        return;
    }
    const std::vector<EL::ElementId> made = ListAfter(rest, kEidsTag), raw = ListAfter(rest, kRawTag);
    if (made.empty()) {
        Invalid("the host's joined line named no made prop");
        return;
    }
    size_t missing = 0, parked = 0;
    EL::ElementId firstLost = EL::kInvalidId;   // the first made prop with no mirror and no bind waiting
    for (const EL::ElementId id : made) {
        if (EL::LivePropActor(id)) continue;
        ++missing;
        if (EL::bind_wait::IsDeferred(id)) ++parked;
        else if (firstLost == EL::kInvalidId) firstLost = id;
    }
    for (const EL::ElementId id : raw) {
        if (!EL::LivePropActor(id)) continue;
        Fail("the raw prop eid " + std::to_string(static_cast<unsigned>(id)) +
             " the host consumed has a mirror on this joiner: the snapshot carried the pre-conversion one");
        return;
    }
    if (missing != parked) {
        Fail("no mirror of converted eid " + std::to_string(static_cast<unsigned>(firstLost)) + " after the snapshot (" +
             std::to_string(missing - parked) + " of " + std::to_string(made.size()) + " made props lost)");
        return;
    }
    if (missing != 0) {
        if (CExpired(kMirrorBoundMs)) Invalid(std::to_string(missing) + " made props stayed on a deferred bind that never ended");
        return;
    }
    const std::string what = "the joiner holds a mirror of each of the host's " + std::to_string(made.size()) +
                             " made props, and none of the " + std::to_string(raw.size()) + " raw ones";
    UE_LOGI("%s c%d convert PASS -- %s", kTag, kClientSlot, what.c_str());
    RigSay(End::Pass, what);
    g_cstep = CStep::Done;
}

}  // namespace coop::dev::prop_act_drill::detail
