// coop/content_policy/host_offer.h -- the host's side of the one offer list: whether this host has custom content a joiner
// would be offered, kind by kind, and the event that says it changed.
//
// offer.h is the CLIENT's side (what the connected host offers it and it lacks, per kind). This is the HOST's: each kind
// registers one predicate ("I have something to offer a joiner") at boot, and calls NotifyHostOfferChanged when its answer
// may have changed (a row announced, retired or warmed). A reader asks AnyHostOffer, or subscribes to the change. A new
// kind (F1's printed models) registers its own predicate and its own notify: nothing that reads the list names a kind.
// The server list's `custom` flag reads it (coop/net/announce_facts).
//
// THREAD: the game thread, all of it. A predicate runs there, and a subscriber is called there, synchronously.

#pragma once

#include "coop/content_policy/content_kind.h"

namespace coop::content_policy::host_offer {

using HasFn = bool (*)();
using ChangedFn = void (*)();

// One predicate per kind, at boot (a second registration of a kind replaces the first).
void RegisterHostOffer(Kind kind, HasFn has);

// The kind's answer may have changed: every subscriber is called once. A call that changes nothing is harmless.
void NotifyHostOfferChanged();

// True when any registered kind says it has something to offer.
bool AnyHostOffer();

// `fn` is called after each NotifyHostOfferChanged. Registering the same function again is a no-op.
void SubscribeHostOffer(ChangedFn fn);

}  // namespace coop::content_policy::host_offer
