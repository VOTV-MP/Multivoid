// coop/mod_data/place_start.cpp -- the start of the player's folders: steps 1, 2, 3 and 5 of places.h, and the
// gate every write passes. Step 4 is place_change.cpp's.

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

bool Places::May() {
    if (died_) return false;
    if (env_.beforeWrite) env_.beforeWrite();
    if (env_.stopAfter >= 0 && writes_ >= env_.stopAfter) {
        died_ = true;
        return false;
    }
    ++writes_;
    return writes_ != env_.failAt && writes_ != env_.failAlso;
}

bool Places::Put(pm::Lock& lock, const pm::Mark& mark) { return May() && lock.Write(mark, env_.flush); }

bool Places::PutBytes(pm::Lock& lock, const std::string& bytes) { return May() && lock.WriteBytes(bytes, env_.flush); }

bool Places::SaveRow() { return May() && rec::Write(env_.at, &row_, false, env_.flush) == rec::Written::Done; }

mv::Listing Places::List(const std::wstring& folder) const { return mv::List(folder, env_.user, env_.anothers); }

bool Places::MoveAside(const std::wstring& folder, const std::vector<mv::File>& files, std::wstring& failed) {
    if (files.empty()) return true;
    const std::wstring aside = mv::AsideFolder(folder);
    for (const mv::File& f : files) {
        const std::wstring from = mv::Join(folder, f.rel), to = mv::Join(aside, f.rel);
        const bool may = May();
        if (may && mv::MakeFolders(to.substr(0, to.find_last_of(L'\\')), nullptr) &&
            ::MoveFileExW(from.c_str(), to.c_str(), 0))
            continue;
        failed = from;
        const DWORD e = ::GetLastError();
        if (may)
            UE_LOGW("data_place: %s was not moved to %s (error %lu)", ForLog(from).c_str(), ForLog(to).c_str(), e);
        return false;
    }
    return true;
}

bool Places::Same(const std::wstring& a, const std::wstring& b) const {
    const std::wstring x = place_rules::Canonical(a);
    return !x.empty() && x == place_rules::Canonical(b);
}

bool Places::IsMod(const std::wstring& folder) const { return Same(folder, env_.modDir); }

std::wstring Places::Resolve(const std::wstring& value) const {
    return value.empty() || value == rec::kModWord ? env_.modDir : value;
}

std::wstring Places::Word(const std::wstring& folder) const {
    return IsMod(folder) ? std::wstring(rec::kModWord) : folder;
}

const State& Places::Start() {
    if (started_) return state_;
    started_ = true;
    if (env_.modDir.empty()) return state_;  // no data folder: nothing of the player's is read or written

    const rec::Mutex mutex(env_.mutex.c_str(), env_.startWaitMs);
    const rec::Reading reading = rec::Read(env_.at);
    record_ = reading.status;
    row_ = reading.row.value_or(rec::Row{});
    if (!mutex.held()) {
        state_.trouble = Trouble::Busy;
        const std::wstring downloaded = Resolve(row_.downloaded);
        if (IsMod(downloaded) || mv::IsFolder(downloaded)) state_.downloaded = downloaded;
    } else {
        if (record_ == rec::Status::BadRecord || record_ == rec::Status::BadRow) {
            state_.trouble = record_ == rec::Status::BadRecord ? Trouble::BadRecord : Trouble::BadRow;
            state_.folder = env_.at.file;
            UE_LOGW("data_place: the record %s: %s", ForLog(env_.at.file).c_str(), reading.why.c_str());
        }
        if (record_ != rec::Status::BadRow) Stand();
        if (!row_.leaving.empty() && !state_.personal.empty()) FinishLeaving();
        if (row_.personalChange && state_.trouble != Trouble::Busy) Change();
        Downloaded(reading.otherDownloads);
        KeepStanding();
    }
    Keep(row_);
    if (state_.waits && ordered_.personal) state_.waitsFor = *ordered_.personal;
    if (state_.trouble == Trouble::None) {
        UE_LOGI("data_place: your files are in %s, downloads in %s%s", ForLog(state_.personal).c_str(),
                ForLog(state_.downloaded).c_str(), state_.waits ? "; a change waits" : "");
    } else {
        UE_LOGW("data_place: your files are in %s, downloads in %s -- %s (%s)%s", ForLog(state_.personal).c_str(),
                ForLog(state_.downloaded).c_str(), Named(state_.trouble), ForLog(state_.folder).c_str(),
                state_.waits ? "; a change waits" : "");
    }
    return state_;
}

