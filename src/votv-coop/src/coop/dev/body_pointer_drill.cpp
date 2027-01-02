// coop/dev/body_pointer_drill.cpp -- see coop/dev/body_pointer_drill.h. A bound only says INVALID.

#include "coop/dev/body_pointer_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/stand_check.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/devices/laptop_widget.h"
#include "ue_wrap/devices/power_control.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::body_pointer_drill {
namespace {

namespace DS = ue_wrap::device_screen;
namespace E  = ue_wrap::engine;
namespace PC = ue_wrap::power_control;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kTag = "bodyclick";
constexpr uint64_t kBoundMs = 120000, kLateBoundMs = 400000;
constexpr uint8_t kChannel = 4;       // ECC_Camera, the pointer's own trace
constexpr uint8_t kLets = 0, kStops = 2;
constexpr int kSettle = 20, kRead = 20;   // ticks the pointer stands before it is read, and ticks it is read
constexpr float kBehind = 70.f;       // cm behind the body
constexpr float kChest = 25.f;        // the line goes through a body this far above its middle, over the desk's edge
constexpr int kLightBit = 4;          // the breaker that powers the computer
constexpr uint8_t kPowerAction = 8;   // actionOptionIndex's power button

enum class Mode : int { AsLeft, Stopping, Through, kCount };

// A body's parts a line of the pointer's channel can meet, and what each answered.
struct Parts {
    ue_wrap::CachedObjRef comp[3];
    int was[3] = {-1, -1, -1};
};

bool g_ended = false;
int g_step = 0, g_ticks = 0, g_mode = 0;
uint64_t g_stepAt = 0;
int g_met[static_cast<int>(Mode::kCount)] = {};
Parts g_one, g_two;
ue_wrap::CachedObjRef g_screen, g_pointer;
FVector g_at{}, g_from{}, g_stand{};
std::vector<FVector> g_stands;   // floors before the screen, the next to be looked from at g_next
size_t g_next = 0;

const std::string& Arm() {
    static const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::body_pointer_drill);
    return arm;
}

void Go(int step) {
    g_step = step;
    g_ticks = 0;
    g_stepAt = ::GetTickCount64();
}

template <class... A>
void End(RV::Outcome o, const char* fmt, A... args) {
    RV::Say(kTag, o, fmt, args...);
    g_ended = true;
}

void* PartOf(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(obj) + off) : nullptr;
}

int AnswerOf(const ue_wrap::CachedObjRef& comp) {
    return comp.Alive() ? E::GetCollisionResponseToChannel(comp.Raw(), kChannel) : -1;
}

void Take(Parts& p, void* body) {
    void* const comps[3] = {PartOf(body, L"CapsuleComponent"), ue_wrap::puppet::GetNativeBodyMeshComponent(body),
                            ue_wrap::puppet::GetMeshPlayerVisibleComponent(body)};
    for (int i = 0; i < 3; ++i) {
        if (!comps[i]) continue;
        p.comp[i].Set(comps[i]);
        p.was[i] = AnswerOf(p.comp[i]);
    }
}
int Stopping(const Parts& p) {
    int n = 0;
    for (const auto& c : p.comp) n += AnswerOf(c) == kStops ? 1 : 0;
    return n;
}
void Answer(const Parts& p, uint8_t to) {
    for (const auto& c : p.comp)
        if (c.Alive()) E::SetCollisionResponseToChannel(c.Raw(), kChannel, to);
}

void* BodyOf(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

bool Place() {
    void* const pointer = g_pointer.Get();
    ue_wrap::ParamFrame f(pointer ? R::FindDispatchFunctionCached(R::ClassOf(pointer), L"K2_SetWorldLocationAndRotation") : nullptr);
    return f.valid() && f.Set(L"NewLocation", g_from) && f.Set(L"NewRotation", coop::director::LookAt(g_from, g_at)) &&
           f.Set<bool>(L"bTeleport", true) && ue_wrap::Call(pointer, f);
}

void* Met() {
    void* const pointer = g_pointer.Get();
    ue_wrap::ParamFrame f(pointer ? R::FindDispatchFunctionCached(R::ClassOf(pointer), L"GetHoveredWidgetComponent") : nullptr);
    return f.valid() && ue_wrap::Call(pointer, f) ? f.Get<void*>(L"ReturnValue") : nullptr;
}

// The checked floors before the screen.
bool FindStands(void* walker, void* screen) {
    FVector half{};
    if (!E::TryGetComponentBounds(screen, g_at, half)) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(screen), L"GetForwardVector"));
    if (!f.valid() || !ue_wrap::Call(screen, f)) return false;
    const FVector out = f.Get<FVector>(L"ReturnValue");
    const float facing = std::atan2(out.Y, out.X);
    const char* why = "";
    for (float r = 70.f; r <= 230.f; r += 20.f)
        for (const float turn : {0.f, 0.25f, -0.25f, 0.5f, -0.5f, 0.75f, -0.75f})
            for (const float down : {100.f, 130.f}) {
                const FVector want{g_at.X + r * std::cos(facing + turn), g_at.Y + r * std::sin(facing + turn), g_at.Z - down};
                FVector at{};
                if (!coop::director::CheckedStand(walker, want, want.Z, nullptr, &at, &why)) continue;
                g_stands.push_back(at);
                break;
            }
    UE_LOGI("[BODY-POINTER-DRILL] the screen at (%.0f,%.0f,%.0f), %zu floor(s) before it; the last refusal: %s", g_at.X, g_at.Y, g_at.Z,
            g_stands.size(), why);
    return !g_stands.empty();
}

