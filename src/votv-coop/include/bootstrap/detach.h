// bootstrap/detach.h -- the list DllMain calls at DLL_PROCESS_DETACH.
//
// The bootstrap shell owns the detach edge and the loader, which sits above it, adds what it wants said
// there, so DllMain names nothing of the loader's.
//
// Thread: whichever thread the OS detaches the module on, with the loader lock held, once, at process exit
//   (the module is pinned at start_mod, so a detach is always process exit). Subscribers do a log write and
//   a flush and nothing else.
// Order: the order added, first in the detach branch, ahead of the GC pins' release switch.
// Add sites: loader::cppmod's start_mod, at its first call after the module is pinned (FinalDump). A detach
//   without a start finds the list empty, which is the no-op FinalDump itself was.

#pragma once

#include "coop/subscription/subscriber_list.h"

namespace bootstrap {

extern coop::subscription::SubscriberList<> detach;

}  // namespace bootstrap
