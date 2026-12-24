// coop/dev/cheat_drill_shared.h -- what the cheat drill's files share: coop/dev/cheat_drill (the tabs and arms A..F,
// the ticks), coop/dev/cheat_drill_arms (the hostile arms G..L), coop/dev/cheat_drill_keybind (arm M) and
// coop/dev/cheat_drill_creature (the `creature` arm). The drill's state, the verdict calls, and the one way a client sends
// a request and waits for its answer. Private to the four; nothing else includes it.

#pragma once

#include "coop/cheats/cheat_request.h"
#include "coop/net/protocol.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::cheat_drill::detail {

constexpr const char* kTag = "[CHEAT-DRILL]";
constexpr uint64_t kSyncBoundMs = 180000;   // a peer waiting on the other's line
constexpr uint64_t kEffectBoundMs = 30000;  // a cheat's effect reaching a count

struct State {
    int step = 0;
    uint64_t stepAt = 0;
    bool done = false;
    // the tab opener
    size_t tabIdx = 0;
    bool tabAsked = false;
    bool tabPressed = false;
    uint64_t askedAt = 0;
    bool windowOpen = false;
    // baselines of the arm in flight
    int crowbars = 0;
    int32_t points = 0;
    unsigned fires = 0;
    unsigned replays = 0;
    float liftStartZ = 0.f, liftedZ = 0.f;   // arm L: the body's height before the lift, and read back after it
    uint32_t answered[4] = {};
    uint32_t bindBase[4] = {};   // arm M: the event keybinds' counts (accepted, refused, fired, fired off the game thread) at its stage
    uint32_t postBase[2] = {};   // arm M, host: the posted key's counts (met, taken) at its stage
    bool sent = false;
    int resultIdx = 0;
    // the hostile arms (G..L): which, and where in it
    int arm = 0;
    int sub = 0;
    int stage = 0;
};
extern State g;

// The client's results, in the order they arrived, with the status line as it stood when each arrived.
struct Result { uint8_t op; uint8_t reason; uint16_t done; uint32_t id; bool pending; uint8_t statusReason; };
extern Result g_results[16];
extern int g_nResults;

uint64_t Now();
bool Timed(uint64_t bound);   // the step has lasted longer than `bound`
void Next();
bool Seen(const char* line);  // a drill line from the other peer
int Crowbars();
bool Points(int32_t* out);

// The run's ending. A FAIL is decided by an event and said at once; a time bound only says INVALID.
void Verdict(const char* role, bool pass, const std::string& why);
void Invalid(const char* role, const std::string& why);
void ClientFail(const char* arm, const std::string& why);
void ClientInvalid(const char* arm, const std::string& why);

// Send one request through `send` and wait for its answer: 1 when answered, `r` the answer; 0 while waiting.
template <class SendFn>
int Ask(SendFn send, Result* r, const char* arm) {
    if (!g.sent) {
        g.resultIdx = g_nResults;
        send();
        g.sent = true;
        g.stepAt = Now();
        return 0;
    }
    if (g_nResults > g.resultIdx) { *r = g_results[g.resultIdx]; return 1; }
    if (Timed(kEffectBoundMs)) ClientInvalid(arm, "the host never answered the request");
    return 0;
}

// The client's answers go to g_results from here on.
void ObserveResults();

// The `creature` arm (cheat_drill_creature), one tick, on either peer; and its state dropped with the session.
void CreatureArm(coop::net::Session& s);
void ResetCreatureArm();

// Arm M (cheat_drill_keybind): a key bound to an event, judged on both peers. True once it has passed on this peer.
bool HostBindArm(coop::net::Session& s);
bool ClientBindArm(coop::net::Session& s);

// The hostile arms G..L, one tick each. True once every arm has passed on this peer.
bool HostArms(coop::net::Session& s);
bool ClientArms(coop::net::Session& s);

}  // namespace coop::dev::cheat_drill::detail
