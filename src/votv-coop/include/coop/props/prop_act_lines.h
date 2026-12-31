// coop/props/prop_act_lines.h -- the lines a refused or unasked take, use, put-on or take-off says (prop_act_request), and how the
// host tells a client it was refused.
//
// A refusal the HOST decides reaches its asker as the game's own refusal: a hint with the line and the refusal cue, sent through
// requester_feedback ahead of the reply (HostRefuse). The asker shows the line itself only when that hint did not come (the host's
// seams not standing yet, or the gap below): ShowRefusal. What the client decides itself (the host could not be asked, a reply with
// no reason) is its own line, each kind shown at most once per window, through the chat feed. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::prop_act_lines {

// CLIENT: the line of a PropActReason, for a refusal the host's hint did not carry; none for a reason that has no line.
void ShowRefusal(uint8_t reason);
// The line of a seat another player is on (coop/player/chair_seat); its refusal travels as Held, an item's reason.
void ShowSeatTaken();
void ShowBadReason();
void ShowNotAsked();
void ShowNotReady();
void ShowBusy();

// The request number a refusal's hint carries on the wire: the request id in a namespace of its own (the top bit), so no other
// lane's feedback can be taken for it.
uint32_t RefusalSeq(uint16_t requestId);

// HOST: `slot`'s request `requestId` was refused for `reason`: its hint (the line, in the host's own language) and the game's refusal cue go to that client, to be
// sent before the reply. Nothing is sent for a reason with no line, while the feedback seams do not stand, or to a slot whose world
// is not ready; refusals are already paced by the serve buckets, and each one is cued.
void HostRefuse(coop::net::Session& session, uint8_t slot, uint16_t requestId, uint8_t reason);

void Forget();                      // the session ended: every window is open again
bool NotReadyShown();               // dev: the not-ready line has been said
}  // namespace coop::prop_act_lines
