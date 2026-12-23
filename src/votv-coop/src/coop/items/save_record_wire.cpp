// coop/items/save_record_wire.cpp -- see coop/items/save_record_wire.h.

#include "coop/items/save_record_wire.h"

#include "coop/interactables/signal_wire.h"  // reuse the signal-row serializer; rows ride length-prefixed

#include <array>
#include <cstddef>
#include <cstring>

namespace coop::save_record_wire {
namespace {

using ue_wrap::save_record::SaveRecord;

template <class T> void AppPod(std::vector<uint8_t>& b, T v) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    b.insert(b.end(), p, p + sizeof(T));
}
template <class T> bool RdPod(const std::vector<uint8_t>& b, size_t& o, T& v) {
    if (o + sizeof(T) > b.size()) return false;
    std::memcpy(&v, b.data() + o, sizeof(T)); o += sizeof(T); return true;
}

// ---- generic value-group (vector<vector<T>>) ----
template <class T, class AppOne>
void SerGroups(std::vector<uint8_t>& b, const std::vector<std::vector<T>>& gs, AppOne appOne) {
    AppU32(b, static_cast<uint32_t>(gs.size()));
    for (const auto& g : gs) {
        AppU32(b, static_cast<uint32_t>(g.size()));
        for (const auto& e : g) appOne(b, e);
    }
}
template <class T, class RdOne>
bool DeGroups(const std::vector<uint8_t>& b, size_t& o, std::vector<std::vector<T>>& gs, RdOne rdOne) {
    uint32_t gc; if (!RdU32(b, o, gc) || gc > kMaxGroups || !Feasible(gc, b, o)) return false;
    gs.clear(); gs.resize(gc);
    for (auto& g : gs) {
        uint32_t ic; if (!RdU32(b, o, ic) || ic > kMaxElems || !Feasible(ic, b, o)) return false;
        g.resize(ic);
        for (auto& e : g) if (!rdOne(b, o, e)) return false;
    }
    return true;
}

}  // namespace

bool Feasible(uint32_t n, const std::vector<uint8_t>& b, size_t o) {
    return n <= b.size() - o;  // o <= b.size() always (every prior read is bounds-checked)
}

void AppU8(std::vector<uint8_t>& b, uint8_t v) { b.push_back(v); }
void AppU16(std::vector<uint8_t>& b, uint16_t v) { AppPod(b, v); }
void AppU32(std::vector<uint8_t>& b, uint32_t v) { AppPod(b, v); }
void AppU64(std::vector<uint8_t>& b, uint64_t v) { AppPod(b, v); }
void AppI32(std::vector<uint8_t>& b, int32_t v) { AppPod(b, v); }
void AppF32(std::vector<uint8_t>& b, float v) { AppPod(b, v); }
void AppWStr(std::vector<uint8_t>& b, const std::wstring& s) {
    const uint32_t n = static_cast<uint32_t>(s.size());
    AppU32(b, n);
    for (uint32_t i = 0; i < n; ++i) {                 // UTF-16LE; preserves exact code units (case)
        const uint16_t c = static_cast<uint16_t>(s[i]);
        b.push_back(static_cast<uint8_t>(c & 0xFF));
        b.push_back(static_cast<uint8_t>(c >> 8));
    }
}

bool RdU8(const std::vector<uint8_t>& b, size_t& o, uint8_t& v) {
    if (o + 1 > b.size()) return false; v = b[o++]; return true;
}
bool RdU16(const std::vector<uint8_t>& b, size_t& o, uint16_t& v) { return RdPod(b, o, v); }
bool RdU32(const std::vector<uint8_t>& b, size_t& o, uint32_t& v) { return RdPod(b, o, v); }
bool RdU64(const std::vector<uint8_t>& b, size_t& o, uint64_t& v) { return RdPod(b, o, v); }
bool RdI32(const std::vector<uint8_t>& b, size_t& o, int32_t& v) { return RdPod(b, o, v); }
bool RdF32(const std::vector<uint8_t>& b, size_t& o, float& v) { return RdPod(b, o, v); }
bool RdWStr(const std::vector<uint8_t>& b, size_t& o, std::wstring& s) {
    uint32_t n;
    if (!RdU32(b, o, n) || n > kMaxStrLen || o + static_cast<size_t>(n) * 2 > b.size()) return false;
    s.clear(); s.reserve(n);
    for (uint32_t i = 0; i < n; ++i) { s.push_back(static_cast<wchar_t>(b[o] | (b[o + 1] << 8))); o += 2; }
    return true;
}

