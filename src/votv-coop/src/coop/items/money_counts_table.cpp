// coop/items/money_counts_table.cpp -- see money_counts_table.h.

#include "money_counts_table.h"

#include <cwctype>
#include <limits>

namespace coop::money_counts::detail {

namespace {

constexpr const wchar_t* kPrefix = L"pmoney_";
constexpr size_t kMaxNameLen = 32;
constexpr uint32_t kMaxCount = 1000000;  // what one name's text field holds, far past a bag

// The characters a name of the game's list has; a text field is parted by ':' and ','.
bool NameChar(wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'_'; }

// TakeOutPast's walk: `used` is what the records kept so far take of the free units.
void TakeOut(const Purse& purse, std::map<std::wstring, uint32_t>& used, std::vector<ue_wrap::save_record::SaveRecord>& records,
             std::vector<std::wstring>& taken) {
    for (auto it = records.begin(); it != records.end();) {
        std::wstring name = MoneyKeyOf(*it);
        if (!name.empty()) {
            if (used[name] >= purse.Free(name)) {
                taken.push_back(std::move(name));
                it = records.erase(it);
                continue;
            }
            ++used[name];
        }
        TakeOut(purse, used, it->nested, taken);
        ++it;
    }
}

}  // namespace

void TakeOutPast(const Purse& purse, std::vector<ue_wrap::save_record::SaveRecord>& records, std::vector<std::wstring>& taken) {
    std::map<std::wstring, uint32_t> used;
    TakeOut(purse, used, records, taken);
}

std::wstring MoneyKey(const std::wstring& name) {
    const std::wstring prefix = kPrefix;
    if (name.size() <= prefix.size() || name.size() > kMaxNameLen) return {};
    std::wstring key = name;
    for (wchar_t& c : key) {
        c = static_cast<wchar_t>(std::towlower(c));
        if (!NameChar(c)) return {};
    }
    return key.compare(0, prefix.size(), prefix) == 0 ? key : std::wstring();
}

std::wstring MoneyKeyOf(const ue_wrap::save_record::SaveRecord& record) {
    std::wstring name;
    return ue_wrap::save_record::RecordName(record, name) ? MoneyKey(name) : std::wstring();
}

void MoneyNamesOf(const ue_wrap::save_record::SaveRecord& record, std::vector<std::wstring>& out, bool carried) {
    std::wstring key = MoneyKeyOf(record);
    if (!key.empty()) out.push_back(std::move(key));
    if (!carried) return;
    for (const auto& child : record.nested) MoneyNamesOf(child, out);
}

bool Purse::Add(const std::wstring& name) {
    const auto it = counts_.find(name);
    if (it != counts_.end()) {
        if (it->second < kMaxCount) ++it->second;
        return true;
    }
    if (counts_.size() >= kMaxNames) return false;
    counts_[name] = 1;
    return true;
}

uint32_t Purse::Count(const std::wstring& name) const {
    const auto it = counts_.find(name);
    return it == counts_.end() ? 0u : it->second;
}

uint32_t Purse::Free(const std::wstring& name) const {
    const uint32_t have = Count(name);
    return have && name == reserved_ ? have - 1 : have;
}

bool Purse::Spend(const std::wstring& name) {
    if (!Free(name)) return false;
    const auto it = counts_.find(name);
    if (--it->second == 0) counts_.erase(it);
    return true;
}

bool Purse::Reserve(const std::wstring& name, uint8_t slot, bool open) {
    if (!reserved_.empty() || name.empty() || (!open && !Free(name))) return false;
    reserved_ = name;
    reservedSlot_ = slot;
    return true;
}

bool Purse::PayReserved() {
    if (reserved_.empty()) return false;
    const auto it = counts_.find(reserved_);
    if (it != counts_.end() && --it->second == 0) counts_.erase(it);
    reserved_.clear();
    reservedSlot_ = 0;
    return true;
}

bool Purse::ReturnReserved() {
    if (reserved_.empty()) return false;
    reserved_.clear();
    reservedSlot_ = 0;
    return true;
}

std::string Purse::Text() const {
    std::string text;
    for (const auto& [name, count] : counts_) {
        if (!text.empty()) text += ',';
        for (const wchar_t c : name) text += static_cast<char>(c);  // NameChar: ASCII
        text += ':';
        text += std::to_string(count);
    }
    return text;
}

bool Purse::SetText(const std::string& text) {
    std::map<std::wstring, uint32_t> read;
    counts_.clear();
    reserved_.clear();
    reservedSlot_ = 0;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(',', at);
        if (end == std::string::npos) end = text.size();
        else if (end + 1 == text.size()) return false;
        const size_t colon = text.find(':', at);
        if (colon == std::string::npos || colon >= end || colon + 1 == end) return false;
        const std::wstring raw(text.begin() + static_cast<std::ptrdiff_t>(at), text.begin() + static_cast<std::ptrdiff_t>(colon));
        const std::wstring name = MoneyKey(raw);
        uint64_t count = 0;
        for (size_t i = colon + 1; i < end; ++i) {
            if (text[i] < '0' || text[i] > '9') return false;
            count = count * 10 + static_cast<uint64_t>(text[i] - '0');
            if (count > kMaxCount) return false;
        }
        if (name.empty() || name != raw || !count || read.count(name) || read.size() >= kMaxNames) return false;
        read[name] = static_cast<uint32_t>(count);
        at = end + 1;
    }
    counts_ = std::move(read);
    return true;
}

void Purse::Note(const std::string& line) {
    lines_.push_back(line);
    while (lines_.size() > kLinesKept) lines_.pop_front();
}

std::string Purse::Lines() const {
    std::string all;
    for (const std::string& line : lines_) {
        if (!all.empty()) all += "; ";
        all += line;
    }
    return all.empty() ? std::string("none") : all;
}

Purse* Book::Find(const std::string& guid) {
    const auto it = purses_.find(guid);
    return it == purses_.end() ? nullptr : &it->second;
}

size_t Book::ReturnSlot(uint8_t slot) {
    size_t returned = 0;
    for (auto& [guid, purse] : purses_)
        if (purse.ReservedSlot() == slot && purse.ReturnReserved()) ++returned;
    return returned;
}

size_t Book::ReturnAll() {
    size_t returned = 0;
    for (auto& [guid, purse] : purses_)
        if (purse.ReturnReserved()) ++returned;
    return returned;
}

}  // namespace coop::money_counts::detail
