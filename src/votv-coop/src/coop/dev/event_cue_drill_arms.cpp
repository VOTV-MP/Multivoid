// coop/dev/event_cue_drill_arms.cpp -- the event cue drill's arms: for each, what the host does through the game's own call,
// the arrival of the cue on the client and the state the cue was to set. See coop/dev/event_cue_drill.h.

#include "coop/dev/event_cue_drill_detail.h"

#include "coop/dev/event_trigger.h"
#include "coop/interactables/woodchipper_chip_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/photo_flash_sync.h"
#include "coop/world/arir_tower_ship_sync.h"
#include "coop/world/event_cue_sync.h"
#include "coop/world/flyover_sync.h"
#include "coop/world/fridge_knock_sync.h"
#include "coop/world/host_event_presence.h"
#include "coop/world/obelisk_sync.h"
#include "coop/world/sirenpost_sync.h"
#include "coop/world/skele_chair_sync.h"
#include "coop/world/wanderer_sync.h"
#include "coop/world/world_actor_sync.h"
#include "ue_wrap/actors/woodchipper.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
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
constexpr float kBorgFromAlpha = 0.006f;     // the mothership's heartbeat is told once it has flown about three seconds
constexpr const wchar_t* kDropperKinds[] = {L"ufoDropper_body_C", L"ufoDropper_car_C"};
constexpr const wchar_t* kUfoBoxFn =
    L"BndEvt__morningUfo_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";
constexpr const wchar_t* kEventBoxFn =
    L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature";

// The drill's own POST watches: the gate runs a body's POST only when the body ran, so a call a lane cancelled has none.
UE_FACT_FN(kRowEventBox, "dev.event_cue_drill", L"trigger_box_N_C",
           L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowGhostTeleport, "dev.event_cue_drill", L"gost_C", L"Teleport", Declared);
UE_FACT_FN(kRowDropForce, "dev.event_cue_drill", L"ufoDropper_C", L"forceDeploy", Declared);
constexpr int kTagBox = 0x45434402, kTagGhost = 0x45434403, kTagForce = 0x45434404;
unsigned g_boxRan = 0, g_ghostRan = 0, g_forceRan = 0;
bool g_firedEvent = false;   // the arm's event is fired once

void OnBoxPost(const sg::Call& c) {
    if (c.tag == kTagBox && c.object && R::NameStartsWith(R::NameOf(c.object), L"TB_event_arirToe")) ++g_boxRan;
}
void OnGhostPost(const sg::Call& c) { if (c.tag == kTagGhost) ++g_ghostRan; }
void OnForcePost(const sg::Call& c) { if (c.tag == kTagForce) ++g_forceRan; }

// One watch: registered until the gate takes the name, then live once it has resolved it.
bool WatchLive(const ue_wrap::facts::Function& row, int tag, void (*post)(const sg::Call&)) {
    static bool s_registered[4] = {};
    bool& reg = s_registered[(tag - kTagBox) & 3];   // the tags are consecutive from kTagBox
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

// ---- the sound lanes' arms ----
// fridge and fridge_quiet (cues 133, 134), skeleton (141), chipper (137), shutter (140) and shutter_ask, and the joins of
// the fridge, the skeleton and the chipper. A sound's effect is read as the state its cue was to set (the fridge's knocked
// flag, the quiet knock's volume and pitch, the skeleton actor, the chip loop's bIsActive) or, for a shutter and its flash,
// the lane's count of the play calls it made. shutter_ask is the one arm whose act is the client's and whose effect the
// host reads. Reds: the client's event_cue_send_off, and photo_flash_ask_off for shutter_ask.

constexpr float kQuietVolume = 0.7f, kQuietPitch = 1.3f;   // the quiet knock's sound as the host's arm sets it
constexpr float kSameEps = 0.01f;
constexpr const wchar_t* kChipperPath = L"/Game/objects/woodchipper.woodchipper_C";
constexpr float kChipperAheadCm = 250.f;

// A component or actor a class holds in the property `name`, if it is live.
void* PartOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

int32_t* IntPtrOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off < 0 ? nullptr : reinterpret_cast<int32_t*>(static_cast<uint8_t*>(obj) + off);
}

