// coop/dev/container_fixture.h -- [dev] the container a drill stands up: spawn it, wait for its contents slot, put items into
// it by the game's own addObject, and read its records back. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::dev::container_fixture {

// What a spawn came to: the class at `path` did not load, or what spawned is no container.
enum class Spawned : uint8_t { Ok, NoClass, NotContainer };

// Loads the container class at `path` and spawns one at `at`; `out` holds it on Ok, else null.
Spawned Spawn(const wchar_t* path, const ue_wrap::FVector& at, void*& out);

// Whether the container's inventory has bound its contents slot, which addObject indexes: its own init does that, after
// the spawn.
bool SlotBound(void* container);

// The inventory's own put-in, as the player's hand puts an item in. True when it took the item.
bool AddObject(void* container, void* item);

// Runs the container's own takeObj on its first record with no actor asked for: the record leaves and lands nowhere, as when
// the player's pockets are full. The container's `extract` puts it into the pocket, so there two things change at once.
bool TakeRecord(void* container);

// Spawns `count` actors of `itemCls` above the container and puts each in, destroying each one that was taken, as every BP
// caller does; the route census counts none of them. Returns how many the container took, or -1 when `itemCls` is null or
// the container's place does not read.
int Fill(void* container, void* itemCls, int count);

// The container's record count and their digest, hashed with no eid so a copy compares to its original. False unread.
bool Contents(void* container, size_t* count, uint64_t* digest);

}  // namespace coop::dev::container_fixture
