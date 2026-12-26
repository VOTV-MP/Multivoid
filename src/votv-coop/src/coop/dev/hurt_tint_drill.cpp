// coop/dev/hurt_tint_drill.cpp -- see coop/dev/hurt_tint_drill.h. The steps; the judgements are in
// hurt_tint_drill_checks.cpp.

#include "coop/dev/hurt_tint_drill.h"

#include "hurt_tint_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_ground.h"
#include "coop/dev/set_clock.h"
#include "coop/net/session.h"
#include "coop/player/client_model.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_shown.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "harness/screenshot.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_hurt_flash.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::hurt_tint_drill {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace WB = ue_wrap::whiteboard_draw;
namespace DG = coop::dev::drill_ground;
namespace SC = coop::dev::set_clock;
using ue_wrap::FVector;
using detail::Check;
using detail::Finding;
using detail::kTag;
using detail::Slots;

constexpr int kGuest = 1;  // two players: the guest holds slot 1

constexpr float    kHit = 0.10f;
constexpr uint64_t kReHitMs = 250;  // the red lasts 500 ms: a hit again while it is still up
constexpr uint64_t kBootBoundMs = 300000, kStepBoundMs = 30000, kRedBoundMs = 10000;
constexpr int      kStillTicks = 10, kLightTicks = 90, kSkinTicks = 30, kShotTicks = 3;
constexpr float    kStandCm = 250.f, kStandHalfCm = 35.f, kPi = 3.14159265f;
constexpr int32_t  kWideW = 256, kWideH = 64;
constexpr long long kSlowUs = 1000;

enum class Step {
    Wait, Stage, Before, Red, SecondHit, RedPicture, Back, Again, AgainFall,
    SwapWear, SwapUnderRed, SwapRed, SwapBack, Wide, WideRed, WideBack,
    Holes, HolesRed, HolesPicture, HolesBack, Light, LightRed, LightPicture, LightBack, Night, NightRed, NightPicture, Done
};

Step        g_step = Step::Wait;
uint64_t    g_stepMs = 0, g_lastHitMs = 0;
int         g_ticks = 0;
Slots       g_base, g_red;  // the slots before a hit, and on the first red tick
coop::net::SkinRecord g_record;  // the guest's own skin record, put back on every ending
bool        g_skinSaved = false, g_clockSaved = false;
int         g_hour = 0, g_minute = 0, g_day = 0;
ue_wrap::CachedObjRef g_wide;  // the picture that is not square
DG::Settle  g_hostStill, g_puppetStill;

void Go(Step next) {
    g_step = next;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
}

// The name a skin record says its player wears.
std::string Worn(const coop::net::SkinRecord& record) {
    return coop::net::WornName(record, &coop::skins::BackupName, &coop::skins::HostSkinName);
}

// The guest's skin in the roster row, which the converge re-applies every 2 s, and on the puppet now.
bool PutOn(coop::RemotePlayer& puppet, const std::string& skin) {
    coop::roster_ledger::SetRecord(kGuest, coop::skins::RecordOf(skin, {}));
    puppet.ApplySkin(skin);
    return puppet.AppliedSkin() == skin;
}

void DropWide() {
    if (void* const target = g_wide.Get()) WB::ReleaseTarget(target);
    g_wide.Reset();
}

void Finish(RV::Outcome outcome, const char* fmt, ...) {
    char why[256] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    if (g_skinSaved) {
        coop::roster_ledger::SetRecord(kGuest, g_record);
        coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(kGuest);
        // Off the body that shows the drill's own picture first: a skin already worn is not put on again.
        if (puppet.valid() && g_wide.Get()) puppet.ApplySkin(coop::skins::kNativeSkinName);
        const std::string own = Worn(g_record);
        if (puppet.valid()) puppet.ApplySkin(own.empty() ? std::string(coop::skins::kNativeSkinName) : own);
    }
    if (g_clockSaved) SC::SetClock(g_day, g_hour, g_minute);
    DropWide();
    RV::Say(kTag, outcome, "%s", why);
    Go(Step::Done);
}

// True when `finding` ended the run.
bool Ended(const Finding& finding) {
    if (finding.check == Check::Ok) return false;
    Finish(finding.check == Check::Fail ? RV::Outcome::Fail : RV::Outcome::Invalid, "%s", finding.why);
    return true;
}

