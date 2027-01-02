// coop/player/player_profile_world.cpp -- see player_profile_world.h.

#include "player_profile_world.h"
#include "player_profile_files.h"   // co-located: what a profile file is
#include "player_profile_record.h"  // co-located: what a folder says about itself

#include "coop/session/player_handshake.h"  // IsValidGuid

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
    if (followOwed_ && followHasSet_) {
        lost_ = true;
        UE_LOGW("player_profile: another world is loaded before the stored inventories reached the save '%s' -- left as "
                "its folder says", ue_wrap::log::Text(last_).c_str());
    }
    serial_ = serial;
    loaded_ = loaded;
    last_ = loaded;
    setSlot_.clear();
    heldBack_.clear();
    resolved_ = false;
    tried_ = false;
    followOwed_ = false;
    followHasSet_ = false;
    nextTry_ = {};
    mine_.clear();
    news_.clear();
    if (!loaded.empty()) owed_.Adopt(loaded, serial);  // what is owed to the loaded file is this world's
}

std::string World::CutOf(const std::wstring& slot) const {
    for (const Mine& one : mine_)
        if (sets::SameSlot(one.slot, slot)) return one.cut;
    return {};
}

bool World::Vouches(const sets::Slots& at, const std::wstring& slot) const {
    const std::string cut = CutOf(slot);
    if (cut.empty()) return false;
    const record::Folder folder = record::Look(sets::Dir(at, slot), at.quiet);
    return folder.kind == record::Kind::Whole && folder.record.cut == cut;
}

void World::Vouch(const sets::Slots& at, const std::wstring& slot) {
    DropMine(slot);
    const record::Folder folder = record::Look(sets::Dir(at, slot), at.quiet);
    if (folder.kind == record::Kind::Whole) mine_.push_back(Mine{slot, folder.record.cut});
}

// The name's folder is no longer this world's own: its namesakes are moved aside, not replaced, from here on.
void World::DropMine(const std::wstring& slot) {
    for (auto it = mine_.begin(); it != mine_.end();) {
        if (sets::SameSlot(it->slot, slot)) it = mine_.erase(it);
        else ++it;
    }
}

std::pair<Why, bool> World::HoldBack(const std::string& guid, Why why) {
    const auto [held, first] = heldBack_.emplace(guid, why);
    return {held->second, first};
}

std::optional<Why> World::HeldBack(const std::string& guid) const {
    const auto held = heldBack_.find(guid);
    if (held == heldBack_.end()) return std::nullopt;
    return held->second;
}

fs::path World::FilePath(const sets::Slots& at, const std::string& guid) const {
    // Defence in depth (the wire boundary already validates): only a GUID of exactly 32 hex characters becomes a path
    // component; for any other the path is empty and every write a no-op.
    if (!coop::player_handshake::IsValidGuid(guid) || !resolved_) return {};
    const fs::path dir = sets::Dir(at, setSlot_);
    if (dir.empty()) return {};
    return dir / (std::wstring(guid.begin(), guid.end()) + L".json");
}

Found World::Get(const sets::Slots& at, bool ours, const std::string& guid, const std::vector<uint8_t>* held,
                 std::vector<uint8_t>& out, std::optional<std::string>* money) {
    if (money) money->reset();
    if (heldBack_.count(guid)) return Found::HeldBack;
    if (held) {
        out = *held;
        return Found::Yes;
    }
    if (!ours) return Found::Absent;  // a mirror of another's world has no set here
    if (const std::vector<uint8_t>* const owedBytes = Owed(guid)) {  // newer than its file
        out = *owedBytes;
        if (const std::optional<std::string>* const owed = money ? OwedMoney(guid) : nullptr) *money = *owed;
        return Found::Yes;
    }
    if (!resolved_ && !Ready(at, false)) return Found::Busy;
    const fs::path file = FilePath(at, guid);
    fs::path from;
    switch (files::ReadProfile(file, out, &from, money)) {
    case files::Read::Ok:
        if (from != file)
            UE_LOGW("player_profile: recovered guid=%s inventory from .bak (the primary is bad or gone)", guid.c_str());
        return Found::Yes;
    case files::Read::CannotOpen: return Found::Busy;
    case files::Read::Bad: return Found::Unreadable;
    case files::Read::Absent: break;
    }
    return Found::Absent;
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
        // A save of this name whose folder could not be marked yet: it is not read before it says so.
        if (!owed_.WriteMark(asked, loaded_)) return false;
        const sets::Resolved done = sets::Resolve(asked, loaded_);
        if (done == sets::Resolved::Failed) {
            if (!again)
                UE_LOGW("player_profile: the stored inventories of the save '%s' are not reachable yet -- nothing is "
                        "read or written for it, tried again", ue_wrap::log::Text(loaded_).c_str());
            return false;
        }
        if (done == sets::Resolved::Ready) {
            setSlot_ = loaded_;
            sets::BeginCut(asked, loaded_, /*writesProfiles=*/false);  // an older build's folder gets its record
            Vouch(asked, loaded_);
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
        if (!sets::Bring(at, setSlot_, written, sets::How::Follow, CutOf(written))) {
            followOwed_ = true;
            Mark(at, setSlot_, written);
            return false;
        }
        setSlot_ = written;
        Vouch(at, written);
    }
    owed_.Unmark(written);
    followOwed_ = false;
    return true;
}

// Wherever the set stops short of a written name, that folder must not stay whole with an older set: a guest would get
// back what has since gone into the world. A source whose own line is still owed passes that line on.
void World::Mark(const sets::Slots& at, const std::wstring& source, const std::wstring& written) {
    const record::Record* const owedLine = owed_.MarkOf(source);
    Say(at, written, owedLine ? *owedLine : sets::LineFor(at, source), source);
}

