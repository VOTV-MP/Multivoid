// coop/props/detector_sync.cpp -- see coop/props/detector_sync.h.
//
// 0.9.0n. comp_metalDetector_C::checkRadius (a 0.25 s timer while `active`): a trace of 500 along getVector from
// getLocation; on a blocking hit, `hitloc` and `hitnormal` are set, the closest obj_trigger actor within 2500 of the hit
// sets `powr` = (1 - distance / 2500) * the cosine of its bearing and `maxt` = lerp(1, 0.05, powr^2), the beep's pitch
// lerp(1, 1.5, powr^2) and the glow's template, else `maxt` 2 and pitch 0.8; with the hit, eff_metaldetectorpulse at it,
// its `opacity` lerp(0.1, 1, powr). Its tick beeps (detectorBeepComponent's Activate) each `maxt`.

#include "coop/props/detector_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::detector_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowCheck, "detector_sync", L"comp_metalDetector_C", L"checkRadius", Declared);
constexpr int kTag = 0x4D444554;   // 'MDET'

constexpr float kNoHit = -1.0e30f;          // written into hitloc.Z before a check: still there after it, no hit
constexpr uint64_t kFreshMs = 700;          // a holder's checks come each 250 ms; past this its detector is off
constexpr uint64_t kAskGapMs = 150;         // HOST: one sender's pulses, at most six a second (a detector sends four)
constexpr float kReachCm = 1000.f;          // HOST: the hit within this of the sender's body (the trace is 500 long)

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
ue_wrap::FVector g_beforeHit{};
void* g_checking = nullptr;                 // the local detector whose check is running

// Each slot's detector as this peer last heard it.
struct Remote {
    uint64_t lastAt = 0, beepAt = 0;
    float powr = 0.f;
    bool found = false;
};
Remote g_remote[N::kMaxPeers];
uint64_t g_lastAsk[N::kMaxPeers] = {};
uint32_t g_sent = 0, g_shown = 0, g_beeps = 0, g_refused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

template <class T>
T* Field(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? reinterpret_cast<T*>(static_cast<char*>(obj) + off) : nullptr;
}

// A detector this peer's own player runs: on the hand's prop or on the player.
bool IsLocal(void* comp) {
    void* const owner = comp ? R::OuterOf(comp) : nullptr;
    if (!owner) return false;
    return owner == coop::players::Registry::Get().Local() || owner == coop::hand_item::LocalHandActor();
}

void* Body(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

void* Asset(const wchar_t* name, void*& cache) {
    if (!cache || !R::IsLive(cache)) cache = R::FindObject(name);
    return cache && R::IsLive(cache) ? cache : nullptr;
}

// Another player's pulse at its hit, as the detector shows its own.
void ShowPulse(const N::DetectorPulsePayload& p) {
    static void* s_tmpl = nullptr;
    static void* s_cdo = nullptr;
    static void* s_spawn = nullptr;
    static void* s_setFloat = nullptr;
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !Asset(L"eff_metaldetectorpulse", s_tmpl)) return;
    if (!s_spawn) {
        s_cdo = R::FindClassDefaultObject(L"GameplayStatics");
        if (void* const gs = R::FindClass(L"GameplayStatics")) s_spawn = R::FindFunction(gs, L"SpawnEmitterAtLocation");
        if (void* const psc = R::FindClass(L"ParticleSystemComponent")) s_setFloat = R::FindFunction(psc, L"SetFloatParameter");
    }
    if (!s_cdo || !s_spawn) return;
    const ue_wrap::FVector at{p.x, p.y, p.z};
    const float nx = p.nx / 127.f, ny = p.ny / 127.f, nz = p.nz / 127.f;
    const ue_wrap::FRotator rot{std::asin(nz < -1.f ? -1.f : nz > 1.f ? 1.f : nz) * 57.29578f, std::atan2(ny, nx) * 57.29578f, 0.f};
    const ue_wrap::FVector scale{1.f, 1.f, 1.f};
    ue_wrap::ParamFrame f(s_spawn);
    f.Set<void*>(L"WorldContextObject", me);
    f.Set<void*>(L"EmitterTemplate", s_tmpl);
    f.SetRaw(L"Location", &at, sizeof(at));
    f.SetRaw(L"Rotation", &rot, sizeof(rot));
    f.SetRaw(L"Scale", &scale, sizeof(scale));
    f.Set<bool>(L"bAutoDestroy", true);
    f.Set<uint8_t>(L"PoolingMethod", 0);
    f.Set<bool>(L"bAutoActivateSystem", true);
    if (!ue_wrap::Call(s_cdo, f)) return;
    void* const psc = f.Get<void*>(L"ReturnValue");
    if (psc && s_setFloat) {
        static R::FName s_opacity{0, 0};
        if (s_opacity.ComparisonIndex == 0) s_opacity = ue_wrap::fname_utils::StringToFName(L"opacity");
        ue_wrap::ParamFrame o(s_setFloat);
        const float powr = p.powr / 255.f;
        if (o.valid() && o.Set<R::FName>(L"ParameterName", s_opacity) && o.Set<float>(L"Param", 0.1f + 0.9f * powr))
            ue_wrap::Call(psc, o);
    }
    ++g_shown;
}

