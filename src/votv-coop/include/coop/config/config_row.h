// coop/config/config_row.h -- what a config row is made of: the section order, the value kinds, the Row itself, its flags, scope
// and bound, and the typed handles. The row list (config_registry_rows.inc), the
// table (config_registry_table.h) and the annotations stand on these; nothing here stands on them. The registry's
// questions and its named handles are config_registry.h, which includes this file.

#pragma once

#include <cstddef>
#include <cstdint>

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

// The canonical multivoid.ini section order: [net] first and [dev] last, the middle grouped
// by domain. Sections are decorative to the parser; this order exists for the human reading
// the file and for the writer's section placement in a headered file.
inline constexpr const char* kSectionOrder[] = {
    "net",     // multiplayer: nick, master, signaling, topology...
    "player",  // durable identity: player_guid, player_skin, nameplate, nick_color
    "ui",      // fonts, scale, panels
    "voice",   // devices, gates, volumes
    "world",   // the session's world, the host's to set: the backrooms
    "cheats",  // the cheat menu's and the free camera's keys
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
    // server-scope fail-closed row names one (config_registry_annotations.cpp).
    const char* failS = nullptr;
};

// A row's flags (the RowScope below is another thing; it must agree with them): whether it belongs to the server,
// whether its readers follow a set, and whether it names an address, declared with
// the row by CFG_ROWFLAGS in the row list: kRowServer = it belongs to the server being hosted;
// kRowReplicated = its session value is sent to every client (Source's FCVAR_REPLICATED,
// iconvar.h:55-62); replicated implies server.
// A replicated row is never a credential, and its key and its default fit the wire (static_asserts
// in config_registry_annotations.cpp); a value longer than kServerSettingTextMax is refused by SetValue at run
// time. kRowLive = every reader of the row follows a set (subscribed, or re-resolving at each use):
// a pane draws it without "Takes effect at the next session" (a server row) or "... next launch"
// (a local row). kRowAddress = its value can name a peer or a server: ValueForLog marks it unless
// it equals the row's compiled default. kRowNotify = a change of its value is announced to every
// player (Source's FCVAR_NOTIFY); a notify row is replicated, labelled, never a credential, never an
// address row, and its kind is Flag, Int, Float or Enum, or a String with declared words (RowWords).
enum RowFlag : unsigned {
    kRowServer = 1u << 0,
    kRowReplicated = 1u << 1,
    kRowLive = 1u << 2,
    kRowAddress = 1u << 3,
    kRowNotify = 1u << 4,
    kRowPersonName = 1u << 5,  // its value is a player's name: ValueForLog marks it unless it is the row's default
    kRowPersonText = 1u << 6,  // its value is text a person wrote or named: marked the same way, as text
    kRowGrantsCheats = 1u << 7,  // its value opens or closes cheats: of all callers, the operator alone sets it by command
    // What the mod's own logic came to on the host: sent to the clients and written by that logic alone
    // (config::SetResultRow). No setter, command, file line or environment variable gives it a value, and it has no
    // label, notify or place a player changes it at.
    kRowResult = 1u << 8,
};

// The words a String row's value is made of (CFG_WORDS): one of `alone`, or a comma list of the words of `list`, both
// '|'-separated, in any case and with spaces round each. A row with words takes no other text.
struct RowWords {
    const char* alone;
    const char* list;
};

// The limits of a replicated row, the registry's facts so that this file needs no other header.
// A replicated row's key, at most (bytes): the wire's own key limit.
inline constexpr size_t kServerSettingKeyMax = 24;
// A replicated row's value, at most (bytes): what a `/set <key> <value>` line can carry after the
// word, the key and the space (command_sync.cpp pins the sum), which is less than the wire's value
// limit; the smaller bound rules.
inline constexpr size_t kServerSettingTextMax = 174;

// Whose say a row's value is, declared with the row by CFG_SCOPE in the row list and checked against its flags
// by static_asserts in config_registry_annotations.cpp (the flags stay what the readers ask; the scope is what the flags must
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

}  // namespace coop::config_registry
