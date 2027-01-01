// coop/dev/wheel_wash_drill.cpp -- see coop/dev/wheel_wash_drill.h.
//
// The host orders one act at a time and, once slot 1 says its copy has the host's answer, judges it by the value slot 1 then
// shows. A bound only says INVALID.

#include "coop/dev/wheel_wash_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/dev/drill_ground.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::wheel_wash_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace E  = ue_wrap::engine;
namespace KD = coop::prop_act_kit::dev;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "wheelwash";

// Host to slot 1: kGo with the case, kSettled with it once the host has taken slot 1's act. Slot 1 to the host: kReady with
// the value it starts from, kActed with the case once every ask of its act is answered, kDone with the value it shows once
// the host's answer is in, values in thousandths; kStuck with its step when it could not go on.
constexpr uint32_t kEnded = 1, kGo = 2, kReady = 3, kDone = 4, kStuck = 5, kActed = 6, kSettled = 7;
constexpr uint64_t kBoundMs = 90000, kGuestBoundMs = 45000, kStrokeMs = 700;
constexpr float kLeast = 0.05f;    // an act must have changed the value by this much
constexpr float kSame = 0.02f;     // two copies this near are the same
constexpr float kStrength = 30.f;  // a sponge's own is 1.5: a wash then takes a few strokes

// Slot 1 washes with a sponge; slot 1 runs the wash with an empty hand, which the host must refuse; the host's own act. Then the same
// of the repair, the refused one first: the host judges it by the last thing slot 1 held, which is the sponge until it takes the toolbox.
enum class Act : uint8_t { Wash, Bare, Host, BareFix, Fix, HostFix };
constexpr bool IsFix(Act a) { return a == Act::BareFix || a == Act::Fix || a == Act::HostFix; }
constexpr bool IsBare(Act a) { return a == Act::Bare || a == Act::BareFix; }
constexpr bool IsHosts(Act a) { return a == Act::Host || a == Act::HostFix; }
struct Case {
    Act act;
    const wchar_t* cls;
    float start;
    const char* name;
};
constexpr Case kCases[] = {{Act::Wash, L"prop_atvWheel_C", 0.95f, "a guest's wash of the wheel"},
                           {Act::Bare, L"prop_atvWheel_C", 0.95f, "a guest's wash with an empty hand"},
                           {Act::Host, L"prop_atvWheel_C", 0.95f, "the host's wash of the wheel"},
                           {Act::BareFix, L"prop_atvWheel_C", 0.3f, "a guest's repair with no toolbox"},
                           {Act::Fix, L"prop_atvWheel_C", 0.3f, "a guest's repair of the wheel"},
                           {Act::HostFix, L"prop_atvWheel_C", 0.3f, "the host's repair of the wheel"}};

coop::net::Session* g_session = nullptr;
bool g_started = false, g_ended = false;
int g_step = 0, g_strokes = 0;
size_t g_case = 0;
uint32_t g_markBase = 0;
uint64_t g_stepAt = 0, g_strokeAt = 0;
float g_before = 0.f;
ue_wrap::CachedObjRef g_thing;
KD::Seen g_seenAt;   // CLIENT: the asks and answers counted before the case's act

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::wheel_wash_drill);
    return on;
}

void Go(int step) {
    g_step = step;
    g_stepAt = ::GetTickCount64();
}
bool Past(uint64_t ms) { return ::GetTickCount64() - g_stepAt > ms; }

void Say(uint32_t word, uint32_t value = 0) {
    const uint32_t token = (word << 24) | (value & 0xFFFFFFu);
    if (g_session->role() == coop::net::Role::Host) DM::SendToSlot(*g_session, 1, DM::Tag::kWheelWash, token);
    else DM::Send(*g_session, DM::Tag::kWheelWash, token);
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    RV::Say(kTag, o, fmt, args...);
    Say(kEnded);
    g_ended = true;
}

std::vector<uint32_t> Heard(uint32_t word) {
    std::vector<uint32_t> all;
    const uint32_t n = DM::Count(DM::Tag::kWheelWash) - g_markBase;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t t = DM::TokenAt(DM::Tag::kWheelWash, g_markBase + k);
        if ((t >> 24) == word) all.push_back(t & 0xFFFFFFu);
    }
    return all;
}

uint32_t Milli(float v) { return static_cast<uint32_t>(std::lround((v < 0.f ? 0.f : v) * 1000.f)); }
float Back(uint32_t v) { return static_cast<float>(v) / 1000.f; }

float* FloatOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<char*>(obj) + off) : nullptr;
}
// What the case is about: the dirt (0 to 1), or the durability as a part of its 100.
float Value() {
    const bool wear = IsFix(kCases[g_case].act);
    const float* const v = FloatOf(g_thing.Get(), wear ? L"durability" : L"dirt");
    return v ? (wear ? *v / 100.f : *v) : -1.f;
}
void SetValue(float to) {
    void* const thing = g_thing.Get();
    const bool wear = IsFix(kCases[g_case].act);
    float* const v = FloatOf(thing, wear ? L"durability" : L"dirt");
    if (!v) return;
    *v = wear ? to * 100.f : to;
    const int32_t fixes = wear ? R::FindPropertyOffset(R::ClassOf(thing), L"fixes") : -1;
    if (fixes >= 0) *reinterpret_cast<int32_t*>(static_cast<char*>(thing) + fixes) = 2;   // a wheel with none left takes no repair
    ue_wrap::component_calls::CallParamlessNamed(thing, L"updDirt");
}

// The wheel's own toolboxFix, as a finished repair runs it.
bool Repair(void* toolbox) {
    void* const thing = g_thing.Get();
    ue_wrap::ParamFrame f(thing ? R::FindDispatchFunctionCached(R::ClassOf(thing), L"toolboxFix") : nullptr);
    return f.valid() && (!toolbox || f.Set<void*>(L"toolbox", toolbox)) && ue_wrap::Call(thing, f) && f.Get<bool>(L"return");
}

// The thing's own cleanSponge, as a sponge calls it, with no sponge.
bool Clean(void* player, float strength) {
    void* const thing = g_thing.Get();
    ue_wrap::ParamFrame f(thing ? R::FindDispatchFunctionCached(R::ClassOf(thing), L"cleanSponge") : nullptr);
    return f.valid() && f.Set<float>(L"clean", strength) && (!player || f.Set<void*>(L"player", player)) && ue_wrap::Call(thing, f);
}

void* Lay(const wchar_t* name, const ue_wrap::FVector& at) {
    namespace CR = ue_wrap::class_resolve;
    void* const cls = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate).cls;
    const ue_wrap::FRotator rot{0.f, 0.f, 0.f};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(cls, a);
    return E::FinishDeferredSpawn(a, at, rot) ? a : nullptr;
}

// Laid once, on open ground, and used by every case once it lies still and slot 1 has been told of it. Its place says so: an
// ATV's root reports no velocity.
void* HostThing(void* me, const Case& c) {
    namespace DG = coop::dev::drill_ground;
    static bool s_laid = false;
    static uint64_t s_at = 0;
    static DG::Settle s_rest;
    if (!s_laid) {
        ue_wrap::FVector mine{}, spot{};
        if (!E::TryGetActorLocation(me, mine)) return nullptr;
        s_laid = true;
        s_at = ::GetTickCount64();
        void* const made = DG::FindSpot(me, mine, 300.f, c.cls, 1000.f, "WHEEL-WASH-DRILL", spot) ? Lay(c.cls, {spot.X, spot.Y, spot.Z + 40.f}) : nullptr;
        if (!made) {
            End(RV::Outcome::Invalid, "no %s could be laid near the host", c.name);
            return nullptr;
        }
        g_thing.Set(made);
        UE_LOGI("[WHEEL-WASH-DRILL] [H] laid at (%.0f,%.0f,%.0f)", spot.X, spot.Y, spot.Z);
    }
    void* const thing = g_thing.Get();
    ue_wrap::FVector at{};
    if (!thing || !E::TryGetActorLocation(thing, at)) return nullptr;
    return DG::Stable(s_rest, at, /*bodyAtRest*/true, 60) && ::GetTickCount64() - s_at > 5000 ? thing : nullptr;
}

// The value set by hand is told as the wheel's state.
void HostStart(const Case& c) {
    SetValue(c.start);
    coop::prop_act_state::Changed(g_thing.Get());
}
bool HostAct(const Case& c) { return IsFix(c.act) ? Repair(nullptr) : Clean(nullptr, 20.f); }
void* GuestThing(const Case& c, const ue_wrap::FVector& mine) { return coop::dev::drill_ground::NearestOf(c.cls, mine, 500.f); }
void GuestStart(const Case&) {}
bool GuestReady(void*, const Case&) { return true; }
void GuestEnd(void*) {}

bool CentreOf(void* thing, ue_wrap::FVector& c) {
    ue_wrap::FVector half{};
    return thing && E::GetActorBounds(thing, true, c, half);
}

