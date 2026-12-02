// coop/dev/soltomia_drill.cpp -- see coop/dev/soltomia_drill.h.
//
// Every verdict is decided by an event: a chat line the other peer said after the cues it covers (one ordered channel), or
// the lane's own state at that line. A bound only says INVALID, and a FAIL is said where it is decided with nothing after it.

#include "coop/dev/soltomia_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/keypad_keys.h"
#include "coop/interactables/keypad_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/soltomia_sync.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/door.h"
#include "ue_wrap/devices/passwordlock.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::soltomia_drill {
namespace {

namespace DC = coop::dev::drill_chat;
namespace SS = coop::soltomia_sync::dev;
namespace EF = coop::event_fire_sync;
namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace PL = ue_wrap::passwordlock;
namespace KK = coop::dev::keypad_keys;
namespace KS = coop::keypad_sync;

constexpr const char* kPrefix = "sol ";
constexpr const char* kTag = "soltomia-drill";
constexpr uint64_t kBoundMs = 180000;       // a step that waits this long for its event says INVALID and stops
constexpr uint64_t kWalkBoundMs = 480000;   // a walk, the director's own deadline included
constexpr uint64_t kJoinBoundMs = 420000;   // a peer's boot, join and world load, or a rejoin's
constexpr int kWalkDeadlineS = 420;
constexpr float kBoxReachCm = 30.f;         // the director's stop at the box's centre: the box is 100 cm thick
constexpr float kKeypadReachCm = 150.f;     // at the garage keypad, as keypad_drill's walk (its kStandCm)
constexpr const wchar_t* kGarageKeypadKey = L"passlockIn_garage";
// A correct code sets the keypad active after its 0.2 s tail, and the keypad runs the door's doorOpen after a 4 s delay
// (passwordLock's accept): the keypad settles within the first bound, the door starts its swing within the second, and the
// swing's own end is waited out up to the third.
constexpr uint64_t kKeypadMs = 10000;
constexpr uint64_t kDoorStartMs = 20000;
constexpr uint64_t kDoorSwingMs = 20000;
// How far out the host steps to leave the box and enter it again. The box is 100 cm thick and 800 cm wide (its BP), so a
// ring point nearer than its half width can still be inside it.
constexpr float kOutCm = 500.f;
constexpr int kOutPoints = 8;
constexpr float kPlaceTolCm = 50.f;         // the copy's place against the host's
constexpr float kYawTolDeg = 5.f;
constexpr const wchar_t* kClass = L"soltomiaCleaning_C";
constexpr const wchar_t* kSponge = L"prop_sponge_solto_C";

enum class Arm : uint8_t { Off, Show, Join, End };

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::soltomia_drill);
        if (v == "show") return Arm::Show;
        if (v == "join") return Arm::Join;
        if (v == "end") return Arm::End;
        return Arm::Off;
    }();
    return a;
}

bool g_ended = false, g_armed = false;
uint32_t g_postsOut = 0;  // the show arm: the host's box runs counted once the walker stood out of the box
uint64_t g_stepMs = 0;
uint64_t g_beatMs = 0;
constexpr uint64_t kBeatMs = 10000;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

// ---- the log, the chat, the verdict and the bound -------------------------------------------------------------------------

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("soltomia-drill: [%c] %s", Who(), buf);
}

void Say(const std::string& line) { DC::Say(std::string(kPrefix) + line); }
bool Seen(const std::string& line) { return DC::SeenHas(std::string(kPrefix) + line); }
bool Rest(const std::string& prefix, std::string* rest) { return DC::SeenRestOf(std::string(kPrefix) + prefix, rest); }

void Invalid(const char* why) {
    RV::Say(kTag, RV::Outcome::Invalid, "%s", why);
    g_ended = true;
}

void Fail(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, RV::Outcome::Fail, "%s", buf);
    Say(coop::roster::LocalIsHost() ? "h-fail" : "c-fail");
    g_ended = true;
}

