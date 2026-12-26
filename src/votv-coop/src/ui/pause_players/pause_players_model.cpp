// ui/pause_players/pause_players_model.cpp -- see ui/pause_players/pause_players_model.h.

#include "ui/pause_players/pause_players_model.h"

#include "coop/moderation/moderation.h"
#include "coop/net/skin_record.h"
#include "coop/permissions/permission_host.h"
#include "coop/player/local_body.h"
#include "coop/player/nick_color.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_shown.h"
#include "coop/voice/voice_chat.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace ui::pause_players::model {
namespace {

namespace RL = coop::roster_ledger;

std::vector<Entry> g_rows;           // ranked: the host first, then by slot
bool               g_viewerIsHost = false;
unsigned short     g_pick = 0;
float              g_remembered[coop::players::kMaxPeers] = {};
bool               g_installed = false;

bool Before(const Entry& a, const Entry& b) {
    if (a.isHost != b.isHost) return a.isHost;
    return a.slot < b.slot;
}

bool Same(const Entry& a, const Entry& b) {
    return a.slot == b.slot && a.playerNo == b.playerNo && a.nick == b.nick && a.worn == b.worn && a.shown == b.shown &&
           a.wornTitle == b.wornTitle && a.notHere == b.notHere && a.color == b.color &&
           a.ping == b.ping && a.link == b.link && a.isHost == b.isHost && a.isLocal == b.isLocal &&
           a.worldReady == b.worldReady && a.talking == b.talking && a.whispering == b.whispering &&
           a.micMuted == b.micMuted && a.micMissing == b.micMissing && a.voiceDisabled == b.voiceDisabled &&
           a.muted == b.muted && a.moderator == b.moderator && a.build == b.build;
}

int IndexOfSlot(int slot) {
    for (size_t i = 0; i < g_rows.size(); ++i)
        if (g_rows[i].slot == slot) return static_cast<int>(i);
    return -1;
}

// The voice facts of a real row: a peer's from the wire state and the playback, the local player's from the capture, which
// no wire message carries to itself. A synthetic row's voice is inert.
void ReadVoice(Entry& e) {
    if (e.synthetic) return;
    if (e.isLocal) {
        e.micMuted = coop::voice_chat::Muted();
        e.voiceDisabled = !coop::voice_chat::Enabled();
        e.micMissing = !e.voiceDisabled && !coop::voice_chat::MicrophoneOpen();
        e.talking = false;
        e.whispering = false;
        return;
    }
    const coop::voice_chat::PeerVoiceState v = coop::voice_chat::PeerVoiceStateFor(e.slot);
    e.talking = v.talking;
    e.whispering = v.whispering;
    e.micMuted = v.micMuted;
    e.voiceDisabled = v.voiceDisabled;
}

// Whether the player in `slot` numbered `playerNo` is a moderator, as the host's own store says; false until the
// player's id is proved.
bool Moderator(int slot, unsigned short playerNo) {
    const std::string id = coop::moderation::ProvedIdOf(slot, playerNo);
    return !id.empty() && coop::permissions::host::ModeratesOf(id);
}

// The skin facts of a row: one's own from the body's owner (coop/player/local_body), since a guest's own ledger row
// holds no record; another player's as coop/player/skin_shown decided them.
void TakeShown(Entry& e) {
    if (e.isLocal) {
        const coop::net::SkinRecord& record = coop::local_body::LocalSkinRecord();
        const std::string& pick = coop::local_body::LocalSkinName();  // a skin file's record does not name it
        e.worn = coop::skins::IsFileSkin(pick)
                     ? pick
                     : coop::net::WornName(record, &coop::skins::BackupName, &coop::skins::HostSkinName);
        e.shown = coop::local_body::BodySkin();
        e.notHere = record.tag == 1 && e.shown != record.value;
        return;
    }
    const coop::skin_shown::State& s = coop::skin_shown::Of(e.slot);
    e.worn = s.worn;
    e.wornTitle = s.title;
    e.shown = s.shown;
    e.notHere = s.notHere;
}

Entry FromRow(const coop::roster::Row& r) {
    Entry e;
    e.slot = r.slot;
    e.playerNo = r.playerNo;
    e.nick = r.nick;
    e.color = r.isLocal ? coop::nick_color::LocalPacked() : coop::nick_color::PackedForSlot(r.slot);
    e.ping = r.ping;
    e.link = r.linkKind;
    e.isHost = r.isHost;
    e.isLocal = r.isLocal;
    TakeShown(e);
    e.worldReady = r.worldReady;
    e.muted = r.muted;
    e.build = r.buildMark;
    e.moderator = g_viewerIsHost && !r.isHost && Moderator(r.slot, r.playerNo);
    ReadVoice(e);
    return e;
}

void Resort() { std::stable_sort(g_rows.begin(), g_rows.end(), Before); }

void ResetRemembered(int slot, const RL::Row&, const RL::Row&) {
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_remembered[slot] = 1.0f;
}

}  // namespace

void Install() {
    if (g_installed) return;
    g_installed = true;
    for (float& v : g_remembered) v = 1.0f;
    RL::SubscribeSlotReplaced(&ResetRemembered);
}

