// coop/voice/walkie.cpp -- see coop/voice/walkie.h.

#include "coop/voice/walkie.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/signal_module.h"
#include "coop/items/walkie_item.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/voice/voice_keys.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/radio_tower.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/border_fence.h"

#include <windows.h>

namespace coop::voice::walkie {
namespace {

namespace WI = coop::walkie_item;
namespace RT = ue_wrap::radio_tower;
using coop::hint_feed::Kind;

constexpr ULONGLONG kPollMs = 250, kModulesMs = 1000;

bool g_rule = false;
bool g_read = false;          // this session has read the world once: the first read is state, no news
bool g_tower = true;
WI::Carried g_carried = WI::Carried::None;
bool g_keyWas = false;
bool g_heard = false;          // this player was on the air since the last read
ULONGLONG g_next = 0, g_nextModules = 0;
RadioField g_field;
void* g_fieldTower = nullptr;  // whose place g_field holds: another world has another
bool g_outOfReach = false;     // this player was told so
bool g_toldTower = true, g_toldWorks = true;   // the answers as Tick last gave them

bool ReadTower() {
    void* const tower = RT::Instance();
    RT::State st{};
    if (!tower || !RT::Read(tower, st)) return true;
    bool stolen = false;
    return !st.isBroken && !(RT::ReadStolen(tower, stolen) && stolen);
}

constexpr float kReachBack = 0.95f;   // the loss at which a player told so counts as back

void ReadField() {
    void* const tower = RT::Instance();
    if (tower == g_fieldTower && (g_field.known || (!tower && g_field.floorZ == coop::level_visit::kVisitFloorZ))) return;
    g_field = RadioField{};
    g_field.floorZ = coop::level_visit::kVisitFloorZ;   // another map is out of reach, tower or no tower
    g_nextModules = 0;
    g_fieldTower = tower;
    ue_wrap::FVector at{};
    ue_wrap::border_fence::Rect fence;
    if (!tower || !ue_wrap::engine::TryGetActorLocation(tower, at) || !ue_wrap::border_fence::Read(fence)) return;
    g_field = {true, at.X, at.Y, fence.minX, fence.maxX, fence.minY, fence.maxY, coop::level_visit::kVisitFloorZ};
    UE_LOGI("voice_walkie: the radio tower stands at (%.0f, %.0f) in a fence of (%.0f, %.0f) to (%.0f, %.0f)", at.X, at.Y, fence.minX,
            fence.minY, fence.maxX, fence.maxY);
}

// The coordinate towers whose signal module works. Read about once a second; the first read of a world is state, no news.
void ReadModules(ULONGLONG now) {
    if (!g_field.known || now < g_nextModules) return;
    const bool first = g_nextModules == 0;
    g_nextModules = now + kModulesMs;
    coop::signal_module::Place at[coop::signal_module::kTowers];
    static_assert(coop::signal_module::kTowers == RadioField::kMaxModules);
    const int n = coop::signal_module::Working(at), was = g_field.modules;
    for (int i = 0; i < n; ++i) g_field.module[i] = {at[i].x, at[i].y};
    g_field.modules = n;
    if (n == was) return;
    UE_LOGI("voice_walkie: %d signal module(s) work, %d before", n, was);
    if (first || !Needed() || g_carried == WI::Carried::None) return;
    char line[256];
    l10n::Fmt(line, sizeof(line),
              n > was ? l10n::T("A signal module on a tower works: walkie-talkies carry further (%1$d of %2$d).")
                      : l10n::T("A signal module has stopped working (%1$d of %2$d work)."),
              n, coop::signal_module::kTowers);
    coop::hint_feed::Say(line, Kind::Notice);
}

// Whoever talks into a dead walkie-talkie hears nothing wrong, so the edge is said.
void TellReach() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!OnAir() || !me || !ue_wrap::engine::TryGetActorLocation(me, at)) return;
    const float loss = RadioLossAt(Field(), at.X, at.Y, at.Z);
    if (!g_outOfReach && loss >= 1.f) {
        g_outOfReach = true;
        coop::hint_feed::Say(l10n::T("No signal here: your walkie-talkie only hisses."), Kind::Notice);
    } else if (loss < kReachBack) {
        g_outOfReach = false;
    }
}

void SayWhyNot() {
    if (g_carried == WI::Carried::None)
        coop::hint_feed::Say(l10n::T("You need a walkie-talkie to talk on the radio. The shop sells one."), Kind::Refusal);
    else if (g_carried == WI::Carried::Flat)
        coop::hint_feed::Say(l10n::T("Your walkie-talkie has no charge. LMB with it in the hand changes the battery."), Kind::Refusal);
    else if (g_carried == WI::Carried::Off)
        coop::hint_feed::Say(l10n::T("Your walkie-talkie is switched off."), Kind::Refusal);
    else
        coop::hint_feed::Say(l10n::T("The radio tower is down: walkie-talkies don't work."), Kind::Refusal);
}

}  // namespace

void SetRule(bool needed) {
    g_rule = needed;
    g_next = 0;
}

// The item never reached the tables: a rule nobody could meet binds nobody.
bool Needed() { return g_rule && WI::Installed(); }
bool TowerWorks() { return !Needed() || g_tower; }
bool Works() { return !Needed() || (g_tower && g_carried == WI::Carried::On); }

bool SwitchedOn() { return g_carried == WI::Carried::On; }
bool OnAir() { return Needed() && Works(); }

RadioField Field() {
    static const bool sNoField = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_pair_drill) == "red_range";
    static const bool sNoFloor = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_away_drill) == "pair_red";
    if (sNoFloor) g_field.floorZ = RadioField{}.floorZ;   // [dev] the red
    return Needed() && !sNoField ? g_field : RadioField{};
}

bool Tick(bool speaking) {
    const ULONGLONG now = ::GetTickCount64();
    const bool key = coop::voice_keys::Held(coop::voice_keys::Key::Radio);
    const bool pressed = key && !g_keyWas;
    g_keyWas = key;
    g_heard = g_heard || (speaking && OnAir());
    if (now >= g_next || pressed) {
        g_next = now + kPollMs;
        const bool towerWas = g_tower;
        g_tower = ReadTower();
        WI::Tick(Needed(), g_heard);
        g_heard = false;
        g_carried = WI::LocalCarries();
        ReadField();
        ReadModules(now);
        TellReach();
        if (g_read && g_tower != towerWas) {
            UE_LOGI("voice_walkie: the radio tower %s", g_tower ? "works again" : "is down; no radio carries");
            if (Needed() && g_carried == WI::Carried::On)
                coop::hint_feed::Say(g_tower ? l10n::T("The radio tower works again: so do walkie-talkies.")
                                             : l10n::T("The radio tower is down: walkie-talkies don't work."),
                                     Kind::Notice);
        }
        g_read = true;
    }
    if (pressed && !Works()) SayWhyNot();
    if (TowerWorks() == g_toldTower && Works() == g_toldWorks) return false;
    g_toldTower = TowerWorks();
    g_toldWorks = Works();
    return true;
}

void OnDisconnect() {
    g_read = false;
    g_tower = true;
    g_carried = WI::Carried::None;
    g_keyWas = false;
    g_heard = false;
    WI::OnDisconnect();
    g_next = 0;
    g_field = RadioField{};
    g_nextModules = 0;
    g_fieldTower = nullptr;
    g_outOfReach = false;
}

}  // namespace coop::voice::walkie
