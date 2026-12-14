// coop/dev/arir_drill.cpp -- see coop/dev/arir_drill.h. The host's fixture and verdict, the client's walk and reports.
//
// Every verdict is decided by an event: the lane's own count at the moment the follower's forceDrop or punch is judged, or a
// word the other peer sent behind the lane's messages on the one ordered stream. A bound only says INVALID.

#include "coop/dev/arir_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/arir_feed.h"
#include "coop/creatures/npc_montage_relay.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/event_trigger.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/player_hit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace coop::dev::arir_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace AF = coop::arir_feed;
namespace MR = coop::npc_montage_relay;

constexpr const char* kTag = "arir";
constexpr DM::Tag kMark = DM::Tag::kArir;
// The words. Control words are small; the host's follower word is kData | its element id.
constexpr uint32_t kEnded = 1;      // either peer: it said its verdict, the other stops
constexpr uint32_t kReady = 2;      // client to host: it holds a food and stands on the pad
constexpr uint32_t kTaken = 3;      // host to client: the follower took the food by its take branch
constexpr uint32_t kMontage = 4;    // host to client: the follower started a montage after the take (sent, or with the red not)
constexpr uint32_t kAte = 5;        // client to host: the host's word emptied this client's hand
constexpr uint32_t kPlayed = 6;     // client to host: the follower's montage played on its copy
constexpr uint32_t kNotPlayed = 7;  // client to host: it did not
constexpr uint32_t kCopyRan = 8;    // client to host: the follower copy took this client's food or hit it on its own
constexpr uint32_t kCopyHeld = 9;   // client to host: the host's slap of the emptied hand landed, the copy's own refused
constexpr uint32_t kOwnMontage = 10;  // client to host: a creature copy here played a montage its own graph started
constexpr uint32_t kData = 0x80000000u;

constexpr const wchar_t* kFollowerClass = L"npc_arirFollower_C";
constexpr const wchar_t* kFoodBase = L"prop_food_C";
const ue_wrap::FVector kPad{-750.f, 3460.f, 6240.f};   // the act drill's flat pad, 29 m from the rig save's host
constexpr float kPadReachCm = 150.f;
constexpr float kSetDownCm = 400.f;    // the follower is set down this far past the puppet, away from the host
constexpr int kWalkDeadlineS = 150;
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kWalkBoundMs = static_cast<uint64_t>(kWalkDeadlineS) * 1000 + 30000;

enum class Step { Start, Walk, WaitFollower, WaitCopy, Watch, WaitSlap, Done };

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false;
Step g_step = Step::Start;
uint64_t g_stepAt = 0;
uint32_t g_markBase = 0, g_eid = 0, g_hits0 = 0;
bool g_taken = false, g_montageSaid = false, g_ateSaid = false;
AF::Counters g_feed0;
MR::Counters g_relay0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::arir_drill) == "take";
    return on;
}

uint64_t Now() { return ::GetTickCount64(); }

void Go(Step s) {
    g_step = s;
    g_stepAt = Now();
}

void Fact(const char* fmt, ...) {
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[ARIR-DRILL] [%c] %s", g_session && g_session->role() == coop::net::Role::Host ? 'H' : 'C', buf);
}

void End(RV::Outcome outcome, const char* why) {
    RV::Say(kTag, outcome, "%s", why);
    if (g_session) DM::Send(*g_session, kMark, kEnded);
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_ended = true;
}

bool Late(uint64_t boundMs, const char* why) {
    if (Now() - g_stepAt <= boundMs) return false;
    End(RV::Outcome::Invalid, why);
    return true;
}

bool PeerSaid(uint32_t word) {
    const uint32_t n = DM::Count(kMark) - g_markBase;
    for (uint32_t k = 0; k < n; ++k)
        if (DM::TokenAt(kMark, g_markBase + k) == word) return true;
    return false;
}

uint32_t PeerData() {
    const uint32_t n = DM::Count(kMark) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t w = DM::TokenAt(kMark, g_markBase + k);
        if (w & kData) return w & ~kData;
    }
    return 0;
}

void* Puppet1() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const body = rp ? rp->actor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

void* FirstFollower() {
    void* const base = ue_wrap::object_index::IsSeeded() ? ue_wrap::object_index::ClassByName(kFollowerClass) : nullptr;
    void* found = nullptr;
    if (base)
        ue_wrap::object_index::ForEachInstanceOfKind(base, [](void* ctx, void* o, int32_t) {
            void*& f = *static_cast<void**>(ctx);
            if (!f && o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) f = o;
        }, &found);
    return found;
}

int Flag(void* o, const wchar_t* name) {
    const int32_t off = o ? R::FindPropertyOffset(R::ClassOf(o), name) : -1;
    return off >= 0 ? (*(static_cast<uint8_t*>(o) + off) != 0 ? 1 : 0) : -1;
}