bool WriteBool(void* obj, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0 || mask == 0) return false;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = v ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    return true;
}

bool SetFloat(void* comp, const wchar_t* fn, const wchar_t* param, float v) {
    ue_wrap::ParamFrame f(comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), fn) : nullptr);
    return f.valid() && f.Set<float>(param, v) && ue_wrap::Call(comp, f);
}

bool Near(float a, float b) { return std::fabs(a - b) < kSameEps; }

// The quiet knock's sound component on a peer's basement fridge.
void* QuietKnockAudio() { return PartOf(FirstOf(L"fridgeGlow_C"), L"audio_knockObscure"); }

// A chipper's chip loop is on: the component chippingSnd(true) activates.
int ChipLoopActive(void* chipper) {
    bool on = false;
    if (!ue_wrap::component_calls::IsActive(PartOf(chipper, L"woodchipper_chipLoop"), on)) return -1;
    return on ? 1 : 0;
}

// mainGamemode_C::photo at the local player, with the flash: what a camera's click calls on its taker's machine.
bool TakePhoto() {
    void* const gm = FirstOf(L"mainGamemode_C");
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!gm || !me || !E::TryGetActorLocation(me, at)) return false;
    ue_wrap::FRotator rot{};
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gm), L"photo"));
    return f.valid() && f.SetRaw(L"newLocation", &at, sizeof(at)) && f.SetRaw(L"newRotation", &rot, sizeof(rot)) &&
           f.Set<bool>(L"flash", true) && f.Set<void*>(L"attach", nullptr) && ue_wrap::Call(gm, f);
}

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
    case Arm::Fridge: return coop::fridge_knock_sync::kCueKnocking;
    case Arm::FridgeQuiet: return coop::fridge_knock_sync::kCueObscure;
    case Arm::Skeleton: return coop::skele_chair_sync::kCueSkeleChair;
    case Arm::Chipper: return coop::woodchipper_chip_sync::kCueChipOn;
    case Arm::Shutter: return coop::photo_flash_sync::kCueShutterFlash;
    default: return 0;
    }
}

bool IsRefusal(Arm arm) { return arm == Arm::Box || arm == Arm::WandererRefuse || arm == Arm::SaucerRefuse; }

bool IsClientOriginated(Arm arm) { return arm == Arm::ShutterAsk; }

int MaxTries(Arm arm) { return arm == Arm::Saucer || arm == Arm::UfoShow ? 120 : arm == Arm::ShutterAsk ? 60 : 12; }

// What the client says with "armed": for shutter_ask, where its body stands, so the host can wait for its puppet there.
std::string ArmedText(Arm arm) {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (arm != Arm::ShutterAsk || !me || !E::TryGetActorLocation(me, at)) return "armed";
    char buf[96];
    std::snprintf(buf, sizeof(buf), "armed %f %f %f", at.X, at.Y, at.Z);
    return buf;
}

// ---- the host ---------------------------------------------------------------------------------

