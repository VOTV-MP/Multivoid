// coop/dev/door_drill_dent.cpp -- see coop/dev/door_drill_dent.h.

#include "coop/dev/door_drill_dent.h"
#include "coop/dev/door_drill_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/door_dent_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/door.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace coop::dev::door_drill_dent {
namespace {

namespace R  = ue_wrap::reflection;
namespace D  = ue_wrap::door;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;

// The host's close of the dent-swing arm ends on this edge, and its hit runs inside the edge's own POST. door_dent_sync
// watches the same edge to forget the door's dent; this watch is registered after that one (its Install runs at the
// session's start, this one at the arm's first tick) so the forget has run when the hit stores its dent, and does not
// drop the entry the hit just made.
UE_FACT_FN(kRowSwingEnd, "dev.door_drill_dent", nullptr, L"move__FinishedFunc", AnyClass);
constexpr int kTagSwingEnd = 0x44444531;  // 'DDE1'

constexpr float kHitDamage = 50.f;      // three of these open a door (door_drill's kHitDamage): one never does
constexpr float kMinDentCm = 5.f;       // under this on either leaf the hit measured nothing
constexpr float kWithinCm = 1.f;
constexpr int   kClientSlot = 1;
constexpr auto  kBound = std::chrono::seconds(30);
using Clock = std::chrono::steady_clock;

enum class Arm { Off, Dent, DentSwing, DentJoin };

Arm ArmOf() {
    static const Arm s = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::door_drill_arm);
        return v == "dent" ? Arm::Dent : v == "dent-swing" ? Arm::DentSwing : v == "dent-join" ? Arm::DentJoin : Arm::Off;
    }();
    return s;
}

const char* TagOf(Arm a) {
    return a == Arm::DentSwing ? "door-dent-swing" : a == Arm::DentJoin ? "door-dent-join" : "door-dent";
}

// ---- the door ----

void*    g_door = nullptr;
int32_t  g_doorIdx = 0;
Clock::time_point g_findNext{};

// The one door door_drill_door names, found by one walk of the object array each 250 ms until it is.
void* FindDoor() {
    if (g_door && R::IsLiveByIndex(g_door, g_doorIdx)) return g_door;
    g_door = nullptr;
    const auto now = Clock::now();
    if (now < g_findNext) return nullptr;
    g_findNext = now + std::chrono::milliseconds(250);
    const std::string narrow = coop::config::ResolveString(::coop::config_registry::rows::door_drill_door);
    const std::wstring want(narrow.begin(), narrow.end());
    if (want.empty() || !D::EnsureResolved()) return nullptr;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* o = R::ObjectAt(i);
        if (!o || !R::IsLive(o) || !D::IsDoor(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        if (R::ToString(R::NameOf(o)) != want) continue;
        g_door = o;
        g_doorIdx = R::InternalIndexOf(o);
        return g_door;
    }
    return nullptr;
}

// A leaf's X offset from rest, cm; false when the field does not resolve.
bool LeafX(void* door, const wchar_t* field, float& x) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(door), field);
    void* const comp = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(door) + off) : nullptr;
    if (!comp) return false;
    x = ue_wrap::engine::GetComponentRelativeLocation(comp).X;
    return true;
}

bool Leaves(void* door, float& r, float& l) { return LeafX(door, L"door_r_root", r) && LeafX(door, L"door_l_root", l); }

bool Moving(void* door) {
    bool m = false;
    return D::TryReadMoving(door, m) && m;
}

// The marker's token: the two leaves' X offsets, millimetres, as int16 each.
uint32_t Pack(float r, float l) {
    const auto mm = [](float cm) { return static_cast<uint16_t>(static_cast<int16_t>(std::lround(cm * 10.f))); };
    return (static_cast<uint32_t>(mm(r)) << 16) | mm(l);
}
void Unpack(uint32_t t, float& r, float& l) {
    r = static_cast<int16_t>(t >> 16) / 10.f;
    l = static_cast<int16_t>(t & 0xFFFFu) / 10.f;
}

void Invalid(Arm arm, const char* why) {
    UE_LOGW("[DOOR-DRILL] %s %s INVALID -- %s", door_drill::detail::Side(), TagOf(arm), why);
    RV::Say(TagOf(arm), RV::Outcome::Invalid, "%s", why);
}

// ---- the HOST ----

