// coop/props/prop_record_claims.cpp -- see coop/props/prop_record_claims.h.

#include "coop/props/prop_record_claims.h"
#include "prop_record_claims_table.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <map>
#include <set>
#include <string>
#include <utility>

namespace coop::prop_record_claims {

namespace table {

namespace {
bool Same(const SR::RecordField& a, const SR::RecordField& b) {
    return a.group == b.group && a.outer == b.outer && a.first == b.first && a.count == b.count;
}
}  // namespace

bool Addressable(const SR::RecordField& f) { return f.group <= SR::RecordGroup::Names && f.count > 0; }

bool Holds(const std::vector<SR::RecordField>& list, const SR::RecordField& f) {
    for (const SR::RecordField& g : list)
        if (Same(g, f)) return true;
    return false;
}

Added AddFields(Claims& claims, const wchar_t* className, std::initializer_list<SR::RecordField> fields, KeepScope scope,
                AcceptFn accept) {
    for (const SR::RecordField& f : fields)
        if (!Addressable(f)) return Added::Refused;
    auto it = claims.find(className);
    const auto listOf = [scope](Claim& c) -> std::vector<SR::RecordField>& {
        return scope == KeepScope::EveryPeer ? c.everyPeer : c.fields;
    };
    bool fresh = accept && (it == claims.end() || it->second.accept != accept);
    for (const SR::RecordField& f : fields)
        if (it == claims.end() || !Holds(listOf(it->second), f)) { fresh = true; break; }
    if (!fresh) return Added::Already;
    if (it == claims.end()) it = claims.emplace(std::wstring(className), Claim{}).first;
    for (const SR::RecordField& f : fields)
        if (!Holds(listOf(it->second), f)) listOf(it->second).push_back(f);
    if (accept) it->second.accept = accept;
    return Added::Changed;
}

bool AddWhole(Claims& claims, const wchar_t* className) {
    auto it = claims.find(className);
    if (it != claims.end() && it->second.whole) return false;
    if (it == claims.end()) it = claims.emplace(std::wstring(className), Claim{}).first;
    it->second.whole = true;
    return true;
}

}  // namespace table

namespace {

namespace R  = ue_wrap::reflection;
namespace SR = ue_wrap::save_record;

table::Claims g_claims;
std::map<void*, table::Resolved> g_resolved;

// The keep's session counts: elements replaced per class, the refusals for want of the receiver's own value, and the
// (slot, class) pairs whose first keep was said. A stream of intents is never a stream of lines.
constexpr size_t kMaxKeptSaid = 32;
std::map<std::wstring, uint32_t> g_ownedFieldsKept;
uint32_t g_ownedCaptureFailed = 0;
std::set<std::pair<uint8_t, std::wstring>> g_keptSaid, g_failedSaid;
std::set<std::wstring> g_clientRecordSaid;   // classes whose first refused client record was said
std::map<std::wstring, uint32_t> g_clientRecordRefused;   // client records an accept judge refused, per class

uint32_t FieldKey(const SR::RecordField& f) {
    return static_cast<uint32_t>(f.group) << 24 | static_cast<uint32_t>(f.outer) << 16 | static_cast<uint32_t>(f.first) << 8 | f.count;
}

// The declarations refused as unaddressable, by class and field: each is said once.
std::set<std::pair<std::wstring, uint32_t>> g_refusedSaid;

// The claim is by NAME because a lane declares its class before that class is loaded; the
// resolved answer is cached per UClass, so the name compare happens once per class. ClassByName is one hash probe, a miss
// (a claimed class this world has not loaded) included: FindClass would walk the whole object array for each such name.
const table::Resolved& ResolveFor(void* cls) {
    const auto it = g_resolved.find(cls);
    if (it != g_resolved.end()) return it->second;
    return g_resolved
        .emplace(cls, table::Resolve(g_claims, [cls](const std::wstring& name) {
                     void* oc = ue_wrap::object_index::ClassByName(name.c_str());
                     return oc && (cls == oc || R::IsDescendantOfAny(cls, &oc, 1));
                 }))
        .first->second;
}

}  // namespace

void DeclareClassOwnedElsewhere(const wchar_t* className) {
    if (!className || !*className) return;
    // Only a claim that is actually NEW invalidates the cache. Every caller declares from its
    // lane's Install, and subsystems::Install is a retry pump re-entered every net_pump tick, so
    // clearing unconditionally emptied this cache ~60 times a second: Covers then re-resolved every
    // claimed name with FindClass per UClass forever, and a name whose class this world never loads
    // is a miss, which walks the whole object array and is never cached.
    if (table::AddWhole(g_claims, className)) g_resolved.clear();
}

void DeclareFieldsOwnedElsewhere(const wchar_t* className, std::initializer_list<SR::RecordField> fields, KeepScope scope,
                                 AcceptFn accept) {
    if (!className || !*className) return;
    switch (table::AddFields(g_claims, className, fields, scope, accept)) {
    case table::Added::Changed:
        g_resolved.clear();
        return;
    case table::Added::Already:
        return;
    case table::Added::Refused:
        break;
    }
    for (const SR::RecordField& f : fields) {
        if (table::Addressable(f)) continue;
        // A lane declares from its Install, re-entered every tick: the refusal is said once per field.
        if (g_refusedSaid.emplace(className, FieldKey(f)).second)
            UE_LOGE("prop_record_claims: %ls's declared field (group %u, outer %u, first %u, count %u) is not one a record can "
                    "address -- the whole declaration is refused, so nothing is kept",
                    className, static_cast<unsigned>(f.group), static_cast<unsigned>(f.outer), static_cast<unsigned>(f.first),
                    static_cast<unsigned>(f.count));
    }
}

bool ClassOwned(void* cls) {
    if (g_claims.empty()) return false;
    return ResolveFor(cls).whole;
}

std::vector<SR::RecordField> OwnedFieldsFor(void* actor) {
    if (!actor || g_claims.empty()) return {};
    return ResolveFor(R::ClassOf(actor)).fields;
}

std::vector<SR::RecordField> EveryPeerFieldsFor(void* actor) {
    if (!actor || g_claims.empty()) return {};
    return ResolveFor(R::ClassOf(actor)).everyPeer;
}

AcceptFn ClientRecordAcceptFor(void* actor) {
    if (!actor || g_claims.empty()) return nullptr;
    return ResolveFor(R::ClassOf(actor)).accept;
}

void NoteClientRecordRefused(void* actor, uint8_t slot) {
    const std::wstring cls = R::ClassNameOf(actor);
    ++g_clientRecordRefused[cls];
    if (g_clientRecordSaid.size() >= kMaxKeptSaid || !g_clientRecordSaid.insert(cls).second) return;
    UE_LOGW("prop_save_data: HOST refused slot %u's client-authored record of %ls at its claimed fields -- the actor keeps its own "
            "value there and the lane's own state delivers it (said once per class, the first slot)", static_cast<unsigned>(slot), cls.c_str());
}

void NoteKept(void* actor, uint8_t slot, uint32_t replaced) {
    if (!replaced) return;
    const std::wstring cls = R::ClassNameOf(actor);
    g_ownedFieldsKept[cls] += replaced;
    if (g_keptSaid.size() >= kMaxKeptSaid || !g_keptSaid.insert({slot, cls}).second) return;
    if (slot == 0)   // the host is slot 0: this peer is a client, keeping an every-peer field against the host's record
        UE_LOGI("prop_save_data: CLIENT kept its own value of an every-peer field of %ls over the host's record (%u element(s)); "
                "said once per class", cls.c_str(), static_cast<unsigned>(replaced));
    else
        UE_LOGI("prop_save_data: HOST kept its own value of a lane-owned field of %ls over slot %u's record (%u element(s)); "
                "this pair is said once", cls.c_str(), static_cast<unsigned>(slot), static_cast<unsigned>(replaced));
}

bool NoteCaptureFailed(void* actor, uint8_t slot) {
    ++g_ownedCaptureFailed;
    return g_failedSaid.size() < kMaxKeptSaid && g_failedSaid.insert({slot, R::ClassNameOf(actor)}).second;
}

void OnDisconnect() {
    if (!g_ownedFieldsKept.empty() || g_ownedCaptureFailed || !g_clientRecordRefused.empty()) {
        std::wstring kept;
        for (const auto& row : g_ownedFieldsKept) kept += L" " + row.first + L"=" + std::to_wstring(row.second);
        std::wstring refused;
        for (const auto& row : g_clientRecordRefused) refused += L" " + row.first + L"=" + std::to_wstring(row.second);
        UE_LOGI("prop_save_data: session end -- ownedFieldsKept:%ls ownedCaptureFailed=%u clientRecordRefused:%ls",
                kept.empty() ? L" none" : kept.c_str(), static_cast<unsigned>(g_ownedCaptureFailed),
                refused.empty() ? L" none" : refused.c_str());
    }
    g_ownedFieldsKept.clear();
    g_clientRecordRefused.clear();
    g_clientRecordSaid.clear();
    g_ownedCaptureFailed = 0;
    g_keptSaid.clear();
    g_failedSaid.clear();
    // g_resolved is keyed by UClass pointer, and a recycled address would answer the ownership
    // question for a different class.
    g_resolved.clear();
}

}  // namespace coop::prop_record_claims
