// coop/content_fetch/fetch_table.h -- the client's side of every ask: a state per (kind, id), the refused ids, the charge
// and the record of each admitted stream. No global, no engine, no session, no clock of its own: times and the gates come
// in as arguments, and what is sent or landed goes out through a callback. One mutex guards it; the net thread's Admit is
// all that thread does here, and it logs nothing and calls nothing out. A worker reads a record and writes its verdict.
//
// The states. Waiting: wanted, no ask out. Reading: the kept file is being read; its product, a miss or a refusal ends it.
// Asked: the ask is out, or its stream is arriving; only a whole stream that passed the check, a denial, a break or a
// refusal ends it. Ready: checked, waiting its turn to land. NoRoom and Denied: held until the kind, or the host, opens
// them. Refused ids are a list beside the entries and last for the connection. Private to coop/content_fetch.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "own_ends.h"

#include <algorithm>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::content_fetch {

// Kind numbers are below this.
inline constexpr uint8_t kMaxKinds = 8;

// What the disk holds, as Pump asks it (coop/content_store): `has` under the table's mutex, `read` with it unlocked. The
// table makes the ticket a read's answer comes back with.
struct StoreGate {
    bool     ready = true;    // the store has scanned what it keeps: before that nothing moves
    uint32_t revision = 0;    // moves when an answer of `has` may have changed
    std::function<bool(const Id& id, uint32_t bytes)> has;
    std::function<void(uint64_t ticket, uint8_t kind, const Id& id, uint32_t bytes)> read;
};

// What a kind may do now, one bit per kind number. A kind in `all` may download any of its files, one in `listed` alone only
// those Pump's `allowed` says yes to.
struct Gates {
    uint8_t show = 0;     // may show
    uint8_t all = 0;      // may download every file
    uint8_t listed = 0;   // may download the files a window listed
    bool Shows(uint8_t kind) const { return (show >> kind) & 1u; }
};

// The rules an ask ends on, told to the kind (its drill reads them).
namespace rule {
inline constexpr const char* kUnasked = "a stream no ask of this peer's answers";
inline constexpr const char* kSecond = "a second stream for an ask whose stream was admitted already";
inline constexpr const char* kSwitchedOff = "a stream that begins while downloads are switched off";
inline constexpr const char* kSize = "a stream that is not the size the host announced for its ask";
inline constexpr const char* kBroken = "a stream ended with no verdict of the format";
inline constexpr const char* kThird = "the third transfer of one file ended before it landed";
inline constexpr const char* kNeverAnnounced = "the host does not give that file out";
inline constexpr const char* kNoLongerKept = "the host denied a Want: it no longer keeps the file";
inline constexpr const char* kSendFailed = "the host denied a Want: it could not send the stream";
inline constexpr const char* kOwnEnd = "the host could not send a stream this peer had ended";
inline constexpr const char* kKindRefused = "the kind refused to take the file";
inline constexpr const char* kAdmittedUnasked = "a stream no ask of this peer's answers was admitted";   // under the red
}  // namespace rule

struct Event {
    uint8_t     kind = 0;   // of an unasked stream, possibly one nobody registered
    Told        what = Told::Refused;
    Id          id{};
    const char* rule = "";
};

class FetchTable {
public:
    static constexpr size_t   kEntriesMax = 512;       // over all kinds
    static constexpr size_t   kSlotsMax = 4;           // Reading, Asked and Ready, over all kinds
    static constexpr uint32_t kBigBytes = 2u << 20;    // files past it take at most one of the slots between them
    static constexpr uint16_t kRefusedPerKind = 256;   // at this many the kind asks for nothing more
    static constexpr uint64_t kRetryMs = 30'000;
    static constexpr uint8_t  kFaultsMax = 3;
    static constexpr size_t   kFaultIdsMax = 512;
    static constexpr size_t   kMissedMax = 1024;
    static constexpr uint64_t kChargeBound = 256ull << 20;
    static constexpr uint32_t kChargeLeast = 64u << 10;
    static constexpr uint64_t kSendRetryMs = 250;
    static constexpr uint32_t kNotesPerTick = 64;

    using SendWant = std::function<bool(uint8_t kind, const Id& id)>;
    using AllowedFn = std::function<bool(const FileKey& file, uint32_t bytes)>;
    using LandFn = std::function<Landed(uint8_t kind, const Id& id, void* product)>;

    void SetKind(uint8_t kind, uint32_t largest);
    // The content drill's red (never set in play): a stream no ask names is admitted.
    void SetWantcheckOff(bool off);

