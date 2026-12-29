// coop/dev/kerfus_wheel_drill.cpp -- see coop/dev/kerfus_wheel_drill.h.

#include "coop/dev/kerfus_wheel_drill.h"

#include "drill_creature_stage.h"  // the players stood ready (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "harness/autotest.h"  // IsClientRole

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/kerfus.h"
#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::kerfus_wheel_drill {
namespace {

namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PG = ue_wrap::player_grab;
namespace PS = harness::autotest::peer_signal;
namespace TU = coop::dev::drill_turns;
namespace UK = ue_wrap::kerfus;
using ue_wrap::FVector;

constexpr FVector kField{-37695.f, 69978.f, 6470.f};  // where a new guest stands, open ground
constexpr float   kWalkCm = 400.f;
constexpr float   kCameCm = 200.f;   // a Kerfus dragged kWalkCm came at least this far
constexpr float   kSameCm = 120.f;   // the two games' bodies stand in one place
constexpr float   kWheelCm = 90.f;   // the wheel is by its body
constexpr DWORD   kSettleMs = 3000;

void* Me() { return coop::players::Registry::Get().Local(); }
void* KerfusOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop); }
float Dist(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y, a.Z - b.Z); }

struct Stand {
    FVector at{};
    float   gap = -1.f;
    bool    read = false;
};

Stand Look(void* k) {
    Stand s;
    TU::OnGT([&] { s.read = k && E::TryGetActorLocation(k, s.at) && UK::WheelGap(k, s.gap); });
    return s;
}

// This player takes `k` by its wheel and walks kWalkCm with it. Empty when the hand has it at the end, or why not.
std::string Drag(void* k) {
    bool held = false;
    // Set down from above the slope.
    TU::OnGT([&] {
        FVector at{};
        if (k && E::TryGetActorLocation(k, at)) E::SetActorLocation(Me(), FVector{at.X - 130.f, at.Y, at.Z + 180.f});
    });
    ::Sleep(1000);
    TU::OnGT([&] {
        UK::Wheel w;
        if (!k || !UK::ReadWheel(k, w)) return;
        held = PG::PickUpIntoHand(Me(), w.actor);
    });
    if (!held) return "the wheel was not taken";
    ::Sleep(500);
    for (int i = 0; i < 20; ++i) {
        TU::OnGT([&] {
            FVector at{};
            if (E::TryGetActorLocation(Me(), at)) E::SetActorLocation(Me(), FVector{at.X, at.Y + kWalkCm / 20.f, at.Z + 12.f});
        });
        ::Sleep(150);
    }
    ::Sleep(700);
    TU::OnGT([&] { held = E::IsMainPlayerGrabbing(Me(), k); });
    return held ? "" : "the wheel left the hand on the way";
}

void LetGo(void* k) {
    TU::OnGT([&] { E::ReleaseMainPlayerGrabIfHolding(Me(), k); });
    ::Sleep(kSettleMs);
}

// ---- the guest ----

std::string See(uint32_t eid) {
    if (!TU::Poll("the Kerfus's copy", 20, [&] { return KerfusOf(eid) != nullptr; })) return "FAIL the Kerfus never came";
    void* k = nullptr;
    TU::OnGT([&] { k = KerfusOf(eid); });
    const Stand s = Look(k);
    if (!s.read) return "INVALID the copy did not read";
    return TU::Text("ok %.1f %.1f %.1f %.1f", s.at.X, s.at.Y, s.at.Z, s.gap);
}

std::string RunCommand(int, const std::string& command) {
    const size_t gap = command.find(' ');
    const uint32_t eid = gap == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(command.c_str() + gap, nullptr, 10));
    const std::string verb = command.substr(0, gap);
    if (verb == "see") return See(eid);
    if (verb == "flip") {  // this copy turned on by hand, as the log's was
        ue_wrap::CachedObjRef copy;
        TU::OnGT([&] {
            copy.Set(KerfusOf(eid));
            if (copy.Get()) UK::WriteActive(copy.Get(), true);
        });
        const bool back = TU::Poll("the copy to be off again", 5, [&] {
            bool on = true;
            return copy.Get() && UK::ReadActive(copy.Get(), on) && !on;
        });
        return back ? "ok" : "FAIL the guest's copy stayed on while the host's is off";
    }
    if (verb == "drag" || verb == "drop") {
        void* k = nullptr;
        TU::OnGT([&] { k = KerfusOf(eid); });
        if (verb == "drop") return LetGo(k), See(eid);
        const std::string why = Drag(k);
        return why.empty() ? See(eid) : "INVALID " + why;
    }
    const std::string said = DS::GuestCommand(command);
    return said.empty() ? "INVALID an unknown command" : said;
}

// ---- the host ----

bool Read(const std::string& text, Stand& s) {
    s.read = std::sscanf(text.c_str(), "%f %f %f %f", &s.at.X, &s.at.Y, &s.at.Z, &s.gap) == 4;
    if (!s.read) TU::Invalid("the guest's answer does not read: %s", text.c_str());
    return s.read;
}

