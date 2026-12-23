// coop/dev/ragdoll_body_drill.cpp -- see coop/dev/ragdoll_body_drill.h. The drill's plumbing: the arm, the verdicts, the markers, the
// auto get-up and the readiness every arm shares. The arms are ragdoll_body_drill_rounds / _join / _hostile / _cost.cpp, the viewer's judge
// ragdoll_body_drill_view.cpp.

#include "coop/dev/ragdoll_body_drill.h"

#include "ragdoll_body_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/presented_frame.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/puppet_events.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/profile.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::ragdoll_body_drill {
namespace detail {
namespace {

namespace RV = coop::rig_verdict;
namespace E = ue_wrap::engine;
namespace DM = coop::dev::drill_marker;

constexpr const char* kTag = "ragdoll-drill";
constexpr int kRounds = 16;
constexpr int kPeers = 4;

Arm g_arm = Arm::Off;
bool g_resolved = false, g_started = false, g_finished = false, g_cleaned = false, g_autoSaved = false, g_autoOrig = true;
bool g_settingSaved = false, g_settingOrig = true;  // save_main.settings.autoGetup, the source the game copies the flag from
coop::net::Session* g_session = nullptr;
uint32_t g_cursor = 0;
uint32_t g_poses[kPeers] = {};
struct HeardRow {
    bool got = false;
    int arg = 0;
};
HeardRow g_heard[static_cast<int>(Word::kCount)][kRounds];

void OnPose(uint8_t slot, const coop::net::PoseSnapshot&) {
    if (slot < kPeers) ++g_poses[slot];
}

void Pump() {
    while (DM::Count(DM::Tag::kRagdoll) > g_cursor) {
        const uint32_t t = DM::TokenAt(DM::Tag::kRagdoll, g_cursor++);
        const uint32_t word = t >> 24, round = (t >> 16) & 0xFF;
        if (word == 0 || word >= static_cast<uint32_t>(Word::kCount) || round >= kRounds) continue;
        g_heard[word][round] = HeardRow{true, static_cast<int>(t & 0xFFFF)};
    }
}

void Restore() {
    void* const local = Local();
    if (g_autoSaved && local) E::SetMainPlayerAutoRagdollGetup(local, g_autoOrig);
    if (g_settingSaved) ue_wrap::profile::SetSettingsAutoGetup(g_settingOrig);
    g_autoSaved = g_settingSaved = false;
}

void Say(RV::Outcome o, const char* fmt, va_list ap) {
    char buf[320];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    if (g_finished) return;
    g_finished = true;
    Restore();
    RV::Say(kTag, o, "%s", buf);
}

}  // namespace

Arm ArmOf() {
    if (g_resolved) return g_arm;
    g_resolved = true;
    const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::ragdoll_drill);
    static const struct { const char* name; Arm arm; } kArms[] = {
        {"body", Arm::Body}, {"plush", Arm::Plush}, {"follow", Arm::Follow}, {"join", Arm::Join}, {"join2", Arm::Join2},
        {"skin", Arm::Skin}, {"longflop", Arm::LongFlop}, {"hostile", Arm::Hostile}, {"cost", Arm::Cost}, {"push", Arm::Push}};
    for (const auto& a : kArms)
        if (v == a.name) g_arm = a.arm;
    return g_arm;
}

const char* ArmName() {
    switch (ArmOf()) {
    case Arm::Body: return "body";
    case Arm::Plush: return "plush";
    case Arm::Follow: return "follow";
    case Arm::Join: return "join";
    case Arm::Join2: return "join2";
    case Arm::Skin: return "skin";
    case Arm::LongFlop: return "longflop";
    case Arm::Hostile: return "hostile";
    case Arm::Cost: return "cost";
    case Arm::Push: return "push";
    default: return "off";
    }
}

bool IsHost() { return coop::roster::LocalIsHost(); }
int MySlot() { return coop::players::Registry::Get().LocalPeerId(); }

void* Local() {
    void* const local = coop::players::Registry::Get().Local();
    return local && ue_wrap::reflection::IsLive(local) ? local : nullptr;
}

uint64_t NowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

coop::net::Session* Session() { return g_session; }
bool Finished() { return g_finished; }
uint32_t PosesOf(int slot) { return slot >= 0 && slot < kPeers ? g_poses[slot] : 0; }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("ragdoll_drill: [%s slot=%d] %s", ArmName(), MySlot(), buf);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Fail, fmt, ap);
    va_end(ap);
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Invalid, fmt, ap);
    va_end(ap);
}

void Pass(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Say(RV::Outcome::Pass, fmt, ap);
    va_end(ap);
}

void Tell(Word w, int toSlot, int round, int arg) {
    if (!g_session) return;
    const uint32_t token = (static_cast<uint32_t>(w) << 24) | (static_cast<uint32_t>(round & 0xFF) << 16) |
                           static_cast<uint32_t>(arg & 0xFFFF);
    const bool ok = IsHost() ? DM::SendToSlot(*g_session, toSlot, DM::Tag::kRagdoll, token)
                             : DM::Send(*g_session, DM::Tag::kRagdoll, token);
    if (!ok) Fact("a marker (word %d, round %d) was refused by the session", static_cast<int>(w), round);
}

