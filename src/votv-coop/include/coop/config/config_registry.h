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

#include "l10n/mark.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::config_registry {

// The default for my own display name wherever the local player's nick is resolved with
// nothing configured (env absent, ini absent). A fresh ini seeds a visible net.nick line
// meant to be seen and replaced, so the value's whole job is to announce itself as a
// placeholder rather than read as someone's name. Never used for other peers' missing nicks.
// The length matters: a nick is capped at kNickMaxChars codepoints and the host's arbiter
// appends a dense smallest-free suffix over the whole requested name as the stem; every
// fresh install seeds the same value, so a full lobby is the collision case by construction,
// and the longest name this produces (the default plus a one-digit suffix) must fit the cap.
// The arbiter also sizes its variants against the cap, so a longer default degrades
// gracefully, but keep a new default short enough not to rely on that.
inline constexpr const char* kMyNameDefault = "PlayerNickname";

// The wide twin, built from the one narrow constant (ASCII), never a second literal: the
// transcription drift this header exists to kill.
inline std::wstring MyNameDefaultW() {
    std::wstring w;
    for (const char* p = kMyNameDefault; *p; ++p) w.push_back(static_cast<wchar_t>(*p));
    return w;
}

// The canonical multivoid.ini section order: [net] first and [dev] last, the middle grouped
// by domain. Sections are decorative to the parser; this order exists for the human reading
// the file and for the writer's section placement in a headered file.
inline constexpr const char* kSectionOrder[] = {
    "net",     // multiplayer: nick, master, signaling, topology...
    "player",  // durable identity: player_guid, player_skin, nameplate, nick_color
    "ui",      // fonts, scale, panels
    "voice",   // devices, gates, volumes
    "world",   // the session's world, the host's to set: the backrooms
    "content", // what this client takes of the custom content a host offers
    "dev",    // dev/test flags -- deliberately last, out of casual sight
};
inline constexpr size_t kSectionCount = sizeof(kSectionOrder) / sizeof(kSectionOrder[0]);

// The per-key row table.

enum class Kind : unsigned char {
    Flag,      // truthiness: 1|true|yes|on / 0|false|no|off (ci); anything else = garbage
    Int,       // integer; valid iff the WHOLE string parses and lands in [lo, hi]
    Float,     // float; same whole-string + range rule
    Enum,      // one of `tokens` (ci, '|'-separated); anything else = garbage
    String,    // free string -- no value validation
    Identity,  // minted + persisted by the mod (player_guid / player_skin); no def
};

struct Row {
    const char* key;      // canonical spelling (all lowercase; no case-insensitive twins)
    const char* section;  // one of kSectionOrder
    Kind kind;
    double lo, hi;        // Int/Float validity range (unused otherwise)
    const char* tokens;   // Enum: "a|b|c" (ci). nullptr otherwise.
    const char* envVar;   // twin env var (env beats ini) or nullptr
    bool seededActive;    // the skeleton seeds the key with the name default (net.nick only)
    // The typed default: exactly the kind's member is meaningful; Identity rows have none.
    bool defB;
    long defI;
    float defF;
    const char* defS;     // Enum: the default token, empty meaning unset; String: the default; null otherwise
    // The catalog columns.
    const char* desc;     // catalog text, semantics only; tokens, range and env twin are emitted from the columns
    // A FAIL-CLOSED enum (CFG_ENUM_FAILCLOSED): a refused value, or an ini that cannot be read,
    // refuses what the row governs instead of standing in its default. Only its own handle type
    // reads it, so the default-taking ResolveEnum cannot be called on such a row at all.
    bool failClosed = false;
    // The token a fail-closed row's SESSION layer holds when nothing valid answers below it (a refused value, an ini
    // that cannot be read): it refuses what the row governs. Null for a row that never enters that layer; a
    // server-scope fail-closed row names one (config_registry.cpp).
    const char* failS = nullptr;
};

// The row list. Completeness against the call-site universe is enforced by the ratchet
// itself (no string-keyed read or write API exists); the reverse direction, a row nobody
// references, is policed by .github/ci/registry_gate.ps1 in CI.
const Row* Rows(size_t& count);

// The first row whose key equals `key` case-insensitively, or null. For the schema's own
// machinery only (the unknown-key sweep, the writer and the panel classify keys discovered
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
// would otherwise present a player with their own ini line flagged as a probable typo, in a
// popup, with no explanation; the next retirement gets the same treatment for one added
// line. The row stays unknown, so the tidy-up still removes it; what changes is that the
// panel can say where the setting went.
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

// A row's flags (the RowScope below is another thing; it must agree with them): whether it belongs to the server,
// whether its readers follow a set, and whether it names an address, declared with
// the row by CFG_ROWFLAGS in the row list: kRowServer = it belongs to the server being hosted;
// kRowReplicated = its session value is sent to every client (Source's FCVAR_REPLICATED,
// iconvar.h:55-62); replicated implies server.
// A replicated row is never a credential, and its key and its default fit the wire (static_asserts
// in config_registry.cpp); a value longer than kServerSettingTextMax is refused by SetValue at run
// time. kRowLive = every reader of the row follows a set (subscribed, or re-resolving at each use):
// a pane draws it without "Takes effect at the next session" (a server row) or "... next launch"
// (a local row). kRowAddress = its value can name a peer or a server: ValueForLog marks it unless
// it equals the row's compiled default. kRowNotify = a change of its value is announced to every
// player (Source's FCVAR_NOTIFY); a notify row is replicated, labelled, never a credential, never an
// address row, and its kind is Flag, Int, Float or Enum.
enum RowFlag : unsigned {
    kRowServer = 1u << 0,
    kRowReplicated = 1u << 1,
    kRowLive = 1u << 2,
    kRowAddress = 1u << 3,
    kRowNotify = 1u << 4,
    kRowPersonName = 1u << 5,  // its value is a player's name: ValueForLog marks it unless it is the row's default
    kRowPersonText = 1u << 6,  // its value is text a person wrote or named: marked the same way, as text
};

