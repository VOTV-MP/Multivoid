// coop/props/prop_record_claims_table.h -- the claims table's rules with no engine in them: what a declaration adds or is refused
// for, and what the claims on a class resolve to. Co-located private header of coop/props/prop_record_claims: not an API; the
// boot selftest (prop_record_claims_selftest.cpp) drives these on a table of its own. Game thread.

#pragma once

#include "coop/props/prop_record_claims.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace coop::prop_record_claims::table {

namespace SR = ue_wrap::save_record;

// What the lanes declared of one class, by name: the whole class, or fields of its record by scope.
struct Claim {
    bool                   whole = false;
    std::vector<SR::RecordField> fields;      // KeepScope::HostOnly
    std::vector<SR::RecordField> everyPeer;   // KeepScope::EveryPeer
    AcceptFn               accept = nullptr;  // the lane's judge of a client-authored record, or none
};
// Transparent comparator so the per-tick re-declaration can LOOK UP a `const wchar_t*` without minting a std::wstring for it.
using Claims = std::map<std::wstring, Claim, std::less<>>;

// What the claims come to for one class.
struct Resolved {
    bool                   whole = false;
    std::vector<SR::RecordField> fields;      // both scopes: what the host keeps against a client's intent
    std::vector<SR::RecordField> everyPeer;   // the EveryPeer ones: what a client keeps against the host's record
    AcceptFn               accept = nullptr;  // the first judge of a client-authored record among the covering claims
};

// The ten groups are every one a record holds by position (`signals` is flat and has none); a field is at least one element.
bool Addressable(const SR::RecordField& f);
bool Holds(const std::vector<SR::RecordField>& list, const SR::RecordField& f);

enum class Added : uint8_t { Changed, Already, Refused };
// A declaration of fields: Refused whole (nothing added) when any field is not addressable, Already when every field is held in
// the scope's list and `accept` is null or already the claim's, otherwise Changed.
Added AddFields(Claims& claims, const wchar_t* className, std::initializer_list<SR::RecordField> fields, KeepScope scope,
                AcceptFn accept = nullptr);
// A whole-class claim: false when the class was already claimed whole.
bool AddWhole(Claims& claims, const wchar_t* className);

// The claims of every class `covers(name)` says holds the one asked about (the class itself or one it descends from).
template <class Covers>
Resolved Resolve(const Claims& claims, Covers covers) {
    Resolved r;
    for (const auto& row : claims) {
        if (!covers(row.first)) continue;
        if (row.second.whole) { r.whole = true; break; }   // a whole class has no fields left to name
        if (!r.accept) r.accept = row.second.accept;
        for (const SR::RecordField& f : row.second.fields)
            if (!Holds(r.fields, f)) r.fields.push_back(f);
        for (const SR::RecordField& f : row.second.everyPeer) {
            if (!Holds(r.fields, f)) r.fields.push_back(f);
            if (!Holds(r.everyPeer, f)) r.everyPeer.push_back(f);
        }
    }
    if (r.whole) {
        r.accept = nullptr;
        r.fields.clear();
        r.everyPeer.clear();
    }
    return r;
}

}  // namespace coop::prop_record_claims::table
