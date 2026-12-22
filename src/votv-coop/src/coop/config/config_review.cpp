// coop/config/config_review.cpp -- see config_review.h.

#include "coop/config/config_review.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "config_internal.h"
#include "ue_wrap/core/log.h"

#include <cctype>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace coop::config_review {
namespace {

std::mutex g_mu;
std::vector<Row> g_rows;
std::wstring g_devFile;         // [dev] the file reviewed instead of multivoid.ini; empty: multivoid.ini
bool g_devKeepDiffering = false;

std::string LowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A line's value as the string reader returns it, for DISPLAY (the one cooker; validation goes
// through config::ValueValidForKey, which applies the typed readers' own cut).
std::string DisplayValue(const std::string& v) {
    return coop::config::internal::CookIniValue(v, true);
}

// The lines of a file that is not multivoid.ini, with ListLiveIniLines's codes.
int ListFileLines(const std::wstring& path, std::vector<std::string>& out, coop::config::IniFault& fault) {
    std::lock_guard<std::mutex> lk(coop::config::internal::IniMutex());
    return static_cast<int>(coop::config::internal::ScanIniFile(
        path, [&](const std::string& line) { out.push_back(line); }, &fault));
}

void SweepInto(std::vector<Row>& rows) {
    std::vector<std::string> lines;
    coop::config::IniFault fault{};
    std::wstring devFile;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        devFile = g_devFile;
    }
    const int scan = devFile.empty() ? coop::config::ListLiveIniLines(lines, &fault) : ListFileLines(devFile, lines, fault);
    if (scan == 2) {  // Unreadable: the ini layer dropped out for this launch
        Row r;
        r.type = Row::Type::IniUnreadable;
        r.fault = fault;
        r.unreadableNow = true;
        rows.push_back(r);
    } else if (scan == 0) {
        // Parse key lines; group ci.
        struct Occ {
            std::string firstSpelling;
            std::vector<std::string> values;
        };
        std::vector<std::pair<std::string, Occ>> groups;  // keyLower -> occurrences
        for (size_t i = 0; i < lines.size(); ++i) {
            const std::string& raw = lines[i];
            const size_t eq = raw.find('=');
            if (eq == std::string::npos) continue;
            std::string key = raw.substr(0, eq);
            const size_t b = key.find_first_not_of(" \t\r\n");
            if (b == std::string::npos) continue;
            const size_t e = key.find_last_not_of(" \t\r\n");
            key = key.substr(b, e - b + 1);
            if (key.empty() || key[0] == ';' || key[0] == '#' || key[0] == '[') continue;
            const std::string val = DisplayValue(raw.substr(eq + 1));
            const std::string lower = LowerAscii(key);
            bool foundGroup = false;
            for (auto& g : groups)
                if (g.first == lower) {
                    g.second.values.push_back(val);
                    foundGroup = true;
                    break;
                }
            if (!foundGroup)
                groups.push_back({lower, {key, {val}}});
        }
        for (const auto& g : groups) {
            const std::string& key = g.second.firstSpelling;
            const std::string& first = g.second.values.front();
            // Unknown key -- as against a known key carrying a bad value, and against the composed
            // ui.font.<role> family, which IsKnownKey resolves as real rows. The dead
            // ui.font=fixedsys is the canonical catch.
            if (!coop::config_registry::IsKnownKey(key.c_str())) {
                Row r;
                r.type = Row::Type::Unknown;
                r.key = key;
                r.value = first;
                // A key we RETIRED is not a typo: it carries the sentence saying where the setting
                // went, and the tidy still comments its line.
                if (const char* note = coop::config_registry::RetiredKeyNote(key.c_str()))
                    r.reason = note;
                rows.push_back(r);
                continue;
            }
            // Differing duplicates: winner = the authoritative (first) line.
            bool differing = false;
            for (size_t j = 1; j < g.second.values.size(); ++j)
                if (g.second.values[j] != first) {
                    differing = true;
                    break;
                }
            if (differing) {
                Row r;
                r.type = Row::Type::DuplicateDormant;
                r.key = key;
                r.values = g.second.values;
                rows.push_back(r);
            }
            // Typed validation of the authoritative line's value.
            std::string reason;
            if (!coop::config::ValueValidForKey(key.c_str(), first, &reason)) {
                Row r;
                r.type = Row::Type::Rejected;
                r.key = key;
                r.value = first;
                r.reason = reason;
                // Which consequence applies: a set env twin shadows this line whatever it holds, and
                // a fail-closed row refuses rather than takes its default.
                if (const auto* reg = coop::config_registry::FindRow(key.c_str())) {
                    r.failClosed = reg->failClosed;
                    if (reg->envVar && !coop::config::ReadEnv(reg->envVar).empty())
                        r.overriddenBy = reg->envVar;
                }
                rows.push_back(r);
            }
        }
    }
    // Env twins: a SET env var that fails validation shadows the ini, so report it with its env
    // origin and the operator sees which layer bit them.
    size_t rowCount = 0;
    const coop::config_registry::Row* regRows = coop::config_registry::Rows(rowCount);
    for (size_t i = 0; i < rowCount; ++i) {
        if (!regRows[i].envVar) continue;
        const std::string e = coop::config::ReadEnv(regRows[i].envVar);
        if (e.empty()) continue;
        std::string reason;
        if (!coop::config::ValueValidForKey(regRows[i].key, e, &reason)) {
            Row r;
            r.type = Row::Type::Rejected;
            r.key = regRows[i].key;
            r.envVar = regRows[i].envVar;
            r.value = e;
            r.reason = reason;
            r.failClosed = regRows[i].failClosed;
            rows.push_back(r);
        }
    }
    if (coop::config::IdentityNotDurable()) {
        Row r;
        r.type = Row::Type::IdentityNotDurable;
        rows.push_back(r);
    }
    // An earlier read this launch failed though this one did not: what was read then used its
    // defaults, so the row stays, in the past tense, with the fault that read found.
    if (scan != 2 && coop::config::LastIniFault() != coop::config::IniFault::None) {
        Row r;
        r.type = Row::Type::IniUnreadable;
        r.fault = coop::config::LastIniFault();
        rows.push_back(r);
    }
}

