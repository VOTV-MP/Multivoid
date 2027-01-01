// coop/dev/hand_tool_drill.cpp -- see coop/dev/hand_tool_drill.h.

#include "coop/dev/hand_tool_drill.h"
#include "drive_drill_verbs.h"  // TakeOut, Hold: the player's own verbs (co-located private header)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // hand_tool_drill
#include "coop/dev/director/director.h"   // LookAt
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_fails.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/restore_vitals.h"  // ApplyLocally
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"  // Settled: the gun's record is on its copy
#include "coop/player/player_damage.h"  // DeliveredCount, RefusedDamage
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_tool_show.h"
#include "coop/props/prop_act_request.h"  // PendingId: a shared prop's pickup is asked of the host
#include "coop/props/prop_damage_gate.h"
#include "coop/props/prop_syncer.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/arir_gun.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop_fire.h"  // ReadImpactHealth
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_player_verbs.h"  // InvokeMainPlayerSimulateDrop

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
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
namespace DV = coop::dev::drive_drill_verbs;
using ue_wrap::FVector;

enum class Arm { Off, Play, Join, Throw, All };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::hand_tool_drill);
        return v == "play" ? Arm::Play : v == "join" ? Arm::Join : v == "throw" ? Arm::Throw : v == "all" ? Arm::All
             : Arm::Off;
    }();
    return a;
}

constexpr const char *kTag = "htool", *kHead = "[HTOOL-DRILL] ";
constexpr uint64_t    kBoundMs = 180000;   // any wait: past it the run says INVALID, never a verdict
constexpr const wchar_t *kFlameRow = L"flamethrower", *kFlameCls = L"prop_flamethrower_C";
constexpr const wchar_t *kCrankRow = L"flashlight_c", *kCrankCls = L"prop_equipment_flashlight_c_C";
constexpr const wchar_t* kGunRow = L"arirGun_0";   // the row of the gun that fires; `arirGun` is the unusable one
constexpr const wchar_t *kGunCls = L"prop_arirGun_weapon_C", *kRockCls = L"prop_rock_C";
constexpr float kRockCm = 1600.f;    // the rock's distance from the client's puppet: a beam hurts within 10 m of its hit
constexpr float kAimDot = 0.998f;    // the puppet's synced view looks at what it fires at
constexpr float kPairCm = 600.f;     // the two players' farthest apart for one beam to hurt both
constexpr float kFeetCm = 80.f;      // below a body's middle: the beam leaves beside the camera and may pass a body, not its ground
// The throw arm: the gun's place ahead of the client's puppet (within a claim's reach), the walk away from it and the least
// distance from it the client hits at.
constexpr float kLooseCm = 200.f, kWalkCm = 1500.f, kClearCm = 1200.f;
constexpr const wchar_t* kHitFn = L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature";

// The host runs Crank, Gun, Rock, Aim, Shot, Stow, Retake, PlayerAim, PlayerShot, PlayerTold, Shut, Rewritten after
// Release; the client TakeGun, Open, Opening, Aim, Shot, Stow, Stowed, Retake, Regrip, Regripped, PlayerAim, PlayerShot,
// PlayerTold, Close, Closing after Crank. all runs play and then throw's steps in one game.
enum class Step {
    Wait, Take, Use, Release, TakeCrank, Crank, TakeGun, Open, Opening, Gun, Rock, Aim, Shot, Stow, Stowed, Retake, Regrip,
    Regripped, Joiner, Done, PlayerAim, PlayerShot, PlayerTold,
    Close, Closing, Shut, Rewritten,   // the closed gun whose record says open
    // The throw arm: the host lays the gun (LooseLay), names it, waits for the client clear, then for its hit; the
    // client takes the gun's syncing, walks away and hits.
    LooseLay, LooseName, LooseClear, LooseHit, LooseSync, LooseWalk, LooseFire
};
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
HT::Counts g_base{};
ue_wrap::CachedObjRef g_rock;   // HOST
bool g_shut = false;            // HOST: the open gun's copy read closed and still on the last tick
float g_health = 0.f;           // the rock's (host), then this peer's own player's
uint32_t g_delivered = 0, g_refused = 0;  // HOST, before the shot at its own player: hits delivered to guests, hits refused on puppets
FVector g_rockAt{};
std::wstring g_gunKey;                   // CLIENT: the key its open gun is filed under in its inventory
ue_wrap::CachedObjRef g_taken;           // CLIENT: that gun taken out, for the hand
bool g_stowAsked = false;                // CLIENT: its put-away became a question to the host
ue_wrap::CachedObjRef g_loose;           // HOST: the throw arm's gun
std::shared_ptr<coop::director::BackgroundWalk> g_walk;   // CLIENT: its walk away from that gun
int g_walkTurn = 0;

