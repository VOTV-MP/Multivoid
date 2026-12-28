// coop/player/skin_preview.cpp -- see coop/player/skin_preview.h.
//
// The mannequin is a real inert mainPlayer_C puppet spawned through the proven
// ue_wrap::puppet::SpawnPuppet path (CMC tick off, actor tick off, gamemode.mainPlayer
// protected, AnimBP live) -- the same shape network puppets use. It is LOCAL-ONLY:
// never a slot, never on the wire. Collision is disabled so it cannot block or be
// picked up. The skin under the cursor is applied live via client_model::ApplySkinToBody
// (the two-body invariant), so hovering a tile is a real 3D preview.

#include "coop/player/skin_preview.h"

#include "coop/dev/skin_thumb_probe.h"
#include "coop/player/client_model.h"
#include "coop/player/skin_effects.h"
#include "coop/player/skin_registry.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"   // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

namespace coop::skin_preview {
namespace {

namespace Pup = ue_wrap::puppet;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace CM  = coop::client_model;

// Game-thread mannequin state.
void*       g_mannequin    = nullptr;
R::SlotId     g_mannequinIdx;
std::string g_appliedSkin;   // the skin the last apply ran for
bool        g_appliedOk = false;  // whether that apply put it on
ue_wrap::CachedObjRef g_nativeMesh;  // the mannequin's own stock body mesh, read at its spawn
bool        g_looks = false;         // the head was turned to g_lookAt on the last tick
ue_wrap::FVector g_lookAt{};
const char* g_why = "not asked for yet";   // what stands between a request and a worn skin, for WhyNot

// The keep-alive and the request: the game thread's alone (every caller is the Profile section's tick, the dev probe's tick or
// the session teardown), so no lock stands between them.
uint64_t    g_lastActiveMs = 0;   // last Activate() call -- the keep-alive stamp
bool        g_hasPending = false;
std::string g_pendingSkin;
std::string g_requestedSkin;      // the skin the last Activate named
bool        g_spawnRefused = false;   // the mannequin's spawn was refused for g_requestedSkin: not tried again for it

// Despawn the mannequin this long after nothing asks for it.
constexpr uint64_t kHideAfterMs = 3000;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

// The body is the class's own (the spawn keeps the mesh and AnimClass mainPlayer_C carries), so it needs a world and a camera
// and no local player: the main menu has none.
void SpawnMannequin() {
    void* m = Pup::SpawnPuppet(E::GetCameraLocation(), nullptr, nullptr);
    if (!m) {
        UE_LOGW("skin_preview: mannequin spawn failed for '%s'; it is not tried again for that skin", g_requestedSkin.c_str());
        g_why = "the puppet spawn was refused";
        g_spawnRefused = true;
        return;
    }
    E::SetActorEnableCollision(m, false);  // display-only: no block, no pickup, no step-on
    // A host with nobody connected opens the settings in a paused game, and the head still has to turn there.
    if (!coop::dev::skin_thumb_probe::StaysPaused())
        for (void* mesh : {Pup::GetMeshPlayerVisibleComponent(m), Pup::GetNativeBodyMeshComponent(m)})
            if (!E::SetTickableWhenPaused(mesh, true)) UE_LOGW("skin_preview: the mannequin takes no pose while the game is paused");
    g_mannequin    = m;
    g_mannequinIdx = R::SlotOf(m);
    g_appliedSkin.clear();  // force a fresh apply on the next Tick
    // The stock body, read before any skin goes on: what the stock skin puts back.
    g_nativeMesh.Set(Pup::GetComponentSkeletalMeshAsset(Pup::GetNativeBodyMeshComponent(m)));
    void* const stock = g_nativeMesh.Get();
    void* const anim = Pup::GetMeshPlayerVisibleAnimClass(m);
    g_why = !stock ? "the class's own body has no mesh" : !anim ? "the class's own body has no animation" : "the mannequin stands";
    UE_LOGI("skin_preview: mannequin spawned %p (display-only) native mesh=%p animClass=%p", m, stock, anim);
}

void HideMannequin() {
    if (!g_mannequin) return;
    coop::skin_effects::OnBodyDestroyed(g_mannequin);   // the face is an actor of its own
    if (R::IsLiveAt(g_mannequin, g_mannequinIdx)) E::DestroyActor(g_mannequin);
    g_mannequin    = nullptr;
    g_mannequinIdx = {};
    g_nativeMesh.Reset();
    g_looks        = false;
    g_appliedSkin.clear();
    UE_LOGI("skin_preview: mannequin hidden");
}

}  // namespace

void Activate(const std::string& name) {
    UE_ASSERT_GAME_THREAD("skin_preview::Activate");
    g_lastActiveMs = NowMs();
    if (name != g_requestedSkin) {
        g_requestedSkin = name;
        g_spawnRefused = false;   // a new request: the spawn is tried once for it
    }
    g_pendingSkin = name;
    g_hasPending = true;
}

void Tick() {
    UE_ASSERT_GAME_THREAD("skin_preview::Tick");
    const uint64_t now = NowMs();
    const bool panelActive = (g_lastActiveMs != 0) && (now - g_lastActiveMs) <= kHideAfterMs;

    if (!panelActive) {
        if (g_mannequin) HideMannequin();
        g_spawnRefused = false;   // nothing asks: the next request starts fresh
        return;
    }
    // A mannequin the world took with it (a level load) is forgotten here and stood up again on the next tick.
    if (g_mannequin && !R::IsLiveAt(g_mannequin, g_mannequinIdx)) { HideMannequin(); return; }
    if (!g_mannequin && !g_spawnRefused) SpawnMannequin();
    if (!g_mannequin) return;

    // Apply the pending skin (hovered / current) if it changed.
    std::string want;
    if (g_hasPending) {
        g_hasPending = false;
        want = g_pendingSkin;
    }
    // A skin file being made waits: nothing is put on and nothing latched, so it goes on once it is made.
    if (!want.empty() && want != g_appliedSkin && coop::skins::IsBuiltSkin(want) &&
        CM::CanWear(want) == CM::Wearable::Making) {
        g_why = "the skin is being made";
        want.clear();
    }
    if (!want.empty() && want != g_appliedSkin) {
        g_appliedOk = CM::ApplySkinToBody(g_mannequin, want, g_nativeMesh.Get());
        g_why = g_appliedOk            ? "the skin is worn"
                : g_nativeMesh.Alive() ? "the skin's body mesh did not apply"
                                       : "the class's own body has no mesh, so the skin did not apply";
        const bool waits = !g_appliedOk && coop::skin_effects::TakeWaited();
        if (waits) {  // its class is still loading: the same pick again
            g_hasPending = true;
            g_pendingSkin = want;
        } else if (g_appliedOk) {
            coop::skin_effects::FaceRunsInPause(g_mannequin);
            UE_LOGI("skin_preview: applied '%s' to mannequin", want.c_str());
        } else {
            UE_LOGW("skin_preview: apply '%s' failed (mesh missing?) -- mannequin keeps previous",
                    want.c_str());
        }
        if (!waits) g_appliedSkin = want;
    }

    // Reposition in front of the camera, offset to one side so the settings screen does
    // not fully cover it, facing the player. Tune kForwardCm / kRightCm / the Z
    // drop after a hands-on look.
    const ue_wrap::FVector  camLoc = E::GetCameraLocation();
    const ue_wrap::FRotator camRot = E::GetCameraRotation();
    const float yaw = camRot.Yaw * 0.01745329252f;  // deg -> rad (UE forward = (cos yaw, sin yaw))
    const ue_wrap::FVector fwd{ std::cos(yaw), std::sin(yaw), 0.f };
    const ue_wrap::FVector right{ -std::sin(yaw), std::cos(yaw), 0.f };
    constexpr float kForwardCm = 260.f;
    constexpr float kRightCm   = 150.f;
    const ue_wrap::FVector pos{
        camLoc.X + fwd.X * kForwardCm + right.X * kRightCm,
        camLoc.Y + fwd.Y * kForwardCm + right.Y * kRightCm,
        camLoc.Z - 20.f };
    E::SetActorLocation(g_mannequin, pos);
    E::SetActorRotation(g_mannequin, ue_wrap::FRotator{0.f, camRot.Yaw + 180.f, 0.f});

    // Straight ahead, level with the head. Undriven, the AnimBP looks at the player's camera, lower and to one side, and a
    // body whose mesh was just set looks at the look variable's default, a point near the world's origin.
    ue_wrap::FVector head{};
    g_looks = E::GetBoneWorldLocationByName(Pup::GetSkeletalMeshComponent(g_mannequin), L"head", head);
    if (!g_looks) return;
    constexpr float kLookDist = 10000.f;   // far, so a bone's sway barely turns the line
    g_lookAt = {head.X - fwd.X * kLookDist, head.Y - fwd.Y * kLookDist, head.Z};
    Pup::DriveHeadLookAtWorld(g_mannequin, g_lookAt);
}

Wear WearOf(const std::string& name) {
    if (!g_mannequin && g_spawnRefused && name == g_requestedSkin) return Wear::Refused;
    if (!g_mannequin || !R::IsLiveAt(g_mannequin, g_mannequinIdx) || name != g_appliedSkin) return Wear::Waiting;
    return g_appliedOk ? Wear::Worn : Wear::Refused;
}

const char* WhyNot() { return g_why; }

bool HeadOffDeg(float& outDeg) { return g_looks && Mannequin() && Pup::HeadLookOffDeg(g_mannequin, g_lookAt, outDeg); }

void* Mannequin() {
    return g_mannequin && R::IsLiveAt(g_mannequin, g_mannequinIdx) ? g_mannequin : nullptr;
}

void* StockMesh() { return Mannequin() ? g_nativeMesh.Get() : nullptr; }

void OnDisconnect() {
    UE_ASSERT_GAME_THREAD("skin_preview::OnDisconnect");
    HideMannequin();
    g_lastActiveMs = 0;
    g_pendingSkin.clear();
    g_hasPending = false;
    g_requestedSkin.clear();
    g_spawnRefused = false;
}

}  // namespace coop::skin_preview
