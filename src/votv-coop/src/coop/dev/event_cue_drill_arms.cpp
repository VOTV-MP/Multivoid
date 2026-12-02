// coop/dev/event_cue_drill_arms.cpp -- the event cue drill's arms: for each, what the host does through the game's own call,
// the arrival of the cue on the client and the state the cue was to set. See coop/dev/event_cue_drill.h.

#include "coop/dev/event_cue_drill_detail.h"

#include "coop/dev/event_trigger.h"
#include "coop/creatures/scout_target.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/teleport_client.h"
#include "coop/world/arir_tower_ship_sync.h"
#include "coop/world/event_cue_sync.h"
#include "coop/world/flyover_sync.h"
#include "coop/world/host_event_presence.h"
#include "coop/world/obelisk_sync.h"
#include "coop/world/sirenpost_sync.h"
#include "coop/world/wanderer_sync.h"
#include "coop/world/world_actor_sync.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/active_events.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace coop::dev::event_cue_drill::detail {

State g_s;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace AE = ue_wrap::active_events;
namespace EC = coop::event_cue_sync;
namespace sg = ue_wrap::script_gate;

constexpr const char* kHead = "[EVENT-CUE-DRILL] ";
constexpr float kMoveCm = 2000.f;            // how far the host moves the siren post or the booth
constexpr float kAtCm = 300.f;               // a copy stands "there" within this of the host's place
constexpr float kBallSphereCm = 4000.f;        // the radius a ball looks for a player in
bool g_hostStaged = false;                    // the host's own player is stood away once
constexpr float kBorgFromAlpha = 0.006f;     // the mothership's heartbeat is told once it has flown about three seconds
constexpr const wchar_t* kDropperKinds[] = {L"ufoDropper_body_C", L"ufoDropper_car_C"};
constexpr const wchar_t* kUfoBoxFn =
    L"BndEvt__morningUfo_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";
constexpr const wchar_t* kEventBoxFn =
    L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";

// The drill's own POST watches: the gate runs a body's POST only when the body ran, so a call a lane cancelled has none.
UE_FACT_FN(kRowBodyAnim, "dev.event_cue_drill", L"mainPlayer_C", L"firstPersonBodyAnimation", Declared);
UE_FACT_FN(kRowEventBox, "dev.event_cue_drill", L"trigger_box_N_C",
           L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowGhostTeleport, "dev.event_cue_drill", L"gost_C", L"Teleport", Declared);
UE_FACT_FN(kRowDropForce, "dev.event_cue_drill", L"ufoDropper_C", L"forceDeploy", Declared);
constexpr int kTagPin = 0x45434401, kTagBox = 0x45434402, kTagGhost = 0x45434403, kTagForce = 0x45434404;
unsigned g_pinRan = 0, g_boxRan = 0, g_ghostRan = 0, g_forceRan = 0;
bool g_firedEvent = false;   // the arm's event is fired once

void OnPinPost(const sg::Call& c) {
    if (c.tag == kTagPin && c.object && c.object == coop::players::Registry::Get().Local()) ++g_pinRan;
}
void OnBoxPost(const sg::Call& c) {
    if (c.tag == kTagBox && c.object && R::NameStartsWith(R::NameOf(c.object), L"TB_event_arirToe")) ++g_boxRan;
}
void OnGhostPost(const sg::Call& c) { if (c.tag == kTagGhost) ++g_ghostRan; }
void OnForcePost(const sg::Call& c) { if (c.tag == kTagForce) ++g_forceRan; }

// One watch: registered until the gate takes the name, then live once it has resolved it.
bool WatchLive(const ue_wrap::facts::Function& row, int tag, void (*post)(const sg::Call&)) {
    static bool s_registered[4] = {};
    bool& reg = s_registered[(tag - kTagPin) & 3];   // the four tags are consecutive from kTagPin
    if (!reg) reg = sg::WatchName(row, tag, nullptr, post);
    if (!reg) return false;
    sg::ResolvePendingNames();
    return sg::NameWatchLive(row, tag);
}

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