// The build just made took too long, which ends the run; its cost is logged either way.
bool TooSlow(const char* which) {
    const long long us = E::HurtTintLastBuildUs();
    UE_LOGI("[%s] the %s build's cost: %lld us", kTag, which, us);
    if (us <= kSlowUs) return false;
    Finish(RV::Outcome::Fail, "the %s build took %lld us, over %lld", which, us, kSlowUs);
    return true;
}

// Past `boundMs` in this step: INVALID, naming what it waited for.
void Within(uint64_t boundMs, const char* what) {
    if (::GetTickCount64() - g_stepMs > boundMs) Finish(RV::Outcome::Invalid, "bound passed waiting for %s", what);
}

bool Read(coop::RemotePlayer& puppet, Slots& out) {
    if (E::ReadHurtSlots(puppet.GetActor(), out) && !out.empty()) return true;
    Finish(RV::Outcome::Invalid, "the body's slots do not read");
    return false;
}

// A hit: the puppet's own health falls, the edge the red is armed on. The guest's next pose puts the value back.
void Hit(coop::RemotePlayer& puppet) {
    puppet.SetVitals(puppet.GetHealth() - kHit, puppet.GetFood(), puppet.GetSleep());
    g_lastHitMs = ::GetTickCount64();
}

void Hold(coop::RemotePlayer& puppet) {
    if (::GetTickCount64() - g_lastHitMs > kReHitMs) Hit(puppet);
}

// The red after a hit, and its fall: false while waiting.
bool RedIsUp(const coop::RemotePlayer& puppet) {
    if (puppet.IsHurtFlashing()) return true;
    Within(kRedBoundMs, "the red after a hit");
    return false;
}
bool RedFell(const coop::RemotePlayer& puppet) {
    if (!puppet.IsHurtFlashing()) return true;
    Within(kRedBoundMs, "the red to fall");
    return false;
}

// False, the run ended, when the picture was not saved: the PASS names it.
bool Shot(int n) {
    wchar_t name[32];
    swprintf_s(name, L"hurttint-%d.png", n);
    const bool saved = harness::screenshot::CaptureNamed(name);
    UE_LOGW("rig: SHOT-READY hurttint-%d -> coop-screenshots/hurttint-%d.png saved=%d", n, n, saved ? 1 : 0);
    if (!saved) Finish(RV::Outcome::Invalid, "picture %d was not saved", n);
    return saved;
}

// The host on measured floor beside the puppet, facing it: in front of it first, then round to its sides and back.
bool Stand(coop::RemotePlayer& puppet) {
    void* const host = coop::players::Registry::Get().Local();
    FVector at{};
    if (!host || !E::TryGetActorLocation(puppet.GetActor(), at)) return false;
    const FVector forward = E::GetActorForwardVector(puppet.GetActor());
    const float front = std::atan2(forward.Y, forward.X);
    const float half = E::GetActorCharacterHalfHeight(host);
    for (const float deg : {0.f, 30.f, -30.f, 60.f, -60.f, 90.f, -90.f, 135.f, -135.f, 180.f}) {
        const float a = front + deg * kPi / 180.f;
        const FVector probe{at.X + kStandCm * std::cos(a), at.Y + kStandCm * std::sin(a), at.Z};
        FVector floor{};
        if (!DG::ClearFloorAt(host, probe, kStandHalfCm, kTag, floor) || std::fabs(floor.Z - (at.Z - half)) > 100.f) continue;
        const float yaw = std::atan2(at.Y - floor.Y, at.X - floor.X) * 180.f / kPi;
        return coop::teleport_client::ApplyLocally({floor.X, floor.Y, floor.Z + half, 0.f, yaw, 0.f});
    }
    return false;
}

void Aim(coop::RemotePlayer& puppet) {
    void* const host = coop::players::Registry::Get().Local();
    void* const controller = host ? E::GetController(host) : nullptr;
    FVector at{};
    if (controller && E::TryGetActorLocation(puppet.GetActor(), at))
        E::SetControlRotation(controller, coop::director::LookAt(E::GetCameraLocation(), at));
}

