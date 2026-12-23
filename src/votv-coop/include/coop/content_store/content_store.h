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

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace coop::content_store {

// The same type coop/content_fetch names Id.
using Id = std::array<uint8_t, 32>;

// What a kind's check made of a kept file: the product, or the rule the bytes broke (a static string).
struct Product {
    std::shared_ptr<void> product;
    const char*           refusal = nullptr;
};

// Runs on the store's thread, with the bytes hashed to the id already. Pure.
using CheckFn = std::function<Product(const Id&, const uint8_t*, size_t)>;

// The hash a file is named by (SHA-256), given to the store by who starts it, so it takes nothing of the net layer. False:
// the hash did not run. Any thread.
using HashFn = bool (*)(const void* data, size_t len, uint8_t out[32]);

enum class Answer : uint8_t { Product, Miss, Refused };

struct Done {
    uint64_t ticket = 0;
    Answer   answer = Answer::Miss;
    Product  product;
};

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

enum class State : uint8_t { Off, Scanning, On };

struct Now {
    size_t                  files = 0;
    uint64_t                bytes = 0;   // of the files themselves, not as the bound counts them
    std::optional<uint64_t> bound;
    State                   state = State::Off;
    size_t                  writes = 0;    // queued or in hand
    uint32_t                dropped = 0;   // not kept for the line of waiting writes
    uint32_t                hashMisses = 0;   // reads of a kept file that did not hash to its name
};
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