coop::dev::DrillFails g_fails;  // HOST, a red of the play or throw faults: the steps it has failed

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    if (g_fails.Any()) g_fails.Say(kTag);
    else RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}
// The reds whose faults one game shows side by side; hand_tool_show_off hides the others, so it ends at its first.
bool GoingOn() {
    using coop::config::ResolveFlag;
    return ResolveFlag(coop::config_registry::rows::hand_tool_beam_twice) ||
           ResolveFlag(coop::config_registry::rows::hand_tool_beam_delivery_off) ||
           ResolveFlag(coop::config_registry::rows::hand_tool_ask_off) ||
           ResolveFlag(coop::config_registry::rows::hand_tool_keep_off);
}
// A step a red fails is recorded and the drill goes on (true); any other run ends on it (false).
bool Failed(const char* step, const std::string& why) {
    if (!GoingOn()) return End(RV::Outcome::Fail, why), false;
    g_fails.Add(kTag, step, why);
    return true;
}

// Whether slot 1's hand copy is a flamethrower, and whether its flame's part `name` is active: the effect, or its sound.
bool FlameCopy(bool& active, const wchar_t* name = L"eff_flamethrower") {
    void* const m = coop::hand_item::MirrorActorForSlot(1);
    if (!m || R::ToString(R::NameOf(R::ClassOf(m))) != kFlameCls) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(m), name);
    void* const part = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(m) + off) : nullptr;
    return part && CC::IsActive(part, active);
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

// Whether slot 1's synced view looks at `at`.
bool LooksAt(coop::RemotePlayer& rp, const FVector& at) {
    FVector eye{};
    if (!rp.TryGetEyePosition(eye)) return false;
    const FVector d = rp.GetSyncedAimDirection(), to{at.X - eye.X, at.Y - eye.Y, at.Z - eye.Z};
    const float dot = d.X * to.X + d.Y * to.Y + d.Z * to.Z;
    return dot > 0.f && dot * dot >= kAimDot * kAimDot * (to.X * to.X + to.Y * to.Y + to.Z * to.Z);
}

