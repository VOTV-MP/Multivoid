// coop/content_policy/transfer_hud.h -- the one line that says custom content is coming down: "downloading pictures 3 of
// 12   2.1 MB of 8.4 MB". ui/net_stats_panel shows it above its own lines, in the game's lower right corner. It shows only
// while a kind has Wants in flight, and a refusal is never shown as a download: a provider counts what it asked for, and a
// failed id as failed ("1 failed"). MTA's transfer box has the same shape
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CTransferBox.cpp:42-65). Every kind reports through the same call:
// pictures moving alone are named, anything else is "files from the server", with the numbers summed over the kinds.
//
// A provider PUSHES its numbers when its Wants or streams change (game thread); the panel reads a copy while Active.

#pragma once

#include "coop/content_policy/content_kind.h"

#include <cstddef>
#include <cstdint>

namespace coop::content_policy::transfer_hud {

struct Progress {
    uint32_t total = 0;        // the ids this kind has asked for this session
    uint32_t done = 0;         // arrived and applied
    uint32_t failed = 0;       // refused or failed after the ask
    uint64_t bytesTotal = 0;
    uint64_t bytesDone = 0;
};

// A kind is in flight while it has asked for more than it has finished or failed.
void Update(Kind kind, const Progress& progress);

// Whether any kind is in flight. Any thread.
bool Active();

// Counts the Updates: a reader writes the line again only when this moved. Any thread.
uint32_t Revision();

// The line in the player's language, into `buf`; the bytes written, 0 when nothing is in flight. Any thread.
size_t Line(char* buf, size_t size);

bool RunSelftest();

}  // namespace coop::content_policy::transfer_hud
