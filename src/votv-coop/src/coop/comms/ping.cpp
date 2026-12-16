// coop/comms/ping.cpp -- see coop/comms/ping.h.

#include "coop/comms/ping.h"

#include "coop/comms/peer_action_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/perf_probe.h"
#include "coop/input/input_owner.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/nick_color.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace coop::ping {
namespace {

namespace N = coop::net;
namespace E = ue_wrap::engine;
using ue_wrap::FVector;

constexpr uint64_t kCooldownMs     = 5000;  // a sent ping to the next, on the pinging peer
constexpr uint64_t kHostCooldownMs = 4500;  // the host's, per player: shorter, so an ask that waited on the wire passes
constexpr uint64_t kTapMs          = 250;   // Alt down to up, alone, within this is a tap
constexpr float    kRayCm          = 10000000.f;  // the view ray's length: 100 km, past any map
constexpr float    kWorldBoundCm   = 100000000.f; // a point past this on any axis is no world point
constexpr float    kNearCm         = 1500.f;  // the ring is full size within this
constexpr float    kMinScale       = 0.35f;   // and never smaller than this, however far

N::Session*        g_session = nullptr;
std::atomic<int>   g_vk{VK_MENU};  // the ping key: VK_MENU a tap of Alt alone, 0 none
std::atomic<bool>  g_asked{false};    // a tap or a click asked for a ping; Update runs it
std::atomic<bool>  g_altArmed{false}; // Alt is down alone
std::atomic<uint64_t> g_altDownMs{0};
uint64_t           g_lastSentMs = 0;  // the local cooldown's start; 0: none
uint64_t           g_hostLast[coop::players::kMaxPeers] = {};  // HOST: each player's last ping taken
Counts             g_counts{};

// The live pings, one per player (a new one replaces its last), by slot.
struct Live {
    bool     on = false;
    FVector  at{};
    uint64_t startMs = 0;
};
Live g_live[coop::players::kMaxPeers];
std::atomic<bool> g_any{false};

std::mutex g_snapMu;
Snapshot   g_snap;

uint64_t Now() { return ::GetTickCount64(); }
bool Finite(const float v[3]) {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(v[i]) || std::fabs(v[i]) > kWorldBoundCm) return false;
    return true;
}
bool HostRunning() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool ClientConnected() { return g_session && g_session->connected() && g_session->role() == N::Role::Client; }

// A ping every peer shows: the slot's ring and the chat line.
void Apply(uint8_t slot, const float at[3]) {
    if (slot >= coop::players::kMaxPeers) return;
    g_live[slot] = Live{true, FVector{at[0], at[1], at[2]}, Now()};
    g_any.store(true, std::memory_order_release);
    ++g_counts.received;
    coop::peer_action_feed::AnnounceDirect(slot, coop::peer_action_feed::Action::PingedLocation);
    UE_LOGI("ping: slot %u pinged (%.0f,%.0f,%.0f)", static_cast<unsigned>(slot), at[0], at[1], at[2]);
}

// HOST: a ping taken: to every client, then here.
void HostTake(uint8_t slot, const float at[3]) {
    N::PingPayload p{};
    p.slot = slot;
    std::memcpy(p.at, at, sizeof(p.at));
    // The ping drill's red (ping_broadcast_off): the host keeps the ping to itself.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::ping_broadcast_off);
    if (!s_off) g_session->SendReliable(N::ReliableKind::Ping, &p, sizeof(p));
    Apply(slot, at);
}

// This player's ping of `at`: the host takes its own; a client asks.
bool Send(const float at[3]) {
    const uint64_t now = Now();
    if (g_lastSentMs != 0 && now - g_lastSentMs < kCooldownMs) return false;
    if (HostRunning()) {
        g_hostLast[0] = now;
        HostTake(0, at);
    } else if (ClientConnected()) {
        N::PingAskPayload p{};
        std::memcpy(p.at, at, sizeof(p.at));
        if (!g_session->SendReliable(N::ReliableKind::PingAsk, &p, sizeof(p))) return false;
    } else {
        return false;
    }
    g_lastSentMs = now;
    ++g_counts.sent;
    return true;
}

