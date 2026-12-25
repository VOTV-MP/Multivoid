// coop/config/config_selftest.cpp -- the dev selftest seams of the config
// corpus instrument (probes are RULE-2-exempt). Path-parameterized twins of
// the two readers + the raw line list + the injected-failure scan + the typed
// resolver twins, so the env-gated autotest (harness/autotest/autotest_config.cpp) can
// run the REAL lexer over corpus ini files and prove the tri-state branches
// and the arc-3 default/sentinel semantics. The runtime layer's selftest also lives here:
// SelftestRuntimeLayer drives SetValue's own code against a scratch ini, and SelftestQuotedValues
// the writer's quoting against the reader's, and SelftestAnnounce the notify decision
// on pure inputs, and SelftestSettingWords a server value's words on fixed values. Not for
// product use: product code reads only the module-dir ini via the public config.h API.
//
// Extracted from config.cpp (arc 3, soft-cap discipline -- the C5a twins
// pushed it past 800 LOC; the instrument seams are their own concept). All
// semantics live in config.cpp's internal:: cores (*FromRaw, the path readers)
// -- this TU is glue only, so product and instrument cannot diverge.

#include "coop/config/config.h"

#include "config_internal.h"
#include "coop/config/config_registry.h"
#include "coop/config/config_selftest.h"
#include "coop/config/setting_words.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::config {

using IniScan = internal::IniScan;

IniSelftestRead SelftestReadValue(const std::wstring& path, const char* key) {
    IniScan st = IniScan::Ok;
    IniFault fault = IniFault::None;
    IniSelftestRead r;
    const std::string sentinel = "\x01<absent>";
    r.value = internal::ReadIniValueAtPath(path, key, sentinel.c_str(), &st, &fault);
    r.found = (r.value != sentinel);
    if (!r.found) r.value.clear();
    r.scan = static_cast<int>(st);
    r.fault = fault;
    return r;
}

IniSelftestRead SelftestReadLiveValue(const char* key) {
    IniScan st = IniScan::Ok;
    IniFault fault = IniFault::None;
    IniSelftestRead r;
    const std::string sentinel = "\x01<absent>";
    r.value = internal::ReadLiveIniValue(key, sentinel.c_str(), &st, &fault);
    r.found = (r.value != sentinel);
    if (!r.found) r.value.clear();
    r.scan = static_cast<int>(st);
    r.fault = fault;
    return r;
}

int SelftestFlagTriState(const std::wstring& path, const char* key) {
    return internal::LookupTriStateAtPath(path, key);
}

int SelftestListLines(const std::wstring& path, std::vector<std::string>& out) {
    const IniScan st =
        internal::ScanIniFile(path, [&](const std::string& line) { out.push_back(line); });
    return static_cast<int>(st);
}

int SelftestScanWithFailure(int failAfterLines) {
    return internal::ScanWithInjectedFailure(failAfterLines);
}

// ---- typed-resolver twins (arc 3 C5; see config_selftest.h) -----------------

namespace {

// The twins' ini pick: same authoritative-line read as the live layer, over
// `path` instead of the module ini; NO env layer (the env layer is drilled by
// its own live-resolver control -- see config_selftest.h).
bool PickIniAt(const std::wstring& path, const config_registry::Row* row, std::string& raw) {
    static const char* kAbsent = "\x01<absent>";
    IniScan st = IniScan::Ok;
    const std::string v = internal::ReadIniValueAtPath(path, row->key, kAbsent, &st);
    if (v == kAbsent) return false;
    raw = v;
    return true;
}

}  // namespace

