// coop/config/config_registry.cpp -- the declarative per-key row table.
//
// See config_registry.h. The row LIST lives in config_registry_rows.inc (ONE
// list); this TU expands it nine times -- index enum, Row table, font-role row
// indices, row flags, row labels, row scopes and bounds, row places, typed handle definitions,
// font-role handle array -- so the artifacts cannot drift. ValidateRows() is the permanent constexpr
// compile gate on the table's own coherence (arc 3); the flag asserts below
// the credential list are the same gate for the rows' flags, and the scope asserts
// beside them check each row's declared scope against those flags.

#include "coop/config/config_registry.h"

#include "coop/net/connect_history.h"  // History::kMaxStamps, the cap row's upper bound
#include "coop/net/protocol.h"  // kDefaultPort (row defaults ALIAS the one owning constant)
#include "coop/player/slot_count.h"  // kMaxPeers, the bound of the player-limit row's choices
#include "ue_wrap/core/log.h"

#include <array>
#include <cstring>
#include <functional>
#include <string>

namespace coop::config_registry {

namespace detail {
// The only minting authority for typed handles (private-tag ctor; header).
struct RegistryDef {
    static constexpr RegistryCtorKey K() { return {}; }
};
}  // namespace detail

namespace {

constexpr double kNoRange = 0.0;

// The Enum token list for the ui.font.<role> rows: the SAME families as
// kFontFamilyTokens, as one pipe-joined literal (ValidateRows pins each array
// token into this list, so the two spellings cannot drift).
constexpr const char* kFontFamilyTokensJoined = "jetbrains|roboto|cascadia|fixedsys";

// ---- expansion 1: row indices (table positions, .inc order) -----------------
enum RowIndex : size_t {
#define CFG_FLAG(ident, key, section, defB, envVar, desc) RowIndex_##ident,
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc) RowIndex_##ident,
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc) RowIndex_##ident,
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc) RowIndex_##ident,
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc) RowIndex_##ident,
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc) RowIndex_##ident,
#define CFG_IDENTITY(ident, key, section, desc) RowIndex_##ident,
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) RowIndex_##ident,
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
    kRowCountIndex
};

// ---- expansion 2: the Row table ---------------------------------------------
constexpr Row kRows[] = {
#define CFG_FLAG(ident, key, section, defB, envVar, desc) \
    Row{key, section, Kind::Flag, kNoRange, kNoRange, nullptr, envVar, false, defB, 0, 0.0f, nullptr, desc},
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc) \
    Row{key, section, Kind::Int, lo, hi, nullptr, envVar, false, false, static_cast<long>(defI), 0.0f, nullptr, desc},
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc) \
    Row{key, section, Kind::Float, lo, hi, nullptr, envVar, false, false, 0, defF, nullptr, desc},
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc) \
    Row{key, section, Kind::Enum, kNoRange, kNoRange, tokens, envVar, false, false, 0, 0.0f, defS, desc},
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc) \
    Row{key, section, Kind::Enum, kNoRange, kNoRange, tokens, envVar, false, false, 0, 0.0f, defS, desc, true, failS},
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc) \
    Row{key, section, Kind::String, kNoRange, kNoRange, nullptr, envVar, seeded, false, 0, 0.0f, defS, desc},
#define CFG_IDENTITY(ident, key, section, desc) \
    Row{key, section, Kind::Identity, kNoRange, kNoRange, nullptr, nullptr, false, false, 0, 0.0f, nullptr, desc},
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) \
    Row{key, "ui", Kind::Enum, kNoRange, kNoRange, kFontFamilyTokensJoined, nullptr, false, false, 0, 0.0f, \
        kFontFamilyTokens[defFam], desc},
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
};
constexpr size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);
static_assert(kRowCount == kRowCountIndex, "index enum and row table drifted");

