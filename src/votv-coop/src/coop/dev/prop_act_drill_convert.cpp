// coop/dev/prop_act_drill_convert.cpp -- the act drill's phase `convert`: a client's use of a raw patty, a raw sausage, a
// burger dough, a hotdog dough and the lantern prank's notepad is run on the host's copy (prop_act_host's Convert), and
// a client that joins afterwards sees what the host made. See coop/dev/prop_act_drill.h.
//
//   rows   -- the core's step machine over the table below: the client does the game's own action 4 (the notepad's use
//             is the same call) on the host's prop, the host grants and runs the conversion on its copy once, the
//             copy ends in the host's destroy, and what it made is born on the host and mirrored on the client.
//   joiner -- after the last row the host says JoinedHead with the eids its rows made that still stand; the first life
//             prints ConvertLifeOneMarker on it (the rig's --rejoin-marker) and the rejoined client finds the line as history
//             and judges that each eid has a mirror here. That is the phase's verdict (the host ends with none of its own).

#include "coop/dev/prop_act_drill.h"
#include "prop_act_drill_client_steps.h"

#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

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

// The notepad row counts the plain notebook it leaves and no more: the Ariral it sends at the door is an NPC, which the
// host's capture of prop births (UnpackHostWatch) and the mirrors this client checks do not cover.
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

std::string g_eids;   // HOST: the eids each passed row's contents line named, joined by commas

const char* const kEidsTag = "eids=";

}  // namespace

const Phase& Convert() {
    static const Phase p{"convert", kRows, sizeof(kRows) / sizeof(kRows[0]), &Judge, true};
    return p;
}

std::string JoinedHead() { return std::string(kTag) + " host convert joined "; }
std::string ConvertLifeOneMarker() { return std::string(kTag) + " c1 convert LIFE 1 DONE"; }

void ConvertRowPassed() {
    const std::string& eids = LastContentsEids();
    if (eids.empty()) return;
    if (!g_eids.empty()) g_eids += ",";
    g_eids += eids;
}

// Says the joined line with the eids of the made props that still stand: a prop that ended on the host since is nothing a
// joiner could be sent, so it is not asked of the joiner. Null when said, else an INVALID text (nothing left to see).
const char* HostJoinedSay() {
    std::string standing;
    size_t made = 0;
    for (const char* p = g_eids.c_str(); *p;) {
        char* end = nullptr;
        const EL::ElementId id = static_cast<EL::ElementId>(std::strtoul(p, &end, 10));
        if (end == p) break;
        ++made;
        if (EL::LivePropActor(id)) standing += (standing.empty() ? "" : ",") + std::to_string(static_cast<unsigned>(id));
        p = *end == ',' ? end + 1 : end;
    }
    if (standing.empty()) return "INVALID: none of the props the conversions made stands on the host, so a joiner has nothing to see";
    UE_LOGI("%s host convert: %zu props made, %zu stand: eids %s", kTag, made,
            static_cast<size_t>(std::count(standing.begin(), standing.end(), ',') + 1), standing.c_str());
    Say(JoinedHead() + kEidsTag + standing);
    return nullptr;
}

void ConvertReset() { g_eids.clear(); }

// CLIENT, first life: the host's joined line, live, is the event the rig kills this life on.
void StepAwaitJoined(uint64_t now) {
    if (now < g_cNextMs) return;
    g_cNextMs = now + kPollEveryMs;
    if (!HostSaidLive(JoinedHead(), nullptr)) {
        if (CExpired(kJudgeBoundMs)) {
            UE_LOGW("%s c%d convert INVALID -- the host never said the joined line", kTag, kClientSlot);
            RigSay(End::Invalid, "the host never said the joined line");
            g_cstep = CStep::Done;
        }
        return;
    }
    UE_LOGI("%s", ConvertLifeOneMarker().c_str());
    g_cstep = CStep::Done;
}

// CLIENT, rejoined: the join is over (the machine's Arm waited for it), so a prop the host sent is here or its bind is
// parked on an event of its own (bind_wait); one that is neither was lost.
void StepJoinerView(uint64_t now) {
    if (now < g_cNextMs) return;
    g_cNextMs = now + kPollEveryMs;
    std::string rest;
    if (!HostSaid(JoinedHead(), &rest)) {
        UE_LOGW("%s c%d convert INVALID -- the joined line is gone from the feed", kTag, kClientSlot);
        RigSay(End::Invalid, "the host's joined line is no longer in this client's feed");
        g_cstep = CStep::Done;
        return;
    }
    const size_t at = rest.find(kEidsTag);
    size_t listed = 0, missing = 0, parked = 0;
    for (const char* p = at == std::string::npos ? "" : rest.c_str() + at + std::strlen(kEidsTag); *p;) {
        char* end = nullptr;
        const EL::ElementId id = static_cast<EL::ElementId>(std::strtoul(p, &end, 10));
        if (end == p) break;
        ++listed;
        if (!EL::LivePropActor(id)) {
            ++missing;
            if (EL::bind_wait::IsDeferred(id)) ++parked;
        }
        p = *end == ',' ? end + 1 : end;
    }
    if (listed == 0) {
        UE_LOGW("%s c%d convert INVALID -- the joined line named no eid", kTag, kClientSlot);
        RigSay(End::Invalid, "the host's joined line named no eid");
        g_cstep = CStep::Done;
        return;
    }
    if (missing != parked) {
        const std::string why = std::to_string(missing - parked) + " of the host's " + std::to_string(listed) +
                                " converted props have no mirror on this joiner and no bind is waiting to make one";
        UE_LOGW("%s c%d convert FAIL -- %s", kTag, kClientSlot, why.c_str());
        RigSay(End::Fail, why);
        g_cstep = CStep::Done;
        return;
    }
    if (missing != 0) {
        if (CExpired(kMirrorBoundMs)) {
            UE_LOGW("%s c%d convert INVALID -- %zu converted props stayed on a deferred bind", kTag, kClientSlot, missing);
            RigSay(End::Invalid, std::to_string(missing) + " converted props stayed on a deferred bind that never ended");
            g_cstep = CStep::Done;
        }
        return;
    }
    const std::string what = "the joiner holds a mirror of each of the host's " + std::to_string(listed) + " converted props";
    UE_LOGI("%s c%d convert PASS -- %s", kTag, kClientSlot, what.c_str());
    RigSay(End::Pass, what);
    g_cstep = CStep::Done;
}

}  // namespace coop::dev::prop_act_drill::detail