int BoolOf(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0 || mask == 0) return -1;
    return (static_cast<const uint8_t*>(obj)[off] & mask) != 0 ? 1 : 0;
}

bool WriteBool(void* obj, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0 || mask == 0) return false;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = v ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    return true;
}

float* FloatOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off < 0 ? nullptr : reinterpret_cast<float*>(static_cast<uint8_t*>(obj) + off);
}

int ActiveEvents() {
    AE::Senders arr{};
    return AE::EnsureResolved() && AE::ReadSenders(arr) && arr.num >= 0 ? arr.num : -1;
}

bool Appear(void* ship, bool dir) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(ship), L"appear"));
    return f.valid() && f.Set<bool>(L"dir", dir) && ue_wrap::Call(ship, f);
}

// A function of `obj` with no parameters, or with the one actor `other` named by `param`.
bool CallOn(void* obj, const wchar_t* fn, const wchar_t* param = nullptr, void* other = nullptr) {
    void* const f = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), fn) : nullptr;
    ue_wrap::ParamFrame frame(f);
    return f && frame.valid() && (!param || frame.Set<void*>(param, other)) && ue_wrap::Call(obj, frame);
}

bool Fire(const char* name) {
    bool ok = false;
    for (const auto& ev : coop::dev::event_trigger::Events())
        if (std::strcmp(ev.name, name) == 0) ok = coop::dev::event_trigger::Trigger(ev);
    UE_LOGI("%sthe host: the %s event fired (ok=%d)", kHead, name, ok ? 1 : 0);
    return ok;
}

// The event of an arm once; Wait while the actor it makes is not there.
bool FireOnce(const char* name) {
    if (g_firedEvent) return true;
    g_firedEvent = Fire(name);
    return g_firedEvent;
}

