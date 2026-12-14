// coop/dev/detector_drill.cpp -- see coop/dev/detector_drill.h.

#include "coop/dev/detector_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/detector_sync.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/metal_detector.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_item.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace coop::dev::detector_drill {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace MD = ue_wrap::metal_detector;
namespace D  = ue_wrap::dirthole_item;
namespace DM = coop::dev::drill_marker;
namespace DS = coop::detector_sync;
namespace RV = coop::rig_verdict;

UE_FACT_FN(kRowCheck, "dev.detector_drill", L"comp_metalDetector_C", L"checkRadius", Declared);
constexpr int kTag = 0x4D444452;   // 'MDDR'
constexpr const char* kHead = "[DETECTOR-DRILL] ";
constexpr uint32_t kChecks = 12;                   // the client's asks that end its run
constexpr auto kBound = std::chrono::seconds(240); // INVALID bound of a phase: an event that did not come
constexpr float kFloorCm = 90.f;                   // a body's root over the floor it stands on
constexpr float kLookCm = 200.f;                   // the client looks at the floor this far ahead of its body (+X)
constexpr float kMoundCm = 600.f;                  // the host's mound this far ahead of its body of the client (+X)
constexpr float kFarCm = 5000.f;                   // the forged ask's aim from the client's body: beyond the host's reach

// The marker words. A token is its word in bits 28-30 and two 12-bit counts; bit 31 says the client cannot run.
enum Word : uint32_t { kGo = 1, kAsked = 2, kAnswered = 3, kWritten = 4 };
constexpr uint32_t kCannotRun = 0x80000000u;
uint32_t Token(Word w, uint32_t a, uint32_t b) { return (static_cast<uint32_t>(w) << 28) | ((a & 0xFFFu) << 12) | (b & 0xFFFu); }
Word WordOf(uint32_t t) { return static_cast<Word>((t >> 28) & 7u); }
uint32_t HiOf(uint32_t t) { return (t >> 12) & 0xFFFu; }
uint32_t LoOf(uint32_t t) { return t & 0xFFFu; }

// The last marker of word `w` received, by its index: false when none came.
bool Received(Word w, uint32_t& token) {
    const uint32_t n = DM::Count(DM::Tag::kDetector);
    for (uint32_t i = n; i-- > 0;) {
        const uint32_t t = DM::TokenAt(DM::Tag::kDetector, i);
        if (t & kCannotRun) { token = t; return true; }
        if (WordOf(t) == w) { token = t; return true; }
    }
    return false;
}

enum class Arm : uint8_t { Off, Pulse, Forged };

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::detector_drill);
        return v == "pulse" ? Arm::Pulse : v == "forged" ? Arm::Forged : Arm::Off;
    }();
    return arm;
}

const char* ArmName() { return CurrentArm() == Arm::Forged ? "forged" : "pulse"; }

using Clock = std::chrono::steady_clock;
bool g_ended = false;
bool g_started = false;
Clock::time_point g_since{};

bool Over() { return Clock::now() - g_since > kBound; }

// ---- the client ---------------------------------------------------------------------------------

// This player's own detector's checks whose body ran here, counted by this drill's own watch (the lane's PRE cancels every
// one; detector_ask_off lets them run), and of them the ones that found an item in this client's own world.
uint32_t g_ownRan = 0, g_ownFound = 0;
bool g_watched = false;
bool g_running = false, g_askedSent = false;
ue_wrap::FVector g_lookAt{};

void OnCheckPost(const sg::Call& c) {
    if (c.tag != kTag || !c.object || R::OuterOf(c.object) != coop::players::Registry::Get().Local()) return;
    ++g_ownRan;
    MD::Check chk;
    if (MD::ReadCheck(c.object, chk) && chk.found) ++g_ownFound;
}

