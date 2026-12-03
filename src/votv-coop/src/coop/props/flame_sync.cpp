// coop/props/flame_sync.cpp -- see coop/props/flame_sync.h.
//
// 0.9.0n prop_flamethrower_C: playerHandUse_LMB sets its `eff_flamethrower` particles and `audio` active and its tick
// on; playerHandRelease_LMB sets all three off. Its tick runs fireRay: a sphere trace from the flame's place along its
// forward vector, 250 to 800 cm, a little spread, and on a hit a sphere overlap of 15 to 30 cm whose actors with the
// objects interface are ignited (ignite 10). prop_equipment_flashlight_c_C (the crank flashlight): each step of its held
// right use runs `crank`, which shows its lamp and plays a short fade; the holder's crank goes out as a cue (CrankCue)
// and every other peer runs `crank` on its copy of that player's hand.

#include "coop/props/flame_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::flame_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowOn, "flame_sync", L"prop_flamethrower_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowOff, "flame_sync", L"prop_flamethrower_C", L"playerHandRelease_LMB", Declared);
UE_FACT_FN(kRowRay, "flame_sync", L"prop_flamethrower_C", L"fireRay", Declared);
UE_FACT_FN(kRowCrank, "flame_sync", L"prop_equipment_flashlight_c_C", L"crank", Declared);
constexpr int kTagOn = 0x464C4D31, kTagOff = 0x464C4D32, kTagRay = 0x464C4D33, kTagCrank = 0x464C4D34;   // 'FLM1'..'FLM4'
constexpr const wchar_t* kCrankClass = L"prop_equipment_flashlight_c_C";
constexpr const wchar_t* kClass = L"prop_flamethrower_C";

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
bool g_applying = false;   // a start or end this lane runs on a copy
bool g_casting = false;    // HOST: its cast from a client's flamethrower
bool g_on[N::kMaxPeers] = {};   // whose flame is on, as last said
bool g_ready[N::kMaxPeers] = {};  // HOST: each slot's world ready, for a joiner's lit flames
uint32_t g_sent = 0, g_shown = 0, g_casts = 0, g_raysRefused = 0, g_cranks = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }
bool IsFlame(void* o) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), kClass); }

void Send(uint8_t slot, bool on, int skip) {
    N::FlameStatePayload p{};
    p.slot = slot;
    p.on = on ? 1 : 0;
    if (g_session->SendReliable(N::ReliableKind::FlameState, &p, sizeof(p), skip) && ++g_sent <= 6)
        UE_LOGI("flame_sync: %s slot %u's flame %s -- sent", IsHost() ? "HOST" : "CLIENT", slot, on ? "on" : "off");
}

// This peer's copy of `slot`'s flamethrower shows its flame, or stops.
void Show(uint8_t slot, bool on) {
    void* const m = coop::hand_item::MirrorActorForSlot(slot);
    if (!IsFlame(m)) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), on ? L"playerHandUse_LMB" : L"playerHandRelease_LMB"));
    if (!f.valid()) return;
    g_applying = true;
    ue_wrap::Call(m, f);
    g_applying = false;
    if (++g_shown <= 6) UE_LOGI("flame_sync: slot %u's flame %s here", slot, on ? "shown" : "put out");
}

// The holder's own start or end goes out.
void OnLmbPost(const sg::Call& c) {
    if (g_applying || (c.tag != kTagOn && c.tag != kTagOff) || !(IsHost() || IsClient()) || !g_session->connected()) return;
    if (!IsFlame(c.object) || c.object != coop::hand_item::LocalHandActor()) return;
    const uint8_t me = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    const bool on = c.tag == kTagOn;
    if (me < N::kMaxPeers) g_on[me] = on;
    Send(me, on, -1);
}

bool IsCrank(void* o) { return o && R::IsLive(o) && R::NameEquals(R::NameOf(R::ClassOf(o)), kCrankClass); }

void SendCrank(uint8_t slot, int skip) {
    N::CrankCuePayload p{};
    p.slot = slot;
    g_session->SendReliable(N::ReliableKind::CrankCue, &p, sizeof(p), skip);
}

// This peer's copy of `slot`'s crank flashlight cranks: its lamp shows and fades as the holder's does.
void ShowCrank(uint8_t slot) {
    void* const m = coop::hand_item::MirrorActorForSlot(slot);
    if (!IsCrank(m)) return;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"crank"));
    if (!f.valid()) return;
    g_applying = true;
    ue_wrap::Call(m, f);
    g_applying = false;
    if (++g_cranks <= 6) UE_LOGI("flame_sync: slot %u's crank shown here", slot);
}