bool SelftestResolveFlagAt(const std::wstring& path, const config_registry::FlagRow& h) {
    std::string raw;
    const bool have = PickIniAt(path, h.row, raw);
    return internal::FlagFromRaw(h.row, have, raw);
}
long SelftestResolveIntAt(const std::wstring& path, const config_registry::IntRow& h) {
    std::string raw;
    const bool have = PickIniAt(path, h.row, raw);
    return internal::IntFromRaw(h.row, have, raw);
}
float SelftestResolveFloatAt(const std::wstring& path, const config_registry::FloatRow& h) {
    std::string raw;
    const bool have = PickIniAt(path, h.row, raw);
    return internal::FloatFromRaw(h.row, have, raw);
}
std::string SelftestResolveEnumAt(const std::wstring& path, const config_registry::EnumRow& h) {
    std::string raw;
    const bool have = PickIniAt(path, h.row, raw);
    return internal::EnumFromRaw(h.row, have, raw);
}
std::string SelftestResolveStringAt(const std::wstring& path, const config_registry::StringRow& h) {
    std::string raw;
    if (!PickIniAt(path, h.row, raw)) return h.row->defS;
    return raw;
}
FailClosedRead SelftestResolveFailClosedAt(const std::wstring& path,
                                           const config_registry::FailClosedEnumRow& h,
                                           std::string& out, IniFault* faultOut) {
    static const char* kAbsent = "\x01<absent>";
    IniScan st = IniScan::Ok;
    IniFault fault = IniFault::None;
    const std::string v = internal::ReadIniValueAtPath(path, h.row->key, kAbsent, &st, &fault);
    const bool have = v != kAbsent;
    return internal::FailClosedFromPick(h.row, have, have ? v : std::string(), /*fromEnv*/ false,
                                        st, fault, out, nullptr, nullptr, faultOut);
}

// ---- the runtime layer (config_runtime.cpp) ----------------------------------

namespace {

// The probe row's subscriber: counts its calls and records whether it ran on the thread the
// notifications are meant for. Both subscribers below stay registered on the probe row after the
// run (the layer has no unsubscribe), so a later set or reset on that key prints a
// stray REFUSED warning from the second one.
std::atomic<int> g_subscriberCalls{0};
std::atomic<bool> g_subscriberOnNotifyThread{false};
bool (*g_onNotifyThread)() = nullptr;

// A subscriber that tries to set the row: the layer refuses it. The scratch path is the run's,
// kept here because a subscriber takes no arguments.
std::atomic<int> g_nestedSetResult{-1};
std::wstring g_scratchPath;

void ProbeSubscriber() {
    g_subscriberCalls.fetch_add(1);
    g_subscriberOnNotifyThread.store(g_onNotifyThread && g_onNotifyThread());
}

void NestedSetSubscriber() {
    g_nestedSetResult.store(static_cast<int>(internal::SetValueAt(
        g_scratchPath, config_registry::rows::selftest_runtime_probe.row, "9")));
}

}  // namespace

