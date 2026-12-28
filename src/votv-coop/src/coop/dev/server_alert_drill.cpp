// coop/dev/server_alert_drill.cpp -- see coop/dev/server_alert_drill.h.

#include "coop/dev/server_alert_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/server_farm.h"
#include "coop/interactables/serverbox_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/phys_mods.h"
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace coop::dev::server_alert_drill {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace PM = ue_wrap::phys_mods;
namespace SB = ue_wrap::serverbox;
namespace SS = coop::serverbox_sync;

constexpr const char* kTag = "server-alert";
constexpr uint8_t kAlertModule = 1;        // the desk's Server Alert module byte
constexpr uint64_t kBoundMs = 300000;      // a wait that ends on no event says INVALID past this (a join on a busy machine)
// The words (DevDrillMarker kServerAlert). Host to clients: kRang, after its alarm rang and the cue went out. Clients to host, the
// sender's slot in bits 8..15: kHeard (its console's alarm is on, rung by the host's cue) or kDeaf (it is not).
constexpr uint32_t kRang = 1, kHeard = 0x10, kDeaf = 0x11;

bool Enabled() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::server_alert_drill);
    return on;
}

uint64_t Now() { return ::GetTickCount64(); }

bool g_ended = false;
void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    g_ended = true;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(kTag, o, "%s", buf);
}

uint32_t g_read = 0, g_base = 0;
bool NextWord(uint32_t& w) {
    if (DM::Count(DM::Tag::kServerAlert) - g_base <= g_read) return false;
    w = DM::TokenAt(DM::Tag::kServerAlert, g_base + g_read++);
    return true;
}

void SetBool(void* o, const wchar_t* name, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!o || !R::FindBoolProperty(R::ClassOf(o), name, off, mask) || off < 0) return;
    uint8_t& b = static_cast<uint8_t*>(o)[off];
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

// HOST: the Server Alert module into a free desk slot by the desk's own plugInModule, cold swap held off for the plug as the physmods
// drill does, and the console on, as a powered desk's.
bool PlugAlert(void* desk, void* me) {
    uint8_t mods[PM::kSlots] = {};
    if (!PM::ReadArray(mods)) return false;
    int slot = -1;
    for (int i = 0; i < PM::kSlots; ++i) {
        if (mods[i] == kAlertModule) slot = -2;
        if (slot == -1 && mods[i] == 0) slot = i;
    }
    if (slot >= 0) {
        void* const cls = PM::ClassForByte(kAlertModule);
        ue_wrap::FVector at{};
        E::TryGetActorLocation(me, at);
        void* const module = cls ? E::SpawnActor(cls, ue_wrap::FVector{at.X, at.Y, at.Z + 50.f}) : nullptr;
        int32_t co = -1;
        uint8_t cm = 0;
        const bool haveCold = R::FindBoolProperty(R::ClassOf(desk), L"coldswapEnabled", co, cm) && co >= 0;
        const bool wasCold = haveCold && (static_cast<uint8_t*>(desk)[co] & cm);
        if (wasCold) static_cast<uint8_t*>(desk)[co] &= static_cast<uint8_t>(~cm);
        const bool plugged = module && PM::IsModuleAllowed(kAlertModule) && PM::CallPlugInModule(desk, module, slot, me);
        if (wasCold) static_cast<uint8_t*>(desk)[co] |= cm;
        if (!plugged) return false;
    } else if (slot == -1) {
        return false;   // the desk is full and holds no Server Alert module
    }
    SetBool(desk, L"active_console", true);
    return true;
}

// HOST: the first whole server broken by the server breaker's own path, break_type(its type), which calls the console's Server Alert.
bool BreakOne() {
    std::vector<coop::server_farm::Box> boxes;
    coop::server_farm::Read(boxes);
    for (const coop::server_farm::Box& box : boxes) {
        void* const b = box.box;
        if (!b || SB::ReadIsBroken(b)) continue;
        const int32_t to = R::FindPropertyOffset(R::ClassOf(b), L"type");
        ue_wrap::ParamFrame f(to >= 0 ? R::FindDispatchFunctionCached(R::ClassOf(b), L"break_type") : nullptr);
        if (f.valid() && f.Set<int32_t>(L"type", *reinterpret_cast<int32_t*>(static_cast<char*>(b) + to)) && ue_wrap::Call(b, f)) return true;
    }
    return false;
}

