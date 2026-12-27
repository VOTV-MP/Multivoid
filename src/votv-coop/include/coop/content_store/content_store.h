// coop/content_store/content_store.h -- the files this PC keeps of what servers sent, each named by the SHA-256 of its bytes:
// <mod data>/content/<2 hex>/<64 hex>. One thread of its own, at low priority, does every disk step (the scan, reading,
// hashing, a kind's check, writing, deleting); the game thread and the net thread only ask an index in memory.
//
// The bound counts a file as at least 64 KB. The oldest by date go first; a file used since the game started is never pushed
// out for a new one, but a smaller bound takes it too. A wrong hash is the only fault that deletes a file on its own.
//
// Engine-free, and nothing of the network: the hash is handed in. Every member may be called from any thread unless it says
// otherwise.
// MTA keeps a downloaded resource file and asks only for what its checksum does not match (CPacketHandler.cpp:5280-5299);
// Source keeps a custom file under its CRC across servers (c_te_playerdecal.cpp:182).

#pragma once

#include "coop/content_store/store_types.h"

#include <filesystem>
#include <string>
#include <vector>

namespace coop::content_store {

// Once per process. An empty path: the store is off. `bytes` as SetBound's; `hash` is what every read is judged by.
void Start(const std::filesystem::path& modData, std::optional<uint64_t> bytes, HashFn hash);
// Trims at once, the oldest first; 0 deletes every file; none: the store reads, but writes nothing and trims nothing.
void SetBound(std::optional<uint64_t> bytes);
// The scan is done, or the store is off.
bool Ready();
// Same id and same size. False when off, at a bound of 0, or before the scan is done.
bool Has(const Id& id, uint32_t bytes);
// Every ticket gets exactly one Done: a Miss when the store is off, at 0, cleared, stopped working or the job threw. A file
// of another size, a locked one and a refused open are Misses that delete nothing; only a wrong hash of a whole file does.
void Read(uint64_t ticket, const Id& id, uint32_t bytes, CheckFn check);
// Game thread. False when nothing is done.
bool TakeDone(Done& out);
// The bytes hash to the id already. Over 32 MB waiting, or under 2 GB free on the drive, the file is not kept.
void Keep(const Id& id, std::vector<uint8_t> bytes);
// Deletes every kept file; waiting writes are dropped.
void Clear();
// The download folder the player left: deletes the kept files under `modData` on the store's thread and calls
// `emptied` there when none is left. Nothing when the store is off: it is asked again at the next start.
void Empty(const std::filesystem::path& modData, void (*emptied)());
// What else of the mod lies in such a folder: `also` empties its own of it, given the folder, and answers whether all of
// it went. Asked on the store's thread once the kept files are gone; false keeps the record, so `emptied` is not called.
// Before Empty.
void AlsoEmpty(bool (*also)(const std::wstring& modData));

Now Current();

// Moves when an answer of Has may have changed.
uint32_t Revision();
// The process is ending: a flag and a wake, nothing is joined. Waiting reads are answered Miss.
void Stop();
// The file of an indexed id, empty when there is none; the drill's, and no dev switch changes its answer.
std::filesystem::path KeptFile(const Id& id);

// The drill's two red arms, never set in play: the store answers as holding nothing; the hash of a read is not compared.
void DevBlind(bool on);
void DevSkipHash(bool on);

// The boot selftest, on a store of its own in a scratch folder of this process. Once per process; a later call returns the
// first verdict silently.
bool RunSelftest(HashFn hash);

}  // namespace coop::content_store