void Pass(const char* why) {
    RV::Say(kTag, RV::Outcome::Pass, "%s", why);
    g_ended = true;
}

void Go() { g_stepMs = ::GetTickCount64(); }

bool Late(const char* why, uint64_t boundMs = kBoundMs) {
    if (::GetTickCount64() - g_stepMs <= boundMs) return false;
    Invalid(why);
    return true;
}

bool PeerFailed() {
    if (!Seen(coop::roster::LocalIsHost() ? "c-fail" : "h-fail")) return false;
    g_ended = true;
    return true;
}

// ---- what a peer reads ----------------------------------------------------------------------------------------------------

struct Place {
    float x = 0.f, y = 0.f, z = 0.f, yaw = 0.f;
};

bool ReadPlace(void* actor, Place& out) {
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!actor || !E::TryGetActorLocation(actor, at) || !E::TryGetActorRotation(actor, rot)) return false;
    out = Place{at.X, at.Y, at.Z, rot.Yaw};
    return true;
}

std::string PlaceLine(const char* head, const Place& p) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s %.2f %.2f %.2f %.2f", head, p.x, p.y, p.z, p.yaw);
    return buf;
}

// The `n` space-separated numbers a chat line carries; false when it carries fewer or one is not a finite number.
bool Numbers(const std::string& rest, float* out, int n) {
    const char* p = rest.c_str();
    for (int i = 0; i < n; ++i) {
        char* end = nullptr;
        out[i] = std::strtof(p, &end);
        if (end == p || !std::isfinite(out[i])) return false;
        p = end;
    }
    return true;
}

float YawApart(float a, float b) {
    const float d = std::fmod(std::fabs(a - b), 360.f);
    return d > 180.f ? 360.f - d : d;
}

struct Count {
    int n = 0;
    void* first = nullptr;
};
void CountOne(void* ctx, void* obj, int32_t) {
    Count* const c = static_cast<Count*>(ctx);
    // ForEachInstance hands out the class default object too; it is no Soltomia in the world (building_enrol's skip).
    if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
    if (!c->first) c->first = obj;
    ++c->n;
}
Count LiveOf(const wchar_t* cls) {
    Count c;
    if (void* const k = ue_wrap::object_index::ClassByName(cls)) ue_wrap::object_index::ForEachInstance(k, &CountOne, &c);
    return c;
}