void Beep(int slot, const Remote& r) {
    static void* s_sound = nullptr;
    static void* s_att = nullptr;
    void* const me = coop::players::Registry::Get().Local();
    void* const body = Body(slot);
    ue_wrap::FVector at{};
    if (!me || !body || !E::TryGetActorLocation(body, at) || !Asset(L"detectbeep", s_sound)) return;
    if (!s_att || !R::IsLive(s_att)) s_att = ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/misc/att_default.att_default");
    const float k = r.powr * r.powr;
    E::PlaySoundAtLocation(me, s_sound, at, s_att, 1.f, r.found ? 1.f + 0.5f * k : 0.8f);
    ++g_beeps;
}

void Play(int slot, const N::DetectorPulsePayload& p) {
    if (slot < 0 || slot >= static_cast<int>(N::kMaxPeers)) return;
    Remote& r = g_remote[slot];
    const uint64_t now = ::GetTickCount64();
    if (now >= r.lastAt + kFreshMs) r.beepAt = now;   // switched on: the first beep at once
    r.lastAt = now;
    r.powr = p.powr / 255.f;
    r.found = (p.flags & 2) != 0;
    if (p.flags & 1) ShowPulse(p);
}

sg::Verdict OnCheckPre(const sg::Call& c) {
    g_checking = nullptr;
    if (c.tag != kTag || !(IsHost() || IsClient()) || !g_session->connected() || !IsLocal(c.object)) return sg::Verdict::Run;
    ue_wrap::FVector* const hit = Field<ue_wrap::FVector>(c.object, L"hitloc");
    if (!hit) return sg::Verdict::Run;
    g_beforeHit = *hit;
    hit->Z = kNoHit;
    g_checking = c.object;
    return sg::Verdict::Run;
}