// The pointer's place for a body at `stand`: behind it, on the line from the screen through its chest.
void AimPast(const FVector& stand) {
    const FVector chest{stand.X, stand.Y, stand.Z + kChest};
    const float dx = chest.X - g_at.X, dy = chest.Y - g_at.Y, dz = chest.Z - g_at.Z, len = std::sqrt(dx * dx + dy * dy + dz * dz);
    g_stand = stand;
    g_from = {chest.X + dx / len * kBehind, chest.Y + dy / len * kBehind, chest.Z + dz / len * kBehind};
}

// The computer on, by its breaker and its own button. True once its screen is lit.
bool PutOn(void* me) {
    static bool s_lever = false, s_button = false;
    ue_wrap::laptop::PowerState power;
    if (!ue_wrap::laptop::ReadPower(power) || power.anim) return false;
    if (!power.powered) {
        uint8_t mask = 0;
        void* const panel = PC::EnsureResolved() ? PC::Panel() : nullptr;
        if (s_lever || !PC::ReadPress(panel, mask)) return false;
        s_lever = true;
        if (!((mask >> kLightBit) & 1u) && !PC::PressLever(panel, me, kLightBit))
            UE_LOGW("[BODY-POINTER-DRILL] the computer's breaker did not take the press");
        return false;
    }
    if (power.isOpened) return E::IsComponentVisible(g_screen.Get());
    if (!s_button) s_button = ue_wrap::appliance::CallAction(ue_wrap::laptop::Instance(), me, kPowerAction);
    return false;
}

void Judge(bool late) {
    const int back = Stopping(g_one) + (late ? Stopping(g_two) : 0);
    int before = 0;
    for (const int w : g_one.was) before += w == kStops ? 1 : 0;
    const int left = g_met[static_cast<int>(Mode::AsLeft)];
    if (g_met[static_cast<int>(Mode::Stopping)] != 0 || g_met[static_cast<int>(Mode::Through)] != kRead)
        return End(RV::Outcome::Invalid, "slot 1's body was not what stood between: the screen met %d/%d times with it stopping, %d/%d without",
                   g_met[static_cast<int>(Mode::Stopping)], kRead, g_met[static_cast<int>(Mode::Through)], kRead);
    if (left != kRead) return End(RV::Outcome::Fail, "slot 1's body stopped the pointer: the screen met %d/%d times", left, kRead);
    const int want = late ? 2 * before : before;
    if (back != want) return End(RV::Outcome::Fail, "after the screen %d part(s) stop the pointer, %d should", back, want);
    End(RV::Outcome::Pass, "the pointer met the screen past slot 1's body %d/%d times%s, and %d part(s) stop it again after the screen", left, kRead,
        late ? ", slot 2's body let it through as it was made" : "", back);
}

void HostTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    const bool late = Arm() == "late";
    if (g_step > 0 && ::GetTickCount64() - g_stepAt > (g_step == 4 ? kLateBoundMs : kBoundMs))
        return End(RV::Outcome::Invalid, "no end of step %d", g_step);
    switch (g_step) {
    case 0: {
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) ||
            coop::join_window_baseline::IsLateWindowOpen(1) || !BodyOf(1) || !ue_wrap::laptop::EnsureResolved())
            return;
        void* const screen = PartOf(ue_wrap::laptop::Instance(), L"screen");
        void* const pointer = PartOf(me, L"WidgetInteraction");
        if (!screen || !pointer || !FindStands(me, screen)) return End(RV::Outcome::Invalid, "no screen, pointer or floor before the screen");
        g_screen.Set(screen);
        g_pointer.Set(pointer);
        return Go(1);
    }
    case 1: {   // the computer on, then the host in its screen
        if (!PutOn(me)) return;
        if (late && BodyOf(2)) return End(RV::Outcome::Invalid, "slot 2 is already in");
        Take(g_one, BodyOf(1));
        if (Stopping(g_one) == 0) return End(RV::Outcome::Invalid, "slot 1's body stops no pointer outside a screen");
        // World: the pointer's line goes along its own forward, so no mouse is needed. Its reach is made long enough.
        void* const pointer = g_pointer.Get();
        const int32_t src = R::FindPropertyOffset(R::ClassOf(pointer), L"InteractionSource");
        const int32_t reach = R::FindPropertyOffset(R::ClassOf(pointer), L"InteractionDistance");
        if (src < 0 || reach < 0) return End(RV::Outcome::Invalid, "the pointer's own settings were not found");
        static_cast<uint8_t*>(pointer)[src] = 0;
        *reinterpret_cast<float*>(static_cast<uint8_t*>(pointer) + reach) = 600.f;
        if (!DS::EnterInterface(me, ue_wrap::laptop_widget::Widget())) return End(RV::Outcome::Invalid, "the host could not open the screen");
        return Go(5);
    }
    case 5:   // the first floor the pointer sees the screen past, with nobody on it; slot 1 is sent there
        if (g_ticks == 0) {
            if (g_next >= g_stands.size()) return End(RV::Outcome::Invalid, "the pointer met the screen from behind none of %zu floors",
                                                        g_stands.size());
            AimPast(g_stands[g_next++]);
        }
        Place();
        if (++g_ticks < 8) return;
        g_ticks = 0;
        if (Met() != g_screen.Get()) return;
        UE_LOGI("[BODY-POINTER-DRILL] slot 1 is sent to (%.0f,%.0f,%.0f), floor %zu", g_stand.X, g_stand.Y, g_stand.Z, g_next);
        if (!coop::teleport_client::OrderToPose(s, 1, g_stand, {0.f, 0.f, 0.f}))
            return End(RV::Outcome::Invalid, "slot 1 could not be sent to the screen");
        return Go(6);
    case 6: {   // slot 1's body stands there
        FVector at{};
        void* const body = BodyOf(1);
        if (!body || !E::TryGetActorLocation(body, at) || std::hypot(at.X - g_stand.X, at.Y - g_stand.Y) > 15.f || ++g_ticks < 60) return;
        return Go(2);
    }
    case 2:   // the pointer behind the body, the three ways
        if (!DS::ReadActiveInterface(me)) return End(RV::Outcome::Invalid, "the host's screen closed");
        Place();
        if (g_ticks == 0 && g_mode == static_cast<int>(Mode::Stopping)) Answer(g_one, kStops);
        if (g_ticks == 0 && g_mode == static_cast<int>(Mode::Through)) Answer(g_one, kLets);
        if (++g_ticks > kSettle && Met() == g_screen.Get()) ++g_met[g_mode];
        if (g_ticks < kSettle + kRead) return;
        UE_LOGI("[BODY-POINTER-DRILL] way %d: the screen met %d/%d times", g_mode, g_met[g_mode], kRead);
        g_ticks = 0;
        if (++g_mode < static_cast<int>(Mode::kCount)) return;
        return Go(late ? 4 : 3);
    case 3:
        if (g_ticks++ == 0 && !DS::ForceExitInterface(me)) return End(RV::Outcome::Invalid, "the host could not leave the screen");
        if (g_ticks < 60) return;
        return Judge(late);
    case 4: {   // slot 2's body, made while the host is in the screen
        if (!DS::ReadActiveInterface(me)) return End(RV::Outcome::Invalid, "the host's screen closed before slot 2 came");
        void* const body = BodyOf(2);
        if (!body || ++g_ticks < 60) return;
        Take(g_two, body);
        const int stop = Stopping(g_two);
        UE_LOGI("[BODY-POINTER-DRILL] slot 2's body: %d part(s) stop the pointer", stop);
        if (stop != 0) return End(RV::Outcome::Fail, "slot 2's body, made while the host was in the screen, stops the pointer with %d part(s)", stop);
        return Go(3);
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || g_ended || Arm() == "off") return;
    if (session->role() == coop::net::Role::Host) HostTick(*session);
}

}  // namespace coop::dev::body_pointer_drill
