// ue_wrap/world/awards.cpp -- see ue_wrap/world/awards.h.

#include "ue_wrap/world/awards.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/data_table.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <wchar.h>

namespace ue_wrap::awards {
namespace {

namespace R  = reflection;
namespace DT = data_table;

struct ArrayHead {
    uint8_t* data;
    int32_t num;
    int32_t max;
};

const ArrayHead* ArrayAt(void* obj, const wchar_t* field) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), field) : -1;
    if (off < 0) return nullptr;
    const auto* const a = reinterpret_cast<const ArrayHead*>(static_cast<const uint8_t*>(obj) + off);
    return a->num >= 0 && a->num <= 4096 && (a->num == 0 || a->data) ? a : nullptr;
}

bool IsAchievement(Kind kind) { return kind == Kind::Achievement; }
const wchar_t* NamesField(Kind kind) { return IsAchievement(kind) ? L"achievementsNames" : L"advancementsNames"; }
const wchar_t* EntriesField(Kind kind) { return IsAchievement(kind) ? L"achievements" : L"advancements"; }
const wchar_t* DoneField(Kind kind) { return IsAchievement(kind) ? L"achievementsCompleted" : L"advancementsCompleted"; }

ue_wrap::CachedObjRef g_tables[2];   // cooked assets the save classes hold

void* Table(Kind kind) {
    ue_wrap::CachedObjRef& t = g_tables[IsAchievement(kind) ? 0 : 1];
    if (!t.Alive()) t.Set(R::FindObject(IsAchievement(kind) ? L"list_achievements" : L"list_advancements", L"DataTable"));
    return t.Raw();
}

void* Owner(Kind kind) {
    void* const gm = world_singleton::Gamemode();
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), IsAchievement(kind) ? L"save_main" : L"saveSlot") : -1;
    if (off < 0) return nullptr;
    void* const owner = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(gm) + off);
    return owner && R::IsLive(owner) ? owner : nullptr;
}

// The index of `name` in this machine's own list, -1 when it is not listed.
int32_t ListedAt(Kind kind, void* owner, const std::wstring& name) {
    const ArrayHead* const names = ArrayAt(owner, NamesField(kind));
    if (!names) return -1;
    std::wstring at;
    for (int32_t i = 0; i < names->num; ++i)
        if (NameAt(kind, owner, i, at) && _wcsicmp(at.c_str(), name.c_str()) == 0) return i;
    return -1;
}

}  // namespace

bool NameAt(Kind kind, void* owner, int32_t ind, std::wstring& name) {
    name.clear();
    const ArrayHead* const names = ArrayAt(owner, NamesField(kind));
    if (!names || ind < 0 || ind >= names->num) return false;
    R::FName n{};
    std::memcpy(&n, names->data + static_cast<size_t>(ind) * sizeof(R::FName), sizeof(n));
    name = R::ToString(n);
    return !name.empty() && name != L"None";
}

bool Entries(Kind kind, std::vector<Entry>& out) {
    out.clear();
    void* const table = Table(kind);
    void* const row = table ? DT::RowStruct(table) : nullptr;
    if (!row) return false;
    const int32_t award = R::FindPropertyOffsetByPrefix(row, L"award_");
    const int32_t target = R::FindPropertyOffsetByPrefix(row, L"progressTarget_");
    std::vector<DT::RowRef> rows;
    if (award < 0 || target < 0 || !DT::Rows(table, rows, "awards")) return false;
    void* const owner = Owner(kind);
    const ArrayHead* const done = ArrayAt(owner, DoneField(kind));
    out.reserve(rows.size());
    for (const DT::RowRef& r : rows) {
        Entry x;
        x.name = R::ToString(r.key);
        std::memcpy(&x.award, r.row + award, sizeof(x.award));
        std::memcpy(&x.target, r.row + target, sizeof(x.target));
        const int32_t i = ListedAt(kind, owner, x.name);
        x.listed = i >= 0;
        x.completed = done && i >= 0 && i < done->num && done->data[i] != 0;   // a TArray<bool>: one byte each
        out.push_back(x);
    }
    return true;
}

bool Find(Kind kind, const std::wstring& name, Entry& out) {
    std::vector<Entry> all;
    if (!Entries(kind, all)) return false;
    for (const Entry& e : all) {
        if (_wcsicmp(e.name.c_str(), name.c_str()) != 0) continue;
        out = e;
        return true;
    }
    return false;
}

bool Title(Kind kind, const std::wstring& name, std::wstring& title) {
    void* const table = Table(kind);
    void* const row = table ? DT::RowStruct(table) : nullptr;
    const int32_t off = row ? R::FindPropertyOffsetByPrefix(row, L"displayName_") : -1;
    std::vector<DT::RowRef> rows;
    if (off < 0 || !DT::Rows(table, rows, "awards")) return false;
    for (const DT::RowRef& r : rows) {
        if (!R::NameEquals(r.key, name.c_str())) continue;
        title = ftext_utils::FTextToString(r.row + off);
        return !title.empty();
    }
    return false;
}

namespace dev {
namespace {

// A listed entry's completed flag and progress in this machine's own list. False when it is not listed or does not read;
// `listed` then says which.
struct Cell {
    uint8_t* done = nullptr;
    uint8_t* progress = nullptr;
};
bool Locate(Kind kind, const std::wstring& name, Cell& out, bool* listed) {
    if (listed) *listed = false;
    void* const owner = Owner(kind);
    void* const table = Table(kind);
    void* const row = table ? DT::RowStruct(table) : nullptr;
    if (!owner || !row) return false;
    const int32_t i = ListedAt(kind, owner, name);
    if (i < 0) return false;
    if (listed) *listed = true;
    const ArrayHead* const entries = ArrayAt(owner, EntriesField(kind));
    const ArrayHead* const done = ArrayAt(owner, DoneField(kind));
    // An array's element is the struct padded to its 8-byte alignment.
    const int32_t size = (R::StructSize(row) + 7) & ~7;
    const int32_t progress = R::FindPropertyOffsetByPrefix(row, L"progress_");
    if (!entries || !done || i >= entries->num || i >= done->num || size <= 0 || progress < 0) return false;
    out.done = done->data + i;
    out.progress = entries->data + static_cast<size_t>(i) * static_cast<size_t>(size) + progress;
    return true;
}

}  // namespace

bool Stands(Kind kind, const std::wstring& name, Standing& out) {
    Cell cell;
    if (!Locate(kind, name, cell, nullptr)) return false;
    out.completed = *cell.done != 0;
    std::memcpy(&out.progress, cell.progress, sizeof(out.progress));
    return true;
}

bool Reopen(Kind kind, const std::wstring& name) {
    void* const table = Table(kind);
    if (!Owner(kind) || !table || !DT::RowStruct(table)) return false;
    Cell cell;
    bool listed = false;
    if (!Locate(kind, name, cell, &listed)) return !listed;   // not listed yet is open; a listed one that does not read is not
    *cell.done = 0;
    const int32_t zero = 0;
    std::memcpy(cell.progress, &zero, sizeof(zero));
    return true;
}

bool PutBack(Kind kind, const std::wstring& name, const Standing& was) {
    Cell cell;
    if (!Locate(kind, name, cell, nullptr)) return false;
    *cell.done = was.completed ? 1 : 0;
    std::memcpy(cell.progress, &was.progress, sizeof(was.progress));
    return true;
}

}  // namespace dev

}  // namespace ue_wrap::awards
