// coop/player/player_profile_world.cpp -- see player_profile_world.h.

#include "player_profile_world.h"
#include "player_profile_files.h"  // co-located: what a profile file is

#include "ue_wrap/core/log.h"

#include <filesystem>

namespace coop::player_profile_store::world {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

// A try that failed is made again after this long.
constexpr auto kRetryAfter = std::chrono::seconds(2);

// Whether the folder of `slot` holds a profile.
bool HoldsProfiles(const sets::Slots& at, const std::wstring& slot) {
    const fs::path dir = sets::Dir(at, slot);
    if (dir.empty()) return false;
    std::vector<fs::path> found;
    files::ProfileFilesIn(dir, found);  // a listing cut short still names files that are there
    for (const fs::path& file : found)
        if (files::IsProfile(file)) return true;
    return false;
}

}  // namespace

void World::Enter(uint32_t serial, const std::wstring& loaded) {
    // The set of the world before is left to its records: this run did not store it.
    if (followOwed_ && followHasSet_) lost_ = true;
    serial_ = serial;
    loaded_ = loaded;
    last_ = loaded;
    setSlot_.clear();
    resolved_ = false;
    tried_ = false;
    followOwed_ = false;
    followHasSet_ = false;
    nextTry_ = {};
    mine_.clear();
    news_.clear();
    if (!loaded.empty()) owed_.Adopt(loaded, serial);  // what is owed to the loaded file is this world's
}

bool World::IsMine(const std::wstring& slot) const {
    for (const std::wstring& one : mine_)
        if (sets::SameSlot(one, slot)) return true;
    return false;
}

void World::AddMine(const std::wstring& slot) {
    if (!IsMine(slot)) mine_.push_back(slot);
}

// The name's folder is no longer this world's own: its namesakes are moved aside, not replaced, from here on.
void World::DropMine(const std::wstring& slot) {
    for (auto it = mine_.begin(); it != mine_.end();) {
        if (sets::SameSlot(*it, slot)) it = mine_.erase(it);
        else ++it;
    }
}

bool World::Ready(const sets::Slots& at, bool now) {
    if (resolved_) return true;
    const Clock::time_point t = Clock::now();
    if (!now && tried_ && t < nextTry_) return false;
    const bool again = tried_;
    tried_ = true;
    nextTry_ = t + kRetryAfter;
    if (!loaded_.empty()) {
        sets::Slots asked = at;
        asked.quiet = at.quiet || again;
        const sets::Resolved done = sets::Resolve(asked, loaded_);
        if (done == sets::Resolved::Failed) {
            if (!again)
                UE_LOGW("player_profile: the stored inventories of the save '%s' are not reachable yet -- nothing is "
                        "read or written for it, tried again", ue_wrap::log::Text(loaded_).c_str());
            return false;
        }
        if (done == sets::Resolved::Ready) {
            setSlot_ = loaded_;
            AddMine(loaded_);
            news_ = sets::Untold(at, loaded_);
        }
    }
    resolved_ = true;
    return true;
}

// The set goes where the world was saved (sets::Bring), and stands there from then on. Two names: `written` is the file
// last written, setSlot_ moves to it only when the whole set is there.
bool World::Follow(const sets::Slots& at, const std::wstring& written) {
    if (!sets::SameSlot(written, setSlot_)) {
        if (!sets::Bring(at, setSlot_, written, sets::How::Follow, IsMine(written))) {
            followOwed_ = true;
            return false;
        }
        setSlot_ = written;
        AddMine(written);
    }
    followOwed_ = false;
    return true;
}

// What the host has to be told of storing, after a save or a try: once when a run of failures begins, once when nothing is
// owed any more and all of it was written.
void World::Settle() {
    const bool owing = !owed_.Empty() || (followOwed_ && followHasSet_);
    if (owing && !failing_) {
        failing_ = true;
        storage_ = Storage::NotStored;
    } else if (!owing && failing_) {
        failing_ = false;
        storage_ = lost_ ? Storage::Quiet : Storage::Stored;
        lost_ = false;
    }
}

