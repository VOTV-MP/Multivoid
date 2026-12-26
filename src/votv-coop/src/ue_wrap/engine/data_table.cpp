// ue_wrap/engine/data_table.cpp -- see ue_wrap/engine/data_table.h.

#include "ue_wrap/engine/data_table.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"

#include <bit>
#include <cstddef>
#include <cstring>

namespace ue_wrap::data_table {
namespace {

namespace R = ue_wrap::reflection;

// UE4 TArray head -- also the head of TSparseArray::Data, which is what RowMap's element storage is.
struct TArrayRaw {
    void*   Data;
    int32_t Num;
    int32_t Max;
};

// UE4 FString == TArray<TCHAR>.
struct FStringRaw {
    wchar_t* Data;
    int32_t  Num;
    int32_t  Max;
};

// TSetElement<TTuple<FName, uint8*>> = {FName key; uint8* row; int32 HashNextId; int32 HashIndex}.
// MEASURED correct on this build by store_table_probe (all four digests matched). The walk reads every
// element up to Num, so it holds for a table no row was removed from, which a cooked table the game
// only reads is; a removed row leaves a free slot the walk would read as a row.
constexpr int32_t kElemStride = 24;
constexpr int32_t kElemRowPtr = 8;

// A row count outside this is not a table the game ships; refuse rather than walk it.
constexpr int32_t kSaneRowCap = 100000;

// The RowMap whole: TMap<FName, uint8*> is a TSet over a TSparseArray (UE4.27 Set.h, SparseArray.h, BitArray.h).
struct RowMapRaw {
    TArrayRaw Elements;
    uint32_t  FlagsInline[4];     // the allocation bits while they fit 128
    uint32_t* FlagsHeap;          // else here
    int32_t   NumBits;
    int32_t   MaxBits;
    int32_t   FirstFree;
    int32_t   NumFree;
    int32_t   HashInline;         // the one bucket of a set of up to a few
    int32_t   pad;
    int32_t*  HashHeap;
    int32_t   HashSize;
    int32_t   pad2;

