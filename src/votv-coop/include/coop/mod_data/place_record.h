// coop/mod_data/place_record.h -- the record beside the game's saves, multivoid-places.json: a row per install
// that left the default folder, with the folders it chose and the change it waits to make. No row means the
// default, and no row is written for the default. Engine-free; any thread.
//
//   {"version":1,"pc":"<binding>","installs":[{"mod":"<mod folder>","personal":"...","downloaded":"...",
//    "leaving":"...","leavingDownloaded":"...","personalChange":{"to":"...","how":"bring|use|start","key":true},
//    "downloadedChange":{"to":"..."},"undone":{"folder":"...","to":"..."}}]}
//
// The value "mod" of a folder field means this install's own mod folder; any other value is asked its form
// (place_rules::CheckForm). An absent field means the default. Every write is under the record's mutex.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::place_record {

inline constexpr size_t kMaxBytes = 64 * 1024;
inline constexpr size_t kMaxRows = 32;
inline constexpr const wchar_t* kModWord = L"mod";
inline constexpr const wchar_t* kMutexName = L"Local\\multivoid-places";

// How a change of the player's files is made: his go to the new place, what is there is used, or the mod's
// folder is used as it is.
enum class How : uint8_t { Bring, Use, Start };

struct Change {
    std::wstring to;
    How          how = How::Bring;
    bool         key = false;  // `use`: there was a key at the target when it was ordered
};

// A change out of `folder` to `to` that did not happen while `folder` could not be asked: a `moved` mark there
// that names `to` is this install's own and is void.
struct Undone {
    std::wstring folder, to;
};

// One install's row. "" = the field is absent.
struct Row {
    std::wstring personal, downloaded, leaving, leavingDownloaded;
    std::optional<Change> personalChange;
    std::optional<std::wstring> downloadedChange;  // where to
    std::optional<Undone> undone;                  // the newest only
    bool Empty() const;  // nothing left but the install's own name: such a row is not kept
};

// Where the record is and who this install is in it.
struct Place {
    std::wstring file;  // "" = the record cannot be located
    std::wstring mod;   // this install's mod folder, as place_rules::Canonical gives it
    std::string  pc;    // this PC's binding, "none" when its id cannot be read
};

// The record's file: `named` when the rig started this process (`rigMark` set) and names one, else
// `<localAppData>\VotV\Saved\SaveGames\multivoid-places.json`; "" with no local app data. Pure.
std::wstring FileFor(const std::wstring& rigMark, const std::wstring& named, const std::wstring& localAppData);

// Whether the rig started this process (VOTVCOOP_CAN_EPOCH set).
bool RigStarted();

// FileFor over this process: VOTVCOOP_CAN_EPOCH, VOTVCOOP_PLACES_FILE and Windows' own local app data.
std::wstring FilePath();

// This PC's binding for the record.
std::string PcBinding();

enum class Status : uint8_t {
    Absent,     // no file
    Ok,
    OtherPc,    // another machine's: it has no rows here
    BadRecord,  // not the record: no JSON, no access, over the bounds, another version, an install twice
    BadRow,     // this install's row holds a value that fails
};

struct Reading {
    Status             status = Status::Absent;
    std::optional<Row> row;  // this install's; under BadRow the values that pass
    // Where each other install keeps its downloaded files (its mod folder by default), and what it is leaving.
    std::vector<std::wstring> otherDownloads;
    std::string why;  // BadRecord and BadRow: what failed
};

Reading Read(const Place& at);

enum class Written : uint8_t {
    Done,
    Full,     // it would pass kMaxRows rows or kMaxBytes
    Refused,  // the file there is a bad record or another PC's, and this is no order of the player
    Failed,   // a disk call failed; the path and the code are in the log
};

// The caller holds the record's mutex. Reads the file again, makes this install's row `row` (nullptr or an
// empty one: none) and keeps every other row's JSON as it stands; with no row left the file goes. `byOrder`:
// a bad record or another PC's file is renamed aside first (multivoid-places.unread-<date>.json). `flush`:
// false only for a selftest's scratch record.
Written Write(const Place& at, const Row* row, bool byOrder, bool flush = true);

// The named mutex over the record for its scope. A holder that died counts as got.
class Mutex {
public:
    Mutex(const wchar_t* name, unsigned long waitMs);
    ~Mutex();
    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;
    bool held() const { return held_; }

private:
    void* handle_ = nullptr;
    bool  held_ = false;
};

}  // namespace coop::place_record
