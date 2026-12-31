// coop/dev/hand_tool_drill.cpp -- see coop/dev/hand_tool_drill.h.

#include "coop/dev/hand_tool_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // hand_tool_drill
#include "coop/dev/director/director.h"   // LookAt
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_tool_show.h"
#include "coop/props/prop_damage_gate.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/arir_gun.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop_fire.h"  // ReadImpactHealth
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::hand_tool_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace CC = ue_wrap::component_calls;
namespace AG = ue_wrap::arir_gun;
namespace EL = coop::element;
namespace N  = coop::net;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace HT = coop::hand_tool_show;
namespace DG = coop::props::prop_damage_gate;
using ue_wrap::FVector;

enum class Arm { Off, Play, Join };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::hand_tool_drill);
        return v == "play" ? Arm::Play : v == "join" ? Arm::Join : Arm::Off;
    }();
    return a;
}

constexpr const char* kTag     = "htool";
constexpr const char* kHead    = "[HTOOL-DRILL] ";
constexpr uint64_t    kBoundMs = 180000;   // any wait: past it the run says INVALID, never a verdict
constexpr const wchar_t* kFlameRow = L"flamethrower";
constexpr const wchar_t* kFlameCls = L"prop_flamethrower_C";
constexpr const wchar_t* kCrankRow = L"flashlight_c";
constexpr const wchar_t* kCrankCls = L"prop_equipment_flashlight_c_C";
constexpr const wchar_t* kGunRow = L"arirGun_0";   // the row of the gun that fires; `arirGun` is the unusable one
constexpr const wchar_t* kGunCls = L"prop_arirGun_weapon_C";
constexpr const wchar_t* kRockCls = L"prop_rock_C";
constexpr float kRockCm = 1600.f;    // the rock's distance from the client's puppet: a beam hurts within 10 m of its hit
constexpr float kAimDot = 0.95f;     // the puppet's synced view looks at the rock

// The host runs Crank, Gun, Rock, Aim, Shot, Stow, Retake after Release; the client TakeGun, Open, Opening, Aim, Shot,
// Stow, Retake after Crank.
enum class Step {
    Wait, Take, Use, Release, TakeCrank, Crank, TakeGun, Open, Opening, Gun, Rock, Aim, Shot, Stow, Retake, Joiner, Done
};
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
HT::Counts g_base{};
ue_wrap::CachedObjRef g_rock;   // HOST
float g_health = 0.f;
FVector g_rockAt{};
ue_wrap::inventory::EquipRecord g_gun;   // CLIENT: its open gun's hand record, to take it out again

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}

// Whether slot 1's hand copy is a flamethrower, and whether its flame's effect is active.
bool FlameCopy(bool& active) {
    void* const m = coop::hand_item::MirrorActorForSlot(1);
    if (!m || R::ToString(R::NameOf(R::ClassOf(m))) != kFlameCls) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(m), L"eff_flamethrower");
    void* const eff = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(m) + off) : nullptr;
    return eff && CC::IsActive(eff, active);
}

// The local hand's own verb, as the player's input runs it. `player` null for a verb that takes none.
bool RunHandVerb(const wchar_t* verb, void* player) {
    void* const held = coop::hand_item::LocalHandActor();
    if (!held) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(held), verb));
    if (!f.valid() || (player && !f.Set<void*>(L"player", player))) return false;
    return ue_wrap::Call(held, f);
}

// ---- HOST ----
// A spot on the ground `distCm` from `from` (a standing body's centre) that it sees, tried around `forward`.
bool ClearSpot(void* body, const FVector& from, const FVector& forward, float distCm, FVector& out) {
    const float yaw = std::atan2(forward.Y, forward.X);
    const FVector eye{from.X, from.Y, from.Z + 60.f};
    for (const float turn : {0.f, 45.f, -45.f, 90.f, -90.f, 135.f, -135.f, 180.f}) {
        const float a = yaw + turn * 3.14159265f / 180.f;
        const FVector over{from.X + std::cos(a) * distCm, from.Y + std::sin(a) * distCm, from.Z + 300.f};
        ue_wrap::trace::Hit ground{}, sight{};
        if (!ue_wrap::trace::LineHitStatDyn(body, over, FVector{over.X, over.Y, from.Z - 1000.f}, &ground) || !ground.blocked)
            continue;
        out = FVector{ground.point.X, ground.point.Y, ground.point.Z + 30.f};
        if (ue_wrap::trace::LineHitChannel(body, eye, out, 0, nullptr, 0, &sight) && !sight.blocked) return true;
    }
    return false;
}

