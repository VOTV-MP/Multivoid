// coop/mod_data/place_release.cpp -- the end of a change that did not happen: the order goes, and the old
// folder's mark says `here` again. Where that folder could not be asked or written, the row records that a
// `moved` mark there naming the order's target is this install's own and void.

#include "places.h"

#include "coop/mod_data/place_move.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace coop::data_place {

namespace pm = coop::place_mark;
namespace mv = coop::place_move;
namespace rec = coop::place_record;
using coop::place_rules::ForLog;

void Places::DropChange() {
    row_.personalChange.reset();
    // Under a bad row the file keeps the order: a rewrite would drop the value that stops the player.
    if (record_ != rec::Status::BadRow) SaveRow();
}

void Places::Voided(rec::Row& row, bool released, const std::wstring& from, const std::wstring& to) const {
    if (!released) row.undone = rec::Undone{Word(from), Word(to)};
}

bool Places::IsUndone(const std::wstring& folder, const pm::Mark& mark) const {
    return row_.undone && mark.says == pm::Says::Moved && Same(folder, Resolve(row_.undone->folder)) &&
           Same(mark.folder, Resolve(row_.undone->to));
}

void Places::Happened(const std::wstring& folder) {
    if (row_.undone && Same(folder, Resolve(row_.undone->folder))) row_.undone.reset();
}

void Places::Failed(int step, const std::wstring& path) {
    state_.changeFailed = true;
    state_.failedStep = step;
    state_.failedPath = path;
    if (state_.trouble == Trouble::None || state_.trouble == Trouble::BadRecord) {
        state_.trouble = Trouble::ChangeFailed;
        state_.folder = path;
    }
    UE_LOGW("data_place: the change of your files' folder failed at step %d (%s); the old place stays", step,
            ForLog(path).c_str());
    DropChange();
}

bool Places::Unmark(const std::wstring& from, const std::wstring& to) {
    if (from.empty()) return true;
    pm::Mark mark;
    unsigned long error = 0;
    if (!pm::Peek(from, mark, &error)) {
        // A folder with no mark names nothing. One that is not there may come back, on its drive, with its mark.
        return error == ERROR_FILE_NOT_FOUND;
    }
    if (mark.says != pm::Says::Moved || !Same(mark.folder, to)) return true;
    // A folder another game emptied is not this player's again because this one's change did not happen. A
    // folder that cannot be listed holds files for all that is known.
    const mv::Listing files = List(from);
    if (files.ok && files.files.empty()) return true;
    pm::Lock own;
    pm::Lock* lock = &standing_;
    if (!standing_.Held() || standing_.How() != pm::Hold::Own || !Same(from, state_.personal)) {
        if (own.Take(from, pm::Hold::Own, false) != pm::Got::Held) return false;
        lock = &own;
    }
    return Put(*lock, pm::Mark{pm::Says::Here, {}});
}

// The old folder's mark at the end of a change that did not happen: `here` when it says this change, else the
// bytes it had. `a` holds it; a hold of nothing means no old folder.
bool Places::Unmark(pm::Lock& a, const std::wstring& from, const std::wstring& to, const std::string& before) {
    if (!a.Held()) return true;
    const pm::Mark was = pm::Parse(before);
    if (was.says == pm::Says::Moved && Same(was.folder, to)) {
        const mv::Listing files = List(from);
        if (!files.ok || !files.files.empty()) return Put(a, pm::Mark{pm::Says::Here, {}});
        state_.personal.clear();
        state_.trouble = Trouble::FilesMoved;
        state_.folder = from;
        return true;
    }
    std::string now;
    return a.ReadBytes(now) && (now == before || PutBytes(a, before));
}

}  // namespace coop::data_place