// ---- the row flags (CFG_ROWFLAGS lines, by row identifier) -------------------
// Zero for a row with no line. A line naming no row does not compile (RowIndex_<ident>), and a row
// marked twice throws in constant evaluation, which is a compile error.
constexpr std::array<unsigned, kRowCountIndex> BuildRowFlags() {
    std::array<unsigned, kRowCountIndex> a{};
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_FONTROLE(ident, key, suffix, defFam, desc)
#define CFG_ROWFLAGS(ident, flags) \
    a[RowIndex_##ident] = (a[RowIndex_##ident] != 0 ? throw "a row is marked twice" : (flags));
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
    return a;
}
constexpr auto kRowFlags = BuildRowFlags();

// ---- the row labels (CFG_LABEL lines, by row identifier) ----------------------
// The pairs of a row and its plain-English name, from the CFG_LABEL lines alone. A line naming no
// row does not compile (RowIndex_<ident>), and a row labelled twice throws in constant evaluation,
// which is a compile error.
struct RowLabelEntry {
    const Row* row;
    const char* label;
};
constexpr RowLabelEntry kRowLabels[] = {
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_FONTROLE(ident, key, suffix, defFam, desc)
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text) {&kRows[RowIndex_##ident], text},
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
};
constexpr size_t kRowLabelCount = sizeof(kRowLabels) / sizeof(kRowLabels[0]);
constexpr bool RowsLabelledOnce() {
    for (size_t i = 0; i < kRowLabelCount; ++i)
        for (size_t j = i + 1; j < kRowLabelCount; ++j)
            if (kRowLabels[i].row == kRowLabels[j].row) throw "a row is labelled twice";
    return true;
}
static_assert(RowsLabelledOnce(), "a row is labelled twice");

// ---- the row scopes and bounds (CFG_SCOPE and CFG_BOUND lines, by row identifier) --------------------------
// A line naming no row does not compile (RowIndex_<ident>), and a row given two scopes or two bounds throws in
// constant evaluation, which is a compile error. A row left unset by the product section stays unset, which
// EveryRowHasAScope refuses; only the rows between CFG_DEV_DEFAULT_SCOPE and CFG_DEV_END are Dev unless they say
// otherwise, so a row appended after CFG_DEV_END with no scope does not compile. A marker missing leaves the dev
// rows unset, which EveryRowHasAScope refuses too.
constexpr uint8_t kScopeUnset = 0xFF;
struct ScopeTable {
    std::array<uint8_t, kRowCountIndex> scopes;
    std::array<RowBound, kRowCountIndex> bounds;  // text null = no bound
};
constexpr ScopeTable BuildRowScopes() {
    ScopeTable t{};
    for (size_t i = 0; i < kRowCountIndex; ++i) {
        t.scopes[i] = kScopeUnset;
        t.bounds[i] = RowBound{BoundKind::Key, nullptr};
    }
    size_t seen = 0;
    size_t devFrom = kRowCountIndex;
    size_t devTo = 0;
#define CFG_FLAG(ident, key, section, defB, envVar, desc) ++seen;
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc) ++seen;
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc) ++seen;
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc) ++seen;
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc) ++seen;
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc) ++seen;
#define CFG_IDENTITY(ident, key, section, desc) ++seen;
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) ++seen;
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, which) \
    t.scopes[RowIndex_##ident] = (t.scopes[RowIndex_##ident] != kScopeUnset ? throw "a row has two scopes" \
                                                                            : static_cast<uint8_t>(RowScope::which));
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, bkind, btext) \
    t.bounds[RowIndex_##ident] = (t.bounds[RowIndex_##ident].text != nullptr ? throw "a row has two bounds" \
                                                                             : RowBound{BoundKind::bkind, btext});
#define CFG_DEV_DEFAULT_SCOPE devFrom = seen;
#define CFG_DEV_END devTo = seen;
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
    for (size_t i = devFrom; i < devTo; ++i)
        if (t.scopes[i] == kScopeUnset) t.scopes[i] = static_cast<uint8_t>(RowScope::Dev);
    return t;
}
constexpr ScopeTable kRowScopes = BuildRowScopes();

// ---- where a player changes each row (CFG_PLACE and CFG_FILE_ONLY lines, by row identifier) ----------------------
// A line naming no row does not compile (RowIndex_<ident>), and a row placed twice throws in constant evaluation.
// settings_rows_gate.py holds the Settings places and the screen's table to be the same set.
enum class RowPlace : uint8_t { Unset, Settings, Binds, Browser, HostWindow, PlayersPage, FileOnly };
struct PlaceEntry {
    RowPlace place;
    const char* why;  // a file-only row's reason, else null
};
constexpr std::array<PlaceEntry, kRowCountIndex> BuildRowPlaces() {
    std::array<PlaceEntry, kRowCountIndex> a{};
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_FONTROLE(ident, key, suffix, defFam, desc)
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, where)                                                                                     \
    a[RowIndex_##ident] = (a[RowIndex_##ident].place != RowPlace::Unset ? throw "a row has two places"              \
                                                                        : PlaceEntry{RowPlace::where, nullptr});