float DistTo(void* actor, const float at[3]) {
    ue_wrap::FVector now{};
    if (!actor || !E::TryGetActorLocation(actor, now)) return 1e9f;
    const float dx = now.X - at[0], dy = now.Y - at[1], dz = now.Z - at[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

float Dist3(float ax, float ay, float az, const float b[3]) {
    const float dx = ax - b[0], dy = ay - b[1], dz = az - b[2];
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The live actor of `cls` nearest `at`.
void* NearestOf(const wchar_t* cls, float x, float y, float z) {
    void* found[16];
    const int32_t n = ue_wrap::world_instances::Find(cls, found, 16);
    void* pick = nullptr;
    float best = 3.4e38f;
    const float at[3] = {x, y, z};
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector p{};
        if (!found[i] || !E::TryGetActorLocation(found[i], p)) continue;
        const float d = Dist3(p.X, p.Y, p.Z, at);
        if (d < best) {
            best = d;
            pick = found[i];
        }
    }
    return pick;
}

void* NearestDropper(float x, float y, float z) {
    void* pick = nullptr;
    float best = 3.4e38f;
    const float at[3] = {x, y, z};
    for (const wchar_t* k : kDropperKinds) {
        void* const o = NearestOf(k, x, y, z);
        ue_wrap::FVector p{};
        if (!o || !E::TryGetActorLocation(o, p)) continue;
        const float d = Dist3(p.X, p.Y, p.Z, at);
        if (d < best) {
            best = d;
            pick = o;
        }
    }
    return pick;
}

void* AnyDropper() {
    for (const wchar_t* k : kDropperKinds)
        if (void* o = FirstOf(k)) return o;
    return nullptr;
}

// The wanderers the host sends a joiner: the ones this world has.
unsigned WandererPresent() {
    unsigned n = 0;
    for (const wchar_t* c : {L"log_C", L"teleBooth_C", L"gost_C", L"goat_C"}) n += FirstOf(c) ? 1u : 0u;
    return n;
}

// What the host's flier is on a client: the Thunder Wisp or the TriFO, a mirror of the host's.
const wchar_t* MirrorClass(Arm arm) { return arm == Arm::Wisp ? L"HoelUfo_C" : L"ufo_trifo_C"; }

const wchar_t* MovedClass(Arm arm) { return arm == Arm::SirenPost ? L"sirenpost_C" : L"teleBooth_C"; }

}  // namespace

uint32_t CueOf(Arm arm) {
    switch (arm) {
    case Arm::HostEvent: return coop::host_event_presence::kCueHostEvent;
    case Arm::TowerShip: return coop::arir_tower_ship_sync::kCueTowerShip;
    case Arm::Obelisk: return coop::obelisk_sync::kCueObelisk;
    case Arm::Borg: return coop::flyover_sync::kCueBorgAlpha;
    case Arm::SirenPost: return coop::sirenpost_sync::kCueSirenPostAt;
    case Arm::Wanderer: return coop::wanderer_sync::kCuePlace;
    case Arm::Ghost: return coop::wanderer_sync::kCueWhich;
    case Arm::UfoShow: return coop::flyover_sync::kCueMorningShow;
    case Arm::Saucer: return coop::flyover_sync::kCueDropperDeploy;
    case Arm::Scout: return coop::scout_target::kCueScoutPin;
    default: return 0;
    }
}

bool IsRefusal(Arm arm) { return arm == Arm::Box || arm == Arm::WandererRefuse || arm == Arm::SaucerRefuse; }

int MaxTries(Arm arm) { return arm == Arm::Scout || arm == Arm::Saucer || arm == Arm::UfoShow ? 120 : 12; }

// ---- the host ---------------------------------------------------------------------------------

Step HostPrepare(Arm arm, bool join, std::string& text, std::string& why) {
    char buf[96];
    switch (arm) {
    case Arm::HostEvent: case Arm::Obelisk: case Arm::Borg: case Arm::UfoShow: case Arm::Saucer: case Arm::Wisp:
    case Arm::Trifo: case Arm::Scout: case Arm::Box: case Arm::WandererRefuse: case Arm::SaucerRefuse:
        text = "none";
        return Step::Done;
    case Arm::TowerShip: {
        void* const ship = FirstOf(L"arirShip_tower_C");
        if (!ship) return Step::Wait;
        const int shown = BoolOf(ship, L"visible");
        if (join && shown == 1) {
            why = "the tower's ship stands already: a joiner's copy of it proves nothing";
            return Step::Invalid;
        }
        g_s.exp[0] = join ? 1.f : (shown == 1 ? 0.f : 1.f);
        break;
    }
    case Arm::Ghost: {
        void* const gost = FirstOf(L"gost_C");
        if (!gost) return Step::Wait;
        g_s.exp[0] = BoolOf(gost, L"bHidden") == 1 ? 0.f : 1.f;
        break;
    }
    case Arm::SirenPost: case Arm::Wanderer: {
        void* const a = FirstOf(MovedClass(arm));
        ue_wrap::FVector at{};
        if (!a || !E::TryGetActorLocation(a, at)) return Step::Wait;
        g_s.exp[0] = at.X + kMoveCm;
        g_s.exp[1] = at.Y;
        g_s.exp[2] = at.Z;
        break;
    }
    default: return Step::Invalid;
    }
    std::snprintf(buf, sizeof(buf), "%.3f %.3f %.3f", g_s.exp[0], g_s.exp[1], g_s.exp[2]);
    text = buf;
    return Step::Done;
}

Step HostAct(Arm arm, std::string& why) {
    switch (arm) {
    case Arm::HostEvent: return Fire("ventKnocker") ? Step::Done : Step::Wait;
    case Arm::Obelisk: {   // the event's own run arms a placed obelisk and spawns none: the obelisk is spawned as its event would
        if (g_firedEvent) return Step::Done;
        void* cls = R::FindClass(L"obelisk_C");
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/obelisk.obelisk_C");
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!cls || !me || !E::TryGetActorLocation(me, at)) return Step::Wait;
        g_firedEvent = E::SpawnActor(cls, ue_wrap::FVector{at.X + 2500.f, at.Y, at.Z}) != nullptr;
        UE_LOGI("%sthe host: an obelisk spawned (ok=%d)", kHead, g_firedEvent ? 1 : 0);
        return g_firedEvent ? Step::Done : Step::Wait;
    }
    case Arm::Borg: return Fire("borgRozital") ? Step::Done : Step::Wait;
    case Arm::TowerShip: {
        void* const ship = FirstOf(L"arirShip_tower_C");
        return ship && Appear(ship, g_s.exp[0] > 0.5f) ? Step::Done : Step::Wait;
    }
    case Arm::Ghost: {
        void* const gost = FirstOf(L"gost_C");
        return gost && E::SetActorHiddenInGame(gost, g_s.exp[0] > 0.5f) ? Step::Done : Step::Wait;
    }
    case Arm::SirenPost: case Arm::Wanderer: {
        void* const a = FirstOf(MovedClass(arm));
        return a && E::SetActorLocation(a, ue_wrap::FVector{g_s.exp[0], g_s.exp[1], g_s.exp[2]}) ? Step::Done : Step::Wait;
    }
    case Arm::UfoShow: {   // the peeping UFO's box, entered by the host's own player: the game's own overlap call
        if (!FirstOf(L"morningUfo_C")) { FireOnce("morningGay"); return Step::Wait; }
        void* const me = coop::players::Registry::Get().Local();
        return CallOn(FirstOf(L"morningUfo_C"), kUfoBoxFn, L"OtherActor", me) ? Step::Done : Step::Wait;
    }
    case Arm::Saucer: {   // a drop saucer's own deploy
        void* const saucer = AnyDropper();
        if (!saucer) { FireOnce("fallbody_0"); return Step::Wait; }
        return CallOn(saucer, L"forceDeploy") ? Step::Done : Step::Wait;
    }
    case Arm::Trifo:   // the signal screen's own spawn_trifo, which mints the TriFO at the trifo signal
        return CallOn(FirstOf(L"analogDScreenTest_C"), L"spawn_trifo") ? Step::Done : Step::Wait;
    case Arm::Wisp: {   // the super fog's own spawnUfo, on a super fog the host makes as the game's roll would
        void* sf = FirstOf(L"superFog_C");
        if (!sf) {
            void* cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/superFog.superFog_C");
            if (!cls) cls = R::FindClass(L"superFog_C");
            sf = cls ? E::SpawnActor(cls, ue_wrap::FVector{}) : nullptr;
        }
        return sf && CallOn(sf, L"spawnUfo") ? Step::Done : Step::Wait;
    }
    case Arm::Scout: {   // the scouts' event, the host's own player out of the balls' reach, the balls set down by the puppet
        // A ball pins the first player its 40 m sphere finds, so only the puppet may stand in it: the host's player is
        // stood at the base's bed by the game's own teleport (the director's anchor), the puppet staying where it is.
        void* const me = coop::players::Registry::Get().Local();
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        ue_wrap::FVector host{}, at{};
        if (!me || !rp || !rp->valid() || !rp->HasPose() || !rp->TryGetLocation(at) || !E::TryGetActorLocation(me, host))
            return Step::Wait;
        const float apart[3] = {at.X, at.Y, at.Z};
        if (Dist3(host.X, host.Y, host.Z, apart) < kBallSphereCm * 1.5f) {
            if (!g_hostStaged) {
                g_hostStaged = true;
                const coop::shelter_spot::Target t = coop::shelter_spot::Choose(me);
                const coop::teleport_client::ApplyArgs to{t.x, t.y, t.z, 0.f, 0.f, 0.f};
                UE_LOGI("%sthe host: stood at the %s (%.0f,%.0f,%.0f) so only client 1's player is in a ball's reach (ran=%d)",
                        kHead, coop::shelter_spot::KindName(t.kind), t.x, t.y, t.z,
                        t.kind != coop::shelter_spot::Kind::None && coop::teleport_client::ApplyLocally(to) ? 1 : 0);
            }
            return Step::Wait;
        }
        if (!FirstOf(L"tentacleBall_C")) { FireOnce("tentacleBalls"); return Step::Wait; }
        void* balls[32];
        const int32_t n = ue_wrap::world_instances::Find(L"tentacleBall_C", balls, 32);
        int set = 0;
        for (int32_t i = 0; i < n; ++i)
            if (BoolOf(balls[i], L"isHostile") == 1) {
                E::SetActorLocation(balls[i], ue_wrap::FVector{at.X + 600.f, at.Y + 80.f * static_cast<float>(i), at.Z});
                // `chasing` is a plain bool the ball's graph sets when it has seen a player; no function sets it. With it set
                // the ball's own tick does the rest: the sky check, the 0.2 s wait, and the pin.
                WriteBool(balls[i], L"chasing", true);
                ++set;
            }
        if (!set) return Step::Wait;
        UE_LOGI("%sthe host: %d hostile ball(s) set down 6 m from client 1's player, chasing", kHead, set);
        return Step::Done;
    }
    case Arm::SaucerRefuse:   // the client's copy of a saucer is what it calls: the saucer the event makes
        if (!AnyDropper()) { FireOnce("fallbody_0"); return Step::Wait; }
        return Step::Done;
    case Arm::Box: case Arm::WandererRefuse: return Step::Done;   // the client's call is the arm
    default: why = "no act"; return Step::Invalid;
    }
}