Step HostPrepare(Arm arm, bool join, std::string& text, std::string& why) {
    char buf[96];
    switch (arm) {
    case Arm::HostEvent: case Arm::Obelisk: case Arm::Borg: case Arm::UfoShow: case Arm::Saucer: case Arm::Wisp:
    case Arm::Trifo: case Arm::Box: case Arm::WandererRefuse: case Arm::SaucerRefuse:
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
    case Arm::Fridge: {
        void* const fridge = FirstOf(L"fridgeGlow_C");
        if (!fridge) return Step::Wait;
        if (BoolOf(fridge, L"knocked") == 1) {   // once a session: startKnocking returns at once
            why = "the host's fridge has knocked already: its big knock cannot be run again";
            return Step::Invalid;
        }
        text = "none";
        return Step::Done;
    }
    case Arm::FridgeQuiet: {   // the volume and pitch the host's quiet knock will carry
        void* const audio = QuietKnockAudio();
        if (!audio) return Step::Wait;
        if (!SetFloat(audio, L"SetVolumeMultiplier", L"NewVolumeMultiplier", kQuietVolume) ||
            !SetFloat(audio, L"SetPitchMultiplier", L"NewPitchMultiplier", kQuietPitch)) {
            why = "the host's quiet knock sound could not be given a volume and a pitch";
            return Step::Invalid;
        }
        g_s.exp[0] = kQuietVolume;
        g_s.exp[1] = kQuietPitch;
        g_s.exp[2] = 0.f;
        break;
    }
    case Arm::Skeleton:
        if (!FirstOf(L"triggerBase_skeleChair_C")) return Step::Wait;
        if (CountOf(L"skeletonChair_C") > 0) {
            why = "a skeleton sits in the host's chair already: a joiner's copy of it proves nothing";
            return Step::Invalid;
        }
        text = "none";
        return Step::Done;
    case Arm::Chipper:   // the world's chipper, or one the host makes beside itself, which its copy on the client waits for
        if (!FirstOf(L"woodchipper_C")) {
            void* const cls = R::FindClass(L"woodchipper_C") ? R::FindClass(L"woodchipper_C")
                                                             : ue_wrap::asset_load::LoadObjectByPath(kChipperPath);
            void* const me = coop::players::Registry::Get().Local();
            ue_wrap::FVector at{};
            if (!cls || !me || !E::TryGetActorLocation(me, at)) return Step::Wait;
            const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
            if (!E::SpawnActor(cls, ue_wrap::FVector{at.X + fwd.X * kChipperAheadCm, at.Y + fwd.Y * kChipperAheadCm, at.Z + 60.f}))
                return Step::Wait;
            UE_LOGI("%sthe host: a woodchipper spawned beside it (the world has none)", kHead);
        }
        text = "none";
        return Step::Done;
    case Arm::Shutter: case Arm::ShutterAsk:
        if (!FirstOf(L"mainGamemode_C")) return Step::Wait;
        g_s.base = static_cast<int>(coop::photo_flash_sync::Read().shutters);   // the host's own count, for shutter_ask
        g_s.base2 = static_cast<int>(coop::photo_flash_sync::Read().flashes);
        text = "none";
        return Step::Done;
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

Step HostAct(Arm arm, const std::string& armed, std::string& why) {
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
    case Arm::SaucerRefuse:   // the client's copy of a saucer is what it calls: the saucer the event makes
        if (!AnyDropper()) { FireOnce("fallbody_0"); return Step::Wait; }
        return Step::Done;
    case Arm::Box: case Arm::WandererRefuse: return Step::Done;   // the client's call is the arm
    case Arm::Fridge: {   // the fridge's own startKnocking, as its timer's roll would run it
        void* const fridge = FirstOf(L"fridgeGlow_C");
        return fridge && CallOn(fridge, L"startKnocking") ? Step::Done : Step::Wait;
    }
    case Arm::FridgeQuiet: {   // knockamount seen standing for a look, then spent: the lane's own mark of a quiet knock played
        int32_t* const amount = IntPtrOf(FirstOf(L"fridgeGlow_C"), L"knockAmount");
        if (!amount) return Step::Wait;
        if (*amount <= 0) {
            *amount = 3;
            return Step::Wait;
        }
        *amount = 0;
        return Step::Done;
    }
    case Arm::Skeleton: {   // the trigger's own run, as its box's overlap would make it
        void* const trigger = FirstOf(L"triggerBase_skeleChair_C");
        if (!trigger) return Step::Wait;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(trigger), L"runTrigger"));
        if (!f.valid() || !f.Set<void*>(L"owner", nullptr) || !f.Set<int32_t>(L"index", 0) || !ue_wrap::Call(trigger, f)) {
            why = "the skeleton chair trigger's runTrigger could not be called";
            return Step::Invalid;
        }
        if (CountOf(L"skeletonChair_C") == 0) {   // the body spawns none without a chair to seat it in
            why = "the host's run of the skeleton chair trigger made no skeleton";
            return Step::Invalid;
        }
        return Step::Done;
    }
    case Arm::Chipper: {   // the intake's own call, which the host's chip makes as it eats
        void* const chipper = FirstOf(L"woodchipper_C");
        if (!chipper) return Step::Wait;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(chipper), L"chippingSnd"));
        return f.valid() && f.Set<bool>(L"active", true) && ue_wrap::Call(chipper, f) ? Step::Done : Step::Wait;
    }
    case Arm::Shutter: return TakePhoto() ? Step::Done : Step::Wait;
    case Arm::ShutterAsk: {   // the client's photo is the arm; the host's act is to have its puppet of the client stand where it does
        float at[3] = {};
        if (sscanf_s(armed.c_str(), "armed %f %f %f", &at[0], &at[1], &at[2]) != 3) {
            why = "the client's armed mark carries no place";
            return Step::Invalid;
        }
        coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
        void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
        ue_wrap::FVector there{};
        return body && E::TryGetActorLocation(body, there) && Dist3(there.X, there.Y, there.Z, at) < kAtCm ? Step::Done : Step::Wait;
    }
    default: why = "no act"; return Step::Invalid;
    }
}