// HOST: the arirFollower event, once slot 1 stands on the pad with a food its hand lane announced.
void HostStart() {
    if (!Puppet1() || !PeerSaid(kReady)) return;
    static bool s_readySeen = false;
    if (!s_readySeen) {
        s_readySeen = true;
        Go(Step::Start);   // the bound on the hand lane runs from the client's word
    }
    if (!coop::hand_item::HeldClassIsA(1, kFoodBase)) {
        Late(kBoundMs, "slot 1 said it holds a food, and the host's hand lane never showed one");
        return;
    }
    g_feed0 = AF::GetCounters();   // the follower may reach slot 1 within a frame of its birth
    g_relay0 = MR::GetCounters();
    bool ran = false;
    for (const auto& ev : coop::dev::event_trigger::Events())
        if (std::strcmp(ev.name, "arirFollower") == 0) ran = coop::dev::event_trigger::Trigger(ev);
    if (!ran) return End(RV::Outcome::Invalid, "the arirFollower event did not run");
    Fact("slot 1 holds %ls on the pad; the arirFollower event runs", coop::hand_item::HeldClass(1).c_str());
    Go(Step::WaitFollower);
}

// HOST: the event's follower set down past the puppet, away from the host, and told to follow the puppet.
void HostPlaceFollower() {
    void* const f = FirstFollower();
    void* const puppet = Puppet1();
    void* const me = coop::players::Registry::Get().Local();
    if (!f || !puppet || !me) {
        Late(kBoundMs, "the arirFollower event made no follower");
        return;
    }
    ue_wrap::FVector p{}, h{};
    if (!E::TryGetActorLocation(puppet, p) || !E::TryGetActorLocation(me, h)) return;
    float dx = p.X - h.X, dy = p.Y - h.Y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1000.f) return End(RV::Outcome::Invalid, "slot 1's puppet stands within 10 m of the host");
    dx /= len;
    dy /= len;
    const ue_wrap::FVector at{p.X + dx * kSetDownCm, p.Y + dy * kSetDownCm, p.Z + 50.f};
    // The npc lane enrols the event's follower after its spawn returns: it is set down once it is an element.
    g_eid = EL::Registry::Get().EidForActor(f);
    if (g_eid == 0 || g_eid >= kData) {
        Late(kBoundMs, "the follower never became an element of the npc lane");
        return;
    }
    const int32_t targetOff = R::FindPropertyOffset(R::ClassOf(f), L"specificTarget");
    if (targetOff < 0) return End(RV::Outcome::Invalid, "the follower has no specificTarget");
    if (!E::TeleportTo(f, at, ue_wrap::FRotator{})) return End(RV::Outcome::Invalid, "the follower could not be set down");
    *reinterpret_cast<void**>(static_cast<char*>(f) + targetOff) = puppet;
    DM::Send(*g_session, kMark, kData | g_eid);
    Fact("the follower (eid %u) set down %.0f cm past slot 1's puppet, following it", g_eid, kSetDownCm);
    Go(Step::Watch);
}

// HOST: the verdict, at the lane's count or the client's word.
void HostWatch() {
    const AF::Counters& c = AF::GetCounters();
    if (c.punchFeeds > g_feed0.punchFeeds)
        return End(RV::Outcome::Fail, "the follower punched slot 1's puppet while it held a food: the punch became the feed, "
                                      "and the slap's run follows");
    if (PeerSaid(kCopyRan)) return End(RV::Outcome::Fail, "slot 1's follower copy took its food or hit it on its own");
    if (PeerSaid(kNotPlayed)) return End(RV::Outcome::Fail, "the follower's montage did not play on slot 1's copy");
    if (PeerSaid(kOwnMontage)) return End(RV::Outcome::Fail, "a creature copy on slot 1 played a montage of its own");
    if (!g_taken && c.takes > g_feed0.takes) {
        g_taken = true;
        g_relay0 = MR::GetCounters();   // the montage judged is one the follower starts after the take, on a copy that stands
        DM::Send(*g_session, kMark, kTaken);
        Fact("the follower took slot 1's food by its take branch (slapped %d)", Flag(FirstFollower(), L"slapped"));
    }
    if (g_taken && !g_montageSaid && MR::GetCounters().seen > g_relay0.seen) {
        g_montageSaid = true;
        DM::Send(*g_session, kMark, kMontage);
        Fact("the follower started a montage after the take (sent %u of %u read)", MR::GetCounters().sent - g_relay0.sent,
             MR::GetCounters().seen - g_relay0.seen);
    }
    if (g_taken && PeerSaid(kAte) && PeerSaid(kPlayed) && PeerSaid(kCopyHeld))
        return End(RV::Outcome::Pass, "the follower took slot 1's food by its take branch, the client's hand was emptied by "
                                      "the host's word, its montage played on the copy, and the copy's own hit was refused "
                                      "where the host's slap landed");
    if (PeerSaid(kEnded)) {
        Fact("slot 1 said its verdict -- this one stops");
        g_ended = true;
        return;
    }
    Late(kBoundMs, g_taken ? "the client's reports did not come" : "the follower never reached slot 1's food");
}

