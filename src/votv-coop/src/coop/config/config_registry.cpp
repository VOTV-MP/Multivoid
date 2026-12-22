// coop/config/config_registry.cpp -- the declarative per-key row table.
//
// See config_registry.h. The row LIST lives in config_registry_rows.inc (ONE
// list); the artifacts that are expansions of it cannot drift. config_registry_table.h holds the index
// enum and the Row table; this file holds the font-role row indices, the typed handle definitions and the
// font-role handle array, and ValidateRows(), the permanent constexpr compile gate on the table's own
// coherence. config_registry_annotations.cpp holds what the list says about a row (flags, labels, scopes
// and bounds, places) with the asserts over those.

#include "coop/config/config_registry.h"

#include "config_registry_table.h"

#include "ue_wrap/core/log.h"

#include <cstring>
#include <string>

namespace coop::config_registry {

using namespace table;

namespace detail {
// The only minting authority for typed handles (private-tag ctor; header).
struct RegistryDef {
    static constexpr RegistryCtorKey K() { return {}; }
};
}  // namespace detail

namespace {

// ---- the constexpr compile gate (arc 3) -------------------------------------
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
#include "coop/config/config_registry_rows.inc"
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
                // A fail value is a fail-closed row's token (a server row must name one: config_registry_annotations.cpp).
                if (r.failS && (!r.failClosed || !TokenInList(r.tokens, r.failS))) return false;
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
#include "coop/config/config_registry_rows.inc"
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
#include "coop/config/config_registry_rows.inc"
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

bool IsKnownKey(const char* key) {
    // Since arc 3 the ui.font.<role> family are REAL rows -- one lookup.
    return FindRow(key) != nullptr;
}

}  // namespace coop::config_registry
