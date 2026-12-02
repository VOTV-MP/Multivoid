// coop/props/prop_record_claims.cpp -- see coop/props/prop_record_claims.h.

#include "coop/props/prop_record_claims.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <map>
#include <set>
#include <string>
#include <utility>

namespace coop::prop_record_claims {
namespace {

namespace R  = ue_wrap::reflection;
namespace SR = ue_wrap::save_record;

// What the lanes declared of one class, by name: the whole class, or fields of its record.
struct Claim {
    bool                   whole = false;
    std::vector<SR::RecordField> fields;
};
// Transparent comparator so the per-tick re-declaration can LOOK UP a `const wchar_t*`
// without minting a std::wstring for it -- every claimed name is past the small-string buffer, so
// a plain map allocated one per lane per net_pump tick to answer a question it already knew.
std::map<std::wstring, Claim, std::less<>> g_claims;

// What the claims come to for one UClass.
struct Resolved {
    bool                   whole = false;
    std::vector<SR::RecordField> fields;
};
std::map<void*, Resolved> g_resolved;

// The keep's session counts: elements replaced per class, the refusals for want of the host's own value, and the
// (slot, class) pairs whose first keep was said. A stream of intents is never a stream of lines.
constexpr size_t kMaxKeptSaid = 32;
std::map<std::wstring, uint32_t> g_ownedFieldsKept;
uint32_t g_ownedCaptureFailed = 0;
std::set<std::pair<uint8_t, std::wstring>> g_keptSaid, g_failedSaid;

bool Same(const SR::RecordField& a, const SR::RecordField& b) {
    return a.group == b.group && a.outer == b.outer && a.first == b.first && a.count == b.count;
}

bool Holds(const std::vector<SR::RecordField>& list, const SR::RecordField& f) {
    for (const SR::RecordField& g : list)
        if (Same(g, f)) return true;
    return false;
}

// The claim is by NAME because a lane declares its class before that class is loaded; the
// resolved answer is cached per UClass, so the name compare happens once per class. ClassByName is one hash probe, a miss
// (a claimed class this world has not loaded) included: FindClass would walk the whole object array for each such name.
const Resolved& ResolveFor(void* cls) {
    const auto it = g_resolved.find(cls);
    if (it != g_resolved.end()) return it->second;
    Resolved r;
    for (const auto& row : g_claims) {
        void* oc = ue_wrap::object_index::ClassByName(row.first.c_str());
        if (!oc || !(cls == oc || R::IsDescendantOfAny(cls, &oc, 1))) continue;
        if (row.second.whole) { r.whole = true; break; }   // a whole class has no fields left to name
        for (const SR::RecordField& f : row.second.fields)
            if (!Holds(r.fields, f)) r.fields.push_back(f);
    }
    if (r.whole) r.fields.clear();
    return g_resolved.emplace(cls, std::move(r)).first->second;
}

}  // namespace

void DeclareClassOwnedElsewhere(const wchar_t* className) {
    if (!className || !*className) return;
    // Only a claim that is actually NEW invalidates the cache. Every caller declares from its
    // lane's Install, and subsystems::Install is a retry pump re-entered every net_pump tick, so
    // clearing unconditionally emptied this cache ~60 times a second: Covers then re-resolved every
    // claimed name with FindClass per UClass forever, and a name whose class this world never loads
    // is a miss, which walks the whole object array and is never cached.
    auto it = g_claims.find(className);
    if (it != g_claims.end() && it->second.whole) return;
    if (it == g_claims.end()) it = g_claims.emplace(std::wstring(className), Claim{}).first;
    it->second.whole = true;
    g_resolved.clear();
}

void DeclareFieldsOwnedElsewhere(const wchar_t* className, std::initializer_list<SR::RecordField> fields) {
    if (!className || !*className) return;
    auto it = g_claims.find(className);
    bool fresh = false;
    for (const SR::RecordField& f : fields)
        if (it == g_claims.end() || !Holds(it->second.fields, f)) { fresh = true; break; }
    if (!fresh) return;
    if (it == g_claims.end()) it = g_claims.emplace(std::wstring(className), Claim{}).first;
    for (const SR::RecordField& f : fields)
        if (!Holds(it->second.fields, f)) it->second.fields.push_back(f);
    g_resolved.clear();
}

bool ClassOwned(void* cls) {
    if (g_claims.empty()) return false;
    return ResolveFor(cls).whole;
}

std::vector<SR::RecordField> OwnedFieldsFor(void* actor) {
    if (!actor || g_claims.empty()) return {};
    return ResolveFor(R::ClassOf(actor)).fields;
}

void NoteKept(void* actor, uint8_t slot, uint32_t replaced) {
    if (!replaced) return;
    const std::wstring cls = R::ClassNameOf(actor);
    g_ownedFieldsKept[cls] += replaced;
    if (g_keptSaid.size() < kMaxKeptSaid && g_keptSaid.insert({slot, cls}).second)
        UE_LOGI("prop_save_data: HOST kept its own value of a lane-owned field of %ls over slot %u's record (%u element(s)); "
                "this pair is said once", cls.c_str(), static_cast<unsigned>(slot), static_cast<unsigned>(replaced));
}

bool NoteCaptureFailed(void* actor, uint8_t slot) {
    ++g_ownedCaptureFailed;
    return g_failedSaid.size() < kMaxKeptSaid && g_failedSaid.insert({slot, R::ClassNameOf(actor)}).second;
}

void OnDisconnect() {
    if (!g_ownedFieldsKept.empty() || g_ownedCaptureFailed) {
        std::wstring kept;
        for (const auto& row : g_ownedFieldsKept) kept += L" " + row.first + L"=" + std::to_wstring(row.second);
        UE_LOGI("prop_save_data: session end -- ownedFieldsKept:%ls ownedCaptureFailed=%u",
                kept.empty() ? L" none" : kept.c_str(), static_cast<unsigned>(g_ownedCaptureFailed));
    }
    g_ownedFieldsKept.clear();
    g_ownedCaptureFailed = 0;
    g_keptSaid.clear();
    g_failedSaid.clear();
    // g_resolved is keyed by UClass pointer, and a recycled address would answer the ownership
    // question for a different class.
    g_resolved.clear();
}

}  // namespace coop::prop_record_claims