// `mine` and the guest's copy stand together, each wheel by its body.
bool Together(const Stand& mine, const Stand& guest) {
    if (!mine.read) return TU::Invalid("the host's Kerfus did not read"), false;
    UE_LOGI("kerfus_wheel: the host's at (%.0f, %.0f, %.0f), its wheel %.0f cm off; the guest's %.0f cm from it, its wheel %.0f",
            mine.at.X, mine.at.Y, mine.at.Z, mine.gap, Dist(mine.at, guest.at), guest.gap);
    if (Dist(mine.at, guest.at) > kSameCm)
        return TU::Fail("the two games' Kerfuses stand %.0f cm apart", Dist(mine.at, guest.at)), false;
    if (guest.gap > kWheelCm) return TU::Fail("the guest's wheel is %.0f cm from its Kerfus", guest.gap), false;
    if (mine.gap > kWheelCm) return TU::Fail("the host's wheel is %.0f cm from its Kerfus", mine.gap), false;
    return true;
}

bool SeenTogether(void* k, uint32_t eid) {
    std::string text;
    Stand guest;
    return TU::Ask(TU::Text("see %u", eid), 60, text) == TU::Answer::Ok && Read(text, guest) && Together(Look(k), guest);
}

void Set(void* k, bool on) {
    TU::OnGT([&] {
        UK::WriteEnergy(k, 90.f);
        UK::WriteActive(k, on);
        UK::RunUpd(k, false);
    });
    ::Sleep(kSettleMs);
}

bool GuestDrags(void* k, uint32_t eid) {
    const Stand was = Look(k);
    std::string text;
    Stand guest;
    if (TU::Ask(TU::Text("drag %u", eid), 60, text) != TU::Answer::Ok || !Read(text, guest)) return false;
    // Looked at in the hand: one that is on rolls off by itself once it is let go.
    ::Sleep(500);
    const Stand now = Look(k);
    if (Dist(was.at, guest.at) < kCameCm) return TU::Fail("the guest dragged it only %.0f cm", Dist(was.at, guest.at)), false;
    if (!Together(now, guest)) return false;
    return TU::Ask(TU::Text("drop %u", eid), 60, text) == TU::Answer::Ok && Read(text, guest) && Together(Look(k), guest);
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp()) return;
    TU::OnGT([] {
        // The game may take a drill's step for a clip through the world, and take the player off to another map.
        coop::config::SetValue(coop::config_registry::rows::world_backrooms, "0");
        E::SetActorLocation(Me(), FVector{kField.X - 600.f, kField.Y, kField.Z});
    });
    if (!DS::GuestAlive()) return;
    TU::Asked("guard", 30);
    if (TU::Over()) return;

    TU::StepIs("jump");
    ue_wrap::CachedObjRef body;
    TU::OnGT([&] {
        DS::GuardSelf(true);
        FVector at{};
        if (E::TryGetActorLocation(Me(), at))
            body.Set(ue_wrap::item_spawn::Spawn(L"p_kerfus_C", FVector{at.X + 250.f, at.Y, at.Z + 60.f}));
    });
    uint32_t eid = 0;
    if (!TU::Poll("the Kerfus's element", 20, [&] {
            const EL::ElementId e = body.Get() ? EL::Registry::Get().EidForActor(body.Get()) : EL::kInvalidId;
            eid = e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
            return eid != 0;
        }))
        return TU::Invalid("the host's Kerfus has no element");
    ::Sleep(kSettleMs);
    void* const k = body.Get();
    if (!SeenTogether(k, eid)) return;
    Set(k, true);
    TU::OnGT([&] {
        FVector at{};
        if (E::TryGetActorLocation(k, at)) E::SetActorLocation(k, FVector{at.X, at.Y + 1500.f, at.Z + 100.f});
        UK::SeatWheel(k, 0.f);  // the host's own goes with it: the step is the guest's
    });
    ::Sleep(500);
    if (!SeenTogether(k, eid)) return;
    TU::StepPassed();

    TU::StepIs("host");
    Set(k, false);
    const Stand was = Look(k);
    const std::string why = Drag(k);
    if (!why.empty()) return TU::Invalid("%s", why.c_str());
    LetGo(k);
    const float came = Dist(was.at, Look(k).at);
    if (came < kCameCm) return TU::Invalid("the host dragged it %.0f cm", came);
    if (!SeenTogether(k, eid)) return;
    TU::StepPassed();

    TU::StepIs("flip");
    if (!TU::Asked(TU::Text("flip %u", eid), 30)) return;
    TU::StepPassed();

    TU::StepIs("guest");
    if (!GuestDrags(k, eid)) return;
    TU::StepPassed();

    TU::StepIs("guest_on");
    Set(k, true);
    if (!GuestDrags(k, eid)) return;
    TU::StepPassed();
    TU::PassAll();
}

DWORD WINAPI Thread(LPVOID) {
    TU::Open("kerfus_wheel", "kerfuswheel");
    if (harness::autotest::IsClientRole()) TU::RunGuest(&DS::GuestReady, "", [] {}, &RunCommand);
    else Lead();
    return 0;
}

}  // namespace

void Start() {
    if (HANDLE t = ::CreateThread(nullptr, 0, &Thread, nullptr, 0, nullptr)) ::CloseHandle(t);
}

}  // namespace coop::dev::kerfus_wheel_drill