// The view ray's first hit, from the camera along its facing. Pawns and physics bodies count, the local body not.
bool TraceView(float out[3]) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return false;
    const FVector from = E::GetCameraLocation();
    const ue_wrap::FRotator r = E::GetCameraRotation();
    const float p = r.Pitch * 0.01745329f, y = r.Yaw * 0.01745329f;
    const FVector dir{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
    const FVector to{from.X + dir.X * kRayCm, from.Y + dir.Y * kRayCm, from.Z + dir.Z * kRayCm};
    const uint8_t types[] = {0, 1, 2, 3};  // WorldStatic, WorldDynamic, Pawn, PhysicsBody
    void* const ignore[] = {me};
    ue_wrap::trace::Hit hit{};
    if (!ue_wrap::trace::LineHitForObjects(me, from, to, types, 4, ignore, 1, &hit) || !hit.blocked) return false;
    // The map's invisible bounds (a ceiling some 800 m up, walls at the edges) are no place: the sky is a miss.
    const std::wstring cls = hit.actor ? ue_wrap::reflection::ClassNameOf(hit.actor) : std::wstring();
    if (cls == L"borders_C") return false;
    out[0] = hit.point.X;
    out[1] = hit.point.Y;
    out[2] = hit.point.Z;
    UE_LOGI("ping: the view ray hit %ls", cls.c_str());
    return true;
}

void RunAsked() {
    if (!g_asked.exchange(false, std::memory_order_acq_rel)) return;
    const uint64_t now = Now();
    if (g_lastSentMs != 0 && now - g_lastSentMs < kCooldownMs) {  // a press on cooldown does nothing
        ++g_counts.onCooldown;
        return;
    }
    if (!HostRunning() && !ClientConnected()) return;
    float at[3];
    if (!TraceView(at)) {
        ++g_counts.missed;
        UE_LOGI("ping: the view ray hit nothing; no ping");
        return;
    }
    Send(at);
}

// The live pings to the screen, as the nameplates project theirs.
void Project() {
    if (!g_any.load(std::memory_order_acquire)) return;
    Snapshot snap;
    const uint64_t now = Now();
    void* const me = coop::players::Registry::Get().Local();
    void* const pc = me ? E::GetController(me) : nullptr;
    const FVector cam = E::GetCameraLocation();
    const ue_wrap::FRotator r = E::GetCameraRotation();
    const float p = r.Pitch * 0.01745329f, y = r.Yaw * 0.01745329f;
    const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y);
    const FVector right{-sy, cy, 0.f};
    const FVector up{-sp * cy, -sp * sy, cp};
    bool any = false;
    for (int slot = 0; slot < static_cast<int>(coop::players::kMaxPeers); ++slot) {
        Live& l = g_live[slot];
        if (!l.on) continue;
        const float age = static_cast<float>(now - l.startMs) / 1000.f;
        if (age >= kLifeSec) { l.on = false; continue; }
        any = true;
        if (!pc || snap.count >= kMaxMarks) continue;
        Mark& m = snap.marks[snap.count++];
        const float dx = l.at.X - cam.X, dy = l.at.Y - cam.Y, dz = l.at.Z - cam.Z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        ue_wrap::FVector2D s{};
        m.inFront = E::ProjectWorldToScreen(pc, l.at, s, false);
        m.x = s.X;
        m.y = s.Y;
        const float sx = dx * right.X + dy * right.Y + dz * right.Z, su = dx * up.X + dy * up.Y + dz * up.Z;
        const float len = std::sqrt(sx * sx + su * su);
        m.dirX = len > 0.001f ? sx / len : 0.f;
        m.dirY = len > 0.001f ? -su / len : 1.f;
        m.scale = dist <= kNearCm ? 1.f : (std::max)(kNearCm / dist, kMinScale);
        m.ageSec = age;
        m.distM = dist / 100.f;
        m.colorRGB = coop::nick_color::PackedForSlot(slot);
    }
    {
        std::lock_guard<std::mutex> lk(g_snapMu);
        g_snap = snap;
    }
    if (!any) g_any.store(false, std::memory_order_release);
}

void ClearLive() {
    for (Live& l : g_live) l = Live{};
    g_any.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lk(g_snapMu);
    g_snap = Snapshot{};
}

}  // namespace

void Install(N::Session* session) { g_session = session; }

void OnDisconnect() {
    g_session = nullptr;
    g_lastSentMs = 0;
    for (uint64_t& t : g_hostLast) t = 0;
    g_counts = Counts{};
    g_asked.store(false);
    ClearLive();
}