void Places::Stand() {
    const bool mod = row_.personal.empty() || IsMod(Resolve(row_.personal));
    const std::wstring folder = mod ? env_.modDir : row_.personal;
    const auto refuse = [&](Trouble trouble) {
        standing_.Release();
        state_.trouble = trouble;
        state_.folder = folder;
    };
    if (pm::StandOn(standing_, folder, mod) == pm::Stand::Busy) return refuse(Trouble::Busy);

    pm::Mark mark;
    unsigned long error = 0;
    const bool read = standing_.Held() ? standing_.Read(mark) : pm::Peek(folder, mark, &error);
    // The mod's folder with no mark is the fresh one; anything else that does not read may hide a "moved".
    if (!read && !(mod && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)))
        return refuse(Trouble::OutOfReach);
    if (!mod && mark.says == pm::Says::Nothing) return refuse(Trouble::OutOfReach);

    const bool stale = IsUndone(folder, mark);
    // A record of a void mark that the folder no longer bears out is spent.
    if (!stale && row_.undone && Same(folder, Resolve(row_.undone->folder))) {
        row_.undone.reset();
        SaveRow();
    }
    // A change of this install that was cut and waits leaves the old folder in force.
    const bool ordered = mark.says == pm::Says::Moved && row_.personalChange &&
                         Same(mark.folder, Resolve(row_.personalChange->to));
    if (mark.says == pm::Says::Moved && !ordered) {
        // So does one that did not happen while the folder could not be asked, if it still holds files.
        if (!stale) return refuse(Trouble::FilesMoved);
        const mv::Listing files = List(folder);
        if (files.ok && files.files.empty()) return refuse(Trouble::FilesMoved);
    }
    const bool owns = standing_.Held() && standing_.How() == pm::Hold::Own;
    if (stale && !ordered && owns && Put(standing_, pm::Mark{pm::Says::Here, {}})) {
        row_.undone.reset();
        SaveRow();
    }
    if (mark.says == pm::Says::Taking) {
        // Ours only past the commit: the row names this folder and still holds the very folder the mark names.
        // Without it, another install's row naming this folder would take a half-brought copy for its own.
        if (row_.personalChange || row_.leaving.empty() || !Same(Resolve(row_.leaving), mark.folder))
            return refuse(Trouble::FilesMoved);
        if (owns) Put(standing_, pm::Mark{pm::Says::Here, {}});  // logged when it fails; a later start writes it
    } else if (mod && mark.says == pm::Says::Nothing && owns) {
        std::string bytes;
        if (standing_.ReadBytes(bytes) && bytes.empty()) Put(standing_, pm::Mark{pm::Says::Here, {}});
    }
    state_.personal = folder;
}

void Places::FinishLeaving() {
    const std::wstring old = Resolve(row_.leaving);
    if (!Same(old, state_.personal)) {
        pm::Mark current;
        // While the new folder still says "taking", the row's `leaving` is what tells it is ours.
        if (pm::Peek(state_.personal, current) && current.says == pm::Says::Taking) return;
        pm::Lock lock;
        const pm::Got got = lock.Take(old, pm::Hold::Alone, false);
        if (got != pm::Got::Held && got != pm::Got::Absent) return;  // in use, or not to be judged: next start
        if (got == pm::Got::Held) {
            pm::Mark mark;
            if (!lock.Read(mark)) return;
            if (mark.says == pm::Says::Moved && Same(mark.folder, state_.personal)) {
                const mv::Listing files = List(old);
                std::wstring failed = files.failed;
                if (!files.ok || !MoveAside(old, files.files, failed)) {
                    UE_LOGW("data_place: the old files in %s stay for a later start (%s)", ForLog(old).c_str(),
                            ForLog(failed).c_str());
                    return;
                }
            }
        }
    }
    row_.leaving.clear();
    SaveRow();
}

void Places::Downloaded(const std::vector<std::wstring>& others) {
    std::wstring current = Resolve(row_.downloaded);
    // A bad row is not rewritten by a start: the rewrite would drop the value that stops the player.
    const bool mayWrite = record_ != rec::Status::BadRow;
    if (row_.downloadedChange && mayWrite) {
        const std::wstring to = Resolve(*row_.downloadedChange);
        const rec::Row before = row_;
        if (!Same(to, current)) {
            if (!IsMod(to) && !mv::IsFolder(to) && mv::DriveThere(to) && May() && !mv::MakeFolders(to, nullptr)) {
                const DWORD e = ::GetLastError();
                UE_LOGW("data_place: the folder %s could not be made (error %lu)", ForLog(to).c_str(), e);
            }
            row_.leavingDownloaded = Word(current);
            row_.downloaded = IsMod(to) ? std::wstring() : to;
        }
        row_.downloadedChange.reset();
        if (SaveRow()) current = Resolve(row_.downloaded);
        else row_ = before;
    }
    if (!row_.leavingDownloaded.empty() && mayWrite) {
        const std::wstring old = Resolve(row_.leavingDownloaded);
        bool kept = Same(old, current);
        for (const std::wstring& other : others) kept = kept || Same(old, other);
        if (kept) {  // still somebody's cache: nothing of it is emptied
            row_.leavingDownloaded.clear();
            SaveRow();
        } else if (mv::IsFolder(old)) {
            leavingDownloaded_ = old;
        }
    }
    if (IsMod(current) || mv::IsFolder(current)) state_.downloaded = current;
}

void Places::KeepStanding() {
    if (state_.personal.empty()) {
        standing_.Release();
        return;
    }
    if (standing_.Held()) return;  // only a change lets go of the mark, and it releases it first
    if (pm::StandOn(standing_, state_.personal, IsMod(state_.personal)) != pm::Stand::Busy) return;
    state_.trouble = Trouble::Busy;
    state_.folder = state_.personal;
    state_.personal.clear();
}

}  // namespace coop::data_place
