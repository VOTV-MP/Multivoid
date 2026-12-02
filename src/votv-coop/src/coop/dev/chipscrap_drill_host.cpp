// coop/dev/chipscrap_drill_host.cpp -- the HOST's half of the chip pile scoop drill; see coop/dev/chipscrap_drill.h. It
// reads the client's words, takes its own counts round the pile, and decides on the events of the scoop: the ask refused,
// the ask run, the client's word that its own copy was scooped without an ask.

#include "chipscrap_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/props/chip_scrap_sync.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::chipscrap_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace CS = coop::chip_scrap_sync;

enum class Step { WaitSwing, WaitResult, WaitEffects, WaitSettled, Greet, WaitJoined, WaitForge, WaitHeard, Done };

struct Host {
    Step step = Step::WaitSwing;
    uint32_t eid = 0;
    ue_wrap::FVector spot{};
    Hood before{};           // this peer's counts when the client said it was about to swing
    Hood effect{};           // this peer's counts once the scoop showed
    Hood word{};             // this peer's counts when the joiner was told
    int expectScrap = 0;     // 1 when the pile's chip type mints a scrap
    CS::Counts counts0{};
    uint64_t sounds0 = 0;
    uint64_t stepMs = 0;
    std::array<bool, coop::net::kMaxPeers> ready{};   // the slots whose world-ready edge was last seen
    bool clockOn = false;    // a client is in its world, so the first wait's bound has begun
};
Host g;

void Go(Step s) {
    g.step = s;
    g.stepMs = Now();
}

bool Bound() { return Now() - g.stepMs > kBoundMs; }

void Invalid(const char* what) {
    Decide(Tag(), kInvalid, "host: %s", what);
    Go(Step::Done);
}

void Fail(const char* what) {
    Decide(Tag(), kFail, "host: %s", what);
    Go(Step::Done);
}

uint64_t SoundsRouted() { return coop::requester_feedback::CountsNow().soundsSent; }


// ---- the forged asks ----

// The refusal reason each forged ask must meet.
CS::Why WantedWhy() {
    return ArmOf() == Arm::ForgeTool ? CS::Why::NoTool : ArmOf() == Arm::ForgeGone ? CS::Why::NoPile : CS::Why::OutOfReach;
}

// forge_gone: the live chip pile nearest the client's, destroyed here, so its eid names a pile that is gone. Its eid goes to
// the client. False (INVALID said) when the world holds no other pile.
bool DestroyOtherPile(void* keep) {
    static std::vector<EL::Registry::ActorIdPair> pairs;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Prop, pairs);
    void* best = nullptr;
    uint32_t bestId = 0;
    float bestD = 1e30f;
    for (const auto& a : pairs) {
        ue_wrap::FVector at{};
        if (!a.actor || a.actor == keep || !R::IsLiveByIndex(a.actor, a.internalIdx) || !ue_wrap::prop::IsChipPile(a.actor) ||
            !E::TryGetActorLocation(a.actor, at))
            continue;
        const float d = (at.X - g.spot.X) * (at.X - g.spot.X) + (at.Y - g.spot.Y) * (at.Y - g.spot.Y);
        if (d < bestD) {
            bestD = d;
            best = a.actor;
            bestId = static_cast<uint32_t>(a.id);
        }
    }
    if (!best) {
        Invalid("the world holds no second chip pile to destroy, so no eid names a gone one");
        return false;
    }
    E::DestroyActor(best);
    PS::Mark(kSigGone, std::to_string(bestId));
    UE_LOGI("[CHIPSCRAP] host: destroyed the chip pile eid=%u, which the client's forged ask will name", bestId);
    return true;
}