// The limits of a replicated row, the registry's facts so that this file needs no other header.
// A replicated row's key, at most (bytes): the wire's own key limit.
inline constexpr size_t kServerSettingKeyMax = 24;
// A replicated row's value, at most (bytes): what a `/set <key> <value>` line can carry after the
// word, the key and the space (command_sync.cpp pins the sum), which is less than the wire's value
// limit; the smaller bound rules.
inline constexpr size_t kServerSettingTextMax = 174;

// The flags of `row` (a pointer into the row table; null or any other pointer: 0), and the
// questions asked of them (IsServerScope asks the kRowServer flag, not the RowScope). Reads of one constexpr array, no walk.
unsigned RowFlags(const Row* row);
bool IsServerScope(const Row* row);
bool IsReplicated(const Row* row);
bool IsLive(const Row* row);
bool IsAddressRow(const Row* row);
bool IsNotify(const Row* row);

// Whose say a row's value is, declared with the row by CFG_SCOPE in the row list and checked against its flags
// by static_asserts in config_registry.cpp (the flags stay what the readers ask; the scope is what the flags must
// agree with). Server = the rules every player in a session lives by: kRowServer and kRowReplicated. Host = what
// the hosting machine decides alone (its admission, its listing, its secrets): never replicated, but for the one row
// whose value is shown to joiners. Player = a choice that shows in what other players see, hear or are told of me.
// Machine = my own machine's setting, nobody else sees its effect. Dev = a test or drill knob. A Server, Host or
// Dev row is bounded by nothing; a Player row names what limits it (CFG_BOUND).
enum class RowScope : uint8_t { Server, Host, Player, Machine, Dev };

// What limits a Player row: Key = the key of a Server or Host row that bounds it; Node = a permission node;
// Validated = a check the value passes on receipt; Pending = a bound still to be built, named by its work item;
// Unbounded = no bound, on purpose, with the reason.
enum class BoundKind : uint8_t { Key, Node, Validated, Pending, Unbounded };

struct RowBound {
    BoundKind kind;
    const char* text;  // never null on a row that has a bound
};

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

// The typed handles.

namespace detail {
// The private construction tag: only the registry TU can mint handles, so a row pointer from
// FindRow cannot be wrapped elsewhere.
struct RegistryCtorKey {
  private:
    constexpr RegistryCtorKey() = default;
    friend struct RegistryDef;
};
struct RegistryDef;  // defined in config_registry.cpp only
}  // namespace detail

struct FlagRow {
    const Row* row;
    constexpr FlagRow(const Row* r, detail::RegistryCtorKey) : row(r) {}
};
struct IntRow {
    const Row* row;
    constexpr IntRow(const Row* r, detail::RegistryCtorKey) : row(r) {}
};
struct FloatRow {
    const Row* row;
    constexpr FloatRow(const Row* r, detail::RegistryCtorKey) : row(r) {}
};
struct EnumRow {
    const Row* row;
    constexpr EnumRow(const Row* r, detail::RegistryCtorKey) : row(r) {}
};
// A fail-closed enum's handle (Row::failClosed): read only by coop::config::ResolveFailClosed.
struct FailClosedEnumRow {
    const Row* row;
    constexpr FailClosedEnumRow(const Row* r, detail::RegistryCtorKey) : row(r) {}
};
struct StringRow {
    const Row* row;
    constexpr StringRow(const Row* r, detail::RegistryCtorKey) : row(r) {}
};
// Identity rows have no read handle (the mint machinery reads them internally, in
// config.cpp); this handle exists for the write door only (WriteIniValue), so the mint persist and
// the skin picker go through a typed write, while a readable row's write is SetValue.
struct IdentityRow {
    const Row* row;
    constexpr IdentityRow(const Row* r, detail::RegistryCtorKey) : row(r) {}
};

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

// The composed ui.font.<role> family, real Enum rows.

// Role ini-key suffixes, in the font Role order (fonts.cpp asserts its role table against
// this count; ValidateRows pins each font-role row's key to this suffix, in this order).
inline constexpr const char* kFontRoleKeys[] = {
    "menu", "chat",
};
inline constexpr size_t kFontRoleCount = sizeof(kFontRoleKeys) / sizeof(kFontRoleKeys[0]);

// Font family ini tokens, in the font Family order (fonts.cpp consumes these by index; the
// token spelling lives only here).
inline constexpr const char* kFontFamilyTokens[] = {
    "jetbrains", "roboto", "cascadia", "fixedsys",
};
inline constexpr size_t kFontFamilyCount =
    sizeof(kFontFamilyTokens) / sizeof(kFontFamilyTokens[0]);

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
static_assert(sizeof(kFontRoleDefaultFamily) / sizeof(kFontRoleDefaultFamily[0]) ==
                  kFontRoleCount,
              "font-role rows and kFontRoleKeys must stay in lockstep");

// The per-role Enum row handle, in Role order, for the fonts module's indexed read.
const EnumRow& FontRoleRow(size_t roleIdx);

}  // namespace coop::config_registry