enum class Phase { Find, Stage, StageWait, Closing, Hit, Sent, Joined };
Phase g_phase = Phase::Find;
Clock::time_point g_phaseAt{};
bool g_swingWatched = false;
// Set by the session's own slot-departed event, never read off a peer's presence: the drill's tick does not run while no
// peer is connected, so a first life that left and a joiner that came before the next tick would read as one occupant.
bool g_left = false;

void OnSlotDeparted(int slot, const std::string&) {
    if (slot == kClientSlot) g_left = true;
}

void SetPhase(Phase p) {
    g_phase = p;
    g_phaseAt = Clock::now();
}

// The host cannot measure: INVALID, and no later leg runs (the join leg too).
void Abort(Arm arm, const char* why) {
    Invalid(arm, why);
    SetPhase(Phase::Joined);
}

bool DoHit(void* door) {
    void* const p = coop::players::Registry::Get().Local();
    return p && D::CallHit(door, p, kHitDamage);
}

// The dent-swing's hit, inside the rest edge of the host's own close (POST: the door is at rest, so addDamage runs).
void OnSwingEndPost(const sg::Call& call) {
    if (g_phase != Phase::Closing || !call.object || call.object != g_door) return;
    if (!DoHit(call.object)) return;
    SetPhase(Phase::Hit);
}

// The first life's marker goes to all (kDoorDent); the joiner's own, behind its snapshot, to its slot (kDoorDentJoin).
bool SendMarker(coop::net::Session& s, void* door, Arm arm, int slot) {
    float r = 0, l = 0;
    if (!Leaves(door, r, l)) return false;
    const uint32_t token = Pack(r, l);
    const bool ok = slot < 0 ? DM::Send(s, DM::Tag::kDoorDent, token)
                             : DM::SendToSlot(s, slot, DM::Tag::kDoorDentJoin, token);
    UE_LOGI("[DOOR-DRILL] host %s marker %s: leaves R.x %.1f L.x %.1f cm, sent=%d", TagOf(arm),
            slot < 0 ? "to all" : "to the joiner", r, l, ok ? 1 : 0);
    return ok;
}

void HostStage(Arm arm, void* door) {
    if (Moving(door)) return;
    bool open = false;
    if (!D::TryReadOpen(door, open)) return Abort(arm, "the door's open flag does not resolve");
    if (arm != Arm::DentSwing) {
        if (open) {
            D::CallDoorClose(door, true);
            SetPhase(Phase::StageWait);
        } else if (DoHit(door)) {
            SetPhase(Phase::Hit);
        }
        return;
    }
    if (!open) {
        D::CallDoorOpen(door, true);
        SetPhase(Phase::StageWait);
        return;
    }
    SetPhase(Phase::Closing);
    D::CallDoorClose(door, true);
    // The host's door snaps to rest in the same frame (its swing stopped, then the force-snap ends with the swing-end
    // function, whose POST hits), so its DoorState and dent leave together and reach a client copy that has just begun
    // its swing: the copy that lags the host by a whole swing. With equal swings on both sides the dent would reach a
    // copy at rest.
    D::StopSwing(door);
    D::ForceClose(door);
}

void HostHit(coop::net::Session& s, Arm arm, void* door) {
    float r = 0, l = 0;
    if (Moving(door) || !Leaves(door, r, l)) return Abort(arm, "the hit moved the door");
    UE_LOGI("[DOOR-DRILL] host %s hit of %.0f: leaves R.x %.1f L.x %.1f cm", TagOf(arm), kHitDamage, r, l);
    if (std::fabs(r) < kMinDentCm || std::fabs(l) < kMinDentCm)
        return Abort(arm, "the hit dented under 5 cm");
    SendMarker(s, door, arm, -1);
    SetPhase(arm == Arm::DentJoin ? Phase::Sent : Phase::Joined);  // only dent-join has a second life
}