// The rock after the shot: gone, hurt or moved. The beam's damage is in by the time the client's word about it is read.
bool RockHit() {
    void* const rock = g_rock.Get();
    FVector at{};
    float health = 0.f;
    if (!rock || !E::TryGetActorLocation(rock, at)) return true;
    if (ue_wrap::prop::ReadImpactHealth(rock, health) && health < g_health) return true;
    const float dx = at.X - g_rockAt.X, dy = at.Y - g_rockAt.Y, dz = at.Z - g_rockAt.Z;
    return dx * dx + dy * dy + dz * dz > 25.f;
}

void HostTick(N::Session& s, Arm arm) {
    bool active = false;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    switch (g_step) {
    case Step::Wait:
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("htool c1 ready")) return;
        g_base = HT::GetCounts();
        Next(Step::Use);
        return;
    case Step::Use:
        // The client's state left ahead of its word on the same lane.
        if (!DC::SeenHas("htool c1 flame on") || !FlameCopy(active)) break;
        if (!active)
            return End(RV::Outcome::Fail, "the client lit its flamethrower and the host's copy of its hand shows no flame");
        if (arm == Arm::Join) {
            Next(Step::Joiner);
            return;
        }
        DC::Say("htool saw flame on");
        Next(Step::Release);
        return;
    case Step::Release:
        if (!DC::SeenHas("htool c1 flame off") || !FlameCopy(active)) break;
        if (HT::Lit(1, N::kHandToolFlame))
            return End(RV::Outcome::Fail, "the client let its flamethrower go and the host still holds its flame lit");
        // A particle component stays active until its last particles die.
        if (active) break;
        DC::Say("htool saw flame off");
        Next(Step::Crank);
        return;
    case Step::Crank:
        if (!DC::SeenHas("htool c1 cranked")) break;
        if (HT::GetCounts().cues == g_base.cues)
            return End(RV::Outcome::Fail, "the client cranked its flashlight and the host showed no crank");
        DC::Say("htool saw crank");
        Next(Step::Gun);
        return;
    case Step::Gun: {
        if (!DC::SeenHas("htool c1 gun open")) break;
        if (!HT::Lit(1, N::kHandToolArir))
            return End(RV::Outcome::Fail, "the client opened its arir gun and the host holds no open state for it");
        bool opened = false, moving = false;
        FVector at{};
        // The host's copy opens as its own montage allows.
        if (!AG::ReadOpen(coop::hand_item::MirrorActorForSlot(1), opened, moving) || !opened) break;
        if (!rp || !rp->valid() || !E::TryGetActorLocation(rp->GetActor(), at)) break;
        FVector spot{};
        if (!ClearSpot(rp->GetActor(), at, E::GetActorForwardVector(rp->GetActor()), kRockCm, spot))
            return End(RV::Outcome::Invalid, "no spot 16 m from the client is in its sight for the drill's rock");
        g_rock.Set(ue_wrap::item_spawn::Spawn(kRockCls, spot));
        if (!g_rock.Get()) return End(RV::Outcome::Invalid, "the drill's rock did not spawn");
        Next(Step::Rock);
        return;
    }
    case Step::Rock: {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(g_rock.Get());
        if (eid == EL::kInvalidId) break;
        DC::Say("htool rock " + std::to_string(static_cast<uint32_t>(eid)));
        Next(Step::Aim);
        return;
    }
    case Step::Aim: {
        if (!DC::SeenHas("htool c1 aimed")) break;
        // The shot is aimed by the puppet's synced view, which crosses apart from the chat: wait until it looks at the rock.
        FVector eye{}, at{};
        if (!rp || !rp->valid() || !rp->TryGetEyePosition(eye) || !E::TryGetActorLocation(g_rock.Get(), at)) break;
        const FVector d = rp->GetSyncedAimDirection(), to{at.X - eye.X, at.Y - eye.Y, at.Z - eye.Z};
        const float dot = d.X * to.X + d.Y * to.Y + d.Z * to.Z;
        if (dot <= 0.f || dot * dot < kAimDot * kAimDot * (to.X * to.X + to.Y * to.Y + to.Z * to.Z)) break;
        if (!ue_wrap::prop::ReadImpactHealth(g_rock.Get(), g_health))
            return End(RV::Outcome::Invalid, "the drill's rock has no health to read");
        g_rockAt = at;
        g_base = HT::GetCounts();
        DC::Say("htool shoot");
        Next(Step::Shot);
        return;
    }
    case Step::Shot: {
        std::string gate;
        if (!DC::SeenRestOf("htool c1 shot gate=", &gate)) break;
        if (gate != "0")
            return End(RV::Outcome::Fail, "the client's own beam ran its hits on the client: damage calls refused there " + gate);
        // The client's cue left ahead of its word on the same lane, so the host has fired by now or refused.
        if (HT::GetCounts().cues == g_base.cues)
            return End(RV::Outcome::Fail, "the client fired its arir gun and the host fired nothing");
        if (!RockHit()) return End(RV::Outcome::Invalid, "the host's beam left the rock untouched");
        DC::Say("htool saw shot");
        Next(Step::Stow);
        return;
    }
    case Step::Stow:
        // The client's off left ahead of its word on the same lane.
        if (!DC::SeenHas("htool c1 stowed")) break;
        if (HT::Lit(1, N::kHandToolArir))
            return End(RV::Outcome::Fail, "the client put its open arir gun away and the host still holds it open");
        DC::Say("htool saw stowed");
        Next(Step::Retake);
        return;
    case Step::Retake: {
        std::string open;
        if (!DC::SeenRestOf("htool c1 retaken open=", &open)) break;
        if (open != "1") return End(RV::Outcome::Invalid, "the client's gun came out of its record shut");
        if (!HT::Lit(1, N::kHandToolArir))
            return End(RV::Outcome::Fail, "the client took its arir gun out open and the host holds no open state for it");
        bool opened = false, moving = false;
        if (!AG::ReadOpen(coop::hand_item::MirrorActorForSlot(1), opened, moving) || !opened) break;
        return End(RV::Outcome::Pass, "the client's flame, crank, open gun and shot were shown, the shot's hits were the "
                                      "host's alone, and the gun taken out open was shown open");
    }
    case Step::Joiner: {
        // The joiner reads no chat from before it came, so it is told once its world is up.
        static bool named = false;
        if (!named && s.IsSlotWorldReady(2)) {
            DC::Say("htool armed2");
            named = true;
        }
        std::string rest;
        if (!DC::SeenRestOf("htool c2 flame=", &rest)) break;
        return End(rest == "1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                   "a flame lit before the join: the joiner's copy of that hand flame=" + rest);
    }
    default:
        return;
    }
    if (Expired()) End(RV::Outcome::Invalid, "the other side's word, or its hand's copy, never came");
}

