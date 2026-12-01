// coop/dev/event_cue_drill.cpp -- see coop/dev/event_cue_drill.h.

#include "coop/dev/event_cue_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/event_trigger.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/arir_rep_sync.h"
#include "coop/world/arir_tower_ship_sync.h"
#include "coop/world/event_cue_sync.h"
#include "coop/world/flyover_sync.h"
#include "coop/world/host_event_presence.h"
#include "coop/world/obelisk_sync.h"
#include "coop/world/sirenpost_sync.h"
#include "coop/world/wanderer_sync.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/active_events.h"
#include "ue_wrap/world/economy.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::event_cue_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;
namespace PS = harness::autotest::peer_signal;
namespace N  = coop::net;
namespace AE = ue_wrap::active_events;
namespace EC = coop::event_cue_sync;

constexpr const char* kHead = "[EVENT-CUE-DRILL] ";
constexpr uint64_t kBoundMs = 120000;      // INVALID bound of a phase: an event that did not come
constexpr uint64_t kRejoinBoundMs = 420000;   // the rejoin's: the client's process is killed, started and joined again
constexpr uint64_t kTryEveryMs = 500;      // the pace of a look for an actor the world has not placed yet
constexpr int kMaxTries = 12;
constexpr float kMoveCm = 2000.f;          // how far the host moves the siren post or the booth
constexpr float kAtCm = 300.f;             // a copy stands "there" within this of the host's place
constexpr float kRepStep = 7.25f;          // the reputation's step: an odd value no other route makes
constexpr float kBorgFromAlpha = 0.006f;   // the mothership's heartbeat is told once it has flown about three seconds

enum class Arm : uint8_t { Off, HostEvent, ArirRep, TowerShip, Obelisk, Borg, SirenPost, Wanderer, Join };

Arm TheArm() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::event_cue_drill);
        return v == "host_event" ? Arm::HostEvent : v == "arir_rep" ? Arm::ArirRep : v == "tower_ship" ? Arm::TowerShip
             : v == "obelisk" ? Arm::Obelisk : v == "borg" ? Arm::Borg : v == "sirenpost" ? Arm::SirenPost
             : v == "wanderer" ? Arm::Wanderer : v == "join" ? Arm::Join : Arm::Off;
    }();
    return a;
}

const char* Tag() {
    switch (TheArm()) {
    case Arm::HostEvent: return "event-cue-host_event";
    case Arm::ArirRep: return "event-cue-arir_rep";
    case Arm::TowerShip: return "event-cue-tower_ship";
    case Arm::Obelisk: return "event-cue-obelisk";
    case Arm::Borg: return "event-cue-borg";
    case Arm::SirenPost: return "event-cue-sirenpost";
    case Arm::Wanderer: return "event-cue-wanderer";
    case Arm::Join: return "event-cue-join";
    default: return "event-cue-off";
    }
}

// The cue id whose arrival the arm waits for, on the client.
uint32_t CueOf(Arm arm) {
    switch (arm) {
    case Arm::HostEvent: return coop::host_event_presence::kCueHostEvent;
    case Arm::ArirRep: return coop::arir_rep_sync::kCueArirRep;
    case Arm::TowerShip:
    case Arm::Join: return coop::arir_tower_ship_sync::kCueTowerShip;
    case Arm::Obelisk: return coop::obelisk_sync::kCueObelisk;
    case Arm::Borg: return coop::flyover_sync::kCueBorgAlpha;
    case Arm::SirenPost: return coop::sirenpost_sync::kCueSirenPostAt;
    case Arm::Wanderer: return coop::wanderer_sync::kCuePlace;
    default: return 0;
    }
}

