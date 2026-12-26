// coop/voice/walkie.cpp -- see coop/voice/walkie.h.

#include "coop/voice/walkie.h"

#include "l10n/l10n.h"

#include "coop/items/walkie_item.h"
#include "coop/notice/hint_feed.h"
#include "coop/voice/voice_keys.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/radio_tower.h"

#include <windows.h>

namespace coop::voice::walkie {
namespace {

namespace WI = coop::walkie_item;
namespace RT = ue_wrap::radio_tower;
using coop::hint_feed::Kind;

constexpr ULONGLONG kPollMs = 250;

bool g_rule = false;
bool g_read = false;          // this session has read the world once: the first read is state, no news
bool g_tower = true;
WI::Carried g_carried = WI::Carried::None;
bool g_keyWas = false;
ULONGLONG g_next = 0;
bool g_toldTower = true, g_toldWorks = true;   // the answers as Tick last gave them

bool ReadTower() {
    void* const tower = RT::Instance();
    RT::State st{};
    if (!tower || !RT::Read(tower, st)) return true;
    bool stolen = false;
    return !st.isBroken && !(RT::ReadStolen(tower, stolen) && stolen);
}

void SayWhyNot() {
    if (g_carried == WI::Carried::None)
        coop::hint_feed::Say(l10n::T("You need a walkie-talkie to talk on the radio. The shop sells one."), Kind::Refusal);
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

bool OnAir() { return Needed() && Works(); }

bool Tick() {
    const ULONGLONG now = ::GetTickCount64();
    const bool key = coop::voice_keys::Held(coop::voice_keys::Key::Radio);
    const bool pressed = key && !g_keyWas;
    g_keyWas = key;
    if (now >= g_next || pressed) {
        g_next = now + kPollMs;
        const bool towerWas = g_tower;
        g_tower = ReadTower();
        g_carried = WI::LocalCarries();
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
    g_next = 0;
}

}  // namespace coop::voice::walkie
