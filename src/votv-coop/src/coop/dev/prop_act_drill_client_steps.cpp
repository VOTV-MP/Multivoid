// coop/dev/prop_act_drill_client_steps.cpp -- the act drill's client steps that wait on the host's word after the act: an
// unpacked MRE's or first aid kit's contents and the poison bite, a snack arm's copies, and the bomb box's blast. Split from
// prop_act_drill_client.cpp (the step machine) with no change of behaviour. See coop/dev/prop_act_drill.h.

#include "coop/dev/prop_act_drill.h"
#include "prop_act_drill_client_steps.h"

#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/world/explosion_sync.h"

#include "ue_wrap/actors/effects.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::prop_act_drill {
using namespace detail;
namespace EL = coop::element;

void StepAwaitContents(const Row& row, void* player, uint64_t now) {
        // The host rolled the contents on its copy and says how many there are, how many it poisoned and their eids: the
        // line is the event this step decides on. The host says it only once every listed eid's PropSpawn has gone out
        // (host_spawn_watcher::dev::SpawnSent, recorded at Session::SendPropSpawn), on the same ordered Default lane, so every
        // PropSpawn is handled here before the line is. A mirror then
        // missing is either parked on a deferred bind (its eid is marked in bind_wait: a class still loading, a position
        // wait; the wait ends on that event) or lost: no mark means nothing will make it, a FAIL at once. The host set the
        // MRE's poisonChance to 1, so one content is poisoned, and its poison rides the FoodState that follows its spawn.
        if (now < g_cNextMs) return;
        g_cNextMs = now + kPollEveryMs;
        std::string said;
        if (!HostSaid(ContentsHead(row), &said)) {
            if (CExpired(kContentsBoundMs)) ClientInvalid(row, "the host never said the contents were sent");
            return;
        }
        const size_t sentN = static_cast<size_t>(std::strtoul(said.c_str() + (said.find("n=") == std::string::npos ? 0 : said.find("n=") + 2), nullptr, 10));
        const size_t hostPoisoned = static_cast<size_t>(std::strtoul(said.c_str() + (said.find("poisoned=") == std::string::npos ? 0 : said.find("poisoned=") + 9), nullptr, 10));
        if (sentN == 0) {
            // The roll is over (its births are fixed when its spawn returned): nothing will arrive, so this is no pass.
            ClientInvalid(row, row.ends == Ends::Converted ? "the conversion made no prop here: nothing was born on the host"
                               : row.foodContents ? "the MRE rolled no food contents"
                                                : "the first aid kit rolled nothing: its drop list is empty here");
            return;
        }
        std::unordered_set<EL::ElementId> held;
        PropMirrorsNotIn(g_mirrorsBefore, &held);
        size_t missing = 0, parked = 0;
        const size_t listAt = said.find("eids=");
        for (const char* p = listAt == std::string::npos ? "" : said.c_str() + listAt + 5; *p;) {
            char* end = nullptr;
            const EL::ElementId id = static_cast<EL::ElementId>(std::strtoul(p, &end, 10));
            if (end == p) break;
            if (!held.count(id)) {
                ++missing;
                if (coop::element::bind_wait::IsDeferred(id)) ++parked;
            }
            p = *end == ',' ? end + 1 : end;
        }
        if (missing != parked) {
            ClientFail(row, std::to_string(missing - parked) + " of the host's " + std::to_string(sentN) +
                                " contents have no mirror here and no bind is waiting to make one");
            return;
        }
        if (missing != 0) {
            if (CExpired(kContentsBoundMs))
                ClientInvalid(row, std::to_string(missing) + " of the host's " + std::to_string(sentN) +
                                       " contents stayed on a deferred bind that never ended");
            return;
        }
        // The NPC lane's mirror of what the conversion minted (the notepad's Ariral): its EntitySpawn went out before the line,
        // on the same Default lane, so a mirror missing with no bind waiting is lost.
        const size_t npcAt = said.find("npcs=");
        size_t npcListed = 0, npcMissing = 0, npcParked = 0;
        for (const char* p = npcAt == std::string::npos ? "" : said.c_str() + npcAt + 5; *p;) {
            char* end = nullptr;
            const EL::ElementId id = static_cast<EL::ElementId>(std::strtoul(p, &end, 10));
            if (end == p) break;
            ++npcListed;
            if (!EL::LiveActorOfType(id, EL::ElementType::Npc)) {
                ++npcMissing;
                if (coop::element::bind_wait::IsDeferred(id)) ++npcParked;
            }
            p = *end == ',' ? end + 1 : end;
        }
        if (npcMissing != npcParked) {
            ClientFail(row, std::to_string(npcMissing - npcParked) + " of the host's " + std::to_string(npcListed) +
                                " minted NPCs have no mirror here and no bind is waiting to make one");
            return;
        }
        if (npcMissing != 0) {
            if (CExpired(kContentsBoundMs))
                ClientInvalid(row, std::to_string(npcMissing) + " minted NPCs stayed on a deferred bind that never ended");
            return;
        }
        if (!row.foodContents) {
            g_freshContents = sentN;
            const std::string what = "asked, granted, replayed; the mirror is gone and the host's " + std::to_string(sentN) +
                                     " rolled content(s) have mirrors here";
            ClientPass(row, what.c_str());
            return;
        }
        void* poisoned = nullptr;
        bool waiting = false;
        g_freshContents = FoodMirrorsNotIn(g_mirrorsBefore, nullptr, &poisoned, &waiting);
        // A FoodState that still waits for its copy has not been applied: what the contents show is not final until it has.
        if (waiting) {
            if (CExpired(kContentsBoundMs)) ClientInvalid(row, "a FoodState for a content never drained from the pending set");
            return;
        }
        if (g_freshContents != sentN) {
            ClientFail(row, "the host rolled " + std::to_string(sentN) + " contents, " + std::to_string(g_freshContents) +
                                " reached this client");
            return;
        }
        if (!poisoned) {
            ClientFail(row, hostPoisoned ? "no poisoned content reached this client: the host poisoned " +
                                               std::to_string(hostPoisoned) + " and its FoodStates carried none"
                                         : "no poisoned content reached this client: the host rolled none");
            return;
        }
        // Its bite: the game's own `bitten` adds the foodPoison effect when both fields read above 0, as a press on it does.
        std::vector<ue_wrap::effects::Entry> list;
        g_poisonBefore = ue_wrap::effects::List(&list) ? FoodPoisonLive(list) : 0;
        if (!CallBitten(poisoned, player)) {
            ClientFail(row, "the poisoned content's bite could not run here");
            return;
        }
        CEnter(CStep::AwaitPoison);
        return;
}