    // ---- the kind's wishes (game thread) ----
    enum class Needed : uint8_t { Taken, Known, Refused, Stopped, Oversize, Full };
    Needed Need(uint8_t kind, const Id& id, uint32_t bytes);
    Needed Announced(uint8_t kind, const Id& id, uint32_t bytes);
    void Forget(uint8_t kind, const Id& id);
    void RoomCame(uint8_t kind);
    bool Refused(uint8_t kind, const Id& id) const;
    // A read of the kept file missed it, and no whole stream has arrived since.
    bool Missed(uint8_t kind, const Id& id) const;
    // Moves when Refused or Missed may answer differently.
    uint32_t StandingRevision() const;

    // ---- the asks and the reads (game thread) ----
    // While a slot is free, takes the smallest waiting file (the oldest among equals) of a kind that may show and can move: a
    // kept file is read, whether or not it may be downloaded, and else it is asked for where the kind's gates and `allowed`
    // let it. While a file past kBigBytes holds a slot no other such file moves, so a small one waits for one at most. Which
    // kinds may download is kept for Admit. When nothing can move it sleeps: it looks again after an entry, the gates or the
    // store's answers changed, a wait is over, or Wake. A file that may not be downloaded has only the disk: one a read missed
    // is read again after kRetryMs.
    void Pump(uint64_t nowMs, Gates gates, const StoreGate& store, const AllowedFn& allowed, const SendWant& send);
    // What `allowed` answers may have changed: the next Pump looks again.
    void Wake();
    // Asleep and no slot held: nothing will move until something changes.
    bool Quiet() const;
    // Asleep and nothing changed since: Pump does nothing before its wake.
    bool Asleep() const;
    // A read's answer, by the ticket Pump gave `read`; one no entry holds is thrown away.
    enum class ReadEnd : uint8_t { Product, Miss, Refused };
    void ReadDone(uint64_t ticket, ReadEnd end, std::shared_ptr<void> product, const char* refusal, uint64_t nowMs);
    // False: no ask of that id was out (its stream had begun, or a world change) and this peer ended no stream of it. The
    // host answers a stream this peer refused or broke with "could not send": that one is expected, and only counted. Where
    // an ask of the id stands, it may be that ask's one answer too: the id waits to be asked again, with no fault.
    bool Denied(uint8_t kind, const Id& id, DenyWhy why, uint64_t nowMs);

    // ---- a stream, named by (connection, id) ----
    // Net thread. True: the stream answers an ask, and has a record until Arrived or Aborted. A stream whose kind may not
    // download by now is refused, and the host's denial of it sends the ask back to Waiting, with no fault and no wait.
    bool Admit(uint64_t stream, uint8_t kind, const Id& id, uint32_t totalBytes);
    void NoteMalformed();   // net thread: a meta that is not canonical
    // Worker. `unasked`: admitted by the red with no ask out.
    bool Record(uint64_t stream, FileKey& out, bool& unasked) const;
    void Verdict(uint64_t stream, const char* refusal);
    // Game thread. False: the stream was admitted in a world that has gone, and is to end refused, so that the host
    // denies it and an ask made since gets its answer.
    bool Arrived(uint64_t stream, std::shared_ptr<void> product);
    // Game thread. `gone`: the stream ended for a world change or a departure, which is no fault of the file's.
    void Aborted(uint64_t stream, bool gone, uint64_t nowMs);

    // ---- what the game thread does each tick ----
    void Collect(std::vector<Event>& into);   // the ends and the unasked streams to tell, appended
    void Land(Gates gates, const LandFn& land);   // one product
    bool TakeStopped(uint8_t& kind);   // a kind whose refused list filled, once
    bool TakeBoundReached();           // the charge's bound, once a connection

    void WorldChange();   // every entry but the refused ids, and the generation moves on
    void Disconnect();    // everything