SelftestTally SelftestRuntimeLayer(void (*drain)(), bool (*onNotifyThread)()) {
    namespace reg = config_registry;
    const reg::IntRow& P = reg::rows::selftest_runtime_probe;
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGW("config-selftest: FAIL runtime layer did not run -- no data folder");
        return {1, 0};
    }
    const std::wstring scratch = dataDir + L"\\multivoid.selftest-runtime.ini";
    const char* const kEnv = "VOTVCOOP_SELFTEST_RUNTIME_PROBE";
    SelftestTally tally;
    auto expect = [&](const char* what, bool ok) {
        ++tally.cases;
        if (ok) UE_LOGI("config-selftest: runtime layer %s ok", what);
        else { UE_LOGW("config-selftest: FAIL runtime layer %s", what); ++tally.fail; }
    };

    // The environment twin is cleared so check 0 sees the row's default whatever the launch pinned,
    // and restored after check 12.
    char old[256] = {};
    const DWORD oldLen = ::GetEnvironmentVariableA(kEnv, old, sizeof(old));
    ::SetEnvironmentVariableA(kEnv, nullptr);
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, scratch.c_str(), L"w") == 0 && f) std::fclose(f);
    }
    g_onNotifyThread = onNotifyThread;
    g_scratchPath = scratch;

    // 0: a peer whose ini holds the probe row fails here, so no later check can pass or fail for
    // that reason.
    expect("clean probe", ResolveInt(P) == 0);

    // 1: the red knob skips the set, so every check that reads the value it would have set fails.
    {
        bool setOk = true;
        if (!ResolveFlag(reg::rows::selftest_break_runtime_layer))
            setOk = internal::SetValueAt(scratch, P.row, "7") == SetResult::Saved;
        expect("set -> resolve", setOk && ResolveInt(P) == 7);
    }
    // 2: the ini holds what was set.
    {
        const IniSelftestRead r = SelftestReadValue(scratch, P.row->key);
        expect("written", r.found && r.value == "7");
    }
    // 3: the layer answers above the environment twin.
    ::SetEnvironmentVariableA(kEnv, "3");
    expect("layer above env", ResolveInt(P) == 7);
    // 4: a refused value changes nothing.
    {
        const SetResult r = internal::SetValueAt(scratch, P.row, "banana");
        expect("refused value", r == SetResult::Refused && ResolveInt(P) == 7);
    }
    // 5: the value is held as the writer normalises it.
    {
        const SetResult r = internal::SetValueAt(scratch, P.row, " 5\r\n");
        std::string raw;
        const bool got = internal::RuntimeLayerGet(P.row, raw);
        expect("normalised", r == SetResult::Saved && got && raw == "5");
    }
    // 6: one call per set however often the pair was registered, on the notification thread.
    {
        g_subscriberCalls.store(0);
        g_subscriberOnNotifyThread.store(false);
        g_nestedSetResult.store(-1);
        Subscribe(P, &ProbeSubscriber);
        Subscribe(P, &ProbeSubscriber);
        Subscribe(P, &NestedSetSubscriber);
        internal::SetValueAt(scratch, P.row, "6");
        drain();
        expect("subscriber on the game thread",
               g_subscriberCalls.load() == 1 && g_subscriberOnNotifyThread.load());
        // 6b: the set made from inside the subscriber was refused and changed nothing.
        expect("refused inside a subscriber",
               g_nestedSetResult.load() == static_cast<int>(SetResult::Refused) &&
                   ResolveInt(P) == 6);
    }
    // 7: with the layer entry dropped, the environment answers again.
    internal::RuntimeLayerDrop(P.row);
    expect("drop -> env answers", ResolveInt(P) == 3);
    // 8: a reset forgets the layer entry and removes the key's line, so the environment twin
    // answers again, and tells the subscribers. The counter: check 6's function stays subscribed
    // (the layer has no unsubscribe), so it ran at 6, this set and this reset.
    {
        internal::SetValueAt(scratch, P.row, "8");
        drain();
        const SetResult r = internal::ResetValueAt(scratch, P.row);
        drain();
        expect("reset -> default, line gone, told",
               r == SetResult::Saved && ResolveInt(P) == 3 &&
                   !SelftestReadValue(scratch, P.row->key).found &&
                   g_subscriberCalls.load() == 3);
    }
    // 9 and 10: a label and the live mark are read from the row list; the probe row is a dev row
    // that has neither.
    expect("label of a labelled row",
           reg::RowLabel(reg::rows::voice_distance_cm.row) != nullptr &&
               std::string(reg::RowLabel(reg::rows::voice_distance_cm.row)) == "Voice range");
    expect("no label on a dev row", reg::RowLabel(P.row) == nullptr);
    expect("live mark", reg::IsLive(reg::rows::voice_distance_cm.row) && !reg::IsLive(P.row));
    // The fail-closed content row is a live local pref: it has a label, follows a set, and is not a server row.
    expect("the fail-closed content row is labelled, live and local",
           reg::RowLabel(reg::rows::content_custom.row) != nullptr && reg::IsLive(reg::rows::content_custom.row) &&
               reg::rows::content_custom.row->failClosed && !reg::IsServerScope(reg::rows::content_custom.row));
    // 11: a by-name setter refuses a null row, a pointer outside the table and a local row before it
    // writes anything. The Saved path is not here: a server row's set changes live state.
    {
        const reg::Row stray{};
        const bool refused =
            SetServerRow(nullptr, "1") == SetResult::Refused &&
            ResetServerRow(nullptr) == SetResult::Refused &&
            SetServerRow(&stray, "1") == SetResult::Refused &&
            ResetServerRow(&stray) == SetResult::Refused &&
            SetServerRow(P.row, "1") == SetResult::Refused &&
            ResetServerRow(P.row) == SetResult::Refused;
        expect("by-name setters refuse a row that is not server-scope",
               refused && !SelftestReadLiveValue(P.row->key).found && ResolveInt(P) == 3);
    }

    ::SetEnvironmentVariableA(kEnv, (oldLen > 0 && oldLen < sizeof(old)) ? old : nullptr);
    ::DeleteFileW(scratch.c_str());
    return tally;
}

