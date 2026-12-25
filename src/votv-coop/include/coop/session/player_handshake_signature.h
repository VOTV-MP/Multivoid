// coop/session/player_handshake_signature.h -- the signature that goes ahead of a client's Join
// (ReliableKind::BuildSignature) and what the host holds of it until that Join is judged. A Join with every
// field at its cap is the reliable payload's cap, so the signature has a message of its own.
// Game thread only.

#pragma once

#include "coop/build_trust/build_trust.h"  // kSigBytes
#include "coop/net/session.h"
#include "coop/player/slot_count.h"

#include <array>
#include <cstdint>

namespace coop::player_handshake {

// Why the host refused a BuildSignature: a payload of another size, key id 0, a second one on one
// connection, one after the connection's Join.
enum class SignatureRefusal : uint8_t { Size, Key, Twice, Late };
inline constexpr int kSignatureRefusals = 4;

// What each connection sent, by slot and the slot's generation. Not kept per roster row: a row's per-slot
// state is wiped when the row is born, and a signature read before that would leave a signed guest marked
// unsigned. A later connection on the slot has another generation, so it finds nothing of the one before.
// Generation 0 names no connection and is refused throughout. Engine-free.
struct SignatureHold {
    struct Held {
        uint8_t keyId = 0;
        uint8_t sig[coop::build_trust::kSigBytes] = {};
    };

    // Holds a connection's signature. False: no such slot, generation 0, this connection already put one, or it is closed.
    bool Put(int slot, uint32_t generation, uint8_t keyId, const uint8_t* sig);
    // The connection's signature, once. False when it has none held.
    bool Take(int slot, uint32_t generation, Held* out);
    // The connection's Join is here: what it put stays to be taken, and it can put nothing more.
    void Close(int slot, uint32_t generation);
    bool Closed(int slot, uint32_t generation) const;
    // Counts one refusal against the connection; true the first time for that reason, which is when it is said.
    bool Refuse(int slot, uint32_t generation, SignatureRefusal why);
    uint32_t Refused(int slot, uint32_t generation, SignatureRefusal why) const;

private:
    struct Slot {
        uint32_t putGeneration = 0;  // the connection that has put a signature
        bool held = false;           // and it is not taken yet
        Held value;
        uint32_t closedGeneration = 0;  // the connection whose Join is here
        uint32_t countGeneration = 0;  // the connection `counts` speaks of
        uint32_t counts[kSignatureRefusals] = {};
    };
    std::array<Slot, coop::players::kMaxPeers> slots_{};
};

// A delivered BuildSignature. The host takes exactly BuildSignaturePayload's size with a key id other than 0,
// once per connection and before its Join; anything else is refused, counted and said once per reason, the
// link kept. A client refuses it by its role.
void HandleBuildSignature(coop::net::Session& session, const coop::net::Session::ReliableMessage& msg);

// The refusals counted against `slot`'s present connection, for a drill's judge. Game thread.
uint32_t SignatureRefusalsOf(coop::net::Session& session, int slot, SignatureRefusal why);

// The boot selftest of the hold (once per process): logs the verdict and returns it.
bool RunSignatureHoldSelftest();

}  // namespace coop::player_handshake