bool OwnHealth(float& out) { return ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &out); }
// Every beam wounds both players and a wound bleeds on: each keeps itself well, but not while the shot at the host is judged.
void KeepWell() {
    static uint64_t s_ms = 0;
    if (g_step == Step::PlayerShot || g_step == Step::PlayerTold || ::GetTickCount64() - s_ms < 2000) return;
    s_ms = ::GetTickCount64();
    coop::dev::restore_vitals::ApplyLocally();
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

// One of the pair an arir gun's record files, [opened, fired]; -1 when the record has none.
int PairAt(const ue_wrap::save_record::SaveRecord& r, size_t i) {
    return r.bools.size() > 1 && r.bools[1].size() > i ? static_cast<int>(r.bools[1][i]) : -1;
}

// CLIENT: the gun's record in the inventory: its key, and whether it says open.
bool StoredGun(std::wstring& key, int& opened, int& fired) {
    ue_wrap::inventory::LivePersonalStore store;
    if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return false;
    for (const auto& rec : store.records) {
        if (rec.className != kGunCls) continue;
        key = rec.key;
        opened = PairAt(rec, 0);
        fired = PairAt(rec, 1);
        return true;
    }
    return false;
}

// CLIENT: the hand's record and the actor in the hand, as the game's own pickup left them.
void LogHand() {
    ue_wrap::inventory::EquipRecord r;
    const bool read = ue_wrap::inventory::ReadHold(r);
    const std::wstring first = !r.data.names.empty() && !r.data.names[0].empty() ? r.data.names[0][0] : std::wstring();
    void* const hand = coop::hand_item::LocalHandActor();
    const std::wstring held = hand ? R::ClassNameOf(hand) : std::wstring(L"none");
    UE_LOGI("%sclient: the hand's record read %d: name %ls class %ls first name %ls opened %d fired %d; in the hand %ls", kHead,
            read ? 1 : 0, r.propName.c_str(), r.data.className.c_str(), first.c_str(), PairAt(r.data, 0), PairAt(r.data, 1),
            held.c_str());
}

// CLIENT: a bool of this player's, -1 when it does not read.
int BoolOf(void* player, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(player), name);
    return off < 0 ? -1 : (*reinterpret_cast<const bool*>(static_cast<const char*>(player) + off) ? 1 : 0);
}

// CLIENT: all a put-away is judged by, said at each of its points. "Refused" is the player's own mark on a drop the
// inventory would not take and the game then destroyed.
void LogStow(const char* when, void* player) {
    ue_wrap::inventory::EquipRecord r;
    ue_wrap::inventory::ReadHold(r);
    void* const hand = coop::hand_item::LocalHandActor();
    void* const dropped = E::ReadMainPlayerDroppedItem(player);
    std::wstring key;
    int opened = -1, fired = -1;
    const bool filed = StoredGun(key, opened, fired);
    bool ragdoll = false, dead = false;
    E::ReadMainPlayerRagdollState(player, ragdoll, dead);
    UE_LOGI("%sclient: %s: in the hand %ls, the hand's record %ls, pockets %d, the gun filed %d, dropped last %ls, refused %d, "
            "in an animation %d, ragdoll %d, ask pending %u", kHead, when, hand ? R::ClassNameOf(hand).c_str() : L"none",
            r.data.className.c_str(), ue_wrap::inventory::LivePersonalStoreCount(), filed ? 1 : 0,
            dropped && R::IsLive(dropped) ? R::ClassNameOf(dropped).c_str() : L"none", BoolOf(player, L"lastDroppedItem_deleted"),
            BoolOf(player, L"animation"), ragdoll ? 1 : 0,
            static_cast<unsigned>(coop::prop_act_request::dev::PendingId()));
}

// CLIENT: the game's own verbs left no gun where one was due: said apart from a gun that came out shut.
void NoGun(const char* why) {
    UE_LOGW("%sclient: no gun: %s", kHead, why);
    DC::Say(std::string("htool c1 nogun ") + why);
    Next(Step::Done);
}