#define CFG_FILE_ONLY(ident, why)                                                                                   \
    a[RowIndex_##ident] = (a[RowIndex_##ident].place != RowPlace::Unset ? throw "a row has two places"              \
                                                                        : PlaceEntry{RowPlace::FileOnly, why});
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_SCOPE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
    return a;
}
constexpr auto kRowPlaces = BuildRowPlaces();

// ---- the constexpr compile gate (arc 3) -------------------------------------
constexpr bool CEq(const char* a, const char* b) {
    while (*a && *b && *a == *b) { ++a; ++b; }
    return *a == *b;
}
constexpr bool CPrefix(const char* s, const char* prefix) {
    while (*prefix) {
        if (*s != *prefix) return false;
        ++s; ++prefix;
    }
    return true;
}
// Exact (case-sensitive) token membership in a '|'-joined list. Registry
// defaults are written canonical, so cs equality is the right gate here (the
// RUNTIME matcher stays ci -- that is the user-input side).
constexpr bool TokenInList(const char* list, const char* tok) {
    while (*list) {
        const char* t = tok;
        while (*list && *list != '|' && *t && *list == *t) { ++list; ++t; }
        if ((*list == '\0' || *list == '|') && *t == '\0') return true;
        while (*list && *list != '|') ++list;
        if (*list == '|') ++list;
    }
    return false;
}
constexpr bool SectionKnown(const char* sec) {
    for (size_t i = 0; i < kSectionCount; ++i)
        if (CEq(sec, kSectionOrder[i])) return true;
    return false;
}

// Font-role row indices, .inc order (expansion for the coherence check).
constexpr size_t kFontRoleRowIndex[] = {
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) RowIndex_##ident,
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
};
static_assert(sizeof(kFontRoleRowIndex) / sizeof(kFontRoleRowIndex[0]) == kFontRoleCount,
              "font-role rows and kFontRoleKeys must stay in lockstep");

// The defS catalog-safety guard (arc 4): no ';' anywhere (the inline-comment
// strip could truncate the value on read-back), no edge whitespace (the lexer
// edge-trims -- the stored default would not round-trip), no leading '"' (the
// reader would take it as a quoted value), no CR/LF.
constexpr bool DefSCatalogSafe(const char* s) {
    if (!s || !*s) return true;  // empty defaults are legal (round-trip as present-empty)
    const char* p = s;
    if (*p == ' ' || *p == '\t' || *p == '"') return false;
    const char* last = p;
    while (*p) {
        if (*p == ';' || *p == '\r' || *p == '\n') return false;
        last = p;
        ++p;
    }
    return !(*last == ' ' || *last == '\t');
}

constexpr bool ValidateRows() {
    for (size_t i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        if (!r.key || !*r.key || !SectionKnown(r.section)) return false;
        // Every row carries human text for the catalog.
        if (!r.desc || !*r.desc) return false;
        if ((r.kind == Kind::String || r.kind == Kind::Enum) && !DefSCatalogSafe(r.defS))
            return false;
        switch (r.kind) {
            case Kind::Int:
                if (static_cast<double>(r.defI) < r.lo || static_cast<double>(r.defI) > r.hi)
                    return false;
                break;
            case Kind::Float:
                if (static_cast<double>(r.defF) < r.lo || static_cast<double>(r.defF) > r.hi)
                    return false;
                break;
            case Kind::Enum:
                if (!r.tokens || !r.defS) return false;
                // "" = the unset sentinel, allowed ONLY for the allowlisted key.
                if (CEq(r.defS, "")) {
                    if (!CEq(r.key, "net.role")) return false;
                } else if (!TokenInList(r.tokens, r.defS)) {
                    return false;
                }
                // A fail value is a fail-closed row's token, and a server row must name one: its session layer holds it.
                if (r.failS && (!r.failClosed || !TokenInList(r.tokens, r.failS))) return false;
                if (r.failClosed && (kRowFlags[i] & kRowServer) && !r.failS) return false;
                break;
            case Kind::String:
                if (!r.defS) return false;
                break;
            case Kind::Flag:
            case Kind::Identity:
                break;
        }
    }
    // The joined font-token literal and the token array cannot drift.
    for (size_t i = 0; i < kFontFamilyCount; ++i)
        if (!TokenInList(kFontFamilyTokensJoined, kFontFamilyTokens[i])) return false;
    // Font-role coherence: key == "ui.font." + kFontRoleKeys[i] IN ORDER, and
    // the row default token == kFontFamilyTokens[kFontRoleDefaultFamily[i]].
    for (size_t i = 0; i < kFontRoleCount; ++i) {
        const Row& r = kRows[kFontRoleRowIndex[i]];
        if (!CPrefix(r.key, "ui.font.")) return false;
        if (!CEq(r.key + 8, kFontRoleKeys[i])) return false;
        const int fam = kFontRoleDefaultFamily[i];
        if (fam < 0 || static_cast<size_t>(fam) >= kFontFamilyCount) return false;
        if (!CEq(r.defS, kFontFamilyTokens[fam])) return false;
    }
    return true;
}
static_assert(ValidateRows(), "config registry row table is incoherent (default/range/token/fail value/font-role)");