    Counts CountsOf(uint8_t kind) const;
    uint32_t CountsRevision() const;
    size_t Entries() const;
    size_t Outstanding() const;   // the slots taken
    size_t Waiting() const;
    size_t Records() const;
    uint64_t Charged() const;
    uint32_t WantsSent() const;
    uint32_t DenialsTaken() const;
    uint32_t OwnEndDenials() const;   // denials that met a stream this peer had ended

private:
    enum class State : uint8_t { Waiting, Reading, Asked, Ready, NoRoom, Denied };
    struct Entry {
        State                 state = State::Waiting;
        uint32_t              bytes = 0;         // announced last
        uint32_t              asked = 0;         // announced when the ask went out: the stream's exact size
        bool                  wish = true;       // the kind still wants it
        bool                  streaming = false; // its stream began: a denial finds no ask out
        bool                  misSized = false;  // refused at the next Collect
        bool                  switchedOff = false; // its stream was refused with downloads off: the denial to come is no fault
        bool                  landing = false;   // inside the kind's Land
        bool                  notOnDisk = false; // a read missed it: asked for, until a stream of it arrives whole
        bool                  fromDisk = false;  // its product was read: no count of the transfer line moves for it
        uint64_t              ticket = 0;        // the read's, while Reading
        uint64_t              stream = 0;
        uint64_t              order = 0;         // when it entered its state's line
        uint64_t              notBeforeMs = 0;   // of the next ask
        uint64_t              diskAgainMs = 0;   // of the next read of a missed file that may not be asked for
        std::shared_ptr<void> product;
    };
    struct Rec {
        FileKey     file;
        uint32_t    generation = 0;
        const char* refusal = nullptr;
        bool        unasked = false;
    };
    struct Unasked {
        uint32_t    count = 0;
        uint8_t     kind = 0;
        Id          id{};
        const char* rule = "";
    };
    using Entries_ = std::unordered_map<FileKey, Entry, FileKeyHash>;

    // What a file of `bytes` is charged in all, and past what its ask cost.
    static uint64_t CostOf(uint32_t bytes) { return std::max(bytes, kChargeLeast); }
    static uint64_t RestOf(uint32_t bytes) { return CostOf(bytes) - kChargeLeast; }

    Needed Need_(const FileKey& key, uint32_t bytes);
    void SetState_(Entry& e, State state);
    void Erase_(Entries_::iterator it);
    void Refuse_(Entries_::iterator it);
    void Fault_(Entries_::iterator it, uint64_t nowMs, const char* why, bool countFailed);
    uint8_t* FaultsOf_(const FileKey& key);
    void Event_(const FileKey& key, Told what, const char* why);
    void NoteUnasked_(uint8_t kind, const Id& id, const char* why);
    void Settle_();
    void Sleep_(uint64_t nowMs);
    void ClearWorld_();
    Entries_::iterator Oldest_(State state, const std::function<bool(const FileKey&, const Entry&)>& fits);
    // The waiting file Pump takes next: the smallest that fits, the oldest among equals.
    Entries_::iterator Smallest_(const std::function<bool(const FileKey&, const Entry&)>& fits);
    static bool Holds_(State s) { return s == State::Reading || s == State::Asked || s == State::Ready; }
    Counts* CountsFor_(uint8_t kind);
    bool Known_(uint8_t kind) const { return kind < kMaxKinds && largest_[kind] != 0; }

    mutable std::mutex mu_;
    Entries_                                      entries_;
    std::unordered_map<uint64_t, Rec>             records_;
    std::unordered_set<FileKey, FileKeyHash>      refused_;
    std::unordered_set<FileKey, FileKeyHash>      missed_;   // what a read did not find, for the connection
    uint32_t                                      standingRevision_ = 0;
    std::vector<std::pair<FileKey, uint8_t>>      faults_;   // oldest first
    std::vector<Event>                            events_;
    Unasked                                       unasked_[kMaxKinds + 1];   // the last: a kind nobody registered
    Counts                                        counts_[kMaxKinds];
    uint32_t largest_[kMaxKinds] = {};
    uint16_t refusedCount_[kMaxKinds] = {};
    uint8_t  stopped_ = 0;
    uint8_t  newlyStopped_ = 0;
    bool     wantcheckOff_ = false;
    uint8_t  downloads_ = 0;   // the kinds that may download something, as of the last Pump
    bool     anyMisSized_ = false;
    bool     boundHit_ = false;
    bool     boundSaid_ = false;
    uint32_t generation_ = 1;
    uint32_t countsRevision_ = 0;
    uint32_t wantsSent_ = 0;
    uint32_t denialsTaken_ = 0;
    uint32_t ownEndDenials_ = 0;
    OwnEnds  ownEnds_;
    size_t   waiting_ = 0;
    size_t   held_ = 0;    // Reading, Asked and Ready
    size_t   ready_ = 0;
    uint64_t order_ = 0;
    uint64_t charged_ = 0;
    uint64_t sendRetryAtMs_ = 0;
    uint64_t tickets_ = 0;   // of reads, never given twice: a late answer finds no entry
    // Pump's sleep: what it saw when it last looked, and when the earliest wait is over.
    bool     asleep_ = false;
    bool     dirty_ = true;   // an entry was added or changed since Pump last looked
    Gates    seenGates_;
    bool     seenReady_ = false;
    uint32_t seenRevision_ = 0;
    uint64_t wakeAtMs_ = 0;
};

}  // namespace coop::content_fetch