// dent-join, after the first marker: the first life leaves, and the new client's snapshot is sent (the host's
// IsSlotWorldReady is set as the connect replay runs, so the dent replay is behind it), and the joiner's marker goes.
void HostJoin(coop::net::Session& s, Arm arm, void* door) {
    const bool here = s.HasPeerConn(kClientSlot);
    static bool saidLeft = false, saidLeftSet = false, saidHere = false, saidReady = false, saidBracket = false, saidWindow = false;
    if (!g_left) {
        if (!std::exchange(saidLeft, true))
            UE_LOGI("[DOOR-DRILL] host %s: join gate waits: g_left is false, no slot-departed event yet", TagOf(arm));
        return;
    }
    if (!std::exchange(saidLeftSet, true))
        UE_LOGI("[DOOR-DRILL] host %s: the first life left (slot-departed); waiting for the joiner's snapshot", TagOf(arm));
    // Each condition that holds the gate is said once, so a run with no marker in life 2 names the one that never held.
    const bool ready = here && s.IsSlotWorldReady(kClientSlot);
    const bool bracket = ready && coop::prop_snapshot::IsBracketClosed(kClientSlot);
    const bool window = bracket && coop::join_window_baseline::IsLateWindowOpen(kClientSlot);
    if (!here && !std::exchange(saidHere, true))
        UE_LOGI("[DOOR-DRILL] host %s: join gate waits: no client is in slot %d (HasPeerConn false)", TagOf(arm), kClientSlot);
    else if (here && !ready && !std::exchange(saidReady, true))
        UE_LOGI("[DOOR-DRILL] host %s: join gate waits: IsSlotWorldReady is false", TagOf(arm));
    else if (ready && !bracket && !std::exchange(saidBracket, true))
        UE_LOGI("[DOOR-DRILL] host %s: join gate waits: IsBracketClosed is false", TagOf(arm));
    else if (window && !std::exchange(saidWindow, true))
        UE_LOGI("[DOOR-DRILL] host %s: join gate waits: IsLateWindowOpen is true", TagOf(arm));
    if (!bracket || window) return;
    SendMarker(s, door, arm, kClientSlot);
    SetPhase(Phase::Joined);
}

void HostTick(coop::net::Session& s, Arm arm) {
    if (g_phase == Phase::Joined) return;
    if (g_phaseAt == Clock::time_point{}) g_phaseAt = Clock::now();
    void* const door = FindDoor();
    if (g_phase == Phase::Find) {
        if (!door) {
            if (Clock::now() - g_phaseAt > kBound) Abort(arm, "door_drill_door names no door in this world");
            return;
        }
        if (arm == Arm::DentSwing && !g_swingWatched) {
            g_swingWatched = sg::WatchName(kRowSwingEnd, kTagSwingEnd, nullptr, &OnSwingEndPost);
            if (!g_swingWatched) return Abort(arm, "the swing-end watch was refused");
        }
        sg::ResolvePendingNames();
        if (arm == Arm::DentSwing && !sg::NameWatchSettled(kRowSwingEnd, kTagSwingEnd)) return;
        if (arm == Arm::DentSwing && !sg::NameWatchLive(kRowSwingEnd, kTagSwingEnd))
            return Abort(arm, "the swing-end watch is not live");
        SetPhase(Phase::Stage);
        return;
    }
    if (!door) return;
    if (Clock::now() - g_phaseAt > kBound && g_phase != Phase::Sent) {
        Abort(arm, g_phase == Phase::Closing ? "the close never ended" : "the door did not come to rest");
        return;
    }
    switch (g_phase) {
    case Phase::Stage:     HostStage(arm, door); break;
    case Phase::StageWait: if (!Moving(door)) SetPhase(Phase::Stage); break;
    case Phase::Closing:   break;  // the swing-end watch moves it on
    case Phase::Hit:       HostHit(s, arm, door); break;
    case Phase::Sent:      HostJoin(s, arm, door); break;
    default: break;
    }
}

// ---- the CLIENT ----

uint32_t g_judged = 0, g_judgedJoin = 0;
bool g_judging = false, g_swingChecked = false, g_joinMarker = false;
uint32_t g_token = 0;
Clock::time_point g_markerAt{};

