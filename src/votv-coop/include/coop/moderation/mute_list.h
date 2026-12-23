// coop/moderation/mute_list.h -- the host's persistent list of muted players, keyed by the PROVED player id.
//
// A mute outlives the session and carries its own end, so a rejoin does not lift it. MTA's mute is a flag on the
// player object (reference/mtasa-blue/Server/mods/deathmatch/logic/CPlayer.h:103), gone with the connection;
// EssentialsX keeps it on the user's stored data with its end (UserData.java), and that is followed here.
//
// Each record keeps its maker (coop/moderation/record_maker): a guest replaces or lifts only what a guest made.
// A mute past its end is no record, so it stands in nobody's way.
//
// HOST-ONLY, in the hosted server's folder as mutes.json: the host's start hands that folder to Load, and the
// store keeps it for its writes. A file the load could not read whole is never rewritten that session.
// The locks are ban_list's: a WRITE mutex (outer) guards the disk write, the folder and the read-only mark; a
// SET mutex (inner) guards the set; the set mutex is never held across a file write, so a net-thread Find
// never waits on the disk. The store never reads a clock: every time is the caller's.

#pragma once

#include "coop/moderation/record_maker.h"
#include "coop/text/utf8_codec.h"  // kNickBufBytes

#include <atomic>
#include <cstddef>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace coop::mute_list {

// A reason is at most this many BYTES of UTF-8; a longer one is cut on a code point.
inline constexpr size_t kReasonMaxBytes = 95;

// `id` is the proved player id (32 lower-case hex); `nick` the last name seen, for the admin only. The mute
// holds while the time is before `untilUnix`; 0 means it has no end. `by` is the maker's proved id, empty for
// the host.
struct Entry {
    char      id[33] = {};
    char      nick[coop::text::kNickBufBytes] = {};
    char      reason[kReasonMaxBytes + 1] = {};
    long long mutedUnix = 0;
    long long untilUnix = 0;
    char      by[33] = {};
};

// The file codec, pure (no file, no lock). ParseMutes reads a mutes.json text into `out`: false when the text
// does not parse or is not an object holding an array `mutes`. A record that fails a field check is skipped
// (`*skipped` counts it, `problems` names it); two records with one id keep the later, said in `problems` and
// not counted as skipped. SerializeMutes is its inverse.
bool ParseMutes(std::string_view json, std::vector<Entry>* out, std::vector<std::string>* problems, int* skipped);
std::string SerializeMutes(const std::vector<Entry>& in);

// One store: a set, its file and their two locks. The session's is behind the functions below, which say what
// each call does; the selftest runs one of its own over a scratch folder, so it never touches the live list.
class Store {
public:
    void Load(const std::wstring& serverDir);
    bool IsReadOnly() const { return readOnly_.load(std::memory_order_acquire); }
    bool Persisted() const { return !IsReadOnly() && !unwritten_.load(std::memory_order_acquire); }
    bool AnyMuted() const { return count_.load(std::memory_order_relaxed) != 0; }
    bool Find(std::string_view playerId, long long nowUnix, Entry* out) const;
    coop::moderation::RecordWrite Add(const char* playerId, const char* nick, const char* reason, long long mutedUnix,
                                      long long untilUnix, const char* by);
    coop::moderation::RecordWrite Remove(const char* playerId, long long nowUnix, const char* by);
    std::vector<Entry> List() const;
    long long EarliestEnd() const { return earliestEnd_.load(std::memory_order_acquire); }
    size_t DropEnded(long long nowUnix);

private:
    void WriteFile(const std::vector<Entry>& copy);
    void PublishLocked();

    std::mutex writeMutex_;
    std::wstring serverDir_;                  // guarded by writeMutex_
    std::atomic<bool> readOnly_{false};       // written under writeMutex_
    std::atomic<bool> unwritten_{false};      // the last change did not reach the file; written under writeMutex_
    mutable std::mutex setMutex_;
    std::vector<Entry> set_;                  // guarded by setMutex_
    std::atomic<size_t> count_{0};            // set_.size(), written under setMutex_
    std::atomic<long long> earliestEnd_{0};   // the least non-zero untilUnix in set_, written under setMutex_
};

// Host: load `<serverDir>\mutes.json` into memory, replacing the set. Runs once at host session start, before
// the net thread spawns. An empty `serverDir` leaves the store memory-only. A file that is unreadable holds
// nobody; one with records this build cannot read holds those it could; either makes the store READ-ONLY for
// the session.
void Load(const std::wstring& serverDir);

// Any thread: whether the set as it stands will be there after a restart. False while the store is read-only (see
// Load), and after a change the file did not take.
bool Persisted();

// Any thread, one relaxed load: whether the set holds anybody. A caller on a hot path asks this first.
bool AnyMuted();

// Any thread: the mute that holds `playerId` at `nowUnix`, copied into `out` (may be null). False at once when
// the set is empty, and false for an entry whose end has been reached.
bool Find(std::string_view playerId, long long nowUnix, Entry* out);

// Any thread: mute a player id (adds to the set AND rewrites the file). `nick` and `reason` are the admin's
// reference; `by` is the maker's proved id, "" for the host. Adding an id already muted replaces its record,
// unless a mute of the host's that has not ended at `mutedUnix` stands and the maker is a guest (HostsRecord,
// nothing changed). Nothing, changing nothing, for an id that is not 32 lower-case hex; Done otherwise (a
// read-only store or a failed write still mutes in memory).
coop::moderation::RecordWrite Add(const char* playerId, const char* nick, const char* reason, long long mutedUnix,
                                  long long untilUnix, const char* by);

// Any thread: lift a mute (removes from the set AND rewrites the file). Done when it removed one; Nothing for an
// id it does not hold; HostsRecord, changing nothing, for a guest's `by` against a mute of the host's that has not
// ended at `nowUnix`.
coop::moderation::RecordWrite Remove(const char* playerId, long long nowUnix, const char* by);

// Any thread: a copy of every record, the newest mute first. A record past its end is listed until DropEnded.
std::vector<Entry> List();

// Any thread: the least end among the records that have one, 0 when none has.
long long EarliestEnd();

// Any thread: forget the records whose end has been reached at `nowUnix`, and return how many. Memory only:
// the file follows at the next write, and a record past its end holds nobody in the meantime.
size_t DropEnded(long long nowUnix);

// The codec, the ends and a round trip through a file of its own, over a scratch folder in the mod's data
// folder, never the live store. Runs once per process; prints `mute_list selftest: ALL PASS (%d checks)` or
// `mute_list selftest FAIL: %s`.
bool RunSelftest();

}  // namespace coop::mute_list