// What the host repeats while it waits: the balls chasing again (a ball that failed its sky check stops), and the tower ship raised
// again while the rejoined client is on its way (the game's own loop lowers it within five seconds).
Step HostAgain(Arm arm, bool rejoining) {
    if (arm == Arm::Scout && !rejoining) {
        void* balls[32];
        const int32_t n = ue_wrap::world_instances::Find(L"tentacleBall_C", balls, 32);
        for (int32_t i = 0; i < n; ++i)
            if (BoolOf(balls[i], L"isHostile") == 1 && BoolOf(balls[i], L"chasing") != 1) WriteBool(balls[i], L"chasing", true);
        return Step::Done;
    } else if (arm == Arm::TowerShip && rejoining) {
        void* const ship = FirstOf(L"arirShip_tower_C");
        if (ship && BoolOf(ship, L"visible") != 1) Appear(ship, true);
        return Step::Done;
    }
    return Step::Wait;
}

// ---- the client -------------------------------------------------------------------------------

bool ParseExpect(const std::string& text) {
    if (text == "none") return true;
    return sscanf_s(text.c_str(), "%f %f %f", &g_s.exp[0], &g_s.exp[1], &g_s.exp[2]) == 3;
}

Step ClientArm(Arm arm, bool join, std::string& why) {
    g_s.join = join;
    g_s.c0 = join ? 0u : EC::SeenOf(CueOf(arm)).count;
    switch (arm) {
    case Arm::HostEvent:
        g_s.base = join ? 0 : ActiveEvents();
        if (g_s.base < 0) { why = "this client's activeEvents does not read"; return Step::Invalid; }
        break;
    case Arm::Obelisk:
        g_s.base = CountOf(L"obelisk_C");
        if (g_s.base > 0) { why = "an obelisk stands here already: a new one cannot be told from it"; return Step::Invalid; }
        break;
    case Arm::Wisp: case Arm::Trifo:
        g_s.base = CountOf(MirrorClass(arm));
        if (g_s.base > 0) { why = "one stands here already: a mirror cannot be told from it"; return Step::Invalid; }
        break;
    case Arm::Scout:   // the pin is read from this player's own body animation: the watch is live before the host acts
        TickWatches(arm);
        if (!sg::NameWatchLive(kRowBodyAnim, kTagPin)) return Step::Wait;
        g_s.base = static_cast<int>(g_pinRan);
        break;
    default: break;
    }
    return Step::Done;
}

