// coop/dev/furfur_drill_client.cpp -- the clients' steps of the Furfur drill: slot 1's words on its copy (shown, a sighting
// it did not ask), its forged sighting and its drop of a wend skull; slot 2's word on its copies' own moves. Each word
// names the arm the host last started; the verdicts are the host's. See coop/dev/furfur_drill.h.

#include "furfur_drill_detail.h"

#include "coop/creatures/furfur_haunt.h"
#include "coop/creatures/furfur_sight.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"

namespace coop::dev::furfur_drill::detail {

namespace {

namespace DM = coop::dev::drill_marker;
namespace R = ue_wrap::reflection;

Arm g_arm = Arm::Off;
bool g_said[8] = {};
int g_skullStep = 0;
uint32_t g_shownPrev = 0, g_metPrev = 0, g_sentPrev = 0;  // the counts at the last tick: a word is said for what moved since

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void SayOnce(coop::net::Session& s, Arm arm, uint32_t word, const char* what) {
    if (word >= 8 || g_said[word]) return;
    g_said[word] = true;
    DM::Send(s, DM::Tag::kFurfur, ArmWord(word, arm));
    Fact("%s: %s", ArmName(arm), what);
}

// Slot 1 takes a wend skull into its hand and lets it go, as a player's drop does: the host births it as slot 1's release.
void SkullSteps(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (g_skullStep == 0) {
        g_skullStep = 1;
        Fact("skull: a wend skull in this hand (ok=%d)",
             coop::dev::drill_hand::TakeIntoHandNow(L"animalhead_0", L"prop_wendSkull_C") ? 1 : 0);
        return;
    }
    if (g_skullStep == 1) {  // a frame on: the hand took it (TakeIntoHandNow ran its updateHold)
        g_skullStep = 2;
        void* const fn = R::FindDispatchFunctionCached(R::ClassOf(me), L"simulateDrop");
        ue_wrap::ParamFrame fr(fn);
        const bool ran = fn && fr.valid() && fr.Set<bool>(L"dontCollect", true) && ue_wrap::Call(me, fr);
        if (ran) SayOnce(s, Arm::Skull, kDropped, "its drop of the skull ran");
        else Fact("skull: this client's drop of the skull did not run");
    }
}

}  // namespace

void ClientTick(coop::net::Session& s) {
    if (!MayStart()) return;
    const uint8_t me = coop::players::Registry::Get().LocalPeerId();
    const auto& sight = coop::furfur_sight::DevRead();
    const auto& haunt = coop::furfur_haunt::DevRead();
    if (me == 2) {
        // Slot 2 answers the join arm only, whichever arm the host runs when it joins.
        int n = 0;
        const Arm* const arms = Arms(n);
        bool join = false;
        for (int i = 0; i < n; ++i) join = join || arms[i] == Arm::Join;
        if (!join) return;
        if (haunt.copyOwnRan > 0 || haunt.placedRan > 0) SayOnce(s, Arm::Join, kJoinRan, "a copy's own move or appear ran here, or the map's own Furfur's");
        else if (haunt.copyOwnRefused > 0 && haunt.placedRefused > 0) SayOnce(s, Arm::Join, kJoinRefused, "a copy's own move or appear was refused here, and the map's own Furfur's");
        return;
    }
    if (me != 1) return;
    const Arm arm = static_cast<Arm>(PeerLast(kArmBit) & 0xFF);
    if (arm != g_arm) {
        g_arm = arm;
        for (bool& b : g_said) b = false;
    }
    const bool shownNow = haunt.shown > g_shownPrev, metNow = sight.met > g_metPrev, sentNow = sight.sent > g_sentPrev;
    g_shownPrev = haunt.shown;
    g_metPrev = sight.met;
    g_sentPrev = sight.sent;
    switch (arm) {
    case Arm::Haunt:
    case Arm::Join:
        if (shownNow) SayOnce(s, arm, kShown, "its copy shows at the host's word");
        break;
    case Arm::Seen:
        if (metNow && !sentNow) SayOnce(s, arm, kNotAsked, "its copy met its disappear and asked nothing");
        break;
    case Arm::Forged: {
        const uint32_t eid = PeerLast(kEidBit);
        if (!eid || g_said[kForged]) break;
        coop::net::FurfurSeenPayload p{};
        p.eid = eid;
        p.onScreen = 1;
        if (!s.SendReliable(coop::net::ReliableKind::FurfurSeen, &p, sizeof(p))) break;
        SayOnce(s, arm, kForged, "a FurfurSeen of its own naming the host's Furfur, which haunts the host, is sent");
        break;
    }
    case Arm::Skull:
        SkullSteps(s);
        break;
    default:
        break;
    }
}

}  // namespace coop::dev::furfur_drill::detail
