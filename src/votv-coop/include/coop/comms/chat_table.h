// coop/comms/chat_table.h -- the chat's channel table as this machine holds it now, and its packing for the wire. A host
// holds its own, a client the one its host sent; before either, the default: one channel that everyone hears, id 1. This
// module sends nothing: coop/comms/chat_sync sends the table.

#pragma once

#include "coop/comms/chat_channels.h"
#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace coop::chat_table {

// The first id not yet given while the default table is the only one: it holds id 1.
inline constexpr uint16_t kNextAfterDefault = 2;

// One channel that everyone hears, id 1. Pure.
coop::chat_channels::Table DefaultTable();

// The live table, never empty; rows[0] is the main channel. Any thread.
std::shared_ptr<const coop::chat_channels::Table> Current();

// The channel `id` names, or nullptr. The pointer lives as long as `table`. Pure.
const coop::chat_channels::Channel* Find(const coop::chat_channels::Table& table, uint16_t id);

// Counts the times the live table came to differ from the one before it, and every Reset. A table published again as it
// was leaves it. A reader that sees it move reads Current() for the new one. Any thread.
uint32_t Revision();

// Told on the game thread each time the live table may have changed: the host's table sent, a guest's table taken from its
// host, the reset. A function is added once.
void Subscribe(void (*fn)());

// Told at Reset, on the thread that resets, for what is kept of the ending session. A function is added once.
void SubscribeReset(void (*fn)());

// The host's word that the table it set is live everywhere: tells the Subscribe list. Game thread.
void Changed();

// Host: number `table`'s rows against the live one and publish it; the caller sends it. False, the live table
// standing, when the table does not pass chat_channels::Check or the ids are used up. The session's start, then the
// game thread.
bool SetHost(coop::chat_channels::Table table);

// Client: the payload of a ChatChannels message. A fault refuses it whole, the old table stands, one tally note.
// Game thread.
bool OnWire(const uint8_t* bytes, size_t len);

// Client: a table of its host's has come since the last Reset. Any thread.
bool FromHost();

coop::net::ChatChannelsPayload Pack(const coop::chat_channels::Table& table);

// The table of a payload's bytes under every receive check but the novelty budget, which OnWire adds. False with `why`
// set and `out` untouched. Pure.
bool Unpack(const uint8_t* bytes, size_t len, coop::chat_channels::Table* out, const char** why);

// Each tick: closes the refusal tally's window when it has run its span. Game thread.
void Tick();

// The default table again and the ids from the start. Called by chat_sync::Reset alone.
void Reset();

// The packing, each receive check and the first host table's ids, on made-up bytes; the live table is not touched. Run
// at each session start; prints `chat-table selftest: ALL PASS (N checks)` or one `FAIL` line per failing case.
bool RunSelftest();

}  // namespace coop::chat_table