void HostTick(N::Session& s, Arm arm) {
    std::string nogun;
    if (g_step != Step::Done && DC::SeenRestOf("htool c1 nogun ", &nogun))
        return End(RV::Outcome::Invalid, "the client was left without its gun: " + nogun);
    bool active = false;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    switch (g_step) {
    case Step::Wait: {
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("htool c1 ready")) return;
        g_base = HT::GetCounts();
        return Next(arm == Arm::Throw ? Step::LooseLay : Step::Use);
    }
    case Step::LooseLay: {
        FVector at{}, spot{};
        if (!rp || !rp->valid() || !rp->HasPose() || !E::TryGetActorLocation(rp->GetActor(), at)) break;
        if (!ClearSpot(rp->GetActor(), at, E::GetActorForwardVector(rp->GetActor()), kLooseCm, spot))
            return End(RV::Outcome::Invalid, "no spot beside the client takes the drill's gun");
        g_loose.Set(ue_wrap::item_spawn::Spawn(kGunCls, spot));
        if (!g_loose.Get()) return End(RV::Outcome::Invalid, "the drill's gun did not spawn");
        Next(Step::LooseName);
        return;
    }
    case Step::LooseName: {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(g_loose.Get());
        if (eid == EL::kInvalidId) break;
        DC::Say("htool gun " + std::to_string(static_cast<uint32_t>(eid)));
        Next(Step::LooseClear);
        return;
    }
    case Step::LooseClear:
        if (DC::SeenHas("htool c1 stuck")) return End(RV::Outcome::Invalid, "the client found no way clear of the gun");
        if (!DC::SeenHas("htool c1 clear")) break;
        g_base = HT::GetCounts();
        DC::Say("htool hit");
        Next(Step::LooseHit);
        return;
    case Step::LooseHit: {
        std::string hit;
        if (!DC::SeenRestOf("htool c1 hit=", &hit)) break;
        if (hit != "1")
            return End(RV::Outcome::Invalid, "the client's hit did not run: " + hit);
        // The client's ask left ahead of its word on the same lane, so the host has fired by now or refused.
        const HT::Counts now = HT::GetCounts();
        if (now.asked == g_base.asked &&
            !Failed("throw", "the client's gun hit hard and the host fired nothing, refused " +
                                 std::to_string(now.refused - g_base.refused)))
            return;
        return End(RV::Outcome::Pass, "a gun the client syncs hit hard there, and the host fired it");
    }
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
        // The off ran on the copy ahead of the client's word, and a sound stops at once: one still playing is a flame
        // that was not put out. The effect stays active until its last particles die.
        if (bool sounding = false; FlameCopy(sounding, L"Audio") && sounding)
            return End(RV::Outcome::Fail, "the client let its flamethrower go and the flame on the host's copy of its hand still sounds");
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
        // Judged once the gun's record is on the copy: that record says closed, as at its take, and the copy keeps its own.
        if (!coop::hand_record_sync::Settled(1) || !coop::hand_record_sync::StoredClassIs(1, kGunCls) ||
            !AG::ReadOpen(coop::hand_item::MirrorActorForSlot(1), opened, moving))
            break;
        if (!opened) {
            // The copy opens as its own montage allows. A still, closed copy read on two ticks has had the show's turn
            // between them, and stays shut.
            const bool shown = g_shut;
            g_shut = !moving;
            if (moving || !shown) break;
            if (!Failed("gun", "the gun reads closed on the host's copy after its record was written")) return;
        }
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
        FVector at{};
        if (!rp || !rp->valid() || !E::TryGetActorLocation(g_rock.Get(), at) || !LooksAt(*rp, at)) break;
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
        if (gate != "0") {
            if (!Failed("shot", "the client's own beam ran its hits on the client: damage calls refused there " + gate)) return;
            DC::Say("htool saw shot");
            return Next(Step::Stow);
        }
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
        if (open != "1") return End(RV::Outcome::Invalid, "the client's gun came out of its inventory shut");
        if (!HT::Lit(1, N::kHandToolArir))
            return End(RV::Outcome::Fail, "the client took its arir gun out open and the host holds no open state for it");
        bool opened = false, moving = false;
        if (!AG::ReadOpen(coop::hand_item::MirrorActorForSlot(1), opened, moving) || !opened) break;
        DC::Say("htool aim host");
        Next(Step::PlayerAim);
        return;
    }
    case Step::PlayerAim: {
        if (!DC::SeenHas("htool c1 on host")) break;
        FVector me{}, them{};
        if (!rp || !rp->valid() || !E::TryGetActorLocation(coop::players::Registry::Get().Local(), me) ||
            !E::TryGetActorLocation(rp->GetActor(), them))
            break;
        const float dx = me.X - them.X, dy = me.Y - them.Y, dz = me.Z - them.Z;
        if (dx * dx + dy * dy + dz * dz > kPairCm * kPairCm)
            return End(RV::Outcome::Invalid, "the two players stand too far apart for one beam to hurt both");
        if (!LooksAt(*rp, FVector{me.X, me.Y, me.Z - kFeetCm})) break;
        if (!OwnHealth(g_health)) return End(RV::Outcome::Invalid, "the host's own health does not read");
        g_base = HT::GetCounts();
        g_delivered = coop::player_damage::DeliveredCount(), g_refused = coop::player_damage::RefusedDamage();
        DC::Say("htool fire at me");
        Next(Step::PlayerShot);
        return;
    }
    case Step::PlayerShot: {
        // The client's cue left ahead of its word on the same lane, so the host has fired by now or refused.
        if (!DC::SeenHas("htool c1 fired at you")) break;
        if (HT::GetCounts().cues == g_base.cues)
            return End(RV::Outcome::Fail, "the client fired at the host's player and the host fired nothing");
        float health = 0.f;
        if (!OwnHealth(health) || health >= g_health || coop::player_damage::RefusedDamage() == g_refused)
            return End(RV::Outcome::Invalid, "the host's beam met nothing near the two players");   // a wound bleeds on by itself
        DC::Say("htool saw hurt");
        Next(Step::PlayerTold);
        return;
    }
    case Step::PlayerTold: {
        std::string hurt;
        if (!DC::SeenRestOf("htool c1 hurt=", &hurt)) break;
        // The beam hits everyone near once for each thing on its line: each hit refused on the puppet is told once.
        const uint32_t sent = coop::player_damage::DeliveredCount() - g_delivered;
        const uint32_t made = coop::player_damage::RefusedDamage() - g_refused;
        if ((hurt != "1" || sent == 0 || sent != made) &&
            !Failed("player", "the client stands within the beam's reach: hurt=" + hurt + ", hits delivered to it=" +
                                  std::to_string(sent) + " of " + std::to_string(made) + " the beam made"))
            return;
        DC::Say("htool shut");
        Next(Step::Shut);
        return;
    }
    case Step::Shut: {
        if (!DC::SeenHas("htool c1 gun shut")) break;
        // The client's off left ahead of its word on the same lane.
        if (HT::Lit(1, N::kHandToolArir))
            return End(RV::Outcome::Fail, "the client closed its arir gun and the host still holds it open");
        bool opened = false, moving = false;
        if (!coop::hand_record_sync::Settled(1) ||
            !AG::ReadOpen(coop::hand_item::MirrorActorForSlot(1), opened, moving) || opened || moving)
            break;
        // The record read at the take says open; written once more, it must leave the closed copy closed.
        const ue_wrap::save_record::SaveRecord* const rec = coop::hand_record_sync::StoredRecord(1);
        if (!rec || rec->bools.size() < 2 || rec->bools[1].empty() || !rec->bools[1][0])
            return End(RV::Outcome::Invalid, "the host's record of the client's gun does not say open");
        coop::hand_record_sync::dev::WriteAgain(1);
        Next(Step::Rewritten);
        return;
    }
    case Step::Rewritten: {
        bool opened = false, moving = false;
        if (!coop::hand_record_sync::Settled(1) ||
            !AG::ReadOpen(coop::hand_item::MirrorActorForSlot(1), opened, moving))
            break;
        if (opened && !Failed("shut", "the closed gun reads open on the host's copy after its record was written again"))
            return;
        if (arm == Arm::All) return Next(Step::LooseLay);
        return End(RV::Outcome::Pass, "the client's flame, crank, open gun and shot were shown, the shots' hits were the "
                                      "host's alone, the gun taken out open was shown open, a shot at the host's player "
                                      "hurt it and, once, the client beside it, and the closed gun stayed closed");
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

// ---- THE THROW ARM, CLIENT ----
// The seconds `gun` still waits before a hit can fire it: a copy's landing, which fires nothing, starts that wait too.
float WaitOf(void* gun) {
    float wait = 0.f;
    return AG::ReadReload(gun, wait) ? wait : 0.f;
}

// The gun's own hard hit, run as its mesh's hit event with an impulse well past its threshold. Whether the gun took it: its
// hit path starts the wait after its fire.
const char* HardHit(void* gun) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(gun), kHitFn));
    bool fired = true;
    if (!AG::ReadFired(gun, fired) || fired) return "0, it had fired already";
    return f.valid() && f.Set<FVector>(L"NormalImpulse", FVector{50000.f, 0.f, 0.f}) && ue_wrap::Call(gun, f) &&
                   WaitOf(gun) > 0.f ? "1" : "0, the gun did not take it";
}