void StepAwaitPoison(const Row& row, void* /*player*/, uint64_t now) {
        // The bite call has returned: the effect it adds is there at this poll, or the bite added none. Decided at this
        // poll, with no wait.
        if (now < g_cNextMs) return;
        g_cNextMs = now + kPollEveryMs;
        std::vector<ue_wrap::effects::Entry> list;
        if (!ue_wrap::effects::List(&list) || FoodPoisonLive(list) <= g_poisonBefore) {
            ClientFail(row, "the bite of a poisoned content added no foodPoison here");
            return;
        }
        ue_wrap::effects::Remove(L"foodPoison");   // the drill's next rows eat: leave the player as it was
        const std::string what = "asked, granted, replayed; the mirror is gone, " + std::to_string(g_freshContents) +
                                 " host-born food mirror(s) arrived and a bite of the poisoned one added foodPoison";
        ClientPass(row, what.c_str());
        return;
}

void StepAwaitCopy(const Row& row, void* /*player*/, uint64_t now) {
        if (now < g_cNextMs) return;
        g_cNextMs = now + kPollEveryMs;
        std::string why;
        // The host's `settled` line is the event: it follows every birth, record and destroy the host sent for the act on
        // one ordered lane, so once it is read what this client shows is final, a mismatch is a FAIL and no wait remains.
        // A bound that runs out before it, with the copies still short, only says INVALID.
        switch (SnackClientCopy(row, g_mirror, g_ceid, g_readyRest, HostSaid(SnackSettledHead(row), nullptr), &why)) {
        case Judged::Wait:
            if (CExpired(kCopyBoundMs)) ClientInvalid(row, "the host's settled line never came: " + why);
            return;
        case Judged::Fail:
            ClientFail(row, why);
            return;
        case Judged::Pass:
            ClientPass(row, why.c_str());
            return;
        }
        return;
}

void StepHoldTilt(const Row& row) {
    // Polled every tick: a tick of the hung mirror's own that ran is decided at once. Enough refused ticks, none ran, is
    // the PASS; the bound that runs out first only says INVALID.
    bool done = false;
    if (const char* why = SnackTiltHold(g_mirror.Get(), &done)) {
        if (const char* bound = InvalidText(why)) ClientInvalid(row, bound);
        else ClientFail(row, why);
        return;
    }
    if (done) {
        const std::string what = "the hung mirror's own tick was refused " + std::to_string(SnackTiltRefusals()) +
                                 " times and none ran";
        ClientPass(row, what.c_str());
        return;
    }
    if (CExpired(kHoldBoundMs)) {
        SnackRestoreTilt();
        ClientInvalid(row, "the hung mirror's tick was refused only " + std::to_string(SnackTiltRefusals()) +
                               " times in the bound");
    }
}

uint32_t g_intentsBefore = 0;

namespace {
uint32_t g_blastAppliedBefore = 0, g_blastDroppedBefore = 0;

uint32_t AppliedNow(const coop::explosion_sync::Counters& c) { return c.applied[0] + c.applied[1] + c.applied[2]; }

uint32_t DroppedNow(const coop::explosion_sync::Counters& c) {
    uint32_t sum = 0;
    for (const uint32_t n : c.dropped) sum += n;
    return sum;
}
}  // namespace