bool Heard(Word w, int round, int* arg) {
    if (round < 0 || round >= kRounds) return false;
    const HeardRow& r = g_heard[static_cast<int>(w)][round];
    if (r.got && arg) *arg = r.arg;
    return r.got;
}

bool SetAutoGetup(bool on) {
    void* const local = Local();
    if (!local) return true;
    if (!g_autoSaved) {
        if (!E::ReadMainPlayerAutoRagdollGetup(local, g_autoOrig)) {
            Fact("AutoRagdollGetup did not read on the local player; the setting is left as it is");
            return true;
        }
        g_autoSaved = true;
        g_settingSaved = ue_wrap::profile::ReadSettingsAutoGetup(g_settingOrig);
        if (!g_settingSaved) Fact("save_main.settings autoGetup did not read; only the player's own flag is written");
        // The two flags are one value the game keeps in two places, so at the arm's start they agree. They do not when an earlier
        // run's write reached the saved setting (the game's own autosave writes save_main whenever it likes, this drill's write
        // included) and the player's copy came from elsewhere: neither is then the original to give back, and the arm measures
        // a session whose get-up policy is unknown.
        if (g_settingSaved && g_settingOrig != g_autoOrig) {
            g_autoSaved = g_settingSaved = false;
            SayAutoGetup("at the arm's start, the two differ");
            Invalid("the setting was already changed: a previous drill's value persisted");
            return false;
        }
    }
    // The game copies the flag from the settings whenever it applies them (a load, a viewport change), so the source is
    // written too: a write to the player's copy alone is undone by the next apply.
    if (g_settingSaved && !ue_wrap::profile::SetSettingsAutoGetup(on)) Fact("save_main.settings autoGetup could not be written");
    if (!E::SetMainPlayerAutoRagdollGetup(local, on)) {
        Fact("AutoRagdollGetup could not be written");
        return true;
    }
    char where[64] = "";
    int32_t off = -1;
    uint8_t mask = 0;
    // The slot is the one the write resolved: the class's AutoRagdollGetup bool, a byte offset and the bit in it.
    if (ue_wrap::reflection::FindBoolProperty(ue_wrap::reflection::ClassOf(local), L"AutoRagdollGetup", off, mask))
        std::snprintf(where, sizeof(where), "offset 0x%X mask 0x%02X", off, mask);
    SayAutoGetup(on ? "written true" : "written false", where);
    return true;
}

void SayAutoGetup(const char* what, const char* where) {
    void* const local = Local();
    bool own = false, setting = false;
    const bool ownRead = local && E::ReadMainPlayerAutoRagdollGetup(local, own);
    const bool settingRead = ue_wrap::profile::ReadSettingsAutoGetup(setting);
    Fact("AutoRagdollGetup %s, read back %s (object %p, %s); save_main.settings autoGetup read back %s", what,
         ownRead ? (own ? "true" : "false") : "unread", local, where && where[0] ? where : "slot not read",
         settingRead ? (setting ? "true" : "false") : "unread");
}

bool Ready() {
    coop::net::Session* const s = g_session;
    if (!s || !Local()) return false;
    const bool world = IsHost() ? (s->IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) &&
                                   !coop::join_window_baseline::IsLateWindowOpen(1))
                                : (coop::net_pump::HasAnnouncedWorldReady() &&
                                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle);
    if (!world) return false;
    const coop::RemotePlayer& puppet = coop::puppet_drive::Puppet(IsHost() ? 1 : 0);
    return puppet.valid() && puppet.HasPose();
}

}  // namespace detail

void OnBoot() {
    // The 'cost' arm is the one that times presented frames.
    if (detail::ArmOf() == detail::Arm::Cost) coop::dev::presented_frame::Need("frame_gaps/ragdoll_drill");
}

void Tick(coop::net::Session* session) {
    using namespace detail;
    if (!session) return;
    const Arm arm = ArmOf();
    if (arm == Arm::Off) return;
    if (g_finished) {  // the verdict is said: what the arms changed on this peer is given back, once
        if (!g_cleaned) {
            g_cleaned = true;
            RoundsReset();
            JoinReset();
            CostReset();
            PushReset();
        }
        return;
    }
    g_session = session;
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_cursor = DM::Count(DM::Tag::kRagdoll);
        coop::puppet_events::AddPoseListener(&OnPose);
        Fact("armed: arm %s", ArmName());
    }
    Pump();
    switch (arm) {
    case Arm::Hostile: HostileTick(); break;
    case Arm::Cost: CostTick(); break;
    case Arm::Push: PushTick(); break;
    case Arm::Join:
    case Arm::Join2:
    case Arm::LongFlop: JoinTick(); break;
    default: RoundsTick(); break;
    }
}

void OnMilestone(const char* milestone) {
    if (detail::ArmOf() != detail::Arm::Off) detail::JoinMilestone(milestone);
}

void OnDisconnect() {
    using namespace detail;
    Restore();
    ViewReset();
    RoundsReset();
    JoinReset();
    HostileReset();
    CostReset();
    PushReset();
    g_started = g_finished = g_cleaned = false;
    g_session = nullptr;
    for (auto& row : g_heard)
        for (HeardRow& r : row) r = HeardRow{};
    for (uint32_t& p : g_poses) p = 0;
}

}  // namespace coop::dev::ragdoll_body_drill