// HOST: the alarm's sound, its length and its looping bit, said at the ring: a sound that does not loop plays out by itself
// (the lane carries only the start).
void SayAlarmSound() {
    void* const sat = ue_wrap::sat_console::RootPanel();
    const int32_t co = sat ? R::FindPropertyOffset(R::ClassOf(sat), L"serverDown") : -1;
    void* const comp = co >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(sat) + co) : nullptr;
    const int32_t so = comp ? R::FindPropertyOffset(R::ClassOf(comp), L"Sound") : -1;
    void* const snd = so >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(comp) + so) : nullptr;
    const int32_t dO = snd ? R::FindPropertyOffset(R::ClassOf(snd), L"Duration") : -1;
    const float dur = dO >= 0 ? *reinterpret_cast<const float*>(static_cast<const char*>(snd) + dO) : -1.f;
    int32_t lo = -1;
    uint8_t lm = 0;
    const int loops = snd && R::FindBoolProperty(R::ClassOf(snd), L"bLooping", lo, lm) && lo >= 0
                          ? ((static_cast<const uint8_t*>(snd)[lo] & lm) ? 1 : 0) : -1;
    UE_LOGI("[ALERT-DRILL] the alarm's sound %ls (%ls), Duration %.2f s, looping %d", snd ? R::ToString(R::NameOf(snd)).c_str() : L"(none)",
            snd ? R::ToString(R::NameOf(R::ClassOf(snd))).c_str() : L"-", dur, loops);
}

enum class H : uint8_t { WaitPeers, Plug, Break, Judge };
H g_h = H::WaitPeers;
uint64_t g_hAt = 0;
uint32_t g_sent0 = 0;
bool g_heard[3] = {};

void HGo(H h) {
    g_h = h;
    g_hAt = Now();
}

void HostTick(N::Session& s) {
    uint32_t w = 0;
    while (!g_ended && NextWord(w)) {
        const uint8_t slot = static_cast<uint8_t>((w >> 8) & 0xFF);
        if ((w & 0xFF) == kDeaf) return Finish(RV::Outcome::Fail, "slot %u's console did not ring at the host's server alarm", slot);
        if ((w & 0xFF) == kHeard && slot < 3) g_heard[slot] = true;
    }
    if (g_ended) return;
    if (g_h != H::WaitPeers && Now() - g_hAt > kBoundMs) return Finish(RV::Outcome::Invalid, "a step never ended (step %d)", static_cast<int>(g_h));
    void* const me = coop::players::Registry::Get().Local();
    void* const desk = ue_wrap::console_desk::EnsureResolved() ? ue_wrap::console_desk::Instance() : nullptr;
    switch (g_h) {
    case H::WaitPeers:
        if (s.IsSlotWorldReady(1) && s.IsSlotWorldReady(2)) HGo(H::Plug);
        else if (Now() - g_hAt > kBoundMs) Finish(RV::Outcome::Invalid, "the two clients were never both world ready");
        return;
    case H::Plug:
        if (!me || !desk || !PM::EnsureResolved()) return;
        if (!PlugAlert(desk, me)) return Finish(RV::Outcome::Invalid, "the host could not plug the Server Alert module into its desk");
        g_sent0 = SS::LaneCounts().alertsSent;
        HGo(H::Break);
        return;
    case H::Break:
        if (!BreakOne()) return Finish(RV::Outcome::Invalid, "the host found no whole server to break");
        // The break ran the console's Server Alert inside it: its POST told the clients, or did not.
        if (SS::LaneCounts().alertsSent == g_sent0)
            return Finish(SS::LaneCounts().alertsRangHere ? RV::Outcome::Fail : RV::Outcome::Invalid,
                          SS::LaneCounts().alertsRangHere ? "the host's server alarm rang and no client was told"
                                                    : "the host broke a server and its own alarm did not ring");
        SayAlarmSound();
        UE_LOGI("[ALERT-DRILL] the host's server alarm rang and the cue went out");
        DM::Send(s, DM::Tag::kServerAlert, kRang);
        HGo(H::Judge);
        return;
    case H::Judge:
        if (g_heard[1] && g_heard[2]) Finish(RV::Outcome::Pass, "the host's server alarm rang on both clients' consoles");
        return;
    }
}

void ClientTick(N::Session& s) {
    uint32_t w = 0;
    while (NextWord(w)) {
        if (w != kRang) continue;
        // The cue rides the same ordered stream ahead of this word: this console has rung by now, or never will.
        const bool rang = SS::LaneCounts().alertsRung > 0;
        UE_LOGI("[ALERT-DRILL] the host's alarm word: this console rang %d", rang ? 1 : 0);
        DM::Send(s, DM::Tag::kServerAlert, (rang ? kHeard : kDeaf) | (static_cast<uint32_t>(coop::players::Registry::Get().LocalPeerId()) << 8));
        g_ended = true;
    }
}

bool g_started = false;

}  // namespace

void Tick(N::Session* session) {
    if (!Enabled() || !session || !session->connected() || g_ended) return;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_base = DM::Count(DM::Tag::kServerAlert);
        g_read = 0;
        g_hAt = Now();
    }
    if (session->role() == N::Role::Host) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!Enabled()) return;
    g_started = false;
}

}  // namespace coop::dev::server_alert_drill