SelftestTally SelftestFailClosedSession() {
    namespace reg = config_registry;
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGW("config-selftest: FAIL fail-closed session did not run -- no data folder");
        return {1, 0};
    }
    const std::wstring scratch = dataDir + L"\\multivoid.selftest-failclosed.ini";
    SelftestTally tally;
    auto expect = [&](const char* what, bool ok) {
        ++tally.cases;
        if (ok) UE_LOGI("config-selftest: fail-closed session %s ok", what);
        else { UE_LOGW("config-selftest: FAIL fail-closed session %s", what); ++tally.fail; }
    };
    // A copy of the cheats row without its environment twin: the reader's validator judges it by the key, and no
    // layer holds it.
    reg::Row row = *reg::rows::net_allow_player_cheats.row;
    row.envVar = nullptr;
    auto held = [&](const char* stored) { return internal::SessionSafe(&row, stored, "selftest"); };
    expect("a refused value takes the fail value, not the default", held("banana") == "no" && held("") == "no");
    expect("a token passes as it is", held("by_mode") == "by_mode" && held("yes") == "yes" && held("no") == "no");
    // Every word the row took while it was a flag, rewritten as the boot migration does, keeps its meaning.
    auto migrated = [&](const char* stored) {
        const char* const word = internal::CheatRowWordFor(stored);
        return held(word ? word : stored);
    };
    bool kept = true;
    for (const char* w : {"1", "true", "yes", "on", "TRUE"}) kept = kept && migrated(w) == "yes";
    for (const char* w : {"0", "false", "no", "off", "Off"}) kept = kept && migrated(w) == "no";
    expect("an old flag word keeps its meaning", kept);
    expect("a typo and an empty value are not rewritten",
           !internal::CheatRowWordFor("maybe") && !internal::CheatRowWordFor(""));
    expect("a remembered password goes with a lock that was off, and stays with one that was on",
           internal::UnlockedLine("0") && internal::UnlockedLine("no") && internal::UnlockedLine("") &&
               !internal::UnlockedLine("1") && !internal::UnlockedLine("yes"));
    expect("a stored Open port is one in any case",
           internal::StoredOpenPort(true, "Direct") && internal::StoredOpenPort(true, "direct") &&
               !internal::StoredOpenPort(true, "auto") && !internal::StoredOpenPort(false, ""));
    {
        const char* const env = reg::rows::net_lobby_hosting.row->envVar;
        char was[64] = {};
        const DWORD wasLen = ::GetEnvironmentVariableA(env, was, sizeof(was));
        ::SetEnvironmentVariableA(env, "direct");
        expect("an environment value does not stand for the file's line",
               !internal::StoredOpenPort(false, "") && !internal::StoredOpenPort(true, "auto"));
        ::SetEnvironmentVariableA(env, (wasLen > 0 && wasLen < sizeof(was)) ? was : nullptr);
    }
    auto below = [&](const char* bytes, size_t n) {
        FILE* f = nullptr;
        if (_wfopen_s(&f, scratch.c_str(), L"wb") != 0 || !f) return std::string("<no scratch>");
        std::fwrite(bytes, 1, n, f);
        std::fclose(f);
        std::string raw;
        internal::RawBelowSession(scratch, &row, raw);
        return raw;
    };
    static const char kNoLine[] = "devkeys=1\n";
    static const char kNotText[] = "net.allow_player_cheats=yes\nx=\0\n";
    expect("an absent line is the default", below(kNoLine, sizeof(kNoLine) - 1) == "by_mode");
    expect("an ini that cannot be read whole is the fail value", below(kNotText, sizeof(kNotText) - 1) == "no");
    ::DeleteFileW(scratch.c_str());
    return tally;
}

