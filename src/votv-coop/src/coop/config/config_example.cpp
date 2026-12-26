// coop/config/config_example.cpp -- the generated settings catalog, multivoid.ini.example.
//
// One file owns the catalog GRAMMAR, for the emit here and for the verify in SelftestExampleVerify
// below. `;; ` opens prose -- a description, the allowed values, a range, an env twin -- and never
// contains '=', so even a doubly-uncommented prose line stays invisible to the parser. `; ` opens a
// copyable `; key=default`, so using a setting means stripping that leading "; ". A bare
// `[section]` header appears once each, in kSectionOrder; the parser is section-blind, so a bare
// header activates nothing, and a whole-file copy still yields a headered ini the writer can place
// into.
//
// Rebuilt on every launch, rewritten only when its bytes would change, and never read back as
// config -- the banner says so BY NAME, so a line copied into the live ini stays true. The bytes
// are deterministic: no timestamp, and numeric emission pinned to the C locale, since a
// comma-decimal process would otherwise drift emit and parse together and stay silently green.

#include "coop/config/config.h"

#include "config_internal.h"
#include "coop/atomic_file/atomic_file.h"
#include "coop/config/config_registry.h"
#include "coop/config/config_selftest.h"
#include "coop/net/endpoint_log.h"   // the retired-value migration's log line
#include "coop/net/master_slots.h"   // how the retired net.masters list reads
#include "coop/net/protocol.h"   // kDefaultDirectAddr (the retired-value migration)
#include "coop/version.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <locale.h>
#include <string>
#include <vector>

namespace coop::config {

using IniScan = internal::IniScan;

namespace {

std::atomic<ExampleGen> g_status{ExampleGen::NotRun};
std::atomic<int> g_keyCount{0};

// C-locale numeric emission: %.9g under LC_NUMERIC="C" regardless of what the
// process locale does (FLT_DECIMAL_DIG=9 -> any float default round-trips).
_locale_t CLocale() {
    static _locale_t loc = _create_locale(LC_NUMERIC, "C");
    return loc;
}

std::string FormatDouble(double v) {
    char buf[48];
    _snprintf_s_l(buf, sizeof(buf), _TRUNCATE, "%.9g", CLocale(), v);
    return buf;
}

// Word-wrap `text` into `;; ` prose lines of <= ~100 cols. A line break in the text (a paragraph of a description) starts a
// new prose line, so no part of it lands in the file without its `;; `.
void EmitProse(std::vector<std::string>& out, const std::string& text, const char* indent = "") {
    const size_t cap = 100;
    std::string line = std::string(";; ") + indent;
    const size_t prefixLen = line.size();
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t sp = text.find_first_of(" \n", pos);
        const std::string word =
            text.substr(pos, (sp == std::string::npos ? text.size() : sp) - pos);
        if (line.size() > prefixLen && line.size() + 1 + word.size() > cap) {
            out.push_back(line + "\n");
            line = std::string(";; ") + indent;
        }
        if (line.size() > prefixLen) line += " ";
        line += word;
        if (sp != std::string::npos && text[sp] == '\n' && line.size() > prefixLen) {
            out.push_back(line + "\n");
            line = std::string(";; ") + indent;
        }
        pos = (sp == std::string::npos) ? text.size() : sp + 1;
    }
    if (line.size() > prefixLen) out.push_back(line + "\n");
}

// " | "-spaced view of a '|'-joined token list (prose readability).
std::string SpacedTokens(const char* tokens) {
    std::string out;
    for (const char* p = tokens; *p; ++p) {
        if (*p == '|') out += " | ";
        else out.push_back(*p);
    }
    return out;
}

std::vector<std::string> BuildExampleLines() {
    using config_registry::Kind;
    std::vector<std::string> out;
    // Banner: SELF-REFERENTIAL BY NAME (a copied line stays true in the live
    // ini). NO '=' in any prose line (parse-invisibility if force-uncommented).
    EmitProse(out, std::string("multivoid.ini.example -- the generated settings catalog for ") +
                       coop::version::kDisplayLabel + ".");
    EmitProse(out, "multivoid.ini.example is regenerated every launch and never read by the mod; "
                   "settings belong in multivoid.ini (same folder). To use a setting: remove the "
                   "leading semicolon-space from its line and move it into multivoid.ini under "
                   "the same section. Flags take 1 or 0.");
    EmitProse(out, "A text value may be quoted: \" like this \" -- inside the quotes \\\" is a "
                   "quote, \\\\ is a backslash, a ; is part of the value, and spaces at the ends "
                   "are kept.");
    EmitProse(out, "Most keys have a VOTVCOOP env twin that OVERRIDES the ini value; other "
                   "VOTVCOOP env variables are dev/test harness switches, not user settings.");
    size_t count = 0;
    config_registry::Rows(count);
    const config_registry::Row* rows = config_registry::Rows(count);
    for (size_t s = 0; s < config_registry::kSectionCount; ++s) {
        const char* sec = config_registry::kSectionOrder[s];
        out.push_back("\n");
        out.push_back(std::string("[") + sec + "]\n");
        for (size_t i = 0; i < count; ++i) {
            const config_registry::Row& r = rows[i];
            if (std::strcmp(r.section, sec) != 0 || config_registry::IsResultRow(&r)) continue;   // no line sets one
            out.push_back("\n");
            EmitProse(out, r.desc);
            if (const char* note = config_registry::RowFileNote(&r)) EmitProse(out, note);
            if (r.kind == Kind::Enum && r.tokens)
                EmitProse(out, "allowed: " + SpacedTokens(r.tokens), "  ");
            if (r.kind == Kind::Int || r.kind == Kind::Float)
                EmitProse(out,
                          "range: [" +
                              (r.kind == Kind::Int ? std::to_string(static_cast<long>(r.lo))
                                                   : FormatDouble(r.lo)) +
                              ", " +
                              (r.kind == Kind::Int ? std::to_string(static_cast<long>(r.hi))
                                                   : FormatDouble(r.hi)) +
                              "]",
                          "  ");
            if (r.envVar)
                EmitProse(out, std::string("env twin: ") + r.envVar + " (env overrides the ini)",
                          "  ");
            out.push_back(std::string("; ") + r.key + "=" + internal::DefaultText(r) + "\n");
        }
    }
    return out;
}

// Whole-file read for the compare-first tri-state. Returns the scan verdict;
// `bytes` valid only on Ok.
IniScan ReadWholeFile(const std::wstring& path, std::string& bytes) {
    FILE* f = nullptr;
    const errno_t rc = _wfopen_s(&f, path.c_str(), L"rb");
    if (rc != 0 || !f) return rc == ENOENT ? IniScan::Absent : IniScan::Unreadable;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) bytes.append(buf, n);
    const bool err = std::ferror(f) != 0;
    std::fclose(f);
    return err ? IniScan::Unreadable : IniScan::Ok;
}

}  // namespace