// ---- CLIENTS ----
void ClientTick(Arm arm, uint8_t me) {
    void* const player = coop::players::Registry::Get().Local();
    if (g_step == Step::Wait) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !player) return;
        if (me == 1) DC::Say("htool c1 ready");
        Next(me == 1 ? Step::Take : Step::Joiner);
        return;
    }
    if (g_step == Step::Joiner) {   // slot 2 alone, the join arm's joiner
        if (arm != Arm::Join || me != 2 || !DC::SeenHas("htool armed2")) {
            if (Expired()) Next(Step::Done);
            return;
        }
        // The host's state for a joiner left ahead of the word that armed it.
        bool active = false;
        if (!HT::Lit(1, N::kHandToolFlame)) DC::Say("htool c2 flame=0");
        else if (FlameCopy(active) && active) DC::Say("htool c2 flame=1");
        else {
            if (Expired()) Next(Step::Done);
            return;
        }
        Next(Step::Done);
        return;
    }
    if (me != 1 || !player) return;
    if (Expired()) {   // the host's own bound says INVALID
        Next(Step::Done);
        return;
    }
    switch (g_step) {
    case Step::Take:
        if (!coop::dev::drill_hand::TakeIntoHandNow(kFlameRow, kFlameCls)) return Next(Step::Done);
        Next(Step::Use);
        return;
    case Step::Use:
        if (!coop::hand_item::OwnAnnounced(kFlameCls)) return;
        if (!RunHandVerb(L"playerHandUse_LMB", player)) return Next(Step::Done);
        DC::Say("htool c1 flame on");
        Next(arm == Arm::Join ? Step::Done : Step::Release);
        return;
    case Step::Release:
        if (!DC::SeenHas("htool saw flame on")) return;
        if (!RunHandVerb(L"playerHandRelease_LMB", player)) return Next(Step::Done);
        DC::Say("htool c1 flame off");
        Next(Step::TakeCrank);
        return;
    case Step::TakeCrank:
        if (!DC::SeenHas("htool saw flame off")) return;
        if (!coop::dev::drill_hand::TakeIntoHandNow(kCrankRow, kCrankCls)) return Next(Step::Done);
        Next(Step::Crank);
        return;
    case Step::Crank:
        if (!coop::hand_item::OwnAnnounced(kCrankCls)) return;
        if (!RunHandVerb(L"crank", nullptr)) return Next(Step::Done);
        DC::Say("htool c1 cranked");
        Next(Step::TakeGun);
        return;
    case Step::TakeGun:
        if (!DC::SeenHas("htool saw crank")) return;
        if (!coop::dev::drill_hand::TakeIntoHandNow(kGunRow, kGunCls)) return Next(Step::Done);
        Next(Step::Open);
        return;
    case Step::Open:
        if (!coop::hand_item::OwnAnnounced(kGunCls)) return;
        if (!RunHandVerb(L"playerHandUse_RMB", player)) return Next(Step::Done);
        Next(Step::Opening);
        return;
    case Step::Opening: {
        bool opened = false, moving = false;
        if (!AG::ReadOpen(coop::hand_item::LocalHandActor(), opened, moving) || !opened || moving) return;
        DC::Say("htool c1 gun open");
        Next(Step::Aim);
        return;
    }
    case Step::Aim: {
        std::string eid;
        if (!DC::SeenRestOf("htool rock ", &eid)) return;
        void* const rock = EL::LiveActorOfType(static_cast<EL::ElementId>(std::strtoul(eid.c_str(), nullptr, 10)),
                                               EL::ElementType::Prop);
        FVector at{};
        if (!rock || !E::TryGetActorLocation(rock, at)) return;
        E::SetControlRotation(E::GetController(player), coop::director::LookAt(E::GetCameraLocation(), at));
        DC::Say("htool c1 aimed");
        Next(Step::Shot);
        return;
    }
    case Step::Shot: {
        if (!DC::SeenHas("htool shoot")) return;
        // The beam is born, and its begin play run, inside the left use: any hit it dealt here is refused and counted there.
        const DG::Counts before = DG::GetCounts();
        if (!RunHandVerb(L"playerHandUse_LMB", player)) return Next(Step::Done);
        const DG::Counts after = DG::GetCounts();
        DC::Say("htool c1 shot gate=" + std::to_string(after.impact + after.fire - before.impact - before.fire));
        Next(Step::Stow);
        return;
    }
    case Step::Stow: {
        if (!DC::SeenHas("htool saw shot")) return;
        // The open gun's record as the game would file it, kept to take that gun out again; another item takes the hand.
        if (!ue_wrap::inventory::ReadHold(g_gun) ||
            !ue_wrap::save_record::CaptureOwnRecord(coop::hand_item::LocalHandActor(), g_gun.data) ||
            !coop::dev::drill_hand::TakeIntoHandNow(kCrankRow, kCrankCls))
            return Next(Step::Done);
        DC::Say("htool c1 stowed");
        Next(Step::Retake);
        return;
    }
    case Step::Retake: {
        if (!DC::SeenHas("htool saw stowed")) return;
        if (!ue_wrap::inventory::WriteHold(g_gun) || !ue_wrap::engine::CallMainPlayerUpdateHold(player))
            return Next(Step::Done);
        bool opened = false, moving = false;
        const bool open = AG::ReadOpen(coop::hand_item::LocalHandActor(), opened, moving) && opened;
        DC::Say(std::string("htool c1 retaken open=") + (open ? "1" : "0"));
        Next(Step::Done);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(N::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (s->role() == N::Role::Host) HostTick(*s, arm);
    else ClientTick(arm, static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()));
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait;
    g_stepMs = 0;
}

}  // namespace coop::dev::hand_tool_drill