// By value: the line may be one the book holds, which the book's own change would move.
void World::Say(const sets::Slots& at, const std::wstring& written, record::Record line, const std::wstring& source) {
    if (sets::Mark(at, written, line, source)) {
        owed_.Unmark(written);
        return;
    }
    owed_.Mark(written, line, source);
    if (!at.quiet)
        UE_LOGW("player_profile: the folder of the save '%s' could not be marked as not holding its set -- tried again",
                ue_wrap::log::Text(written).c_str());
}

void World::Release(const sets::Slots& at, const std::wstring& slot) {
    DropMine(slot);
    if (sets::SameSlot(slot, resolved_ ? setSlot_ : loaded_)) {
        // This world's set stood there, reached or not yet. From here on it is another world's: no later save brings
        // anything from it, and the next one gets what it cuts and no more.
        if (followHasSet_ || HoldsProfiles(at, slot)) {
            lost_ = true;
            UE_LOGW("player_profile: the save '%s' holds another world from here -- the stored inventories that stood "
                    "beside it are kept in a '%s.kept-' folder, and this world goes on without them",
                    ue_wrap::log::Text(slot).c_str(), ue_wrap::log::Text(slot).c_str());
        }
        if (!resolved_) loaded_.clear();
        setSlot_.clear();
        followOwed_ = false;  // it would have started there
        followHasSet_ = false;
        return;
    }
    // A follow that goes there would carry this world's set into the other's folder.
    if (!followOwed_ || !sets::SameSlot(slot, last_)) return;
    if (followHasSet_) lost_ = true;
    UE_LOGW("player_profile: the save '%s' holds another world from here -- the stored inventories no longer go to '%s' "
            "until this world's next save", ue_wrap::log::Text(slot).c_str(), ue_wrap::log::Text(last_).c_str());
    followOwed_ = false;
    followHasSet_ = false;
}

// What the host has to be told of storing, after a save or a try: once when a run of failures begins, once when nothing is
// owed any more and all of it was written.
void World::Settle() {
    const bool owing = owed_.Owing() || (followOwed_ && followHasSet_);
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
            now.ready = resolved_ && !followOwed_ && sets::SameSlot(setSlot_, last_);
        }
        // A write of ours gives a folder a new id: what was this world's before the write stays so after it.
        std::vector<std::wstring> own;
        for (const Mine& one : mine_)
            if (Vouches(quiet, one.slot)) own.push_back(one.slot);
        if (owed_.Retry(quiet, now).ended) lost_ = true;
        for (const std::wstring& slot : own) Vouch(quiet, slot);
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
    // Under another name than the last, the set and what is carried bring the newer state: bytes still owed here from an
    // earlier save of this world would be written over it. A line owed to the folder stays until the folder says what is
    // true (a follow, or the line written), or the name goes to another world.
    if (!sets::SameSlot(previous, written)) {
        if (const size_t stale = owed_.Drop(written))
            UE_LOGI("player_profile: %zu profile(s) still owed to the save '%s' give way to the newer ones its set brings",
                    stale, ue_wrap::log::Text(written).c_str());
    }
    for (Frozen& one : cuts)
        owed_.Freeze(written, serial_, one.guid, std::move(one.blob), std::move(one.nick), std::move(one.money));
    if (!previous.empty()) owed_.Carry(previous, written, serial_);

    size_t done = 0;
    if (!ready) {
        if (!sets::SameSlot(loaded_, written)) Mark(at, loaded_, written);
        followOwed_ = true;  // the set goes there once it is resolved
        followHasSet_ = HoldsProfiles(at, loaded_);
        nextOwedTry_ = Clock::now() + kRetryAfter;
    } else if (!Follow(at, written)) {
        followHasSet_ = HoldsProfiles(at, setSlot_);
        nextOwedTry_ = Clock::now() + kRetryAfter;
    } else {
        // The folder's record stands beside every counted save, one with nothing to cut among them; profiles go under a
        // new id, so no state of the folder passes for the one before.
        const bool own = Vouches(at, setSlot_);  // a folder another has written since is not taken back by writing into it
        const bool due = owed_.Owes(written);
        if (due) done = owed_.Drain(at, written);
        const bool recorded = due ? !owed_.Owes(written) : sets::BeginCut(at, setSlot_, false);
        if (own) Vouch(at, setSlot_);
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
    Release(at, slot);  // before the folder is cleared: it looks at what stood there
    const size_t moved = sets::Forget(at, slot);
    return moved;
}

void World::Duplicate(const sets::Slots& at, const std::wstring& from, const std::wstring& to, bool ours) {
    // The copy is another save than a deleted one of its name.
    if (const size_t ended = owed_.Forget(to)) {
        lost_ = true;
        UE_LOGW("player_profile: the save '%s' is a new copy -- %zu profile(s) a deleted save of the name was owed are "
                "given up", ue_wrap::log::Text(to).c_str(), ended);
    }
    Release(at, to);
    Retry(at, ours);  // what the source is owed is written before the copy is made
    // The source's folder does not say yet that it is behind, or its set did not go. The copy's folder may still hold the
    // set of a deleted save of its name, which is nobody's: it says that its set is the source's, and the next load of the
    // copy resolves that.
    if (owed_.MarkOf(from) || !sets::Duplicate(at, from, to)) {
        Mark(at, from, to);
        UE_LOGW("player_profile: the stored inventories of the save '%s' did not go beside its copy '%s'",
                ue_wrap::log::Text(from).c_str(), ue_wrap::log::Text(to).c_str());
    }
    owed_.Share(from, to);  // what still has not landed: the copy never holds an older state than its source
    Settle();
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