// The catalog's own float emission, shared with the effective-config census (config_internal.h):
// a row's default and a peer's resolved value have to be the same string, or a rig comparing them
// reads a locale as a difference. DefaultText prints a row's default the same way for the catalog
// and for the session layer.
namespace internal {
std::string FormatFloat(float v) {
    char buf[48];
    _snprintf_s_l(buf, sizeof(buf), _TRUNCATE, "%.9g", CLocale(), static_cast<double>(v));
    return buf;
}

std::string DefaultText(const config_registry::Row& r) {
    using config_registry::Kind;
    char buf[48];
    switch (r.kind) {
        case Kind::Flag:  return r.defB ? "1" : "0";
        case Kind::Int:
            std::snprintf(buf, sizeof(buf), "%ld", r.defI);
            return buf;
        case Kind::Float: return FormatFloat(r.defF);
        case Kind::Enum:
        case Kind::String: return r.defS ? r.defS : "";
        case Kind::Identity: return "";  // minted -- the copyable line stays valueless
    }
    return "";
}
}  // namespace internal

void GenerateExampleCatalog() {
    // Beside the settings it describes, wherever they live.
    const std::wstring dir = ue_wrap::paths::ModDataDir();
    if (dir.empty()) return;
    const std::wstring path = dir + L"\\multivoid.ini.example";
    const std::vector<std::string> lines = BuildExampleLines();
    int keys = 0;
    for (const auto& l : lines)
        if (l.rfind("; ", 0) == 0) ++keys;
    g_keyCount.store(keys, std::memory_order_relaxed);
    std::string fresh;
    for (const auto& l : lines) fresh += l;
    std::string existing;
    const IniScan st = ReadWholeFile(path, existing);
    if (st == IniScan::Unreadable) {
        // Present but unreadable (share lock?): no doomed swap attempt, and the
        // status makes the drill fail loudly this boot (stale-green closed).
        g_status.store(ExampleGen::SkippedUnreadable, std::memory_order_relaxed);
        UE_LOGW("config: multivoid.ini.example UNREADABLE -- catalog regen skipped (non-fatal)");
        return;
    }
    if (st == IniScan::Ok && existing == fresh) {
        g_status.store(ExampleGen::UpToDate, std::memory_order_relaxed);
        UE_LOGI("config: settings catalog up-to-date (multivoid.ini.example, %d keys)", keys);
        return;
    }
    const atomic_file::Result wr =
        atomic_file::Write(path, fresh, atomic_file::Mode::Replace, atomic_file::Sync::Cached);
    if (!wr.ok()) {
        g_status.store(ExampleGen::FailedWrite, std::memory_order_relaxed);
        UE_LOGW("config: multivoid.ini.example write FAILED (%s) -- non-fatal",
                atomic_file::Describe(wr).c_str());
        return;
    }
    g_status.store(ExampleGen::Regenerated, std::memory_order_relaxed);
    UE_LOGI("config: settings catalog regenerated (multivoid.ini.example, %d keys)", keys);
}