void TickWatches(Arm arm) {
    switch (arm) {
    case Arm::Scout: WatchLive(kRowBodyAnim, kTagPin, &OnPinPost); break;
    case Arm::Box: WatchLive(kRowEventBox, kTagBox, &OnBoxPost); break;
    case Arm::WandererRefuse: WatchLive(kRowGhostTeleport, kTagGhost, &OnGhostPost); break;
    case Arm::SaucerRefuse: WatchLive(kRowDropForce, kTagForce, &OnForcePost); break;
    default: break;
    }
}

Step ClientAct(Arm arm, bool& refused, std::string& why) {
    TickWatches(arm);
    unsigned* ran = nullptr;
    const ue_wrap::facts::Function* row = nullptr;
    int tag = 0;
    void* target = nullptr;
    const wchar_t* fn = nullptr;
    const wchar_t* param = nullptr;
    void* me = coop::players::Registry::Get().Local();
    switch (arm) {
    case Arm::Box:
        for (void* o : R::FindObjectsByClass(L"trigger_box_N_C"))
            if (o && R::IsLive(o) && R::NameStartsWith(R::NameOf(o), L"TB_event_arirToe")) target = o;
        ran = &g_boxRan; row = &kRowEventBox; tag = kTagBox; fn = kEventBoxFn; param = L"OtherActor";
        break;
    case Arm::WandererRefuse:
        target = FirstOf(L"gost_C");
        ran = &g_ghostRan; row = &kRowGhostTeleport; tag = kTagGhost; fn = L"Teleport";
        break;
    default:
        target = AnyDropper();
        ran = &g_forceRan; row = &kRowDropForce; tag = kTagForce; fn = L"forceDeploy";
        break;
    }
    if (!target || !me || !sg::NameWatchLive(*row, tag)) return Step::Wait;
    const unsigned before = *ran;
    const bool called = CallOn(target, fn, param, me);
    if (!called) { why = "the client's own call could not be made"; return Step::Invalid; }
    refused = *ran == before;
    return Step::Done;
}

