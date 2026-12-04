// coop/props/prop_verb_lambert_clock.cpp -- the prop verb lane's Lambert (prop_lambert_C) and table clock
// (prop_tableclock_C, and its subclasses).
//
// 0.9.0n prop_lambert_C: its `healing` heals this machine's own player whenever any pawn stands within 250 cm, a puppet
// too, so a player anywhere healed while another stood at it. Every machine runs it only while its own player is there.
// prop_tableclock_C: its alarm is its hour (`alarmHour`), minute (`alarmMin`), switch (`alarm`) and ringing (`ringing`);
// setAlarmed applies them. A client's change (its menu, its switch, a stop of its ringing) is found by a poll of its clocks
// every half second and asked of the host with the packed alarm (op 31), whose copy takes it; the sweep names it to every
// player. The ringing starts on every copy by itself at the same world time: only its stop is a change to tell.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

// prop_lambert_C: its `healing` heals this machine's own player whenever any pawn stands within 250 cm, a puppet too, so a
// player anywhere healed while another stood at it. Every machine runs it only while its own player is there.
UE_FACT_FN(kRowLambertHeal, "prop_verb_sync", L"prop_lambert_C", L"healing", Declared);
constexpr int kTagLambertHeal = 0x5056533D;  // 'PVS'

constexpr const wchar_t* kClock = L"prop_tableclock_C";
constexpr const wchar_t* kClasses[] = {kClock, nullptr};
constexpr uint8_t kKindClock = 35;
constexpr uint8_t kOpClock = 31;
constexpr float kReachCm = 400.f;
constexpr float kHealCm = 290.f;         // its 250, and a body's half
constexpr uint64_t kClockPollMs = 500;   // a client's clocks are read twice a second
constexpr uint32_t kRinging = 1u << 12;  // the packed alarm's ringing bit
constexpr uint32_t kClockBits = 0x1FFFu;

bool g_installed = false;
bool g_settled = false;

// ---- the table clock's alarm ----

// A table clock's alarm as the wire packs it: the hour (5 bits), the minute (6), the alarm set (1) and its ringing (1).
uint32_t PackClock(void* o) {
    const int32_t* const h = IntAt(o, L"alarmHour");
    const int32_t* const m = IntAt(o, L"alarmMin");
    return static_cast<uint32_t>((h ? *h : 0) & 31) | (static_cast<uint32_t>((m ? *m : 0) & 63) << 5) |
           (GetBool(o, L"alarm") ? 1u << 11 : 0u) | (GetBool(o, L"ringing") ? kRinging : 0u);
}
void WriteClock(void* o, uint32_t v) {
    if (int32_t* const h = IntAt(o, L"alarmHour")) *h = static_cast<int32_t>(v & 31);
    if (int32_t* const m = IntAt(o, L"alarmMin")) *m = static_cast<int32_t>((v >> 5) & 63);
    if (bool* const a = BoolAt(o, L"alarm")) *a = ((v >> 11) & 1) != 0;
    if (bool* const r = BoolAt(o, L"ringing")) *r = ((v >> 12) & 1) != 0;
    Run0(o, L"setAlarmed");
}
// The flags the sweep compares: the alarm set and its ringing, and the hour with the minute's low bit.
uint8_t ClockFlags(uint32_t v) { return static_cast<uint8_t>(((v >> 11) & 3) | ((v & 0x3F) << 2)); }

// CLIENT: each table clock's alarm as the host last named it; a change here (its menu, its switch, a stop) is asked.
std::unordered_map<void*, uint32_t> g_clockKnown;
uint64_t g_clockPollAt = 0;

void ClientClocks(uint64_t now) {
    if (now < g_clockPollAt) return;
    g_clockPollAt = now + kClockPollMs;
    static std::vector<void*> clocks;
    for (void* o : InstancesOf(kClock, true, clocks)) {
        if (!o || !EidOf(o)) continue;
        const uint32_t v = PackClock(o);
        const auto it = g_clockKnown.find(o);
        if (it == g_clockKnown.end()) {
            g_clockKnown[o] = v;
            continue;
        }
        // The ringing starts on every copy by itself, at the same world time: only its stop is a change to tell.
        const uint32_t mask = (it->second & kRinging) && !(v & kRinging) ? kClockBits : 0xFFFu;
        if ((v & mask) == (it->second & mask)) continue;
        if (Ask(o, kOpClock, static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF))) it->second = v;
    }
}

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kClock) ? kKindClock : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindClock; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    const uint32_t v = PackClock(prop);
    p.value = static_cast<int32_t>(v);
    p.flags = ClockFlags(v);
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: the alarm is its state either way*/) {
    const uint32_t v = static_cast<uint32_t>(p.value) & kClockBits;
    if (PackClock(prop) != v) WriteClock(prop, v);
    g_clockKnown[prop] = v;
}

bool Valid(const N::PropVerbStatePayload& p) {
    return p.granted == 0 && p.value >= 0 && p.value <= static_cast<int32_t>(kClockBits) &&
           p.flags == ClockFlags(static_cast<uint32_t>(p.value));
}

bool OwnsVerb(uint8_t op) { return op == kOpClock; }
float ReachOf(uint8_t op) { return op == kOpClock ? kReachCm : 0.f; }

// HOST: a client's alarm (arg[0..1], the packed alarm), its sender in reach of the clock: the sweep names it to every player.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const uint32_t v = static_cast<uint32_t>(p.arg[0]) | (static_cast<uint32_t>(p.arg[1]) << 8);
    if (p.op != kOpClock || !IsKind(prop, kClock) || p.arg[2] || v > kClockBits) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    WriteClock(prop, v);
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's alarm %u:%02u (set=%u ringing=%u) of table clock eid %u ran",
            static_cast<unsigned>(slot), v & 31, (v >> 5) & 63, (v >> 11) & 1, (v >> 12) & 1, eid);
    Changed(prop);
    return true;
}

// ---- the watch ----

// EVERY PEER: a Lambert heals this machine's own player only while that player stands at it.
sg::Verdict OnLambertHealPre(const sg::Call& c) {
    if (!(IsHost() || IsClient()) || !c.object) return sg::Verdict::Run;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector a{}, b{};
    if (!me || !E::TryGetActorLocation(me, a) || !E::TryGetActorLocation(c.object, b)) return sg::Verdict::Cancel;
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= kHealCm * kHealCm ? sg::Verdict::Run : sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowLambertHeal, kTagLambertHeal, &OnLambertHealPre, nullptr},
};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the Lambert and the table clock");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the Lambert and the table clock");
    return g_settled;
}

void Tick(uint64_t nowMs) {
    if (Live()) ClientClocks(nowMs);
}

void Reset() {
    g_clockKnown.clear();
    g_clockPollAt = 0;
}

}  // namespace

const Family kLambertClock{.name = L"the Lambert and the table clock",
                           .classes = kClasses,
                           .kindOf = &KindOf,
                           .ownsKind = &OwnsKind,
                           .read = &Read,
                           .write = &Write,
                           .valid = &Valid,
                           .swept = true,
                           .flagsOnly = false,
                           .judge = &Judge,
                           .ownsVerb = &OwnsVerb,
                           .reachOf = &ReachOf,
                           .install = &Install,
                           .settle = &Settle,
                           .tick = &Tick,
                           .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