void OnCheckPost(const sg::Call& c) {
    if (c.tag != kTag || !g_checking || g_checking != c.object) return;
    g_checking = nullptr;
    ue_wrap::FVector* const hit = Field<ue_wrap::FVector>(c.object, L"hitloc");
    const ue_wrap::FVector* const normal = Field<ue_wrap::FVector>(c.object, L"hitnormal");
    const float* const powr = Field<float>(c.object, L"powr");
    const float* const maxt = Field<float>(c.object, L"maxt");
    const bool* const active = Field<bool>(c.object, L"active");
    if (!hit || !normal || !powr || !maxt) return;
    const bool wasHit = hit->Z != kNoHit;
    if (!wasHit) *hit = g_beforeHit;
    if (active && !*active) return;
    N::DetectorPulsePayload p{};
    p.x = hit->X;
    p.y = hit->Y;
    p.z = hit->Z;
    auto q = [](float v) { return static_cast<int8_t>(std::lround((v < -1.f ? -1.f : v > 1.f ? 1.f : v) * 127.f)); };
    p.nx = q(normal->X);
    p.ny = q(normal->Y);
    p.nz = q(normal->Z);
    const bool found = *maxt < 1.99f;
    const float pw = found ? (*powr < 0.f ? 0.f : *powr > 1.f ? 1.f : *powr) : 0.f;
    p.powr = static_cast<uint8_t>(std::lround(pw * 255.f));
    p.flags = static_cast<uint8_t>((wasHit ? 1 : 0) | (found ? 2 : 0));
    p.slot = 0;
    if (g_session->SendReliable(N::ReliableKind::DetectorPulse, &p, sizeof(p)) && ++g_sent <= 3)
        UE_LOGI("detector_sync: %s its detector's check sent (hit %d, found %d, strength %u)", IsHost() ? "HOST" : "CLIENT",
                wasHit ? 1 : 0, found ? 1 : 0, p.powr);
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowCheck, kTag, &OnCheckPre, &OnCheckPost))
        UE_LOGE("detector_sync: the watch on the metal detector's check was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowCheck, kTag)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowCheck, kTag)) UE_LOGI("detector_sync: the watch on the metal detector's check is live");
            else UE_LOGE("detector_sync: the detector watch is not live -- a detector beeps for its holder alone");
        }
    }
    if (!g_session || !g_session->connected()) return;
    // Each other player's detector beeps at its body while its checks keep coming, at the game's own interval.
    const uint64_t now = ::GetTickCount64();
    const int self = coop::players::Registry::Get().LocalPeerId();
    for (int slot = 0; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        Remote& r = g_remote[slot];
        if (slot == self || !r.lastAt || now >= r.lastAt + kFreshMs || now < r.beepAt) continue;
        Beep(slot, r);
        const float k = r.powr * r.powr;
        const float interval = r.found ? 1.f + (0.05f - 1.f) * k : 2.f;
        r.beepAt = now + static_cast<uint64_t>(interval * 1000.f);
    }
}

void OnPulse(int senderSlot, const N::DetectorPulsePayload& p) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
    if (IsClient()) {
        if (senderSlot == 0 && p.slot < N::kMaxPeers) Play(p.slot, p);   // the host's own (0) or a client's, passed on
        return;
    }
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const uint64_t now = ::GetTickCount64();
    void* const body = Body(senderSlot);
    ue_wrap::FVector by{};
    const bool reach = !(p.flags & 1) || (body && E::TryGetActorLocation(body, by) &&
                                          (p.x - by.X) * (p.x - by.X) + (p.y - by.Y) * (p.y - by.Y) +
                                                  (p.z - by.Z) * (p.z - by.Z) <= kReachCm * kReachCm);
    if (!reach || (g_lastAsk[senderSlot] && now < g_lastAsk[senderSlot] + kAskGapMs)) {
        if (++g_refused <= 4) UE_LOGW("detector_sync: HOST slot %d's detector check refused (%s)", senderSlot,
                                      reach ? "too soon" : "its hit not within reach");
        return;
    }
    g_lastAsk[senderSlot] = now;
    Play(senderSlot, p);
    N::DetectorPulsePayload out = p;
    out.slot = static_cast<uint8_t>(senderSlot);
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot)
        if (slot != senderSlot && g_session->IsSlotWorldReady(slot))
            g_session->SendReliableToSlot(slot, N::ReliableKind::DetectorPulse, &out, sizeof(out));
}


void OnDisconnect() {
    if (g_sent || g_shown || g_beeps || g_refused)
        UE_LOGI("detector_sync: session end -- checks sent %u, pulses shown %u, beeps %u, refused %u", g_sent, g_shown,
                g_beeps, g_refused);
    g_sent = g_shown = g_beeps = g_refused = 0;
    for (Remote& r : g_remote) r = Remote{};
    for (uint64_t& t : g_lastAsk) t = 0;
    g_checking = nullptr;
}

}  // namespace coop::detector_sync