bool Arrived(Arm arm) {
    if (IsRefusal(arm)) return true;
    if (arm == Arm::Wisp || arm == Arm::Trifo) return CountOf(MirrorClass(arm)) > g_s.base;
    const EC::CueSeen s = EC::SeenOf(CueOf(arm));
    if (s.count <= g_s.c0) return false;
    switch (arm) {
    case Arm::HostEvent: return s.x > 0.5f;
    case Arm::TowerShip: return (s.x > 0.5f) == (g_s.exp[0] > 0.5f);
    case Arm::Borg: return s.x > kBorgFromAlpha && (!g_s.join || FirstOf(L"rozitBorg_C"));   // a joiner's copy is made at its join
    case Arm::SirenPost: return Dist3(s.x, s.y, s.z, g_s.exp) < kAtCm;
    case Arm::Wanderer: return g_s.join ? s.count >= WandererPresent() : Dist3(s.x, s.y, s.z, g_s.exp) < kAtCm;
    case Arm::Ghost: return static_cast<int>(s.x) == 2 && ((static_cast<int>(s.y) & 1) != 0) == (g_s.exp[0] > 0.5f);
    default: return true;   // the obelisk, the UFO's show, the saucer's deploy and the scouts' pin: the cue's arrival
    }
}

bool Holds(Arm arm, std::string& why) {
    char buf[160];
    switch (arm) {
    case Arm::HostEvent: {
        const int n = ActiveEvents();
        std::snprintf(buf, sizeof(buf), "activeEvents %d -> %d", g_s.base, n);
        why = buf;
        return n > g_s.base;
    }
    case Arm::TowerShip: {
        void* const ship = FirstOf(L"arirShip_tower_C");
        const int shown = BoolOf(ship, L"visible");
        std::snprintf(buf, sizeof(buf), "the tower ship %s, the host's %s", ship ? (shown == 1 ? "shown" : "hidden") : "missing",
                      g_s.exp[0] > 0.5f ? "shown" : "hidden");
        why = buf;
        return ship && (shown == 1) == (g_s.exp[0] > 0.5f);
    }
    case Arm::Obelisk: {
        const int n = CountOf(L"obelisk_C");
        std::snprintf(buf, sizeof(buf), "obelisk_C %d -> %d", g_s.base, n);
        why = buf;
        return n > g_s.base;
    }
    case Arm::Borg: {
        const float* alpha = FloatOf(FirstOf(L"rozitBorg_C"), L"alpha");
        const float want = EC::SeenOf(CueOf(Arm::Borg)).x;
        std::snprintf(buf, sizeof(buf), "the mothership's alpha %.4f, the host's %.4f", alpha ? *alpha : -1.f, want);
        why = buf;
        return alpha && std::fabs(*alpha - want) < 0.003f;
    }
    case Arm::Ghost: {
        const int hidden = BoolOf(FirstOf(L"gost_C"), L"bHidden");
        std::snprintf(buf, sizeof(buf), "the sheet ghost %s, the host's %s", hidden == 1 ? "hidden" : "shown",
                      g_s.exp[0] > 0.5f ? "hidden" : "shown");
        why = buf;
        return hidden >= 0 && (hidden == 1) == (g_s.exp[0] > 0.5f);
    }
    case Arm::UfoShow: {
        const EC::CueSeen s = EC::SeenOf(CueOf(arm));
        void* const ufo = NearestOf(L"morningUfo_C", s.x, s.y, s.z);
        const int hidden = BoolOf(ufo, L"bHidden"), fly = BoolOf(ufo, L"fly");
        std::snprintf(buf, sizeof(buf), "the peeping UFO's copy: hidden %d, fly %d", hidden, fly);
        why = buf;
        return ufo && hidden == 0 && fly == 1;
    }
    case Arm::Saucer: {
        const EC::CueSeen s = EC::SeenOf(CueOf(arm));
        void* const saucer = NearestDropper(s.x, s.y, s.z);
        const int hidden = BoolOf(saucer, L"bHidden");
        std::snprintf(buf, sizeof(buf), "the drop saucer's copy: hidden %d", hidden);
        why = buf;
        return saucer && hidden == 0;
    }
    case Arm::Scout: {
        std::snprintf(buf, sizeof(buf), "this player's body animation ran %u times since the arming", g_pinRan - static_cast<unsigned>(g_s.base));
        why = buf;
        return static_cast<int>(g_pinRan) > g_s.base;
    }
    case Arm::Wisp: case Arm::Trifo: {
        void* const w = FirstOf(MirrorClass(arm));
        const int n = CountOf(MirrorClass(arm));
        const bool mirror = w && coop::world_actor_sync::IsMirroredActor(w);
        std::snprintf(buf, sizeof(buf), "%d of the host's flier(s), the first %s", n, mirror ? "its mirror" : "not a mirror");
        why = buf;
        return n == 1 && mirror;
    }
    case Arm::SirenPost: case Arm::Wanderer: {
        const float d = DistTo(FirstOf(MovedClass(arm)), g_s.exp);
        std::snprintf(buf, sizeof(buf), "the copy is %.0f cm from the host's place", d);
        why = buf;
        return d < kAtCm;
    }
    default: why = "no state"; return false;
    }
}

}  // namespace coop::dev::event_cue_drill::detail
