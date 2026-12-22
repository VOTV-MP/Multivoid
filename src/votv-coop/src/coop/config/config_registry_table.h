// coop/config/config_registry_table.h -- the row table itself, as the two files of the registry share it (a private header:
// src tree, not include/): each row's position, the table, the names of the credential rows. config_registry.cpp checks the
// table and mints the typed handles from it; config_registry_annotations.cpp holds what the row list says about a row and
// answers for it. The arrays are inline: there is one table, so a row pointer means the same row in both files.

#pragma once

#include "coop/config/config_row.h"

#include "coop/net/connect_history.h"  // History::kMaxStamps, the cap row's upper bound
#include "coop/net/protocol.h"  // kDefaultPort (row defaults ALIAS the one owning constant)
#include "coop/player/slot_count.h"  // kMaxPeers, the bound of the player-limit row's choices

#include <cstddef>

namespace coop::config_registry::table {

inline constexpr double kNoRange = 0.0;

// The Enum token list for the ui.font.<role> rows: the SAME families as
// kFontFamilyTokens, as one pipe-joined literal (ValidateRows pins each array
// token into this list, so the two spellings cannot drift).
inline constexpr const char* kFontFamilyTokensJoined = "jetbrains|roboto|cascadia|fixedsys";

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
#include "coop/config/config_registry_rows.inc"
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
inline constexpr Row kRows[] = {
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
inline constexpr size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);
static_assert(kRowCount == kRowCountIndex, "index enum and row table drifted");

// Named rows rather than a spelling rule, so the list has the failure mode of going STALE: a
// credential row renamed without touching this array stops matching and its value starts reaching
// the log. CredentialKeys exposes the array so a caller can check each name still resolves to a
// row, which is a louder failure than a silently unredacted password.
inline constexpr const char* const kCredentials[] = {
    "net.lobby_password",    // the secret a locked lobby requires
    "net.join_password",     // the secret a joiner offers
    "net.signaling_token",   // the relay's bearer
    "net.turn_pass",         // the TURN credential
    "net.turn_user",         // the TURN account name: a credential of the pair, so not quoted
};

inline constexpr bool CEq(const char* a, const char* b) {
    while (*a && *b && *a == *b) { ++a; ++b; }
    return *a == *b;
}

}  // namespace coop::config_registry::table