void HostTick() {
    switch (g_step) {
    case Step::Start: return HostStart();
    case Step::WaitFollower: return HostPlaceFollower();
    case Step::Watch: return HostWatch();
    default: return;
    }
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// CLIENT (slot 1): a food in hand, the director's walk to the pad, then its reports of what the host's follower did.
void ClientTick() {
    if (coop::players::Registry::Get().LocalPeerId() != 1) return;
    if (PeerSaid(kEnded)) {
        Fact("the host said its verdict -- this one stops");
        g_ended = true;
        if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
        return;
    }
    const AF::Counters& c = AF::GetCounters();
    if ((g_step == Step::WaitCopy || g_step == Step::Watch || g_step == Step::WaitSlap) &&
        MR::GetCounters().ownRan > g_relay0.ownRan) {
        DM::Send(*g_session, kMark, kOwnMontage);
        return End(RV::Outcome::Fail, "a creature copy here played a montage of its own");
    }
    switch (g_step) {
    case Step::Start:
        if (!MayStart()) return;
        g_walk = coop::director::StartBackgroundWalk(kPad, kPadReachCm, kWalkDeadlineS);
        if (!g_walk) return End(RV::Outcome::Invalid, "the walk to the pad did not start");
        Fact("walking to the pad by the director");
        return Go(Step::Walk);
    case Step::Walk:
        if (g_walk->state.load() == 2) return End(RV::Outcome::Invalid, "the walk to the pad did not arrive");
        if (g_walk->state.load() != 1) {
            Late(kWalkBoundMs, "the walk to the pad did not end");
            return;
        }
        // The food goes into the hand at the pad: the director's walk empties the hand it starts with.
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"shrimp", L"prop_food_shrimp_C"))
            return End(RV::Outcome::Invalid, "the shrimp pack did not go into this client's hand");
        g_feed0 = c;
        g_relay0 = MR::GetCounters();
        g_hits0 = coop::player_hit::AppliedCount();
        DM::Send(*g_session, kMark, kReady);
        {
            ue_wrap::FVector at{};
            void* const me = coop::players::Registry::Get().Local();
            if (me) E::TryGetActorLocation(me, at);
            Fact("on the pad at (%.0f, %.0f, %.0f) with a shrimp pack in hand; told the host", at.X, at.Y, at.Z);
        }
        return Go(Step::WaitFollower);
    case Step::WaitFollower:
        if ((g_eid = PeerData()) != 0) {
            Fact("the host's follower is eid %u", g_eid);
            return Go(Step::WaitCopy);
        }
        Late(kBoundMs * 2, "the host named no follower");
        return;
    case Step::WaitCopy:
        if (EL::LiveActorOfType(static_cast<EL::ElementId>(g_eid), EL::ElementType::Npc)) {
            Fact("this client's copy of the follower stands");
            return Go(Step::Watch);
        }
        Late(kBoundMs, "the follower's copy never stood here");
        return;
    case Step::Watch:
        if (c.copyDropsRun > g_feed0.copyDropsRun || c.copyHitsRun > g_feed0.copyHitsRun) {
            DM::Send(*g_session, kMark, kCopyRan);
            return End(RV::Outcome::Fail, "the follower copy took this client's food or hit it on its own");
        }
        if (!g_ateSaid && c.ate > g_feed0.ate) {
            g_ateSaid = true;
            DM::Send(*g_session, kMark, kAte);
            Fact("the host's word emptied this client's hand");
        }
        if (PeerSaid(kMontage)) {
            const MR::Counters& m = MR::GetCounters();
            const bool played = m.played > g_relay0.played && m.lastPlayedEid == g_eid;
            DM::Send(*g_session, kMark, played ? kPlayed : kNotPlayed);
            Fact("the host's follower started a montage; this copy played %u of the host's starts (last eid %u)",
                 m.played - g_relay0.played, m.lastPlayedEid);
            return Go(Step::WaitSlap);
        }
        Late(kBoundMs, "the host's follower never reached this client");
        return;
    case Step::WaitSlap:
        // The emptied hand is slapped next, as in single player: the host's slap lands here as a PlayerHit, and the copy's
        // own hit on this player, which its graph makes too, must have been refused by then.
        if (c.copyHitsRun > g_feed0.copyHitsRun || c.copyDropsRun > g_feed0.copyDropsRun) {
            DM::Send(*g_session, kMark, kCopyRan);
            return End(RV::Outcome::Fail, "the follower copy hit this client on its own");
        }
        if (coop::player_hit::AppliedCount() > g_hits0) {
            DM::Send(*g_session, kMark, kCopyHeld);
            Fact("the host's slap landed; the copy's own calls refused %u, run 0; its own montages refused %u, run 0",
                 c.copyRefused - g_feed0.copyRefused, MR::GetCounters().ownRefused - g_relay0.ownRefused);
            return Go(Step::Done);
        }
        Late(kBoundMs, "the host's slap of the emptied hand never landed");
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(kMark);
        Go(Step::Start);
    }
    if (g_ended || !session->connected()) return;
    if (session->role() == coop::net::Role::Host) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (!On()) return;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_ended = g_taken = g_montageSaid = g_ateSaid = false;
    g_eid = 0;
    g_markBase = DM::Count(kMark);
    Go(Step::Start);
}

}  // namespace coop::dev::arir_drill
