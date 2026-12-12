// coop/interactables/window_draw_hook.h -- the bay window's draw hook and the tables it owns; window_draw_stream.cpp drains them. Private
// to coop/interactables: nothing outside includes it. The dependency runs one way, stream -> hook: the hook includes nothing of the
// stream. Game thread throughout, the hook included (it runs inside an engine call on it).

#pragma once

#include <cstdint>
#include <vector>

namespace coop::net { class Session; }

namespace coop::window_draw_hook {

// One draw of the window as the host's pre hook read it: the draw's own place, size and rotation, and the brush's scalars.
struct Draw {
    uint8_t  origin = 0;      // the slot whose dab the host replayed, 0 for a draw of the host's own
    uint16_t clientSeq = 0;
    uint8_t  brush = 0;       // 0 the window's constant dirt splotch, 1 a sponge's brush
    float    x = 0.f, y = 0.f, w = 0.f, h = 0.f, rot = 0.f, opac = 0.f, col = 0.f;
};
struct HostDraw {
    uint32_t seq = 0;
    Draw     d;
};

// A dab of a sponge this client owns: drawn at once on the client, sent to the host as the intent.
struct Intent {
    uint16_t clientSeq = 0;
    float    x = 0.f, y = 0.f, size = 0.f, opac = 0.f, col = 0.f;
};

// A predicted dab still on the client's canvas: its echo from the host is skipped while it is, and a foreign draw applied since
// it was drawn made the order differ from the host's.
struct Prediction {
    uint16_t clientSeq = 0;
    uint32_t foreignAtDraw = 0;
};

// The two sides' tables; defined in window_draw_hook.cpp. The hook fills them, the stream's Tick empties them.
extern int                 g_applyDepth;          // our own replay's draw is not a stroke of the local player
extern uint8_t              g_replayOrigin;        // HOST: the slot whose intent the replay in progress draws
extern uint16_t             g_replayClientSeq;
extern std::vector<HostDraw>   g_hostOut;          // HOST: numbered draws the Tick sends
extern std::vector<Intent>     g_intentOut;        // CLIENT: own dabs the Tick sends
extern std::vector<Prediction> g_predicted;        // CLIENT: dabs drawn locally and not yet echoed
extern uint32_t             g_hostSeq;             // HOST: the window's draw count
extern uint16_t             g_nextClientSeq;
extern uint32_t             g_foreignApplied;      // CLIENT: draws of others applied, a running count

// Counters the 60 s line and the drill read (window_draw_stream.h Stats, through the stream).
extern uint64_t g_cancelled, g_dirtifyRefused, g_hostLost, g_unreadOpac;
extern uint64_t g_ownRefused;   // CLIENT: own dabs the tables had no room for (cancelled; the host's echo draws a sent one)

// The session the role is read from: set by the stream's Install.
void SetSession(coop::net::Session* session);
coop::net::Session* GetSession();
bool IsHost();
bool IsClient();
// A session ended: the window's numbering, the sequence of own dabs, the foreign count and the counters start over.
void ResetSession();

// Names our own replay's draw for the length of a scope: the depth returns to its value on every way out of it.
struct ApplyScope {
    ApplyScope() { ++g_applyDepth; }
    ~ApplyScope() { --g_applyDepth; }
    ApplyScope(const ApplyScope&) = delete;
    ApplyScope& operator=(const ApplyScope&) = delete;
};

// Install the K2_DrawMaterial pre hook once (idempotent), armed or not; false until it installs.
bool EnsureHook(bool armed);
void ArmHook(bool armed);
// Register the client-side refusal of the window's own `dirtify` timer, until it is registered.
void EnsureDirtifyWatch();

}  // namespace coop::window_draw_hook
