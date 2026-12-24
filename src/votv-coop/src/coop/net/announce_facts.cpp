// coop/net/announce_facts.cpp -- see coop/net/announce_facts.h.

#include "coop/net/announce_facts.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/host_offer.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/game_mode.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace coop::net::announce_facts {
namespace {

namespace RL = coop::roster_ledger;
namespace CR = coop::config_registry;

constexpr size_t kDescBytes = 240;   // the master's own cap on a description
constexpr int kDayMax = 100000;      // and on a day

struct Entry {
    int slot = 0;
    std::string nick;       // UTF-8; empty until the name arrives
    int64_t joinedMs = 0;   // steady_clock ms
    bool show = true;       // the player lets the list show their name
};

std::mutex g_mu;
std::vector<Entry> g_players;        // ascending by slot; guarded by g_mu
int g_day = 0;                       // guarded by g_mu
int g_mode = -1;                     // guarded by g_mu
bool g_namesOn = false;              // the net.list_names row as the game thread last read it: fails closed until Install
bool g_ownShow = true;               // the host's own net.show_my_name, the same
bool g_custom = false;               // the host's offer list holds something; guarded by g_mu
bool g_cheats = false;               // the host's net.cheats row; guarded by g_mu
bool g_started = false;              // the host's session listens (SetLobbyStarted); guarded by g_mu
std::string g_desc;                  // net.description, cut
// The lobby-facts drill's red arms (the lobby_facts_red row), read once at Install on the game thread: the facts claim names are
// on whatever the switch says (names_leak), the host ignores a joiner's hide-my-name bit (self_hide_off), and a change of the
// cheats switch asks for no beat (cheats_unasked).
bool g_leakRed = false;
bool g_selfHideRed = false;
bool g_cheatsUnaskedRed = false;
std::atomic<bool> g_hosting{false};
std::atomic<bool> g_readPosted{false};
std::atomic<void (*)()> g_requestBeat{nullptr};

int64_t SteadyNowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

Entry* Find(int slot) {
    for (Entry& e : g_players)
        if (e.slot == slot) return &e;
    return nullptr;
}

void AskForBeat() {
    if (void (*const fn)() = g_requestBeat.load(std::memory_order_acquire)) fn();
}

// ---- the roster ledger's events, game thread, only while this peer hosts ----

void OnSlotReplaced(int slot, const RL::Row& outgoing, const RL::Row& incoming) {
    if (!g_hosting.load()) return;
    (void)outgoing;
    std::lock_guard<std::mutex> lk(g_mu);
    g_players.erase(std::remove_if(g_players.begin(), g_players.end(), [slot](const Entry& e) { return e.slot == slot; }),
                    g_players.end());
    if (!incoming.occupied()) return;
    Entry e;
    e.slot = slot;
    e.nick = coop::text::ToUtf8(incoming.nick);
    e.joinedMs = SteadyNowMs();
    e.show = slot == 0 ? g_ownShow : incoming.showName;
    const auto at = std::find_if(g_players.begin(), g_players.end(), [slot](const Entry& o) { return o.slot > slot; });
    g_players.insert(at, std::move(e));
}

void OnNick(int slot, const std::wstring& nick) {
    if (!g_hosting.load()) return;
    std::lock_guard<std::mutex> lk(g_mu);
    if (Entry* e = Find(slot)) e->nick = coop::text::ToUtf8(nick);
}

void OnShowName(int slot, bool show) {
    if (!g_hosting.load()) return;
    std::lock_guard<std::mutex> lk(g_mu);
    if (Entry* e = Find(slot)) e->show = show;
}

// ---- the rows, game thread (the config notifier), always mirrored; they speak to the master only while hosting ----

void OnNamesRow() {
    UE_ASSERT_GAME_THREAD("announce_facts names row");
    const bool on = coop::config::ResolveFlag(CR::rows::net_list_names);
    bool changed;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        changed = g_namesOn != on;
        g_namesOn = on;
    }
    if (!changed) return;
    UE_LOGI("announce_facts: player names in the server list %s", on ? "on" : "off");
    if (g_hosting.load()) AskForBeat();
}

void OnDescRow() {
    UE_ASSERT_GAME_THREAD("announce_facts description row");
    std::string desc = coop::text::CapUtf8Bytes(coop::config::ResolveString(CR::rows::net_description), kDescBytes);
    std::lock_guard<std::mutex> lk(g_mu);
    g_desc = std::move(desc);   // sent on every beat; the master takes a change within a minute
}

void OnOwnNameRow() {
    UE_ASSERT_GAME_THREAD("announce_facts own name row");
    const bool show = coop::config::ResolveFlag(CR::rows::net_show_my_name);
    bool changed;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        changed = g_ownShow != show;
        g_ownShow = show;
        if (Entry* e = Find(0)) e->show = show;
    }
    if (changed && g_hosting.load()) AskForBeat();
}