// The player-limit row offers only choices a session can seat: every token is a whole number from 1
// to the ceiling (kMaxPeers), so a raise of the ceiling is the only way a larger choice appears.
constexpr bool MaxPlayersChoicesFit() {
    const char* p = kRows[RowIndex_net_max_players].tokens;
    long cur = 0;
    bool any = false;
    for (;; ++p) {
        if (*p >= '0' && *p <= '9') {
            cur = cur * 10 + (*p - '0');
            any = true;
        } else if (*p == '|' || *p == '\0') {
            if (!any || cur < 1 || cur > coop::players::kMaxPeers) return false;
            cur = 0;
            any = false;
            if (*p == '\0') return true;
        } else {
            return false;
        }
    }
}
static_assert(MaxPlayersChoicesFit(), "net.max_players offers a choice above the player ceiling (kMaxPeers)");

}  // namespace

// ---- expansion 3: the typed handle definitions ------------------------------
namespace rows {
#define CFG_FLAG(ident, key, section, defB, envVar, desc) \
    const FlagRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc) \
    const IntRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc) \
    const FloatRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc) \
    const EnumRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc) \
    const FailClosedEnumRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc) \
    const StringRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_IDENTITY(ident, key, section, desc) \
    const IdentityRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) \
    const EnumRow ident{&kRows[RowIndex_##ident], detail::RegistryDef::K()};
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
}  // namespace rows

namespace {
// The per-role Enum handles in Role order (FontRoleRow's backing).
const EnumRow* const kFontRoleRows[] = {
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) &rows::ident,
#define CFG_ROWFLAGS(ident, flags)
#define CFG_LABEL(ident, text)
#define CFG_SCOPE(ident, scope)
#define CFG_PLACE(ident, place)
#define CFG_FILE_ONLY(ident, why)
#define CFG_BOUND(ident, kind, text)
#define CFG_DEV_DEFAULT_SCOPE
#define CFG_DEV_END
#include "coop/config/config_registry_rows.inc"
#undef CFG_DEV_END
#undef CFG_DEV_DEFAULT_SCOPE
#undef CFG_BOUND
#undef CFG_SCOPE
#undef CFG_FILE_ONLY
#undef CFG_PLACE
#undef CFG_LABEL
#undef CFG_ROWFLAGS
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
#undef CFG_FONTROLE
};
}  // namespace

const EnumRow& FontRoleRow(size_t roleIdx) {
    // Bounds: callers index by ui::fonts::Role, static_asserted to
    // kFontRoleCount; clamp defensively all the same.
    if (roleIdx >= kFontRoleCount) roleIdx = 0;
    return *kFontRoleRows[roleIdx];
}

const Row* Rows(size_t& count) {
    count = kRowCount;
    return kRows;
}

const Row* FindRow(const char* key) {
    if (!key || !*key) return nullptr;
    for (const Row& r : kRows)
        if (_stricmp(r.key, key) == 0) return &r;
    return nullptr;
}