namespace {
void SerNestedAt(std::vector<uint8_t>& b, const SaveRecord& r, int depth);
bool DeNestedAt(const std::vector<uint8_t>& b, size_t& o, SaveRecord& r, int depth, uint32_t* left);
}  // namespace

void SerNested(std::vector<uint8_t>& b, const SaveRecord& r) { SerNestedAt(b, r, 0); }
bool DeNested(const std::vector<uint8_t>& b, size_t& o, SaveRecord& r, uint32_t* left) {
    return DeNestedAt(b, o, r, 0, left);
}

void SerSave(std::vector<uint8_t>& b, const SaveRecord& r) {
    AppWStr(b, r.className);
    for (float f : r.xform) AppF32(b, f);
    AppWStr(b, r.key);
    SerGroups(b, r.bools,      [](std::vector<uint8_t>& bb, uint8_t e) { AppU8(bb, e); });
    SerGroups(b, r.floats,     [](std::vector<uint8_t>& bb, float e) { AppF32(bb, e); });
    SerGroups(b, r.ints,       [](std::vector<uint8_t>& bb, int32_t e) { AppI32(bb, e); });
    SerGroups(b, r.strings,    [](std::vector<uint8_t>& bb, const std::wstring& e) { AppWStr(bb, e); });
    SerGroups(b, r.classes,    [](std::vector<uint8_t>& bb, const std::wstring& e) { AppWStr(bb, e); });
    SerGroups(b, r.vectors,    [](std::vector<uint8_t>& bb, const std::array<float, 3>& e) { for (float f : e) AppF32(bb, f); });
    SerGroups(b, r.rotators,   [](std::vector<uint8_t>& bb, const std::array<float, 3>& e) { for (float f : e) AppF32(bb, f); });
    SerGroups(b, r.transforms, [](std::vector<uint8_t>& bb, const std::array<float, 10>& e) { for (float f : e) AppF32(bb, f); });
    SerGroups(b, r.bytes,      [](std::vector<uint8_t>& bb, uint8_t e) { AppU8(bb, e); });
    SerGroups(b, r.names,      [](std::vector<uint8_t>& bb, const std::wstring& e) { AppWStr(bb, e); });
    // signals: reuse signal_wire::Serialize per row, each length-prefixed.
    AppU32(b, static_cast<uint32_t>(r.signals.size()));
    for (const auto& row : r.signals) {
        const std::vector<uint8_t> sub = coop::signal_wire::Serialize(row);
        AppU32(b, static_cast<uint32_t>(sub.size()));
        b.insert(b.end(), sub.begin(), sub.end());
    }
}

