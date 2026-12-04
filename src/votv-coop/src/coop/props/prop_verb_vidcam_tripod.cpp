// coop/props/prop_verb_vidcam_tripod.cpp -- the prop verb lane's camcorder tripod (prop_vidcamTripod_C, and its subclasses).
//
// 0.9.0n prop_vidcamTripod_C: its turns (ActionName rotX+/-, rotY+/-, rotZ+/-, and the wheel while it is used) step
// `angle_x`, `angle_y` and `angle_z` and run setAngle, which clamps them (x to 45, y to 90, z round 360) and turns its `axis`,
// its camcorder with it.
//
// A client's own turn of a keyed tripod runs on its copy, and its angles are told to the host, packed in the ask's three
// argument bytes; the host turns its own (the camcorder on it is the host's, driven from there). The turns come as fast as
// the wheel steps, each only when the angles moved, so the verb is judged at the receive edge. The angles are the tripod's
// state: the core's sweep names them to every player (a change of the value is a change), and a copy turns to them.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>
#include <unordered_map>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowTripodAngle, "prop_verb_sync", L"prop_vidcamTripod_C", L"setAngle", Declared);
constexpr int kTagTripodAngle = 0x5056532D;

constexpr const wchar_t* kTripod = L"prop_vidcamTripod_C";
constexpr const wchar_t* kClasses[] = {kTripod, nullptr};
constexpr uint8_t kKindTripod = 25;
constexpr uint8_t kOpTurn = 25;
constexpr float kReachCm = 400.f;

bool g_settled = false;
// Writes a tripod's angles and turns it, the game's own setAngle; `g_turning` keeps that call from being told again.
bool g_turning = false;
std::unordered_map<uint32_t, uint32_t> g_turnTold;  // CLIENT: the angles last told per tripod

// A tripod's three angles in 24 bits: x + 45 in 7, y + 90 in 8, z in 9; false when one is outside the game's clamp.
bool PackAngles(void* tripod, uint32_t& out) {
    const int32_t* const x = IntAt(tripod, L"angle_x");
    const int32_t* const y = IntAt(tripod, L"angle_y");
    const int32_t* const z = IntAt(tripod, L"angle_z");
    if (!x || !y || !z || *x < -45 || *x > 45 || *y < -90 || *y > 90 || *z < 0 || *z >= 360) return false;
    out = static_cast<uint32_t>(*x + 45) | (static_cast<uint32_t>(*y + 90) << 7) | (static_cast<uint32_t>(*z) << 15);
    return true;
}
bool UnpackAngles(uint32_t v, int32_t& x, int32_t& y, int32_t& z) {
    x = static_cast<int32_t>(v & 0x7F) - 45;
    y = static_cast<int32_t>((v >> 7) & 0xFF) - 90;
    z = static_cast<int32_t>((v >> 15) & 0x1FF);
    return v < (1u << 24) && x <= 45 && y <= 90 && z < 360;
}

void TurnTo(void* tripod, int32_t x, int32_t y, int32_t z) {
    int32_t* const ax = IntAt(tripod, L"angle_x");
    int32_t* const ay = IntAt(tripod, L"angle_y");
    int32_t* const az = IntAt(tripod, L"angle_z");
    if (!ax || !ay || !az) return;
    *ax = x;
    *ay = y;
    *az = z;
    g_turning = true;
    Run0(tripod, L"setAngle");
    g_turning = false;
}

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kTripod) ? kKindTripod : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindTripod; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    // Its angles, packed.
    uint32_t packed = 0;
    p.flags = 0;
    p.value = PackAngles(prop, packed) ? static_cast<int32_t>(packed) : -1;
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: a turn is its look either way*/) {
    int32_t x = 0, y = 0, z = 0;
    uint32_t now = 0;
    if (p.value < 0 || !UnpackAngles(static_cast<uint32_t>(p.value), x, y, z)) return;
    if (PackAngles(prop, now) && now == static_cast<uint32_t>(p.value)) return;
    TurnTo(prop, x, y, z);
    g_turnTold[p.eid] = static_cast<uint32_t>(p.value);
}

// No flags; its angles packed, or -1 when the host's did not read.
bool Valid(const N::PropVerbStatePayload& p) {
    int32_t x = 0, y = 0, z = 0;
    if (p.flags != 0 || p.granted != 0) return false;
    return p.value == -1 || (p.value >= 0 && UnpackAngles(static_cast<uint32_t>(p.value), x, y, z));
}

bool OwnsVerb(uint8_t op) { return op == kOpTurn; }
float ReachOf(uint8_t op) { return op == kOpTurn ? kReachCm : 0.f; }
bool Immediate(uint8_t op) { return op == kOpTurn; }

// HOST: a client's turn, its sender in reach of the tripod: the angles from its three argument bytes, turned to on the
// host's copy, which the clients are told.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const uint32_t turn =
        static_cast<uint32_t>(p.arg[0]) | (static_cast<uint32_t>(p.arg[1]) << 8) | (static_cast<uint32_t>(p.arg[2]) << 16);
    int32_t x = 0, y = 0, z = 0;
    if (p.op != kOpTurn || !IsKind(prop, kTripod) || !UnpackAngles(turn, x, y, z)) {
        Refuse(s, slot, eid, Why::BadOp, prop);  // no tripod, or angles out of range
        return true;
    }
    TurnTo(prop, x, y, z);
    ++CountsRef().ran;
    Changed(prop);
    return true;
}

// ---- the watch ----

// CLIENT: its own turn of a keyed tripod ran here, and its angles are told to the host, which turns its own (the camcorder on
// it is the host's, driven from there); the host names the angles to every player.
void OnTripodAnglePost(const sg::Call& c) {
    if (g_turning || !Live() || !IsKind(c.object, kTripod)) return;
    const uint32_t eid = EidOf(c.object);
    uint32_t packed = 0;
    if (!eid || !PackAngles(c.object, packed)) return;
    const auto it = g_turnTold.find(eid);
    if (it != g_turnTold.end() && it->second == packed) return;
    g_turnTold[eid] = packed;
    if (Ask(c.object, kOpTurn, static_cast<uint8_t>(packed & 0xFF), static_cast<uint8_t>((packed >> 8) & 0xFF),
            static_cast<uint8_t>((packed >> 16) & 0xFF)))
        UE_LOGI("prop_verb: CLIENT a tripod's turn at eid %u -- told the host", eid);
}

const Watch kWatches[] = {
    {&kRowTripodAngle, kTagTripodAngle, nullptr, &OnTripodAnglePost},
};

void Install() {
    static bool s_installed = false;
    if (s_installed) return;
    s_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the camcorder tripod");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the camcorder tripod");
    return g_settled;
}

void Reset() { g_turnTold.clear(); }

}  // namespace

const Family kVidcamTripod{.name = L"the camcorder tripod",
                           .classes = kClasses,
                           .kindOf = &KindOf,
                           .ownsKind = &OwnsKind,
                           .read = &Read,
                           .write = &Write,
                           .valid = &Valid,
                           .swept = true,
                           .judge = &Judge,
                           .ownsVerb = &OwnsVerb,
                           .reachOf = &ReachOf,
                           .immediate = &Immediate,
                           .install = &Install,
                           .settle = &Settle,
                           .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