void Seed() {
    coop::roster::Snapshot snap;
    coop::roster::GetSnapshot(snap);
    g_viewerIsHost = snap.inSession && snap.localIsHost;
    g_rows.erase(std::remove_if(g_rows.begin(), g_rows.end(), [](const Entry& e) { return !e.synthetic; }), g_rows.end());
    for (int i = 0; i < snap.count; ++i) g_rows.push_back(FromRow(snap.rows[i]));
    Resort();
}

bool ViewerIsHost() { return g_viewerIsHost; }

int Count() { return static_cast<int>(g_rows.size()); }

const Entry* At(int rank) { return rank >= 0 && rank < Count() ? &g_rows[static_cast<size_t>(rank)] : nullptr; }

int RankOfSlot(int slot) { return IndexOfSlot(slot); }

const Entry* ByPlayerNo(unsigned short playerNo, int* rank) {
    if (playerNo == 0) return nullptr;
    for (size_t i = 0; i < g_rows.size(); ++i) {
        if (g_rows[i].playerNo != playerNo) continue;
        if (rank) *rank = static_cast<int>(i);
        return &g_rows[i];
    }
    return nullptr;
}

Change Apply(const Entry& entry) {
    const int i = IndexOfSlot(entry.slot);
    if (i < 0) {
        g_rows.push_back(entry);
        Resort();
        return {Kind::Rank, RankOfSlot(entry.slot)};
    }
    Entry& held = g_rows[static_cast<size_t>(i)];
    if (Same(held, entry)) return {};
    // A new occupant of the slot, or a change of who is the host, moves the ranking and the identity under the pick.
    if (held.playerNo != entry.playerNo || held.isHost != entry.isHost) {
        held = entry;
        Resort();
        return {Kind::Rank, RankOfSlot(entry.slot)};
    }
    held = entry;
    return {Kind::Row, i};
}

Change Remove(int slot) {
    const int i = IndexOfSlot(slot);
    if (i < 0) return {};
    g_rows.erase(g_rows.begin() + i);
    return {Kind::Rank, -1};
}

Change ApplySlot(int slot) {
    coop::roster::Snapshot snap;
    coop::roster::GetSnapshot(snap);
    for (int i = 0; i < snap.count; ++i)
        if (snap.rows[i].slot == slot) return Apply(FromRow(snap.rows[i]));
    return Remove(slot);
}

Change ApplyMic(int slot) {
    const int i = IndexOfSlot(slot);
    if (i < 0) return {};
    Entry e = g_rows[static_cast<size_t>(i)];
    ReadVoice(e);
    return Apply(e);
}

Change ApplySkin(int slot) {
    const int i = IndexOfSlot(slot);
    if (i < 0) return {};
    Entry e = g_rows[static_cast<size_t>(i)];
    TakeShown(e);
    return Apply(e);
}

Change ApplyModerators() {
    bool moved = false;
    for (Entry& e : g_rows) {
        if (e.synthetic || e.isHost || !g_viewerIsHost) continue;
        const bool moderator = Moderator(e.slot, e.playerNo);
        moved = moved || moderator != e.moderator;
        e.moderator = moderator;
    }
    return moved ? Change{Kind::Rank, -1} : Change{};
}

unsigned short PickedNo() { return g_pick; }

void SetPick(unsigned short playerNo) { g_pick = playerNo; }

bool DropPickIfGone() {
    if (g_pick == 0 || ByPlayerNo(g_pick)) return false;
    g_pick = 0;
    return true;
}

int PickedRank() {
    int rank = -1;
    return g_pick != 0 && ByPlayerNo(g_pick, &rank) ? rank : -1;
}

float RememberedVolume(int slot) {
    return slot >= 0 && slot < coop::players::kMaxPeers && g_remembered[slot] > 0.f ? g_remembered[slot] : 1.0f;
}

void RememberVolume(int slot, float volume) {
    if (slot >= 0 && slot < coop::players::kMaxPeers && volume > 0.f) g_remembered[slot] = volume;
}

Change SetSyntheticRows(int count) {
    // Each row goes in and out through the entries the row observer uses (Apply and Remove), so the dev harness proves them;
    // what the page must redraw is one Rank change when any row came or went.
    bool moved = false;
    std::vector<int> going;
    for (const Entry& e : g_rows)
        if (e.synthetic && e.slot >= kSyntheticSlotBase + count) going.push_back(e.slot);
    for (int slot : going) moved = Remove(slot).kind != Kind::None || moved;
    static const coop::net::LinkKind kinds[] = {coop::net::LinkKind::Relayed, coop::net::LinkKind::Direct,
                                                coop::net::LinkKind::Lan};
    for (int i = 0; i < count; ++i) {
        Entry e;
        e.synthetic = true;
        e.slot = kSyntheticSlotBase + i;
        e.playerNo = static_cast<unsigned short>(kSyntheticPlayerNoBase + i);
        char nick[24];
        std::snprintf(nick, sizeof(nick), "Synthetic %d", i + 1);
        e.nick = nick;
        e.ping = 20 + (i * 7) % 180;
        e.link = kinds[i % 3];
        e.worldReady = true;
        moved = Apply(e).kind != Kind::None || moved;
    }
    return moved ? Change{Kind::Rank, -1} : Change{};
}

void Clear() {
    g_rows.erase(std::remove_if(g_rows.begin(), g_rows.end(), [](const Entry& e) { return !e.synthetic; }), g_rows.end());
    g_viewerIsHost = false;
    g_pick = 0;
}

}  // namespace ui::pause_players::model