// The forged ask's first event: the host's judge refused it, for the check's own reason or another, or ran it.
void WaitForge() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    const CS::Counts c = CS::GetCounts();
    const CS::Why want = WantedWhy();
    if (c.ran > g.counts0.ran) {
        char why[240];
        std::snprintf(why, sizeof(why), "the forged scoop ran on the host: its check of %s was not enforced and the pile is gone",
                      CS::WhyName(want));
        Fail(why);
        return;
    }
    if (c.refused > g.counts0.refused) {
        if (c.refusedBy[static_cast<int>(want)] <= g.counts0.refusedBy[static_cast<int>(want)]) {
            std::string other;
            for (int i = 0; i < static_cast<int>(CS::Why::kCount); ++i)
                if (c.refusedBy[i] > g.counts0.refusedBy[i]) other = CS::WhyName(static_cast<CS::Why>(i));
            Fail(("the forged scoop was refused for another reason than " + std::string(CS::WhyName(want)) + ": " + other).c_str());
            return;
        }
        void* const pile = EL::LiveActorOfType(static_cast<EL::ElementId>(g.eid), EL::ElementType::Prop);
        if (!pile || !ue_wrap::prop::IsChipPile(pile)) {
            Fail("the forged scoop was refused and its pile is gone all the same");
            return;
        }
        UE_LOGI("[CHIPSCRAP] host: the forged ask was refused (%s) and the pile stands", CS::WhyName(want));
        Go(Step::WaitHeard);
        return;
    }
    if (Bound()) Invalid("the forged ask never reached the host's judge");
}

// The refusal is answered to the asker: the client says how many sounds the host's answer made it play.
void WaitHeard() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    std::string text;
    if (!PS::Peek(kSigSettled, text)) {
        if (Bound()) Invalid("the asker never said it heard the refusal cue");
        return;
    }
    const auto w = Words(text);
    const unsigned long sounds = w.size() >= 4 ? std::strtoul(w[3].c_str(), nullptr, 10) : 0;
    char why[240];
    std::snprintf(why, sizeof(why),
                  "host: the forged ask was refused for %s, the pile stands and the asker heard %lu refusal sound(s)",
                  CS::WhyName(WantedWhy()), sounds);
    Decide(Tag(), kPass, "%s", why);
    Go(Step::Done);
}
// The client is about to swing: the pile it names, this peer's own copy of it and the counts round it.
void WaitSwing(coop::net::Session& s) {
    if (EndedByPeer()) {   // the client's own INVALID ends this wait
        Go(Step::Done);
        return;
    }
    // The bound begins when a client is in its world and is the sum of the client's phases (kFirstWaitMs): its walk, its hand
    // and aim, and its wait for the shovel's announce. A phase that fails the client ends with a word of its own, so the bound
    // is for a client that died silent.
    if (!g.clockOn) {
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) g.clockOn = g.clockOn || s.IsSlotWorldReady(slot);
        if (!g.clockOn) return;
        g.stepMs = Now();
    }
    std::string text;
    if (!PS::Peek(kSigSwing, text)) {
        if (Now() - g.stepMs > kFirstWaitMs) Invalid("the client never swung");
        return;
    }
    const auto w = Words(text);
    g.eid = w.empty() ? 0u : static_cast<uint32_t>(std::strtoul(w[0].c_str(), nullptr, 10));
    void* const pile = g.eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(g.eid), EL::ElementType::Prop) : nullptr;
    const int type = pile && ue_wrap::prop::IsChipPile(pile) ? ChipTypeOf(pile) : -1;
    if (type < 0 || !E::TryGetActorLocation(pile, g.spot)) {
        Invalid("the client's pile is not a live chip pile with a readable chip type here");
        return;
    }
    g.expectScrap = type == kChipTypeNone ? 0 : 1;
    g.before = TakeHood(g.spot);
    g.counts0 = CS::GetCounts();
    g.sounds0 = SoundsRouted();
    if (Forges(ArmOf())) {   // a forged ask: the client says nothing more, the host judges the counts of its own judge
        UE_LOGI("[CHIPSCRAP] host: the client forges its ask for the pile eid=%u (arm %s)", g.eid, Tag());
        if (ArmOf() == Arm::ForgeGone && !DestroyOtherPile(pile)) return;
        if (ArmOf() != Arm::ForgeGone) PS::Mark(kSigArmed, "1");   // the counts are taken: the ask may follow (forge_gone's word is its eid)
        Go(Step::WaitForge);
        return;
    }
    UE_LOGI("[CHIPSCRAP] host: the client's pile eid=%u (chip type %d) at (%.0f,%.0f,%.0f); round it %s; the scoop %s a scrap",
            g.eid, type, g.spot.X, g.spot.Y, g.spot.Z, HoodWords(g.before).c_str(),
            g.expectScrap ? "mints" : "mints no");
    Go(Step::WaitResult);
}

