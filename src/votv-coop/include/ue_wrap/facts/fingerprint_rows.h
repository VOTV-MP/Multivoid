// ue_wrap/facts/fingerprint_rows.h -- the row schema of the generated fingerprint reference
// table (fingerprints_<build>.inc). The data and the shape of its rows are engine facts of one
// concept, so they live in the same folder; the census that compares the running game against
// the table takes the types from here.

#pragma once

#include <cstdint>

namespace ue_wrap::facts {

// The reference of the target build: one entry per class row key (present with its two hashes, or absent), one for each
// class where several share the short name; one per any-class name (its distinct signature hashes). Each array ends with a
// null entry.
struct RefFn {
    const wchar_t* cls;
    const wchar_t* fn;
    const wchar_t* path;  // the declaring function, as the canonical text writes it; null when absent
    uint64_t       sig;
    uint64_t       body;
};
struct RefAny {
    const wchar_t* fn;
    int            classes;   // classes that declare the name on that build
    int            firstSig;  // into kRefAnySigs
    int            sigCount;
};

}  // namespace ue_wrap::facts
