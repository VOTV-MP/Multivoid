// coop/config/config_registry_annotations.cpp -- what the row list says about a row besides its value: the flags, the
// plain-English name, the file-only sentence, the scope and the bound, the place where a player changes it. Each is one
// more expansion of config_registry_rows.inc into an array beside the table, with the static_asserts that hold it against
// the table and against one another, and the accessors that answer from it. See coop/config/config_registry.h.

#include "coop/config/config_registry.h"

#include "config_registry_table.h"

#include <array>
#include <functional>

namespace coop::config_registry {

using namespace table;

namespace {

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
#define CFG_ROWFLAGS(ident, flags) \
    a[RowIndex_##ident] = (a[RowIndex_##ident] != 0 ? throw "a row is marked twice" : (flags));
#include "coop/config/config_registry_rows.inc"
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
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
#define CFG_LABEL(ident, text) {&kRows[RowIndex_##ident], text},
#include "coop/config/config_registry_rows.inc"
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
};
constexpr size_t kRowLabelCount = sizeof(kRowLabels) / sizeof(kRowLabels[0]);
constexpr bool RowsLabelledOnce() {
    for (size_t i = 0; i < kRowLabelCount; ++i)
        for (size_t j = i + 1; j < kRowLabelCount; ++j)
            if (kRowLabels[i].row == kRowLabels[j].row) throw "a row is labelled twice";
    return true;
}
static_assert(RowsLabelledOnce(), "a row is labelled twice");

// ---- the sentences only the file's reader needs (CFG_FILE_NOTE lines, by row identifier) ----------------------
struct RowNoteEntry {
    const Row* row;
    const char* note;
};
constexpr RowNoteEntry kRowNotes[] = {
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_FILE_NOTE(ident, text) {&kRows[RowIndex_##ident], text},
#include "coop/config/config_registry_rows.inc"
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
};

// ---- the words a String row's value is made of (CFG_WORDS lines, by row identifier) --------------------------
struct RowWordsEntry {
    const Row* row;
    RowWords words;
};
constexpr RowWordsEntry kRowWords[] = {
#define CFG_FLAG(ident, key, section, defB, envVar, desc)
#define CFG_INT(ident, key, section, defI, lo, hi, envVar, desc)
#define CFG_FLOAT(ident, key, section, defF, lo, hi, envVar, desc)
#define CFG_ENUM(ident, key, section, defS, tokens, envVar, desc)
#define CFG_ENUM_FAILCLOSED(ident, key, section, defS, tokens, failS, envVar, desc)
#define CFG_STRING(ident, key, section, defS, envVar, seeded, desc)
#define CFG_IDENTITY(ident, key, section, desc)
#define CFG_WORDS(ident, alone, list) {&kRows[RowIndex_##ident], {alone, list}},
#include "coop/config/config_registry_rows.inc"
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
};
constexpr bool HasWords(const Row* row) {
    for (const RowWordsEntry& e : kRowWords)
        if (e.row == row) return true;
    return false;
}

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
#define CFG_SCOPE(ident, which) \
    t.scopes[RowIndex_##ident] = (t.scopes[RowIndex_##ident] != kScopeUnset ? throw "a row has two scopes" \
                                                                            : static_cast<uint8_t>(RowScope::which));
#define CFG_BOUND(ident, bkind, btext) \
    t.bounds[RowIndex_##ident] = (t.bounds[RowIndex_##ident].text != nullptr ? throw "a row has two bounds" \
                                                                             : RowBound{BoundKind::bkind, btext});
#define CFG_DEV_DEFAULT_SCOPE devFrom = seen;
#define CFG_DEV_END devTo = seen;
#include "coop/config/config_registry_rows.inc"
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
    for (size_t i = devFrom; i < devTo; ++i)
        if (t.scopes[i] == kScopeUnset) t.scopes[i] = static_cast<uint8_t>(RowScope::Dev);
    return t;
}
constexpr ScopeTable kRowScopes = BuildRowScopes();

// ---- where a player changes each row (CFG_PLACE and CFG_FILE_ONLY lines, by row identifier) ----------------------
// A line naming no row does not compile (RowIndex_<ident>), and a row placed twice throws in constant evaluation.
// settings_rows_gate.py holds that each product row has one, and that the Settings places are the screen's table.
// HostTools is the host's tools behind F1.
enum class RowPlace : uint8_t { Unset, Settings, Binds, Browser, HostWindow, PlayersPage, HostTools, FileOnly };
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
#define CFG_PLACE(ident, where)                                                                                     \
    a[RowIndex_##ident] = (a[RowIndex_##ident].place != RowPlace::Unset ? throw "a row has two places"              \
                                                                        : PlaceEntry{RowPlace::where, nullptr});
#define CFG_FILE_ONLY(ident, why)                                                                                   \
    a[RowIndex_##ident] = (a[RowIndex_##ident].place != RowPlace::Unset ? throw "a row has two places"              \
                                                                        : PlaceEntry{RowPlace::FileOnly, why});
#include "coop/config/config_registry_rows.inc"
#undef CFG_FLAG
#undef CFG_INT
#undef CFG_FLOAT
#undef CFG_ENUM
#undef CFG_ENUM_FAILCLOSED
#undef CFG_STRING
#undef CFG_IDENTITY
    return a;
}
constexpr auto kRowPlaces = BuildRowPlaces();

// ---- the asserts over the annotations --------------------------------------
// The scope marks, checked by the compiler (Source declares FCVAR_REPLICATED and FCVAR_PROTECTED
// on the cvar itself and keeps the two apart, iconvar.h:62, 46). Both lists are lowercase by the
// registry's rule (Row::key), so the exact compare is IsCredentialKey's case-insensitive test.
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
constexpr bool NotifyIsScalarOrWorded() {
    for (size_t i = 0; i < kRowCount; ++i) {
        if (!(kRowFlags[i] & kRowNotify)) continue;
        const Kind k = kRows[i].kind;
        if (k == Kind::String && HasWords(&kRows[i])) continue;
        if (k != Kind::Flag && k != Kind::Int && k != Kind::Float && k != Kind::Enum) return false;
    }
    return true;
}
constexpr bool WordsOnStringRows() {
    for (const RowWordsEntry& e : kRowWords)
        if (e.row->kind != Kind::String) return false;
    return true;
}
// A result row is the host's to send and nobody's to set: replicated, a String with no environment twin, and nothing a
// screen or a chat line draws it by.
constexpr bool ResultRowsAreBare() {
    for (size_t i = 0; i < kRowCount; ++i) {
        if (!(kRowFlags[i] & kRowResult)) continue;
        if (!(kRowFlags[i] & kRowReplicated) || (kRowFlags[i] & kRowNotify)) return false;
        if (kRows[i].kind != Kind::String || kRows[i].envVar) return false;
        for (size_t j = 0; j < kRowLabelCount; ++j)
            if (kRowLabels[j].row == &kRows[i]) return false;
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
        if (kRowFlags[i] & kRowResult) {
            if (p.place != RowPlace::Unset) return false;
            continue;
        }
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
// A server-scope fail-closed row's session layer holds its fail value when nothing valid answers below it.
constexpr bool ServerFailClosedRowsNameAFailValue() {
    for (size_t i = 0; i < kRowCount; ++i)
        if (kRows[i].kind == Kind::Enum && kRows[i].failClosed && (kRowFlags[i] & kRowServer) && !kRows[i].failS)
            return false;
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
static_assert(NotifyIsScalarOrWorded(), "a notify row must be a flag, int, float or enum, or a String with declared words");
static_assert(WordsOnStringRows(), "only a String row has declared words");
static_assert(ResultRowsAreBare(), "a result row is a replicated String with no env twin, label or notify");
static_assert(ReplicatedKeysFitTheWire(),
              "a kRowReplicated row's key is longer than kServerSettingKeyMax");
static_assert(ReplicatedDefaultsFitTheWire(),
              "a kRowReplicated row's default text is longer than kServerSettingTextMax");
static_assert(EveryRowHasAScope(), "a product row has no CFG_SCOPE line");
static_assert(EveryProductRowHasAPlace(), "a product row needs a CFG_PLACE line, or CFG_FILE_ONLY with its reason; a result row none");
static_assert(ServerScopeIsServerAndReplicated(), "a Server-scope row must carry kRowServer and kRowReplicated");
static_assert(HostScopeIsNotReplicated(),
              "a Host-scope row must not be kRowReplicated (net_allow_other_builds and net_max_players are the exceptions)");
static_assert(OnlyServerAndHostCarryServerFlags(),
              "a Player, Machine or Dev row must carry neither kRowServer nor kRowReplicated");
static_assert(PlayerRowsAreBoundedAlone(), "every Player-scope row needs one CFG_BOUND, and no other row may have one");
static_assert(ServerFailClosedRowsNameAFailValue(), "a server-scope fail-closed row names no fail value");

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

bool IsInSettings(const Row* row) {
    size_t i = 0;
    return IndexOfRow(row, i) && kRowPlaces[i].place == RowPlace::Settings;
}

bool IsLive(const Row* row) { return (RowFlags(row) & kRowLive) != 0; }

bool IsAddressRow(const Row* row) { return row && (RowFlags(row) & kRowAddress) != 0; }

bool IsNotify(const Row* row) { return (RowFlags(row) & kRowNotify) != 0; }

bool IsResultRow(const Row* row) { return (RowFlags(row) & kRowResult) != 0; }

size_t ServerRuleCount() {
    size_t n = 0;
    for (size_t i = 0; i < kRowCount; ++i)
        if (ScopeAt(i) == RowScope::Server && !(kRowFlags[i] & kRowResult)) ++n;
    return n;
}

const RowWords* WordsOf(const Row* row) {
    for (const RowWordsEntry& e : kRowWords)
        if (e.row == row) return &e.words;
    return nullptr;
}

const char* RowLabel(const Row* row) {
    for (const RowLabelEntry& e : kRowLabels)
        if (e.row == row) return e.label;
    return nullptr;
}

const char* RowFileNote(const Row* row) {
    for (const RowNoteEntry& e : kRowNotes)
        if (e.row == row) return e.note;
    return nullptr;
}

}  // namespace coop::config_registry