bool g_begun = false;
bool g_ended = false;
const char* g_phase = "the arrival of the other peer";
uint64_t g_phaseAt = 0;
uint64_t g_boundMs = kBoundMs;
int g_stage = 0;
int g_tries = 0;
uint64_t g_nextTryAt = 0;
float g_exp[3] = {};      // what the host's act makes: a place, a value or a shown flag, from the host's expectation mark
int g_base = 0;           // CLIENT: the count the arm's effect is judged against, read at its arming
unsigned g_c0 = 0;        // CLIENT: how many of the arm's cue had arrived at its arming
bool g_upSaid = false;

uint64_t Now() { return ::GetTickCount64(); }
bool IsHost() { return coop::roster::LocalIsHost(); }
const char* Who() { return IsHost() ? "the host" : "the client"; }

void Enter(const char* phase, uint64_t boundMs = kBoundMs) {
    g_phase = phase;
    g_phaseAt = Now();
    g_boundMs = boundMs;
}

// Ends this peer's drill with a verdict, and tells the other, who ends without one.
void Decide(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    g_ended = true;
    const char kind = o == RV::Outcome::Pass ? 'P' : o == RV::Outcome::Fail ? 'F' : 'I';
    PS::Mark("end", std::string(1, kind) + " " + text);
    RV::Say(Tag(), o, "%s", text);
}

bool Over() {
    if (g_ended) return true;
    std::string text;
    if (PS::Peek("end", text) && !text.empty()) {
        g_ended = true;
        UE_LOGI("%sthe run was ended by the other peer: %s", kHead, text.c_str());
    }
    return g_ended;
}

bool Overdue() {
    if (Now() - g_phaseAt <= g_boundMs) return false;
    Decide(RV::Outcome::Invalid, "%s: no event within %llu s on %s", g_phase, static_cast<unsigned long long>(g_boundMs / 1000),
           Who());
    return true;
}

bool WorldUp(N::Session& s) {
    if (!coop::players::Registry::Get().Local()) return false;
    if (IsHost()) return s.IsSlotWorldReady(1);
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

bool Arrive(N::Session& s) {
    if (g_begun) return !Over();
    if (!WorldUp(s)) return false;
    if (!PS::Begin(Tag())) {   // says its own INVALID line
        g_ended = true;
        return false;
    }
    g_begun = true;
    Enter("the other peer's arrival");
    UE_LOGI("%sarmed on %s, arm %s", kHead, Who(), Tag());
    return true;
}

// ---- the world's own objects ------------------------------------------------------------------

void* FirstOf(const wchar_t* cls) {
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) return o;
    return nullptr;
}

int CountOf(const wchar_t* cls) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++n;
    return n;
}

bool BoolOf(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    return obj && R::FindBoolProperty(R::ClassOf(obj), name, off, mask) && off >= 0 && mask != 0 &&
           (static_cast<const uint8_t*>(obj)[off] & mask) != 0;
}

float* FloatOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off < 0 ? nullptr : reinterpret_cast<float*>(static_cast<uint8_t*>(obj) + off);
}

float* RepField() {
    void* const ss = ue_wrap::economy::SaveSlotPtr();
    return ss ? FloatOf(ss, L"arirReputation") : nullptr;
}

int ActiveEvents() {
    AE::Senders arr{};
    return AE::EnsureResolved() && AE::ReadSenders(arr) && arr.num >= 0 ? arr.num : -1;
}

bool Appear(void* ship, bool dir) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(ship), L"appear"));
    return f.valid() && f.Set<bool>(L"dir", dir) && ue_wrap::Call(ship, f);
}

bool Fire(const char* name) {
    bool ok = false;
    for (const auto& ev : coop::dev::event_trigger::Events())
        if (std::strcmp(ev.name, name) == 0) ok = coop::dev::event_trigger::Trigger(ev);
    UE_LOGI("%sthe host: the %s event fired (ok=%d)", kHead, name, ok ? 1 : 0);
    return ok;
}