ExampleGen ExampleGenStatus(int* keyCountOut) {
    if (keyCountOut) *keyCountOut = g_keyCount.load(std::memory_order_relaxed);
    return g_status.load(std::memory_order_relaxed);
}

// ---- the catalog verifier: six checks and the round-trip ---------------------

int SelftestExampleVerify(const std::wstring& examplePath, const std::wstring& scratchPath, bool control) {
    using config_registry::Kind;
    int fail = 0;
    auto failLog = [&](const std::string& what) {
        if (control) UE_LOGI("config-selftest: catalog control refused, %s", what.c_str());
        else UE_LOGW("config-selftest: catalog FAIL %s", what.c_str());
        ++fail;
    };
    std::vector<std::string> lines;
    const IniScan st = internal::ScanIniFile(
        examplePath, [&](const std::string& l) { lines.push_back(l); });
    if (st != IniScan::Ok) {
        failLog("example file unreadable/absent (scan=" + std::to_string(static_cast<int>(st)) + ")");
        return fail;
    }
    size_t count = 0;
    const config_registry::Row* rows = config_registry::Rows(count);
    std::vector<int> seen(count, 0);
    std::vector<std::string> stripped;  // the uncommented copy (round-trip input)
    std::string curSection;
    size_t headerIdx = 0;
    for (const auto& raw : lines) {
        std::string l = raw;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        // Width: ~100 target, 110 tolerance.
        if (l.size() > 110) failLog("over-long line: " + l.substr(0, 60) + "...");
        if (l.empty()) continue;
        if (l.rfind(";;", 0) == 0) continue;  // prose
        if (l.rfind("; ", 0) == 0) {
            const std::string body = l.substr(2);
            // No env var in copyable form: a VOTVCOOP_* name may only appear in prose.
            if (body.find("VOTVCOOP_") != std::string::npos) {
                failLog("env var in copyable form: " + body);
                continue;
            }
            std::string k, v;
            if (!internal::ParseIniKeyValue(body, k, v)) {
                failLog("copyable line is not key=value: " + body);
                continue;
            }
            // Orphan key: a copyable line naming no registry row.
            const config_registry::Row* row = config_registry::FindRow(k.c_str());
            if (!row) {
                failLog("orphan key (not a registry row): " + k);
                continue;
            }
            const size_t idx = static_cast<size_t>(row - rows);
            seen[idx]++;
            // Placement: the key belongs to the section whose bare header is current.
            if (curSection != row->section)
                failLog("key '" + k + "' under section [" + curSection + "], row says [" +
                        row->section + "]");
            if (row->kind == Kind::Identity && !v.empty())
                failLog("identity row prints a value: " + k);
            stripped.push_back(body + "\n");
            continue;
        }
        if (l.front() == '[' && l.back() == ']') {
            const std::string name = l.substr(1, l.size() - 2);
            if (headerIdx >= config_registry::kSectionCount ||
                name != config_registry::kSectionOrder[headerIdx])
                failLog("section header out of order/unknown: [" + name + "]");
            else
                ++headerIdx;
            curSection = name;
            continue;
        }
        // Grammar: a line is prose, a copyable key, a bare header or blank.
        failLog("line is neither prose, copyable, header nor blank: " + l.substr(0, 60));
    }
    if (headerIdx != config_registry::kSectionCount)
        failLog("not all section headers present (" + std::to_string(headerIdx) + "/" +
                std::to_string(config_registry::kSectionCount) + ")");
    // Presence: every registry row appears exactly once, but a result row, which no line sets. The duplicate half of the
    // same check is above, on the seen[] increment.
    for (size_t i = 0; i < count; ++i) {
        if (config_registry::IsResultRow(&rows[i])) {
            if (seen[i] != 0) failLog(std::string("a result row is in the catalog: ") + rows[i].key);
            continue;
        }
        if (seen[i] == 0) failLog(std::string("registry key missing from the catalog: ") + rows[i].key);
        if (seen[i] > 1)
            failLog(std::string("registry key appears ") + std::to_string(seen[i]) + "x: " +
                    rows[i].key);
    }
    // Round-trip: the stripped copy through the ONE lexer + the product cores.
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, scratchPath.c_str(), L"wb") == 0 && f) {
            for (const auto& l : stripped) std::fwrite(l.data(), 1, l.size(), f);
            std::fclose(f);
        } else {
            failLog("cannot write the round-trip scratch copy");
            return fail;
        }
        for (size_t i = 0; i < count; ++i) {
            const config_registry::Row& r = rows[i];
            if (r.kind == Kind::Identity || config_registry::IsResultRow(&r)) continue;  // no default to equal, or no line
            IniScan rs = IniScan::Ok;
            static const char* kAbsent = "\x01<absent>";
            const std::string rawv =
                internal::ReadIniValueAtPath(scratchPath, r.key, kAbsent, &rs);
            const bool found = (rawv != kAbsent);
            if (!found) {
                failLog(std::string("round-trip: key not FOUND in the stripped copy: ") + r.key);
                continue;
            }
            bool ok = true;
            switch (r.kind) {
                case Kind::Flag:  ok = internal::FlagFromRaw(&r, true, rawv) == r.defB; break;
                case Kind::Int:   ok = internal::IntFromRaw(&r, true, rawv) == r.defI; break;
                case Kind::Float: ok = internal::FloatFromRaw(&r, true, rawv) == r.defF; break;
                case Kind::Enum:
                case Kind::String: {
                    const std::string want = r.defS ? r.defS : "";
                    const std::string got = (r.kind == Kind::Enum)
                                                ? internal::EnumFromRaw(&r, true, rawv)
                                                : rawv;
                    ok = got == want;
                    break;
                }
                default: break;
            }
            if (!ok) failLog(std::string("round-trip: value differs from the row default: ") + r.key);
        }
        ::DeleteFileW(scratchPath.c_str());
    }
    return fail;
}

