// coop/props/prop_birth_followers.h -- what follows a birth the host accepted from a guest's intent (coop/props/prop_drop_intent):
// the drive lanes' notes, the thrower's mark, then the subscribed consumers (SubscribeBirthAccepted is declared in the lane's
// public header and defined beside this). Host, game thread.

#pragma once

#include "coop/props/prop_drop_intent.h"

#include <cstdint>
#include <string>

namespace coop::prop_drop_intent::detail {

// The host spawned `actor` for `p`, the accepted intent of `senderSlot`.
void FollowAcceptedBirth(const coop::net::PropDropIntentPayload& p, uint8_t senderSlot, BirthSource source,
                         const std::wstring& key, const std::wstring& cls, void* actor);

}  // namespace coop::prop_drop_intent::detail