SelftestTally SelftestQuotedValues() {
    namespace reg = config_registry;
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGW("config-selftest: FAIL quoting did not run -- no data folder");
        return {1, 0};
    }
    const std::wstring scratch = dataDir + L"\\multivoid.selftest-quoting.ini";
    const char* const kNick = "net.nick";
    // Read here and never in the product path: a read inside the writer would take the ini lock
    // the writer already holds.
    const bool breakQuoting = ResolveFlag(reg::rows::selftest_break_quoting);
    SelftestTally tally;
    auto expect = [&](const char* what, bool ok) {
        ++tally.cases;
        if (ok) UE_LOGI("config-selftest: quoting %s ok", what);
        else { UE_LOGW("config-selftest: FAIL quoting %s", what); ++tally.fail; }
    };
    auto truncate = [&] {
        FILE* f = nullptr;
        if (_wfopen_s(&f, scratch.c_str(), L"w") == 0 && f) std::fclose(f);
    };
    auto putRaw = [&](const char* text) {
        FILE* f = nullptr;
        if (_wfopen_s(&f, scratch.c_str(), L"w") == 0 && f) {
            std::fputs(text, f);
            std::fclose(f);
        }
    };
    // Whether the file holds `want` as a whole line, its newline (LF or CR LF) stripped.
    auto holdsLine = [&](const char* want) {
        std::vector<std::string> lines;
        SelftestListLines(scratch, lines);
        for (std::string& l : lines) {
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
            if (l == want) return true;
        }
        return false;
    };
    // Writes `value` to `key` on a fresh file and says whether the writer took it.
    auto writeFresh = [&](const char* key, const char* value) {
        truncate();
        return SelftestWriteValue(scratch, key, value);
    };
    truncate();

    // 1 and 2: one write, read back whole and held quoted. The red knob puts the line there
    // unquoted by hand, skipping the step under test, so the value reads back cut.
    {
        bool wrote = true;
        if (breakQuoting) putRaw("net.nick=Bob ;)\n");
        else wrote = SelftestWriteValue(scratch, kNick, "Bob ;)");
        expect("round-trips a ;-value",
               wrote && SelftestReadValue(scratch, kNick).value == "Bob ;)");
        expect("the line is quoted", holdsLine("net.nick=\"Bob ;)\""));
    }
    // 3: a quote inside a quoted value is escaped.
    {
        const bool wrote = writeFresh(kNick, "say \"hi\" ; now");
        expect("escapes a quote",
               wrote && SelftestReadValue(scratch, kNick).value == "say \"hi\" ; now" &&
                   holdsLine("net.nick=\"say \\\"hi\\\" ; now\""));
    }
    // 4: so is a backslash, which a closing quote must not be taken for.
    {
        const bool wrote = writeFresh(kNick, "a ;b\\");
        expect("escapes a backslash",
               wrote && SelftestReadValue(scratch, kNick).value == "a ;b\\" &&
                   holdsLine("net.nick=\"a ;b\\\\\""));
    }
    // 5: a String row keeps its edge spaces, quoted.
    {
        const bool wrote = writeFresh(kNick, " pw ");
        expect("keeps edge spaces",
               wrote && SelftestReadValue(scratch, kNick).value == " pw " &&
                   holdsLine("net.nick=\" pw \""));
    }
    // 6: a value the reader returns whole is written as it is.
    {
        const bool wrote = writeFresh(kNick, "Bob");
        expect("a plain value stays plain", wrote && holdsLine("net.nick=Bob"));
    }
    // 7: a line written by hand with an inline comment still reads cut at it.
    {
        putRaw("net.nick=Legacy ; comment\n");
        expect("a legacy comment still cuts", SelftestReadValue(scratch, kNick).value == "Legacy");
    }
    // 8: a typed row is trimmed and never quoted.
    {
        const bool wrote = writeFresh("selftest_runtime_probe", " 7 ");
        expect("a typed row stays plain",
               wrote && holdsLine("selftest_runtime_probe=7") &&
                   SelftestReadValue(scratch, "selftest_runtime_probe").value == "7");
    }

    ::DeleteFileW(scratch.c_str());
    return tally;
}

