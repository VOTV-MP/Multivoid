// coop/player/nameplate.h -- floating nickname labels above remote players.
//
// Gameplay/network layer (principle 7). The label is a screen-space PROJECTION -- the MTA
// nametag shape: project the head world point to the screen, fade with distance, centre the
// label on it. The plate is a widget of the game's own UI (ui::nameplate_widget); VOTV never
// runs the stock HUD canvas, so the widget is placed at the projected point every frame.
//
// This module is the GAME-THREAD half: Update() projects each live remote puppet's
// head world point to viewport-pixel screen coords via the local player's
// PlayerController (engine::ProjectWorldToScreen -- a UFunction, so game thread)
// and publishes a thread-safe POD snapshot. ui::nameplate_widget::Tick reads it on the game
// thread and writes the plate's widgets, and ui::nameplate_bubble the chat bubble over it.

#pragma once

#include "coop/net/link_kind.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "coop/text/utf8_codec.h"          // kNickBufBytes -- the nick buffer's ONE owner

namespace coop::net { class Session; }

namespace coop::nameplate {

// One projected label (plain data; the render thread reads it). nick is a fixed UTF-8 buffer sized
// by the display policy (coop::text::kNickBufBytes) -- the same alphabet the roster board and the
// chat bubble carry, so a non-Latin name renders here as it does everywhere else.
struct Plate {
    float x = 0.f;           // screen px (viewport pixels, top-left origin) -- the head anchor
    float y = 0.f;
    float alpha = 0.f;       // distance fade 0..1 (0 => skip)
    float scale = 1.f;       // distance SIZE scale: 1 = base size up close, shrinks ~1/dist far away
    float distCm = 0.f;      // the peer's head from the viewer's actor, in cm (what alpha and scale are made of)
    bool  onScreen = false;  // projected in FRONT of the camera AND within fade range
    bool  occluded = false;  // world geometry between the camera and the head -> the plate
                             // renders GRAY
    bool  flash = false;     // hurt-flash red (read from RemotePlayer::IsHurtFlashing)
    int   healthPct = 100;   // 0..100 streamed-vitals health (display-only); at least 1 while alive
    bool  alive = true;      // the streamed health is above 0 (before rounding)
    int   foodPct = 100;     // 0..100 streamed hunger, as the HUD's food number reads it
    int   sleepPct = 100;    // 0..100 streamed sleep, as the HUD's stamina number reads it
    int   ping = -1;         // RTT to the SESSION in ms (0 = sub-ms LAN -> "<1ms")
    // Carried so the plate does not have to INFER "no number to show" from ping == -1. The host has
    // no link to the session, and a plate has only suffix or no suffix -- no room for the
    // Players page's "n/a". Passing the kind makes that structural instead of an agreement between
    // two files.
    coop::net::LinkKind linkKind = coop::net::LinkKind::Unknown;
    uint8_t voiceIcon = 0;   // coop::voice_chat::VoiceIcon badge right of the plate (0 = none)
    bool    away = false;    // the player's screen is away from the game, as their pose says (coop/player/away_state)
    uint32_t colorRGB = 0;   // packed custom nick color (coop::nick_color; 0 = white)
    int   slot = -1;         // peer slot index (0..kMaxPeers-1)
    float bubbleAlpha = 0.f; // overhead chat bubble fade (0 = none; rides the plate anchor)
    float bubbleAgeSec = 0.f;// seconds since the current bubble arrived (appear animation)
    char  bubble[208] = {};  // the peer's last chat message, UTF-8 (chat_bubbles)
    char  nick[coop::text::kNickBufBytes] = {};
};

struct Snapshot {
    int   count = 0;
    Plate plates[coop::players::kMaxPeers];
};

// GAME THREAD: project every live remote puppet -> a fresh snapshot, then publish.
// Cheap no-op when there are no puppets (early-out before the controller resolve) /
// no local player. Called UNCONDITIONALLY from the harness tick (~60 Hz) so the
// snapshot self-clears to empty at the menu (the HUD then auto-hides).
void Update();

// GAME THREAD, a frame without a tick: the plates of the last Update whose puppet is still valid get their point and
// what the distance makes of it again. No trace, so `occluded` stays as Update found it, and nothing else is read.
void PlaceShown();

// Copy the latest snapshot. Safe from ANY thread (the render thread reads it).
void GetSnapshot(Snapshot& out);

// ---- per-player visibility pref: any peer can hide its OWN plate, synced so every peer, late
// joiners included, agrees ----
// The VISIBILITY AXIS is owned HERE, in the nameplate domain; the wire layer (player_handshake)
// parses Join, PlayerJoined and NameplateChange and stores into this module, exactly as skins store
// into RemotePlayer::ApplySkin. The whole store is ATOMIC and any-thread: writers span the game
// thread (the wire handlers and the `nameplate` row's subscriber) and the bringup thread (the
// session-start reset through player_handshake::Reset on the TimelineThread); the render thread
// (the Settings row) only reads.

// Boot-time init from multivoid.ini nameplate= (harness, before the pump ticks).
void SetInitialLocalVisible(bool visible);

// The local pref. Any thread (atomic) -- the Settings row reads it.
bool LocalVisible();

// Follow the `nameplate` row: once, at boot.
void SubscribeRow();

// Wire store: what peer `slot`'s plate is drawn as. Update() skips hidden slots from
// the next snapshot on. Any thread (atomic slot flags).
void StoreVisibleForSlot(int slot, bool visible);
bool VisibleForSlot(int slot);

// Host: what the peer itself asked, apart from what is drawn, since the permission multivoid.plate.hide
// stands between the two (coop/player_handshake::ConformPlate). Cleared with the drawn value. Any thread.
void StoreAskedForSlot(int slot, bool visible);
bool AskedVisibleForSlot(int slot);

// Session wiring and lifecycle edges. subsystems installs; ResetSlots runs at
// session start (bringup thread) and again at the leave-world funnel; and the
// roster ledger's occupant-change edge calls OnSlotDisconnected, which resets the
// slot to VISIBLE so a reused slot never inherits the departed peer's pref.
void Install(coop::net::Session* session);
void ResetSlots();
void OnSlotDisconnected(int slot);

}  // namespace coop::nameplate
