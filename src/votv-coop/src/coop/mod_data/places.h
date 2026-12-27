// coop/mod_data/places.h -- the start of the player's folders and the change of place made in it, as one object
// over an environment it is given: the live one is data_place.cpp's, the selftest makes its own on scratch
// folders. Private to coop/mod_data. One thread at a time.
//
// The start, the record's lock held from its first read to its last write:
//   1  read the record
//   2  find the folder in force by its mark, and hold the mark (place_mark.h)
//   3  finish a change already committed: the old folder's files go into its moved-<date>
//   4  make the ordered change
//   5  settle the download folder

#pragma once

#include "coop/mod_data/place_mark.h"
#include "coop/mod_data/place_move.h"
#include "coop/mod_data/place_record.h"
#include "coop/mod_data/place_rules.h"
#include "coop/mod_data/place_state.h"

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace coop::data_place {

struct Env {
    coop::place_record::Place        at;      // the record, this install in it, this PC
    std::wstring                     modDir;  // the mod's folder as the process names it; "" = no data folder
    coop::place_rules::Surroundings  around;  // what a folder a player names is measured against
    std::vector<uint8_t>             user;    // this account's SID bytes
    std::wstring                     mutex = coop::place_record::kMutexName;
    unsigned long                    startWaitMs = 30000;
    unsigned long                    orderWaitMs = 10000;

    // The selftest's alone.
    coop::place_move::AnothersKey    anothers;         // key files to take for another account's
    int                              stopAfter = -1;   // the process dies after this many writes
    int                              failAt = 0;       // this write fails, counted from 1
    int                              failAlso = 0;     // and this one
    int                              spoilCopy = 0;    // this copy does not read back, counted from 1
    bool                             flush = true;     // false: a scratch tree needs no disk flush
    std::function<void()>            beforeWrite;
};

class Places {
public:
    explicit Places(Env env) : env_(std::move(env)) {}
    Places(const Places&) = delete;
    Places& operator=(const Places&) = delete;

    const State& Start();  // made once
    const State& state() const { return state_; }

    // The player's orders, after Start, one at a time: each writes the record for a later start. `to` is a
    // folder, or the mod's own folder.
    coop::place_move::Look LookAt(const std::wstring& folder) const;
    Answer ChangePersonal(const std::wstring& to, coop::place_record::How how);
    Answer ChangeDownloaded(const std::wstring& to);
    Answer CancelChange(Group group);

    std::wstring LeavingDownloaded() const;
    void LeftDownloaded();

    Ordered Pending() const;
    const std::wstring& ModDir() const { return env_.modDir; }
    const coop::place_rules::Surroundings& Around() const { return env_.around; }

    int writes() const { return writes_; }

private:
    bool May();  // asked before every write of the start and of a change
    bool Put(coop::place_mark::Lock& lock, const coop::place_mark::Mark& mark);
    bool PutBytes(coop::place_mark::Lock& lock, const std::string& bytes);
    bool SaveRow();
    bool MoveAside(const std::wstring& folder, const std::vector<coop::place_move::File>& files,
                   std::wstring& failed);
    coop::place_move::Listing List(const std::wstring& folder) const;

    bool IsMod(const std::wstring& folder) const;
    bool Same(const std::wstring& a, const std::wstring& b) const;
    std::wstring Resolve(const std::wstring& value) const;  // a record's value to a folder
    std::wstring Word(const std::wstring& folder) const;    // a folder to a record's value

    void Stand();         // step 2
    void FinishLeaving(); // step 3
    void Change();        // step 4
    void Downloaded(const std::vector<std::wstring>& others);  // step 5
    void KeepStanding();

    void Bring(const std::wstring& from, const std::wstring& to);
    void Use(const std::wstring& from, const std::wstring& to);
    void UseModFolder();
    // A's mark back to `here` when it names `to` and A still holds files. False when A could not be asked or
    // written and may still say `moved`: the row then records that mark as void (Voided).
    bool Unmark(const std::wstring& from, const std::wstring& to);
    bool Unmark(coop::place_mark::Lock& a, const std::wstring& from, const std::wstring& to,
                const std::string& before);
    void Voided(coop::place_record::Row& row, bool released, const std::wstring& from, const std::wstring& to) const;
    void Happened(const std::wstring& folder);  // a change wrote its mark: a void one of it is spent
    bool IsUndone(const std::wstring& folder, const coop::place_mark::Mark& mark) const;  // a `moved` recorded void
    void Failed(int step, const std::wstring& path);
    void DropChange();
    void DropLeaving(coop::place_record::Row& row);
    void Keep(const coop::place_record::Row& row);  // what Pending answers from the record as it now stands

    Env                      env_;
    Ordered                  ordered_;
    State                    state_;
    coop::place_record::Row  row_;
    coop::place_record::Status record_ = coop::place_record::Status::Absent;
    coop::place_mark::Lock   standing_;  // the mark of the folder in force, held while the process runs
    std::wstring             leavingDownloaded_;
    mutable std::mutex       orders_;  // one order, or one LeftDownloaded, at a time; Start takes none
    int                      writes_ = 0;
    int                      copies_ = 0;
    bool                     died_ = false;
    bool                     started_ = false;
};

}  // namespace coop::data_place