void World::Retry(const sets::Slots& at, bool ours) {
    nextOwedTry_ = Clock::now() + kRetryAfter;
    sets::Slots quiet = at;
    quiet.quiet = true;
    if (ours && followOwed_ && resolved_) Follow(quiet, last_);
    if (!owed_.Empty()) {
        owed::Now now;
        now.lockScope = lockScope_;
        if (ours) {
            now.live = last_;
            now.ready = resolved_ && !followOwed_;
        }
        if (owed_.Retry(quiet, now).ended) lost_ = true;
    }
    Settle();
}

bool World::Due(bool ours) const {
    if (!Pending() && failing_) return true;  // what was owed ended without a try
    const bool unresolved = ours && !resolved_;
    if (!unresolved && !Pending()) return false;
    const Clock::time_point t = Clock::now();
    return (unresolved && (!tried_ || t >= nextTry_)) || (Pending() && t >= nextOwedTry_);
}

void World::Tick(const sets::Slots& at, bool ours) {
    if (ours && !resolved_) Ready(at, false);
    if (!Pending()) {
        if (failing_) Settle();  // what was owed ended without a try: a new save took its name, or its world is gone
        return;
    }
    if (Clock::now() >= nextOwedTry_) Retry(at, ours);
}

size_t World::Cut(const sets::Slots& at, const std::wstring& written, std::vector<Frozen> cuts) {
    const bool ready = Ready(at, true);  // before the name moves: the set to make sure of is the loaded slot's
    const std::wstring previous = last_;
    last_ = written;

    if (const size_t ended = owed_.Claim(written, serial_)) {
        lost_ = true;
        UE_LOGW("player_profile: the save '%s' is written by another world -- %zu profile(s) an earlier one owed it are "
                "given up", ue_wrap::log::Text(written).c_str(), ended);
    }
    for (Frozen& one : cuts) owed_.Freeze(written, serial_, one.guid, std::move(one.blob), std::move(one.nick));
    if (!previous.empty()) owed_.Carry(previous, written, serial_);

    size_t done = 0;
    if (!ready) {
        sets::MarkBehind(at, loaded_, written);
        followOwed_ = true;  // the set goes there once it is resolved
        followHasSet_ = HoldsProfiles(at, loaded_);
        nextOwedTry_ = Clock::now() + kRetryAfter;
    } else if (!Follow(at, written)) {
        followHasSet_ = HoldsProfiles(at, setSlot_);
        nextOwedTry_ = Clock::now() + kRetryAfter;
    } else {
        // The folder's record stands beside every counted save, one with nothing to cut among them; profiles go under a
        // new id, so no state of the folder passes for the one before.
        const bool due = owed_.Owes(written);
        if (due) done = owed_.Drain(at, written);
        const bool recorded = due ? !owed_.Owes(written) : sets::BeginCut(at, setSlot_, false);
        if (recorded || done) AddMine(setSlot_);
        if (!recorded) {
            nextOwedTry_ = Clock::now() + kRetryAfter;
            if (!sets::Dir(at, setSlot_).empty())
                UE_LOGW("player_profile: the profile directory of '%s' could not be written whole%s",
                        ue_wrap::log::Text(setSlot_).c_str(), due ? " -- what is owed there is tried again" : "");
        }
    }
    Settle();
    return done;
}

size_t World::Forget(const sets::Slots& at, const std::wstring& slot) {
    if (const size_t ended = owed_.Forget(slot)) {
        lost_ = true;
        UE_LOGW("player_profile: the save '%s' is new -- %zu profile(s) a deleted save of the name was owed are given up",
                ue_wrap::log::Text(slot).c_str(), ended);
    }
    const size_t moved = sets::Forget(at, slot);
    DropMine(slot);
    return moved;
}

void World::Duplicate(const sets::Slots& at, const std::wstring& from, const std::wstring& to) {
    DropMine(to);
    if (!sets::Duplicate(at, from, to))
        UE_LOGW("player_profile: the stored inventories of the save '%s' did not go beside its copy '%s'",
                ue_wrap::log::Text(from).c_str(), ue_wrap::log::Text(to).c_str());
}

Storage World::TakeStorageNews() {
    const Storage news = storage_;
    storage_ = Storage::Quiet;
    return news;
}

bool World::TakeAdoptionNews(const sets::Slots& at, std::wstring& from) {
    if (news_.empty()) return false;
    from = std::move(news_);
    news_.clear();
    sets::Told(at, setSlot_);
    sets::Told(at, loaded_);
    return true;
}

}  // namespace coop::player_profile_store::world
