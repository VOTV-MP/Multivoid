// coop/config/config_registry.h -- the declarative config registry, the single source for
// per-key config metadata: the canonical key spelling and its multivoid.ini section; the
// value kind (flag, int, float, enum, free string, minted identity) with the numeric range or
// the enum token list; the typed default, aliasing the one owning constant where one exists
// (the default port, the official master URL), never a second copy; the twin environment
// variable (env beats ini); and the one seeded-active marker (net.nick). The ratchet: the
// only public read and write APIs (config.h) take the typed handles declared below, which
// are constructible only by the registry TU (a private-tag constructor), so a future
// producer cannot mint an unregistered key and a wrong-kind read is a compile error. The row
// list itself lives in config_registry_rows.inc, one list feeding both the table and the
// handles. ValidateRows (config_registry.cpp) is a constexpr compile gate: numeric defaults
// in range, enum defaults among the tokens (an empty-sentinel allowlist for net.role), font-role
// rows coherent in key, suffix and default family.

#pragma once

#include "coop/config/config_row.h"

#include "l10n/mark.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::config_registry {

// The wide twin, built from the one narrow constant (ASCII), never a second literal: the
// transcription drift this header exists to kill.
inline std::wstring MyNameDefaultW() {
    std::wstring w;
    for (const char* p = kMyNameDefault; *p; ++p) w.push_back(static_cast<wchar_t>(*p));
    return w;
}

// The row list. Completeness against the call-site universe is enforced by the ratchet
// itself (no string-keyed read or write API exists); the reverse direction, a row nobody
// references, is policed by .github/ci/registry_gate.ps1 in CI.
const Row* Rows(size_t& count);

// The first row whose key equals `key` case-insensitively, or null. For the schema's own
// machinery only (the unknown-key sweep and the writer classify keys discovered
// in the file, inherently by string), for the one receiver of a row named on the wire by
// its key, and for a server setting a person names (`/set`), as Source finds a cvar by name
// (one walk per received message or typed command, which is a person's act: cold). Its result
// feeds no typed Resolve, since typed handles cannot be built from it outside the registry TU.
const Row* FindRow(const char* key);

// True if `key` is a registry key (case-insensitive). The unknown-key report is the
// complement of this predicate.
bool IsKnownKey(const char* key);

// A key that used to be a real setting and was retired: the sentence a player should read
// instead of a typo warning, or null for a key this build never had. Keys get retired, and
// the settings sweep can only ask whether a key is in the registry, so every retirement
// would otherwise present a player with their own ini line as one this version does not know;
// the next retirement gets the same treatment for one added line. The row stays unknown, so
// the tidy-up still comments it; what changes is that the Settings file dialog leaves it out
// and the sweep's log says where the setting went.
const char* RetiredKeyNote(const char* key);

// True if this key's VALUE is a credential and must never reach a log. Named rows, not a guess at
// the spelling: a substring rule reads `perf_probe_bypass` and `roster_token_selftest` as secrets
// and would hide two dev settings a drill has to be able to confirm. One predicate: ValueForLog
// asks it, and every config printer prints through ValueForLog, so the tree cannot redact in one
// place and print in the other. CredentialKeys hands out the same list so a caller can check
// every name still resolves to a row; a rename that misses this array unredacts a password, so
// the staleness is worth one pass at boot.
bool IsCredentialKey(const char* key);
const char* const* CredentialKeys(size_t& count);

// The flags of `row` (a pointer into the row table; null or any other pointer: 0), and the
// questions asked of them (IsServerScope asks the kRowServer flag, not the RowScope). Reads of one constexpr array, no walk.
unsigned RowFlags(const Row* row);
bool IsServerScope(const Row* row);
bool IsReplicated(const Row* row);
// Whether a player changes `row` in the game's Settings screen (its CFG_PLACE line says so).
bool IsInSettings(const Row* row);
bool IsLive(const Row* row);
bool IsAddressRow(const Row* row);
bool IsNotify(const Row* row);

// The scope of `row`, or false for null and for any pointer outside the row table. One read of a constexpr array.
bool ScopeOf(const Row* row, RowScope& out);

// The bound of `row`, or null for a row with none (every row but a Player row) and for a pointer outside the table.
const RowBound* BoundOf(const Row* row);

// THE printed form of a config value, for every log line, ini line and report that quotes one: a
// null row (an unknown key) is "<not shown>"; an identity or credential row "<set>"; an address
// row as written when it equals the row's compiled default, else marked (ue_wrap::log::Addr);
// any other row the value. Pure; any thread. This log is pasted into bug reports.
std::string ValueForLog(const Row* row, std::string_view value);

// A plain-English name for a row a generated pane draws; the row's desc is its tooltip. A row
// without one is never drawn by a pane. Null for a row with no label, for null, and for any pointer
// not in the table. Declared with the row by CFG_LABEL in the row list; a walk of a handful of
// entries, cold.
const char* RowLabel(const Row* row);

// The sentence multivoid.ini.example prints after a row's description (CFG_FILE_NOTE): a fact only the file's reader
// needs, so it is in no screen and no catalogue. Null for a row without one.
const char* RowFileNote(const Row* row);

// The named handles, one per row, generated from config_registry_rows.inc (definitions in
// config_registry.cpp). Reference them qualified: using-directives, using-declarations and
// namespace aliases for this namespace are forbidden and CI-asserted, which is what makes
// the gate's reference census exact.
namespace rows {
#define CFG_FLAG(ident, key, section, defB, envVar, desc) extern const FlagRow ident;
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc) extern const IntRow ident;
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc) extern const FloatRow ident;
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc) extern const EnumRow ident;
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc) extern const FailClosedEnumRow ident;
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc) extern const StringRow ident;
#define CFG_IDENTITY(ident, key, section, desc) extern const IdentityRow ident;
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) extern const EnumRow ident;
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

// The composed ui.font.<role> family, real Enum rows.

// The per-role default family index, generated from the same rows; the per-role assignment
// lives in the row list only.
inline constexpr int kFontRoleDefaultFamily[] = {
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_FONTROLE(ident, key, suffix, defFam, desc) defFam,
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
static_assert(sizeof(kFontRoleDefaultFamily) / sizeof(kFontRoleDefaultFamily[0]) ==
                  kFontRoleCount,
              "font-role rows and kFontRoleKeys must stay in lockstep");

// The per-role Enum row handle, in Role order, for the fonts module's indexed read.
const EnumRow& FontRoleRow(size_t roleIdx);

}  // namespace coop::config_registry