// The row and not world_cheats::On(), which is false while the host's world loads: the list says what the host switched.
void OnCheatsRow() {
    UE_ASSERT_GAME_THREAD("announce_facts cheats row");
    const bool on = coop::config::ResolveFlag(CR::rows::net_cheats);
    bool changed;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        changed = g_cheats != on;
        g_cheats = on;
    }
    if (!changed) return;
    UE_LOGI("announce_facts: cheats in the server list %s", on ? "on" : "off");
    if (g_hosting.load() && !g_cheatsUnaskedRed) AskForBeat();
}

// The reads only the game thread may make: the save's day, and the mode while it has not read. Posted by RequestRead.
void ReadOnGameThread() {
    g_readPosted.store(false);
    if (!g_hosting.load()) return;
    int32_t hour = 0, minute = 0, day = 0;
    const bool haveDay = ue_wrap::daynightcycle::ReadSavedTime(hour, minute, day);
    int mode = -1;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_mode >= 0) mode = g_mode;
    }
    if (mode < 0) mode = ue_wrap::game_mode::ReadLocal();
    const bool custom = coop::content_policy::host_offer::AnyHostOffer();
    std::lock_guard<std::mutex> lk(g_mu);
    // The day the game's own screens show is the save's Z + 1: Z is 0 on the first in-game day (the slot's default is
    // X:0 Y:0 Z:0, saveSlot.cpp:25), and the lobby sends 0 as "not read". So the facts carry 1 or more.
    if (haveDay) g_day = std::clamp<int>(day + 1, 1, kDayMax);
    if (mode >= 0) g_mode = mode;
    g_custom = custom;
}

// The host's one offer list changed (a kind's row announced or retired), game thread: the next beat carries the answer.
void OnOfferChanged() {
    if (!g_hosting.load()) return;
    const bool custom = coop::content_policy::host_offer::AnyHostOffer();
    std::lock_guard<std::mutex> lk(g_mu);
    g_custom = custom;
}

}  // namespace

void Install() {
    const std::string red = coop::config::ResolveEnum(CR::rows::lobby_facts_red);
    g_leakRed = red == "names_leak";
    g_selfHideRed = red == "self_hide_off";
    g_cheatsUnaskedRed = red == "cheats_unasked";
    RL::SubscribeSlotReplaced(&OnSlotReplaced);
    RL::SubscribeNick(&OnNick);
    RL::SubscribeShowName(&OnShowName);
    coop::config::Subscribe(CR::rows::net_list_names, &OnNamesRow);
    coop::config::Subscribe(CR::rows::net_description, &OnDescRow);
    coop::config::Subscribe(CR::rows::net_show_my_name, &OnOwnNameRow);
    coop::config::Subscribe(CR::rows::net_cheats, &OnCheatsRow);
    coop::content_policy::host_offer::SubscribeHostOffer(&OnOfferChanged);
    OnNamesRow();
    OnDescRow();
    OnOwnNameRow();
    OnCheatsRow();
}

void BeginHosting() {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_players.clear();
        g_day = 0;
        g_mode = -1;
        g_custom = false;
        g_started = false;
    }
    g_hosting.store(true);
    UE_LOGI("announce_facts: hosting begins -- the snapshot is empty and reads");
    RequestRead();
}

void EndHosting() {
    g_hosting.store(false);
    std::lock_guard<std::mutex> lk(g_mu);
    g_players.clear();
    g_day = 0;
    g_mode = -1;
    g_custom = false;
    g_started = false;
}

void SetLobbyStarted(bool started) {
    if (!g_hosting.load()) return;
    bool changed;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        changed = g_started != started;
        g_started = started;
    }
    // The master takes the row's first check from this fact: the beat carrying it is asked for now, not left to the 30 s mark.
    if (changed && started) AskForBeat();
}

lobby::LobbyFacts Copy() {
    lobby::LobbyFacts f;
    std::lock_guard<std::mutex> lk(g_mu);
    f.day = g_day;
    f.mode = g_mode;
    f.namesOn = g_namesOn || g_leakRed;   // the red arm says names are on whatever the switch says
    f.custom = g_custom;
    f.cheats = g_cheats;
    f.started = g_started;
    f.desc = g_desc;
    for (const Entry& e : g_players) {
        // A player who keeps their name out of the list is left out; the master's count (players_cur) is the
        // session's own and stays true.
        if (!e.show) continue;
        lobby::LobbyPlayer p;
        p.nick = e.nick;
        p.joinedMs = e.joinedMs;
        p.host = e.slot == 0;
        f.players.push_back(std::move(p));
    }
    return f;
}

bool SelfHideRed() { return g_selfHideRed; }

void RequestRead() {
    if (!g_hosting.load() || g_readPosted.exchange(true)) return;
    ue_wrap::game_thread::Post([] { ReadOnGameThread(); });
}

void SetBeatRequester(void (*fn)()) { g_requestBeat.store(fn, std::memory_order_release); }

}  // namespace coop::net::announce_facts