float DistTo(void* actor, const float at[3]) {
    ue_wrap::FVector now{};
    if (!actor || !E::TryGetActorLocation(actor, now)) return 1e9f;
    const float dx = now.X - at[0], dy = now.Y - at[1], dz = now.Z - at[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The actor the host moves and the client's copy of it stands by: the siren post, the telephone booth.
const wchar_t* MovedClass() { return TheArm() == Arm::SirenPost ? L"sirenpost_C" : L"teleBooth_C"; }

// ---- the host's half ----------------------------------------------------------------------------

// What the host expects, said before it acts: false while the world lacks what the arm moves. The reply is `text`.
bool Prepare(std::string& text) {
    const Arm arm = TheArm();
    char buf[96];
    switch (arm) {
    case Arm::HostEvent:
    case Arm::Obelisk:
    case Arm::Borg:
        text = "none";
        return true;
    case Arm::ArirRep: {
        const float* rep = RepField();
        if (!rep || !std::isfinite(*rep)) return false;
        g_exp[0] = *rep < 50.f ? *rep + kRepStep : *rep - kRepStep;
        break;
    }
    case Arm::TowerShip:
    case Arm::Join: {
        void* const ship = FirstOf(L"arirShip_tower_C");
        if (!ship) return false;
        const bool shown = BoolOf(ship, L"visible");
        if (arm == Arm::Join && shown) {
            Decide(RV::Outcome::Invalid, "the tower's ship stands already: a joiner's copy of it proves nothing");
            return true;
        }
        g_exp[0] = arm == Arm::Join ? 1.f : (shown ? 0.f : 1.f);
        break;
    }
    case Arm::SirenPost:
    case Arm::Wanderer: {
        void* const a = FirstOf(MovedClass());
        ue_wrap::FVector at{};
        if (!a || !E::TryGetActorLocation(a, at)) return false;
        g_exp[0] = at.X + kMoveCm;
        g_exp[1] = at.Y;
        g_exp[2] = at.Z;
        break;
    }
    default: return false;
    }
    std::snprintf(buf, sizeof(buf), "%.3f %.3f %.3f", g_exp[0], g_exp[1], g_exp[2]);
    text = buf;
    return true;
}

// The host's act: the game's own call, or the event's own fire. False while it cannot run yet.
bool Act() {
    switch (TheArm()) {
    case Arm::HostEvent: return Fire("ventKnocker");
    case Arm::Obelisk: return Fire("obelisk");
    case Arm::Borg: return Fire("borgRozital");
    case Arm::ArirRep: {
        float* rep = RepField();
        if (!rep) return false;
        *rep = g_exp[0];   // moved by no addAriralRep: the lane's once-a-second read of the slot sends it
        return true;
    }
    case Arm::TowerShip:
    case Arm::Join: {
        void* const ship = FirstOf(L"arirShip_tower_C");
        return ship && Appear(ship, g_exp[0] > 0.5f);
    }
    case Arm::SirenPost:
    case Arm::Wanderer: {
        void* const a = FirstOf(MovedClass());
        return a && E::SetActorLocation(a, ue_wrap::FVector{g_exp[0], g_exp[1], g_exp[2]});
    }
    default: return false;
    }
}

void HostTick() {
    std::string text;
    switch (g_stage) {
    case 0: {   // the client's arrival, then the expectation
        if (!PS::Peek("up", text)) { Overdue(); return; }
        if (Now() < g_nextTryAt) return;
        g_nextTryAt = Now() + kTryEveryMs;
        std::string expect;
        if (!Prepare(expect)) {
            if (++g_tries >= kMaxTries) Decide(RV::Outcome::Invalid, "the world holds nothing for the %s arm to move", Tag());
            return;
        }
        if (g_ended) return;
        PS::Mark("expect", expect);
        UE_LOGI("%sthe host expects '%s'", kHead, expect.c_str());
        g_stage = 1;
        g_tries = 0;
        Enter("the client's arming");
        return;
    }
    case 1: {   // the client armed: the act
        if (!PS::Peek("armed", text)) { Overdue(); return; }
        if (Now() < g_nextTryAt) return;
        g_nextTryAt = Now() + kTryEveryMs;
        if (!Act()) {
            if (++g_tries >= kMaxTries) Decide(RV::Outcome::Invalid, "the host's act of the %s arm did not run", Tag());
            return;
        }
        UE_LOGI("%sthe host acted", kHead);
        g_stage = 2;
        Enter("the cue's effect on the client");
        return;
    }
    case 2:
        if (!PS::Peek("got", text)) { Overdue(); return; }
        if (TheArm() != Arm::Join) {
            Decide(RV::Outcome::Pass, "the client shows the effect: %s", text.c_str());
            return;
        }
        UE_LOGI("%sthe client shows the effect (%s): waiting for its rejoined life", kHead, text.c_str());
        g_stage = 3;
        Enter("the rejoined client's join", kRejoinBoundMs);
        return;
    default:
        if (!PS::Peek("join_got", text)) { Overdue(); return; }
        Decide(RV::Outcome::Pass, "the client rejoined and was shown the host's tower ship within its join: %s", text.c_str());
        return;
    }
}

// ---- the client's half --------------------------------------------------------------------------

bool ParseExpect(const std::string& text) {
    if (text == "none") return true;
    return sscanf_s(text.c_str(), "%f %f %f", &g_exp[0], &g_exp[1], &g_exp[2]) == 3;
}

// Whether the cue the arm waits for has arrived since the arming, with the value the host's act makes.
bool Arrived() {
    const EC::CueSeen s = EC::SeenOf(CueOf(TheArm()));
    if (s.count <= g_c0) return false;
    switch (TheArm()) {
    case Arm::HostEvent: return s.x > 0.5f;
    case Arm::ArirRep: return std::fabs(s.x - g_exp[0]) < 0.05f;
    case Arm::TowerShip:
    case Arm::Join: return (s.x > 0.5f) == (g_exp[0] > 0.5f);
    case Arm::Borg: return s.x > kBorgFromAlpha;
    case Arm::SirenPost:
    case Arm::Wanderer: {
        const float dx = s.x - g_exp[0], dy = s.y - g_exp[1], dz = s.z - g_exp[2];
        return std::sqrt(dx * dx + dy * dy + dz * dz) < kAtCm;
    }
    default: return true;
    }
}

// The state the cue was to set. `why` says what was read.
bool Holds(std::string& why) {
    char buf[160];
    switch (TheArm()) {
    case Arm::HostEvent: {
        const int n = ActiveEvents();
        std::snprintf(buf, sizeof(buf), "activeEvents %d -> %d", g_base, n);
        why = buf;
        return n > g_base;
    }
    case Arm::ArirRep: {
        const float* rep = RepField();
        std::snprintf(buf, sizeof(buf), "arirReputation %.3f, the host's %.3f", rep ? *rep : -999.f, g_exp[0]);
        why = buf;
        return rep && std::fabs(*rep - g_exp[0]) < 0.05f;
    }
    case Arm::TowerShip:
    case Arm::Join: {
        void* const ship = FirstOf(L"arirShip_tower_C");
        const bool shown = BoolOf(ship, L"visible");
        std::snprintf(buf, sizeof(buf), "the tower ship %s, the host's %s", ship ? (shown ? "shown" : "hidden") : "missing",
                      g_exp[0] > 0.5f ? "shown" : "hidden");
        why = buf;
        return ship && shown == (g_exp[0] > 0.5f);
    }
    case Arm::Obelisk: {
        const int n = CountOf(L"obelisk_C");
        std::snprintf(buf, sizeof(buf), "obelisk_C %d -> %d", g_base, n);
        why = buf;
        return n > g_base;
    }
    case Arm::Borg: {
        void* const borg = FirstOf(L"rozitBorg_C");
        const float* alpha = FloatOf(borg, L"alpha");
        const float want = EC::SeenOf(CueOf(Arm::Borg)).x;
        std::snprintf(buf, sizeof(buf), "the mothership's alpha %.4f, the host's %.4f", alpha ? *alpha : -1.f, want);
        why = buf;
        return alpha && std::fabs(*alpha - want) < 0.003f;
    }
    default: {
        void* const a = FirstOf(MovedClass());
        const float d = DistTo(a, g_exp);
        std::snprintf(buf, sizeof(buf), "the copy is %.0f cm from the host's place", d);
        why = buf;
        return d < kAtCm;
    }
    }
}

// Reads the expectation and the baselines, then says it is armed.
void Arming() {
    std::string text;
    if (!g_upSaid) {
        PS::Mark("up", "up");
        g_upSaid = true;
    }
    if (!PS::Peek("expect", text)) { Overdue(); return; }
    if (!ParseExpect(text)) { Decide(RV::Outcome::Invalid, "the host's expectation '%s' does not read", text.c_str()); return; }
    g_c0 = EC::SeenOf(CueOf(TheArm())).count;
    if (TheArm() == Arm::HostEvent) g_base = ActiveEvents();
    if (TheArm() == Arm::Obelisk) g_base = CountOf(L"obelisk_C");
    if (TheArm() == Arm::HostEvent && g_base < 0) { Decide(RV::Outcome::Invalid, "this client's activeEvents does not read"); return; }
    if (TheArm() == Arm::Obelisk && g_base > 0) {
        Decide(RV::Outcome::Invalid, "an obelisk stands here already: a new one cannot be told from it");
        return;
    }
    PS::Mark("armed", "armed");
    UE_LOGI("%sthe client is armed (cue %u seen %u times, baseline %d)", kHead, CueOf(TheArm()), g_c0, g_base);
    g_stage = 1;
    Enter("the cue's arrival");
}

void ClientTick() {
    std::string why;
    switch (g_stage) {
    case 0: Arming(); return;
    case 1:
        if (!Arrived()) { Overdue(); return; }
        g_stage = 2;   // the lanes apply inside the cue's dispatch: the state is read on the next frame
        return;
    case 2:
        if (!Holds(why)) {
            Decide(RV::Outcome::Fail, "cue %u arrived and its effect is not here: %s", CueOf(TheArm()), why.c_str());
            return;
        }
        PS::Mark("got", why);
        UE_LOGI("%sthe client shows the effect: %s", kHead, why.c_str());
        g_stage = 3;
        if (TheArm() == Arm::Join) UE_LOGI("event-cue: JOIN LIFE1 DONE");
        return;
    default: return;
    }
}

// The rejoined client: the ship the host raised is shown within its join, with no word from the host but the join's own.
void RejoinTick() {
    std::string why;
    if (g_stage == 0) {
        Enter("the host's tower ship at the join");
        g_stage = 1;
    }
    if (g_stage == 1) {
        const EC::CueSeen s = EC::SeenOf(coop::arir_tower_ship_sync::kCueTowerShip);
        if (s.count == 0 || s.x <= 0.5f) { Overdue(); return; }
        g_stage = 2;
        return;
    }
    if (g_stage != 2) return;
    g_exp[0] = 1.f;
    if (!Holds(why)) {
        Decide(RV::Outcome::Fail, "the host sent the joiner its tower ship and the copy is not shown: %s", why.c_str());
        return;
    }
    PS::Mark("join_got", why);
    UE_LOGI("event-cue: JOIN LIFE2 DONE: %s", why.c_str());
    g_stage = 3;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (TheArm() == Arm::Off || g_ended || !session || !session->running() || !session->connected()) return;
    if (!Arrive(*session)) return;
    if (IsHost()) {
        HostTick();
        return;
    }
    static const bool s_rejoined = TheArm() == Arm::Join && coop::config::ReadEnv("VOTVCOOP_EVENT_CUE_DRILL_REJOIN") == "1";
    if (s_rejoined) RejoinTick();
    else ClientTick();
}

}  // namespace coop::dev::event_cue_drill
