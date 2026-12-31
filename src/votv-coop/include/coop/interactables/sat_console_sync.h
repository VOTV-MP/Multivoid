// coop/interactables/sat_console_sync.h -- the SAT consoles' shared commands run on the host, each console its own.
//
// The game gives a machine one terminal, the ui_console every SAT console panel shows. A line typed there whose
// command rests on the shared world (coop/interactables/sat_console_table) is refused at its enterCommand while
// the terminal is not busy, its input consumed as the body's tail does, and run on the host with the terminal's
// context: its dish or ROOT, its name, and the panel last used, which names the console. The host keeps a
// terminal of the game's class for each console, never shown, and runs every line typed at that console there,
// the host's own included, so a command happens once, in the host's world, at its own console's dish and server,
// and a busy console holds only itself. Each console's printed lines and busy flag go to every peer, and a
// machine's terminal shows the console its player last walked up to or used: its lines, then its own as they come.
// The world's broken-device alerts print on every terminal, and stay in the ROOT console's lines.
#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct BlobChunkPayload;
}

namespace coop::sat_console_sync {

void Install(coop::net::Session* s);
void Tick();
void OnChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot);
// A peer's world is ready: the host sends it every console's lines and flag. A peer's slot is gone: its
// chunks, owed blobs and pace are forgotten; the consoles it used keep running what it started.
void OnPeerWorldReady(int slot);
void OnPeerGone(uint8_t slot);
// The session's end discards every terminal and forgets the lines. A host whose last client left keeps them: its
// consoles run on, each client's own part having gone with OnPeerGone.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// [dev] What the lane did, for the drill: the lines this client sent to run on the host, and on the host
// the lines it ran for clients, the consoles' lines it sent, the consoles sent to a joiner at its
// world-ready, and those of them that were busy then.
struct Counts {
    uint64_t linesSent = 0;
    uint64_t linesRun = 0;
    uint64_t linesReturned = 0;
    uint64_t rebinds = 0;
    uint64_t busyRebinds = 0;
    uint64_t hostRan = 0;      // the host's own lines that ran at a console
    uint64_t hostRefused = 0;  // the host's own lines answered a refusal, whatever its reason
    uint64_t notHeld = 0;      // lines from a player who did not hold the console they named, whoever typed them
    uint64_t conflicts = 0;    // lines (anyone's) held back because another console runs what they write
};
Counts LaneCounts();
// The panel's name of the console whose running command last held a line back; empty until one did.
std::wstring LastConflictPanel();

}  // namespace coop::sat_console_sync
