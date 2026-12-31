// coop/net/lobby_create.h -- the create of a lobby (coop/net/lobby_announcer): the challenge, the signed POST /v1/host and
// its body, for the first announce and every re-announce alike. Also what the create and the heartbeat both need of a
// request body.
//
// INTERNAL to the lobby plane, as announce_body.h is: include only from lobby_announcer.cpp and lobby_create.cpp.

#pragma once

#include "coop/build_trust/build_trust.h"
#include "coop/net/http_client.h"
#include "coop/net/lobby_announcer.h"
#include "announce_body.h"  // co-located: BodyCuts

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::net::lobby {

// What ends a create early, besides the process shutdown. The heartbeat thread's re-announce is
// ended by the announcer's stop flag. A Host() worker cannot read that flag (its own leading Stop()
// left it set); it is ended by a Stop() that began after its own, which moved the generation.
struct CreateStop {
    const std::atomic<bool>* flag = nullptr;
    const std::atomic<uint64_t>* gen = nullptr;
    uint64_t genAtStart = 0;

    bool Now() const;
};

// One create, proved. `stop` is read before every POST after the first; an abandoned create returns a response that is not
// ok. `sessionOwned` is true only for the heartbeat's re-announce. The hosting's first answered challenge measures the
// relays it lists into `r.relay`, which every later create says again. Blocking: a worker or the heartbeat thread.
http::Response CreateLobby(AnnounceRequest& r, bool listed, const coop::build_trust::BuildClaim& claim,
                           const CreateStop& stop, const LobbyFacts& facts, bool sessionOwned);

// Says which relay of the list an answer's turn address is, `?` for none of them; nothing with fewer than two.
void SayOwnRelay(const RelayChoice& choice, const std::string& turnUri);

// The master's own error word of a refusal ("proof-required"), empty when the body has none.
std::string ErrorWord(const http::Response& resp);

// The field NAMES of a request body (never a value), as one log line, and the count of those that carried a code to a
// master that must not have one (create and beat).
void NoteFields(const char* route, const std::string& masterUrl, const std::string& body, std::string* lastFields);

// The shape of a body: true for the listed one (lobby_announcer.cpp).
bool ListedShape(bool listed);
int64_t SteadyNowMs();
// Says once a hosting that a body was cut to its byte budget (lobby_announcer.cpp).
void NoteCuts(const BodyCuts& cuts);

}  // namespace coop::net::lobby
