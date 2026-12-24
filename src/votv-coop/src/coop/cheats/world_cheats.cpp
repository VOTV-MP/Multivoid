// coop/cheats/world_cheats.cpp -- see coop/cheats/world_cheats.h.

#include "coop/cheats/world_cheats.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/net/session_serial.h"
#include "coop/notice/hint_feed.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "coop/session/rig_ready.h"
#include "coop/subscription/subscriber_list.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <cstring>
#include <string>

namespace coop::cheats::world_cheats {
namespace {

namespace cfg = coop::config;
namespace GT  = ue_wrap::game_thread;
namespace WI  = ue_wrap::world_identity;
namespace CR  = coop::config_registry;
namespace G   = coop::permissions::grants;

std::atomic<bool> g_on{false};
subscription::SubscriberList<bool> g_changed{"world_cheats changed"};

// Game thread.
bool g_inGameplay = false;   // the last world that said its kind was a gameplay world
bool g_wasClient  = false;   // this world was a client's
bool g_joined     = false;   // a client's join is over in this session
bool g_joinTold   = false;   // and that client was told the state, once a session
uint32_t g_bitsSerial = 0;   // the projected bits last written here, and the session they were written for
uint32_t g_bits       = 0;
bool g_rightTold      = false;   // that client was told it may use cheats, and has not been told otherwise
std::string (*g_cheatMenuKeyName)() = nullptr;

std::atomic<uint32_t> g_refusals{0};

bool RowValue() { return cfg::ResolveFlag(CR::rows::net_cheats); }

// The two red arms of the drill: each breaks one rule, and only in a process the test rig started.
bool RigRed(bool set) { return set && !cfg::ReadEnv("VOTVCOOP_CAN_EPOCH").empty(); }

bool GateOffRed() {
    static const bool red = RigRed(cfg::ResolveFlag(CR::rows::cheats_gate_off));
    return red;
}

// What a client reads: the host's value, or under the red arm his own line beneath the session's.
bool ClientValue() {
    static const bool own = RigRed(cfg::ResolveFlag(CR::rows::cheats_own_row));
    if (!own) return RowValue();
    const auto& row = *CR::rows::net_cheats.row;
    return cfg::ResolvedText(row, cfg::BelowSessionText(row)) == "1";
}

bool Wanted(cfg::SessionSide side) {
    if (!g_inGameplay) return false;
    if (side == cfg::SessionSide::Client) return cfg::SessionLayerHolds(CR::rows::net_cheats.row) && ClientValue();
    if (side == cfg::SessionSide::None && g_wasClient) return false;   // the world is still the ended session's
    return RowValue();
}

// A guest is told once, when its join is over and the host's value is in, whichever comes last; the value is the one
// held then. A change that arrives earlier moves the value with no line.
void TellGuest(cfg::SessionSide side) {
    if (side != cfg::SessionSide::Client) {
        g_joined = g_joinTold = g_rightTold = false;
        return;
    }
    if (g_joinTold || !g_joined || !cfg::SessionLayerHolds(CR::rows::net_cheats.row)) return;
    g_joinTold = true;
    const bool on = RowValue();
    UE_LOGI("world_cheats: a guest's join is over, cheats %s", on ? "on" : "off");
    if (on)
        coop::hint_feed::Say(
            std::string(l10n::T("Cheats are on in this game: for the host, and for the players the host allows.")),
            coop::hint_feed::Kind::RuleChange);
}

// A guest is told of its own right to use cheats: given, and taken while the switch stays on, after its join is over and
// after the line on the switch. The switch going off has the setting's own line, so the right then goes without a word.
void TellRight() {
    if (!g_joinTold) return;
    const bool on = RowValue();
    const bool held = on && G::ReadBit(G::Pack(g_bitsSerial, g_bits), coop::net::session_serial::Current(), false,
                                       G::Projected::Cheats);
    if (held == g_rightTold) return;
    g_rightTold = held;
    UE_LOGI("world_cheats: a guest's own cheats right is %s", held ? "held" : "gone");
    if (!on) return;
    char line[192];
    if (!held)
        coop::hint_feed::Say(std::string(l10n::T("You may no longer use cheats in this game.")),
                             coop::hint_feed::Kind::Notice);
    else if (const std::string key = g_cheatMenuKeyName(); key.empty())
        coop::hint_feed::Say(std::string(l10n::T("You may use cheats in this game.")), coop::hint_feed::Kind::Notice);
    else if (l10n::Fmt(line, sizeof(line), l10n::T("You may use cheats in this game. Press %s."), key.c_str()) >= 0)
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Notice);
}

void OnBits(uint32_t serial, uint32_t bits) {
    g_bitsSerial = serial;
    g_bits = bits;
    TellRight();
}

void Recompute() {
    const cfg::SessionSide side = cfg::SessionLayerSide();
    if (side == cfg::SessionSide::Client) g_wasClient = true;
    const bool on = Wanted(side);
    const bool was = g_on.exchange(on, std::memory_order_acq_rel);
    if (was != on) UE_LOGI("world_cheats: cheats are %s", on ? "on" : "off");
    if (was != on) g_changed.Call(on);
    TellGuest(side);
    TellRight();
}

// The world listeners run inside world_identity's refresh and must not do work there: they note the world and leave the
// answer to a task.
void NoteWorld(bool gameplay) {
    g_inGameplay = gameplay;
    g_wasClient = false;
    GT::Post([] { Recompute(); });
}

void OnGameplayWorld() noexcept { NoteWorld(true); }
void OnOtherWorld() noexcept { NoteWorld(false); }

void OnServerRows() { Recompute(); }

void OnMilestone(const char* milestone) {
    if (!milestone || std::strcmp(milestone, "joined") != 0) return;
    g_joined = true;
    Recompute();
}

}  // namespace

void Install(std::string (*cheatMenuKeyName)()) {
    g_cheatMenuKeyName = cheatMenuKeyName;
    coop::session::local_grants::AddBitsObserver(&OnBits);
    cfg::SubscribeServerRows(&OnServerRows);
    coop::rig_ready::milestones.Add(&OnMilestone);
    GT::Post([] {
        WI::AddGameplayListener(&OnGameplayWorld);
        WI::AddOtherListener(&OnOtherWorld);
        Recompute();
    });
}

bool On() { return g_on.load(std::memory_order_acquire) || GateOffRed(); }

bool Developer() { return On() && coop::dev_gate::DevKeysOn(); }

void AddChangeListener(ChangeFn fn) { g_changed.Add(fn); }

void Refuse(const char* what) {
    g_refusals.fetch_add(1, std::memory_order_relaxed);
    UE_LOGI("world_cheats: refused %s, cheats are off", what);
}

uint32_t Refusals() { return g_refusals.load(std::memory_order_relaxed); }

bool SayChangeLine() { return cfg::SessionLayerSide() != cfg::SessionSide::Client || g_joinTold; }

}  // namespace coop::cheats::world_cheats