SelftestTally SelftestAnnounce() {
    namespace reg = config_registry;
    const bool breakAnnounce = ResolveFlag(reg::rows::selftest_break_announce);
    SelftestTally tally;
    auto expect = [&](const char* what, bool ok) {
        ++tally.cases;
        if (ok) UE_LOGI("config-selftest: announce %s ok", what);
        else { UE_LOGW("config-selftest: FAIL announce %s", what); ++tally.fail; }
    };
    const auto& row = *reg::rows::voice_distance_cm.row;
    expect("equal spelling", !ShouldAnnounce(row, "4800", "4800.0"));
    expect("changed", ShouldAnnounce(row, "4800", breakAnnounce ? "4800" : "6000"));
    expect("not notify", !ShouldAnnounce(*reg::rows::net_ratecontrol.row, "0", "1"));
    // Two writers of one row before the take: one mark, the later one's.
    std::vector<Announcement> pending;
    internal::MarkAnnouncement(pending, &row, 2);
    internal::MarkAnnouncement(pending, reg::rows::world_sleep_speedup.row, 1);
    internal::MarkAnnouncement(pending, &row, 3);
    expect("the last writer's mark", pending.size() == 2 && pending[0].row == &row && pending[0].by == 3 && pending[1].by == 1);
    internal::MarkAnnouncement(pending, &row, 0);
    expect("the host's write after a guest's", pending.size() == 2 && pending[0].by == 0);
    return tally;
}