void StageStep(coop::RemotePlayer& puppet) {
    if (g_ticks == 1) {
        float sun = 0.f;
        if (!SC::ReadCurrent(g_hour, g_minute, g_day, sun)) return Finish(RV::Outcome::Invalid, "the clock does not read");
        g_clockSaved = true;
        SC::SetClock(g_day, 12, 0);
        if (!Stand(puppet)) return Finish(RV::Outcome::Invalid, "no clear spot 2.5 m from the puppet, or the teleport refused");
        return;
    }
    void* const host = coop::players::Registry::Get().Local();
    FVector hostAt{}, puppetAt{};
    if (!host || !E::TryGetActorLocation(host, hostAt) || !E::TryGetActorLocation(puppet.GetActor(), puppetAt))
        return Within(kStepBoundMs, "both bodies' places");
    const bool hostStill = DG::Stable(g_hostStill, hostAt, true, kStillTicks);
    const bool puppetStill = DG::Stable(g_puppetStill, puppetAt, true, kStillTicks);
    if (!hostStill || !puppetStill || g_ticks < kLightTicks) return Within(kStepBoundMs, "both bodies to stand still");
    const float apart = DG::Dist(hostAt, puppetAt);
    if (apart < 150.f || apart > 450.f)
        return Finish(RV::Outcome::Invalid, "the host stands %.0f cm from the puppet, not beside it", apart);
    Aim(puppet);
    Go(Step::Before);
}

// Slot 0 of both meshes given `texture` as `tex`; false when one wears no instance to take it.
bool SetSlotZero(coop::RemotePlayer& puppet, void* texture) {
    Slots now;
    if (!Read(puppet, now)) return false;
    for (const E::HurtSlot& s : now) {
        if (s.slot == 0 && (!s.parent || !E::SetTextureParameterValue(s.material, L"tex", texture))) {
            Finish(RV::Outcome::Invalid, "%s slot 0 takes no picture", detail::MeshName(s));
            return false;
        }
    }
    return true;
}

// True when slot 0 of both meshes shows `texture`.
bool SlotZeroShows(const Slots& slots, void* texture) {
    for (const E::HurtSlot& s : slots)
        if (s.slot == 0 && s.picture != texture) return false;
    return true;
}