// A press while the player types -- in the chat or another of our text fields, or in one of the game's own text
// screens (the console, the laptop, a notebook) -- is text, not a ping. Our overlay swallows keys while its surface
// is up, but not the side mouse buttons, and a game screen takes every key it is given.
static bool Typing(int vk) {
    namespace IO = coop::input::input_owner;
    return IO::OverlayOwnsText() || !IO::KeyFreeOfTextOwner(static_cast<unsigned>(vk));
}

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    const int vk = g_vk.load(std::memory_order_relaxed);
    if (vk == 0) return;
    switch (msg) {
    case WM_SYSKEYDOWN:
    case WM_KEYDOWN:
        if (wParam == VK_MENU) {
            if ((lParam & (1 << 30)) == 0) {  // not the held key's repeat
                g_altDownMs.store(Now(), std::memory_order_relaxed);
                g_altArmed.store(true, std::memory_order_relaxed);
            }
            return;
        }
        g_altArmed.store(false, std::memory_order_relaxed);  // Alt with another key is the game's
        if (static_cast<int>(wParam) == vk && (lParam & (1 << 30)) == 0 && !Typing(vk))
            g_asked.store(true, std::memory_order_release);
        return;
    case WM_SYSKEYUP:
    case WM_KEYUP:
        if (wParam == VK_MENU && vk == VK_MENU && g_altArmed.exchange(false, std::memory_order_relaxed) &&
            Now() - g_altDownMs.load(std::memory_order_relaxed) <= kTapMs && !Typing(VK_MENU))
            g_asked.store(true, std::memory_order_release);
        return;
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN: {
        g_altArmed.store(false, std::memory_order_relaxed);
        const int button = msg == WM_MBUTTONDOWN ? VK_MBUTTON
                         : GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
        if (button == vk && !Typing(vk)) g_asked.store(true, std::memory_order_release);
        return;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MOUSEWHEEL:
    case WM_KILLFOCUS:
    case WM_ACTIVATEAPP:
        g_altArmed.store(false, std::memory_order_relaxed);
        return;
    default:
        return;
    }
}

int KeyFromText(const std::string& k) {
    if (k.empty() || k == "alt") return VK_MENU;
    if (k == "off") return 0;
    if (k == "middle") return VK_MBUTTON;
    if (k.size() == 1) return std::toupper(static_cast<unsigned char>(k[0]));
    const long v = std::strtol(k.c_str(), nullptr, 0);
    return v > 0 && v < 256 ? static_cast<int>(v) : VK_MENU;
}

std::string KeyText(int vk) {
    if (vk == 0) return "off";
    if (vk == VK_MENU) return "alt";
    if (vk == VK_MBUTTON) return "middle";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    char b[8];
    std::snprintf(b, sizeof(b), "0x%02X", static_cast<unsigned>(vk));
    return b;
}

int KeyVk() { return g_vk.load(std::memory_order_relaxed); }

// The row changed (the F1 menu's Ping page, or a reset): the new key holds from the next press.
static void OnKeyRow() {
    const std::string text = coop::config::ResolveString(coop::config_registry::rows::ping_key);
    g_vk.store(KeyFromText(text), std::memory_order_relaxed);
    g_altArmed.store(false, std::memory_order_relaxed);
}

void Update() {
    coop::dev::perf_probe::Scope perf(coop::dev::perf_probe::Bucket::Ping);
    static bool s_subscribed = false;
    if (!s_subscribed) {
        s_subscribed = true;
        coop::config::Subscribe(coop::config_registry::rows::ping_key, &OnKeyRow);
        OnKeyRow();
    }
    RunAsked();
    Project();
}

void OnAsk(uint8_t senderSlot, const N::PingAskPayload& p) {
    if (!HostRunning() || senderSlot == 0 || senderSlot >= coop::players::kMaxPeers) return;
    const uint64_t now = Now();
    if (!Finite(p.at) || (g_hostLast[senderSlot] != 0 && now - g_hostLast[senderSlot] < kHostCooldownMs)) {
        ++g_counts.refused;
        UE_LOGI("ping: host refused slot %u's ask (%s)", static_cast<unsigned>(senderSlot),
                Finite(p.at) ? "cooldown" : "not a world point");
        return;
    }
    g_hostLast[senderSlot] = now;
    HostTake(senderSlot, p.at);
}

void OnPing(const N::PingPayload& p) {
    if (!ClientConnected() || p.slot >= coop::players::kMaxPeers || !Finite(p.at)) return;
    Apply(p.slot, p.at);
}

void GetSnapshot(Snapshot& out) {
    std::lock_guard<std::mutex> lk(g_snapMu);
    out = g_snap;
}

bool HasAny() { return g_any.load(std::memory_order_acquire); }

Counts GetCounts() { return g_counts; }

bool LiveAt(uint8_t slot, float out[3]) {
    if (slot >= coop::players::kMaxPeers || !g_live[slot].on) return false;
    out[0] = g_live[slot].at.X;
    out[1] = g_live[slot].at.Y;
    out[2] = g_live[slot].at.Z;
    return true;
}

void SetKey(const char* name) { g_vk.store(KeyFromText(name ? name : ""), std::memory_order_relaxed); }

bool PingAt(float x, float y, float z) {
    const float at[3] = {x, y, z};
    return Finite(at) && Send(at);
}

}  // namespace coop::ping
