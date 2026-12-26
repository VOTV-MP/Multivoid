// coop/session/host_code.h -- the host's join code as a state: what the host has of it, and what the host may do about it.
//
// The master gives every lobby a join code (server/src/lobby/join_code.rs). The announcer holds it and tells each change on its
// held-code list; host_start and host_state tell what they know that the announcer cannot (the announce began, was refused, found
// services off); this module folds those into ONE state and publishes each change to its own list, on the game thread. The Players
// page subscribes at its Install (ui includes coop, never the other way), and its New code and Retry buttons call Renew and Retry.
//
// The states: Empty (no hosted session), Getting (the announce is under way), ServicesOff (Online services are off: nothing is announced),
// Unreachable (the master did not answer), Unsupported (it answered with no code), Insecure (the master is cleartext off this machine: no code
// or tag is sent or kept), Code and Refused (the master refused this host for a reason waiting cannot clear, with its own word). Unreachable is
// retried by the announcer itself, so its sentence says so, until Online services go off: then it and Refused read ServicesOff.
// A code is a capability: no function here logs one, and every log line is a state name.
//
// Thread: the mutators say their own; the state is guarded by one mutex, and every publication is posted to the game thread with
// the session's generation, so a post for a session that has ended is dropped.

#pragma once

#include "coop/net/lobby_announcer.h"
#include "coop/subscription/subscriber_list.h"

#include <cstdint>
#include <string>

namespace coop::host_code {

enum class State : uint8_t { Empty, Getting, ServicesOff, Unreachable, Unsupported, Insecure, Code, Refused };

// The state with what a surface needs to draw it and to offer its buttons.
struct View {
    State       state = State::Empty;
    std::string code;                   // the code's characters, for state Code
    std::string refusedWord;            // the master's word of its refusal, for state Refused
    bool        untilGameEnds = false;  // Online services went off while hosting: the code works until this game ends
    bool        renewBusy = false;      // a renew is in flight: the New code button is disabled
    bool        canRenew = false;       // New code is offered: a Code, services on, a master that is not cleartext
    bool        canRetry = false;       // Retry is offered: Unreachable or Refused, with something to run again, services on
    uint16_t    openPort = 0;           // our Direct listener's UDP port; 0 without one (NAT traversal, before any fallback)
};

const char* StateName(State s);

// Each change of the view, on the game thread, in Add order. Add sites: ui::pause_players::Install (the page) and the drill.
extern subscription::SubscriberList<const View&> changed;
// An announce step finished (it answered, failed, found services off, or was skipped), on the game thread, after the change it
// made was told: the start's, and the one a retry or Online services coming on made. The drill's steps rest on it. Add site: the drill.
extern subscription::SubscriberList<> announceStepEnded;

// Boot, once: the announcer's held-code list, host_state's announce and end lists, and the online-services switch. Idempotent.
void Install();

// The host session began (StartHostingWorld, game thread): clears the last session's state. `masterUrl` is the master this host will
// announce to; ServicesOff and Insecure are decided from it here, before any request. `openPort` is the port a port forwarding host
// listens on, 0 for a NAT traversal game: the view carries it, and the closed-port notice is for a row that has one. A session
// with a port is published at once, whatever its state.
void BeginSession(const std::string& masterUrl, uint16_t openPort);

// An announce worker is about to ask `masterUrl` (the one chosen now): Getting, or ServicesOff / Insecure when that is what the
// master is. Any thread.
void AnnounceBegin(const std::string& masterUrl);

// An announce that returned not ok: ServicesOff, Refused (the master's word waiting cannot clear: the page shows it) or Unreachable
// (everything else, which the announcer retries). Any thread.
void AnnounceFailed(const net::lobby::HostInfo& info);

// A host whose announce failed hosts as a Direct listener on `port` from now on (a NAT traversal host that fell back to a LanDirect
// listen): the view carries the port and the closed-port notice is for its row too. Any thread.
void BecameDirect(uint16_t port);

// An announce step is over: the start's, or one a retry or Online services coming on made. `skipped` when no announce was made (the
// drill's red). Any thread.
void AnnounceStepFinished(bool skipped);

// The hosted session ended (host_state::EndHostedLobby): the state is Empty and the code is dropped. Any thread.
void EndSession();

// The state as it is now (a copy). Any thread.
View Now();

// New code: asks the master for a new code on a worker. False when it is not offered (no Code, services off, one already running).
// The answer reaches the view through the announcer's list. Any thread.
bool Renew();

// Retry: try now, on a worker: the kept announce (host_state::AnnounceFromArm), or the announcer's own re-create when a lobby it held was
// lost (RetryNow). The schedule starts over. False when it is not offered (not Unreachable or Refused, nothing to run, services off).
// Any thread.
bool Retry();

// The pure parts of the state, from stated inputs; also pins that no log line carries a code. Logs; true when every check passed.
// Latched.
bool RunSelftest();

}  // namespace coop::host_code
