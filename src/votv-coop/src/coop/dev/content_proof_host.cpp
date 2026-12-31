// coop/dev/content_proof_host.cpp -- the host of the content drill: it spawns the boards, names them to the clients, waits until
// every client resolves them, then hands the leg its first step (content_proof_host_legs.cpp, content_proof_hostile.cpp,
// content_proof_share.cpp). See coop/dev/content_proof.h.

#include "content_proof_detail.h"

#include "coop/net/session.h"
#include "coop/object_content/kinds/whiteboard.h"
#include "coop/object_content/kinds/paper_drawable.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstdio>

namespace coop::dev::content_proof::detail {
namespace {

enum class St : uint8_t { WaitWorld, WaitPeers, WaitBoards, WaitKnown, WaitNear, Run };
St g_st = St::WaitWorld;
uint64_t g_stepAt = 0;
bool g_known[coop::players::kMaxPeers][kMaxBoards] = {};
bool g_ignoreEnd = false;
bool g_variantSeen = false;
int g_variantWho = 0;
int g_keysSent = 0;   // the boards whose keys have been sent to the clients, in order

int BoardsWanted() {
    if (CurrentLeg() == Leg::Share) return 4;
    if (CurrentLeg() == Leg::PaperJoin) return 2;   // one paper drawn before the joiner's cut, one after
    if (CurrentLeg() == Leg::PaperNew) return 2;    // two of the host's own, whose places in the save the new one must not take
    return CurrentLeg() == Leg::Hostile && CurrentArm() == Arm::SecondBoard ? 2 : 1;
}

void Go(St s) {
    g_st = s;
    g_stepAt = Now();
}

bool Late(uint64_t boundMs, const char* why) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool WorldReady() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    // The HOST's world: a gameplay map with its local player placed. `net_pump::IsWorldSettled` is the CLIENT's announce
    // (`net_pump_world_ready.cpp`: set only when !isHost) and stays false on the host for ever.
    return me && ue_wrap::world_identity::CurrentWorldKind() == ue_wrap::world_identity::WorldKind::Gameplay &&
           ue_wrap::engine::TryGetActorLocation(me, at);
}

// The first `n` boards resolve on every client.
bool KnownEverywhere(int n) {
    for (int slot = 1; slot <= ClientsNeeded(); ++slot)
        for (int k = 0; k < n; ++k)
            if (!g_known[slot][k]) return false;
    return true;
}

void SendKeyOf(coop::net::Session& s, int k) {
    for (int slot = 1; slot <= ClientsNeeded(); ++slot) SendKey(s, slot, k, KeyOfBoard(k));
}

// The legs whose clients claim a board or send a picture to it, and so must stand within the whiteboard's reach (8 m) of it:
// the share's clients only receive, and the claimjoin's joiner is placed by its own join.
bool ClientsReach() {
    return CurrentLeg() != Leg::Share && CurrentLeg() != Leg::ClaimJoin && CurrentLeg() != Leg::PaperJoin &&
           CurrentLeg() != Leg::PaperJoinOpen;
}

// Every client that claims or draws stands within reach of every board, as the host's lane sees it (the view its claim
// validator and its picture admit judge by). The boards ring the host's camera at 1.5 m, and a fresh game places a joiner at the
// host's own start point, so this holds on arrival; a run that starts elsewhere says so here instead of failing a rule it never
// reached. Names the first client and board that do not.
bool NearEverywhere(int& slotOut, int& boardOut) {
    for (int slot = 1; slot <= ClientsNeeded(); ++slot)
        for (int k = 0; k < BoardsWanted(); ++k)
            if (!(PaperLeg() ? coop::object_content::paper_drawable::drill::InView(slot, KeyOfBoard(k))
                             : coop::object_content::whiteboard::drill::InView(slot, KeyOfBoard(k)))) {
                slotOut = slot;
                boardOut = k;
                return false;
            }
    return true;
}

}  // namespace

