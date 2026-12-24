// coop/config/config_census.cpp -- what this launch is actually configured with, said out loud.
//
// A drill that varies a setting and never checks it took effect is not an experiment: a send-rate
// run measured a controller its own log said was off. So a peer publishes the rows a layer actually
// supplied -- the value as RESOLVED, and which layer won -- for a rig to assert against first.
//
// The two lines are a contract with tools outside the tree, like coop/session/rig_ready.h's:
//   config: EFFECTIVE <key>=<value> (<env|ini>)
//   config: EFFECTIVE end -- <n> row(s) configured
// An absent row means the peer took that row's default, which holds only if the ini was readable,
// so the end line carries that verdict too. A value prints through config_registry::ValueForLog,
// the one place that decides a printed form: a credential row is <set>, an address row is marked
// unless it is the default, and a refused raw value says so beside the default it fell back to, or
// beside itself on a fail-closed row, where nothing falls back. A bug report carries the ini in
// that same form (IniLinesForReport, IniTextForReport; coop/config/config_report.h).

#include "coop/config/config.h"

#include "config_internal.h"
#include "coop/config/config_registry.h"
#include "coop/config/config_report.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

namespace coop::config {

using config_registry::Kind;
using config_registry::Row;

// The resolved value in the one spelling a reader and a rig both compare: a flag is 1 or 0, an
// integer its own digits, a float the catalog's C-locale emission, an enum its canonical token.
// Every kind goes through the same *FromRaw core the live Resolve functions use, so this is
// exactly what the RESOLVER returns -- before a consumer's own clamp. Two consumers clamp further
// and the census does not follow them there: ReadNickname caps the length, and
// ReadPlayerSkin replaces an unknown skin with a random starter.
std::string ResolvedText(const Row& r, const std::string& raw) {
    char buf[64];
    switch (r.kind) {
        case Kind::Flag:
            return internal::FlagFromRaw(&r, true, raw) ? "1" : "0";
        case Kind::Int:
            std::snprintf(buf, sizeof(buf), "%ld", internal::IntFromRaw(&r, true, raw));
            return buf;
        case Kind::Float:
            return internal::FormatFloat(internal::FloatFromRaw(&r, true, raw));
        case Kind::Enum:
            return internal::EnumFromRaw(&r, true, raw);
        case Kind::String:
            if (const config_registry::RowWords* words = config_registry::WordsOf(&r)) {
                std::string canonical;
                return internal::CanonicalWords(*words, raw, canonical) ? canonical : internal::DefaultText(r);
            }
            break;
        case Kind::Identity:
            break;
    }
    return raw;  // free strings are unvalidated, and an identity never reaches here
}

// The announcement's decision, by resolved value: two spellings of one value are no change.
bool ShouldAnnounce(const Row& row, const std::string& before, const std::string& after) {
    return config_registry::IsNotify(&row) && ResolvedText(row, before) != ResolvedText(row, after);
}

namespace internal {

// A value printed as itself, which is whatever a file, an environment or the host held: printable
// ASCII only and capped, so the line stays one line a rig's pattern can read.
std::string Printable(const std::string& raw) {
    constexpr size_t kMax = 64;
    std::string s;
    for (const char c : raw) {
        if (s.size() == kMax) { s += "..."; break; }
        s += (c >= 0x20 && c < 0x7f) ? c : '?';
    }
    return s;
}

}  // namespace internal

void ReportEffectiveConfig() {
    size_t count = 0;
    const Row* rows = config_registry::Rows(count);
    // The redaction list names rows by key, so a row renamed without it would start printing a
    // password. One pass at boot turns that into a line somebody reads.
    size_t credCount = 0;
    const char* const* creds = config_registry::CredentialKeys(credCount);
    for (size_t i = 0; i < credCount; ++i)
        if (!config_registry::FindRow(creds[i]))
            UE_LOGE("config: the redaction list names '%s', which is not a registry row -- a "
                    "renamed credential row will have its value logged in full", creds[i]);
    int configured = 0;
    for (size_t i = 0; i < count; ++i) {
        const Row& r = rows[i];
        std::string raw;
        bool fromEnv = false;
        internal::IniScan scan = internal::IniScan::Ok;
        IniFault fault = IniFault::None;
        // Nobody configured it: the row default stands, and saying so for every untouched row
        // would bury the handful that were.
        if (!internal::PickRawLayered(&r, raw, &fromEnv, &scan, &fault)) continue;
        ++configured;
        // A raw value the reader refuses leaves the row at its default. That is the failure a rig
        // has to see stated rather than infer from a value that merely looks wrong, and it is the
        // same validator the writer and the boot sweep use, so there is one verdict per value. A
        // fail-closed row read from an ini that could not be read whole is refused whatever its
        // line said (ResolveFailClosed), so it prints as refused, with the file's fault.
        std::string why;
        const bool unread = r.failClosed && scan == internal::IniScan::Unreadable;
        const bool valid = !unread && ValueValidForKey(r.key, raw, &why);
        if (unread) why = std::string("multivoid.ini ") + IniFaultWords(fault);
        const bool refused = !valid && r.failClosed;
        const std::string value = config_registry::ValueForLog(
            &r, refused ? internal::Printable(raw) : ResolvedText(r, raw));
        // The env/ini label holds only before the first SetValue: fromEnv is false when the
        // runtime layer answered, so a row set this run reads "ini" here whatever its source.
        if (valid)
            UE_LOGI("config: EFFECTIVE %s=%s (%s)", r.key, value.c_str(),
                    fromEnv ? "env" : "ini");
        else
            UE_LOGW("config: EFFECTIVE %s=%s (%s, rejected: %s%s)", r.key, value.c_str(),
                    fromEnv ? "env" : "ini", why.c_str(),
                    refused ? "; fail-closed, so what it governs is refused" : "");
    }
    // The end line carries the ini's verdict, because an absent row is only evidence of a default
    // when the file was READABLE. An ini that could not be read whole reads as absent for every key
    // past its fault, so a census that said nothing about it would report fewer rows configured and
    // a drill would take that as proof the peer took those defaults. It is the one way this
    // instrument can be confidently wrong, so it is stated on the line a reader greps.
    const IniFault fault = LastIniFault();
    if (fault != IniFault::None)
        UE_LOGW("config: EFFECTIVE end -- %d row(s) configured, but the ini unreadable this "
                "launch (multivoid.ini %s): an absent row proves nothing", configured,
                IniFaultWords(fault));
    else
        UE_LOGI("config: EFFECTIVE end -- %d row(s) configured", configured);
}

std::vector<std::string> IniLinesForReport(const std::vector<std::string>& lines) {
    std::vector<std::string> out;
    for (const std::string& raw : lines) {
        const std::string line = internal::TrimEdgesStr(raw);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            // Only the header: what follows its `]` is free text, as a comment is.
            const size_t close = line.find(']');
            if (close != std::string::npos) out.push_back(line.substr(0, close + 1));
            continue;
        }
        std::string key, value;
        if (!internal::ParseIniKeyValue(line, key, value)) continue;
        out.push_back(key + "=" +
                      config_registry::ValueForLog(config_registry::FindRow(key.c_str()),
                                                   internal::CookIniValue(value, true)));
    }
    return out;
}

IniReport IniTextForReport(std::string& out) {
    // A file that is not there is not a fault: the ini is optional, and a report says so.
    const std::wstring path = internal::LiveIniPath();
    WIN32_FILE_ATTRIBUTE_DATA attrs{};
    if (path.empty()) return IniReport::NotPresent;
    if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attrs)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return IniReport::NotPresent;
    }
    std::vector<std::string> lines;
    IniFault fault = IniFault::None;
    const int scan = ListLiveIniLines(lines, &fault);
    if (scan == 1) return IniReport::NotPresent;
    if (scan != 0) return IniReport::Unreadable;
    std::string text;
    for (const std::string& line : IniLinesForReport(lines)) {
        if (!text.empty()) text += '\n';
        text += line;
    }
    out = std::move(text);
    return IniReport::Ok;
}

}  // namespace coop::config