const char* RetiredKeyNote(const char* key) {
    if (!key) return nullptr;
    struct Retired { const char* key; const char* note; };
    // Keep the newest first; a line stays here for as long as an ini written by
    // the build that had the key could still be on someone's disk.
    static const Retired kRetired[] = {
        { "ui.font.net",
          "retired when the network stats became lines of the game's own HUD, which use the HUD's font, "
          "so there is no mod font to choose for them. This line does nothing now and is safe to "
          "remove." },
        { "ui.font.toast",
          "retired because nothing drew with it -- the notices are the game's own popups, in the "
          "game's font. This line does nothing now and is safe to remove." },
        { "ui.font.nameplate",
          "retired when the nameplate became a widget of the game's own UI, which uses the game's "
          "font, so there is no mod font to choose for it. This line does nothing now and is safe "
          "to remove." },
        { "browser_native",
          "retired when the older overlay server browser was removed -- the native in-game browser is the "
          "only one now. This line does nothing and is safe to remove." },
        { "net.masters",
          "retired when the server browser went back to one official master plus a Custom "
          "one -- the first address in this list that is not the project's own was carried "
          "into net.master_custom at that launch. This line does nothing now and is safe to "
          "remove." },
        { "net.master.custom",
          "retired when the server browser got its Custom tab -- a master of your own is "
          "now the address in net.master_custom, picked with its tab in the browser. This "
          "line does nothing now and is safe to remove." },
        { "warn.perf_mods",
          "retired in b146 together with the frame-rate notice it controlled -- the mod "
          "census now only writes a line to multivoid.log and never interrupts you. This "
          "line does nothing now and is safe to remove." },
        { "player_guid",
          "retired in b144 -- your player identity moved to the file "
          "multivoid_identity.key in the mod's own folder (Mods\\Multivoid), which "
          "cannot be copied out of a screenshot. This line does nothing now and is "
          "safe to remove." },
        { "net.identity",
          "retired in b144 -- a peer's network name is now its own identity key, "
          "so there is nothing left to configure. Safe to remove." },
    };
    for (const Retired& r : kRetired)
        if (_stricmp(key, r.key) == 0) return r.note;
    return nullptr;
}

// Named rows rather than a spelling rule, so the list has the failure mode of going STALE: a
// credential row renamed without touching this array stops matching and its value starts reaching
// the log. CredentialKeys exposes the array so a caller can check each name still resolves to a
// row, which is a louder failure than a silently unredacted password.
constexpr const char* const kCredentials[] = {
    "net.lobby_password",    // the secret a locked lobby requires
    "net.join_password",     // the secret a joiner offers
    "net.signaling_token",   // the relay's bearer
    "net.turn_pass",         // the TURN credential
    "net.turn_user",         // the TURN account name: a credential of the pair, so not quoted
};

