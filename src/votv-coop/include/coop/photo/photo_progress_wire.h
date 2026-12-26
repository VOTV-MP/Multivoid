// coop/photo/photo_progress_wire.h -- the two messages of the Photography Plus lane, and which of the mod's values may cross.
//
// The host sends whole values (a State); a client sends what its player changed (an Ask): a flag or a number set, an entry
// added to a list or taken from it. Two players may photograph at once, and two whole lists would each lose the other's
// entry where two additions do not. Pure but for the log: no engine, no session.

#pragma once

#include "ue_wrap/devices/photography_plus.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::photo_progress_wire {

using Value = ue_wrap::photography_plus::Value;

// Who has a value. The names are the mod's own (version 1.0.3); one not listed is Host, so a value a later version adds is
// still the host's on every peer.
enum class Share : uint8_t {
    Personal,  // a player's own: the messages shown to them, their camera's settings. Never crosses
    HostKept,  // what the host's drone is carrying: a client that had it would pay itself when the drone lands. Never crosses
    Host,      // the host's, sent to all
    Flag,      // the same, and a client may set it either way
    Number,    // the same, and a client may set the number
    Purchase,  // the same, and a client may buy it: the host charges the shared balance
    Tasks,     // a list of picture numbers, each ended by a T; a client may add
    Pictures,  // a list of number_name entries, each ended by a |; a client may add
    Pages,     // the same, and a client may take entries out: its player deletes a bestiary picture
};
Share ShareOf(const std::wstring& id);
inline bool Crosses(Share s) { return s != Share::Personal && s != Share::HostKept; }
inline bool ClientMay(Share s) { return Crosses(s) && s != Share::Host; }
inline bool IsList(Share s) { return s == Share::Tasks || s == Share::Pictures || s == Share::Pages; }

// The entries of a list value, without their enders, and the list of such entries.
std::vector<std::wstring> Entries(Share s, const std::wstring& text);
std::wstring Join(Share s, const std::vector<std::wstring>& entries);

// The picture number an entry names, or -1 when it is not an entry a camera of the mod writes: digits, and in a list of
// names one `_` and a name of letters, digits, spaces and a few marks no list uses as its own.
int32_t PictureOf(Share s, const std::wstring& entry);

// ---- host to clients ----

// One State blob: `first` begins a whole set (a joiner's), `last` ends one; an ordinary change is neither.
struct State {
    bool               first = false;
    bool               last = false;
    std::vector<Value> values;
};
// The blobs that carry `values`, each beneath the blob lane's ceiling; `whole` marks the first and the last. A value too long
// for a blob by itself is left out, said once.
std::vector<std::vector<uint8_t>> EncodeStates(const std::vector<Value>& values, bool whole);
bool DecodeState(const std::vector<uint8_t>& blob, State& out);

// ---- a client to the host ----

struct Change {
    enum class Op : uint8_t { Flag = 1, Number = 2, Add = 3, Remove = 4 };
    Op           op = Op::Flag;
    std::wstring id;
    int32_t      number = 0;  // Flag: 0 or 1
    std::wstring entry;       // Add, Remove
};
inline constexpr size_t kMaxChanges = 256;

// What turns `was` into `now`, by the value's own kind; nothing for one a client may not change.
void Diff(const Value& was, const Value& now, std::vector<Change>& out);
std::vector<uint8_t> EncodeAsk(const std::vector<Change>& changes, size_t from, size_t count);
bool DecodeAsk(const std::vector<uint8_t>& blob, std::vector<Change>& out);

// The changes applied to a value, on the host. False when the value's kind does not take this change, or the entry is not one.
bool ApplyTo(Value& v, const Change& c);

// The un-gated check of the parts above, once per process: "photo_progress selftest: PASS|FAIL".
bool RunSelftest();

}  // namespace coop::photo_progress_wire