void BlastBaseline() {
    const coop::explosion_sync::Counters c = coop::explosion_sync::GetCounters();
    g_blastAppliedBefore = AppliedNow(c);
    g_blastDroppedBefore = DroppedNow(c);
}

void StepAwaitBlast(const Row& row, void* /*player*/, uint64_t now) {
    // The host's ExplosionSpawn is on the ordered reliable lane ahead of the box's destroy and is applied from a post on
    // receive, so it lands within a tick or two of the box being gone here. A refused one moves `dropped` (a FAIL); the apply
    // not yet counted only waits, and a bound that runs out first says INVALID.
    if (now < g_cNextMs) return;
    g_cNextMs = now + kPollEveryMs;
    const coop::explosion_sync::Counters c = coop::explosion_sync::GetCounters();
    if (DroppedNow(c) != g_blastDroppedBefore) {
        ClientFail(row, "the host's explosion was refused here (dropped)");
        return;
    }
    const bool gone = !g_mirror.Alive() && !(g_ceid != coop::element::kInvalidId && coop::element::LivePropActor(g_ceid));
    if (gone && AppliedNow(c) != g_blastAppliedBefore) {
        ClientPass(row, "asked, granted; the host's explosion applied here and the box is gone");
        return;
    }
    if (CExpired(kContentsBoundMs))
        ClientInvalid(row, gone ? "the host's explosion never applied here" : "the box's mirror stayed after the host's answer");
}

int g_snowmenBefore = 0;
void MintBaseline() { g_snowmenBefore = LiveSnowmen(); }

void StepAwaitMint(const Row& row, void* /*player*/, uint64_t now) {
    // The host's snowman reaches this client as a world actor's mirror, after the ball's own end.
    if (now < g_cNextMs) return;
    g_cNextMs = now + kPollEveryMs;
    const bool gone = !g_mirror.Alive() && !(g_ceid != coop::element::kInvalidId && coop::element::LivePropActor(g_ceid));
    if (gone && LiveSnowmen() == g_snowmenBefore + 1) {
        ClientPass(row, "asked, granted; the host's snowman is mirrored here and the snowball is gone");
        return;
    }
    if (LiveSnowmen() > g_snowmenBefore + 1) {
        ClientFail(row, "more than one snowman stands here: this client made its own beside the host's");
        return;
    }
    if (CExpired(kContentsBoundMs))
        ClientInvalid(row, gone ? "the host's snowman never reached this client" : "the snowball's mirror stayed after the host's answer");
}

void StepAwaitDrop(const Row& row, void* player, uint64_t now) {
    if (now < g_cNextMs) return;
    g_cNextMs = now + kPollEveryMs;
    ue_wrap::engine::MainPlayerGrabState hand{};
    const bool held = ue_wrap::engine::ReadMainPlayerGrabState(player, hand) && hand.holdingActor;
    const bool sent = coop::prop_drop_intent::dev::IntentsSent() > g_intentsBefore;
    if (held || !sent) {
        if (CExpired(kDropBoundMs))
            ClientInvalid(row, held ? "the hand never emptied after the drop" : "the drop's intent was never sent");
        return;
    }
    ClientPass(row, "the game's drop ran, the hand is empty and the drop's intent is on the wire");
}

void StepAwaitUpright(const Row& row, void* player) {
    // The next row's target is placed by this player's puppet, so the host waits for this line before it spawns it: a
    // player lying in a ragdoll (mainPlayer.isRagdoll) has not finished, and the line waits for the flag to clear. The
    // wait ends on that event; only a bound that runs out first says INVALID. The verdict of the step is already said.
    static bool sSaid = false;
    bool ragdoll = false, dead = false;
    const bool read = ue_wrap::engine::ReadMainPlayerRagdollState(player, ragdoll, dead);
    if (read && ragdoll && !dead) {
        if (!sSaid) {
            sSaid = true;
            std::vector<ue_wrap::effects::Entry> fx;
            std::string live;
            if (!ue_wrap::effects::List(&fx)) live = " unread";
            else
                for (const auto& e : fx)
                    if (e.live) live += " " + std::string(e.name.begin(), e.name.end());
            UE_LOGI("%s c%d %s: the player is ragdolled after %s; live effects:%s", kTag, kClientSlot,
                    PhaseName().c_str(), row.name, live.empty() ? " none" : live.c_str());
        }
        if (CExpired(kStandBoundMs)) {
            UE_LOGW("%s c%d %s INVALID -- %s: the player stayed ragdolled", kTag, kClientSlot, PhaseName().c_str(), row.name);
            RigSay(End::Invalid, std::string(row.name) + ": the player stayed ragdolled");
            g_cstep = CStep::Done;
        }
        return;
    }
    if (!read) UE_LOGW("%s c%d %s: the player's ragdoll state could not be read; it is taken as standing", kTag, kClientSlot,
                       PhaseName().c_str());
    if (!SayWord(Word::Upright, row)) return;
    sSaid = false;
    ++g_crow;
    CEnter(CStep::AwaitReady);
}

}  // namespace coop::dev::prop_act_drill