// What the host repeats while it waits: the tower ship raised again while the rejoined client is on its way (the game's own
// loop lowers it within five seconds); the fridge's knock run and the chipper's chipping held open, since each lasts seconds
// and a rejoin's world-ready is not on a schedule. Each is said when it had to be set again.
Step HostAgain(Arm arm, bool rejoining) {
    if (arm == Arm::TowerShip && rejoining) {
        void* const ship = FirstOf(L"arirShip_tower_C");
        if (ship && BoolOf(ship, L"visible") != 1) Appear(ship, true);
        return Step::Done;
    }
    if (arm == Arm::Fridge && rejoining) {
        void* const fridge = FirstOf(L"fridgeGlow_C");
        if (fridge && BoolOf(fridge, L"knocking") != 1 && WriteBool(fridge, L"knocking", true))
            UE_LOGI("%sthe host holds its fridge's knock run open (knocking set again)", kHead);
        return Step::Done;
    }
    if (arm == Arm::Chipper && rejoining) {
        void* const chipper = FirstOf(L"woodchipper_C");
        if (chipper && (BoolOf(chipper, L"chipping") != 1 || BoolOf(chipper, L"active") != 1)) {
            ue_wrap::woodchipper::WriteFuel(chipper, ue_wrap::woodchipper::kMaxFuel);
            ue_wrap::woodchipper::WriteActive(chipper, true);
            WriteBool(chipper, L"chipping", true);
            UE_LOGI("%sthe host holds its chipper chipping (active and chipping set again)", kHead);
        }
        return Step::Done;
    }
    return Step::Wait;
}