void* PtrField(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return nullptr;
    void* v = nullptr;
    std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

// ---- the connection -------------------------------------------------------------------------------------------------------

bool HostMayStart(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

// ---- the host -------------------------------------------------------------------------------------------------------------

enum class HS {
    Start, WaitActor, Walk, WaitActive,
    WaitCopy,                                  // the client's answer to the show, in the first life or the rejoined one
    WalkOut, WalkBack, WaitBoxPosts, WaitCopies,   // the show arm: out of the box and in again, its second run, the answer
    WalkKeypad, DoorSettle, KeypadAccept, DoorOpening,   // the garage door: the walk to its keypad, the door's rest, the
                                                         // code's accept, the door's swing open
    WaitEnded, WaitEnd,                        // the garage door opened, the host's Soltomia's end
    WaitLeft                                   // the join arm: the client leaves
};
HS g_h = HS::Start;
bool g_firstLifeDone = false;   // the join arm: the first life's show was said and the client left (outlives a disconnect)
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
ue_wrap::FVector g_boxAt{};
Place g_hostPlace;

void HGo(HS s) {
    g_h = s;
    Go();
}

bool StartWalkTo(const ue_wrap::FVector& at, const char* what, float reachCm = kBoxReachCm, void* through = nullptr) {
    g_walk = coop::director::StartBackgroundWalk(at, reachCm, kWalkDeadlineS, false, through);
    g_beatMs = ::GetTickCount64();
    Fact("walking %s by the director", what);
    return g_walk != nullptr;
}

// The walk's state: 0 walking (its bound may have said INVALID), 1 arrived, -1 failed (INVALID said). A walk prints no line
// of its own, so a line every kBeatMs says the drill is alive in it: the rig reads a silence longer than that as a late verdict.
int WalkState(const char* what, const char* neverEnded, const char* failed) {
    const int st = g_walk ? g_walk->state.load() : 2;
    if (st == 0) {
        const uint64_t now = ::GetTickCount64();
        if (now - g_beatMs >= kBeatMs) {
            g_beatMs = now;
            Fact("still walking %s", what);
        }
        Late(neverEnded, kWalkBoundMs);
        return 0;
    }
    if (st == 2) {
        Invalid(failed);
        return -1;
    }
    return 1;
}

// The client's `copy <live> <x> <y> <z> <yaw>` against the host's own place: 1 it stands there, 0 no answer yet, -1 FAIL said.
int JudgeCopy(const char* what) {
    std::string rest;
    if (!Rest("copy ", &rest)) {
        Late("the client never answered the show");
        return 0;
    }
    float v[5];
    if (!Numbers(rest, v, 5)) {
        Invalid("the client's copy line could not be read");
        return -1;
    }
    const bool live = v[0] != 0.f;
    const Place c{v[1], v[2], v[3], v[4]};
    if (!live) {
        Fail("%s: the client holds no copy of the host's Soltomia", what);
        return -1;
    }
    const float dx = c.x - g_hostPlace.x, dy = c.y - g_hostPlace.y, dz = c.z - g_hostPlace.z;
    const float apart = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float yawApart = YawApart(c.yaw, g_hostPlace.yaw);
    if (apart > kPlaceTolCm || yawApart > kYawTolDeg) {
        Fail("%s: the client's copy stands %.1f cm and %.1f degrees from the host's Soltomia (more than %.0f cm or %.0f degrees)",
             what, apart, yawApart, kPlaceTolCm, kYawTolDeg);
        return -1;
    }
    Fact("%s: the copy stands %.1f cm and %.1f degrees from the host's Soltomia", what, apart, yawApart);
    return 1;
}

// ---- the garage door -------------------------------------------------------------------------------------------------------
// The garage door opens the game's way. The Soltomia's box run closes it and puts its keypads off, so the host walks to the
// keypad that gates it (key passlockIn_garage; the door's own passlocks when that key does not resolve), types the keypad's own
// code and accepts. The accept sets the keypad and the door active and, after the keypad's 4 s delay, runs the door's doorOpen:
// that opening fires the door's `opened`, which the host's Soltomia plays its montage on, throws and ends.

ue_wrap::CachedObjRef g_door, g_keypad;
bool g_doorMoved = false;   // isMoving was read set since the code was accepted
bool g_sawEcho = false;     // the typed digits showed on the keypad (a buffer or an open in flight) straight after the typing
std::wstring g_code;        // the keypad's own password, read at run time

std::string DoorLine(void* door) {
    char swing[200];
    ue_wrap::door::DescribeSwing(door, swing, sizeof(swing));
    bool active = false;
    const int act = ue_wrap::door::TryReadActive(door, active) ? (active ? 1 : 0) : -1;
    char buf[520];
    std::snprintf(buf, sizeof(buf), "door=%ls key=%ls %s active=%d", R::ToString(R::NameOf(door)).c_str(),
                  ue_wrap::door::GetKeyString(door).c_str(), swing, act);
    return buf;
}

// The keypad's state as the keypad drill reads it (ReadState), its code included: a dev log line.
std::string KeypadLine(void* lock) {
    PL::State st;
    if (!PL::ReadState(lock, st)) return "keypad unread";
    void* const gated = PL::GatedDoor(lock);
    char buf[520];
    std::snprintf(buf, sizeof(buf), "keypad=%ls key=%ls active=%d buf='%ls' reset=%d entering=%d password='%ls' (%zu digit(s)) gates=%ls",
                  R::ToString(R::NameOf(lock)).c_str(), PL::GetKeyString(lock).c_str(), st.active ? 1 : 0, st.buffer.c_str(),
                  st.isReset ? 1 : 0, PL::IsEntering(lock) ? 1 : 0, st.password.c_str(), st.password.size(),
                  gated ? R::ToString(R::NameOf(gated)).c_str() : L"none");
    return buf;
}

void InvalidDoor(const char* why, void* door, const char* extra = "") {
    char buf[700];
    std::snprintf(buf, sizeof(buf), "%s: %s%s", why, DoorLine(door).c_str(), extra);
    Invalid(buf);
}

void InvalidKeypad(const char* why, void* lock) {
    char buf[700];
    std::snprintf(buf, sizeof(buf), "%s: %s", why, KeypadLine(lock).c_str());
    Invalid(buf);
}

bool ReadDoor(void* door, bool& opened, bool& moving) {
    return ue_wrap::door::TryReadOpen(door, opened) && ue_wrap::door::TryReadMoving(door, moving);
}

// The first live keypad in the door's `passlocks` (a TArray of passwordLock_C pointers: the element pointer, the count, the
// capacity), or null.
void* FirstPasslock(void* door) {
    const int32_t off = door ? R::FindPropertyOffset(R::ClassOf(door), L"passlocks") : -1;
    if (off < 0) return nullptr;
    const uint8_t* const base = static_cast<const uint8_t*>(door) + off;
    void* const* data = nullptr;
    int32_t num = 0, max = 0;
    std::memcpy(&data, base, sizeof(data));
    std::memcpy(&num, base + sizeof(void*), sizeof(num));
    std::memcpy(&max, base + sizeof(void*) + 4, sizeof(max));
    if (num < 0 || num > max || (num > 0 && !data)) return nullptr;
    for (int32_t i = 0; i < num; ++i)
        if (data[i] && R::IsLive(data[i]) && PL::IsPasswordLock(data[i])) return data[i];
    return nullptr;
}

void OpenGarageDoor() {
    void* const actor = LiveOf(kClass).first;
    void* const me = coop::players::Registry::Get().Local();
    void* const door = PtrField(actor, L"door");
    if (!door || !me || !ue_wrap::door::EnsureResolved() || !PL::EnsureResolved())
        return Invalid("the garage door or its keypad did not resolve");
    void* lock = KS::ResolveKeypad(kGarageKeypadKey);
    const char* how = "by its key";
    if (!lock) {
        lock = FirstPasslock(door);
        how = "by the door's passlocks, the key did not resolve";
    }
    if (!lock) return Invalid("no keypad by the key passlockIn_garage and none in the garage door's passlocks");
    PL::State st;
    if (!PL::ReadState(lock, st) || !KK::Typeable(st.password))
        return Invalid("the garage keypad's code is unread or has no digits the keys can type");
    ue_wrap::FVector pos{};
    if (!E::TryGetActorLocation(lock, pos)) return Invalid("the garage keypad's place is unread");
    g_door.Set(door);
    g_keypad.Set(lock);
    g_code = st.password;
    Fact("the garage keypad found %s: %s", how, KeypadLine(lock).c_str());
    Fact("the garage door before the walk: %s", DoorLine(door).c_str());
    if (!StartWalkTo(pos, "to the garage keypad", kKeypadReachCm, lock)) return Invalid("the walk to the garage keypad did not start");
    HGo(HS::WalkKeypad);
}

void DoorStep() {
    void* const door = g_door.Get();
    void* const lock = g_keypad.Get();
    if (!door) return Invalid("the garage door is gone");
    if (!lock) return Invalid("the garage keypad is gone");
    bool opened = false, moving = false;
    PL::State st;
    switch (g_h) {
    case HS::WalkKeypad:
        if (WalkState("to the garage keypad", "the walk to the garage keypad never ended",
                      "the walk to the garage keypad did not arrive") != 1)
            return;
        Fact("at the garage keypad: %s", KeypadLine(lock).c_str());
        HGo(HS::DoorSettle);
        return;
    case HS::DoorSettle: {
        // The Soltomia's box run shut the door: it must be at rest, and shut, before the code goes in.
        if (!ReadDoor(door, opened, moving)) return Invalid("the garage door's state is unread");
        if (moving) {
            if (::GetTickCount64() - g_stepMs > kDoorSwingMs)
                InvalidDoor("the garage door never stopped moving before the code", door);
            return;
        }
        if (opened) return InvalidDoor("the garage door is open before the code: nothing is left for the keypad to open", door);
        KK::TypeAccept(lock, g_code);
        g_sawEcho = PL::ReadState(lock, st) && (!st.buffer.empty() || PL::IsEntering(lock));
        Fact("typed the garage keypad's code '%ls': %s", g_code.c_str(), KeypadLine(lock).c_str());
        HGo(HS::KeypadAccept);
        return;
    }
    case HS::KeypadAccept:
        if (!PL::ReadState(lock, st)) return Invalid("the garage keypad's state is unread");
        if (!st.buffer.empty() || PL::IsEntering(lock)) {
            g_sawEcho = true;
            if (::GetTickCount64() - g_stepMs > kKeypadMs) InvalidKeypad("the garage keypad never settled after the code", lock);
            return;
        }
        if (!g_sawEcho) return InvalidKeypad("the garage keypad showed none of the typed digits", lock);
        if (!st.active) return InvalidKeypad("the garage keypad did not accept its own code", lock);
        Fact("the garage keypad accepted: %s", KeypadLine(lock).c_str());
        Fact("the garage door after the accept: %s", DoorLine(door).c_str());
        g_doorMoved = false;
        HGo(HS::DoorOpening);
        return;
    case HS::DoorOpening:
        if (!ReadDoor(door, opened, moving)) return Invalid("the garage door's state is unread");
        if (moving) {
            g_doorMoved = true;
        } else if (g_doorMoved || opened) {
            // isOpened flips only when the swing ends, so an open door at rest has swung.
            if (!opened) return InvalidDoor("the garage door settled shut after the keypad accepted", door);
            Fact("the garage door opened: %s", DoorLine(door).c_str());
            HGo(HS::WaitEnded);
            return;
        }
        if (::GetTickCount64() - g_stepMs > (g_doorMoved ? kDoorSwingMs : kDoorStartMs))
            InvalidDoor(g_doorMoved ? "the garage door's swing never ended after the keypad accepted"
                                    : "the garage door never moved after the keypad accepted and its 4 s delay",
                        door);
        return;
    default:
        return;
    }
}

void HostStart(coop::net::Session& s) {
    if (ArmOf() == Arm::Join && g_firstLifeDone) {
        // The rejoined client's world is ready and the host's answer to it has been sent (the ready edge's replay runs
        // before this tick sees the slot ready): the Soltomia must still be shown and not yet thrown, or this run
        // measures another state.
        if (!HostMayStart(s)) {
            Late("the rejoined client never became world-ready", kJoinBoundMs);
            return;
        }
        bool live = false, active = false, sponge = false, montage = false;
        SS::HostState(live, active, sponge, montage);
        if (!live || !active || montage) return Invalid("the Soltomia moved on before the rejoin");
        void* const actor = LiveOf(kClass).first;
        if (!ReadPlace(actor, g_hostPlace)) return Invalid("the host's Soltomia's place is unread");
        Fact("the rejoined client's turn: the Soltomia is active at (%.0f,%.0f,%.0f)", g_hostPlace.x, g_hostPlace.y,
             g_hostPlace.z);
        Say(PlaceLine("shown?", g_hostPlace));
        HGo(HS::WaitCopy);
        return;
    }
    if (!HostMayStart(s)) {
        Late("the client never became world-ready", kJoinBoundMs);
        return;
    }
    if (!EF::HostFire(EF::FireKind::RunEvent, L"soltoClean", L"None")) return Invalid("the dev fire of soltoClean was refused");
    Fact("soltoClean fired");
    HGo(HS::WaitActor);
}

void HostStep(coop::net::Session& s) {
    if (g_h != HS::Start && PeerFailed()) return;
    switch (g_h) {
    case HS::Start:
        HostStart(s);
        return;
    case HS::WaitActor: {
        void* const actor = LiveOf(kClass).first;
        if (!actor) {
            Late("no soltomiaCleaning_C appeared after the fire");
            return;
        }
        if (!E::TryGetComponentLocation(PtrField(actor, L"Box"), g_boxAt)) return Invalid("the Soltomia's box is unread");
        if (!StartWalkTo(g_boxAt, "into the Soltomia's box")) return Invalid("the walk to the box did not start");
        HGo(HS::Walk);
        return;
    }
    case HS::Walk:
        if (WalkState("into the box", "the walk to the box never ended", "the walk to the box did not arrive") != 1) return;
        HGo(HS::WaitActive);
        return;
    case HS::WaitActive: {
        bool live = false, active = false, sponge = false, montage = false;
        SS::HostState(live, active, sponge, montage);
        if (!live || !active) {
            Late("the Soltomia never became active in the box");
            return;
        }
        if (!ReadPlace(LiveOf(kClass).first, g_hostPlace)) return Invalid("the host's Soltomia's place is unread");
        Fact("the Soltomia is active at (%.0f,%.0f,%.0f) yaw %.0f", g_hostPlace.x, g_hostPlace.y, g_hostPlace.z, g_hostPlace.yaw);
        Say(PlaceLine("shown", g_hostPlace));
        if (ArmOf() == Arm::Join) {
            g_firstLifeDone = true;
            HGo(HS::WaitLeft);
        } else {
            HGo(HS::WaitCopy);
        }
        return;
    }
    case HS::WaitLeft:
        // The client's own rig-driven exit: its slot is no longer world-ready, and the next connection is the rejoin.
        if (!s.IsSlotWorldReady(1)) HGo(HS::Start);
        else Late("the client never left", kBoundMs);
        return;
    case HS::WaitCopy: {
        const int j = JudgeCopy(g_firstLifeDone ? "the joiner" : "the show");
        if (j <= 0) return;
        if (ArmOf() == Arm::Join) {
            // The copy stands, and the host's answer to the joiner must be the row that makes it (R2-10): shown, no montage.
            const int row = SS::LastJoinRow();
            if (row != 2) return Fail("the joiner's copy stands, but the host's answer to it chose row %d, not row 2", row);
            Pass("the joiner's copy stands at the host's place and yaw, made by the host's row 2 answer to its world-ready");
            return;
        }
        if (ArmOf() == Arm::End) return OpenGarageDoor();
        void* const me = coop::players::Registry::Get().Local();
        const std::vector<ue_wrap::FVector> ring =
            coop::director::ReachableStandpoints(me, g_boxAt, kOutCm, kOutPoints, kBoxReachCm);
        if (ring.empty()) return Invalid("no route reaches a point out of the box");
        if (!StartWalkTo(ring.front(), "out of the box")) return Invalid("the walk out of the box did not start");
        HGo(HS::WalkOut);
        return;
    }
    case HS::WalkOut:
        if (WalkState("out of the box", "the walk out of the box never ended", "the walk out of the box did not arrive") != 1)
            return;
        g_postsOut = SS::BoxPosts();
        if (!StartWalkTo(g_boxAt, "into the Soltomia's box again")) return Invalid("the walk back into the box did not start");
        HGo(HS::WalkBack);
        return;
    case HS::WalkBack:
        if (WalkState("back into the box", "the walk back into the box never ended",
                      "the walk back into the box did not arrive") != 1)
            return;
        HGo(HS::WaitBoxPosts);
        return;
    case HS::WaitBoxPosts:
        // The client's answer is read only once the host's box has run AGAIN since the walker stood outside it, so the
        // second entry is the one counted (one entry can run the box more than once); else a held dedupe proves nothing.
        if (SS::BoxPosts() <= g_postsOut) {
            Late("the host's box never ran again after the walk out");
            return;
        }
        Fact("the host's box ran %u times, %u of them after the walk out", SS::BoxPosts(), SS::BoxPosts() - g_postsOut);
        Say("again");
        HGo(HS::WaitCopies);
        return;
    case HS::WaitCopies: {
        std::string rest;
        if (!Rest("copies ", &rest)) {
            Late("the client never answered the second entry");
            return;
        }
        float v[2];
        if (!Numbers(rest, v, 2)) return Invalid("the client's copies line could not be read");
        const int n = static_cast<int>(v[0]);
        const unsigned ignored = static_cast<unsigned>(v[1]);
        if (n != 1) return Fail("the client holds %d Soltomias after the host entered the box twice, not one", n);
        if (ignored != 0)
            return Fail("the client ignored %u second show(s) for its live copy: the host sent the show twice (its once-per-Soltomia "
                        "send did not hold)", ignored);
        Fact("the client holds one copy and ignored no show");
        OpenGarageDoor();
        return;
    }
    case HS::WalkKeypad:
    case HS::DoorSettle:
    case HS::KeypadAccept:
    case HS::DoorOpening:
        DoorStep();
        return;
    case HS::WaitEnded:
        if (LiveOf(kClass).n > 0) {
            Late("the host's Soltomia never ended after the door opened", kBoundMs);
            return;
        }
        Fact("the host's Soltomia ended");
        Say("ended");
        HGo(HS::WaitEnd);
        return;
    case HS::WaitEnd: {
        std::string rest;
        if (ArmOf() == Arm::End) {
            // The client answers at the host's `ended`, which rides behind cue 131 on the one ordered channel: its copy plays
            // no montage, so a copy still live was not ended by the host's end cue.
            if (!Rest("gone ", &rest)) {
                Late("the client never answered the end");
                return;
            }
            float live = 0.f;
            if (!Numbers(rest, &live, 1)) return Invalid("the client's gone line could not be read");
            if (live != 0.f)
                return Fail("the client's copy, which plays no montage, outlived the host's Soltomia's end: cue 131 did not end it");
            Pass("the client's copy, which plays no montage, was ended by the host's end cue alone");
            return;
        }
        if (!Rest("end ", &rest)) {
            Late("the client never answered the end");
            return;
        }
        float v[2];
        if (!Numbers(rest, v, 2)) return Invalid("the client's end line could not be read");
        const unsigned births = static_cast<unsigned>(v[0]);
        const int sponges = static_cast<int>(v[1]);
        if (births < 1) return Fail("no prop the copy's throw made was ended (births ended %u)", births);
        if (sponges != 1) return Fail("the client holds %d sponges after the host's Soltomia ended, not the host's one", sponges);
        Pass("one copy at the host's place, none ignored, its throw's prop ended, gone at the end, and the host's one sponge held");
        return;
    }
    }
}

void ResetHost() {
    g_h = HS::Start;
    g_walk.reset();
    g_door.Reset();
    g_keypad.Reset();
    g_sawEcho = false;
    g_code.clear();
    g_doorMoved = false;
    g_boxAt = ue_wrap::FVector{};
    g_hostPlace = Place{};
}

// ---- the client -----------------------------------------------------------------------------------------------------------

enum class CS { WaitReady, WaitShown, WaitAgain, WaitEnded, WaitGone };
CS g_c = CS::WaitReady;

void CGo(CS s) {
    g_c = s;
    Go();
}

std::string CopyLine() {
    bool live = false, montage = false;
    float x = 0.f, y = 0.f, z = 0.f, yaw = 0.f;
    SS::CopyState(live, x, y, z, yaw, montage);
    char buf[120];
    std::snprintf(buf, sizeof(buf), "copy %d %.2f %.2f %.2f %.2f", live ? 1 : 0, x, y, z, yaw);
    return buf;
}

void ClientStep() {
    if (g_c != CS::WaitReady && PeerFailed()) return;
    switch (g_c) {
    case CS::WaitReady:
        if (!ClientMayStart()) {
            Late("the client's world never became ready", kJoinBoundMs);
            return;
        }
        Fact("in the host's world");
        CGo(CS::WaitShown);
        return;
    case CS::WaitShown: {
        std::string rest;
        // The rejoined client's answer: the host asked after its ready edge, whose replay came before the line.
        if (Rest("shown? ", &rest)) {
            Say(CopyLine());
            Fact("answered the host's ask");
            g_ended = true;
            return;
        }
        if (!Rest("shown ", &rest)) {
            Late("the host never said its Soltomia was shown");
            return;
        }
        if (ArmOf() == Arm::Join) {
            // The first life of the join arm: nothing is read; the rig ends this process on this line and starts the next.
            UE_LOGI("soltomia-drill: CLIENT leaving");
            g_ended = true;
            return;
        }
        Say(CopyLine());
        Fact("answered the show");
        // The end arm skips the second entry: its one question is what ends a copy that plays no montage.
        CGo(ArmOf() == Arm::End ? CS::WaitEnded : CS::WaitAgain);
        return;
    }
    case CS::WaitAgain: {
        if (!Seen("again")) {
            Late("the host never walked back into the box");
            return;
        }
        const int n = LiveOf(kClass).n;
        const unsigned ignored = SS::ShowsIgnored();
        Say("copies " + std::to_string(n) + " " + std::to_string(ignored));
        Fact("%d copies, %u show(s) ignored", n, ignored);
        CGo(CS::WaitEnded);
        return;
    }
    case CS::WaitEnded:
        if (!Seen("ended")) {
            Late("the host's Soltomia never ended", kBoundMs);
            return;
        }
        if (ArmOf() == Arm::End) {
            // The cue 131 of the host's end came before this line on the one ordered channel: read the copy now, no wait.
            bool live = false, montage = false;
            float x = 0.f, y = 0.f, z = 0.f, yaw = 0.f;
            SS::CopyState(live, x, y, z, yaw, montage);
            Say(std::string("gone ") + (live ? "1" : "0"));
            Fact("the host's Soltomia ended: the copy is %s", live ? "still live" : "gone");
            g_ended = true;
            return;
        }
        CGo(CS::WaitGone);
        return;
    case CS::WaitGone: {
        // Two states, each an event: the copy is gone, and the host's sponge from the prop lane is here.
        bool live = false, montage = false;
        float x = 0.f, y = 0.f, z = 0.f, yaw = 0.f;
        SS::CopyState(live, x, y, z, yaw, montage);
        const int sponges = LiveOf(kSponge).n;
        if (live || sponges < 1) {
            Late(live ? "the client's copy never ended" : "the host's sponge never arrived on the client");
            return;
        }
        const unsigned births = SS::CopyBirthsEnded();
        Say("end " + std::to_string(births) + " " + std::to_string(sponges));
        Fact("copy gone, %u prop(s) its throw made ended, %d sponge(s)", births, sponges);
        g_ended = true;
        return;
    }
    }
}

void ResetClient() { g_c = CS::WaitReady; }

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || ArmOf() == Arm::Off || g_ended) return;
    if (!g_armed) {
        g_armed = true;
        Go();
        DC::SeenHas(kPrefix);   // the first read starts the chat history
        if (ArmOf() == Arm::End && !coop::roster::LocalIsHost()) SS::HoldCopyStill();
    }
    if (coop::roster::LocalIsHost()) HostStep(*session);
    else ClientStep();
}

void OnDisconnect() {
    g_ended = g_armed = false;
    g_stepMs = 0;
    ResetHost();
    ResetClient();
}

}  // namespace coop::dev::soltomia_drill
