// coop/dev/guest_act_sound_drill.cpp -- see coop/dev/guest_act_sound_drill.h.

#include "coop/dev/guest_act_sound_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/teleport_client.h"
#include "coop/world/sound_relay.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atv_condition.h"
#include "ue_wrap/devices/atv_parts.h"
#include "ue_wrap/devices/cargo_lift.h"
#include "ue_wrap/devices/cremator.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstdint>
#include <string>

namespace coop::dev::guest_act_sound_drill {
namespace {

namespace AC = ue_wrap::atv_condition;
namespace AP = ue_wrap::atv_parts;
namespace CR = ue_wrap::cremator;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace L  = ue_wrap::cargo_lift;
namespace PL = coop::players;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace SR = coop::sound_relay;
namespace TU = coop::dev::drill_turns;
using ue_wrap::FVector;

constexpr const wchar_t* kWrench = L"prop_wrenchtool_C";
constexpr float kBesideCm = 180.f;   // the guest stands this far from the device; the host's judges reach 400
constexpr int   kWheel = 0;

// One device the guest uses, and what of its state the act changes.
struct Device {
    const char*    name;   // the step, the command and the red
    const wchar_t* cls;
    bool (*use)(void* device);             // the guest's act on its own copy
    bool (*read)(void* device, bool& on);  // the state that changes on the host
};

bool UseLever(void* cremator) {
    void* const me = PL::Registry::Get().Local();
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(cremator), L"actionOptionIndex"));
    if (!me || !f.valid() || !CR::WriteLookingAtHandle(cremator, true)) return false;
    const bool ran = f.Set<void*>(L"player", me) && f.Set<uint8_t>(L"action", CR::kPressAction) && ue_wrap::Call(cremator, f);
    CR::WriteLookingAtHandle(cremator, false);
    return ran;
}
bool UseBolt(void* atv) { return AP::Resolve() && AP::RunUnscrew(atv, kWheel); }
bool ReadWheelOn(void* atv, bool& on) {
    AC::Snapshot snap;
    if ((!AC::Resolved() && !AC::Resolve()) || !AC::Read(atv, snap)) return false;
    on = (snap.mask & (1u << kWheel)) != 0;
    return true;
}

constexpr Device kDevices[] = {
    {"lift", L"cargoLift_C", &L::Press, &L::ReadDir},
    {"lever", L"cremator_C", &UseLever, &CR::ReadAnim},
    {"bolt", L"ATV_C", &UseBolt, &ReadWheelOn},
};

// This world's `cls` nearest this player. Game thread.
void* Nearest(const wchar_t* cls) {
    struct Best { FVector from{}; void* one = nullptr; float cm = 0.f; } best;
    void* const me = PL::Registry::Get().Local();
    if (!me || !E::TryGetActorLocation(me, best.from)) return nullptr;
    ue_wrap::world_instances::ForEach(
        cls,
        [](void* ctx, void* obj) {
            Best& b = *static_cast<Best*>(ctx);
            FVector at{};
            if (!E::TryGetActorLocation(obj, at)) return;
            const float cm = std::hypot(at.X - b.from.X, at.Y - b.from.Y, at.Z - b.from.Z);
            if (b.one && cm >= b.cm) return;
            b.one = obj;
            b.cm = cm;
        },
        &best);
    return best.one;
}

// A lever is refused while the machine's door swings shut. Game thread.
bool DoorShut(void* device) {
    bool open = false;
    return !CR::IsCremator(device) || (CR::ReadDoorOpened(device, open) && !open);
}

// ---- the guest ----

// The guest's own copy follows the host's later: it is at rest once it is here, its state reads and its door is shut.
// Game thread.
bool CopyAtRest(const Device& d) {
    L::EnsureResolved();
    CR::EnsureResolved();
    void* const one = Nearest(d.cls);
    bool on = false;
    return one && d.read(one, on) && DoorShut(one);
}