bool HostHolds(Arm arm, std::string& why) {
    if (arm != Arm::ShutterAsk) { why = "no host reading"; return true; }
    const coop::photo_flash_sync::Counts c = coop::photo_flash_sync::Read();
    char buf[160];
    std::snprintf(buf, sizeof(buf), "the host played %u shutter(s) and spawned %u flash(es) for the client's photo",
                  c.shutters - static_cast<unsigned>(g_s.base), c.flashes - static_cast<unsigned>(g_s.base2));
    why = buf;
    return c.shutters > static_cast<unsigned>(g_s.base) && c.flashes > static_cast<unsigned>(g_s.base2);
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
    case Arm::Fridge: {
        void* const fridge = FirstOf(L"fridgeGlow_C");
        if (!fridge) return Step::Wait;
        // A rejoined life is a new process whose join already carries the host's knock: that is the answer the arm judges.
        if (!join && BoolOf(fridge, L"knocked") == 1) { why = "this client's fridge has knocked already: its knock cannot be told from the host's"; return Step::Invalid; }
        break;
    }
    case Arm::FridgeQuiet: {
        void* const audio = QuietKnockAudio();
        const float* const vol = FloatOf(audio, L"VolumeMultiplier");
        const float* const pitch = FloatOf(audio, L"PitchMultiplier");
        if (!vol || !pitch) return Step::Wait;
        if (Near(*vol, kQuietVolume) && Near(*pitch, kQuietPitch)) {
            why = "this client's quiet knock sound has the host's volume and pitch already";
            return Step::Invalid;
        }
        break;
    }
    case Arm::Skeleton:
        if (!FirstOf(L"triggerBase_skeleChair_C")) return Step::Wait;
        g_s.base = join ? 0 : CountOf(L"skeletonChair_C");   // the rejoined life's world had none before its join
        if (g_s.base > 0) { why = "a skeleton sits in this client's chair already: a new one cannot be told from it"; return Step::Invalid; }
        break;
    case Arm::Chipper: {
        void* const chipper = FirstOf(L"woodchipper_C");   // the host's chipper's copy, which the host's arm waits for here
        if (!chipper) return Step::Wait;
        if (!join && ChipLoopActive(chipper) != 0) {
            why = "this client's chipper's loop is active already (or does not read): a chip cannot be told from it";
            return Step::Invalid;
        }
        break;
    }
    case Arm::Shutter: case Arm::ShutterAsk: {
        if (!FirstOf(L"mainGamemode_C")) return Step::Wait;
        const coop::photo_flash_sync::Counts c = coop::photo_flash_sync::Read();
        g_s.base = static_cast<int>(c.shutters);
        g_s.base2 = static_cast<int>(c.flashes);
        break;
    }
    default: break;
    }
    return Step::Done;
}

Step ClientOriginate(Arm arm, std::string& why) {
    if (arm != Arm::ShutterAsk) { why = "no client act"; return Step::Invalid; }
    const unsigned asked0 = coop::photo_flash_sync::Read().asked;
    if (!TakePhoto()) return Step::Wait;
    const unsigned asked = coop::photo_flash_sync::Read().asked - asked0;
    char buf[120];
    if (asked != 1) {
        std::snprintf(buf, sizeof(buf), "the client's photo was taken and its lane sent %u ask(s) for it, wanted 1", asked);
        why = buf;
        return Step::Fail;
    }
    why = "the client's photo was asked of the host";
    return Step::Done;
}

