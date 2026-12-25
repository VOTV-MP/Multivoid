// coop/dev/hostile_drill_buildsig.h -- the build_signature arm of hostile_drill: a client's BuildSignature forged at its
// send, ahead of the Join and after it, and the host judging what it refused by its own counts. The client needs a claim
// that carries a signature (build_claim_file). Sent in this order: 64 bytes, 66 bytes, key id 0, the real signature, the
// same again, the Join, one more. Its red is buildmark_red=size. Defensive testing of OUR OWN mod, per
// coop/dev/hostile_drill.h; nothing here ships enabled.

#pragma once

#include "coop/net/protocol.h"

namespace coop::net { class Session; }

namespace coop::dev::hostile_drill::buildsig {

// True when the run's hostile_drill row is build_signature. Latched on first call.
bool Armed();

// Client, at the stage ahead of the Join: the claim carries no signature, so there is nothing to send. Says so once
// when armed.
void NoSignature();

// Client, instead of the one honest send: the five packets built from `real`. True when the Join may follow; a send
// that failed makes the run INCONCLUSIVE, and the Join still goes.
bool SendBeforeJoin(coop::net::Session& session, int slot, const coop::net::BuildSignaturePayload& real);

// Client, after the Join was sent: the one signature the host is to refuse as late. A no-op unless the five went.
void SendAfterJoin(coop::net::Session& session, int slot);

// Host, game thread: judge the first slot that sent a signature once its last refusal is counted.
void TickHostJudge(coop::net::Session* session);

// Back to the un-armed state (disconnect / re-arm).
void OnDisconnect();

}  // namespace coop::dev::hostile_drill::buildsig