// The scope marks, checked by the compiler (Source declares FCVAR_REPLICATED and FCVAR_PROTECTED
// on the cvar itself and keeps the two apart, iconvar.h:62, 46). Both lists are lowercase by the
// registry's rule (Row::key), so the exact compare is IsCredentialKey's case-insensitive test.
namespace {
constexpr size_t CLen(const char* s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
constexpr bool ReplicatedImpliesServer() {
    for (size_t i = 0; i < kRowCount; ++i)
        if ((kRowFlags[i] & kRowReplicated) && !(kRowFlags[i] & kRowServer)) return false;
    return true;
}
constexpr bool NoLabelledIdentity() {
    for (size_t i = 0; i < kRowLabelCount; ++i)
        if (kRowLabels[i].row->kind == Kind::Identity) return false;
    return true;
}
constexpr bool NoReplicatedCredential() {
    for (size_t i = 0; i < kRowCount; ++i) {
        if (!(kRowFlags[i] & kRowReplicated)) continue;
        for (const char* c : kCredentials)
            if (CEq(kRows[i].key, c)) return false;
    }
    return true;
}
constexpr bool NoCredentialAddress() {
    for (size_t i = 0; i < kRowCount; ++i) {
        if (!(kRowFlags[i] & kRowAddress)) continue;
        for (const char* c : kCredentials)
            if (CEq(kRows[i].key, c)) return false;
    }
    return true;
}
constexpr bool NoServerAddress() {
    for (size_t i = 0; i < kRowCount; ++i)
        if ((kRowFlags[i] & kRowServer) && (kRowFlags[i] & kRowAddress)) return false;
    return true;
}
constexpr bool NotifyImpliesReplicated() {
    for (size_t i = 0; i < kRowCount; ++i)
        if ((kRowFlags[i] & kRowNotify) && !(kRowFlags[i] & kRowReplicated)) return false;
    return true;
}
constexpr bool NoNotifyAddress() {
    for (size_t i = 0; i < kRowCount; ++i)
        if ((kRowFlags[i] & kRowNotify) && (kRowFlags[i] & kRowAddress)) return false;
    return true;
}
constexpr bool NotifyIsLabelled() {
    for (size_t i = 0; i < kRowCount; ++i) {
        if (!(kRowFlags[i] & kRowNotify)) continue;
        bool labelled = false;
        for (size_t j = 0; j < kRowLabelCount; ++j)
            if (kRowLabels[j].row == &kRows[i]) labelled = true;
        if (!labelled) return false;
    }
    return true;
}
constexpr bool NotifyIsScalar() {
    for (size_t i = 0; i < kRowCount; ++i) {
        if (!(kRowFlags[i] & kRowNotify)) continue;
        const Kind k = kRows[i].kind;
        if (k != Kind::Flag && k != Kind::Int && k != Kind::Float && k != Kind::Enum) return false;
    }
    return true;
}
constexpr bool ReplicatedKeysFitTheWire() {
    for (size_t i = 0; i < kRowCount; ++i)
        if ((kRowFlags[i] & kRowReplicated) && CLen(kRows[i].key) > kServerSettingKeyMax)
            return false;
    return true;
}
constexpr bool ReplicatedDefaultsFitTheWire() {
    for (size_t i = 0; i < kRowCount; ++i)
        if ((kRowFlags[i] & kRowReplicated) && kRows[i].defS &&
            CLen(kRows[i].defS) > kServerSettingTextMax)
            return false;
    return true;
}

// The declared scopes against the flags. The flags are what the readers ask (IsServerScope and the rest), so the
// scope is the claim and the flags are the proof: a row that says it is one thing and carries the flags of another
// does not build.
constexpr RowScope ScopeAt(size_t i) { return static_cast<RowScope>(kRowScopes.scopes[i]); }
constexpr bool EveryRowHasAScope() {
    for (size_t i = 0; i < kRowCount; ++i)
        if (kRowScopes.scopes[i] == kScopeUnset) return false;
    return true;
}
constexpr bool ServerScopeIsServerAndReplicated() {
    for (size_t i = 0; i < kRowCount; ++i)
        if (ScopeAt(i) == RowScope::Server &&
            (kRowFlags[i] & (kRowServer | kRowReplicated)) != (kRowServer | kRowReplicated))
            return false;
    return true;
}
// A Host row is the hosting machine's own call and is never sent to the players, but for two: the session layer of a joiner
// holds whether other builds may join (R5, the admission rule) and how many players the server seats, so those rows are
// replicated. No screen of a joiner shows either today.
constexpr bool HostScopeIsNotReplicated() {
    for (size_t i = 0; i < kRowCount; ++i)
        if (ScopeAt(i) == RowScope::Host && (kRowFlags[i] & kRowReplicated) &&
            i != RowIndex_net_allow_other_builds && i != RowIndex_net_max_players)
            return false;
    return true;
}
constexpr bool OnlyServerAndHostCarryServerFlags() {
    for (size_t i = 0; i < kRowCount; ++i) {
        const RowScope s = ScopeAt(i);
        if ((s == RowScope::Player || s == RowScope::Machine || s == RowScope::Dev) &&
            (kRowFlags[i] & (kRowServer | kRowReplicated)))
            return false;
    }
    return true;
}
// A product row says where a player changes it, or why only the file does; a Dev row needs neither.
constexpr bool EveryProductRowHasAPlace() {
    for (size_t i = 0; i < kRowCount; ++i) {
        if (ScopeAt(i) == RowScope::Dev) continue;
        const PlaceEntry& p = kRowPlaces[i];
        if (p.place == RowPlace::Unset) return false;
        if (p.place == RowPlace::FileOnly && (!p.why || !*p.why)) return false;
    }
    return true;
}
// A Player row has one bound and no other row has any; CFG_BOUND on a row twice does not compile.
constexpr bool PlayerRowsAreBoundedAlone() {
    for (size_t i = 0; i < kRowCount; ++i)
        if ((ScopeAt(i) == RowScope::Player) != (kRowScopes.bounds[i].text != nullptr)) return false;
    return true;
}
}  // namespace
static_assert(ReplicatedImpliesServer(), "a kRowReplicated row must also be kRowServer");
static_assert(NoLabelledIdentity(), "a labelled row must not be Kind::Identity: a pane has no drawer for it");
static_assert(NoReplicatedCredential(), "a credential row must never be kRowReplicated");
static_assert(NoCredentialAddress(), "a credential row must never be kRowAddress");
static_assert(NoServerAddress(),
              "a kRowServer row must never be kRowAddress: the action log writes a server setting's value as it is");
static_assert(NotifyImpliesReplicated(), "a notify row must be replicated");
static_assert(NoNotifyAddress(), "a notify row is never an address row");
static_assert(NotifyIsLabelled(), "a notify row must be labelled");
static_assert(NotifyIsScalar(), "a notify row must be a flag, int, float or enum");
static_assert(ReplicatedKeysFitTheWire(),
              "a kRowReplicated row's key is longer than kServerSettingKeyMax");
static_assert(ReplicatedDefaultsFitTheWire(),
              "a kRowReplicated row's default text is longer than kServerSettingTextMax");
static_assert(EveryRowHasAScope(), "a product row has no CFG_SCOPE line");
static_assert(EveryProductRowHasAPlace(), "a product row needs a CFG_PLACE line, or CFG_FILE_ONLY with its reason");
static_assert(ServerScopeIsServerAndReplicated(), "a Server-scope row must carry kRowServer and kRowReplicated");
static_assert(HostScopeIsNotReplicated(),
              "a Host-scope row must not be kRowReplicated (net_allow_other_builds and net_max_players are the exceptions)");
static_assert(OnlyServerAndHostCarryServerFlags(),
              "a Player, Machine or Dev row must carry neither kRowServer nor kRowReplicated");
static_assert(PlayerRowsAreBoundedAlone(), "every Player-scope row needs one CFG_BOUND, and no other row may have one");

const char* const* CredentialKeys(size_t& count) {
    count = sizeof(kCredentials) / sizeof(kCredentials[0]);
    return kCredentials;
}

bool IsCredentialKey(const char* key) {
    if (!key) return false;
    for (const char* c : kCredentials)
        if (_stricmp(key, c) == 0) return true;
    return false;
}

namespace {
// The table position of `row`; false for null and for any pointer outside the table. std::less: a total
// order over pointers, so a pointer outside the table is simply "outside".
bool IndexOfRow(const Row* row, size_t& index) {
    const std::less<const Row*> before;
    if (!row || before(row, kRows) || !before(row, kRows + kRowCount)) return false;
    index = static_cast<size_t>(row - kRows);
    return true;
}
}  // namespace

unsigned RowFlags(const Row* row) {
    size_t i = 0;
    return IndexOfRow(row, i) ? kRowFlags[i] : 0;
}

bool ScopeOf(const Row* row, RowScope& out) {
    size_t i = 0;
    if (!IndexOfRow(row, i)) return false;
    out = ScopeAt(i);
    return true;
}

const RowBound* BoundOf(const Row* row) {
    size_t i = 0;
    if (!IndexOfRow(row, i) || !kRowScopes.bounds[i].text) return nullptr;
    return &kRowScopes.bounds[i];
}

bool IsServerScope(const Row* row) { return (RowFlags(row) & kRowServer) != 0; }

bool IsReplicated(const Row* row) { return (RowFlags(row) & kRowReplicated) != 0; }

bool IsLive(const Row* row) { return (RowFlags(row) & kRowLive) != 0; }

bool IsAddressRow(const Row* row) { return row && (RowFlags(row) & kRowAddress) != 0; }

bool IsNotify(const Row* row) { return (RowFlags(row) & kRowNotify) != 0; }

std::string ValueForLog(const Row* row, std::string_view value) {
    if (!row) return "<not shown>";
    if (row->kind == Kind::Identity || IsCredentialKey(row->key)) return "<set>";
    if (IsAddressRow(row)) {
        if (value == (row->defS ? row->defS : "")) return std::string(value);
        return ue_wrap::log::Addr(value);
    }
    const unsigned flags = RowFlags(row);
    if ((flags & (kRowPersonName | kRowPersonText)) != 0) {
        if (value == (row->defS ? row->defS : "")) return std::string(value);
        return (flags & kRowPersonName) != 0 ? ue_wrap::log::Name(value) : ue_wrap::log::Text(value);
    }
    return std::string(value);
}

const char* RowLabel(const Row* row) {
    for (const RowLabelEntry& e : kRowLabels)
        if (e.row == row) return e.label;
    return nullptr;
}

bool IsKnownKey(const char* key) {
    // Since arc 3 the ui.font.<role> family are REAL rows -- one lookup.
    return FindRow(key) != nullptr;
}

}  // namespace coop::config_registry
