// coop/props/photo_flash_sync.cpp -- see coop/props/photo_flash_sync.h.
//
// 0.9.0n. mainGamemode_C::photo(newLocation, newRotation, flash, attach): PlaySound2D(digcam, 1, 1) and, with `flash`, a
// cameraFlash_C spawned at newLocation (its begin play lights for two frames and destroys it); then the capture.

#include "coop/props/photo_flash_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::photo_flash_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowPhoto, "photo_flash_sync", L"mainGamemode_C", L"photo", Declared);
constexpr int kTag = 0x50465301;  // 'PFS'
constexpr float kReachCm = 600.f;
constexpr uint64_t kAskGapMs = 500;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
uint64_t g_lastAsk[N::kMaxPeers] = {};
uint32_t g_sent = 0, g_shown = 0, g_refused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

void Show(const float at[3], bool flash) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return;
    static ue_wrap::CachedObjRef s_sound, s_att;
    void* sound = s_sound.Get();
    if (!sound) {
        for (const wchar_t* cls : {L"SoundCue", L"SoundWave"})
            for (void* o : R::FindObjectsByClass(cls))
                if (o && R::NameEquals(R::NameOf(o), L"digcam")) sound = o;
        s_sound.Set(sound);
    }
    void* att = s_att.Get();
    if (!att) {
        att = ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/misc/att_default.att_default");
        s_att.Set(att);
    }
    const ue_wrap::FVector loc{at[0], at[1], at[2]};
    if (sound) E::PlaySoundAtLocation(me, sound, loc, att, 1.f, 1.f);
    if (flash)
        if (void* const cls = ue_wrap::object_index::ClassByName(L"cameraFlash_C")) E::SpawnActor(cls, loc);
    ++g_shown;
}

void SendCue(const float at[3], bool flash, int skipSlot) {
    N::EventCuePayload p{};
    p.cueId = flash ? kCueShutterFlash : kCueShutter;
    p.x = at[0];
    p.y = at[1];
    p.z = at[2];
    if (g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p), skipSlot)) ++g_sent;
}

void OnPhotoPost(const sg::Call& call) {
    if (!call.locals || !call.function || !(IsHost() || IsClient()) || !g_session->connected()) return;
    const int32_t locOff = R::FindPropertyOffset(call.function, L"newLocation");
    int32_t off = -1;
    uint8_t mask = 0;
    if (locOff < 0 || !R::FindBoolProperty(call.function, L"flash", off, mask)) return;
    float at[3];
    std::memcpy(at, call.locals + locOff, sizeof(at));
    const bool flash = (call.locals[off] & mask) != 0;
    if (IsHost()) {
        SendCue(at, flash, -1);
        return;
    }
    N::PhotoFlashAskPayload p{};
    std::memcpy(p.loc, at, sizeof(at));
    p.flash = flash ? 1 : 0;
    if (g_session->SendReliable(N::ReliableKind::PhotoFlashAsk, &p, sizeof(p))) ++g_sent;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowPhoto, kTag, nullptr, &OnPhotoPost))
        UE_LOGE("photo_flash_sync: the watch on the gamemode's photo was refused");
}

void Tick() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowPhoto, kTag)) return;
    g_settled = true;
    if (sg::NameWatchLive(kRowPhoto, kTag)) UE_LOGI("photo_flash_sync: the watch on the gamemode's photo is live");
    else UE_LOGE("photo_flash_sync: the photo watch is not live -- a camera's shutter and flash are its taker's alone");
}

void OnAsk(int senderSlot, const N::PhotoFlashAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    if (!std::isfinite(p.loc[0]) || !std::isfinite(p.loc[1]) || !std::isfinite(p.loc[2]) || p.flash > 1) return;
    const uint64_t now = ::GetTickCount64();
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{};
    const bool reach = body && E::TryGetActorLocation(body, at) &&
                       (at.X - p.loc[0]) * (at.X - p.loc[0]) + (at.Y - p.loc[1]) * (at.Y - p.loc[1]) +
                               (at.Z - p.loc[2]) * (at.Z - p.loc[2]) <= kReachCm * kReachCm;
    if (!reach || now - g_lastAsk[senderSlot] < kAskGapMs) {
        if (++g_refused <= 4)
            UE_LOGW("photo_flash_sync: HOST slot %d's photo refused (%s)", senderSlot, reach ? "too soon" : "no body near it");
        return;
    }
    g_lastAsk[senderSlot] = now;
    Show(p.loc, p.flash != 0);
    SendCue(p.loc, p.flash != 0, senderSlot);
    if (g_shown <= 4) UE_LOGI("photo_flash_sync: HOST slot %d took a photo%s -- shown here and sent on", senderSlot,
                              p.flash ? " with the flash" : "");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueShutter && p.cueId != kCueShutterFlash) return false;
    if (!IsClient() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    const float at[3] = {p.x, p.y, p.z};
    Show(at, p.cueId == kCueShutterFlash);
    if (g_shown <= 4) UE_LOGI("photo_flash_sync: CLIENT a photo taken at (%.0f,%.0f,%.0f)%s", p.x, p.y, p.z,
                              p.cueId == kCueShutterFlash ? " with the flash" : "");
    return true;
}

void OnDisconnect() {
    if (g_sent || g_shown || g_refused)
        UE_LOGI("photo_flash_sync: session end -- sent %u, shown %u, refused %u", g_sent, g_shown, g_refused);
    g_sent = g_shown = g_refused = 0;
    for (uint64_t& t : g_lastAsk) t = 0;
}

}  // namespace coop::photo_flash_sync
