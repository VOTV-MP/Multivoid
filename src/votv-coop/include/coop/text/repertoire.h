// coop/text/repertoire.h -- the codepoints the novelty ledger counts as letters, with the ignorable and mark sets.
//
// The repertoire is what coop/comms/novelty_ledger counts; the ignorable and mark tables serve the name filter too.
// Whether two NAMES look alike is coop/text/drawn_set.h. The tables are build constants, generated data.
#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::text {

// An inclusive codepoint run. Generated tables are sorted and non-overlapping,
// which RunRepertoireSelftest asserts rather than assumes.
struct CodepointRange {
    uint32_t begin;
    uint32_t end;
};

// Is `cp` in the repertoire? Binary search over 453 ranges.
bool InRepertoire(uint32_t cp);

// Unicode 15.1 Default_Ignorable_Code_Point. Characters defined to have no visible rendering:
// soft hyphen, the variation selectors, the bidi controls, the Hangul fillers, the tag block.
// A name may not contain one, because a name that differs from another only in ignorables is a
// distinct fold key with identical pixels -- the same defect as an absent glyph, arriving from
// the other direction. U+034F, for one, has advance 0 in both default families.
bool IsDefaultIgnorable(uint32_t cp);

// Is `cp` a combining mark in the repertoire (Mn/Me/Mc, ignorables left out)?
//
// One consumer, `coop::text::FilterNameChars`, which drops a mark at position 0 of every displayed
// name, because a mark with no base sits on whatever the UI drew before the name; the table is
// generated rather than written down so that rule covers every script in the repertoire.
//
// It is deliberately not `!InRepertoire`-shaped and not a denylist: a mark in the MIDDLE of a
// name is legitimate text in five scripts and passes untouched. Only position 0 is a
// rendering problem.
bool IsCombiningMark(uint32_t cp);

// Whether any codepoint of the generated repertoire satisfies `pred`: how a neighbour asserts a
// property against the table without the table leaving this file.
bool AnyRepertoireCodepoint(bool (*pred)(uint32_t));

// Asserted at boot beside the codec and arbiter selftests. Covers the table's own invariants
// (sorted, disjoint, non-empty) and the membership facts its readers depend on.
bool RunRepertoireSelftest();

}  // namespace coop::text
