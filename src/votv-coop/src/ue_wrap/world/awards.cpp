// ue_wrap/world/awards.cpp -- see ue_wrap/world/awards.h.

#include "ue_wrap/world/awards.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <wchar.h>

namespace ue_wrap::awards {
namespace {

namespace R = reflection;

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

const wchar_t* NamesField(Kind kind) { return kind == Kind::Achievement ? L"achievementsNames" : L"advancementsNames"; }
const wchar_t* EntriesField(Kind kind) { return kind == Kind::Achievement ? L"achievements" : L"advancements"; }
const wchar_t* DoneField(Kind kind) { return kind == Kind::Achievement ? L"achievementsCompleted" : L"advancementsCompleted"; }

void* Owner(Kind kind) {
    void* const gm = world_singleton::Gamemode();
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), kind == Kind::Achievement ? L"save_main" : L"saveSlot") : -1;
    if (off < 0) return nullptr;
    void* const owner = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(gm) + off);
    return owner && R::IsLive(owner) ? owner : nullptr;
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
    void* const owner = Owner(kind);
    const ArrayHead* const names = ArrayAt(owner, NamesField(kind));
    const ArrayHead* const entries = ArrayAt(owner, EntriesField(kind));
    const ArrayHead* const done = ArrayAt(owner, DoneField(kind));
    if (!names || !entries) return false;
    static void* s_struct = nullptr;
    static int32_t s_size = -1, s_award = -1, s_progress = -1, s_target = -1;
    if (!s_struct) {
        s_struct = R::FindObject(L"struct_achievement", L"UserDefinedStruct");
        if (s_struct) {
            // An array's element is the struct padded to its alignment: 76 bytes of members hold an 8-aligned pointer
            // (the image), so elements sit 80 apart.
            s_size = (R::StructSize(s_struct) + 7) & ~7;
            s_award = R::FindPropertyOffsetByPrefix(s_struct, L"award_");
            s_progress = R::FindPropertyOffsetByPrefix(s_struct, L"progress_");
            s_target = R::FindPropertyOffsetByPrefix(s_struct, L"progressTarget_");
        }
    }
    if (s_size <= 0 || s_award < 0) return false;
    for (int32_t i = 0; i < names->num && i < entries->num; ++i) {
        R::FName n{};
        std::memcpy(&n, names->data + static_cast<size_t>(i) * sizeof(R::FName), sizeof(n));
        const uint8_t* const e = entries->data + static_cast<size_t>(i) * static_cast<size_t>(s_size);
        Entry x;
        x.name = R::ToString(n);
        std::memcpy(&x.award, e + s_award, sizeof(x.award));
        if (s_progress >= 0) std::memcpy(&x.progress, e + s_progress, sizeof(x.progress));
        if (s_target >= 0) std::memcpy(&x.target, e + s_target, sizeof(x.target));
        x.completed = done && i < done->num && done->data[i] != 0;   // a TArray<bool>: one byte each
        out.push_back(x);
    }
    return true;
}

namespace dev {

bool Reopen(Kind kind, const std::wstring& name) {
    void* const owner = Owner(kind);
    const ArrayHead* const names = ArrayAt(owner, NamesField(kind));
    const ArrayHead* const entries = ArrayAt(owner, EntriesField(kind));
    const ArrayHead* const done = ArrayAt(owner, DoneField(kind));
    std::vector<Entry> all;
    if (!names || !entries || !done || !Entries(kind, all)) return false;
    void* const st = R::FindObject(L"struct_achievement", L"UserDefinedStruct");
    const int32_t size = st ? (R::StructSize(st) + 7) & ~7 : -1;
    const int32_t progress = st ? R::FindPropertyOffsetByPrefix(st, L"progress_") : -1;
    if (size <= 0 || progress < 0) return false;
    for (int32_t i = 0; i < static_cast<int32_t>(all.size()); ++i) {
        if (_wcsicmp(all[static_cast<size_t>(i)].name.c_str(), name.c_str()) != 0) continue;
        if (i >= done->num) return false;
        done->data[i] = 0;
        const int32_t zero = 0;
        std::memcpy(entries->data + static_cast<size_t>(i) * static_cast<size_t>(size) + progress, &zero, sizeof(zero));
        return true;
    }
    return false;
}

}  // namespace dev

bool AwardOf(Kind kind, const std::wstring& name, int32_t& award, bool& completed) {
    award = 0;
    completed = false;
    std::vector<Entry> all;
    if (!Entries(kind, all)) return false;
    for (const Entry& e : all) {
        if (_wcsicmp(e.name.c_str(), name.c_str()) != 0) continue;
        award = e.award;
        completed = e.completed;
        return true;
    }
    return false;
}

}  // namespace ue_wrap::awards