// A checked floor within a sponge's reach of the thing, from where a view meets the thing first.
bool StandBy(void* walker, void* thing, ue_wrap::FVector& at) {
    ue_wrap::FVector c{};
    if (!CentreOf(thing, c)) return false;
    constexpr uint8_t kSolid[5] = {0, 1, 2, 3, 4};  // static, dynamic, pawn, physics body, vehicle
    const char* why = "";
    for (const float down : {0.f, 60.f, 120.f})
        for (float r = 70.f; r <= 190.f; r += 20.f)
            for (int k = 0; k < 12; ++k) {
                const float w = static_cast<float>(k) * 0.5236f;
                ue_wrap::trace::Hit hit;
                if (coop::director::CheckedStand(walker, {c.X + r * std::cos(w), c.Y + r * std::sin(w), c.Z - down}, c.Z - down, nullptr, &at, &why) &&
                    ue_wrap::trace::SphereHitForObjects(walker, {at.X, at.Y, at.Z + 64.f}, c, 8.f, kSolid, 5, nullptr, 0, &hit) &&
                    hit.actor == thing && hit.distance < 170.f)
                    return true;
            }
    UE_LOGW("[WHEEL-WASH-DRILL] [H] no place by the %s: %s", kCases[g_case].name, why);
    return false;
}

bool GuestIn(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

void HostTick(coop::net::Session& s) {
    if (const auto stuck = Heard(kStuck); !stuck.empty())
        return End(RV::Outcome::Invalid, "slot 1 could not go on with the %s, at its step %u", kCases[g_case].name, stuck[0]);
    const Case& c = kCases[g_case];
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    if (g_step > 0 && Past(kBoundMs)) return End(RV::Outcome::Invalid, "the %s: no end of the host's step %d", c.name, g_step);
    switch (g_step) {
    case 0: {
        if (!coop::host_world_settle::Settled() || !GuestIn(s)) {
            g_stepAt = ::GetTickCount64();
            return;
        }
        if (Past(kBoundMs)) return End(RV::Outcome::Invalid, "the %s: nothing at rest to wash", c.name);
        void* const thing = HostThing(me, c);
        if (!thing) return;
        g_thing.Set(thing);
        ue_wrap::FVector at{};
        if (!StandBy(me, thing, at) || !coop::teleport_client::OrderToPose(s, 1, at, {0.f, 0.f, 0.f}))
            return End(RV::Outcome::Invalid, "slot 1 could not be sent to the %s", c.name);
        HostStart(c);
        Say(kGo, static_cast<uint32_t>(g_case));
        return Go(1);
    }
    case 1:   // slot 1 stands by its copy, which shows the start
        if (Heard(kReady).size() <= g_case || std::fabs(Value() - c.start) > kSame) return;
        g_before = Value();
        if (IsHosts(c.act)) {
            if (!HostAct(c) || std::fabs(Value() - g_before) < kLeast)
                return End(RV::Outcome::Invalid, "the host's own act on the %s changed nothing (%.3f)", c.name, Value());
        }
        return Go(2);
    case 2:   // slot 1's asks are behind its word, so what the host answered is sent ahead of this one
        if (Heard(kActed).size() <= g_case) return;
        Say(kSettled, static_cast<uint32_t>(g_case));
        return Go(3);
    case 3: {
        if (Heard(kDone).size() <= g_case) return;
        const float theirs = Back(Heard(kDone)[g_case]), now = Value();
        const bool changed = std::fabs(now - g_before) >= kLeast;
        const bool ok = std::fabs(theirs - now) <= kSame && changed == !IsBare(c.act);
        UE_LOGI("[WHEEL-WASH-DRILL] [H] %s: the host's %.3f -> %.3f, slot 1's %.3f", c.name, g_before, now, theirs);
        if (!ok) return End(RV::Outcome::Fail, "%s: the host's went %.3f -> %.3f and slot 1's shows %.3f", c.name, g_before, now, theirs);
        if (++g_case < std::size(kCases)) return Go(0);
        return End(RV::Outcome::Pass, "both copies agree after each of %zu acts", g_case);
    }
    default:
        return;
    }
}

void Stuck(const char* what) {
    UE_LOGW("[WHEEL-WASH-DRILL] [C] %s: %s", kCases[g_case].name, what);
    Say(kStuck, static_cast<uint32_t>(g_step));
    Go(99);
}

// One press of the sponge in the hand, the view on the thing, left and right of its middle by turns: a wash needs a new place.
void Stroke(void* me) {
    ue_wrap::FVector eye{}, c{};
    void* const hand = coop::hand_item::LocalHandActor();
    if (!hand || !CentreOf(g_thing.Get(), c) || !E::ReadMainPlayerCameraLocation(me, eye)) return;
    const float side = g_strokes % 2 ? 5.f : -5.f;
    E::SetControlRotation(E::GetController(me), coop::director::LookAt(eye, {c.X + side, c.Y + side, c.Z}));
    if (::GetTickCount64() < g_strokeAt) return;
    g_strokeAt = ::GetTickCount64() + kStrokeMs;
    ++g_strokes;
    if (float* const v = FloatOf(hand, L"strength")) *v = kStrength;
    if (float* const v = FloatOf(hand, L"power")) *v = 1.f;   // each stroke dries it
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(hand), L"playerHandUse_LMB"));
    if (f.valid() && f.Set<void*>(L"player", me)) ue_wrap::Call(hand, f);
}

