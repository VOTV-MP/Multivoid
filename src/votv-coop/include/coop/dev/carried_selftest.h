// coop/dev/carried_selftest.h -- [dev] the engine rows of the carried contents: which of a container record's slots
// AttachNested carries, and which it leaves. Under inventory_selftest, once, on each peer whose world has settled. It
// appends slots and records to that peer's live save, so it runs on a throwaway world.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::carried_selftest {

// A latched read once it has run, and when the flag is off. Game thread.
void Tick(coop::net::Session* s);

}  // namespace coop::dev::carried_selftest