// The scoop's first event: the host's decision on the ask, or the client's word that no ask was sent.
void WaitResult() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    const CS::Counts c = CS::GetCounts();
    if (c.refused > g.counts0.refused) {
        const Hood now = TakeHood(g.spot);
        char why[260];
        std::snprintf(why, sizeof(why),
                      "host: the ask for the client's scoop was refused, so the pile stands on the host (%s, it had %s) and "
                      "no scrap was born: the scoop did not happen",
                      HoodWords(now).c_str(), HoodWords(g.before).c_str());
        Decide(Tag(), kFail, "%s", why);
        Go(Step::Done);
        return;
    }
    if (c.ran > g.counts0.ran) {
        Go(Step::WaitEffects);
        return;
    }
    std::string text;
    if (PS::Peek(kSigClient, text)) {
        const auto w = Words(text);
        Hood theirs;
        if (w.size() >= 5 && ParseHood(w, 2, theirs) && w[0] == "0") {
            const Hood now = TakeHood(g.spot);
            if (w[1] != "1") {
                Invalid("the client's swing ended with no ask and no scoop of its own copy");
                return;
            }
            char why[260];
            std::snprintf(why, sizeof(why),
                          "host: the client scoop ran on its own copy and sent no ask: the client counts %s, the host %s "
                          "(it had %s)",
                          HoodWords(theirs).c_str(), HoodWords(now).c_str(), HoodWords(g.before).c_str());
            Decide(Tag(), kFail, "%s", why);
            Go(Step::Done);
            return;
        }
    }
    if (Bound()) Invalid("no ask reached the host and the client never said its swing ended");
}

// The host ran the scoop: its own counts show the pile gone and the scrap born once, and its dig sound went to the asker.
void WaitEffects() {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    const Hood now = TakeHood(g.spot);
    const bool piled = g.before.piles >= 1 && now.piles == g.before.piles - 1;
    const bool scrapped = now.props == g.before.props + static_cast<uint32_t>(g.expectScrap);
    if (!piled || !scrapped) {
        if (Bound()) {
            char why[260];
            std::snprintf(why, sizeof(why),
                          "the host ran the scoop but its counts never showed it: %s, it had %s, the scoop mints %d scrap",
                          HoodWords(now).c_str(), HoodWords(g.before).c_str(), g.expectScrap);
            Invalid(why);
        }
        return;
    }
    // The body's sound calls ended with its run (a routed one is sent inside the call), so a count of none here cannot
    // change: the verdict is decided. Whether the sound arrived is the client's word, which it waits for.
    const uint64_t routed = SoundsRouted() - g.sounds0;
    if (routed < 1) {
        Fail("the scoop ran and its dig sound was routed to no one: the asker heard no dig");
        return;
    }
    g.effect = now;
    PS::Mark(kSigHost, HoodText(now));
    UE_LOGI("[CHIPSCRAP] host: the scoop ran -- %s (it had %s), %llu dig sound(s) routed to the asker", HoodWords(now).c_str(),
            HoodWords(g.before).c_str(), static_cast<unsigned long long>(routed));
    Go(Step::WaitSettled);
}