void TickWatches(Arm arm) {
    switch (arm) {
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
    case Arm::Borg: return s.x > kBorgFromAlpha;
    case Arm::SirenPost:
        // A joiner is sent the post where the host's is NOW: it walks on while the host waits alone, so the place the arm moved
        // it to is not the place to look for. What a join must carry is a place that is not the world's own (the arm's move away).
        if (g_s.join) {
            const float native[3] = {g_s.exp[0] - kMoveCm, g_s.exp[1], g_s.exp[2]};
            return Dist3(s.x, s.y, s.z, native) > kMoveCm * 0.5f;
        }
        return Dist3(s.x, s.y, s.z, g_s.exp) < kAtCm;
    case Arm::Wanderer: return g_s.join ? s.count >= WandererPresent() : Dist3(s.x, s.y, s.z, g_s.exp) < kAtCm;
    case Arm::Ghost: return static_cast<int>(s.x) == 2 && ((static_cast<int>(s.y) & 1) != 0) == (g_s.exp[0] > 0.5f);
    case Arm::FridgeQuiet: return Near(s.x, g_s.exp[0]) && Near(s.y, g_s.exp[1]);   // the host's volume and pitch
    default: return true;   // the obelisk, the UFO's show, the saucer's deploy, the other sound cues: the cue's arrival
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
        void* const borg = FirstOf(L"rozitBorg_C");
        const float* alpha = FloatOf(borg, L"alpha");
        const float want = EC::SeenOf(CueOf(Arm::Borg)).x;
        std::snprintf(buf, sizeof(buf), "%s, the host's alpha %.4f", borg ? "the mothership's copy stands" : "this client has no copy of the host's mothership", want);
        if (alpha) std::snprintf(buf + std::strlen(buf), sizeof(buf) - std::strlen(buf), " and its own is %.4f", *alpha);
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
    case Arm::Wisp: case Arm::Trifo: {
        void* const w = FirstOf(MirrorClass(arm));
        const int n = CountOf(MirrorClass(arm));
        const bool mirror = w && coop::world_actor_sync::IsMirroredActor(w);
        std::snprintf(buf, sizeof(buf), "%d of the host's flier(s), the first %s", n, mirror ? "its mirror" : "not a mirror");
        why = buf;
        return n == 1 && mirror;
    }
    case Arm::SirenPost: case Arm::Wanderer: {
        const EC::CueSeen s = EC::SeenOf(CueOf(arm));
        const float sent[3] = {s.x, s.y, s.z};   // a walking post: the place the host last told, not the one it was moved to
        const float d = DistTo(FirstOf(MovedClass(arm)), arm == Arm::SirenPost && g_s.join ? sent : g_s.exp);
        std::snprintf(buf, sizeof(buf), "the copy is %.0f cm from the host's place", d);
        why = buf;
        return d < kAtCm;
    }
    case Arm::Fridge: {
        const int knocked = BoolOf(FirstOf(L"fridgeGlow_C"), L"knocked");
        std::snprintf(buf, sizeof(buf), "this client's basement fridge: knocked %d", knocked);
        why = buf;
        return knocked == 1;
    }
    case Arm::FridgeQuiet: {
        void* const audio = QuietKnockAudio();
        const float* const vol = FloatOf(audio, L"VolumeMultiplier");
        const float* const pitch = FloatOf(audio, L"PitchMultiplier");
        std::snprintf(buf, sizeof(buf), "the quiet knock sound has volume %.2f and pitch %.2f, the host's %.2f and %.2f",
                      vol ? *vol : -1.f, pitch ? *pitch : -1.f, g_s.exp[0], g_s.exp[1]);
        why = buf;
        return vol && pitch && Near(*vol, g_s.exp[0]) && Near(*pitch, g_s.exp[1]);
    }
    case Arm::Skeleton: {
        const int n = CountOf(L"skeletonChair_C");
        std::snprintf(buf, sizeof(buf), "skeletonChair_C %d -> %d", g_s.base, n);
        why = buf;
        return n > g_s.base;
    }
    case Arm::Chipper: {
        const EC::CueSeen s = EC::SeenOf(CueOf(arm));
        void* const chipper = NearestOf(L"woodchipper_C", s.x, s.y, s.z);
        const int active = chipper ? ChipLoopActive(chipper) : -1;
        std::snprintf(buf, sizeof(buf), "the chipper's copy: chip loop active %d", active);
        why = buf;
        return active == 1;
    }
    case Arm::Shutter: {
        const coop::photo_flash_sync::Counts c = coop::photo_flash_sync::Read();
        std::snprintf(buf, sizeof(buf), "this client played %u shutter(s) and spawned %u flash(es) for the host's photo",
                      c.shutters - static_cast<unsigned>(g_s.base), c.flashes - static_cast<unsigned>(g_s.base2));
        why = buf;
        return c.shutters > static_cast<unsigned>(g_s.base) && c.flashes > static_cast<unsigned>(g_s.base2);
    }
    default: why = "no state"; return false;
    }
}

}  // namespace coop::dev::event_cue_drill::detail