// One line per finding, so a report says what the Settings file dialog had to say.
void LogFindings(const std::vector<Row>& rows) {
    UE_LOGI("config_review: sweep found %zu finding(s)", rows.size());
    for (const Row& r : rows) {
        switch (r.type) {
            case Row::Type::Rejected:
                UE_LOGI("config_review:   REJECTED %s='%s' from %s (%s)%s%s", r.key.c_str(),
                        config_registry::ValueForLog(
                            config_registry::FindRow(r.key.c_str()), r.value).c_str(),
                        r.envVar.empty() ? "multivoid.ini" : r.envVar.c_str(), r.reason.c_str(),
                        !r.overriddenBy.empty() ? " -- not in use, overridden by "
                        : r.failClosed          ? " -- fail-closed: what it governs is refused"
                                                : "",
                        r.overriddenBy.c_str());
                break;
            case Row::Type::Unknown:
                if (r.reason.empty())
                    UE_LOGI("config_review:   UNKNOWN key '%s' (%zu bytes) -- not in the registry",
                            r.key.c_str(), r.value.size());
                else
                    UE_LOGI("config_review:   RETIRED key '%s' -- %s", r.key.c_str(), r.reason.c_str());
                break;
            case Row::Type::DuplicateDormant:
                UE_LOGI("config_review:   DUPLICATE '%s' on %zu lines; the first wins",
                        r.key.c_str(), r.values.size());
                break;
            case Row::Type::IdentityNotDurable:
                UE_LOGI("config_review:   IDENTITY NOT DURABLE -- the skin is "
                        "session-only this launch");
                break;
            case Row::Type::IniUnreadable:
                UE_LOGI("config_review:   INI UNREADABLE %s (multivoid.ini %s)",
                        r.unreadableNow ? "now" : "earlier this launch",
                        coop::config::IniFaultWords(r.fault));
                break;
        }
    }
}

}  // namespace

void RunBootSweep() {
    std::vector<Row> rows;
    SweepInto(rows);
    if (!rows.empty()) LogFindings(rows);
    std::lock_guard<std::mutex> lk(g_mu);
    g_rows = std::move(rows);
}

void GetSnapshot(std::vector<Row>& out) {
    std::lock_guard<std::mutex> lk(g_mu);
    out = g_rows;
}

ReformatOutcome ReformatNow() {
    ReformatOutcome o;
    coop::config::ReformatStats st;
    std::wstring devFile;
    bool keepDiffering = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        devFile = g_devFile;
        keepDiffering = g_devKeepDiffering;
    }
    o.ok = devFile.empty() ? coop::config::ReformatLiveIni(st)
                           : coop::config::internal::ReformatIniAtPath(devFile, st, keepDiffering);
    o.collapsed = st.collapsed;
    o.placed = st.placed;
    o.retired = st.retired;
    o.fault = st.fault;
    if (o.ok) RunBootSweep();
    return o;
}

void DevUseFile(const std::wstring& path, bool keepDiffering) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_devFile = path;
    g_devKeepDiffering = keepDiffering;
}

}  // namespace coop::config_review