SelftestTally SelftestSettingWords() {
    namespace reg = config_registry;
    namespace words = setting_words;
    SelftestTally tally;
    auto expect = [&](const char* what, bool ok, const std::string& said) {
        ++tally.cases;
        if (ok) UE_LOGI("config-selftest: words %s ok ('%s')", what, said.c_str());
        else { UE_LOGW("config-selftest: FAIL words %s ('%s')", what, said.c_str()); ++tally.fail; }
    };
    const reg::Row* range = reg::rows::voice_distance_cm.row;
    const reg::Row* sleep = reg::rows::world_sleep_speedup.row;
    const reg::Row* holidays = reg::rows::world_holidays.row;
    const reg::Row* limit = reg::rows::net_max_players.row;
    const reg::Row* flag = reg::rows::chat_skin_changes.row;
    // The exact English words are compared only in an English interface; no lookup is made here.
    const bool english = !*l10n::ActiveLocale();

    const std::string metres = words::Words(range, "3000");
    expect("voice range in metres",
           metres.find("30") != std::string::npos && metres.find("3000") == std::string::npos &&
               (!english || metres == "30 m"), metres);
    std::vector<words::Choice> choices;
    words::Choices(sleep, std::string(), choices);
    const std::string who = words::Words(sleep, "host");
    expect("sleep choice label",
           !choices.empty() && choices.front().token == "host" && choices.front().label == who && who != "host" &&
               (!english || who == "Only the host sleeping"), who);
    const std::string cheats = words::Words(reg::rows::net_allow_player_cheats.row, "by_mode");
    expect("cheats rule in words", cheats != "by_mode" && (!english || cheats == "By game mode"), cheats);
    const std::string both = words::Words(holidays, "halloween,easter");
    expect("both holidays named", both != "halloween,easter" && both.find(", ") != std::string::npos &&
                                      (!english || both == "Halloween, Easter"), both);
    const std::string typed = words::Words(holidays, "easter,my\nday");
    expect("no control character in a typed holiday", typed.find('\n') == std::string::npos &&
                                                          typed.find("myday") != std::string::npos, typed);
    const std::string seats = words::Words(limit, "8");
    words::Choices(limit, std::string(), choices);
    expect("player limit is a choice and a number", choices.size() == 4 && seats == "8", seats);
    const std::string unlimited = words::Words(range, "0");
    expect("unlimited range in words", unlimited != "0" && (!english || unlimited == "Unlimited"), unlimited);
    const std::string on = words::Words(flag, "1");
    const std::string off = words::Words(flag, "0");
    expect("flag on", on != "1" && on != off && (!english || on == "On"), on);
    expect("flag off", off != "0" && (!english || off == "Off"), off);
    expect("words apart from numbers",
           words::ReadsAsWords(sleep, "host") && words::ReadsAsWords(holidays, "halloween,easter") &&
               words::ReadsAsWords(range, "0") && !words::ReadsAsWords(range, "3000") &&
               !words::ReadsAsWords(limit, "8") && words::ReadsAsWords(flag, "1") && words::ReadsAsWords(flag, "0"),
           std::string());
    // A row of declared words takes them and nothing else: no text of a person's own reaches the chat by it.
    const auto takes = [&](const char* text) { return ValueValidForKey(holidays->key, text, nullptr); };
    expect("holiday words taken", takes("auto") && takes(" None ") && takes("Halloween, easter") && takes("april1st"),
           std::string());
    expect("other text refused", !takes("") && !takes("a sentence") && !takes("halloween,") && !takes("auto,easter") &&
                                     !takes("none,easter") && !takes("christmas ;and more"), std::string());
    const std::string kept = ResolvedText(*holidays, " Halloween , EASTER ");
    expect("holiday words in one spelling", kept == "halloween,easter" && ResolvedText(*holidays, "junk") == "auto", kept);
    const std::string once = ResolvedText(*holidays, "easter, Halloween,EASTER,easter");
    expect("each holiday once, in the declared order", once == "halloween,easter", once);
    const std::string set = internal::NormalizeValue(holidays, " Easter , easter ");
    expect("a setter keeps the one spelling", set == "easter" && internal::NormalizeValue(holidays, " A sentence ") ==
                                                                     " A sentence ", set);
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    const std::wstring scratch = dataDir + L"\\multivoid.selftest-words.ini";
    FILE* file = nullptr;
    if (!dataDir.empty() && _wfopen_s(&file, scratch.c_str(), L"wb") == 0 && file) {
        std::fputs("world.holidays=Easter, halloween,EASTER\n", file);
        std::fclose(file);
    }
    const std::string read = SelftestResolveStringAt(scratch, reg::rows::world_holidays);
    expect("the file's reader reads the one spelling", read == "halloween,easter", read);
    if (!dataDir.empty()) ::DeleteFileW(scratch.c_str());
    expect("a changed choice is announced, another spelling is not",
           ShouldAnnounce(*holidays, "auto", "christmas") && !ShouldAnnounce(*holidays, "christmas", " Christmas "),
           std::string());
    // What the world came to is the mod's to write: no setter by name takes it.
    const reg::Row* today = reg::rows::world_holidays_today.row;
    expect("a result row is refused by every other setter",
           reg::IsResultRow(today) && !reg::IsResultRow(holidays) && SetServerRow(today, "easter") == SetResult::Refused &&
               ResetServerRow(today) == SetResult::Refused && SetServerRowForSession(today, "easter") == SetResult::Refused &&
               ResetServerRowForSession(today) == SetResult::Refused &&
               SetForSession(reg::rows::world_holidays_today, "easter") == SetResult::Refused &&
               SetResultRow(reg::rows::world_holidays, "easter") == SetResult::Refused,
           std::string());
    return tally;
}

}  // namespace coop::config