// A walk away from `gun`: behind its fire arrow (its own forward) first, then turned.
void WalkAway(void* gun, const FVector& me) {
    constexpr float kTurns[] = {0.f, 90.f, -90.f, 180.f};
    FVector at{};
    E::TryGetActorLocation(gun, at);
    const FVector fwd = E::GetActorForwardVector(gun);
    const float a = std::atan2(fwd.Y, fwd.X) + kTurns[g_walkTurn] * 3.14159265f / 180.f;
    g_walk = coop::director::StartBackgroundWalk(FVector{at.X + std::cos(a) * kWalkCm, at.Y + std::sin(a) * kWalkCm, me.Z},
                                                 150.f, 60, false, gun);
}

// The gun is this client's to hit only while it syncs it, so the claim is renewed each tick as a lasting interaction is.
void LooseClientTick(void* player) {
    std::string eid;
    if (!DC::SeenRestOf("htool gun ", &eid)) return;
    const uint32_t id = static_cast<uint32_t>(std::strtoul(eid.c_str(), nullptr, 10));
    void* const gun = EL::LiveActorOfType(static_cast<EL::ElementId>(id), EL::ElementType::Prop);
    if (!AG::IsGun(gun)) return;
    coop::prop_syncer::Claim(gun, N::PropSyncReason::DevDrill);
    const bool syncing = coop::prop_syncer::dev::EntryOf(id).state == coop::prop_syncer::dev::EntryState::Syncing;
    FVector me{}, at{};
    if (!E::TryGetActorLocation(player, me) || !E::TryGetActorLocation(gun, at)) return;
    const float dx = me.X - at.X, dy = me.Y - at.Y;
    switch (g_step) {
    case Step::LooseSync:
        if (!syncing) return;
        WalkAway(gun, me);
        Next(Step::LooseWalk);
        return;
    case Step::LooseWalk:
        if (!g_walk || g_walk->state.load() == 0) return;
        if (g_walk->state.load() == 1 && dx * dx + dy * dy >= kClearCm * kClearCm) {
            DC::Say("htool c1 clear");
            Next(Step::LooseFire);
        } else if (++g_walkTurn < 4) {
            WalkAway(gun, me);
            Next(Step::LooseWalk);
        } else {
            DC::Say("htool c1 stuck");
            Next(Step::Done);
        }
        return;
    case Step::LooseFire:
        if (!DC::SeenHas("htool hit") || (syncing && WaitOf(gun) > 0.f)) return;
        DC::Say(std::string("htool c1 hit=") + (syncing ? HardHit(gun) : "0, it no longer synced the gun"));
        Next(Step::Done);
        return;
    default:
        return;
    }
}

