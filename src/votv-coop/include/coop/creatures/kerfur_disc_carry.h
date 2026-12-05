// coop/creatures/kerfur_disc_carry.h -- a client's get_reports with the floppy disc in its hand.
//
// The Omega's get_reports reads the requester's hand and destroys the disc it takes. The host runs the game's own verb
// for a client, but the client's hand is on the client's machine, so the disc travels. The carrying is the player's hand
// carry (coop/player/hand_carry): this lane gives it the floppy class family as its rule, and keeps what is the Omega's
// own: the Wh refusal (a disc of the Wh class is not carried, the game refuses it itself, with its own hint), the disc's
// leaf judge of a tail, and the Omega's gates before the span.
//
// Principle 7: gameplay/network module; engine access through ue_wrap only. Page: docs/npcs-and-kerfur.md. Game thread.

#pragma once

#include "coop/player/hand_carry.h"

#include <cstdint>
#include <optional>

namespace coop::kerfur_disc_carry {

// ---- CLIENT ---------------------------------------------------------------------------------------------------

// At the seat (a script-gate PRE on the game thread, where an engine call is allowed): the local player's held
// actor when it is a floppy disc and not a Wh disc, with its record captured. Nothing when the hand is empty or holds another
// thing (the game's own refusal hint then comes from the host's run) and when the capture failed or the record is past
// the wire's bounds (said).
std::optional<coop::hand_carry::Capture> CaptureHeld();

// ---- HOST -----------------------------------------------------------------------------------------------------

// The tail's class must be of the floppy family by ClassByName (hostile input), and its leaf values must be ones a game
// disc can hold (floppy_disc::DiscLeafOk, against the class default); the rest is the hand carry's judge. `why` names a
// Malformed.
coop::hand_carry::TailVerdict JudgeTail(const ue_wrap::save_record::SaveRecord& tail, uint8_t slot, uint64_t arrivalMs,
                                        const char** why);

// The Omega's own gates of get_reports, read before anything is spawned. HasDisc: it already holds one, so the verb
// skips the read and runs as the game runs it, with no carry. Busy: `animation`, `server` or `remoteControl` is set, so
// the read would come on a later move, outside the span. (A job is the kerfur's state, judged by kerfur_command.)
enum class Gate : uint8_t { Open, HasDisc, Busy };
Gate ReadGate(void* omega);

}  // namespace coop::kerfur_disc_carry