void JudgeStep(Arm arm) {
    void* const door = FindDoor();
    if (Clock::now() - g_markerAt > kBound) {
        Invalid(arm, door ? "the copy did not come to rest with no dent held" : "door_drill_door names no door here");
        g_judging = false;
        return;
    }
    if (!door) return;
    if (arm == Arm::DentSwing && !g_swingChecked) {
        g_swingChecked = true;
        const uint32_t n = coop::door_dent_sync::HeldPendingCount();
        if (n == 0) {
            Invalid(arm, "the dent reached a copy at rest");
            g_judging = false;
            return;
        }
        static const bool red = coop::config::ResolveFlag(::coop::config_registry::rows::door_dent_pending_off);
        UE_LOGI("[DOOR-DRILL] client dent %s (%u)", red ? "reached a swinging copy and is dropped (door_dent_pending_off)"
                                                         : "held pending", n);
    }
    if (Moving(door) || coop::door_dent_sync::HeldNow() > 0) return;
    float hr = 0, hl = 0, r = 0, l = 0;
    Unpack(g_token, hr, hl);
    if (!Leaves(door, r, l)) return;
    const float d = std::fmax(std::fabs(r - hr), std::fabs(l - hl));
    g_judging = false;
    if (d <= kWithinCm) {
        if (arm == Arm::DentJoin && !g_joinMarker) {
            // The first life of dent-join says no verdict: the rig ends the run on a verdict, and the joiner's is the one.
            UE_LOGI("[DOOR-DRILL] client dent-join LIFE 1 DONE -- dent applied: leaves within %.1f cm of the host's (copy "
                    "R.x %.1f L.x %.1f, host R.x %.1f L.x %.1f)", d, r, l, hr, hl);
            return;
        }
        UE_LOGI("[DOOR-DRILL] client %s PASS -- leaves within %.1f cm of the host's (copy R.x %.1f L.x %.1f, host R.x %.1f "
                "L.x %.1f)", TagOf(arm), d, r, l, hr, hl);
        if (g_joinMarker) RV::Say(TagOf(arm), RV::Outcome::Pass, "the joiner's copy stands where the host's dented door does");
        else RV::Say(TagOf(arm), RV::Outcome::Pass, "dent applied: leaves within %.1f cm of the host's", d);
        return;
    }
    UE_LOGW("[DOOR-DRILL] client %s FAIL -- the copy is at rest and its leaves are %.1f cm from the host's (copy R.x %.1f "
            "L.x %.1f, host R.x %.1f L.x %.1f)", TagOf(arm), d, r, l, hr, hl);
    RV::Say(TagOf(arm), RV::Outcome::Fail, "%s is at rest and its leaves are %.1f cm from the host's",
            g_joinMarker ? "the joiner's copy" : "the copy", d);
}

// A marker not judged yet: the first life's (every arm; dent-join judges it as dent), or the joiner's (dent-join only).
bool TakeMarker(DM::Tag tag, uint32_t& judged, bool join) {
    const uint32_t n = DM::Count(tag);
    if (n <= judged) return false;
    judged = n;
    g_joinMarker = join;
    g_judging = true;
    g_swingChecked = false;
    g_token = DM::Last(tag);
    g_markerAt = Clock::now();
    return true;
}

void ClientTick(Arm arm) {
    if (!g_judging) {
        const bool took = TakeMarker(DM::Tag::kDoorDent, g_judged, false) ||
                          (arm == Arm::DentJoin && TakeMarker(DM::Tag::kDoorDentJoin, g_judgedJoin, true));
        if (took) {
            float hr = 0, hl = 0;
            Unpack(g_token, hr, hl);
            UE_LOGI("[DOOR-DRILL] client %s %smarker: the host's leaves R.x %.1f L.x %.1f cm", TagOf(arm),
                    g_joinMarker ? "joiner's " : "", hr, hl);
        }
    }
    if (g_judging) JudgeStep(arm);
}

}  // namespace

void Tick(coop::net::Session* session) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !session || !session->connected()) return;
    DM::Enable();  // before the readiness gate: a marker can be the first thing a joiner receives
    const bool host = coop::roster::LocalIsHost();
    static bool subscribed = false;
    if (host && arm == Arm::DentJoin && !std::exchange(subscribed, true) &&
        !coop::net_pump::SubscribeSlotDeparted(&OnSlotDeparted))
        UE_LOGW("[DOOR-DRILL] host: the slot-departed table is full -- the join leg cannot see the first life leave");
    if (host && g_phase == Phase::Sent) return HostTick(*session, arm);  // the join leg needs no peer ready: it waits for one
    if (!door_drill::detail::PeerIsReady(*session)) return;
    if (host) HostTick(*session, arm);
    else ClientTick(arm);
}

void OnDisconnect() {
    if (ArmOf() == Arm::Off) return;
    g_door = nullptr;
    if (coop::roster::LocalIsHost()) return;  // the host keeps its phase: the rejoin's marker follows it
    g_judged = DM::Count(DM::Tag::kDoorDent);
    g_judgedJoin = DM::Count(DM::Tag::kDoorDentJoin);
    g_judging = g_swingChecked = false;
}

}  // namespace coop::dev::door_drill_dent