void Run(const coop::net::Session& session, coop::RemotePlayer& puppet) {
    Slots now;
    switch (g_step) {
    case Step::Wait: {
        if (!session.connected() || !session.IsSlotWorldReady(kGuest) || !puppet.valid())
            return Within(kBootBoundMs, "the guest's puppet");
        const coop::roster_ledger::Row& row = coop::roster_ledger::Get(kGuest);
        FVector at{};
        const std::string& shown = coop::skin_shown::Of(kGuest).shown;
        if (!row.occupied() || !puppet.TryGetStreamedLocation(at) || (!shown.empty() && puppet.AppliedSkin() != shown))
            return Within(kBootBoundMs, "the puppet's first pose and its skin");
        g_record = row.record;
        g_skinSaved = true;
        E::SetHurtTintLeavesPicture(CF::ResolveEnum(CR::rows::hurt_tint_drill) == "red");
        return Go(Step::Stage);
    }
    case Step::Stage:
        return StageStep(puppet);
    case Step::Before:
        if (g_ticks == 1) {
            if (!PutOn(puppet, coop::skins::kNativeSkinName)) Finish(RV::Outcome::Invalid, "the stock body did not go on");
            return;
        }
        if (g_ticks < kSkinTicks || !Read(puppet, g_base)) return;
        if (!Shot(1)) return;
        Hit(puppet);
        return Go(Step::Red);
    case Step::Red:
        if (!RedIsUp(puppet)) return;
        if (TooSlow("first") || !Read(puppet, now) || Ended(detail::CheckTinted(g_base, now)) || Ended(detail::CheckRed(g_base, now))) return;
        g_red = now;
        Hit(puppet);  // the second hit, at the end of the tick the pixel reads took
        return Go(Step::SecondHit);
    case Step::SecondHit:
        if (!puppet.IsHurtFlashing())
            return Finish(RV::Outcome::Invalid, "the red fell between a second hit and the next frame");
        if (!Read(puppet, now) || Ended(detail::CheckSameTargets(g_red, now))) return;
        return Go(Step::RedPicture);
    case Step::RedPicture:
        Hold(puppet);
        if (g_ticks < kShotTicks) return;
        if (!Shot(2)) return;
        return Go(Step::Back);
    case Step::Back:
        if (!RedFell(puppet) || !Read(puppet, now) || Ended(detail::CheckRestored(g_base, now))) return;
        Hit(puppet);
        return Go(Step::Again);
    case Step::Again:
        if (!RedIsUp(puppet) || TooSlow("later")) return;
        return Go(Step::AgainFall);
    case Step::AgainFall:
        if (!RedFell(puppet)) return;
        return Go(Step::SwapWear);
    case Step::SwapWear:
        if (g_ticks == 1) {
            if (!PutOn(puppet, "walter_v1sc")) Finish(RV::Outcome::Invalid, "the pak skin walter_v1sc is not installed");
            return;
        }
        if (g_ticks < kSkinTicks || !Read(puppet, g_base)) return;
        Hit(puppet);
        return Go(Step::SwapUnderRed);
    case Step::SwapUnderRed: {
        if (!RedIsUp(puppet) || !Read(puppet, now) || Ended(detail::CheckTinted(g_base, now))) return;
        if (!PutOn(puppet, "sci_v1sc")) return Finish(RV::Outcome::Invalid, "the pak skin sci_v1sc is not installed");
        void* const atlas = coop::client_model::GetSkinTexture("sci_v1sc");
        if (!atlas) return Finish(RV::Outcome::Invalid, "sci_v1sc's picture does not load");
        if (!Read(puppet, now)) return;
        for (const E::HurtSlot& s : now) {
            if (s.renderTarget || (s.slot == 0 && s.picture != atlas))
                return Finish(RV::Outcome::Fail, "%s slot %d after a skin change under the red: %s", detail::MeshName(s), s.slot,
                              s.renderTarget ? "still a render target of ours" : "not sci_v1sc's picture");
        }
        g_base = now;
        Hit(puppet);
        return Go(Step::SwapRed);
    }
    case Step::SwapRed:
        if (!RedIsUp(puppet) || !Read(puppet, now) || Ended(detail::CheckTinted(g_base, now)) ||
            Ended(detail::CheckRed(g_base, now)))
            return;
        return Go(Step::SwapBack);
    case Step::SwapBack:
        if (!RedFell(puppet) || !Read(puppet, now) || Ended(detail::CheckRestored(g_base, now))) return;
        return Go(Step::Wide);
    case Step::Wide: {
        void* const atlas = coop::client_model::GetSkinTexture("sci_v1sc");
        void* const world = E::GetWorldContext();
        void* const wide = WB::CreateTarget(world, kWideW, kWideH);
        g_wide.Set(wide);
        if (!atlas || !wide ||
            WB::DrawTexture(world, wide, atlas, kWideW, kWideH, WB::Blend::Opaque) != WB::DrawResult::Drawn)
            return Finish(RV::Outcome::Invalid, "the 256 x 64 picture could not be drawn");
        if (!SetSlotZero(puppet, wide) || !Read(puppet, g_base)) return;
        if (!SlotZeroShows(g_base, wide)) return Finish(RV::Outcome::Invalid, "slot 0 did not take the 256 x 64 picture");
        Hit(puppet);
        return Go(Step::WideRed);
    }
    case Step::WideRed:
        if (!RedIsUp(puppet) || !Read(puppet, now) || Ended(detail::CheckTinted(g_base, now))) return;
        for (const E::HurtSlot& s : now) {
            int32_t w = 0, h = 0;
            if (s.slot == 0 && (!WB::TextureSize(s.picture, w, h) || w != kWideW || h != kWideH))
                return Finish(RV::Outcome::Fail, "%s slot 0: our target is %dx%d for a 256x64 picture", detail::MeshName(s), w, h);
        }
        if (Ended(detail::CheckRed(g_base, now))) return;
        return Go(Step::WideBack);
    case Step::WideBack: {
        if (!RedFell(puppet) || !Read(puppet, now) || Ended(detail::CheckRestored(g_base, now))) return;
        void* const atlas = coop::client_model::GetSkinTexture("sci_v1sc");
        if (!SetSlotZero(puppet, atlas) || !Read(puppet, now)) return;
        if (!SlotZeroShows(now, atlas)) return Finish(RV::Outcome::Invalid, "the skin's own picture did not go back");
        DropWide();
        return Go(Step::Holes);
    }
    case Step::Holes:
        if (g_ticks == 1) {
            if (!PutOn(puppet, "kerfur_maxwell")) Finish(RV::Outcome::Invalid, "the kerfur_maxwell body did not go on");
            return;
        }
        if (g_ticks < kSkinTicks || !Read(puppet, g_base)) return;
        if (!Shot(3)) return;
        Hit(puppet);
        return Go(Step::HolesRed);
    case Step::HolesRed:
        if (!RedIsUp(puppet) || !Read(puppet, now) || Ended(detail::CheckTinted(g_base, now)) ||
            Ended(detail::CheckHoles(g_base, now)))
            return;
        Hit(puppet);
        return Go(Step::HolesPicture);
    case Step::HolesPicture:
        Hold(puppet);
        if (g_ticks < kShotTicks) return;
        if (!Shot(4)) return;
        return Go(Step::HolesBack);
    case Step::HolesBack:
        if (!RedFell(puppet) || !Read(puppet, now) || Ended(detail::CheckRestored(g_base, now))) return;
        return Go(Step::Light);
    case Step::Light:
        if (g_ticks == 1) {
            if (!PutOn(puppet, "kerfur_argplush")) Finish(RV::Outcome::Invalid, "the kerfur_argplush body did not go on");
            return;
        }
        if (g_ticks < kSkinTicks || !Read(puppet, g_base)) return;
        Hit(puppet);
        return Go(Step::LightRed);
    case Step::LightRed:
        if (!RedIsUp(puppet) || !Read(puppet, now) || Ended(detail::CheckTinted(g_base, now)) ||
            Ended(detail::CheckRed(g_base, now)))
            return;
        Hit(puppet);
        return Go(Step::LightPicture);
    case Step::LightPicture:
        Hold(puppet);
        if (g_ticks < kShotTicks) return;
        if (!Shot(5)) return;
        return Go(Step::LightBack);
    case Step::LightBack:
        if (!RedFell(puppet) || !Read(puppet, now) || Ended(detail::CheckRestored(g_base, now))) return;
        return Go(Step::Night);
    case Step::Night:
        if (g_ticks == 1) {
            SC::SetClock(g_day, 0, 0);
            if (!PutOn(puppet, coop::skins::kNativeSkinName)) Finish(RV::Outcome::Invalid, "the stock body did not go on");
            return;
        }
        // The game turns the sun on a timer of its own, so the sky follows a set clock late: turned now, by the same function.
        if (g_ticks == kStillTicks && !ue_wrap::component_calls::CallParamlessNamed(ue_wrap::daynightcycle::Cycle(), L"timer_changeSunRotation"))
            return Finish(RV::Outcome::Invalid, "the sun did not turn with the clock");
        if (g_ticks < kLightTicks || !Read(puppet, g_base)) return;
        Hit(puppet);
        return Go(Step::NightRed);
    case Step::NightRed:
        if (!RedIsUp(puppet) || !Read(puppet, now) || Ended(detail::CheckTinted(g_base, now)) ||
            Ended(detail::CheckRed(g_base, now)))
            return;
        Hit(puppet);
        return Go(Step::NightPicture);
    case Step::NightPicture:
        Hold(puppet);
        if (g_ticks < kShotTicks) return;
        if (!Shot(6)) return;
        return Finish(RV::Outcome::Pass, "slots, pixels, restores, skin change, 256x64 picture, holes, white skin, night; pictures 1-6 by eye");
    case Step::Done:
        return;
    }
}

}  // namespace

void Tick(const coop::net::Session* session) {
    static const bool armed = CF::ResolveEnum(CR::rows::hurt_tint_drill) != "off";
    if (!armed || g_step == Step::Done) return;
    if (!session || session->role() != coop::net::Role::Host) return;  // the guest only stands there
    coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(kGuest);
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    ++g_ticks;
    if (g_step != Step::Wait && !puppet.valid()) return Finish(RV::Outcome::Invalid, "the guest's puppet is gone");
    Run(*session, puppet);
}

}  // namespace coop::dev::hurt_tint_drill