    uint32_t* Flags() { return FlagsHeap ? FlagsHeap : FlagsInline; }
    int32_t*  Hash() { return HashHeap ? HashHeap : &HashInline; }
};
static_assert(offsetof(RowMapRaw, NumBits) == 40 && offsetof(RowMapRaw, HashHeap) == 64 && sizeof(RowMapRaw) == 80);

struct Element {
    R::FName key;
    uint8_t* row;
    int32_t  next;    // the next element of the bucket, -1 at its end
    int32_t  bucket;
};
static_assert(sizeof(Element) == kElemStride && offsetof(Element, row) == kElemRowPtr);

// GetTypeHash(FName) of 4.27: the entry id's block and offset mixed, plus the number.
uint32_t HashOf(const R::FName& n) {
    const uint32_t v = static_cast<uint32_t>(n.ComparisonIndex);
    const uint32_t block = v >> 16, offset = v & 0xFFFF;
    return (block << 19) + block + (offset << 16) + offset + (offset >> 4) + static_cast<uint32_t>(n.Number);
}

bool SameName(const R::FName& a, const R::FName& b) {
    return a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number;
}

// Every claim AddRow writes by, held against the live map: no free slot, a power of two of buckets, each element in the
// bucket its key hashes to, and the chains reaching each element exactly once.
bool LayoutHolds(RowMapRaw& m) {
    const int32_t n = m.Elements.Num;
    if (!m.Elements.Data || n <= 0 || n > kSaneRowCap || m.Elements.Max < n) return false;
    if (m.NumFree != 0 || m.NumBits != n || m.MaxBits < n || (m.MaxBits & 31) != 0) return false;
    if (m.HashSize <= 1 || m.HashSize > kSaneRowCap * 2 || !m.HashHeap) return false;
    if (!std::has_single_bit(static_cast<uint32_t>(m.HashSize))) return false;
    if (m.MaxBits > 128 && !m.FlagsHeap) return false;
    const auto* e = static_cast<const Element*>(m.Elements.Data);
    for (int32_t i = 0; i < n; ++i) {
        if (!(m.Flags()[i >> 5] & (1u << (i & 31)))) return false;
        if (e[i].bucket != static_cast<int32_t>(HashOf(e[i].key) & static_cast<uint32_t>(m.HashSize - 1))) return false;
    }
    int32_t reached = 0;
    for (int32_t b = 0; b < m.HashSize; ++b)
        for (int32_t i = m.Hash()[b]; i != -1; i = e[i].next)
            if (i < 0 || i >= n || e[i].bucket != b || ++reached > n) return false;
    return reached == n;
}

// Room for one more element and its bit, the engine's allocator taking the grown buffers and the old ones back.
bool Reserve(RowMapRaw& m) {
    constexpr int32_t kSlack = 64;
    if (m.Elements.Num == m.Elements.Max) {
        const size_t used = static_cast<size_t>(m.Elements.Num) * sizeof(Element);
        void* const grown = R::EngineAlloc(used + kSlack * sizeof(Element));
        if (!grown) return false;
        std::memcpy(grown, m.Elements.Data, used);
        R::EngineFree(m.Elements.Data);
        m.Elements.Data = grown;
        m.Elements.Max += kSlack;
    }
    if (m.NumBits == m.MaxBits) {
        const size_t words = static_cast<size_t>(m.MaxBits) / 32;
        auto* const grown = static_cast<uint32_t*>(R::EngineAlloc((words + 4) * sizeof(uint32_t)));
        if (!grown) return false;
        std::memset(grown, 0, (words + 4) * sizeof(uint32_t));
        std::memcpy(grown, m.Flags(), words * sizeof(uint32_t));
        if (m.FlagsHeap) R::EngineFree(m.FlagsHeap);
        m.FlagsHeap = grown;
        m.MaxBits += 128;
    }
    return true;
}

int32_t RowStructOffset(void* table) {
    void* cls = table ? R::ClassOf(table) : nullptr;
    return cls ? R::FindPropertyOffset(cls, L"RowStruct") : -1;
}

}  // namespace

void* RowStruct(void* table) {
    const int32_t off = RowStructOffset(table);
    if (off < 0) return nullptr;
    return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(table) + off);
}

bool Rows(void* table, std::vector<RowRef>& out, const char* who) {
    out.clear();
    const int32_t off = RowStructOffset(table);
    if (off < 0) {
        UE_LOGE("%s: UDataTable::RowStruct did not resolve, so the RowMap cannot be found", who);
        return false;
    }
    // RowMap sits immediately after the reflected RowStruct.
    const TArrayRaw elems =
        *reinterpret_cast<const TArrayRaw*>(reinterpret_cast<uint8_t*>(table) + off + sizeof(void*));
    if (!elems.Data || elems.Num <= 0 || elems.Num > kSaneRowCap) {
        UE_LOGE("%s: RowMap element array head is not plausible (data=%p num=%d)", who, elems.Data, elems.Num);
        return false;
    }
    out.reserve(static_cast<size_t>(elems.Num));
    for (int32_t i = 0; i < elems.Num; ++i) {
        const auto* e = reinterpret_cast<const uint8_t*>(elems.Data) + static_cast<size_t>(i) * kElemStride;
        const auto* row = *reinterpret_cast<const uint8_t* const*>(e + kElemRowPtr);
        if (!row) {
            UE_LOGE("%s: RowMap element %d has a null row", who, i);
            out.clear();
            return false;
        }
        out.push_back({*reinterpret_cast<const R::FName*>(e), row});
    }
    return true;
}

