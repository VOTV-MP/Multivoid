// coop/items/money_counts_table.h -- the table behind coop/items/money_counts: one player's counts and the book of all of
// them. No session, no log and no engine, so the boot selftest runs it on its own tables.
//
// Co-located private header of coop/items/money_counts: not an API.

#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::money_counts::detail {

inline constexpr size_t kMaxNames = 64;     // the names one player's count holds
inline constexpr size_t kLinesKept = 5;     // the last changes a refusal says

// `name` in the spelling the table keys on (lower case), empty when it is no money item's name.
std::wstring MoneyKey(const std::wstring& name);

// The money item `record` itself is, as MoneyKey answers it; empty for another record. What it carries is not asked.
std::wstring MoneyKeyOf(const ue_wrap::save_record::SaveRecord& record);

// The names of the money items `record` is and carries, one per item; without `carried`, only what the record is itself.
void MoneyNamesOf(const ue_wrap::save_record::SaveRecord& record, std::vector<std::wstring>& out, bool carried = true);

// One player's counts. A name is given as MoneyKey answers it.
class Purse {
public:
    // One unit more. False when it would be a name past kMaxNames.
    bool Add(const std::wstring& name);
    uint32_t Count(const std::wstring& name) const;  // the reserved unit among them
    uint32_t Free(const std::wstring& name) const;
    // One free unit off. False, and nothing changed, when there is none.
    bool Spend(const std::wstring& name);
    // Holds one unit of `name` back. False when one is reserved already, or, unless `open`, when none is free.
    bool Reserve(const std::wstring& name, uint8_t slot, bool open);
    // The reserved unit goes: its count falls by one, never below zero. False when none is reserved.
    bool PayReserved();
    // The reserved unit is free again. False when none is reserved.
    bool ReturnReserved();
    const std::wstring& Reserved() const { return reserved_; }
    uint8_t ReservedSlot() const { return reservedSlot_; }

    // "name:count,..." in name order, the reserved unit counted as held; "" for none.
    std::string Text() const;
    // Replaces the counts with `text`'s. False when it is not such a text, and the counts are then empty.
    bool SetText(const std::string& text);

    // Whether this world's count was started (once: a rejoin starts nothing again).
    bool Seeded() const { return seeded_; }
    void MarkSeeded() { seeded_ = true; }

    // The last kLinesKept changes, for a refusal's line.
    void Note(const std::string& line);
    std::string Lines() const;

private:
    std::map<std::wstring, uint32_t> counts_;  // ordered, so the text of one count is one text
    std::wstring reserved_;
    uint8_t reservedSlot_ = 0;
    std::deque<std::string> lines_;
    bool seeded_ = false;
};

// The money records of `records`, nested included, past the free units of `purse` are taken out of them, earlier ones kept.
// Their names go to `taken`, one per record. Nothing is spent.
void TakeOutPast(const Purse& purse, std::vector<ue_wrap::save_record::SaveRecord>& records, std::vector<std::wstring>& taken);

// Every player's purse, by GUID.
class Book {
public:
    Purse& Of(const std::string& guid) { return purses_[guid]; }
    Purse* Find(const std::string& guid);
    // The reserved units of `slot` are given back (it left). Returns how many.
    size_t ReturnSlot(uint8_t slot);
    // Every reserved unit is given back (the session ended).
    size_t ReturnAll();
    void Clear() { purses_.clear(); }  // another world: nothing is given back into it
    size_t Size() const { return purses_.size(); }

private:
    std::unordered_map<std::string, Purse> purses_;
};

}  // namespace coop::money_counts::detail
