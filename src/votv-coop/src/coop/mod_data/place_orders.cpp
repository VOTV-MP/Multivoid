// coop/mod_data/place_orders.cpp -- the player's orders of places.h: each only writes the record, for a later
// start to act on. A second order of a group replaces the first and says so.

#include "places.h"

#include "coop/mod_data/place_move.h"

#include <utility>

namespace coop::data_place {

namespace pm = coop::place_mark;
namespace mv = coop::place_move;
namespace rec = coop::place_record;

namespace {

std::wstring Trimmed(std::wstring path) {
    for (wchar_t& c : path)
        if (c == L'/') c = L'\\';
    while (path.size() > 3 && path.back() == L'\\') path.pop_back();
    return path;
}

}  // namespace

// An order drops the old folder that a commit left to be tidied. While the folder in force still says
// "taking", `leaving` is what tells it is ours, so it is made to say `here` first or `leaving` stays.
void Places::DropLeaving(rec::Row& row) {
    if (row.leaving.empty()) return;
    pm::Mark mark;
    if (!state_.personal.empty() && pm::Peek(state_.personal, mark) && mark.says == pm::Says::Taking &&
        !(standing_.Held() && standing_.How() == pm::Hold::Own && Put(standing_, pm::Mark{pm::Says::Here, {}})))
        return;
    row.leaving.clear();
}

mv::Look Places::LookAt(const std::wstring& folder) const {
    const std::wstring to = Trimmed(folder);
    // A text that is no folder of this PC reaches no file call; the mod's own is one wherever the game lies.
    if (!IsMod(to) && place_rules::CheckForm(to) != place_rules::Refusal::None) {
        mv::Look no;
        no.ok = false;
        return no;
    }
    return mv::LookAt(to, env_.user, env_.anothers);
}

std::wstring Places::LeavingDownloaded() const {
    const std::lock_guard<std::mutex> one(orders_);
    return leavingDownloaded_;
}

void Places::Keep(const rec::Row& row) {
    ordered_ = {};
    if (row.personalChange) ordered_.personal = Resolve(row.personalChange->to);
    if (row.downloadedChange) ordered_.downloaded = Resolve(*row.downloadedChange);
}

Ordered Places::Pending() const {
    const std::lock_guard<std::mutex> one(orders_);
    return ordered_;
}

Answer Places::ChangePersonal(const std::wstring& asked, rec::How how) {
    const std::lock_guard<std::mutex> one(orders_);
    Answer answer;
    if (env_.modDir.empty()) return answer;
    std::wstring to = how == rec::How::Start ? env_.modDir : Trimmed(asked);
    if (IsMod(to)) {
        to = env_.modDir;  // the mod's own folder is always a choice
    } else {
        answer.refusal = place_rules::Check(to, env_.around).refusal;
        if (answer.refusal != place_rules::Refusal::None) return answer;
    }
    if (how == rec::How::Bring && state_.personal.empty()) return answer;  // there is nothing to bring from

    const rec::Mutex mutex(env_.mutex.c_str(), env_.orderWaitMs);
    if (!mutex.held()) return answer;
    rec::Row row = rec::Read(env_.at).row.value_or(rec::Row{});
    const std::wstring from = Resolve(row.personal);
    // A folder's files cannot be moved into their own trees, nor around them.
    if (how != rec::How::Start && !Same(from, to) && (mv::InTrees(to, from) || mv::InTrees(from, to))) {
        answer.refusal = place_rules::Refusal::InsideFiles;
        return answer;
    }
    if (row.personalChange) {
        // `start` marks no folder.
        const std::wstring old = Resolve(row.personalChange->to);
        if (row.personalChange->how != rec::How::Start) Voided(row, Unmark(from, old), from, old);
        answer.replaced = true;
        row.personalChange.reset();
    }
    DropLeaving(row);
    // With no folder in force, `use` of the row's own folder is how it is taken again.
    if (how == rec::How::Start || !Same(from, to) || (how == rec::How::Use && state_.personal.empty())) {
        rec::Change change{Word(to), how, false};
        if (how == rec::How::Use) change.key = mv::LookAt(to, env_.user, env_.anothers).key;
        row.personalChange = std::move(change);
    }
    answer.taken = May() && rec::Write(env_.at, &row, true, env_.flush) == rec::Written::Done;
    if (answer.taken) Keep(row);
    return answer;
}

Answer Places::ChangeDownloaded(const std::wstring& asked) {
    const std::lock_guard<std::mutex> one(orders_);
    Answer answer;
    if (env_.modDir.empty()) return answer;
    std::wstring to = Trimmed(asked);
    if (IsMod(to)) {
        to = env_.modDir;
    } else {
        answer.refusal = place_rules::Check(to, env_.around).refusal;
        if (answer.refusal != place_rules::Refusal::None) return answer;
    }
    const rec::Mutex mutex(env_.mutex.c_str(), env_.orderWaitMs);
    if (!mutex.held()) return answer;
    const rec::Reading reading = rec::Read(env_.at);
    if (reading.status == rec::Status::BadRow) return answer;  // a rewrite would drop the bad value
    rec::Row row = reading.row.value_or(rec::Row{});
    answer.replaced = row.downloadedChange.has_value();
    row.downloadedChange.reset();
    if (!Same(Resolve(row.downloaded), to)) row.downloadedChange = Word(to);
    answer.taken = May() && rec::Write(env_.at, &row, true, env_.flush) == rec::Written::Done;
    if (answer.taken) Keep(row);
    return answer;
}

Answer Places::CancelChange(Group group) {
    const std::lock_guard<std::mutex> one(orders_);
    Answer answer;
    const rec::Mutex mutex(env_.mutex.c_str(), env_.orderWaitMs);
    if (!mutex.held()) return answer;
    const rec::Reading reading = rec::Read(env_.at);
    if (reading.status != rec::Status::Ok || !reading.row) return answer;
    rec::Row row = *reading.row;
    if (group == Group::Personal) {
        if (!row.personalChange) return answer;
        const std::wstring from = Resolve(row.personal), old = Resolve(row.personalChange->to);
        if (row.personalChange->how != rec::How::Start) Voided(row, Unmark(from, old), from, old);
        row.personalChange.reset();
        DropLeaving(row);
    } else {
        if (!row.downloadedChange) return answer;
        row.downloadedChange.reset();
    }
    answer.taken = May() && rec::Write(env_.at, &row, false, env_.flush) == rec::Written::Done;
    if (answer.taken) Keep(row);
    return answer;
}

void Places::LeftDownloaded() {
    const std::lock_guard<std::mutex> one(orders_);
    leavingDownloaded_.clear();
    const rec::Mutex mutex(env_.mutex.c_str(), env_.orderWaitMs);
    if (!mutex.held()) return;
    const rec::Reading reading = rec::Read(env_.at);
    if (reading.status != rec::Status::Ok || !reading.row || reading.row->leavingDownloaded.empty()) return;
    rec::Row row = *reading.row;
    row.leavingDownloaded.clear();
    if (May()) rec::Write(env_.at, &row, false, env_.flush);
}

}  // namespace coop::data_place