// The client says its counts equal the host's and how many dig sounds it played.
void WaitSettled(coop::net::Session& s) {
    if (EndedByPeer()) {
        Go(Step::Done);
        return;
    }
    std::string text;
    if (!PS::Peek(kSigSettled, text)) {
        if (Bound()) Invalid("the client never settled to the host's counts");
        return;
    }
    const auto w = Words(text);
    Hood theirs;
    if (w.size() < 4 || !ParseHood(w, 0, theirs)) {
        Invalid("the client's settled word did not parse");
        return;
    }
    const unsigned long sounds = std::strtoul(w[3].c_str(), nullptr, 10);
    if (theirs != g.effect) {
        char why[260];
        std::snprintf(why, sizeof(why), "host: the client counts %s and the host %s", HoodWords(theirs).c_str(),
                      HoodWords(g.effect).c_str());
        Decide(Tag(), kFail, "%s", why);
        Go(Step::Done);
        return;
    }
    Decide(Tag(), kPass,
           "host: the pile is gone and its scrap born %d time(s) on both peers (%s, it had %s), the asker played %lu dig "
           "sound(s)", g.expectScrap, HoodWords(g.effect).c_str(), HoodWords(g.before).c_str(), sounds);
    Go(Step::Greet);
    // A slot already in the world is not a joiner: only a later world-ready edge is.
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) g.ready[static_cast<size_t>(slot)] = s.IsSlotWorldReady(slot);
}

// After the pass, a client's world-ready edge is a joiner: it is told the place and this peer's counts.
void Greet(coop::net::Session& s) {
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        const bool up = s.IsSlotWorldReady(slot);
        const bool edge = up && !g.ready[static_cast<size_t>(slot)];
        g.ready[static_cast<size_t>(slot)] = up;
        if (!edge) continue;
        g.word = TakeHood(g.spot);
        char text[160];
        std::snprintf(text, sizeof(text), "%.1f %.1f %.1f %s", g.spot.X, g.spot.Y, g.spot.Z, HoodText(g.word).c_str());
        PS::Mark(kSigWord, text);
        UE_LOGI("[CHIPSCRAP] host: slot %d came in after the scoop -- told it the place; the host counts %s", slot,
                HoodWords(g.word).c_str());
        Go(Step::WaitJoined);
        return;
    }
}

void WaitJoined() {
    std::string text;
    if (!PS::Peek(kSigJoined, text)) {
        if (Bound()) {
            Decide(kJoinTag, kInvalid, "the joiner never answered the host's word");
            Go(Step::Done);
        }
        return;
    }
    const auto w = Words(text);
    Hood theirs;
    if (!ParseHood(w, 0, theirs)) {
        Decide(kJoinTag, kInvalid, "the joiner's word did not parse");
        Go(Step::Done);
        return;
    }
    if (theirs != g.word) {
        char why[260];
        std::snprintf(why, sizeof(why), "the joiner counts %s and the host %s round the scooped pile",
                      HoodWords(theirs).c_str(), HoodWords(g.word).c_str());
        Decide(kJoinTag, kFail, "%s", why);
    } else {
        Decide(kJoinTag, kPass, "the joiner counts what the host does round the scooped pile (%s)", HoodWords(g.word).c_str());
    }
    Go(Step::Done);
}

}  // namespace

void HostTick(coop::net::Session& s) {
    switch (g.step) {
    case Step::WaitSwing: WaitSwing(s); return;
    case Step::WaitResult: WaitResult(); return;
    case Step::WaitEffects: WaitEffects(); return;
    case Step::WaitSettled: WaitSettled(s); return;
    case Step::Greet: Greet(s); return;
    case Step::WaitJoined: WaitJoined(); return;
    case Step::WaitForge: WaitForge(); return;
    case Step::WaitHeard: WaitHeard(); return;
    case Step::Done: return;
    }
}

void HostOnDisconnect() {
    // The joiner's life follows a pass; before one, the run is over and its words are not read again.
    if (g.step == Step::Greet || g.step == Step::WaitJoined) {
        g.ready = {};
        if (g.step == Step::WaitJoined) Go(Step::Greet);
        return;
    }
    g.step = Step::Done;
}

}  // namespace coop::dev::chipscrap_drill::detail