// ---- retired stored values (see config.h) ----------------------------------
namespace internal {
const char* CheatRowWordFor(const std::string& stored) {
    if (ValueValidForKey(config_registry::rows::net_allow_player_cheats.row->key, stored, nullptr)) return nullptr;
    const int flag = FlagVerdict(stored);
    return flag > 0 ? "yes" : flag < 0 ? "no" : nullptr;
}

bool UnlockedLine(const std::string& stored) { return FlagVerdict(stored) <= 0; }

bool StoredOpenPort(bool have, const std::string& stored) {
    return EnumFromRaw(config_registry::rows::net_lobby_hosting.row, have, stored) == "direct";
}
}  // namespace internal

void MigrateRetiredIniValues() {
    // `browser.lastdirect` = "127.0.0.1:7777" is a retired stored value. That is Unreal's default
    // port and never ours -- a host listens on kDefaultPort -- so the box offered a port nothing in
    // this mod has ever bound, and the failure looked exactly like a firewalled one.
    //
    // READ RAW, not Resolve*: Resolve falls back to the row's (now corrected) default when the key
    // is absent, so comparing a resolved value would rewrite nothing on the installs that need it
    // and would match on the ones that do not.
    // The live read, under the ini lock like every other one, so an unreadable file is recorded
    // for the census and the boot sweep; it has nothing to migrate.
    static const char* kAbsent = "\x01<absent>";
    const std::string cur = internal::ReadLiveIniValue(
        config_registry::rows::browser_lastdirect.row->key, kAbsent, nullptr, nullptr);
    if (cur == "127.0.0.1:7777") {
        if (internal::WriteIniKeyAtPath(
                internal::LiveIniPath(), config_registry::rows::browser_lastdirect.row->key,
                ::coop::net::kDefaultDirectAddr)) {
            UE_LOGI("config: migrated browser.lastdirect off the retired 127.0.0.1:7777 "
                    "(Unreal's default port, never ours) -> %s",
                    ::coop::net::kDefaultDirectAddr);
        } else {
            // Non-fatal: the box simply keeps offering the dead port this launch. Louder
            // than DarkGray because it is the one thing that makes the fix reach a player.
            UE_LOGW("config: could not migrate browser.lastdirect (the writer's line above says "
                    "why) -- the direct-connect box will still offer the retired port");
        }
    }

    // `net.allow_player_cheats` was a flag: its words are rewritten once as the row's tokens, so a host who had it on
    // keeps it on and one who had it off keeps it off. An environment value is not rewritten: it must be a token.
    const char* const cheatKey = config_registry::rows::net_allow_player_cheats.row->key;
    const std::string cheat = internal::ReadLiveIniValue(cheatKey, kAbsent, nullptr, nullptr);
    if (const char* word = cheat != kAbsent ? internal::CheatRowWordFor(cheat) : nullptr) {
        if (internal::WriteIniKeyAtPath(internal::LiveIniPath(), cheatKey, word))
            UE_LOGI("config: migrated net.allow_player_cheats to %s (it was an on or off setting)", word);
        else
            UE_LOGW("config: could not rewrite net.allow_player_cheats (the writer's line above says why) -- it "
                    "reads as no until it is a token");
    }

    // `net.lobby_locked` said whether the password beside it was asked for. A password now is asked whenever there is one, so one
    // remembered with the lock off goes with the line, or the player's next game would be locked unasked. The password first:
    // while the lock's line stands the step runs again. A NAT traversal game was shown whatever net.lobby_listed held, so an "off"
    // kept from a port forwarding game goes too, or the player's next game would be hidden unasked.
    const std::string lock = internal::ReadLiveIniValue("net.lobby_locked", kAbsent, nullptr, nullptr);
    if (lock != kAbsent) {
        int removed = 0;
        const bool cleared = !internal::UnlockedLine(lock) ||
                             internal::RemoveIniKeyAtPath(internal::LiveIniPath(), config_registry::rows::net_lobby_password.row->key, removed);
        int lines = 0;
        const std::string how = internal::ReadLiveIniValue(config_registry::rows::net_lobby_hosting.row->key, kAbsent, nullptr, nullptr);
        // The file's line, in any case; an environment value is ignored on purpose.
        const bool shown = internal::StoredOpenPort(how != kAbsent, how) ||
                           internal::RemoveIniKeyAtPath(internal::LiveIniPath(), config_registry::rows::net_lobby_listed.row->key, lines);
        if (cleared && shown && internal::RemoveIniKeyAtPath(internal::LiveIniPath(), "net.lobby_locked", lines))
            UE_LOGI("config: the retired net.lobby_locked is gone; %s", removed > 0 ? "the password it kept unused went with it"
                                                                                    : "the password, if any, stands");
        else
            UE_LOGW("config: could not retire net.lobby_locked (the writer's line above says why) -- a remembered password may be asked for");
    }

    // How an old ini is read: `net.masters` was a list of masters, and a player who put one of
    // their own in it keeps it as the Custom master. Once: only while net.master_custom has no line
    // of its own, and the retired line stays in the file (it reads as retired from then on).
    const std::string oldList = internal::ReadLiveIniValue("net.masters", kAbsent, nullptr, nullptr);
    if (oldList != kAbsent &&
        internal::ReadLiveIniValue(config_registry::rows::net_master_custom.row->key, kAbsent,
                                   nullptr, nullptr) == kAbsent) {
        std::string customLabel;
        const std::string custom = ::coop::net::master_slots::FirstCustomOfOldList(oldList, &customLabel);
        if (!custom.empty()) {
            if (internal::WriteIniKeyAtPath(internal::LiveIniPath(),
                                            config_registry::rows::net_master_custom.row->key,
                                            custom.c_str())) {
                // The player who had chosen that master keeps choosing it: the old choice named
                // its label, which is no slot now.
                const std::string chosen = internal::ReadLiveIniValue(
                    config_registry::rows::net_master.row->key, kAbsent, nullptr, nullptr);
                if (!customLabel.empty() && chosen != kAbsent && _stricmp(chosen.c_str(), customLabel.c_str()) == 0)
                    internal::WriteIniKeyAtPath(internal::LiveIniPath(),
                                                config_registry::rows::net_master.row->key,
                                                ::coop::net::master_slots::kCustomLabel);
                UE_LOGI("config: carried the custom master of the retired net.masters into "
                        "net.master_custom (%s)", ::coop::net::endpoint_log::LogEndpoint(custom).c_str());
            } else {
                UE_LOGW("config: could not carry net.masters into net.master_custom (the writer's "
                        "line above says why) -- the Custom tab has no address this launch");
            }
        }
    }
}

}  // namespace coop::config