// ---- CLIENTS ----
void ClientTick(Arm arm, uint8_t me) {
    void* const player = coop::players::Registry::Get().Local();
    if (g_step == Step::Wait) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !player) return;
        if (me == 1) DC::Say("htool c1 ready");
        Next(me != 1 ? Step::Joiner : arm == Arm::Throw ? Step::LooseSync : Step::Take);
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
        if (g_step == Step::Stowed) {
            LogStow("at the put-away's bound", player);
            return NoGun("the put-away's record never came");
        }
        Next(Step::Done);
        return;
    }
    if (g_step == Step::LooseSync || g_step == Step::LooseWalk || g_step == Step::LooseFire)
        return LooseClientTick(player);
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
        // The game's own put-away of the open gun: dropped and collected into the inventory in one call.
        LogStow("before the put-away", player);
        if (!E::InvokeMainPlayerSimulateDrop(player, false, false, false)) return NoGun("the put-away's verb did not run");
        g_stowAsked = coop::prop_act_request::dev::PendingId() != 0;
        LogStow("after the put-away", player);
        Next(Step::Stowed);
        return;
    }
    case Step::Stowed: {
        if (coop::prop_act_request::dev::PendingId() != 0) return;   // a shared gun's pocket is the host's to answer
        int opened = -1, fired = -1;
        if (!StoredGun(g_gunKey, opened, fired)) {
            if (g_stowAsked) return;   // the record follows the host's answer; the bound says it never came
            return NoGun("the put-away filed no gun");
        }
        UE_LOGI("%sclient: the gun filed away under key %ls: opened %d fired %d", kHead, g_gunKey.c_str(), opened, fired);
        DC::Say("htool c1 stowed");
        Next(Step::Retake);
        return;
    }
    case Step::Retake:
        if (!DC::SeenHas("htool saw stowed")) return;
        // The inventory screen's take-out of that record, then the hand's pickup.
        g_taken.Set(DV::TakeOut(kGunCls, g_gunKey));
        if (!g_taken.Get()) return NoGun("the inventory gave no gun back");
        Next(Step::Regrip);
        return;
    case Step::Regrip:
        if (!DV::Hold(player, g_taken.Get()) && coop::prop_act_request::dev::PendingId() == 0)
            return NoGun("the pickup refused the gun");
        Next(Step::Regripped);
        return;
    case Step::Regripped: {
        if (coop::prop_act_request::dev::PendingId() != 0) return;   // a shared gun's pickup is the host's to answer
        LogHand();
        void* const hand = coop::hand_item::LocalHandActor();
        if (!hand || R::ClassNameOf(hand) != kGunCls) return NoGun("the hand holds no gun after the pickup");
        bool opened = false, moving = false;
        DC::Say(std::string("htool c1 retaken open=") + (AG::ReadOpen(hand, opened, moving) && opened ? "1" : "0"));
        Next(Step::PlayerAim);
        return;
    }
    case Step::PlayerAim: {
        if (!DC::SeenHas("htool aim host")) return;
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        FVector at{};
        if (!host || !host->valid() || !E::TryGetActorLocation(host->GetActor(), at)) return;
        E::SetControlRotation(E::GetController(player), coop::director::LookAt(E::GetCameraLocation(), FVector{at.X, at.Y, at.Z - kFeetCm}));
        DC::Say("htool c1 on host");
        Next(Step::PlayerShot);
        return;
    }
    case Step::PlayerShot:
        if (!DC::SeenHas("htool fire at me")) return;
        if (!OwnHealth(g_health) || !RunHandVerb(L"playerHandUse_LMB", player)) return NoGun("no gun in the hand to fire");
        DC::Say("htool c1 fired at you");
        Next(Step::PlayerTold);
        return;
    case Step::PlayerTold: {
        // The host's delivery left ahead of this word on the same lane.
        if (!DC::SeenHas("htool saw hurt")) return;
        float health = 0.f;
        DC::Say(std::string("htool c1 hurt=") + (OwnHealth(health) && health < g_health ? "1" : "0"));
        Next(Step::Close);
        return;
    }
    case Step::Close:
        if (!DC::SeenHas("htool shut")) return;
        if (!RunHandVerb(L"playerHandUse_RMB", player)) return NoGun("no gun in the hand to close");
        Next(Step::Closing);
        return;
    case Step::Closing: {
        bool opened = true, moving = false;
        if (!AG::ReadOpen(coop::hand_item::LocalHandActor(), opened, moving) || opened || moving) return;
        DC::Say("htool c1 gun shut");
        Next(arm == Arm::All ? Step::LooseSync : Step::Done);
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
    KeepWell();
    if (s->role() == N::Role::Host) HostTick(*s, arm);
    else ClientTick(arm, static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()));
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait, g_stepMs = 0;
    g_walk.reset(), g_walkTurn = 0;
}

}  // namespace coop::dev::hand_tool_drill