std::string RunCommand(int, const std::string& command) {
    if (command == "wrench") {
        bool took = false;
        TU::OnGT([&] { took = coop::dev::drill_hand::TakeIntoHandNow(L"tool_w", kWrench); });
        return took ? "ok" : "INVALID the guest's hand did not take the wrench";
    }
    for (const Device& d : kDevices) {
        if (command != d.name) continue;
        // Inside the host's 30 s ask.
        if (!TU::Poll("this copy of the device at rest", 20, [&] { return CopyAtRest(d); }))
            return "INVALID the guest's copy was not at rest";
        bool ran = false;
        TU::OnGT([&] {
            void* const one = Nearest(d.cls);
            ran = one && d.use(one);
        });
        return ran ? "ok" : "INVALID the guest's act did not run";
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

// The guest stood beside `device`, near enough for the host's judges.
bool SendGuestTo(const ue_wrap::CachedObjRef& device) {
    for (int turn = 0; turn < 360; turn += 90) {
        FVector to{};
        bool sent = false;
        TU::OnGT([&] {
            sent = device.Get() && DS::PlaceAhead(device.Get(), kBesideCm, to, static_cast<float>(turn)) &&
                   coop::teleport_client::OrderToPose(harness::session_runtime::Session(), 1, to, {});
        });
        if (sent && TU::Poll("the guest to stand by the device", 6, [&] {
                void* const puppet = DS::Puppet();
                FVector at{}, dev{};
                return puppet && device.Get() && E::TryGetActorLocation(puppet, at) && E::TryGetActorLocation(device.Get(), dev) &&
                       std::hypot(at.X - dev.X, at.Y - dev.Y, at.Z - dev.Z) < 380.f;
            }))
            return true;
    }
    TU::Invalid("the guest could not be stood by the device");
    return false;
}

bool Heard(const Device& d) {
    ue_wrap::CachedObjRef device;
    bool before = false, read = false;
    TU::OnGT([&] {
        device.Set(Nearest(d.cls));
        L::EnsureResolved();
        CR::EnsureResolved();
        bool wasOpen = false;
        if (device.Get() && CR::IsCremator(device.Get())) CR::ShutDoor(device.Get(), wasOpen);
    });
    if (!device.Get()) return TU::Invalid("the host's world has none"), false;
    if (!SendGuestTo(device)) return false;
    if (!TU::Poll("the device at rest", 30, [&] { return DoorShut(device.Get()); }))
        return TU::Invalid("the cremator's door never shut"), false;
    TU::OnGT([&] { read = d.read(device.Get(), before); });
    if (!read) return TU::Invalid("the device's state does not read"), false;

    SR::Counts was{}, now{};
    TU::OnGT([&] {
        SR::Watch2D(device.Get());
        was = SR::GetCounts();
    });
    if (!TU::Asked(d.name, 30)) return false;
    const bool ran = TU::Poll("the host to run the act", 20, [&] {
        bool on = false;
        return device.Get() && d.read(device.Get(), on) && on != before;
    });
    TU::OnGT([&] {
        now = SR::GetCounts();
        SR::Watch2D(nullptr);
    });
    if (!ran) return TU::Invalid("the host never ran the guest's act"), false;
    const uint32_t ear = now.watchedInEar - was.watchedInEar, placed = now.actsPlaced - was.actsPlaced;
    UE_LOGI("guest-act-sound: %hs: %u sound(s) at the device, %u in the host's ear", d.name, placed, ear);
    if (ear > 0) return TU::Fail("%u sound(s) of the guest's act played in the host's ear", ear), false;
    if (placed == 0) return TU::Fail("no sound of the guest's act was played at the device"), false;
    return true;
}

void Play() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    TU::StepIs("stage");
    TU::OnGT([] { DS::GuardSelf(true); });
    if (!TU::Asked("guard", 30) || !TU::Asked("wrench", 30)) return;
    if (!TU::Poll("the guest's wrench", 30, [] { return coop::hand_item::HeldClassIs(1, kWrench); }))
        return TU::Invalid("the host never saw the wrench in the guest's hand");
    for (const Device& d : kDevices) {
        TU::StepIs(d.name);
        if (!Heard(d)) return;
        TU::StepPassed();
    }
    TU::PassAll();
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    if (coop::config::ResolveEnum(coop::config_registry::rows::guest_act_sound_drill) == "off") return 0;
    TU::Open("guest-act-sound", "actsnd");
    if (harness::autotest::IsClientRole())
        TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else
        Play();
    return 0;
}

}  // namespace coop::dev::guest_act_sound_drill