// The holder's own crank goes out.
void OnCrankPost(const sg::Call& c) {
    if (g_applying || c.tag != kTagCrank || !(IsHost() || IsClient()) || !g_session->connected()) return;
    if (!IsCrank(c.object) || c.object != coop::hand_item::LocalHandActor()) return;
    SendCrank(static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()), -1);
}

// fireRay is the host's alone: its own hand's, as the game ticks it, and its cast from a client's.
sg::Verdict OnRayPre(const sg::Call& c) {
    if (c.tag != kTagRay || !(IsHost() || IsClient()) || !g_session->connected()) return sg::Verdict::Run;
    if (IsHost() && (g_casting || c.object == coop::hand_item::LocalHandActor())) return sg::Verdict::Run;
    ++g_raysRefused;
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowOn, kTagOn, nullptr, &OnLmbPost) || !sg::WatchName(kRowOff, kTagOff, nullptr, &OnLmbPost) ||
        !sg::WatchName(kRowRay, kTagRay, &OnRayPre, nullptr) || !sg::WatchName(kRowCrank, kTagCrank, nullptr, &OnCrankPost))
        UE_LOGE("flame_sync: a watch on the flamethrower's start, end or ray, or the crank flashlight's crank, was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowOn, kTagOn) && sg::NameWatchSettled(kRowOff, kTagOff) && sg::NameWatchSettled(kRowRay, kTagRay) &&
            sg::NameWatchSettled(kRowCrank, kTagCrank)) {
            g_settled = true;
            if (sg::NameWatchLive(kRowOn, kTagOn) && sg::NameWatchLive(kRowOff, kTagOff) && sg::NameWatchLive(kRowRay, kTagRay) &&
                sg::NameWatchLive(kRowCrank, kTagCrank))
                UE_LOGI("flame_sync: the watches on the flamethrower's start, end and ray and the crank are live");
            else
                UE_LOGE("flame_sync: a flamethrower or crank watch is not live -- its flame, fires or lamp stay the holder's");
        }
    }
    if (!IsHost() || !g_session->connected()) return;
    const uint8_t me = static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    // A joiner is told every flame lit now.
    for (int j = 1; j < static_cast<int>(N::kMaxPeers); ++j) {
        const bool ready = g_session->IsSlotWorldReady(j);
        if (ready && !g_ready[j])
            for (uint8_t slot = 0; slot < N::kMaxPeers; ++slot)
                if (g_on[slot] && slot != j) {
                    N::FlameStatePayload p{};
                    p.slot = slot;
                    p.on = 1;
                    g_session->SendReliableToSlot(j, N::ReliableKind::FlameState, &p, sizeof(p));
                }
        g_ready[j] = ready;
    }
    for (uint8_t slot = 0; slot < N::kMaxPeers; ++slot) {
        if (!g_on[slot] || slot == me) continue;
        void* const m = coop::hand_item::MirrorActorForSlot(slot);
        if (!IsFlame(m)) {   // the flamethrower left that hand: its flame is out
            g_on[slot] = false;
            Send(slot, false, -1);
            continue;
        }
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(m), L"fireRay"));
        if (!f.valid()) continue;
        g_casting = true;
        ue_wrap::Call(m, f);
        g_casting = false;
        ++g_casts;
    }
}

void OnCrank(int senderSlot, const N::CrankCuePayload& p) {
    if (IsHost()) {
        if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
        ShowCrank(static_cast<uint8_t>(senderSlot));
        SendCrank(static_cast<uint8_t>(senderSlot), senderSlot);
        return;
    }
    if (!IsClient() || senderSlot != 0 || p.slot >= N::kMaxPeers) return;
    if (p.slot == static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId())) return;
    ShowCrank(p.slot);
}

void OnState(int senderSlot, const N::FlameStatePayload& p) {
    if (IsHost()) {
        if (senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
        const uint8_t slot = static_cast<uint8_t>(senderSlot);
        g_on[slot] = p.on != 0;
        Show(slot, g_on[slot]);
        Send(slot, g_on[slot], senderSlot);
        return;
    }
    if (!IsClient() || senderSlot != 0 || p.slot >= N::kMaxPeers) return;
    if (p.slot == static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId())) return;
    g_on[p.slot] = p.on != 0;
    Show(p.slot, g_on[p.slot]);
}

void OnDisconnect() {
    if (g_sent || g_shown || g_casts || g_raysRefused || g_cranks)
        UE_LOGI("flame_sync: session end -- sent %u, shown %u, host casts %u, rays refused %u, cranks shown %u", g_sent, g_shown,
                g_casts, g_raysRefused, g_cranks);
    g_sent = g_shown = g_casts = g_raysRefused = g_cranks = 0;
    for (bool& b : g_on) b = false;
    for (bool& b : g_ready) b = false;
}

}  // namespace coop::flame_sync