bool DeSave(const std::vector<uint8_t>& b, size_t& o, SaveRecord& r) {
    if (!RdWStr(b, o, r.className)) return false;
    for (float& f : r.xform) if (!RdF32(b, o, f)) return false;
    if (!RdWStr(b, o, r.key)) return false;
    if (!DeGroups(b, o, r.bools,   [](const std::vector<uint8_t>& bb, size_t& oo, uint8_t& e) { return RdU8(bb, oo, e); })) return false;
    if (!DeGroups(b, o, r.floats,  [](const std::vector<uint8_t>& bb, size_t& oo, float& e) { return RdF32(bb, oo, e); })) return false;
    if (!DeGroups(b, o, r.ints,    [](const std::vector<uint8_t>& bb, size_t& oo, int32_t& e) { return RdI32(bb, oo, e); })) return false;
    if (!DeGroups(b, o, r.strings, [](const std::vector<uint8_t>& bb, size_t& oo, std::wstring& e) { return RdWStr(bb, oo, e); })) return false;
    if (!DeGroups(b, o, r.classes, [](const std::vector<uint8_t>& bb, size_t& oo, std::wstring& e) { return RdWStr(bb, oo, e); })) return false;
    if (!DeGroups(b, o, r.vectors, [](const std::vector<uint8_t>& bb, size_t& oo, std::array<float, 3>& e) { for (float& f : e) if (!RdF32(bb, oo, f)) return false; return true; })) return false;
    if (!DeGroups(b, o, r.rotators,[](const std::vector<uint8_t>& bb, size_t& oo, std::array<float, 3>& e) { for (float& f : e) if (!RdF32(bb, oo, f)) return false; return true; })) return false;
    if (!DeGroups(b, o, r.transforms,[](const std::vector<uint8_t>& bb, size_t& oo, std::array<float, 10>& e) { for (float& f : e) if (!RdF32(bb, oo, f)) return false; return true; })) return false;
    if (!DeGroups(b, o, r.bytes,   [](const std::vector<uint8_t>& bb, size_t& oo, uint8_t& e) { return RdU8(bb, oo, e); })) return false;
    if (!DeGroups(b, o, r.names,   [](const std::vector<uint8_t>& bb, size_t& oo, std::wstring& e) { return RdWStr(bb, oo, e); })) return false;
    uint32_t sc; if (!RdU32(b, o, sc) || sc > kMaxElems || !Feasible(sc, b, o)) return false;
    r.signals.clear(); r.signals.reserve(sc);
    for (uint32_t i = 0; i < sc; ++i) {
        uint32_t subLen; if (!RdU32(b, o, subLen) || o + subLen > b.size()) return false;
        std::vector<uint8_t> sub(b.begin() + static_cast<std::ptrdiff_t>(o),
                                 b.begin() + static_cast<std::ptrdiff_t>(o + subLen));
        o += subLen;
        ue_wrap::signal_dynamic::Row row;
        if (!coop::signal_wire::Deserialize(sub, row)) return false;
        r.signals.push_back(std::move(row));
    }
    return true;
}

namespace {

void SerNestedAt(std::vector<uint8_t>& b, const SaveRecord& r, int depth) {
    // At the depth limit only a container that holds nothing is written carried: "not carried" would let its own init fill it.
    const bool carried = r.nestedCarried && (depth < kMaxNestDepth || r.nested.empty());
    AppU8(b, carried ? 1 : 0);
    if (!carried) return;
    AppU32(b, static_cast<uint32_t>(r.nested.size()));
    for (const auto& child : r.nested) {
        SerSave(b, child);
        SerNestedAt(b, child, depth + 1);
    }
}

bool DeNestedAt(const std::vector<uint8_t>& b, size_t& o, SaveRecord& r, int depth, uint32_t* left) {
    uint8_t carried = 0;
    if (!RdU8(b, o, carried) || carried > 1) return false;
    r.nested.clear();
    r.nestedCarried = carried != 0;
    if (!r.nestedCarried) return true;
    uint32_t nc;
    if (!RdU32(b, o, nc) || (depth >= kMaxNestDepth && nc != 0) || nc > kMaxRecords || !Feasible(nc, b, o)) return false;
    if (left) {
        if (nc > *left) return false;
        *left -= nc;
    }
    // Children are read first and kept as they parse: a count the bytes cannot fill allocates only what parsed, never nc
    // records at once (a record is hundreds of bytes in memory and a few on the wire).
    for (uint32_t i = 0; i < nc; ++i) {
        SaveRecord child;
        if (!DeSave(b, o, child) || !DeNestedAt(b, o, child, depth + 1, left)) return false;
        r.nested.push_back(std::move(child));
    }
    return true;
}

}  // namespace

}  // namespace coop::save_record_wire
