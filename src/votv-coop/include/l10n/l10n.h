// l10n/l10n.h -- the mod's own interface text in the player's language.
//
// The shape is MTA's (CLocalization.cpp, CLocalizationInterface.h): gettext
// catalogues, English as the msgid, the lookups -- T is `_`, Tc `_tc` (with a context), Tn `_tn`
// (plural); MTA's `_tcn` waits for a call site that needs a context and a plural at once -- and a marker that does nothing at run time so the template extractor finds a
// string in a static table, translated where it is drawn (`_td`, here L10N_MARK). The reader, the plural
// evaluator and the formatter are ours: MTA's parser, tinygettext, is GPL and is not vendored.
//
// Keys are narrow UTF-8 literals and every call is qualified `l10n::` (the extractor's rule). A lookup
// returns the catalogue's own immutable storage, or its argument on a miss -- Tn's miss is
// `n == 1 ? singular : plural`, the English rule -- with one hash, no allocation and no lock. Choose builds a
// language's catalogue once and keeps it for the process, so a pointer a lookup returned stays valid after the
// language changes; a surface that keeps translated text makes it anew at the change (coop/language). Before the
// first Choose every lookup misses. Any thread.
#pragma once

#include "l10n/mark.h"

#include <cstddef>
#include <string>
#include <vector>

namespace l10n {

const char* T  (const char* msgid);
const char* Tc (const char* ctx, const char* msgid);
const char* Tn (const char* singular, const char* plural, unsigned long long n);

// Byte offsets of an argument's text inside a formatted line; begin -1 when it is absent.
struct Span {
    int begin = -1;
    int len = 0;
};

// printf with argument numbers (`%2$s %1$s`), over the conversion grammar of l10n/printf_check.h.
// Returns the bytes written, cut at the last whole UTF-8 sequence that fits and always terminated, or
// -1 with an empty buffer when the format is refused. FmtSpan also reports where argument 1 landed.
// The arguments are read by the types the format names, as printf reads them: a call passing fewer
// arguments than its msgid's conversions is a defect at that call site, and nothing here can see it
// (a translation cannot cause it: its conversions are pinned to the msgid's at load).
int Fmt    (char* buf, size_t size, const char* fmt, ...);
int FmtSpan(char* buf, size_t size, Span* arg1, const char* fmt, ...);
// A sentence with one `%s` in it, filled with `arg` at any length; "" when the format is refused.
std::string With(const char* fmt, const std::string& arg);

// The locale chosen ("zh_CN") when any catalogue of it -- zh_CN or zh, pack or override -- contributed
// an entry, or "" when the interface is in English.
const char* ActiveLocale();

// Counts the changes of the catalogue: a text composed and kept is stale when the count it was composed at is not this.
unsigned Revision();

// Every catalogue the mod can read, as locale tags ("zh_CN"), sorted: the packs embedded in the DLL and the .po files of the
// player's multivoid_locale folder beside the game's executable. For a language choice; it reads the module's resources and the
// folder, so it is for a screen being built, not for a frame.
std::vector<std::string> AvailableLocales();

// A language by its own name ("zh_CN" -> its Chinese name), for a language choice; null for a tag the table does not hold, whose
// caller shows the tag. Not a lookup: the name is the same in every interface language.
const wchar_t* LanguageName(const char* tag);

// Whether `language`, the ui.language row's value, is "auto" (or empty): the game's language then picks the catalogue.
bool FollowsGame(const char* language);

// Makes `language` (the ui.language row's value) the mod's language; `gameLanguage` is the engine's current language,
// which the caller reads on the game thread when `language` follows the game ("" otherwise, or when the engine did not
// say: English at the first choice, the language stays at a later one). A language's catalogue (embedded pack and
// override files) is built at its first choice and kept, so an override file edited since is read at the next start. A
// choice that names the files in use does nothing and says nothing; any other says what it chose and why. True when the
// catalogue changed. Reads the resources and the locale folder, so it is for boot and an event, not a frame.
bool Choose(const std::string& language, const std::string& gameLanguage);

// Dev, the red of the rule that a bare "zh" is "zh_CN": from the harness before the first Choose.
void DevKeepBareZh();

// The pure selftest, from the harness before the first Choose: prints "l10n selftest: ALL PASS (N checks)" or each
// failing case. `injectRed` (the dev row l10n_selftest_red) makes one expected plural form wrong, so the
// rig's verdict is seen reading a failure.
bool RunSelftest(bool injectRed);

// Dev, for the drill: whether a lookup of this entry has found its translation (ctx may be null), and
// how many entries have. Both read the flags a found lookup sets; neither marks anything.
bool   WasFound(const char* ctx, const char* msgid);
size_t FoundCount();

// Dev, for the drill: whether the loaded catalogue holds a translation of this entry (ctx may be null),
// the table a lookup reads. Marks nothing, so WasFound still reflects only what was drawn.
bool   HasTranslation(const char* ctx, const char* msgid);

// The first of the user's preferred display languages, as Windows names it ("zh-CN"), or "" when Windows gives none. It
// picks nothing: Choose's line and the language probe say it.
std::string WindowsLanguage();

}  // namespace l10n
