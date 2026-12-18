// ue_wrap/core/script_gate_detail.h -- PRIVATE seam between the two script_gate translation units:
// script_gate.cpp (the loop's detour, exact watches, the holds) and script_gate_names.cpp (name watches
// and their registration). Not public API.

#pragma once

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace ue_wrap::script_gate::detail {

namespace R = ue_wrap::reflection;

// Fixed open-addressing tables, never rehashed and never freed: a slot's key is published last
// with release, so the loop's reader sees an empty slot or a whole entry, and a retired watch
// only clears its enabled flag, leaving the probe chain intact. Two key spaces, two tables: an
// exact watch keys on the UFunction pointer, a name watch on the FName's two indices. What fills a
// table is its KEYED slots, retired ones included, so the cap counts those: at most 3/8 of a table,
// the load at which a miss probes under two slots. A name watch, class-scoped or not, holds ONE keyed
// slot, taken when it registers, so 13 bits take 3072 name watches. A two-peer smoke on 0.9.0n
// held 163-166 per peer (the measurement the 11-bit table was sized on) and the 0.10.0 port's held
// 374-378; a client of the rig save stood 8 watches under the 12-bit table's 768 limit (when a name
// watch still held two slots), so 13 bits leave room for the lanes to come.
constexpr int kSlotBits = 13;
constexpr int kSlots = 1 << kSlotBits;
constexpr int kMaxKeyed = kSlots * 3 / 8;

struct Entry {
    std::atomic<std::uint64_t> key{0};
    std::atomic<bool> enabled{false};
    int tag = 0;
    PreFn pre = nullptr;
    PostFn post = nullptr;
    const wchar_t* name = nullptr;   // a name watch's registered literal; null for an exact one
    const wchar_t* className = nullptr;  // a class-scoped name watch's class literal, else null
    std::uint64_t classKey = 0;       // that class's FName key; 0 matches any owner
};

// A name watch as its caller registered it, kept in a list beside the tables. A registration mints the
// watch's names and gives it its keyed entry at once, so a record is Live from its publication; the
// questions a caller asks of the gate (is this watch live) find the record through the bucket index, never
// the table. Append-only under g_regMutex, the count published last with release: a record is never
// moved or freed, so a reader walks [0, count) with acquire and needs no lock. The literals and callbacks
// are immutable once published; `next` is set before the record is published into its bucket.
enum class NameState : int { Live, Dead };   // Dead: its names did not mint, or its class has no such body
struct NameWatch {
    const wchar_t* name = nullptr;
    const wchar_t* className = nullptr;
    int tag = 0;
    PreFn pre = nullptr;
    PostFn post = nullptr;
    std::uint32_t hash = 0;      // of (name, className, tag): the bucket index's key
    int next = -1;               // the next record of the same bucket, a list index
    std::atomic<bool> enabled{false};
    std::atomic<int> state{static_cast<int>(NameState::Live)};
    std::atomic<int> slot{-1};   // the index in g_nameTable; -1 for a record that never took an entry
    std::atomic<bool> judged{false};   // a class-scoped watch whose class has been asked once
};

extern Entry g_fnTable[kSlots];
extern Entry g_nameTable[kSlots];
extern NameWatch g_nameList[kMaxKeyed];
extern std::atomic<int> g_nameListCount;
extern std::atomic<int> g_fnWatches;      // enabled exact watches
extern std::atomic<int> g_nameWatches;    // enabled name watches
extern std::atomic<int> g_fnKeyed;       // keyed slots, written under the registration mutex
extern std::atomic<int> g_nameKeyed;
extern std::mutex g_regMutex;   // registration only; never on the call path

inline std::uint64_t HashKey(std::uint64_t key) {
    return (key >> 4) * 0x9E3779B97F4A7C15ull;
}
// The hash's top bits pick the slot: exactly kSlotBits of them, so every slot is a home slot.
inline int SlotOf(std::uint64_t key) {
    return static_cast<int>(HashKey(key) >> (64 - kSlotBits));
}
inline std::uint64_t NameKey(const R::FName& n) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(n.ComparisonIndex)) << 32) |
           static_cast<std::uint32_t>(n.Number);
}

// The FName key of the class that owns `fn`'s body, its outer; read only after a class-scoped
// entry has matched the function's name.
inline std::uint64_t OwnerKey(void* fn) {
    void* owner = R::OuterOf(fn);
    return owner ? NameKey(R::NameOf(owner)) : 0;
}

// Whether entry `e`, whose key matched, is scoped to a class other than the one that owns `fn`'s
// body. `owner` caches that class's key across the entries of one probe (0 until first read).
inline bool OtherOwner(const Entry& e, void* fn, std::uint64_t& owner) {
    if (e.classKey == 0) return false;
    if (owner == 0) owner = OwnerKey(fn);
    return owner != e.classKey;
}

template <class T> inline T Read(const void* base, size_t off) {
    T v; std::memcpy(&v, reinterpret_cast<const std::uint8_t*>(base) + off, sizeof(T)); return v;
}

bool Register(Entry* table, std::atomic<int>& count, std::atomic<int>& keyed, std::uint64_t key, int tag, PreFn pre,
              PostFn post, const wchar_t* name, const wchar_t* className, std::uint64_t classKey,
              bool enabled = true, int* slotOut = nullptr);
bool Retire(Entry* table, std::atomic<int>& count, std::uint64_t key, int tag, PreFn pre, PostFn post,
            const wchar_t* name);
bool RefusedUninstalled(const char* what);
bool WatchFn(void* ufunction, int tag, PreFn pre, PostFn post);
bool UnwatchFn(void* ufunction, int tag, PreFn pre, PostFn post);

}  // namespace ue_wrap::script_gate::detail