bool WorldUp() {
    return coop::players::Registry::Get().Local() && coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// The client cannot run its half: said to the host, which ends INVALID at once.
void CannotRun(N::Session& s, const char* why) {
    g_ended = true;
    UE_LOGW("%sthe client cannot run the drill: %s", kHead, why);
    DM::Send(s, DM::Tag::kDetector, kCannotRun);
}

// The forged arm's two messages, sent through the lane's own encoders: an ask whose aim stands 50 m from this player's body,
// and a found check of this client's own, which a client never sends since its checks are the host's.
bool SendForged(N::Session& s, const ue_wrap::FVector& me) {
    N::DetectorPulsePayload ask{};
    if (!DS::EncodeAsk(ue_wrap::FVector{me.X + kFarCm, me.Y, me.Z}, ue_wrap::FVector{0.f, 0.f, -1.f}, true, ask)) return false;
    MD::Check check;
    check.found = true;
    check.hit = ue_wrap::FVector{me.X + kLookCm, me.Y, me.Z - kFloorCm};
    check.normal = ue_wrap::FVector{0.f, 0.f, 1.f};
    check.powr = 200.f / 255.f;
    N::DetectorPulsePayload own{};
    DS::EncodeCheck(check, own);
    return s.SendReliable(N::ReliableKind::DetectorPulse, &ask, sizeof(ask)) &&
           s.SendReliable(N::ReliableKind::DetectorPulse, &own, sizeof(own));
}

// The camera held on the floor ahead, as the director turns a drill's view: the worn detector aims where the player looks.
void HoldAim(void* me) {
    void* const ctrl = me ? E::GetController(me) : nullptr;
    if (ctrl) E::SetControlRotation(ctrl, coop::director::LookAt(E::GetCameraLocation(), g_lookAt));
}

void ClientTick(N::Session& s) {
    if (g_ended || !WorldUp()) return;
    void* const me = coop::players::Registry::Get().Local();
    uint32_t token = 0;
    if (!g_started) {
        // The host's go: its body of this player is up and its mound is placed (the host's own bound ends the run when it
        // never comes).
        if (!Received(kGo, token)) return;
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(me, at)) return CannotRun(s, "this player's place did not read");
        g_lookAt = ue_wrap::FVector{at.X + kLookCm, at.Y, at.Z - kFloorCm};
        g_started = true;
        g_since = Clock::now();
        UE_LOGI("%sarmed on the client, arm %s: the host has this player's body; looking at %.0f %.0f %.0f", kHead, ArmName(),
                g_lookAt.X, g_lookAt.Y, g_lookAt.Z);
    }
    if (!g_watched) {
        g_watched = sg::WatchName(kRowCheck, kTag, nullptr, &OnCheckPost);
        if (!g_watched) CannotRun(s, "the drill's watch on the detector's check was refused");
        return;
    }
    void* const comp = MD::PlayerComponent(me);
    if (g_askedSent) {
        // The host's word behind its answers: every answer it sent has landed, so this client's counts are whole.
        if (!Received(kAnswered, token)) {
            if (Over()) CannotRun(s, "the host's answered word did not come");
            return;
        }
        const DS::Counts c = DS::Stats();
        g_ended = true;
        UE_LOGI("%sthe client wrote %u of the host's answers (%u found)", kHead, c.ownApplied, c.ownFound);
        DM::Send(s, DM::Tag::kDetector, Token(kWritten, c.ownFound, c.ownApplied));
        return;
    }
    if (!g_running) {
        if (!comp) {
            if (Over()) CannotRun(s, "this player has no live metal detector component");
            return;
        }
        HoldAim(me);
        if (!MD::SetActive(comp, true)) return CannotRun(s, "activateDetector did not run");
        g_running = true;
        g_since = Clock::now();
        UE_LOGI("%sthe client's own detector is on", kHead);
        return;
    }
    HoldAim(me);
    const uint32_t asked = DS::Stats().asked;
    // A body that ran here is the known FAIL: the run stops at once and the host says it.
    if (g_ownRan == 0 && asked < kChecks) {
        if (Over()) {
            if (comp) MD::SetActive(comp, false);
            CannotRun(s, "no twelve checks were asked: the detector does not tick or the watch is not live");
        }
        return;
    }
    if (comp) MD::SetActive(comp, false);
    if (g_ownRan == 0 && CurrentArm() == Arm::Forged) {
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(me, at) || !SendForged(s, at)) return CannotRun(s, "the forged messages were not sent");
    }
    g_askedSent = true;
    g_since = Clock::now();
    UE_LOGI("%sthe client asked %u checks; %u of its own ran here (%u found)%s; the marker follows", kHead, asked, g_ownRan,
            g_ownFound, CurrentArm() == Arm::Forged && g_ownRan == 0 ? "; a far ask and an own check forged" : "");
    DM::Send(s, DM::Tag::kDetector, Token(kAsked, g_ownRan, asked));
}

// ---- the host -----------------------------------------------------------------------------------

// Slot 1's body on this host once it took a pose: the reach of its asks is measured from it, and its worn detector is checked.
void* ClientBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    void* const body = rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

bool g_goSent = false, g_answeredSent = false;
uint32_t g_asked = 0;

void Invalid(const char* why) {
    g_ended = true;
    RV::Say("detector", RV::Outcome::Invalid, "arm %s: %s within %lld s", ArmName(), why, static_cast<long long>(kBound.count()));
}

// A mound ahead of the client's body, made as the game makes one: the host's world holds it, and the client's ask finds it
// only by the host's check.
bool PlaceMound(void* body) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(body, at)) return false;
    D::Mound m;
    m.cls = 0;
    m.at = ue_wrap::FVector{at.X + kMoundCm, at.Y, at.Z - kFloorCm};
    m.name = L"crowbar";
    m.time = 3600.f;
    void* const mound = D::Spawn(m);
    if (mound) UE_LOGI("%sthe host's mound is at %.0f %.0f %.0f, %.0f cm ahead of the client", kHead, m.at.X, m.at.Y, m.at.Z, kMoundCm);
    return mound != nullptr;
}

