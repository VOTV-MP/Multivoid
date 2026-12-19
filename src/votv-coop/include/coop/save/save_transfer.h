// coop/save/save_transfer.h -- the save-transfer join bootstrap: the host's save to the joining
// client. A menu-mode joining client does not generate its own fresh world (its first-run
// spawns and litter would never match the host's): it connects at the menu, requests the
// host's save, receives it as one bulk transfer of the Save type (coop/net/bulk), writes it as
// the ephemeral slot zcoop_<pid>, loads it through the game's own story load (the engine places
// every prop at rest, with the host's keys), then announces world-ready, and the host runs the
// connect replay (the key diff, the snapshot bracket, the state broadcasts) as a thin true-up for
// whatever moved since the save was written. The zcoop_ prefix is one the game's save menu
// never lists, per instance so same-machine peers cannot collide. The slot lives for the
// session (the game re-reads it after the first load); a boot sweep removes stale zcoop_*
// older than an hour, never one named for a running process (a concurrent sibling's). Clients are
// blocked from saving during coop, so the game never refreshes it; only the slot file is
// transferred, never the global progression file (a copy mid-session is not prevented). The host side (save_transfer.cpp) runs on the game
// thread; the client side (save_receive.cpp) is the Save sink (the net thread admits, the bulk worker
// stages, the game thread writes the slot) and the join loop's polls, behind one small mutex.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::save_transfer {

// The ephemeral client-side slot name, per instance: zcoop_<pid>. The prefix is outside the
// game's menu-listed families, so it never shows in the load menu; the game mode comes from
// the begin payload (the host's), threaded through the story load's forced mode, since the
// prefix match cannot map an unknown prefix.
std::wstring CoopSlotName();

// Register the Save type (its sink) with the bulk transfer and remember the session pointer for
// sends and for ending a joiner. Once at harness boot, before any session starts.
void Install(coop::net::Session* session);

// Host side, game thread.

// The slot name the host's world was loaded from (the harness boot or the hosted start set it), empty
// for a New Game that has no file yet. The transfer reads the slot's .sav under the save directory
// fresh per request.
void SetHostSlot(const std::wstring& slot);

// The host slot name; the per-player inventory keys its per-save directory on it. Empty until
// SetHostSlot. Game thread.
const std::wstring& HostSlot();

// How many times SetHostSlot has run. A process names the slot once per world it loads to host, so
// this tells state that belongs to ONE loaded world (coop/player/player_profile_store) that
// another has taken its place. Game thread.
uint32_t HostSlotSerial();

// A client asked for the save. The host's live world is captured at once, or, while the host is still
// loading its world, once it is in (TickHost). A capture that cannot run arms the canonical slot's
// stream; the file read happens in TickHost under the torn-read guard (the game writes saves
// non-atomically in place, so the file is trusted only when its size and mtime are stable across
// consecutive polls and two full reads are CRC-identical). A missing file sends a zero-byte begin: the
// fresh-world fallback.
void OnRequest(int peerSlot);

// The host pump: per waiting slot, the capture once the host's world is in (one a tick); per active
// slot, the stable-read attempt until the blob is captured, then the capture handed to the bulk sender
// and its progress read from the stream's handle (the join beacon, the timing line, the end). From the
// net pump's tick on the host.
void TickHost();

// A peer left mid-stream: drop its pump state (the disconnect edge).
void CancelForSlot(int peerSlot);

// Whether the host has taken `peerSlot`'s world for this connection's join, live or from the file on
// disk: from that instant a change the host makes reaches the joiner only through the lanes' own
// replays at its world-ready. False again when the slot leaves. Host, game thread.
bool WorldTakenFor(int peerSlot);

// Whether any joiner's Save stream is in flight: handed to the bulk sender and not yet sent whole (its Sent state, every
// chunk handed over; the joiner's load of the world after its End is not the stream), a cancel or a refusal ending it
// sooner. The object-content lane's egress budget narrows to a sixth of the delivery while it is true. Host, game thread.
bool SaveStreaming();

// How many world captures the host has begun for `peerSlot` since the process started. Never reset: a reader
// that holds the count of an earlier occupant's capture waits for a larger one to name the next capture
// itself, which WorldTakenFor cannot do while the slot's old flag still stands. Host, game thread.
uint32_t WorldCapturesFor(int peerSlot);

namespace dev {
// [dev] The content drill's share leg reads a joiner's Save as the "sent N bytes in T ms" line says it: the slot, the bytes and the
// milliseconds from the Begin to the last chunk (-1 when the span was not observed). Called on the game thread. A null fn: none.
using SentFn = void (*)(int slot, uint32_t bytes, int64_t ms);
void SetSentObserver(SentFn fn);

// [dev] The same leg reads a Save's start: the slot and the stream's total bytes, called on the host's game thread the tick the
// Begin is in the transport (the total is known at the handover). A null fn: none.
using BeginFn = void (*)(int slot, uint32_t totalBytes);
void SetBeginObserver(BeginFn fn);

// [dev] The bytes of `peerSlot`'s Save the host has handed to the transport so far, read from the stream's handle (the beacon's
// own number); -1 when no Save stream is handed over for the slot. Host, game thread.
int64_t SentBytesFor(int peerSlot);
}  // namespace dev

// Client side.

enum class ClientState : int {
    Idle = 0,         // not armed (an env or script client, or the host role)
    WaitingBegin,     // armed and the request sent or queued; nothing received yet
    Receiving,        // the Save stream's Begin was admitted; its bytes are coming or being checked
    ReadySlotWritten,  // blob complete, CRC ok, the zcoop slot written: load it
    NoSaveAvailable,  // the host has no save (an empty stream): the fresh-world fallback
    Failed,           // the first Save stream ended without the slot written: a refused Begin, a bad CRC, a failed write,
                      // an abort. The cause is in the log; a stream ended by the link or the
                      // session leaves the state alone, for the close notice
};

// Arm the transfer (a menu-mode browser join only; before the session starts). Env and script
// clients that already booted a world never arm: they keep the fresh-world and true-up
// baseline and the host never streams to them.
void ClientArm();

// The connect edge (client): send the request once if armed. Idempotent.
void ClientNoteConnected();

// Poll the state machine; the harness's join wait loop drives the join on it.
ClientState GetClientState();

// Download progress for the loading screen, in bytes, read from the bulk receiver's stream; the total is 0 until the
// begin is admitted, and a written slot reports its full size.
void GetProgress(uint32_t& doneBytes, uint32_t& totalBytes);

// The host's game mode for the transferred save (from the begin's meta; 0 is the story default). The
// harness threads it into the story load's forced mode for the zcoop slot.
uint8_t ReceivedGameMode();

// Boot-time sweep: delete stale zcoop_* files (slots and bulk stage files) older than an hour (crash
// leftovers), never a fresh one and never one named for a running process (a concurrent same-machine sibling's). Game
// thread, after the SaveGames directory has been asked of the engine (the harness posts both).
void CleanupStaleSlotsAtBoot();

// Full client-side reset and delete this instance's zcoop_<pid>.sav.
void OnDisconnect();

}  // namespace coop::save_transfer