bool ClientIgnoresEnd() { return g_ignoreEnd; }
int VariantSlot() { return g_variantSeen ? g_variantWho : 0; }
bool Running() { return g_st == St::Run; }

// The events of the drill's own set-up; true when consumed. Every event is progress for the bound.
bool PrepEvent(const Ev& e) {
    g_stepAt = Now();
    if (e.code == PKnown && e.who < coop::players::kMaxPeers && e.k >= 0 && e.k < kMaxBoards) {
        g_known[e.who][e.k] = true;
        return true;
    }
    if (e.code == PVariant) {
        g_ignoreEnd = e.aux != 0;
        g_variantWho = e.who;
        g_variantSeen = true;
        return true;
    }
    return false;
}

void HostTick(coop::net::Session& s) {
    const bool joins = CurrentLeg() == Leg::ClaimJoin || CurrentLeg() == Leg::Share || CurrentLeg() == Leg::PaperJoin ||
                       CurrentLeg() == Leg::PaperJoinOpen;
    const uint64_t bound = joins ? kJoinBoundMs : kBoundMs;
    if (g_st == St::Run) {
        // Every event of the leg is progress (PrepEvent); a leg that hears none for the bound says INVALID, never a verdict.
        if (!Late(bound, "no event of the leg came within the bound")) LegsTick(s);
        return;
    }
    switch (g_st) {
    // The world and the peers are waited on, never timed: the rig supervises boot and join by its own readiness lines
    // and ends a run whose peer never reaches them (the readiness rule). The leg's bound starts at Go(St::Run).
    case St::WaitWorld:
        if (WorldReady()) Go(St::WaitPeers);
        return;
    case St::WaitPeers:
        for (int slot = 1; slot <= ClientsNeeded(); ++slot)
            if (!s.IsSlotWorldReady(slot)) return;
        if (!SpawnBoards(BoardsWanted())) return Invalid("%s did not spawn", PaperLeg() ? "a paper or the pencil" : "a whiteboard or the pen");
        Go(St::WaitBoards);
        return;
    case St::WaitBoards:
        if (BoardsKnown(BoardsWanted())) {
            SendKeyOf(s, 0);
            g_keysSent = 1;
            Fact("%d board(s) stand; first key %016llx", BoardsWanted(), static_cast<unsigned long long>(KeyOfBoard(0)));
            Go(St::WaitKnown);
        } else {
            Late(kBoundMs, "a board's render target or its lane key never came");
        }
        return;
    case St::WaitKnown:
        // A key is three marker words and a tag's ring holds eight (drill_marker.cpp), so a client is named one board at a
        // time: the next board's key leaves on the event that the previous one resolves everywhere, never in one burst.
        if (g_keysSent < BoardsWanted() && KnownEverywhere(g_keysSent)) {
            SendKeyOf(s, g_keysSent++);
            g_stepAt = Now();
        }
        if (g_keysSent >= BoardsWanted() && KnownEverywhere(BoardsWanted()) && (ClientsNeeded() == 0 || g_variantSeen)) {
            Go(St::WaitNear);
        } else {
            Late(kBoundMs, "a client never resolved the boards");
        }
        return;
    case St::WaitNear: {
        // The lane's view of where a client stands is read again every 250 ms and nothing announces its change, so it is read
        // here each tick until it holds every client within reach.
        int slot = 0, board = 0;
        if (!ClientsReach() || NearEverywhere(slot, board)) {
            Go(St::Run);
            LegsBegin(s);
            return;
        }
        char why[160];
        std::snprintf(why, sizeof(why), "client %d never stood within 8 m of board %d in the host's view (the boards ring the host)", slot,
                      board);
        Late(kBoundMs, why);
        return;
    }
    case St::Run:
        return;
    }
}

void HostOnDisconnect() {
    g_st = St::WaitWorld;
    for (auto& row : g_known)
        for (bool& b : row) b = false;
    g_ignoreEnd = g_variantSeen = false;
    g_keysSent = 0;
    LegsReset();
    HostileReset();
}

}  // namespace coop::dev::content_proof::detail