void ClientTick() {
    if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) return;
    void* const me = coop::players::Registry::Get().Local();
    if (!me || g_step == 99 || g_case >= std::size(kCases)) return;
    const Case& c = kCases[g_case];
    if (g_step > 0 && Past(kGuestBoundMs)) return Stuck("no way on in time");
    if (g_step > 1 && !g_thing.Get()) return Stuck("its copy is gone");
    switch (g_step) {
    case 0:
        if (Heard(kGo).size() > g_case) Go(1);
        return;
    case 1: {   // it stands where the host sent it, its copy found
        ue_wrap::FVector mine{};
        void* const thing = Past(1500) && E::TryGetActorLocation(me, mine) ? GuestThing(c, mine) : nullptr;
        if (!thing) return;
        g_thing.Set(thing);
        GuestStart(c);
        const wchar_t* const item = c.act == Act::Wash ? L"sponge" : c.act == Act::Fix ? L"toolbox" : L"None";
        const wchar_t* const cls = c.act == Act::Wash ? L"prop_sponge_C" : c.act == Act::Fix ? L"prop_toolbox_C" : nullptr;
        if (!coop::dev::drill_hand::TakeIntoHandNow(item, cls))
            return Stuck("its hand did not take what the act needs");
        return Go(2);
    }
    case 2:
        if (!GuestReady(me, c) || std::fabs(Value() - c.start) > kSame || !Past(1000)) return;
        g_before = Value();
        g_strokes = 0;
        g_seenAt = KD::Read();
        Say(kReady, Milli(g_before));
        return Go(c.act == Act::Wash ? 3 : 4);
    case 3:   // until its own copy shows the wash
        if (std::fabs(Value() - g_before) < 0.3f) {
            if (g_strokes > 25) return Stuck("25 strokes washed nothing");
            return Stroke(me);
        }
        coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        return Go(5);
    case 4:
        if (c.act == Act::Bare && (!Clean(me, 20.f) || std::fabs(Value() - g_before) < kLeast)) return Stuck("its bare wash did not run");
        if (c.act == Act::BareFix && !Repair(nullptr)) return Stuck("its repair with no toolbox did not run");
        if (c.act == Act::Fix) {
            void* const toolbox = coop::hand_item::LocalHandActor();
            if (!toolbox || !Repair(toolbox)) return Stuck("its repair did not run");
            coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
        }
        return Go(5);
    case 5: {   // every ask of its act is out and answered: one is open at a time, and a reply asks what is still owed
        if (coop::prop_act_request::InFlight(static_cast<uint8_t>(coop::net::PropActFamily::Wheel))) return;
        const KD::Seen seen = KD::Read();   // an ask closed by its time bound is none of the answers
        if (seen.replies - g_seenAt.replies < seen.asked - g_seenAt.asked)
            return Stuck("an ask of its act ended by its time bound, unanswered");
        Say(kActed, static_cast<uint32_t>(g_case));
        return Go(6);
    }
    case 6:   // what it shows once the host has taken the act, its answer ahead of the word
        if (Heard(kSettled).size() <= g_case) return;
        UE_LOGI("[WHEEL-WASH-DRILL] [C] %s: %.3f -> %.3f after %d stroke(s)", c.name, g_before, Value(), g_strokes);
        Say(kDone, Milli(Value()));
        GuestEnd(me);
        ++g_case;
        return Go(0);
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On() || g_ended) return;
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kWheelWash);
        Go(0);
    }
    if (!Heard(kEnded).empty()) {
        g_ended = true;
        return;
    }
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else if (coop::players::Registry::Get().LocalPeerId() == 1) ClientTick();
}

}  // namespace coop::dev::wheel_wash_drill