uint8_t* FindRow(void* table, const R::FName& key) {
    const int32_t off = RowStructOffset(table);
    if (off < 0) return nullptr;
    const auto& elems = *reinterpret_cast<const TArrayRaw*>(static_cast<uint8_t*>(table) + off + sizeof(void*));
    if (!elems.Data || elems.Num <= 0 || elems.Num > kSaneRowCap) return nullptr;
    const auto* e = static_cast<const Element*>(elems.Data);
    for (int32_t i = 0; i < elems.Num; ++i)
        if (SameName(e[i].key, key)) return e[i].row;
    return nullptr;
}

uint8_t* AddRow(void* table, const R::FName& key, const uint8_t* source, const char* who) {
    if (uint8_t* const there = FindRow(table, key)) return there;
    const int32_t off = RowStructOffset(table);
    const int32_t size = off < 0 ? 0 : R::StructSize(RowStruct(table));
    if (size <= 0 || !source) {
        UE_LOGE("%s: no row can be added (row struct offset %d, size %d)", who, off, size);
        return nullptr;
    }
    auto& map = *reinterpret_cast<RowMapRaw*>(static_cast<uint8_t*>(table) + off + sizeof(void*));
    if (!LayoutHolds(map)) {
        UE_LOGE("%s: the RowMap is not laid out as AddRow expects (num %d, bits %d/%d, free %d, buckets %d); no row added",
                who, map.Elements.Num, map.NumBits, map.MaxBits, map.NumFree, map.HashSize);
        return nullptr;
    }
    auto* const row = static_cast<uint8_t*>(R::EngineAlloc(static_cast<size_t>(size), 16));
    if (!row || !Reserve(map)) {
        if (row) R::EngineFree(row);
        UE_LOGE("%s: the engine gave no memory for a row", who);
        return nullptr;
    }
    std::memcpy(row, source, static_cast<size_t>(size));
    const int32_t i = map.Elements.Num;
    const int32_t bucket = static_cast<int32_t>(HashOf(key) & static_cast<uint32_t>(map.HashSize - 1));
    static_cast<Element*>(map.Elements.Data)[i] = {key, row, map.Hash()[bucket], bucket};
    map.Flags()[i >> 5] |= 1u << (i & 31);
    map.NumBits = i + 1;
    map.Elements.Num = i + 1;
    map.Hash()[bucket] = i;
    return row;
}

bool ColumnAsStrings(void* table, const std::wstring& member, std::vector<std::wstring>& out) {
    out.clear();
    void* cdo = R::FindClassDefaultObject(L"DataTableFunctionLibrary");
    void* fn  = cdo ? R::FindFunction(R::ClassOf(cdo), L"GetDataTableColumnAsString") : nullptr;
    if (!cdo || !fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    if (!f.Set<void*>(L"DataTable", table)) return false;
    if (!f.Set<R::FName>(L"PropertyName", ue_wrap::fname_utils::StringToFName(member))) return false;
    if (!ue_wrap::Call(cdo, f)) return false;
    TArrayRaw arr{nullptr, 0, 0};
    if (!f.GetRaw(L"ReturnValue", &arr, sizeof(arr))) return false;
    if (!arr.Data || arr.Num <= 0 || arr.Num > kSaneRowCap) {
        if (arr.Data) R::EngineFree(arr.Data);
        return false;
    }
    out.reserve(static_cast<size_t>(arr.Num));
    for (int32_t i = 0; i < arr.Num; ++i) {
        auto* s = reinterpret_cast<FStringRaw*>(reinterpret_cast<uint8_t*>(arr.Data) +
                                                static_cast<size_t>(i) * sizeof(FStringRaw));
        out.emplace_back((s->Data && s->Num > 0) ? std::wstring(s->Data) : std::wstring());
        if (s->Data) R::EngineFree(s->Data);
    }
    R::EngineFree(arr.Data);
    return true;
}

std::wstring MemberName(void* rowStruct, const wchar_t* prefix) {
    if (!rowStruct || !prefix) return {};
    const std::wstring p(prefix);
    for (const auto& fld : R::EnumerateStructFields(rowStruct))
        if (fld.name.rfind(p, 0) == 0) return fld.name;
    return {};
}

}  // namespace ue_wrap::data_table