void Judge(uint32_t asked, uint32_t written, uint32_t foundWritten) {
    g_ended = true;
    const DS::Counts c = DS::Stats();
    const uint32_t refused = c.refusedNotReady + c.refusedDead + c.refusedRate + c.refusedNotAsk + c.refusedNoBody + c.refusedReach +
                             c.refusedNoDetector;
    if (CurrentArm() == Arm::Forged) {
        if (c.refusedReach < 1 || c.refusedNotAsk < 1 || written != asked + 2 || c.shown != 0) {
            RV::Say("detector", RV::Outcome::Fail,
                    "arm forged: the host refused %u far asks (want 1) and %u own checks (want 1), showed %u pulses (want 0); the "
                    "client wrote %u answers of %u asks (want the asks and the two refusals)",
                    c.refusedReach, c.refusedNotAsk, c.shown, written, asked);
            return;
        }
        RV::Say("detector", RV::Outcome::Pass,
                "arm forged: the far ask and the own check refused and answered empty; %u asks answered, %u written", c.answered,
                written);
        return;
    }
    if (c.answered < asked || written != asked || refused != 0) {
        RV::Say("detector", RV::Outcome::Fail,
                "arm pulse: the client asked %u checks, the host answered %u and refused %u, the client wrote %u (want every ask "
                "answered and written)",
                asked, c.answered, refused, written);
        return;
    }
    if (c.answeredFound < 1) {
        RV::Say("detector", RV::Outcome::Invalid, "arm pulse: the host's checks found no item -- the mound is not before the client's aim");
        return;
    }
    if (foundWritten < 1) {
        RV::Say("detector", RV::Outcome::Fail, "arm pulse: the host found the mound %u times and the client wrote none of them",
                c.answeredFound);
        return;
    }
    RV::Say("detector", RV::Outcome::Pass,
            "arm pulse: %u asks answered by the host's check (%u found), %u written (%u found), none ran on the client, beeps %u",
            c.answered, c.answeredFound, written, foundWritten, c.beeps);
}

void HostTick(N::Session& s) {
    if (g_ended) return;
    if (g_since == Clock::time_point{}) g_since = Clock::now();
    if (!g_goSent) {
        void* const body = ClientBody();
        if (!body) return Over() ? Invalid("the client's body did not take a pose on the host") : void();
        if (!g_started) {
            if (!PlaceMound(body)) return Invalid("the mound was not spawned");
            g_started = true;
        }
        // The client runs its detector from this marker on, so every ask it makes lands on a host that has its body.
        if (!DM::SendToSlot(s, 1, DM::Tag::kDetector, Token(kGo, 0, 0)))
            return Over() ? Invalid("the go marker could not be sent to the client") : void();
        g_goSent = true;
        g_since = Clock::now();
        UE_LOGI("%sarmed on the host, arm %s: the client's body is up", kHead, ArmName());
        return;
    }
    uint32_t token = 0;
    if (!g_answeredSent) {
        if (!Received(kAsked, token)) return Over() ? Invalid("no asked marker from the client") : void();
        if (token & kCannotRun) {
            g_ended = true;
            RV::Say("detector", RV::Outcome::Invalid, "arm %s: the client could not run its detector (see its log)", ArmName());
            return;
        }
        if (HiOf(token) != 0) {
            g_ended = true;
            RV::Say("detector", RV::Outcome::Fail, "arm %s: the client's own check ran %u times there (asked %u): its find was its own",
                    ArmName(), HiOf(token), LoOf(token));
            return;
        }
        g_asked = LoOf(token);
        const DS::Counts c = DS::Stats();
        // Behind every answer the host sent: the client counts what it wrote once this lands.
        if (!DM::SendToSlot(s, 1, DM::Tag::kDetector, Token(kAnswered, c.answered, c.refusalsAnswered)))
            return Over() ? Invalid("the answered marker could not be sent") : void();
        g_answeredSent = true;
        g_since = Clock::now();
        return;
    }
    if (!Received(kWritten, token)) return Over() ? Invalid("no written marker from the client") : void();
    if (token & kCannotRun) {
        g_ended = true;
        RV::Say("detector", RV::Outcome::Invalid, "arm %s: the client could not finish (see its log)", ArmName());
        return;
    }
    Judge(g_asked, LoOf(token), HiOf(token));
}

}  // namespace

void Tick(N::Session* session) {
    if (CurrentArm() == Arm::Off || g_ended || !session || !session->running() || !session->connected()) return;
    static const bool s_enabled = (DM::Enable(), true);
    (void)s_enabled;
    if (session->role() == N::Role::Host) HostTick(*session);
    else ClientTick(*session);
}

}  // namespace coop::dev::detector_drill
