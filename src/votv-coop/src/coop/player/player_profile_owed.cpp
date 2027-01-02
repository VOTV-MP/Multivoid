// coop/player/player_profile_owed.cpp -- see player_profile_owed.h.

#include "player_profile_owed.h"
#include "player_profile_files.h"  // co-located: how a profile is written

#include "coop/player/player_profile_types.h"  // kPaidAwardsId, the save record's id
#include "coop/save/slot_lock.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <filesystem>
#include <utility>

namespace coop::player_profile_store::owed {

namespace fs = std::filesystem;

Book::Slot* Book::At(const std::wstring& slot) {
    for (Slot& s : slots_)
        if (sets::SameSlot(s.name, slot)) return &s;
    return nullptr;
}

const Book::Slot* Book::At(const std::wstring& slot) const {
    for (const Slot& s : slots_)
        if (sets::SameSlot(s.name, slot)) return &s;
    return nullptr;
}

Book::Slot& Book::Named(const std::wstring& slot) {
    if (Slot* const s = At(slot)) return *s;
    slots_.push_back(Slot{slot});
    return slots_.back();
}

void Book::Set(const std::wstring& slot, Entry entry) {
    Slot* const s = &Named(slot);
    for (Entry& e : s->entries) {
        if (e.guid != entry.guid) continue;
        e = std::move(entry);
        return;
    }
    s->entries.push_back(std::move(entry));
}

void Book::Prune() {
    slots_.erase(std::remove_if(slots_.begin(), slots_.end(),
                                [](const Slot& s) { return s.entries.empty() && !s.marked; }),
                 slots_.end());
}

void Book::Freeze(const std::wstring& slot, uint32_t serial, const std::string& guid, std::vector<uint8_t> blob,
                  std::string nick, std::optional<std::string> money) {
    Set(slot, Entry{guid, std::move(blob), std::move(nick), serial, ++order_, std::move(money)});
}

size_t Book::Profiles(const Slot& slot) {
    size_t n = 0;
    for (const Entry& e : slot.entries)
        if (e.guid != kPaidAwardsId) ++n;
    return n;
}

size_t Book::Claim(const std::wstring& slot, uint32_t serial) {
    Slot* const s = At(slot);
    if (!s) return 0;
    const size_t before = Profiles(*s);
    s->entries.erase(std::remove_if(s->entries.begin(), s->entries.end(),
                                    [serial](const Entry& e) { return e.serial != serial; }),
                     s->entries.end());
    const size_t ended = before - Profiles(*s);
    Prune();
    return ended;
}

void Book::Adopt(const std::wstring& slot, uint32_t serial) {
    if (Slot* const s = At(slot))
        for (Entry& e : s->entries) e.serial = serial;
}

void Book::Carry(const std::wstring& from, const std::wstring& to, uint32_t serial) {
    if (sets::SameSlot(from, to)) return;
    const Slot* const source = At(from);
    if (!source) return;
    std::vector<Entry> carried;  // copied first: Set may move the slots
    for (const Entry& e : source->entries) {
        if (e.serial != serial) continue;
        const Slot* const target = At(to);
        bool newer = false;
        if (target)
            for (const Entry& t : target->entries) newer = newer || (t.guid == e.guid && t.order >= e.order);
        if (!newer) carried.push_back(e);
    }
    for (Entry& e : carried) Set(to, std::move(e));
}

void Book::Share(const std::wstring& from, const std::wstring& to) {
    if (sets::SameSlot(from, to)) return;
    const Slot* const source = At(from);
    if (!source || source->entries.empty()) return;
    const std::vector<Entry> copies = source->entries;  // copied first: the insert moves the slots
    // In front, also when the copy is in the book for its folder's line already: the copy's folder is finished from its
    // source before the source's own write moves it on.
    Named(to);
    const auto copy = std::find_if(slots_.begin(), slots_.end(),
                                   [&to](const Slot& s) { return sets::SameSlot(s.name, to); });
    std::rotate(slots_.begin(), copy, copy + 1);
    for (const Entry& e : copies) Set(to, e);
}

size_t Book::Forget(const std::wstring& slot) {
    const size_t ended = Drop(slot);
    Unmark(slot);
    return ended;
}

size_t Book::Drop(const std::wstring& slot) {
    Slot* const s = At(slot);
    if (!s) return 0;
    const size_t ended = Profiles(*s);
    s->entries.clear();
    Prune();
    return ended;
}

void Book::Mark(const std::wstring& slot, const record::Record& line, const std::wstring& source) {
    Slot& s = Named(slot);
    s.marked = true;
    s.line = line;
    s.source = source;
}

void Book::Unmark(const std::wstring& slot) {
    if (Slot* const s = At(slot)) {
        s->marked = false;
        Prune();
    }
}

const record::Record* Book::MarkOf(const std::wstring& slot) const {
    const Slot* const s = At(slot);
    return s && s->marked ? &s->line : nullptr;
}

bool Book::WriteMark(const sets::Slots& at, const std::wstring& slot) {
    const record::Record* const line = MarkOf(slot);
    if (!line) return true;
    if (!sets::Mark(at, slot, *line, At(slot)->source)) return false;
    Unmark(slot);
    return true;
}

const std::vector<uint8_t>* Book::Find(const std::wstring& slot, const std::string& guid) const {
    if (const Slot* const s = At(slot))
        for (const Entry& e : s->entries)
            if (e.guid == guid) return &e.blob;
    return nullptr;
}

const std::optional<std::string>* Book::FindMoney(const std::wstring& slot, const std::string& guid) const {
    if (const Slot* const s = At(slot))
        for (const Entry& e : s->entries)
            if (e.guid == guid) return &e.money;
    return nullptr;
}

bool Book::Owing() const {
    for (const Slot& s : slots_)
        if (Profiles(s)) return true;
    return false;
}

bool Book::Owes(const std::wstring& slot) const {
    const Slot* const s = At(slot);
    return s && !s->entries.empty();
}

size_t Book::Drain(const sets::Slots& at, const std::wstring& slot) {
    Slot* const s = At(slot);
    if (!s || !sets::BeginCut(at, slot, /*writesProfiles=*/true)) return 0;
    const fs::path dir = sets::Dir(at, slot);
    size_t written = 0;
    for (auto it = s->entries.begin(); it != s->entries.end();) {
        std::string why;
        const fs::path file = dir / (std::wstring(it->guid.begin(), it->guid.end()) + L".json");
        if (files::WriteProfile(file, it->blob, it->nick, why, it->money)) {
            if (it->guid != kPaidAwardsId) ++written;
            it = s->entries.erase(it);
            continue;
        }
        if (!at.quiet)
            UE_LOGE("player_profile: write of '%s' failed (%s)", ue_wrap::log::Text(file.wstring()).c_str(), why.c_str());
        ++it;
    }
    Prune();
    return written;
}

Retried Book::Retry(const sets::Slots& at, const Now& now) {
    Retried done;
    std::vector<std::wstring> names;  // a drain and an end both change the list
    for (const Slot& s : slots_) names.push_back(s.name);
    for (const std::wstring& name : names) {
        if (!now.live.empty() && sets::SameSlot(name, now.live)) {
            if (WriteMark(at, name) && now.ready) done.written += Drain(at, name);
            continue;
        }
        // A name this process holds already (a hosted session's) needs no second lock.
        coop::slot_lock::SlotLock lock;
        if (!coop::slot_lock::HeldHere(now.lockScope, name) && !lock.Acquire(now.lockScope, name, 0)) {
            const size_t ended = Forget(name);
            done.ended += ended;
            UE_LOGW("player_profile: the save of '%s' is held by another game -- what is owed there is given up (%zu "
                    "profile(s)), that game's own is newer", ue_wrap::log::Text((at.folder / name).wstring()).c_str(), ended);
            continue;
        }
        // The line first: until the folder says it, it reads as a set it is not.
        if (WriteMark(at, name) && Owes(name) && sets::Resolve(at, name) == sets::Resolved::Ready)
            done.written += Drain(at, name);
    }
    return done;
}

}  // namespace coop::player_profile_store::owed
